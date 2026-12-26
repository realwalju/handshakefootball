#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TouchlineAtmosphere.generated.h"

class UDirectionalLightComponent;
class UExponentialHeightFogComponent;
class UInstancedStaticMeshComponent;
class UMaterialBillboardComponent;
class UMaterialInstanceDynamic;
class UPostProcessComponent;
class USkyAtmosphereComponent;
class USkyLightComponent;
class USpotLightComponent;
class UVolumetricCloudComponent;

/** Where the four floodlight masts stand. The stadium builds the masts, the atmosphere lights them. */
namespace TouchlineFloodlights
{
	constexpr float MastX = 6850.f;
	constexpr float MastY = 4850.f;
	constexpr float HeadZ = 4800.f;
	constexpr int32 LampRows = 6;
	constexpr int32 LampColumns = 8;
	constexpr float LampSpacingCm = 118.f;

	/** Centre of a lamp bank, X pointing into the near half of the pitch. */
	inline FTransform Head(float SideX, float SideY)
	{
		const FVector At(SideX * MastX, SideY * MastY, HeadZ);
		const FVector Aim(SideX * 1200.f, SideY * 800.f, 0.f);
		return FTransform((Aim - At).Rotation(), At);
	}
}

/**
 * Time of day (N cycles day / dusk / night) and match effects. The sun, sky, floodlights, haze, exposure
 * and colour grade all live here, so nothing else needs to touch them.
 */
UCLASS()
class TOUCHLINEDUEL_API ATouchlineAtmosphere : public AActor
{
	GENERATED_BODY()

public:
	ATouchlineAtmosphere();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	/** 0 day, 1 dusk, 2 night. No effect when the preset is already active. */
	void SetPreset(int32 NewPreset);
	int32 GetPreset() const { return Preset; }

private:
	UPROPERTY() TObjectPtr<UDirectionalLightComponent> Sun;
	UPROPERTY() TObjectPtr<USkyAtmosphereComponent> Air;
	UPROPERTY() TObjectPtr<USkyLightComponent> SkyLight;
	UPROPERTY() TObjectPtr<UVolumetricCloudComponent> Clouds;
	UPROPERTY() TObjectPtr<UExponentialHeightFogComponent> Haze;
	UPROPERTY() TObjectPtr<UPostProcessComponent> Lens;
	UPROPERTY() TArray<TObjectPtr<USpotLightComponent>> Floodlights;
	UPROPERTY() TArray<TObjectPtr<USpotLightComponent>> FillLights;
	UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> Lamps;
	UPROPERTY() TArray<TObjectPtr<UMaterialBillboardComponent>> Glares;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> LampMaterial;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> GlareMaterial;

	int32 Preset = 2;
	FVector LastEye = FVector::ZeroVector;
	bool bCloseUp = false;

	void BuildLamps();
	void ShapeBeams();
	void ApplyPreset();
	void FocusLens(float DeltaTime);

	/** Darkness on the turf close to each player's boots and body, one card for each. */
	UPROPERTY(Transient) TObjectPtr<UInstancedStaticMeshComponent> GroundShade;
	void BuildGroundShade();
	void ShadeGround();

	// --- Match effects, in TouchlineMatchEffects.cpp ---
	enum EBitKind { Blade, Soil, PaperCoral, PaperSky, PaperWhite, Puff, NumBitKinds };

	struct FBit
	{
		FVector Pos, Vel, Size;
		FRotator Rot, Spin;
		float Age = 0.f, Life = 1.f;
		float Growth = 0.f;		// cm/s, puffs only
		float Opacity = 0.f;	// puffs only
		float Drops = 0.f;		// 1 for water, 0 for breath
	};

	/** One pool of instances for each kind. */
	UPROPERTY(Transient) TArray<TObjectPtr<UInstancedStaticMeshComponent>> BitMeshes;

	TArray<FBit> Bits[NumBitKinds];
	int32 NumShown[NumBitKinds] = {};
	FVector LastHit = FVector::ZeroVector;
	FVector LastBallVel = FVector::ZeroVector;
	float SlideTimer = 0.f;
	int32 LastCoral = 0;
	int32 LastSky = 0;
	bool bColdAir = true;

	void BuildBits();
	FBit* Emit(EBitKind Kind, const FVector& Pos, const FVector& Vel, const FVector& Size, float Life);
	void KickUpTurf(const FVector& At, const FVector& Along, float Strength);
	void Splash(const FVector& At, const FVector& Vel, float Size, float Opacity, float Life);
	void StepPlay(float DeltaTime);
	void ThrowPaper();
	void StepBits(EBitKind Kind, float DeltaTime);
};
