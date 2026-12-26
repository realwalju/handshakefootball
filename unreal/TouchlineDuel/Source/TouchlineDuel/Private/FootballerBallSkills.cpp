// What a footballer does with the ball: touches, passes, shots, headers, throws, feints and tackles.
#include "BallPlay.h"
#include "FootballBall.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlineGameMode.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "HAL/IConsoleManager.h"

namespace
{
	TAutoConsoleVariable<float> CVarTouchTime(TEXT("td.Play.TouchTime"), 0.85f, TEXT("Scales the time between dribble touches."));
	TAutoConsoleVariable<float> CVarTurnReach(TEXT("td.Play.TurnReach"), 105.f, TEXT("How far a leg goes for the ball when the run turns away from it, cm."));
	TAutoConsoleVariable<float> CVarKnock(TEXT("td.Play.Knock"), 0.65f, TEXT("Seconds between touches at a sprint."));
	TAutoConsoleVariable<float> CVarAimCone(TEXT("td.Play.AimCone"), 44.f, TEXT("Degrees either side of the stick within which a pass finds a team-mate."));
	TAutoConsoleVariable<float> CVarKickError(TEXT("td.Play.KickError"), 1.f, TEXT("Scales how far kicks stray."));

	FVector ToWorld(const BallPhysics::Vec& Spin) { return FVector(Spin.X, Spin.Y, Spin.Z); }

	// The run starts while the button is still down. A computer player heads a loose ball on instinct, and a man
	// with an opponent beside him goes up for a ball in the air that is meant for him.
	bool WantsHeader(const AFootballerCharacter* Player, const AFootballBall* Ball)
	{
		if (Player->WindUpPower > 0.f || (!Ball->OwnerPlayer && !Player->bIsSelectedByHuman)) return true;
		return Ball->bHasActivePass && Ball->bPassIsLob && Ball->IntendedReceiver == Player && Player->FindNearestOpponent(500.f);
	}

	float DegreesBetween(const FVector2D& A, const FVector2D& B)
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector2D::DotProduct(A.GetSafeNormal(), B.GetSafeNormal()), -1.0, 1.0)));
	}
}

// ---------------------------------------------------------------------------------------------
// The body: where it is, where it is going and what it can reach.
// ---------------------------------------------------------------------------------------------

FRunForecast::FRunForecast(AFootballerCharacter* Player, const FVector& WantedCm, float Seconds)
{
	TArray<float, TInlineAllocator<48>> Times;
	for (float T = 0.001f; T < Seconds + Step; T += Step) Times.Add(T);

	TArray<FTransform> Path;
	if (WantedCm == Player->DesiredVelocityCm) Player->PredictPath(Times, Path);
	else Player->PredictRun(WantedCm, Times, Path);
	for (const FTransform& At : Path) Points.Add(FVector(At.GetLocation().X, At.GetLocation().Y, 0.0));
}

FVector FRunForecast::Location(float Seconds) const
{
	const float At = FMath::Clamp(Seconds / Step, 0.f, Points.Num() - 1.f);
	const int32 Low = FMath::FloorToInt32(At);
	return FMath::Lerp(Points[Low], Points[FMath::Min(Low + 1, Points.Num() - 1)], At - Low);
}

void AFootballerCharacter::ReadPose(float DeltaTime)
{
	static const FName Bones[NumJoints] = { TEXT("pelvis"), TEXT("neck_01"), TEXT("head"), TEXT("thigh_l"), TEXT("thigh_r"),
		TEXT("calf_l"), TEXT("calf_r"), TEXT("foot_l"), TEXT("foot_r"), TEXT("ball_l"), TEXT("ball_r") };
	// Used while there is no skeleton: a player standing upright, relative to the middle of the capsule.
	static const FVector Standing[NumJoints] = { FVector(0, 0, 3), FVector(0, 0, 58), FVector(2, 0, 68), FVector(0, -10, 0), FVector(0, 10, 0),
		FVector(4, -11, -44), FVector(4, 11, -44), FVector(0, -12, -82), FVector(0, 12, -82), FVector(16, -13, -87), FVector(16, 13, -87) };

	const FVector Middle = GetActorLocation();
	const bool bSkeleton = GetMesh()->GetSkeletalMeshAsset() != nullptr;
	for (int32 i = 0; i < NumJoints; ++i)
	{
		LastJoints[i] = Joints[i];
		Joints[i] = bSkeleton ? GetMesh()->GetBoneLocation(Bones[i]) : Middle + GetActorRotation().RotateVector(Standing[i]);
	}

	const FVector Running = GetVelocity().GetSafeNormal2D();
	for (int32 Side = 0; Side < 2; ++Side)
	{
		FFootState& Foot = Feet[Side];
		Foot.Ankle = Joints[7 + Side];
		Foot.Toe = Joints[9 + Side];
		Foot.Velocity = DeltaTime > KINDA_SMALL_NUMBER ? (Foot.Toe - LastJoints[9 + Side]) / DeltaTime : FVector::ZeroVector;
		Foot.SinceReach += DeltaTime;

		const float Ahead = FVector::DotProduct(Foot.Toe - Middle, Running);
		const bool bSwinging = Ahead > LastToeAhead[Side];
		if (bToeWasSwinging[Side] && !bSwinging && Ahead > 10.f)
		{
			if (Foot.SinceReach > 0.35f && Foot.SinceReach < 1.2f) StrideSeconds = FMath::Lerp(StrideSeconds, Foot.SinceReach, 0.5f);
			Foot.SinceReach = 0.f;
		}
		bToeWasSwinging[Side] = bSwinging;
		LastToeAhead[Side] = Ahead;
	}
}

float AFootballerCharacter::SlideContact(const AFootballerCharacter& Tackler, float DeltaTime) const
{
	const FFootballSlide& Lunge = Tackler.Slide;
	const float Start = FMath::Max(0.f, Lunge.Age - DeltaTime);
	const FVector Across(-Lunge.Direction.Y, Lunge.Direction.X, 0.f);
	constexpr float Radius = 23.f;
	float First = -1.f;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		// Sweep in the slider's frame. Clip the shin's path at the hips, boot and both sides.
		const FVector Shin = FMath::Lerp(Joints[7 + Side], Joints[5 + Side], 0.25);
		FVector Old = FMath::Lerp(LastJoints[7 + Side], LastJoints[5 + Side], 0.25);
		if (FVector::Dist(Old, Shin) > 100.f) Old = Shin;
		const FVector A = Old - Tackler.BeforeMove;
		const FVector B = Shin - Tackler.GetActorLocation();
		float Enter = 0.f, Leave = 1.f;
		auto Clip = [&](float From, float To)
		{
			if (From > 0.f && To > 0.f) return false;
			if (From > 0.f) Enter = FMath::Max(Enter, From / (From - To));
			if (To > 0.f) Leave = FMath::Min(Leave, From / (From - To));
			return Enter <= Leave;
		};
		const float X0 = FVector::DotProduct(A, Lunge.Direction), X1 = FVector::DotProduct(B, Lunge.Direction);
		const float Y0 = FVector::DotProduct(A, Across), Y1 = FVector::DotProduct(B, Across);
		if (!Clip(-X0 - Radius, -X1 - Radius) || !Clip(X0 - Lunge.Reach(Start) - Radius, X1 - Lunge.Reach(Lunge.Age) - Radius)) continue;
		if (!Clip(Y0 - Radius, Y1 - Radius) || !Clip(-Y0 - Radius, -Y1 - Radius)) continue;
		if (!Clip(Old.Z - 43.f, Shin.Z - 43.f)) continue;
		const float At = Enter * DeltaTime;
		if (Lunge.Speed(Start + At) >= FFootballSlide::ContactSpeed && (First < 0.f || At < First)) First = At;
	}
	return First;
}

float AFootballerCharacter::NextReach(bool bRight, float After) const
{
	const float Since = Feet[bRight].SinceReach;
	if (GetVelocity().Size2D() < 150.f || Since > StrideSeconds * 1.5f) return After;
	const float Strides = FMath::CeilToFloat((After + Since) / StrideSeconds);
	return Strides * StrideSeconds - Since;
}

void AFootballerCharacter::AddObstacles(TArray<FBallObstacle>& Out, float DeltaTime)
{
	struct FPart { int32 A, B; float RadiusCm, Bounce; };
	static const FPart Parts[] = {
		{ 3, 5, 8.f, 0.3f }, { 4, 6, 8.f, 0.3f },		// thighs
		{ 5, 7, 6.f, 0.35f }, { 6, 8, 6.f, 0.35f },		// shins
		{ 7, 9, 5.5f, 0.4f }, { 8, 10, 5.5f, 0.4f },	// boots
		{ 0, 1, 15.f, 0.25f },							// trunk
		{ 1, 2, 10.f, 0.45f },							// head
	};
	const bool bMovedHere = FVector::DistSquared(Joints[0], LastJoints[0]) > FMath::Square(60.f);	// put in place, not run
	// Where a joint came from. A pose may jump from one frame to the next, but no leg hits the ball faster than it can swing.
	constexpr float SwingCm = 1200.f;
	const FVector Ran = GetVelocity() * DeltaTime;
	auto Before = [&](int32 Joint)
	{
		return bMovedHere ? Joints[Joint] : Joints[Joint] - Ran - (Joints[Joint] - LastJoints[Joint] - Ran).GetClampedToMaxSize(SwingCm * DeltaTime);
	};
	for (const FPart& Part : Parts)
	{
		const FVector A = Before(Part.A);
		const FVector B = Before(Part.B);
		const FVector Crown(0.f, 0.f, Part.B == 2 ? 14.f : 0.f);	// the head bone is at the base of the skull
		Out.Add({ A, B + Crown, (Joints[Part.A] - A) / DeltaTime, (Joints[Part.B] - B) / DeltaTime, Part.RadiusCm, Part.Bounce, this });
	}
}

FVector AFootballerCharacter::GetHandsLocation() const
{
	const bool bThrowing = BallAction.Motion == EFootballerMotion::ThrowRelease && !BallAction.bPlayed;
	return GetActorLocation() + GetActorForwardVector() * (bThrowing ? 5.f : 34.f) + GetActorRightVector() * (bThrowing ? 22.f : 0.f)
		+ FVector(0.f, 0.f, bThrowing ? 82.f : 24.f);
}

FVector2D AFootballerCharacter::SteerToBall(const AFootballBall* Ball, float PaceCm) const
{
	// Of all the places where they could be in time, the one that asks least of the run they are in: a pass into
	// their stride is run onto, one to their feet is waited for, one that will die short is gone and met.
	const bool bCarrier = Ball->OwnerPlayer == this;
	const FVector Here = GetActorLocation();
	const bool bRunsAway = !bCarrier && FVector::DotProduct(Ball->GetBallVelocity(), Ball->GetActorLocation() - Here) > 0.f && FVector::Dist2D(Ball->GetActorLocation(), Here) > 200.f;
	const float Fastest = FMath::Max3(bRunsAway ? TouchlinePitch::SprintSpeedCm * (0.88f + Attributes.Pace * 0.14f) : TouchlinePitch::JogSpeedCm, PaceCm, static_cast<float>(GetVelocity().Size2D()));
	const bool bWantsHeader = QueuedAction.bValid || WantsHeader(this, Ball);
	const float Haste = !bCarrier && Ball->bHasActivePass && Ball->GetBallVelocity().Size2D() > 350.f ? (bIsSelectedByHuman ? 1000.f : 600.f) : 1500.f;	// nobody waits for a ball that is not coming
	FVector Best = (Ball->LocationIn(AFootballBall::PathSeconds) - Here).GetSafeNormal2D() * Fastest;
	float BestCost = UE_BIG_NUMBER;
	for (float T = 0.05f; T <= AFootballBall::PathSeconds; T += 0.05f)
	{
		const FVector Point = Ball->LocationIn(T);
		if (Point.Z > (bWantsHeader ? BallReach::Jump : BallReach::Head)) continue;
		const bool bHeader = bWantsHeader && Point.Z >= BallReach::Forehead;
		const float Easy = BallReach::Easy(bHeader ? Point.Z : 0.f);
		const FVector Way = Point - Here;
		const FVector Needed = Way.GetSafeNormal2D() * (FMath::Max(0.f, static_cast<float>(Way.Size2D()) - Easy) / T);
		if (Needed.Size() > Fastest) continue;
		const float Cost = Haste * T + (Needed - GetVelocity()).Size2D() + (Point.Z > BallReach::Thigh && !bHeader ? 200.f : 0.f);
		if (Cost < BestCost)
		{
			BestCost = Cost;
			Best = Needed;
		}
	}
	return FVector2D(Best);
}

FBallMeeting AFootballerCharacter::FindMeeting(const AFootballBall* Ball, const FVector& RunCm, bool bToStrike, float Soonest, float Latest)
{
	const float Speed = Ball->GetBallVelocity().Size2D() + GetVelocity().Size2D();
	if (FVector::Dist2D(Ball->GetActorLocation(), GetActorLocation()) > (Speed + 200.f) * Latest + 100.f) return {};

	const FRunForecast Run(this, RunCm, Latest);
	if (!bToStrike && Ball->LastTouchPlayer == this) Soonest = FMath::Max(Soonest, BallTiming::Between - Ball->SinceTouched);
	const bool bWantsHeader = bToStrike || WantsHeader(this, Ball);
	const float Highest = bWantsHeader ? BallReach::Jump : BallReach::Head;
	const float Step = FMath::Clamp(6.f / FMath::Max(1.f, Speed), 1.f / 480.f, 1.f / 60.f);
	// A person's kick lengthens the last stride rather than wait for a ball that is just out of reach.
	const float Lunge = bToStrike && bIsSelectedByHuman && Ball->OwnerPlayer == this ? 12.f : 0.f;
	const float Announced = IsAboutToPlay() && !BallAction.bHeld ? BallAction.ContactTime - BallAction.Age : -1.f;
	FBallMeeting Best, Chest;
	float BestCost = UE_BIG_NUMBER;
	for (float T = Soonest; T <= Latest; T += Step)
	{
		const FVector Point = Ball->LocationIn(T);
		const float Distance = FVector::Dist2D(Point, Run.Location(T));
		const bool bAnnounced = FMath::Abs(T - Announced) < 0.03f;
		if (Point.Z > Highest || Distance > BallReach::Stretch(Point.Z) + FMath::Max(Lunge, bAnnounced ? 10.f : 0.f)) continue;

		// Find a comfortable header before the ball drops past the forehead.
		const bool bHeader = Point.Z >= BallReach::Forehead;
		if (bWantsHeader && Best && bHeader != (Best.Point.Z >= BallReach::Forehead)) break;
		if (bToStrike && !bHeader && Point.Z > BallReach::Volley)
		{
			if (!Chest) Chest = { T, Point };	// in case it goes by before it drops to the boot
			continue;
		}

		// What has been announced is changed only for something clearly better.
		float Cost = T + (bToStrike ? 0.004f : 0.008f) * FMath::Max(0.f, Distance - BallReach::Easy(Point.Z)) - (bAnnounced ? 0.06f : 0.f);
		if (bHeader) Cost += bWantsHeader ? 0.f : 0.35f;
		else if (Point.Z > BallReach::Thigh) Cost += 0.06f;
		else if (Point.Z > BallReach::Foot) Cost += 0.05f;
		if (Cost < BestCost)
		{
			BestCost = Cost;
			Best.Time = T;
			Best.Point = Point;
		}
	}
	return Best ? Best : Chest;
}

FBallMeeting AFootballerCharacter::FindNextTouch(const AFootballBall* Ball)
{
	constexpr float Horizon = 1.3f;
	const FVector Wanted = RunIntentCm;
	const bool bRunning = Wanted.Size2D() > 40.f;
	if (!bRunning)
	{
		// Standing over it. As long as it comes to rest in front of them there is nothing to do.
		const float Rests = FVector::Dist2D(Ball->LocationIn(1.f), GetActorLocation());
		// Shielding, it has to be on the far side of whoever wants it, which is where they have turned to.
		const bool bExposed = bIsJockeying && FVector::DotProduct(Ball->GetActorLocation() - GetActorLocation(), GetActorForwardVector()) < 0.f;
		if (Rests > 30.f && Rests < 90.f && !bExposed) return {};
	}

	const FRunForecast Run(this, Wanted, Horizon);
	const FVector Ahead = (bRunning ? Wanted.GetSafeNormal2D() : GetActorForwardVector()) * BallReach::Easy(0.f);
	const float Since = Ball->LastTouchPlayer == this ? Ball->SinceTouched : 1.f;
	// What has been announced is brought forward only as far as a leg on its way can follow.
	const bool bAnnounced = IsAboutToPlay() && BallAction.Motion == EFootballerMotion::Touch;
	const float Announced = bAnnounced ? BallAction.ContactTime - BallAction.Age : 0.f;
	const bool bTurning = bRunning && FVector::DotProduct(Ball->GetBallVelocity().GetSafeNormal2D(), Wanted.GetSafeNormal2D()) < 0.8f;
	const float AtOnceReach = bTurning ? CVarTurnReach.GetValueOnGameThread() : 85.f;
	const float AtOnceBy = FMath::Min(Announced, BallTiming::Committed);
	FBallMeeting Caught, AtOnce;
	float Closest = 30.f;
	for (float T = BallTiming::Lead; T < Horizon; T += 1.f / 60.f)
	{
		const FVector Point = Ball->LocationIn(T);
		const FVector Body = Run.Location(T);
		if (Point.Z > BallReach::Foot) continue;
		if ((!AtOnce || T <= AtOnceBy) && T + Since > BallTiming::Between && FVector::Dist2D(Point, Body) < AtOnceReach) AtOnce = { T, Point };

		// Is it where they will be, just in front of them? A little sooner is as good as a little closer.
		const float Miss = FVector::Dist2D(Point, Body + Ahead) + 10.f * T - (bAnnounced && FMath::Abs(T - Announced) < 0.03f ? 15.f : 0.f);
		if (T + Since > 0.28f && Miss < Closest)
		{
			Closest = Miss;
			Caught = { T, Point };
		}
	}
	return Caught ? Caught : AtOnce;
}

bool AFootballerCharacter::ChooseRightFoot(const FVector& Point) const
{
	const float Side = FVector::DotProduct(Point - GetActorLocation(), GetActorRightVector());
	return FMath::Abs(Side) < 14.f ? IsRightFooted() : Side > 0.f;
}

void AFootballerCharacter::PrepareForBall(const FBallMeeting& Meeting, EFootballerMotion Motion, const FVector& Direction)
{
	const bool bWaiting = IsAboutToPlay();
	if (!Meeting || (Meeting.Time > BallTiming::Notice && !bWaiting))
	{
		if (bWaiting) CallOff();
		return;
	}

	if (!bWaiting || BallAction.Motion != Motion)
	{
		FBallAction Next;
		Next.Motion = Motion;
		Next.Kind = QueuedAction.bValid ? QueuedAction.Kind : (WindUpPower > 0.f ? WindUpKind : EKickKind::Pass);
		// A leg already on its way to this ball does the other thing with it instead.
		Next.bRightFoot = bWaiting && FVector::Dist2D(BallAction.BallPoint, Meeting.Point) < 40.f ? BallAction.bRightFoot : ChooseRightFoot(Meeting.Point);
		StartBallAction(Next);
	}
	const float FollowThrough = Motion == EFootballerMotion::Touch ? 0.2f : (Motion == EFootballerMotion::KeeperDive ? 0.6f : 0.32f);
	BallAction.Power = QueuedAction.bValid ? QueuedAction.Power : FMath::Max(0.2f, WindUpPower);
	BallAction.bHeld = false;
	BallAction.ContactTime = BallAction.Age + Meeting.Time;
	BallAction.Duration = BallAction.ContactTime + FollowThrough;
	BallAction.BallPoint = Meeting.Point;
	BallAction.Direction = Direction;
	MotionTimer = BallAction.Duration - BallAction.Age;
}

bool AFootballerCharacter::PrepareToStrike(const AFootballBall* Ball)
{
	const FVector Point = Ball->LocationIn(BallTiming::Cocked);
	const float Gap = FVector::Dist2D(Point, GetActorLocation() + GetVelocity() * BallTiming::Cocked);
	if (Point.Z > BallReach::Foot || Gap < 38.f || Gap > 92.f) return false;	// it wants a touch first

	const EFootballerMotion Motion = WindUpKind == EKickKind::Lob ? EFootballerMotion::Lob : EFootballerMotion::Kick;
	const bool bGoesOn = IsAboutToPlay() && BallAction.Motion == Motion;
	// On the run a leg can only be held back for a stride: as the button goes down, and again after every touch.
	const bool bFresh = WindUpPower < 0.3f || Ball->SinceTouched < 0.15f;
	if (GetVelocity().Size2D() > 250.f && (bGoesOn ? BallAction.Age > BallTiming::Stride : !bFresh)) return false;
	const float Time = bGoesOn ? FMath::Max(BallTiming::Cocked, BallAction.ContactTime - BallAction.Age) : BallTiming::Notice;
	const FVector AtContact = Ball->LocationIn(Time);
	if (AtContact.Z > BallReach::Volley) return false;
	PrepareForBall({ Time, AtContact }, Motion, RunIntentCm.Size2D() > 40.f ? RunIntentCm.GetSafeNormal2D() : GetActorForwardVector());
	BallAction.bHeld = true;
	return true;
}

float AFootballerCharacter::SwingFor(const AFootballBall* Ball) const
{
	if (QueuedAction.Kind == EKickKind::Shoot) return 0.f;
	if (QueuedAction.Kind == EKickKind::Lob) return BallTiming::Backswing;
	const float Range = QueuedAction.Target.IsValid() ? GetHorizontalDistanceTo(QueuedAction.Target.Get()) : 3000.f * QueuedAction.Power;
	return 0.11f * FMath::Clamp((Range - 1400.f) / 1000.f, 0.f, 1.f);
}

void AFootballerCharacter::CallOff()
{
	BallAction = FBallAction();
	if (DiveTimer <= 0.f && !IsDown()) TriggerMotion(EFootballerMotion::None, 0.f);
}

bool AFootballerCharacter::CanKeepTo(const AFootballBall* Ball, float Remaining) const
{
	const FVector Point = Ball->LocationIn(Remaining);
	const FVector Body = GetActorLocation() + GetVelocity() * Remaining;
	return !Ball->bInHands && FVector::Dist(Point, BallAction.BallPoint) < 30.f && FVector::Dist2D(Point, Body) < BallReach::Stretch(Point.Z) + 10.f;
}

// ---------------------------------------------------------------------------------------------
// Touches
// ---------------------------------------------------------------------------------------------

void AFootballerCharacter::WeighTouch(const AFootballBall* Ball, const FVector& WantedCm, float Crowding, FVector& OutVelocity, FVector& OutSpin)
{
	const float Pace = WantedCm.Size2D();
	const bool bRunning = Pace > 40.f;
	const FVector Dir = bRunning ? WantedCm / Pace : GetActorForwardVector();
	const FVector From = Ball->GetActorLocation();

	// Standing still, the ball is left to die at the feet. Running, they meet it again a stride or two later.
	float Time = 1.2f;
	if (bRunning)
	{
		// Every step at a walk, every other one at a jog, and a real knock ahead only at a sprint.
		const float Fast = FMath::Clamp((Pace - 150.f) / 570.f, 0.f, 1.f);
		Time = FMath::Lerp(0.33f, CVarKnock.GetValueOnGameThread(), Fast * Fast) * CVarTouchTime.GetValueOnGameThread();
		Time *= (1.f - 0.2f * Crowding) * (QueuedAction.bValid ? 0.65f : 1.f);
		if (WindUpPower > 0.f) Time = 0.55f;	// time to draw the leg back, and never out of its reach
		const bool bStraightOn = FVector::DotProduct(GetVelocity().GetSafeNormal2D(), Dir) > 0.85f;
		if (bStraightOn)
		{
			const float Reach = FMath::Min(NextReach(false, Time - 0.1f), NextReach(true, Time - 0.1f));
			if (Reach < Time + 0.15f) Time = Reach;
		}
	}

	const FRunForecast Run(this, WantedCm, FMath::Max(Time, 0.6f));
	const FVector Side(-Dir.Y, Dir.X, 0.f);
	// Turning right round, it has to come past the standing leg.
	const bool bBack = FVector::DotProduct((From - GetActorLocation()).GetSafeNormal2D(), Dir) < -0.3f;
	const FVector To = Run.Location(Time) + Dir * BallReach::Easy(0.f) + Side * (BallAction.bRightFoot == bBack ? -1.f : 1.f) * (bBack ? 40.f : 8.f);

	const float Height = From.Z - TouchlinePitch::BallRadiusCm;
	if (BallAction.Motion == EFootballerMotion::Header)
	{
		// A header does not kill a ball, it sends it on.
		OutVelocity = Dir * (260.f + 0.5f * Pace) + FVector(0.f, 0.f, 170.f);
		OutSpin = FVector::ZeroVector;
		return;
	}
	if (Height > 30.f)
	{
		// Cushioned out of the air: it drops in front of them.
		const float Fall = FMath::Sqrt(2.f * Height / 981.f);
		const FVector Land = Run.Location(Fall) + Dir * BallReach::Easy(0.f);
		OutVelocity = (FVector(Land.X, Land.Y, From.Z) - From) / Fall;
		OutSpin = FVector::ZeroVector;
		return;
	}

	// Nobody knocks it far ahead before they are running that way themselves.
	const float Going = FMath::Clamp(static_cast<float>(FVector::DotProduct(GetVelocity(), Dir)), 0.f, Pace);
	const BallPhysics::Launch Touch = BallPhysics::SolveTouch(AFootballBall::GetTuning(), BallFromWorld(From), BallFromWorld(To),
		Time, 2.5 + 0.006 * Pace + 0.0065 * Going);
	OutVelocity = BallToWorld(Touch.Vel);
	OutSpin = ToWorld(Touch.Spin);

	const float Clumsy = (1.7f - Attributes.Control) * (1.f + 0.6f * Crowding + 0.4f * GetVelocity().Size2D() / TouchlinePitch::DribbleSprintCm + (bExhausted ? 0.5f : 0.f));
	OutVelocity = OutVelocity.RotateAngleAxis(HumanError(1.6f * Clumsy), FVector::UpVector) * (1.f + HumanError(0.03f * Clumsy));
}

bool AFootballerCharacter::TryBodyFeint(const FVector2D& AimWorldDir, AFootballBall* Ball)
{
	if (!IsValid(Ball) || Ball->OwnerPlayer != this || Ball->bInHands || bSentOff || SkillCooldown > 0.f || Stamina < 0.08f)
	{
		return false;
	}

	const FVector2D Dir = AimWorldDir.Size() > 0.1f ? AimWorldDir.GetSafeNormal() : FVector2D(GetActorForwardVector());
	SkillCooldown = 0.95f;
	Stamina = FMath::Max(0.f, Stamina - 0.08f);

	// A sway one way and a push off the other foot; the ball goes with them at the next touch.
	GetCharacterMovement()->AddImpulse(FVector(Dir.X, Dir.Y, 0.f) * 240.f, true);
	TriggerMotion(EFootballerMotion::Feint, 0.34f);
	return true;
}

// ---------------------------------------------------------------------------------------------
// Kicks
// ---------------------------------------------------------------------------------------------

namespace
{
	constexpr double ThrowMps = 21.0;
	constexpr double ThrowAngle = 0.279;

	struct FKick
	{
		AFootballerCharacter* Kicker = nullptr;
		const TArray<AFootballerCharacter*>& Players;
		FVector From;		// the ball
		FVector2D Dir;		// aim, unit length
		float Power = 0.5f;
		bool bHuman = false;
		bool bThrown = false;
		bool bHeaded = false;

		BallPhysics::Launch Launch;
		AFootballerCharacter* Receiver = nullptr;
		FVector Target = FVector::ZeroVector;
	};

	/** Where a team-mate will be when a ball played now gets there. */
	FVector RunOnto(AFootballerCharacter* Mate, float Seconds)
	{
		// They have to see the pass and may check their run, so the lead is a little short of the full distance.
		const float Lead = FMath::Min(Seconds, 1.3f) * 0.85f;
		const FRunForecast Run(Mate, Mate->DesiredVelocityCm, Lead);
		return Run.Location(Lead);
	}

	/** A kick seen from the side: how far along its line and how high the ball is as time goes by, while anybody can get at it. */
	struct FBallPath
	{
		struct FPoint { float Time, AlongCm, HeightCm; };
		TArray<FPoint, TInlineAllocator<128>> Points;

		FBallPath(const FKick& Kick, const BallPhysics::Launch& Launch, float Until)
		{
			BallPhysics::State Ball;
			Ball.Pos = BallFromWorld(Kick.From);
			Ball.Vel = Launch.Vel;
			Ball.Spin = Launch.Spin;
			Ball.bGrounded = Launch.Vel.Z <= 0.0;
			int32 Step = 0;
			BallPhysics::Forecast(AFootballBall::GetTuning(), AFootballBall::GetPitch(), Ball, Until, [&](double Seconds, const BallPhysics::State& Now, const BallPhysics::Contact&)
			{
				const FVector Point = BallToWorld(Now.Pos);
				const float Time = static_cast<float>(Seconds);
				if ((++Step % 2 == 0 || Time <= Sees) && Point.Z <= BallReach::Jump) Points.Add({ Time, static_cast<float>(FVector::Dist2D(Point, Kick.From)), static_cast<float>(Point.Z) });
				return true;
			}, 1.0 / 60.0);
		}

		static constexpr float Sees = 0.28f;	// nobody goes to cut a kick out before he has seen it
	};

	/** How surely somebody gets in the way of a ball played along a path towards To: 0 hardly, 1 just, 2 easily. Stops looking at Enough. */
	float Danger(const FKick& Kick, const FBallPath& Path, const FVector& To, float Enough)
	{
		constexpr float StepsAcrossCm = 500.f, Duel = 0.7f;
		struct FOther { FVector2f At, Run; bool bMate; };
		TArray<FOther, TInlineAllocator<22>> Others;
		for (const AFootballerCharacter* Q : Kick.Players)
		{
			if (!IsValid(Q) || Q->bSentOff || Q->IsDown() || Q == Kick.Kicker || Q == Kick.Receiver) continue;
			Others.Add({ FVector2f(FVector2D(Q->GetActorLocation() - Kick.From)), FVector2f(FVector2D(Q->GetVelocity())), Q->Team == Kick.Kicker->Team });
		}
		const FVector2f Way(FVector2D(To - Kick.From));
		const float Range = Way.Size();
		const FVector2f Dir = Way / FMath::Max(1.f, Range);
		float Worst = 0.f;
		for (const FBallPath::FPoint& Now : Path.Points)
		{
			const float ToMan = FMath::Abs(Range - Now.AlongCm);
			for (const FOther& Q : Others)
			{
				// A team-mate, or an opponent who has not seen it yet, is only an obstacle. After that he stretches and steps across.
				const bool bBlocks = Now.Time < FBallPath::Sees || Q.bMate;
				const float Reach = bBlocks ? 60.f : BallReach::Stretch(Now.HeightCm) + StepsAcrossCm * (Now.Time - FBallPath::Sees);
				const float Away = FVector2f::Distance(Dir * Now.AlongCm, Q.At + Q.Run * FMath::Min(Now.Time, 0.6f));
				const float Risk = 1.f - FMath::Clamp((Away - Reach) / (bBlocks ? 60.f : 250.f), -1.f, 1.f);
				// Somebody who is no nearer to it than the man it is for can at best fight him for it.
				Worst = FMath::Max(Worst, bBlocks || Away < ToMan ? Risk : FMath::Min(Risk, Duel));
			}
			if (Worst >= Enough) break;
		}
		return Worst;
	}

	BallPhysics::Launch AlongGround(const FKick& Kick, const FVector& To, float ArriveMps)
	{
		return BallPhysics::SolveGroundPass(AFootballBall::GetTuning(), BallFromWorld(Kick.From), BallFromWorld(FVector(To.X, To.Y, Kick.From.Z)),
			ArriveMps, 4.5, (Kick.bHuman ? 1.12 : 1.0) * TouchlinePitch::PassMaxSpeedCm * 0.01);
	}

	/** The same kick sent another way. */
	BallPhysics::Launch Turned(BallPhysics::Launch Launch, const FVector& Way)
	{
		const FQuat Turn = FQuat::FindBetweenVectors(FVector(Launch.Vel.X, Launch.Vel.Y, 0.0), FVector(Way.X, Way.Y, 0.0));
		const FVector Vel = Turn.RotateVector(ToWorld(Launch.Vel)), Spin = Turn.RotateVector(ToWorld(Launch.Spin));
		Launch.Vel = { Vel.X, Vel.Y, Vel.Z };
		Launch.Spin = { Spin.X, Spin.Y, Spin.Z };
		return Launch;
	}

	/** A pass lifted over somebody. It is slower to come under control, so it has its price. */
	constexpr float ChipPrice = 0.3f;

	BallPhysics::Launch Chip(const FKick& Kick, const FVector& To, float AngleDeg)
	{
		return BallPhysics::SolveLoft(AFootballBall::GetTuning(), BallFromWorld(Kick.From), BallFromWorld(FVector(To.X, To.Y, 30.f)),
			FMath::DegreesToRadians(AngleDeg), 12.0, 0.0, TouchlinePitch::PassMaxSpeedCm * 0.01, 1.0 / 60.0);
	}

	/** Roughly how long a chip is in the air. */
	float ChipSeconds(float RangeCm, float AngleDeg)
	{
		return FMath::Sqrt(2.f * RangeCm * FMath::Tan(FMath::DegreesToRadians(AngleDeg)) / 981.f);
	}

	/** The pace at which a person's pass should reach a man this far away: firm, and still easy to take. */
	float FirmArrival(const FKick& Kick, float RangeCm)
	{
		return 6.8f + 4.f * FMath::Clamp((RangeCm - 500.f) / 1500.f, 0.f, 1.f) + 1.2f * Kick.Power;
	}

	FVector KeepInside(FVector Point, float Margin)
	{
		Point.X = FMath::Clamp(Point.X, -TouchlinePitch::HalfLengthCm + Margin, TouchlinePitch::HalfLengthCm - Margin);
		Point.Y = FMath::Clamp(Point.Y, -TouchlinePitch::HalfWidthCm + Margin, TouchlinePitch::HalfWidthCm - Margin);
		return Point;
	}

	/** A person's pass to feet: led a little, on the side of him that nobody can get at, and harder if it is tight either way. Returns how risky it is. */
	float AimToFeet(FKick& Kick)
	{
		float Least = UE_BIG_NUMBER;
		auto Consider = [&](const BallPhysics::Launch& Launch, const FBallPath& Path, const FVector& To, float Price)
		{
			if (!Launch.bReaches) Price += 1.f;
			if (Price >= Least) return;
			const float Cost = Price + Danger(Kick, Path, To, FMath::Min(2.f, Least - Price));
			if (Cost >= Least) return;
			Least = Cost;
			Kick.Target = To;
			Kick.Launch = Turned(Launch, To - Kick.From);
		};
		// Into his stride if that is on, or else nearer to where he is.
		constexpr float Strides[] = { 1.f, 0.5f, 0.f };
		const float Straight = FVector::Dist2D(Kick.Receiver->GetActorLocation(), Kick.From);
		const FVector First = RunOnto(Kick.Receiver, Straight / 1350.f);
		const float Flight = static_cast<float>(AlongGround(Kick, First, FirmArrival(Kick, FVector::Dist2D(First, Kick.From))).Time);
		for (const float Stride : Strides)
		{
			const FVector Meet = KeepInside(RunOnto(Kick.Receiver, Flight * Stride), 120.f);
			const FVector Side = FVector(Kick.From.Y - Meet.Y, Meet.X - Kick.From.X, 0.f).GetSafeNormal2D();
			const float Range = FVector::Dist2D(Meet, Kick.From);
			for (const float Extra : { 0.f, 1.5f, 3.f })
			{
				const float Price = 0.15f * (1.f - Stride) + 0.05f * Extra;
				if (Price >= Least) break;
				const BallPhysics::Launch Launch = AlongGround(Kick, Meet, FirmArrival(Kick, Range) + Extra);
				const FBallPath Path(Kick, Launch, Launch.Time);
				for (const float Shift : { 0.f, 90.f, -90.f, 180.f, -180.f, 270.f, -270.f })
				{
					Consider(Launch, Path, KeepInside(Meet + Side * Shift, 120.f), Price + FMath::Abs(Shift) / 900.f);
				}
			}
		}
		// Over a leg that is in the way, if there is no way round it.
		for (const float Stride : Strides)
		{
			for (const float AngleDeg : { 26.f, 36.f })
			{
				if (Least < 0.6f || Straight < 900.f) break;
				const FVector Meet = KeepInside(RunOnto(Kick.Receiver, ChipSeconds(Straight, AngleDeg) * Stride), 120.f);
				const BallPhysics::Launch Launch = Chip(Kick, Meet, AngleDeg);
				Consider(Launch, FBallPath(Kick, Launch, Launch.Time), Meet, ChipPrice);
			}
		}
		return Least;
	}

	/** What each way of playing it asks for: the distance the power stands for, and how the ball gets there. */
	struct FReach
	{
		float Wanted;		// cm
		float BallSpeed;	// cm/s, on average
		float Flight = 0.f;	// seconds on top of that
		float Furthest = UE_BIG_NUMBER;	// as far as he can play it at all, cm
	};

	FReach ReachOf(const FKick& Kick, EKickKind Kind)
	{
		const BallPhysics::Tuning& Tuning = AFootballBall::GetTuning();
		if (Kick.bThrown) return { 600.f + 2200.f * Kick.Power, 1500.f, 0.f, 100.f * static_cast<float>(BallPhysics::LoftRange(Tuning, ThrowMps, ThrowAngle, 6.0)) };
		if (Kick.bHeaded) return { 400.f + 1200.f * Kick.Power, 1000.f, 0.f, 1800.f };
		if (Kind == EKickKind::Lob)
		{
			return { 1200.f + 3600.f * Kick.Power, 3200.f, 0.8f, 100.f * static_cast<float>(BallPhysics::LoftRange(Tuning, TouchlinePitch::LoftMaxSpeedCm * 0.01, 0.54, 24.0)) };
		}
		constexpr double Takeable = 6.0;	// slower than this at the far end, somebody else is there first
		const float Furthest = 100.f * static_cast<float>(BallPhysics::GroundRange(Tuning, 1.12 * TouchlinePitch::PassMaxSpeedCm * 0.01, Takeable));
		if (Kind == EKickKind::Through) return { 700.f + 2700.f * Kick.Power, 1350.f, 0.f, Furthest - 400.f };
		return { 400.f + 2400.f * Kick.Power, 1350.f, 0.f, Furthest };
	}

	/** Who would be flagged if he were played in now. Nobody is, straight from a throw-in, a corner or a goal kick. */
	TSet<int32> FindOffside(const FKick& Kick)
	{
		const ATouchlineGameMode* Game = Kick.Kicker->GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
		const AFootballBall* Ball = Game->GetBall();
		const bool bThrowIn = Ball->bInHands && Kick.Kicker->Attributes.Role != EPlayerRole::GK;
		if (bThrowIn || Game->IsCornerOrGoalKick() || Ball->bDirectRestart) return {};
		const ETouchlineTeam Team = Kick.Kicker->Team;
		const float Sign = TouchlinePitch::AttackSign(Team);
		TSet<int32> Offside;
		// Now, and when the ball is struck: somebody about to step over the line will have done so by then, unless
		// the line goes with him. The ball counts from where it will be struck.
		for (const float When : { 0.f, 0.15f })
		{
			const auto Up = [Sign, When](const AFootballerCharacter* P) { return static_cast<float>(P->GetActorLocation().X + P->GetVelocity().X * When) * Sign; };
			float Last = -UE_BIG_NUMBER, SecondLast = -UE_BIG_NUMBER;
			for (const AFootballerCharacter* P : Kick.Players)
			{
				if (!IsValid(P) || P->bSentOff || P->Team == Team) continue;
				const float At = Up(P);
				SecondLast = FMath::Max(SecondLast, FMath::Min(Last, At));
				Last = FMath::Max(Last, At);
			}
			const float Line = FMath::Max3<float>(SecondLast, Kick.From.X * Sign, 0.f);
			for (const AFootballerCharacter* Mate : Kick.Players)
			{
				if (IsValid(Mate) && !Mate->bSentOff && Mate->Team == Team && Mate != Kick.Kicker && Up(Mate) > Line + 30.f) Offside.Add(Mate->PlayerId);
			}
		}
		return Offside;
	}

	/**
	 * Who a person means: the man nearest the line of the stick. How long the button was held tells near from
	 * far. Somebody who is sure to lose it gives way to a man about as good, somebody offside to anyone onside
	 * who is not far off the line, and somebody out of range to the next man along; only with nobody in that
	 * half of the pitch does it go into space.
	 */
	void ChooseForPerson(FKick& Kick, EKickKind Kind)
	{
		const float Widest = Kind == EKickKind::Lob ? 70.f : 90.f;	// a long ball in the air is seldom meant for a man off to the side
		const FReach Reach = ReachOf(Kick, Kind);
		const TSet<int32> Offside = FindOffside(Kick);
		struct FOption { AFootballerCharacter* Mate; float Score; };
		TArray<FOption, TInlineAllocator<10>> Options;
		for (AFootballerCharacter* Mate : Kick.Players)
		{
			if (!IsValid(Mate) || Mate->bSentOff || Mate->IsDown() || Mate->Team != Kick.Kicker->Team || Mate == Kick.Kicker) continue;
			const float Range = FVector::Dist2D(Mate->GetActorLocation(), Kick.From);
			if (Range < 250.f || (Mate->Attributes.Role == EPlayerRole::GK && Range > 3000.f)) continue;
			// People point at a man where they see him, and now and then ahead of him.
			const FVector Meet = RunOnto(Mate, Reach.Flight + Range / Reach.BallSpeed);
			const float Off = FMath::Min(DegreesBetween(Kick.Dir, FVector2D(Mate->GetActorLocation() - Kick.From)), DegreesBetween(Kick.Dir, FVector2D(Meet - Kick.From)) + 15.f);
			if (Off > Widest) continue;
			float Score = FMath::Square(Off / 30.f) + FMath::Min(0.5f, 0.7f * FMath::Abs(Range - Reach.Wanted) / (Reach.Wanted + 600.f));
			if (Offside.Contains(Mate->PlayerId)) Score += 1.5f;
			if (FVector::Dist2D(Meet, Kick.From) > Reach.Furthest) Score += 100.f;
			Options.Add({ Mate, Score });
		}
		Options.Sort([](const FOption& A, const FOption& B) { return A.Score < B.Score; });

		const bool bRolls = !Kick.bThrown && !Kick.bHeaded && Kind != EKickKind::Lob;
		float Best = UE_BIG_NUMBER;
		for (const FOption& Option : Options)
		{
			if (Option.Score >= Best) break;
			float Score = Option.Score;
			if (bRolls)
			{
				FKick Meant = Kick;
				Meant.Receiver = Option.Mate;
				Score += 0.3f * FMath::Max(0.f, AimToFeet(Meant) - 1.f);
			}
			if (Score < Best)
			{
				Best = Score;
				Kick.Receiver = Option.Mate;
			}
		}
	}

	/** The computer takes whoever is nearest its line at about the range the power asks for. The cone narrows with distance. */
	void ChooseInCone(FKick& Kick, const FReach& Reach, float Cone)
	{
		float Best = UE_BIG_NUMBER;
		for (AFootballerCharacter* Mate : Kick.Players)
		{
			if (!IsValid(Mate) || Mate->bSentOff || Mate->IsDown() || Mate->Team != Kick.Kicker->Team || Mate == Kick.Kicker || Mate->Attributes.Role == EPlayerRole::GK) continue;
			const float Range = FVector::Dist2D(Mate->GetActorLocation(), Kick.From);
			if (Range < 250.f) continue;

			const FVector Meet = RunOnto(Mate, Reach.Flight + Range / Reach.BallSpeed);
			const float Off = FMath::Min(DegreesBetween(Kick.Dir, FVector2D(Meet - Kick.From)), DegreesBetween(Kick.Dir, FVector2D(Mate->GetActorLocation() - Kick.From)));
			const float Allowed = Cone * FMath::GetMappedRangeValueClamped(FVector2f(1000.f, 4000.f), FVector2f(1.f, 0.6f), Range);
			if (Off > Allowed) continue;
			const float Score = 0.65f * Off / Allowed + 0.5f * FMath::Abs(Range - Reach.Wanted) / (Reach.Wanted + 600.f);
			if (Score < Best)
			{
				Best = Score;
				Kick.Receiver = Mate;
			}
		}
	}

	void ChooseReceiver(FKick& Kick, EKickKind Kind)
	{
		if (Kick.Receiver) return;	// decided on beforehand
		if (Kick.bHuman)
		{
			ChooseForPerson(Kick, Kind);
			return;
		}
		const FReach Reach = ReachOf(Kick, Kind);
		ChooseInCone(Kick, Reach, CVarAimCone.GetValueOnGameThread());
		if (!Kick.Receiver) ChooseInCone(Kick, Reach, 85.f);
	}

	/** Into the space they are running at, or towards goal for a player standing still. */
	FVector AheadOf(const AFootballerCharacter* Runner)
	{
		const FVector Run = Runner->GetVelocity();
		return Run.Size2D() > 200.f ? Run.GetSafeNormal2D() : FVector(TouchlinePitch::AttackSign(Runner->Team), 0.f, 0.f);
	}

	/** A person's through ball: as far into the space as he can get to when the ball does and nobody else can. */
	float AimAhead(FKick& Kick)
	{
		AFootballerCharacter* Runner = Kick.Receiver;
		const FVector Ahead = AheadOf(Runner);
		constexpr float Longest = 3.f;
		const FRunForecast Run(Runner, Ahead * TouchlinePitch::SprintSpeedCm * 0.95f, Longest);
		const FVector Here = Runner->GetActorLocation();
		float Least = UE_BIG_NUMBER;
		for (const float Lead : { 250.f, 400.f, 600.f, 800.f, 1000.f })
		{
			const FVector To = KeepInside(Here + Ahead * Lead, 150.f);
			float There = 0.f;
			while (There < Longest && FVector::Dist2D(Run.Location(There), Here) < FVector::Dist2D(To, Here) - BallReach::Easy(0.f)) There += 0.05f;
			float Theirs = UE_BIG_NUMBER;
			for (const AFootballerCharacter* Q : Kick.Players)
			{
				if (IsValid(Q) && !Q->bSentOff && !Q->IsDown() && Q->Team != Runner->Team) Theirs = FMath::Min(Theirs, 0.2f + static_cast<float>(FVector::Dist2D(Q->GetActorLocation() + Q->GetVelocity() * 0.3f, To)) / 750.f);
			}
			const float Contested = FMath::Clamp(0.4f + There - Theirs, 0.f, 2.f);
			const float Aside = FMath::Abs(Lead - 400.f - 700.f * Kick.Power) / 2500.f;
			auto Consider = [&](const BallPhysics::Launch& Launch, float Price)
			{
				const float Time = static_cast<float>(Launch.Time);
				const float Known = Contested + 0.8f * FMath::Abs(There - Time) + (Launch.bReaches ? 0.f : 1.f) + Price;
				if (Known >= Least) return;
				const float Cost = Known + Danger(Kick, FBallPath(Kick, Launch, FMath::Max(There, Time)), To, FMath::Min(2.f, Least - Known));
				if (Cost >= Least) return;
				Least = Cost;
				Kick.Target = To;
				Kick.Launch = Launch;
			};
			if (Contested + Aside >= Least) continue;
			for (const float Arrive : { 5.f, 7.f, 9.f }) Consider(AlongGround(Kick, To, Arrive + Kick.Power), Aside);
			// Dropped over a man who stands in the way.
			const float Range = FVector::Dist2D(To, Kick.From);
			for (const float AngleDeg : { 26.f, 36.f })
			{
				const float Early = FMath::Max(0.f, FMath::Abs(There - ChipSeconds(Range, AngleDeg)) - 0.2f);	// not worth working out if he cannot be there with it
				if (Range > 900.f && Contested + Aside + ChipPrice + 0.8f * Early < Least) Consider(Chip(Kick, To, AngleDeg), Aside + ChipPrice);
			}
		}
		return Least;
	}

	/** Along the ground, weighted to arrive at a pace that can be taken in stride; power firms it up. */
	void AimPass(FKick& Kick, bool bThrough)
	{
		ChooseReceiver(Kick, bThrough ? EKickKind::Through : EKickKind::Pass);
		if (!Kick.Receiver)
		{
			const FVector Forward(Kick.Dir.X, Kick.Dir.Y, 0.f);
			Kick.Target = Kick.From + Forward * (bThrough ? 900.f + 2700.f * Kick.Power : 500.f + 2500.f * Kick.Power);
			Kick.Launch = AlongGround(Kick, Kick.Target, Kick.bHuman ? 3.f : 1.8f);
			return;
		}
		if (Kick.bHuman)
		{
			constexpr float FeetFirst = 0.4f;
			const float Risk = bThrough ? AimAhead(Kick) : AimToFeet(Kick);
			if (!bThrough || Risk <= FeetFirst) return;
			// A through ball that is sure to be cut out goes to his feet instead.
			FKick ToFeet = Kick;
			if (AimToFeet(ToFeet) + FeetFirst >= Risk) return;
			Kick.Target = ToFeet.Target;
			Kick.Launch = ToFeet.Launch;
			return;
		}
		float Flight = FVector::Dist2D(Kick.Receiver->GetActorLocation(), Kick.From) / 1350.f;
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			Kick.Target = RunOnto(Kick.Receiver, Flight);
			if (bThrough) Kick.Target += AheadOf(Kick.Receiver) * (300.f + 450.f * Kick.Power);
			Kick.Target = KeepInside(Kick.Target, 120.f);
			Kick.Launch = AlongGround(Kick, Kick.Target, bThrough ? 3.2f + Kick.Power * 2.6f : 5.2f + Kick.Power * 4.2f);
			Flight = static_cast<float>(Kick.Launch.Time);
		}
	}

	/** Through the air. Short clips go up steeply and drop dead, long ones are hit flatter, crosses are whipped. */
	void AimLob(FKick& Kick)
	{
		ChooseReceiver(Kick, EKickKind::Lob);
		const float Sign = TouchlinePitch::AttackSign(Kick.Kicker->Team);
		const float GoalX = TouchlinePitch::AttackGoalX(Kick.Kicker->Team);

		Kick.Target = Kick.From + FVector(Kick.Dir.X, Kick.Dir.Y, 0.f) * (1300.f + 3900.f * Kick.Power);
		if (Kick.Receiver)
		{
			// Someone coming towards the kicker stops and lets a ball in the air come to them.
			const FVector Mate = Kick.Receiver->GetActorLocation();
			const FVector Lead = RunOnto(Kick.Receiver, 0.8f + FVector::Dist2D(Mate, Kick.From) / 3200.f) - Mate;
			const FVector ToKicker = (Kick.From - Mate).GetSafeNormal2D();
			Kick.Target = Mate + Lead - ToKicker * FMath::Max(0.0, 0.8 * FVector::DotProduct(Lead, ToKicker));
			if (Kick.bHuman)
			{
				// Dropped on the far side of him from his marker.
				float Gap = 450.f;
				FVector Away = FVector::ZeroVector;
				for (const AFootballerCharacter* Q : Kick.Players)
				{
					if (!IsValid(Q) || Q->bSentOff || Q->Team == Kick.Kicker->Team) continue;
					const FVector Off = Kick.Target - (Q->GetActorLocation() + Q->GetVelocity() * 0.6f);
					if (Off.Size2D() < Gap) { Gap = Off.Size2D(); Away = Off.GetSafeNormal2D(); }
				}
				Kick.Target += Away * (450.f - Gap) * 0.7f;
			}
			Kick.Target = KeepInside(Kick.Target, 150.f);
		}
		const bool bCross = FMath::Abs(Kick.From.Y) > 1400.f && FMath::Abs(Kick.From.X - GoalX) < 4000.f
			&& FMath::Abs(Kick.Target.X - GoalX) < 2100.f && FMath::Abs(Kick.Target.Y) < 1750.f;

		const float Metres = FVector::Dist2D(Kick.From, Kick.Target) * 0.01f;
		const float AngleDeg = bCross ? FMath::Lerp(30.f, 21.f, Kick.Power) : Kick.bHuman ? FMath::Lerp(40.f, 25.f, FMath::Clamp(Metres / 35.f, 0.f, 1.f)) : FMath::Lerp(41.f, 31.f, FMath::Clamp(Metres / 45.f, 0.f, 1.f));
		const float Bend = bCross ? (Kick.From.Y < 0.f ? 1.f : -1.f) * Sign * 34.f : 0.f;
		Kick.Launch = BallPhysics::SolveLoft(AFootballBall::GetTuning(), BallFromWorld(Kick.From),
			BallFromWorld(FVector(Kick.Target.X, Kick.Target.Y, bCross ? 185.f : 40.f)), FMath::DegreesToRadians(AngleDeg),
			bCross ? 8.0 : 24.0, Bend, TouchlinePitch::LoftMaxSpeedCm * 0.01);
	}

	/** The side of the goal comes from the stick, the height from power, a little lower if the stick is pulled back. */
	FVector ShotTarget(const FKick& Kick, float AimY)
	{
		const float Over = FMath::Max(0.f, Kick.Power - 0.85f) * 300.f;
		const float Forward = Kick.Dir.X * TouchlinePitch::AttackSign(Kick.Kicker->Team);
		const float Height = (30.f + Kick.Power * 130.f) * FMath::GetMappedRangeValueClamped(FVector2f(-0.7f, 0.5f), FVector2f(0.45f, 1.f), Forward) + Over;
		return FVector(TouchlinePitch::AttackGoalX(Kick.Kicker->Team), AimY * 310.f, Height);
	}

	/** A finesse shot with no side asked for goes round the keeper into the far corner. */
	float FinesseSide(const FKick& Kick, float AimY)
	{
		if (FMath::Abs(AimY) >= 0.12f) return AimY;
		if (FMath::Abs(Kick.From.Y) > 250.f) return Kick.From.Y > 0.f ? -0.78f : 0.78f;
		const AFootballerCharacter* const* Keeper = Kick.Players.FindByPredicate([&Kick](const AFootballerCharacter* P)
		{
			return IsValid(P) && !P->bSentOff && P->Team != Kick.Kicker->Team && P->Attributes.Role == EPlayerRole::GK;
		});
		return Keeper && (*Keeper)->GetActorLocation().Y < 0.f ? 0.78f : -0.78f;
	}

	void AimShot(FKick& Kick, float AimY, const FQueuedFootballAction& Asked)
	{
		if (Asked.ShotPoint)
		{
			Kick.Target = *Asked.ShotPoint;
			const auto From = BallFromWorld(Kick.From), To = BallFromWorld(Kick.Target);
			const auto& Tuning = AFootballBall::GetTuning();
			Kick.Launch = Asked.bChip ? BallPhysics::SolveLoft(Tuning, From, To, 0.57, 12.0, 0.0, 19.0)
				: BallPhysics::SolveDrive(Tuning, From, To, FMath::Lerp(16.0, 32.0, Kick.Power), 6.0, 0.0, 0.65);
			return;
		}
		const bool bFinesse = Asked.bModifier;
		const float Sign = TouchlinePitch::AttackSign(Kick.Kicker->Team);
		const float FlankY = FMath::Abs(Kick.From.Y);
		if (bFinesse) AimY = FinesseSide(Kick, AimY);
		Kick.Target = ShotTarget(Kick, AimY);

		// Bend: inwards from the flank, or away from a near-post pull. A full-blooded shot goes straight.
		const float Inward = Kick.From.Y > 0.f ? Sign : -Sign;
		const bool bNearPost = AimY * -FMath::Sign(Kick.From.Y) < -0.4f;
		float Curl = 0.f;
		if (FlankY > (bFinesse ? 250.f : 350.f))
		{
			const float Flank = FMath::Clamp((FlankY - 350.f) / 1450.f, 0.f, 1.f);
			Curl = (bNearPost ? -Inward : Inward) * (bFinesse ? 0.64f + Kick.Power * 0.28f : (0.24f + Flank * 0.26f) * (1.f - 0.45f * Kick.Power));
		}
		else
		{
			Curl = bFinesse ? -Sign * (AimY >= 0.f ? 1.f : -1.f) * (0.62f + Kick.Power * 0.26f) : Sign * AimY * 0.34f * (1.f - Kick.Power);
		}
		if (!bFinesse && Kick.Power >= 0.94f) Curl = 0.f;

		// Struck at the pace asked for and no more: from too far out it simply drops short.
		const float Speed = FMath::Lerp(TouchlinePitch::ShotMinSpeedCm, TouchlinePitch::ShotMaxSpeedCm, Kick.Power) * (bFinesse ? 0.92f : 1.f);
		Kick.Launch = BallPhysics::SolveDrive(AFootballBall::GetTuning(), BallFromWorld(Kick.From), BallFromWorld(Kick.Target),
			Speed * 0.01, bFinesse ? 10.0 : 14.0 * (1.0 - Kick.Power), Curl * 72.0, 0.36);
	}

	/** Headed: the neck adds some pace and the ball keeps some of its own. */
	void AimHeader(FKick& Kick, EKickKind Kind, float AimY, float IncomingCm)
	{
		const double Speed = FMath::Min(8.f + 6.f * Kick.Power + IncomingCm * 0.0025f, 18.f);
		if (Kind == EKickKind::Shoot)
		{
			Kick.Target = ShotTarget(Kick, AimY);
			Kick.Launch = BallPhysics::SolveDrive(AFootballBall::GetTuning(), BallFromWorld(Kick.From), BallFromWorld(Kick.Target), Speed, 0.0, 0.0, 0.6);
			return;
		}
		const bool bClear = Kind == EKickKind::Lob;
		ChooseReceiver(Kick, Kind);
		Kick.Target = Kick.Receiver ? RunOnto(Kick.Receiver, FVector::Dist2D(Kick.Receiver->GetActorLocation(), Kick.From) / 1000.f)
			: Kick.From + FVector(Kick.Dir.X, Kick.Dir.Y, 0.f) * (500.f + 1300.f * Kick.Power);
		Kick.Launch = BallPhysics::SolveLoft(AFootballBall::GetTuning(), BallFromWorld(Kick.From),
			BallFromWorld(FVector(Kick.Target.X, Kick.Target.Y, 40.f)), FMath::DegreesToRadians(bClear ? 38.f : 8.f), 0.0, 0.0, Speed);
	}

	/** From the hands: a keeper's throw-out, or a throw-in. */
	void AimThrow(FKick& Kick)
	{
		ChooseReceiver(Kick, EKickKind::Pass);
		Kick.Target = Kick.Receiver ? KeepInside(RunOnto(Kick.Receiver, FVector::Dist2D(Kick.Receiver->GetActorLocation(), Kick.From) / 1500.f), 120.f)
			: Kick.From + FVector(Kick.Dir.X, Kick.Dir.Y, 0.f) * (600.f + 1800.f * Kick.Power);
		Kick.Launch = BallPhysics::SolveLoft(AFootballBall::GetTuning(), BallFromWorld(Kick.From),
			BallFromWorld(FVector(Kick.Target.X, Kick.Target.Y, 25.f)), ThrowAngle, 6.0, 0.0, ThrowMps);
	}
}

AFootballerCharacter* AFootballerCharacter::FindReceiver(EKickKind Kind, const FVector2D& AimWorldDir, float Power,
	const AFootballBall* Ball, const TArray<AFootballerCharacter*>& AllPlayers)
{
	FVector From = Ball->GetActorLocation();
	if (Ball->OwnerPlayer != this)
	{
		// First time: seen from where he will meet it, not from where it is now.
		if (const FBallMeeting Meeting = FindMeeting(Ball, DesiredVelocityCm, true, BallTiming::Lead, 1.2f)) From = Meeting.Point;
	}
	FKick Kick{ this, AllPlayers, From };
	Kick.Dir = AimWorldDir.Size() > 0.1f ? AimWorldDir.GetSafeNormal() : FVector2D(GetActorForwardVector());
	Kick.Power = Power;
	Kick.bHuman = true;
	// A goalkeeper drops the ball onto his boot for a long one.
	Kick.bThrown = Ball->bInHands && Kind != EKickKind::Lob;
	Kick.bHeaded = !Ball->bInHands && From.Z >= BallReach::Forehead;
	ChooseReceiver(Kick, Kind);
	return Kick.Receiver;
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

	float Patience = 0.9f;
	if (Ball->OwnerPlayer != this)
	{
		if (Ball->OwnerPlayer != nullptr) return false;
		// A header already under way can be aimed right up to contact.
		const bool bHeading = IsAboutToPlay() && BallAction.Motion == EFootballerMotion::Header;
		const float Lead = bHeading ? FMath::Clamp(BallAction.ContactTime - BallAction.Age, 0.f, BallTiming::Lead) : BallTiming::Lead;
		const FBallMeeting Meeting = FindMeeting(Ball, DesiredVelocityCm, true, Lead, 1.2f);
		if (!Meeting) return false;
		Patience = Meeting.Time + 0.25f;
	}
	QueuedAction = { true, Kind, AimWorldDir, FMath::Clamp(Power, 0.15f, 1.f), bFinesseModifier, Patience };
	if (Kind != EKickKind::Shoot && GetWorld()->GetAuthGameMode<ATouchlineGameMode>()->IsHumanControlled(this))
	{
		// It is for the man who was there when the button was pressed, wherever he has got to by the time it is struck.
		QueuedAction.Target = FindReceiver(Kind, AimWorldDir, QueuedAction.Power, Ball, AllPlayers);
	}
	return true;
}

AFootballerCharacter* AFootballerCharacter::StrikeBall(AFootballBall* Ball, const TArray<AFootballerCharacter*>& AllPlayers,
	UTeamTacticalCoordinator* Coordinator, FMatchStats& InOutStats, float Crowding, bool bHuman)
{
	const FQueuedFootballAction Asked = QueuedAction;
	QueuedAction.bValid = false;
	const FVector Incoming = Ball->GetBallVelocity() - GetVelocity();
	const bool bHeader = BallAction.Motion == EFootballerMotion::Header;
	const bool bThrow = Ball->bInHands;
	const bool bShot = Asked.Kind == EKickKind::Shoot && !bThrow;

	FKick Kick{ this, AllPlayers, Ball->GetActorLocation() };
	Kick.Dir = Asked.AimDirection.Size() > 0.1f ? Asked.AimDirection.GetSafeNormal() : FVector2D(GetActorForwardVector());
	Kick.Power = Asked.Power;
	Kick.bHuman = bHuman;
	Kick.bThrown = bThrow;
	Kick.bHeaded = bHeader;
	if (Asked.Target.IsValid() && !Asked.Target->bSentOff && !Asked.Target->IsDown()) Kick.Receiver = Asked.Target.Get();
	const float AimY = FMath::Clamp(static_cast<float>(Asked.AimDirection.Y), -1.f, 1.f);
	if (bThrow) AimThrow(Kick);
	else if (bHeader) AimHeader(Kick, Asked.Kind, bShot && Asked.bModifier ? FinesseSide(Kick, AimY) : AimY, Incoming.Size());
	else if (bShot) AimShot(Kick, AimY, Asked);
	else if (Asked.Kind == EKickKind::Lob) AimLob(Kick);
	else AimPass(Kick, Asked.Kind == EKickKind::Through);

	// Everything that makes the strike harder: turned body, ball at a stretch, moving ball, own pace, weak foot, a man close by.
	FVector Velocity = BallToWorld(Kick.Launch.Vel);
	const FVector ToBall = Kick.From - GetActorLocation();
	const float Turned = FMath::Max(0.f, DegreesBetween(FVector2D(GetActorForwardVector()), FVector2D(Velocity)) - 40.f) / 90.f;
	const float Stretched = FMath::Max(0.f, static_cast<float>(ToBall.Size2D()) - 70.f) / 30.f;
	const float Trouble = bThrow ? 0.f : 0.6f * Turned + 0.6f * Stretched + 0.5f * Crowding
		+ 0.6f * FMath::Min(1.5f, static_cast<float>(Incoming.Size()) / 1500.f) + 0.3f * GetVelocity().Size2D() / TouchlinePitch::DribbleSprintCm
		+ (BallAction.bRightFoot == IsRightFooted() || bHeader ? 0.f : 0.3f) + (bExhausted ? 0.3f : 0.f)
		+ 0.4f * FMath::Clamp((static_cast<float>(Kick.From.Z) - 30.f) / 60.f, 0.f, 1.f);
	float Stray = (bShot ? 1.1f + 1.7f * FMath::Square(Asked.Power) : (Asked.Kind == EKickKind::Lob ? 1.1f : 0.8f))
		* (1.8f - Attributes.Control) * (1.f + Trouble) * CVarKickError.GetValueOnGameThread();
	const TouchlinePitch::FDifficulty Level = GetWorld()->GetAuthGameMode<ATouchlineGameMode>()->GetLevel(Team);
	Stray *= Level.Stray;
	if (bHuman) Stray *= bShot ? 1.f - 0.6f * Level.ShotHelp : 0.5f;	// a person has aimed roughly already
	Velocity = Velocity.RotateAngleAxis(HumanError(Stray), FVector::UpVector);
	// A person's pass keeps the pace that was worked out for it, or it would come up short.
	if (!bHuman || bShot) Velocity *= 1.f - FMath::Min(0.2f, 0.05f * Trouble) + HumanError(0.012f * (1.f + Trouble));
	if (bShot || Asked.Kind == EKickKind::Lob)
	{
		Velocity.Z += Velocity.Size() * FMath::DegreesToRadians(HumanError(Stray * 0.5f));
	}

	// A placed shot already includes its error in the chosen point.
	if (Asked.ShotPoint) Velocity = BallToWorld(Kick.Launch.Vel);
	const bool bFromRestart = Ball->bDirectRestart;
	Ball->Play(this, Velocity, ToWorld(Kick.Launch.Spin), false);
	bHasBall = false;
	ActionCooldown = 0.28f;
	if (Coordinator && !bFromRestart)
	{
		Ball->OffsideFlaggedPlayerIds = Coordinator->ComputeOffsidePlayerIds(Team, this, AllPlayers, Ball);
	}

	FTeamMatchStats& TeamStats = InOutStats.ForTeam(Team);
	if (bShot)
	{
		Ball->bIsActiveShot = true;
		Ball->bIsFinesseShot = Asked.bModifier;
		TeamStats.Shots++;
		TeamStats.OnTarget += Ball->IsHeadedForGoal(TouchlinePitch::AttackSign(Team));
		return nullptr;
	}

	Ball->bHasActivePass = true;
	Ball->PassTeam = Team;
	Ball->IntendedReceiver = Kick.Receiver;
	Ball->PassTargetLocation = FVector(Kick.Target.X, Kick.Target.Y, 0.f);
	Ball->bPassIsThrough = Asked.Kind == EKickKind::Through;
	const bool bLob = Asked.Kind == EKickKind::Lob || bThrow;
	Ball->bPassIsLob = bLob || (bHuman && Kick.Launch.Vel.Z > 3.0);
	Ball->PassWindowTimer = FMath::Clamp(static_cast<float>(Kick.Launch.Time) * 1.4f + 1.f, 2.f, 5.f);
	TeamStats.Passes++;

	if (!bLob)
	{
		const float Sign = TouchlinePitch::AttackSign(Team);
		const FVector Here = GetActorLocation();
		PassAndMoveTimer = 3.6f;
		PassAndMoveTargetCm = KeepInside(FVector(Here.X + Sign * 1000.f, Here.Y + (Here.Y < 0.f ? -380.f : 380.f), 0.f), 430.f);
		PlanRefreshTimer = 0.f;
	}
	return Kick.Receiver;
}

// ---------------------------------------------------------------------------------------------
// Tackles
// ---------------------------------------------------------------------------------------------

bool FFootballSlide::CanPlay(const FVector& Offset, float Time) const
{
	if (Offset.Z > 45.f || Speed(Time) < ContactSpeed) return false;
	const FVector Flat(Offset.X, Offset.Y, 0.f);
	return FMath::PointDistToSegment(Flat, FVector::ZeroVector, Direction * Reach(Time)) <= 31.f;
}

bool AFootballerCharacter::TryTackle(
	bool bSlide,
	const FVector2D& AimWorldDir,
	AFootballBall* Ball,
	ATouchlineGameMode* GameMode)
{
	if (!IsValid(Ball) || bSentOff || IsDown() || TackleCooldown > 0.f || (Ball->OwnerPlayer && (Ball->bInHands || Ball->OwnerPlayer->Team == Team))) return false;
	if ((bSlide && Attributes.Role == EPlayerRole::GK) || GameMode->IsRestartBeingStruck()) return false;

	const bool bHuman = GameMode->IsHumanControlled(this);
	const FVector Here(GetActorLocation().X, GetActorLocation().Y, 0.f);
	const FVector Target = bSlide ? Ball->GetActorLocation() : Ball->LocationIn(0.2f);
	FVector Dir = (Target - Here).GetSafeNormal2D();
	if (bSlide && !AimWorldDir.IsNearlyZero()) Dir = FVector(AimWorldDir.GetSafeNormal(), 0.f);
	if (Dir.IsNearlyZero()) Dir = GetActorForwardVector().GetSafeNormal2D();

	FBallMeeting Meeting;
	if (bSlide)
	{
		FFootballSlide Next;
		Next.Direction = Dir;
		Next.Launch = FMath::Clamp(GetVelocity().Size2D() + 250.f, 680.f, 930.f);
		auto FindBall = [&]
		{
			for (float T = 0.f; Next.Speed(T) >= FFootballSlide::ContactSpeed; T += 1.f / 120.f)
			{
				const FVector Point = Ball->LocationIn(T);
				if (Next.CanPlay(Point - Here - Next.Direction * Next.Distance(T), T)) return FBallMeeting{ FMath::Max(T, 0.06f), Point };
			}
			return FBallMeeting();
		};
		// A person points roughly; the player knows where the ball is going to be.
		const float Help = bHuman ? 36.f : 0.f;
		for (float Off = 0.f; Off <= Help && !Meeting; Off += 6.f)
		{
			for (const float Turn : { Off, -Off })
			{
				Next.Direction = Dir.RotateAngleAxis(Turn, FVector::UpVector);
				if (!Meeting) Meeting = FindBall();
				if (Meeting) break;
			}
		}
		if (Meeting) Dir = Next.Direction;
		else Next.Direction = Dir;
		if (!bHuman)
		{
			if (!Meeting || Ball->bInHands || Ball->PickupLockTimer > 0.f) return false;
			const FVector End = Here + Dir * (Next.Distance(Next.StopTime) + Next.Reach(Next.StopTime));
			if (TouchlinePitch::IsInPenaltyBox(Team, Here) || TouchlinePitch::IsInPenaltyBox(Team, Meeting.Point) || TouchlinePitch::IsInPenaltyBox(Team, End))
			{
				// In the box only take a ball already exposed at the boot.
				if (Meeting.Time > 0.08f || !Ball->OwnerPlayer || FVector::Dist2D(Here, Ball->OwnerPlayer->GetActorLocation()) < 145.f) return false;
			}
		}
		if (!Meeting)
		{
			constexpr float Time = 0.22f;
			Meeting = { Time, Here + Dir * (Next.Distance(Time) + Next.Reach(Time)) + FVector(0.f, 0.f, TouchlinePitch::BallRadiusCm) };
		}
		Slide = Next;
	}
	else
	{
		const FVector Run = GetVelocity() * 0.8f + Dir * 120.f;
		for (float T = 0.09f; T <= 0.28f && !Meeting; T += 1.f / 60.f)
		{
			const FVector Point = Ball->LocationIn(T);
			const FVector Off = Point - (Here + Run * T);
			const float Ahead = FVector::DotProduct(Off, Dir);
			const float Aside = FMath::Abs(FVector::DotProduct(Off, FVector(-Dir.Y, Dir.X, 0.f)));
			if (Point.Z < 60.f && Ahead > -10.f && Ahead < 110.f && Aside < 60.f) Meeting = { T, Point };
		}
		if (!Meeting && !bHuman) return false;
		if (!Meeting) Meeting = { 0.14f, Here + Run * 0.14f + Dir * 93.5f + FVector(0.f, 0.f, TouchlinePitch::BallRadiusCm) };
	}

	FBallAction Tackle;
	Tackle.Motion = bSlide ? EFootballerMotion::SlideTackle : EFootballerMotion::StandTackle;
	Tackle.bRightFoot = ChooseRightFoot(Meeting.Point);
	Tackle.ContactTime = Meeting.Time;
	Tackle.Duration = bSlide ? 0.82f : Meeting.Time + 0.26f;
	Tackle.BallPoint = Meeting.Point;
	Tackle.Direction = Dir;
	StartBallAction(Tackle);
	bSlideLunge = bSlide;

	SetActorRotation(Dir.Rotation());
	if (bSlide)
	{
		MotionTimer = FFootballSlide::Duration;
		bChasingBall = false;
		GetCharacterMovement()->StopMovementImmediately();
		GetCharacterMovement()->Velocity = Dir * Slide.Launch;
	}
	else GetCharacterMovement()->AddImpulse(Dir * 120.f, true);
	Stamina = FMath::Max(0.f, Stamina - (bSlide ? 0.12f : 0.f));
	TackleCooldown = bSlide ? FFootballSlide::Duration : 0.85f;
	ActionCooldown = bSlide ? FFootballSlide::Duration : Tackle.ContactTime + 0.05f;
	QueuedAction.bValid = false;
	ChallengeCommitTimer = 0.f;
	return true;
}
