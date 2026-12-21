#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TouchlineTypes.h"
#include "FootballBall.generated.h"

class USphereComponent;
class UStaticMeshComponent;
class AFootballerCharacter;

/**
 * Physics-driven football actor using Chaos rigid body simulation in free flight
 * (Magnus spin curve, aerodynamic drag, turf restitution & rolling friction) and
 * smooth foot-tethered carry while a player has possession.
 */
UCLASS()
class TOUCHLINEDUEL_API AFootballBall : public AActor
{
	GENERATED_BODY()

public:
	AFootballBall();

	virtual void Tick(float DeltaTime) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ball|Components")
	TObjectPtr<USphereComponent> CollisionSphere;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ball|Components")
	TObjectPtr<UStaticMeshComponent> BallMesh;

	/** Magnus lateral curve coefficient (applied orthogonal to velocity & spin Z-axis). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ball|Physics")
	float MagnusStrength = 0.72f;

	/** Exponential aerodynamic drag rate (1/s) while airborne. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ball|Physics")
	float AirDragRate = 0.12f;

	/** Ground rolling resistance damping multiplier when on turf. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ball|Physics")
	float GroundRollingDrag = 0.48f;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	TObjectPtr<AFootballerCharacter> OwnerPlayer;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	TObjectPtr<AFootballerCharacter> LastTouchPlayer;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	ETouchlineTeam LastTouchTeam = ETouchlineTeam::Coral;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	float PickupLockTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	bool bIsActiveShot = false;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	bool bIsFinesseShot = false;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	bool bDirectRestart = false;

	/** Active pass tracking metadata for receiver switching & intercept scoring. */
	UPROPERTY(BlueprintReadOnly, Category = "Ball|Pass")
	bool bHasActivePass = false;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|Pass")
	ETouchlineTeam PassTeam = ETouchlineTeam::Coral;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|Pass")
	TObjectPtr<AFootballerCharacter> IntendedReceiver;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|Pass")
	FVector PassTargetLocation = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|Pass")
	bool bPassIsThrough = false;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|Pass")
	bool bPassIsLob = false;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|Pass")
	float PassWindowTimer = 0.f;

	/** Spin scalar (rad/s equivalent around vertical Z axis) for curve & visual roll. */
	UPROPERTY(BlueprintReadOnly, Category = "Ball|Physics")
	float SpinRate = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	TSet<int32> OffsideFlaggedPlayerIds;

	UFUNCTION(BlueprintCallable, Category = "Ball")
	void SetPossession(AFootballerCharacter* NewOwner, float LockSeconds = 0.07f);

	UFUNCTION(BlueprintCallable, Category = "Ball")
	void ReleaseForKick(
		const FVector& LaunchOrigin,
		const FVector& LaunchVelocityCm,
		float CurlSpin,
		bool bShot,
		bool bFinesse,
		AFootballerCharacter* Kicker,
		float LockSeconds = 0.025f);

	UFUNCTION(BlueprintCallable, Category = "Ball")
	void ResetBallAt(const FVector& WorldLocation);

	UFUNCTION(BlueprintPure, Category = "Ball")
	FVector GetBallVelocity() const;

	UFUNCTION(BlueprintPure, Category = "Ball")
	float GetBallHeightAboveTurf() const;

	/** Compute ground roll distance using engine.js exponential drag model (in cm). */
	static float ComputeRollDistanceCm(float SpeedCm, float DurationSeconds);

	/** Inverse solver for launch ground speed to cover DistanceCm in DurationSeconds. */
	static float ComputeRequiredRollSpeedCm(float DistanceCm, float DurationSeconds);

	/** Solve curved shot launch velocity aiming into goal target. */
	static FVector SolveShotLaunchVelocity(
		const FVector& Origin,
		const FVector& GoalTarget,
		float DesiredSpeedCm,
		float CurlSpin,
		float TargetHeightCm);

private:
	float DribbleTouchPhase = 0.f;
	FVector TetherVelocity = FVector::ZeroVector;

	void UpdatePossessedDribble(float DeltaTime);
	void UpdateFreeFlightForces(float DeltaTime);
};
