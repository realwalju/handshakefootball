#pragma once

#include "CoreMinimal.h"
#include "TouchlineTypes.h"

class ABroadcastCameraActor;
class AFootballerCharacter;
class ATouchlineGameMode;
class FMatchReplay;
class AMatchReferee;

/** Where a picture is taken from. */
struct FCameraView
{
	FVector From = FVector::ZeroVector;
	FRotator Aim = FRotator::ZeroRotator;
	float Fov = 35.f;
};

struct FGoalRecord
{
	TWeakObjectPtr<const AFootballerCharacter> Scorer;
	ETouchlineTeam Team = ETouchlineTeam::Coral;	// the side it counts for
	int32 Minute = 0;
	bool bOwnGoal = false;
};

/**
 * Chooses the picture when the main camera should not: before kick-off, after a goal and behind the menu.
 * Never while the ball is in play.
 */
class FMatchDirector
{
public:
	FMatchDirector();
	~FMatchDirector();

	/** Establishing shots before kick-off. */
	void OpenMatch();

	/** Slow views of the stadium and whatever is being played there, until told otherwise. */
	void SetShowcase(bool bOn);

	/** One frame. True if it has a picture; Main is what the main camera sees, and is replaced. */
	bool Direct(ATouchlineGameMode& Game, float DeltaTime, FCameraView& Main);

	/** Back to the match. False if it was already on. */
	bool Skip();

	void ShowCard(AMatchReferee& Referee);
	void EndCard();

	/** For a new match: whatever is being shown stops, and a replay puts the players back before they are moved. */
	void DropCoverage();
	FVector GetCardCamera() const { return CardView.From; }
	bool IsShowingCard() const { return Moment == EMoment::Card; }

	bool IsLive() const { return Moment == EMoment::Live; }
	bool IsShowcase() const { return Moment == EMoment::Showcase; }
	bool IsOpening() const { return Moment == EMoment::Opening; }
	bool IsReplay() const { return Moment == EMoment::FirstReplay || Moment == EMoment::SecondReplay; }

	/** Progress of the transition that is crossing the picture, 0.5 when it covers everything; negative for none. */
	float GetWipe() const { return Wipe; }

	/** The picture has just changed to another one. */
	bool HasCut() const { return bCut; }

	/** The way out from this player, straight ahead or to a side of it, that nobody else stands in. */
	static FVector FindClearWay(const ATouchlineGameMode& Game, const AFootballerCharacter* Subject, const FVector& Ahead, float DistanceCm);

	const TArray<FGoalRecord>& GetGoals() const { return Goals; }

	/** Off in measurement runs, which need the match to carry on. */
	bool bInterrupts;

private:
	enum class EMoment : uint8 { Live, Showcase, Opening, Card, Goal, Scorer, FirstReplay, SecondReplay };

	EMoment Moment = EMoment::Live;
	float Age = 0.f;				// of this moment
	float Wipe = -1.f;
	bool bCut = false;
	EMatchPhase LastPhase = EMatchPhase::Kickoff;

	TWeakObjectPtr<AMatchReferee> Official;
	FCameraView CardView;	// chosen once, or it would jump as people walk about
	TArray<FGoalRecord> Goals;
	TWeakObjectPtr<AFootballerCharacter> LastTouch[2];	// by each side
	float SinceTouch[2] = { 0.f, 0.f };

	TUniquePtr<FMatchReplay> Replay;
	double ReplayTime = 0.0;
	double StrikeTime = 0.0;
	double GoalTime = 0.0;
	float GoalSide = 1.f;		// which end
	float FreeSide = 1.f;		// side of the goal the ball did not go in at

	FVector Held = FVector::ZeroVector;		// smoothed point the picture is about
	FVector HeldWay = FVector::ForwardVector;	// from there to the camera

	void Enter(EMoment Next);
	void Next(ATouchlineGameMode& Game);
	void Finish(ATouchlineGameMode& Game);
	void NoteTouches(const ATouchlineGameMode& Game, float DeltaTime);
	void NoteGoal(const ATouchlineGameMode& Game);

	FCameraView ViewShowcase(const ATouchlineGameMode& Game, float DeltaTime);
	FCameraView ViewCard(const AMatchReferee& Referee) const;
	FCameraView ViewScorer(const ATouchlineGameMode& Game, float DeltaTime);
	FCameraView ViewReplay(float DeltaTime);
};
