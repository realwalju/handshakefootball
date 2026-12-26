// Turf, goals and dugouts.
#include "StadiumBuilder.h"
#include "FootballGoal.h"
#include "StadiumLayout.h"
#include "TouchlineTypes.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

using namespace StadiumLayout;

namespace
{
	constexpr float RunoffHalfXCm = 6500.f;
	constexpr float RunoffHalfYCm = 4500.f;
}

void AStadiumBuilder::BuildTurf()
{
	// Invisible physics slab with its top at exactly Z = 0.
	PitchCollisionFloor->SetStaticMesh(CubeMesh);
	PitchCollisionFloor->SetRelativeLocation(FVector(0.f, 0.f, -50.f));
	PitchCollisionFloor->SetRelativeScale3D(FVector((RunoffHalfXCm * 2.f) / 100.f, (RunoffHalfYCm * 2.f) / 100.f, 1.f));

	// One sheet from board to board. M_Turf draws the stripes, the lines, the wear and the artificial surround.
	UStaticMeshComponent* Turf = NewObject<UStaticMeshComponent>(this, TEXT("Turf"));
	Turf->SetupAttachment(SceneRoot);
	Turf->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
	Turf->SetRelativeScale3D(FVector(RunoffHalfXCm / 50.f, RunoffHalfYCm / 50.f, 1.f));
	Turf->SetMaterial(0, GetOrCreateColorMaterial(TEXT("Mat_Turf"), FLinearColor(0.05f, 0.1f, 0.017f)));
	Turf->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Turf->SetCastShadow(false);
	Turf->RegisterComponent();

	// Concrete between the boards and the stands.
	const FLinearColor TrackColor(0.16f, 0.18f, 0.21f);
	AddBoxInstance(TEXT("StadiumTrack"), TrackColor, FVector(0.f, 0.f, -12.f), FVector(16800.f, 12800.f, 20.f), FRotator::ZeroRotator, false, false);
}

void AStadiumBuilder::BuildGoals()
{
	for (const float Side : { -1.f, 1.f })
	{
		GetWorld()->SpawnActor<AFootballGoal>(FVector(Side * TouchlinePitch::HalfLengthCm, 0.f, 0.f), FRotator(0.f, Side > 0.f ? 0.f : 180.f, 0.f));
	}
}

void AStadiumBuilder::BuildCornerFlags()
{
	const float HX = TouchlinePitch::HalfLengthCm;
	const float HY = TouchlinePitch::HalfWidthCm;
	const FLinearColor PoleWhite(0.95f, 0.95f, 0.90f);
	const FLinearColor FlagCoral(0.96f, 0.38f, 0.25f);

	for (const float SX : { -1.f, 1.f })
	{
		for (const float SY : { -1.f, 1.f })
		{
			const float X = SX * HX;
			const float Y = SY * HY;
			AddCylinderInstance(TEXT("CornerPole"), PoleWhite, FVector(X, Y, 75.f), 2.2f, 150.f, FRotator::ZeroRotator, true, false);
			AddBoxInstance(TEXT("CornerFlag"), FlagCoral, FVector(X - SX * 16.f, Y, 134.f), FVector(32.f, 2.f, 26.f), FRotator::ZeroRotator, false, false);
		}
	}
}

/** Shelters for the two teams on the far touchline, either side of halfway. SeatBenches() fills them. */
void AStadiumBuilder::BuildDugouts()
{
	for (int32 Team = 0; Team < 2; ++Team)
	{
		const FVector At = FVector(DugoutX(Team), DugoutY, 0.f);
		AddStandMesh(TEXT("SM_Dugout"), FTransform(At), false);
		if (UStaticMeshComponent* Glass = AddStandMesh(TEXT("SM_DugoutGlass"), FTransform(At), false)) Glass->SetCastShadow(false);
		TArray<FTransform> Seats;
		TArray<float> Colors;
		const FLinearColor Color = Team == 0 ? FLinearColor(0.50f, 0.075f, 0.05f) : FLinearColor(0.08f, 0.27f, 0.50f);
		for (int32 i = 0; i < DugoutSeats; ++i)
		{
			Seats.Emplace(FRotator(0.f, 90.f, 0.f), DugoutSeat(Team, i));
			Colors.Append({ Color.R, Color.G, Color.B });
		}
		AddStandInstances(TEXT("SM_Seat"), Seats, Colors, 3, false);
	}
}
