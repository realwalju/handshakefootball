#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MatchDirector.h"
#include "TouchlineTypes.h"
#include "BroadcastCameraActor.generated.h"

class UCameraComponent;
class AFootballBall;
class AFootballerCharacter;

/**
 * Two critically damped springs in a row: follows a target that may jump without a jerk, and settles
 * without swinging past it. Follows a steadily moving target 4 / Rate seconds late.
 */
template <typename T>
struct TCameraSpring
{
	T Value = T(0.f);

	void Snap(const T& Target)
	{
		Value = Middle = Target;
		Speed = MiddleSpeed = T(0.f);
	}

	void Step(const T& Target, float Rate, float DeltaTime)
	{
		Chase(Middle, MiddleSpeed, Target, Rate, DeltaTime);
		Chase(Value, Speed, Middle, Rate, DeltaTime);
	}

private:
	T Middle = T(0.f);
	T Speed = T(0.f);
	T MiddleSpeed = T(0.f);

	static void Chase(T& X, T& V, const T& Target, float Rate, float DeltaTime)
	{
		const float Decay = FMath::Exp(-Rate * DeltaTime);
		const T Gap = X - Target;
		const T Push = (V + Gap * Rate) * DeltaTime;
		X = Target + (Gap + Push) * Decay;
		V = (V - Push * Rate) * Decay;
	}
};

/**
 * The main camera, worked by an operator on a gantry over the near touchline: looks ahead of play, leaves
 * room in the direction of attack and zooms with the situation. Shared by everybody on this machine.
 */
UCLASS()
class TOUCHLINEDUEL_API ABroadcastCameraActor : public AActor
{
	GENERATED_BODY()

public:
	ABroadcastCameraActor();

	virtual void Tick(float DeltaTime) override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Camera")
	TObjectPtr<UCameraComponent> CameraComponent;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|Framing")
	ECameraViewMode CameraMode = ECameraViewMode::Broadcast;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|Framing")
	float FullPitchFov = 54.f;

	UPROPERTY(BlueprintReadWrite, Category = "Camera|Targets")
	TObjectPtr<AFootballBall> TrackedBall;

	UPROPERTY(BlueprintReadWrite, Category = "Camera|Targets")
	TObjectPtr<AFootballerCharacter> PrimaryTrackedPlayer;

	UPROPERTY(BlueprintReadWrite, Category = "Camera|Targets")
	TObjectPtr<AFootballerCharacter> SecondaryTrackedPlayer;

	UFUNCTION(BlueprintCallable, Category = "Camera")
	void CycleCameraMode();

	UFUNCTION(BlueprintCallable, Category = "Camera")
	void SnapToTargets();

	/** Shows what the operator sees at once, for a change of camera while the game is paused. */
	void ShowNow();

	bool IsShowingPenalty() const { return PenaltyHold > 0.f && Director.IsLive(); }

	/** Pictures that interrupt the main one: before kick-off, after a goal, behind the menu. */
	FMatchDirector Director;

private:
	TCameraSpring<FVector> Focus;		// point on the turf in the middle of the picture
	TCameraSpring<float> Room;			// how far the picture is pushed towards the goal under attack
	TCameraSpring<float> PlayerSize;	// height of a player at the focus, as a share of the picture's height
	TCameraSpring<float> Lift;			// extra height of the aim, to keep a high ball in view
	FVector LastSubject = FVector::ZeroVector;
	float Clock = 0.f;
	float Knock = 0.f;					// size of the last jolt, dying away
	float SinceKnock = 0.f;
	bool bInitialized = false;
	float PenaltyHold = 0.f;			// how much longer the penalty stays in the picture
	float PenaltySide = 1.f;			// the end it is taken at

	/** From behind the taker, with the whole goal in the picture. */
	FCameraView GetPenaltyView() const;

	/** Moves the operator's hands on by one frame, or starts afresh. True if it is a new picture. */
	bool Operate(float DeltaTime, bool bSnap);
	FCameraView GetOperatorView() const;
	void Show(const FCameraView& View, bool bCut);
	bool IsHuman(const AFootballerCharacter* Player) const;
};
