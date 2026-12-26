#include "BroadcastCameraActor.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "TouchlineGameMode.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<float> CVarHands(TEXT("td.Camera.Hands"), 5.2f, TEXT("How quickly the operator follows play."));
	TAutoConsoleVariable<float> CVarZoom(TEXT("td.Camera.Zoom"), 1.f, TEXT("Scales the size of the players."));

	/** One seat for the operator, and how big players are kept from there. */
	struct FGantry
	{
		float Back;			// distance from the middle of the pitch, cm
		float Height;
		float FollowAlong;	// how much of the play's movement the seat itself makes, the rest is panning
		float FollowAcross;
		float Scale;		// of the players in the picture
	};
	constexpr FGantry Television{ 6000.f, 2600.f, 0.85f, 0.5f, 1.f };
	constexpr FGantry LowSide{ 4700.f, 1150.f, 0.92f, 0.75f, 1.25f };

	constexpr float PictureAspect = 16.f / 9.f;
	constexpr float PlayerHeightCm = 182.f;
}

ABroadcastCameraActor::ABroadcastCameraActor()
{
	PrimaryActorTick.bCanEverTick = true;

	CameraComponent = CreateDefaultSubobject<UCameraComponent>(TEXT("CameraComponent"));
	CameraComponent->FieldOfView = 32.f;
	RootComponent = CameraComponent;
}

void ABroadcastCameraActor::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	bool bCut = Operate(DeltaTime, !bInitialized);
	FCameraView View = GetOperatorView();
	if (const auto* Match = GetWorld()->GetAuthGameMode<ATouchlineGameMode>())
	{
		constexpr float SeeItSettled = 1.f;
		const bool bWas = PenaltyHold > 0.f;
		const bool bNew = Match->IsPenaltyInPicture();
		if (bNew)
		{
			PenaltyHold = SeeItSettled;
			PenaltySide = TouchlinePitch::AttackSign(Match->GetPenalty()->Team);
		}
		else if (Match->Phase == EMatchPhase::Goal && bWas && !Director.IsReplay()) PenaltyHold = SeeItSettled;	// until the scorer is shown
		else PenaltyHold = Match->Phase == EMatchPhase::Playing || Match->Phase == EMatchPhase::SetPiece ? PenaltyHold - DeltaTime : 0.f;
		if (PenaltyHold > 0.f) View = GetPenaltyView();
		bCut |= bWas != PenaltyHold > 0.f;
	}
	if (auto* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>(); Game && IsValid(TrackedBall))
	{
		const bool bInterrupted = Director.Direct(*Game, DeltaTime, View);
		bCut = Director.HasCut() || (bCut && !bInterrupted);
	}
	Show(View, bCut);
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
	ShowNow();
}

void ABroadcastCameraActor::SnapToTargets()
{
	PenaltyHold = 0.f;
	Operate(0.f, true);
	ShowNow();
}

void ABroadcastCameraActor::ShowNow()
{
	if (Director.IsLive()) Show(PenaltyHold > 0.f ? GetPenaltyView() : GetOperatorView(), true);
}

bool ABroadcastCameraActor::IsHuman(const AFootballerCharacter* Player) const
{
	const auto* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	return IsValid(Player) && !Player->bSentOff && Game && Game->IsHumanControlled(Player);
}

bool ABroadcastCameraActor::Operate(float DeltaTime, bool bSnap)
{
	if (!IsValid(TrackedBall)) return bSnap;
	bInitialized = true;

	const FVector BallPos = TrackedBall->GetActorLocation();
	const AFootballerCharacter* Carrier = TrackedBall->OwnerPlayer;
	const float Hands = CVarHands.GetValueOnGameThread();
	const float Late = 4.f / Hands;

	// Follow whoever has the ball rather than its every touch, and otherwise where the ball is going.
	FVector Subject = Carrier ? Carrier->GetActorLocation() + Carrier->GetVelocity() * Late : TrackedBall->LocationIn(Late);
	const FVector Now = Carrier ? Carrier->GetActorLocation() : BallPos;
	Subject.Z = 0.f;

	// The ball was put down somewhere else: cut there if it is far off.
	if (FVector::Dist2D(BallPos, LastSubject) > 900.f && FVector::Dist2D(BallPos, Focus.Value) > 1500.f) bSnap = true;
	LastSubject = BallPos;
	if (bSnap) Subject = FVector(Now.X, Now.Y, 0.f);

	const ETouchlineTeam Attackers = Carrier ? Carrier->Team : TrackedBall->LastTouchTeam;
	const float Side = TouchlinePitch::AttackSign(Attackers);
	const float ToGoal = TouchlinePitch::HalfLengthCm - Now.X * Side;

	// Closer near a goal, wider while a long ball is on its way.
	const float Flight = Carrier ? 0.f : FVector::Dist2D(BallPos, TrackedBall->LocationIn(1.4f));
	const float Near = FMath::SmoothStep(1500.f, 3000.f, static_cast<float>(TouchlinePitch::HalfLengthCm - FMath::Abs(Now.X)));
	float Size = FMath::Lerp(0.095f, 0.084f, Near) - 0.014f * FMath::SmoothStep(1200.f, 2600.f, Flight);

	float Peak = 0.f;
	for (const float Ahead : { 0.f, 0.5f, 1.f })
	{
		Peak = FMath::Max(Peak, static_cast<float>(TrackedBall->LocationIn(Ahead).Z));
	}
	Size *= 1.f - 0.2f * FMath::SmoothStep(500.f, 2000.f, Peak);

	// People need to see the player they are steering.
	FVector Aim = Subject;
	for (const AFootballerCharacter* Player : { PrimaryTrackedPlayer.Get(), SecondaryTrackedPlayer.Get() })
	{
		if (!IsHuman(Player) || Player == Carrier) continue;
		FVector Apart = Player->GetActorLocation() - Now;
		Apart.Z = 0.f;
		Aim += (Apart * 0.35f).GetClampedToMaxSize(800.f);
		const float Spread = FMath::Max(FMath::Abs(Apart.X), FMath::Abs(Apart.Y) * 1.2f);
		Size -= 0.012f * FMath::SmoothStep(1000.f, 2400.f, static_cast<float>(Spread));
	}
	Size = FMath::Max(Size, 0.066f);
	Aim.X = FMath::Clamp(Aim.X, -TouchlinePitch::HalfLengthCm + 900.f, TouchlinePitch::HalfLengthCm - 900.f);
	Aim.Y = FMath::Clamp(Aim.Y, -TouchlinePitch::HalfWidthCm + 900.f, TouchlinePitch::HalfWidthCm - 800.f);

	// Hurry when play is running out of the picture.
	const float HalfWidth = 0.5f * PlayerHeightCm * PictureAspect / FMath::Max(0.05f, PlayerSize.Value);
	const float Off = FMath::Max(FMath::Abs(Now.X - Focus.Value.X) / HalfWidth, FMath::Abs(Now.Y - Focus.Value.Y) / (1.2f * HalfWidth));
	const float Rate = Hands * (1.f + 0.8f * FMath::SmoothStep(0.45f, 1.f, Off));

	const float RoomTarget = Side * 380.f * FMath::SmoothStep(900.f, 2400.f, ToGoal);
	if (bSnap)
	{
		Focus.Snap(Aim);
		Room.Snap(RoomTarget);
		PlayerSize.Snap(Size);
		Lift.Snap(0.45f * FMath::Max(0.f, Peak - 250.f));
	}
	else
	{
		Focus.Step(Aim, Rate, DeltaTime);
		Room.Step(RoomTarget, 2.6f, DeltaTime);
		PlayerSize.Step(Size, 3.6f, DeltaTime);
		Lift.Step(0.45f * FMath::Max(0.f, Peak - 250.f), 7.f, DeltaTime);
	}

	// A thunderous shot or the ball against the frame shakes the gantry for a moment.
	const BallPhysics::Contact& Hit = TrackedBall->GetLastContact();
	const float Blow = (Hit.Events & BallPhysics::HitFrame) ? Hit.Speed / 25.f
		: (Hit.Events & BallPhysics::Played) && TrackedBall->bIsActiveShot ? (TrackedBall->GetBallVelocity().Size() / 100.f - 26.f) / 6.f : 0.f;
	Clock += DeltaTime;
	SinceKnock += DeltaTime;
	if (Blow > 0.1f)
	{
		Knock = FMath::Min(Blow, 1.f);
		SinceKnock = 0.f;
	}
	return bSnap;
}

FCameraView ABroadcastCameraActor::GetOperatorView() const
{
	if (CameraMode == ECameraViewMode::FullPitch)
	{
		const FVector From(0.f, 8800.f, 10000.f);
		return { From, (-From).Rotation(), FullPitchFov };
	}

	const FGantry& Seat = CameraMode == ECameraViewMode::Sideline ? LowSide : Television;
	const FVector Middle = Focus.Value + FVector(Room.Value, 0.f, 0.f);
	const FVector From(Middle.X * Seat.FollowAlong, Seat.Back + Middle.Y * Seat.FollowAcross, Seat.Height);
	const FVector Look = Middle + FVector(0.f, 0.f, 60.f + Lift.Value) - From;

	// The lens is set so that a player at the focus fills the wanted share of the picture.
	const float Distance = FVector::Dist(From, Middle);
	const float Upright = FVector::Dist2D(From, Middle) / Distance;
	const float Size = PlayerSize.Value * Seat.Scale * CVarZoom.GetValueOnGameThread();
	const float Fov = 2.f * FMath::RadiansToDegrees(FMath::Atan(PlayerHeightCm * Upright * PictureAspect / (2.f * Distance * Size)));

	// Hands are never perfectly still.
	FRotator Rotation = Look.Rotation();
	const float Shake = Knock * FMath::Exp(-7.f * SinceKnock) * FMath::Sin(52.f * SinceKnock);
	Rotation.Yaw += Fov * 0.0005f * (FMath::Sin(Clock * 1.31f) + 0.6f * FMath::Sin(Clock * 2.93f + 1.f));
	Rotation.Pitch += Fov * (0.0004f * (FMath::Sin(Clock * 1.73f + 2.f) + 0.6f * FMath::Sin(Clock * 3.37f)) + 0.0045f * Shake);
	return { From, Rotation, Fov };
}

FCameraView ABroadcastCameraActor::GetPenaltyView() const
{
	const float Line = TouchlinePitch::HalfLengthCm;
	const FVector From(PenaltySide * (Line - TouchlinePitch::PenaltySpotCm - 820.f), PenaltySide * 215.f, 205.f);
	const FVector At(PenaltySide * Line, PenaltySide * -45.f, 92.f);
	return { From, (At - From).Rotation(), 46.f };
}

void ABroadcastCameraActor::Show(const FCameraView& View, bool bCut)
{
	SetActorLocationAndRotation(View.From, View.Aim);
	CameraComponent->SetFieldOfView(View.Fov);

	if (!bCut) return;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		// Nothing of the last picture may smear into this one.
		if (APlayerCameraManager* Manager = It->Get()->PlayerCameraManager) Manager->SetGameCameraCutThisFrame();
	}
}
