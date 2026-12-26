// The ball is dead: everybody walks to his place, the ball comes back, and somebody takes it.
#include "TouchlineGameMode.h"
#include "BroadcastCameraActor.h"
#include "MatchReferee.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlinePlayerController.h"
#include "Engine/World.h"
#include <cfloat>

namespace
{
	constexpr float BallRunsOn = 0.55f;		// how long a ball that went out is left to run
	constexpr float BallReturn = 0.8f;		// and how long it takes to be thrown back
	constexpr float HumanPatience = 7.f;	// then the taker stops waiting for a button
	constexpr float SetupLimit = 15.f;		// a stand-in keeper may have to cross the pitch
	constexpr float RunUpLimit = 3.f;		// a taker who is held up for longer is put where he should be

	/** Where the taker waits, measured back from the ball along the way he is aiming. */
	float RunUp(ESetPieceKind Kind)
	{
		switch (Kind)
		{
		case ESetPieceKind::None: return 55.f;
		case ESetPieceKind::ThrowIn: return 0.f;
		case ESetPieceKind::Penalty: return 330.f;
		default: return 230.f;
		}
	}

	/** How far the other side stays away from the ball. */
	float RoomAt(ESetPieceKind Kind) { return Kind == ESetPieceKind::ThrowIn ? 200.f : 915.f; }
}

FFootballerInputState ATouchlineGameMode::GetTeamInput(ETouchlineTeam Team) const
{
	if (IsBotTeam(Team)) return FFootballerInputState();
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const ATouchlinePlayerController* PC = Cast<ATouchlinePlayerController>(It->Get());
		if (PC && PC->ControlledTeam == Team) return PC->CurrentInputState;
	}
	return FFootballerInputState();
}

AFootballerCharacter* ATouchlineGameMode::PickTaker(ESetPieceKind Kind, ETouchlineTeam Team, const FVector& Spot) const
{
	AFootballerCharacter* Best = nullptr;
	float BestCost = FLT_MAX;
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P) || P->bSentOff || P->Team != Team) continue;
		float Cost = FVector::Dist2D(P->GetActorLocation(), Spot);
		const int32 Number = P->Attributes.SquadNumber;
		switch (Kind)
		{
		case ESetPieceKind::None:
		case ESetPieceKind::Penalty: Cost = FMath::Abs(Number - 10) * 5000.f; break;
		case ESetPieceKind::Corner: Cost += Number == 6 || Number == 9 ? 0.f : Number == 7 || Number == 8 ? 300.f : 900.f; break;
		case ESetPieceKind::ThrowIn: Cost += P->Attributes.Role == EPlayerRole::CB || P->Attributes.Role == EPlayerRole::ST ? 500.f : 0.f; break;
		case ESetPieceKind::FreeKick: Cost += Number >= 6 ? 0.f : 500.f; break;
		default: break;
		}
		// Goal kicks are the keeper's and nothing else is, unless there is nobody left to do it.
		if ((P->Attributes.Role == EPlayerRole::GK) != (Kind == ESetPieceKind::GoalKick)) Cost += 1.e6f;
		if (Cost < BestCost) { BestCost = Cost; Best = P; }
	}
	return Best;
}

void ATouchlineGameMode::BeginRestart(ESetPieceKind Kind, ETouchlineTeam Team, const FVector& Spot)
{
	Restart = FRestart();
	Restart.Kind = Kind;
	Restart.Team = Team;
	Restart.Spot = Spot;
	Restart.Taker = PickTaker(Kind, Team, Spot);
	HandPicks[0] = HandPicks[1] = FHandPick();
	if (Kind == ESetPieceKind::Penalty)
	{
		ResetMatchInput();
		const ETouchlineTeam Other = Team == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
		const bool bTwoPeople = !IsBotTeam(Team) && !IsBotTeam(Other);
		Restart.Penalty.SetUp(Team, IsBotTeam(Other), bTwoPeople ? ECpuDifficulty::Normal : CpuDifficulty);
	}
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ATouchlinePlayerController* PC = Cast<ATouchlinePlayerController>(It->Get())) PC->DropPresses();
	}
	const FVector GoalWay(TouchlinePitch::AttackGoalX(Team) - Spot.X, -Spot.Y, 0.f);
	Restart.Aim = Kind == ESetPieceKind::None ? FVector2D(-TouchlinePitch::AttackSign(Team), 0.f)
		: Kind == ESetPieceKind::ThrowIn ? FVector2D(0.f, -FMath::Sign(Spot.Y))
		: Kind == ESetPieceKind::GoalKick ? FVector2D(TouchlinePitch::AttackSign(Team), 0.f)
		: FVector2D(GoalWay).GetSafeNormal();
	Phase = Kind == ESetPieceKind::None ? EMatchPhase::Kickoff : Kind == ESetPieceKind::Penalty ? EMatchPhase::Penalty : EMatchPhase::SetPiece;

	// The ball rolls on by itself; whoever had it lets go.
	if (MatchBall)
	{
		if (IsValid(MatchBall->OwnerPlayer)) MatchBall->SetPossession(nullptr, 0.f);
		MatchBall->bHasActivePass = false;
		MatchBall->IntendedReceiver = nullptr;
		MatchBall->bIsActiveShot = false;
	}
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P)) continue;
		P->QueuedAction = FQueuedFootballAction();
		P->bChasingBall = false;
		if (P->IsAboutToPlay()) P->BallAction = FBallAction();
	}
	if (Kind != ESetPieceKind::None)
	{
		TacticalCoordinator->PlanRestart(Kind, Team, Spot, Restart.Taker.Get(), Players, Restart.Places);
	}
	SetSelectedPlayer(Team, Restart.Taker.Get());
}

void ATouchlineGameMode::MoveTo(AFootballerCharacter* Player, const FVector& Place, bool bHurry, float DeltaTime)
{
	const float Distance = FVector::Dist2D(Player->GetActorLocation(), Place);
	Player->TacticalIntent = ETacticalIntent::Shape;
	Player->TacticalTargetCm = Place;
	Player->TacticalTargetSpeedCm = bHurry ? TouchlinePitch::SprintSpeedCm : TouchlinePitch::JogSpeedCm * (Distance > 700.f ? 1.f : 0.62f);
	Player->DriveToTarget(MatchBall, DeltaTime);
}

void ATouchlineGameMode::StepRestart(float DeltaTime)
{
	FRestart& R = Restart;
	if (IsShowingCard())
	{
		for (AFootballerCharacter* P : Players)
		{
			if (!IsValid(P) || P->bSentOff || P->bBeingBooked) continue;
			const FVector* Place = R.Places.Find(P->PlayerId);
			const FVector Clear = Referee->KeepClear(Place ? *Place : P->GetActorLocation(), BroadcastCamera->Director.GetCardCamera());
			MoveTo(P, Clear, false, DeltaTime);
		}
		StepPlayerSeparation(DeltaTime);
		return;
	}
	AFootballerCharacter* Taker = R.Taker.Get();
	if (!Taker || Taker->bSentOff)
	{
		R.Taker = Taker = PickTaker(R.Kind, R.Team, R.Spot);
		SetSelectedPlayer(R.Team, Taker);
	}
	const bool bPenalty = R.Kind == ESetPieceKind::Penalty;
	if (!Taker || (RemainingClockSeconds <= 0.f && !bPenalty))
	{
		EndMatch();
		return;
	}
	R.Age += DeltaTime;
	const bool bBotTakes = IsBotTeam(R.Team);
	const bool bThrow = R.Kind == ESetPieceKind::ThrowIn;

	const FFootballerInputState TakerInput = GetTeamInput(R.Team);
	if (!bBotTakes && !R.bTaking && R.ReadyFor > 0.f && TakerInput.MoveAxis.Size() > 0.3f)
	{
		if (bPenalty) R.Penalty.Aim(TakerInput.MoveAxis, DeltaTime);
		else
		{
			const FVector2D Wanted = R.GetAllowedAim(TakerInput.MoveAxis);
			const double Turn = FMath::FindDeltaAngleRadians(FMath::Atan2(R.Aim.Y, R.Aim.X), FMath::Atan2(Wanted.Y, Wanted.X));
			R.Aim = R.Aim.GetRotated(FMath::RadiansToDegrees(Turn) * FMath::Min(1.f, DeltaTime * 7.f));
		}
	}

	// Taker: to his mark, then the run-up.
	const FVector Aim3(R.Aim.X, R.Aim.Y, 0.f);
	const FVector Mark = bThrow ? R.Spot + FVector(0.f, FMath::Sign(R.Spot.Y) * 25.f, 0.f) : R.Spot - Aim3 * (R.bTaking ? 55.f : RunUp(R.Kind));
	if (R.bTaking) R.RunUpFor += DeltaTime;
	const bool bSetupLate = R.ReadyFor == 0.f && R.Age > SetupLimit;
	const bool bRunUpLate = R.RunUpFor > RunUpLimit;
	const float ToMark = FVector::Dist2D(Taker->GetActorLocation(), Mark);
	bool bThere = !Taker->IsDown() && ToMark < (R.bTaking ? 95.f : R.ReadyFor > 0.f ? 160.f : 60.f);
	if (!bThere && (bSetupLate || bRunUpLate))
	{
		Taker->ResetForRestart(Mark, Aim3);
		bThere = true;
	}
	if (R.bTaking && !bThrow)
	{
		FFootballerInputState RunUpInput;
		RunUpInput.MoveAxis = FVector2D(Mark - Taker->GetActorLocation()).GetSafeNormal();
		Taker->DriveLocomotion(RunUpInput, MatchBall, DeltaTime);
	}
	else
	{
		MoveTo(Taker, Mark, true, DeltaTime);
		if (bThere) Taker->SetActorRotation(FMath::RInterpTo(Taker->GetActorRotation(), Aim3.Rotation(), DeltaTime, 11.f));
	}

	bool bKeeperThere = true;
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P) || P->bSentOff || P == Taker) continue;
		const bool bKeeper = bPenalty && P->Team != R.Team && P->Attributes.Role == EPlayerRole::GK;
		const FVector* Place = R.Places.Find(P->PlayerId);
		if (!bPenalty && IsHumanControlled(P))
		{
			FFootballerInputState Input = GetTeamInput(P->Team);
			const FVector2D Off(P->GetActorLocation() - R.Spot);
			const FVector2D Out = Off.GetSafeNormal();
			const float Spare = P->Team == R.Team ? UE_BIG_NUMBER : Off.Size() - RoomAt(R.Kind);
			if (Spare < 0.f)
			{
				// Too close: he makes room first, whatever the stick says.
				MoveTo(P, Place ? *Place : R.Spot + FVector(Out * (RoomAt(R.Kind) + 100.f), 0.0), true, DeltaTime);
				continue;
			}
			if (Input.MoveAxis.Size() > 0.1f)
			{
				// From here on he can go round the ball, but no nearer to it.
				const double Inwards = FMath::Max(0.0, -FVector2D::DotProduct(Input.MoveAxis, Out));
				Input.MoveAxis += Out * Inwards * FMath::GetMappedRangeValueClamped(FVector2f(30.f, 330.f), FVector2f(1.f, 0.f), Spare);
				P->DriveLocomotion(Input, MatchBall, DeltaTime);
				continue;
			}
		}
		if (bKeeper)
		{
			if (Place && R.ReadyFor == 0.f && (P->IsDown() || FVector::Dist2D(*Place, P->GetActorLocation()) > 30.f))
			{
				if (bSetupLate) P->ResetForRestart(*Place, R.Spot - *Place);
				else bKeeperThere = false;
			}
			StepPenaltyKeeper(P, DeltaTime);
			continue;
		}
		MoveTo(P, Place ? *Place : P->GetActorLocation(), Place && FVector::Dist2D(*Place, P->GetActorLocation()) > 900.f, DeltaTime);
	}

	StepDeadBall(DeltaTime);
	StepPlayerSeparation(DeltaTime);

	const float BallAt = R.Kind == ESetPieceKind::None ? 0.f : BallRunsOn + BallReturn;
	const bool bReady = !Taker->IsDown() && R.Age > BallAt + 0.1f && ((bThere && bKeeperThere) || R.ReadyFor > 0.f);
	// Nobody's patience runs out while the pictures before kick-off are still on.
	const bool bOpening = BroadcastCamera && BroadcastCamera->Director.IsOpening();
	R.ReadyFor = !bReady ? 0.f : bOpening ? UE_KINDA_SMALL_NUMBER : R.ReadyFor + DeltaTime;
	if (bPenalty) R.Penalty.bWaiting = bReady && !R.bTaking;
	if (R.bTaking)
	{
		if (bThere) TakeRestart();
		return;
	}
	// Corners and free kicks wait for the big men to come up; a penalty and a kick-off have their moment of quiet.
	const float Beat = R.Kind == ESetPieceKind::Corner || R.Kind == ESetPieceKind::FreeKick ? FMath::Max(0.5f, 3.f - R.Age + R.ReadyFor)
		: bPenalty ? 1.6f : R.Kind == ESetPieceKind::None ? 1.2f : R.Kind == ESetPieceKind::GoalKick ? 0.7f : 0.45f;
	if (R.ReadyFor > (bBotTakes ? Beat : HumanPatience))
	{
		DecideRestart();
		R.bTaking = true;
	}
}

void ATouchlineGameMode::StepDeadBall(float DeltaTime)
{
	FRestart& R = Restart;
	const bool bThrow = R.Kind == ESetPieceKind::ThrowIn;
	AFootballerCharacter* Taker = R.Taker.Get();
	if (R.Kind == ESetPieceKind::None || R.Age < BallRunsOn || !Taker) return;
	if (!R.bBallReturning)
	{
		R.bBallReturning = true;
		R.BallFrom = MatchBall->GetActorLocation();
	}

	if (MatchBall->bInHands) return;

	const bool bAtLine = bThrow && FVector::Dist2D(Taker->GetActorLocation(), R.Spot) < 160.f;
	const FVector Goal = bAtLine ? Taker->GetHandsLocation() : R.Spot + FVector(0.f, 0.f, TouchlinePitch::BallRadiusCm);
	const float Along = (R.Age - BallRunsOn) / BallReturn;
	if (Along < 1.f)
	{
		// Tossed back by somebody off the pitch.
		FVector At = FMath::Lerp(R.BallFrom, Goal, FMath::InterpEaseInOut(0.f, 1.f, Along, 1.5f));
		At.Z += FMath::Sin(Along * UE_PI) * FMath::Min(180.f, FVector::Dist2D(R.BallFrom, Goal) * 0.2f);
		MatchBall->ReleaseForKick(At, (At - MatchBall->GetActorLocation()) / DeltaTime, FVector::ZeroVector, false, false, nullptr);
	}
	else if (bAtLine)
	{
		MatchBall->TakeInHands(Taker);
	}
	else
	{
		MatchBall->ResetBallAt(R.Spot);
	}
}

void ATouchlineGameMode::DecideRestart()
{
	FRestart& R = Restart;
	const AFootballerCharacter* Taker = R.Taker.Get();
	const float Goal = TouchlinePitch::AttackGoalX(R.Team);
	const float Sign = TouchlinePitch::AttackSign(R.Team);
	const FVector2D Spot(R.Spot);
	const float Range = FVector2D::Distance(Spot, FVector2D(Goal, 0.f));
	R.bFinesse = false;
	R.Kick = EKickKind::Pass;
	R.Power = 0.35f;

	if (R.Kind == ESetPieceKind::Penalty)
	{
		const float Side = FMath::FRand() < 0.5f ? -1.f : 1.f;
		const bool bMiddle = FMath::FRand() < 0.12f;
		const float Across = bMiddle ? FMath::FRandRange(0.f, 45.f) : FMath::FRandRange(225.f, 360.f);
		const float Height = FMath::FRand() < 0.42f ? FMath::FRandRange(155.f, 232.f) : FMath::FRandRange(25.f, 100.f);
		R.Penalty.Target = FVector(Goal, Side * Across, Height);
		ChoosePenalty(EKickKind::Shoot, FMath::FRandRange(0.44f, 0.89f));
	}
	else if (R.Kind == ESetPieceKind::Corner)
	{
		R.Kick = EKickKind::Lob;
		R.Power = 0.5f;
		R.Aim = (FVector2D(Goal - Sign * 800.f, FMath::FRandRange(-300.f, 300.f)) - Spot).GetSafeNormal();
	}
	else if (R.Kind == ESetPieceKind::FreeKick && Range < 2700.f && FMath::Abs(Spot.Y) < 1500.f)
	{
		// Round the wall, which guards the near post.
		R.Kick = EKickKind::Shoot;
		R.Power = 0.62f;
		R.bFinesse = true;
		R.Aim = FVector2D(Sign, Spot.Y > 0.f ? -0.85f : 0.85f).GetSafeNormal();
	}
	else if (R.Kind == ESetPieceKind::FreeKick && Range < 4200.f)
	{
		R.Kick = EKickKind::Lob;
		R.Power = 0.5f;
		R.Aim = (FVector2D(Goal - Sign * 900.f, 0.f) - Spot).GetSafeNormal();
	}
	else if (const AFootballerCharacter* Target = TacticalCoordinator->PickRestartTarget(Taker, R.Kind, Players))
	{
		const FVector2D Way = FVector2D(Target->GetActorLocation()) - Spot;
		R.Aim = Way.GetSafeNormal();
		R.Kick = Way.Size() > 2700.f ? EKickKind::Lob : EKickKind::Pass;
		R.Power = FMath::Clamp(Way.Size() / (R.Kick == EKickKind::Lob ? 6000.f : 3400.f), 0.2f, 0.85f);
	}
}

void ATouchlineGameMode::TakeRestart()
{
	const FRestart R = Restart;
	AFootballerCharacter* Taker = R.Taker.Get();
	Phase = EMatchPhase::Playing;
	if (R.Kind == ESetPieceKind::None)
	{
		StatusMessage = TEXT("PLAY");
		EmitEvent(TEXT("Whistle"), TEXT("Kickoff"));
	}

	const bool bThrow = R.Kind == ESetPieceKind::ThrowIn;
	if (!bThrow)
	{
		MatchBall->ResetBallAt(R.Spot);
		MatchBall->SetPossession(Taker);
	}
	bThrowOnItsWay = bThrow;
	// Nobody is offside straight from a throw-in, a corner or a goal kick.
	MatchBall->bDirectRestart = bThrow || R.Kind == ESetPieceKind::Corner || R.Kind == ESetPieceKind::GoalKick;
	Taker->ActionCooldown = 0.f;
	Taker->ControlSettlingTime = 0.f;
	AFootballerCharacter* Unused = nullptr;
	const FVector2D Aim = bThrow ? R.GetAllowedAim(R.Aim)
		: R.Kick == EKickKind::Shoot ? R.Aim / FMath::Max(0.01, R.Aim.GetAbsMax()) : R.Aim;
	const bool bQueued = Taker->TryExecuteKick(bThrow ? EKickKind::Pass : R.Kick, Aim, R.Power, R.bFinesse,
		MatchBall, Players, TacticalCoordinator, Stats, Unused);
	Restart.bPenaltyPending = bQueued && R.Kind == ESetPieceKind::Penalty;
	if (Restart.bPenaltyPending)
	{
		Taker->QueuedAction.ShotPoint = R.Penalty.Target;
		Taker->QueuedAction.bChip = R.Penalty.bChip;
	}
	Restart.bBeingStruck = bQueued;
}

void ATouchlineGameMode::StepCelebration(float DeltaTime)
{
	AFootballerCharacter* Hero = Scorer.Get();
	if (!Hero) return;
	// A deflection does not take the goal away: the one who is named and shown is the one they run to.
	if (const TArray<FGoalRecord>* Goals = BroadcastCamera ? &BroadcastCamera->Director.GetGoals() : nullptr; Goals && !Goals->IsEmpty() && Goals->Last().Team == Hero->Team)
	{
		const AFootballerCharacter* Named = Goals->Last().Scorer.Get();
		if (Named && !Goals->Last().bOwnGoal && !Named->bSentOff) Hero = Players[Named->PlayerId];
	}
	const float Sign = TouchlinePitch::AttackSign(Hero->Team);
	// Off to the nearer corner on the camera's side, with the others after him.
	const FVector Corner(Sign * (TouchlinePitch::HalfLengthCm - 550.f), TouchlinePitch::HalfWidthCm - 700.f, 0.f);
	const bool bArrived = FVector::Dist2D(Hero->GetActorLocation(), Corner) < 250.f;
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P) || P->bSentOff) continue;
		const FVector At = P->GetActorLocation();
		const TGuardValue<float> NotTiring(P->Stamina, P->Stamina);
		if (P->Team != Hero->Team || P->Attributes.Role == EPlayerRole::GK)
		{
			MoveTo(P, FMath::Lerp(At, P->Attributes.HomePositionCm, 0.25f), false, DeltaTime);
			continue;
		}
		const float Turn = P->PlayerId * 2.4f;
		const FVector Beside = Hero->GetActorLocation() + FVector(FMath::Cos(Turn), FMath::Sin(Turn), 0.f) * 190.f;
		const bool bHero = P == Hero;
		MoveTo(P, bHero ? Corner : Beside, FVector::Dist2D(At, bHero ? Corner : Beside) > 500.f, DeltaTime);
		// To the people in the corner, not back to the ball in the net.
		if (bHero && bArrived) P->SetActorRotation(FMath::RInterpTo(P->GetActorRotation(), FVector(0.3f * Sign, 1.f, 0.f).Rotation(), DeltaTime, 11.f));
		const bool bClose = bHero ? bArrived || PauseTimer < 1.8f : FVector::Dist2D(At, Beside) < 260.f;
		if (bClose && P->MotionTimer <= 0.f) P->TriggerMotion(EFootballerMotion::Celebrate, 1.2f);
	}
	StepPlayerSeparation(DeltaTime);
}
