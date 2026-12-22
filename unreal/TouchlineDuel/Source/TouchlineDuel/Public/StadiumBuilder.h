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

/**
 * Procedurally constructs a full 105x68m broadcast-ready stadium at BeginPlay
 * using only built-in engine primitive meshes and BasicShapeMaterial.
 * Tags itself "TouchlinePitch" so TouchlineGameMode skips its fallback cube turf.
 */
UCLASS()
class TOUCHLINEDUEL_API AStadiumBuilder : public AActor
{
	GENERATED_BODY()

public:
	AStadiumBuilder();

	virtual void BeginPlay() override;

	/** True switches sun/sky lighting to twilight/night with stronger floodlights. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stadium|Lighting")
	bool bNightMatch = false;

	/** Spawns sun, sky atmosphere, skylight, and fog only if missing from the level. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stadium|Lighting")
	bool bAutoSpawnLightingIfMissing = true;

	/** Populates tiered stands with instanced spectators. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stadium|Crowd")
	bool bPopulateCrowd = true;

	/** Kept false by default so South (+Y) Broadcast/Sideline/FullPitch cameras stay unobstructed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stadium|Geometry")
	bool bBuildSouthStand = false;

	/** Deterministic seed for crowd distribution and jersey colors. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Stadium|Crowd")
	int32 RandomSeed = 42;

	/** Builds the stadium geometry and lighting (safe to call once; idempotent). */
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

	void BuildTurfAndStripes();
	void BuildPitchMarkings();
	void BuildGoalsAndNets();
	void BuildCornerFlagsAndDugouts();
	void BuildAdBoards();
	void BuildStandsAndCrowd();
	void BuildFloodlights();
	void SpawnLightingIfMissing();

	void AddLineSegment(const FVector2D& StartCm, const FVector2D& EndCm, float LineWidthCm, float CenterZCm);
	void AddArcMarkings(const FVector2D& CenterCm, float RadiusCm, float StartAngleDeg, float EndAngleDeg, int32 Segments, float LineWidthCm, float CenterZCm);
	void BuildStandSide(const FString& SideName, const FVector& OriginCm, float LengthCm, float FacingYawDeg, int32 NumRows, bool bBuildRoof, FRandomStream& Rng);
	void BuildSingleGoal(float SideSign);
};
