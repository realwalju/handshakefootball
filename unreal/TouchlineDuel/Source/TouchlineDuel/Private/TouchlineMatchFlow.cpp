// Laws of the game: goals, ball out of play, fouls and what they lead to.
#include "TouchlineGameMode.h"
#include "BroadcastCameraActor.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "FootballerMovementComponent.h"
#include "MatchReferee.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlinePlayerController.h"

void ATouchlineGameMode::ResetForKickoff(ETouchlineTeam KickingTeam)
{
	if (Referee)
	{
		Referee->FinishBooking();
		Referee->ResetPosition(FVector::ZeroVector);
	}
	if (BroadcastCamera) BroadcastCamera->Director.EndCard();
	KickoffTeam = KickingTeam;
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P)) continue;
		// Everybody in his own half, and the side without the ball outside the centre circle.
		const float Sign = TouchlinePitch::AttackSign(P->Team);
		FVector Pos = P->Attributes.HomePositionCm;
		Pos.X = Sign * FMath::Min(Sign * Pos.X, -80.f);
		if (P->Team != KickingTeam && Pos.Size2D() < 1000.f) Pos.X = -Sign * FMath::Sqrt(FMath::Square(1000.f) - FMath::Square(FMath::Min(990.f, FMath::Abs(Pos.Y))));
		P->ResetForRestart(Pos, FVector(Sign, 0.f, 0.f));
	}

	if (MatchBall) MatchBall->ResetBallAt(FVector::ZeroVector);
	BeginRestart(ESetPieceKind::None, KickingTeam, FVector::ZeroVector);
	if (AFootballerCharacter* Kicker = Restart.Taker.Get())
	{
		Kicker->ResetForRestart(FVector(TouchlinePitch::AttackSign(KickingTeam) * 55.f, 0.f, 0.f), FVector(-TouchlinePitch::AttackSign(KickingTeam), 0.f, 0.f));
	}
	const ETouchlineTeam Opponents = KickingTeam == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
	SetSelectedPlayer(Opponents, PickTaker(ESetPieceKind::None, Opponents, FVector::ZeroVector));
	StatusMessage = TEXT("KICKOFF");
}

namespace
{
	struct FChallengeOdds
	{
		float Foul;
		float Card;		// yellow or worse
		float Red;
	};

	FChallengeOdds WeighChallenge(bool bSlide, bool bBallFirst, float Facing, float Force, bool bLate, bool bDenied, bool bPenalty, int32 PreviousFouls)
	{
		constexpr FChallengeOdds Standing = { 0.34f, 0.10f, 0.002f };
		constexpr FChallengeOdds LateSlide = { 0.97f, 0.56f, 0.06f };
		constexpr FChallengeOdds HardBehind = { 0.995f, 0.95f, 0.24f };
		constexpr FChallengeOdds DeniedOutside = { 0.99f, 0.97f, 0.84f };
		constexpr FChallengeOdds DeniedInside = { 0.99f, 0.93f, 0.06f };
		const bool bBehind = Facing < -0.65f;
		const bool bFront = Facing > 0.55f;
		const bool bHard = Force >= 600.f;

		FChallengeOdds Odds = bSlide ? LateSlide : Standing;
		if (bBallFirst)
		{
			// Winning the ball does not excuse going through the man after it, whichever way he is facing.
			if (bBehind) Odds = { 0.78f, bSlide ? 0.35f : 0.10f, 0.02f };
			else if (!bSlide) Odds = { 0.05f, 0.08f, 0.001f };
			else Odds = bHard ? FChallengeOdds{ bFront ? 0.24f : 0.28f, 0.34f, 0.03f } : FChallengeOdds{ 0.1f, 0.15f, 0.01f };
		}
		else if (bSlide && bBehind && bHard) Odds = HardBehind;
		else
		{
			if (bBehind) { Odds.Foul += 0.25f; Odds.Card += 0.14f; Odds.Red += 0.04f; }
			if (bFront && bSlide) Odds.Card -= 0.08f;
			if (Force < 410.f) { Odds.Foul *= 0.68f; Odds.Card *= 0.6f; Odds.Red *= 0.4f; }
			if (Force > 950.f) { Odds.Foul += 0.12f; Odds.Card += 0.09f; Odds.Red += 0.04f; }
		}
		if (bLate)
		{
			Odds.Foul += bBallFirst ? 0.3f : 0.15f;
			Odds.Card += bSlide ? 0.14f : 0.06f;
			Odds.Red += bSlide ? 0.03f : 0.01f;
		}
		if (bDenied && !bBallFirst) Odds = bPenalty ? DeniedInside : DeniedOutside;
		if (PreviousFouls >= 2) Odds.Card += 0.25f;
		Odds.Card = FMath::Min(0.98f, Odds.Card);
		Odds.Foul = FMath::Min(0.995f, Odds.Foul);
		return Odds;
	}
}

void ATouchlineGameMode::JudgeContact(AFootballerCharacter* Tackler, AFootballerCharacter* Victim, float FramePart, bool bBallFirst, float SlideTime)
{
	const FVector At = FMath::Lerp(Victim->BeforeMove, Victim->GetActorLocation(), FramePart);
	const FVector From = FMath::Lerp(Tackler->BeforeMove, Tackler->GetActorLocation(), FramePart);
	const FVector Towards = (At - From).GetSafeNormal2D();
	const float Facing = FVector::DotProduct(Victim->GetActorForwardVector(), -Towards);
	const bool bSlide = SlideTime >= 0.f;
	const float Speed = bSlide ? Tackler->Slide.Speed(SlideTime) : 0.f;
	const FVector Run = bSlide ? Tackler->Slide.Direction * Speed : Tackler->GetVelocity();
	const float Closing = FVector::DotProduct(Run - Victim->GetVelocity(), Towards);
	const float Force = FMath::Max(Closing, Speed);
	const FVector Ball = MatchBall->GetActorLocation();
	const bool bLate = bBallFirst ? bSlide && SlideTime - Tackler->Slide.WonAt > 0.28f : FVector::Dist2D(At, Ball) > 180.f || Ball.Z > 130.f;
	const bool bPenalty = TouchlinePitch::IsInPenaltyBox(Tackler->Team, At);

	// A clear run with only the keeper to beat.
	const FVector Goal(TouchlinePitch::AttackGoalX(Victim->Team), 0.f, 0.f);
	bool bDenied = MatchBall->OwnerPlayer == Victim && FVector::Dist2D(At, Goal) <= 3500.f
		&& FVector::DotProduct(Victim->GetVelocity(), (Goal - At).GetSafeNormal2D()) > 220.f;
	if (bDenied)
	{
		for (const AFootballerCharacter* P : Players)
		{
			if (!IsValid(P) || P == Tackler || P->bSentOff || P->Team != Tackler->Team || P->Attributes.Role == EPlayerRole::GK) continue;
			if ((P->GetActorLocation().X - At.X) * TouchlinePitch::AttackSign(Victim->Team) > 0.f)
			{
				bDenied = false;
				break;
			}
		}
	}

	const FChallengeOdds Odds = WeighChallenge(bSlide, bBallFirst, Facing, Force, bLate, bDenied, bPenalty, Tackler->FoulsCommitted);
	const bool bFoul = FMath::FRand() < Odds.Foul;
	const bool bFall = Force >= (bSlide ? 420.f : 780.f);
	if (bFall || bFoul)
	{
		Victim->BallAction = FBallAction();
		Victim->QueuedAction.bValid = false;
		Victim->bChasingBall = false;
		Victim->DiveTimer = Victim->DiveDelay = 0.f;
		Victim->GetRunning()->LoseFooting(bFall ? 1.f : 0.5f);
		Victim->ActionCooldown = bFall ? 1.6f : 0.6f;
		Victim->TriggerMotion(bFall ? EFootballerMotion::Fall : EFootballerMotion::Stumble, Victim->ActionCooldown);
		if (bFall)
		{
			if (Victim->GetVelocity().Size2D() > 100.f) Victim->SetActorRotation(Victim->GetVelocity().GetSafeNormal2D().Rotation());
			if (MatchBall->OwnerPlayer == Victim && !bFoul) MatchBall->SetPossession(nullptr);
		}
	}
	ATouchlinePlayerController::RumbleFor(Tackler, bSlide ? 0.85f : 0.45f, bSlide ? 0.26f : 0.12f, ATouchlinePlayerController::EImpact::Heavy);
	ATouchlinePlayerController::RumbleFor(Victim, bFall ? 0.9f : 0.7f, bFall ? 0.28f : 0.18f, ATouchlinePlayerController::EImpact::Heavy);
	if (!bFoul) return;

	const float Roll = FMath::FRand();
	CommitFoul(Tackler, Victim, Roll < Odds.Card, Roll < Odds.Red, At);
}

void ATouchlineGameMode::CommitFoul(AFootballerCharacter* Offender, AFootballerCharacter* Victim, bool bCard, bool bStraightRed, TOptional<FVector> At)
{
	FTeamMatchStats& TeamStats = Stats.ForTeam(Offender->Team);
	Offender->FoulsCommitted++;
	TeamStats.Fouls++;

	const FVector Spot = At.Get(Victim->GetActorLocation());
	const bool bPenalty = TouchlinePitch::IsInPenaltyBox(Offender->Team, Spot);
	const bool bYellow = bCard && !bStraightRed;

	if (bYellow)
	{
		Offender->YellowCards++;
		TeamStats.YellowCards++;
	}
	const bool bSecondYellow = bYellow && Offender->YellowCards >= 2;
	if (bStraightRed || bSecondYellow)
	{
		SendOff(Offender);
		TeamStats.RedCards++;
		StatusMessage = bSecondYellow ? TEXT("RED CARD · 2ND YELLOW") : TEXT("RED CARD");
	}
	else
	{
		StatusMessage = bYellow ? TEXT("YELLOW CARD") : bPenalty ? TEXT("PENALTY") : TEXT("FOUL · FREE KICK");
	}

	EmitEvent(TEXT("Whistle"), StatusMessage);
	SetupQuickRestart(Victim->Team, Spot, bPenalty ? TEXT("PENALTY") : StatusMessage);

	if (!Referee) return;
	const bool bShowScene = (bCard || bStraightRed) && BroadcastCamera && BroadcastCamera->Director.bInterrupts && BroadcastCamera->Director.IsLive();
	if (bShowScene)
	{
		// Keep a sent-off player visible while walking off during the card shot.
		if (Offender->bSentOff) Offender->SetActorHiddenInGame(false);
		Referee->Book(*Offender, bSecondYellow);
		BroadcastCamera->Director.ShowCard(*Referee);
		for (AFootballerCharacter* P : Players)
		{
			// The cut hides a step aside.
			if (!IsValid(P) || P == Offender || P->bSentOff || P->IsDown()) continue;
			const FVector Clear = Referee->KeepClear(P->GetActorLocation(), BroadcastCamera->Director.GetCardCamera());
			if (!Clear.Equals(P->GetActorLocation(), 1.0)) P->ResetForRestart(Clear, Offender->GetActorLocation() - Clear);
		}
	}
	else if (!bCard && !bStraightRed)
	{
		const bool bAtSpot = Restart.Kind == ESetPieceKind::Penalty;
		const FVector Way = bAtSpot
			? (Restart.Spot - Referee->GetActorLocation()).GetSafeNormal2D()
			: FVector(TouchlinePitch::AttackSign(Victim->Team), 0.f, 0.f);
		Referee->Whistle(Way, bAtSpot);
	}
}

void ATouchlineGameMode::SendOff(AFootballerCharacter* Offender)
{
	const ETouchlineTeam Team = Offender->Team;
	Offender->bSentOff = true;
	Offender->SetActorHiddenInGame(true);
	Offender->SetActorEnableCollision(false);
	if (Offender->Attributes.Role == EPlayerRole::GK)
	{
		// A forward puts the gloves on.
		for (int32 Slot = 10; Slot > 0; --Slot)
		{
			AFootballerCharacter* StandIn = Players[TouchlinePitch::TeamIndex(Team) * 11 + Slot];
			if (StandIn->bSentOff) continue;
			StandIn->Attributes.Role = EPlayerRole::GK;
			StandIn->Attributes.HomePositionCm = Offender->Attributes.HomePositionCm;
			StandIn->RefreshTeamVisualColors();
			break;
		}
	}
	const AFootballerCharacter* Selected = GetSelectedPlayer(Team);
	if (Selected == Offender || (Selected && Selected->Attributes.Role == EPlayerRole::GK))
	{
		SetSelectedPlayer(Team, TacticalCoordinator->FindBestDefenderForSwitch(Team, Players, MatchBall, { Offender }));
	}
}

bool ATouchlineGameMode::IsLastAttackOn() const
{
	if (Restart.bPenaltyPending) return true;
	const AFootballerCharacter* Carrier = MatchBall->OwnerPlayer;
	// Nobody blows with a shot on its way.
	const bool bOnItsWay = MatchBall->bIsActiveShot || (!Carrier && AddedTime > 8.f && MatchBall->IsHeadedForGoal(FMath::Sign(MatchBall->GetActorLocation().X)));
	if (bOnItsWay && AddedTime < 11.f) return true;
	if (AddedTime > 8.f) return false;
	// A touch by the keeper ends the shot, but the ball can still go in.
	if (!Carrier && !MatchBall->bHasActivePass) return MatchBall->IsHeadedForGoal(FMath::Sign(MatchBall->GetActorLocation().X));
	const FVector Goal(TouchlinePitch::AttackGoalX(Carrier ? Carrier->Team : MatchBall->PassTeam), 0.f, 0.f);
	return FVector::Dist2D(Carrier ? MatchBall->GetActorLocation() : MatchBall->PassTargetLocation, Goal) < 2500.f;
}

void ATouchlineGameMode::EndMatch()
{
	Phase = EMatchPhase::Ended;
	StatusMessage = CoralScore == SkyScore ? TEXT("FULL TIME · DRAW")
		: CoralScore > SkyScore ? TEXT("FULL TIME · CORAL WINS") : TEXT("FULL TIME · SKY WINS");
	EmitEvent(TEXT("Whistle"), TEXT("FullTime"));
}

void ATouchlineGameMode::StepBoundaryChecks()
{
	if (Phase != EMatchPhase::Playing) return;
	const FVector BallLoc = MatchBall->GetActorLocation();
	const bool bOverGoalLine = FMath::Abs(BallLoc.X) > TouchlinePitch::HalfLengthCm + TouchlinePitch::BallRadiusCm;
	const bool bOverTouchline = FMath::Abs(BallLoc.Y) > TouchlinePitch::HalfWidthCm + TouchlinePitch::BallRadiusCm;
	bThrowOnItsWay &= MatchBall->bInHands || (bOverTouchline && MatchBall->SinceTouched < 0.4f);
	if (bThrowOnItsWay || (!bOverGoalLine && !bOverTouchline)) return;

	const ETouchlineTeam LastTeam = MatchBall->LastTouchTeam;
	const ETouchlineTeam OtherTeam = LastTeam == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
	const FVector End(FMath::Sign(BallLoc.X), FMath::Sign(BallLoc.Y), 0.f);

	if (!bOverGoalLine)
	{
		SetupQuickRestart(OtherTeam, FVector(FMath::Clamp(BallLoc.X, -TouchlinePitch::HalfLengthCm + 100.f, TouchlinePitch::HalfLengthCm - 100.f), End.Y * TouchlinePitch::HalfWidthCm, 0.f), TEXT("THROW IN"));
		return;
	}

	// Within a frame it may have stretched the netting to beyond the width of the goal.
	if (MatchBall->IsInNet() || (FMath::Abs(BallLoc.Y) < TouchlinePitch::GoalHalfWidthCm && MatchBall->GetBallHeightAboveTurf() < TouchlinePitch::CrossbarHeightCm))
	{
		const ETouchlineTeam ScorerTeam = BallLoc.X > 0.f ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
		if (ScorerTeam == ETouchlineTeam::Coral) CoralScore++; else SkyScore++;
		Phase = EMatchPhase::Goal;
		PauseTimer = 4.2f;
		KickoffTeam = ScorerTeam == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
		// For an own goal the nearest forward takes the applause.
		Scorer = LastTeam == ScorerTeam ? MatchBall->LastTouchPlayer.Get() : PickTaker(ESetPieceKind::Penalty, ScorerTeam, BallLoc);
		StatusMessage = ScorerTeam == ETouchlineTeam::Coral ? TEXT("GOAL · CORAL FC") : TEXT("GOAL · SKY UNITED");
		EmitEvent(TEXT("Goal"), StatusMessage);
		return;
	}

	const ETouchlineTeam Defending = BallLoc.X < 0.f ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
	if (LastTeam == Defending)
	{
		SetupQuickRestart(OtherTeam, FVector(End.X * (TouchlinePitch::HalfLengthCm - 45.f), End.Y * (TouchlinePitch::HalfWidthCm - 45.f), 0.f), TEXT("CORNER KICK"));
	}
	else
	{
		SetupQuickRestart(Defending, FVector(End.X * (TouchlinePitch::HalfLengthCm - 530.f), End.Y * 250.f, 0.f), TEXT("GOAL KICK"));
	}
}

void ATouchlineGameMode::SetupQuickRestart(ETouchlineTeam RestartTeam, const FVector& WorldPos, const FString& Label)
{
	const ESetPieceKind Kind = Label == TEXT("THROW IN") ? ESetPieceKind::ThrowIn
		: Label == TEXT("CORNER KICK") ? ESetPieceKind::Corner
		: Label == TEXT("GOAL KICK") ? ESetPieceKind::GoalKick
		: Label == TEXT("PENALTY") ? ESetPieceKind::Penalty : ESetPieceKind::FreeKick;
	FVector Spot(WorldPos.X, WorldPos.Y, 0.f);
	if (Kind == ESetPieceKind::Penalty)
	{
		Spot = FVector(TouchlinePitch::AttackSign(RestartTeam) * (TouchlinePitch::HalfLengthCm - TouchlinePitch::PenaltySpotCm), 0.f, 0.f);
	}
	else if (Kind == ESetPieceKind::FreeKick)
	{
		const float FromGoalLine = Label == TEXT("OFFSIDE") ? 550.f : 60.f;
		Spot.X = FMath::Clamp(Spot.X, -TouchlinePitch::HalfLengthCm + FromGoalLine, TouchlinePitch::HalfLengthCm - FromGoalLine);
		Spot.Y = FMath::Clamp(Spot.Y, -TouchlinePitch::HalfWidthCm + 60.f, TouchlinePitch::HalfWidthCm - 60.f);
	}
	BeginRestart(Kind, RestartTeam, Spot);
	StatusMessage = Label;
	EmitEvent(TEXT("Restart"), Label);
}
