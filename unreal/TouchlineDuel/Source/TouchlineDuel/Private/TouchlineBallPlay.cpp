// Who plays the ball when: touches, kicks, saves, challenges and ricochets, all at the moment of contact.
#include "TouchlineGameMode.h"
#include "BallPlay.h"
#include "FootballBall.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlinePlayerController.h"
#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<float> CVarSpring(TEXT("td.Play.Spring"), 1.f, TEXT("Scales how far a hard ball springs off a first touch."));

	constexpr float OutOfControl = 260.f;	// a ball this far from the body is anybody's
	constexpr float KeeperReach = 95.f;		// flat, from the middle of the body to the ball
	constexpr float KeeperDiveReach = 150.f;

	float FlatDistance(const AFootballerCharacter* P, const FVector& Point) { return FVector::Dist2D(P->GetActorLocation(), Point); }

	bool CanPlayAt(EFootballerMotion Motion, float Height)
	{
		if (Motion == EFootballerMotion::Touch) return Height < BallReach::Forehead;
		if (Motion == EFootballerMotion::Kick || Motion == EFootballerMotion::Lob) return Height <= BallReach::Volley;
		if (Motion == EFootballerMotion::Header) return Height >= BallReach::Forehead && Height <= BallReach::Jump;
		return true;
	}
}

bool ATouchlineGameMode::IsHumanControlled(const AFootballerCharacter* P) const
{
	return !bTeamIsBot[TouchlinePitch::TeamIndex(P->Team)] && P == GetSelectedPlayer(P->Team);
}

bool ATouchlineGameMode::IsSteered(const AFootballerCharacter* P) const
{
	return IsHumanControlled(P) && (P->Attributes.Role != EPlayerRole::GK || MatchBall->OwnerPlayer == P || GetReceiver(P->Team) == P);
}

TouchlinePitch::FDifficulty ATouchlineGameMode::GetLevel(ETouchlineTeam Team) const
{
	TouchlinePitch::FDifficulty Level;
	if (bTeamIsBot[0] == bTeamIsBot[1]) return Level;
	const TouchlinePitch::FDifficulty& Chosen = TouchlinePitch::GetDifficulty(CpuDifficulty);
	if (IsBotTeam(Team)) return Chosen;
	Level.ShotHelp = Chosen.ShotHelp;
	return Level;
}

AFootballerCharacter* ATouchlineGameMode::NearestOpponent(const AFootballerCharacter* P, float& OutDistance) const
{
	AFootballerCharacter* Nearest = nullptr;
	OutDistance = UE_BIG_NUMBER;
	for (AFootballerCharacter* Q : Players)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team == P->Team) continue;
		const float Distance = FlatDistance(P, Q->GetActorLocation());
		if (Distance < OutDistance)
		{
			OutDistance = Distance;
			Nearest = Q;
		}
	}
	return Nearest;
}

float ATouchlineGameMode::GetCrowding(const AFootballerCharacter* P) const
{
	float Distance;
	NearestOpponent(P, Distance);
	return FMath::GetMappedRangeValueClamped(FVector2f(110.f, 320.f), FVector2f(1.f, 0.f), Distance);
}

// ---------------------------------------------------------------------------------------------
// One tick, in the order things happen in it
// ---------------------------------------------------------------------------------------------

void ATouchlineGameMode::StepBallPlay(float DeltaTime)
{
	if (DeltaTime <= 0.f) return;
	const float Near = 250.f + MatchBall->GetBallVelocity().Size() * DeltaTime;
	TArray<FBallObstacle> Bodies;
	struct FContact
	{
		float At;
		AFootballerCharacter* Player;
		AFootballerCharacter* Victim;
	};
	TArray<FContact, TInlineAllocator<8>> Due;
	TArray<AFootballerCharacter*, TInlineAllocator<2>> Sliding;
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P) || P->bSentOff) continue;
		P->ReadPose(DeltaTime);

		// Limbs that are on their way to the ball, or have just played it, do not also get in its way.
		const FBallAction& Action = P->BallAction;
		const bool bPlaying = Action.IsActive() && FMath::Abs(Action.Age - Action.ContactTime) < (Action.bPlayed ? 0.25f : 0.15f);
		if (P != MatchBall->OwnerPlayer && !bPlaying && !P->IsDown() && FlatDistance(P, MatchBall->GetActorLocation()) < Near) P->AddObstacles(Bodies, DeltaTime);
		if (P->CurrentMotion == EFootballerMotion::SlideTackle)
		{
			if (Phase == EMatchPhase::Playing && P->Slide.Speed(P->Slide.Age - DeltaTime) >= FFootballSlide::ContactSpeed) Sliding.Add(P);
		}
		else if (P->IsAboutToPlay() && Action.Age >= Action.ContactTime)
		{
			Due.Add({ FMath::Clamp(DeltaTime - (Action.Age - Action.ContactTime), 0.f, DeltaTime), P, nullptr });
		}
	}

	for (AFootballerCharacter* P : Sliding)
	{
		for (AFootballerCharacter* Q : Players)
		{
			if (!IsValid(Q) || Q->bSentOff || Q->Team == P->Team || Q->IsDown() || P->Slide.Hit.Contains(Q->PlayerId)) continue;
			if (FlatDistance(P, Q->GetActorLocation()) > 320.f) continue;
			const float At = Q->SlideContact(*P, DeltaTime);
			if (At >= 0.f) Due.Add({ At, P, Q });
		}
	}
	Due.Sort([](const FContact& A, const FContact& B) { return A.At < B.At; });

	// Check the ball at its physics rate, including between two contacts in the same frame.
	float Done = 0.f;
	auto AdvanceTo = [&](float Until)
	{
		do
		{
			const float At = Sliding.IsEmpty() ? Until : FMath::Min(Until, Done + 1.f / 240.f);
			BallCameOff(MatchBall->Advance(Done, At - Done, Bodies));
			Done = At;
			for (AFootballerCharacter* P : Sliding)
			{
				FFootballSlide& Slide = P->Slide;
				if (Phase != EMatchPhase::Playing || Slide.WonAt >= 0.f || MatchBall->bInHands || MatchBall->PickupLockTimer > 0.f) continue;
				if (MatchBall->OwnerPlayer && MatchBall->OwnerPlayer->Team == P->Team) continue;
				const float Time = FMath::Max(0.f, Slide.Age - DeltaTime + At);
				FVector Hips = FMath::Lerp(P->BeforeMove, P->GetActorLocation(), At / DeltaTime);
				Hips.Z = 0.f;
				if (!Slide.CanPlay(MatchBall->GetActorLocation() - Hips, Time)) continue;
				Slide.WonAt = Time;
				P->BallAction.bPlayed = true;
				if (!CallOffside(P)) PokeBall(P, true);
			}
		} while (Done < Until);
	};

	for (const FContact& Contact : Due)
	{
		AdvanceTo(Contact.At);
		AFootballerCharacter* P = Contact.Player;
		if (Phase != EMatchPhase::Playing) continue;
		if (AFootballerCharacter* Victim = Contact.Victim)
		{
			// Once the ball is over the line, the goal or the throw-in comes first.
			const FVector At = MatchBall->GetActorLocation();
			const bool bOver = FMath::Abs(At.X) > TouchlinePitch::HalfLengthCm || FMath::Abs(At.Y) > TouchlinePitch::HalfWidthCm;
			if (bOver || Victim->IsDown()) continue;
			P->Slide.Hit.Add(Victim->PlayerId);
			const float Time = FMath::Max(0.f, P->Slide.Age - DeltaTime + Contact.At);
			JudgeContact(P, Victim, Contact.At / DeltaTime, P->Slide.WonAt >= 0.f, Time);
		}
		else if (P->IsAboutToPlay())
		{
			P->BallAction.bPlayed = true;
			MeetBall(P, Contact.At / DeltaTime);
		}
		if (Phase != EMatchPhase::Playing || MatchBall->PickupLockTimer > 0.f) return;
	}
	AdvanceTo(DeltaTime);

	if (Phase == EMatchPhase::Playing) PlanBallPlay();
}

void ATouchlineGameMode::BallCameOff(AFootballerCharacter* P)
{
	if (!P || Phase != EMatchPhase::Playing) return;
	const bool bBlocked = MatchBall->bIsActiveShot && P->Team != MatchBall->LastTouchTeam;
	MatchBall->LastTouchPlayer = P;
	MatchBall->LastTouchTeam = P->Team;
	if (P != MatchBall->IntendedReceiver)
	{
		MatchBall->bHasActivePass = false;
		MatchBall->IntendedReceiver = nullptr;
	}
	if (bBlocked)
	{
		MatchBall->bIsActiveShot = false;
		StatusMessage = P->Attributes.Role == EPlayerRole::GK ? TEXT("SAVE · LOOSE BALL") : TEXT("SHOT BLOCKED");
		EmitEvent(TEXT("Save"), StatusMessage);
	}
}

bool ATouchlineGameMode::CallOffside(const AFootballerCharacter* P)
{
	if (!MatchBall->OffsideFlaggedPlayerIds.Contains(P->PlayerId) || MatchBall->LastTouchTeam != P->Team) return false;
	SetupQuickRestart(P->Team == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral, P->GetActorLocation(), TEXT("OFFSIDE"));
	return true;
}

void ATouchlineGameMode::MeetBall(AFootballerCharacter* P, float FramePart)
{
	const FBallAction& Action = P->BallAction;
	if (Action.Motion == EFootballerMotion::StandTackle)
	{
		ResolveChallenge(P, FramePart);
		return;
	}

	// The limb goes where it was sent. If somebody has moved the ball since, or picked it up, it meets air.
	if (MatchBall->bInHands ? MatchBall->OwnerPlayer != P : FVector::Dist(MatchBall->GetActorLocation(), Action.BallPoint) > 35.f) return;
	if (!CanPlayAt(Action.Motion, MatchBall->GetActorLocation().Z)) return;

	if (CallOffside(P)) return;

	if (Action.Motion == EFootballerMotion::KeeperDive || Action.Motion == EFootballerMotion::Block) SaveBall(P);
	else if (P->QueuedAction.bValid && Action.Motion != EFootballerMotion::Touch) KickBall(P);
	else TouchBall(P);
}

// ---------------------------------------------------------------------------------------------
// Contacts
// ---------------------------------------------------------------------------------------------

void ATouchlineGameMode::KickBall(AFootballerCharacter* P)
{
	const bool bShot = P->QueuedAction.Kind == EKickKind::Shoot && !MatchBall->bInHands;
	AFootballerCharacter* Receiver = P->StrikeBall(MatchBall, Players, TacticalCoordinator, Stats, GetCrowding(P), IsHumanControlled(P));
	if (Receiver && !bTeamIsBot[TouchlinePitch::TeamIndex(P->Team)])
	{
		SetSelectedPlayer(P->Team, Receiver);
	}
	EmitEvent(TEXT("Kick"), bShot ? TEXT("Shot") : TEXT("Pass"));
}

FVector ATouchlineGameMode::ChooseFirstTouch(AFootballerCharacter* P) const
{
	MatchBall->SetPossession(P);
	TacticalCoordinator->PlanPlayerMovement(P, Players, MatchBall);
	return (P->TacticalTargetCm - P->GetActorLocation()).GetSafeNormal2D() * TouchlinePitch::DribbleSpeedCm;
}

void ATouchlineGameMode::TouchBall(AFootballerCharacter* P)
{
	const bool bFirst = MatchBall->OwnerPlayer != P;
	// A stick that has only aimed the pass so far lets the ball drop dead, near enough.
	const float Fastest = P->bStickOnlyAims ? 150.f : P->bIsSprinting ? TouchlinePitch::DribbleSprintCm : TouchlinePitch::DribbleSpeedCm;
	const FVector Wanted = !bFirst ? P->RunIntentCm : IsSteered(P) ? P->RunIntentCm.GetClampedToMaxSize(Fastest) : ChooseFirstTouch(P);
	const FVector Incoming = MatchBall->GetBallVelocity() - P->GetVelocity();
	const float Crowding = GetCrowding(P);
	FVector Velocity, Spin;
	P->WeighTouch(MatchBall, Wanted, Crowding, Velocity, Spin);

	// A soft ball dies on the foot. A hard one springs off it, back the way it came and up a little.
	const float Pace = Incoming.Size();
	const float Hard = FMath::Max(0.f, Pace * 0.01f - 7.f);
	const float Stretched = FMath::Max(0.f, FlatDistance(P, MatchBall->GetActorLocation()) - 60.f) / 40.f;
	const float Spring = FMath::Min(0.4f * Pace, 2.6f * Hard * Hard * (1.9f - P->Attributes.Control) * (1.f + 0.4f * Crowding + 0.4f * Stretched)
		* FMath::FRandRange(0.8f, 1.2f) * CVarSpring.GetValueOnGameThread() * (bFirst && IsHumanControlled(P) ? 0.5f : 1.f));
	const FVector Back = (-Incoming).GetSafeNormal2D().RotateAngleAxis(HumanError(22.f), FVector::UpVector);
	Velocity += Back * Spring + FVector(0.f, 0.f, 0.35f * Spring);

	// It is still theirs unless it gets away from the run they are on.
	MatchBall->Play(P, Velocity, Spin, true);
	constexpr float Soon = 0.6f;
	if (Spring > 0.f && FVector::Dist2D(FRunForecast(P, Wanted, Soon).Location(Soon), MatchBall->LocationIn(Soon)) > 200.f) MatchBall->SetPossession(nullptr);

	if (bFirst)
	{
		// A kick asked for while the ball was still too high is carried out once it has dropped.
		constexpr float DropSec = 0.7f;
		if (P->QueuedAction.bValid) P->QueuedAction.TimeToLive = FMath::Max(P->QueuedAction.TimeToLive, DropSec);
		P->ControlSettlingTime = FMath::Clamp(0.07f + static_cast<float>(Incoming.Size2D()) / 22000.f, 0.07f, 0.28f);
		SetSelectedPlayer(P->Team, P);
		EmitEvent(TEXT("Touch"), P->Attributes.Surname.ToString());
	}
	else
	{
		EmitEvent(TEXT("Dribble"), P->Attributes.Surname.ToString());
	}
}

void ATouchlineGameMode::SaveBall(AFootballerCharacter* Keeper)
{
	const FVector Ball = MatchBall->GetActorLocation();
	const FVector Velocity = MatchBall->GetBallVelocity();
	const float Speed = Velocity.Size();
	const bool bShot = MatchBall->bIsActiveShot;
	const bool bDive = Keeper->BallAction.Motion == EFootballerMotion::KeeperDive;
	const float Stretched = FlatDistance(Keeper, Ball) / (bDive ? KeeperDiveReach : KeeperReach);

	// Pace and stretch decide between holding it, beating it away and getting fingertips to it.
	const float Hard = Speed / 2250.f + 0.55f * Stretched + (Ball.Z > 190.f || Ball.Z < 30.f ? 0.1f : 0.f)
		- (Keeper->Attributes.Control - 0.74f) * 0.5f + HumanError(0.18f);
	if (Hard < 1.f)
	{
		MatchBall->TakeInHands(Keeper);
		SetSelectedPlayer(Keeper->Team, Keeper);
		StatusMessage = TEXT("SAVE · HELD");
		EmitEvent(bShot ? TEXT("Save") : TEXT("Touch"), bShot ? StatusMessage : Keeper->Attributes.Surname.ToString());
		return;
	}

	const FVector Out(TouchlinePitch::AttackSign(Keeper->Team), 0.f, 0.f);
	const float Across = Ball.Y - Keeper->GetActorLocation().Y;
	const FVector Wide(0.f, FMath::Abs(Across) > 15.f ? FMath::Sign(Across) : FMath::Sign(Ball.Y), 0.f);
	const FVector Parried = Hard < 1.45f
		? Out * Speed * 0.22f + Wide * Speed * FMath::FRandRange(0.22f, 0.4f) + FVector(0.f, 0.f, FMath::FRandRange(60.f, 260.f))
		: Velocity * 0.72f + Wide * Speed * 0.22f + FVector(0.f, 0.f, Speed * 0.12f);
	MatchBall->Play(Keeper, Parried, FVector::ZeroVector, false);
	Keeper->ActionCooldown = 0.35f;
	StatusMessage = TEXT("SAVE · LOOSE BALL");
	EmitEvent(TEXT("Save"), StatusMessage);
}

void ATouchlineGameMode::ResolveChallenge(AFootballerCharacter* Tackler, float FramePart)
{
	const FVector Boot = Tackler->BallAction.BallPoint;
	const FVector From = FMath::Lerp(Tackler->BeforeMove, Tackler->GetActorLocation(), FramePart);
	const FVector Ball = MatchBall->GetActorLocation();
	const bool bGotBall = !MatchBall->bInHands && MatchBall->PickupLockTimer <= 0.f && FVector::Dist(Ball, Boot) < 32.f;
	const FVector FlatFrom(From.X, From.Y, 0.f), FlatBoot(Boot.X, Boot.Y, 0.f);
	for (AFootballerCharacter* Q : Players)
	{
		if (!IsValid(Q) || Q->bSentOff || Q->Team == Tackler->Team || Q->IsDown()) continue;
		FVector Legs = FMath::Lerp(Q->BeforeMove, Q->GetActorLocation(), FramePart);
		Legs.Z = 0.f;
		if (FMath::PointDistToSegment(Legs, FlatFrom, FlatBoot) >= 30.f) continue;
		const bool bBallFirst = bGotBall && FVector::Dist2D(From, Legs) >= FVector::Dist2D(From, Ball) - 5.f;
		JudgeContact(Tackler, Q, FramePart, bBallFirst);
		if (Phase != EMatchPhase::Playing) return;
	}
	const AFootballerCharacter* Carrier = MatchBall->OwnerPlayer;
	if (bGotBall && !(Carrier && Carrier->Team == Tackler->Team)) PokeBall(Tackler, false);
}

void ATouchlineGameMode::PokeBall(AFootballerCharacter* Tackler, bool bSlide)
{
	const FVector Ball = MatchBall->GetActorLocation();
	const FVector Dir = bSlide ? Tackler->Slide.Direction : Tackler->BallAction.Direction;
	const FVector Run = bSlide ? Dir * Tackler->Slide.Speed(Tackler->Slide.WonAt) : Tackler->GetVelocity();
	FVector Poked = Dir * (bSlide ? 900.f : 330.f) + Run * 0.25f + FVector(0.f, 0.f, bSlide ? 120.f : 30.f);
	if (AFootballerCharacter* Carrier = MatchBall->OwnerPlayer)
	{
		// Hooked to the side of the carrier, not back into their stride.
		const FVector ToCarrier = Carrier->GetActorLocation() - Ball;
		const float Turn = Dir.X * ToCarrier.Y - Dir.Y * ToCarrier.X;
		if (!bSlide) Poked += FVector(Dir.Y, -Dir.X, 0.f) * (Turn >= 0.f ? 260.f : -260.f);
		Stats.ForTeam(Tackler->Team).Tackles++;
		Carrier->DispossessedCooldown = 0.3f;
		Carrier->ActionCooldown = FMath::Max(Carrier->ActionCooldown, 0.3f);
		Carrier->ControlSettlingTime = 0.f;
		Carrier->QueuedAction.bValid = false;
		if (Carrier->IsAboutToPlay()) Carrier->CallOff();
		ATouchlinePlayerController::RumbleFor(Carrier, 0.55f, 0.15f, ATouchlinePlayerController::EImpact::Heavy);
	}
	MatchBall->Play(Tackler, Poked.GetClampedToMaxSize(bSlide ? 1150.f : 700.f), FVector::ZeroVector, false);
	ATouchlinePlayerController::RumbleFor(Tackler, bSlide ? 0.75f : 0.55f, bSlide ? 0.16f : 0.14f, bSlide ? ATouchlinePlayerController::EImpact::Sharp : ATouchlinePlayerController::EImpact::Heavy);
	StatusMessage = bSlide ? TEXT("SLIDE TACKLE") : TEXT("BALL CHALLENGED");
	EmitEvent(TEXT("Tackle"), StatusMessage);
}

// ---------------------------------------------------------------------------------------------
// Looking ahead: every player near the ball decides when they will next meet it
// ---------------------------------------------------------------------------------------------

bool ATouchlineGameMode::MayUseHands(const AFootballerCharacter* P) const
{
	if (P->Attributes.Role != EPlayerRole::GK || MatchBall->OwnerPlayer == P || !TouchlinePitch::IsInPenaltyBox(P->Team, MatchBall->GetActorLocation())) return false;
	if (MatchBall->bHasActivePass && MatchBall->PassTeam == P->Team) return false;	// no hands to a back-pass
	const AFootballerCharacter* Carrier = MatchBall->OwnerPlayer;
	return !Carrier || (Carrier->Team != P->Team && FlatDistance(Carrier, MatchBall->GetActorLocation()) > 80.f);
}

bool ATouchlineGameMode::MayTake(const AFootballerCharacter* P, const FBallMeeting& Meeting) const
{
	if (const AFootballerCharacter* Carrier = MatchBall->OwnerPlayer)
	{
		// The ball has to be out of the carrier's reach, and they have to get to it well before the carrier does.
		if (Carrier->Team == P->Team || FlatDistance(Carrier, Meeting.Point) < 110.f) return false;
		const FBallAction& Next = Carrier->BallAction;
		return !Carrier->IsAboutToPlay() || Meeting.Time < Next.ContactTime - Next.Age - 0.06f;
	}
	// Leave a pass for the man it is meant for, unless it is dying short of him.
	const AFootballerCharacter* Receiver = MatchBall->bHasActivePass ? MatchBall->IntendedReceiver : nullptr;
	return !Receiver || Receiver == P || Receiver->Team != P->Team || MatchBall->GetBallVelocity().Size2D() < 350.f;
}

bool ATouchlineGameMode::IsLeftToReceive(AFootballerCharacter* P) const
{
	if (MatchBall->OwnerPlayer) return false;
	const bool bMeantForThem = MatchBall->bHasActivePass && MatchBall->IntendedReceiver == P;
	// Nobody can be steered off a pass that is on its way to him. The stick says where he takes it.
	if (bMeantForThem || !IsHumanControlled(P)) return bMeantForThem;
	return P->RunIntentCm.Size2D() <= 40.f && !MatchBall->bHasActivePass && FlatDistance(P, MatchBall->LocationIn(0.5f)) < 700.f;
}

FBallMeeting ATouchlineGameMode::FindSave(AFootballerCharacter* Keeper) const
{
	const bool bDiving = Keeper->DiveTimer > 0.f;
	const FPenaltyKick* Penalty = GetPenalty();
	const float Reach = (bDiving ? KeeperDiveReach : KeeperReach) * (Penalty ? 1.f : GetLevel(Keeper->Team).KeeperReach);
	const float Speed = MatchBall->GetBallVelocity().Size2D();
	const FVector Here = Keeper->GetActorLocation();
	const FRunForecast Run(Keeper, Keeper->DesiredVelocityCm, 0.5f);
	const float Step = FMath::Clamp(6.f / FMath::Max(1.f, Speed), 1.f / 480.f, 1.f / 60.f);

	FBallMeeting Best;
	float BestCost = UE_BIG_NUMBER;
	for (float T = BallTiming::Lead; T <= 0.5f; T += Step)
	{
		FVector Body = Run.Location(T);
		if (bDiving)
		{
			const float Flown = 600.f * FMath::Max(0.f, T - Keeper->DiveDelay);
			Body = Here + FVector(0.f, FMath::Clamp(Keeper->DiveTargetYCm - static_cast<float>(Here.Y), -Flown, Flown), 0.f);
		}
		const FVector Point = MatchBall->LocationIn(T);
		const float Distance = FVector::Dist2D(Point, Body);
		if (Distance > Reach || Point.Z > (bDiving ? 215.f : 250.f)) continue;
		if (Penalty && Keeper->Team != Penalty->Team && !Penalty->CanReach(Body, Point)) continue;
		const float Cost = T + 0.008f * FMath::Max(0.f, Distance - 45.f);
		if (Cost < BestCost)
		{
			BestCost = Cost;
			Best = { T, Point };
		}
	}
	return Best;
}

void ATouchlineGameMode::HeadOnInstinct(AFootballerCharacter* P) const
{
	const float Sign = TouchlinePitch::AttackSign(P->Team);
	const FVector Here = P->GetActorLocation();
	FQueuedFootballAction Header;
	Header.bValid = true;
	Header.AimDirection = FVector2D(Sign, FMath::Clamp(-Here.Y / 2500.f, -0.5f, 0.5f));
	Header.Kind = EKickKind::Pass;
	if (Sign * Here.X > TouchlinePitch::HalfLengthCm - 1500.f)
	{
		Header.Kind = EKickKind::Shoot;
		Header.AimDirection.Y = FMath::FRandRange(-0.85f, 0.85f);
		Header.Power = 0.7f;
	}
	else if (Sign * Here.X < -TouchlinePitch::HalfLengthCm + 2800.f)
	{
		Header.Kind = EKickKind::Lob;
		Header.Power = 0.9f;
	}
	P->QueuedAction = Header;
}

void ATouchlineGameMode::PlanBallPlay()
{
	const AFootballerCharacter* Carrier = MatchBall->OwnerPlayer;
	if (Carrier && !MatchBall->bInHands && FlatDistance(Carrier, MatchBall->GetActorLocation()) > OutOfControl)
	{
		MatchBall->SetPossession(nullptr);
	}

	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P)) continue;
		const FBallAction& Action = P->BallAction;
		const bool bTackling = Action.IsActive() && (Action.Motion == EFootballerMotion::StandTackle || Action.Motion == EFootballerMotion::SlideTackle);
		if (P->bSentOff || P->IsDown() || bTackling || P->ActionCooldown > 0.f || P->DispossessedCooldown > 0.f || MatchBall->PickupLockTimer > 0.f)
		{
			P->bChasingBall = false;
			continue;
		}

		// They swing at where they think the ball will be until they have seen somebody else change its course.
		// A goalkeeper who is in the air already has made up his mind about it.
		const bool bKnowsCourse = MatchBall->LastTouchPlayer == P || MatchBall->SinceTouched > BallTiming::Reaction * GetLevel(P->Team).Reaction || P->DiveTimer > 0.f;
		if (!bKnowsCourse) continue;
		const float Remaining = Action.ContactTime - Action.Age;
		const bool bWantsToStrike = Action.bHeld || (P->QueuedAction.bValid && Action.Motion == EFootballerMotion::Touch);
		if (P->IsAboutToPlay() && (Remaining < BallTiming::Lead || (Remaining < BallTiming::Committed && !bWantsToStrike && P->CanKeepTo(MatchBall, Remaining))))
		{
			const FVector Point = MatchBall->LocationIn(Remaining);
			if (MatchBall->bInHands) continue;
			if (FVector::Dist(Point, Action.BallPoint) > 40.f || !CanPlayAt(Action.Motion, Point.Z)) P->CallOff();
			else P->BallAction.BallPoint = Point;
		}
		else
		{
			PlanMeeting(P);
		}
	}
}

void ATouchlineGameMode::PlanMeeting(AFootballerCharacter* P)
{
	const bool bCarrier = MatchBall->OwnerPlayer == P;
	const bool bWasChasing = P->bChasingBall;
	const FBallAction& Action = P->BallAction;
	const FVector Facing = P->GetActorForwardVector();
	FVector Way = P->RunIntentCm.Size2D() > 40.f ? P->RunIntentCm.GetSafeNormal2D() : Facing;
	P->bChasingBall = false;

	if (bCarrier && MatchBall->bInHands)
	{
		if (!P->QueuedAction.bValid) return;
		if (P->QueuedAction.Kind == EKickKind::Lob || P->QueuedAction.Kind == EKickKind::Shoot)
		{
			// Dropped onto the boot for a punt.
			MatchBall->Play(P, P->GetVelocity() + Facing * 60.f + FVector(0.f, 0.f, 30.f), FVector::ZeroVector, true);
			P->QueuedAction.Kind = EKickKind::Lob;
			return;
		}
		if (!P->IsAboutToPlay()) P->PrepareForBall({ 0.24f, P->GetHandsLocation() }, EFootballerMotion::ThrowRelease, FVector(P->QueuedAction.AimDirection, 0.f));
		return;
	}

	if (MayUseHands(P))
	{
		const FBallMeeting Save = FindSave(P);
		P->PrepareForBall(Save, P->DiveTimer > 0.f ? EFootballerMotion::KeeperDive : EFootballerMotion::Block, Facing);
		if (Save || P->DiveTimer > 0.f || GetPenalty()) return;
	}

	FBallMeeting Meeting;
	EFootballerMotion Motion = EFootballerMotion::Touch;
	if (P->QueuedAction.bValid)
	{
		// The further the body has to come round, the longer the strike takes.
		Way = FVector(P->QueuedAction.AimDirection, 0.f).GetSafeNormal();
		const float Turn = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector::DotProduct(Facing, Way), -1.0, 1.0)));
		const bool bPlanned = !IsHumanControlled(P) && P->QueuedAction.Kind != EKickKind::Pass && P->QueuedAction.Kind != EKickKind::Through;
		const float Announced = P->IsAboutToPlay() && Action.Motion != EFootballerMotion::Touch ? Action.ContactTime - Action.Age : BallTiming::Backswing;
		// A long ball needs a swing. A leg that has been drawn back while the button was down has had some of it.
		const float Swing = bCarrier && IsHumanControlled(P) ? FMath::Min(Announced, P->SwingFor(MatchBall)) : bPlanned ? Announced : 0.f;
		const float Soonest = FMath::Max(Swing, BallTiming::Lead + FMath::Max(0.f, Turn - 50.f) / 900.f);
		const float Latest = FMath::Max(0.3f, P->QueuedAction.TimeToLive);
		// A run that is bent towards the ball stays bent until it is struck, or they would never get there.
		P->bChasingBall = bCarrier ? bWasChasing : IsLeftToReceive(P);
		if (!P->bChasingBall)
		{
			Meeting = P->FindMeeting(MatchBall, P->RunIntentCm, true, Soonest, Latest);
			P->bChasingBall = bCarrier && !Meeting;
		}
		if (P->bChasingBall) Meeting = P->FindMeeting(MatchBall, P->DesiredVelocityCm, true, Soonest, Latest);
		if (!Meeting && !bCarrier)
		{
			// No time to turn and strike it first time: take it, and play it after that.
			Meeting = P->FindMeeting(MatchBall, P->DesiredVelocityCm, false, BallTiming::Lead, 0.6f);
			if (Meeting && Meeting.Point.Z < BallReach::Forehead && MayTake(P, Meeting))
			{
				P->QueuedAction.TimeToLive = FMath::Max(P->QueuedAction.TimeToLive, Meeting.Time + 0.7f);
				P->PrepareForBall(Meeting, EFootballerMotion::Touch, Way);
				return;
			}
			Meeting = {};
		}
	}
	else if (bCarrier && P->WindUpPower > 0.f && P->PrepareToStrike(MatchBall))
	{
		return;
	}
	else if (bCarrier)
	{
		Meeting = P->FindNextTouch(MatchBall);
		P->bChasingBall = !Meeting && FlatDistance(P, MatchBall->GetActorLocation()) > 60.f;
		if (P->bChasingBall) Meeting = P->FindMeeting(MatchBall, P->DesiredVelocityCm, false, BallTiming::Lead, 0.6f);
	}
	else
	{
		P->bChasingBall = IsLeftToReceive(P);
		Meeting = P->FindMeeting(MatchBall, P->DesiredVelocityCm, false, BallTiming::Lead, 0.6f);
	}
	if (Meeting && !bCarrier && !MayTake(P, Meeting)) Meeting = {};
	if (Meeting.Point.Z >= BallReach::Forehead)
	{
		Motion = EFootballerMotion::Header;
		if (!bCarrier && !P->QueuedAction.bValid && Meeting.Time <= BallTiming::Notice && !IsHumanControlled(P)) HeadOnInstinct(P);
	}
	else if (P->QueuedAction.bValid && Meeting.Point.Z <= BallReach::Volley)
	{
		Motion = P->QueuedAction.Kind == EKickKind::Lob ? EFootballerMotion::Lob : EFootballerMotion::Kick;
	}
	P->PrepareForBall(Meeting, Motion, Way);
}
