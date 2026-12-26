#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "StadiumBuilder.generated.h"

class UStaticMesh;
class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class USpotLightComponent;
class UTextureRenderTarget2D;

/**
 * Builds the 105x68m pitch and the stadium around it at BeginPlay, from engine shapes and the meshes in
 * /Game/Touchline that Tools/make_stands.py and Tools/make_crowd.py generate.
 * Tags itself "TouchlinePitch" so TouchlineGameMode skips its fallback cube turf.
 */
UCLASS()
class TOUCHLINEDUEL_API AStadiumBuilder : public AActor
{
	GENERATED_BODY()

public:
	AStadiumBuilder();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	/** Populates tiered stands with instanced spectators. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stadium|Crowd")
	bool bPopulateCrowd = true;

	/** Deterministic seed for crowd distribution and jersey colors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stadium|Crowd")
	int32 RandomSeed = 42;

	/** Builds the stadium geometry (safe to call once; idempotent). */
	UFUNCTION(BlueprintCallable, Category = "Stadium")
	void BuildStadium();

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Stadium|Components")
	TObjectPtr<USceneComponent> SceneRoot;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Stadium|Components")
	TObjectPtr<UStaticMeshComponent> PitchCollisionFloor;

private:
	bool bBuilt = false;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> CubeMesh;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> CylinderMesh;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMesh> SphereMesh;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> BasicShapeMaterial;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> CreatedMaterials;

	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UInstancedStaticMeshComponent>> InstancedBuckets;

	void CacheEngineAssets();
	UMaterialInstanceDynamic* GetOrCreateColorMaterial(const FString& Key, const FLinearColor& Color);
	UInstancedStaticMeshComponent* GetOrCreateBucket(const FString& Key, UStaticMesh* Mesh, const FLinearColor& Color, bool bCastShadow = true, bool bEnableCollision = false);

	void AddBoxInstance(const FString& BucketKey, const FLinearColor& Color, const FVector& CenterCm, const FVector& SizeCm, const FRotator& Rotation = FRotator::ZeroRotator, bool bCastShadow = true, bool bEnableCollision = false);
	void AddCylinderInstance(const FString& BucketKey, const FLinearColor& Color, const FVector& CenterCm, float RadiusCm, float HeightCm, const FRotator& Rotation = FRotator::ZeroRotator, bool bCastShadow = true, bool bEnableCollision = false);
	void AddSphereInstance(const FString& BucketKey, const FLinearColor& Color, const FVector& CenterCm, const FVector& ScaleDiameterCm, bool bCastShadow = true);
	void AddSolidBoxComponent(const FName& CompName, const FVector& CenterCm, const FVector& SizeCm, const FLinearColor* OptionalVisualColor, const FString& MaterialKey, bool bHiddenInGame = false);

	void BuildTurf();
	void BuildGoals();
	void BuildCornerFlags();
	void BuildDugouts();
	void BuildAdBoards();
	void BuildStands();
	void BuildSurroundings();
	void BuildSeatsAndCrowd();
	void SeatBenches();
	void BuildFloodlights();

	// Stands and crowd. Everything south of the pitch is hidden while a camera looks out from in or above it.
	UPROPERTY(Transient)
	TArray<TObjectPtr<USceneComponent>> SouthParts;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> CrowdMaterial;

	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> ScreenPicture;

	FString ScreenText;
	bool bSouthVisible = true;

	/** How excited each team's supporters are: 0 dejected, about 0.2 watching, 1 a goal. */
	float Mood[2] = { 0.2f, 0.2f };
	float Cheer[2] = { 0.f, 0.f };	// seconds of celebration left
	float Gasp[2] = { 0.f, 0.f };	// seconds of rising for a chance left
	float Tension = 0.f;
	int32 LastScore[2] = { 0, 0 };

	UStaticMeshComponent* AddStandMesh(const TCHAR* MeshName, const FTransform& Where, bool bSouth);
	UInstancedStaticMeshComponent* AddStandInstances(const TCHAR* MeshName, const TArray<FTransform>& Where, const TArray<float>& Data, int32 DataPerInstance, bool bSouth);
	void UpdateSouthStand();
	void UpdateCrowdMood(float DeltaTime);
	void UpdateScreens();

	UFUNCTION()
	void HandleMatchEvent(FName EventName, FString DetailText);
};
