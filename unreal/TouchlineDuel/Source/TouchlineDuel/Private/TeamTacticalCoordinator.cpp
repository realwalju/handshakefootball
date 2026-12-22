#include "TeamTacticalCoordinator.h"
#include "FootballerCharacter.h"
#include "FootballBall.h"
#include "TouchlineGameMode.h"
#include <cfloat>

namespace
{
	float DeterministicNoise(float A, float B)
	{
		const float V = FMath::Sin(A * 12.9898f + B * 78.233f) * 43758.5453f;
		return V - FMath::FloorToFloat(V);
	}

	FORCEINLINE FVector2D ToXY(const FVector& V)
	{
		return FVector2D(V.X, V.Y);
	}
}

UTeamTacticalCoordinator::UTeamTacticalCoordinator()
{
	PrimaryComponentTick.bCanEverTick = false;
}

float UTeamTacticalCoordinator::ProgressTowardAttackGoalCm(ETouchlineTeam Team, float WorldX)
{
	// Returns 0 at own goal line (-5250 for Coral, +5250 for Sky) and 10500 at attack goal line
	return Team == ETouchlineTeam::Coral
		? (WorldX + TouchlinePitch::HalfLengthCm)
		: (TouchlinePitch::HalfLengthCm - WorldX);
}

float UTeamTacticalCoordinator::LaneDistance2D(const FVector2D& P, const FVector2D& A, const FVector2D& B)
{
	const FVector2D AB = B - A;
	const float Denom = FMath::Max(1.f, AB.SizeSquared());
	const float T = FMath::Clamp(FVector2D::DotProduct(P - A, AB) / Denom, 0.f, 1.f);
	return FVector2D::Distance(P, A + AB * T);
}

float UTeamTacticalCoordinator::PassSpaceScore(
	const AFootballerCharacter* Carrier,
	const FVector2D& TargetXY,
	const TArray<AFootballerCharacter*>& AllPlayers)
{
	float NearestOpp = 1200.f;
	float LaneGap = 800.f;
	const FVector2D CarrierXY(Carrier->GetActorLocation().X, Carrier->GetActorLocation().Y);

	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team == Carrier->Team) continue;
		const FVector2D OppXY(Q->GetActorLocation().X, Q->GetActorLocation().Y);
		NearestOpp = FMath::Min(NearestOpp, FVector2D::Distance(OppXY, TargetXY));
		LaneGap = FMath::Min(LaneGap, LaneDistance2D(OppXY, CarrierXY, TargetXY));
	}
	return (NearestOpp * 0.45f - FMath::Max(0.f, 320.f - LaneGap) * 4.f) / TouchlinePitch::SimToCm;
}

float UTeamTacticalCoordinator::LaneInterceptionRisk(
	const AFootballerCharacter* Passer,
	const FVector2D& TargetXY,
	const TArray<AFootballerCharacter*>& AllPlayers)
{
	const FVector2D PasserXY(Passer->GetActorLocation().X, Passer->GetActorLocation().Y);
	const FVector2D Delta = TargetXY - PasserXY;
	const float Length = FMath::Max(1.f, Delta.Size());
	float Risk = 0.f;

	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team == Passer->Team) continue;
		const FVector2D OppXY(Q->GetActorLocation().X, Q->GetActorLocation().Y);
		const float Along = FVector2D::DotProduct(OppXY - PasserXY, Delta) / Length;
		if (Along < 30.f || Along > Length + 120.f) continue;

		const float TimeFactor = FMath::Min(0.85f, Along / 1750.f);
		const FVector2D FutureOpp = OppXY + FVector2D(Q->GetVelocity().X, Q->GetVelocity().Y) * TimeFactor;
		const float GapSim = LaneDistance2D(FutureOpp, PasserXY, TargetXY) / TouchlinePitch::SimToCm;
		Risk = FMath::Max(Risk, FMath::Clamp((17.f + TimeFactor * 29.f - GapSim) * 5.f, 0.f, 130.f));
	}
	return Risk;
}

FVector2D UTeamTacticalCoordinator::ComputeReceivingPoint(const AFootballerCharacter* Receiver, const AFootballBall* Ball)
{
	const FVector BallLoc = Ball->GetActorLocation();
	const FVector2D BallXY(BallLoc.X, BallLoc.Y);
	const FVector BallVel = Ball->GetBallVelocity();
	const float SpeedCm = BallVel.Size2D();

	if (Ball->bHasActivePass && Ball->bPassIsLob && (Ball->GetBallHeightAboveTurf() > 150.f || FVector2D::Distance(ToXY(Receiver->GetActorLocation()), BallXY) > 600.f))
	{
		return FVector2D(Ball->PassTargetLocation.X, Ball->PassTargetLocation.Y);
	}
	if (SpeedCm < 10.f)
	{
		return BallXY;
	}

	const FVector2D RecXY(Receiver->GetActorLocation().X, Receiver->GetActorLocation().Y);
	const FVector2D VelDir = FVector2D(BallVel.X, BallVel.Y) / SpeedCm;
	const float Along = FVector2D::DotProduct(RecXY - BallXY, VelDir);
	const float PassDist = (Ball->bHasActivePass && Ball->bPassIsThrough)
		? FMath::Max(Along, FVector2D::Distance(BallXY, ToXY(Ball->PassTargetLocation)) * (Along > 0.f ? 1.f : 0.f))
		: Along;
	const float Reach = AFootballBall::ComputeRollDistanceCm(SpeedCm, 0.85f);
	const float Ahead = (Ball->bHasActivePass && Ball->bPassIsThrough && Along > 0.f)
		? PassDist
		: FMath::Clamp(PassDist - 70.f, FMath::Min(50.f, Reach), Reach);

	return FVector2D(
		FMath::Clamp(BallXY.X + VelDir.X * Ahead, -TouchlinePitch::HalfLengthCm + 120.f, TouchlinePitch::HalfLengthCm - 120.f),
		FMath::Clamp(BallXY.Y + VelDir.Y * Ahead, -TouchlinePitch::HalfWidthCm + 120.f, TouchlinePitch::HalfWidthCm - 120.f));
}

FVector2D UTeamTacticalCoordinator::ChooseOpenPosition(
	const AFootballerCharacter* Player,
	const TArray<FVector2D>& Candidates,
	const AFootballerCharacter* Carrier,
	const TArray<AFootballerCharacter*>& AllPlayers)
{
	FVector2D Best = Candidates[0];
	float BestScore = -FLT_MAX;
	const FVector2D PlayerXY(Player->GetActorLocation().X, Player->GetActorLocation().Y);

	for (FVector2D Cand : Candidates)
	{
		Cand.X = FMath::Clamp(Cand.X, -TouchlinePitch::HalfLengthCm + 450.f, TouchlinePitch::HalfLengthCm - 450.f);
		Cand.Y = FMath::Clamp(Cand.Y, -TouchlinePitch::HalfWidthCm + 350.f, TouchlinePitch::HalfWidthCm - 350.f);

		float Score = Carrier ? PassSpaceScore(Carrier, Cand, AllPlayers) : 0.f;
		for (const AFootballerCharacter* Q : AllPlayers)
		{
			if (!IsValid(Q) || Q->bSentOff || Q->Team != Player->Team || Q == Player) continue;
			const float DSim = FVector2D::Distance(ToXY(Q->GetActorLocation()), Cand) / TouchlinePitch::SimToCm;
			Score -= FMath::Max(0.f, 65.f - DSim) * 0.8f;
		}
		Score -= (FVector2D::Distance(PlayerXY, Cand) / TouchlinePitch::SimToCm) * 0.055f;
		if (Score > BestScore)
		{
			BestScore = Score;
			Best = Cand;
		}
	}
	return Best;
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
	const int32 TeamIdx = TouchlinePitch::TeamIndex(Team);
	FTeamTacticalContext& Ctx = Contexts[TeamIdx];
	Ctx = FTeamTacticalContext{};
	Ctx.Team = Team;

	if (!IsValid(Ball)) return;

	const float Sign = TouchlinePitch::AttackSign(Team);
	const FVector BallLoc = Ball->GetActorLocation();
	const AFootballerCharacter* Owner = Ball->OwnerPlayer;
	const bool bHasOwner = IsValid(Owner);
	const bool bTeamPossession = (bHasOwner && Owner->Team == Team) || (!bHasOwner && Ball->bHasActivePass && Ball->PassTeam == Team);
	Ctx.bTeamHasPossession = bTeamPossession;

	TArray<AFootballerCharacter*> Outfield;
	for (AFootballerCharacter* P : AllPlayers)
	{
		if (IsValid(P) && !P->bSentOff && P->Team == Team && P->Attributes.Role != EPlayerRole::GK)
		{
			Outfield.Add(P);
		}
	}

	const bool bManual = !bIsBotTeam && IsValid(HumanSelected);
	const bool bHumanEngaged = bManual && FVector::Dist2D(HumanSelected->GetActorLocation(), BallLoc) < 950.f && HumanInput.MoveAxis.Size() > 0.15f;

	TArray<AFootballerCharacter*> Candidates;
	for (AFootballerCharacter* P : Outfield)
	{
		if (!bManual || P != HumanSelected)
		{
			Candidates.Add(P);
		}
	}

	auto PresserScore = [&](const AFootballerCharacter* P)
	{
		float S = FVector::Dist2D(P->GetActorLocation(), BallLoc) / TouchlinePitch::SimToCm;
		if (P->Attributes.Role == EPlayerRole::CB && Sign * BallLoc.X > -800.f) S += 65.f;
		return S;
	};
	Candidates.Sort([&](const AFootballerCharacter& A, const AFootballerCharacter& B) { return PresserScore(&A) < PresserScore(&B); });

	PresserHoldTimer[TeamIdx] = FMath::Max(0.f, PresserHoldTimer[TeamIdx] - DeltaTime);
	AFootballerCharacter* PrevPresser = nullptr;
	for (AFootballerCharacter* P : Candidates)
	{
		if (P->PlayerId == PresserIdMemory[TeamIdx]) { PrevPresser = P; break; }
	}

	AFootballerCharacter* Presser = bHumanEngaged ? HumanSelected : (Candidates.Num() > 0 ? Candidates[0] : nullptr);
	if (!bHumanEngaged && PrevPresser && Presser && PresserHoldTimer[TeamIdx] > 0.f && PresserScore(PrevPresser) < PresserScore(Presser) + 75.f)
	{
		Presser = PrevPresser;
	}
	if ((Presser ? Presser->PlayerId : -1) != PresserIdMemory[TeamIdx])
	{
		PresserIdMemory[TeamIdx] = Presser ? Presser->PlayerId : -1;
		PresserHoldTimer[TeamIdx] = 0.65f;
	}
	Ctx.Presser = Presser;

	const FVector CoverPoint(BallLoc.X - Sign * 680.f, FMath::Clamp(BallLoc.Y * 0.75f, -TouchlinePitch::HalfWidthCm + 450.f, TouchlinePitch::HalfWidthCm - 450.f), 0.f);
	float BestCoverDist = FLT_MAX;
	for (AFootballerCharacter* P : Candidates)
	{
		if (P == Presser) continue;
		const float D = FVector::Dist2D(P->GetActorLocation(), CoverPoint);
		if (D < BestCoverDist) { BestCoverDist = D; Ctx.Cover = P; }
	}

	if (bHasOwner && Owner->Team == Team)
	{
		const float OwnerProg = ProgressTowardAttackGoalCm(Team, Owner->GetActorLocation().X);
		TArray<AFootballerCharacter*> Available;
		for (AFootballerCharacter* P : Outfield)
		{
			if (P != Owner) Available.Add(P);
		}

		TArray<AFootballerCharacter*> Ahead;
		for (AFootballerCharacter* P : Available)
		{
			if (ProgressTowardAttackGoalCm(Team, P->GetActorLocation().X) > OwnerProg + 200.f)
			{
				Ahead.Add(P);
			}
		}

		TArray<AFootballerCharacter*> RunnerPool;
		for (AFootballerCharacter* P : (Ahead.Num() > 0 ? Ahead : Available))
		{
			if (P->Attributes.SquadNumber >= 6) RunnerPool.Add(P);
		}
		RunnerPool.Sort([&](const AFootballerCharacter& A, const AFootballerCharacter& B)
		{
			auto ScoreFn = [&](const AFootballerCharacter& P)
			{
				const float DistSim = FVector::Dist2D(P.GetActorLocation(), Owner->GetActorLocation()) / TouchlinePitch::SimToCm;
				const float ProgSim = ProgressTowardAttackGoalCm(Team, P.GetActorLocation().X) / TouchlinePitch::SimToCm;
				return DistSim - ProgSim * 0.08f - P.Attributes.Awareness * 35.f - (P.Attributes.SquadNumber >= 10 ? 80.f : 0.f)
					- (P.TacticalIntent == ETacticalIntent::LineBreakingRun ? 65.f : 0.f);
			};
			return ScoreFn(A) < ScoreFn(B);
		});
		if (RunnerPool.Num() > 0) Ctx.LineBreakingRunner = RunnerPool[0];

		TArray<AFootballerCharacter*> SupportPool;
		for (AFootballerCharacter* P : Available)
		{
			if (P != Ctx.LineBreakingRunner) SupportPool.Add(P);
		}
		SupportPool.Sort([&](const AFootballerCharacter& A, const AFootballerCharacter& B)
		{
			auto S = [&](const AFootballerCharacter& P)
			{
				const float DistSim = FVector::Dist2D(P.GetActorLocation(), Owner->GetActorLocation()) / TouchlinePitch::SimToCm;
				const bool bOpt = P.TacticalIntent == ETacticalIntent::WallPassOption || P.TacticalIntent == ETacticalIntent::ForwardDiagonal || P.TacticalIntent == ETacticalIntent::RecycleOption;
				return DistSim + (P.Attributes.SquadNumber <= 4 ? 28.f : 0.f) - (bOpt ? 30.f : 0.f);
			};
			return S(A) < S(B);
		});

		TSet<int32> Taken;
		auto PickSupport = [&](ETacticalIntent DesiredPrev) -> AFootballerCharacter*
		{
			for (AFootballerCharacter* P : SupportPool)
				if (!Taken.Contains(P->PlayerId) && P->TacticalIntent == DesiredPrev) { Taken.Add(P->PlayerId); return P; }
			for (AFootballerCharacter* P : SupportPool)
				if (!Taken.Contains(P->PlayerId)) { Taken.Add(P->PlayerId); return P; }
			return nullptr;
		};
		Ctx.WallPassOption = PickSupport(ETacticalIntent::WallPassOption);
		Ctx.ForwardDiagonal = PickSupport(ETacticalIntent::ForwardDiagonal);
		Ctx.RecycleOption = PickSupport(ETacticalIntent::RecycleOption);
	}

	if (!bTeamPossession)
	{
		TArray<AFootballerCharacter*> Threats;
		for (AFootballerCharacter* P : AllPlayers)
		{
			if (IsValid(P) && !P->bSentOff && P->Team != Team && P->Attributes.Role != EPlayerRole::GK && P != Owner)
			{
				if (ProgressTowardAttackGoalCm(Team, P->GetActorLocation().X) < 6700.f)
				{
					Threats.Add(P);
				}
			}
		}
		Threats.Sort([&](const AFootballerCharacter& A, const AFootballerCharacter& B)
		{
			return ProgressTowardAttackGoalCm(Team, A.GetActorLocation().X) < ProgressTowardAttackGoalCm(Team, B.GetActorLocation().X);
		});

		TSet<int32> UsedThreats;
		for (AFootballerCharacter* Def : Outfield)
		{
			const int32 N = Def->Attributes.SquadNumber;
			if (!(N <= 5 || N == 7 || N == 8) || Def == Ctx.Presser || Def == Ctx.Cover) continue;

			AFootballerCharacter* BestThreat = nullptr;
			float BestMetric = FLT_MAX;
			for (AFootballerCharacter* T : Threats)
			{
				if (UsedThreats.Contains(T->PlayerId)) continue;
				const float Metric = FVector::Dist2D(Def->GetActorLocation(), T->GetActorLocation()) + FMath::Abs(Def->Attributes.HomePositionCm.Y - T->GetActorLocation().Y) * 0.3f;
				if (Metric < BestMetric) { BestMetric = Metric; BestThreat = T; }
			}
			if (BestThreat)
			{
				Ctx.RunnerMarks.Add(Def->PlayerId, BestThreat);
				UsedThreats.Add(BestThreat->PlayerId);
			}
		}
	}

	const float BallProg = ProgressTowardAttackGoalCm(Team, BallLoc.X);
	Ctx.OnsideProgressCm = FMath::Max(ComputeOffsideLineProgressCm(Team, AllPlayers) - 160.f, BallProg);

	if (!bHasOwner && Ball->bHasActivePass && Ball->bPassIsLob && Ball->PassTeam != Team)
	{
		float BestDist = FLT_MAX;
		for (AFootballerCharacter* P : Outfield)
		{
			const float D = FVector::Dist2D(P->GetActorLocation(), Ball->PassTargetLocation);
			if (D < BestDist) { BestDist = D; Ctx.LoftedContestDefender = P; }
		}
	}
}

void UTeamTacticalCoordinator::PlanPlayerMovement(
	AFootballerCharacter* Player,
	const TArray<AFootballerCharacter*>& AllPlayers,
	const AFootballBall* Ball,
	float MatchElapsedSeconds) const
{
	if (!IsValid(Player) || !IsValid(Ball) || Player->bSentOff) return;

	const ETouchlineTeam Team = Player->Team;
	const FTeamTacticalContext& Ctx = GetContext(Team);
	const float Sign = TouchlinePitch::AttackSign(Team);
	const FVector BallLoc = Ball->GetActorLocation();
	const FVector BallVel = Ball->GetBallVelocity();
	const AFootballerCharacter* Owner = Ball->OwnerPlayer;
	const float BallProgCm = ProgressTowardAttackGoalCm(Team, BallLoc.X);
	const float LaneSign = Player->Attributes.HomePositionCm.Y < 0.f ? -1.f : 1.f;
	const float Pulse = (FMath::Sin(MatchElapsedSeconds * 0.65f + Player->PlayerId * 2.17f) + 1.f) * 0.5f;

	auto PointFromProgress = [&](float ProgressCm, float WorldYCm) -> FVector2D
	{
		const float WorldX = Team == ETouchlineTeam::Coral
			? (ProgressCm - TouchlinePitch::HalfLengthCm)
			: (TouchlinePitch::HalfLengthCm - ProgressCm);
		return FVector2D(WorldX, WorldYCm);
	};

	FVector2D TargetXY(Player->Attributes.HomePositionCm.X, Player->Attributes.HomePositionCm.Y);
	float SpeedCm = 430.f + (Player->Attributes.SquadNumber * 7 % 12) * 10.f;
	ETacticalIntent Intent = ETacticalIntent::Shape;

	if (Player->Attributes.Role == EPlayerRole::GK)
	{
		const float OwnGoalDist = ProgressTowardAttackGoalCm(Team, BallLoc.X);
		const float DepthCm = FMath::Clamp(240.f + OwnGoalDist * 0.09f, 220.f, 640.f);
		const float AngleWeight = FMath::Clamp(0.3f + (1.f - FMath::Clamp(OwnGoalDist / 3200.f, 0.f, 1.f)) * 0.22f, 0.28f, 0.5f);
		TargetXY = PointFromProgress(DepthCm, FMath::Clamp(BallLoc.Y * AngleWeight, -310.f, 310.f));
		SpeedCm = 720.f;

		bool bTeammateBehindBall = false;
		for (const AFootballerCharacter* D : AllPlayers)
		{
			if (IsValid(D) && !D->bSentOff && D->Team == Team && D->Attributes.Role != EPlayerRole::GK)
			{
				if (ProgressTowardAttackGoalCm(Team, D->GetActorLocation().X) < OwnGoalDist) { bTeammateBehindBall = true; break; }
			}
		}
		const bool bSweepFree = !IsValid(Owner) || (!Ctx.bTeamHasPossession && OwnGoalDist < 1050.f && !bTeammateBehindBall);
		if (OwnGoalDist < 1480.f && FMath::Abs(BallLoc.Y) < 1450.f && bSweepFree)
		{
			TargetXY = PointFromProgress(
				FMath::Clamp(BallProgCm + Sign * BallVel.X * 0.12f, 200.f, 1080.f),
				FMath::Clamp(BallLoc.Y + BallVel.Y * 0.12f, -1300.f, 1300.f));
		}
		Intent = ETacticalIntent::Keeper;
	}
	else if (!IsValid(Owner) && Ball->bHasActivePass && Ball->IntendedReceiver == Player)
	{
		TargetXY = ComputeReceivingPoint(Player, Ball);
		SpeedCm = 780.f;
		Intent = ETacticalIntent::Receive;
	}
	else if (!IsValid(Owner) && Player == Ctx.LoftedContestDefender)
	{
		TargetXY = FVector2D(Ball->PassTargetLocation.X, Ball->PassTargetLocation.Y);
		SpeedCm = 760.f;
		Intent = ETacticalIntent::Contest;
	}
	else if (Owner == Player)
	{
		const float AttackGoalX = TouchlinePitch::AttackGoalX(Team);
		const float DistToGoal = FMath::Abs(AttackGoalX - Player->GetActorLocation().X);
		const bool bCutInside = DistToGoal < 2900.f && FMath::Abs(Player->GetActorLocation().Y) > 1150.f;
		TargetXY = PointFromProgress(TouchlinePitch::LengthCm - 450.f, bCutInside ? Player->GetActorLocation().Y * 0.32f : Player->Attributes.HomePositionCm.Y * 0.2f);
		SpeedCm = TouchlinePitch::DribbleSprintCm * 0.88f;

		for (const AFootballerCharacter* Opp : AllPlayers)
		{
			if (IsValid(Opp) && !Opp->bSentOff && Opp->Team != Team && FVector::Dist2D(Player->GetActorLocation(), Opp->GetActorLocation()) < 900.f)
			{
				TargetXY.Y = FMath::Clamp(Player->GetActorLocation().Y + (Player->GetActorLocation().Y >= Opp->GetActorLocation().Y ? 850.f : -850.f), -2600.f, 2600.f);
				SpeedCm = TouchlinePitch::DribbleSpeedCm * 1.04f;
				break;
			}
		}
		Intent = ETacticalIntent::Carry;
	}
	else if (!Ctx.bTeamHasPossession && Player == Ctx.Presser)
	{
		const float DistOwn = IsValid(Owner) ? FVector::Dist2D(Player->GetActorLocation(), Owner->GetActorLocation()) : FVector::Dist2D(Player->GetActorLocation(), BallLoc);
		const bool bGoalSide = IsValid(Owner) && ProgressTowardAttackGoalCm(Team, Player->GetActorLocation().X) <= ProgressTowardAttackGoalCm(Team, Owner->GetActorLocation().X) + 60.f;
		if (IsValid(Owner) && bGoalSide && DistOwn > 190.f && DistOwn < 560.f)
		{
			TargetXY = FVector2D(
				FMath::Clamp(Owner->GetActorLocation().X - Sign * 210.f, -TouchlinePitch::HalfLengthCm + 150.f, TouchlinePitch::HalfLengthCm - 150.f),
				FMath::Clamp(Owner->GetActorLocation().Y + FMath::Clamp(-Owner->GetActorLocation().Y * 0.22f, -140.f, 140.f), -TouchlinePitch::HalfWidthCm + 150.f, TouchlinePitch::HalfWidthCm - 150.f));
			SpeedCm = 620.f;
		}
		else
		{
			const FVector RefVel = IsValid(Owner) ? Owner->GetVelocity() : BallVel;
			TargetXY = FVector2D(
				FMath::Clamp(BallLoc.X + RefVel.X * 0.18f - Sign * (IsValid(Owner) ? 160.f : 0.f), -TouchlinePitch::HalfLengthCm + 150.f, TouchlinePitch::HalfLengthCm - 150.f),
				FMath::Clamp(BallLoc.Y + RefVel.Y * 0.18f, -TouchlinePitch::HalfWidthCm + 150.f, TouchlinePitch::HalfWidthCm - 150.f));
			SpeedCm = 680.f;
		}
		// Behind a nearby carrier there is no legal tackle, so curve round to the ball side first.
		if (IsValid(Owner) && DistOwn < 320.f)
		{
			const FVector2D Fwd(Owner->GetActorForwardVector().GetSafeNormal2D());
			const FVector2D Offset(Player->GetActorLocation() - Owner->GetActorLocation());
			if (FVector2D::DotProduct(Fwd, Offset.GetSafeNormal()) < -0.45f)
			{
				const FVector2D Side(-Fwd.Y, Fwd.X);
				const float SideSign = FVector2D::DotProduct(Side, Offset) >= 0.f ? 1.f : -1.f;
				TargetXY = FVector2D(Owner->GetActorLocation()) + Side * SideSign * 150.f + Fwd * 60.f;
				SpeedCm = 680.f;
			}
		}
		Intent = ETacticalIntent::Press;
	}
	else if (!Ctx.bTeamHasPossession && Player == Ctx.Cover)
	{
		TargetXY = FVector2D(
			FMath::Clamp(BallLoc.X - Sign * 680.f, -TouchlinePitch::HalfLengthCm + 360.f, TouchlinePitch::HalfLengthCm - 360.f),
			FMath::Clamp(BallLoc.Y + FMath::Clamp(-BallLoc.Y * 0.28f, -380.f, 380.f) + LaneSign * 260.f, -TouchlinePitch::HalfWidthCm + 450.f, TouchlinePitch::HalfWidthCm - 450.f));
		SpeedCm = 550.f;
		Intent = ETacticalIntent::Cover;
	}
	else if (Ctx.bTeamHasPossession)
	{
		if (Player->PassAndMoveTimer > 0.f)
		{
			TargetXY = FVector2D(Player->PassAndMoveTargetCm.X, Player->PassAndMoveTargetCm.Y);
			SpeedCm = 730.f;
			Intent = ETacticalIntent::PassAndMove;
		}
		else if (IsValid(Owner) && Player == Ctx.LineBreakingRunner && BallProgCm > 2200.f && BallProgCm < 8800.f)
		{
			const float Channel = Player->Attributes.HomePositionCm.Y < 0.f ? -1.f : 1.f;
			TargetXY = FVector2D(
				Owner->GetActorLocation().X + Sign * FMath::Clamp(1450.f + FMath::Max(0.f, Sign * Owner->GetVelocity().X), 1450.f, 2050.f),
				FMath::Clamp(Owner->GetActorLocation().Y + Channel * (950.f + FMath::Abs(Owner->GetActorLocation().Y) * 0.15f), -TouchlinePitch::HalfWidthCm + 550.f, TouchlinePitch::HalfWidthCm - 550.f));
			SpeedCm = 780.f;
			Intent = ETacticalIntent::LineBreakingRun;
		}
		else if (IsValid(Owner) && (Player == Ctx.WallPassOption || Player == Ctx.ForwardDiagonal || Player == Ctx.RecycleOption))
		{
			const float Side = Player->Attributes.HomePositionCm.Y < Owner->GetActorLocation().Y ? -1.f : 1.f;
			FVector2D Base;
			if (Player == Ctx.WallPassOption)
			{
				Base = FVector2D(Owner->GetActorLocation().X - Sign * 180.f, Owner->GetActorLocation().Y + Side * 740.f);
				SpeedCm = 520.f;
				Intent = ETacticalIntent::WallPassOption;
			}
			else if (Player == Ctx.ForwardDiagonal)
			{
				Base = FVector2D(Owner->GetActorLocation().X + Sign * 900.f, Owner->GetActorLocation().Y + Side * 580.f);
				SpeedCm = 640.f;
				Intent = ETacticalIntent::ForwardDiagonal;
			}
			else
			{
				Base = FVector2D(Owner->GetActorLocation().X - Sign * 1150.f, Owner->GetActorLocation().Y - Side * 480.f);
				SpeedCm = 520.f;
				Intent = ETacticalIntent::RecycleOption;
			}
			TargetXY = ChooseOpenPosition(Player, { Base, Base + FVector2D(-Sign * 240.f, Side * 320.f), Base + FVector2D(Sign * 280.f, -Side * 300.f) }, Owner, AllPlayers);
		}
		else
		{
			float U = BallProgCm;
			float Y = Player->Attributes.HomePositionCm.Y;
			const int32 N = Player->Attributes.SquadNumber;
			const bool bFlankCross = BallProgCm > 6600.f && FMath::Abs(BallLoc.Y) > 1350.f;

			if (N <= 5)
			{
				U = FMath::Clamp(BallProgCm - 2850.f, 950.f, 6500.f) + (Player->Attributes.Role == EPlayerRole::CB ? -120.f : 200.f);
				Y = Player->Attributes.HomePositionCm.Y * 0.94f + BallLoc.Y * 0.12f;
				if (Player->Attributes.Role != EPlayerRole::CB && BallProgCm > 4300.f && LaneSign * BallLoc.Y > 800.f)
				{
					U = BallProgCm - 300.f + Pulse * 1050.f;
					Y = LaneSign * (TouchlinePitch::HalfWidthCm - 550.f);
					Intent = ETacticalIntent::Overlap;
				}
			}
			else if (N == 6 || N == 9)
			{
				U = FMath::Clamp(BallProgCm + 350.f + Pulse * 950.f, 3000.f, TouchlinePitch::LengthCm - 650.f);
				Y = LaneSign * (TouchlinePitch::HalfWidthCm - 580.f);
				if (bFlankCross && LaneSign * BallLoc.Y < 0.f)
				{
					U = TouchlinePitch::LengthCm - 880.f;
					Y = LaneSign * 460.f;
				}
				Intent = ETacticalIntent::WideRun;
			}
			else if (N == 7 || N == 8)
			{
				const bool bForward = (N == 8 && Pulse > 0.4f);
				U = FMath::Clamp(BallProgCm + (bForward ? 450.f : -1000.f), 1600.f, TouchlinePitch::LengthCm - 1050.f);
				Y = FMath::Clamp(BallLoc.Y + LaneSign * (950.f + 250.f * Pulse), -TouchlinePitch::HalfWidthCm + 1050.f, TouchlinePitch::HalfWidthCm - 1050.f);
				Intent = bForward ? ETacticalIntent::SupportRun : ETacticalIntent::ShowForPass;
			}
			else
			{
				const float Run = (FMath::Sin(MatchElapsedSeconds * 0.7f + (N == 10 ? 0.f : PI)) + 1.f) * 0.5f;
				if (bFlankCross)
				{
					U = N == 10 ? TouchlinePitch::LengthCm - 640.f : TouchlinePitch::LengthCm - 940.f;
					Y = (N == 10 ? -340.f : 340.f);
					Intent = ETacticalIntent::ChannelRun;
				}
				else
				{
					U = FMath::Clamp(BallProgCm + (Run > 0.45f ? 1350.f + Run * 650.f : 150.f), 4300.f, TouchlinePitch::LengthCm - 480.f);
					Y = LaneSign * (750.f + 550.f * Run) + BallLoc.Y * 0.19f;
					Intent = Run > 0.45f ? ETacticalIntent::ChannelRun : ETacticalIntent::DropForPass;
				}
			}

			const FVector2D Base = PointFromProgress(U, Y);
			TargetXY = ChooseOpenPosition(Player, { Base, PointFromProgress(U - 320.f, Y + LaneSign * 320.f), PointFromProgress(U + 350.f, Y - LaneSign * 350.f) }, Owner, AllPlayers);
			SpeedCm = (Intent == ETacticalIntent::ChannelRun || Intent == ETacticalIntent::Overlap) ? 750.f : 450.f + (N * 7 % 12) * 10.f;
		}
	}
	else
	{
		const float Back = FMath::Clamp(BallProgCm - 1250.f, 800.f, 5800.f);
		const float Depth = Player->Attributes.SquadNumber <= 5 ? 0.f : (Player->Attributes.SquadNumber <= 9 ? 1250.f : 2550.f);
		TargetXY = PointFromProgress(
			FMath::Clamp(Back + Depth + (Player->Attributes.SquadNumber % 2 ? 120.f : -120.f), 450.f, TouchlinePitch::LengthCm - 650.f),
			Player->Attributes.HomePositionCm.Y * 0.78f + BallLoc.Y * 0.25f);

		if (const TObjectPtr<AFootballerCharacter>* FoundMark = Ctx.RunnerMarks.Find(Player->PlayerId))
		{
			if (IsValid(*FoundMark))
			{
				const AFootballerCharacter* Mark = *FoundMark;
				const float Weight = ProgressTowardAttackGoalCm(Team, Mark->GetActorLocation().X) < 4000.f ? 0.76f : 0.45f;
				const float Sx = FMath::Lerp(Mark->GetActorLocation().X - Sign * 260.f, BallLoc.X, 0.14f);
				const float Sy = FMath::Lerp(Mark->GetActorLocation().Y, BallLoc.Y, 0.14f);
				TargetXY.X += (Sx - TargetXY.X) * Weight;
				TargetXY.Y += (Sy - TargetXY.Y) * Weight;
				Intent = ETacticalIntent::TrackRunner;
			}
		}
	}

	if (Ctx.bTeamHasPossession && Player->Attributes.Role != EPlayerRole::GK &&
		Intent != ETacticalIntent::Receive && Intent != ETacticalIntent::Carry && Intent != ETacticalIntent::PassAndMove)
	{
		const float U = ProgressTowardAttackGoalCm(Team, TargetXY.X);
		if (U > Ctx.OnsideProgressCm)
		{
			TargetXY = PointFromProgress(Ctx.OnsideProgressCm - 30.f, FMath::Clamp(TargetXY.Y + LaneSign * 220.f, -TouchlinePitch::HalfWidthCm + 300.f, TouchlinePitch::HalfWidthCm - 300.f));
		}
	}

	Player->TacticalIntent = Intent;
	const float Resp = (Intent == ETacticalIntent::Receive || Intent == ETacticalIntent::Press || Intent == ETacticalIntent::Keeper || Intent == ETacticalIntent::Contest) ? 0.78f : 0.48f;
	const FVector NextTarget(
		FMath::Clamp(FMath::Lerp(Player->TacticalTargetCm.X, TargetXY.X, Resp), -TouchlinePitch::HalfLengthCm + 120.f, TouchlinePitch::HalfLengthCm - 120.f),
		FMath::Clamp(FMath::Lerp(Player->TacticalTargetCm.Y, TargetXY.Y, Resp), -TouchlinePitch::HalfWidthCm + 150.f, TouchlinePitch::HalfWidthCm - 150.f),
		0.f
	);
	Player->TacticalTargetCm = NextTarget;
	Player->TacticalTargetSpeedCm = SpeedCm;
	Player->PlanRefreshTimer = 0.45f + (Player->PlayerId * 13 % 37) / 100.f;
}

AFootballerCharacter* UTeamTacticalCoordinator::FindBestPassTarget(
	const AFootballerCharacter* Passer,
	EKickKind Kind,
	const FVector2D& AimWorldDir,
	float Power,
	const TArray<AFootballerCharacter*>& AllPlayers,
	const AFootballBall* Ball) const
{
	if (!IsValid(Passer)) return nullptr;

	const ETouchlineTeam Team = Passer->Team;
	const float Sign = TouchlinePitch::AttackSign(Team);
	const float AttackGoalX = TouchlinePitch::AttackGoalX(Team);

	FVector2D Dir = AimWorldDir;
	if (Dir.Size() < 0.12f)
	{
		const FVector Fwd = Passer->GetActorForwardVector().GetSafeNormal2D();
		Dir = FVector2D(Fwd.X, Fwd.Y);
	}
	Dir.Normalize();

	const float DesiredDistSim = Kind == EKickKind::Lob ? (140.f + Power * 330.f) : (Kind == EKickKind::Through ? (110.f + Power * 260.f) : (42.f + Power * 215.f));
	const float MaxRangeSim = Kind == EKickKind::Lob ? (310.f + Power * 370.f) : (Kind == EKickKind::Through ? (240.f + Power * 240.f) : (185.f + Power * 285.f));
	const float HardRangeSim = Kind == EKickKind::Lob ? 680.f : 490.f;

	const TSet<int32> Flagged = (IsValid(Ball) && !Ball->bDirectRestart)
		? ComputeOffsidePlayerIds(Team, Passer, AllPlayers, Ball)
		: TSet<int32>();

	struct FCandidate
	{
		AFootballerCharacter* Player = nullptr;
		float DistSim = 0.f;
		float Dot = 0.f;
		float Rank = -FLT_MAX;
		bool bOffside = false;
	};

	TArray<FCandidate> Candidates;
	const FVector2D PasserXY(Passer->GetActorLocation().X, Passer->GetActorLocation().Y);

	for (AFootballerCharacter* Q : AllPlayers)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team != Team || Q == Passer || Q->Attributes.Role == EPlayerRole::GK) continue;

		const FVector2D FutureXY = FVector2D(Q->GetActorLocation().X, Q->GetActorLocation().Y) + FVector2D(Q->GetVelocity().X, Q->GetVelocity().Y) * 0.22f;
		const float DistSim = FVector2D::Distance(PasserXY, FutureXY) / TouchlinePitch::SimToCm;
		if (DistSim < 18.f || DistSim > HardRangeSim) continue;
		if (Kind == EKickKind::Lob && DistSim < 80.f) continue;

		const FVector2D ToTarget = (FutureXY - PasserXY).GetSafeNormal();
		const float Dot = FVector2D::DotProduct(ToTarget, Dir);
		const float ConeBonus = Dot > 0.82f ? 240.f : (Dot > 0.55f ? 120.f : 0.f);
		const float OverBudget = FMath::Max(0.f, DistSim - MaxRangeSim);
		const float DistFit = -FMath::Abs(DistSim - DesiredDistSim) * (Power < 0.45f ? 1.1f : 0.7f) - OverBudget * 2.3f;
		const float ForwardSpeedSim = (Sign * Q->GetVelocity().X) / TouchlinePitch::SimToCm;
		const float RunBonus = (Q->TacticalIntent == ETacticalIntent::LineBreakingRun || Q->TacticalIntent == ETacticalIntent::Overlap || Q->TacticalIntent == ETacticalIntent::ChannelRun) ? 65.f : 0.f;
		const float SupportBonus = (Kind == EKickKind::Pass && (Q->TacticalIntent == ETacticalIntent::WallPassOption || Q->TacticalIntent == ETacticalIntent::ForwardDiagonal)) ? 42.f : 0.f;
		const float BoxBonus = (Kind == EKickKind::Lob && FMath::Abs(Q->GetActorLocation().X - AttackGoalX) < 2200.f && FMath::Abs(Q->GetActorLocation().Y) < 1800.f) ? 115.f : 0.f;
		const bool bOff = Flagged.Contains(Q->PlayerId);
		const float OffPenalty = bOff ? 520.f : 0.f;

		const float Rank = Dot * 470.f + ConeBonus + DistFit + PassSpaceScore(Passer, FutureXY, AllPlayers) * 0.85f
			- LaneInterceptionRisk(Passer, FutureXY, AllPlayers)
			+ (Kind == EKickKind::Through ? FMath::Max(0.f, ForwardSpeedSim) * 1.35f + RunBonus : 0.f)
			+ SupportBonus + BoxBonus - OffPenalty;

		Candidates.Add({ Q, DistSim, Dot, Rank, bOff });
	}

	Candidates.Sort([](const FCandidate& A, const FCandidate& B) { return A.Rank > B.Rank; });

	bool bHasOnsideCone = false;
	for (const FCandidate& C : Candidates)
	{
		if (C.Dot > 0.35f && !C.bOffside && C.DistSim <= MaxRangeSim * 1.35f) { bHasOnsideCone = true; break; }
	}

	for (const FCandidate& C : Candidates)
	{
		if (bHasOnsideCone && C.bOffside) continue;
		if (C.Dot > 0.35f && C.DistSim <= MaxRangeSim * 1.15f) return C.Player;
	}
	for (const FCandidate& C : Candidates)
	{
		if (bHasOnsideCone && C.bOffside) continue;
		if (C.Dot > 0.35f) return C.Player;
	}
	return Candidates.Num() > 0 ? Candidates[0].Player : nullptr;
}

float UTeamTacticalCoordinator::ComputeSwitchScore(
	ETouchlineTeam Team,
	const AFootballerCharacter* Candidate,
	const FVector2D& PredictedBallXY,
	const AFootballerCharacter* BallOwner,
	const AFootballBall* Ball) const
{
	const FVector2D PXY(Candidate->GetActorLocation().X, Candidate->GetActorLocation().Y);
	const float DBallSim = FVector2D::Distance(PXY, PredictedBallXY) / TouchlinePitch::SimToCm;
	const float InterceptTime = DBallSim / (58.f + Candidate->Attributes.Pace * 16.f);
	const bool bGoalSide = Team == ETouchlineTeam::Sky
		? (PXY.X >= PredictedBallXY.X - 180.f)
		: (PXY.X <= PredictedBallXY.X + 180.f);
	const float GoalSideBonus = bGoalSide ? -46.f : 52.f;

	const FVector2D PVel(Candidate->GetVelocity().X, Candidate->GetVelocity().Y);
	const float Closing = FVector2D::DotProduct(PredictedBallXY - PXY, PVel) > 0.f ? -14.f : 0.f;
	const float BehindCarrier = (IsValid(BallOwner) && BallOwner->Team != Team &&
		(Team == ETouchlineTeam::Sky ? PXY.X < BallOwner->GetActorLocation().X - 140.f : PXY.X > BallOwner->GetActorLocation().X + 140.f)) ? 38.f : 0.f;

	const float LobIntercept = (IsValid(Ball) && Ball->bHasActivePass && Ball->PassTeam != Team && Ball->bPassIsLob)
		? (FVector2D::Distance(PXY, ToXY(Ball->PassTargetLocation)) / TouchlinePitch::SimToCm) * 0.25f : 0.f;

	const float OwnGoalX = TouchlinePitch::OwnGoalX(Team);
	const float NearBallBonus = (IsValid(Ball) && FVector::Dist2D(Ball->GetActorLocation(), Candidate->GetActorLocation()) < 300.f) ? -8.f : 0.f;

	return DBallSim + InterceptTime * 10.f + GoalSideBonus + Closing + BehindCarrier + LobIntercept
		+ (FMath::Abs(PXY.X - OwnGoalX) / TouchlinePitch::SimToCm) * 0.03f + NearBallBonus;
}

AFootballerCharacter* UTeamTacticalCoordinator::FindBestDefenderForSwitch(
	ETouchlineTeam Team,
	const AFootballerCharacter* ExcludePlayer,
	const FVector2D& StickWorldDir,
	const TArray<AFootballerCharacter*>& AllPlayers,
	const AFootballBall* Ball,
	const AFootballerCharacter* CurrentSelected) const
{
	if (!IsValid(Ball)) return nullptr;

	const bool bHasDir = StickWorldDir.Size() > 0.35f;
	const FVector2D UnitDir = bHasDir ? StickWorldDir.GetSafeNormal() : FVector2D::ZeroVector;
	const FVector BallLoc = Ball->GetActorLocation();
	const FVector BallVel = Ball->GetBallVelocity();
	const float LookAhead = (Ball->bHasActivePass && Ball->bPassIsLob) ? 0.45f : 0.26f;

	const FVector2D PredXY = (Ball->bHasActivePass && Ball->bPassIsLob && Ball->PassTeam != Team)
		? FMath::Lerp(FVector2D(BallLoc.X, BallLoc.Y), ToXY(Ball->PassTargetLocation), 0.5f)
		: FVector2D(
			FMath::Clamp(BallLoc.X + BallVel.X * LookAhead, -TouchlinePitch::HalfLengthCm + 200.f, TouchlinePitch::HalfLengthCm - 200.f),
			FMath::Clamp(BallLoc.Y + BallVel.Y * LookAhead, -TouchlinePitch::HalfWidthCm + 200.f, TouchlinePitch::HalfWidthCm - 200.f));

	AFootballerCharacter* Best = nullptr;
	float BestScore = FLT_MAX;

	for (AFootballerCharacter* P : AllPlayers)
	{
		if (!IsValid(P) || P->bSentOff || P->Team != Team || P->Attributes.Role == EPlayerRole::GK || P == ExcludePlayer) continue;

		if (bHasDir && IsValid(CurrentSelected))
		{
			const FVector2D Delta = FVector2D(P->GetActorLocation().X - CurrentSelected->GetActorLocation().X, P->GetActorLocation().Y - CurrentSelected->GetActorLocation().Y);
			const float DCur = Delta.Size();
			if (DCur < 120.f) continue;
			const float Dot = FVector2D::DotProduct(Delta / DCur, UnitDir);
			if (Dot < 0.35f) continue;
			const float Score = (DCur / TouchlinePitch::SimToCm) * (1.45f - Dot) + (FVector2D::Distance(ToXY(P->GetActorLocation()), PredXY) / TouchlinePitch::SimToCm) * 0.18f;
			if (Score < BestScore) { BestScore = Score; Best = P; }
		}
		else
		{
			const float Score = ComputeSwitchScore(Team, P, PredXY, Ball->OwnerPlayer, Ball);
			if (Score < BestScore) { BestScore = Score; Best = P; }
		}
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
			DefenderProgress.Add(ProgressTowardAttackGoalCm(AttackingTeam, Q->GetActorLocation().X));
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

	const float BallProg = ProgressTowardAttackGoalCm(AttackingTeam, Ball->GetActorLocation().X);
	const float LineCm = FMath::Max3(ComputeOffsideLineProgressCm(AttackingTeam, AllPlayers), BallProg, TouchlinePitch::HalfLengthCm);

	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (IsValid(Q) && !Q->bSentOff && Q->Team == AttackingTeam && Q != Passer)
		{
			if (ProgressTowardAttackGoalCm(AttackingTeam, Q->GetActorLocation().X) > LineCm + 30.f)
			{
				OutIds.Add(Q->PlayerId);
			}
		}
	}
	return OutIds;
}

void UTeamTacticalCoordinator::EvaluateCpuCarrierDecision(
	AFootballerCharacter* Carrier,
	const TArray<AFootballerCharacter*>& AllPlayers,
	AFootballBall* Ball,
	ECpuDifficulty Difficulty,
	float MatchElapsedSeconds,
	FMatchStats& InOutStats,
	ATouchlineGameMode* GameMode)
{
	if (!IsValid(Carrier) || !IsValid(Ball) || Ball->OwnerPlayer != Carrier || Carrier->ActionCooldown > 0.f) return;

	const float Sign = TouchlinePitch::AttackSign(Carrier->Team);
	const float DiffScale = TouchlinePitch::DifficultyScale(Difficulty);

	if (Carrier->Attributes.Role == EPlayerRole::GK)
	{
		if (Carrier->KeeperHoldTime > 0.72f)
		{
			AFootballerCharacter* DummySwitch = nullptr;
			Carrier->TryExecuteKick(EKickKind::Pass, FVector2D(Sign, 0.f), 0.45f, false, Ball, AllPlayers, this, InOutStats, DummySwitch);
		}
		return;
	}

	if (Carrier->CpuDecisionTimer > 0.f) return;
	Carrier->CpuDecisionTimer = (0.56f + ((Carrier->Attributes.SquadNumber * 7) % 29) / 100.f) / DiffScale;

	const float AttackGoalX = TouchlinePitch::AttackGoalX(Carrier->Team);
	const float DistToGoal = FMath::Abs(Carrier->GetActorLocation().X - AttackGoalX);

	bool bUnderPressure = false;
	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team == Carrier->Team) continue;
		const float D = FVector::Dist2D(Carrier->GetActorLocation(), Q->GetActorLocation());
		if (D < 560.f || (D < 840.f && Sign * (Q->GetActorLocation().X - Carrier->GetActorLocation().X) > -100.f))
		{
			bUnderPressure = true;
			break;
		}
	}

	const TSet<int32> OffsideSet = ComputeOffsidePlayerIds(Carrier->Team, Carrier, AllPlayers, Ball);
	struct FPassOption { AFootballerCharacter* Target; float AdvanceSim; float Space; float DistSim; float Score; };
	TArray<FPassOption> Options;

	for (AFootballerCharacter* Q : AllPlayers)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team != Carrier->Team || Q == Carrier || Q->Attributes.Role == EPlayerRole::GK || OffsideSet.Contains(Q->PlayerId)) continue;
		const float DistSim = FVector::Dist2D(Carrier->GetActorLocation(), Q->GetActorLocation()) / TouchlinePitch::SimToCm;
		if (DistSim >= 410.f) continue;

		const float AdvSim = Sign * (Q->GetActorLocation().X - Carrier->GetActorLocation().X) / TouchlinePitch::SimToCm;
		const float Sp = PassSpaceScore(Carrier, ToXY(Q->GetActorLocation()), AllPlayers) - LaneInterceptionRisk(Carrier, ToXY(Q->GetActorLocation()), AllPlayers);
		const float RangeFit = -FMath::Abs(DistSim - 175.f) * 0.38f - FMath::Max(0.f, DistSim - 295.f) * 0.65f;
		const float SwitchBonus = FMath::Abs(Q->GetActorLocation().Y - Carrier->GetActorLocation().Y) > 1700.f && Sp > 30.f ? 45.f : 0.f;
		Options.Add({ Q, AdvSim, Sp, DistSim, FMath::Clamp(AdvSim, -60.f, 210.f) * 0.72f + Sp * 0.9f + RangeFit + SwitchBonus });
	}
	Options.Sort([](const FPassOption& A, const FPassOption& B) { return A.Score > B.Score; });

	const FPassOption* BestOpt = Options.Num() > 0 ? &Options[0] : nullptr;
	const FPassOption* RunOpt = nullptr;
	for (const FPassOption& Opt : Options)
	{
		if ((Opt.Target->TacticalIntent == ETacticalIntent::LineBreakingRun || Opt.Target->TacticalIntent == ETacticalIntent::Overlap) && Opt.Space > 12.f && Opt.AdvanceSim > 30.f)
		{
			RunOpt = &Opt;
			break;
		}
	}
	const bool bWindowOpen = BestOpt && BestOpt->Space > 8.f && BestOpt->AdvanceSim > 25.f;
	const bool bWideInFinalThird = FMath::Abs(Carrier->GetActorLocation().Y) > 1700.f && DistToGoal < 3400.f;
	const bool bOwnThird = DistToGoal > 7600.f;

	AFootballerCharacter* DummySwitch = nullptr;
	if (DistToGoal < 3350.f && FMath::Abs(Carrier->GetActorLocation().Y) < 2050.f && Carrier->PossessionTime > 0.32f)
	{
		const bool bAngled = FMath::Abs(Carrier->GetActorLocation().Y) > 700.f && DistToGoal > 1150.f;
		const bool bUseFinesse = bAngled && DiffScale >= 1.f && DeterministicNoise(MatchElapsedSeconds * 1.9f, Carrier->PlayerId) < 0.72f;
		const float AimY = bUseFinesse ? FMath::Sign(-Carrier->GetActorLocation().Y) * 0.82f : (DeterministicNoise(MatchElapsedSeconds, Carrier->PlayerId) - 0.5f) * 1.4f;
		Carrier->TryExecuteKick(EKickKind::Shoot, FVector2D(Sign, FMath::Clamp(AimY, -0.92f, 0.92f)), (bUseFinesse ? 0.62f : 0.66f) + DiffScale * 0.1f, bUseFinesse, Ball, AllPlayers, this, InOutStats, DummySwitch);
	}
	else if (bWideInFinalThird && Carrier->PossessionTime > 0.55f)
	{
		Carrier->TryExecuteKick(EKickKind::Lob, FVector2D(AttackGoalX - Carrier->GetActorLocation().X, -Carrier->GetActorLocation().Y).GetSafeNormal(), 0.55f, false, Ball, AllPlayers, this, InOutStats, DummySwitch);
	}
	else if (bOwnThird && bUnderPressure && !bWindowOpen && Carrier->PossessionTime > 0.3f)
	{
		Carrier->TryExecuteKick(EKickKind::Lob, FVector2D(Sign, 0.f), 0.65f, false, Ball, AllPlayers, this, InOutStats, DummySwitch);
	}
	else if (bUnderPressure && !bWindowOpen && Carrier->SkillCooldown <= 0.f && DiffScale >= 1.f && DeterministicNoise(MatchElapsedSeconds * 1.3f, Carrier->PlayerId) < 0.28f)
	{
		Carrier->TryBodyFeint(FVector2D(Sign, Carrier->GetActorLocation().Y < 0.f ? 0.7f : -0.7f), Ball);
	}
	else if ((bUnderPressure && Carrier->PossessionTime > 0.32f) || (bWindowOpen && Carrier->PossessionTime > 1.2f))
	{
		const FPassOption* Pick = RunOpt ? RunOpt : BestOpt;
		if (Pick && IsValid(Pick->Target))
		{
			const FVector Delta = Pick->Target->GetActorLocation() - Carrier->GetActorLocation();
			const FVector2D Dir = ToXY(Delta).GetSafeNormal();
			const float Power = FMath::Clamp(Pick->DistSim / 340.f, 0.22f, 0.82f);
			Carrier->TryExecuteKick(Pick == RunOpt ? EKickKind::Through : EKickKind::Pass, Dir, Power, false, Ball, AllPlayers, this, InOutStats, DummySwitch);
		}
	}
}

void UTeamTacticalCoordinator::EvaluateKeeperDive(
	AFootballerCharacter* Keeper,
	const AFootballBall* Ball,
	ECpuDifficulty Difficulty,
	float MatchElapsedSeconds) const
{
	if (!IsValid(Keeper) || !IsValid(Ball) || !Ball->bIsActiveShot || Ball->OwnerPlayer != nullptr || Keeper->DiveTimer > 0.f)
	{
		return;
	}

	const float OwnGoalX = TouchlinePitch::OwnGoalX(Keeper->Team);
	const FVector BallLoc = Ball->GetActorLocation();
	const FVector BallVel = Ball->GetBallVelocity();

	if (Keeper->Team == ETouchlineTeam::Sky ? BallVel.X <= 0.f : BallVel.X >= 0.f) return;

	const float TimeToLine = (OwnGoalX - BallLoc.X) / BallVel.X;
	if (TimeToLine <= 0.f || TimeToLine > 0.455f) return;

	const float ForecastY = BallLoc.Y + BallVel.Y * TimeToLine;
	const float ForecastZ = FMath::Max(0.f, BallLoc.Z + BallVel.Z * TimeToLine - 0.5f * 980.f * TimeToLine * TimeToLine);

	if (ForecastZ > TouchlinePitch::CrossbarHeightCm + 40.f ||
		FMath::Abs(ForecastY) > TouchlinePitch::GoalHalfWidthCm + 120.f ||
		FMath::Abs(ForecastY - Keeper->GetActorLocation().Y) < 100.f)
	{
		return;
	}

	const float DiffScale = TouchlinePitch::DifficultyScale(Difficulty);
	Keeper->DiveTargetYCm = FMath::Clamp(
		ForecastY + (DeterministicNoise(MatchElapsedSeconds, Keeper->PlayerId) - 0.5f) * (1.3f - DiffScale) * 240.f,
		-TouchlinePitch::GoalHalfWidthCm - 60.f,
		TouchlinePitch::GoalHalfWidthCm + 60.f);
	Keeper->DiveTimer = 0.7f;
	Keeper->DiveDelay = 0.18f / DiffScale;
	Keeper->TriggerMotion(EFootballerMotion::KeeperDive, 0.8f);
}
