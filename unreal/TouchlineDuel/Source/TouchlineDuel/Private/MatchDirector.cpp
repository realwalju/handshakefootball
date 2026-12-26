#include "MatchDirector.h"

#include "Engine/World.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "MatchReferee.h"
#include "MatchReplay.h"
#include "TouchlineGameMode.h"
#include "TouchlineProbe.h"

namespace
{
	constexpr float OpeningSeconds = 5.f;
	constexpr float WipeSeconds = 0.7f;
	constexpr float NetSeconds = 1.3f;		// watching the ball hit the net before anything else
	constexpr float ScorerSeconds = 3.2f;
	constexpr float ShowcaseSeconds = 11.f;

	FCameraView Look(const FVector& From, const FVector& At, float Fov)
	{
		return { From, (At - From).Rotation(), Fov };
	}

	/** Angle of view that shows this many centimetres at that distance. */
	float Lens(float WidthCm, float DistanceCm)
	{
		return 2.f * FMath::RadiansToDegrees(FMath::Atan2(WidthCm * 0.5f, DistanceCm));
	}
}

FMatchDirector::FMatchDirector()
	: bInterrupts(!UTouchlineProbeSubsystem::IsProbeRun())
	, Replay(MakeUnique<FMatchReplay>())
{
}

FMatchDirector::~FMatchDirector() = default;

void FMatchDirector::Enter(EMoment NextMoment)
{
	Moment = NextMoment;
	Age = 0.f;
	bCut = true;
}

void FMatchDirector::OpenMatch()
{
	if (AMatchReferee* Ref = Official.Get()) Ref->FinishBooking();
	Official.Reset();
	Goals.Reset();
	Replay->Forget();
	Wipe = -1.f;
	Enter(bInterrupts ? EMoment::Opening : EMoment::Live);
}

void FMatchDirector::SetShowcase(bool bOn)
{
	if (AMatchReferee* Ref = Official.Get()) Ref->FinishBooking();
	Official.Reset();
	Replay->End();
	Replay->Forget();
	Wipe = -1.f;
	Enter(bOn ? EMoment::Showcase : EMoment::Live);
}

void FMatchDirector::ShowCard(AMatchReferee& Referee)
{
	if (AMatchReferee* Prev = Official.Get(); Prev && Prev != &Referee) Prev->FinishBooking();
	Official = &Referee;
	CardView = ViewCard(Referee);
	Wipe = -1.f;
	Enter(EMoment::Card);
}

void FMatchDirector::EndCard()
{
	if (Moment != EMoment::Card) return;
	if (AMatchReferee* Ref = Official.Get()) Ref->FinishBooking();
	Official.Reset();
	Wipe = -1.f;
	Enter(EMoment::Live);
}

void FMatchDirector::DropCoverage()
{
	if (Moment == EMoment::Live || Moment == EMoment::Showcase) return;
	if (AMatchReferee* Ref = Official.Get()) Ref->FinishBooking();
	Official.Reset();
	Replay->End();
	Replay->Forget();
	Wipe = -1.f;
	Enter(EMoment::Live);
}

bool FMatchDirector::Skip()
{
	if (Moment == EMoment::Live || Moment == EMoment::Showcase) return false;
	// Finished off by the next frame, which has the match at hand.
	Age = MAX_flt;
	Wipe = -1.f;
	return true;
}

void FMatchDirector::NoteTouches(const ATouchlineGameMode& Game, float DeltaTime)
{
	SinceTouch[0] += DeltaTime;
	SinceTouch[1] += DeltaTime;
	if (AFootballerCharacter* Player = Game.GetBall()->LastTouchPlayer)
	{
		const int32 Team = TouchlinePitch::TeamIndex(Player->Team);
		LastTouch[Team] = Player;
		if (Game.GetBall()->GetLastContact().Events & (BallPhysics::Played | BallPhysics::HitBody)) SinceTouch[Team] = 0.f;
	}
}

void FMatchDirector::NoteGoal(const ATouchlineGameMode& Game)
{
	const FVector BallPos = Game.GetBall()->GetActorLocation();
	GoalSide = BallPos.X > 0.f ? 1.f : -1.f;
	FGoalRecord& Goal = Goals.AddDefaulted_GetRef();
	Goal.Team = GoalSide > 0.f ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
	Goal.Minute = Game.GetMatchMinute();
	const int32 Team = TouchlinePitch::TeamIndex(Goal.Team);
	// A deflection does not take the goal away from whoever shot it.
	Goal.bOwnGoal = !LastTouch[Team].IsValid() || (Game.GetBall()->LastTouchTeam != Goal.Team && SinceTouch[Team] > 3.f);
	Goal.Scorer = LastTouch[Goal.bOwnGoal ? 1 - Team : Team];
}

void FMatchDirector::Finish(ATouchlineGameMode& Game)
{
	const bool bWasCard = Moment == EMoment::Card;
	if (AMatchReferee* Ref = Official.Get()) Ref->FinishBooking();
	Official.Reset();
	Replay->End();
	Replay->Forget();
	Wipe = -1.f;
	Game.HoldRestart(bWasCard ? 0.f : Game.Phase == EMatchPhase::Goal ? 0.1f : 0.7f);
	Enter(EMoment::Live);
}

void FMatchDirector::Next(ATouchlineGameMode& Game)
{
	switch (Moment)
	{
	case EMoment::Goal:
		Enter(EMoment::Scorer);
		break;
	case EMoment::Scorer:
		if (!Replay->CanShow())
		{
			Finish(Game);
			break;
		}
		Replay->Begin(Game);
		StrikeTime = Goals.Last().bOwnGoal ? GoalTime - 0.8 : Replay->FindStrike(LastTouch[TouchlinePitch::TeamIndex(Goals.Last().Team)].Get());
		StrikeTime = FMath::Min(StrikeTime, GoalTime);
		ReplayTime = FMath::Max(Replay->GetStart(), StrikeTime - 2.2);
		FreeSide = Replay->GetBallNear(GoalTime, 0.f, 0.f).Y > 0.f ? -1.f : 1.f;
		Enter(EMoment::FirstReplay);
		break;
	case EMoment::FirstReplay:
		ReplayTime = FMath::Max(Replay->GetStart(), StrikeTime - 0.6);
		Enter(EMoment::SecondReplay);
		break;
	default:
		Finish(Game);
		break;
	}
}

bool FMatchDirector::Direct(ATouchlineGameMode& Game, float DeltaTime, FCameraView& Main)
{
	bCut = false;
	Age += DeltaTime;
	NoteTouches(Game, DeltaTime);

	const bool bGoal = Game.Phase == EMatchPhase::Goal && LastPhase != EMatchPhase::Goal;
	LastPhase = Game.Phase;
	if (bGoal) NoteGoal(Game);
	if (!bInterrupts) return false;

	if (Moment == EMoment::Live && Game.Phase != EMatchPhase::Ended) Replay->Record(Game, DeltaTime);
	else if (Moment == EMoment::Goal) Replay->Record(Game, DeltaTime);
	if (bGoal && Moment == EMoment::Live)
	{
		Enter(EMoment::Goal);
		bCut = false; // the same picture stays on
		GoalTime = Replay->GetEnd();
	}

	if (Moment == EMoment::Live)
	{
		// The last transition finishes crossing the picture.
		if (Wipe >= 0.f) Wipe += DeltaTime / WipeSeconds;
		if (Wipe > 1.f) Wipe = -1.f;
		return false;
	}
	if (Moment == EMoment::Showcase)
	{
		Main = ViewShowcase(Game, DeltaTime);
		return true;
	}

	// The restart waits for the pictures.
	if (Moment == EMoment::Card && (!Official.IsValid() || !Official->GetOffender() || Official->GetCardTime() >= Official->Duration()))
	{
		Finish(Game);
		return false;
	}
	if (Age == MAX_flt || Game.Phase == EMatchPhase::Ended)
	{
		Finish(Game);
		return false;
	}
	Game.HoldRestartAtLeast(0.5f);

	const float Length = Moment == EMoment::Opening ? OpeningSeconds : Moment == EMoment::Goal ? NetSeconds
		: Moment == EMoment::Scorer ? ScorerSeconds : 0.f;
	const bool bOver = Moment == EMoment::Card ? false
		: Moment == EMoment::FirstReplay ? ReplayTime > GoalTime + 0.9
		: Moment == EMoment::SecondReplay ? ReplayTime > GoalTime + 0.3 : Age > Length;
	if (Wipe >= 0.f)
	{
		const float Before = Wipe;
		Wipe += DeltaTime / WipeSeconds;
		if (Before < 0.5f && Wipe >= 0.5f)
		{
			const float Kept = Wipe;
			Next(Game);
			Wipe = Kept;
		}
		if (Wipe > 1.f) Wipe = -1.f;
	}
	else if (bOver)
	{
		if (Moment == EMoment::Opening || Moment == EMoment::Goal) Next(Game);
		else Wipe = 0.f;
	}

	switch (Moment)
	{
	case EMoment::Opening:
	{
		// Down from the corner of the stand into the operator's seat.
		const float T = FMath::InterpEaseInOut(0.f, 1.f, FMath::Clamp(Age / OpeningSeconds, 0.f, 1.f), 2.4f);
		const FCameraView High = Look(FVector(-6400.f, 6900.f, 2900.f), FVector(900.f, -1600.f, 0.f), 62.f);
		Main.From = FMath::Lerp(High.From, Main.From, T);
		Main.Aim = FQuat::Slerp(High.Aim.Quaternion(), Main.Aim.Quaternion(), T).Rotator();
		Main.Fov = FMath::Lerp(High.Fov, Main.Fov, T);
		return true;
	}
	case EMoment::Card:
		Main = CardView;
		return true;
	case EMoment::Scorer:
		Main = ViewScorer(Game, DeltaTime);
		return true;
	case EMoment::FirstReplay:
	case EMoment::SecondReplay:
		Main = ViewReplay(DeltaTime);
		return true;
	default:
		return false;
	}
}

FCameraView FMatchDirector::ViewShowcase(const ATouchlineGameMode& Game, float DeltaTime)
{
	const int32 Shot = FMath::FloorToInt(Age / ShowcaseSeconds) % 3;
	const int32 LastShot = FMath::FloorToInt(FMath::Max(0.f, Age - DeltaTime) / ShowcaseSeconds) % 3;
	const float T = FMath::Fmod(Age, ShowcaseSeconds) / ShowcaseSeconds;
	bCut |= Shot != LastShot;

	const FVector BallPos = Game.GetBall()->GetActorLocation();
	const FVector At(BallPos.X, BallPos.Y, 90.f);
	Held = bCut ? At : FMath::VInterpTo(Held, At, DeltaTime, 1.6f);

	// The menu covers the left of the picture, so what matters is kept on the right.
	FCameraView View;
	if (Shot == 0)
	{
		const float Angle = FMath::DegreesToRadians(FMath::Lerp(128.f, 100.f, T));
		const FVector From(7600.f * FMath::Cos(Angle), 7600.f * FMath::Sin(Angle), FMath::Lerp(3000.f, 1700.f, T));
		View = Look(From, FVector(0.f, -900.f, 0.f), 48.f);
	}
	else if (Shot == 1)
	{
		const FVector From(Held.X * 0.75f - 500.f, 4020.f, 190.f);
		View = Look(From, Held, Lens(1500.f, FMath::Max(1500.f, FVector::Dist(From, Held))));
	}
	else
	{
		const FVector From(-5950.f, FMath::Lerp(1500.f, 700.f, T), 620.f);
		View = Look(From, FMath::Lerp(Held, FVector(0.f, 0.f, 100.f), 0.5f), 44.f);
	}
	View.Aim.Yaw -= View.Fov * 0.17f;
	return View;
}

FVector FMatchDirector::FindClearWay(const ATouchlineGameMode& Game, const AFootballerCharacter* Subject, const FVector& Ahead, float DistanceCm)
{
	const FVector At = Subject->GetActorLocation();
	FVector Best = Ahead;
	double Clearest = -1.0;
	for (const float Angle : { 25.f, -25.f, 0.f, 60.f, -60.f })
	{
		const FVector Way = Ahead.RotateAngleAxis(Angle, FVector::UpVector);
		double Clear = 150.0;
		for (const AFootballerCharacter* Other : Game.GetPlayers())
		{
			if (Other != Subject && !Other->bSentOff) Clear = FMath::Min(Clear, FMath::PointDistToSegment(Other->GetActorLocation(), At, At + Way * DistanceCm * 1.2f));
		}
		if (Clear > Clearest)
		{
			Clearest = Clear;
			Best = Way;
		}
	}
	return Best;
}

FCameraView FMatchDirector::ViewCard(const AMatchReferee& Referee) const
{
	const AFootballerCharacter* Player = Referee.GetOffender();
	const FVector RefLoc(Referee.GetMark().X, Referee.GetMark().Y, 0.0);	// where he is going to stand
	const FVector OffLoc = Player ? FVector(Player->GetActorLocation().X, Player->GetActorLocation().Y, 0.0) : RefLoc + Referee.GetActorForwardVector().GetSafeNormal2D() * 180.0;
	const FVector Mid = (RefLoc + OffLoc) * 0.5;
	FVector Axis = (RefLoc - OffLoc).GetSafeNormal2D();
	if (Axis.IsNearlyZero()) Axis = FVector::ForwardVector;
	const FVector RightSide(-Axis.Y, Axis.X, 0.0); // referee's right side when facing the offender

	constexpr float DistanceCm = 680.f;
	constexpr float EyeCm = 158.f;
	constexpr float AimCm = 142.f;
	constexpr float CardFov = 35.f;

	const UWorld* World = Referee.GetWorld();
	const ATouchlineGameMode* Game = World ? World->GetAuthGameMode<ATouchlineGameMode>() : nullptr;

	FVector BestFrom = Mid + RightSide * DistanceCm;
	double BestScore = -1.e9;
	for (const float Angle : { 90.f, -90.f, 70.f, -70.f, 110.f, -110.f })
	{
		const FVector Side = Axis.RotateAngleAxis(Angle, FVector::UpVector);
		const FVector Candidate = Mid + Side * DistanceCm;
		double Score = 150.0;
		// Slightly favour the referee's open card arm side and the normal broadcast (+Y) side.
		if (Angle == 90.f || Angle == 70.f || Angle == 110.f) Score += 12.0;
		if (Side.Y > 0.0) Score += 8.0;
		if (FMath::Abs(Angle) != 90.f) Score -= 15.0;

		// Keep clear of the goal frame and nets.
		if (FMath::Abs(Candidate.X) > TouchlinePitch::HalfLengthCm - 60.f && FMath::Abs(Candidate.Y) < TouchlinePitch::GoalHalfWidthCm + 220.f)
		{
			Score -= 400.0;
		}
		if (FMath::Abs(Candidate.X) > TouchlinePitch::BoardXCm - 120.f || FMath::Abs(Candidate.Y) > TouchlinePitch::BoardYCm - 120.f)
		{
			Score -= 250.0;
		}

		if (Game)
		{
			double Closest = 160.0;
			for (const AFootballerCharacter* Other : Game->GetPlayers())
			{
				if (!IsValid(Other) || Other == Player || Other->bSentOff) continue;
				const FVector OtherPos(Other->GetActorLocation().X, Other->GetActorLocation().Y, 0.0);
				Closest = FMath::Min(Closest, FMath::PointDistToSegment(OtherPos, Mid, Candidate));
			}
			Score += Closest;
		}

		if (Score > BestScore)
		{
			BestScore = Score;
			BestFrom = Candidate;
		}
	}

	return Look(FVector(BestFrom.X, BestFrom.Y, EyeCm), FVector(Mid.X, Mid.Y, AimCm), CardFov);
}

FCameraView FMatchDirector::ViewScorer(const ATouchlineGameMode& Game, float DeltaTime)
{
	const AFootballerCharacter* Scorer = Goals.Last().Scorer.Get();
	const FVector At = (Scorer ? Scorer->GetActorLocation() : FVector::ZeroVector) + FVector(0.f, 0.f, 45.f);
	// In front of them, and round again as they turn away: nobody wants to see a back. As low as a cameraman
	// kneeling at the edge of the pitch.
	const FVector Way = Scorer ? FindClearWay(Game, Scorer, Scorer->GetActorForwardVector(), 1000.f) : FVector::ForwardVector;
	if (bCut)
	{
		Held = At;
		HeldWay = Way;
	}
	Held = FMath::VInterpTo(Held, At, DeltaTime, 6.f);
	HeldWay = FMath::RInterpTo(HeldWay.Rotation(), Way.Rotation(), DeltaTime, 1.6f).Vector();
	return Look(Held + HeldWay * 1000.f * (1.f - 0.05f * Age) - FVector(0.f, 0.f, 10.f), Held, Lens(470.f, 1000.f));
}

FCameraView FMatchDirector::ViewReplay(float DeltaTime)
{
	const bool bFirst = Moment == EMoment::FirstReplay;
	const float Moving = bFirst ? 0.9f : 0.4f;
	const float ToStrike = FMath::Abs(static_cast<float>(ReplayTime - StrikeTime - 0.1));
	ReplayTime += DeltaTime * FMath::Lerp(0.3f, Moving, FMath::SmoothStep(0.25f, 0.7f, ToStrike));
	ReplayTime = FMath::Min(ReplayTime, Replay->GetEnd());
	Replay->Show(ReplayTime);

	const float LineX = GoalSide * TouchlinePitch::HalfLengthCm;
	FVector At = Replay->GetBallNear(ReplayTime, 0.35f, 0.45f);
	At.Z = At.Z * 0.6f + 70.f;
	FCameraView View;
	if (bFirst)
	{
		// From the near touchline, level with the penalty area.
		const FVector From(LineX - GoalSide * 1900.f, 4000.f, 260.f);
		View = Look(From, At, Lens(1250.f, FVector::Dist(From, At)));
	}
	else
	{
		// The little camera inside the goal, under the bar. It is fixed, so it only turns so far.
		const FVector From(LineX + GoalSide * 55.f, FreeSide * 230.f, 215.f);
		At.X = LineX - GoalSide * FMath::Max(450.f, GoalSide * (LineX - At.X));
		View = Look(From, FMath::Lerp(At, FVector(LineX - GoalSide * 1100.f, 0.f, 90.f), 0.35f), 66.f);
	}
	return View;
}
