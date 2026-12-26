#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "TouchlineTypes.h"
#include "TeamTacticalCoordinator.generated.h"

class AFootballerCharacter;
class AFootballBall;

/** The first moment a player can get to the ball, from the ball's forecast path and his running speed. */
struct FBallArrival
{
	float Time = 99.f;
	FVector Point = FVector::ZeroVector;
};

struct FTeamTacticalContext
{
	ETouchlineTeam Team = ETouchlineTeam::Coral;
	bool bTeamHasPossession = false;
	TObjectPtr<AFootballerCharacter> Presser;	// goes to the ball: closes down, or wins a loose one
	TObjectPtr<AFootballerCharacter> Cover;
	TObjectPtr<AFootballerCharacter> LineBreakingRunner;
	TObjectPtr<AFootballerCharacter> WallPassOption;
	TObjectPtr<AFootballerCharacter> ForwardDiagonal;
	TObjectPtr<AFootballerCharacter> RecycleOption;
	float OnsideProgressCm = TouchlinePitch::HalfLengthCm;
	TMap<int32, TObjectPtr<AFootballerCharacter>> RunnerMarks;
};

/**
 * The football brain of both sides. TeamTacticalCoordinator.cpp has team shape and running off the ball,
 * TeamOnTheBall.cpp passing, dribbling and shooting decisions, TeamGoalkeeping.cpp the goalkeepers.
 */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class TOUCHLINEDUEL_API UTeamTacticalCoordinator : public UActorComponent
{
	GENERATED_BODY()

public:
	UTeamTacticalCoordinator();

	/** Lines, runs and possession of the last match mean nothing in the next. */
	void ForgetMatch();

	/** Forecasts the ball and works out who can get to it, and when. Once a tick, before anything else. */
	void ObserveBall(const AFootballBall* Ball, const TArray<AFootballerCharacter*>& AllPlayers, float DeltaTime);

	/** The same while it is dead: what counts is where it will be played from, not where it has rolled. */
	void ObserveSpot(const FVector& Spot, const TArray<AFootballerCharacter*>& AllPlayers);
	const FBallArrival& GetArrival(int32 PlayerId) const { return Arrivals[PlayerId]; }

	/** Seconds this player needs to get to a point, reaction and getting up to speed included. */
	static float ReachTime(const AFootballerCharacter* Player, const FVector2D& Point);

	void UpdateTeamContext(
		ETouchlineTeam Team,
		const TArray<AFootballerCharacter*>& AllPlayers,
		const AFootballBall* Ball,
		bool bIsBotTeam,
		AFootballerCharacter* HumanSelected,
		const FFootballerInputState& HumanInput,
		float DeltaTime);

	void PlanPlayerMovement(
		AFootballerCharacter* Player,
		const TArray<AFootballerCharacter*>& AllPlayers,
		const AFootballBall* Ball);

	/** How long until this player can affect play: meet a loose ball, or get between the carrier and goal. */
	float TimeToAffectPlay(const AFootballerCharacter* Player, const AFootballBall* Ball) const;

	/** The best placed player to control next, leaving some out. */
	AFootballerCharacter* FindBestDefenderForSwitch(
		ETouchlineTeam Team,
		const TArray<AFootballerCharacter*>& AllPlayers,
		const AFootballBall* Ball,
		const TArray<const AFootballerCharacter*>& Except) const;

	/** The team-mate somebody means who points this way from a player: by the angle first, then by the distance. */
	static AFootballerCharacter* FindTeamMateTowards(const AFootballerCharacter* From, const FVector2D& Way, const TArray<AFootballerCharacter*>& AllPlayers);

	float ComputeOffsideLineProgressCm(
		ETouchlineTeam AttackingTeam,
		const TArray<AFootballerCharacter*>& AllPlayers) const;

	TSet<int32> ComputeOffsidePlayerIds(
		ETouchlineTeam AttackingTeam,
		const AFootballerCharacter* Passer,
		const TArray<AFootballerCharacter*>& AllPlayers,
		const AFootballBall* Ball) const;

	/** Shoots, passes, crosses, clears or keeps running with it. */
	void EvaluateCpuCarrierDecision(
		AFootballerCharacter* Carrier,
		const TArray<AFootballerCharacter*>& AllPlayers,
		AFootballBall* Ball,
		const TouchlinePitch::FDifficulty& Level,
		FMatchStats& InOutStats);

	/** The aim of a person's shot, drawn towards the open side of the goal: 0 leaves it alone, 1 decides it. */
	FVector2D HelpShot(const AFootballerCharacter* Shooter, const FVector2D& Aim, const TArray<AFootballerCharacter*>& AllPlayers, float Help) const;

	/** Dives when a shot is going in and he cannot simply stand in the way. */
	void EvaluateKeeperDive(AFootballerCharacter* Keeper, const AFootballBall* Ball, const TouchlinePitch::FDifficulty& Level) const;

	/** Where everybody stands for a set piece, by player id. */
	void PlanRestart(
		ESetPieceKind Kind,
		ETouchlineTeam Team,
		const FVector& Spot,
		const AFootballerCharacter* Taker,
		const TArray<AFootballerCharacter*>& AllPlayers,
		TMap<int32, FVector>& OutPlaces) const;

	AFootballerCharacter* PickRestartTarget(const AFootballerCharacter* Taker, ESetPieceKind Kind, const TArray<AFootballerCharacter*>& AllPlayers) const;

	const FTeamTacticalContext& GetContext(ETouchlineTeam Team) const
	{
		return Contexts[TouchlinePitch::TeamIndex(Team)];
	}

private:
	struct FPathPoint
	{
		float Time;
		FVector At;
	};
	struct FPassPlan
	{
		AFootballerCharacter* Target = nullptr;
		EKickKind Kind = EKickKind::Pass;
		float Value = -1.e6f;
		float Safety = 0.f;
		float Distance = 0.f;
		bool bCross = false;
	};

	FTeamTacticalContext Contexts[2];
	TArray<FPathPoint> BallPath;
	FBallArrival Arrivals[22];
	ETouchlineTeam TeamInCharge = ETouchlineTeam::Coral;	// has the ball, or had it last and is still likeliest to
	float ShotAge = -1.f;	// seconds since a shot was struck, negative when there is none
	float KeeperRead = 0.f;	// how he sees this shot: 0 at once, 1 late
	float KeeperGuess = 0.f;	// whether he throws himself one way before he knows, and which, 0..1
	int32 PresserId[2] = { -1, -1 };
	float LineCm[2] = { 2000.f, 2000.f };	// height of each back four, moved as one
	int32 RunnerId[2] = { -1, -1 };
	float RunTime[2] = { 0.f, 0.f };		// counts down while a run is on, then below zero until the next
	FVector2D RunTarget[2];

	/** 0 at a team's own goal line, 10500 at the one it attacks. */
	static float Progress(ETouchlineTeam Team, float WorldX);
	static FVector2D FromProgress(ETouchlineTeam Team, float ProgressCm, float WorldY);
	static float LaneDistance2D(const FVector2D& P, const FVector2D& A, const FVector2D& B);
	static float PassSpaceScore(const AFootballerCharacter* Carrier, const FVector2D& TargetXY, const TArray<AFootballerCharacter*>& AllPlayers);
	static FVector2D ChooseOpenPosition(const AFootballerCharacter* Player, TConstArrayView<FVector2D> Candidates, const AFootballerCharacter* Carrier, const TArray<AFootballerCharacter*>& AllPlayers);

	/** Rough chance that having the ball here leads to a goal soon. */
	static float Threat(ETouchlineTeam Team, const FVector2D& At);
	static float ChanceOfScoring(const AFootballerCharacter* Shooter, const TArray<AFootballerCharacter*>& AllPlayers);
	/** Chance that a pass along the ground is not cut out. */
	static float PassSafety(const AFootballerCharacter* Passer, const FVector2D& To, const TArray<AFootballerCharacter*>& AllPlayers);
	static float BestCarry(const AFootballerCharacter* Carrier, const TArray<AFootballerCharacter*>& AllPlayers, FVector2D& OutDirection);
	FPassPlan BestPass(const AFootballerCharacter* Passer, const TArray<AFootballerCharacter*>& AllPlayers, const TSet<int32>& Offside, float Error) const;

	/** Team shape with the ball somewhere, before anybody reacts to a particular opponent. */
	static FVector2D AttackPlace(const AFootballerCharacter* Player, const FVector2D& Ball, float OnsideCm, ETacticalIntent& OutIntent);
	static FVector2D DefendPlace(const AFootballerCharacter* Player, const FVector2D& Ball, float Line);
	static float DefensiveLine(float BallProgress);

	void UpdateRun(ETouchlineTeam Team, const AFootballerCharacter* Owner, const TArray<AFootballerCharacter*>& Outfield, const TArray<AFootballerCharacter*>& AllPlayers, float DeltaTime);
	void PlanKeeper(AFootballerCharacter* Keeper, const TArray<AFootballerCharacter*>& AllPlayers, const AFootballBall* Ball, FVector2D& OutTarget, float& OutSpeed) const;
};
