#include "PenaltyKick.h"
#include "BallPlay.h"
#include "FootballBall.h"
#include "TouchlineGameMode.h"

namespace
{
	constexpr float ClearPush = 0.35f;		// of the stick to a side
	constexpr float PushLasts = 0.6f;		// s
	constexpr float StillInTime = 0.25f;	// s after the strike
}

void FPenaltyKick::SetUp(ETouchlineTeam Attacking, bool bCpuKeeper, ECpuDifficulty Difficulty)
{
	Team = Attacking;
	Target = FVector(TouchlinePitch::AttackGoalX(Team), 0.f, TouchlinePitch::CrossbarHeightCm * 0.5f);
	const bool bEasy = Difficulty == ECpuDifficulty::Easy;
	const bool bHard = Difficulty == ECpuDifficulty::Hard;
	bPersonInGoal = !bCpuKeeper;
	if (!bCpuKeeper)
	{
		// The right side is most of the way to a save.
		Across = bEasy ? 196.f : bHard ? 157.f : 179.f;
		Highest = bEasy ? 192.f : bHard ? 153.f : 176.f;
		return;
	}

	Across = bEasy ? 95.f : bHard ? 150.f : 125.f;
	if (FMath::FRand() < (bEasy ? 0.05f : bHard ? 0.18f : 0.12f))
	{
		Reaction = FMath::FRandRange(0.13f, 0.21f) + (bEasy ? 0.08f : 0.f);
		return;
	}
	bPressed = true;
	if (FMath::FRand() < (bEasy ? 0.3f : bHard ? 0.12f : 0.18f)) return;
	Choice.X = FMath::FRand() < 0.5f ? -1.f : 1.f;
	Choice.Y = FMath::FRand() < 0.4f ? -1.f : 0.f;
}

void FPenaltyKick::Aim(const FVector2D& Stick, float DeltaTime)
{
	// A full diagonal should travel as fast on each axis as a cardinal direction.
	const double Travel = DeltaTime * Stick.Size() / (0.6 * Stick.GetAbsMax());
	const double Half = TouchlinePitch::GoalHalfWidthCm;
	const double Bar = TouchlinePitch::CrossbarHeightCm;
	Target.Y = FMath::Clamp(Target.Y + TouchlinePitch::AttackSign(Team) * Stick.X * Half * Travel, -Half - 55.0, Half + 55.0);
	Target.Z = FMath::Clamp(Target.Z - Stick.Y * Bar * 0.5 * Travel, 11.0, Bar + 50.0);
}

void FPenaltyKick::ChooseSide(const FVector2D& Stick, float DeltaTime)
{
	ChoiceAge += DeltaTime;
	if (FMath::Abs(Stick.X) > ClearPush)
	{
		Choice = FVector2D(FMath::Sign(Stick.X), 0.0);
		ChoiceAge = 0.f;
	}
	else if (ChoiceAge > PushLasts && !bPressed) Choice = FVector2D::ZeroVector;
}

const FPenaltyKick* ATouchlineGameMode::GetPenalty() const
{
	if (Phase == EMatchPhase::Penalty) return &Restart.Penalty;
	if (Phase != EMatchPhase::Playing || !Restart.bPenaltyPending) return nullptr;
	return Restart.bBeingStruck || MatchBall->bIsActiveShot ? &Restart.Penalty : nullptr;
}

void ATouchlineGameMode::ChoosePenalty(EKickKind Kind, float Power)
{
	FRestart& R = Restart;
	FPenaltyKick& Kick = R.Penalty;
	Kick.bWaiting = false;
	Kick.bChip = Kind == EKickKind::Lob;
	R.bTaking = true;
	R.Kick = EKickKind::Shoot;
	R.Power = FMath::Clamp(Power, 0.15f, 1.f);
	if (Kick.bChip) Kick.Target = FVector(TouchlinePitch::AttackGoalX(R.Team), 0.f, 135.f);

	const float Excess = Kick.bChip ? 0.f : FMath::Max(0.f, R.Power - 0.85f) / 0.15f;
	const float Quality = R.Taker.IsValid() ? R.Taker->Attributes.Control : 0.8f;
	const float Error = (1.8f - Quality) * (3.f + R.Power * 14.f + Excess * 55.f);
	Kick.Target.Y += HumanError(Error);
	Kick.Target.Z = FMath::Max<double>(TouchlinePitch::BallRadiusCm, Kick.Target.Z + HumanError(Error * 0.75f) + Excess * 70.f);
	R.Aim = FVector2D(Kick.Target - R.Spot).GetSafeNormal();
}

bool ATouchlineGameMode::PressPenaltyButton(ETouchlineTeam Team, const FVector2D& Stick)
{
	FPenaltyKick& Kick = Restart.Penalty;
	if (!GetPenalty() || Team == Kick.Team || IsBotTeam(Team)) return false;
	// The stick alone is enough. A button on top of it sends him off at once, though not before the taker is on his way.
	if (!Kick.bCommitted) Kick.ChooseSide(Stick, 0.f);
	Kick.bPressed |= Restart.bTaking && !Kick.Choice.IsZero();
	return true;
}

void ATouchlineGameMode::StepPenaltyKeeper(AFootballerCharacter* Keeper, float DeltaTime)
{
	FPenaltyKick& Kick = Restart.Penalty;
	const bool bCpu = IsBotTeam(Keeper->Team);
	const bool bFlight = Phase == EMatchPhase::Playing && !Restart.bBeingStruck;
	const float Sign = TouchlinePitch::AttackSign(Kick.Team);
	if (!Kick.bCommitted)
	{
		if (!bCpu) Kick.ChooseSide(GetTeamInput(Keeper->Team).MoveAxis, DeltaTime);
		const float Tilt = bCpu || Restart.ReadyFor <= 0.f ? 0.f : static_cast<float>(Kick.Choice.X);
		Kick.Lean = FMath::FInterpConstantTo(Kick.Lean, Tilt, DeltaTime, 7.f);

		const AFootballerCharacter* Taker = Restart.Taker.Get();
		const bool bLastStep = Restart.bTaking && Taker && FVector::Dist2D(Taker->GetActorLocation(), Restart.Spot) < 190.f;
		// A person goes with the strike if he has picked a side, and as soon as he does if he has not.
		const float Waits = bCpu ? Kick.Reaction : Kick.Choice.IsZero() ? StillInTime : 0.f;
		if (Kick.bPressed ? bLastStep || bFlight : bFlight && MatchBall->SinceTouched >= Waits)
		{
			if (bCpu && !Kick.bPressed)
			{
				// Read the ball in flight, never the taker's aim.
				const float Left = FMath::Abs(Keeper->GetActorLocation().X - MatchBall->GetActorLocation().X);
				const FVector At = MatchBall->LocationIn(Left / FMath::Max(1.0, FMath::Abs(MatchBall->GetBallVelocity().X)));
				Kick.Choice.X = FMath::Abs(At.Y) < 85.f ? 0.f : Sign * FMath::Sign(At.Y);
				Kick.Choice.Y = At.Z > 135.f ? -1.f : 0.f;
			}
			Kick.bCommitted = true;
			Kick.Lean = 0.f;
			if (FMath::Abs(Kick.Choice.X) > 0.25f)
			{
				// Going late he throws himself all the harder, but the ball has a start.
				const float Late = bFlight && !bCpu ? MatchBall->SinceTouched : 0.f;
				Keeper->DiveTargetYCm = Sign * FMath::Sign(Kick.Choice.X) * (Kick.Across + 150.f * Late);
				Keeper->DiveTimer = 1.1f;
				Keeper->DiveDelay = 0.f;
				Keeper->TriggerMotion(EFootballerMotion::KeeperDive, 1.1f);
			}
		}
	}
	// Before he goes he gives himself away a little.
	const FVector Line(TouchlinePitch::OwnGoalX(Keeper->Team) - Sign * 25.f, Sign * Kick.Lean * 28.f, 0.f);
	MoveTo(Keeper, Line, true, DeltaTime);
}

bool FPenaltyKick::CanReach(const FVector& Body, const FVector& Ball) const
{
	// While a person has not picked a side yet he is on his feet, and may stop what comes straight at him.
	if (!bCommitted && (!bPersonInGoal || !Choice.IsZero())) return false;
	const float Sign = TouchlinePitch::AttackSign(Team);
	if ((Ball.X - Body.X) * Sign > 0.f) return false;
	if (FMath::Abs(Choice.X) <= 0.25f) return true;
	const bool bHigh = Choice.Y < -0.25f;
	if (bHigh ? Ball.Z < 82.f : Ball.Z > Highest) return false;
	// The hands stretch outwards. Behind him only the trunk can make the save.
	return (Ball.Y - Body.Y) * Sign * FMath::Sign(Choice.X) >= -40.f;
}
