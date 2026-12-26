#include "AthleteVisualComponent.h"
#include "FootballerCharacter.h"
#include "MatchReferee.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace AthleteRig
{
	constexpr float HipZ = 3.f;        // relative to capsule centre; soles sit at -90
	constexpr float ThighLen = 44.f;
	constexpr float ShinLen = 42.f;
	constexpr float UpperArmLen = 30.f;
	constexpr float ForearmLen = 27.f;

	// Sign conventions: hip/shoulder pitch + = swing forward; knee/elbow + = bend;
	// abduct + = away from body; root/spine pitch + = lean back; roll + = lean right.
	enum EAthleteChannel
	{
		PelvisX, PelvisY, PelvisZ, Plant,
		RootPitch, RootYaw, RootRoll,
		SpinePitch, SpineYaw, SpineRoll,
		HeadPitch,
		HipL, HipR,
		HipOutL, HipOutR,
		KneeL, KneeR,
		FootL, FootR,
		ShoulderL, ShoulderR,
		ShoulderOutL, ShoulderOutR,
		ElbowL, ElbowR,
		NumChannels
	};

	struct FAthletePose
	{
		float V[NumChannels] = {};
		float& operator[](int32 Index) { return V[Index]; }
		float operator[](int32 Index) const { return V[Index]; }
	};

	static void Blend(FAthletePose& Base, const FAthletePose& Target, float Alpha)
	{
		for (int32 i = 0; i < NumChannels; ++i)
		{
			Base.V[i] = FMath::Lerp(Base.V[i], Target.V[i], Alpha);
		}
	}

	/** 0 -> 1 as X moves from A to B, smoothed. */
	static float Ramp(float A, float B, float X)
	{
		return FMath::SmoothStep(0.f, 1.f, FMath::Clamp((X - A) / (B - A), 0.f, 1.f));
	}
}

UAthleteVisualComponent::UAthleteVisualComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MaterialFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	Sphere = SphereFinder.Object;
	Cylinder = CylinderFinder.Object;
	Cube = CubeFinder.Object;
	BaseMaterial = MaterialFinder.Object;
}

void UAthleteVisualComponent::Build()
{
	if (BodyPivot) return;

	auto MakePivot = [this](const FName Name, USceneComponent* InParent, const FVector& Location) -> USceneComponent*
	{
		USceneComponent* Pivot = NewObject<USceneComponent>(GetOwner(), Name);
		Pivot->SetupAttachment(InParent);
		Pivot->SetRelativeLocation(Location);
		Pivot->RegisterComponent();
		return Pivot;
	};

	// Size is in cm; BasicShapes are 100 cm and centred.
	auto MakePart = [this](const FName Name, USceneComponent* InParent, UStaticMesh* Shape,
		const FVector& Location, const FVector& Size, bool bShadow) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner(), Name);
		Part->SetupAttachment(InParent);
		Part->SetStaticMesh(Shape);
		Part->SetMaterial(0, BaseMaterial);
		Part->SetRelativeLocation(Location);
		Part->SetRelativeScale3D(Size / 100.f);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->SetGenerateOverlapEvents(false);
		Part->SetCanEverAffectNavigation(false);
		Part->SetCastShadow(bShadow);
		Part->RegisterComponent();
		return Part;
	};

	using namespace AthleteRig;

	BodyPivot = MakePivot(TEXT("BodyPivot"), this, FVector(0.f, 0.f, HipZ));
	SpinePivot = MakePivot(TEXT("SpinePivot"), BodyPivot, FVector::ZeroVector);
	HeadPivot = MakePivot(TEXT("HeadPivot"), SpinePivot, FVector(0.f, 0.f, 58.f));

	ShortsParts.Add(MakePart(TEXT("Pelvis"), BodyPivot, Cylinder, FVector(0.f, 0.f, -2.f), FVector(23.f, 33.f, 18.f), true));
	ShirtParts.Add(MakePart(TEXT("Torso"), SpinePivot, Cylinder, FVector(0.f, 0.f, 28.f), FVector(24.f, 36.f, 44.f), true));
	ShirtParts.Add(MakePart(TEXT("Shoulders"), SpinePivot, Sphere, FVector(0.f, 0.f, 49.f), FVector(24.f, 44.f, 17.f), true));
	SkinParts.Add(MakePart(TEXT("Neck"), SpinePivot, Cylinder, FVector(0.f, 0.f, 58.f), FVector(10.f, 10.f, 10.f), false));
	SkinParts.Add(MakePart(TEXT("Head"), HeadPivot, Sphere, FVector(0.f, 0.f, 12.f), FVector(22.f, 22.f, 24.f), true));
	HairParts.Add(MakePart(TEXT("Hair"), HeadPivot, Sphere, FVector(-2.f, 0.f, 17.f), FVector(23.f, 23.5f, 18.f), false));

	for (int32 i = 0; i < 2; ++i)
	{
		const float Side = i == 0 ? -1.f : 1.f;
		const TCHAR* Suffix = i == 0 ? TEXT("L") : TEXT("R");
		auto Named = [Suffix](const TCHAR* Base) { return FName(*FString::Printf(TEXT("%s_%s"), Base, Suffix)); };

		ShoulderPivot[i] = MakePivot(Named(TEXT("ShoulderPivot")), SpinePivot, FVector(0.f, Side * 22.f, 48.f));
		ElbowPivot[i] = MakePivot(Named(TEXT("ElbowPivot")), ShoulderPivot[i], FVector(0.f, 0.f, -UpperArmLen));
		ShirtParts.Add(MakePart(Named(TEXT("UpperArm")), ShoulderPivot[i], Cylinder,
			FVector(0.f, 0.f, -UpperArmLen * 0.5f), FVector(10.f, 10.f, UpperArmLen), true));
		ForearmMesh[i] = MakePart(Named(TEXT("Forearm")), ElbowPivot[i], Cylinder,
			FVector(0.f, 0.f, -ForearmLen * 0.5f), FVector(8.f, 8.f, ForearmLen), false);
		HandMesh[i] = MakePart(Named(TEXT("Hand")), ElbowPivot[i], Sphere,
			FVector(0.f, 0.f, -ForearmLen - 3.f), FVector(8.f, 8.f, 9.f), false);

		HipPivot[i] = MakePivot(Named(TEXT("HipPivot")), BodyPivot, FVector(0.f, Side * 10.f, 0.f));
		KneePivot[i] = MakePivot(Named(TEXT("KneePivot")), HipPivot[i], FVector(0.f, 0.f, -ThighLen));
		AnklePivot[i] = MakePivot(Named(TEXT("AnklePivot")), KneePivot[i], FVector(0.f, 0.f, -ShinLen));
		SkinParts.Add(MakePart(Named(TEXT("Thigh")), HipPivot[i], Cylinder,
			FVector(0.f, 0.f, -ThighLen * 0.5f), FVector(13.f, 13.f, ThighLen), true));
		ShortsParts.Add(MakePart(Named(TEXT("ShortsLeg")), HipPivot[i], Cylinder,
			FVector(0.f, 0.f, -12.f), FVector(17.f, 17.f, 24.f), false));
		SkinParts.Add(MakePart(Named(TEXT("Knee")), KneePivot[i], Sphere,
			FVector::ZeroVector, FVector(12.f, 12.f, 12.f), false));
		SockParts.Add(MakePart(Named(TEXT("Shin")), KneePivot[i], Cylinder,
			FVector(0.f, 0.f, -ShinLen * 0.5f), FVector(11.f, 11.f, ShinLen), true));
		BootParts.Add(MakePart(Named(TEXT("Boot")), AnklePivot[i], Cube,
			FVector(6.f, 0.f, -3.f), FVector(25.f, 11.f, 8.f), false));
	}

	NumberText = NewObject<UTextRenderComponent>(GetOwner(), TEXT("ShirtNumber"));
	NumberText->SetupAttachment(SpinePivot);
	NumberText->SetRelativeLocation(FVector(-13.5f, 0.f, 32.f));
	NumberText->SetRelativeRotation(FRotator(0.f, 180.f, 0.f)); // readable from behind
	NumberText->SetHorizontalAlignment(EHTA_Center);
	NumberText->SetVerticalAlignment(EVRTA_TextCenter);
	NumberText->SetWorldSize(24.f);
	NumberText->SetText(FText::AsNumber(1));
	NumberText->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	NumberText->SetGenerateOverlapEvents(false);
	NumberText->SetCanEverAffectNavigation(false);
	NumberText->SetCastShadow(false);
	NumberText->RegisterComponent();

	SetComponentTickEnabled(true);
	ApplyKit();
}

USceneComponent* UAthleteVisualComponent::RightHand() const
{
	return HandMesh[1];
}

void UAthleteVisualComponent::BeginPlay()
{
	Super::BeginPlay();

	if (AActor* OwnerActor = GetOwner())
	{
		// Read motion state after the character has updated its timers this frame
		AddTickPrerequisiteActor(OwnerActor);
		PreviousLocation = OwnerActor->GetActorLocation();
		PreviousYaw = OwnerActor->GetActorRotation().Yaw;
	}
	if (const AFootballerCharacter* Player = Cast<AFootballerCharacter>(GetOwner()))
	{
		IdleTime = Player->PlayerId * 0.73f; // de-synchronise idles
		RunPhase = Player->PlayerId * 1.37f;
	}
}

void UAthleteVisualComponent::SetKit(FLinearColor Shirt, FLinearColor Shorts, FLinearColor Skin, FLinearColor Hair, int32 Number, bool bKeeper)
{
	ShirtColor = Shirt;
	ShortsColor = Shorts;
	SkinColor = Skin;
	HairColor = Hair;
	ShirtNumber = Number;
	bIsKeeper = bKeeper;
	ApplyKit();
}

void UAthleteVisualComponent::ApplyKit()
{
	if (!BodyPivot)
	{
		return; // Build applies it
	}

	auto Paint = [](UStaticMeshComponent* Part, const FLinearColor& Color)
	{
		if (Part)
		{
			// Returns the existing MID if the slot already holds one
			if (UMaterialInstanceDynamic* Material = Part->CreateDynamicMaterialInstance(0))
			{
				Material->SetVectorParameterValue(TEXT("Color"), Color);
			}
		}
	};

	for (UStaticMeshComponent* Part : ShirtParts) { Paint(Part, ShirtColor); }
	for (UStaticMeshComponent* Part : SockParts) { Paint(Part, ShirtNumber ? ShirtColor : ShortsColor); }
	for (UStaticMeshComponent* Part : ShortsParts) { Paint(Part, ShortsColor); }
	for (UStaticMeshComponent* Part : SkinParts) { Paint(Part, SkinColor); }
	for (UStaticMeshComponent* Part : HairParts) { Paint(Part, HairColor); }
	for (UStaticMeshComponent* Part : BootParts) { Paint(Part, FLinearColor(0.02f, 0.02f, 0.025f)); }

	for (int32 i = 0; i < 2; ++i)
	{
		Paint(ForearmMesh[i], bIsKeeper ? ShirtColor : SkinColor);
		Paint(HandMesh[i], bIsKeeper ? FLinearColor(0.85f, 0.95f, 0.9f) : SkinColor);
		if (HandMesh[i])
		{
			const FVector GloveSize = bIsKeeper ? FVector(11.f, 15.f, 17.f) : FVector(8.f, 8.f, 9.f);
			HandMesh[i]->SetRelativeScale3D(GloveSize / 100.f);
		}
	}

	if (NumberText)
	{
		NumberText->SetText(ShirtNumber ? FText::AsNumber(ShirtNumber) : FText::GetEmpty());
		const bool bLightShirt = ShirtColor.GetLuminance() > 0.45f;
		NumberText->SetTextRenderColor(bLightShirt ? FColor(15, 20, 35) : FColor::White);
	}
}

void UAthleteVisualComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	using namespace AthleteRig;

	const AActor* Athlete = GetOwner();
	if (!Athlete || DeltaTime <= KINDA_SMALL_NUMBER || Athlete->IsHidden()) return;
	const AFootballerCharacter* Player = Cast<AFootballerCharacter>(Athlete);
	const AMatchReferee* Referee = Cast<AMatchReferee>(Athlete);

	// --- Movement analysis ---
	const FVector Location = Athlete->GetActorLocation();
	const float Yaw = Athlete->GetActorRotation().Yaw;
	const FVector Forward = Athlete->GetActorForwardVector();
	const FVector Right = Athlete->GetActorRightVector();
	FVector Vel = Player && Player->bBeingBooked ? Player->DesiredVelocityCm : Athlete->GetVelocity();
	Vel.Z = 0.f;

	if (FVector::DistSquared2D(Location, PreviousLocation) > FMath::Square(300.f))
	{
		// Teleported for a restart: do not read it as a huge acceleration or turn
		PreviousVelocity = Vel;
		PreviousYaw = Yaw;
		SmoothedLeanPitch = SmoothedLeanRoll = 0.f;
	}

	const float Speed = Vel.Size();
	SmoothedSpeed = FMath::FInterpTo(SmoothedSpeed, Speed, DeltaTime, 12.f);
	const float ForwardSpeed = FVector::DotProduct(Vel, Forward);
	const float SideSpeed = FVector::DotProduct(Vel, Right);
	const float ForwardAccel = FVector::DotProduct(Vel - PreviousVelocity, Forward) / DeltaTime;
	const float YawRate = FMath::FindDeltaAngleDegrees(PreviousYaw, Yaw) / DeltaTime;
	PreviousVelocity = Vel;
	PreviousLocation = Location;
	PreviousYaw = Yaw;

	const float SpeedAlpha = FMath::Clamp(SmoothedSpeed / TouchlinePitch::SprintSpeedCm, 0.f, 1.f);
	const float MoveWeight = FMath::Clamp(SmoothedSpeed / 120.f, 0.f, 1.f);

	// Lean: forward when running/accelerating, back when braking, into turns
	const float TargetLeanPitch = FMath::Clamp(-(ForwardSpeed * 0.011f + ForwardAccel * 0.006f), -20.f, 14.f);
	const float TargetLeanRoll = FMath::Clamp(YawRate * 0.055f * SpeedAlpha, -18.f, 18.f);
	SmoothedLeanPitch = FMath::FInterpTo(SmoothedLeanPitch, TargetLeanPitch, DeltaTime, 8.f);
	SmoothedLeanRoll = FMath::FInterpTo(SmoothedLeanRoll, TargetLeanRoll, DeltaTime, 8.f);

	// Stride length grows with speed, so cadence rises more slowly than pace
	const float StrideCm = FMath::Lerp(140.f, 390.f, SpeedAlpha);
	const float Direction = ForwardSpeed < -60.f ? -1.f : 1.f;
	RunPhase = FMath::Fmod(RunPhase + Direction * Speed / StrideCm * UE_TWO_PI * DeltaTime, UE_TWO_PI);
	IdleTime += DeltaTime;

	// --- Base pose: idle blended with run cycle ---
	const float Breath = FMath::Sin(IdleTime * 2.1f);
	FAthletePose Pose;
	Pose[Plant] = 1.f;
	Pose[HipOutL] = Pose[HipOutR] = 3.f;
	Pose[KneeL] = Pose[KneeR] = 6.f;
	Pose[HipL] = Pose[HipR] = 3.f;
	Pose[SpinePitch] = -2.f + Breath * 1.f;
	Pose[ShoulderOutL] = Pose[ShoulderOutR] = 9.f + Breath * 1.5f;
	Pose[ElbowL] = Pose[ElbowR] = 14.f;
	Pose[HeadPitch] = FMath::Sin(IdleTime * 0.7f) * 2.f;

	const float Swing = FMath::Sin(RunPhase);
	const float Lift = FMath::Cos(RunPhase);
	const float LegAmp = FMath::Lerp(20.f, 52.f, SpeedAlpha);
	const float ArmAmp = FMath::Lerp(14.f, 55.f, SpeedAlpha);
	const float SideRatio = Speed > 1.f ? FMath::Clamp(SideSpeed / Speed, -1.f, 1.f) : 0.f;
	const float ForwardPart = 1.f - FMath::Abs(SideRatio) * 0.7f;

	FAthletePose Run = Pose;
	Run[HipL] = Swing * LegAmp * ForwardPart + 6.f * SpeedAlpha;
	Run[HipR] = -Swing * LegAmp * ForwardPart + 6.f * SpeedAlpha;
	Run[KneeL] = 10.f + FMath::Max(0.f, Lift) * FMath::Lerp(40.f, 105.f, SpeedAlpha);
	Run[KneeR] = 10.f + FMath::Max(0.f, -Lift) * FMath::Lerp(40.f, 105.f, SpeedAlpha);
	// Side shuffle
	Run[HipOutL] = 3.f + FMath::Abs(SideRatio) * 18.f * FMath::Max(0.f, Lift);
	Run[HipOutR] = 3.f + FMath::Abs(SideRatio) * 18.f * FMath::Max(0.f, -Lift);
	Run[ShoulderL] = -Swing * ArmAmp;
	Run[ShoulderR] = Swing * ArmAmp;
	Run[ElbowL] = Run[ElbowR] = FMath::Lerp(30.f, 90.f, SpeedAlpha);
	Run[SpineYaw] = Swing * 7.f * SpeedAlpha;
	Run[PelvisZ] = FMath::Abs(Lift) * 5.f * SpeedAlpha;
	Blend(Pose, Run, MoveWeight);

	Pose[RootPitch] += SmoothedLeanPitch * 0.5f;
	Pose[SpinePitch] += SmoothedLeanPitch * 0.5f;
	Pose[HeadPitch] -= SmoothedLeanPitch * 0.5f;
	Pose[RootRoll] += SmoothedLeanRoll;

	if (Player && Player->bIsJockeying)
	{
		Pose[HipL] += 22.f; Pose[HipR] += 22.f;
		Pose[KneeL] += 38.f; Pose[KneeR] += 38.f;
		Pose[HipOutL] += 8.f; Pose[HipOutR] += 8.f;
		Pose[ShoulderOutL] += 18.f; Pose[ShoulderOutR] += 18.f;
		Pose[SpinePitch] -= 10.f;
	}

	// Keeper set position when slow, or while waiting out the dive reaction delay
	const bool bDiveWaiting = bIsKeeper && Player && Player->DiveTimer > 0.f && Player->DiveDelay > 0.f;
	const float ReadyTarget = bIsKeeper ? (bDiveWaiting ? 1.f : 1.f - SpeedAlpha * 2.f) : 0.f;
	KeeperReady = FMath::FInterpTo(KeeperReady, FMath::Clamp(ReadyTarget, 0.f, 1.f), DeltaTime, 10.f);
	if (KeeperReady > 0.01f)
	{
		FAthletePose Set = Pose;
		Set[HipL] = Set[HipR] = 30.f;
		Set[KneeL] = Set[KneeR] = 55.f;
		Set[HipOutL] = Set[HipOutR] = 12.f;
		Set[SpinePitch] = -16.f;
		Set[HeadPitch] = 10.f;
		Set[ShoulderL] = Set[ShoulderR] = 35.f;
		Set[ShoulderOutL] = Set[ShoulderOutR] = 32.f;
		Set[ElbowL] = Set[ElbowR] = 50.f;
		Blend(Pose, Set, KeeperReady);
	}

	// --- Action tracking ---
	EFootballerMotion Motion = Player && Player->MotionTimer > 0.f ? Player->CurrentMotion : EFootballerMotion::None;
	float Timer = Player ? Player->MotionTimer : 0.f;
	if (bIsKeeper && Player && Player->DiveTimer > 0.f)
	{
		if (bDiveWaiting && Motion == EFootballerMotion::KeeperDive)
		{
			Motion = EFootballerMotion::None;
		}
		else if (!bDiveWaiting && (Motion == EFootballerMotion::None || Motion == EFootballerMotion::KeeperDive))
		{
			Motion = EFootballerMotion::KeeperDive;
			Timer = Player->DiveTimer;
		}
	}

	if (Motion != TrackedMotion || Timer > TrackedTimer + KINDA_SMALL_NUMBER)
	{
		TrackedMotion = Motion;
		TrackedDuration = Timer;
		if (Motion == EFootballerMotion::KeeperDive)
		{
			const float ToTarget = (Player->DiveTargetYCm - Location.Y) * Right.Y;
			DiveSide = ToTarget < 0.f ? -1.f : 1.f;
		}
	}
	TrackedTimer = Timer;

	// --- Action overlay. P runs 0..1 over the motion. ---
	if (Motion != EFootballerMotion::None && TrackedDuration > KINDA_SMALL_NUMBER)
	{
		const float P = FMath::Clamp(1.f - Timer / TrackedDuration, 0.f, 1.f);
		float Weight = Ramp(0.f, 0.15f, P) * (1.f - Ramp(0.75f, 1.f, P));
		FAthletePose Act = Pose;

		switch (Motion)
		{
		case EFootballerMotion::Kick:
		case EFootballerMotion::Lob:
		{
			// The ball leaves on the trigger frame, so the backswing is very short
			const bool bLob = Motion == EFootballerMotion::Lob;
			const float Strike = Ramp(0.08f, 0.45f, P);
			Weight = Ramp(0.f, 0.06f, P) * (1.f - Ramp(0.7f, 1.f, P));
			Act[HipR] = FMath::Lerp(-42.f, bLob ? 95.f : 75.f, Strike);
			Act[KneeR] = FMath::Lerp(95.f, 8.f, Strike);
			Act[FootR] = -20.f;
			Act[HipL] = 8.f; Act[KneeL] = 22.f;
			Act[SpinePitch] = bLob ? 14.f * Strike : -10.f;
			Act[SpineYaw] = FMath::Lerp(14.f, -16.f, Strike);
			Act[ShoulderL] = 35.f; Act[ShoulderOutL] = 60.f;
			Act[ShoulderR] = -35.f; Act[ShoulderOutR] = 30.f;
			break;
		}
		case EFootballerMotion::Touch:
			Weight *= 0.8f;
			Act[HipR] = 30.f; Act[KneeR] = 30.f; Act[FootR] = 10.f;
			Act[HeadPitch] = -14.f;
			break;
		case EFootballerMotion::Header:
		{
			const float Jump = FMath::Sin(P * UE_PI);
			const float Nod = Ramp(0.3f, 0.6f, P);
			Act[Plant] = 0.f;
			Act[PelvisZ] = Jump * 35.f;
			Act[SpinePitch] = FMath::Lerp(18.f, -22.f, Nod);
			Act[HeadPitch] = FMath::Lerp(16.f, -24.f, Nod);
			Act[KneeL] = Act[KneeR] = 45.f * Jump;
			Act[ShoulderOutL] = Act[ShoulderOutR] = 55.f;
			break;
		}
		case EFootballerMotion::StandTackle:
			Act[HipR] = 58.f; Act[KneeR] = 18.f; Act[FootR] = 15.f;
			Act[HipL] = -12.f; Act[KneeL] = 60.f;
			Act[PelvisX] = 14.f;
			Act[SpinePitch] = -18.f;
			Act[ShoulderOutL] = Act[ShoulderOutR] = 42.f;
			Act[ShoulderL] = 25.f; Act[ShoulderR] = -25.f;
			break;
		case EFootballerMotion::SlideTackle:
			Weight = Ramp(0.f, 0.2f, P) * (1.f - Ramp(0.78f, 1.f, P));
			Act[Plant] = 0.f;
			Act[PelvisZ] = -74.f;
			Act[RootPitch] = 55.f; Act[RootRoll] = -10.f; Act[RootYaw] = 0.f;
			Act[SpinePitch] = 6.f; Act[HeadPitch] = -35.f;
			Act[HipR] = 35.f; Act[KneeR] = 4.f; Act[FootR] = 20.f; Act[HipOutR] = 4.f;
			Act[HipL] = 35.f; Act[KneeL] = 145.f; Act[HipOutL] = 30.f;
			Act[ShoulderL] = -55.f; Act[ShoulderOutL] = 40.f; Act[ElbowL] = 10.f;
			Act[ShoulderR] = 30.f; Act[ShoulderOutR] = 70.f; Act[ElbowR] = 30.f;
			break;
		case EFootballerMotion::KeeperDive:
		{
			const float Launch = Ramp(0.f, 0.22f, P);
			const float Land = Ramp(0.4f, 0.68f, P);
			Weight = Ramp(0.f, 0.12f, P) * (1.f - Ramp(0.82f, 1.f, P));
			Act[Plant] = 0.f;
			Act[PelvisZ] = FMath::Lerp(-18.f * Launch, -68.f, Land);
			Act[PelvisY] = DiveSide * 18.f * Launch;
			Act[RootPitch] = 0.f; Act[RootYaw] = 0.f;
			Act[RootRoll] = DiveSide * 84.f * Launch;
			Act[SpinePitch] = 0.f; Act[SpineRoll] = DiveSide * 6.f; Act[SpineYaw] = 0.f;
			Act[HeadPitch] = 0.f;
			Act[ShoulderL] = Act[ShoulderR] = 170.f;
			Act[ShoulderOutL] = Act[ShoulderOutR] = 8.f;
			Act[ElbowL] = Act[ElbowR] = 6.f;
			Act[HipL] = Act[HipR] = 4.f;
			// Trailing (upper) leg kicks out
			Act[HipOutL] = DiveSide > 0.f ? 24.f : 4.f;
			Act[HipOutR] = DiveSide > 0.f ? 4.f : 24.f;
			Act[KneeL] = Act[KneeR] = 18.f;
			break;
		}
		case EFootballerMotion::Block:
			Act[HipL] = Act[HipR] = 14.f;
			Act[KneeL] = Act[KneeR] = 28.f;
			Act[HipOutL] = Act[HipOutR] = 24.f;
			Act[SpinePitch] = 8.f;
			Act[HeadPitch] = -12.f;
			Act[ShoulderL] = Act[ShoulderR] = 15.f;
			Act[ShoulderOutL] = Act[ShoulderOutR] = bIsKeeper ? 75.f : 28.f;
			Act[ElbowL] = Act[ElbowR] = 25.f;
			break;
		case EFootballerMotion::Feint:
		{
			const float Sway = FMath::Sin(P * UE_TWO_PI);
			Act[PelvisY] = -Sway * 14.f;
			Act[RootRoll] += -Sway * 14.f;
			Act[SpineRoll] = -Sway * 12.f;
			Act[SpineYaw] = -Sway * 18.f;
			Act[HipOutL] = 4.f + FMath::Max(0.f, Sway) * 26.f;
			Act[HipOutR] = 4.f + FMath::Max(0.f, -Sway) * 26.f;
			Act[KneeL] = Act[KneeR] = 34.f;
			Act[HipL] = Act[HipR] = 18.f;
			Act[ShoulderOutL] = Act[ShoulderOutR] = 45.f;
			break;
		}
		case EFootballerMotion::Fall:
		{
			const float Land = Ramp(0.17f, 0.3f, P);
			Weight = Ramp(0.f, 0.22f, P) * (1.f - Ramp(0.45f, 1.f, P));
			Act[Plant] = 0.f;
			Act[RootPitch] = -86.f;
			Act[RootRoll] = Act[RootYaw] = 0.f;
			Act[SpinePitch] = 4.f;
			Act[HeadPitch] = 18.f;
			Act[HipL] = Act[HipR] = 0.f;
			Act[KneeL] = Act[KneeR] = 12.f;
			Act[ShoulderL] = Act[ShoulderR] = FMath::Lerp(85.f, 28.f, Land);
			Act[ShoulderOutL] = Act[ShoulderOutR] = 25.f;
			Act[ElbowL] = Act[ElbowR] = FMath::Lerp(30.f, 116.f, Land);
			Act[PelvisZ] = FMath::Lerp(-42.f, -69.f, Land);
			break;
		}
		case EFootballerMotion::Stumble:
		{
			const float Flail = FMath::Sin(P * UE_TWO_PI * 2.f);
			Act[RootPitch] = -30.f;
			Act[SpinePitch] = -18.f;
			Act[RootRoll] = Flail * 9.f;
			Act[HeadPitch] = 15.f;
			Act[HipL] = 35.f + Flail * 20.f; Act[KneeL] = 55.f;
			Act[HipR] = -5.f - Flail * 20.f; Act[KneeR] = 35.f;
			Act[ShoulderL] = 60.f + Flail * 45.f; Act[ShoulderR] = 60.f - Flail * 45.f;
			Act[ShoulderOutL] = Act[ShoulderOutR] = 55.f;
			break;
		}
		case EFootballerMotion::ThrowIn:
			// Held overhead until release
			Weight = Ramp(0.f, 0.2f, P);
			Act[ShoulderL] = Act[ShoulderR] = 188.f;
			Act[ShoulderOutL] = Act[ShoulderOutR] = 6.f;
			Act[ElbowL] = Act[ElbowR] = 55.f;
			Act[SpinePitch] = 14.f;
			break;
		case EFootballerMotion::ThrowRelease:
			Weight = 1.f - Ramp(0.7f, 1.f, P);
			Act[ShoulderL] = Act[ShoulderR] = FMath::Lerp(188.f, 65.f, Ramp(0.f, 0.45f, P));
			Act[ElbowL] = Act[ElbowR] = 15.f;
			Act[SpinePitch] = FMath::Lerp(14.f, -18.f, Ramp(0.f, 0.45f, P));
			break;
		case EFootballerMotion::Celebrate:
		{
			const float Hop = FMath::Abs(FMath::Sin(IdleTime * 7.f));
			Act[PelvisZ] += Hop * 16.f;
			Act[ShoulderL] = Act[ShoulderR] = 165.f;
			Act[ShoulderOutL] = Act[ShoulderOutR] = 28.f;
			Act[ElbowL] = Act[ElbowR] = 20.f + Hop * 30.f;
			Act[HeadPitch] = 10.f;
			break;
		}
		default:
			Weight = 0.f;
			break;
		}
		Blend(Pose, Act, Weight);
	}

	if (Player && Player->bBeingBooked)
	{
		Pose[HeadPitch] = -16.f;
		Pose[SpinePitch] -= 5.f;
	}
	if (Referee)
	{
		const FRefereeSignal& Signal = Referee->GetSignal();
		const FRotator Aim = Signal.Point.Rotation();
		Pose[ShoulderL] = FMath::Lerp(Pose[ShoulderL], 90.f + static_cast<float>(Aim.Pitch), Signal.PointWeight);
		Pose[ElbowL] *= 1.f - Signal.PointWeight;
		Pose[ShoulderOutL] *= 1.f - Signal.PointWeight;
		Pose[ShoulderR] = FMath::Lerp(Pose[ShoulderR], FMath::Lerp(-22.f, 174.f, Signal.Lift), Signal.Reach);
		Pose[ElbowR] = FMath::Lerp(Pose[ElbowR], 58.f * (1.f - Signal.Lift), Signal.Reach);
		Pose[ShoulderOutR] = FMath::Lerp(Pose[ShoulderOutR], 3.f, Signal.Reach);
	}

	// --- Keep the lower foot on the turf for upright poses ---
	float Reach = 0.f;
	for (int32 i = 0; i < 2; ++i)
	{
		const float Thigh = FMath::DegreesToRadians(Pose[HipL + i] + Pose[RootPitch]);
		const float Shin = Thigh - FMath::DegreesToRadians(Pose[KneeL + i]);
		const float Out = FMath::DegreesToRadians(Pose[HipOutL + i]);
		Reach = FMath::Max(Reach, (ThighLen * FMath::Cos(Thigh) + ShinLen * FMath::Cos(Shin)) * FMath::Cos(Out));
	}
	const float Drop = FMath::Max(0.f, ThighLen + ShinLen - Reach) * Pose[Plant];
	if (Motion == EFootballerMotion::Fall) Pose[PelvisZ] = FMath::Max(Pose[PelvisZ], Reach + Drop - ThighLen - ShinLen);

	// --- Apply ---
	BodyPivot->SetRelativeLocationAndRotation(
		FVector(Pose[PelvisX], Pose[PelvisY], HipZ + Pose[PelvisZ] - Drop),
		FRotator(Pose[RootPitch], Pose[RootYaw], Pose[RootRoll]));
	SpinePivot->SetRelativeRotation(FRotator(Pose[SpinePitch], Pose[SpineYaw], Pose[SpineRoll]));
	HeadPivot->SetRelativeRotation(FRotator(Pose[HeadPitch], 0.f, 0.f));

	for (int32 i = 0; i < 2; ++i)
	{
		const float Side = i == 0 ? -1.f : 1.f;
		ShoulderPivot[i]->SetRelativeRotation(FRotator(Pose[ShoulderL + i], i == 0 && Referee ? Referee->GetSignal().Point.Rotation().Yaw * Referee->GetSignal().PointWeight : 0.f, -Side * Pose[ShoulderOutL + i]));
		ElbowPivot[i]->SetRelativeRotation(FRotator(Pose[ElbowL + i], 0.f, 0.f));
		HipPivot[i]->SetRelativeRotation(FRotator(Pose[HipL + i], 0.f, -Side * Pose[HipOutL + i]));
		KneePivot[i]->SetRelativeRotation(FRotator(-Pose[KneeL + i], 0.f, 0.f));
		AnklePivot[i]->SetRelativeRotation(FRotator(Pose[FootL + i], 0.f, 0.f));
	}
}
