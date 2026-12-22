#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "TouchlineTypes.h"
#include "TouchlineGameMode.generated.h"

class AFootballBall;
class AFootballerCharacter;
class ABroadcastCameraActor;
class ATouchlinePlayerController;
class UTeamTacticalCoordinator;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnMatchEventSignature, FName, EventName, FString, DetailText);

/**
 * Authoritative 11v11 match orchestrator for Touchline Duel Desktop.
 * Supports Play vs CPU and 2-player local couch co-op (shared broadcast camera).
 */
class UTouchlineAudioComponent;

UCLASS()
class TOUCHLINEDUEL_API ATouchlineGameMode : public AGameModeBase
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Touchline|Audio")
	TObjectPtr<UTouchlineAudioComponent> MatchAudio;

	void ResetPlayersForNewMatch();

public:
	ATouchlineGameMode();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Touchline|AI")
	TObjectPtr<UTeamTacticalCoordinator> TacticalCoordinator;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Touchline|Classes")
	TSubclassOf<AFootballerCharacter> FootballerClass;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Touchline|Classes")
	TSubclassOf<AFootballBall> BallClass;

	UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "Touchline|Classes")
	TSubclassOf<ABroadcastCameraActor> BroadcastCameraClass;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Touchline|Match")
	float MatchDurationSeconds = 180.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Touchline|Match")
	bool bSpawnSecondLocalPlayer = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Config, Category = "Touchline|Match")
	ECpuDifficulty CpuDifficulty = ECpuDifficulty::Normal;

	UPROPERTY(BlueprintReadOnly, Category = "Touchline|State")
	EMatchPhase Phase = EMatchPhase::Kickoff;

	UPROPERTY(BlueprintReadOnly, Category = "Touchline|State")
	int32 CoralScore = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Touchline|State")
	int32 SkyScore = 0;

	UFUNCTION(BlueprintPure, Category = "Touchline|State")
	int32 GetTeamScore(ETouchlineTeam Team) const
	{
		return Team == ETouchlineTeam::Coral ? CoralScore : SkyScore;
	}

	UPROPERTY(BlueprintReadOnly, Category = "Touchline|State")
	float RemainingClockSeconds = 180.f;

	UPROPERTY(BlueprintReadOnly, Category = "Touchline|State")
	FString StatusMessage = TEXT("KICKOFF");

	UPROPERTY(BlueprintReadOnly, Category = "Touchline|State")
	FMatchStats Stats;

	UPROPERTY(BlueprintAssignable, Category = "Touchline|Events")
	FOnMatchEventSignature OnMatchEvent;

	UFUNCTION(BlueprintCallable, Category = "Touchline|Match")
	void StartCpuMatch(ECpuDifficulty Difficulty = ECpuDifficulty::Normal, float DurationSec = 180.f);

	UFUNCTION(BlueprintCallable, Category = "Touchline|Match")
	void StartTwoPlayerLocalMatch(float DurationSec = 180.f);

	UFUNCTION(BlueprintPure, Category = "Touchline|State")
	AFootballBall* GetBall() const { return MatchBall; }

	UFUNCTION(BlueprintPure, Category = "Touchline|State")
	ABroadcastCameraActor* GetBroadcastCamera() const { return BroadcastCamera; }

	UFUNCTION(BlueprintPure, Category = "Touchline|State")
	AFootballerCharacter* GetSelectedPlayer(ETouchlineTeam Team) const;

	UFUNCTION(BlueprintPure, Category = "Touchline|State")
	bool DoesTeamHavePossession(ETouchlineTeam Team) const;

	void HandlePlayerKick(ETouchlineTeam Team, EKickKind Kind, const FVector2D& AimWorldDir, float Power, bool bFinesse);
	void HandlePlayerSwitch(ETouchlineTeam Team, const FVector2D& StickDir);
	void HandlePlayerStandingTackle(ETouchlineTeam Team, const FVector2D& AimWorldDir);
	void HandlePlayerSlideOrFeint(ETouchlineTeam Team, const FVector2D& AimWorldDir);
	void HandlePlayerRightStickFlick(ETouchlineTeam Team, const FVector2D& StickDir);
	void ResolveChallenge(AFootballerCharacter* Tackler, bool bSlide);

private:
	UPROPERTY()
	TObjectPtr<AFootballBall> MatchBall;

	UPROPERTY()
	TObjectPtr<ABroadcastCameraActor> BroadcastCamera;

	UPROPERTY()
	TArray<TObjectPtr<AFootballerCharacter>> Players;

	UPROPERTY()
	TObjectPtr<AFootballerCharacter> CoralSelectedPlayer;

	UPROPERTY()
	TObjectPtr<AFootballerCharacter> SkySelectedPlayer;

	bool bTeamIsBot[2] = { false, true };
	float PauseTimer = 1.1f;
	float SwitchLockTimer[2] = { 0.f, 0.f };
	ETouchlineTeam KickoffTeam = ETouchlineTeam::Coral;

	void SpawnFallbackPitchIfEmpty();
	void SpawnMatchActors();
	void EnsureLocalPlayers();
	void ResetForKickoff(ETouchlineTeam KickingTeam);
	void SetSelectedPlayer(ETouchlineTeam Team, AFootballerCharacter* NewSelected);

	void StepAutoSwitching(float DeltaTime);
	void StepBallPickupAndGoalChecks(float DeltaTime);
	void StepPlayerSeparation(float DeltaTime);
	void CommitFoul(AFootballerCharacter* Offender, AFootballerCharacter* Victim, bool bSlide, bool bFromBehind);
	void SetupQuickRestart(ETouchlineTeam RestartTeam, const FVector& WorldPos, const FString& Label);
	void EmitEvent(FName Name, const FString& Detail);
};
