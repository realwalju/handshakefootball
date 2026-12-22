#include "TouchlinePlayerController.h"
#include "TouchlineGameMode.h"
#include "TouchlineHUD.h"
#include "FootballerCharacter.h"
#include "FootballBall.h"
#include "BroadcastCameraActor.h"
#include "EnhancedInputComponent.h"
#include "EnhancedInputSubsystems.h"
#include "InputMappingContext.h"
#include "InputAction.h"
#include "InputModifiers.h"
#include "InputActionValue.h"
#include "InputCoreTypes.h"
#include "Engine/LocalPlayer.h"

ATouchlinePlayerController::ATouchlinePlayerController()
{
	// Keep the shared broadcast camera active instead of locking onto individual pawns
	bAutoManageActiveCameraTarget = false;
	bShouldPerformFullTickWhenPaused = true;
}

void ATouchlinePlayerController::BeginPlay()
{
	Super::BeginPlay();

	EnsureRuntimeInputAssets();
	ApplyMappingContext();

	if (ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr)
	{
		if (ABroadcastCameraActor* Cam = GM->GetBroadcastCamera())
		{
			SetViewTarget(Cam);
		}
	}
}

void ATouchlinePlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();

	EnsureRuntimeInputAssets();

	if (UEnhancedInputComponent* EIC = Cast<UEnhancedInputComponent>(InputComponent))
	{
		if (MoveAction)
		{
			EIC->BindAction(MoveAction, ETriggerEvent::Triggered, this, &ATouchlinePlayerController::OnMoveTriggered);
			EIC->BindAction(MoveAction, ETriggerEvent::Completed, this, &ATouchlinePlayerController::OnMoveCompleted);
		}
		if (RightStickAction)
		{
			EIC->BindAction(RightStickAction, ETriggerEvent::Triggered, this, &ATouchlinePlayerController::OnRightStickTriggered);
		}
		if (SprintAction)
		{
			EIC->BindAction(SprintAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnSprintChanged, true);
			EIC->BindAction(SprintAction, ETriggerEvent::Completed, this, &ATouchlinePlayerController::OnSprintChanged, false);
		}
		if (JockeyFinesseAction)
		{
			EIC->BindAction(JockeyFinesseAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnJockeyChanged, true);
			EIC->BindAction(JockeyFinesseAction, ETriggerEvent::Completed, this, &ATouchlinePlayerController::OnJockeyChanged, false);
		}
		if (PassAction)
		{
			EIC->BindAction(PassAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::BeginKickCharge, EKickKind::Pass);
			EIC->BindAction(PassAction, ETriggerEvent::Completed, this, &ATouchlinePlayerController::ReleaseKickCharge, EKickKind::Pass);
		}
		if (ThroughAction)
		{
			EIC->BindAction(ThroughAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::BeginKickCharge, EKickKind::Through);
			EIC->BindAction(ThroughAction, ETriggerEvent::Completed, this, &ATouchlinePlayerController::ReleaseKickCharge, EKickKind::Through);
		}
		if (LobAction)
		{
			EIC->BindAction(LobAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::BeginKickCharge, EKickKind::Lob);
			EIC->BindAction(LobAction, ETriggerEvent::Completed, this, &ATouchlinePlayerController::ReleaseKickCharge, EKickKind::Lob);
		}
		if (ShootAction)
		{
			EIC->BindAction(ShootAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::BeginKickCharge, EKickKind::Shoot);
			EIC->BindAction(ShootAction, ETriggerEvent::Completed, this, &ATouchlinePlayerController::ReleaseKickCharge, EKickKind::Shoot);
		}
		if (SwitchAction)
		{
			EIC->BindAction(SwitchAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnSwitchPressed);
		}
		if (TackleAction)
		{
			EIC->BindAction(TackleAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnTacklePressed);
		}
		if (SlideOrFeintAction)
		{
			EIC->BindAction(SlideOrFeintAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnSlideOrFeintPressed);
		}
		if (PauseAction)
		{
			EIC->BindAction(PauseAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnPausePressed);
		}
		if (ToggleCameraAction)
		{
			EIC->BindAction(ToggleCameraAction, ETriggerEvent::Started, this, &ATouchlinePlayerController::OnToggleCameraPressed);
		}
	}
}

void ATouchlinePlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);

	if (bIsChargingKick && GetWorld())
	{
		const float MaxSec = (ChargingKickKind == EKickKind::Shoot) ? 0.82f : 0.65f;
		const float Held = static_cast<float>(GetWorld()->GetTimeSeconds() - ChargeStartSeconds);
		CurrentChargePower = FMath::Clamp(0.18f + Held / MaxSec, 0.18f, 1.f);
	}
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
	if (!SprintAction)        SprintAction = MakeAction(TEXT("IA_TouchlineSprint"), EInputActionValueType::Boolean);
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

	// Wait until LocalPlayer exists before building key mappings so Player 2 does not inherit Player 1 keyboard keys.
	ULocalPlayer* LP = GetLocalPlayer();
	if (!DefaultMappingContext && LP)
	{
		DefaultMappingContext = NewObject<UInputMappingContext>(this, TEXT("IMC_TouchlineRuntime"));

		auto AddAxis2DKey = [&](UInputAction* Action, FKey Key, bool bSwizzleY, bool bNegate, bool bDeadZone)
		{
			FEnhancedActionKeyMapping& Mapping = DefaultMappingContext->MapKey(Action, Key);
			if (bDeadZone)
			{
				UInputModifierDeadZone* DeadZone = NewObject<UInputModifierDeadZone>(DefaultMappingContext);
				DeadZone->LowerThreshold = 0.16f;
				Mapping.Modifiers.Add(DeadZone);
			}
			if (bSwizzleY)
			{
				UInputModifierSwizzleAxis* Swizzle = NewObject<UInputModifierSwizzleAxis>(DefaultMappingContext);
				Swizzle->Order = EInputAxisSwizzle::YXZ;
				Mapping.Modifiers.Add(Swizzle);
			}
			if (bNegate)
			{
				UInputModifierNegate* Negate = NewObject<UInputModifierNegate>(DefaultMappingContext);
				Mapping.Modifiers.Add(Negate);
			}
		};

		// Gamepad bindings (shared cleanly per LocalPlayer controller ID)
		AddAxis2DKey(MoveAction, EKeys::Gamepad_Left2D, false, false, true);
		AddAxis2DKey(MoveAction, EKeys::Gamepad_DPad_Right, false, false, false);
		AddAxis2DKey(MoveAction, EKeys::Gamepad_DPad_Left, false, true, false);
		AddAxis2DKey(MoveAction, EKeys::Gamepad_DPad_Up, true, false, false);
		AddAxis2DKey(MoveAction, EKeys::Gamepad_DPad_Down, true, true, false);
		AddAxis2DKey(RightStickAction, EKeys::Gamepad_Right2D, false, false, true);

		DefaultMappingContext->MapKey(SprintAction, EKeys::Gamepad_RightTrigger);
		DefaultMappingContext->MapKey(JockeyFinesseAction, EKeys::Gamepad_LeftTrigger);
		DefaultMappingContext->MapKey(PassAction, EKeys::Gamepad_FaceButton_Bottom);       // A / Cross
		DefaultMappingContext->MapKey(ThroughAction, EKeys::Gamepad_FaceButton_Top);       // Y / Triangle
		DefaultMappingContext->MapKey(LobAction, EKeys::Gamepad_RightShoulder);            // RB / R1
		DefaultMappingContext->MapKey(ShootAction, EKeys::Gamepad_FaceButton_Left);        // X / Square
		DefaultMappingContext->MapKey(TackleAction, EKeys::Gamepad_FaceButton_Right);      // B / Circle
		DefaultMappingContext->MapKey(SwitchAction, EKeys::Gamepad_LeftShoulder);          // LB / L1
		DefaultMappingContext->MapKey(ToggleCameraAction, EKeys::Gamepad_Special_Left);    // Back / Share
		DefaultMappingContext->MapKey(PauseAction, EKeys::Gamepad_Special_Right);         // Start / Options

		// Keyboard bindings for Player 0 (matches README.md table)
		if (LP->GetControllerId() == 0)
		{
			AddAxis2DKey(MoveAction, EKeys::D, false, false, false);
			AddAxis2DKey(MoveAction, EKeys::A, false, true, false);
			AddAxis2DKey(MoveAction, EKeys::W, true, false, false);
			AddAxis2DKey(MoveAction, EKeys::S, true, true, false);
			AddAxis2DKey(MoveAction, EKeys::Right, false, false, false);
			AddAxis2DKey(MoveAction, EKeys::Left, false, true, false);
			AddAxis2DKey(MoveAction, EKeys::Up, true, false, false);
			AddAxis2DKey(MoveAction, EKeys::Down, true, true, false);

			DefaultMappingContext->MapKey(SprintAction, EKeys::LeftShift);
			DefaultMappingContext->MapKey(JockeyFinesseAction, EKeys::C);
			DefaultMappingContext->MapKey(PassAction, EKeys::J);
			DefaultMappingContext->MapKey(PassAction, EKeys::Enter);
			DefaultMappingContext->MapKey(PauseAction, EKeys::P);
			DefaultMappingContext->MapKey(PauseAction, EKeys::Escape);
			DefaultMappingContext->MapKey(ThroughAction, EKeys::L);
			DefaultMappingContext->MapKey(LobAction, EKeys::I);
			DefaultMappingContext->MapKey(ShootAction, EKeys::K);
			DefaultMappingContext->MapKey(SwitchAction, EKeys::Q);
			DefaultMappingContext->MapKey(TackleAction, EKeys::E);
			DefaultMappingContext->MapKey(SlideOrFeintAction, EKeys::SpaceBar);
			DefaultMappingContext->MapKey(ToggleCameraAction, EKeys::V);
		}
	}
}

void ATouchlinePlayerController::ApplyMappingContext()
{
	if (ULocalPlayer* LP = GetLocalPlayer())
	{
		if (UEnhancedInputLocalPlayerSubsystem* Subsys = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
		{
			if (DefaultMappingContext)
			{
				Subsys->ClearAllMappings();
				Subsys->AddMappingContext(DefaultMappingContext, 0);
			}
		}
	}
}

ATouchlineHUD* ATouchlinePlayerController::GetMenuHUD() const
{
	const APlayerController* First = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	return First ? Cast<ATouchlineHUD>(First->GetHUD()) : nullptr;
}

void ATouchlinePlayerController::OnPausePressed()
{
	if (ATouchlineHUD* Hud = GetMenuHUD())
	{
		bIsChargingKick = false;
		CurrentInputState = FFootballerInputState{};
		Hud->TogglePause();
	}
}

void ATouchlinePlayerController::OnMoveTriggered(const FInputActionValue& Value)
{
	const FVector2D Raw = Value.Get<FVector2D>();
	if (ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen())
	{
		if (Raw.Size() < 0.3f)
		{
			bMenuStickLatched = false;
		}
		else if (!bMenuStickLatched && Raw.Size() > 0.5f)
		{
			bMenuStickLatched = true;
			if (FMath::Abs(Raw.Y) >= FMath::Abs(Raw.X)) Hud->MenuMove(Raw.Y > 0.f ? -1 : 1);
			else Hud->MenuAdjust(Raw.X > 0.f ? 1 : -1);
		}
		return;
	}
	// Up (+Y on stick/W) moves toward far touchline (-Y in world); Right (+X) moves +X
	CurrentInputState.MoveAxis = FVector2D(Raw.X, -Raw.Y);
	if (CurrentInputState.MoveAxis.Size() > 1.f)
	{
		CurrentInputState.MoveAxis.Normalize();
	}
}

void ATouchlinePlayerController::OnMoveCompleted(const FInputActionValue& Value)
{
	bMenuStickLatched = false;
	CurrentInputState.MoveAxis = FVector2D::ZeroVector;
}

void ATouchlinePlayerController::OnRightStickTriggered(const FInputActionValue& Value)
{
	if (const ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen()) return;

	const FVector2D Raw = Value.Get<FVector2D>();
	const FVector2D WorldDir(Raw.X, -Raw.Y);
	const float Mag = WorldDir.Size();
	if (Mag < 0.25f)
	{
		bRightStickLatched = false;
		return;
	}

	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	if (Mag > 0.48f && !bRightStickLatched && Now > RightStickCooldownUntil)
	{
		bRightStickLatched = true;
		RightStickCooldownUntil = Now + 0.26;
		if (ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr)
		{
			GM->HandlePlayerRightStickFlick(ControlledTeam, WorldDir);
		}
	}
}

void ATouchlinePlayerController::OnSprintChanged(const FInputActionValue& Value, bool bPressed)
{
	CurrentInputState.bSprint = bPressed;
}

void ATouchlinePlayerController::OnJockeyChanged(const FInputActionValue& Value, bool bPressed)
{
	CurrentInputState.bJockeyOrFinesse = bPressed;
}

void ATouchlinePlayerController::BeginKickCharge(const FInputActionValue& Value, EKickKind Kind)
{
	if (ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen())
	{
		if (Kind == EKickKind::Pass) Hud->MenuConfirm();
		return;
	}
	ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr;
	if (!GM) return;

	// In gamepad mapping, X/Square is Slide Tackle when defending, Shoot when in possession
	if (Kind == EKickKind::Shoot && !GM->DoesTeamHavePossession(ControlledTeam))
	{
		GM->HandlePlayerSlideOrFeint(ControlledTeam, GetWorldAimDirection());
		return;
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

	const float Power = CurrentChargePower;
	bIsChargingKick = false;
	CurrentChargePower = 0.f;

	if (ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr)
	{
		GM->HandlePlayerKick(ControlledTeam, Kind, GetWorldAimDirection(), Power, CurrentInputState.bJockeyOrFinesse);
	}
}

void ATouchlinePlayerController::OnSwitchPressed()
{
	if (const ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen()) return;

	if (ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr)
	{
		GM->HandlePlayerSwitch(ControlledTeam, FVector2D::ZeroVector);
	}
}

void ATouchlinePlayerController::OnTacklePressed()
{
	if (const ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen()) return;

	if (ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr)
	{
		if (!GM->DoesTeamHavePossession(ControlledTeam))
		{
			GM->HandlePlayerStandingTackle(ControlledTeam, GetWorldAimDirection());
		}
		else
		{
			GM->HandlePlayerKick(ControlledTeam, EKickKind::Lob, GetWorldAimDirection(), 0.65f, false);
		}
	}
}

void ATouchlinePlayerController::OnSlideOrFeintPressed()
{
	if (const ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen()) return;

	if (ATouchlineGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<ATouchlineGameMode>() : nullptr)
	{
		GM->HandlePlayerSlideOrFeint(ControlledTeam, GetWorldAimDirection());
	}
}

void ATouchlinePlayerController::OnToggleCameraPressed()
{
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
	if (CurrentInputState.MoveAxis.Size() > 0.1f)
	{
		return CurrentInputState.MoveAxis.GetSafeNormal();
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
