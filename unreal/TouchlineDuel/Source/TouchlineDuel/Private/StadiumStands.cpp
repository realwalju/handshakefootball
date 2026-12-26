// Perimeter boards, the bowl, its big screens and what lies beyond.
#include "StadiumBuilder.h"
#include "StadiumLayout.h"
#include "TouchlineGameMode.h"
#include "TouchlineTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetRenderingLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"

using namespace StadiumLayout;

static TAutoConsoleVariable<float> CVarHouseLight(TEXT("td.Stand.HouseLight"), 1250.f, TEXT("Lamps under the roofs that light the supporters, candela each"));

void AStadiumBuilder::BuildAdBoards()
{
	constexpr float Thick = 24.f;
	constexpr float CenterX = TouchlinePitch::BoardXCm + Thick * 0.5f;
	constexpr float CenterY = TouchlinePitch::BoardYCm + Thick * 0.5f;
	constexpr float Height = TouchlinePitch::BoardHeightCm;
	constexpr int32 PanelsLong = 10, PanelsShort = 7;
	constexpr float PanelLong = CenterX * 2.f / PanelsLong, PanelShort = CenterY * 2.f / PanelsShort;

	for (const float Side : { -1.f, 1.f })
	{
		for (int32 i = 0; i < PanelsLong; ++i)
		{
			AddBoxInstance(TEXT("LedBoard"), FLinearColor::Black, FVector(-CenterX + PanelLong * (i + 0.5f), Side * CenterY, Height * 0.5f), FVector(PanelLong, Thick, Height), FRotator::ZeroRotator, true, true);
		}
		for (int32 i = 0; i < PanelsShort; ++i)
		{
			AddBoxInstance(TEXT("LedBoard"), FLinearColor::Black, FVector(Side * CenterX, -CenterY + PanelShort * (i + 0.5f), Height * 0.5f), FVector(Thick, PanelShort, Height), FRotator::ZeroRotator, true, true);
		}
	}
	InstancedBuckets[TEXT("LedBoard")]->SetEmissiveLightSource(true); // so that Lumen lights the grass in front of them
}

UStaticMeshComponent* AStadiumBuilder::AddStandMesh(const TCHAR* MeshName, const FTransform& Where, bool bSouth)
{
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Touchline/%s.%s"), MeshName, MeshName));
	if (!Mesh) return nullptr;
	UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
	Comp->SetupAttachment(SceneRoot);
	Comp->SetStaticMesh(Mesh);
	Comp->SetRelativeTransform(Where);
	Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	if (bSouth)
	{
		// The light on the pitch must not change when the stand is hidden.
		Comp->SetCastHiddenShadow(true);
		Comp->SetAffectIndirectLightingWhileHidden(true);
		SouthParts.Add(Comp);
	}
	Comp->RegisterComponent();
	return Comp;
}

UInstancedStaticMeshComponent* AStadiumBuilder::AddStandInstances(const TCHAR* MeshName, const TArray<FTransform>& Where, const TArray<float>& Data, int32 DataPerInstance, bool bSouth)
{
	UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/Touchline/%s.%s"), MeshName, MeshName));
	if (!Mesh || Where.IsEmpty()) return nullptr;
	UInstancedStaticMeshComponent* Comp = NewObject<UInstancedStaticMeshComponent>(this);
	Comp->SetupAttachment(SceneRoot);
	Comp->SetStaticMesh(Mesh);
	Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	// Tens of thousands of small things: their shade is painted in, and rays only need the steps beneath them.
	Comp->SetCastShadow(false);
	Comp->SetVisibleInRayTracing(false);
	Comp->SetAffectDynamicIndirectLighting(false);
	Comp->SetAffectDistanceFieldLighting(false);
	Comp->NumCustomDataFloats = DataPerInstance;
	Comp->AddInstances(Where, false);
	if (DataPerInstance > 0) Comp->PerInstanceSMCustomData = Data;
	if (bSouth) SouthParts.Add(Comp);
	Comp->RegisterComponent();
	return Comp;
}

void AStadiumBuilder::BuildStands()
{
	// The meshes are modelled as the north stand, and as the north-east corner.
	AddStandMesh(TEXT("SM_StandLong"), FTransform(FRotator::ZeroRotator, FVector(0.f, -FrontY, 0.f)), false);
	AddStandMesh(TEXT("SM_StandLong"), FTransform(FRotator(0.f, 180.f, 0.f), FVector(0.f, FrontY, 0.f)), true);
	AddStandMesh(TEXT("SM_StandShort"), FTransform(FRotator(0.f, 90.f, 0.f), FVector(FrontX, 0.f, 0.f)), false);
	AddStandMesh(TEXT("SM_StandShort"), FTransform(FRotator(0.f, -90.f, 0.f), FVector(-FrontX, 0.f, 0.f)), false);
	for (const float SX : { -1.f, 1.f })
	{
		for (const float SY : { -1.f, 1.f })
		{
			AddStandMesh(TEXT("SM_StandCorner"), FTransform(FQuat::Identity, FVector(SX * (FrontX - CornerRadius), SY * (FrontY - CornerRadius), 0.f), FVector(SX, -SY, 1.f)), SY > 0.f);
		}
	}

	// The lamps under each roof as a few broad ones that skip shadows. Daylight drowns them.
	auto LightTiers = [this](const FTransform& Stand, float Half, int32 Count, bool bSouth)
	{
		for (int32 i = 0; i < Count; ++i)
		{
			URectLightComponent* Light = NewObject<URectLightComponent>(this);
			Light->SetupAttachment(SceneRoot);
			const FVector From(Half * (2.f * (i + 0.5f) / Count - 1.f), -900.f, 2700.f);
			Light->SetRelativeTransform(FTransform(FVector(0.f, -0.35f, -1.f).Rotation(), From) * Stand);
			Light->SetIntensityUnits(ELightUnits::Candelas);
			Light->SetIntensity(CVarHouseLight.GetValueOnGameThread());
			Light->SetLightColor(FLinearColor(1.f, 0.93f, 0.84f));
			Light->SetSourceWidth(1600.f);
			Light->SetSourceHeight(200.f);
			Light->SetAttenuationRadius(3600.f);
			Light->SetCastShadows(false);
			Light->SetAffectGlobalIllumination(false);
			if (bSouth) SouthParts.Add(Light);
			Light->RegisterComponent();
		}
	};
	LightTiers(FTransform(FRotator::ZeroRotator, FVector(0.f, -FrontY, 0.f)), FrontX - CornerRadius, 5, false);
	LightTiers(FTransform(FRotator(0.f, 180.f, 0.f), FVector(0.f, FrontY, 0.f)), FrontX - CornerRadius, 5, true);
	LightTiers(FTransform(FRotator(0.f, 90.f, 0.f), FVector(FrontX, 0.f, 0.f)), FrontY - CornerRadius, 4, false);
	LightTiers(FTransform(FRotator(0.f, -90.f, 0.f), FVector(-FrontX, 0.f, 0.f)), FrontY - CornerRadius, 4, false);

	// Players' tunnel, opposite the main camera.
	const FLinearColor Coral(0.62f, 0.075f, 0.045f), Sky(0.10f, 0.36f, 0.66f);
	const float TunnelY = -FrontY + 130.f;
	AddBoxInstance(TEXT("TunnelMouth"), FLinearColor(0.01f, 0.01f, 0.012f), FVector(0.f, -FrontY + 14.f, 120.f), FVector(300.f, 4.f, 240.f));
	for (const float Side : { -1.f, 1.f })
	{
		const TCHAR* Bucket = Side < 0.f ? TEXT("TunnelCoral") : TEXT("TunnelSky");
		const FLinearColor& Color = Side < 0.f ? Coral : Sky;
		AddBoxInstance(Bucket, Color, FVector(Side * 160.f, TunnelY, 125.f), FVector(20.f, 230.f, 250.f));
		AddBoxInstance(Bucket, Color, FVector(Side * 85.f, TunnelY, 260.f), FVector(170.f, 230.f, 20.f));
	}

	// Score and clock on the edge of both end roofs.
	ScreenPicture = UKismetRenderingLibrary::CreateRenderTarget2D(this, 896, 504, RTF_RGBA8_SRGB, FLinearColor::Black);
	for (const float Side : { -1.f, 1.f })
	{
		UStaticMeshComponent* Screen = AddStandMesh(TEXT("SM_Screen"), FTransform(FRotator(0.f, Side * 90.f, 0.f), FVector(Side * (FrontX + RoofFrontBack - 40.f), 0.f, RoofFrontZ + 170.f)), false);
		if (UMaterialInstanceDynamic* Material = Screen ? Screen->CreateDynamicMaterialInstance(0) : nullptr)
		{
			Material->SetTextureParameterValue(TEXT("Picture"), ScreenPicture);
		}
	}
}

void AStadiumBuilder::BuildSurroundings()
{
	AddBoxInstance(TEXT("StandPlaza"), FLinearColor(0.07f, 0.07f, 0.07f), FVector(0.f, 0.f, -45.f), FVector(140000.f, 140000.f, 20.f), FRotator::ZeroRotator, false, false);
	AddStandMesh(TEXT("SM_City"), FTransform::Identity, false);

	FRandomStream Rng(RandomSeed);
	TArray<FTransform> Trees;
	for (int32 i = 0; i < 300; ++i)
	{
		const float Angle = 2.f * PI * (i + Rng.FRand()) / 300.f;
		const float Radius = Rng.FRandRange(15000.f, 21000.f);
		Trees.Emplace(FRotator(0.f, Rng.FRandRange(0.f, 360.f), 0.f), FVector(Radius * FMath::Cos(Angle), Radius * FMath::Sin(Angle), -35.f), FVector(Rng.FRandRange(0.7f, 1.05f)));
	}
	AddStandInstances(TEXT("SM_Tree"), Trees, {}, 0, false);
}

void AStadiumBuilder::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UpdateSouthStand();
	UpdateCrowdMood(DeltaTime);
	UpdateScreens();
}

void AStadiumBuilder::UpdateSouthStand()
{
	const APlayerCameraManager* Camera = UGameplayStatics::GetPlayerCameraManager(this, 0);
	if (!Camera) return;
	const bool bInTheWay = Camera->GetCameraLocation().Y > TouchlinePitch::BoardYCm - 400.f && Camera->GetCameraRotation().Vector().Y < 0.f;
	if (bSouthVisible != bInTheWay) return;
	bSouthVisible = !bInTheWay;
	for (USceneComponent* Part : SouthParts)
	{
		Part->SetVisibility(bSouthVisible);
	}
}

void AStadiumBuilder::UpdateScreens()
{
	const ATouchlineGameMode* Match = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!Match || !ScreenPicture) return;

	const int32 Seconds = FMath::CeilToInt(FMath::Max(0.f, Match->RemainingClockSeconds));
	const FString Clock = FString::Printf(TEXT("%d:%02d"), Seconds / 60, Seconds % 60);
	const FString Score = FString::Printf(TEXT("%d - %d"), Match->CoralScore, Match->SkyScore);
	const bool bGoal = Match->Phase == EMatchPhase::Goal;
	const FString Text = Clock + Score + (bGoal ? TEXT("!") : TEXT(""));
	if (Text == ScreenText) return;
	ScreenText = Text;

	UCanvas* Canvas = nullptr;
	FVector2D Size;
	FDrawToRenderTargetContext Context;
	UKismetRenderingLibrary::BeginDrawCanvasToRenderTarget(this, ScreenPicture, Canvas, Size, Context);
	if (Canvas)
	{
		auto Block = [Canvas](float X, float Y, float W, float H, const FLinearColor& Color)
		{
			Canvas->K2_DrawTexture(nullptr, FVector2D(X, Y), FVector2D(W, H), FVector2D::ZeroVector, FVector2D::UnitVector, Color, BLEND_Opaque);
		};
		auto Write = [Canvas](const FString& Line, float X, float Y, float Scale, const FLinearColor& Color)
		{
			Canvas->K2_DrawText(GEngine->GetLargeFont(), Line, FVector2D(X, Y), FVector2D(Scale), Color, 0.f, FLinearColor::Transparent, FVector2D::ZeroVector, true, true);
		};
		Block(0.f, 0.f, Size.X, Size.Y, FLinearColor(0.005f, 0.008f, 0.02f));
		Block(0.f, 0.f, Size.X * 0.5f, 96.f, FLinearColor(0.62f, 0.075f, 0.045f));
		Block(Size.X * 0.5f, 0.f, Size.X * 0.5f, 96.f, FLinearColor(0.10f, 0.36f, 0.66f));
		Write(TEXT("CORAL FC"), Size.X * 0.25f, 48.f, 3.f, FLinearColor::White);
		Write(TEXT("SKY UNITED"), Size.X * 0.75f, 48.f, 3.f, FLinearColor::White);
		Write(bGoal ? TEXT("GOAL!") : Score, Size.X * 0.5f, 250.f, 11.f, bGoal ? FLinearColor(1.f, 0.75f, 0.1f) : FLinearColor::White);
		Write(bGoal ? Score : Clock, Size.X * 0.5f, 430.f, 5.5f, FLinearColor(0.55f, 0.85f, 1.f));
	}
	UKismetRenderingLibrary::EndDrawCanvasToRenderTarget(this, Context);
}
