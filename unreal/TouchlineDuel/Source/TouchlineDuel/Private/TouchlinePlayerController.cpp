#include "TouchlinePlayerController.h"
#include "TouchlineGameMode.h"
#include "BallPlay.h"
#include "TouchlineControls.h"
#include "TouchlineHUD.h"
#include "FootballerCharacter.h"
#include "FootballBall.h"
#include "BroadcastCameraActor.h"
#include "EnhancedInputComponent.h"
#include "EnhancedPlayerInput.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"

namespace
{
	constexpr float StickCurve = 0.85f;		// lifts the middle of the stick a little, so half way over is half pace
	constexpr float KeyEase = 40.f;			// 1/s
	constexpr double KeyNeighbour = 1.0;	// radians: the next of the eight ways, not the one after
	constexpr double SameWay = 0.8;			// cosine: a stick turned less than this has not been moved on purpose
	constexpr double PressMemorySec = 0.2;	// a press made this much too early still counts
	constexpr double SameFlick = 0.97;		// cosine: a stick that wanders no further than this is resting
	constexpr double OtherFlick = 0.6;		// cosine: turned further than this it points at somebody else
	constexpr float FlickRest = 0.04f;		// s
}

ATouchlinePlayerController::ATouchlinePlayerController()
{
	// Keep the shared broadcast camera active instead of locking onto individual pawns
	bAutoManageActiveCameraTarget = false;
	bShouldPerformFullTickWhenPaused = true;

	// Chosen here rather than in DefaultInput.ini, which is easy to lose and leaves the game without controls.
	OverridePlayerInputClass = UEnhancedPlayerInput::StaticClass();
}

void ATouchlinePlayerController::BeginPlay()
{
	Super::BeginPlay();

	EnsureRuntimeInputAssets();
	ApplyMappingContext();
	IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().AddUObject(this, &ATouchlinePlayerController::OnDeviceChanged);

	if (ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr)
	{
		// The match moves the players with this frame's stick, not the last one's.
		GM->AddTickPrerequisiteActor(this);
		GM->OnMatchEvent.AddUniqueDynamic(this, &ATouchlinePlayerController::HandleMatchEvent);
		if (ABroadcastCameraActor* Cam = GM->GetBroadcastCamera())
		{
			SetViewTarget(Cam);
		}
	}
}

void ATouchlinePlayerController::EndPlay(const EEndPlayReason::Type Reason)
{
	IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().RemoveAll(this);
	Super::EndPlay(Reason);
}

void ATouchlinePlayerController::OnDeviceChanged(EInputDeviceConnectionState State, FPlatformUserId User, FInputDeviceId Device)
{
	// The match waits for a controller that has gone quiet.
	const ATouchlineHUD* Hud = GetMenuHUD();
	const ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr;
	// By the time it is reported gone it belongs to nobody, so it is known by itself and not by its user.
	if (State != EInputDeviceConnectionState::Disconnected || Device != LastPad || !UsingPad()) return;
	if (Hud && !Hud->IsMenuOpen() && GM && GM->Phase != EMatchPhase::Ended && !GM->IsBotTeam(ControlledTeam)) OnPausePressed();
}

bool ATouchlinePlayerController::IsTakingPart() const
{
	const ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr;
	return ControlledTeam == ETouchlineTeam::Coral || !GM || !GM->IsBotTeam(ControlledTeam);
}

void ATouchlinePlayerController::LatchMenuStick()
{
	bMenuStickLatched = true;
}

void ATouchlinePlayerController::ReceivedPlayer()
{
	Super::ReceivedPlayer();

	EnsureRuntimeInputAssets();
	ApplyMappingContext();
}

void ATouchlinePlayerController::SetupInputComponent()
{
	if (!InputComponent)
	{
		InputComponent = NewObject<UEnhancedInputComponent>(this, TEXT("TouchlineInput"));
		InputComponent->RegisterComponent();
	}
	Super::SetupInputComponent();

	EnsureRuntimeInputAssets();

	// Buttons only: sticks and triggers are read every frame in PlayerTick.
	UEnhancedInputComponent* EIC = CastChecked<UEnhancedInputComponent>(InputComponent);
	auto BindKick = [&](const UInputAction* Action, EKickKind Kind)
	{
		EIC->BindAction(Action, ETriggerEvent::Started, this, &ATouchlinePlayerController::BeginKickCharge, Kind);
		EIC->BindAction(Action, ETriggerEvent::Completed, this, &ATouchlinePlayerController::ReleaseKickCharge, Kind);
	};
	BindKick(PassAction, EKickKind::Pass);
	BindKick(ThroughAction, EKickKind::Through);
	BindKick(LobAction, EKickKind::Lob);
	BindKick(ShootAction, EKickKind::Shoot);
	EIC->BindAction(SwitchAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnSwitchPressed);
	EIC->BindAction(TackleAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnTackleButton);
	EIC->BindAction(SlideOrFeintAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnSlideOrFeintButton);
	EIC->BindAction(LightAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnLightPressed);
	EIC->BindAction(PauseAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnPausePressed);
	EIC->BindAction(ToggleCameraAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnToggleCameraPressed);
}

void ATouchlinePlayerController::ResetMatchInput()
{
	StopRumble();
	NextShoulderTime = 0.0;
	bMenuStickLatched = true;	// nor does a stick held from play move the menu
	bIsChargingKick = false;
	CurrentChargePower = 0.f;
	ChargeStartSeconds = 0.0;
	ChargingKickKind = EKickKind::Pass;
	PendingSwitch = PendingPress = FPress();
	CurrentInputState = FFootballerInputState();
	LastSelected.Reset();
	StickAtSelection = FVector2D::ZeroVector;
	bRightStickLatched = true;	// wait for the stick to come back before another flick
	FlickWay = FVector2D::ZeroVector;
}

void ATouchlinePlayerController::PlayerTick(float DeltaTime)
{
	if (!DefaultMappingContext) ApplyMappingContext();
	if (RumbleHandle)
	{
		if (!CanRumble()) StopRumble();
		else if (FPlatformTime::Seconds() >= RumbleUntil)
		{
			RumbleHandle = 0;
			RumbleUntil = 0.0;
			RumbleStrength = 0.f;
		}
	}
	Super::PlayerTick(DeltaTime);

	ATouchlineGameMode* GM = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!GM) return;

	if (const AFootballBall* Ball = GM->GetBall(); Ball && (Ball->GetLastContact().Events & BallPhysics::HitFrame) && Ball->GetLastContact().Speed > 1.5)
	{
		const AFootballerCharacter* Last = Ball->LastTouchPlayer;
		if (Last && Last->Team == ControlledTeam) Rumble(0.28f, 0.14f, EImpact::Sharp);
	}

	const FVector2D Stick = Read(MoveAction).Get<FVector2D>();
	ATouchlineHUD* Hud = GetMenuHUD();
	if (Hud && Hud->IsMenuOpen())
	{
		StepMenu(*Hud, FVector2D(GetInputAnalogKeyState(EKeys::Gamepad_LeftX), GetInputAnalogKeyState(EKeys::Gamepad_LeftY)));
		CurrentInputState = FFootballerInputState();
		return;
	}
	CurrentInputState.MoveAxis = ShapeStick(Stick, DeltaTime);
	CurrentInputState.Sprint = Read(SprintAction).Get<float>();
	CurrentInputState.bJockeyOrFinesse = WantsJockeyOrFinesse();
	CurrentInputState.bStickLeftOver = IsStickLeftOver(*GM);
	StepFlick(Read(RightStickAction).Get<FVector2D>(), DeltaTime);

	const double Now = GetWorld()->GetTimeSeconds();
	// Let go early, a kick is taken as soon as the ball can be played. Still held, it is charged from then on.
	const bool bWaiting = GM->IsWaitingToRestart(ControlledTeam);
	if (bWaiting) PendingPress.Until = Now + PressMemorySec;
	else if (bWasWaiting) ChargeStartSeconds = Now;
	bWasWaiting = bWaiting;
	for (FPress* Press : { &PendingSwitch, &PendingPress })
	{
		if (Press->Do && (Now > Press->Until || Press->Do(*GM))) Press->Do = nullptr;
	}

	if (bIsChargingKick && GM->GetPenalty() && !GM->GetPenalty()->bWaiting && GM->Phase == EMatchPhase::Playing)
	{
		DropPresses();
	}
	if (bIsChargingKick) CurrentChargePower = GetChargePower();
	const AFootballerCharacter* Kicker = bIsChargingKick && !OpponentHasBall(*GM) ? GM->GetSelectedPlayer(ControlledTeam) : nullptr;
	for (AFootballerCharacter* Mate : GM->GetPlayers())
	{
		if (Mate->Team != ControlledTeam || GM->IsBotTeam(ControlledTeam)) continue;
		Mate->WindUpPower = Mate == Kicker ? CurrentChargePower : 0.f;
		Mate->WindUpKind = ChargingKickKind;
	}
}

void ATouchlinePlayerController::DropPresses()
{
	bIsChargingKick = false;
	CurrentChargePower = 0.f;
	PendingSwitch = PendingPress = FPress();
}

float ATouchlinePlayerController::GetChargePower() const
{
	const float FullSec = ChargingKickKind == EKickKind::Shoot ? 0.82f : 0.5f;
	return FMath::Min(1.f, 0.18f + static_cast<float>(GetWorld()->GetTimeSeconds() - ChargeStartSeconds) / FullSec);
}

FInputActionValue ATouchlinePlayerController::Read(const UInputAction* Action) const
{
	return CastChecked<UEnhancedPlayerInput>(PlayerInput)->GetActionValue(Action);
}

FVector2D ATouchlinePlayerController::ShapeStick(const FVector2D& Raw, float DeltaTime) const
{
	// Up (+Y on stick/W) moves toward far touchline (-Y in world); Right (+X) moves +X
	const FVector2D Stick(Raw.X, -Raw.Y);
	const double Tilt = Stick.Size();
	if (Tilt < KINDA_SMALL_NUMBER) return FVector2D::ZeroVector;

	double Way = FMath::Atan2(Stick.Y, Stick.X);
	const FVector2D Was = CurrentInputState.MoveAxis;
	const bool bKeys = FMath::Frac(Stick.X) == 0.0 && FMath::Frac(Stick.Y) == 0.0;
	if (bKeys && !Was.IsZero())
	{
		// Keys only point eight ways, so ease from one to its neighbour. Anything sharper is meant.
		const double Turn = FMath::FindDeltaAngleRadians(FMath::Atan2(Was.Y, Was.X), Way);
		if (FMath::Abs(Turn) < KeyNeighbour) Way -= Turn * FMath::Exp(-KeyEase * DeltaTime);
	}
	return FVector2D(FMath::Cos(Way), FMath::Sin(Way)) * FMath::Pow(FMath::Min(1.0, Tilt), StickCurve);
}

bool ATouchlinePlayerController::IsStickLeftOver(const ATouchlineGameMode& GM)
{
	const FVector2D Way = CurrentInputState.MoveAxis.GetSafeNormal();
	const AFootballerCharacter* Selected = GM.GetSelectedPlayer(ControlledTeam);
	if (Selected != LastSelected)
	{
		LastSelected = Selected;
		StickAtSelection = Way;
	}
	if (FVector2D::DotProduct(Way, StickAtSelection) < SameWay)
	{
		StickAtSelection = FVector2D::ZeroVector;
	}
	return !StickAtSelection.IsZero();
}

void ATouchlinePlayerController::StepMenu(ATouchlineHUD& Hud, const FVector2D& Stick)
{
	if (Stick.Size() < 0.3)
	{
		bMenuStickLatched = false;
	}
	else if (!bMenuStickLatched && Stick.Size() > 0.5)
	{
		bMenuStickLatched = true;
		if (FMath::Abs(Stick.Y) >= FMath::Abs(Stick.X)) Hud.MenuKey(Stick.Y > 0.0 ? EKeys::Gamepad_DPad_Up : EKeys::Gamepad_DPad_Down, true);
		else Hud.MenuKey(Stick.X > 0.0 ? EKeys::Gamepad_DPad_Right : EKeys::Gamepad_DPad_Left, true);
	}
}

void ATouchlinePlayerController::StepFlick(const FVector2D& Stick, float DeltaTime)
{
	const double Tilt = Stick.Size();
	if (Tilt < 0.3)
	{
		bRightStickLatched = false;
		FlickWay = FVector2D::ZeroVector;
		return;
	}
	const FVector2D Way = FVector2D(Stick.X, -Stick.Y) / Tilt;
	const bool bSteady = FVector2D::DotProduct(Way, SteadyWay) > SameFlick;
	SteadyFor = bSteady ? SteadyFor + DeltaTime : 0.f;
	if (!bSteady) SteadyWay = Way;
	// Rolled round to somewhere else and left there, it is another flick.
	const bool bTurned = !FlickWay.IsZero() && FVector2D::DotProduct(Way, FlickWay) < OtherFlick && SteadyFor > FlickRest;
	if (Tilt > 0.6 && (!bRightStickLatched || bTurned))
	{
		bRightStickLatched = true;
		FlickWay = Way;
		Remember(PendingSwitch, [this, Way](ATouchlineGameMode& GM) { return GM.HandlePlayerRightStickFlick(ControlledTeam, Way); });
	}
}

void ATouchlinePlayerController::Remember(FPress& Slot, TFunction<bool(ATouchlineGameMode&)> Do)
{
	if (ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen()) return;
	Slot = { MoveTemp(Do), GetWorld()->GetTimeSeconds() + PressMemorySec };
}

bool ATouchlinePlayerController::OpponentHasBall(const ATouchlineGameMode& GM) const
{
	const AFootballerCharacter* Carrier = GM.GetBall()->OwnerPlayer;
	return Carrier && Carrier->Team != ControlledTeam;
}

bool ATouchlinePlayerController::CanMeetInTheAir(const ATouchlineGameMode& GM) const
{
	const AFootballBall* Ball = GM.GetBall();
	AFootballerCharacter* Selected = GM.GetSelectedPlayer(ControlledTeam);
	const bool bAirborne = Ball->GetBallHeightAboveTurf() > 30.f || FMath::Abs(Ball->GetBallVelocity().Z) > 250.f;
	return !Ball->OwnerPlayer && bAirborne && Selected && Selected->FindMeeting(Ball, Selected->DesiredVelocityCm, true, BallTiming::Lead, 0.4f);
}

bool ATouchlinePlayerController::IsAttacking(const ATouchlineGameMode& GM) const
{
	if (GM.Phase == EMatchPhase::Kickoff || GM.Phase == EMatchPhase::SetPiece) return GM.IsRestartOf(ControlledTeam);
	// The kicks skip replays, and they know what to do at a penalty.
	if (GM.Phase != EMatchPhase::Playing || GM.GetPenalty()) return true;
	const AFootballBall* Ball = GM.GetBall();
	if (Ball->OwnerPlayer) return !OpponentHasBall(GM);
	if (GM.GetReceiver(ControlledTeam) || CanMeetInTheAir(GM)) return true;
	if (GM.GetReceiver(ControlledTeam == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral)) return false;
	// Nobody's: his own rebound, or whatever he gets to in a moment, is there to be kicked.
	if (Ball->LastTouchPlayer && Ball->LastTouchPlayer->Team == ControlledTeam) return true;
	AFootballerCharacter* Selected = GM.GetSelectedPlayer(ControlledTeam);
	return Selected && Selected->FindMeeting(Ball, Selected->DesiredVelocityCm, true, BallTiming::Lead, 0.6f);
}

bool ATouchlinePlayerController::GivesWay(ETouchlineBind Action) const
{
	const UTouchlineControls& Profile = UTouchlineControls::Get();
	const ATouchlineGameMode* GM = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!GM || !GM->GetBall()) return false;
	const bool bShared = Profile.SharedKeys(Action).ContainsByPredicate([this](const FKey& Key) { return IsInputKeyDown(Key) || WasInputKeyJustPressed(Key); });
	return bShared && IsAttacking(*GM) != (Profile.Rows()[static_cast<int32>(Action)].Side() == EBindSide::Attack);
}

bool ATouchlinePlayerController::WantsJockeyOrFinesse() const
{
	return Read(JockeyFinesseAction).Get<bool>() && !GivesWay(ETouchlineBind::Jockey);
}

void ATouchlinePlayerController::EnsureRuntimeInputAssets()
{
	auto MakeAction = [&](const TCHAR* Name, EInputActionValueType Type) -> UInputAction*
	{
		UInputAction* Action = NewObject<UInputAction>(this, Name);
		Action->ValueType = Type;
		Action->bTriggerWhenPaused = true;
		return Action;
	};

	if (!MoveAction)          MoveAction = MakeAction(TEXT("IA_TouchlineMove"), EInputActionValueType::Axis2D);
	if (!RightStickAction)    RightStickAction = MakeAction(TEXT("IA_TouchlineRightStick"), EInputActionValueType::Axis2D);
	if (!SprintAction)        SprintAction = MakeAction(TEXT("IA_TouchlineSprint"), EInputActionValueType::Axis1D);
	if (!JockeyFinesseAction) JockeyFinesseAction = MakeAction(TEXT("IA_TouchlineJockey"), EInputActionValueType::Boolean);
	if (!PassAction)          PassAction = MakeAction(TEXT("IA_TouchlinePass"), EInputActionValueType::Boolean);
	if (!ThroughAction)       ThroughAction = MakeAction(TEXT("IA_TouchlineThrough"), EInputActionValueType::Boolean);
	if (!LobAction)           LobAction = MakeAction(TEXT("IA_TouchlineLob"), EInputActionValueType::Boolean);
	if (!ShootAction)         ShootAction = MakeAction(TEXT("IA_TouchlineShoot"), EInputActionValueType::Boolean);
	if (!SwitchAction)        SwitchAction = MakeAction(TEXT("IA_TouchlineSwitch"), EInputActionValueType::Boolean);
	if (!TackleAction)        TackleAction = MakeAction(TEXT("IA_TouchlineTackle"), EInputActionValueType::Boolean);
	if (!SlideOrFeintAction)  SlideOrFeintAction = MakeAction(TEXT("IA_TouchlineSlideFeint"), EInputActionValueType::Boolean);
	if (!PauseAction)         PauseAction = MakeAction(TEXT("IA_TouchlinePause"), EInputActionValueType::Boolean);
	if (!ToggleCameraAction)  ToggleCameraAction = MakeAction(TEXT("IA_TouchlineToggleCamera"), EInputActionValueType::Boolean);
	if (!LightAction)         LightAction = MakeAction(TEXT("IA_TouchlineLight"), EInputActionValueType::Boolean);
}

ATouchlineHUD* ATouchlinePlayerController::GetMenuHUD() const
{
	const APlayerController* First = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	return First ? Cast<ATouchlineHUD>(First->GetHUD()) : nullptr;
}

bool ATouchlinePlayerController::CanRumble() const
{
	if (!bLastInputPad || UTouchlineControls::Get().Vibration <= 0) return false;
	const UWorld* World = GetWorld();
	if (!World || World->IsPaused()) return false;
	if (const ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen()) return false;
	const ATouchlineGameMode* GM = World->GetAuthGameMode<ATouchlineGameMode>();
	if (!GM || GM->IsBotTeam(ControlledTeam)) return false;
	const ABroadcastCameraActor* Cam = GM->GetBroadcastCamera();
	return !Cam || (!Cam->Director.IsReplay() && !Cam->Director.IsShowcase());
}

void ATouchlinePlayerController::StopRumble()
{
	if (RumbleHandle)
	{
		PlayDynamicForceFeedback(0.f, 0.f, false, false, false, false, EDynamicForceFeedbackAction::Stop, RumbleHandle);
		RumbleHandle = 0;
	}
	RumbleUntil = 0.0;
	RumbleStrength = 0.f;
}

void ATouchlinePlayerController::Rumble(float Strength, float Seconds, EImpact Impact)
{
	if (!CanRumble() || Strength <= 0.f || Seconds <= 0.f) return;
	const float Scale = UTouchlineControls::Get().Vibration == 1 ? 0.45f : 1.f;
	const float Intensity = FMath::Clamp(Strength * Scale, 0.f, 1.f);
	const double Now = FPlatformTime::Seconds();
	if (Now < RumbleUntil && Intensity < RumbleStrength) return;
	if (RumbleHandle && Now < RumbleUntil) StopRumble();
	const bool bHeavy = Impact == EImpact::Heavy;
	RumbleHandle = PlayDynamicForceFeedback(Intensity, Seconds, bHeavy, !bHeavy, bHeavy, !bHeavy,
		EDynamicForceFeedbackAction::Start, 0);
	RumbleUntil = Now + Seconds;
	RumbleStrength = Intensity;
}

void ATouchlinePlayerController::ShoulderContact(float Knock)
{
	const ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr;
	if (!GM || GM->Phase != EMatchPhase::Playing) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (Knock < 60.f || Now < NextShoulderTime || !CanRumble()) return;
	NextShoulderTime = Now + 0.28;
	Rumble(FMath::GetMappedRangeValueClamped(FVector2f(60.f, 450.f), FVector2f(0.10f, 0.30f), Knock), 0.08f, EImpact::Sharp);
}

void ATouchlinePlayerController::RumbleFor(const AFootballerCharacter* Player, float Strength, float Seconds, EImpact Impact)
{
	const UWorld* World = Player ? Player->GetWorld() : nullptr;
	const ATouchlineGameMode* GM = World ? World->GetAuthGameMode<ATouchlineGameMode>() : nullptr;
	if (!GM || !GM->IsHumanControlled(Player)) return;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		ATouchlinePlayerController* PC = Cast<ATouchlinePlayerController>(It->Get());
		if (PC && PC->ControlledTeam == Player->Team)
		{
			PC->Rumble(Strength, Seconds, Impact);
			return;
		}
	}
}

void ATouchlinePlayerController::ShoulderFor(const AFootballerCharacter* Player, float Knock)
{
	const UWorld* World = Player ? Player->GetWorld() : nullptr;
	const ATouchlineGameMode* GM = World ? World->GetAuthGameMode<ATouchlineGameMode>() : nullptr;
	if (!GM || !GM->IsHumanControlled(Player)) return;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		ATouchlinePlayerController* PC = Cast<ATouchlinePlayerController>(It->Get());
		if (PC && PC->ControlledTeam == Player->Team)
		{
			PC->ShoulderContact(Knock);
			return;
		}
	}
}

void ATouchlinePlayerController::HandleMatchEvent(FName EventName, FString DetailText)
{
	const ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr;
	if (!GM) return;
	if (EventName == TEXT("Goal") && DetailText.Contains(ControlledTeam == ETouchlineTeam::Coral ? TEXT("CORAL") : TEXT("SKY")))
	{
		Rumble(0.32f, 0.22f, EImpact::Heavy);
	}
	else if (EventName == TEXT("Kick") && DetailText == TEXT("Shot") && GM->GetBall())
	{
		const AFootballerCharacter* Kicker = GM->GetBall()->LastTouchPlayer;
		if (Kicker && Kicker->Team == ControlledTeam && Kicker == GM->GetSelectedPlayer(ControlledTeam)
			&& GM->GetBall()->GetBallVelocity().Size() >= TouchlinePitch::ShotMaxSpeedCm * 0.85f)
		{
			Rumble(0.14f, 0.08f, EImpact::Sharp);
		}
	}
}

void ATouchlinePlayerController::OnPausePressed()
{
	if (ATouchlineHUD* Hud = GetMenuHUD(); Hud && !Hud->IsMenuOpen())
	{
		if (ATouchlineGameMode* GM = GetWorld()->GetAuthGameMode<ATouchlineGameMode>()) GM->ResetMatchInput();
		// A trigger still on its way down is not a second press, now for the menu.
		for (const auto& [Axis, Button] : { TPair<FKey, FKey>(EKeys::Gamepad_LeftTriggerAxis, EKeys::Gamepad_LeftTrigger), TPair<FKey, FKey>(EKeys::Gamepad_RightTriggerAxis, EKeys::Gamepad_RightTrigger) })
		{
			if (UTouchlineControls::Get().IsFor(ETouchlineBind::Pause, Button) && (IsInputKeyDown(Button) || GetInputAnalogKeyState(Axis) >= 0.05f)) MenuHeld.Add(Axis);
		}
		Hud->TogglePause();
	}
}

void ATouchlinePlayerController::BeginKickCharge(const FInputActionValue& Value, EKickKind Kind)
{
	if (ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen()) return;
	ATouchlineGameMode* GM = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!GM) return;
	if (GM->GetBroadcastCamera() && GM->GetBroadcastCamera()->Director.Skip()) return;
	if (GM->GetPenalty())
	{
		const FVector2D Stick = Read(MoveAction).Get<FVector2D>();
		if (GM->PressPenaltyButton(ControlledTeam, FVector2D(Stick.X, -Stick.Y)) || !GM->IsPenaltyAimed(ControlledTeam) || !GM->IsPenaltyInPicture()) return;
	}

	using EBind = ETouchlineBind;
	if (GivesWay(Kind == EKickKind::Pass ? EBind::Pass : Kind == EKickKind::Through ? EBind::Through : Kind == EKickKind::Lob ? EBind::Lob : EBind::Shoot)) return;

	// Against a carrier the same two buttons go for the ball.
	if (Kind == EKickKind::Shoot && OpponentHasBall(*GM))
	{
		OnTacklePressed();
		return;
	}
	if (Kind == EKickKind::Lob && GM->Phase == EMatchPhase::Playing)
	{
		const bool bOurs = GM->GetBall()->OwnerPlayer ? !OpponentHasBall(*GM) : GM->GetReceiver(ControlledTeam) != nullptr;
		if (!bOurs && !CanMeetInTheAir(*GM))
		{
			OnSlideOrFeintPressed();
			return;
		}
	}

	bIsChargingKick = true;
	ChargingKickKind = Kind;
	ChargeStartSeconds = GetWorld()->GetTimeSeconds();
	CurrentChargePower = 0.18f;
}

void ATouchlinePlayerController::ReleaseKickCharge(const FInputActionValue& Value, EKickKind Kind)
{
	if (!bIsChargingKick || ChargingKickKind != Kind)
	{
		return;
	}
	bIsChargingKick = false;
	Remember(PendingPress, [this, Kind, Aim = GetWorldAimDirection(), Power = GetChargePower(), bFinesse = WantsJockeyOrFinesse(),
		bAimed = Read(MoveAction).Get<FVector2D>().Size() > 0.3](ATouchlineGameMode& GM)
	{
		return GM.HandlePlayerKick(ControlledTeam, Kind, Aim, Power, bFinesse, bAimed);
	});
	CurrentChargePower = 0.f;
}

void ATouchlinePlayerController::OnSwitchPressed()
{
	if (GivesWay(ETouchlineBind::Switch)) return;
	Remember(PendingSwitch, [this](ATouchlineGameMode& GM) { return GM.HandlePlayerSwitch(ControlledTeam, FVector2D::ZeroVector); });
}

void ATouchlinePlayerController::OnTackleButton()
{
	if (!GivesWay(ETouchlineBind::Tackle)) OnTacklePressed();
}

void ATouchlinePlayerController::OnSlideOrFeintButton()
{
	if (!GivesWay(ETouchlineBind::Slide)) OnSlideOrFeintPressed();
}

void ATouchlinePlayerController::OnTacklePressed()
{
	Remember(PendingPress, [this, Aim = GetWorldAimDirection()](ATouchlineGameMode& GM) { return GM.HandlePlayerStandingTackle(ControlledTeam, Aim); });
}

void ATouchlinePlayerController::OnSlideOrFeintPressed()
{
	const FVector2D Stick = Read(MoveAction).Get<FVector2D>();
	const FVector2D Way = Stick.IsNearlyZero(0.05) ? FVector2D::ZeroVector : FVector2D(Stick.X, -Stick.Y).GetSafeNormal();
	const ATouchlineGameMode* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!Game || !Game->GetBall()) return;
	const auto HasBall = [Team = ControlledTeam](const ATouchlineGameMode& GM) { return GM.GetBall()->OwnerPlayer && GM.GetBall()->OwnerPlayer == GM.GetSelectedPlayer(Team); };
	Remember(PendingPress, [this, Aim = Way, HasBall, bFeint = HasBall(*Game)](ATouchlineGameMode& GM)
	{
		// Asked for as a feint it does not become a slide because the ball has been lost since, nor the other way round.
		return HasBall(GM) != bFeint || GM.HandlePlayerSlideOrFeint(ControlledTeam, Aim);
	});
}

void ATouchlinePlayerController::OnToggleCameraPressed()
{
	if (ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen()) return;
	if (ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr)
	{
		if (ABroadcastCameraActor* Cam = GM->GetBroadcastCamera())
		{
			Cam->CycleCameraMode();
		}
	}
}

FVector2D ATouchlinePlayerController::GetWorldAimDirection() const
{
	const FVector2D Stick = Read(MoveAction).Get<FVector2D>();
	if (!Stick.IsNearlyZero(0.05))
	{
		return FVector2D(Stick.X, -Stick.Y).GetSafeNormal();
	}
	if (ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr)
	{
		if (const AFootballerCharacter* Sel = GM->GetSelectedPlayer(ControlledTeam))
		{
			const FVector Fwd = Sel->GetActorForwardVector().GetSafeNormal2D();
			return FVector2D(Fwd.X, Fwd.Y);
		}
	}
	return FVector2D(TouchlinePitch::AttackSign(ControlledTeam), 0.f);
}
