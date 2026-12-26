#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TouchlineTypes.h"
#include "BallFlightModel.h"
#include "FootballBall.generated.h"

class USphereComponent;
class UDecalComponent;
class UStaticMeshComponent;
class AFootballerCharacter;

/** The model works in metres; the game world is in centimetres. */
inline FVector BallToWorld(const BallPhysics::Vec& V) { return FVector(V.X, V.Y, V.Z) * 100.0; }
inline BallPhysics::Vec BallFromWorld(const FVector& V) { return { V.X * 0.01, V.Y * 0.01, V.Z * 0.01 }; }

/** A shin, a thigh, a trunk: part of somebody near the ball, as it stands when the tick begins. */
struct FBallObstacle
{
	FVector A, B;
	FVector VelocityA, VelocityB;
	float RadiusCm = 7.f;
	float Bounce = 0.35f;
	AFootballerCharacter* Player = nullptr;
};

/**
 * The match ball. It is always a physical ball, whoever has it: flight, bounces, roll, woodwork, netting,
 * boards and bodies come from BallFlightModel.h, stepped at a fixed rate. Players only ever strike it.
 * The engine's rigid body solver is not involved.
 */
UCLASS()
class TOUCHLINEDUEL_API AFootballBall : public AActor
{
	GENERATED_BODY()

public:
	AFootballBall();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ball|Components")
	TObjectPtr<USphereComponent> CollisionSphere;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Ball|Components")
	TObjectPtr<UStaticMeshComponent> BallMesh;

	/** Whoever has it under control: they were the last to play it and will get to it next. */
	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	TObjectPtr<AFootballerCharacter> OwnerPlayer;

	/** Held by the goalkeeper who owns it, instead of rolling at their feet. */
	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	bool bInHands = false;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	TObjectPtr<AFootballerCharacter> LastTouchPlayer;

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	ETouchlineTeam LastTouchTeam = ETouchlineTeam::Coral;

	/** Nobody can play the ball until this runs out. */
	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	float PickupLockTimer = 0.f;

	/** Seconds since anybody touched it. A player needs a moment to read a new course. */
	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	float SinceTouched = 0.f;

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

	UPROPERTY(BlueprintReadOnly, Category = "Ball|State")
	TSet<int32> OffsideFlaggedPlayerIds;

	/** Puts a player in control. The ball stays where it is; they have to play it from there. */
	UFUNCTION(BlueprintCallable, Category = "Ball")
	void SetPossession(AFootballerCharacter* NewOwner, float LockSeconds = 0.f);

	/** A boot, head or glove sends the ball from where it is. bKeepsControl: it is a touch, not a kick. */
	void Play(AFootballerCharacter* By, const FVector& VelocityCm, const FVector& SpinRadPerSec, bool bKeepsControl);

	void TakeInHands(AFootballerCharacter* Keeper);

	/** Moves the ball on from Elapsed seconds into the tick, off whoever is in its way. Returns the last player it came off. */
	AFootballerCharacter* Advance(float Elapsed, float Seconds, TConstArrayView<FBallObstacle> Obstacles);

	UFUNCTION(BlueprintCallable, Category = "Ball")
	void ReleaseForKick(
		const FVector& LaunchOrigin,
		const FVector& LaunchVelocityCm,
		const FVector& SpinRadPerSec,
		bool bShot,
		bool bFinesse,
		AFootballerCharacter* Kicker,
		float LockSeconds = 0.025f);

	/** Dead ball: puts it down on the turf at this spot. */
	UFUNCTION(BlueprintCallable, Category = "Ball")
	void ResetBallAt(const FVector& Spot);

	UFUNCTION(BlueprintPure, Category = "Ball")
	FVector GetBallVelocity() const;

	UFUNCTION(BlueprintPure, Category = "Ball")
	float GetBallHeightAboveTurf() const;

	/** Position, velocity and spin in the shared model's units, ready for BallPhysics::Forecast. */
	const BallPhysics::State& GetMotion() const { return Motion; }

	/** Where the ball will be and how it will be moving if nobody touches it, up to PathSeconds from now. */
	FVector LocationIn(float Seconds) const;
	FVector VelocityIn(float Seconds) const;
	static constexpr float PathSeconds = 2.4f;

	/** Left alone, it would go in at the end this side attacks (1 or -1). */
	bool IsHeadedForGoal(float AttackSign) const;

	/** It went in through the mouth of a goal and has not come out again. */
	bool IsInNet() const { return Motion.bInNet; }

	/** What the ball met during the last tick (BallPhysics::Event flags) and how hard, in m/s. */
	const BallPhysics::Contact& GetLastContact() const { return LastContact; }

	/** Model settings, including any td.Ball.* console overrides. */
	static const BallPhysics::Tuning& GetTuning();
	static const BallPhysics::Pitch& GetPitch();

	/** How far a rolling ball travels in the given time. */
	static float ComputeRollDistanceCm(float SpeedCm, float DurationSeconds);

private:
	BallPhysics::State Motion;
	BallPhysics::Contact LastContact;

	/** The untouched course from now, one sample every PathStep. Worked out when first asked for. */
	mutable TArray<FVector> PathLocations;
	mutable TArray<FVector> PathVelocities;
	static constexpr float PathStep = 1.f / 60.f;
	void ReadPath(const TArray<FVector>& Samples, float Seconds, FVector& Out) const;

	void FollowHands(float DeltaTime);
	void Place(ETeleportType Jump = ETeleportType::None); // a teleport hides the motion from the renderer

	/** Swaps in the modelled ball, if its assets are present. */
	void SetupVisual();
	void MoveShadow(USceneComponent* Moved, EUpdateTransformFlags Flags, ETeleportType Teleport);

	UPROPERTY(Transient)
	TObjectPtr<UDecalComponent> Shadow;
};
