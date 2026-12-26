#include "FootballerCharacter.h"
#include "FootballBall.h"
#include "FootballerMovementComponent.h"
#include "AthleteVisualComponent.h"
#include "TouchlineAnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlineGameMode.h"
#include "BroadcastCameraActor.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include <cmath>

AFootballerCharacter::AFootballerCharacter(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UFootballerMovementComponent>(ACharacter::CharacterMovementComponentName))
{
	PrimaryActorTick.bCanEverTick = true;

	GetCapsuleComponent()->InitCapsuleSize(34.f, 90.f);
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_PhysicsBody, ECR_Ignore);
	// Bodies meet in TouchlinePlayerContact.cpp, softly; capsules would stop each other dead.
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);

	// Footballers are never possessed (the GameMode drives them), so movement must run without a controller
	GetCharacterMovement()->bRunPhysicsWithNoController = true;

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

	// Flat quads: their materials draw the marks, keep the ring on the turf and turn the arrow to the camera.
	static ConstructorHelpers::FObjectFinder<UStaticMesh> PlaneFinder(TEXT("/Engine/BasicShapes/Plane.Plane"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> RingFinder(TEXT("/Game/Touchline/M_PlayerRing.M_PlayerRing"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> ArrowFinder(TEXT("/Game/Touchline/M_PlayerArrow.M_PlayerArrow"));
	auto MakeMarker = [this](const TCHAR* Name, UMaterialInterface* Material, float Height, float Size)
	{
		UStaticMeshComponent* Marker = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		Marker->SetupAttachment(RootComponent);
		Marker->SetStaticMesh(PlaneFinder.Object);
		Marker->SetMaterial(0, Material);
		Marker->SetRelativeLocation(FVector(0.f, 0.f, Height));
		Marker->SetRelativeScale3D(FVector(Size));
		Marker->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Marker->SetCastShadow(false);
		Marker->SetVisibility(false);
		return Marker;
	};
	SelectionRingMesh = MakeMarker(TEXT("SelectionRingMesh"), RingFinder.Object, -88.f, 1.5f);
	SelectionArrowMesh = MakeMarker(TEXT("SelectionArrowMesh"), ArrowFinder.Object, 124.f, 1.f);

	static ConstructorHelpers::FObjectFinder<UMaterialInterface> BasicMatFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (BasicMatFinder.Succeeded())
	{
		PlaceholderBodyMesh->SetMaterial(0, BasicMatFinder.Object);
	}
}

void AFootballerCharacter::BeginPlay()
{
	Super::BeginPlay();

	// The pose is worked out after BallAction has moved on, so limbs and ball meet in the same frame.
	GetMesh()->AddTickPrerequisiteActor(this);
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

	UpdateSweat(DeltaTime);
	if (bIsSelectedByHuman) FadeMarks(DeltaTime);
	UpdateLiveliness(DeltaTime);

	if (BallAction.Motion != EFootballerMotion::None)
	{
		BallAction.Age += DeltaTime;
		if (!BallAction.IsActive()) BallAction = FBallAction();
	}

	if (QueuedAction.bValid)
	{
		QueuedAction.TimeToLive -= DeltaTime;
		if (QueuedAction.TimeToLive <= 0.f)
		{
			QueuedAction.bValid = false;
		}
	}

	bSlideLunge = CurrentMotion == EFootballerMotion::SlideTackle && Slide.Speed(Slide.Age) >= FFootballSlide::ContactSpeed;

	if (Stamina < 0.04f) bExhausted = true;
	if (Stamina > 0.35f) bExhausted = false;

	NormalizedSpeed = GetVelocity().Size2D() / TouchlinePitch::SprintSpeedCm;
}

void AFootballerCharacter::InitializeIdentity(int32 InPlayerId, ETouchlineTeam InTeam, const FPlayerAttributes& InAttributes)
{
	PlayerId = InPlayerId;
	Team = InTeam;
	Attributes = InAttributes;
	SetupAppearance();
	RefreshTeamVisualColors();
}

void AFootballerCharacter::ResetForRestart(const FVector& WorldPos, const FVector& FacingDir)
{
	SetActorLocation(FVector(WorldPos.X, WorldPos.Y, 90.f), false, nullptr, ETeleportType::TeleportPhysics);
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
	bSlideLunge = false;
	Slide = FFootballSlide();
	BeforeMove = GetActorLocation();
	DiveTimer = 0.f;
	DiveDelay = 0.f;
	PlanRefreshTimer = 0.f;
	PassAndMoveTimer = 0.f;
	ChallengeCommitTimer = 0.f;
	QueuedAction.bValid = false;
	CurrentMotion = EFootballerMotion::None;
	MotionTimer = 0.f;
	BallAction = FBallAction();
	bChasingBall = false;
	bStickOnlyAims = false;
	RunBeforeKick = FVector2D::ZeroVector;
	RunIntentCm = FVector::ZeroVector;
	DesiredVelocityCm = FVector::ZeroVector;
	WindUpPower = 0.f;
}

void AFootballerCharacter::SetHumanSelectedVisual(bool bSelected)
{
	bIsSelectedByHuman = bSelected;
	SelectionRingMesh->SetVisibility(bSelected && !bSentOff);
	SelectionArrowMesh->SetVisibility(bSelected && !bSentOff);
}

void AFootballerCharacter::FadeMarks(float DeltaTime)
{
	const ABroadcastCameraActor* Camera = GetWorld()->GetAuthGameMode<ATouchlineGameMode>()->GetBroadcastCamera();
	const float Wanted = (Camera && Camera->Director.IsReplay()) || IsDown() || CurrentMotion == EFootballerMotion::KeeperDive ? 0.f : 1.f;
	if (MarksShown == Wanted) return;
	MarksShown = FMath::FInterpConstantTo(MarksShown, Wanted, DeltaTime, 5.f);
	for (UStaticMeshComponent* Marker : { SelectionRingMesh.Get(), SelectionArrowMesh.Get() })
	{
		if (auto* Material = Cast<UMaterialInstanceDynamic>(Marker->GetMaterial(0))) Material->SetScalarParameterValue(TEXT("Show"), MarksShown);
	}
}

void AFootballerCharacter::StartBallAction(const FBallAction& Action)
{
	BallAction = Action;
	TriggerMotion(Action.Motion, Action.Duration - Action.Age);
}

void AFootballerCharacter::TriggerMotion(EFootballerMotion Motion, float DurationSeconds)
{
	CurrentMotion = Motion;
	MotionTimer = DurationSeconds;
}
