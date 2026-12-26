#include "TeamTacticalCoordinator.h"
#include "TouchlineGameMode.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "HAL/IConsoleManager.h"
#include <cfloat>

namespace
{
	FVector2D ToXY(const FVector& V) { return FVector2D(V.X, V.Y); }

	TAutoConsoleVariable<float> CVarTight(TEXT("td.Football.Marking"), 0.3f, TEXT("How closely men are marked near goal, 0 to 1."));

	TAutoConsoleVariable<float> CVarLine(TEXT("td.Football.Line"), 0.5f, TEXT("How far up the defensive line stands, as a share of the way to the ball."));

	constexpr float RunSeconds = 1.8f;
	constexpr float KeepClear = 750.f;	// only the presser and his cover go nearer to an opponent's ball

	bool IsOutfield(const AFootballerCharacter* P) { return IsValid(P) && !P->bSentOff && P->Attributes.Role != EPlayerRole::GK; }
}

UTeamTacticalCoordinator::UTeamTacticalCoordinator()
{
	PrimaryComponentTick.bCanEverTick = false;
}

float UTeamTacticalCoordinator::Progress(ETouchlineTeam Team, float WorldX)
{
	return Team == ETouchlineTeam::Coral ? WorldX + TouchlinePitch::HalfLengthCm : TouchlinePitch::HalfLengthCm - WorldX;
}

FVector2D UTeamTacticalCoordinator::FromProgress(ETouchlineTeam Team, float ProgressCm, float WorldY)
{
	return FVector2D(Team == ETouchlineTeam::Coral ? ProgressCm - TouchlinePitch::HalfLengthCm : TouchlinePitch::HalfLengthCm - ProgressCm, WorldY);
}

float UTeamTacticalCoordinator::DefensiveLine(float BallProgress)
{
	return FMath::Clamp(BallProgress * CVarLine.GetValueOnGameThread() - 250.f, 850.f, 5000.f);
}

float UTeamTacticalCoordinator::LaneDistance2D(const FVector2D& P, const FVector2D& A, const FVector2D& B)
{
	const FVector2D AB = B - A;
	const float T = FMath::Clamp(FVector2D::DotProduct(P - A, AB) / FMath::Max(1.f, AB.SizeSquared()), 0.f, 1.f);
	return FVector2D::Distance(P, A + AB * T);
}

float UTeamTacticalCoordinator::ReachTime(const AFootballerCharacter* Player, const FVector2D& Point)
{
	// Carried on by his momentum while he turns, then a second or so of speeding up.
	const FVector2D From = ToXY(Player->GetActorLocation()) + ToXY(Player->GetVelocity()) * 0.25f;
	const float Distance = FMath::Max(0.f, FVector2D::Distance(From, Point) - 70.f);
	const float Speed = TouchlinePitch::SprintSpeedCm * (0.88f + Player->Attributes.Pace * 0.14f) * 0.95f;
	return 0.15f + Distance / Speed + 0.35f * (1.f - FMath::Exp(-Distance / 250.f));
}

void UTeamTacticalCoordinator::ForgetMatch()
{
	TeamInCharge = ETouchlineTeam::Coral;
	ShotAge = -1.f;
	for (int32 Idx = 0; Idx < 2; ++Idx)
	{
		PresserId[Idx] = RunnerId[Idx] = -1;
		LineCm[Idx] = 2000.f;
		RunTime[Idx] = 0.f;
	}
}

void UTeamTacticalCoordinator::ObserveBall(const AFootballBall* Ball, const TArray<AFootballerCharacter*>& AllPlayers, float DeltaTime)
{
	const AFootballerCharacter* Owner = Ball->OwnerPlayer;
	// Once it has come back off a post or died on the way, it is a loose ball like any other.
	const bool bShot = Ball->bIsActiveShot && !Owner && Ball->GetBallVelocity().Size2D() > 500.0
		&& Ball->GetBallVelocity().X * TouchlinePitch::AttackSign(Ball->LastTouchTeam) > 0.0;
	if (bShot && ShotAge < 0.f)
	{
		KeeperRead = FMath::FRand();
		KeeperGuess = FMath::FRand();
	}
	ShotAge = bShot ? FMath::Max(0.f, ShotAge) + DeltaTime : -1.f;

	BallPath.Reset();
	const FVector Now = Ball->GetActorLocation();
	BallPath.Add({ 0.f, Now });
	if (Owner)
	{
		for (float T = 0.1f; T < 1.05f; T += 0.1f) BallPath.Add({ T, Now + Owner->GetVelocity() * T });
	}
	else
	{
		for (float T = 0.05f; T <= AFootballBall::PathSeconds; T += 0.05f)
		{
			const FVector At = Ball->LocationIn(T);
			BallPath.Add({ T, At });
			if (FMath::Abs(At.X) > TouchlinePitch::HalfLengthCm + 30.f || FMath::Abs(At.Y) > TouchlinePitch::HalfWidthCm + 30.f) break;
		}
	}

	float Soonest[2] = { 99.f, 99.f };
	for (const AFootballerCharacter* P : AllPlayers)
	{
		if (!IsValid(P)) continue;
		FBallArrival& M = Arrivals[P->PlayerId];
		M = FBallArrival();
		if (P->bSentOff) continue;
		const bool bHands = P->Attributes.Role == EPlayerRole::GK && TouchlinePitch::IsInPenaltyBox(P->Team, Now);
		const float Late = P->ActionCooldown + P->DispossessedCooldown;
		for (const FPathPoint& B : BallPath)
		{
			if (B.At.Z > (bHands ? 250.f : 185.f)) continue;
			M.Point = B.At;
			M.Time = FMath::Max(B.Time, Late + ReachTime(P, ToXY(B.At)));
			if (M.Time <= B.Time) break;
		}
		if (M.Time >= 99.f)
		{
			// Out of everybody's reach for as long as can be seen: that is where to go meanwhile.
			M.Point = BallPath.Last().At;
			M.Time = FMath::Max(BallPath.Last().Time, Late + ReachTime(P, ToXY(M.Point)));
		}
		if (P != Owner) Soonest[TouchlinePitch::TeamIndex(P->Team)] = FMath::Min(Soonest[TouchlinePitch::TeamIndex(P->Team)], M.Time);
	}

	// A loose ball belongs to whoever had it until the other side is clearly quicker to it.
	const int32 Had = TouchlinePitch::TeamIndex(TeamInCharge);
	if (Owner) TeamInCharge = Owner->Team;
	else if (Ball->bHasActivePass) TeamInCharge = Ball->PassTeam;
	else if (Soonest[1 - Had] + 0.3f < Soonest[Had]) TeamInCharge = Had == 0 ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
}

void UTeamTacticalCoordinator::ObserveSpot(const FVector& Spot, const TArray<AFootballerCharacter*>& AllPlayers)
{
	for (const AFootballerCharacter* P : AllPlayers)
	{
		if (!IsValid(P)) continue;
		FBallArrival& M = Arrivals[P->PlayerId];
		M.Point = Spot;
		M.Time = ReachTime(P, ToXY(Spot));
	}
}

FVector2D UTeamTacticalCoordinator::ChooseOpenPosition(
	const AFootballerCharacter* Player, TConstArrayView<FVector2D> Candidates, const AFootballerCharacter* Carrier, const TArray<AFootballerCharacter*>& AllPlayers)
{
	FVector2D Best = Candidates[0];
	float BestScore = -FLT_MAX;
	for (FVector2D Spot : Candidates)
	{
		Spot.X = FMath::Clamp(Spot.X, -TouchlinePitch::HalfLengthCm + 450.f, TouchlinePitch::HalfLengthCm - 450.f);
		Spot.Y = FMath::Clamp(Spot.Y, -TouchlinePitch::HalfWidthCm + 250.f, TouchlinePitch::HalfWidthCm - 250.f);

		float Score = Carrier ? PassSpaceScore(Carrier, Spot, AllPlayers) : 0.f;
		for (const AFootballerCharacter* Q : AllPlayers)
		{
			if (!IsValid(Q) || Q->bSentOff || Q->Team != Player->Team || Q == Player) continue;
			Score -= FMath::Max(0.f, 80.f - FVector2D::Distance(ToXY(Q->GetActorLocation()), Spot) / TouchlinePitch::SimToCm) * 0.8f;
		}
		Score -= FVector2D::Distance(ToXY(Player->GetActorLocation()), Spot) / TouchlinePitch::SimToCm * 0.06f;
		if (Score > BestScore)
		{
			BestScore = Score;
			Best = Spot;
		}
	}
	return Best;
}

FVector2D UTeamTacticalCoordinator::DefendPlace(const AFootballerCharacter* Player, const FVector2D& Ball, float Line)
{
	const int32 N = Player->Attributes.SquadNumber;
	const float BallU = Progress(Player->Team, Ball.X);
	const float HomeY = Player->Attributes.HomePositionCm.Y;
	// The whole block slides across with the ball and closes up.
	const float Y = HomeY * 0.62f + Ball.Y * 0.4f;
	if (N <= 5) return FromProgress(Player->Team, Line, Y);
	if (N <= 9) return FromProgress(Player->Team, FMath::Min(Line + (N == 7 || N == 8 ? 950.f : 1100.f), FMath::Max(BallU + 250.f, Line + 500.f)), Y);
	// One forward screens in front of their midfield, the other stays up as the way out.
	return FromProgress(Player->Team, FMath::Clamp(BallU + (N == 10 ? -300.f : 350.f), Line + 1700.f, Line + 2900.f), HomeY * 0.6f + Ball.Y * 0.35f);
}

FVector2D UTeamTacticalCoordinator::AttackPlace(const AFootballerCharacter* Player, const FVector2D& Ball, float OnsideCm, ETacticalIntent& OutIntent)
{
	const ETouchlineTeam Team = Player->Team;
	const int32 N = Player->Attributes.SquadNumber;
	const float BallU = Progress(Team, Ball.X);
	const float Side = Player->Attributes.HomePositionCm.Y < 0.f ? -1.f : 1.f;
	const bool bBallSide = Side * Ball.Y > 500.f;
	const bool bHolds = FMath::Abs(Ball.Y) > 500.f ? bBallSide : N == 8;	// of the two in midfield, the one who stays behind the ball
	const float BallSide = Ball.Y < 0.f ? -1.f : 1.f;
	const float End = TouchlinePitch::LengthCm;
	const bool bCross = BallU > 7700.f && FMath::Abs(Ball.Y) > 1300.f;
	float U = BallU, Y = 0.f;
	OutIntent = ETacticalIntent::Shape;

	switch (N)
	{
	case 3: case 4:
		U = FMath::Clamp(BallU - 1700.f, 1000.f, 5300.f);
		Y = Side * (BallU < 3500.f ? 1250.f : 750.f) + Ball.Y * 0.15f;
		break;
	case 2: case 5:
		U = FMath::Clamp(BallU - (bBallSide ? 350.f : 1100.f), 1500.f, 7600.f);
		Y = Side * (bBallSide ? 2850.f : 1900.f);
		if (bBallSide && BallU > 5000.f) OutIntent = ETacticalIntent::Overlap;
		break;
	case 6: case 9:
		U = FMath::Clamp(BallU + 900.f, 3600.f, End - 700.f);
		Y = Side * 2750.f;
		OutIntent = ETacticalIntent::WideRun;
		if (bCross && !bBallSide)
		{
			U = End - 850.f;
			Y = Side * 750.f;
		}
		break;
	case 7: case 8:
		// One behind the ball, one between their lines.
		U = FMath::Clamp(BallU + (bHolds ? -900.f : 800.f), 2000.f, End - 1650.f);
		Y = Side * 750.f + Ball.Y * 0.4f;
		OutIntent = ETacticalIntent::ShowForPass;
		if (bCross)
		{
			U = End - (N == 8 ? 1500.f : 2200.f);
			Y = Side * 250.f;
		}
		break;
	default:
		if (bCross)
		{
			U = N == 10 ? End - 620.f : End - 950.f;
			Y = N == 10 ? BallSide * 260.f : -BallSide * 260.f;
			OutIntent = ETacticalIntent::ChannelRun;
		}
		else if (N == 10)
		{
			U = FMath::Min(OnsideCm - 40.f, FMath::Max(BallU + 1900.f, 5600.f));
			Y = Side * 550.f + Ball.Y * 0.25f;
			OutIntent = ETacticalIntent::ChannelRun;
		}
		else
		{
			U = FMath::Clamp(BallU + 1100.f, 4600.f, OnsideCm - 250.f);
			Y = Side * 450.f + Ball.Y * 0.5f;
			OutIntent = ETacticalIntent::DropForPass;
		}
	}
	if (!bCross && BallU > 6700.f)
	{
		// Ball in the last third: men on the shoulder of the last defender and one on the edge of the box.
		const float LastMan = FMath::Min(OnsideCm - 60.f, End - 700.f);
		if ((N == 6 || N == 9) && !bBallSide) { U = LastMan; Y = Side * 1150.f; }
		else if (N == 10) { U = LastMan; Y = BallSide * 450.f; OutIntent = ETacticalIntent::ChannelRun; }
		else if (N == 11) { U = LastMan - 150.f; Y = -BallSide * 350.f; OutIntent = ETacticalIntent::ChannelRun; }
		else if ((N == 7 || N == 8) && !bHolds) { U = FMath::Clamp(BallU + 500.f, 7700.f, End - 1800.f); Y = Side * 350.f + Ball.Y * 0.3f; }
	}
	return FromProgress(Team, U, Y);
}

void UTeamTacticalCoordinator::UpdateRun(
	ETouchlineTeam Team, const AFootballerCharacter* Owner, const TArray<AFootballerCharacter*>& Outfield, const TArray<AFootballerCharacter*>& AllPlayers, float DeltaTime)
{
	const int32 Idx = TouchlinePitch::TeamIndex(Team);
	FTeamTacticalContext& Ctx = Contexts[Idx];
	RunTime[Idx] -= DeltaTime;
	for (AFootballerCharacter* P : Outfield)
	{
		if (RunTime[Idx] > 0.f && P->PlayerId == RunnerId[Idx]) Ctx.LineBreakingRunner = P;
	}
	if (AFootballerCharacter* Runner = Ctx.LineBreakingRunner)
	{
		// Gone too early, or the moment has passed: check back.
		if (Runner == Owner || Progress(Team, Runner->GetActorLocation().X) > Ctx.OnsideProgressCm + 120.f)
		{
			Ctx.LineBreakingRunner = nullptr;
			RunTime[Idx] = 0.f;
		}
		return;
	}
	if (RunTime[Idx] > -0.8f || !Owner) return;

	// Start when the passer has his head up and a moment to play it.
	const float Sign = TouchlinePitch::AttackSign(Team);
	const float OwnerU = Progress(Team, Owner->GetActorLocation().X);
	if (Owner->PossessionTime < 0.15f || Sign * Owner->GetActorForwardVector().X < 0.2f || OwnerU < 3000.f || Ctx.OnsideProgressCm > TouchlinePitch::LengthCm - 1300.f) return;
	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (IsOutfield(Q) && Q->Team != Team && FVector::Dist2D(Q->GetActorLocation(), Owner->GetActorLocation()) < 230.f) return;
	}
	float Best = -0.35f;	// as long as he has a head start on whoever is nearest to where he is going
	for (AFootballerCharacter* P : Outfield)
	{
		const float U = Progress(Team, P->GetActorLocation().X);
		const float Gap = FVector::Dist2D(P->GetActorLocation(), Owner->GetActorLocation());
		if (P == Owner || P->Attributes.SquadNumber < 6 || U < OwnerU + 250.f || U < Ctx.OnsideProgressCm - 900.f || U > Ctx.OnsideProgressCm || Gap > 3000.f) continue;
		for (const float Shift : { -700.f, -350.f, 0.f, 350.f, 700.f })
		{
			const FVector2D To = FromProgress(Team, FMath::Min(Ctx.OnsideProgressCm + 1100.f, TouchlinePitch::LengthCm - 450.f),
				FMath::Clamp(P->GetActorLocation().Y * 0.9f + Shift, -2700.f, 2700.f));
			float Rival = 9.f;
			for (const AFootballerCharacter* Q : AllPlayers)
			{
				if (IsOutfield(Q) && Q->Team != Team) Rival = FMath::Min(Rival, ReachTime(Q, To));
			}
			const float Score = Rival - ReachTime(P, To) + (P->Attributes.SquadNumber >= 10 ? 0.1f : 0.f);
			if (Score > Best)
			{
				Best = Score;
				RunnerId[Idx] = P->PlayerId;
				RunTime[Idx] = RunSeconds;
				RunTarget[Idx] = To;
				Ctx.LineBreakingRunner = P;
				P->PlanRefreshTimer = 0.f;
			}
		}
	}
}

float UTeamTacticalCoordinator::TimeToAffectPlay(const AFootballerCharacter* Player, const AFootballBall* Ball) const
{
	const AFootballerCharacter* Owner = Ball->OwnerPlayer;
	if (!Owner || Owner->Team == Player->Team) return Arrivals[Player->PlayerId].Time;
	// Against a carrier it is the way to goal that has to be reached; chasing from behind is second best.
	const FVector2D Carrier = ToXY(Owner->GetActorLocation()) + ToXY(Owner->GetVelocity()) * 0.4f;
	const FVector2D ToGoal = (FVector2D(TouchlinePitch::OwnGoalX(Player->Team), 0.f) - Carrier).GetSafeNormal();
	const bool bBeaten = FVector2D::DotProduct(ToXY(Player->GetActorLocation()) - Carrier, ToGoal) < -50.f;
	return ReachTime(Player, Carrier + ToGoal * 190.f) + (bBeaten ? 0.5f : 0.f);
}

void UTeamTacticalCoordinator::UpdateTeamContext(
	ETouchlineTeam Team,
	const TArray<AFootballerCharacter*>& AllPlayers,
	const AFootballBall* Ball,
	bool bIsBotTeam,
	AFootballerCharacter* HumanSelected,
	const FFootballerInputState& HumanInput,
	float DeltaTime)
{
	const int32 Idx = TouchlinePitch::TeamIndex(Team);
	FTeamTacticalContext& Ctx = Contexts[Idx];
	Ctx = FTeamTacticalContext{};
	Ctx.Team = Team;
	Ctx.bTeamHasPossession = TeamInCharge == Team;

	const FVector BallLoc = Ball->GetActorLocation();
	const FVector2D BallXY = ToXY(BallLoc);
	const float BallU = Progress(Team, BallLoc.X);
	AFootballerCharacter* Owner = Ball->OwnerPlayer;
	Ctx.OnsideProgressCm = FMath::Max3(ComputeOffsideLineProgressCm(Team, AllPlayers), BallU, TouchlinePitch::HalfLengthCm);

	TArray<AFootballerCharacter*> Outfield;
	for (AFootballerCharacter* P : AllPlayers)
	{
		if (IsOutfield(P) && P->Team == Team) Outfield.Add(P);
	}

	// Who goes to the ball. The team mates of a person who is on his way there himself leave it to him.
	const bool bManual = !bIsBotTeam && IsValid(HumanSelected);
	bool bHumanEngaged = bManual && FVector::Dist2D(HumanSelected->GetActorLocation(), BallLoc) < 950.f && HumanInput.MoveAxis.Size() > 0.15f
		&& !HumanSelected->IsDown() && HumanSelected->Attributes.Role != EPlayerRole::GK;
	if (bHumanEngaged && Owner && Owner->Team != Team)
	{
		// Running somewhere else he is not the one who goes to the ball. Close to it, any way he moves is part of the duel.
		const FVector2D ToCarrier = ToXY(Owner->GetActorLocation()) + ToXY(Owner->GetVelocity()) * 0.4f - ToXY(HumanSelected->GetActorLocation());
		const bool bWas = PresserId[Idx] == HumanSelected->PlayerId;
		bHumanEngaged = ToCarrier.Size() < 350.f || FVector2D::DotProduct(ToCarrier.GetSafeNormal(), HumanInput.MoveAxis.GetSafeNormal()) > (bWas ? -0.1f : 0.2f);
	}
	float Best = FLT_MAX;
	for (AFootballerCharacter* P : Outfield)
	{
		if (P->IsDown() || (bManual && P == HumanSelected)) continue;
		const float Time = TimeToAffectPlay(P, Ball) - (P->PlayerId == PresserId[Idx] ? 0.25f : 0.f) - (P == Ball->IntendedReceiver ? 0.4f : 0.f);
		if (Time < Best) { Best = Time; Ctx.Presser = P; }
	}
	if (bHumanEngaged) Ctx.Presser = HumanSelected;
	PresserId[Idx] = Ctx.Presser ? Ctx.Presser->PlayerId : -1;

	const FVector2D CoverPoint = BallXY + (FVector2D(TouchlinePitch::OwnGoalX(Team), 0.f) - BallXY).GetSafeNormal() * 700.f;
	Best = FLT_MAX;
	for (AFootballerCharacter* P : Outfield)
	{
		if (P == Ctx.Presser || (bManual && P == HumanSelected)) continue;
		// Centre backs leave the line only when there is nobody else.
		const float Gap = FVector2D::Distance(ToXY(P->GetActorLocation()), CoverPoint) + (P->Attributes.Role == EPlayerRole::CB ? 350.f : 0.f);
		if (Gap < Best) { Best = Gap; Ctx.Cover = P; }
	}

	float BackFour = 0.f;
	int32 Backs = 0;
	for (const AFootballerCharacter* P : Outfield)
	{
		if (P->Attributes.Role != EPlayerRole::CB) continue;
		BackFour += Progress(Team, P->GetActorLocation().X);
		++Backs;
	}

	if (Ctx.bTeamHasPossession)
	{
		if (Backs > 0) LineCm[Idx] = BackFour / Backs;
		UpdateRun(Team, Owner && Owner->Team == Team ? Owner : nullptr, Outfield, AllPlayers, DeltaTime);
		if (!Owner) return;

		// The three nearest offer him a way out to the side, forwards and back.
		TSet<int32> Taken;
		auto PickSupport = [&](ETacticalIntent Intent) -> AFootballerCharacter*
		{
			AFootballerCharacter* Nearest = nullptr;
			float NearestGap = 2300.f;
			for (AFootballerCharacter* P : Outfield)
			{
				if (P == Owner || P == Ctx.LineBreakingRunner || Taken.Contains(P->PlayerId)) continue;
				const float Gap = FVector::Dist2D(P->GetActorLocation(), Owner->GetActorLocation()) + (P->Attributes.Role == EPlayerRole::CB ? 500.f : 0.f)
					- (P->TacticalIntent == Intent ? 500.f : 0.f);
				if (Gap < NearestGap) { NearestGap = Gap; Nearest = P; }
			}
			if (Nearest) Taken.Add(Nearest->PlayerId);
			return Nearest;
		};
		Ctx.WallPassOption = PickSupport(ETacticalIntent::WallPassOption);
		Ctx.ForwardDiagonal = PickSupport(ETacticalIntent::ForwardDiagonal);
		Ctx.RecycleOption = PickSupport(ETacticalIntent::RecycleOption);
		return;
	}

	// The line: one height for all four, dropping off with the deepest runner but not all the way to the goal.
	RunTime[Idx] = FMath::Min(RunTime[Idx], 0.f);
	TArray<AFootballerCharacter*> Threats;
	float Deepest = TouchlinePitch::LengthCm;
	for (AFootballerCharacter* P : AllPlayers)
	{
		if (!IsOutfield(P) || P->Team == Team || P == Owner) continue;
		Threats.Add(P);
		Deepest = FMath::Min(Deepest, Progress(Team, P->GetActorLocation().X + P->GetVelocity().X * 0.4f));
	}
	float Wanted = DefensiveLine(BallU);
	Wanted = FMath::Clamp(FMath::Min(Wanted, Deepest - 60.f), FMath::Max(550.f, Wanted - 900.f), Wanted);
	LineCm[Idx] += FMath::Clamp(Wanted - LineCm[Idx], -640.f * DeltaTime, 420.f * DeltaTime);

	Threats.Sort([&](const AFootballerCharacter& A, const AFootballerCharacter& B)
	{
		return Progress(Team, A.GetActorLocation().X) < Progress(Team, B.GetActorLocation().X);
	});
	TSet<int32> Busy;
	for (AFootballerCharacter* Threat : Threats)
	{
		const FVector2D At = ToXY(Threat->GetActorLocation());
		if (Progress(Team, At.X) > LineCm[Idx] + 1900.f) break;
		AFootballerCharacter* Marker = nullptr;
		float BestCost = 1300.f;
		for (AFootballerCharacter* P : Outfield)
		{
			if ((bManual && P == HumanSelected) || P->Attributes.SquadNumber >= 10 || P == Ctx.Presser || P == Ctx.Cover || Busy.Contains(P->PlayerId)) continue;
			const float Cost = FVector2D::Distance(DefendPlace(P, BallXY, LineCm[Idx]), At) + FVector2D::Distance(ToXY(P->GetActorLocation()), At) * 0.4f;
			if (Cost < BestCost) { BestCost = Cost; Marker = P; }
		}
		if (!Marker) continue;
		Busy.Add(Marker->PlayerId);
		Ctx.RunnerMarks.Add(Marker->PlayerId, Threat);
	}
}

void UTeamTacticalCoordinator::PlanPlayerMovement(AFootballerCharacter* Player, const TArray<AFootballerCharacter*>& AllPlayers, const AFootballBall* Ball)
{
	if (!IsValid(Player) || !IsValid(Ball) || Player->bSentOff) return;

	const ETouchlineTeam Team = Player->Team;
	const int32 Idx = TouchlinePitch::TeamIndex(Team);
	const FTeamTacticalContext& Ctx = Contexts[Idx];
	const float Sign = TouchlinePitch::AttackSign(Team);
	const FVector2D Me = ToXY(Player->GetActorLocation());
	const FVector2D BallXY = ToXY(Ball->GetActorLocation());
	const float BallU = Progress(Team, BallXY.X);
	const FVector2D OwnGoal(TouchlinePitch::OwnGoalX(Team), 0.f);
	const AFootballerCharacter* Owner = Ball->OwnerPlayer;
	const FBallArrival& Meeting = Arrivals[Player->PlayerId];
	const ATouchlineGameMode* Match = Player->GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	const TouchlinePitch::FDifficulty Level = Match->GetLevel(Team);

	FVector2D Target = Me;
	float Speed = 520.f;
	bool bAtOnce = false;	// follow the target without smoothing
	ETacticalIntent Intent = ETacticalIntent::Shape;

	if (Player->Attributes.Role == EPlayerRole::GK && Owner != Player)
	{
		PlanKeeper(Player, AllPlayers, Ball, Target, Speed);
		bAtOnce = true;
		Intent = ETacticalIntent::Keeper;
	}
	else if (Owner == Player)
	{
		FVector2D Way(Sign, 0.f);
		if (Player->Attributes.Role != EPlayerRole::GK) BestCarry(Player, AllPlayers, Way);
		Target = Me + Way * (Player->Attributes.Role == EPlayerRole::GK ? 0.f : 900.f);
		float Room = 2000.f;
		for (const AFootballerCharacter* Q : AllPlayers)
		{
			if (!IsValid(Q) || Q->bSentOff || Q->Team == Team) continue;
			// Slowing down for a man who is only chasing him lets that man catch up.
			if (Level.Poise > 0.f && FVector2D::DotProduct(ToXY(Q->GetActorLocation()) - Me, Way) < -50.f) continue;
			Room = FMath::Min(Room, LaneDistance2D(ToXY(Q->GetActorLocation()), Me, Me + Way * 1100.f));
		}
		Speed = Room > 420.f ? 720.f : 500.f;
		bAtOnce = true;
		Intent = ETacticalIntent::Carry;
	}
	else if (!Owner && (Player == Ctx.Presser || Ball->IntendedReceiver == Player))
	{
		// Loose ball or a pass on its way. Without a chance to cut it out, arrive with the receiver, goal side.
		Target = ToXY(Meeting.Point);
		Speed = 850.f;
		Intent = Ball->IntendedReceiver == Player ? ETacticalIntent::Receive : ETacticalIntent::Contest;
		if (const AFootballerCharacter* Receiver = Ball->IntendedReceiver; Receiver && Receiver->Team != Team && Arrivals[Receiver->PlayerId].Time < Meeting.Time + Level.StepInSec)
		{
			const FVector2D There = ToXY(Arrivals[Receiver->PlayerId].Point);
			Target = There + (OwnGoal - There).GetSafeNormal() * 200.f;
			Intent = ETacticalIntent::Press;
		}
		if (Ball->bHasActivePass && Ball->PassTeam != Team && !Match->IsBotTeam(Ball->PassTeam) && Ball->SinceTouched < 0.28f * Level.Reaction)
		{
			// He has to see where a person has played it before he can set off after it.
			Target = Me + ToXY(Player->GetVelocity()) * 0.4f;
		}
		bAtOnce = true;
	}
	else if (!Ctx.bTeamHasPossession && Player == Ctx.Presser)
	{
		// Get goal side quickly, then jockey at arm's length and wait for the ball to run loose.
		const FVector2D Carrier = Owner ? ToXY(Owner->GetActorLocation()) : BallXY;
		const FVector2D Moving = Owner ? ToXY(Owner->GetVelocity()) : FVector2D::ZeroVector;
		const FVector2D GoalWay = (OwnGoal - Carrier).GetSafeNormal();
		const float Gap = FVector2D::Distance(Me, Carrier);
		const bool bGoalSide = FVector2D::DotProduct(Me - Carrier, GoalWay) > 40.f;
		// Up to 2 m further off in the other half: there he shepherds, near his own goal he presses.
		Target = Carrier + Moving * FMath::Clamp(Gap / 1500.f, 0.1f, 0.6f) + GoalWay * ((Gap < 450.f ? 150.f : 210.f) + Level.StandOffCm + 200.f * (1.f - Level.Pressing) * FMath::Clamp((BallU - 4500.f) / 2500.f, 0.f, 1.f));
		Speed = bGoalSide && Gap < 450.f ? 560.f : 850.f;
		if (!bGoalSide && Gap < 320.f && Owner)
		{
			// No legal tackle through his back: go round the ball side.
			const FVector2D Forward = ToXY(Owner->GetActorForwardVector()).GetSafeNormal();
			const FVector2D Side(-Forward.Y, Forward.X);
			Target = Carrier + Side * (FVector2D::DotProduct(Side, Me - Carrier) >= 0.f ? 150.f : -150.f) + Forward * 80.f;
		}
		bAtOnce = true;
		Intent = ETacticalIntent::Press;
	}
	else if (!Ctx.bTeamHasPossession && Player == Ctx.Cover)
	{
		Target = BallXY + (OwnGoal - BallXY).GetSafeNormal() * FMath::Min(FMath::Lerp(700.f, 420.f, Level.Pressing), FVector2D::Distance(OwnGoal, BallXY) * 0.5f);
		Target.Y += FMath::Sign(Player->Attributes.HomePositionCm.Y) * 180.f;
		Speed = 700.f;
		Intent = ETacticalIntent::Cover;
	}
	else if (Ctx.bTeamHasPossession)
	{
		if (Player == Ctx.LineBreakingRunner)
		{
			Target = RunTarget[Idx];
			Speed = 860.f;
			bAtOnce = true;
			Intent = ETacticalIntent::LineBreakingRun;
		}
		else
		{
			const bool bSupport = Owner && (Player == Ctx.WallPassOption || Player == Ctx.ForwardDiagonal || Player == Ctx.RecycleOption);
			if (bSupport)
			{
				const FVector2D Carrier = ToXY(Owner->GetActorLocation());
				const float Side = Player->Attributes.HomePositionCm.Y < Carrier.Y ? -1.f : 1.f;
				if (Player == Ctx.WallPassOption)
				{
					Target = Carrier + FVector2D(Sign * 100.f, Side * 950.f);
					Intent = ETacticalIntent::WallPassOption;
				}
				else if (Player == Ctx.ForwardDiagonal)
				{
					Target = Carrier + FVector2D(Sign * 1150.f, Side * 650.f);
					Intent = ETacticalIntent::ForwardDiagonal;
				}
				else
				{
					Target = Carrier + FVector2D(-Sign * 1100.f, -Side * 550.f);
					Intent = ETacticalIntent::RecycleOption;
				}
				// Nobody leaves his part of the pitch altogether to help.
				ETacticalIntent Unused;
				Target = FMath::Lerp(Target, AttackPlace(Player, BallXY, Ctx.OnsideProgressCm, Unused), 0.3f);
				Speed = 640.f;
			}
			else
			{
				Target = AttackPlace(Player, BallXY, Ctx.OnsideProgressCm, Intent);
				Speed = Intent == ETacticalIntent::Overlap || Intent == ETacticalIntent::ChannelRun ? 760.f : 600.f;
			}
			if (Player->PassAndMoveTimer > 2.2f && Intent != ETacticalIntent::RecycleOption)
			{
				Target = ToXY(Player->PassAndMoveTargetCm);
				Speed = 760.f;
				Intent = ETacticalIntent::PassAndMove;
			}
			const float Out = Target.Y < 0.f ? -1.f : 1.f;
			Target = ChooseOpenPosition(Player, { Target, Target + FVector2D(-Sign * 350.f, Out * 300.f), Target + FVector2D(Sign * 350.f, -Out * 300.f),
				Target + FVector2D(0.f, 450.f), Target - FVector2D(0.f, 450.f) }, Owner, AllPlayers);
			if (Progress(Team, Target.X) > Ctx.OnsideProgressCm - 40.f) Target = FromProgress(Team, Ctx.OnsideProgressCm - 60.f, Target.Y);
		}
	}
	else
	{
		Target = DefendPlace(Player, BallXY, LineCm[Idx]);
		Speed = 620.f;
		if (const TObjectPtr<AFootballerCharacter>* Found = Ctx.RunnerMarks.Find(Player->PlayerId))
		{
			const FVector2D Mark = ToXY((*Found)->GetActorLocation()) + ToXY((*Found)->GetVelocity()) * 0.3f;
			const FVector2D GoalSide = Mark + (OwnGoal - Mark).GetSafeNormal() * 140.f;
			// Close to goal stay with the man. Further out hold the line and only shade towards him.
			const float Tight = FMath::GetMappedRangeValueClamped(FVector2D(4500.f, 2300.f), FVector2D(0.35f, CVarTight.GetValueOnGameThread()), BallU) + 0.4f * Level.Pressing;
			const bool bBack = Player->Attributes.SquadNumber <= 5;
			Target.Y = FMath::Lerp(Target.Y, GoalSide.Y, Tight);
			const float MarkU = Progress(Team, GoalSide.X);
			const float U = Progress(Team, Target.X);
			Target.X = FromProgress(Team, bBack ? FMath::Lerp(U, FMath::Min(U, MarkU), BallU < 2600.f ? 1.f : 0.25f) : FMath::Lerp(U, MarkU, Tight * 0.7f), 0.f).X;
			Intent = ETacticalIntent::TrackRunner;
		}
		// Recovering is worth a sprint.
		if (Progress(Team, Me.X) > Progress(Team, Target.X) + 500.f) Speed = 850.f;
		if (BallU > 2300.f)
		{
			const FVector2D Away = Target - BallXY;
			if (Away.Size() < KeepClear) Target = BallXY + (Away.IsNearlyZero() ? (OwnGoal - BallXY) : Away).GetSafeNormal() * KeepClear;
		}
	}

	Player->TacticalIntent = Intent;
	// Whoever has to come back onside does it without delay.
	bAtOnce |= Ctx.bTeamHasPossession && Player != Owner && Progress(Team, Player->TacticalTargetCm.X) > Ctx.OnsideProgressCm && Progress(Team, Target.X) <= Ctx.OnsideProgressCm;
	const float Follow = bAtOnce ? 1.f : 0.55f;
	Player->TacticalTargetCm = FVector(
		FMath::Clamp(FMath::Lerp(Player->TacticalTargetCm.X, Target.X, Follow), -TouchlinePitch::HalfLengthCm + 60.f, TouchlinePitch::HalfLengthCm - 60.f),
		FMath::Clamp(FMath::Lerp(Player->TacticalTargetCm.Y, Target.Y, Follow), -TouchlinePitch::HalfWidthCm + 60.f, TouchlinePitch::HalfWidthCm - 60.f), 0.f);
	Player->TacticalTargetSpeedCm = Speed;
	Player->PlanRefreshTimer = bAtOnce ? 0.f : 0.18f + (Player->PlayerId * 13 % 10) / 100.f;
}

AFootballerCharacter* UTeamTacticalCoordinator::FindBestDefenderForSwitch(
	ETouchlineTeam Team,
	const TArray<AFootballerCharacter*>& AllPlayers,
	const AFootballBall* Ball,
	const TArray<const AFootballerCharacter*>& Except) const
{
	AFootballerCharacter* Best = nullptr;
	float BestTime = FLT_MAX;
	for (AFootballerCharacter* P : AllPlayers)
	{
		if (!IsOutfield(P) || P->IsDown() || P->Team != Team || Except.Contains(P)) continue;
		const float Time = TimeToAffectPlay(P, Ball);
		if (Time < BestTime) { BestTime = Time; Best = P; }
	}
	return Best;
}

AFootballerCharacter* UTeamTacticalCoordinator::FindTeamMateTowards(const AFootballerCharacter* From, const FVector2D& Way, const TArray<AFootballerCharacter*>& AllPlayers)
{
	AFootballerCharacter* Best = nullptr;
	float BestCost = FLT_MAX;
	for (AFootballerCharacter* P : AllPlayers)
	{
		if (!IsOutfield(P) || P->IsDown() || P->Team != From->Team || P == From) continue;
		const FVector2D Delta = ToXY(P->GetActorLocation() - From->GetActorLocation());
		const float Off = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector2D::DotProduct(Delta.GetSafeNormal(), Way.GetSafeNormal()), -1.0, 1.0)));
		if (Off > 70.f) continue;
		// Fifteen degrees weigh as much as 25 m.
		const float Cost = Off / 15.f + Delta.Size() / 2500.f;
		if (Cost < BestCost) { BestCost = Cost; Best = P; }
	}
	return Best;
}

float UTeamTacticalCoordinator::ComputeOffsideLineProgressCm(
	ETouchlineTeam AttackingTeam,
	const TArray<AFootballerCharacter*>& AllPlayers) const
{
	TArray<float> DefenderProgress;
	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (IsValid(Q) && !Q->bSentOff && Q->Team != AttackingTeam)
		{
			DefenderProgress.Add(Progress(AttackingTeam, Q->GetActorLocation().X));
		}
	}
	DefenderProgress.Sort([](float A, float B) { return A > B; });
	return DefenderProgress.Num() >= 2 ? DefenderProgress[1] : TouchlinePitch::LengthCm;
}

TSet<int32> UTeamTacticalCoordinator::ComputeOffsidePlayerIds(
	ETouchlineTeam AttackingTeam,
	const AFootballerCharacter* Passer,
	const TArray<AFootballerCharacter*>& AllPlayers,
	const AFootballBall* Ball) const
{
	TSet<int32> OutIds;
	if (!IsValid(Ball)) return OutIds;

	const float BallProg = Progress(AttackingTeam, Ball->GetActorLocation().X);
	const float Offside = FMath::Max3(ComputeOffsideLineProgressCm(AttackingTeam, AllPlayers), BallProg, TouchlinePitch::HalfLengthCm);

	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (IsValid(Q) && !Q->bSentOff && Q->Team == AttackingTeam && Q != Passer)
		{
			if (Progress(AttackingTeam, Q->GetActorLocation().X) > Offside + 30.f)
			{
				OutIds.Add(Q->PlayerId);
			}
		}
	}
	return OutIds;
}

void UTeamTacticalCoordinator::PlanRestart(
	ESetPieceKind Kind,
	ETouchlineTeam Team,
	const FVector& Spot,
	const AFootballerCharacter* Taker,
	const TArray<AFootballerCharacter*>& AllPlayers,
	TMap<int32, FVector>& OutPlaces) const
{
	const FVector2D BallXY = ToXY(Spot);
	const float SpotU = Progress(Team, Spot.X);
	const float End = TouchlinePitch::LengthCm;
	const float SpotSide = Spot.Y < 0.f ? -1.f : 1.f;
	const ETouchlineTeam Other = Team == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
	const bool bIntoBox = Kind == ESetPieceKind::Corner || (Kind == ESetPieceKind::FreeKick && SpotU > End - 4200.f);
	const bool bShot = Kind == ESetPieceKind::FreeKick && FVector2D::Distance(BallXY, FVector2D(TouchlinePitch::AttackGoalX(Team), 0.f)) < 2900.f;
	const float LineU = bIntoBox ? FMath::Min(End - 850.f, FMath::Max(SpotU, End - 1650.f)) : 0.f;
	const float OnsideU = FMath::Max3(ComputeOffsideLineProgressCm(Team, AllPlayers), SpotU, TouchlinePitch::HalfLengthCm);
	TArray<TPair<const AFootballerCharacter*, FVector2D>> Attackers;
	TMap<int32, FVector2D> Places;

	for (const AFootballerCharacter* P : AllPlayers)
	{
		if (!IsOutfield(P) || P->Team != Team || P == Taker) continue;
		const int32 N = P->Attributes.SquadNumber;
		const float Side = P->Attributes.HomePositionCm.Y < 0.f ? -1.f : 1.f;
		ETacticalIntent Unused;
		FVector2D At = AttackPlace(P, BallXY, OnsideU, Unused);
		if (Kind == ESetPieceKind::Penalty)
		{
			At = FromProgress(Team, N <= 5 ? 6000.f : End - 1900.f - (N % 2) * 250.f, N <= 5 ? P->Attributes.HomePositionCm.Y * 0.5f : (N - 8.f) * 420.f);
		}
		else if (bIntoBox)
		{
			// Big men attack near post, middle and far post; two wait on the edge, two stay at home.
			switch (N)
			{
			case 10: At = FromProgress(Team, LineU + 200.f, SpotSide * 260.f); break;
			case 11: At = FromProgress(Team, LineU, -SpotSide * 60.f); break;
			case 3: At = FromProgress(Team, LineU - 60.f, -SpotSide * 420.f); break;
			case 4: At = FromProgress(Team, LineU - 220.f, SpotSide * 120.f); break;
			case 7: At = FromProgress(Team, End - 2100.f, SpotSide * 450.f); break;
			case 8: At = FromProgress(Team, End - 2000.f, -SpotSide * 500.f); break;
			case 6: case 9: At = Side == SpotSide ? BallXY + FVector2D(-TouchlinePitch::AttackSign(Team) * 500.f, -SpotSide * 800.f) : FromProgress(Team, LineU - 100.f, Side * 900.f); break;
			default: At = FromProgress(Team, Side == SpotSide ? 6400.f : 5300.f, Side * 700.f); break;
			}
		}
		else if (Kind == ESetPieceKind::GoalKick)
		{
			if (P->Attributes.Role == EPlayerRole::CB) At = FromProgress(Team, 900.f, Side * 1500.f);
			else if (N <= 5) At = FromProgress(Team, 2100.f, Side * 2700.f);
			else At = FromProgress(Team, N <= 9 ? 4000.f + (N % 2) * 500.f : 6000.f, P->Attributes.HomePositionCm.Y);
		}
		Places.Add(P->PlayerId, At);
		Attackers.Add({ P, At });
	}
	if (Kind == ESetPieceKind::ThrowIn)
	{
		// Three ways out for the thrower: down the line, inside and back.
		const float In = -SpotSide;
		const FVector2D Offers[3] = { FVector2D(TouchlinePitch::AttackSign(Team) * 1050.f, In * 450.f), FVector2D(TouchlinePitch::AttackSign(Team) * 150.f, In * 1050.f), FVector2D(-TouchlinePitch::AttackSign(Team) * 950.f, In * 650.f) };
		TSet<int32> Used;
		for (const FVector2D& Offer : Offers)
		{
			const AFootballerCharacter* Nearest = nullptr;
			float Best = FLT_MAX;
			for (const TPair<const AFootballerCharacter*, FVector2D>& A : Attackers)
			{
				const float Gap = FVector2D::Distance(ToXY(A.Key->GetActorLocation()), BallXY + Offer);
				if (!Used.Contains(A.Key->PlayerId) && Gap < Best) { Best = Gap; Nearest = A.Key; }
			}
			if (!Nearest) continue;
			Used.Add(Nearest->PlayerId);
			Places.Add(Nearest->PlayerId, BallXY + Offer);
		}
	}

	// The side without the ball: shape first, then a man each near goal, a wall if there may be a shot.
	const float BallU = Progress(Other, Spot.X);
	const float Line = Kind == ESetPieceKind::GoalKick ? 4300.f : DefensiveLine(BallU);
	const FVector2D Goal(TouchlinePitch::OwnGoalX(Other), 0.f);
	TArray<const AFootballerCharacter*> Free;
	for (const AFootballerCharacter* P : AllPlayers)
	{
		if (!IsOutfield(P) || P->Team == Team) continue;
		FVector2D At = DefendPlace(P, BallXY, Line);
		const int32 N = P->Attributes.SquadNumber;
		if (Kind == ESetPieceKind::Penalty) At = FromProgress(Other, N >= 10 ? 4500.f : 1900.f + (N % 2) * 250.f, (N - 5.5f) * 480.f);
		else if (bIntoBox && N == 11) At = FromProgress(Other, 4300.f, 0.f);
		else Free.Add(P);
		Places.Add(P->PlayerId, At);
	}
	auto TakeNearest = [&Free](const FVector2D& To) -> const AFootballerCharacter*
	{
		int32 Nearest = INDEX_NONE;
		for (int32 i = 0; i < Free.Num(); ++i)
		{
			if (Nearest == INDEX_NONE || FVector2D::Distance(ToXY(Free[i]->GetActorLocation()), To) < FVector2D::Distance(ToXY(Free[Nearest]->GetActorLocation()), To)) Nearest = i;
		}
		if (Nearest == INDEX_NONE) return nullptr;
		const AFootballerCharacter* P = Free[Nearest];
		Free.RemoveAt(Nearest);
		return P;
	};
	if (bShot)
	{
		const FVector2D NearPost(Goal.X, SpotSide * TouchlinePitch::GoalHalfWidthCm * 0.6f);
		const FVector2D Way = (NearPost - BallXY).GetSafeNormal();
		const FVector2D Along(-Way.Y, Way.X);
		const int32 Men = FMath::Abs(Spot.Y) < 1300.f ? 4 : 2;
		for (int32 i = 0; i < Men; ++i)
		{
			const FVector2D At = BallXY + Way * 930.f + Along * ((i - (Men - 1) * 0.5f) * 98.f);
			if (const AFootballerCharacter* P = TakeNearest(At)) Places.Add(P->PlayerId, At);
		}
	}
	if (bIntoBox)
	{
		for (const TPair<const AFootballerCharacter*, FVector2D>& A : Attackers)
		{
			if (Progress(Other, A.Value.X) > 2600.f) continue;
			const FVector2D At = A.Value + (Goal - A.Value).GetSafeNormal() * 130.f;
			if (const AFootballerCharacter* P = TakeNearest(At)) Places.Add(P->PlayerId, At);
		}
	}

	const float Distance = Kind == ESetPieceKind::ThrowIn ? 250.f : 935.f;
	for (const AFootballerCharacter* P : AllPlayers)
	{
		if (!IsValid(P) || P->bSentOff || P == Taker) continue;
		if (P->Attributes.Role == EPlayerRole::GK)
		{
			const FVector2D Own(TouchlinePitch::OwnGoalX(P->Team), 0.f);
			const float Out = P->Team == Team ? 1400.f : Kind == ESetPieceKind::Penalty ? 25.f : bIntoBox ? 130.f : 350.f;
			Places.Add(P->PlayerId, FVector2D(Own.X + TouchlinePitch::AttackSign(P->Team) * Out, bShot ? -SpotSide * 90.f : 0.f));
		}
		FVector2D At = Places[P->PlayerId];
		const FVector2D Away = At - BallXY;
		if (P->Team != Team && Kind != ESetPieceKind::Penalty && Away.Size() < Distance)
		{
			At = BallXY + (Away.Size() < 1.f ? Goal - BallXY : Away).GetSafeNormal() * Distance;
		}
		if (Kind == ESetPieceKind::GoalKick && P->Team != Team) At.X = FromProgress(Team, FMath::Max(1900.f, Progress(Team, At.X)), 0.f).X;
		OutPlaces.Add(P->PlayerId, FVector(FMath::Clamp(At.X, -TouchlinePitch::HalfLengthCm + 20.f, TouchlinePitch::HalfLengthCm - 20.f),
			FMath::Clamp(At.Y, -TouchlinePitch::HalfWidthCm + 60.f, TouchlinePitch::HalfWidthCm - 60.f), 0.f));
	}
}
