#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "Components/SphereComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "HAL/IConsoleManager.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	// Overridable at launch (-dpcvars=td.Ball.Drag=1.1) so tuning runs need no rebuild.
	TAutoConsoleVariable<float> CVarDrag(TEXT("td.Ball.Drag"), 1.f, TEXT("Scales air resistance."));
	TAutoConsoleVariable<float> CVarLift(TEXT("td.Ball.Lift"), 1.f, TEXT("Scales how much spin bends the ball."));
	TAutoConsoleVariable<float> CVarBounce(TEXT("td.Ball.Bounce"), 0.63f, TEXT("Vertical restitution on turf."));
	TAutoConsoleVariable<float> CVarGrip(TEXT("td.Ball.Grip"), 0.45f, TEXT("Sliding friction on turf."));
	TAutoConsoleVariable<float> CVarRoll(TEXT("td.Ball.Roll"), 0.88f, TEXT("Rolling resistance on turf, m/s^2."));

	constexpr float StepsPerSecond = 240.f;
}

AFootballBall::AFootballBall()
{
	PrimaryActorTick.bCanEverTick = true;

	CollisionSphere = CreateDefaultSubobject<USphereComponent>(TEXT("CollisionSphere"));
	CollisionSphere->InitSphereRadius(TouchlinePitch::BallRadiusCm);
	CollisionSphere->SetCollisionEnabled(ECollisionEnabled::NoCollision);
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

void AFootballBall::BeginPlay()
{
	Super::BeginPlay();
	SetupVisual();
}

void AFootballBall::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	PickupLockTimer = FMath::Max(0.f, PickupLockTimer - DeltaTime);
	SinceTouched += DeltaTime;

	if (bHasActivePass)
	{
		PassWindowTimer -= DeltaTime;
		if (PassWindowTimer <= 0.f || OwnerPlayer != nullptr)
		{
			bHasActivePass = false;
			IntendedReceiver = nullptr;
		}
		// Whoever has been brought down does not get there any more.
		if (IntendedReceiver && (IntendedReceiver->bSentOff || IntendedReceiver->IsDown())) IntendedReceiver = nullptr;
	}

	LastContact = BallPhysics::Contact();
	if (ATouchlineGameMode* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>())
	{
		Game->StepBallPlay(DeltaTime);
	}
}

void AFootballBall::SetPossession(AFootballerCharacter* NewOwner, float LockSeconds)
{
	OwnerPlayer = NewOwner;
	PickupLockTimer = LockSeconds;
	bInHands = false;
	bIsActiveShot = false;
	bIsFinesseShot = false;
	bHasActivePass = false;
	IntendedReceiver = nullptr;
	OffsideFlaggedPlayerIds.Empty();

	if (NewOwner != nullptr)
	{
		LastTouchPlayer = NewOwner;
		LastTouchTeam = NewOwner->Team;
	}
}

void AFootballBall::Play(AFootballerCharacter* By, const FVector& VelocityCm, const FVector& SpinRadPerSec, bool bKeepsControl)
{
	const BallPhysics::Vec Before = Motion.Vel;
	Motion.Vel = BallFromWorld(VelocityCm);
	Motion.Spin = { SpinRadPerSec.X, SpinRadPerSec.Y, SpinRadPerSec.Z };
	Motion.bGrounded = VelocityCm.Z < 40.f && Motion.Pos.Z < TouchlinePitch::BallRadiusCm * 0.01 + 0.01;
	LastContact.Add(BallPhysics::Played, (Motion.Vel - Before).Size(), Motion.Pos);
	PathLocations.Reset();
	SinceTouched = 0.f;

	// Whatever it was before, a pass or a shot or a restart, that is over.
	SetPossession(bKeepsControl ? By : nullptr, 0.f);
	bDirectRestart = false;
	if (By != nullptr)
	{
		LastTouchPlayer = By;
		LastTouchTeam = By->Team;
	}
}

void AFootballBall::ReleaseForKick(
	const FVector& LaunchOrigin,
	const FVector& LaunchVelocityCm,
	const FVector& SpinRadPerSec,
	bool bShot,
	bool bFinesse,
	AFootballerCharacter* Kicker,
	float LockSeconds)
{
	Motion.Pos = BallFromWorld(LaunchOrigin);
	Motion.bInNet = false;
	Play(Kicker, LaunchVelocityCm, SpinRadPerSec, false);
	PickupLockTimer = LockSeconds;
	bIsActiveShot = bShot;
	bIsFinesseShot = bShot && bFinesse;
	Place();
}

void AFootballBall::TakeInHands(AFootballerCharacter* Keeper)
{
	LastContact.Add(BallPhysics::Played, Motion.Vel.Size(), Motion.Pos);
	SetPossession(Keeper, 0.f);
	bInHands = true;
	SinceTouched = 0.f;
}

void AFootballBall::ResetBallAt(const FVector& Spot)
{
	SetPossession(nullptr, 0.f);
	bDirectRestart = false;
	SinceTouched = 0.f;

	Motion = BallPhysics::State();
	Motion.Pos = BallFromWorld(FVector(Spot.X, Spot.Y, TouchlinePitch::BallRadiusCm));
	Motion.bGrounded = true;
	Place(ETeleportType::TeleportPhysics);
}

void AFootballBall::Place(ETeleportType Jump)
{
	PathLocations.Reset();
	SetActorLocation(BallToWorld(Motion.Pos), false, nullptr, Jump);
}

FVector AFootballBall::GetBallVelocity() const
{
	return BallToWorld(Motion.Vel);
}

void AFootballBall::ReadPath(const TArray<FVector>& Samples, float Seconds, FVector& Out) const
{
	if (PathLocations.IsEmpty())
	{
		PathVelocities.Reset();
		PathLocations.Add(BallToWorld(Motion.Pos));
		PathVelocities.Add(BallToWorld(Motion.Vel));
		int32 Step = 0;
		BallPhysics::Forecast(GetTuning(), GetPitch(), Motion, PathSeconds, [this, &Step](double, const BallPhysics::State& S, const BallPhysics::Contact&)
		{
			if (++Step % 2 == 0)
			{
				PathLocations.Add(BallToWorld(S.Pos));
				PathVelocities.Add(BallToWorld(S.Vel));
			}
			return true;
		}, 0.5 * PathStep);
	}
	const float At = FMath::Clamp(Seconds / PathStep, 0.f, Samples.Num() - 1.f);
	const int32 Low = FMath::FloorToInt32(At);
	Out = FMath::Lerp(Samples[Low], Samples[FMath::Min(Low + 1, Samples.Num() - 1)], At - Low);
}

FVector AFootballBall::LocationIn(float Seconds) const
{
	FVector Out;
	ReadPath(PathLocations, Seconds, Out);
	return Out;
}

FVector AFootballBall::VelocityIn(float Seconds) const
{
	FVector Out;
	ReadPath(PathVelocities, Seconds, Out);
	return Out;
}

const BallPhysics::Tuning& AFootballBall::GetTuning()
{
	static BallPhysics::Tuning Tuning;
	static uint64 Frame = MAX_uint64;
	if (Frame != GFrameCounter)
	{
		Frame = GFrameCounter;
		const BallPhysics::Tuning Base;
		Tuning.Radius = TouchlinePitch::BallRadiusCm * 0.01;
		Tuning.DragSlow = Base.DragSlow * CVarDrag.GetValueOnGameThread();
		Tuning.DragFast = Base.DragFast * CVarDrag.GetValueOnGameThread();
		Tuning.LiftScale = Base.LiftScale * CVarLift.GetValueOnGameThread();
		Tuning.LiftMax = Base.LiftMax * CVarLift.GetValueOnGameThread();
		Tuning.Bounce = CVarBounce.GetValueOnGameThread();
		Tuning.Grip = CVarGrip.GetValueOnGameThread();
		Tuning.RollResistance = CVarRoll.GetValueOnGameThread();
	}
	return Tuning;
}

const BallPhysics::Pitch& AFootballBall::GetPitch()
{
	static const BallPhysics::Pitch Pitch = []
	{
		BallPhysics::Pitch P;
		P.HalfLength = TouchlinePitch::HalfLengthCm * 0.01;
		P.HalfWidth = TouchlinePitch::HalfWidthCm * 0.01;
		P.GoalHalfWidth = TouchlinePitch::GoalHalfWidthCm * 0.01;
		P.GoalHeight = TouchlinePitch::CrossbarHeightCm * 0.01;
		P.PostRadius = TouchlinePitch::GoalPostRadiusCm * 0.01;
		P.NetDepth = TouchlinePitch::NetDepthCm * 0.01;
		P.NetTopDepth = TouchlinePitch::NetTopDepthCm * 0.01;
		P.BoardX = TouchlinePitch::BoardXCm * 0.01;
		P.BoardY = TouchlinePitch::BoardYCm * 0.01;
		P.BoardHeight = TouchlinePitch::BoardHeightCm * 0.01;
		return P;
	}();
	return Pitch;
}

float AFootballBall::GetBallHeightAboveTurf() const
{
	return FMath::Max(0.f, GetActorLocation().Z - TouchlinePitch::BallRadiusCm);
}

AFootballerCharacter* AFootballBall::Advance(float Elapsed, float Seconds, TConstArrayView<FBallObstacle> Obstacles)
{
	if (Seconds <= 0.f) return nullptr;
	if (bInHands && IsValid(OwnerPlayer))
	{
		FollowHands(Seconds);
		return nullptr;
	}

	AFootballerCharacter* CameOff = nullptr;
	const int32 Steps = FMath::Clamp(FMath::CeilToInt32(Seconds * StepsPerSecond - 0.01f), 1, 48);
	const float Dt = Seconds / Steps;
	for (int32 i = 0; i < Steps; ++i)
	{
		const BallPhysics::Vec Before = Motion.Pos;
		const BallPhysics::Contact Hit = BallPhysics::Step(GetTuning(), GetPitch(), Motion, Dt);
		LastContact.Events |= Hit.Events;
		if (Hit.Speed > LastContact.Speed)
		{
			LastContact.Speed = Hit.Speed;
			LastContact.Point = Hit.Point;
		}
		const float Now = Elapsed + i * Dt;
		for (const FBallObstacle& Part : Obstacles)
		{
			BallPhysics::Limb Limb;
			Limb.A = BallFromWorld(Part.A + Part.VelocityA * Now);
			Limb.B = BallFromWorld(Part.B + Part.VelocityB * Now);
			Limb.MoveA = BallFromWorld(Part.VelocityA * Dt);
			Limb.MoveB = BallFromWorld(Part.VelocityB * Dt);
			Limb.Radius = Part.RadiusCm * 0.01;
			Limb.Bounce = Part.Bounce;
			if (const double Speed = BallPhysics::HitLimb(GetTuning(), Motion, Before, Limb, Dt); Speed > 0.0)
			{
				LastContact.Add(BallPhysics::HitBody, Speed, Motion.Pos);
				CameOff = Part.Player;
			}
		}
	}
	if (CameOff) SinceTouched = 0.f;
	Place();

	const FVector Spin(Motion.Spin.X, Motion.Spin.Y, Motion.Spin.Z);
	const float Angle = Spin.Size() * Seconds;
	if (Angle > 0.0001f) BallMesh->AddWorldRotation(FQuat(Spin.GetSafeNormal(), Angle));
	return CameOff;
}

void AFootballBall::FollowHands(float DeltaTime)
{
	// Gathered in rather than snapped to the gloves.
	const FVector Here = GetActorLocation();
	const FVector Next = FMath::VInterpTo(Here + OwnerPlayer->GetVelocity() * DeltaTime, OwnerPlayer->GetHandsLocation(), DeltaTime, 13.f);
	Motion = BallPhysics::State();
	Motion.Pos = BallFromWorld(Next);
	Motion.Vel = BallFromWorld((Next - Here) / DeltaTime);
	Place();
}

float AFootballBall::ComputeRollDistanceCm(float SpeedCm, float DurationSeconds)
{
	BallPhysics::State S;
	S.Vel = { SpeedCm * 0.01, 0.0, 0.0 };
	S.Spin = { 0.0, S.Vel.X / GetTuning().Radius, 0.0 };
	S.bGrounded = true;
	BallPhysics::Pitch Open;
	Open.HalfLength = Open.BoardX = Open.BoardY = 1.e6;
	double Distance = 0.0;
	BallPhysics::Forecast(GetTuning(), Open, S, DurationSeconds, [&Distance](double, const BallPhysics::State& N, const BallPhysics::Contact&)
	{
		Distance = N.Pos.X;
		return N.Vel.X > 0.0;
	}, 1.0 / 60.0);
	return static_cast<float>(Distance * 100.0);
}

bool AFootballBall::IsHeadedForGoal(float AttackSign) const
{
	const BallPhysics::Pitch& Pitch = GetPitch();
	bool bGoal = false;
	BallPhysics::Forecast(GetTuning(), Pitch, Motion, 4.0, [&](double, const BallPhysics::State& S, const BallPhysics::Contact&)
	{
		if (S.Pos.X * AttackSign < Pitch.HalfLength) return true;
		bGoal = FMath::Abs(S.Pos.Y) < Pitch.GoalHalfWidth && S.Pos.Z < Pitch.GoalHeight;
		return false;
	});
	return bGoal;
}
