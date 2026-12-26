// A person's passes one by one: near and far, aimed well and badly, tapped and held, to men who stand and men who run.
#include "TouchlineProbe.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"
#include "Dom/JsonObject.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputActionValue.h"

namespace
{
	constexpr float RunUpSec = 0.8f;		// before the button goes down
	constexpr float FeedPaceCm = 1000.f;	// of a ball that is to be played first time
}

void UTouchlineProbeSubsystem::BuildPassCases()
{
	using ECarrier = FPassCase::ECarrier;
	const FVector2D Stands(0.0, 0.0), Away(550.0, 0.0), Across(0.0, 550.0), Closer(-400.0, 0.0);
	for (const float Far : { 8.f, 15.f, 25.f, 35.f })
	{
		for (const float Off : { 0.f, 20.f, 40.f })
		{
			for (const float Hold : { 0.06f, 0.25f, 0.5f }) PassCases.Add({ TEXT("pass_aim"), EKickKind::Pass, ECarrier::Jogs, Far, Off, Hold, Stands });
		}
		PassCases.Add({ TEXT("pass_from_rest"), EKickKind::Pass, ECarrier::Stands, Far, 10.f, 0.12f, Stands });
		PassCases.Add({ TEXT("pass_at_jog"), EKickKind::Pass, ECarrier::Jogs, Far, 10.f, 0.12f, Stands });
		PassCases.Add({ TEXT("pass_at_sprint"), EKickKind::Pass, ECarrier::Sprints, Far, 10.f, 0.12f, Stands });
		PassCases.Add({ TEXT("pass_first_time"), EKickKind::Pass, ECarrier::FirstTime, Far, 10.f, 0.12f, Stands });
		for (const FVector2D& Run : { Away, Across, Closer }) PassCases.Add({ TEXT("pass_to_runner"), EKickKind::Pass, ECarrier::Jogs, Far, 0.f, 0.2f, Run });
	}
	for (const float Far : { 12.f, 20.f, 30.f })
	{
		for (const FVector2D& Run : { Away, Across, Stands }) PassCases.Add({ TEXT("through"), EKickKind::Through, ECarrier::Jogs, Far, 10.f, 0.2f, Run });
	}
	for (const float Far : { 18.f, 28.f, 40.f })
	{
		for (const FVector2D& Run : { Away, Across, Stands }) PassCases.Add({ TEXT("lob"), EKickKind::Lob, ECarrier::Jogs, Far, 10.f, 0.25f, Run });
	}
}

void UTouchlineProbeSubsystem::BeginPassCase()
{
	const FPassCase& Case = PassCases[PassIndex];
	AFootballerCharacter* Mine = Game->GetPlayers()[9];
	AFootballerCharacter* Mate = Game->GetPlayers()[8];
	PassTime = 0.f;
	PassStruck = -1.f;
	Isolate(Mine, Mate);
	const FVector Start(-2600.f, 0.f, 0.f);
	Mine->ResetForRestart(Start, FVector::ForwardVector);
	Mate->ResetForRestart(Start + FVector(4000.f, 1500.f, 0.f), -FVector::ForwardVector);
	Game->ProbeSetup(Mine, Start + FVector(60.f, 0.f, 0.f));
	if (Case.Carrier == FPassCase::ECarrier::FirstTime)
	{
		const FVector Spot = Start + FVector(700.f, -1000.f, TouchlinePitch::BallRadiusCm);
		const FVector Way = (Start + FVector(40.f, 0.f, 0.f) - Spot).GetSafeNormal2D();
		Ball->ReleaseForKick(Spot, Way * FeedPaceCm, FVector::ZeroVector, false, false, nullptr, 0.f);
	}
}

void UTouchlineProbeSubsystem::EndPassCase(bool bReached)
{
	const FPassCase& Case = PassCases[PassIndex];
	const float Travel = PassTime - PassStruck;
	const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
	auto Put = [&Row](const TCHAR* Name, double V) { Row->SetNumberField(Name, FMath::RoundToDouble(V * 100.0) / 100.0); };
	Put(TEXT("reached"), bReached);
	Put(TEXT("strike_after"), PassStruck < 0.f ? -1.f : PassStruck - RunUpSec - Case.Hold);
	Put(TEXT("boot_gap"), LastFootGap);	// cm between boot and ball as it is struck
	Put(TEXT("launch"), PassLaunch / 100.f);
	Put(TEXT("travel"), Travel);
	Put(TEXT("arrives_at"), PassArrival / 100.f);
	Report->SetObjectField(FString::Printf(TEXT("%s_%02.0fm_off%.0f_hold%.2f_run%.0f_%.0f"), *Case.Group, Case.FarM, Case.OffDeg, Case.Hold, Case.Run.X, Case.Run.Y), Row);

	FPassGroup& Group = PassGroups.FindOrAdd(Case.Group);
	++Group.Tried;
	Group.Reached += bReached;
	if (PassStruck >= 0.f) Group.Strike.Add(PassStruck - RunUpSec - Case.Hold);
	if (bReached)
	{
		Group.Arrival.Add(PassArrival / 100.f);
		if (Case.Kind == EKickKind::Pass && Case.FarM == 15.f) Group.Travel15.Add(Travel);
	}

	if (++PassIndex < PassCases.Num())
	{
		BeginPassCase();
		return;
	}
	for (const TPair<FString, FPassGroup>& Pair : PassGroups)
	{
		SetNumber(*(Pair.Key + TEXT("_reached")), Pair.Value.Reached / static_cast<float>(Pair.Value.Tried));
		SetNumber(*(Pair.Key + TEXT("_strike_p50")), Pair.Value.Strike.Percentile(0.5f));
		SetNumber(*(Pair.Key + TEXT("_strike_p90")), Pair.Value.Strike.Percentile(0.9f));
		SetNumber(*(Pair.Key + TEXT("_arrival_p50")), Pair.Value.Arrival.Percentile(0.5f));
		if (!Pair.Value.Travel15.Values.IsEmpty()) SetNumber(*(Pair.Key + TEXT("_travel_15m")), Pair.Value.Travel15.Percentile(0.5f));
	}
	Finish();
}

void UTouchlineProbeSubsystem::TickPasses(float Dt)
{
	const FPassCase& Case = PassCases[PassIndex];
	AFootballerCharacter* Mine = Game->GetPlayers()[9];
	AFootballerCharacter* Mate = Game->GetPlayers()[8];
	Mine->Stamina = Mate->Stamina = 1.f;

	const bool bPressed = PassTime >= RunUpSec - 0.001f;
	if (bPressed && PassTime - Dt < RunUpSec - 0.001f)
	{
		// Measured from where the button goes down. He is on his run already.
		Mate->ResetForRestart(FVector(Mine->GetActorLocation().X + Case.FarM * 100.f, 0.f, 0.f), Case.Run.IsZero() ? -FVector::ForwardVector : FVector(Case.Run, 0.f));
		Mate->GetCharacterMovement()->Velocity = FVector(Case.Run, 0.f);
	}
	if (PassStruck < 0.f)
	{
		LastFootGap = SampleFeet(Mine, KickLast, Dt);
		KickLast = Ball->GetActorLocation();
		if (Game->GetSelectedPlayer(ETouchlineTeam::Coral) != Mine) Game->SetSelectedPlayer(ETouchlineTeam::Coral, Mine);
		if (bPressed)
		{
			Mate->TacticalTargetCm = Mate->GetActorLocation() + FVector(Case.Run, 0.f) * 2.f;
			Mate->TacticalTargetSpeedCm = FMath::Max(300.0, Case.Run.Size());
			Mate->PlanRefreshTimer = 1.f;
		}
		if (bPressed && Ball->bHasActivePass && Ball->LastTouchPlayer == Mine)
		{
			PassStruck = PassTime;
			PassLaunch = Ball->GetBallVelocity().Size();
		}
	}
	else if (!Ball->OwnerPlayer)
	{
		PassArrival = Ball->GetBallVelocity().Size();
	}

	const bool bTaken = PassStruck >= 0.f && Ball->OwnerPlayer;
	if (bTaken || PassTime > RunUpSec + 6.f || Game->Phase != EMatchPhase::Playing)
	{
		EndPassCase(bTaken && Ball->OwnerPlayer == Mate);
		return;
	}

	auto* Input = Controller->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	const float Angle = FMath::DegreesToRadians(Case.OffDeg);
	const FVector2D Aim(FMath::Cos(Angle), FMath::Sin(Angle));
	const bool bAims = PassTime >= RunUpSec - 0.05f && PassTime <= RunUpSec + Case.Hold + 0.05f;
	const bool bRuns = (Case.Carrier == FPassCase::ECarrier::Jogs || Case.Carrier == FPassCase::ECarrier::Sprints) && PassTime < RunUpSec;
	const FVector2D Stick = bAims ? Aim : bRuns ? FVector2D(1.0, 0.0) : FVector2D::ZeroVector;
	if (!Stick.IsZero()) Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(FVector2D(Stick.X, -Stick.Y)), {}, {});
	if (Case.Carrier == FPassCase::ECarrier::Sprints) Input->InjectInputForAction(Controller->SprintAction, FInputActionValue(true), {}, {});
	if (bPressed && PassTime < RunUpSec + Case.Hold - 0.001f)
	{
		const UInputAction* Button = Case.Kind == EKickKind::Lob ? Controller->LobAction : Case.Kind == EKickKind::Through ? Controller->ThroughAction : Controller->PassAction;
		Input->InjectInputForAction(Button, FInputActionValue(true), {}, {});
	}
	PassTime += Dt;
}
