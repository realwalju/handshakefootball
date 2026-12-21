#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TouchlineTypes.h"
#include "BroadcastCameraActor.generated.h"

class UCameraComponent;
class AFootballBall;
class AFootballerCharacter;

/**
 * Shared stadium broadcast camera for both single-player and local 2P couch co-op.
 * Tracks a weighted midpoint between the ball and active controlled player,
 * pulls back smoothly when they separate, and adds velocity look-ahead.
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
	float BroadcastFov = 32.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Camera|Framing")
	float FullPitchFov = 43.f;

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

private:
	FVector SmoothedFocus = FVector::ZeroVector;
	FVector SmoothedLookAhead = FVector::ZeroVector;
	float SmoothedDistanceCm = 3800.f;
	bool bInitialized = false;

	void UpdateCameraTransform(float DeltaTime, bool bSnap);
};
