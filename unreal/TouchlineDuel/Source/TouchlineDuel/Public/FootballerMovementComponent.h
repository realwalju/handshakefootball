#pragma once

#include "CoreMinimal.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "FootballerMovementComponent.generated.h"

/** Where the chest points. */
enum class EBodyFacing : uint8
{
	Run,	// where the legs are going
	Open,	// towards LookAt while there is no hurry, otherwise where the legs are going
	Square	// at LookAt, whatever the legs do
};

/** What a player is trying to do with their legs. */
struct FRunIntent
{
	/** Go this way at this speed (cm/s) for as long as it is held. */
	FVector2D Velocity = FVector2D::ZeroVector;

	/** Or run to a spot, no faster than GoalSpeed, and stop on it. */
	bool bToGoal = false;
	FVector2D Goal = FVector2D::ZeroVector;
	float GoalSpeed = 0.f;
	float Urgency = 1.5f;	// how late the slowing down may start, 1/s

	EBodyFacing Facing = EBodyFacing::Run;
	FVector2D LookAt = FVector2D::ZeroVector;

	/** The velocity this asks for in a player who is here, whichever way they face. */
	FVector2D GetAskedVelocity(const FVector2D& Here) const;
};

/** The body doing it. 1 is a fresh, average player without the ball. */
struct FRunBody
{
	float Push = 1.f;	// driving forward
	float Grip = 1.f;	// braking and cutting
	float Turn = 1.f;	// bringing the hips round
};

struct FRunState
{
	FVector2D Position = FVector2D::ZeroVector;
	FVector2D Velocity = FVector2D::ZeroVector;
	float Yaw = 0.f;
	float YawRate = 0.f;
	float Footing = 1.f;	// 1 balanced, 0 on the floor; hits and slides take it away and it comes back
};

/**
 * Running with weight. Velocity chases what is asked for within what a pair of legs can do: a hard push from
 * standing that fades towards top speed, stronger braking, and limited grip sideways, so a fast turn is an arc
 * and a sharp one costs speed. Forecasts step the same code as the movement itself.
 */
UCLASS()
class TOUCHLINEDUEL_API UFootballerMovementComponent : public UCharacterMovementComponent
{
	GENERATED_BODY()

public:
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void CalcVelocity(float DeltaTime, float Friction, bool bFluid, float BrakingDeceleration) override;
	virtual void PhysicsRotation(float DeltaTime) override;
	virtual void StopMovementImmediately() override;

	/** Call every frame. A player nobody drives pulls up. */
	void Run(const FRunIntent& InIntent, const FRunBody& InBody);

	/** The velocity being asked for at this moment, cm/s. */
	FVector2D GetWantedVelocity() const { return WantedVelocity(GetState(), Intent); }

	/** The velocity this frame's own effort leads to, before anybody else is in the way. */
	FVector2D GetNextVelocity(float DeltaTime) const;

	/** A push from another body, felt with this frame's movement. Returns how hard the last moment has been, cm/s. */
	float Shove(const FVector2D& Change);

	/** Knocks a player off balance: 1 takes the legs away completely. */
	void LoseFooting(float Amount) { Footing = FMath::Min(Footing, 1.f - Amount); }

	/** Capsule centre and facing at each time from now, if what is asked for stays the same. */
	void Predict(TConstArrayView<float> Times, TArray<FTransform>& Out) const { Predict(Intent, Times, Out); }

	/** The same, if this velocity were asked for instead. */
	void PredictRun(const FVector2D& AskedCm, TConstArrayView<float> Times, TArray<FTransform>& Out) const;

private:
	FRunIntent Intent;
	FRunBody Body;
	FVector2D Shoved = FVector2D::ZeroVector;
	float Knock = 0.f;		// speed shoved out of this player lately, cm/s
	float YawRate = 0.f;
	float Footing = 1.f;
	bool bDriven = false;

	FRunState GetState() const;
	void Predict(const FRunIntent& Asked, TConstArrayView<float> Times, TArray<FTransform>& Out) const;
	static FVector2D WantedVelocity(const FRunState& State, const FRunIntent& Intent);
	static void StepVelocity(FRunState& State, const FRunIntent& Intent, const FRunBody& Body, float DeltaTime);
	static void StepFacing(FRunState& State, const FRunIntent& Intent, const FRunBody& Body, float DeltaTime);
};
