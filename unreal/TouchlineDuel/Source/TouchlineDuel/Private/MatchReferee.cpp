#include "MatchReferee.h"
#include "AthleteVisualComponent.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"

namespace
{
	constexpr float CapsuleZ = 90.f;
	constexpr float DiagonalCm = 1450.f;
	constexpr float MinBallGapCm = 420.f;
	constexpr float LaneGapCm = 360.f;
	constexpr float PlayerGapCm = 220.f;
	constexpr float PitchMarginCm = 180.f;
	constexpr float CardStandCm = 180.f;
	constexpr float CardCutAwayCm = 500.f;
	constexpr float MaxSpeedCm = 680.f;
	constexpr float AccelCm = 820.f;

	float Ease(float From, float To, float Time)
	{
		return FMath::SmoothStep(0.f, 1.f, FMath::Clamp((Time - From) / (To - From), 0.f, 1.f));
	}

	FVector DiagonalSpot(const FVector& BallPos)
	{
		const FVector Across(
			-FMath::Clamp(BallPos.X / 2500.0, -1.0, 1.0) * 900.0,
			-FMath::Clamp(BallPos.Y / 1800.0, -1.0, 1.0) * 1100.0 - 450.0,
			0.0);
		FVector Way = Across.GetSafeNormal2D();
		if (Way.IsNearlyZero()) Way = FVector(-0.5, -0.866, 0.0);
		return FVector(BallPos.X, BallPos.Y, 0.0) + Way * DiagonalCm;
	}
}

AMatchReferee::AMatchReferee()
{
	PrimaryActorTick.bCanEverTick = false;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	BodyMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("BodyMesh"));
	BodyMesh->SetupAttachment(Root);
	BodyMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	BodyMesh->SetGenerateOverlapEvents(false);
	BodyMesh->SetCanEverAffectNavigation(false);

	Figure = CreateDefaultSubobject<UAthleteVisualComponent>(TEXT("Figure"));
	Figure->SetupAttachment(Root);

	Card = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Card"));
	Card->SetupAttachment(Root);
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CubeFinder(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> MatFinder(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (CubeFinder.Succeeded()) Card->SetStaticMesh(CubeFinder.Object);
	if (MatFinder.Succeeded()) Card->SetMaterial(0, MatFinder.Object);
	Card->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Card->SetGenerateOverlapEvents(false);
	Card->SetCanEverAffectNavigation(false);
	Card->SetCastShadow(false);
	Card->SetHiddenInGame(true);
}

void AMatchReferee::BeginPlay()
{
	Super::BeginPlay();
	Dress();

	if (BodyMesh->GetSkeletalMeshAsset())
	{
		Card->AttachToComponent(BodyMesh, FAttachmentTransformRules::KeepRelativeTransform, TEXT("hand_r"));
		Card->SetUsingAbsoluteScale(true);
		Card->SetRelativeLocationAndRotation(FVector(-14.f, 0.f, 0.f), FRotator::ZeroRotator);
		Card->SetRelativeScale3D(FVector(0.15f, 0.01f, 0.105f));
	}
	else if (USceneComponent* Hand = Figure->RightHand())
	{
		Card->AttachToComponent(Hand, FAttachmentTransformRules::KeepRelativeTransform);
		Card->SetUsingAbsoluteScale(true);
		Card->SetRelativeLocationAndRotation(FVector(0.f, 0.f, -100.f), FRotator::ZeroRotator);
		Card->SetRelativeScale3D(FVector(0.01f, 0.105f, 0.15f));
	}
	Card->SetHiddenInGame(true);
}

void AMatchReferee::ResetPosition(const FVector& Ball)
{
	FVector Spot = DiagonalSpot(Ball);
	Spot.X = FMath::Clamp<double>(Spot.X, -TouchlinePitch::HalfLengthCm + PitchMarginCm, TouchlinePitch::HalfLengthCm - PitchMarginCm);
	Spot.Y = FMath::Clamp<double>(Spot.Y, -TouchlinePitch::HalfWidthCm + PitchMarginCm, TouchlinePitch::HalfWidthCm - PitchMarginCm);
	SetActorLocation(FVector(Spot.X, Spot.Y, CapsuleZ), false, nullptr, ETeleportType::TeleportPhysics);
	FVector ToBall = (FVector(Ball.X, Ball.Y, 0.0) - Spot).GetSafeNormal2D();
	if (ToBall.IsNearlyZero()) ToBall = FVector::ForwardVector;
	SetActorRotation(ToBall.Rotation());
	Pace = FVector::ZeroVector;
	Focus = Ball + FVector(0.f, 0.f, 25.f);
	WhistleTime = -1.f;
	Signal = FRefereeSignal();
	SetActorHiddenInGame(false);
	Card->SetHiddenInGame(true);
}

void AMatchReferee::Whistle(const FVector& Direction, bool bAtSpot)
{
	FVector Way = Direction.GetSafeNormal2D();
	if (Way.IsNearlyZero()) Way = GetActorForwardVector().GetSafeNormal2D();
	PointWay = bAtSpot ? (Way + FVector(0.f, 0.f, -0.32f)).GetSafeNormal() : Way;
	WhistleTime = 0.f;
}

void AMatchReferee::Book(AFootballerCharacter& Player, bool bSecond)
{
	if (Offender.IsValid() && Offender.Get() != &Player) FinishBooking();

	Offender = &Player;
	bSecondYellow = bSecond;
	CardTime = 0.f;
	WhistleTime = -1.f;
	Signal = FRefereeSignal();
	Pace = FVector::ZeroVector;

	Player.bBeingBooked = true;
	Player.DesiredVelocityCm = FVector::ZeroVector;
	Player.BallAction = FBallAction();
	Player.QueuedAction.bValid = false;
	Player.bChasingBall = false;
	Player.DiveTimer = Player.DiveDelay = 0.f;
	Player.MotionTimer = 0.f;
	Player.CurrentMotion = EFootballerMotion::None;
	Player.WindUpPower = 0.f;
	if (UCharacterMovementComponent* Move = Player.GetCharacterMovement()) Move->StopMovementImmediately();

	const FVector PlayerPos(Player.GetActorLocation().X, Player.GetActorLocation().Y, 0.0);
	const FVector Here(GetActorLocation().X, GetActorLocation().Y, 0.0);
	FVector Away = Here - PlayerPos;
	if (Away.Size2D() < 120.0) Away = -PlayerPos;
	Approach = Away.GetSafeNormal2D();
	if (Approach.IsNearlyZero()) Approach = FVector(0.0, -1.0, 0.0);

	Mark = PlayerPos + Approach * CardStandCm;
	Mark.X = FMath::Clamp(Mark.X, -TouchlinePitch::HalfLengthCm + 120.0, TouchlinePitch::HalfLengthCm - 120.0);
	Mark.Y = FMath::Clamp(Mark.Y, -TouchlinePitch::HalfWidthCm + 120.0, TouchlinePitch::HalfWidthCm - 120.0);
	const FVector Adjusted = (Mark - PlayerPos).GetSafeNormal2D();
	if (!Adjusted.IsNearlyZero()) Approach = Adjusted;

	if (FVector::Dist2D(Here, PlayerPos) > CardCutAwayCm)
	{
		FVector Start = PlayerPos + Approach * CardCutAwayCm;
		Start.X = FMath::Clamp(Start.X, -TouchlinePitch::HalfLengthCm + 100.0, TouchlinePitch::HalfLengthCm - 100.0);
		Start.Y = FMath::Clamp(Start.Y, -TouchlinePitch::HalfWidthCm + 100.0, TouchlinePitch::HalfWidthCm - 100.0);
		SetActorLocation(FVector(Start.X, Start.Y, CapsuleZ), false, nullptr, ETeleportType::TeleportPhysics);
	}
	SetActorRotation((-Approach).Rotation());
	Player.SetActorRotation(Approach.Rotation());
	Focus = Player.GetActorLocation() + FVector(0.f, 0.f, 68.f);

	const bool bShowRedNow = Player.bSentOff && !bSecondYellow;
	if (UMaterialInstanceDynamic* Mat = Card->CreateDynamicMaterialInstance(0))
	{
		Mat->SetVectorParameterValue(TEXT("Color"), bShowRedNow ? FLinearColor(1.5f, 0.05f, 0.04f) : FLinearColor(1.45f, 1.05f, 0.02f));
	}
	Card->SetHiddenInGame(true);
}

FVector AMatchReferee::KeepClear(const FVector& Place, const FVector& Camera) const
{
	const AFootballerCharacter* Player = Offender.Get();
	if (!Player) return Place;
	const FVector Middle = (Player->GetActorLocation() + Mark) * 0.5 * FVector(1.0, 1.0, 0.0);
	const FVector Behind = (Middle - Camera).GetSafeNormal2D();
	const FVector Off = (Place - Middle) * FVector(1.0, 1.0, 0.0);
	const FVector Across(-Behind.Y, Behind.X, 0.0);
	const double Deep = Off | Behind, Wide = Off | Across;
	if (Deep > 380.0 || Deep < -900.0 || FMath::Abs(Wide) > 420.0) return Place;
	return Middle + Behind * 420.0 + Across * (FMath::Abs(Wide) < 260.0 ? (Wide < 0.0 ? -260.0 : 260.0) : Wide);
}

void AMatchReferee::FinishBooking()
{
	if (AFootballerCharacter* Player = Offender.Get())
	{
		Player->bBeingBooked = false;
		Player->DesiredVelocityCm = FVector::ZeroVector;
		if (Player->bSentOff)
		{
			Player->SetActorHiddenInGame(true);
			Player->SetActorEnableCollision(false);
		}
	}
	Offender.Reset();
	CardTime = 0.f;
	bSecondYellow = false;
	Signal.Reach = 0.f;
	Signal.Lift = 0.f;
	Card->SetHiddenInGame(true);
}

void AMatchReferee::Step(const ATouchlineGameMode& Match, float Dt)
{
	if (Dt <= 0.f) return;
	if (AFootballerCharacter* Player = Offender.Get())
	{
		GiveCard(*Player, Dt);
		return;
	}

	FollowPlay(Match, Dt);

	if (WhistleTime >= 0.f)
	{
		WhistleTime += Dt;
		const float Up = Ease(0.f, 0.22f, WhistleTime);
		const float Down = Ease(1.2f, 1.6f, WhistleTime);
		Signal.PointWeight = Up * (1.f - Down);
		const FVector Local = GetActorTransform().InverseTransformVectorNoScale(PointWay);
		Signal.Point = Local.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
		if (WhistleTime >= 1.6f)
		{
			WhistleTime = -1.f;
			Signal.PointWeight = 0.f;
		}
	}
	else
	{
		Signal.PointWeight = 0.f;
	}
	Signal.Reach = 0.f;
	Signal.Lift = 0.f;
	Card->SetHiddenInGame(true);
}

void AMatchReferee::FollowPlay(const ATouchlineGameMode& Match, float Dt)
{
	const AFootballBall* Ball = Match.GetBall();
	if (!Ball) return;

	const FVector BallLoc = Ball->GetActorLocation();
	const FVector Ball2D(BallLoc.X, BallLoc.Y, 0.0);
	const FVector Here(GetActorLocation().X, GetActorLocation().Y, 0.0);
	// He keeps to his side of the ball, and drifts towards the diagonal.
	const FVector Own = Here - Ball2D;
	const FVector Way = (Own.GetSafeNormal2D() + (DiagonalSpot(Ball2D) - Ball2D).GetSafeNormal2D() * 0.6).GetSafeNormal2D();
	FVector Target = Ball2D + Way * FMath::Clamp(Own.Size2D(), 1200.0, 1800.0);

	// Step out of active passing lanes.
	if (Ball->bHasActivePass)
	{
		const FVector End2D(Ball->PassTargetLocation.X, Ball->PassTargetLocation.Y, 0.0);
		const FVector OnLine = FMath::ClosestPointOnSegment(Target, Ball2D, End2D);
		const FVector Off = Target - OnLine;
		if (Off.Size2D() < LaneGapCm)
		{
			FVector Side = Off.Size2D() > 10.0 ? Off.GetSafeNormal2D() : FVector(-(End2D - Ball2D).Y, (End2D - Ball2D).X, 0.0).GetSafeNormal2D();
			if (Side.IsNearlyZero()) Side = FVector(0.0, -1.0, 0.0);
			Target = OnLine + Side * (LaneGapCm + 90.0);
		}
	}

	// Never crowd the ball.
	const FVector FromBall = Target - Ball2D;
	if (FromBall.Size2D() < MinBallGapCm)
	{
		FVector Out = FromBall.GetSafeNormal2D();
		if (Out.IsNearlyZero()) Out = FVector(0.0, -1.0, 0.0);
		Target = Ball2D + Out * (MinBallGapCm + 40.0);
	}
	FVector Push = FVector::ZeroVector;
	const FVector NowFromBall = Here - Ball2D;
	if (NowFromBall.Size2D() < MinBallGapCm)
	{
		FVector Out = NowFromBall.GetSafeNormal2D();
		if (Out.IsNearlyZero()) Out = FVector(0.0, -1.0, 0.0);
		Push += Out * 520.0;
	}

	// Sidestep nearby players.
	for (const AFootballerCharacter* Other : Match.GetPlayers())
	{
		if (!IsValid(Other) || Other->bSentOff) continue;
		const FVector Away = Here - FVector(Other->GetActorLocation().X, Other->GetActorLocation().Y, 0.0);
		const double Dist = Away.Size2D();
		if (Dist < PlayerGapCm)
		{
			const double Weight = (PlayerGapCm - Dist) / PlayerGapCm;
			FVector Out = Away.GetSafeNormal2D();
			if (Out.IsNearlyZero()) Out = FVector(0.0, -1.0, 0.0);
			Push += Out * (420.0 * Weight);
		}
	}

	Target.X = FMath::Clamp<double>(Target.X, -TouchlinePitch::HalfLengthCm + PitchMarginCm, TouchlinePitch::HalfLengthCm - PitchMarginCm);
	Target.Y = FMath::Clamp<double>(Target.Y, -TouchlinePitch::HalfWidthCm + PitchMarginCm, TouchlinePitch::HalfWidthCm - PitchMarginCm);

	if (const FPenaltyKick* Penalty = Match.GetPenalty())
	{
		// By the corner of the goal area, out of the picture of it.
		const double Sign = TouchlinePitch::AttackSign(Penalty->Team);
		Target = FVector(Sign * (TouchlinePitch::HalfLengthCm - 700.0), Here.Y < 0.0 ? -1250.0 : 1250.0, 0.0);
		if (Match.IsPenaltyInPicture() && FMath::Abs(Here.Y) < 1000.0)
		{
			SetActorLocation(FVector(Target.X, Target.Y, CapsuleZ), false, nullptr, ETeleportType::TeleportPhysics);
			Pace = FVector::ZeroVector;
			return;
		}
	}

	const FVector ToTarget = Target - Here;
	const float Dist = static_cast<float>(ToTarget.Size2D());
	const float Speed = Dist > 65.f ? FMath::Clamp(Dist * 1.15f, 180.f, MaxSpeedCm) : 0.f;
	const FVector Wanted = Match.Phase == EMatchPhase::Ended ? FVector::ZeroVector : (ToTarget.GetSafeNormal2D() * Speed + Push).GetClampedToMaxSize2D(MaxSpeedCm);

	Pace = FMath::VInterpConstantTo(Pace, Wanted, Dt, AccelCm);
	Pace.Z = 0.0;
	FVector Next = Here + Pace * Dt;
	Next.X = FMath::Clamp(Next.X, -TouchlinePitch::HalfLengthCm + 80.0, TouchlinePitch::HalfLengthCm - 80.0);
	Next.Y = FMath::Clamp(Next.Y, -TouchlinePitch::HalfWidthCm + 80.0, TouchlinePitch::HalfWidthCm - 80.0);
	SetActorLocation(FVector(Next.X, Next.Y, CapsuleZ));

	// Nobody runs far backwards.
	const FVector LookAt = Pace.Size2D() > 330.0 ? Pace.GetSafeNormal2D() : (Ball2D - Next).GetSafeNormal2D();
	if (!LookAt.IsNearlyZero())
	{
		SetActorRotation(FMath::RInterpTo(GetActorRotation(), LookAt.Rotation(), Dt, 7.f));
	}
	Focus = BallLoc + FVector(0.f, 0.f, 20.f);
}

void AMatchReferee::GiveCard(AFootballerCharacter& Player, float Dt)
{
	CardTime += Dt;
	const float Time = CardTime - RunUp;
	const FVector PlayerPos(Player.GetActorLocation().X, Player.GetActorLocation().Y, 0.0);
	const FVector Here(GetActorLocation().X, GetActorLocation().Y, 0.0);

	// Close to the mark, ease to a halt facing the offender.
	const FVector ToMark = Mark - Here;
	const float Dist = static_cast<float>(ToMark.Size2D());
	const float RunSpeed = Dist > 12.f ? FMath::Clamp(Dist * 3.8f, 140.f, 620.f) : 0.f;
	Pace = FMath::VInterpConstantTo(Pace, ToMark.GetSafeNormal2D() * RunSpeed, Dt, 1200.f);
	Pace.Z = 0.0;
	const FVector Next = Here + Pace * Dt;
	SetActorLocation(FVector(Next.X, Next.Y, CapsuleZ));

	const FVector ToPlayer = (PlayerPos - Next).GetSafeNormal2D();
	if (!ToPlayer.IsNearlyZero())
	{
		SetActorRotation(FMath::RInterpTo(GetActorRotation(), ToPlayer.Rotation(), Dt, 12.f));
	}
	Focus = Player.GetActorLocation() + FVector(0.f, 0.f, 68.f);

	// Yellow: reach, raise, hold 1.1 s, lower. Second yellow: yellow, then red held 1.1 s.
	float Reach = 0.f;
	float Lift = 0.f;
	bool bRed = Player.bSentOff && !bSecondYellow;
	if (bSecondYellow)
	{
		if (Time < 1.75f)
		{
			Reach = Ease(0.28f, 0.48f, Time);
			Lift = Ease(0.48f, 0.72f, Time) * (1.f - Ease(1.52f, 1.74f, Time));
			bRed = false;
		}
		else
		{
			Reach = 1.f - Ease(3.38f, 3.58f, Time);
			Lift = Ease(1.80f, 2.04f, Time) * (1.f - Ease(3.14f, 3.38f, Time));
			bRed = true;
		}
	}
	else
	{
		Reach = Ease(0.28f, 0.48f, Time) * (1.f - Ease(2.30f, 2.55f, Time));
		Lift = Ease(0.48f, 0.78f, Time) * (1.f - Ease(1.88f, 2.24f, Time));
	}

	Signal.PointWeight = 0.f;
	Signal.Reach = Reach;
	Signal.Lift = Lift;
	if (UMaterialInstanceDynamic* Mat = Card->CreateDynamicMaterialInstance(0))
	{
		Mat->SetVectorParameterValue(TEXT("Color"), bRed ? FLinearColor(1.5f, 0.05f, 0.04f) : FLinearColor(1.45f, 1.05f, 0.02f));
	}
	Card->SetHiddenInGame(Lift <= 0.08f || Reach <= 0.1f);

	// Sent-off player walks off toward the nearer touchline once the card has been shown.
	const float WalkAt = bSecondYellow ? 2.75f : 1.70f;
	if (Player.bSentOff && Time >= WalkAt)
	{
		const double Side = PlayerPos.Y >= 0.0 ? 1.0 : -1.0;
		const FVector ExitDir(0.0, Side, 0.0);
		Player.DesiredVelocityCm = ExitDir * 220.0;
		const FVector Walked = PlayerPos + Player.DesiredVelocityCm * Dt;
		Player.SetActorLocation(FVector(Walked.X, Walked.Y, CapsuleZ));
		Player.SetActorRotation(FMath::RInterpTo(Player.GetActorRotation(), ExitDir.Rotation(), Dt, 8.f));
		if (FMath::Abs(Walked.Y) > TouchlinePitch::HalfWidthCm + 80.0)
		{
			Player.SetActorHiddenInGame(true);
		}
	}
	else
	{
		Player.DesiredVelocityCm = FVector::ZeroVector;
		if (!ToPlayer.IsNearlyZero())
		{
			Player.SetActorRotation(FMath::RInterpTo(Player.GetActorRotation(), (-ToPlayer).Rotation(), Dt, 12.f));
		}
	}
}
