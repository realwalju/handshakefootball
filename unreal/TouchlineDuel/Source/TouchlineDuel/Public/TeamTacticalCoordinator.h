#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "TouchlineTypes.h"
#include "TeamTacticalCoordinator.generated.h"

class AFootballerCharacter;
class AFootballBall;
class ATouchlineGameMode;

struct FTeamTacticalContext
{
	ETouchlineTeam Team = ETouchlineTeam::Coral;
	bool bTeamHasPossession = false;
	TObjectPtr<AFootballerCharacter> Presser;
	TObjectPtr<AFootballerCharacter> Cover;
	TObjectPtr<AFootballerCharacter> LineBreakingRunner;
	TObjectPtr<AFootballerCharacter> WallPassOption;
	TObjectPtr<AFootballerCharacter> ForwardDiagonal;
	TObjectPtr<AFootballerCharacter> RecycleOption;
	TObjectPtr<AFootballerCharacter> LoftedContestDefender;
	float OnsideProgressCm = TouchlinePitch::HalfLengthCm;
	TMap<int32, TObjectPtr<AFootballerCharacter>> RunnerMarks;
};

/**
 * Ports Touchline Duel's 4-4-2 off-ball support, pressing/cover structure,
 * pass target selection, defender switching heuristics, and CPU decision making.
 */
UCLASS(ClassGroup=(Custom), meta=(BlueprintSpawnableComponent))
class TOUCHLINEDUEL_API UTeamTacticalCoordinator : public UActorComponent
{
	GENERATED_BODY()

public:
	UTeamTacticalCoordinator();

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
		const AFootballBall* Ball,
		float MatchElapsedSeconds) const;

	AFootballerCharacter* FindBestPassTarget(
		const AFootballerCharacter* Passer,
		EKickKind Kind,
		const FVector2D& AimWorldDir,
		float Power,
		const TArray<AFootballerCharacter*>& AllPlayers,
		const AFootballBall* Ball) const;

	AFootballerCharacter* FindBestDefenderForSwitch(
		ETouchlineTeam Team,
		const AFootballerCharacter* ExcludePlayer,
		const FVector2D& StickWorldDir,
		const TArray<AFootballerCharacter*>& AllPlayers,
		const AFootballBall* Ball,
		const AFootballerCharacter* CurrentSelected) const;

	float ComputeSwitchScore(
		ETouchlineTeam Team,
		const AFootballerCharacter* Candidate,
		const FVector2D& PredictedBallXY,
		const AFootballerCharacter* BallOwner,
		const AFootballBall* Ball) const;

	float ComputeOffsideLineProgressCm(
		ETouchlineTeam AttackingTeam,
		const TArray<AFootballerCharacter*>& AllPlayers) const;

	TSet<int32> ComputeOffsidePlayerIds(
		ETouchlineTeam AttackingTeam,
		const AFootballerCharacter* Passer,
		const TArray<AFootballerCharacter*>& AllPlayers,
		const AFootballBall* Ball) const;

	/** Executes CPU on-ball actions (shot, finesse, cross, clear, feint, pass, through). */
	void EvaluateCpuCarrierDecision(
		AFootballerCharacter* Carrier,
		const TArray<AFootballerCharacter*>& AllPlayers,
		AFootballBall* Ball,
		ECpuDifficulty Difficulty,
		float MatchElapsedSeconds,
		FMatchStats& InOutStats,
		ATouchlineGameMode* GameMode);

	/** Evaluates CPU/off-ball goalkeeper diving response to incoming shots. */
	void EvaluateKeeperDive(
		AFootballerCharacter* Keeper,
		const AFootballBall* Ball,
		ECpuDifficulty Difficulty,
		float MatchElapsedSeconds) const;

	const FTeamTacticalContext& GetContext(ETouchlineTeam Team) const
	{
		return Contexts[TouchlinePitch::TeamIndex(Team)];
	}

private:
	FTeamTacticalContext Contexts[2];
	int32 PresserIdMemory[2] = { -1, -1 };
	float PresserHoldTimer[2] = { 0.f, 0.f };

	static float ProgressTowardAttackGoalCm(ETouchlineTeam Team, float WorldX);
	static float LaneDistance2D(const FVector2D& P, const FVector2D& A, const FVector2D& B);
	static float PassSpaceScore(const AFootballerCharacter* Carrier, const FVector2D& TargetXY, const TArray<AFootballerCharacter*>& AllPlayers);
	static float LaneInterceptionRisk(const AFootballerCharacter* Passer, const FVector2D& TargetXY, const TArray<AFootballerCharacter*>& AllPlayers);
	static FVector2D ComputeReceivingPoint(const AFootballerCharacter* Receiver, const AFootballBall* Ball);
	static FVector2D ChooseOpenPosition(const AFootballerCharacter* Player, const TArray<FVector2D>& Candidates, const AFootballerCharacter* Carrier, const TArray<AFootballerCharacter*>& AllPlayers);
};
