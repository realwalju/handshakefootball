#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "TouchlineTypes.h"
#include "FootballerCharacter.generated.h"

class UStaticMeshComponent;
class AFootballBall;
class UTeamTacticalCoordinator;
class ATouchlineGameMode;

/**
 * Playable & AI-driven 11v11 footballer character.
 * Uses UCharacterMovementComponent for momentum, stamina-gated sprinting,
 * speed-modulated turn rates, and exposes clean animation/Motion-Matching state.
 */
class UAthleteVisualComponent;

UCLASS()
class TOUCHLINEDUEL_API AFootballerCharacter : public ACharacter
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Footballer|Visuals")
	TObjectPtr<UAthleteVisualComponent> AthleteVisual;

public:
	AFootballerCharacter();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	/** Optional fallback geometry shown only if no SkeletalMesh is assigned yet. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Footballer|Visuals")
	TObjectPtr<UStaticMeshComponent> PlaceholderBodyMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Footballer|Visuals")
	TObjectPtr<UStaticMeshComponent> SelectionRingMesh;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Footballer|Identity")
	int32 PlayerId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Footballer|Identity")
	ETouchlineTeam Team = ETouchlineTeam::Coral;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Footballer|Identity")
	FPlayerAttributes Attributes;

	// --- Athletic & Match State (BlueprintReadOnly for AnimBP / Motion Matching / HUD) ---
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float Stamina = 1.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bExhausted = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bIsSprinting = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bIsJockeying = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bIsSelectedByHuman = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bHasBall = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float ControlSettlingTime = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float ActionCooldown = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float TackleCooldown = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float SkillCooldown = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float DispossessedCooldown = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float PossessionTime = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float KeeperHoldTime = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float ActiveLungeTime = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bSlideLunge = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	EFootballerMotion CurrentMotion = EFootballerMotion::None;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float MotionTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float NormalizedSpeed = 0.f;

	// --- Discipline ---
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Discipline")
	int32 FoulsCommitted = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Discipline")
	int32 YellowCards = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Discipline")
	bool bSentOff = false;

	// --- Tactical AI Scratch ---
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	ETacticalIntent TacticalIntent = ETacticalIntent::Shape;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	FVector TacticalTargetCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float TacticalTargetSpeedCm = 480.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float PlanRefreshTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float CpuDecisionTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float PassAndMoveTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	FVector PassAndMoveTargetCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float ChallengeCommitTimer = 0.f;

	// --- Keeper Dive ---
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Keeper")
	float DiveTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Keeper")
	float DiveDelay = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Keeper")
	float DiveTargetYCm = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	FQueuedFootballAction QueuedAction;

	UFUNCTION(BlueprintCallable, Category = "Footballer|Setup")
	void InitializeIdentity(int32 InPlayerId, ETouchlineTeam InTeam, const FPlayerAttributes& InAttributes);

	UFUNCTION(BlueprintCallable, Category = "Footballer|Setup")
	void ResetForRestart(const FVector& WorldPos, const FVector& FacingDir);

	UFUNCTION(BlueprintCallable, Category = "Footballer|Setup")
	void SetHumanSelectedVisual(bool bSelected);

	/** Apply frame movement & rotation from human or tactical AI input. */
	void DriveLocomotion(
		const FVector2D& WorldMoveDir,
		bool bRequestSprint,
		bool bRequestJockey,
		AFootballBall* Ball,
		bool bIsHuman,
		float DeltaTime);

	/** Execute pass / through / lob / shoot (or queue one-touch during settling). */
	bool TryExecuteKick(
		EKickKind Kind,
		const FVector2D& AimWorldDir,
		float Power,
		bool bFinesseModifier,
		AFootballBall* Ball,
		const TArray<AFootballerCharacter*>& AllPlayers,
		UTeamTacticalCoordinator* Coordinator,
		FMatchStats& InOutStats,
		AFootballerCharacter*& OutSwitchReceiver);

	bool TryBodyFeint(const FVector2D& AimWorldDir, AFootballBall* Ball);

	bool TryTackle(
		bool bSlide,
		const FVector2D& AimWorldDir,
		AFootballBall* Ball,
		const TArray<AFootballerCharacter*>& AllPlayers,
		ATouchlineGameMode* GameMode);

	void TriggerMotion(EFootballerMotion Motion, float DurationSeconds);

	void RefreshTeamVisualColors();
};
