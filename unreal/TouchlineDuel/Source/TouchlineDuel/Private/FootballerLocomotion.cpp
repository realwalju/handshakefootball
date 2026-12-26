// How a footballer runs: what the legs are asked for, and how much they have to give.
#include "FootballerCharacter.h"
#include "FootballBall.h"
#include "FootballerMovementComponent.h"
#include "TouchlineGameMode.h"
#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<float> CVarSwerve(TEXT("td.Move.Swerve"), 40.f, TEXT("How far a run bends round somebody in the way, degrees."));

	constexpr float DiveSpeedCm = 700.f;	// sideways, so 600 of it counts
	constexpr float TakeOffSec = 0.08f;		// into the push by the time the dive is due
	constexpr float ShieldReachCm = 300.f;	// an opponent this close is worth turning a back on
	constexpr float BallNearCm = 400.f;		// a loose ball this close is worth watching
	constexpr float LookAheadCm = 600.f;	// how far off someone in the way is noticed
	constexpr float ElbowRoomCm = 120.f;	// left when running past somebody
}

UFootballerMovementComponent* AFootballerCharacter::GetRunning() const
{
	return CastChecked<UFootballerMovementComponent>(GetCharacterMovement());
}

void AFootballerCharacter::DriveLocomotion(const FFootballerInputState& Input, AFootballBall* Ball, float DeltaTime)
{
	if (StepCommitted(Ball, DeltaTime)) return;

	// A kick that has been asked for is carried out first. Turning away already goes for the run after it.
	if (!bHasBall || !QueuedAction.bValid) RunBeforeKick = Input.MoveAxis;
	const FVector2D Stick = RunBeforeKick;
	const bool bMoving = !Stick.IsNearlyZero(0.03f);
	const bool bReceiving = Ball->bHasActivePass && !Ball->OwnerPlayer && Ball->IntendedReceiver == this;
	bIsJockeying = Input.bJockeyOrFinesse && !bReceiving && WindUpPower <= 0.f;	// with a kick coming it asks for finesse

	FRunIntent Intent;
	float Sprint = bMoving ? Input.Sprint : 0.f;
	// He sprints for a pass by himself if he would not get there otherwise.
	if (bReceiving && SteerToBall(Ball, TouchlinePitch::SprintSpeedCm * (0.88f + Attributes.Pace * 0.14f)).Size() > TouchlinePitch::JogSpeedCm) Sprint = 1.f;
	const float Pace = StepPace(Sprint, 0.22f, 0.14f, DeltaTime);
	Intent.Velocity = Stick * Pace;
	if (bHasBall && Ball->bInHands)
	{
		// He stays in his penalty area while the ball is in his hands.
		constexpr float SoonSec = 0.17f;	// he needs a step to stop
		const FVector2D Middle(TouchlinePitch::OwnGoalX(Team) * (1.f - 0.5f * TouchlinePitch::BoxDepthCm / TouchlinePitch::HalfLengthCm), 0.0);
		const FVector2D Half(0.5 * TouchlinePitch::BoxDepthCm, TouchlinePitch::BoxHalfWidthCm);
		const FVector2D Off = FVector2D(GetActorLocation()) - Middle;
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			const bool bOutwards = Off[Axis] * Intent.Velocity[Axis] > 0.0;
			if (bOutwards && FMath::Abs(Off[Axis] + Intent.Velocity[Axis] * SoonSec) > Half[Axis]) Intent.Velocity[Axis] = 0.0;
		}
	}
	bStickOnlyAims = Input.bStickLeftOver || WindUpPower > 0.f;
	Intent.LookAt = FVector2D(Ball->GetActorLocation());
	if (bIsJockeying && bHasBall)
	{
		// Shielding: keep the body between the ball and whoever wants it.
		if (const AFootballerCharacter* Opponent = FindNearestOpponent(ShieldReachCm))
		{
			Intent.Facing = EBodyFacing::Square;
			Intent.LookAt = FVector2D(GetActorLocation() * 2.f - Opponent->GetActorLocation());
		}
	}
	else if (bIsJockeying)
	{
		Intent.Facing = EBodyFacing::Square;
	}
	else if (!bHasBall && (!bMoving || Ball->IntendedReceiver == this || (!Ball->OwnerPlayer && GetHorizontalDistanceTo(Ball) < BallNearCm)))
	{
		Intent.Facing = EBodyFacing::Open;
	}
	Run(Intent, Pace, Ball);
}

void AFootballerCharacter::DriveToTarget(AFootballBall* Ball, float DeltaTime)
{
	if (StepCommitted(Ball, DeltaTime)) return;

	const float Distance = FVector::Dist2D(GetActorLocation(), TacticalTargetCm);
	const bool bForTheBall = (TacticalIntent == ETacticalIntent::Keeper && TacticalTargetSpeedCm > 800.f) || TacticalIntent == ETacticalIntent::Receive || TacticalIntent == ETacticalIntent::Contest || TacticalIntent == ETacticalIntent::Carry;
	const bool bSprint = TacticalTargetSpeedCm > 650.f && Distance > (bForTheBall ? 200.f : 450.f);
	const bool bUrgent = bForTheBall || TacticalTargetSpeedCm > 600.f;
	const float Pace = StepPace(bSprint ? 1.f : 0.f, 0.12f, 0.13f, DeltaTime);
	bIsJockeying = false;

	FRunIntent Intent;
	// Nobody chases a spot that has only moved a step away.
	const float Slack = GetVelocity().Size2D() > 40.f ? 4.f : (bUrgent ? 25.f : 60.f);
	Intent.bToGoal = Distance > Slack;
	Intent.Goal = GoRound(FVector2D(TacticalTargetCm), Ball->OwnerPlayer);
	Intent.GoalSpeed = bSprint ? Pace : FMath::Min(Pace, TacticalTargetSpeedCm);
	Intent.Urgency = bUrgent ? 6.f : 1.5f;

	if (!bHasBall)
	{
		const bool bContaining = TacticalIntent == ETacticalIntent::Press && GetHorizontalDistanceTo(Ball) < BallNearCm;
		const bool bInGoal = Attributes.Role == EPlayerRole::GK && !bSprint;
		Intent.Facing = bContaining || bInGoal ? EBodyFacing::Square : EBodyFacing::Open;
		Intent.LookAt = FVector2D(Ball->GetActorLocation());
	}
	Run(Intent, Pace, Ball);
}

float AFootballerCharacter::StepPace(float SprintPush, float Drain, float Recovery, float DeltaTime)
{
	// Tired legs keep sprinting, they just get less and less out of it.
	const float Push = SprintPush * FMath::Lerp(0.25f, 1.f, FMath::SmoothStep(0.f, 0.3f, Stamina));
	Stamina = FMath::Clamp(Stamina + (SprintPush > 0.05f ? -Drain * SprintPush : Recovery) * DeltaTime, 0.f, 1.f);
	bIsSprinting = SprintPush > 0.3f && !bIsJockeying;

	float Speed;
	if (bIsJockeying)
	{
		Speed = bHasBall ? TouchlinePitch::JockeyCarryCm : FMath::Lerp(TouchlinePitch::JockeyDefendCm, TouchlinePitch::DribbleSpeedCm, Push);
	}
	else if (bHasBall)
	{
		Speed = FMath::Lerp(TouchlinePitch::DribbleSpeedCm, TouchlinePitch::DribbleSprintCm, Push);
	}
	else
	{
		Speed = FMath::Lerp(TouchlinePitch::JogSpeedCm, TouchlinePitch::SprintSpeedCm, Push);
	}

	if (ControlSettlingTime > 0.f) Speed *= ControlSettlingTime > 0.16f ? 0.65f : 0.8f;
	if (CurrentMotion == EFootballerMotion::StandTackle) Speed *= 0.45f;
	return Speed * (0.88f + Attributes.Pace * 0.14f) * GetWorld()->GetAuthGameMode<ATouchlineGameMode>()->GetLevel(Team).Pace;
}

bool AFootballerCharacter::StepCommitted(AFootballBall* Ball, float DeltaTime)
{
	bHasBall = Ball->OwnerPlayer == this;
	PossessionTime = bHasBall ? PossessionTime + DeltaTime : 0.f;
	KeeperHoldTime = bHasBall && Attributes.Role == EPlayerRole::GK ? KeeperHoldTime + DeltaTime : 0.f;

	FRunIntent Intent;
	FRunBody Body;
	if (DiveTimer > 0.f)
	{
		// The legs load first, then it is one push across the goal, and nothing slows him on the way.
		DiveTimer = FMath::Max(0.f, DiveTimer - DeltaTime);
		DiveDelay = FMath::Max(0.f, DiveDelay - DeltaTime);
		Intent.Facing = EBodyFacing::Square;
		Intent.LookAt = FVector2D(Ball->GetActorLocation());
		if (DiveDelay < TakeOffSec)
		{
			Intent.Velocity.Y = FMath::Clamp(9.f * (DiveTargetYCm - GetActorLocation().Y), -DiveSpeedCm, DiveSpeedCm);
			Body.Push = 5.f;
		}
	}
	else if (IsDown())
	{
		RunIntentCm = FVector::ZeroVector;
		if (CurrentMotion == EFootballerMotion::Fall) Body.Grip = 2.5f;
	}
	else
	{
		return false;
	}
	bIsSprinting = false;
	bIsJockeying = false;
	GetRunning()->Run(Intent, Body);
	DesiredVelocityCm = FVector(GetRunning()->GetWantedVelocity(), 0.f);
	return true;
}

void AFootballerCharacter::Run(FRunIntent& Intent, float PaceCm, const AFootballBall* Ball)
{
	RunIntentCm = FVector(Intent.GetAskedVelocity(FVector2D(GetActorLocation())), 0.f);
	if (bChasingBall)
	{
		Intent.bToGoal = false;
		Intent.Velocity = SteerToBall(Ball, PaceCm);
	}

	FRunBody Body;
	Body.Push = (0.54f + Attributes.Pace * 0.5f) * FMath::Lerp(0.75f, 1.f, FMath::SmoothStep(0.f, 0.3f, Stamina));
	if (bHasBall)
	{
		Body.Push *= 0.92f;
		Body.Grip = 0.92f;
		Body.Turn = 0.9f;
	}
	if (IsAboutToPlay() && QueuedAction.bValid)
	{
		// Planting the standing foot brings the hips round to the kick faster than a stride does.
		Intent.Facing = EBodyFacing::Square;
		Intent.LookAt = FVector2D(GetActorLocation() + BallAction.Direction * 1000.f);
		Body.Turn = 1.6f;
	}
	GetRunning()->Run(Intent, Body);
	DesiredVelocityCm = FVector(GetRunning()->GetWantedVelocity(), 0.f);
}

FVector2D AFootballerCharacter::GoRound(const FVector2D& Goal, const AFootballerCharacter* Carrier) const
{
	const FVector2D Here(GetActorLocation());
	const FVector2D Way = Goal - Here;
	const FVector2D Going = Way.GetSafeNormal() * FMath::Max(300.0, GetVelocity().Size2D());
	const double Near = FMath::Min<double>(Way.Size(), LookAheadCm);	// someone beyond the goal is not in the way
	float Swerve = 0.f;
	for (const AFootballerCharacter* Other : GetWorld()->GetAuthGameMode<ATouchlineGameMode>()->GetPlayers())
	{
		const bool bQuarry = Other == Carrier && Other->Team != Team;
		if (Other == this || Other->bSentOff || bQuarry) continue;
		const FVector2D Between = FVector2D(Other->GetActorLocation()) - Here;
		if (Between.Size() > Near || FVector2D::DotProduct(Between, Going) <= 0.0) continue;

		const FVector2D Drift = FVector2D(Other->GetVelocity()) - Going;
		const double Meets = FMath::Clamp(-FVector2D::DotProduct(Between, Drift) / FMath::Max(1.0, Drift.SizeSquared()), 0.0, 1.2);
		const FVector2D Miss = Between + Drift * Meets;
		const float Tight = 1.f - Miss.Size() / ElbowRoomCm;
		if (Meets <= 0.0 || Tight <= 0.f) continue;
		// Give way to the side he is not on. Dead ahead both go round the same way, and miss each other.
		Swerve += FVector2D::CrossProduct(Going, Miss) < -1.0 ? Tight : -Tight;
	}
	return Here + Way.GetRotated(FMath::Clamp(Swerve, -1.f, 1.f) * CVarSwerve.GetValueOnAnyThread());
}

const AFootballerCharacter* AFootballerCharacter::FindNearestOpponent(float WithinCm) const
{
	const AFootballerCharacter* Nearest = nullptr;
	for (const AFootballerCharacter* Other : GetWorld()->GetAuthGameMode<ATouchlineGameMode>()->GetPlayers())
	{
		if (Other->Team == Team || Other->bSentOff) continue;
		const float Distance = GetHorizontalDistanceTo(Other);
		if (Distance < WithinCm)
		{
			WithinCm = Distance;
			Nearest = Other;
		}
	}
	return Nearest;
}

void AFootballerCharacter::PredictPath(TConstArrayView<float> Times, TArray<FTransform>& Out) const
{
	GetRunning()->Predict(Times, Out);
}

void AFootballerCharacter::PredictRun(const FVector& AskedCm, TConstArrayView<float> Times, TArray<FTransform>& Out) const
{
	GetRunning()->PredictRun(FVector2D(AskedCm), Times, Out);
}
