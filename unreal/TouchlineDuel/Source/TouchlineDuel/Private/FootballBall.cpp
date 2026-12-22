#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include <cmath>

namespace
{
	constexpr float GroundRollForceCm = 100.f;  // 1.0 m/s^2 rolling decel baseline (10x sim ROLL=10)
	constexpr float GroundDragRate    = 0.48f;
	constexpr float GroundOffsetCm    = GroundRollForceCm / GroundDragRate;

	float TravelIntegral(float K, float T)
	{
		return -std::expm1(-K * T) / K;
	}
}

AFootballBall::AFootballBall()
{
	PrimaryActorTick.bCanEverTick = true;

	CollisionSphere = CreateDefaultSubobject<USphereComponent>(TEXT("CollisionSphere"));
	CollisionSphere->InitSphereRadius(TouchlinePitch::BallRadiusCm);
	CollisionSphere->SetCollisionProfileName(TEXT("PhysicsActor"));
	CollisionSphere->SetSimulatePhysics(true);
	CollisionSphere->SetEnableGravity(true);
	CollisionSphere->SetLinearDamping(0.f); // Drag is applied explicitly in UpdateFreeFlightForces to match solvers
	CollisionSphere->SetAngularDamping(0.35f);
	CollisionSphere->BodyInstance.bUseCCD = true;
	CollisionSphere->BodyInstance.SetMassOverride(0.43f, true); // SetMassOverrideInKg is not safe during CDO construction
	RootComponent = CollisionSphere;

	BallMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("BallMesh"));
	BallMesh->SetupAttachment(CollisionSphere);
	BallMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereFinder(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	if (SphereFinder.Succeeded())
	{
		BallMesh->SetStaticMesh(SphereFinder.Object);
		// BasicShapes/Sphere has diameter 100 cm (radius 50 cm) -> scale to match BallRadiusCm
		const float UniformScale = TouchlinePitch::BallRadiusCm / 50.f;
		BallMesh->SetRelativeScale3D(FVector(UniformScale));
	}

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> BasicMatFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (BasicMatFinder.Succeeded())
	{
		BallMesh->SetMaterial(0, BasicMatFinder.Object);
	}
}

void AFootballBall::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	if (PickupLockTimer > 0.f)
	{
		PickupLockTimer = FMath::Max(0.f, PickupLockTimer - DeltaTime);
	}

	if (bHasActivePass)
	{
		PassWindowTimer -= DeltaTime;
		if (PassWindowTimer <= 0.f || OwnerPlayer != nullptr)
		{
			bHasActivePass = false;
			IntendedReceiver = nullptr;
		}
	}

	if (OwnerPlayer != nullptr)
	{
		UpdatePossessedDribble(DeltaTime);
	}
	else
	{
		UpdateFreeFlightForces(DeltaTime);
	}
}

void AFootballBall::SetPossession(AFootballerCharacter* NewOwner, float LockSeconds)
{
	OwnerPlayer = NewOwner;
	PickupLockTimer = LockSeconds;
	bIsActiveShot = false;
	bIsFinesseShot = false;
	SpinRate = 0.f;
	bHasActivePass = false;
	IntendedReceiver = nullptr;
	OffsideFlaggedPlayerIds.Empty();

	if (NewOwner != nullptr)
	{
		LastTouchPlayer = NewOwner;
		LastTouchTeam = NewOwner->Team;
		TetherVelocity = NewOwner->GetVelocity();

		CollisionSphere->SetSimulatePhysics(false);
		CollisionSphere->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
	}
	else
	{
		CollisionSphere->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
		CollisionSphere->SetSimulatePhysics(true);
	}
}

void AFootballBall::ReleaseForKick(
	const FVector& LaunchOrigin,
	const FVector& LaunchVelocityCm,
	float CurlSpin,
	bool bShot,
	bool bFinesse,
	AFootballerCharacter* Kicker,
	float LockSeconds)
{
	OwnerPlayer = nullptr;
	bDirectRestart = false;
	PickupLockTimer = LockSeconds;
	bIsActiveShot = bShot;
	bIsFinesseShot = bShot && bFinesse;
	SpinRate = CurlSpin;

	if (Kicker != nullptr)
	{
		LastTouchPlayer = Kicker;
		LastTouchTeam = Kicker->Team;
	}

	SetActorLocation(LaunchOrigin, false, nullptr, ETeleportType::TeleportPhysics);

	CollisionSphere->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	CollisionSphere->SetSimulatePhysics(true);
	CollisionSphere->SetPhysicsLinearVelocity(LaunchVelocityCm);

	// Give the ball physical backspin / topspin + yaw curl for realistic Chaos rolling/rebounds
	const FVector HorizontalDir = FVector(LaunchVelocityCm.X, LaunchVelocityCm.Y, 0.f).GetSafeNormal();
	const FVector RollAxis = FVector::CrossProduct(FVector::UpVector, HorizontalDir);
	const float RollAngularSpeed = LaunchVelocityCm.Size2D() / FMath::Max(1.f, TouchlinePitch::BallRadiusCm);
	CollisionSphere->SetPhysicsAngularVelocityInRadians(RollAxis * RollAngularSpeed + FVector::UpVector * (CurlSpin * 18.f));
}

void AFootballBall::ResetBallAt(const FVector& WorldLocation)
{
	OwnerPlayer = nullptr;
	bHasActivePass = false;
	IntendedReceiver = nullptr;
	bIsActiveShot = false;
	bIsFinesseShot = false;
	bDirectRestart = false;
	SpinRate = 0.f;
	PickupLockTimer = 0.f;
	TetherVelocity = FVector::ZeroVector;
	OffsideFlaggedPlayerIds.Empty();

	CollisionSphere->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	CollisionSphere->SetSimulatePhysics(true);
	SetActorLocation(WorldLocation + FVector(0.f, 0.f, TouchlinePitch::BallRadiusCm), false, nullptr, ETeleportType::TeleportPhysics);
	CollisionSphere->SetPhysicsLinearVelocity(FVector::ZeroVector);
	CollisionSphere->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
}

FVector AFootballBall::GetBallVelocity() const
{
	if (OwnerPlayer != nullptr)
	{
		return TetherVelocity;
	}
	return CollisionSphere ? CollisionSphere->GetPhysicsLinearVelocity() : FVector::ZeroVector;
}

float AFootballBall::GetBallHeightAboveTurf() const
{
	return FMath::Max(0.f, GetActorLocation().Z - TouchlinePitch::BallRadiusCm);
}

void AFootballBall::UpdatePossessedDribble(float DeltaTime)
{
	if (!IsValid(OwnerPlayer) || DeltaTime <= KINDA_SMALL_NUMBER)
	{
		SetPossession(nullptr, 0.f);
		return;
	}

	const FVector PlayerPos = OwnerPlayer->GetActorLocation();
	const FVector PlayerVel = OwnerPlayer->GetVelocity();
	const FVector Facing = OwnerPlayer->GetActorForwardVector().GetSafeNormal2D();

	const float SpeedCm = PlayerVel.Size2D();
	const float RunRatio = FMath::Clamp(SpeedCm / TouchlinePitch::DribbleSprintCm, 0.f, 1.f);
	DribbleTouchPhase += (SpeedCm / TouchlinePitch::SimToCm) * DeltaTime * 0.235f;

	if (bDirectRestart && (SpeedCm > 100.f || OwnerPlayer->PossessionTime > 0.8f))
	{
		bDirectRestart = false;
	}

	const float ReachCm = OwnerPlayer->bIsJockeying
		? 47.f
		: 52.f + RunRatio * RunRatio * (54.f + 36.f * FMath::Sin(DribbleTouchPhase))
			// Sprinting knocks the ball further ahead between touches, leaving it exposed.
			+ (OwnerPlayer->bIsSprinting ? RunRatio * 75.f * (0.5f + 0.5f * FMath::Sin(DribbleTouchPhase)) : 0.f);
	const float LateralCm = RunRatio * FMath::Sin(DribbleTouchPhase * 0.5f) * 16.5f;
	const FVector RightVec(-Facing.Y, Facing.X, 0.f);

	const FVector DesiredPos(
		PlayerPos.X + Facing.X * ReachCm + RightVec.X * LateralCm,
		PlayerPos.Y + Facing.Y * ReachCm + RightVec.Y * LateralCm,
		TouchlinePitch::BallRadiusCm
	);

	const float Rate = OwnerPlayer->ControlSettlingTime > 0.f ? 12.f : (OwnerPlayer->bIsJockeying ? 30.f : 22.f - RunRatio * 9.f);
	const float Decay = FMath::Exp(-Rate * DeltaTime);

	FVector Pos = GetActorLocation();
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		const float Target = Axis == 0 ? DesiredPos.X : DesiredPos.Y;
		const float PVel = Axis == 0 ? PlayerVel.X : PlayerVel.Y;
		const float BVel = Axis == 0 ? TetherVelocity.X : TetherVelocity.Y;
		const float BPos = Axis == 0 ? Pos.X : Pos.Y;

		const float Offset = BPos - Target + PVel * DeltaTime;
		const float Relative = BVel - PVel;
		const float C = Relative + Rate * Offset;

		const float NextPos = Target + (Offset + C * DeltaTime) * Decay;
		const float NextVel = PVel + (Relative - Rate * C * DeltaTime) * Decay;

		if (Axis == 0) { Pos.X = NextPos; TetherVelocity.X = NextVel; }
		else           { Pos.Y = NextPos; TetherVelocity.Y = NextVel; }
	}
	Pos.Z = TouchlinePitch::BallRadiusCm;
	TetherVelocity.Z = 0.f;

	SetActorLocation(Pos, false, nullptr, ETeleportType::TeleportPhysics);

	// Visually rotate ball proportionally to travel along turf
	const float TravelDist = TetherVelocity.Size2D() * DeltaTime;
	if (TravelDist > 0.01f)
	{
		const FVector MoveDir = TetherVelocity.GetSafeNormal2D();
		const FVector SpinAxis = FVector::CrossProduct(FVector::UpVector, MoveDir);
		const FQuat DeltaRot(SpinAxis, TravelDist / TouchlinePitch::BallRadiusCm);
		BallMesh->AddWorldRotation(DeltaRot);
	}
}

void AFootballBall::UpdateFreeFlightForces(float DeltaTime)
{
	if (!CollisionSphere || !CollisionSphere->IsSimulatingPhysics())
	{
		return;
	}

	const FVector Vel = CollisionSphere->GetPhysicsLinearVelocity();
	const float Speed2D = Vel.Size2D();
	const float Height = GetBallHeightAboveTurf();
	const bool bOnTurf = Height <= 3.f && FMath::Abs(Vel.Z) <= 25.f;

	// Apply Magnus lateral curl force (spin around Z creates force perpendicular to velocity)
	if (FMath::Abs(SpinRate) > 0.005f && Speed2D > 120.f)
	{
		const FVector LateralDir(-Vel.Y, Vel.X, 0.f);
		const float SpinDecay = FMath::Exp((bOnTurf ? -2.4f : -0.42f) * DeltaTime);
		const FVector MagnusAccel = LateralDir * (SpinRate * MagnusStrength);
		CollisionSphere->AddForce(MagnusAccel, NAME_None, true);
		SpinRate *= SpinDecay;
		if (bOnTurf && Speed2D < 280.f)
		{
			SpinRate = 0.f;
		}
	}

	// Exponential air drag vs turf rolling drag
	if (Speed2D > 5.f)
	{
		if (bOnTurf)
		{
			const FVector HorizontalDir = FVector(Vel.X, Vel.Y, 0.f) / Speed2D;
			const FVector RollDecel = -HorizontalDir * (GroundRollForceCm + GroundRollingDrag * Speed2D);
			CollisionSphere->AddForce(RollDecel, NAME_None, true);
		}
		else
		{
			CollisionSphere->AddForce(FVector(-Vel.X, -Vel.Y, 0.f) * AirDragRate, NAME_None, true);
		}
	}
}

float AFootballBall::ComputeRollDistanceCm(float SpeedCm, float DurationSeconds)
{
	const float StopT = FMath::Loge(1.f + SpeedCm / GroundOffsetCm) / GroundDragRate;
	const float T = FMath::Min(DurationSeconds, StopT);
	return (SpeedCm + GroundOffsetCm) * TravelIntegral(GroundDragRate, T) - GroundOffsetCm * T;
}

float AFootballBall::ComputeRequiredRollSpeedCm(float DistanceCm, float DurationSeconds)
{
	const float Denom = FMath::Max(0.001f, TravelIntegral(GroundDragRate, DurationSeconds));
	return (DistanceCm + GroundOffsetCm * DurationSeconds) / Denom - GroundOffsetCm;
}

FVector AFootballBall::SolveShotLaunchVelocity(
	const FVector& Origin,
	const FVector& GoalTarget,
	float DesiredSpeedCm,
	float CurlSpin,
	float TargetHeightCm)
{
	const FVector2D Chord(GoalTarget.X - Origin.X, GoalTarget.Y - Origin.Y);
	const float Distance = FMath::Max(100.f, Chord.Size());
	const float ChordAngle = FMath::Atan2(Chord.Y, Chord.X);
	constexpr float GravityCm = 980.f;
	constexpr float Drag = 0.12f;

	float Flight = FMath::Clamp(
		-FMath::Loge(FMath::Max(0.03f, 1.f - Distance * Drag / FMath::Max(1200.f, DesiredSpeedCm))) / Drag,
		0.08f, 3.6f);
	const float RelTargetZ = TargetHeightCm - (Origin.Z - TouchlinePitch::BallRadiusCm);
	float Vz = (RelTargetZ + 0.5f * GravityCm * Flight * Flight) / Flight;
	float Deflection = 0.f;

	for (int32 Iter = 0; Iter < 3; ++Iter)
	{
		const float Arc = CurlSpin * TravelIntegral(0.42f, Flight);
		const float SimX = DesiredSpeedCm * TravelIntegral(Drag, Flight) * FMath::Cos(Arc * 0.5f);
		const float SimY = DesiredSpeedCm * TravelIntegral(Drag, Flight) * FMath::Sin(Arc * 0.5f);
		const float SimD = FMath::Max(1.f, std::hypot(SimX, SimY));
		Deflection = FMath::Atan2(SimY, SimX);
		Flight = FMath::Clamp(Flight * (Distance / SimD), 0.08f, 3.6f);
		Vz = (RelTargetZ + 0.5f * GravityCm * Flight * Flight) / Flight;
	}

	const float LaunchAngle = ChordAngle - Deflection;
	return FVector(
		FMath::Cos(LaunchAngle) * DesiredSpeedCm,
		FMath::Sin(LaunchAngle) * DesiredSpeedCm,
		Vz);
}
