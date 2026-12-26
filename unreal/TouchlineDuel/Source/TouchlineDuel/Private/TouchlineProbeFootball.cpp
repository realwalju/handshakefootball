// Measurements of the football itself: team shape, crowding, possession, shots, dead time, goalkeeping.
#include "TouchlineProbe.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlineGameMode.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"

namespace
{
	constexpr float SampleEvery = 0.1f;

	float Progress(int32 Team, float WorldX)
	{
		return (Team == 0 ? WorldX : -WorldX) + TouchlinePitch::HalfLengthCm;
	}

	float Spread(TArray<float>& Values, int32 DropEnds = 0)
	{
		if (Values.Num() <= DropEnds * 2) return 0.f;
		Values.Sort();
		return Values[Values.Num() - 1 - DropEnds] - Values[DropEnds];
	}
}

void UTouchlineProbeSubsystem::NoteBallPlay(FName EventName)
{
	FFootball& F = Football;
	const AFootballerCharacter* By = Ball->LastTouchPlayer;
	if (!By || TouchlinePitch::TeamIndex(By->Team) != F.ChainTeam)
	{
		if (EventName == TEXT("Tackle")) F.LastAct = TEXT("tackle");
		return;
	}
	if (EventName == TEXT("Touch")) F.LastPassAct = F.LastAct;
	if (EventName == TEXT("Touch") || EventName == TEXT("Dribble")) F.LastAct = TEXT("touch");
	if (EventName != TEXT("Kick")) return;

	const FQueuedFootballAction& Asked = By->QueuedAction;
	static const TCHAR* Kinds[] = { TEXT("pass"), TEXT("through"), TEXT("lob"), TEXT("shot") };
	F.LastAct = By->BallAction.Motion == EFootballerMotion::Header ? TEXT("header") : Kinds[static_cast<int32>(Asked.Kind)];
	++F.Acts.FindOrAdd(F.LastAct).X;
	if (Asked.Target.IsValid())
	{
		++F.Chosen;
		F.ChosenKept += Ball->IntendedReceiver == Asked.Target.Get();
	}
}

void UTouchlineProbeSubsystem::TickFootball(float Dt)
{
	FFootball& F = Football;
	const TArray<TObjectPtr<AFootballerCharacter>>& Players = Game->GetPlayers();
	const FVector BallPos = Ball->GetActorLocation();
	const bool bPlaying = Game->Phase == EMatchPhase::Playing;
	// A new kick-off is a cut, so jumps are allowed there. Everywhere else people and ball have to travel.
	const bool bCut = Game->Phase == EMatchPhase::Kickoff;

	if (F.LastPlayerPos.Num() == Players.Num())
	{
		for (int32 i = 0; i < Players.Num(); ++i)
		{
			F.PlayerJumps += !bCut && !Players[i]->bSentOff && FVector::Dist2D(Players[i]->GetActorLocation(), F.LastPlayerPos[i]) > 60.f;
		}
		F.DeadBallJumps += !bCut && !bPlaying && FVector::Dist(BallPos, F.LastBall) > 90.f;
	}
	F.LastPlayerPos.Reset();
	for (const AFootballerCharacter* P : Players) F.LastPlayerPos.Add(P->GetActorLocation());
	F.LastBall = BallPos;

	if (!bPlaying)
	{
		if (F.bWasPlaying)
		{
			F.DeadLabel = Game->StatusMessage;
			F.DeadSeconds = 0.f;
		}
		F.DeadSeconds += Dt;
		F.bWasPlaying = false;
		F.Holder = -1;
		return;
	}
	if (!F.bWasPlaying && !F.DeadLabel.IsEmpty()) F.DeadTime.FindOrAdd(F.DeadLabel).Add(F.DeadSeconds);
	F.bWasPlaying = true;
	F.ThirdTime[FMath::Clamp(FMath::FloorToInt32((BallPos.X + TouchlinePitch::HalfLengthCm) / (TouchlinePitch::LengthCm / 3.f)), 0, 2)] += Dt;

	const AFootballerCharacter* Carrier = Ball->OwnerPlayer;
	const int32 TeamShots = Game->Stats.Coral.Shots + Game->Stats.Sky.Shots;
	if (TeamShots > F.Shots)
	{
		F.Shots = TeamShots;
		const float GoalX = Ball->LastTouchTeam == ETouchlineTeam::Coral ? TouchlinePitch::HalfLengthCm : -TouchlinePitch::HalfLengthCm;
		F.ShotDistance.Add(FVector::Dist2D(BallPos, FVector(GoalX, 0.f, 0.f)) / 100.f);
		F.BoxShots += TouchlinePitch::IsInPenaltyBox(GoalX > 0.f ? ETouchlineTeam::Sky : ETouchlineTeam::Coral, BallPos);
	}

	// Spells of possession: how long they last, how many passes they hold, how long each player keeps the ball.
	F.ChainTime += Dt;
	if (Carrier)
	{
		const int32 Team = TouchlinePitch::TeamIndex(Carrier->Team);
		if (Team != F.ChainTeam)
		{
			if (F.ChainTeam >= 0)
			{
				++F.SpellEnds.FindOrAdd(F.LastAct);
				F.LastAct = TEXT("touch");
				F.ChainPasses.Add(F.ChainCount);
				F.ChainSeconds.Add(F.ChainTime);
			}
			F.ChainTeam = Team;
			F.ChainCount = 0;
			F.ChainTime = 0.f;
		}
		else if (Carrier->PlayerId != F.Holder && F.Holder >= 0)
		{
			++F.ChainCount;
			++F.Acts.FindOrAdd(F.LastPassAct).Y;
		}
		if (Carrier->PlayerId != F.Holder)
		{
			if (F.Holder >= 0) F.HoldSeconds.Add(F.HoldTime);
			F.Holder = Carrier->PlayerId;
			F.HoldTime = 0.f;
		}
		F.HoldTime += Dt;

		const float Along = Progress(Team, BallPos.X);
		const bool bInBox = Along > TouchlinePitch::LengthCm - TouchlinePitch::BoxDepthCm && FMath::Abs(BallPos.Y) < TouchlinePitch::BoxHalfWidthCm;
		const bool bInThird = Along > TouchlinePitch::LengthCm * 2.f / 3.f;
		F.BoxEntries += bInBox && !F.bInBox;
		F.ThirdEntries += bInThird && !F.bInThird;
		F.bInBox = bInBox;
		F.bInThird = bInThird;
	}

	if (Frames % FMath::RoundToInt32(SampleEvery / Dt) != 0) return;

	int32 Near[2] = { 0, 0 };
	for (const AFootballerCharacter* P : Players)
	{
		if (P->bSentOff || P->Attributes.Role == EPlayerRole::GK) continue;
		Near[TouchlinePitch::TeamIndex(P->Team)] += FVector::Dist2D(P->GetActorLocation(), BallPos) < 500.f;
	}
	F.NearBall.Add(Near[0] + Near[1]);
	F.Swarmed += Near[0] > 2 || Near[1] > 2;

	const int32 Attacking = Carrier ? TouchlinePitch::TeamIndex(Carrier->Team) : -1;
	if (Attacking < 0) return;
	TArray<float> Line, Depths, Widths, AttackWidths;
	float Nearest = 5000.f;
	int32 Free = 0;
	for (const AFootballerCharacter* P : Players)
	{
		if (P->bSentOff || P->Attributes.Role == EPlayerRole::GK) continue;
		const FVector At = P->GetActorLocation();
		if (TouchlinePitch::TeamIndex(P->Team) != Attacking)
		{
			const float U = Progress(1 - Attacking, At.X);
			if (P->Attributes.SquadNumber <= 5) Line.Add(U);
			Depths.Add(U);
			Widths.Add(At.Y);
			Nearest = FMath::Min(Nearest, static_cast<float>(FVector::Dist2D(At, Carrier->GetActorLocation())));
			continue;
		}
		AttackWidths.Add(At.Y);
		const float Gap = FVector::Dist2D(At, Carrier->GetActorLocation());
		if (P == Carrier || Gap < 500.f || Gap > 2800.f) continue;
		bool bClear = true;
		for (const AFootballerCharacter* Q : Players)
		{
			if (Q->bSentOff || TouchlinePitch::TeamIndex(Q->Team) == Attacking) continue;
			FVector Flat = Q->GetActorLocation();
			Flat.Z = At.Z;
			bClear &= FMath::PointDistToSegment(Flat, Carrier->GetActorLocation(), At) > 180.f;
		}
		Free += bClear;
	}
	if (Line.Num() == 4)
	{
		F.LineDepth.Add((Line[0] + Line[1] + Line[2] + Line[3]) / 400.f);
		F.LineSpread.Add(Spread(Line) / 100.f);
	}
	F.BlockLength.Add(Spread(Depths) / 100.f);
	F.BlockWidth.Add(Spread(Widths) / 100.f);
	F.AttackWidth.Add(Spread(AttackWidths) / 100.f);
	F.CarrierSpace.Add(Nearest / 100.f);
	F.Options.Add(Free);
}

void UTouchlineProbeSubsystem::ReportFootball()
{
	const FFootball& F = Football;
	const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
	auto Put = [&Out](const TCHAR* Name, double V) { Out->SetNumberField(Name, FMath::RoundToDouble(V * 100.0) / 100.0); };
	const float Samples = FMath::Max(1, F.NearBall.Values.Num());
	Put(TEXT("players_within_5m"), F.NearBall.Mean());
	Put(TEXT("players_within_5m_p95"), F.NearBall.Percentile(0.95f));
	Put(TEXT("swarmed_share"), F.Swarmed / Samples);
	Put(TEXT("defence_line_depth_m"), F.LineDepth.Mean());
	Put(TEXT("defence_line_spread_m"), F.LineSpread.Mean());
	Put(TEXT("block_length_m"), F.BlockLength.Mean());
	Put(TEXT("block_width_m"), F.BlockWidth.Mean());
	Put(TEXT("attack_width_m"), F.AttackWidth.Mean());
	Put(TEXT("nearest_opponent_to_carrier_m"), F.CarrierSpace.Mean());
	Put(TEXT("free_options"), F.Options.Mean());
	Put(TEXT("passes_per_spell"), F.ChainPasses.Mean());
	Put(TEXT("spell_seconds"), F.ChainSeconds.Mean());
	Put(TEXT("time_on_ball_p50"), F.HoldSeconds.Percentile(0.5f));
	Put(TEXT("time_on_ball_p90"), F.HoldSeconds.Percentile(0.9f));
	Put(TEXT("shot_distance_mean"), F.ShotDistance.Mean());
	Put(TEXT("shot_distance_max"), F.ShotDistance.Max());
	Put(TEXT("shots_in_box"), F.BoxShots);
	Put(TEXT("box_entries"), F.BoxEntries);
	Put(TEXT("final_third_entries"), F.ThirdEntries);
	Put(TEXT("passes_to_the_chosen"), F.Chosen ? static_cast<float>(F.ChosenKept) / F.Chosen : 1.f);
	const TSharedRef<FJsonObject> Acts = MakeShared<FJsonObject>();
	for (const TPair<FString, FIntPoint>& Pair : F.Acts)
	{
		Acts->SetNumberField(Pair.Key, Pair.Value.X);
		Acts->SetNumberField(Pair.Key + TEXT(" kept"), Pair.Value.Y);
	}
	for (const TPair<FString, int32>& Pair : F.SpellEnds) Acts->SetNumberField(TEXT("spell ends: ") + Pair.Key, Pair.Value);
	Out->SetObjectField(TEXT("acts"), Acts);
	const float Total = FMath::Max(1.f, F.ThirdTime[0] + F.ThirdTime[1] + F.ThirdTime[2]);
	Put(TEXT("ball_in_west_third"), F.ThirdTime[0] / Total);
	Put(TEXT("ball_in_east_third"), F.ThirdTime[2] / Total);
	Put(TEXT("player_jumps"), F.PlayerJumps);
	Put(TEXT("dead_ball_jumps"), F.DeadBallJumps);
	const TSharedRef<FJsonObject> Dead = MakeShared<FJsonObject>();
	for (const TPair<FString, FSeries>& Pair : F.DeadTime)
	{
		Dead->SetStringField(Pair.Key, FString::Printf(TEXT("%d x %.1f s"), Pair.Value.Values.Num(), Pair.Value.Mean()));
	}
	Out->SetObjectField(TEXT("dead_time"), Dead);
	Report->SetObjectField(TEXT("football"), Out);
}

// ---------------------------------------------------------------------------------------------
// Keeper: one striker, one goalkeeper, the same shots many times over.
// ---------------------------------------------------------------------------------------------

namespace
{
	constexpr int32 KeeperRounds = 24;
	constexpr float KeeperSettle = 1.2f;	// time for the goalkeeper to find his position
}

void UTouchlineProbeSubsystem::BuildKeeperCases()
{
	auto Add = [this](const TCHAR* Name, float Distance, float Lateral, float AimY, float Power, bool bFinesse = false)
	{
		KeeperCases.Add({ Name, Distance, Lateral, AimY, Power, bFinesse });
	};
	Add(TEXT("8m_corner"), 8.f, 0.f, 0.95f, 0.6f);
	Add(TEXT("8m_corner_other"), 8.f, 0.f, -0.95f, 0.6f);
	Add(TEXT("8m_straight"), 8.f, 0.f, 0.05f, 0.6f);
	Add(TEXT("11m_corner"), 11.f, 0.f, 0.95f, 0.65f);
	Add(TEXT("11m_corner_other"), 11.f, 0.f, -0.95f, 0.65f);
	Add(TEXT("11m_halfway"), 11.f, 0.f, 0.5f, 0.65f);
	Add(TEXT("16m_corner"), 16.f, 0.f, 0.95f, 0.75f);
	Add(TEXT("16m_corner_other"), 16.f, 0.f, -0.95f, 0.75f);
	Add(TEXT("16m_finesse"), 16.f, 5.f, -0.95f, 0.65f, true);
	Add(TEXT("16m_finesse_other"), 16.f, -5.f, 0.95f, 0.65f, true);
	Add(TEXT("16m_halfway"), 16.f, 0.f, 0.5f, 0.75f);
	Add(TEXT("16m_straight"), 16.f, 0.f, 0.05f, 0.8f);
	Add(TEXT("22m_corner"), 22.f, 0.f, 0.95f, 0.85f);
	Add(TEXT("22m_corner_other"), 22.f, 0.f, -0.95f, 0.85f);
	Add(TEXT("28m_corner"), 28.f, 0.f, 0.95f, 0.95f);
	Add(TEXT("12m_angled_far"), 11.f, 9.f, -0.9f, 0.65f);
	Add(TEXT("12m_angled_near"), 11.f, 9.f, 0.9f, 0.65f);
}

void UTouchlineProbeSubsystem::BeginKeeperCase()
{
	if (++KeeperIndex >= KeeperCases.Num())
	{
		KeeperIndex = 0;
		++KeeperRound;
	}
	if (KeeperRound >= KeeperRounds)
	{
		for (const TPair<FString, FIntVector>& Pair : KeeperTally)
		{
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("goals"), Pair.Value.X);
			Row->SetNumberField(TEXT("saved"), Pair.Value.Y);
			Row->SetNumberField(TEXT("wide"), Pair.Value.Z);
			Report->SetObjectField(Pair.Key, Row);
		}
		Finish();
		return;
	}
	const FKeeperCase& Case = KeeperCases[KeeperIndex];
	AFootballerCharacter* Striker = Game->GetPlayers()[9];
	AFootballerCharacter* Keeper = Game->GetPlayers()[11];
	Isolate(Striker, Keeper);
	const FVector Spot(TouchlinePitch::HalfLengthCm - Case.DistanceM * 100.f, Case.LateralM * 100.f, 0.f);
	Striker->ResetForRestart(Spot, FVector::ForwardVector);
	Keeper->ResetForRestart(FVector(TouchlinePitch::HalfLengthCm - 250.f, 0.f, 0.f), -FVector::ForwardVector);
	Game->ProbeSetup(Striker, Spot + FVector(50.f, 0.f, 0.f));
	KeeperTime = 0.f;
	bKeeperStruck = false;
}

void UTouchlineProbeSubsystem::TickKeeper(float Dt)
{
	const FKeeperCase& Case = KeeperCases[KeeperIndex];
	AFootballerCharacter* Striker = Game->GetPlayers()[9];
	KeeperTime += Dt;
	if (!bKeeperStruck)
	{
		const int32 Variant = KeeperRound % 6;
		if (KeeperTime < KeeperSettle + KeeperRound * 0.03f) return;
		bKeeperStruck = true;
		KeeperTime = 0.f;
		TArray<AFootballerCharacter*> Everyone;
		for (AFootballerCharacter* P : Game->GetPlayers()) Everyone.Add(P);
		AFootballerCharacter* Unused = nullptr;
		// Rounds differ a little in placing and pace, as a person's would.
		Striker->TryExecuteKick(EKickKind::Shoot, FVector2D(1.f, Case.AimY - 0.03f * Variant * FMath::Sign(Case.AimY)), Case.Power + 0.015f * Variant,
			Case.bFinesse, Ball, Everyone, Game->TacticalCoordinator, Game->Stats, Unused);
		return;
	}

	const FVector Pos = Ball->GetActorLocation();
	const bool bGoal = Game->Phase == EMatchPhase::Goal || (Pos.X > TouchlinePitch::HalfLengthCm + 30.f
		&& FMath::Abs(Pos.Y) < TouchlinePitch::GoalHalfWidthCm && Pos.Z < TouchlinePitch::CrossbarHeightCm);
	const bool bSaved = Ball->LastTouchPlayer == Game->GetPlayers()[11];
	const bool bOver = !bGoal && (Pos.X > TouchlinePitch::HalfLengthCm + 30.f || Game->Phase != EMatchPhase::Playing || KeeperTime > 3.f);
	if (!bGoal && !bSaved && !bOver) return;
	FIntVector& Tally = KeeperTally.FindOrAdd(Case.Name, FIntVector::ZeroValue);
	(bGoal ? Tally.X : bSaved ? Tally.Y : Tally.Z)++;
	BeginKeeperCase();
}
