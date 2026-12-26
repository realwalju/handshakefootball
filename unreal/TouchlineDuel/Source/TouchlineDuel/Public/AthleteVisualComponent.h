#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include "TouchlineTypes.h"
#include "AthleteVisualComponent.generated.h"

class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class UTextRenderComponent;
class AFootballerCharacter;

/**
 * Jointed humanoid built from engine basic shapes, animated procedurally from the
 * owning AFootballerCharacter's movement and motion state. Purely cosmetic: no collision.
 * Attach to the capsule with an identity relative transform (capsule half height 90, forward +X).
 */
UCLASS(ClassGroup = (Touchline))
class TOUCHLINEDUEL_API UAthleteVisualComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UAthleteVisualComponent();

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** Creates the figure. Nothing exists, and nothing ticks, until this is called. */
	void Build();
	USceneComponent* RightHand() const;

	/** Safe to call before or after BeginPlay. */
	UFUNCTION(BlueprintCallable, Category = "Touchline|Visuals")
	void SetKit(FLinearColor Shirt, FLinearColor Shorts, FLinearColor Skin, FLinearColor Hair, int32 Number, bool bKeeper);

private:
	void ApplyKit();

	UPROPERTY() TObjectPtr<UStaticMesh> Sphere;
	UPROPERTY() TObjectPtr<UStaticMesh> Cylinder;
	UPROPERTY() TObjectPtr<UStaticMesh> Cube;
	UPROPERTY() TObjectPtr<UMaterialInterface> BaseMaterial;

	// Joint pivots (unscaled). Index 0 = left, 1 = right.
	UPROPERTY() TObjectPtr<USceneComponent> BodyPivot;
	UPROPERTY() TObjectPtr<USceneComponent> SpinePivot;
	UPROPERTY() TObjectPtr<USceneComponent> HeadPivot;
	UPROPERTY() TObjectPtr<USceneComponent> ShoulderPivot[2];
	UPROPERTY() TObjectPtr<USceneComponent> ElbowPivot[2];
	UPROPERTY() TObjectPtr<USceneComponent> HipPivot[2];
	UPROPERTY() TObjectPtr<USceneComponent> KneePivot[2];
	UPROPERTY() TObjectPtr<USceneComponent> AnklePivot[2];

	// Meshes grouped by kit colour
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> ShirtParts;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> SockParts;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> ShortsParts;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> SkinParts;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> HairParts;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> BootParts;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> ForearmMesh[2];
	UPROPERTY() TObjectPtr<UStaticMeshComponent> HandMesh[2];

	UPROPERTY() TObjectPtr<UTextRenderComponent> NumberText;

	// Kit
	FLinearColor ShirtColor = FLinearColor(0.8f, 0.2f, 0.15f);
	FLinearColor ShortsColor = FLinearColor(0.9f, 0.9f, 0.9f);
	FLinearColor SkinColor = FLinearColor(0.55f, 0.33f, 0.21f);
	FLinearColor HairColor = FLinearColor(0.05f, 0.03f, 0.02f);
	int32 ShirtNumber = 1;
	bool bIsKeeper = false;

	// Animation state
	float RunPhase = 0.f;
	float IdleTime = 0.f;
	float SmoothedLeanPitch = 0.f;
	float SmoothedLeanRoll = 0.f;
	float SmoothedSpeed = 0.f;
	float KeeperReady = 0.f;
	FVector PreviousVelocity = FVector::ZeroVector;
	FVector PreviousLocation = FVector::ZeroVector;
	float PreviousYaw = 0.f;
	EFootballerMotion TrackedMotion = EFootballerMotion::None;
	float TrackedTimer = 0.f;
	float TrackedDuration = 0.f;
	float DiveSide = 1.f;
};
