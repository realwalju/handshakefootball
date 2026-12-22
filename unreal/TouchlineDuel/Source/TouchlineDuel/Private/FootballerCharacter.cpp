#include "FootballerCharacter.h"
#include "FootballBall.h"
#include "AthleteVisualComponent.h"
#include "TouchlineAnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlineGameMode.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include <cmath>

AFootballerCharacter::AFootballerCharacter()
{
	PrimaryActorTick.bCanEverTick = true;

	GetCapsuleComponent()->InitCapsuleSize(34.f, 90.f);
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Ignore);

	UCharacterMovementComponent* MoveComp = GetCharacterMovement();
	// Footballers are never possessed (the GameMode drives them), so movement must run without a controller
	MoveComp->bRunPhysicsWithNoController = true;
	MoveComp->bOrientRotationToMovement = true;
	MoveComp->RotationRate = FRotator(0.f, 480.f, 0.f);
	MoveComp->MaxWalkSpeed = TouchlinePitch::JogSpeedCm;
	MoveComp->MaxAcceleration = 1800.f;
	MoveComp->BrakingDecelerationWalking = 2200.f;
	MoveComp->GroundFriction = 7.5f;
	MoveComp->bRequestedMoveUseAcceleration = true;

	bUseControllerRotationYaw = false;

	PlaceholderBodyMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PlaceholderBodyMesh"));
	PlaceholderBodyMesh->SetupAttachment(RootComponent);
	PlaceholderBodyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PlaceholderBodyMesh->SetRelativeLocation(FVector(0.f, 0.f, -5.f));
	PlaceholderBodyMesh->SetRelativeScale3D(FVector(0.42f, 0.42f, 1.55f));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> CylinderFinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	if (CylinderFinder.Succeeded())
	{
		PlaceholderBodyMesh->SetStaticMesh(CylinderFinder.Object);
	}

	PlaceholderBodyMesh->SetVisibility(false);
	PlaceholderBodyMesh->SetHiddenInGame(true);

	AthleteVisual = CreateDefaultSubobject<UAthleteVisualComponent>(TEXT("AthleteVisual"));
	AthleteVisual->SetupAttachment(GetCapsuleComponent());

	SelectionRingMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SelectionRingMesh"));
	SelectionRingMesh->SetupAttachment(RootComponent);
	SelectionRingMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SelectionRingMesh->SetRelativeLocation(FVector(0.f, 0.f, -86.f));
	SelectionRingMesh->SetRelativeScale3D(FVector(1.05f, 1.05f, 0.03f));
	SelectionRingMesh->SetVisibility(false);

	if (CylinderFinder.Succeeded())
	{
		SelectionRingMesh->SetStaticMesh(CylinderFinder.Object);
	}

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> BasicMatFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (BasicMatFinder.Succeeded())
	{
		PlaceholderBodyMesh->SetMaterial(0, BasicMatFinder.Object);
		SelectionRingMesh->SetMaterial(0, BasicMatFinder.Object);
	}
}

void AFootballerCharacter::BeginPlay()
{
	Super::BeginPlay();

	// Use the motion-captured mannequin when its assets are present, otherwise keep the built-in figure.
	if (GetMesh() && !GetMesh()->GetSkeletalMeshAsset())
	{
		if (USkeletalMesh* Mannequin = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Characters/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin.SKM_UEFN_Mannequin")))
		{
			GetMesh()->SetSkeletalMeshAsset(Mannequin);
			GetMesh()->SetRelativeLocationAndRotation(FVector(0.f, 0.f, -90.f), FRotator(0.f, -90.f, 0.f));
			GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
			if (UMaterialInterface* Kit = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Characters/UEFN_Mannequin/Materials/MI_UEFN_Mannequin_CMC.MI_UEFN_Mannequin_CMC")))
			{
				for (int32 Slot = 0; Slot < GetMesh()->GetNumMaterials(); ++Slot)
				{
					GetMesh()->SetMaterial(Slot, Kit);
				}
			}
			GetMesh()->SetAnimInstanceClass(UTouchlineAnimInstance::StaticClass());
		}
	}

	// Hide primitive placeholder automatically once a real SkeletalMesh (e.g. GASP / Mannequin) is assigned
	if (GetMesh() && GetMesh()->GetSkeletalMeshAsset() != nullptr)
	{
		AthleteVisual->SetVisibility(false, true); // a real skeletal mesh takes over
	}
	RefreshTeamVisualColors();
}

void AFootballerCharacter::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	SkillCooldown = FMath::Max(0.f, SkillCooldown - DeltaTime);
	DispossessedCooldown = FMath::Max(0.f, DispossessedCooldown - DeltaTime);
	ActionCooldown = FMath::Max(0.f, ActionCooldown - DeltaTime);
	TackleCooldown = FMath::Max(0.f, TackleCooldown - DeltaTime);
	PassAndMoveTimer = FMath::Max(0.f, PassAndMoveTimer - DeltaTime);
	PlanRefreshTimer = FMath::Max(0.f, PlanRefreshTimer - DeltaTime);
	CpuDecisionTimer = FMath::Max(0.f, CpuDecisionTimer - DeltaTime);
	ControlSettlingTime = FMath::Max(0.f, ControlSettlingTime - DeltaTime);

	if (MotionTimer > 0.f)
	{
		MotionTimer = FMath::Max(0.f, MotionTimer - DeltaTime);
		if (MotionTimer <= 0.f)
		{
			CurrentMotion = EFootballerMotion::None;
		}
	}

	if (QueuedAction.bValid)
	{
		QueuedAction.TimeToLive -= DeltaTime;
		if (QueuedAction.TimeToLive <= 0.f)
		{
			QueuedAction.bValid = false;
		}
	}

	if (ActiveLungeTime > 0.f)
	{
		ActiveLungeTime = FMath::Max(0.f, ActiveLungeTime - DeltaTime);
	}

	if (Stamina < 0.04f) bExhausted = true;
	if (Stamina > 0.35f) bExhausted = false;

	NormalizedSpeed = GetVelocity().Size2D() / TouchlinePitch::SprintSpeedCm;
}

void AFootballerCharacter::InitializeIdentity(int32 InPlayerId, ETouchlineTeam InTeam, const FPlayerAttributes& InAttributes)
{
	PlayerId = InPlayerId;
	Team = InTeam;
	Attributes = InAttributes;
	RefreshTeamVisualColors();
}

void AFootballerCharacter::ResetForRestart(const FVector& WorldPos, const FVector& FacingDir)
{
	SetActorLocation(WorldPos + FVector(0.f, 0.f, 90.f), false, nullptr, ETeleportType::TeleportPhysics);
	if (!FacingDir.IsNearlyZero())
	{
		SetActorRotation(FacingDir.GetSafeNormal2D().Rotation());
	}
	if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
	{
		MoveComp->StopMovementImmediately();
	}

	bIsJockeying = false;
	bIsSprinting = false;
	bHasBall = false;
	ActionCooldown = 0.f;
	TackleCooldown = 0.f;
	SkillCooldown = 0.f;
	DispossessedCooldown = 0.f;
	ControlSettlingTime = 0.f;
	PossessionTime = 0.f;
	KeeperHoldTime = 0.f;
	ActiveLungeTime = 0.f;
	bSlideLunge = false;
	DiveTimer = 0.f;
	DiveDelay = 0.f;
	PlanRefreshTimer = 0.f;
	PassAndMoveTimer = 0.f;
	ChallengeCommitTimer = 0.f;
	QueuedAction.bValid = false;
	CurrentMotion = EFootballerMotion::None;
	MotionTimer = 0.f;
}

void AFootballerCharacter::SetHumanSelectedVisual(bool bSelected)
{
	bIsSelectedByHuman = bSelected;
	if (SelectionRingMesh)
	{
		SelectionRingMesh->SetVisibility(bSelected && !bSentOff);
	}
}

void AFootballerCharacter::DriveLocomotion(
	const FVector2D& WorldMoveDir,
	bool bRequestSprint,
	bool bRequestJockey,
	AFootballBall* Ball,
	bool bIsHuman,
	float DeltaTime)
{
	if (bSentOff)
	{
		return;
	}

	UCharacterMovementComponent* MoveComp = GetCharacterMovement();
	if (!MoveComp)
	{
		return;
	}

	if (DiveTimer > 0.f)
	{
		DiveTimer = FMath::Max(0.f, DiveTimer - DeltaTime);
		DiveDelay = FMath::Max(0.f, DiveDelay - DeltaTime);
		if (DiveDelay <= 0.f)
		{
			FVector Loc = GetActorLocation();
			const float StepY = FMath::Clamp(DiveTargetYCm - Loc.Y, -600.f * DeltaTime, 600.f * DeltaTime);
			Loc.Y = FMath::Clamp(Loc.Y + StepY, -TouchlinePitch::HalfWidthCm + 90.f, TouchlinePitch::HalfWidthCm - 90.f);
			SetActorLocation(Loc);
		}
		return;
	}

	if (CurrentMotion == EFootballerMotion::SlideTackle && MotionTimer > 0.f)
	{
		MoveComp->bOrientRotationToMovement = false;
		MoveComp->MaxWalkSpeed = 920.f;
		AddMovementInput(GetActorForwardVector(), 0.7f);
		return;
	}

	const bool bCarrying = IsValid(Ball) && Ball->OwnerPlayer == this;
	bHasBall = bCarrying;
	PossessionTime = bCarrying ? (PossessionTime + DeltaTime) : 0.f;
	KeeperHoldTime = (bCarrying && Attributes.Role == EPlayerRole::GK) ? (KeeperHoldTime + DeltaTime) : 0.f;

	FVector2D ClampedDir = WorldMoveDir;
	const float InputMag = ClampedDir.Size();
	if (InputMag > 1.f)
	{
		ClampedDir /= InputMag;
	}

	bIsJockeying = bRequestJockey;
	bIsSprinting = !bIsJockeying && bRequestSprint && !bExhausted && InputMag > 0.05f;

	const float StaminaDrainRate = bIsHuman ? 0.22f : 0.12f;
	const float StaminaRegenRate = bIsHuman ? 0.14f : 0.13f;
	Stamina = FMath::Clamp(Stamina + (bIsSprinting ? -StaminaDrainRate : StaminaRegenRate) * DeltaTime, 0.f, 1.f);

	const float PaceScalar = 0.88f + Attributes.Pace * 0.14f;
	const float ControlSlow = ControlSettlingTime > 0.f ? (ControlSettlingTime > 0.16f ? 0.65f : 0.8f) : 1.f;
	const float TackleSlow = (CurrentMotion == EFootballerMotion::StandTackle && MotionTimer > 0.f) ? 0.45f : 1.f;

	float TargetSpeedCm = TouchlinePitch::JogSpeedCm;
	if (bIsJockeying)
	{
		TargetSpeedCm = bCarrying ? TouchlinePitch::JockeyCarryCm : TouchlinePitch::JockeyDefendCm;
	}
	else if (bCarrying)
	{
		TargetSpeedCm = bIsSprinting ? TouchlinePitch::DribbleSprintCm : TouchlinePitch::DribbleSpeedCm;
	}
	else if (bIsSprinting)
	{
		TargetSpeedCm = TouchlinePitch::SprintSpeedCm;
	}

	MoveComp->MaxWalkSpeed = TargetSpeedCm * PaceScalar * ControlSlow * TackleSlow;

	// Athletic turn curve: high-speed sprinting turns wider than slow dribbling
	const float SpeedRatio = FMath::Clamp(GetVelocity().Size2D() / TouchlinePitch::SprintSpeedCm, 0.f, 1.f);
	const float TurnDegPerSec = bCarrying ? (520.f - SpeedRatio * 300.f) : (600.f - SpeedRatio * 320.f);

	// Weight: quick off the mark, slower to reach top speed, and momentum that carries through turns.
	MoveComp->MaxAcceleration = FMath::Lerp(950.f, 420.f, SpeedRatio);
	MoveComp->BrakingDecelerationWalking = 1000.f;
	MoveComp->GroundFriction = FMath::Lerp(4.5f, 2.0f, SpeedRatio);
	MoveComp->bUseSeparateBrakingFriction = true;
	MoveComp->BrakingFriction = 1.4f;
	MoveComp->RotationRate = FRotator(0.f, TurnDegPerSec, 0.f);

	if (bIsJockeying && IsValid(Ball))
	{
		MoveComp->bOrientRotationToMovement = false;
		const FVector ToBall = (Ball->GetActorLocation() - GetActorLocation()).GetSafeNormal2D();
		if (!ToBall.IsNearlyZero())
		{
			const FRotator DesiredRot = FMath::RInterpTo(GetActorRotation(), ToBall.Rotation(), DeltaTime, 9.f);
			SetActorRotation(DesiredRot);
		}
	}
	else
	{
		MoveComp->bOrientRotationToMovement = true;
	}

	if (InputMag > 0.03f)
	{
		AddMovementInput(FVector(ClampedDir.X, ClampedDir.Y, 0.f), FMath::Min(1.f, InputMag));
	}
}

bool AFootballerCharacter::TryExecuteKick(
	EKickKind Kind,
	const FVector2D& AimWorldDir,
	float Power,
	bool bFinesseModifier,
	AFootballBall* Ball,
	const TArray<AFootballerCharacter*>& AllPlayers,
	UTeamTacticalCoordinator* Coordinator,
	FMatchStats& InOutStats,
	AFootballerCharacter*& OutSwitchReceiver)
{
	OutSwitchReceiver = nullptr;
	if (!IsValid(Ball) || bSentOff || ActionCooldown > 0.f)
	{
		return false;
	}

	Power = FMath::Clamp(Power, 0.15f, 1.f);

	// Queue first-touch actions on an incoming pass
	if (Ball->OwnerPlayer == nullptr && Ball->bHasActivePass && Ball->PassTeam == Team && Ball->IntendedReceiver == this)
	{
		const float DistToBall = FVector::Dist2D(GetActorLocation(), Ball->GetActorLocation());
		if (DistToBall <= Ball->GetBallVelocity().Size2D() * 0.27f + 140.f && Ball->GetBallHeightAboveTurf() <= 150.f)
		{
			QueuedAction = { true, Kind, AimWorldDir, Power, bFinesseModifier, 0.32f };
			return true;
		}
		return false;
	}

	if (Ball->OwnerPlayer != this)
	{
		return false;
	}

	if (ControlSettlingTime > 0.f)
	{
		QueuedAction = { true, Kind, AimWorldDir, Power, bFinesseModifier, 0.32f };
		return true;
	}

	FVector2D Dir = AimWorldDir;
	if (Dir.Size() < 0.1f)
	{
		const FVector Fwd = GetActorForwardVector().GetSafeNormal2D();
		Dir = FVector2D(Fwd.X, Fwd.Y);
	}
	Dir.Normalize();

	const FVector PlayerPos = GetActorLocation();
	const FVector BallPos = Ball->GetActorLocation();
	const FVector Origin = FVector::Dist2D(BallPos, PlayerPos) <= 200.f
		? FVector(BallPos.X, BallPos.Y, TouchlinePitch::BallRadiusCm)
		: FVector(PlayerPos.X + Dir.X * 60.f, PlayerPos.Y + Dir.Y * 60.f, TouchlinePitch::BallRadiusCm);

	const int32 TeamIdx = TouchlinePitch::TeamIndex(Team);
	const float Sign = TouchlinePitch::AttackSign(Team);

	FVector LaunchVel = FVector::ZeroVector;
	float CurlSpin = 0.f;

	if (Kind == EKickKind::Pass || Kind == EKickKind::Through)
	{
		AFootballerCharacter* Target = Coordinator
			? Coordinator->FindBestPassTarget(this, Kind, Dir, Power, AllPlayers, Ball)
			: nullptr;

		if (!Target)
		{
			return false;
		}

		const float BaseDist = FVector::Dist2D(PlayerPos, Target->GetActorLocation());
		float NearestDefDist = 1200.f;
		for (const AFootballerCharacter* Opp : AllPlayers)
		{
			if (IsValid(Opp) && !Opp->bSentOff && Opp->Team != Team)
			{
				NearestDefDist = FMath::Min(NearestDefDist, FVector::Dist2D(Opp->GetActorLocation(), Target->GetActorLocation()));
			}
		}

		const float LeadCm = Kind == EKickKind::Through
			? FMath::Clamp(200.f + Power * 300.f + BaseDist * 0.16f + NearestDefDist * 0.14f, 420.f, 1040.f)
			: 0.f;
		const float ArrivalSec = (Kind == EKickKind::Through
			? FMath::Clamp(0.65f + BaseDist / 3000.f, 0.8f, 1.72f)
			: FMath::Clamp(0.48f + BaseDist / 2550.f, 0.66f, 1.58f)) * (1.14f - Power * 0.3f);
		const float LeadTime = Kind == EKickKind::Through ? FMath::Min(0.35f, ArrivalSec * 0.3f) : FMath::Min(0.52f, ArrivalSec * 0.48f);

		const FVector TargetVel = Target->GetVelocity();
		FVector2D TargetXY(
			Target->GetActorLocation().X + TargetVel.X * LeadTime + Sign * LeadCm,
			Target->GetActorLocation().Y + TargetVel.Y * LeadTime
		);
		TargetXY.X = FMath::Clamp(TargetXY.X, -TouchlinePitch::HalfLengthCm + 150.f, TouchlinePitch::HalfLengthCm - 150.f);
		TargetXY.Y = FMath::Clamp(TargetXY.Y, -TouchlinePitch::HalfWidthCm + 150.f, TouchlinePitch::HalfWidthCm - 150.f);

		FVector2D KickDir = (TargetXY - FVector2D(Origin.X, Origin.Y)).GetSafeNormal();
		const float KickDist = FVector2D::Distance(FVector2D(Origin.X, Origin.Y), TargetXY);
		const float RequiredSpeed = AFootballBall::ComputeRequiredRollSpeedCm(KickDist, ArrivalSec);
		const float FloorSpeed = AFootballBall::ComputeRequiredRollSpeedCm(KickDist, FMath::Clamp(KickDist / 1450.f, 0.45f, 2.6f));
		const float LaunchSpeed = Kind == EKickKind::Through
			? FMath::Clamp(FMath::Max(RequiredSpeed, FloorSpeed), TouchlinePitch::ThroughMinSpeedCm, TouchlinePitch::ThroughMaxSpeedCm)
			: FMath::Clamp(FMath::Max(RequiredSpeed, FloorSpeed), FMath::Min(TouchlinePitch::PassMinSpeedCm, 920.f + KickDist * 0.55f), TouchlinePitch::PassMaxSpeedCm);

		LaunchVel = FVector(KickDir.X * LaunchSpeed, KickDir.Y * LaunchSpeed, 0.f);

		Ball->bHasActivePass = true;
		Ball->PassTeam = Team;
		Ball->IntendedReceiver = Target;
		Ball->PassTargetLocation = FVector(TargetXY.X, TargetXY.Y, 0.f);
		Ball->bPassIsThrough = (Kind == EKickKind::Through);
		Ball->bPassIsLob = false;
		Ball->PassWindowTimer = FMath::Clamp(BaseDist / FMath::Max(1.f, LaunchSpeed) * 2.f + 1.2f, 2.f, 5.f);

		PassAndMoveTimer = 3.6f;
		PassAndMoveTargetCm = FVector(
			FMath::Clamp(PlayerPos.X + Sign * 1000.f, -TouchlinePitch::HalfLengthCm + 400.f, TouchlinePitch::HalfLengthCm - 400.f),
			FMath::Clamp(PlayerPos.Y + (PlayerPos.Y < 0.f ? -380.f : 380.f), -TouchlinePitch::HalfWidthCm + 450.f, TouchlinePitch::HalfWidthCm - 450.f),
			0.f);
		PlanRefreshTimer = 0.f;

		InOutStats.ForTeam(Team).Passes++;
		OutSwitchReceiver = Target;
		Dir = KickDir;
	}
	else if (Kind == EKickKind::Lob)
	{
		AFootballerCharacter* Target = Coordinator
			? Coordinator->FindBestPassTarget(this, EKickKind::Lob, Dir, Power, AllPlayers, Ball)
			: nullptr;

		if (!Target)
		{
			return false;
		}

		const float AttackGoalX = TouchlinePitch::AttackGoalX(Team);
		const bool bIsCross = FMath::Abs(PlayerPos.Y) > 1400.f && FMath::Abs(PlayerPos.X - AttackGoalX) < 4000.f &&
			FMath::Abs(Target->GetActorLocation().X - AttackGoalX) < 2100.f && FMath::Abs(Target->GetActorLocation().Y) < 1750.f;

		const float FlightT = FMath::Clamp(0.85f + FVector::Dist2D(PlayerPos, Target->GetActorLocation()) / 4300.f + (0.55f - Power) * 0.16f, 1.f, 2.1f);
		const FVector TargetVel = Target->GetVelocity();
		FVector2D TargetXY(
			Target->GetActorLocation().X + TargetVel.X * FlightT * 0.6f + (bIsCross ? Sign * 140.f : Sign * FMath::Max(0.f, Sign * TargetVel.X) * 0.3f),
			Target->GetActorLocation().Y + TargetVel.Y * FlightT * 0.6f
		);
		TargetXY.X = FMath::Clamp(TargetXY.X, -TouchlinePitch::HalfLengthCm + 200.f, TouchlinePitch::HalfLengthCm - 200.f);
		TargetXY.Y = FMath::Clamp(TargetXY.Y, -TouchlinePitch::HalfWidthCm + 200.f, TouchlinePitch::HalfWidthCm - 200.f);

		FVector2D KickDir = (TargetXY - FVector2D(Origin.X, Origin.Y)).GetSafeNormal();
		const float DistCm = FVector2D::Distance(FVector2D(Origin.X, Origin.Y), TargetXY);
		const float DragTravel = -std::expm1(-0.12f * FlightT) / 0.12f;
		const float SpeedCm = DistCm / FMath::Max(0.1f, DragTravel);
		const float TargetHeightCm = bIsCross ? 170.f : 40.f;
		const float Vz = (TargetHeightCm + 0.5f * 980.f * FlightT * FlightT) / FlightT;

		if (bIsCross)
		{
			CurlSpin = (PlayerPos.Y < 0.f ? 1.f : -1.f) * Sign * 0.24f;
			const float WindAngle = -CurlSpin * (-std::expm1(-0.42f * FlightT) / 0.42f) * 0.52f;
			const float CosW = FMath::Cos(WindAngle);
			const float SinW = FMath::Sin(WindAngle);
			KickDir = FVector2D(KickDir.X * CosW - KickDir.Y * SinW, KickDir.X * SinW + KickDir.Y * CosW);
		}

		LaunchVel = FVector(KickDir.X * SpeedCm, KickDir.Y * SpeedCm, Vz);

		Ball->bHasActivePass = true;
		Ball->PassTeam = Team;
		Ball->IntendedReceiver = Target;
		Ball->PassTargetLocation = FVector(TargetXY.X, TargetXY.Y, 0.f);
		Ball->bPassIsThrough = false;
		Ball->bPassIsLob = true;
		Ball->PassWindowTimer = FlightT + 1.6f;

		InOutStats.ForTeam(Team).Passes++;
		OutSwitchReceiver = Target;
		Dir = KickDir;
	}
	else // EKickKind::Shoot
	{
		const float AttackGoalX = TouchlinePitch::AttackGoalX(Team);
		float NormalizedAimY = FMath::Clamp(AimWorldDir.Y, -1.f, 1.f);
		if (bFinesseModifier && FMath::Abs(NormalizedAimY) < 0.12f)
		{
			if (FMath::Abs(Origin.Y) > 250.f)
			{
				NormalizedAimY = FMath::Sign(-Origin.Y) * 0.78f;
			}
			else
			{
				const AFootballerCharacter* OppKeeper = nullptr;
				for (const AFootballerCharacter* Q : AllPlayers)
				{
					if (IsValid(Q) && Q->Team != Team && Q->Attributes.Role == EPlayerRole::GK) { OppKeeper = Q; break; }
				}
				NormalizedAimY = (OppKeeper && OppKeeper->GetActorLocation().Y < 0.f) ? 0.78f : -0.78f;
			}
		}
		const float TargetY = NormalizedAimY * 310.f;
		const float SpeedCm = (TouchlinePitch::ShotMinSpeedCm + Power * (TouchlinePitch::ShotMaxSpeedCm - TouchlinePitch::ShotMinSpeedCm)) * (bFinesseModifier ? 0.92f : 1.f);
		const float FlankY = FMath::Abs(Origin.Y);
		const float Flank = FMath::Clamp((FlankY - 350.f) / 1450.f, 0.f, 1.f);

		if (bFinesseModifier)
		{
			if (FlankY > 250.f)
			{
				const float Inward = -Sign * FMath::Sign(-Origin.Y);
				const bool bNearPull = NormalizedAimY * (-Origin.Y) < -0.45f;
				CurlSpin = (bNearPull ? -Inward : Inward) * (0.64f + Power * 0.28f);
			}
			else
			{
				CurlSpin = -Sign * (NormalizedAimY >= 0.f ? 1.f : -1.f) * (0.62f + Power * 0.26f);
			}
		}
		else if (Power < 0.94f)
		{
			if (FlankY > 350.f)
			{
				const float Inward = -Sign * FMath::Sign(-Origin.Y);
				const bool bNearPull = NormalizedAimY * (-Origin.Y) < -0.35f;
				CurlSpin = (bNearPull ? -Inward : Inward) * (0.24f + Flank * 0.26f) * (1.f - 0.45f * Power);
			}
			else
			{
				CurlSpin = Sign * NormalizedAimY * 0.34f * (1.f - Power);
			}
		}

		const float TargetHeightCm = bFinesseModifier
			? FMath::Clamp(35.f + Power * 135.f + FMath::Max(0.f, Power - 0.92f) * 850.f, 20.f, 320.f)
			: FMath::Clamp(30.f + Power * 130.f + FMath::Max(0.f, Power - 0.85f) * 1100.f, 10.f, 600.f);

		LaunchVel = AFootballBall::SolveShotLaunchVelocity(Origin, FVector(AttackGoalX, TargetY, 0.f), SpeedCm, CurlSpin, TargetHeightCm);
		Dir = FVector2D(LaunchVel.X, LaunchVel.Y).GetSafeNormal();

		InOutStats.ForTeam(Team).Shots++;
		if (FMath::Abs(TargetY) < TouchlinePitch::GoalHalfWidthCm && TargetHeightCm < TouchlinePitch::CrossbarHeightCm)
		{
			InOutStats.ForTeam(Team).OnTarget++;
		}
	}

	if (Coordinator)
	{
		Ball->OffsideFlaggedPlayerIds = Coordinator->ComputeOffsidePlayerIds(Team, this, AllPlayers, Ball);
	}

	SetActorRotation(FVector(Dir.X, Dir.Y, 0.f).Rotation());
	Ball->ReleaseForKick(Origin, LaunchVel, CurlSpin, Kind == EKickKind::Shoot, bFinesseModifier, this, 0.025f);
	ActionCooldown = 0.28f;
	bHasBall = false;
	TriggerMotion(Kind == EKickKind::Lob ? EFootballerMotion::Lob : EFootballerMotion::Kick, Kind == EKickKind::Lob ? 0.38f : 0.32f);
	return true;
}

bool AFootballerCharacter::TryBodyFeint(const FVector2D& AimWorldDir, AFootballBall* Ball)
{
	if (!IsValid(Ball) || Ball->OwnerPlayer != this || bSentOff || SkillCooldown > 0.f || Stamina < 0.08f)
	{
		return false;
	}

	FVector2D Dir = AimWorldDir;
	if (Dir.Size() < 0.1f)
	{
		const FVector Fwd = GetActorForwardVector().GetSafeNormal2D();
		Dir = FVector2D(Fwd.X, Fwd.Y);
	}
	Dir.Normalize();

	SkillCooldown = 0.95f;
	Stamina = FMath::Max(0.f, Stamina - 0.08f);
	SetActorRotation(FVector(Dir.X, Dir.Y, 0.f).Rotation());

	if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
	{
		MoveComp->Velocity = FVector(Dir.X, Dir.Y, 0.f) * (TouchlinePitch::DribbleSprintCm * 1.12f);
	}

	TriggerMotion(EFootballerMotion::Feint, 0.34f);
	return true;
}

bool AFootballerCharacter::TryTackle(
	bool bSlide,
	const FVector2D& AimWorldDir,
	AFootballBall* Ball,
	const TArray<AFootballerCharacter*>& AllPlayers,
	ATouchlineGameMode* GameMode)
{
	if (!IsValid(Ball) || bSentOff || TackleCooldown > 0.f)
	{
		return false;
	}
	if (IsValid(Ball->OwnerPlayer) && Ball->OwnerPlayer->Team == Team)
	{
		return false;
	}

	if (bSlide)
	{
		const FVector DeltaBall = Ball->GetActorLocation() - GetActorLocation();
		FVector2D Dir = AimWorldDir.Size() > 0.15f
			? AimWorldDir.GetSafeNormal()
			: FVector2D(DeltaBall.X, DeltaBall.Y).GetSafeNormal();
		SetActorRotation(FVector(Dir.X, Dir.Y, 0.f).Rotation());
		if (UCharacterMovementComponent* MoveComp = GetCharacterMovement())
		{
			MoveComp->Velocity = FVector(Dir.X, Dir.Y, 0.f) * 920.f;
		}
		Stamina = FMath::Max(0.f, Stamina - 0.12f);
		TackleCooldown = 1.15f;
		ActionCooldown = 0.42f;
		ActiveLungeTime = 0.28f;
		bSlideLunge = true;
		TriggerMotion(EFootballerMotion::SlideTackle, 0.52f);
	}
	else
	{
		TackleCooldown = 0.85f;
		ActionCooldown = 0.16f;
		ActiveLungeTime = (IsValid(Ball->OwnerPlayer) && Ball->OwnerPlayer->Team != Team) ? 0.16f : 0.f;
		bSlideLunge = false;
		TriggerMotion(EFootballerMotion::StandTackle, 0.40f);
	}

	ChallengeCommitTimer = 0.f;
	if (GameMode)
	{
		GameMode->ResolveChallenge(this, bSlide);
	}
	return true;
}

void AFootballerCharacter::TriggerMotion(EFootballerMotion Motion, float DurationSeconds)
{
	CurrentMotion = Motion;
	MotionTimer = DurationSeconds;
}

void AFootballerCharacter::RefreshTeamVisualColors()
{
	if (AthleteVisual)
	{
		const bool bKeeper = Attributes.Role == EPlayerRole::GK;
		const bool bCoral = Team == ETouchlineTeam::Coral;
		const FLinearColor Shirt = bKeeper
			? (bCoral ? FLinearColor(0.89f, 0.75f, 0.31f) : FLinearColor(0.47f, 0.81f, 0.35f))
			: (bCoral ? FLinearColor(0.72f, 0.035f, 0.025f) : FLinearColor(0.11f, 0.42f, 0.80f));
		const FLinearColor Shorts = bCoral ? FLinearColor(0.9f, 0.9f, 0.88f) : FLinearColor(0.03f, 0.06f, 0.18f);
		static const FLinearColor Skins[] = { {0.72f,0.48f,0.33f}, {0.48f,0.28f,0.16f}, {0.22f,0.11f,0.06f}, {0.60f,0.38f,0.24f} };
		static const FLinearColor Hairs[] = { {0.02f,0.015f,0.01f}, {0.12f,0.06f,0.02f}, {0.55f,0.38f,0.12f} };
		const int32 Seed = FMath::Abs(PlayerId);
		AthleteVisual->SetKit(Shirt, Shorts, Skins[Seed % 4], Hairs[(Seed / 2) % 3], Attributes.SquadNumber, bKeeper);

		if (GetMesh() && GetMesh()->GetSkeletalMeshAsset())
		{
			for (int32 Slot = 0; Slot < GetMesh()->GetNumMaterials(); ++Slot)
			{
				if (UMaterialInstanceDynamic* Material = GetMesh()->CreateDynamicMaterialInstance(Slot))
				{
					Material->SetVectorParameterValue(TEXT("Primary Color"), Shirt);
					Material->SetVectorParameterValue(TEXT("Secondary Color"), Shorts);
				}
			}
		}
	}

	if (!PlaceholderBodyMesh || !SelectionRingMesh)
	{
		return;
	}

	const FLinearColor KitColor = Attributes.Role == EPlayerRole::GK
		? (Team == ETouchlineTeam::Coral ? FLinearColor(0.89f, 0.75f, 0.31f) : FLinearColor(0.47f, 0.81f, 0.35f))
		: (Team == ETouchlineTeam::Coral ? FLinearColor(0.94f, 0.43f, 0.33f) : FLinearColor(0.55f, 0.80f, 0.92f));

	if (UMaterialInstanceDynamic* DynMat = PlaceholderBodyMesh->CreateDynamicMaterialInstance(0))
	{
		DynMat->SetVectorParameterValue(TEXT("Color"), KitColor);
		DynMat->SetVectorParameterValue(TEXT("BaseColor"), KitColor);
	}

	if (UMaterialInstanceDynamic* RingMat = SelectionRingMesh->CreateDynamicMaterialInstance(0))
	{
		const FLinearColor RingColor = Team == ETouchlineTeam::Coral ? FLinearColor(0.84f, 0.96f, 0.51f) : FLinearColor(0.48f, 0.88f, 1.0f);
		RingMat->SetVectorParameterValue(TEXT("Color"), RingColor);
		RingMat->SetVectorParameterValue(TEXT("BaseColor"), RingColor);
	}
}
