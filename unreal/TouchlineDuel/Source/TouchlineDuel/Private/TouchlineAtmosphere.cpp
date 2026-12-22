#include "TouchlineAtmosphere.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "TouchlineTypes.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

ATouchlineAtmosphere::ATouchlineAtmosphere()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void ATouchlineAtmosphere::BeginPlay()
{
	Super::BeginPlay();

	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	const FLinearColor Colors[NumBuckets] = {
		FLinearColor(0.07f, 0.17f, 0.03f), FLinearColor(0.95f, 0.97f, 1.f),
		FLinearColor(0.95f, 0.25f, 0.15f), FLinearColor(0.2f, 0.6f, 0.95f),
		FLinearColor(1.f, 0.75f, 0.12f), FLinearColor(0.95f, 0.95f, 0.95f)
	};
	for (int32 i = 0; i < NumBuckets; ++i)
	{
		UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(this);
		C->SetupAttachment(RootComponent);
		C->SetStaticMesh(Cube);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(false);
		if (UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(Base, this))
		{
			MID->SetVectorParameterValue(TEXT("Color"), Colors[i]);
			C->SetMaterial(0, MID);
		}
		C->RegisterComponent();
		Buckets.Add(C);
	}

	// Spectator materials created by the stadium builder.
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		TArray<UInstancedStaticMeshComponent*> Meshes;
		It->GetComponents(Meshes);
		for (UInstancedStaticMeshComponent* Mesh : Meshes)
		{
			const FString Name = Mesh->GetName();
			if (Name.StartsWith(TEXT("ISMC_Crowd")) || Name.StartsWith(TEXT("ISMC_Head")))
			{
				if (UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(Mesh->GetMaterial(0)))
				{
					CrowdMaterials.Add(MID);
				}
			}
		}
	}

	if (!TActorIterator<AVolumetricCloud>(GetWorld()))
	{
		if (AVolumetricCloud* Cloud = GetWorld()->SpawnActor<AVolumetricCloud>())
		{
			UVolumetricCloudComponent* Comp = Cloud->FindComponentByClass<UVolumetricCloudComponent>();
			UMaterialInterface* Mat = LoadObject<UMaterialInterface>(nullptr,
				TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"));
			if (Comp && Mat)
			{
				Comp->SetMaterial(Mat);
			}
		}
	}

	ApplyPreset();
}

void ATouchlineAtmosphere::ApplyPreset()
{
	UWorld* World = GetWorld();
	const bool bDay = Preset == 0;
	const bool bNight = Preset == 2;

	for (TActorIterator<ADirectionalLight> It(World); It; ++It)
	{
		if (UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(It->GetLightComponent()))
		{
			It->SetActorRotation(FRotator(bDay ? -46.f : (bNight ? -40.f : -17.f), bDay ? -35.f : -52.f, 0.f));
			Sun->SetIntensity(bDay ? 5.0f : (bNight ? 0.3f : 5.5f));
			Sun->SetLightColor(bDay ? FLinearColor(1.f, 0.95f, 0.86f)
				: (bNight ? FLinearColor(0.5f, 0.64f, 0.95f) : FLinearColor(1.f, 0.67f, 0.4f)));
		}
	}
	for (TActorIterator<ASkyLight> It(World); It; ++It)
	{
		It->GetLightComponent()->SetIntensity(bNight ? 0.6f : 1.1f);
		It->GetLightComponent()->RecaptureSky();
	}
	for (TActorIterator<AExponentialHeightFog> It(World); It; ++It)
	{
		UExponentialHeightFogComponent* Fog = It->GetComponent();
		Fog->SetFogDensity(bDay ? 0.002f : (bNight ? 0.006f : 0.005f));
		Fog->SetFogInscatteringColor(bDay ? FLinearColor(0.45f, 0.62f, 0.85f)
			: (bNight ? FLinearColor(0.05f, 0.08f, 0.15f) : FLinearColor(0.7f, 0.42f, 0.28f)));
		Fog->SetVolumetricFog(!bDay);
	}
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		TArray<USpotLightComponent*> Spots;
		It->GetComponents(Spots);
		for (USpotLightComponent* Spot : Spots)
		{
			Spot->SetIntensity(bDay ? 4500.f : (bNight ? 60000.f : 16000.f));
		}
	}
}

void ATouchlineAtmosphere::Emit(int32 Bucket, const FVector& Pos, const FVector& Vel, const FVector& Scale, float Life, float Gravity, float Drag)
{
	if (Bits.Num() >= 1400) return;
	FBit B;
	B.Bucket = Bucket;
	B.Pos = Pos;
	B.Vel = Vel;
	B.Scale = Scale;
	B.Life = B.MaxLife = Life;
	B.Gravity = Gravity;
	B.Drag = Drag;
	B.Rot = FRotator(FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f), FMath::FRandRange(0.f, 360.f));
	B.Spin = Bucket == Trail ? FRotator::ZeroRotator
		: FRotator(FMath::FRandRange(-500.f, 500.f), FMath::FRandRange(-500.f, 500.f), 0.f);
	Bits.Add(B);
}

void ATouchlineAtmosphere::KickUpTurf(const FVector& At, const FVector& Direction, int32 Count)
{
	for (int32 i = 0; i < Count; ++i)
	{
		const FVector Vel = Direction * FMath::FRandRange(60.f, 260.f)
			+ FVector(FMath::FRandRange(-90.f, 90.f), FMath::FRandRange(-90.f, 90.f), FMath::FRandRange(120.f, 330.f));
		Emit(Grass, FVector(At.X, At.Y, 4.f), Vel, FVector(0.07f, 0.025f, 0.012f), FMath::FRandRange(0.35f, 0.7f), 980.f, 0.5f);
	}
}

void ATouchlineAtmosphere::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (DeltaTime <= 0.f) return;

	UWorld* World = GetWorld();
	if (APlayerController* PC = World->GetFirstPlayerController())
	{
		// Auto exposure would lift the night scene back to daylight, so bias the active camera per preset.
		if (AActor* View = PC->GetViewTarget())
		{
			if (UCameraComponent* Camera = View->FindComponentByClass<UCameraComponent>())
			{
				Camera->PostProcessSettings.bOverride_AutoExposureBias = true;
				Camera->PostProcessSettings.AutoExposureBias = Preset == 2 ? -2.0f : (Preset == 1 ? -0.7f : -0.55f);
			}
		}

		if (PC->WasInputKeyJustPressed(EKeys::N))
		{
			Preset = (Preset + 1) % 3;
			ApplyPreset();
		}
	}

	ATouchlineGameMode* Mode = World->GetAuthGameMode<ATouchlineGameMode>();
	if (!Mode) return;

	if (const AFootballBall* Ball = Mode->GetBall())
	{
		const FVector Pos = Ball->GetActorLocation();
		const FVector Vel = bHasLastBall ? (Pos - LastBall) / DeltaTime : FVector::ZeroVector;
		const float Speed = Vel.Size();
		if (Speed < 6000.f) // larger jumps are kickoff / set piece teleports
		{
			if ((Vel - LastVel).Size() > 700.f && Speed > 800.f && Pos.Z < 45.f)
			{
				KickUpTurf(Pos, -Vel.GetSafeNormal2D(), 14);
			}
			if (Speed > 1700.f)
			{
				for (int32 i = 0; i < 3; ++i)
				{
					Emit(Trail, FMath::Lerp(LastBall, Pos, i / 3.f), FVector::ZeroVector, FVector(0.11f), 0.16f, 0.f, 0.f);
				}
			}
			LastVel = Vel;
		}
		LastBall = Pos;
		bHasLastBall = true;
	}

	SlideTimer -= DeltaTime;
	if (SlideTimer <= 0.f)
	{
		SlideTimer = 0.04f;
		for (TActorIterator<AFootballerCharacter> It(World); It; ++It)
		{
			if (It->bSlideLunge)
			{
				KickUpTurf(It->GetActorLocation(), It->GetActorForwardVector(), 4);
			}
		}
	}

	const int32 Coral = Mode->GetTeamScore(ETouchlineTeam::Coral);
	const int32 Sky = Mode->GetTeamScore(ETouchlineTeam::Sky);
	if (Coral > LastCoral || Sky > LastSky)
	{
		// Coral attacks +X.
		const float GoalX = Coral > LastCoral ? TouchlinePitch::HalfLengthCm : -TouchlinePitch::HalfLengthCm;
		const int32 TeamBucket = Coral > LastCoral ? Confetti : Confetti + 1;
		Excite = 1.f;
		for (int32 i = 0; i < 900; ++i)
		{
			const int32 Bucket = i % 2 == 0 ? TeamBucket : (i % 4 == 1 ? Confetti + 2 : Confetti + 3);
			const FVector From(GoalX + FMath::FRandRange(-500.f, 500.f), FMath::FRandRange(-1400.f, 1400.f), FMath::FRandRange(250.f, 900.f));
			const FVector Vel(FMath::FRandRange(-260.f, 260.f), FMath::FRandRange(-260.f, 260.f), FMath::FRandRange(0.f, 500.f));
			Emit(Bucket, From, Vel, FVector(0.14f, 0.09f, 0.006f), FMath::FRandRange(3.f, 5.5f), 260.f, 1.4f);
		}
	}
	LastCoral = Coral;
	LastSky = Sky;

	Excite = FMath::Max(0.f, Excite - DeltaTime / 7.f);
	for (UMaterialInstanceDynamic* MID : CrowdMaterials)
	{
		MID->SetScalarParameterValue(TEXT("Excite"), Excite);
	}

	TArray<FTransform> Out[NumBuckets];
	for (int32 i = Bits.Num() - 1; i >= 0; --i)
	{
		FBit& B = Bits[i];
		B.Life -= DeltaTime;
		if (B.Life <= 0.f)
		{
			Bits.RemoveAtSwap(i);
			continue;
		}
		B.Vel.Z -= B.Gravity * DeltaTime;
		B.Vel *= FMath::Max(0.f, 1.f - B.Drag * DeltaTime);
		B.Pos += B.Vel * DeltaTime;
		if (B.Pos.Z < 2.f)
		{
			B.Pos.Z = 2.f;
			B.Vel = FVector::ZeroVector;
			B.Spin = FRotator::ZeroRotator;
		}
		B.Rot += B.Spin * DeltaTime;
		const float Shrink = B.Bucket == Trail ? B.Life / B.MaxLife : 1.f;
		Out[B.Bucket].Add(FTransform(B.Rot, B.Pos, B.Scale * Shrink));
	}
	for (int32 i = 0; i < Buckets.Num(); ++i)
	{
		Buckets[i]->ClearInstances();
		if (Out[i].Num() > 0)
		{
			Buckets[i]->AddInstances(Out[i], false, true);
		}
	}
}
