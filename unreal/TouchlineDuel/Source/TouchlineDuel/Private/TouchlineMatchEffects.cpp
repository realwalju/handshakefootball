// Small things thrown up by play: turf, water, breath, and paper after a goal.
#include "TouchlineAtmosphere.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "TouchlineTypes.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"

namespace
{
	// Its own random numbers, so that what is only seen never changes how a match plays out.
	FRandomStream Dice(1);

	FVector RandomBox(float X, float Y, float LowZ, float HighZ)
	{
		return FVector(Dice.FRandRange(-X, X), Dice.FRandRange(-Y, Y), Dice.FRandRange(LowZ, HighZ));
	}
}

void ATouchlineAtmosphere::BuildBits()
{
	struct FKind { int32 Count; const TCHAR* Mesh; const TCHAR* Material; FLinearColor Color; };
	const TCHAR* Cube = TEXT("/Engine/BasicShapes/Cube.Cube");
	const TCHAR* Plain = TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial");
	const FKind Kinds[NumBitKinds] = {
		{ 420, Cube, Plain, FLinearColor(0.055f, 0.10f, 0.028f) },
		{ 160, TEXT("/Engine/BasicShapes/Sphere.Sphere"), Plain, FLinearColor(0.09f, 0.065f, 0.04f) },
		{ 220, Cube, Plain, FLinearColor(0.75f, 0.16f, 0.10f) },
		{ 220, Cube, Plain, FLinearColor(0.14f, 0.42f, 0.70f) },
		{ 220, Cube, Plain, FLinearColor(0.72f, 0.72f, 0.70f) },
		{ 90, TEXT("/Engine/BasicShapes/Plane.Plane"), TEXT("/Game/Touchline/M_Puff.M_Puff"), FLinearColor::White }
	};
	for (const FKind& Kind : Kinds)
	{
		UInstancedStaticMeshComponent* Mesh = NewObject<UInstancedStaticMeshComponent>(this);
		Mesh->SetupAttachment(RootComponent);
		Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, Kind.Mesh));
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetCastShadow(false);
		Mesh->SetVisibleInRayTracing(false);
		Mesh->SetNumCustomDataFloats(3);
		UMaterialInterface* Material = LoadObject<UMaterialInterface>(nullptr, Kind.Material);
		if (UMaterialInstanceDynamic* Own = Material ? UMaterialInstanceDynamic::Create(Material, this) : nullptr)
		{
			Own->SetVectorParameterValue(TEXT("Color"), Kind.Color);
			Mesh->SetMaterial(0, Own);
		}
		TArray<FTransform> Hidden;
		Hidden.Init(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector), Kind.Count);
		Mesh->AddInstances(Hidden, false, true);
		Mesh->RegisterComponent();
		BitMeshes.Add(Mesh);
	}
}

ATouchlineAtmosphere::FBit* ATouchlineAtmosphere::Emit(EBitKind Kind, const FVector& Pos, const FVector& Vel, const FVector& Size, float Life)
{
	if (Bits[Kind].Num() >= BitMeshes[Kind]->GetInstanceCount()) return nullptr;
	FBit& Bit = Bits[Kind].AddDefaulted_GetRef();
	Bit.Pos = Pos;
	Bit.Vel = Vel;
	Bit.Size = Size;
	Bit.Life = Life;
	Bit.Rot = FRotator(Dice.FRandRange(0.f, 360.f), Dice.FRandRange(0.f, 360.f), Dice.FRandRange(0.f, 360.f));
	Bit.Spin = FRotator(Dice.FRandRange(-600.f, 600.f), Dice.FRandRange(-600.f, 600.f), 0.f);
	return &Bit;
}

void ATouchlineAtmosphere::KickUpTurf(const FVector& At, const FVector& Along, float Strength)
{
	const FVector Ground(At.X, At.Y, 2.f);
	for (int32 i = FMath::RoundToInt32(4.f + 14.f * Strength); i > 0; --i)
	{
		const FVector Vel = (Along * Dice.FRandRange(0.2f, 1.f) * 320.f + RandomBox(110.f, 110.f, 90.f, 360.f)) * (0.5f + 0.5f * Strength);
		if (Dice.FRand() < 0.75f) Emit(Blade, Ground, Vel, FVector(Dice.FRandRange(2.f, 5.f), 0.4f, 0.15f), Dice.FRandRange(0.9f, 2.f));
		else Emit(Soil, Ground, Vel, FVector(Dice.FRandRange(0.6f, 1.6f)), Dice.FRandRange(0.9f, 2.f));
	}
}

void ATouchlineAtmosphere::Splash(const FVector& At, const FVector& Vel, float Size, float Opacity, float Life)
{
	if (FBit* Bit = Emit(Puff, FVector(At.X, At.Y, Size * 0.3f), Vel, FVector(Size), Life))
	{
		Bit->Growth = Size * 2.4f;
		Bit->Opacity = Opacity;
		Bit->Drops = 1.f;
	}
}

void ATouchlineAtmosphere::StepPlay(float DeltaTime)
{
	const ATouchlineGameMode* Mode = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	const APlayerController* Viewer = GetWorld()->GetFirstPlayerController();
	if (!Mode || !Viewer) return;
	FVector Eye;
	FRotator Look;
	Viewer->GetPlayerViewPoint(Eye, Look);

	if (const AFootballBall* Ball = Mode->GetBall())
	{
		const BallPhysics::Contact& Hit = Ball->GetLastContact();
		const FVector HitAt(Hit.Point.X * 100.0, Hit.Point.Y * 100.0, 0.0);
		const FVector Vel = Ball->GetBallVelocity();
		const FVector Along = Vel.GetSafeNormal2D();
		if (HitAt != LastHit)
		{
			LastHit = HitAt;
			if ((Hit.Events & BallPhysics::HitTurf) && Hit.Speed > 6.0)
			{
				const float Strength = FMath::Min(1.f, static_cast<float>(Hit.Speed) / 18.f);
				KickUpTurf(HitAt, Along, Strength * 0.4f);
				Splash(HitAt, Along * 120.f + FVector(0.f, 0.f, 60.f), 22.f + 20.f * Strength, 0.35f * Strength, 0.35f);
			}
		}
		else if (Vel.Size() > 1100.f && FVector::Dist(Vel, LastBallVel) > 700.f && Ball->GetBallHeightAboveTurf() < 30.f)
		{
			// Struck off the ground: the boot takes some turf with it.
			const float Strength = FMath::GetMappedRangeValueClamped(FVector2f(1100.f, 2800.f), FVector2f(0.25f, 1.f), static_cast<float>(Vel.Size()));
			const FVector At = Ball->GetActorLocation() - Vel * DeltaTime;
			KickUpTurf(At, Along, Strength);
			Splash(At, Along * 160.f + FVector(0.f, 0.f, 70.f), 34.f, 0.45f * Strength, 0.35f);
		}
		LastBallVel = Vel;
	}

	SlideTimer -= DeltaTime;
	const bool bSlideStep = SlideTimer <= 0.f;
	if (bSlideStep) SlideTimer = 0.025f;

	for (const AFootballerCharacter* Player : Mode->GetPlayers())
	{
		if (!IsValid(Player) || Player->bSentOff) continue;
		const FVector Forward = Player->GetActorForwardVector();
		const FVector Pos = Player->GetActorLocation();

		if (Player->bSlideLunge && bSlideStep)
		{
			const FVector Along = Player->GetVelocity();
			const FVector At = Pos + Forward * Dice.FRandRange(20.f, 95.f) + Player->GetActorRightVector() * Dice.FRandRange(-25.f, 25.f);
			KickUpTurf(At, Forward, 0.3f);
			Splash(At, Along * 0.55f + RandomBox(90.f, 90.f, 50.f, 130.f), Dice.FRandRange(38.f, 60.f), 0.16f, 0.45f);
		}

		// Breath, for as long as the camera is near enough to see it.
		if (bColdAir && FVector::DistSquared(Eye, Pos) < FMath::Square(2500.f) && Dice.FRand() < DeltaTime * 14.f)
		{
			const float Phase = FMath::Frac(GetWorld()->GetTimeSeconds() * 0.55f + Player->PlayerId * 0.37f);
			const FVector Mouth = Player->GetMesh()->GetSocketLocation(TEXT("head")) + Forward * 14.f + FVector(0.f, 0.f, 3.f);
			if (Phase < 0.35f && Mouth.Z > 60.f)
			{
				if (FBit* Bit = Emit(Puff, Mouth, Player->GetVelocity() * 0.8f + Forward * 70.f + RandomBox(8.f, 8.f, -4.f, 10.f), FVector(12.f), 0.9f))
				{
					Bit->Growth = 38.f;
					Bit->Opacity = 0.10f;
				}
			}
		}
	}
}

void ATouchlineAtmosphere::ThrowPaper()
{
	const ATouchlineGameMode* Mode = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!Mode) return;
	const int32 Coral = Mode->GetTeamScore(ETouchlineTeam::Coral);
	const int32 Sky = Mode->GetTeamScore(ETouchlineTeam::Sky);
	if (Coral > LastCoral || Sky > LastSky)
	{
		// Coral attacks +X. Paper flutters down between the goal and the stand behind it.
		const float Side = Coral > LastCoral ? 1.f : -1.f;
		for (int32 i = 0; i < 420; ++i)
		{
			const FVector From(Side * (TouchlinePitch::HalfLengthCm + Dice.FRandRange(150.f, 1500.f)), Dice.FRandRange(-2400.f, 2400.f), Dice.FRandRange(350.f, 1500.f));
			const EBitKind Kind = i % 2 == 0 ? PaperWhite : (Side > 0.f ? PaperCoral : PaperSky);
			Emit(Kind, From, RandomBox(120.f, 120.f, -40.f, 160.f), FVector(8.f, 5.f, 0.15f), Dice.FRandRange(6.f, 11.f));
		}
	}
	LastCoral = Coral;
	LastSky = Sky;
}

void ATouchlineAtmosphere::StepBits(EBitKind Kind, float DeltaTime)
{
	TArray<FBit>& Own = Bits[Kind];
	int32& Shown = NumShown[Kind];
	if (Own.IsEmpty() && Shown == 0) return;

	const bool bPuff = Kind == Puff;
	const bool bPaper = Kind >= PaperCoral && Kind <= PaperWhite;
	const float Drag = bPaper ? 9.f : bPuff ? 2.5f : 2.2f;
	const float Fall = bPuff ? 0.f : 980.f;
	FVector Eye = FVector::ZeroVector;
	FRotator Look;
	if (const APlayerController* Viewer = GetWorld()->GetFirstPlayerController()) Viewer->GetPlayerViewPoint(Eye, Look);

	TArray<FTransform> Placed;
	for (int32 i = Own.Num() - 1; i >= 0; --i)
	{
		FBit& Bit = Own[i];
		Bit.Age += DeltaTime;
		if (Bit.Age >= Bit.Life)
		{
			Own.RemoveAtSwap(i);
			continue;
		}
		Bit.Vel.Z -= (Bit.Drops > 0.f ? 420.f : Fall) * DeltaTime;
		Bit.Vel *= FMath::Exp(-Drag * DeltaTime);
		Bit.Pos += Bit.Vel * DeltaTime;
		if (bPaper)
		{
			// Rocks from side to side as it falls.
			const float Swing = Bit.Age * 5.f + Bit.Life * 40.f;
			Bit.Pos += FVector(FMath::Sin(Swing), FMath::Cos(Swing * 0.8f), 0.f) * 45.f * DeltaTime;
		}
		if (!bPuff && Bit.Pos.Z < 1.f)
		{
			Bit.Pos.Z = 1.f;
			Bit.Vel = FVector::ZeroVector;
			Bit.Rot = FRotator(0.f, Bit.Rot.Yaw, 0.f);
			Bit.Spin = FRotator::ZeroRotator;
		}
		Bit.Rot += Bit.Spin * DeltaTime;
	}

	for (const FBit& Bit : Own)
	{
		const FQuat Facing = bPuff
			? FQuat(FRotationMatrix::MakeFromZX(Eye - Bit.Pos, Bit.Rot.Vector()))
			: Bit.Rot.Quaternion();
		Placed.Add(FTransform(Facing, Bit.Pos, (Bit.Size + FVector(Bit.Growth * Bit.Age)) / 100.f));
	}
	const int32 Alive = Placed.Num();
	while (Placed.Num() < Shown) Placed.Add(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector));
	UInstancedStaticMeshComponent* Mesh = BitMeshes[Kind];
	if (bPuff)
	{
		for (int32 i = 0; i < Alive; ++i)
		{
			const float Left = 1.f - Own[i].Age / Own[i].Life;
			const float Fresh = FMath::Min(1.f, Own[i].Age * 12.f);
			Mesh->SetCustomData(i, { Own[i].Opacity * Left * Fresh, Own[i].Drops, static_cast<float>(Own[i].Rot.Roll) / 360.f });
		}
	}
	Mesh->BatchUpdateInstancesTransforms(0, Placed, true, true, false);
	Shown = Alive;
}

namespace
{
	// Ends of the limbs that shade the turf, in the order M_GroundShade reads them.
	const FName ShadeBones[] = { TEXT("foot_l"), TEXT("ball_l"), TEXT("foot_r"), TEXT("ball_r"), TEXT("calf_l"), TEXT("calf_r"), TEXT("pelvis"), TEXT("neck_01") };
	constexpr float ShadeCardCm = 330.f;
}

void ATouchlineAtmosphere::BuildGroundShade()
{
	UMaterialInterface* Shade = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Touchline/M_GroundShade.M_GroundShade"));
	if (!Shade || !FApp::CanEverRender()) return;
	GroundShade = NewObject<UInstancedStaticMeshComponent>(this);
	GroundShade->SetupAttachment(RootComponent);
	GroundShade->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
	GroundShade->SetMaterial(0, Shade);
	GroundShade->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GroundShade->SetCastShadow(false);
	GroundShade->SetVisibleInRayTracing(false);
	GroundShade->SetTranslucentSortPriority(-1);
	GroundShade->SetNumCustomDataFloats(UE_ARRAY_COUNT(ShadeBones) * 3);
	GroundShade->RegisterComponent();
}

void ATouchlineAtmosphere::ShadeGround()
{
	const ATouchlineGameMode* Mode = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!Mode || !GroundShade) return;

	TArray<FTransform> Cards;
	TArray<float> Limbs;
	for (const AFootballerCharacter* Player : Mode->GetPlayers())
	{
		if (!IsValid(Player) || Player->IsHidden() || !Player->GetMesh()->GetSkeletalMeshAsset()) continue;
		const FVector Hips = Player->GetMesh()->GetBoneLocation(TEXT("pelvis"));
		Cards.Emplace(FQuat::Identity, FVector(Hips.X, Hips.Y, 0.6f), FVector(ShadeCardCm / 100.f));
		for (const FName& Bone : ShadeBones)
		{
			const FVector At = Player->GetMesh()->GetBoneLocation(Bone);
			Limbs.Append({ static_cast<float>(At.X), static_cast<float>(At.Y), static_cast<float>(At.Z) });
		}
	}
	if (Cards.Num() != GroundShade->GetInstanceCount())
	{
		GroundShade->ClearInstances();
		GroundShade->AddInstances(Cards, false, true);
	}
	for (int32 i = 0; i < Cards.Num(); ++i)
	{
		GroundShade->SetCustomData(i, MakeArrayView(Limbs).Slice(i * GroundShade->NumCustomDataFloats, GroundShade->NumCustomDataFloats));
	}
	GroundShade->BatchUpdateInstancesTransforms(0, Cards, true, true, true);
}
