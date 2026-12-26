#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "TouchlineTypes.h"
#include "PenaltyKick.h"
#include "TouchlineGameMode.generated.h"

class AFootballBall;
class AMatchReferee;
class AFootballerCharacter;
class ABroadcastCameraActor;
class ATouchlinePlayerController;
class UTeamTacticalCoordinator;
struct FBallMeeting;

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

	friend class UTouchlineProbeSubsystem;	// stages awkward moments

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

	/** CPU against CPU: attract mode, and the repeatable match used by the measurement probe. */
	UFUNCTION(BlueprintCallable, Category = "Touchline|Match")
	void StartDemoMatch(ECpuDifficulty Difficulty = ECpuDifficulty::Normal, float DurationSec = 180.f);

	UFUNCTION(BlueprintPure, Category = "Touchline|State")
	AFootballBall* GetBall() const { return MatchBall; }

	const TArray<TObjectPtr<AFootballerCharacter>>& GetPlayers() const { return Players; }

	bool IsBotTeam(ETouchlineTeam Team) const { return bTeamIsBot[TouchlinePitch::TeamIndex(Team)]; }

	/** Hand a team's selected player and the ball to a scenario script, skipping the kickoff pause. */
	void ProbeSetup(AFootballerCharacter* Carrier, const FVector& BallGroundPos);

	UFUNCTION(BlueprintPure, Category = "Touchline|State")
	ABroadcastCameraActor* GetBroadcastCamera() const { return BroadcastCamera; }

	AMatchReferee* GetReferee() const { return Referee; }
	bool IsShowingCard() const;

	/** While play is stopped: carry on this many seconds from now. Keeps the restart waiting for a replay. */
	void HoldRestart(float Seconds) { PauseTimer = Seconds; }
	void HoldRestartAtLeast(float Seconds) { PauseTimer = FMath::Max(PauseTimer, Seconds); }

	/** The clock as a real match of ninety minutes would show it. */
	float GetMatchClockSeconds() const { return 5400.f * (1.f - RemainingClockSeconds / FMath::Max(1.f, MatchDurationSeconds)); }
	int32 GetMatchMinute() const { return FMath::FloorToInt(GetMatchClockSeconds() / 60.f) + 1; }

	UFUNCTION(BlueprintPure, Category = "Touchline|State")
	AFootballerCharacter* GetSelectedPlayer(ETouchlineTeam Team) const;

	UFUNCTION(BlueprintPure, Category = "Touchline|State")
	bool DoesTeamHavePossession(ETouchlineTeam Team) const;

	/** The man this side's pass is on its way to. */
	AFootballerCharacter* GetReceiver(ETouchlineTeam Team) const;

	void ResetMatchInput();

	/** What a player's buttons do. False when it could not be done yet; the controller tries again for a moment. */
	bool HandlePlayerKick(ETouchlineTeam Team, EKickKind Kind, const FVector2D& AimWorldDir, float Power, bool bFinesse, bool bAimed = false);
	bool HandlePlayerSwitch(ETouchlineTeam Team, const FVector2D& StickDir);
	bool HandlePlayerStandingTackle(ETouchlineTeam Team, const FVector2D& AimWorldDir);
	bool HandlePlayerSlideOrFeint(ETouchlineTeam Team, const FVector2D& AimWorldDir);
	bool HandlePlayerRightStickFlick(ETouchlineTeam Team, const FVector2D& StickDir);

	/** Everything between players and ball for one tick (TouchlineBallPlay.cpp). Called by the ball, which moves last. */
	void StepBallPlay(float DeltaTime);

	/** False for the selected player of a side the computer plays. */
	bool IsHumanControlled(const AFootballerCharacter* P) const;

	/** Does he run where the stick says? The computer looks after a selected goalkeeper until the ball is his or on its way to him. */
	bool IsSteered(const AFootballerCharacter* P) const;

	/** How a side plays at the chosen difficulty. It changes only the opponents of a person, and the help the person gets. */
	TouchlinePitch::FDifficulty GetLevel(ETouchlineTeam Team) const;
	bool IsRestartBeingStruck() const { return Restart.bBeingStruck; }

	/** Nobody is offside from a corner or a goal kick. */
	bool IsCornerOrGoalKick() const { return Phase == EMatchPhase::SetPiece && (Restart.Kind == ESetPieceKind::Corner || Restart.Kind == ESetPieceKind::GoalKick); }

	bool IsRestartOf(ETouchlineTeam Team) const { return Restart.Team == Team; }

	/** Their throw-in, free kick or kick-off, and the ball cannot be played yet. */
	bool IsWaitingToRestart(ETouchlineTeam Team) const
	{
		return (Phase == EMatchPhase::SetPiece || Phase == EMatchPhase::Kickoff) && Restart.Team == Team && Restart.ReadyFor <= 0.f;
	}
	const FPenaltyKick* GetPenalty() const;

	/** The picture belongs to the penalty: from a moment after the whistle until it is settled. */
	bool IsPenaltyInPicture() const { return GetPenalty() && (Phase != EMatchPhase::Penalty || Restart.Age > 1.1f); }
	bool IsPenaltyAimed(ETouchlineTeam By) const { return Phase == EMatchPhase::Penalty && Restart.Team == By && Restart.Penalty.bWaiting; }
	bool PressPenaltyButton(ETouchlineTeam Team, const FVector2D& Stick);

private:
	UPROPERTY()
	TObjectPtr<AFootballBall> MatchBall;

	UPROPERTY()
	TObjectPtr<AMatchReferee> Referee;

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

	/** A man chosen by hand stays chosen until something better than the computer's opinion ends it. */
	struct FHandPick
	{
		bool bHolds = false;
		float FarOff = 0.f;		// for how long he has been out of the game with nobody steering him
		double PressedAt = -10.0;
		TArray<const AFootballerCharacter*> Seen;	// by the last few presses of the button
	};
	FHandPick HandPicks[2];
	ETouchlineTeam KickoffTeam = ETouchlineTeam::Coral;

	/** The ball is dead and one named player is about to put it back into play. */
	struct FRestart
	{
		ESetPieceKind Kind = ESetPieceKind::None;	// None is a kick-off
		ETouchlineTeam Team = ETouchlineTeam::Coral;
		FVector Spot = FVector::ZeroVector;
		TWeakObjectPtr<AFootballerCharacter> Taker;
		TMap<int32, FVector> Places;	// where everybody else goes, by player id
		FVector2D Aim = FVector2D(1.f, 0.f);
		FVector BallFrom = FVector::ZeroVector;
		float Age = 0.f;
		float ReadyFor = 0.f;	// how long the taker has been standing over the ball
		float RunUpFor = 0.f;
		bool bBallReturning = false;
		bool bPenaltyPending = false;	// from queuing the kick until the ball is safe
		bool bBeingStruck = false;		// play is on, but the taker has not reached the ball yet: hands off
		FPenaltyKick Penalty;
		bool bTaking = false;	// running up, with this kick decided:
		EKickKind Kick = EKickKind::Pass;
		float Power = 0.5f;
		bool bFinesse = false;

		/** A throw has to go into the pitch. */
		FVector2D GetAllowedAim(FVector2D Wanted) const
		{
			if (Kind == ESetPieceKind::ThrowIn) Wanted.Y = -FMath::Sign(Spot.Y) * FMath::Max(0.25, -FMath::Sign(Spot.Y) * Wanted.Y);
			return Wanted.GetSafeNormal();
		}
	};
	FRestart Restart;
	bool bThrowOnItsWay = false;	// taken, but the ball has not come over the line yet
	float AddedTime = 0.f;
	TWeakObjectPtr<AFootballerCharacter> Scorer;

	void SpawnFallbackPitchIfEmpty();
	void SpawnMatchActors();
	void EnsureLocalPlayers();
	void ResetForKickoff(ETouchlineTeam KickingTeam);
	void SetSelectedPlayer(ETouchlineTeam Team, AFootballerCharacter* NewSelected);

	void StepAutoSwitching(float DeltaTime);
	/** The team-mate a pass of this side is on its way to. */
	void StepBoundaryChecks();
	/** The whistle for full time waits for an attack that may still bring a goal, but not for ever. */
	bool IsLastAttackOn() const;
	void EndMatch();
	void StepPlayerSeparation(float DeltaTime);
	void JudgeContact(AFootballerCharacter* Tackler, AFootballerCharacter* Victim, float FramePart, bool bBallFirst, float SlideTime = -1.f);
	void CommitFoul(AFootballerCharacter* Offender, AFootballerCharacter* Victim, bool bCard, bool bStraightRed, TOptional<FVector> At = {});
	void SendOff(AFootballerCharacter* Offender);
	/** Stops play and starts a set piece; the label says which. */
	void SetupQuickRestart(ETouchlineTeam RestartTeam, const FVector& WorldPos, const FString& Label);

	// --- Dead ball (TouchlineRestarts.cpp) ---
	void BeginRestart(ESetPieceKind Kind, ETouchlineTeam Team, const FVector& Spot);
	void StepRestart(float DeltaTime);
	void StepDeadBall(float DeltaTime);
	void DecideRestart();
	void TakeRestart();
	void ChoosePenalty(EKickKind Kind, float Power);
	void StepPenaltyKeeper(AFootballerCharacter* Keeper, float DeltaTime);
	void StepCelebration(float DeltaTime);
	/** Runs a player to a place, easing off as he gets there. */
	void MoveTo(AFootballerCharacter* Player, const FVector& Place, bool bHurry, float DeltaTime);
	AFootballerCharacter* PickTaker(ESetPieceKind Kind, ETouchlineTeam Team, const FVector& Spot) const;
	FFootballerInputState GetTeamInput(ETouchlineTeam Team) const;
	void EmitEvent(FName Name, const FString& Detail);

	// --- Ball play (TouchlineBallPlay.cpp) ---
	AFootballerCharacter* NearestOpponent(const AFootballerCharacter* P, float& OutDistance) const;

	/** 0 with nobody within three metres, 1 with an opponent at arm's length. */
	float GetCrowding(const AFootballerCharacter* P) const;

	// Contacts, at the moment they happen
	void MeetBall(AFootballerCharacter* P, float FramePart);
	void TouchBall(AFootballerCharacter* P);
	void KickBall(AFootballerCharacter* P);
	void SaveBall(AFootballerCharacter* Keeper);
	void ResolveChallenge(AFootballerCharacter* Tackler, float FramePart);
	void PokeBall(AFootballerCharacter* Tackler, bool bSlide);
	void BallCameOff(AFootballerCharacter* P);
	bool CallOffside(const AFootballerCharacter* P);

	/** Velocity a CPU player takes their first touch towards: the run they are about to make with it. */
	FVector ChooseFirstTouch(AFootballerCharacter* P) const;

	// Planning the next ones
	void PlanBallPlay();
	void PlanMeeting(AFootballerCharacter* P);
	FBallMeeting FindSave(AFootballerCharacter* Keeper) const;
	bool MayUseHands(const AFootballerCharacter* P) const;
	bool MayTake(const AFootballerCharacter* P, const FBallMeeting& Meeting) const;

	/** A pass meant for them, or a loose ball at their feet, and nobody telling them to run elsewhere. */
	bool IsLeftToReceive(AFootballerCharacter* P) const;

	/** What a CPU player does with a ball at head height. */
	void HeadOnInstinct(AFootballerCharacter* P) const;
};
