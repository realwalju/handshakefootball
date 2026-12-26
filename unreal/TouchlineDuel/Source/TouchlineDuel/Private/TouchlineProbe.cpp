#include "TouchlineProbe.h"

#include "BroadcastCameraActor.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "MatchReferee.h"
#include "TouchlineAtmosphere.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"
#include "../TouchlineDuel.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "DynamicRHI.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EnhancedInputSubsystems.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/HUD.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

namespace TouchlineProbe
{
	constexpr float G = 980.f;

	FString ModeName()
	{
		FString Value;
		FParse::Value(FCommandLine::Get(), TEXT("TDProbe="), Value);
		return Value.ToLower();
	}

	FVector2D Flat(const FVector& V) { return FVector2D(V.X, V.Y); }

	float AngleDeg(const FVector2D& A, const FVector2D& B)
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector2D::DotProduct(A.GetSafeNormal(), B.GetSafeNormal()), -1.0, 1.0)));
	}

	/** A pad or keyboard somebody is using on this machine reaches a game in the background too. This keeps it out. */
	struct FNoDevices : IInputProcessor
	{
		virtual void Tick(const float, FSlateApplication&, TSharedRef<ICursor>) override {}
		virtual bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent&) override { return true; }
		virtual bool HandleKeyUpEvent(FSlateApplication&, const FKeyEvent&) override { return true; }
		virtual bool HandleAnalogInputEvent(FSlateApplication&, const FAnalogInputEvent&) override { return true; }
	};

	void Inject(const APlayerController* PC, const UInputAction* Action, const FInputActionValue& Value)
	{
		const ULocalPlayer* LP = PC ? PC->GetLocalPlayer() : nullptr;
		if (!LP || !Action) return;
		if (auto* Input = LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
		{
			Input->InjectInputForAction(Action, Value, {}, {});
		}
	}
}

float UTouchlineProbeSubsystem::FSeries::Mean() const
{
	if (Values.IsEmpty()) return 0.f;
	double Sum = 0.0;
	for (const float V : Values) Sum += V;
	return static_cast<float>(Sum / Values.Num());
}

float UTouchlineProbeSubsystem::FSeries::Percentile(float P) const
{
	if (Values.IsEmpty()) return 0.f;
	TArray<float> Sorted = Values;
	Sorted.Sort();
	return Sorted[FMath::Clamp(FMath::RoundToInt32(P * (Sorted.Num() - 1)), 0, Sorted.Num() - 1)];
}

float UTouchlineProbeSubsystem::FSeries::Max() const
{
	return Values.IsEmpty() ? 0.f : FMath::Max(Values);
}

bool UTouchlineProbeSubsystem::IsProbeRun()
{
	static const bool bProbe = !TouchlineProbe::ModeName().IsEmpty();
	return bProbe;
}

bool UTouchlineProbeSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	return IsProbeRun() && World && World->IsGameWorld() && Super::ShouldCreateSubsystem(Outer);
}

TStatId UTouchlineProbeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UTouchlineProbeSubsystem, STATGROUP_Tickables);
}

void UTouchlineProbeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);

	const FString Name = TouchlineProbe::ModeName();
	Mode = Name == TEXT("match") ? EMode::Match
		: Name == TEXT("control") ? EMode::Control
		: Name == TEXT("kicks") ? EMode::Kicks
		: Name == TEXT("visual") ? EMode::Visual
		: Name == TEXT("strips") ? EMode::Strips
		: Name == TEXT("camera") ? EMode::Camera
		: Name == TEXT("hud") ? EMode::Hud
		: Name == TEXT("movement") ? EMode::Movement
		: Name == TEXT("sound") ? EMode::Sound
		: Name == TEXT("keeper") ? EMode::Keeper
		: Name == TEXT("feel") ? EMode::Feel
		: Name == TEXT("tackles") ? EMode::Tackles
		: Name == TEXT("person") ? EMode::Person
		: Name == TEXT("penalties") ? EMode::Penalties
		: Name == TEXT("binds") ? EMode::Binds
		: Name == TEXT("switching") ? EMode::Switching
		: Name == TEXT("rules") ? EMode::Rules
		: Name == TEXT("passes") ? EMode::Passes : EMode::None;

	FParse::Value(FCommandLine::Get(), TEXT("TDSeconds="), Seconds);
	FParse::Value(FCommandLine::Get(), TEXT("TDSeed="), Seed);
	FParse::Value(FCommandLine::Get(), TEXT("TDFps="), FrameRate);
	FMath::RandInit(Seed); // before the players spawn, because each starts its animation at a random point
	if (!FParse::Value(FCommandLine::Get(), TEXT("TDOut="), OutPath))
	{
		OutPath = FPaths::ProjectSavedDir() / TEXT("Probe") / (Name + (Mode == EMode::Visual || Mode == EMode::Strips ? TEXT("") : TEXT(".json")));
	}

	// Same step every frame and no wall-clock waiting: runs are repeatable and faster than real time.
	FApp::SetBenchmarking(true);
	FApp::SetUseFixedTimeStep(true);
	FApp::SetFixedDeltaTime(Mode == EMode::Sound ? 1.0 / 30.0 : 1.0 / FrameRate); // the offline sound renderer only knows 30

	if (FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().RegisterInputPreProcessor(MakeShared<TouchlineProbe::FNoDevices>());
	}

	Report = MakeShared<FJsonObject>();
	Report->SetStringField(TEXT("mode"), Name);
	Report->SetNumberField(TEXT("seed"), Seed);
	WallStart = FPlatformTime::Seconds();
}

void UTouchlineProbeSubsystem::SetNumber(const TCHAR* Key, double Value) const
{
	Report->SetNumberField(Key, FMath::IsFinite(Value) ? FMath::RoundToDouble(Value * 10000.0) / 10000.0 : -1.0);
}

void UTouchlineProbeSubsystem::Isolate(AFootballerCharacter* Keep, AFootballerCharacter* AlsoKeep) const
{
	int32 Parked = 0;
	for (AFootballerCharacter* P : Game->GetPlayers())
	{
		if (!IsValid(P)) continue;
		const bool bActive = P == Keep || P == AlsoKeep;
		P->bSentOff = !bActive;
		P->SetActorHiddenInGame(!bActive);
		if (!bActive) P->SetActorLocation(FVector(-5000.f + 160.f * Parked++, -5200.f, 90.f));
	}
}

void UTouchlineProbeSubsystem::Finish()
{
	if (bFinished) return;
	bFinished = true;
	SetNumber(TEXT("sim_seconds"), Clock);
	SetNumber(TEXT("wall_seconds"), FPlatformTime::Seconds() - WallStart);
	SetNumber(TEXT("bad_numbers"), BadNumbers);

	FString Text;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Text);
	FJsonSerializer::Serialize(Report.ToSharedRef(), Writer);
	const FString File = Mode == EMode::Visual ? OutPath / TEXT("visual.json") : Mode == EMode::Hud ? OutPath / TEXT("hud.json") : Mode == EMode::Strips ? OutPath / TEXT("strips.json") : OutPath.EndsWith(TEXT(".json")) ? OutPath : OutPath / TEXT("report.json");
	const bool bSaved = FFileHelper::SaveStringToFile(Text, *File, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	UE_LOG(LogTemp, Display, TEXT("TDProbe finished: %s (%s)"), *File, bSaved ? TEXT("saved") : TEXT("SAVE FAILED"));
	FPlatformMisc::RequestExit(false);
}

void UTouchlineProbeSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (bFinished) return;

	if (!bStarted)
	{
		Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
		Controller = Cast<ATouchlinePlayerController>(GetWorld()->GetFirstPlayerController());
		Ball = Game ? Game->GetBall() : nullptr;
		if (!Game || !Ball || !Controller || Game->GetPlayers().Num() < 22)
		{
			if (++Frames > 600)
			{
				Report->SetStringField(TEXT("error"), TEXT("match did not start"));
				Finish();
			}
			return;
		}
		bStarted = true;
		Frames = 0;
		FMath::RandInit(Seed);
		FMath::SRandInit(Seed);
		Game->OnMatchEvent.AddDynamic(this, &UTouchlineProbeSubsystem::HandleMatchEvent);
		switch (Mode)
		{
		case EMode::Match:
			Game->StartDemoMatch(ECpuDifficulty::Normal, FMath::Max(60.f, Seconds + 30.f));
			// The game hardly uses random numbers, so other seeds nudge the players at kick-off to get a different
			// match. Seed 7 leaves them alone, which keeps it comparable with older runs.
			for (AFootballerCharacter* Player : Game->GetPlayers())
			{
				if (Seed != 7) Player->AddActorWorldOffset(60.f * FVector(FMath::SRand() - 0.5f, FMath::SRand() - 0.5f, 0.f));
			}
			break;
		case EMode::Control:
			Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
			BuildControlSteps();
			BeginControlPass(false);
			break;
		case EMode::Kicks:
			Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
			BuildKickCases();
			BeginKick(0);
			break;
		case EMode::Visual:
			Game->StartDemoMatch(ECpuDifficulty::Normal, 600.f);
			BuildShots();
			break;
		case EMode::Strips:
			Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
			BuildStrips();
			BeginStrip(0);
			break;
		case EMode::Camera:
			Game->StartCpuMatch(ECpuDifficulty::Normal, FMath::Max(60.f, Seconds + 30.f));
			break;
		case EMode::Hud:
			Game->GetBroadcastCamera()->Director.bInterrupts = true;
			break;
		case EMode::Sound:
			Game->StartDemoMatch(ECpuDifficulty::Normal, FMath::Max(60.f, Seconds));
			break;
		case EMode::Movement:
			Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
			BuildMovementActs();
			BeginMovementAct(0);
			break;
		case EMode::Keeper:
			Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
			BuildKeeperCases();
			BeginKeeperCase();
			break;
		case EMode::Feel:
			Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
			BuildFeelActs();
			BeginFeelAct();
			break;
		case EMode::Passes:
			Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
			BuildPassCases();
			BeginPassCase();
			break;
		case EMode::Tackles:
		case EMode::Person:
		case EMode::Penalties:
		case EMode::Binds:
		case EMode::Switching:
			break;
		case EMode::Rules:
			BuildRulesCases();
			break;
		default:
			Report->SetStringField(TEXT("error"), TEXT("unknown mode"));
			Finish();
			return;
		}
	}

	++Frames;
	if (Ball->GetActorLocation().ContainsNaN() || Ball->GetBallVelocity().ContainsNaN()
		|| Ball->GetActorLocation().Size() > 60000.0 || Ball->GetActorLocation().Z < -200.0)
	{
		++BadNumbers;
	}
	if (!GetWorld()->IsPaused()) Clock += DeltaTime;

	switch (Mode)
	{
	case EMode::Match: TickMatch(DeltaTime); break;
	case EMode::Control: TickControl(DeltaTime); break;
	case EMode::Kicks: TickKicks(DeltaTime); break;
	case EMode::Visual: TickVisual(DeltaTime); break;
	case EMode::Strips: TickStrips(DeltaTime); break;
	case EMode::Camera: TickCamera(DeltaTime); break;
	case EMode::Hud: TickHud(DeltaTime); break;
	case EMode::Sound: TickSound(DeltaTime); break;
	case EMode::Movement: TickMovement(DeltaTime); break;
	case EMode::Keeper: TickKeeper(DeltaTime); break;
	case EMode::Feel: TickFeel(DeltaTime); break;
	case EMode::Tackles: TickTackles(DeltaTime); break;
	case EMode::Person: TickPerson(DeltaTime); break;
	case EMode::Penalties: TickPenalties(DeltaTime); break;
	case EMode::Binds:
	case EMode::Switching: TickBinds(); break;
	case EMode::Rules: TickRules(DeltaTime); break;
	case EMode::Passes: TickPasses(DeltaTime); break;
	default: break;
	}
}

float UTouchlineProbeSubsystem::SampleFeet(const AFootballerCharacter* Player, const FVector& BallPos, float Dt)
{
	const USkeletalMeshComponent* Mesh = Player ? Player->GetMesh() : nullptr;
	if (!Mesh || !Mesh->GetSkeletalMeshAsset() || Dt <= 0.f) return -1.f;
	const FVector Toes[2] = { Mesh->GetBoneLocation(TEXT("ball_l")), Mesh->GetBoneLocation(TEXT("ball_r")) };
	const FVector Ankles[2] = { Mesh->GetBoneLocation(TEXT("foot_l")), Mesh->GetBoneLocation(TEXT("foot_r")) };
	float Gap = UE_BIG_NUMBER;
	for (int32 i = 0; i < 2; ++i)
	{
		if (bHaveToes)
		{
			const FVector Move = (Toes[i] - LastToe[i]) / Dt;
			FootSamples.Add({ static_cast<float>(Toes[i].Z), static_cast<float>(Move.Size2D()) });
			FootPeakSpeed = FMath::Max(FootPeakSpeed, static_cast<float>(Move.Size()));
		}
		LastToe[i] = Toes[i];
		// The boot reaches about 8 cm past the toe joint and is about 5 cm thick around the bones.
		const FVector Tip = Toes[i] + (Toes[i] - Ankles[i]).GetSafeNormal() * 8.f;
		Gap = FMath::Min(Gap, static_cast<float>(FMath::PointDistToSegment(BallPos, Ankles[i], Tip)));
	}
	bHaveToes = true;
	return FMath::Max(0.f, Gap - TouchlinePitch::BallRadiusCm - 5.f);
}

float UTouchlineProbeSubsystem::PlantedSlide(float BodySpeed) const
{
	if (FootSamples.Num() < 20 || BodySpeed < 60.f) return -1.f;
	FSeries Heights, Speeds;
	for (const FFootSample& F : FootSamples) Heights.Add(F.Height);
	const float Planted = Heights.Percentile(0.05f) + 2.5f;
	for (const FFootSample& F : FootSamples)
	{
		if (F.Height < Planted) Speeds.Add(F.Speed);
	}
	return Speeds.Mean() / BodySpeed;
}

// ---------------------------------------------------------------------------------------------
// Match: what a spectator would notice about the ball over a stretch of CPU v CPU play.
// ---------------------------------------------------------------------------------------------

void UTouchlineProbeSubsystem::HandleMatchEvent(FName EventName, FString DetailText)
{
	const bool bKeepDetail = EventName == TEXT("Restart") || EventName == TEXT("Whistle") || EventName == TEXT("Save") || EventName == TEXT("Tackle");
	if (Mode == EMode::Sound) SoundTrace += FString::Printf(TEXT("%.3f,%s,%s\n"), Clock, *EventName.ToString(), *DetailText);
	if (Mode == EMode::Match) NoteBallPlay(EventName);
	if (Mode == EMode::Person && EventName == TEXT("Kick")) NotePersonStrike();
	++EventCounts.FindOrAdd(bKeepDetail ? EventName.ToString() + TEXT(": ") + DetailText : EventName.ToString());
	WatchTouch(EventName);
}

void UTouchlineProbeSubsystem::TickMatch(float Dt)
{
	const FVector Pos = Ball->GetActorLocation();
	const FVector Vel = Ball->GetBallVelocity();
	const AFootballerCharacter* BallOwner = Ball->OwnerPlayer;
	const bool bPlaying = Game->Phase == EMatchPhase::Playing;

	if (Clock >= Seconds || Game->Phase == EMatchPhase::Ended)
	{
		ReportCamera();
		ReportFootball();
		ReportFeel();
		ReportMatch();
		return;
	}
	SampleCamera(Dt);
	TickFootball(Dt);

	auto EndFlight = [this, &Pos]()
	{
		if (!bInFlight) return;
		bInFlight = false;
		const float Carry = FVector::Dist2D(FlightStart, Pos) / 100.f;
		CarryDistances.Add(Carry);
		Apexes.Add(FlightApex / 100.f);
		LongFlights += Carry > 55.f;
	};

	if (!bPlaying)
	{
		TotalDead += Dt;
		EndFlight();
		PendingPassTeam = -1;
		bSkipJumpCheck = true;
		LastBallPos = Pos;
		LastBallVel = Vel;
		LastOwnerTeam = -1;
		LastPhase = Game->Phase;
		return;
	}

	WatchPlans(Dt);
	WatchLooseBall(Dt);

	// A ball that covers more ground than its speed allows has been teleported.
	const float Moved = FVector::Dist(Pos, LastBallPos);
	const float Allowed = FMath::Max(Vel.Size(), LastBallVel.Size()) * Dt * 1.3f + 45.f;
	const bool bJumped = !bSkipJumpCheck && Moved > Allowed;
	if (bJumped)
	{
		++Teleports;
		EndFlight();
	}

	const int32 OwnerTeam = BallOwner ? TouchlinePitch::TeamIndex(BallOwner->Team) : -1;
	const bool bWasOwned = LastOwnerTeam >= 0;
	const FVector Change = Vel - LastBallVel;

	if (!BallOwner)
	{
		TotalLoose += Dt;
		LooseTime += Dt;
		if (bWasOwned || (Change.Size() > 450.f && Vel.Size() > 700.f && Vel.Size() > LastBallVel.Size() + 250.f))
		{
			EndFlight();
			bInFlight = true;
			FlightStart = Pos;
			FlightApex = 0.f;
			const float Speed = Vel.Size() / 100.f;
			LaunchSpeeds.Add(Speed);
			if (Ball->bIsActiveShot) ShotSpeeds.Add(Speed);
			else if (Ball->bHasActivePass && Ball->bPassIsLob) LobSpeeds.Add(Speed);
			else if (Ball->bHasActivePass) PassSpeeds.Add(Speed);
			if (Ball->bHasActivePass && bWasOwned)
			{
				++PassAttempts;
				PendingPassTeam = LastOwnerTeam;
				PendingPasser = Ball->LastTouchPlayer ? Ball->LastTouchPlayer->PlayerId : -1;
				PassLengths.Add(FVector::Dist2D(Pos, Ball->PassTargetLocation) / 100.f);
			}
		}
		FlightApex = FMath::Max(FlightApex, Ball->GetBallHeightAboveTurf());

		const float Height = Ball->GetBallHeightAboveTurf();
		if (Height > 30.f && Vel.Size2D() > 500.f && Change.Size() < 120.f && !bJumped && Dt > 0.f)
		{
			const FVector2D Dir = TouchlineProbe::Flat(Vel).GetSafeNormal();
			const float Side = FMath::Abs(Dir.X * Change.Y - Dir.Y * Change.X) / Dt;
			MaxCurlG = FMath::Max(MaxCurlG, Side / TouchlineProbe::G);
		}
		if (!bJumped) MaxBallSpeed = FMath::Max(MaxBallSpeed, Vel.Size() / 100.f);
		if (bInFlight && Vel.Size() < 60.f) EndFlight();
	}
	else
	{
		TotalOwned += Dt;
		if (!bWasOwned)
		{
			EndFlight();
			if (LooseTime > 0.f) LooseDurations.Add(LooseTime);
			LooseTime = 0.f;
			if (PendingPassTeam >= 0 && BallOwner->PlayerId != PendingPasser)
			{
				PassCompleted += OwnerTeam == PendingPassTeam;
				Turnovers += OwnerTeam != PendingPassTeam;
				PendingPassTeam = -1;
			}
		}
		if (BallOwner->GetVelocity().Size2D() > 200.f)
		{
			const float Gap = FVector::Dist2D(Pos, BallOwner->GetActorLocation());
			if (DribbleGap.Values.Num() > 1)
			{
				// One touch = the ball runs away from the feet, then is caught up with again.
				const float Previous = DribbleGap.Values.Last();
				if (Gap > Previous + 4.f && FlightTime <= 0.f) { ++Touches; FlightTime = 0.12f; }
			}
			DribbleGap.Add(Gap);
		}
	}
	FlightTime = FMath::Max(0.f, FlightTime - Dt);

	if (Frames % 10 == 0)
	{
		float Fastest = 0.f;
		for (const AFootballerCharacter* P : Game->GetPlayers())
		{
			if (IsValid(P) && !P->bSentOff) Fastest = FMath::Max(Fastest, P->GetVelocity().Size2D());
		}
		PlayerTopSpeed.Add(Fastest / 100.f);
	}

	bSkipJumpCheck = false;
	LastBallPos = Pos;
	LastBallVel = Vel;
	LastOwnerTeam = OwnerTeam;
	LastPhase = Game->Phase;
}

void UTouchlineProbeSubsystem::ReportMatch()
{
	const float Minutes = FMath::Max(0.1f, static_cast<float>(Clock) / 60.f);
	SetNumber(TEXT("launches"), LaunchSpeeds.Values.Num());
	SetNumber(TEXT("launch_speed_p50"), LaunchSpeeds.Percentile(0.5f));
	SetNumber(TEXT("launch_speed_p95"), LaunchSpeeds.Percentile(0.95f));
	SetNumber(TEXT("launch_speed_max"), LaunchSpeeds.Max());
	SetNumber(TEXT("pass_speed_mean"), PassSpeeds.Mean());
	SetNumber(TEXT("lob_speed_max"), LobSpeeds.Max());
	SetNumber(TEXT("shot_speed_max"), ShotSpeeds.Max());
	SetNumber(TEXT("ball_speed_max"), MaxBallSpeed);
	SetNumber(TEXT("carry_p95"), CarryDistances.Percentile(0.95f));
	SetNumber(TEXT("carry_max"), CarryDistances.Max());
	SetNumber(TEXT("cross_field_flights"), LongFlights);
	SetNumber(TEXT("apex_max"), Apexes.Max());
	SetNumber(TEXT("curl_g_max"), MaxCurlG);
	SetNumber(TEXT("teleports_per_min"), Teleports / Minutes);
	SetNumber(TEXT("passes_per_min"), PassAttempts / Minutes);
	SetNumber(TEXT("pass_completion"), PassAttempts ? static_cast<float>(PassCompleted) / PassAttempts : 0.f);
	SetNumber(TEXT("pass_length_mean"), PassLengths.Mean());
	SetNumber(TEXT("turnovers_per_min"), Turnovers / Minutes);
	SetNumber(TEXT("dribble_gap_p50"), DribbleGap.Percentile(0.5f));
	SetNumber(TEXT("dribble_gap_p95"), DribbleGap.Percentile(0.95f));
	SetNumber(TEXT("dribble_gap_spread"), DribbleGap.Percentile(0.9f) - DribbleGap.Percentile(0.1f));
	SetNumber(TEXT("dribble_touches_per_s"), TotalOwned > 0.f ? Touches / TotalOwned : 0.f);
	SetNumber(TEXT("loose_fraction"), TotalLoose / FMath::Max(1.f, TotalLoose + TotalOwned));
	SetNumber(TEXT("loose_mean"), LooseDurations.Mean());
	SetNumber(TEXT("dead_fraction"), TotalDead / FMath::Max(1.f, static_cast<float>(Clock)));
	SetNumber(TEXT("player_speed_max"), PlayerTopSpeed.Max());
	SetNumber(TEXT("goals"), Game->CoralScore + Game->SkyScore);
	SetNumber(TEXT("shots"), Game->Stats.Coral.Shots + Game->Stats.Sky.Shots);
	SetNumber(TEXT("on_target"), Game->Stats.Coral.OnTarget + Game->Stats.Sky.OnTarget);
	SetNumber(TEXT("tackles"), Game->Stats.Coral.Tackles + Game->Stats.Sky.Tackles);
	SetNumber(TEXT("fouls"), Game->Stats.Coral.Fouls + Game->Stats.Sky.Fouls);

	const TSharedRef<FJsonObject> Events = MakeShared<FJsonObject>();
	for (const TPair<FString, int32>& Pair : EventCounts) Events->SetNumberField(Pair.Key, Pair.Value);
	Report->SetObjectField(TEXT("events"), Events);
	Finish();
}

// ---------------------------------------------------------------------------------------------
// Control: the same stick script with and without the ball.
// ---------------------------------------------------------------------------------------------

void UTouchlineProbeSubsystem::BuildControlSteps()
{
	auto Add = [this](const TCHAR* Name, FVector2D Stick, bool bSprint, float Duration, bool bStop, bool bTurn)
	{
		FControlStep Step;
		Step.Name = Name;
		Step.Stick = Stick;
		Step.bSprint = bSprint;
		Step.Duration = Duration;
		Step.bMeasureStop = bStop;
		Step.bMeasureTurn = bTurn;
		Steps.Add(Step);
	};
	const float D = 0.70710678f;
	Add(TEXT("idle"), FVector2D(0, 0), false, 0.5f, false, false);
	Add(TEXT("jog_start"), FVector2D(1, 0), false, 1.4f, false, false);
	Add(TEXT("jog_turn180"), FVector2D(-1, 0), false, 1.4f, false, true);
	Add(TEXT("jog_turn90"), FVector2D(0, 1), false, 1.2f, false, true);
	Add(TEXT("jog_stop"), FVector2D(0, 0), false, 1.0f, true, false);
	Add(TEXT("sprint_start"), FVector2D(1, 0), true, 2.4f, false, false);
	Add(TEXT("sprint_turn45"), FVector2D(D, -D), true, 1.0f, false, true);
	Add(TEXT("sprint_turn90"), FVector2D(-D, -D), true, 1.5f, false, true);
	Add(TEXT("sprint_turn180"), FVector2D(D, D), true, 1.9f, false, true);
	Add(TEXT("sprint_stop"), FVector2D(0, 0), false, 1.3f, true, false);
	Add(TEXT("half_stick"), FVector2D(0.5, 0), false, 1.2f, false, false);
	for (int32 i = 0; i < 6; ++i)
	{
		Add(*FString::Printf(TEXT("zigzag%d"), i), FVector2D(D, i % 2 ? -D : D), false, 0.45f, false, true);
	}
}

void UTouchlineProbeSubsystem::BeginControlPass(bool bWithBall)
{
	bControlWithBall = bWithBall;
	AFootballerCharacter* Player = Game->GetPlayers()[7];
	Isolate(Player);
	Player->ResetForRestart(FVector(-2600.f, 0.f, 0.f), FVector::ForwardVector);
	Player->Stamina = 1.f;
	Player->bExhausted = false;
	Game->ProbeSetup(Player, FVector(-2540.f, 0.f, 0.f));
	if (!bWithBall) Ball->ResetBallAt(FVector(4900.f, 3100.f, 0.f));
	ControlGap.Values.Reset();
	ControlLostTime = ControlOwnedTime = ControlMaxAccel = 0.f;
	ControlTouches = 0;
	ControlLastVel = FVector::ZeroVector;
	BeginStep(0);
}

void UTouchlineProbeSubsystem::BeginStep(int32 Index)
{
	const AFootballerCharacter* Player = Game->GetPlayers()[7];
	StepIndex = Index;
	StepTime = 0.f;
	StepStartPos = Player->GetActorLocation();
	StepStartSpeed = Player->GetVelocity().Size2D();
	StepStartDir = StepStartSpeed > 40.f ? TouchlineProbe::Flat(Player->GetVelocity()).GetSafeNormal() : TouchlineProbe::Flat(Player->GetActorForwardVector());
	StepPeakSpeed = 0.f;
	StepResponse = StepReach90 = StepTurnTime = StepFacingTime = StepStopTime = -1.f;
	StepOvershoot = 0.f;
	StepSpeedTrace.Values.Reset();
	FootSamples.Reset();
	bHaveToes = false;
}

void UTouchlineProbeSubsystem::EndStep()
{
	const FControlStep& Step = Steps[StepIndex];
	const FString Key = (bControlWithBall ? TEXT("ball_") : TEXT("free_")) + Step.Name;
	const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
	auto Put = [&Row](const TCHAR* Name, double V) { Row->SetNumberField(Name, FMath::RoundToDouble(V * 1000.0) / 1000.0); };

	// Time to 90% of the speed actually reached in this step.
	const TArray<float>& Trace = StepSpeedTrace.Values;
	for (int32 i = 0; i < Trace.Num(); ++i)
	{
		if (Trace[i] >= StepPeakSpeed * 0.9f) { StepReach90 = (i + 1) / FrameRate; break; }
	}
	Put(TEXT("response"), StepResponse);
	Put(TEXT("peak"), StepPeakSpeed / 100.f);
	Put(TEXT("mean"), StepSpeedTrace.Mean() / 100.f);
	Put(TEXT("min"), Trace.IsEmpty() ? 0.f : FMath::Min(Trace) / 100.f);
	Put(TEXT("end"), Trace.IsEmpty() ? 0.f : Trace.Last() / 100.f);
	Put(TEXT("t90"), StepReach90);
	Put(TEXT("distance"), FVector::Dist2D(StepStartPos, Game->GetPlayers()[7]->GetActorLocation()) / 100.f);
	if (Step.bMeasureTurn)
	{
		Put(TEXT("turn_time"), StepTurnTime);
		Put(TEXT("face_time"), StepFacingTime);
		Put(TEXT("overshoot"), StepOvershoot / 100.f);
	}
	if (Step.bMeasureStop) Put(TEXT("stop_time"), StepStopTime);
	Put(TEXT("foot_slide"), PlantedSlide(StepSpeedTrace.Mean()));
	Report->SetObjectField(Key, Row);
}

void UTouchlineProbeSubsystem::TickControl(float Dt)
{
	AFootballerCharacter* Player = Game->GetPlayers()[7];
	Player->Stamina = 1.f;
	Player->bExhausted = false;

	const FVector Vel = Player->GetVelocity();
	const float Speed = Vel.Size2D();
	if (StepTime > 0.f)
	{
		const FControlStep& Step = Steps[StepIndex];
		const FVector2D Want = Step.Stick.GetSafeNormal();
		StepSpeedTrace.Add(Speed);
		StepPeakSpeed = FMath::Max(StepPeakSpeed, Speed);
		ControlMaxAccel = FMath::Max(ControlMaxAccel, (Vel - ControlLastVel).Size2D() / FMath::Max(Dt, 0.001f) / 100.f);

		const FVector2D Before = StepStartDir * StepStartSpeed;
		const FVector2D Delta = TouchlineProbe::Flat(Vel) - Before;
		if (StepResponse < 0.f && Delta.Size() > 45.f) StepResponse = StepTime;
		if (Step.bMeasureTurn)
		{
			if (StepTurnTime < 0.f && Speed > 90.f && TouchlineProbe::AngleDeg(TouchlineProbe::Flat(Vel), Want) < 15.f) StepTurnTime = StepTime;
			if (StepFacingTime < 0.f && TouchlineProbe::AngleDeg(TouchlineProbe::Flat(Player->GetActorForwardVector()), Want) < 15.f) StepFacingTime = StepTime;
			StepOvershoot = FMath::Max(StepOvershoot, static_cast<float>(FVector2D::DotProduct(TouchlineProbe::Flat(Player->GetActorLocation() - StepStartPos), StepStartDir)));
		}
		if (Step.bMeasureStop && StepStopTime < 0.f && Speed < 30.f) StepStopTime = StepTime;

		const FVector BallVel = Ball->GetBallVelocity();
		const float FootGap = SampleFeet(Player, LastTouchBallPos, Dt);
		if (bControlWithBall && FootGap >= 0.f && (BallVel - LastTouchBallVel).Size2D() > 60.f && (LastTouchBallPos - Player->GetActorLocation()).Size2D() < 400.f)
		{
			TouchFootGap.Add(FootGap); // the ball changed pace: a boot should have been there
		}
		LastTouchBallPos = Ball->GetActorLocation();
		LastTouchBallVel = BallVel;

		if (bControlWithBall)
		{
			const bool bMine = Ball->OwnerPlayer == Player;
			(bMine ? ControlOwnedTime : ControlLostTime) += Dt;
			if (bMine && Speed > 200.f)
			{
				const float Gap = FVector::Dist2D(Ball->GetActorLocation(), Player->GetActorLocation());
				if (!ControlGap.Values.IsEmpty() && Gap > ControlGap.Values.Last() + 3.f && FlightTime <= 0.f)
				{
					++ControlTouches;
					FlightTime = 0.12f;
				}
				ControlGap.Add(Gap);
			}
			FlightTime = FMath::Max(0.f, FlightTime - Dt);
		}
	}
	ControlLastVel = Vel;

	if (StepTime >= Steps[StepIndex].Duration)
	{
		EndStep();
		if (StepIndex + 1 < Steps.Num())
		{
			BeginStep(StepIndex + 1);
		}
		else
		{
			SetNumber(bControlWithBall ? TEXT("ball_max_accel") : TEXT("free_max_accel"), ControlMaxAccel);
			if (!bControlWithBall)
			{
				BeginControlPass(true);
			}
			else
			{
				SetNumber(TEXT("ball_gap_p10"), ControlGap.Percentile(0.1f));
				SetNumber(TEXT("ball_gap_p50"), ControlGap.Percentile(0.5f));
				SetNumber(TEXT("ball_gap_p90"), ControlGap.Percentile(0.9f));
				SetNumber(TEXT("ball_gap_max"), ControlGap.Max());
				SetNumber(TEXT("ball_lost_fraction"), ControlLostTime / FMath::Max(0.1f, ControlLostTime + ControlOwnedTime));
				SetNumber(TEXT("ball_touches_per_s"), ControlTouches / FMath::Max(0.1f, ControlOwnedTime));
				SetNumber(TEXT("touch_foot_gap"), TouchFootGap.Values.IsEmpty() ? -1.f : TouchFootGap.Percentile(0.5f));
				SetNumber(TEXT("touch_foot_gap_p90"), TouchFootGap.Values.IsEmpty() ? -1.f : TouchFootGap.Percentile(0.9f));
				Finish();
				return;
			}
		}
	}

	const FControlStep& Step = Steps[StepIndex];
	// World +Y is towards the camera, so stick-up is world -Y.
	TouchlineProbe::Inject(Controller, Controller->MoveAction, FInputActionValue(FVector2D(Step.Stick.X, -Step.Stick.Y)));
	if (Step.bSprint) TouchlineProbe::Inject(Controller, Controller->SprintAction, FInputActionValue(true));
	StepTime += Dt;
}

// ---------------------------------------------------------------------------------------------
// Kicks: one ball struck at a time, nobody else involved.
// ---------------------------------------------------------------------------------------------

void UTouchlineProbeSubsystem::BuildKickCases()
{
	auto Add = [this](const TCHAR* Name, EKickKind Kind, float Distance, float Power, float Lateral = 0.f, bool bFinesse = false, float ReceiverAngle = 0.f)
	{
		FKickCase Case;
		Case.Name = Name;
		Case.Kind = Kind;
		Case.DistanceM = Distance;
		Case.Power = Power;
		Case.LateralM = Lateral;
		Case.bFinesse = bFinesse;
		Case.ReceiverAngleDeg = ReceiverAngle;
		KickCases.Add(Case);
	};
	Add(TEXT("pass_08m"), EKickKind::Pass, 8.f, 0.35f);
	Add(TEXT("pass_15m"), EKickKind::Pass, 15.f, 0.5f);
	Add(TEXT("pass_25m"), EKickKind::Pass, 25.f, 0.7f);
	Add(TEXT("pass_35m"), EKickKind::Pass, 35.f, 0.95f);
	Add(TEXT("through_20m"), EKickKind::Through, 20.f, 0.55f);
	Add(TEXT("through_30m"), EKickKind::Through, 30.f, 0.8f);
	Add(TEXT("lob_20m"), EKickKind::Lob, 20.f, 0.45f);
	Add(TEXT("lob_35m"), EKickKind::Lob, 35.f, 0.65f);
	Add(TEXT("lob_50m"), EKickKind::Lob, 50.f, 0.9f);
	Add(TEXT("lob_68m"), EKickKind::Lob, 68.f, 1.f);
	Add(TEXT("shot_16m_p50"), EKickKind::Shoot, 16.f, 0.5f);
	Add(TEXT("shot_16m_p100"), EKickKind::Shoot, 16.f, 0.98f);
	Add(TEXT("shot_25m_p50"), EKickKind::Shoot, 25.f, 0.5f);
	Add(TEXT("shot_25m_p75"), EKickKind::Shoot, 25.f, 0.75f);
	Add(TEXT("shot_25m_p100"), EKickKind::Shoot, 25.f, 0.98f);
	Add(TEXT("shot_35m_p75"), EKickKind::Shoot, 35.f, 0.75f);
	Add(TEXT("shot_60m_p75"), EKickKind::Shoot, 60.f, 0.75f);
	Add(TEXT("shot_90m_p75"), EKickKind::Shoot, 90.f, 0.75f);
	Add(TEXT("shot_90m_p100"), EKickKind::Shoot, 90.f, 0.98f);
	Add(TEXT("finesse_20m"), EKickKind::Shoot, 20.f, 0.6f, 8.f, true);
	Add(TEXT("finesse_24m"), EKickKind::Shoot, 24.f, 0.7f, -9.f, true);
	Add(TEXT("pass_aimed_away"), EKickKind::Pass, 15.f, 0.5f, 0.f, false, 100.f);
	Add(TEXT("lob_aimed_away"), EKickKind::Lob, 25.f, 0.6f, 0.f, false, 100.f);
}

void UTouchlineProbeSubsystem::BeginKick(int32 Index)
{
	KickIndex = Index;
	KickTime = 0.f;
	bKickRequested = bKickReleased = bKickLanded = bKickReachedGoalLine = false;
	KickLatency = KickApex = KickCarry = KickMaxLateral = KickArrivalSpeed = KickCurlG = KickGoalLineSpeed = 0.f;
	KickArrival = -1.f;
	KickMissCm = 1.e6f;
	KickDragSum = 0.f;
	KickDragSamples = 0;
	KickFootGap = LastFootGap = -1.f;
	KickFootSpeed = FootPeakSpeed = 0.f;
	bHaveToes = false;

	const FKickCase& Case = KickCases[Index];
	AFootballerCharacter* Kicker = Game->GetPlayers()[9];
	const bool bShot = Case.Kind == EKickKind::Shoot;
	AFootballerCharacter* Receiver = bShot ? nullptr : Game->GetPlayers()[8].Get();
	Isolate(Kicker, Receiver);

	const FVector Spot = bShot
		? FVector(TouchlinePitch::HalfLengthCm - Case.DistanceM * 100.f, Case.LateralM * 100.f, 0.f)
		: FVector(-Case.DistanceM * 50.f, 0.f, 0.f);
	Kicker->ResetForRestart(Spot, FVector::ForwardVector);
	Kicker->Stamina = 1.f;
	if (Receiver)
	{
		const FVector Offset = FVector::ForwardVector.RotateAngleAxis(Case.ReceiverAngleDeg, FVector::UpVector) * Case.DistanceM * 100.f;
		Receiver->ResetForRestart(Spot + Offset, -Offset.GetSafeNormal());
	}
	KickTarget = Receiver;
	Game->ProbeSetup(Kicker, Spot + FVector(50.f, 0.f, 0.f));
	Kicker->ActionCooldown = Kicker->ControlSettlingTime = 0.f;
}

void UTouchlineProbeSubsystem::EndKick()
{
	const FKickCase& Case = KickCases[KickIndex];
	const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
	auto Put = [&Row](const TCHAR* Name, double V) { Row->SetNumberField(Name, FMath::RoundToDouble(V * 1000.0) / 1000.0); };
	Row->SetStringField(TEXT("name"), Case.Name);
	Row->SetBoolField(TEXT("released"), bKickReleased);
	Put(TEXT("distance"), Case.DistanceM);
	Put(TEXT("power"), Case.Power);
	Put(TEXT("latency"), KickLatency);
	Put(TEXT("foot_gap"), KickFootGap);
	Put(TEXT("foot_speed"), KickFootSpeed / 100.f);
	Put(TEXT("launch_speed"), KickLaunch.Size() / 100.f);
	Put(TEXT("launch_angle"), FMath::RadiansToDegrees(FMath::Atan2(KickLaunch.Z, KickLaunch.Size2D())));
	Put(TEXT("apex"), KickApex / 100.f);
	Put(TEXT("carry"), KickCarry / 100.f);
	Put(TEXT("travel"), FVector::Dist2D(KickOrigin, KickLast) / 100.f);
	Put(TEXT("curl_offset"), KickMaxLateral / 100.f);
	Put(TEXT("curl_g"), KickCurlG);
	Put(TEXT("aim_error"), bKickReleased ? TouchlineProbe::AngleDeg(TouchlineProbe::Flat(KickLaunch), FVector2D(1, 0)) : 180.f);
	Put(TEXT("air_drag"), KickDragSamples ? KickDragSum / KickDragSamples / 100.f : -1.f);
	Put(TEXT("time"), KickArrival);
	Put(TEXT("arrival_speed"), KickArrivalSpeed / 100.f);
	Put(TEXT("miss"), KickMissCm > 1.e5f ? -1.f : KickMissCm / 100.f);
	Row->SetBoolField(TEXT("reached_goal_line"), bKickReachedGoalLine);
	Put(TEXT("goal_line_speed"), KickGoalLineSpeed / 100.f);
	Report->SetObjectField(Case.Name, Row);

	if (KickIndex + 1 < KickCases.Num())
	{
		BeginKick(KickIndex + 1);
	}
	else
	{
		BuildFeedCases();
		BeginFeed(0);
	}
}

void UTouchlineProbeSubsystem::BuildFeedCases()
{
	auto Add = [this](const TCHAR* Name, float Speed, float Height, bool bOpponent, bool bRunning = false)
	{
		FFeedCase Case;
		Case.Name = Name;
		Case.SpeedCm = Speed;
		Case.HeightCm = Height;
		Case.bOpponent = bOpponent;
		Case.bRunning = bRunning;
		FeedCases.Add(Case);
	};
	Add(TEXT("feed_soft"), 700.f, 0.f, false);
	Add(TEXT("feed_firm"), 1300.f, 0.f, false);
	Add(TEXT("feed_hard"), 2300.f, 0.f, false);
	Add(TEXT("feed_running"), 1300.f, 0.f, false, true);
	Add(TEXT("feed_chest"), 1200.f, 130.f, false);
	Add(TEXT("feed_overhead"), 1300.f, 225.f, false);
	Add(TEXT("feed_block"), 2300.f, 40.f, true);
}

void UTouchlineProbeSubsystem::BeginFeed(int32 Index)
{
	FeedIndex = Index;
	FeedTime = 0.f;
	FeedContactTime = FeedSettle = -1.f;
	FeedContactGap = FeedContactHeight = FeedSpeedBefore = FeedSpeedAfter = FeedMaxAway = 0.f;
	bFeedPassedThrough = false;

	const FFeedCase& Case = FeedCases[Index];
	AFootballerCharacter* Receiver = Game->GetPlayers()[Case.bOpponent ? 18 : 8];
	Isolate(Receiver);
	Receiver->ResetForRestart(FVector(600.f, 0.f, 0.f), -FVector::ForwardVector);
	Game->ProbeSetup(Receiver, FVector(-500.f, 0.f, 0.f));

	// Aim so the ball is at HeightCm when it gets to the player, 11 m away.
	const float Flight = 1100.f / Case.SpeedCm;
	const float Rise = Case.HeightCm > 0.f ? (Case.HeightCm + 0.5f * TouchlineProbe::G * Flight * Flight) / Flight : 0.f;
	Ball->ReleaseForKick(FVector(-500.f, 0.f, TouchlinePitch::BallRadiusCm), FVector(Case.SpeedCm, 0.f, Rise), FVector::ZeroVector, false, false, nullptr, 0.05f);
	Ball->LastTouchPlayer = nullptr;
	Ball->LastTouchTeam = Case.bOpponent ? ETouchlineTeam::Coral : ETouchlineTeam::Coral;
	KickLast = Ball->GetActorLocation();
	LastBallVel = FVector(Case.SpeedCm, 0.f, Rise);
}

void UTouchlineProbeSubsystem::EndFeed()
{
	const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
	auto Put = [&Row](const TCHAR* Name, double V) { Row->SetNumberField(Name, FMath::RoundToDouble(V * 1000.0) / 1000.0); };
	Put(TEXT("contact_time"), FeedContactTime);
	Put(TEXT("contact_gap"), FeedContactTime < 0.f ? -1.f : FeedContactGap);
	Put(TEXT("contact_height"), FeedContactTime < 0.f ? -1.f : FeedContactHeight);
	Put(TEXT("speed_before"), FeedSpeedBefore / 100.f);
	Put(TEXT("speed_after"), FeedSpeedAfter / 100.f);
	Put(TEXT("max_away"), FeedMaxAway / 100.f);
	Put(TEXT("settle"), FeedSettle);
	Row->SetBoolField(TEXT("passed_through"), bFeedPassedThrough);
	Report->SetObjectField(FeedCases[FeedIndex].Name, Row);
	if (FeedIndex + 1 < FeedCases.Num()) BeginFeed(FeedIndex + 1);
	else Finish();
}

void UTouchlineProbeSubsystem::TickFeeds(float Dt)
{
	const FFeedCase& Case = FeedCases[FeedIndex];
	const AFootballerCharacter* Receiver = Game->GetPlayers()[Case.bOpponent ? 18 : 8];
	const FVector Pos = Ball->GetActorLocation();
	const FVector Vel = Ball->GetBallVelocity();
	const float Gap = FVector::Dist2D(Pos, Receiver->GetActorLocation());
	FeedTime += Dt;

	if (Case.bRunning && !Case.bOpponent)
	{
		TouchlineProbe::Inject(Controller, Controller->MoveAction, FInputActionValue(FVector2D(-1.0, 0.0)));
	}

	if (FeedContactTime < 0.f)
	{
		// First sudden change of pace, or someone taking the ball, is the touch. Bounces are ignored.
		const FVector Change = Vel - LastBallVel;
		const bool bTaken = Ball->OwnerPlayer != nullptr;
		if (FeedTime > 0.1f && (bTaken || Change.Size2D() > 180.f) && Gap < 400.f)
		{
			FeedContactTime = FeedTime;
			FeedContactGap = FVector::Dist2D(KickLast, Receiver->GetActorLocation());
			FeedContactHeight = FMath::Max(0.f, static_cast<float>(KickLast.Z) - TouchlinePitch::BallRadiusCm);
			FeedSpeedBefore = LastBallVel.Size();
			FeedSpeedAfter = Vel.Size();
		}
		if (Pos.X > Receiver->GetActorLocation().X + 150.f) bFeedPassedThrough = true;
	}
	else
	{
		if (FeedTime - FeedContactTime < 0.7f) FeedMaxAway = FMath::Max(FeedMaxAway, Gap);
		if (FeedSettle < 0.f && Gap < 110.f && (Vel - Receiver->GetVelocity()).Size2D() < 160.f) FeedSettle = FeedTime - FeedContactTime;
	}
	KickLast = Pos;
	LastBallVel = Vel;

	if (FeedTime > 3.2f || (FeedContactTime >= 0.f && FeedTime - FeedContactTime > 1.4f)
		|| (bFeedPassedThrough && FeedContactTime < 0.f && Pos.X > Receiver->GetActorLocation().X + 700.f))
	{
		EndFeed();
	}
}

void UTouchlineProbeSubsystem::TickKicks(float Dt)
{
	if (FeedIndex >= 0)
	{
		TickFeeds(Dt);
		return;
	}

	const FKickCase& Case = KickCases[KickIndex];
	const AFootballerCharacter* Kicker = Game->GetPlayers()[9];
	KickTime += Dt;

	UInputAction* Action = Case.Kind == EKickKind::Shoot ? Controller->ShootAction
		: Case.Kind == EKickKind::Lob ? Controller->LobAction
		: Case.Kind == EKickKind::Through ? Controller->ThroughAction : Controller->PassAction;

	const FVector Pos = Ball->GetActorLocation();
	const FVector Vel = Ball->GetBallVelocity();

	if (!bKickReleased)
	{
		if (!bKickRequested) FootPeakSpeed = 0.f; // only the swing itself counts
		const float Gap = SampleFeet(Kicker, KickTime > Dt * 1.5f ? KickLast : Pos, Dt);
		KickLast = Pos;
		LastFootGap = Gap;
		// Hold the button until the meter shows the wanted power, exactly as a player would.
		if (KickTime > 0.3f && !bKickRequested)
		{
			if (Case.bFinesse) TouchlineProbe::Inject(Controller, Controller->JockeyFinesseAction, FInputActionValue(true));
			if (!Controller->bIsChargingKick || Controller->CurrentChargePower < Case.Power)
			{
				TouchlineProbe::Inject(Controller, Action, FInputActionValue(true));
			}
			else
			{
				bKickRequested = true;
				KickLatency = 0.f;
			}
		}
		else if (bKickRequested)
		{
			if (Case.bFinesse) TouchlineProbe::Inject(Controller, Controller->JockeyFinesseAction, FInputActionValue(true));
			KickLatency += Dt;
		}

		if (bKickRequested && Ball->OwnerPlayer != Kicker && Vel.Size() > 250.f)
		{
			bKickReleased = true;
			KickFootGap = LastFootGap;	// where the boot was against the ball it had not yet struck
			KickFootSpeed = FootPeakSpeed;
			KickOrigin = KickLast = Pos;
			KickLaunch = Vel;
			LastBallVel = Vel;
			KickTime = 0.f;
		}
		else if (KickTime > 4.f)
		{
			EndKick();
		}
		return;
	}

	// Follow the ball until someone has it, it leaves the pitch, or it stops.
	const FVector2D Dir = TouchlineProbe::Flat(KickLaunch).GetSafeNormal();
	const FVector2D Path = TouchlineProbe::Flat(Pos - KickOrigin);
	const bool bJumped = FVector::Dist(Pos, KickLast) > FMath::Max(Vel.Size(), LastBallVel.Size()) * Dt * 1.3f + 60.f;
	const bool bOwned = Ball->OwnerPlayer != nullptr;
	if (!bJumped && !bOwned)
	{
		const float Height = Ball->GetBallHeightAboveTurf();
		KickApex = FMath::Max(KickApex, Height);
		KickMaxLateral = FMath::Max(KickMaxLateral, static_cast<float>(FMath::Abs(Dir.X * Path.Y - Dir.Y * Path.X)));
		const FVector Change = Vel - LastBallVel;
		if (Height > 30.f && Change.Size() < 120.f && Vel.Size2D() > 400.f)
		{
			const FVector2D Now = TouchlineProbe::Flat(Vel).GetSafeNormal();
			KickCurlG = FMath::Max(KickCurlG, static_cast<float>(FMath::Abs(Now.X * Change.Y - Now.Y * Change.X)) / Dt / TouchlineProbe::G);
			if (Vel.Size() > 2300.f && Vel.Size() < 2900.f)
			{
				// Horizontal slowing at a normal shooting speed; gravity does not contribute.
				KickDragSum += (LastBallVel.Size2D() - Vel.Size2D()) / Dt;
				++KickDragSamples;
			}
		}
		if (!bKickLanded && KickApex > 25.f && Height < 6.f && KickTime > 0.1f)
		{
			bKickLanded = true;
			KickCarry = Path.Size();
		}
		if (const AFootballerCharacter* Target = KickTarget.Get())
		{
			const float Miss = FVector::Dist2D(Pos, Target->GetActorLocation());
			if (Miss < KickMissCm)
			{
				KickMissCm = Miss;
				KickArrival = KickTime;
				KickArrivalSpeed = Vel.Size();
			}
		}
		KickLast = Pos;
		LastBallVel = Vel;
	}

	const bool bGoalLine = Pos.X > TouchlinePitch::HalfLengthCm - 5.f && !bJumped;
	if (bGoalLine && !bKickReachedGoalLine)
	{
		bKickReachedGoalLine = true;
		KickGoalLineSpeed = Vel.Size();
		KickArrival = KickTime;
	}
	if (bGoalLine || bJumped || bOwned || KickTime > 7.f || Game->Phase != EMatchPhase::Playing || (KickTime > 0.3f && Vel.Size() < 40.f))
	{
		if (!bKickLanded) KickCarry = FVector::Dist2D(KickOrigin, KickLast);
		EndKick();
	}
}

// ---------------------------------------------------------------------------------------------
// Visual: fixed cameras on a frozen moment of a seeded match, plus frame cost in normal play.
// ---------------------------------------------------------------------------------------------

namespace
{
	enum EShotKind { ShotBroadcast, ShotWide, ShotPlayer, ShotPlayerBack, ShotGoal, ShotCrowd, ShotTurf, ShotKeeper, ShotDuel, ShotStadium, ShotPerf, ShotBowl, ShotSouth, ShotCheer, ShotFaces, ShotSquad };

	/** Which players stand in line for a picture of kind ShotFaces or ShotSquad, by the last digit of its name. */
	TPair<int32, int32> LineUp(int32 Kind, const FString& Name)
	{
		const int32 Group = Name.Right(1)[0] - '1', Each = Kind == ShotFaces ? 4 : 11;
		return { Group * Each, FMath::Min((Group + 1) * Each, 22) };
	}
}

void UTouchlineProbeSubsystem::BuildShots()
{
	auto Add = [this](const TCHAR* Name, float Time, int32 Kind, int32 Preset)
	{
		FShotSpec Shot;
		Shot.Name = Name;
		Shot.Time = Time;
		Shot.Kind = Kind;
		Shot.Preset = Preset;
		Shots.Add(Shot);
	};
	Add(TEXT("broadcast_night"), 6.0f, ShotBroadcast, 2);
	Add(TEXT("perf"), 6.5f, ShotPerf, 2);
	Add(TEXT("wide_night"), 8.0f, ShotWide, 2);
	Add(TEXT("player_night"), 9.0f, ShotPlayer, 2);
	Add(TEXT("back_night"), 9.6f, ShotPlayerBack, 2);
	Add(TEXT("turf_night"), 10.2f, ShotTurf, 2);
	Add(TEXT("goal_night"), 10.8f, ShotGoal, 2);
	Add(TEXT("crowd_night"), 11.0f, ShotCrowd, 2);
	Add(TEXT("duel_night"), 13.0f, ShotDuel, 2);
	Add(TEXT("keeper_night"), 13.4f, ShotKeeper, 2);
	Add(TEXT("stadium_night"), 13.8f, ShotStadium, 2);
	Add(TEXT("broadcast_day"), 15.0f, ShotBroadcast, 0);
	Add(TEXT("player_day"), 15.6f, ShotPlayer, 0);
	Add(TEXT("turf_day"), 16.0f, ShotTurf, 0);
	Add(TEXT("stadium_day"), 16.2f, ShotStadium, 0);
	Add(TEXT("wide_day"), 16.4f, ShotWide, 0);
	Add(TEXT("broadcast_dusk"), 18.0f, ShotBroadcast, 1);
	Add(TEXT("goal_dusk"), 18.4f, ShotGoal, 1);
	Add(TEXT("duel_dusk"), 18.8f, ShotDuel, 1);
	Add(TEXT("stadium_dusk"), 19.0f, ShotStadium, 1);
	Add(TEXT("wide_dusk"), 19.2f, ShotWide, 1);
	Add(TEXT("bowl_day"), 19.6f, ShotBowl, 0);
	Add(TEXT("bowl_night"), 21.0f, ShotBowl, 2);
	Add(TEXT("south_night"), 21.4f, ShotSouth, 2);
	Add(TEXT("cheer_night"), 23.0f, ShotCheer, 2);
	for (int32 i = 1; i <= 6; ++i) Add(*FString::Printf(TEXT("faces_%d"), i), 23.4f, ShotFaces, 0);
	for (int32 i = 1; i <= 2; ++i) Add(*FString::Printf(TEXT("squad_%d"), i), 24.5f, ShotSquad, 2);

	FString Filter;
	if (FParse::Value(FCommandLine::Get(), TEXT("TDShots="), Filter, false) && !Filter.IsEmpty())
	{
		TArray<FString> Names;
		Filter.ParseIntoArray(Names, TEXT(","));
		Shots.RemoveAll([&Names](const FShotSpec& S)
		{
			return !Names.ContainsByPredicate([&S](const FString& N) { return S.Name.StartsWith(N); });
		});
	}
}

void UTouchlineProbeSubsystem::AimShotCamera(const FShotSpec& Shot) const
{
	const AFootballerCharacter* Focus = Ball->OwnerPlayer;
	if (!Focus) Focus = Ball->LastTouchPlayer;
	if (!Focus || Focus->bSentOff) Focus = Game->GetPlayers()[9];
	const FVector BallPos = Ball->GetActorLocation();
	const FVector P = Focus->GetActorLocation();
	const FVector Fwd = Focus->GetActorForwardVector().GetSafeNormal2D();
	const FVector Right(-Fwd.Y, Fwd.X, 0.f);
	// Shoot towards the far (north) stand so the background is always the populated side.
	FVector From, To;
	float Fov = 35.f;
	switch (Shot.Kind)
	{
	case ShotPlayer:
		From = P + FMatchDirector::FindClearWay(*Game, Focus, (Fwd * 0.6f + FVector::YAxisVector).GetSafeNormal(), 480.f) * 480.f;
		From.Z = 150.f;
		To = FVector(P.X, P.Y, 95.f);
		Fov = 32.f;
		break;
	case ShotPlayerBack:
		From = P - Fwd * 380.f + Right * 90.f;
		From.Z = 170.f;
		To = FVector(P.X, P.Y, 105.f);
		Fov = 32.f;
		break;
	case ShotGoal:
	{
		const float Side = BallPos.X >= 0.f ? 1.f : -1.f;
		From = FVector(Side * (TouchlinePitch::HalfLengthCm - 1500.f), 900.f, 190.f);
		To = FVector(Side * (TouchlinePitch::HalfLengthCm + 150.f), -80.f, 170.f);
		Fov = 48.f;
		break;
	}
	case ShotCrowd:
		From = FVector(0.f, -2500.f, 420.f);
		To = FVector(350.f, -5200.f, 780.f);
		Fov = 34.f;
		break;
	case ShotTurf:
		From = FVector(BallPos.X - 150.f, BallPos.Y + 190.f, 42.f);
		To = FVector(BallPos.X + 10.f, BallPos.Y, 16.f);
		Fov = 45.f;
		break;
	case ShotKeeper:
	{
		const AFootballerCharacter* Keeper = Game->GetPlayers()[BallPos.X >= 0.f ? 11 : 0];
		const FVector K = Keeper->GetActorLocation();
		const float Side = K.X >= 0.f ? 1.f : -1.f;
		From = FVector(K.X - Side * 480.f, K.Y + 260.f, 150.f);
		To = FVector(K.X, K.Y, 100.f);
		Fov = 38.f;
		break;
	}
	case ShotDuel:
		From = BallPos + FVector(-250.f, 820.f, 0.f);
		From.Z = 210.f;
		To = FVector(BallPos.X, BallPos.Y, 80.f);
		Fov = 36.f;
		break;
	case ShotStadium:
		// Across the pitch to the far corner: floodlight, roofs and sky.
		From = FVector(-2600.f, 2600.f, 320.f);
		To = FVector(5200.f, -4000.f, 1700.f);
		Fov = 62.f;
		break;
	case ShotBowl: // from midfield into a corner: both tiers, roofs, a tower gap and the city
		From = FVector(-2200.f, 2300.f, 260.f);
		To = FVector(7000.f, -4600.f, 1250.f);
		Fov = 72.f;
		break;
	case ShotSouth: // the reverse angle, towards the stand the match cameras look over
		From = FVector(-1500.f, -2400.f, 220.f);
		To = FVector(900.f, 5500.f, 1150.f);
		Fov = 62.f;
		break;
	case ShotCheer:
		From = FVector(3300.f, 600.f, 260.f);
		To = FVector(7600.f, -300.f, 620.f);
		Fov = 34.f;
		break;
	case ShotFaces:
	case ShotSquad:
	{
		// Standing in line in midfield, half turned, with the ball at the lens for them to look at.
		const bool bFaces = Shot.Kind == ShotFaces;
		const TPair<int32, int32> Line = LineUp(Shot.Kind, Shot.Name);
		const float Apart = bFaces ? 52.f : 78.f, Middle = 0.5f * (Line.Key + Line.Value - 1);
		From = bFaces ? FVector(0.f, 620.f, 178.f) : FVector(0.f, 1150.f, 135.f);
		To = FVector(0.f, 0.f, bFaces ? 168.f : 88.f);
		Fov = bFaces ? 20.f : 43.f;
		for (int32 i = 0; i < 22; ++i)
		{
			AFootballerCharacter* Model = Game->GetPlayers()[i];
			const bool bShown = i >= Line.Key && i < Line.Value;
			Model->bSentOff = true;	// nobody tells him to run
			Model->SetHumanSelectedVisual(false);
			Model->SetActorHiddenInGame(!bShown);
			Model->ResetForRestart(bShown ? FVector((i - Middle) * Apart, 0.f, 0.f) : FVector(-5000.f + 160.f * i, -5200.f, 0.f), FVector((i % 2 ? 0.7f : -0.7f) * (bFaces ? 1.f : 0.f), 1.f, 0.f));
		}
		Ball->SetActorTickEnabled(false);
		Ball->SetActorLocation(From + FVector(0.f, 60.f, 0.f));
		break;
	}
	default:
		return;
	}
	ShotCamera->SetActorLocationAndRotation(From, (To - From).Rotation());
	UCameraComponent* Lens = ShotCamera->GetCameraComponent();
	Lens->SetFieldOfView(Fov);
	Lens->bConstrainAspectRatio = false;
	if (const ABroadcastCameraActor* Main = Game->GetBroadcastCamera())
	{
		Lens->PostProcessSettings = Main->CameraComponent->PostProcessSettings;
		Lens->PostProcessBlendWeight = Main->CameraComponent->PostProcessBlendWeight;
	}
	Lens->PostProcessSettings.bOverride_MotionBlurAmount = true;
	Lens->PostProcessSettings.MotionBlurAmount = 0.f;
}

void UTouchlineProbeSubsystem::TickVisual(float Dt)
{
	if (ShotIndex >= Shots.Num())
	{
		// Leave a few frames for the last file to be written.
		if (++ShotSettle > 12) Finish();
		return;
	}

	const FShotSpec& Shot = Shots[ShotIndex];
	if (!ShotCamera)
	{
		ShotCamera = GetWorld()->SpawnActor<ACameraActor>();
		// The cut to a frozen moment would otherwise be recorded as one enormous camera move.
		if (IConsoleVariable* Blur = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlurQuality"))) Blur->Set(0, ECVF_SetByCode);
	}

	// Change the light a second ahead so exposure and sky capture have moved on before the freeze.
	for (TActorIterator<ATouchlineAtmosphere> It(GetWorld()); It && Clock > Shot.Time - 1.f; ++It)
	{
		It->SetPreset(Shot.Preset);
	}
	if (Shot.Kind == ShotCheer && !bCheerStarted && Clock > Shot.Time - 1.4f)
	{
		bCheerStarted = true;
		Game->OnMatchEvent.Broadcast(TEXT("Goal"), FString()); // for the crowd only; the match plays on
	}
	if (ShotSettle < 0 && Clock < Shot.Time) return;

	if (Shot.Kind == ShotPerf)
	{
		// Frame cost with the real camera and everything moving.
		if (ShotSettle < 0) WallStart = FPlatformTime::Seconds();
		++ShotSettle;
		if (ShotSettle > 0) PlayerTopSpeed.Add(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
		if (ShotSettle >= 240)
		{
			SetNumber(TEXT("frame_ms"), (FPlatformTime::Seconds() - WallStart) * 1000.0 / ShotSettle);
			SetNumber(TEXT("gpu_ms_p50"), PlayerTopSpeed.Percentile(0.5f));
			SetNumber(TEXT("gpu_ms_p95"), PlayerTopSpeed.Percentile(0.95f));
			ShotSettle = -1;
			++ShotIndex;
		}
		return;
	}

	if (ShotSettle < 0)
	{
		ShotSettle = 0;
		UGameplayStatics::SetGamePaused(this, Shot.Kind != ShotFaces && Shot.Kind != ShotSquad);
		ABroadcastCameraActor* Main = Game->GetBroadcastCamera();
		if (Shot.Kind == ShotBroadcast || Shot.Kind == ShotWide)
		{
			Main->CameraMode = Shot.Kind == ShotWide ? ECameraViewMode::FullPitch : ECameraViewMode::Broadcast;
			Main->SnapToTargets();
			Controller->SetViewTarget(Main);
		}
		else
		{
			AimShotCamera(Shot);
			Controller->SetViewTarget(ShotCamera);
		}
		if (AHUD* Hud = Controller->GetHUD()) Hud->bShowHUD = Shot.Kind == ShotBroadcast;
		return;
	}

	++ShotSettle;
	if (Shot.Kind == ShotBowl && ShotSettle == 60)
	{
		// The most stadium one picture can hold.
		SetNumber(TEXT("bowl_gpu_ms"), FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles()));
	}
	constexpr int32 Settle = 70; // lets temporal anti-aliasing, Lumen and exposure converge on the still
	if (ShotSettle == Settle)
	{
		FScreenshotRequest::RequestScreenshot(OutPath / (Shot.Name + TEXT(".png")), false, false);
	}
	else if (ShotSettle >= Settle + 4)
	{
		ShotSettle = -1;
		++ShotIndex;
		Game->GetBroadcastCamera()->CameraMode = ECameraViewMode::Broadcast;
		Controller->SetViewTarget(Game->GetBroadcastCamera());
		UGameplayStatics::SetGamePaused(this, false);
	}
}

// ---------------------------------------------------------------------------------------------
// Strips: consecutive frames of one action from the side, to judge how the players move.
// ---------------------------------------------------------------------------------------------

void UTouchlineProbeSubsystem::BuildStrips()
{
	auto Add = [this](const TCHAR* Name, EStrip Kind, float First, int32 Every, int32 Count = 8)
	{
		FStripSpec Strip;
		Strip.Name = Name;
		Strip.Kind = Kind;
		Strip.First = First;
		Strip.Every = Every;
		Strip.Count = Count;
		Strips.Add(Strip);
	};
	Add(TEXT("run"), EStrip::Run, 1.3f, 5);
	Add(TEXT("sprint"), EStrip::Sprint, 1.8f, 4);
	Add(TEXT("turn"), EStrip::Turn, 1.15f, 5);
	Add(TEXT("stop"), EStrip::Stop, 1.15f, 5);
	Add(TEXT("dribble"), EStrip::Dribble, 1.2f, 6);
	Add(TEXT("pass"), EStrip::Pass, 0.45f, 4);
	Add(TEXT("shot"), EStrip::Shot, 0.40f, 5, 16);
	Add(TEXT("lob"), EStrip::Lob, 0.55f, 4);
	Add(TEXT("receive"), EStrip::Receive, 0.65f, 5);
	Add(TEXT("header"), EStrip::Header, 0.70f, 4);
	Add(TEXT("tackle"), EStrip::Tackle, 0.95f, 4);
	Add(TEXT("slide"), EStrip::Slide, 0.95f, 6);
	Add(TEXT("felled"), EStrip::Felled, 0.9f, 8, 12);
	Add(TEXT("keeper"), EStrip::Keeper, 1.0f, 5);
	Add(TEXT("shoulder"), EStrip::Shoulder, 0.6f, 6);
	Add(TEXT("throw_in"), EStrip::ThrowIn, 4.4f, 12, 16);	// waiting with the ball, and the throw
	Add(TEXT("card"), EStrip::Card, 0.25f, 22, 8);
	Add(TEXT("card_red"), EStrip::Card, 0.6f, 24, 16);	// a second yellow in the box

	FString Filter;
	if (FParse::Value(FCommandLine::Get(), TEXT("TDShots="), Filter, false) && !Filter.IsEmpty())
	{
		TArray<FString> Names;
		Filter.ParseIntoArray(Names, TEXT(","));
		Strips.RemoveAll([&Names](const FStripSpec& S) { return !Names.Contains(S.Name); });
	}
}

void UTouchlineProbeSubsystem::BeginStrip(int32 Index)
{
	StripIndex = Index;
	StripTick = 0;
	bStripKicked = false;
	if (!Strips.IsValidIndex(Index)) return;

	const EStrip Kind = Strips[Index].Kind;
	const FVector Fwd = FVector::ForwardVector;
	AFootballerCharacter* Actor = Game->GetPlayers()[9];
	AFootballerCharacter* Other = nullptr;
	FVector Start(-900.f, 0.f, 0.f);
	FVector BallAt = Start + FVector(60.f, 0.f, 0.f);

	if (Game->GetBroadcastCamera()->Director.IsShowingCard())
	{
		Game->GetBroadcastCamera()->Director.EndCard();
		Game->GetBroadcastCamera()->Director.bInterrupts = false;
	}

	switch (Kind)
	{
	case EStrip::Pass:
	case EStrip::Lob:
		Other = Game->GetPlayers()[8];
		Other->ResetForRestart(Start + FVector(Kind == EStrip::Lob ? 3000.f : 1500.f, 0.f, 0.f), -Fwd);
		break;
	case EStrip::Shot:
		Start = FVector(2900.f, 0.f, 0.f);
		BallAt = Start + FVector(60.f, 0.f, 0.f);
		break;
	case EStrip::Keeper:
		Start = FVector(3600.f, 200.f, 0.f);
		BallAt = Start + FVector(60.f, 0.f, 0.f);
		Other = Game->GetPlayers()[11];
		Other->ResetForRestart(FVector(TouchlinePitch::HalfLengthCm - 120.f, 0.f, 0.f), -Fwd);
		break;
	case EStrip::Tackle:
	case EStrip::Slide:
		Other = Game->GetPlayers()[18];
		Other->ResetForRestart(Start + FVector(900.f, 0.f, 0.f), -Fwd);
		break;
	case EStrip::Felled:
		// Caught by the man he is chasing down, from behind.
		Other = Game->GetPlayers()[18];
		Other->ResetForRestart(Start + FVector(330.f, 0.f, 0.f), Fwd);
		break;
	case EStrip::Shoulder:
		Other = Game->GetPlayers()[18];
		Other->ResetForRestart(Start + FVector(0.f, -170.f, 0.f), Fwd);
		break;
	case EStrip::Card:
		Other = Game->GetPlayers()[18];
		if (Strips[Index].Count > 8) Start = FVector(-4300.f, 500.f, 0.f);
		else Start = FVector(-200.f, 0.f, 0.f);
		BallAt = Start + FVector(240.f, 0.f, 0.f);
		Other->ResetForRestart(Start + FVector(200.f, 0.f, 0.f), -Fwd);
		break;
	default:
		break;
	}
	Isolate(Actor, Other);
	Actor->ResetForRestart(Start, Fwd);
	Actor->Stamina = 1.f;
	Actor->bExhausted = false;
	Game->ProbeSetup(Actor, BallAt);

	if (Kind == EStrip::ThrowIn) Game->SetupQuickRestart(ETouchlineTeam::Coral, FVector(-900.f, -TouchlinePitch::HalfWidthCm, 0.f), TEXT("THROW IN"));
	if (Kind == EStrip::Card)
	{
		Actor->YellowCards = Strips[Index].Count > 8;
		Actor->FoulsCommitted = 0;
		Actor->bSentOff = false;
		Game->GetBroadcastCamera()->Director.bInterrupts = true;
		if (AMatchReferee* Ref = Game->GetReferee())
		{
			Ref->FinishBooking();
			Ref->SetActorLocationAndRotation(FVector(-120.f, -380.f, 90.f), FVector(-80.f, 380.f, 0.f).Rotation());
		}
		Game->CommitFoul(Actor, Other, true, false, Actor->GetActorLocation());
	}
	else if (Kind == EStrip::Run || Kind == EStrip::Sprint || Kind == EStrip::Turn || Kind == EStrip::Stop || Kind == EStrip::Shoulder)
	{
		Ball->ResetBallAt(FVector(4900.f, 3100.f, 0.f));
	}
	else if (Kind == EStrip::Felled)
	{
		Ball->ResetBallAt(Start + FVector(1100.f, 0.f, 0.f));
	}
	else if (Kind == EStrip::Tackle || Kind == EStrip::Slide)
	{
		Ball->ResetBallAt(Start + FVector(840.f, 0.f, 0.f));
		Ball->SetPossession(Other);
	}
	else if (Kind == EStrip::Receive || Kind == EStrip::Header)
	{
		// Rolled in firmly, or dropping at head height, from 11 m away.
		const float Speed = 1300.f;
		const float Flight = 1100.f / Speed;
		const float Rise = Kind == EStrip::Header ? (175.f + 0.5f * TouchlineProbe::G * Flight * Flight) / Flight : 0.f;
		Ball->ReleaseForKick(Start + FVector(1100.f, 0.f, TouchlinePitch::BallRadiusCm), FVector(-Speed, 0.f, Rise), FVector::ZeroVector, false, false, nullptr, 0.05f);
	}
}

void UTouchlineProbeSubsystem::TickStrips(float Dt)
{
	if (!Strips.IsValidIndex(StripIndex))
	{
		if (++ShotSettle > 12) Finish();
		return;
	}
	const FStripSpec& Strip = Strips[StripIndex];
	const float Now = StripTick * Dt;
	const AFootballerCharacter* Actor = Game->GetPlayers()[9];
	const AFootballerCharacter* Focus = Strip.Kind == EStrip::Keeper ? Game->GetPlayers()[11].Get()
		: Strip.Kind == EStrip::ThrowIn && Game->Restart.Taker.IsValid() ? Game->Restart.Taker.Get() : Actor;

	if (!ShotCamera)
	{
		ShotCamera = GetWorld()->SpawnActor<ACameraActor>();
		if (IConsoleVariable* Blur = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlurQuality"))) Blur->Set(0, ECVF_SetByCode);
		for (TActorIterator<ATouchlineAtmosphere> It(GetWorld()); It; ++It) It->SetPreset(0);
	}
	if (AHUD* Hud = Controller->GetHUD()) Hud->bShowHUD = Strip.Kind == EStrip::Card;
	Controller->SetViewTarget(Strip.Kind == EStrip::Card ? static_cast<AActor*>(Game->GetBroadcastCamera()) : static_cast<AActor*>(ShotCamera));

	// --- the stick and buttons ---
	auto Move = [this](double X, double Y) { TouchlineProbe::Inject(Controller, Controller->MoveAction, FInputActionValue(FVector2D(X, -Y))); };
	auto Press = [this](const UInputAction* Action) { TouchlineProbe::Inject(Controller, Action, FInputActionValue(true)); };
	auto Strike = [&](const UInputAction* Action, float Power)
	{
		if (Now < 0.4f || bStripKicked) return;
		if (!Controller->bIsChargingKick || Controller->CurrentChargePower < Power) Press(Action);
		else bStripKicked = true;
	};
	switch (Strip.Kind)
	{
	case EStrip::Run: Move(1, 0); break;
	case EStrip::Sprint: Move(1, 0); Press(Controller->SprintAction); break;
	case EStrip::Turn: Move(Now < 1.2f ? 1 : -1, 0); break;
	case EStrip::Stop: if (Now < 1.2f) { Move(1, 0); Press(Controller->SprintAction); } break;
	case EStrip::Dribble: Move(1, 0); break;
	case EStrip::Pass: Move(1, 0); Strike(Controller->PassAction, 0.5f); break;
	case EStrip::Lob: Move(1, 0); Strike(Controller->LobAction, 0.65f); break;
	case EStrip::Shot: Move(1, 0); Strike(Controller->ShootAction, 0.8f); break;
	case EStrip::Keeper: Move(0.93, 0.37); Strike(Controller->ShootAction, 0.75f); break;
	case EStrip::Tackle: Move(1, 0); if (Now >= 0.9f && Now < 0.95f) Press(Controller->TackleAction); break;
	case EStrip::Slide: Move(1, 0); if (Now >= 0.9f && Now < 0.95f) Press(Controller->SlideOrFeintAction); break;
	case EStrip::Felled:
		Move(1, 0);
		Press(Controller->SprintAction);
		Game->GetPlayers()[18]->TacticalTargetCm = FVector(3000.f, 0.f, 0.f);
		Game->GetPlayers()[18]->TacticalTargetSpeedCm = 420.f;
		Game->GetPlayers()[18]->PlanRefreshTimer = 1.f;
		if (Now >= 0.85f && Now < 0.9f) Press(Controller->SlideOrFeintAction);
		break;
	case EStrip::ThrowIn: if (Now > 6.6f) Strike(Controller->PassAction, 0.4f); break;
	case EStrip::Header: Strike(Controller->ShootAction, 0.6f); break;
	case EStrip::Shoulder:
		Move(0.92, -0.39);
		Game->GetPlayers()[18]->TacticalTargetCm = FVector(3000.f, -170.f, 0.f);
		Game->GetPlayers()[18]->PlanRefreshTimer = 1.f;
		break;
	default: break;
	}

	// --- a camera at the side, moving with the player ---
	if (Strip.Kind != EStrip::Card)
	{
		const FVector P = Focus->GetActorLocation();
		const bool bLow = Strip.Kind == EStrip::Slide || Strip.Kind == EStrip::Tackle || Strip.Kind == EStrip::Felled;
		const FVector From = Strip.Kind == EStrip::Keeper ? FVector(TouchlinePitch::HalfLengthCm - 850.f, 330.f, 160.f) : FVector(P.X + 90.f, P.Y + 560.f, bLow ? 130.f : 150.f);
		const FVector To = Strip.Kind == EStrip::Keeper ? FVector(TouchlinePitch::HalfLengthCm, 0.f, 110.f) : FVector(P.X + 40.f, P.Y, bLow ? 65.f : 92.f);
		ShotCamera->SetActorLocationAndRotation(From, (To - From).Rotation());
		UCameraComponent* Lens = ShotCamera->GetCameraComponent();
		Lens->SetFieldOfView(Strip.Kind == EStrip::Keeper ? 52.f : 32.f);
		Lens->bConstrainAspectRatio = false;
		Lens->PostProcessSettings = Game->GetBroadcastCamera()->CameraComponent->PostProcessSettings;
		Lens->PostProcessSettings.bOverride_MotionBlurAmount = true;
		Lens->PostProcessSettings.MotionBlurAmount = 0.f;
	}

	const int32 Since = StripTick - FMath::RoundToInt32(Strip.First / Dt);
	if (Since >= 0 && Since % Strip.Every == 0 && Since / Strip.Every < Strip.Count)
	{
		FScreenshotRequest::RequestScreenshot(OutPath / FString::Printf(TEXT("%s_%02d.png"), *Strip.Name, Since / Strip.Every), false, false);
	}
	++StripTick;
	if (Since > Strip.Every * (Strip.Count - 1) + 4) BeginStrip(StripIndex + 1);
}
