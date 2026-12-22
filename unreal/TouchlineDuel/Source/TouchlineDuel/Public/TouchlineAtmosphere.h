#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "TouchlineAtmosphere.generated.h"

class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;

/** Time of day (N cycles day / evening / night), clouds, and match effects. */
UCLASS()
class TOUCHLINEDUEL_API ATouchlineAtmosphere : public AActor
{
	GENERATED_BODY()

public:
	ATouchlineAtmosphere();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

private:
	struct FBit
	{
		FVector Pos, Vel, Scale;
		FRotator Rot, Spin;
		float Life = 0.f, MaxLife = 1.f, Gravity = 980.f, Drag = 0.f;
		int32 Bucket = 0;
	};

	enum { Grass = 0, Trail = 1, Confetti = 2, NumBuckets = 6 };

	UPROPERTY(Transient) TArray<TObjectPtr<UInstancedStaticMeshComponent>> Buckets;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> CrowdMaterials;

	TArray<FBit> Bits;
	int32 Preset = 1;
	int32 LastCoral = 0;
	int32 LastSky = 0;
	float Excite = 0.f;
	float SlideTimer = 0.f;
	FVector LastBall = FVector::ZeroVector;
	FVector LastVel = FVector::ZeroVector;
	bool bHasLastBall = false;

	void ApplyPreset();
	void Emit(int32 Bucket, const FVector& Pos, const FVector& Vel, const FVector& Scale, float Life, float Gravity, float Drag);
	void KickUpTurf(const FVector& At, const FVector& Direction, int32 Count);
};
