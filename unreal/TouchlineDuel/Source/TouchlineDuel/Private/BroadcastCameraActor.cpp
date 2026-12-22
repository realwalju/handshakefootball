#include "BroadcastCameraActor.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "Camera/CameraComponent.h"
#include <cmath>

ABroadcastCameraActor::ABroadcastCameraActor()
{
	PrimaryActorTick.bCanEverTick = true;

	CameraComponent = CreateDefaultSubobject<UCameraComponent>(TEXT("CameraComponent"));
	CameraComponent->FieldOfView = BroadcastFov;

	// Television-style grade: soft motion blur and bloom, grounded contact shadows, richer colour.
	FPostProcessSettings& Post = CameraComponent->PostProcessSettings;
	// The floodlit, sunlit pitch blows out on default auto exposure.
	Post.bOverride_AutoExposureBias = true;
	Post.AutoExposureBias = -0.55f;
	Post.bOverride_MotionBlurAmount = true;
	Post.MotionBlurAmount = 0.35f;
	Post.bOverride_BloomIntensity = true;
	Post.BloomIntensity = 0.5f;
	Post.bOverride_AmbientOcclusionIntensity = true;
	Post.AmbientOcclusionIntensity = 0.7f;
	Post.bOverride_VignetteIntensity = true;
	Post.VignetteIntensity = 0.3f;
	Post.bOverride_ColorSaturation = true;
	Post.ColorSaturation = FVector4(1.06, 1.06, 1.06, 1.0);
	Post.bOverride_ColorContrast = true;
	Post.ColorContrast = FVector4(1.08, 1.08, 1.08, 1.0);
	RootComponent = CameraComponent;
}

void ABroadcastCameraActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UpdateCameraTransform(DeltaTime, !bInitialized);
	bInitialized = true;
}

void ABroadcastCameraActor::CycleCameraMode()
{
	switch (CameraMode)
	{
	case ECameraViewMode::Broadcast:
		CameraMode = ECameraViewMode::Sideline;
		break;
	case ECameraViewMode::Sideline:
		CameraMode = ECameraViewMode::FullPitch;
		break;
	case ECameraViewMode::FullPitch:
	default:
		CameraMode = ECameraViewMode::Broadcast;
		break;
	}
}

void ABroadcastCameraActor::SnapToTargets()
{
	UpdateCameraTransform(0.016f, true);
	bInitialized = true;
}

void ABroadcastCameraActor::UpdateCameraTransform(float DeltaTime, bool bSnap)
{
	if (CameraMode == ECameraViewMode::FullPitch)
	{
		CameraComponent->SetFieldOfView(FullPitchFov);
		const FVector FullPos(0.f, 8800.f, 10000.f);
		const FVector LookDir = (FVector::ZeroVector - FullPos).GetSafeNormal();
		SetActorLocationAndRotation(FullPos, LookDir.Rotation());
		return;
	}

	CameraComponent->SetFieldOfView(BroadcastFov);

	const FVector BallPos = IsValid(TrackedBall) ? TrackedBall->GetActorLocation() : FVector::ZeroVector;
	FVector AnchorPos = BallPos;

	if (IsValid(TrackedBall) && IsValid(TrackedBall->IntendedReceiver))
	{
		AnchorPos = TrackedBall->IntendedReceiver->GetActorLocation();
	}
	else if (IsValid(PrimaryTrackedPlayer))
	{
		AnchorPos = PrimaryTrackedPlayer->GetActorLocation();
		if (IsValid(SecondaryTrackedPlayer))
		{
			AnchorPos = FMath::Lerp(AnchorPos, SecondaryTrackedPlayer->GetActorLocation(), 0.35f);
		}
	}

	// Weighted focus from view-3d.js matchFrame() converted to cm
	FVector TargetFocus(
		BallPos.X * 0.65f + AnchorPos.X * 0.35f,
		BallPos.Y * 0.65f + AnchorPos.Y * 0.35f,
		0.f
	);
	TargetFocus.X = BallPos.X + FMath::Clamp(TargetFocus.X - BallPos.X, -500.f, 500.f);
	TargetFocus.Y = BallPos.Y + FMath::Clamp(TargetFocus.Y - BallPos.Y, -400.f, 400.f);
	TargetFocus.X = FMath::Clamp(TargetFocus.X, -TouchlinePitch::HalfLengthCm + 500.f, TouchlinePitch::HalfLengthCm - 500.f);
	TargetFocus.Y = FMath::Clamp(TargetFocus.Y, -TouchlinePitch::HalfWidthCm + 500.f, TouchlinePitch::HalfWidthCm - 500.f);

	const float Spread = FMath::Max(FMath::Abs(BallPos.X - AnchorPos.X) / 1.6f, FMath::Abs(BallPos.Y - AnchorPos.Y));
	const float RawDist = FMath::Max(3800.f, Spread * 2.f + 2800.f);
	const float DesiredDist = 3800.f + 1300.f * std::tanh((RawDist - 3800.f) / 2000.f);

	const FVector MotionVel = IsValid(TrackedBall) ? TrackedBall->GetBallVelocity() : FVector::ZeroVector;
	const FVector DesiredLook(
		FMath::Clamp(MotionVel.X * 0.22f, -400.f, 400.f),
		FMath::Clamp(MotionVel.Y * 0.15f, -220.f, 220.f),
		0.f
	);

	if (bSnap)
	{
		SmoothedFocus = TargetFocus;
		SmoothedLookAhead = DesiredLook;
		SmoothedDistanceCm = DesiredDist;
	}
	else
	{
		const float LagCm = FVector::Dist2D(SmoothedFocus, TargetFocus);
		const float FocusSpeed = 3.6f + FMath::Min(6.f, LagCm * 0.0033f);
		SmoothedFocus = FMath::VInterpTo(SmoothedFocus, TargetFocus, DeltaTime, FocusSpeed);
		SmoothedLookAhead = FMath::VInterpTo(SmoothedLookAhead, DesiredLook, DeltaTime, 2.8f);
		SmoothedDistanceCm = FMath::FInterpTo(SmoothedDistanceCm, DesiredDist, DeltaTime, 3.5f);
	}

	const FVector LookTarget = SmoothedFocus + SmoothedLookAhead;
	FVector CamPos;
	FVector FinalTarget = LookTarget;

	if (CameraMode == ECameraViewMode::Sideline)
	{
		const float HeightCm = IsValid(TrackedBall) ? TrackedBall->GetBallHeightAboveTurf() : 0.f;
		const float D = 2500.f + FMath::Max(0.f, SmoothedDistanceCm - 3800.f) * 1.18f + FMath::Max(0.f, HeightCm - 200.f) * 2.f;
		FinalTarget.Z = 70.f + FMath::Max(0.f, HeightCm - 100.f) * 0.28f;
		CamPos = FVector(FinalTarget.X, FinalTarget.Y + D, D * 0.39f);
	}
	else
	{
		const float D = SmoothedDistanceCm * 1.3f - 1250.f;
		CamPos = FVector(FinalTarget.X, FinalTarget.Y + D * 1.08f, D * 0.47f);
	}

	const FRotator LookRot = (FinalTarget - CamPos).Rotation();
	SetActorLocationAndRotation(CamPos, LookRot);
}
