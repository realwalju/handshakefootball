// Decisions with the ball: who to pass to, when to run with it, when to shoot.
#include "TeamTacticalCoordinator.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "HAL/IConsoleManager.h"
#include <cfloat>

namespace
{
	constexpr float ShotBias = 2.2f;	// how much a shot is preferred over keeping the ball
	TAutoConsoleVariable<float> CVarShotFloor(TEXT("td.Football.ShotFloor"), 0.04f, TEXT("Chances of scoring below this are not worth a shot."));
	TAutoConsoleVariable<float> CVarDrive(TEXT("td.Football.Drive"), 13.f, TEXT("Being this many metres nearer to goal makes the ball 2.7 times as valuable. Smaller is more direct."));
	TAutoConsoleVariable<float> CVarFear(TEXT("td.Football.Fear"), 0.25f, TEXT("Weight of what the other side could do with a lost ball."));
	TAutoConsoleVariable<float> CVarPatience(TEXT("td.Football.Patience"), 0.5f, TEXT("How much better than keeping it a pass must look at first."));

	TAutoConsoleVariable<float> CVarKeep(TEXT("td.Football.Keep"), 0.f, TEXT("What having the ball in midfield is worth in itself. More gives longer spells and fewer shots."));
	TAutoConsoleVariable<float> CVarNerve(TEXT("td.Football.Nerve"), 0.6f, TEXT("The chance a man gives himself of taking the ball past somebody right in his way."));

	FVector2D ToXY(const FVector& V) { return FVector2D(V.X, V.Y); }

	bool OnPitch(const FVector2D& At, float Margin)
	{
		return FMath::Abs(At.X) < TouchlinePitch::HalfLengthCm - Margin && FMath::Abs(At.Y) < TouchlinePitch::HalfWidthCm - Margin;
	}

	/** What it is worth just to have the ball, against losing it: plenty in midfield, nothing at the edge of their box. */
	float KeepingIt(ETouchlineTeam Team, const FVector2D& From)
	{
		return CVarKeep.GetValueOnGameThread() * FMath::Clamp((FMath::Abs(TouchlinePitch::AttackGoalX(Team) - From.X) - 1650.f) / 2000.f, 0.f, 1.f);
	}

	/** Seconds a firm pass along the ground takes. */
	float PassTime(float DistanceCm) { return 0.08f + DistanceCm / 1250.f; }

	/** How far the other goalkeeper stands to one side of the middle of his goal, seen from the shooter. */
	float KeeperOffLine(const AFootballerCharacter* Shooter, const TArray<AFootballerCharacter*>& AllPlayers)
	{
		float KeeperY = 0.f;
		for (const AFootballerCharacter* Q : AllPlayers)
		{
			if (IsValid(Q) && !Q->bSentOff && Q->Team != Shooter->Team && Q->Attributes.Role == EPlayerRole::GK) KeeperY = Q->GetActorLocation().Y;
		}
		return KeeperY - Shooter->GetActorLocation().Y * 0.12f;
	}

	float PassPower(EKickKind Kind, float DistanceCm) { return FMath::Clamp(DistanceCm / (Kind == EKickKind::Lob ? 6000.f : 3000.f), 0.25f, 0.85f); }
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

float UTeamTacticalCoordinator::Threat(ETouchlineTeam Team, const FVector2D& At)
{
	const FVector2D ToGoal(TouchlinePitch::AttackGoalX(Team) - At.X, -At.Y);
	const float Metres = ToGoal.Size() / 100.f;
	const float Central = FMath::Abs(ToGoal.X) / FMath::Max(1.f, static_cast<float>(ToGoal.Size()));
	return 0.42f * FMath::Exp(-Metres / CVarDrive.GetValueOnGameThread()) * (0.6f + 0.4f * Central);
}

float UTeamTacticalCoordinator::ChanceOfScoring(const AFootballerCharacter* Shooter, const TArray<AFootballerCharacter*>& AllPlayers)
{
	const FVector2D From = ToXY(Shooter->GetActorLocation());
	const float GoalX = TouchlinePitch::AttackGoalX(Shooter->Team);
	const FVector2D Posts[2] = { FVector2D(GoalX, -TouchlinePitch::GoalHalfWidthCm), FVector2D(GoalX, TouchlinePitch::GoalHalfWidthCm) };
	const float Open = FMath::Acos(FMath::Clamp(FVector2D::DotProduct((Posts[0] - From).GetSafeNormal(), (Posts[1] - From).GetSafeNormal()), -1.f, 1.f));
	float Chance = FMath::Min(0.85f, 1.15f * FMath::Pow(Open, 2.5f));
	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team == Shooter->Team || Q->Attributes.Role == EPlayerRole::GK) continue;
		const FVector2D At = ToXY(Q->GetActorLocation());
		const float Gap = FVector2D::Distance(At, From);
		if (Gap < 200.f) Chance *= 0.85f;
		if (Gap < 1800.f && LaneDistance2D(At, From, FVector2D(GoalX, From.Y * 0.1f)) < 110.f) Chance *= 0.72f;
	}
	return Chance;
}

float UTeamTacticalCoordinator::PassSafety(const AFootballerCharacter* Passer, const FVector2D& To, const TArray<AFootballerCharacter*>& AllPlayers)
{
	const FVector2D From = ToXY(Passer->GetActorLocation());
	const float Length = FVector2D::Distance(From, To);
	float Margin = 1.f;
	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team == Passer->Team) continue;
		for (float Along = 0.2f; Along <= 1.01f; Along += 0.2f)
		{
			Margin = FMath::Min(Margin, ReachTime(Q, FMath::Lerp(From, To, Along)) - PassTime(Length * Along));
		}
	}
	return 1.f / (1.f + FMath::Exp(-7.f * Margin));
}

float UTeamTacticalCoordinator::BestCarry(const AFootballerCharacter* Carrier, const TArray<AFootballerCharacter*>& AllPlayers, FVector2D& OutDirection)
{
	const FVector2D From = ToXY(Carrier->GetActorLocation());
	const FVector2D Heading = ToXY(Carrier->GetActorForwardVector()).GetSafeNormal();
	const ETouchlineTeam Other = Carrier->Team == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
	const float Here = 0.005f + Threat(Carrier->Team, From);
	const float Own = KeepingIt(Carrier->Team, From);
	float Pressure = 400.f;
	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (IsValid(Q) && !Q->bSentOff && Q->Team != Carrier->Team) Pressure = FMath::Min(Pressure, FVector2D::Distance(ToXY(Q->GetActorLocation()), From));
	}
	const float Settled = FMath::GetMappedRangeValueClamped(FVector2D(130.f, 400.f), FVector2D(0.65f, 1.f), Pressure);
	const float Nerve = CVarNerve.GetValueOnGameThread() + 0.15f * Carrier->GetWorld()->GetAuthGameMode<ATouchlineGameMode>()->GetLevel(Carrier->Team).Poise;
	float Best = -FLT_MAX;
	for (int32 i = 0; i < 16; ++i)
	{
		const float Angle = i * UE_TWO_PI / 16.f;
		const FVector2D Dir(FMath::Cos(Angle), FMath::Sin(Angle));
		const FVector2D To = From + Dir * 750.f;
		if (!OnPitch(To, 130.f)) continue;
		float Gap = 700.f;
		for (const AFootballerCharacter* Q : AllPlayers)
		{
			if (!IsValid(Q) || Q->bSentOff || Q->Team == Carrier->Team) continue;
			const FVector2D At = ToXY(Q->GetActorLocation()) + ToXY(Q->GetVelocity()) * 0.25f;
			Gap = FMath::Min(Gap, LaneDistance2D(At, From + Dir * 120.f, To));
		}
		// Room to run counts for more than anything: at a set defender he usually loses it.
		const float Keep = FMath::Lerp(Nerve, 0.97f, FMath::Clamp((Gap - 90.f) / 380.f, 0.f, 1.f)) * Settled;
		const float Value = Keep * (Own + Threat(Carrier->Team, To)) - (1.f - Keep) * CVarFear.GetValueOnGameThread() * Threat(Other, To)
			+ Here * 0.12f * FVector2D::DotProduct(Heading, Dir);
		if (Value > Best)
		{
			Best = Value;
			OutDirection = Dir;
		}
	}
	return Best;
}

UTeamTacticalCoordinator::FPassPlan UTeamTacticalCoordinator::BestPass(
	const AFootballerCharacter* Passer, const TArray<AFootballerCharacter*>& AllPlayers, const TSet<int32>& Offside, float Error) const
{
	const ETouchlineTeam Team = Passer->Team;
	const ETouchlineTeam Other = Team == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
	const float Sign = TouchlinePitch::AttackSign(Team);
	const FVector2D From = ToXY(Passer->GetActorLocation());
	const FVector2D Heading = ToXY(Passer->GetActorForwardVector()).GetSafeNormal();
	const bool bWide = FMath::Abs(From.Y) > 1300.f && Progress(Team, From.X) > 7700.f;
	const float Own = KeepingIt(Team, From);
	FPassPlan Best;

	for (AFootballerCharacter* Q : AllPlayers)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team != Team || Q == Passer || Q->Attributes.Role == EPlayerRole::GK || Offside.Contains(Q->PlayerId)) continue;
		const FVector2D At = ToXY(Q->GetActorLocation());
		const FVector2D Velocity = ToXY(Q->GetVelocity());
		const float Distance = FVector2D::Distance(From, At);
		if (Distance < 450.f || Distance > 5000.f) continue;

		for (const EKickKind Kind : { EKickKind::Pass, EKickKind::Through, EKickKind::Lob })
		{
			const bool bCross = Kind == EKickKind::Lob && bWide && Progress(Team, At.X) > 8900.f && FMath::Abs(At.Y) < 1100.f;
			if (Kind == EKickKind::Pass && Distance > 3200.f) continue;
			if (Kind == EKickKind::Through && (Distance > 3000.f || Sign * Velocity.X < 250.f)) continue;
			if (Kind == EKickKind::Lob && !bCross && Distance < 2200.f) continue;

			// Where the kick will be aimed (FootballerBallSkills.cpp): ahead of him, a through ball further still.
			FVector2D To = At + Velocity * (0.85f * FMath::Min(1.3f, PassTime(Distance)));
			if (Kind == EKickKind::Through) To += Velocity.GetSafeNormal() * (300.f + 450.f * PassPower(Kind, Distance));
			if (!OnPitch(To, 100.f)) continue;
			float Space = 1100.f;
			float Rival = 9.f;
			for (const AFootballerCharacter* O : AllPlayers)
			{
				if (!IsValid(O) || O->bSentOff || O->Team == Team) continue;
				Space = FMath::Min(Space, FVector2D::Distance(ToXY(O->GetActorLocation()), To));
				Rival = FMath::Min(Rival, ReachTime(O, To));
			}

			// A ball in the air gives everybody within a few metres of where it lands time to get under it.
			float Safety = Kind == EKickKind::Lob ? (bCross ? 0.16f : 0.04f) + (bCross ? 0.55f : 0.33f) * FMath::Max(0.f, Space - 250.f) / 850.f : PassSafety(Passer, To, AllPlayers);
			if (Kind == EKickKind::Through) Safety *= 1.f / (1.f + FMath::Exp(-7.f * (Rival - ReachTime(Q, To))));
			// Awkward across the body or backwards out of the feet.
			Safety *= 0.86f + 0.14f * FMath::Clamp(1.f + FVector2D::DotProduct(Heading, (To - From).GetSafeNormal()), 0.f, 1.f);
			Safety = FMath::Clamp(Safety + FMath::FRandRange(-Error, Error), 0.02f, 0.98f);
			const float Room = 0.72f + 0.28f * FMath::Min(1.f, Space / 700.f);
			const float Value = Safety * (Own + Threat(Team, To) * Room) - (1.f - Safety) * CVarFear.GetValueOnGameThread() * Threat(Other, FMath::Lerp(From, To, 0.6f));
			if (Value > Best.Value) Best = { Q, Kind, Value, Safety, Distance, bCross };
		}
	}
	return Best;
}

void UTeamTacticalCoordinator::EvaluateCpuCarrierDecision(
	AFootballerCharacter* Carrier,
	const TArray<AFootballerCharacter*>& AllPlayers,
	AFootballBall* Ball,
	const TouchlinePitch::FDifficulty& Level,
	FMatchStats& InOutStats)
{
	if (!IsValid(Carrier) || !IsValid(Ball) || Ball->OwnerPlayer != Carrier || Carrier->ActionCooldown > 0.f || Carrier->QueuedAction.bValid || Carrier->CpuDecisionTimer > 0.f) return;

	const float Error = 0.13f / FMath::Square(Level.Wits);
	const bool bKeeper = Carrier->Attributes.Role == EPlayerRole::GK;
	Carrier->CpuDecisionTimer = 0.2f / Level.Wits;
	const float Held = Carrier->PossessionTime;

	const float Sign = TouchlinePitch::AttackSign(Carrier->Team);
	const FVector2D From = ToXY(Carrier->GetActorLocation());
	float Pressure = 5000.f;
	for (const AFootballerCharacter* Q : AllPlayers)
	{
		if (IsValid(Q) && !Q->bSentOff && Q->Team != Carrier->Team) Pressure = FMath::Min(Pressure, FVector2D::Distance(ToXY(Q->GetActorLocation()), From));
	}
	// Somebody with poise has looked up before the ball came, and plays it at once with a man on him.
	const float Settling = FMath::Lerp(0.3f / Level.Wits, 0.1f, Pressure < 220.f ? Level.Poise : 0.f);
	if (Held < (bKeeper ? 1.3f : Settling)) return;

	const FPassPlan Plan = BestPass(Carrier, AllPlayers, ComputeOffsidePlayerIds(Carrier->Team, Carrier, AllPlayers, Ball), Error);
	FVector2D Way;
	const float Carry = BestCarry(Carrier, AllPlayers, Way);
	AFootballerCharacter* Unused = nullptr;

	if (!bKeeper)
	{
		const float Chance = ChanceOfScoring(Carrier, AllPlayers);
		// He does not shoot in hope from 25 m either, and with nobody near him he goes closer first.
		const float Floor = CVarShotFloor.GetValueOnGameThread() + 0.04f * Level.Poise;
		const float Bias = FMath::Lerp(ShotBias, 1.2f, Level.Poise * FMath::Clamp((Pressure - 150.f) / 250.f, 0.f, 1.f));
		if (Chance > Floor && Chance * Bias * Level.Finishing > FMath::Max(Plan.Value, Carry))
		{
			const float GoalX = TouchlinePitch::AttackGoalX(Carrier->Team);
			const float Range = FVector2D::Distance(From, FVector2D(GoalX, 0.f));
			const float KeeperSide = KeeperOffLine(Carrier, AllPlayers);
			const float Side = FMath::Abs(KeeperSide) < 25.f ? (FMath::FRand() < 0.5f ? -1.f : 1.f) : -FMath::Sign(KeeperSide);
			const bool bFinesse = Range > 1300.f && Range < 2300.f && FMath::Abs(From.Y) > 450.f && Pressure > 250.f;
			const float AimY = Side * 0.82f * Level.Finishing + FMath::FRandRange(-0.3f, 0.3f) * Level.Stray;
			const float Power = FMath::Clamp(0.42f + Range / 5500.f + FMath::FRandRange(-0.08f, 0.1f) * Level.Stray, 0.4f, 0.95f);
			Carrier->TryExecuteKick(EKickKind::Shoot, FVector2D(Sign, FMath::Clamp(AimY, -1.f, 1.f)), Power, bFinesse, Ball, AllPlayers, this, InOutStats, Unused);
			return;
		}
	}
	if (!Plan.Target) return;

	// Wait for something better while there is room; settle for less when there is not.
	const float Here = 0.005f + Threat(Carrier->Team, From);
	const float Hurry = FMath::Clamp((300.f + 120.f * Level.Poise - Pressure) / 165.f, 0.f, 1.f);
	const float Wanted = CVarPatience.GetValueOnGameThread() * (1.f - 0.5f * Level.Poise) * FMath::Max(0.f, 1.f - Held / 2.2f) * (1.f - Hurry) - 0.25f * Hurry;
	const bool bClear = !bKeeper && Hurry > 0.4f && Plan.Safety < 0.5f && Progress(Carrier->Team, From.X) < 2600.f;
	if (!bKeeper && !bClear && (Plan.Value - Carry) / Here < Wanted) return;

	const FVector2D To = ToXY(Plan.Target->GetActorLocation()) - From;
	const EKickKind Kind = bClear ? EKickKind::Lob : Plan.Kind;
	const float Power = bClear ? 0.8f : Plan.bCross ? 0.6f : PassPower(Kind, Plan.Distance);
	Carrier->TryExecuteKick(Kind, bClear ? FVector2D(Sign, FMath::Sign(From.Y) * 0.4f).GetSafeNormal() : To.GetSafeNormal(), Power, false, Ball, AllPlayers, this, InOutStats, Unused);
	if (!bClear) Carrier->QueuedAction.Target = Plan.Target;
}

FVector2D UTeamTacticalCoordinator::HelpShot(const AFootballerCharacter* Shooter, const FVector2D& Aim, const TArray<AFootballerCharacter*>& AllPlayers, float Help) const
{
	// A side that was clearly asked for stays the side.
	const float Side = FMath::Abs(Aim.Y) > 0.3f ? FMath::Sign(Aim.Y) : KeeperOffLine(Shooter, AllPlayers) > 0.f ? -1.f : 1.f;
	return FVector2D(Aim.X, FMath::Lerp(Aim.Y, Side * 0.8f, Help));
}

AFootballerCharacter* UTeamTacticalCoordinator::PickRestartTarget(const AFootballerCharacter* Taker, ESetPieceKind Kind, const TArray<AFootballerCharacter*>& AllPlayers) const
{
	return BestPass(Taker, AllPlayers, TSet<int32>(), 0.05f).Target;
}
