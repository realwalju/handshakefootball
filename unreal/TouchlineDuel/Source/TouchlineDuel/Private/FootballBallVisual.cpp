// What the match ball looks like, and the soft shadow that shows how high it is.
#include "FootballBall.h"
#include "TouchlineTypes.h"
#include "Components/DecalComponent.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"

void AFootballBall::SetupVisual()
{
	if (UStaticMesh* Modelled = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Touchline/SM_Ball.SM_Ball")))
	{
		BallMesh->SetStaticMesh(Modelled);
		BallMesh->SetMaterial(0, Modelled->GetMaterial(0));
		BallMesh->SetRelativeScale3D(FVector::OneVector);
	}
	if (UMaterialInterface* Soft = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Touchline/M_BallShadow.M_BallShadow")))
	{
		Shadow = NewObject<UDecalComponent>(this, TEXT("Shadow"));
		Shadow->SetDecalMaterial(Soft);
		Shadow->SetFadeScreenSize(0.f);
		Shadow->RegisterComponent();
		CollisionSphere->TransformUpdated.AddUObject(this, &AFootballBall::MoveShadow);
		MoveShadow(CollisionSphere, EUpdateTransformFlags::None, ETeleportType::None);
	}
}

/** Floodlights from every side leave a dark spot under the ball. It widens and fades as the ball climbs. */
void AFootballBall::MoveShadow(USceneComponent* Moved, EUpdateTransformFlags, ETeleportType)
{
	const FVector At = Moved->GetComponentLocation();
	const float Height = FMath::Max(0.f, At.Z - TouchlinePitch::BallRadiusCm);
	const float Radius = FMath::Min(18.f + 0.05f * Height, 45.f);
	const float Strength = 0.25f + 0.5f * FMath::Exp(-Height / 120.f);
	Shadow->SetWorldTransform(FTransform(FRotator(-90.f, 0.f, 0.f), FVector(At.X, At.Y, 0.f), FVector(4.f, Radius, Radius) / Shadow->DecalSize));
	Shadow->SetDecalColor(FLinearColor(0.f, 0.f, 0.f, Strength));
}
