// Movement probe: forecasts against what happens, bodies meeting, the AI arriving on a spot, and a stretch of
// real play watched for anything that jumps or shakes.
#include "TouchlineProbe.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"

#include "Dom/JsonObject.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "InputActionValue.h"

namespace
{
	constexpr float ForecastSec = 0.5f;
	constexpr float PopCm = 3.f;		// moved this much further than the velocity explains
	constexpr float ShakeCmS = 25.f;	// a change of closing speed that reads as a twitch
	constexpr float JoltMs2 = 40.f;		// harder than legs can push: something hit him, or his speed was overwritten
	constexpr float DiveDelaySec = 0.18f;
	constexpr float PassAtSec = 0.5f;
	constexpr float PassPressSec = 0.1f;

	FVector2D OnPitch(const AActor* Actor) { return FVector2D(Actor->GetActorLocation()); }
	FVector2D SpeedOf(const AActor* Actor) { return FVector2D(Actor->GetVelocity()); }

	/** How far a chest (46 cm across, 28 deep) reaches in a direction. */
	float ChestReach(const AActor* Actor, const FVector2D& Way)
	{
		const float Ahead = FVector2D::DotProduct(FVector2D(Actor->GetActorForwardVector()), Way);
		return FMath::Sqrt(FMath::Square(14.f * Ahead) + FMath::Square(23.f) * (1.f - Ahead * Ahead));
	}
}

void UTouchlineProbeSubsystem::BuildMovementActs()
{
	auto Add = [this](const TCHAR* Name, EMovementAct Kind, float Duration) -> FMovementAct&
	{
		FMovementAct& Act = MovementActs.AddDefaulted_GetRef();
		Act.Name = Name;
		Act.Kind = Kind;
		Act.Duration = Duration;
		return Act;
	};
	Add(TEXT("forecast_free"), EMovementAct::Forecast, 40.f);
	Add(TEXT("forecast_ball"), EMovementAct::Forecast, 25.f).bBall = true;
	Add(TEXT("forecast_30fps"), EMovementAct::Forecast, 20.f).FrameRate = 30.f;
	Add(TEXT("forecast_144fps"), EMovementAct::Forecast, 20.f).FrameRate = 144.f;

	auto Duel = [&](const TCHAR* Name, float Duration, FVector2D Stick, bool bSprint, FVector2D From, FVector2D To, float Speed) -> FMovementAct&
	{
		FMovementAct& Act = Add(Name, EMovementAct::Duel, Duration);
		Act.Stick = Stick;
		Act.bSprint = bSprint;
		Act.OtherFrom = From;
		Act.OtherTo = To;
		Act.OtherSpeed = Speed;
		return Act;
	};
	Duel(TEXT("shoulder"), 2.6f, FVector2D(0.94, 0.34), false, FVector2D(0, 150), FVector2D(3000, 150), 580.f);
	Duel(TEXT("shoulder_sprint"), 2.6f, FVector2D(0.97, 0.26), true, FVector2D(0, 150), FVector2D(4000, 150), 780.f);
	Duel(TEXT("run_into"), 1.8f, FVector2D(1, 0), true, FVector2D(900, 8), FVector2D(900, 8), 580.f);
	Duel(TEXT("crossing"), 1.8f, FVector2D(1, 0), true, FVector2D(900, -900), FVector2D(900, 1600), 780.f);
	Duel(TEXT("pushed"), 2.5f, FVector2D(0, 0), false, FVector2D(-300, 0), FVector2D(300, 0), 580.f);
	FMovementAct& Hold = Duel(TEXT("hold_off"), 2.5f, FVector2D(0.3, 0), false, FVector2D(-200, 20), FVector2D(400, 20), 580.f);
	Hold.bBall = Hold.bJockey = true;

	auto Arrive = [&](const TCHAR* Name, float Duration, FVector2D To, float Speed)
	{
		FMovementAct& Act = Add(Name, EMovementAct::Arrive, Duration);
		Act.OtherTo = To;
		Act.OtherSpeed = Speed;
	};
	Arrive(TEXT("arrive_step"), 2.f, FVector2D(120, 60), 480.f);
	Arrive(TEXT("arrive_jog"), 4.f, FVector2D(0, 800), 480.f);
	Arrive(TEXT("arrive_behind"), 4.f, FVector2D(-700, 100), 620.f);
	Arrive(TEXT("arrive_sprint"), 5.f, FVector2D(2200, -600), 780.f);

	Add(TEXT("dive"), EMovementAct::Dive, 1.f).OtherTo = FVector2D(0, 320);

	// The stick stays where it aimed the pass, as thumbs do, and the receiver is the one it now moves.
	auto Pass = [&](const TCHAR* Name, FVector2D From, FVector2D To, FVector2D Stick)
	{
		FMovementAct& Act = Add(Name, EMovementAct::Pass, 4.5f);
		Act.OtherFrom = From;
		Act.OtherTo = To;
		Act.OtherSpeed = 480.f;
		Act.Stick = Stick;
		Act.bBall = true;
	};
	Pass(TEXT("pass_short"), FVector2D(1300, 450), FVector2D(1300, 450), FVector2D(1, 0));
	Pass(TEXT("pass_long"), FVector2D(2300, -900), FVector2D(2300, -900), FVector2D(1, 0));
	Pass(TEXT("pass_square"), FVector2D(300, 1500), FVector2D(300, 1500), FVector2D(0, 1));
	Pass(TEXT("pass_to_runner"), FVector2D(900, 900), FVector2D(4000, 900), FVector2D(0.75, 0.66));

	Add(TEXT("play"), EMovementAct::Play, FMath::Max(20.f, Seconds));
}

AFootballerCharacter* UTouchlineProbeSubsystem::GetMovementPartner(const FMovementAct& Act) const
{
	return Game->GetPlayers()[Act.Kind == EMovementAct::Pass ? 9 : 18];
}

void UTouchlineProbeSubsystem::BeginMovementAct(int32 Index)
{
	MovementIndex = Index;
	MovementTime = MovementHeld = 0.f;
	Forecasts.Reset();
	ForecastError.Values.Reset();
	ForecastTurnError.Values.Reset();
	BodyJolts.Values.Reset();
	ClosestCm = 1.e6f;
	OverlapCm = 0.f;
	Pops = Shakes = Stumbles = 0;
	LastClosing = LastClosingChange = 0.f;
	Overshoot = 0.f;
	ArrivedAt = -1.f;
	DiveReach[0] = DiveReach[1] = 0.f;
	Restless.Values.Reset();
	LastBodies.Reset();

	const FMovementAct& Act = MovementActs[Index];
	FApp::SetFixedDeltaTime(1.0 / Act.FrameRate);
	if (Act.Kind == EMovementAct::Play)
	{
		Game->StartDemoMatch(ECpuDifficulty::Normal, 600.f);
		return;
	}

	AFootballerCharacter* Mine = Game->GetPlayers()[7];
	AFootballerCharacter* Other = GetMovementPartner(Act);
	const FVector Middle(-1500.f, 0.f, 0.f);
	const bool bTwo = Act.Kind != EMovementAct::Forecast;
	const bool bAlone = Act.Kind == EMovementAct::Arrive || Act.Kind == EMovementAct::Dive;
	Isolate(Mine, bTwo ? Other : nullptr);
	Mine->ResetForRestart(bAlone ? Middle + FVector(0.f, 2500.f, 0.f) : Middle, FVector::ForwardVector);
	if (bTwo)
	{
		const FVector2D Facing = Act.OtherTo - Act.OtherFrom;
		Other->ResetForRestart(Middle + FVector(Act.OtherFrom, 0.f), Act.Kind == EMovementAct::Duel && !Facing.IsNearlyZero() ? FVector(Facing, 0.f) : FVector::ForwardVector);
	}
	if (Act.Kind == EMovementAct::Dive)
	{
		Other->DiveTimer = 0.7f;
		Other->DiveDelay = DiveDelaySec;
		Other->DiveTargetYCm = Act.OtherTo.Y;
	}
	Game->ProbeSetup(Mine, Middle + FVector(60.f, 0.f, 0.f));
	if (!Act.bBall) Ball->ResetBallAt(FVector(4900.f, 3100.f, 0.f));
}

void UTouchlineProbeSubsystem::TickMovement(float Dt)
{
	const FMovementAct& Act = MovementActs[MovementIndex];
	AFootballerCharacter* Mine = Game->GetPlayers()[7];
	AFootballerCharacter* Other = GetMovementPartner(Act);
	Mine->Stamina = Other->Stamina = 1.f;

	if (MovementTime > 0.f)
	{
		WatchBodies(Dt, Act);
		if (Act.Kind == EMovementAct::Forecast) WatchForecasts(*Mine);
		if (Act.Kind == EMovementAct::Duel) WatchDuel(*Mine, *Other, Dt);
		if (Act.Kind == EMovementAct::Arrive) WatchArrival(*Other, Act);
		if (Act.Kind == EMovementAct::Pass) WatchPass(*Other);
		for (int32 i = 0; i < 2; ++i)
		{
			if (MovementTime < DiveDelaySec + 0.2f * (i + 1) + 0.001f) DiveReach[i] = Other->GetActorLocation().Y;
		}
	}
	if (MovementTime >= Act.Duration)
	{
		EndMovementAct();
		if (MovementIndex + 1 < MovementActs.Num()) BeginMovementAct(MovementIndex + 1);
		else Finish();
		return;
	}

	// --- the stick, and where the other one is sent ---
	FVector2D Stick = Act.Stick;
	bool bSprint = Act.bSprint;
	if (Act.Kind == EMovementAct::Forecast)
	{
		if (MovementHeld <= 0.f)
		{
			MovementHeld = FMath::FRandRange(0.6f, 1.3f);
			const float Tilts[] = { 0.f, 0.5f, 1.f, 1.f, 1.f };
			// Head back towards the middle when the touchline comes near.
			const FVector2D Home = FVector2D(-1500, 0) - OnPitch(Mine);
			const float Way = Home.Size() > 1500.0 ? FMath::Atan2(Home.Y, Home.X) + FMath::FRandRange(-0.5f, 0.5f) : FMath::FRandRange(-PI, PI);
			MovementStick = FVector2D(FMath::Cos(Way), FMath::Sin(Way)) * Tilts[FMath::RandRange(0, 4)];
			bMovementSprint = FMath::FRand() < 0.4f;
			for (FForecast& Forecast : Forecasts) Forecast.bHeld = false;
		}
		else if (Frames % 5 == 0 && MovementTime > 0.1f)
		{
			const float When[] = { ForecastSec };
			TArray<FTransform> Path;
			Mine->PredictPath(When, Path);
			Forecasts.Add({ MovementTime + ForecastSec, Path[0], true });
		}
		MovementHeld -= Dt;
		Stick = MovementStick;
		bSprint = bMovementSprint;
	}
	if (Act.Kind != EMovementAct::Play)
	{
		const ULocalPlayer* Local = Controller->GetLocalPlayer();
		auto* Input = Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
		Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(FVector2D(Stick.X, -Stick.Y)), {}, {});
		if (bSprint) Input->InjectInputForAction(Controller->SprintAction, FInputActionValue(true), {}, {});
		if (Act.bJockey) Input->InjectInputForAction(Controller->JockeyFinesseAction, FInputActionValue(true), {}, {});
		const bool bPress = Act.Kind == EMovementAct::Pass && FMath::IsWithin(MovementTime, PassAtSec, PassAtSec + PassPressSec);
		if (bPress) Input->InjectInputForAction(Controller->PassAction, FInputActionValue(true), {}, {});
		if (Ball->IntendedReceiver != Other)
		{
			Other->TacticalTargetCm = FVector(-1500.f + Act.OtherTo.X, Act.OtherTo.Y, 0.f);
			Other->TacticalTargetSpeedCm = Act.OtherSpeed;
			Other->TacticalIntent = ETacticalIntent::Shape;
			Other->PlanRefreshTimer = 1.f;
		}
	}
	MovementTime += Dt;
}

void UTouchlineProbeSubsystem::WatchForecasts(const AFootballerCharacter& Player)
{
	for (int32 i = Forecasts.Num() - 1; i >= 0; --i)
	{
		if (MovementTime < Forecasts[i].Due - 0.001f) continue;
		if (Forecasts[i].bHeld)
		{
			ForecastError.Add(FVector::Dist2D(Forecasts[i].Expected.GetLocation(), Player.GetActorLocation()));
			ForecastTurnError.Add(FMath::Abs(FMath::FindDeltaAngleDegrees(Forecasts[i].Expected.Rotator().Yaw, Player.GetActorRotation().Yaw)));
		}
		Forecasts.RemoveAt(i);
	}
}

void UTouchlineProbeSubsystem::WatchDuel(const AFootballerCharacter& A, const AFootballerCharacter& B, float Dt)
{
	const FVector2D Between = OnPitch(&B) - OnPitch(&A);
	const FVector2D Way = Between.GetSafeNormal();
	ClosestCm = FMath::Min(ClosestCm, static_cast<float>(Between.Size()));
	OverlapCm = FMath::Max(OverlapCm, ChestReach(&A, Way) + ChestReach(&B, Way) - static_cast<float>(Between.Size()));

	// Two bodies leaning on each other settle. If the closing speed keeps changing its mind they are vibrating.
	const float Closing = FVector2D::DotProduct(SpeedOf(&A) - SpeedOf(&B), Way);
	const float Change = Closing - LastClosing;
	if (MovementTime > Dt * 1.5f && Between.Size() < 130.0 && FMath::Abs(Change) > ShakeCmS)
	{
		Shakes += Change * LastClosingChange < 0.f;
		LastClosingChange = Change;
	}
	LastClosing = Closing;
	Stumbles = FMath::Max(Stumbles, (A.CurrentMotion == EFootballerMotion::Stumble) + (B.CurrentMotion == EFootballerMotion::Stumble));
}

void UTouchlineProbeSubsystem::WatchArrival(const AFootballerCharacter& Player, const FMovementAct& Act)
{
	const FVector2D Off = OnPitch(&Player) - FVector2D(-1500.f + Act.OtherTo.X, Act.OtherTo.Y);
	Overshoot = FMath::Max(Overshoot, static_cast<float>(FVector2D::DotProduct(Off, Act.OtherTo.GetSafeNormal())));
	if (ArrivedAt < 0.f && Off.Size() < 30.0) ArrivedAt = MovementTime;
	if (ArrivedAt >= 0.f && MovementTime > ArrivedAt + 0.6f) Restless.Add(SpeedOf(&Player).Size());
}

void UTouchlineProbeSubsystem::WatchPass(const AFootballerCharacter& Receiver)
{
	if (MovementTime < PassAtSec + PassPressSec + 0.15f || ArrivedAt >= 0.f) return;
	ClosestCm = FMath::Min(ClosestCm, static_cast<float>((OnPitch(Ball) - OnPitch(&Receiver)).Size()));
	if (Ball->OwnerPlayer == &Receiver) ArrivedAt = MovementTime - PassAtSec - PassPressSec;
}

/** Everyone on the pitch: did anybody move without running there, or change speed harder than a body can? */
void UTouchlineProbeSubsystem::WatchBodies(float Dt, const FMovementAct& Act)
{
	const bool bLive = Game->Phase == EMatchPhase::Playing;
	const TArray<TObjectPtr<AFootballerCharacter>>& Players = Game->GetPlayers();
	const bool bCompare = bLive && LastBodies.Num() == Players.Num();
	TArray<FBodySample> Now;
	for (int32 i = 0; i < Players.Num(); ++i)
	{
		const AFootballerCharacter* P = Players[i];
		FBodySample& Body = Now.Add_GetRef({ OnPitch(P), SpeedOf(P), static_cast<float>(P->GetActorRotation().Yaw), 0.f, P->CurrentMotion == EFootballerMotion::Stumble });
		if (!bCompare || P->bSentOff) continue;
		const FBodySample& Was = LastBodies[i];
		Pops += (Body.Position - Was.Position - Body.Velocity * Dt).Size() > PopCm;
		const float Jolt = (Body.Velocity - Was.Velocity).Size() / Dt / 100.f;
		BodyJolts.Add(Jolt);
		Body.TurnRate = FMath::FindDeltaAngleDegrees(Was.Yaw, Body.Yaw) / Dt;
		if (Act.Kind != EMovementAct::Play) continue;

		Jolts += Jolt > JoltMs2;
		Stumbles += Body.bStumbling && !Was.bStumbling;
		TurnSnaps += FMath::Abs(Body.TurnRate) > 1200.f;
		TurnFlips += Body.TurnRate * Was.TurnRate < 0.f && FMath::Abs(Body.TurnRate - Was.TurnRate) > 120.f;
		for (int32 j = i + 1; j < Players.Num(); ++j)
		{
			if (Players[j]->bSentOff) continue;
			const FVector2D Between = OnPitch(Players[j]) - Body.Position;
			if (Between.SizeSquared() > 150.0 * 150.0) continue;
			const FVector2D Way = Between.GetSafeNormal();
			OverlapFrames += ChestReach(P, Way) + ChestReach(Players[j], Way) > Between.Size() + 4.0;
			MatesFrames += P->Team == Players[j]->Team && Between.Size() < 90.0;
			++CloseFrames;
		}
	}
	LastBodies = bLive ? MoveTemp(Now) : TArray<FBodySample>();
}

void UTouchlineProbeSubsystem::EndMovementAct()
{
	const FMovementAct& Act = MovementActs[MovementIndex];
	const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
	auto Put = [&Row](const TCHAR* Name, double V) { Row->SetNumberField(Name, FMath::RoundToDouble(V * 1000.0) / 1000.0); };
	const float Minutes = Act.Duration / 60.f;
	Put(TEXT("pops"), Pops);
	Put(TEXT("accel_p99"), BodyJolts.Percentile(0.99f));
	Put(TEXT("accel_max"), BodyJolts.Max());
	switch (Act.Kind)
	{
	case EMovementAct::Forecast:
		Put(TEXT("samples"), ForecastError.Values.Num());
		Put(TEXT("error_mean_cm"), ForecastError.Mean());
		Put(TEXT("error_p95_cm"), ForecastError.Percentile(0.95f));
		Put(TEXT("error_max_cm"), ForecastError.Max());
		Put(TEXT("turn_error_p95_deg"), ForecastTurnError.Percentile(0.95f));
		break;
	case EMovementAct::Duel:
		Put(TEXT("closest_cm"), ClosestCm);
		Put(TEXT("overlap_cm"), OverlapCm);
		Put(TEXT("shakes_per_s"), Shakes / Act.Duration);
		Put(TEXT("stumbles"), Stumbles);
		Put(TEXT("mine_travel_m"), (OnPitch(Game->GetPlayers()[7]) - FVector2D(-1500, 0)).Size() / 100.0);
		Put(TEXT("other_travel_m"), (OnPitch(Game->GetPlayers()[18]) - FVector2D(-1500, 0) - Act.OtherFrom).Size() / 100.0);
		break;
	case EMovementAct::Arrive:
		Put(TEXT("arrived_s"), ArrivedAt);
		Put(TEXT("overshoot_cm"), Overshoot);
		Put(TEXT("off_cm"), (OnPitch(Game->GetPlayers()[18]) - FVector2D(-1500, 0) - Act.OtherTo).Size());
		Put(TEXT("restless_cm_s"), Restless.Percentile(0.95f));
		break;
	case EMovementAct::Dive:
		Put(TEXT("reach_02s_cm"), DiveReach[0]);
		Put(TEXT("reach_04s_cm"), DiveReach[1]);
		break;
	case EMovementAct::Pass:
		Put(TEXT("received_s"), ArrivedAt);
		Put(TEXT("closest_cm"), ClosestCm);
		break;
	case EMovementAct::Play:
		Put(TEXT("pops_per_min"), Pops / Minutes);
		Put(TEXT("turn_snaps_per_min"), TurnSnaps / Minutes);
		Put(TEXT("turn_flips_per_min"), TurnFlips / Minutes);
		Put(TEXT("jolts_per_min"), Jolts / Minutes);
		Put(TEXT("stumbles_per_min"), Stumbles / Minutes);
		Put(TEXT("mates_bump_s_per_min"), MatesFrames / 60.f / Minutes);
		Put(TEXT("overlap_share"), static_cast<float>(OverlapFrames) / FMath::Max(1, CloseFrames));
		Put(TEXT("close_s_per_min"), CloseFrames / 60.f / Minutes);
		break;
	}
	Report->SetObjectField(Act.Name, Row);
}
