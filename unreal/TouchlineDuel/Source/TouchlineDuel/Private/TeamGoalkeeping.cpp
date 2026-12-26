// Goalkeepers: where to stand, when to come, when to dive.
#include "TeamTacticalCoordinator.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<float> CVarReaction(TEXT("td.Football.KeeperReaction"), 0.29f, TEXT("Seconds before a normal goalkeeper moves for a shot."));
	TAutoConsoleVariable<float> CVarGamble(TEXT("td.Football.KeeperGamble"), 0.4f, TEXT("How often a goalkeeper goes one way before he can know, when a shot comes from close in."));
	TAutoConsoleVariable<float> CVarDiveSpeed(TEXT("td.Football.KeeperDiveSpeed"), 330.f, TEXT("How fast a dive carries him across the goal, cm/s."));
}

void UTeamTacticalCoordinator::PlanKeeper(
	AFootballerCharacter* Keeper, const TArray<AFootballerCharacter*>& AllPlayers, const AFootballBall* Ball, FVector2D& OutTarget, float& OutSpeed) const
{
	const ETouchlineTeam Team = Keeper->Team;
	const float GoalX = TouchlinePitch::OwnGoalX(Team);
	const FVector2D BallXY(Ball->GetActorLocation());
	const FBallArrival& Mine = Arrivals[Keeper->PlayerId];
	const AFootballerCharacter* Owner = Ball->OwnerPlayer;

	float Rival = 99.f;
	bool bCovered = false;
	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (!IsValid(Q) || Q->bSentOff || Q == Keeper) continue;
		if (Q->Team != Team) Rival = FMath::Min(Rival, Arrivals[Q->PlayerId].Time);
		else bCovered |= Progress(Team, Q->GetActorLocation().X) < Progress(Team, BallXY.X) - 100.f && FVector2D::Distance(FVector2D(Q->GetActorLocation()), BallXY) < 1200.f;
	}

	// A cross or a through ball he can get to first is his.
	if (!Owner && ShotAge < 0.f && TouchlinePitch::IsInPenaltyBox(Team, Mine.Point) && Mine.Time < Rival - 0.12f && Mine.Time < 2.5f)
	{
		OutTarget = FVector2D(Mine.Point);
		OutSpeed = 850.f;
		return;
	}
	// A shot close enough to stand up to: get behind it.
	const float Reaction = CVarReaction.GetValueOnGameThread() * Keeper->GetWorld()->GetAuthGameMode<ATouchlineGameMode>()->GetLevel(Team).KeeperReaction;
	if (ShotAge >= Reaction)
	{
		for (const FPathPoint& P : BallPath)
		{
			if (FMath::Abs(P.At.X - GoalX) > FMath::Abs(Keeper->GetActorLocation().X - GoalX)) continue;
			OutTarget = FVector2D(Keeper->GetActorLocation().X, FMath::Clamp(P.At.Y, -420.f, 420.f));
			OutSpeed = 780.f;	// on his feet, not flat out as for a loose ball
			return;
		}
	}

	// On the line that halves the angle between ball and posts, further out the further away the ball is.
	const FVector2D ToNear = (FVector2D(GoalX, -TouchlinePitch::GoalHalfWidthCm) - BallXY).GetSafeNormal();
	const FVector2D ToFar = (FVector2D(GoalX, TouchlinePitch::GoalHalfWidthCm) - BallXY).GetSafeNormal();
	const FVector2D Bisector = (ToNear + ToFar).GetSafeNormal();
	const float Range = FVector2D::Distance(BallXY, FVector2D(GoalX, 0.f));
	const float AlongX = GoalX - BallXY.X;
	const FVector2D OnLine(GoalX, FMath::Abs(Bisector.X) > 0.05f ? FMath::Clamp(BallXY.Y + Bisector.Y / Bisector.X * AlongX, -330.f, 330.f) : FMath::Sign(BallXY.Y) * 330.f);
	const bool bAlone = Owner && Owner->Team != Team && !bCovered && Range < 2300.f;
	const float Out = bAlone ? FMath::Clamp(Range * 0.45f, 150.f, 900.f) : FMath::Clamp(60.f + Range * 0.06f, 130.f, 650.f);
	OutTarget = OnLine + (BallXY - OnLine).GetSafeNormal() * FMath::Min(Out, Range * 0.6f);
	const float Side = TouchlinePitch::AttackSign(Team);
	OutTarget.X = Side * FMath::Max(Side * OutTarget.X, -TouchlinePitch::HalfLengthCm + 60.f);
	// Small steps, set on his feet, when somebody is about to shoot.
	OutSpeed = Owner && Owner->Team != Team && Range < 2800.f ? 420.f : 720.f;
}

void UTeamTacticalCoordinator::EvaluateKeeperDive(AFootballerCharacter* Keeper, const AFootballBall* Ball, const TouchlinePitch::FDifficulty& Level) const
{
	constexpr float SeesTheBoot = 0.05f;
	if (!IsValid(Keeper) || !IsValid(Ball) || Ball->OwnerPlayer || Keeper->DiveTimer > 0.f || ShotAge < SeesTheBoot) return;

	// Where does it pass him, and is it going in at all?
	const FVector At = Keeper->GetActorLocation();
	const float GoalX = TouchlinePitch::OwnGoalX(Keeper->Team);
	const float Out = FMath::Abs(At.X - GoalX);
	const FPathPoint* Passing = nullptr;
	const FPathPoint* Crossing = nullptr;
	for (const FPathPoint& P : BallPath)
	{
		if (P.At.X * GoalX < 0.f) continue;
		if (!Passing && FMath::Abs(P.At.X - GoalX) < Out) Passing = &P;
		if (FMath::Abs(P.At.X) >= TouchlinePitch::HalfLengthCm - 40.f) { Crossing = &P; break; }
	}
	if (!Passing || !Crossing || Passing->Time > 0.6f) return;
	if (FMath::Abs(Crossing->At.Y) > TouchlinePitch::GoalHalfWidthCm + 45.f || Crossing->At.Z > TouchlinePitch::CrossbarHeightCm + 35.f) return;

	const float Sharp = CVarReaction.GetValueOnGameThread() * (0.85f + 0.55f * KeeperRead * KeeperRead);	// now and then he sees it late
	const float Reaction = Sharp * Level.KeeperReaction;
	float Across = Passing->At.Y - At.Y;
	if (ShotAge < Reaction)
	{
		// From close in there is no time to wait and see. Sometimes he goes early, more often than not the right way.
		const float Due = ShotAge + Passing->Time;
		const float Gambles = Due > Sharp + 0.2f ? 0.f : CVarGamble.GetValueOnGameThread() * FMath::Clamp((Due - 0.1f) / 0.15f, 0.f, 1.f);
		if (KeeperGuess >= Gambles) return;
		const bool bRight = KeeperGuess < Gambles * 0.65f / Level.KeeperReaction;
		Across = FMath::Sign(Across) * (bRight ? FMath::Max(FMath::Abs(Across), 130.f) : -170.f);
	}
	if (FMath::Abs(Across) < 95.f) return;
	Keeper->DiveTargetYCm = At.Y + FMath::Sign(Across) * FMath::Min(FMath::Abs(Across) - 25.f, CVarDiveSpeed.GetValueOnGameThread() * Level.KeeperReach * Passing->Time);
	Keeper->DiveTimer = 0.7f;
	Keeper->DiveDelay = 0.f;
	Keeper->TriggerMotion(EFootballerMotion::KeeperDive, 0.8f);
}
