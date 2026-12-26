#include "TouchlineAtmosphere.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "TouchlineTypes.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/MaterialBillboardComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	/**
	 * One time of day. Light levels are scaled so that the exposure never changes: a well lit pitch receives
	 * about 5 lux, and an emissive value of 1 is about as bright as a white shirt.
	 */
	struct FTimeOfDay
	{
		FRotator SunAngles;
		float SunLux;
		FLinearColor SunColor;
		float CloudGlow;			// extra light on the clouds alone
		bool bSunShadows;
		float SkyLight;				// ambient light taken from the sky
		FLinearColor SkyTint;		// brightness and colour of the sky itself
		float FloodCandela;			// per mast
		FLinearColor FloodColor;
		float LampGlow;
		float GlareGlow;
		float HazeDensity;
		FLinearColor HazeColor;
		float BeamStrength;			// how clearly the haze shows the floodlight beams
		float Exposure;				// in stops
		float WhiteBalance;			// kelvin; lower is cooler
		float Contrast;
		float Saturation;
		FLinearColor ShadowTint;
		FLinearColor HighlightTint;
		float Bloom;
	};

	const FTimeOfDay Times[3] = {
		{ // day: high enough a sun to keep the south roof's shadow off the pitch
			FRotator(-52.f, -30.f, 0.f), 7.8f, FLinearColor(1.f, 0.96f, 0.90f), 1.f, true,
			4.f, FLinearColor(1.f, 1.f, 1.f),
			0.f, FLinearColor::White, 0.f, 0.f,
			0.0015f, FLinearColor(0.42f, 0.55f, 0.72f), 0.f,
			0.f, 6600.f, 1.05f, 1.f, FLinearColor(0.96f, 1.f, 1.08f), FLinearColor(1.02f, 1.f, 0.97f), 0.35f
		},
		{ // dusk: gold in the light, violet in the shade
			FRotator(-13.f, -52.f, 0.f), 8.f, FLinearColor(1.f, 0.84f, 0.66f), 1.f, true,
			2.3f, FLinearColor(1.f, 1.f, 1.f),
			19000.f, FLinearColor(1.f, 0.98f, 0.95f), 26.f, 0.5f,
			0.006f, FLinearColor(0.34f, 0.27f, 0.25f), 1.4f,
			0.f, 6700.f, 1.07f, 1.03f, FLinearColor(0.98f, 0.95f, 1.12f), FLinearColor(1.06f, 1.f, 0.95f), 0.55f
		},
		{ // night: neutral lamps, blue-black shade
			FRotator(-32.f, -110.f, 0.f), 0.35f, FLinearColor(0.55f, 0.70f, 1.f), 6.f, false,
			1.f, FLinearColor(2.2f, 2.8f, 4.2f),
			35000.f, FLinearColor(0.97f, 0.985f, 1.f), 34.f, 0.7f,
			0.012f, FLinearColor(0.02f, 0.032f, 0.06f), 1.4f,
			0.f, 6350.f, 1.08f, 0.96f, FLinearColor(0.93f, 0.98f, 1.12f), FLinearColor(1.f, 1.f, 1.f), 0.6f
		}
	};

	/** Lamps elsewhere in the bowl fill in this share of the floodlight, without casting a shadow. */
	constexpr float FillShare = 0.4f;
}

ATouchlineAtmosphere::ATouchlineAtmosphere()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork; // the shade under the players needs the pose about to be drawn
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	auto Attach = [this](USceneComponent* Component)
	{
		Component->SetupAttachment(RootComponent);
		Component->SetMobility(EComponentMobility::Movable);
	};

	Sun = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("Sun"));
	Attach(Sun);
	Sun->bAtmosphereSunLight = true;
	Sun->LightSourceAngle = 0.7f;

	Air = CreateDefaultSubobject<USkyAtmosphereComponent>(TEXT("Air"));
	Attach(Air);

	SkyLight = CreateDefaultSubobject<USkyLightComponent>(TEXT("SkyLight"));
	Attach(SkyLight);
	SkyLight->bRealTimeCapture = true;

	Clouds = CreateDefaultSubobject<UVolumetricCloudComponent>(TEXT("Clouds"));
	Attach(Clouds);

	Haze = CreateDefaultSubobject<UExponentialHeightFogComponent>(TEXT("Haze"));
	Attach(Haze);
	Haze->FogHeightFalloff = 0.05f;
	Haze->VolumetricFogDistance = 20000.f;
	Haze->VolumetricFogScatteringDistribution = 0.5f;
	Haze->VolumetricFogAlbedo = FColor(205, 222, 255);

	for (const float SideX : { -1.f, 1.f })
	{
		for (const float SideY : { -1.f, 1.f })
		{
			const FTransform Head = TouchlineFloodlights::Head(SideX, SideY);
			for (const bool bFill : { false, true })
			{
				TArray<TObjectPtr<USpotLightComponent>>& Group = bFill ? FillLights : Floodlights;
				USpotLightComponent* Light = CreateDefaultSubobject<USpotLightComponent>(*FString::Printf(TEXT("%s%d"), bFill ? TEXT("Fill") : TEXT("Floodlight"), Group.Num()));
				Attach(Light);
				Light->SetRelativeLocationAndRotation(Head.GetLocation() + Head.GetUnitAxis(EAxis::X) * 150.f, Head.GetRotation());
				Light->IntensityUnits = ELightUnits::Candelas;
				// Just wide enough for the pitch and its surround; M_FloodBeam shapes the light inside the cone.
				Light->InnerConeAngle = 30.f;
				Light->OuterConeAngle = 47.f;
				Light->AttenuationRadius = 22000.f;
				Light->SourceRadius = 700.f; // a wide bank of lamps: shadows soften quickly with height
				Light->CastShadows = !bFill;
				Group.Add(Light);
			}

			UMaterialBillboardComponent* Glare = CreateDefaultSubobject<UMaterialBillboardComponent>(*FString::Printf(TEXT("Glare%d"), Glares.Num()));
			Attach(Glare);
			Glare->SetRelativeLocation(Head.GetLocation());
			Glares.Add(Glare);
		}
	}

	Lamps = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Lamps"));
	Attach(Lamps);
	Lamps->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Lamps->SetCastShadow(false);
	Lamps->SetVisibleInRayTracing(false);

	Lens = CreateDefaultSubobject<UPostProcessComponent>(TEXT("Lens"));
	Lens->bUnbound = true;
	FPostProcessSettings& Post = Lens->Settings;
	// Fixed exposure: a camera pan from the pitch to a dark stand must not change the brightness.
	Post.bOverride_AutoExposureMethod = true;
	Post.AutoExposureMethod = AEM_Manual;
	Post.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Post.AutoExposureApplyPhysicalCameraExposure = false;
	Post.bOverride_AutoExposureBias = true;
	Post.bOverride_WhiteTemp = true;
	Post.bOverride_ColorContrast = true;
	Post.bOverride_ColorSaturation = true;
	Post.bOverride_ColorGainShadows = true;
	Post.bOverride_ColorGainHighlights = true;
	Post.bOverride_BloomIntensity = true;
	Post.bOverride_VignetteIntensity = true;
	Post.VignetteIntensity = 0.22f;
	Post.bOverride_FilmGrainIntensity = true;
	Post.FilmGrainIntensity = 0.05f;
	Post.bOverride_DepthOfFieldFocalDistance = true;
	Post.DepthOfFieldFocalDistance = 0.f;
	Post.bOverride_DepthOfFieldFstop = true;
	Post.DepthOfFieldFstop = 5.6f;
	// A shutter open for 1/120 s, whatever the frame rate.
	Post.bOverride_MotionBlurAmount = true;
	Post.MotionBlurAmount = 0.5f;
	Post.bOverride_MotionBlurTargetFPS = true;
	Post.MotionBlurTargetFPS = 60;
}

void ATouchlineAtmosphere::BeginPlay()
{
	Super::BeginPlay();

	Clouds->SetMaterial(LoadObject<UMaterialInterface>(nullptr,
		TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst")));
	BuildLamps();
	ShapeBeams();
	BuildBits();
	BuildGroundShade();
	ApplyPreset();
}

void ATouchlineAtmosphere::ShapeBeams()
{
	UMaterialInterface* Pattern = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Touchline/M_FloodBeam.M_FloodBeam"));
	if (!Pattern) return;
	for (int32 Mast = 0; Mast < Floodlights.Num(); ++Mast)
	{
		USpotLightComponent* Light = Floodlights[Mast];
		const FTransform At = Light->GetComponentTransform();
		UMaterialInstanceDynamic* Beam = UMaterialInstanceDynamic::Create(Pattern, this);
		Beam->SetVectorParameterValue(TEXT("At"), At.GetLocation());
		Beam->SetVectorParameterValue(TEXT("Forward"), At.GetUnitAxis(EAxis::X));
		Beam->SetVectorParameterValue(TEXT("Right"), At.GetUnitAxis(EAxis::Y));
		Beam->SetVectorParameterValue(TEXT("Up"), At.GetUnitAxis(EAxis::Z));
		Beam->SetScalarParameterValue(TEXT("Tan"), FMath::Tan(FMath::DegreesToRadians(Light->OuterConeAngle)));
		Beam->SetScalarParameterValue(TEXT("Spill"), 0.15f);
		Light->SetLightFunctionMaterial(Beam);
		FillLights[Mast]->SetLightFunctionMaterial(Beam);
	}
}

void ATouchlineAtmosphere::BuildLamps()
{
	using namespace TouchlineFloodlights;
	Lamps->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
	if (UMaterialInterface* Glass = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Touchline/M_Lamp.M_Lamp")))
	{
		LampMaterial = UMaterialInstanceDynamic::Create(Glass, this);
		Lamps->SetMaterial(0, LampMaterial);
	}
	if (UMaterialInterface* Halo = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Touchline/M_LampGlare.M_LampGlare")))
	{
		GlareMaterial = UMaterialInstanceDynamic::Create(Halo, this);
		for (UMaterialBillboardComponent* Glare : Glares)
		{
			Glare->AddElement(GlareMaterial, nullptr, false, 2600.f, 2600.f, nullptr);
		}
	}
	TArray<FTransform> Discs;
	for (const float SideX : { -1.f, 1.f })
	{
		for (const float SideY : { -1.f, 1.f })
		{
			const FTransform Bank = Head(SideX, SideY);
			for (int32 Row = 0; Row < LampRows; ++Row)
			{
				for (int32 Column = 0; Column < LampColumns; ++Column)
				{
					const FVector At(62.f, (Column - 0.5f * (LampColumns - 1)) * LampSpacingCm, (Row - 0.5f * (LampRows - 1)) * LampSpacingCm);
					Discs.Add(FTransform(FRotator(90.f, 0.f, 0.f), At, FVector(0.86f, 0.86f, 0.03f)) * Bank);
				}
			}
		}
	}
	Lamps->AddInstances(Discs, false, true);
}

void ATouchlineAtmosphere::SetPreset(int32 NewPreset)
{
	NewPreset = FMath::Clamp(NewPreset, 0, 2);
	if (NewPreset == Preset) return;
	Preset = NewPreset;
	ApplyPreset();
}

void ATouchlineAtmosphere::ApplyPreset()
{
	const FTimeOfDay& Time = Times[Preset];

	Sun->SetWorldRotation(Time.SunAngles);
	Sun->SetIntensity(Time.SunLux);
	Sun->SetLightColor(Time.SunColor);
	Sun->SetCastShadows(Time.bSunShadows);
	Sun->CloudScatteredLuminanceScale = FLinearColor(Time.CloudGlow, Time.CloudGlow, Time.CloudGlow);
	Sun->MarkRenderStateDirty();
	Air->SetSkyLuminanceFactor(Time.SkyTint);
	SkyLight->SetIntensity(Time.SkyLight);

	const bool bLampsOn = Time.FloodCandela > 0.f;
	for (const bool bFill : { false, true })
	{
		for (USpotLightComponent* Light : bFill ? FillLights : Floodlights)
		{
			Light->SetVisibility(bLampsOn);
			Light->SetIntensity(Time.FloodCandela * (bFill ? FillShare : 1.f - FillShare));
			Light->SetLightColor(Time.FloodColor);
			Light->SetVolumetricScatteringIntensity(bFill ? 0.f : Time.BeamStrength);
		}
	}
	if (LampMaterial)
	{
		LampMaterial->SetScalarParameterValue(TEXT("Glow"), Time.LampGlow);
	}
	for (UMaterialBillboardComponent* Glare : Glares)
	{
		Glare->SetVisibility(bLampsOn);
	}
	if (GlareMaterial)
	{
		GlareMaterial->SetScalarParameterValue(TEXT("Glow"), Time.GlareGlow);
	}

	bColdAir = Preset == 2;

	Haze->SetFogDensity(Time.HazeDensity);
	Haze->SetFogInscatteringColor(Time.HazeColor);
	Haze->SetVolumetricFog(Time.BeamStrength > 0.f);

	FPostProcessSettings& Post = Lens->Settings;
	Post.AutoExposureBias = Time.Exposure;
	Post.WhiteTemp = Time.WhiteBalance;
	Post.ColorContrast = FVector4(Time.Contrast, Time.Contrast, Time.Contrast, 1.0);
	Post.ColorSaturation = FVector4(Time.Saturation, Time.Saturation, Time.Saturation, 1.0);
	Post.ColorGainShadows = FVector4(FVector(Time.ShadowTint), 1.0);
	Post.ColorGainHighlights = FVector4(FVector(Time.HighlightTint), 1.0);
	Post.BloomIntensity = Time.Bloom;
}

void ATouchlineAtmosphere::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	FocusLens(DeltaTime);
	ShadeGround();
	if (DeltaTime <= 0.f || GetWorld()->IsPaused()) return;

	StepPlay(DeltaTime);
	ThrowPaper();
	for (int32 Kind = 0; Kind < NumBitKinds; ++Kind)
	{
		StepBits(static_cast<EBitKind>(Kind), DeltaTime);
	}
}

void ATouchlineAtmosphere::FocusLens(float DeltaTime)
{
	const ATouchlineGameMode* Mode = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!Mode || !PC) return;
	FVector Eye;
	FRotator Look;
	PC->GetPlayerViewPoint(Eye, Look);
	const FVector Ahead = Look.Vector();

	// Whatever is nearest the middle of a close shot is in focus. Everything is, seen from the gantry.
	float Focus = 0.f, Best = 0.9f;
	auto Consider = [&](const FVector& Subject)
	{
		const float Depth = (Subject - Eye) | Ahead;
		const float Centred = Depth / FMath::Max(1.f, FVector::Dist(Subject, Eye));
		if (Depth < 1500.f && Centred > Best)
		{
			Best = Centred;
			Focus = Depth;
		}
	};
	if (Mode->GetBall()) Consider(Mode->GetBall()->GetActorLocation());
	for (const AFootballerCharacter* Player : Mode->GetPlayers())
	{
		if (IsValid(Player) && !Player->bSentOff) Consider(Player->GetActorLocation() + FVector(0.f, 0.f, 40.f));
	}

	float& Set = Lens->Settings.DepthOfFieldFocalDistance;
	const bool bCut = FVector::DistSquared(Eye, LastEye) > FMath::Square(300.f);
	Set = bCut || Set == 0.f || Focus == 0.f ? Focus : FMath::FInterpTo(Set, Focus, DeltaTime, 7.f);
	LastEye = Eye;

	// Close up, one texel of a floodlight's shadow covers many pixels. Spreading the samples hides its steps.
	const bool bNear = Focus > 0.f;
	if (bNear != bCloseUp)
	{
		bCloseUp = bNear;
		if (IConsoleVariable* Spread = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.SMRT.TexelDitherScaleLocal")))
		{
			Spread->Set(bNear ? 12.f : 2.f);
		}
	}
}
