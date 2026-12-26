// Moves with the ball: which part of the body meets it when, and what hips, trunk, arms and eyes do meanwhile.
#include "TouchlineAnimInstance.h"
#include "AnimMath.h"
#include "BallPlay.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"

using namespace AnimMath;

static TAutoConsoleVariable<float> CVarLean(TEXT("td.Anim.Lean"), 0.22f, TEXT("How far a runner leans into turns and braking, as a share of what balance would take"));

namespace
{
	constexpr int32 TrunkBones = Body::ThighL;	// everything above the legs comes first
	constexpr float Gravity = 981.f;
	constexpr float Tiptoe = 97.f;				// with the hips higher than this both boots are off the ground
	constexpr float LyingHeight = 17.f;
	constexpr float QuickestSwing = 1100.f;		// of a boot on its way back, on average, cm/s
	constexpr float FastestBoot = 2200.f;		// against the body
	const FVector Flat(1.0, 1.0, 0.0);

	/** Follows, for Step seconds, the cubic that gets from here to To in Time seconds and arrives there at ToSpeed. */
	void Follow(FVector& At, FVector& Speed, const FVector& To, const FVector& ToSpeed, float Time, float Step)
	{
		const float Share = FMath::Min(1.f, Step / Time);
		const FVector From = At, Leaving = Speed * Time, Arriving = ToSpeed * Time;
		At = FMath::CubicInterp(From, Leaving, To, Arriving, Share);
		Speed = FMath::CubicInterpDerivative(From, Leaving, To, Arriving, Share) / Time;
	}

	/** Time to contact rounded up to whole frames, so that the last stretch of a swing is as fast as the rest. */
	float InFrames(float Time, float Step)
	{
		return Time < 0.f ? Step * FMath::FloorToFloat(Time / FMath::Max(Step, 0.001f) + 0.02f) : 0.f;
	}

	/** How a stance holds hips or chest, from standing at attention. */
	FQuat4f Attitude(float Heading, float LeanDeg, float TipDeg)
	{
		return FQuat4f(Up, Heading) * FQuat4f(Left, -FMath::DegreesToRadians(LeanDeg)) * FQuat4f(Ahead, FMath::DegreesToRadians(TipDeg));
	}

	/** An arm bone from the way it points and the axis the elbow bends about: X runs down the left arm and up the right one. */
	FQuat4f ArmTurn(const FVector3f& Along, const FVector3f& Hinge, int32 Side)
	{
		const FVector3f X = Side == 0 ? Along : -Along;
		return FMatrix44f(X, FVector3f::CrossProduct(Hinge, X), Hinge, FVector3f::ZeroVector).ToQuat();
	}
}

// ---------------------------------------------------------------------------------------------
// What is being done, and how long until boot (or head, or gloves) and ball meet
// ---------------------------------------------------------------------------------------------

/** Keeps the clock of the move being made, counted from the moment of contact. */
void FTouchlineAnimProxy::FollowAction(float Dt)
{
	MoveStep = Dt;
	// A touch can change from boot to chest without changing its motion.
	if (Move && MoveTime < 0.f && Making == EFootballerMotion::Touch && Action.Motion == Making
		&& (Move->Part == EBallPart::Chest) != (Action.BallPoint.Z > BallReach::Thigh))
	{
		EndMove();
		bNewAction = true;
	}
	const bool bMissing = Move && MoveTime < 0.f && !bOwnClock && !Action.IsActive() && !(bCocked && WindUp > 0.f);
	Missing = bMissing ? Missing + Dt : 0.f;
	const bool bByItself = Motion == EFootballerMotion::KeeperDive || Motion == EFootballerMotion::SlideTackle || Motion == EFootballerMotion::Feint || Motion == EFootballerMotion::Stumble || Motion == EFootballerMotion::Fall;
	if (bNewAction && Action.IsActive()) StartMove();
	else if (bNewMotion && bByItself) StartMotion();
	else if (!bDiving && Missing > 0.07f) EndMove();	// called off, and not just for a frame or two
	else if (bCocked)
	{
		if (Velocity.Size2D() > 260.0) EndMove();
	}
	else if (!Move && WindUp > 0.f && Velocity.Size2D() < 180.0) DrawLegBack();
	else if (Move && MoveTime < 0.f)
	{
		bOwnClock |= bMissing && bDiving;	// a dive goes on without the ball
		MoveClock = bOwnClock || bMissing ? MoveClock + Dt : Action.Age - Action.ContactTime;
		const float Now = InFrames(MoveClock, Dt);
		bRetimed = FMath::Abs(Now - MoveTime - Dt) > 0.03f;
		MoveTime = Now;
	}
	else if (Move)
	{
		MoveTime += Dt;
		if (MoveTime > Move->EndTime)
		{
			const bool bGetUp = bDiving || Motion == EFootballerMotion::Fall;
			EndMove();
			if (bGetUp) PlayThrough(Striker == 0 ? TEXT("M_ragdoll_getup_run_L") : TEXT("M_ragdoll_getup_run_R"), 3.f, 45.f, 1.3f, false);
		}
		else if (bStanding && FVector::Dist2D(ToeShown[1 - Striker], Mesh.GetLocation() + HipsShift) > 50.f)
		{
			// The run carries the body away from the standing boot.
			bStanding = false;
			bLegChanged[1 - Striker] = true;
		}
	}
	bNewAction = bNewMotion = false;

	if (bSliding && (Motion != EFootballerMotion::SlideTackle || MotionLeft <= 0.68f))
	{
		bSliding = false;
		PlayThrough(TEXT("M_Relaxed_Slide_FootOut_Out_Moving_Run"), 6.f, 38.f, 1.6f, bMirrored);
	}
	if (Move && MoveTime <= 0.f) AimMove();
	bRetimed = false;
}

void FTouchlineAnimProxy::StartMove()
{
	const bool bSameAgain = Move && MoveTime < 0.f && !bOwnClock && Action.Motion == Making && Action.bRightFoot == (Striker == 1);
	const bool bGoesOn = bSameAgain || (bDiving && Action.Motion == EFootballerMotion::KeeperDive);
	if (!bGoesOn) EndMove();
	Making = Action.Motion;
	Meeting = Action.BallPoint;
	bOwnClock = false;
	MoveClock = Action.Age - Action.ContactTime;
	MoveTime = InFrames(MoveClock, MoveStep);
	ComesFrom = (Velocity - BallVelocity).GetSafeNormal2D();
	if (bGoesOn) return;
	if (Action.Motion == EFootballerMotion::KeeperDive)
	{
		StartDive(Action.BallPoint);
		return;
	}

	const FVector Run = (Velocity.Size2D() > 100.0 ? Velocity : Mesh.GetUnitAxis(EAxis::Y)).GetSafeNormal2D();
	const float Turn = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(FVector::CrossProduct(Run, Action.Direction).Z, FVector::DotProduct(Run, Action.Direction))));
	FMeetingBall Met;
	Met.Height = static_cast<float>(Action.BallPoint.Z);
	Met.Closing = static_cast<float>(FVector::DotProduct(BallVelocity - Velocity, (Mesh.GetLocation() - Ball).GetSafeNormal2D()));
	Met.Outward = Action.bRightFoot ? Turn : -Turn;
	Striker = Action.bRightFoot ? 1 : 0;
	Begin(FootballMoves::Pick(Action, Met));
	if (Action.Motion == EFootballerMotion::SlideTackle) StartSlide(-MoveTime);
}

/** Standing over the ball with the kick button held: the leg is drawn back and waits. */
void FTouchlineAnimProxy::DrawLegBack()
{
	if (PlayUntil > 0.f || Ball.Z > 30.0 || FVector::Dist2D(Ball, Mesh.GetLocation()) > 130.0) return;
	Striker = Mesh.InverseTransformPosition(Ball).X < 14.0 ? 1 : 0;
	Begin(FootballMoves::Cocked());
	bCocked = true;
	bStanding = false;
	MoveTime = -Plan.Lead;
}

/** Moves that do not wait for the ball. */
void FTouchlineAnimProxy::StartMotion()
{
	if (Motion == EFootballerMotion::KeeperDive)
	{
		EndMove();
		// Until the save is announced he goes for where the ball will pass him.
		const FVector Way = Mesh.GetUnitAxis(EAxis::Y);
		const double Closing = -FVector::DotProduct(BallVelocity, Way);
		const double Time = Closing > 300.0 ? FVector::DotProduct(Ball - Mesh.GetLocation(), Way) / Closing : 0.35;
		MoveTime = MoveClock = -static_cast<float>(FMath::Clamp(Time, 0.2, 0.6));
		bOwnClock = true;
		StartDive(Ball - BallVelocity * MoveTime);
	}
	else if (Motion == EFootballerMotion::Fall)
	{
		EndMove();
		Strike = (Velocity.Size2D() > 100.0 ? Velocity : Mesh.GetUnitAxis(EAxis::Y)).GetSafeNormal2D();
		bOwnClock = true;
		Begin(FootballMoves::Fall());
		MoveTime = MoveClock = -Plan.BackTime;
	}
	else if (Motion == EFootballerMotion::Feint || Motion == EFootballerMotion::Stumble)
	{
		EndMove();
		const FVector Wanted = Mesh.InverseTransformVectorNoScale(WantedBefore - Velocity);
		Striker = Wanted.X > 0.0 ? 1 : 0;	// sways away from where he means to go
		Strike = (Motion == EFootballerMotion::Stumble && Velocity.Size2D() > 150.0 ? Velocity : Mesh.GetUnitAxis(EAxis::Y)).GetSafeNormal2D();
		bOwnClock = true;
		Begin(Motion == EFootballerMotion::Feint ? FootballMoves::Feint() : FootballMoves::Stagger());
		MoveTime = MoveClock = -Plan.BackTime;
	}
	else if (Motion == EFootballerMotion::SlideTackle)
	{
		EndMove();
		StartSlide(0.3f);
	}
}

void FTouchlineAnimProxy::Begin(const FMove& Next)
{
	Plan = Next;
	Move = &Plan;
	bStanding = Plan.bWholeBody && (Plan.Part == EBallPart::Boot || Plan.Part == EBallPart::Thigh);
	bLegChanged[1 - Striker] |= bStanding;
	bNewPlan |= Plan.bWholeBody;
}

void FTouchlineAnimProxy::StartDive(const FVector& Towards)
{
	const FVector Way = FVector(DiveTo.X, DiveTo.Y, 0.0) - Mesh.GetLocation() * Flat;
	const FVector Aside = Mesh.InverseTransformVectorNoScale(Way.Size2D() > 30.0 ? Way : (Towards - Mesh.GetLocation()) * Flat);
	Striker = Aside.X > 0.0 ? 0 : 1;
	Strike = Mesh.GetUnitAxis(EAxis::Y).GetSafeNormal2D();
	Meeting = Towards;
	bDiving = true;
	Begin(FootballMoves::Dive());
}

/** On to the turf in time for the ball. The clip slides on its right side, left boot first. */
void FTouchlineAnimProxy::StartSlide(float TimeToBall)
{
	bSliding = true;
	PlayThrough(TEXT("M_Relaxed_Slide_FootOut_Into_Sprint_Rfoot"), 20.f, 200.f, FMath::Clamp(0.33f / FMath::Max(TimeToBall, 0.1f), 0.9f, 1.9f), Striker == 1);
}

/** Hands trunk and legs back to the run. */
void FTouchlineAnimProxy::EndMove()
{
	for (int32 Side = 0; Side < 2; ++Side)
	{
		bLegChanged[Side] |= Swings[Side].bActive;
		Swings[Side].bActive = false;
	}
	if (Move && Move->bWholeBody)
	{
		bNewPlan = true;
		bLegChanged[1 - Striker] |= bStanding;
	}
	bFromMove |= Move != nullptr;
	bStanding = bDiving = bCocked = false;
	Move = nullptr;
}

/** Where body, boot and ball will be when they meet, and how the body has to be held to get there. */
void FTouchlineAnimProxy::AimMove()
{
	if (bCocked)
	{
		Strike = Mesh.GetUnitAxis(EAxis::Y).GetSafeNormal2D();
		Meeting = Ball;
	}
	else if (!bOwnClock && Action.IsActive())
	{
		Strike = bDiving ? Strike : Move->bMeetsBall ? ComesFrom : Action.Direction.GetSafeNormal2D();
		// Too late to go after a ball that has just been knocked elsewhere.
		if (bDiving || bRetimed || MoveTime < -0.1f || FVector::Dist2D(Action.BallPoint, Meeting) < 40.0) Meeting = Action.BallPoint;
	}
	const FVector Local = Mesh.InverseTransformVectorNoScale(Strike);
	StrikeHeading = static_cast<float>(FMath::Atan2(-Local.X, Local.Y));
	if (Motion == EFootballerMotion::Fall)
	{
		HipsReach = FVector::ZeroVector;
		return;
	}
	if (bDiving)
	{
		AimDive();
		return;
	}

	const FVector Body = Mesh.GetLocation() - Velocity * MoveTime;
	FVector Hips = Meeting + AlongStrike(FVector3f(Move->Hips.X, Move->Hips.Y, 0.f));
	if (Move->Part == EBallPart::Chest || Move->Part == EBallPart::Head)
	{
		const FVector Against = Mesh.TransformVector(FVector(BallAgainst(Plan.Contact)));
		Hips = Meeting - Against;
		Plan.Contact.Height = FMath::Clamp(static_cast<float>(Hips.Z), 64.f, 165.f);
	}
	else if (Move->Part == EBallPart::Hands)
	{
		Plan.Contact.Height = FMath::Max(Plan.Contact.Height, FMath::Min(static_cast<float>(Meeting.Z) - 104.f, 165.f));
	}
	else if (Move->Part == EBallPart::Thigh)
	{
		RaiseThigh();
	}
	else if (Move->Part == EBallPart::None || bCocked)
	{
		Hips = Body;
	}
	HipsReach = ((Hips - Body) * Flat).GetClampedToMaxSize(Move->Reach);

	Plan.bLeaves = Plan.Contact.Height > Tiptoe;
	if (Plan.bLeaves)
	{
		Plan.BackTime = FMath::Clamp(FMath::Sqrt(2.f * (Plan.Contact.Height - 88.f) / Gravity), 0.14f, 0.3f);
		Plan.ThroughTime = FMath::Sqrt(2.f * (Plan.Contact.Height - Plan.Through.Height) / Gravity);
		// Running, he lands on one foot and is off again; standing, on both.
		const float Running = FMath::Min(1.f, static_cast<float>(Velocity.Size2D()) / 400.f);
		Plan.EndTime = Plan.ThroughTime + FMath::Lerp(0.06f, -0.05f, Running);
		Plan.Land[0].Toe = FMath::Lerp(FVector3f(-12.f, -4.f, -76.f), FVector3f(-8.f, 34.f, -72.f), Running);
		Plan.Land[1].Toe = FMath::Lerp(FVector3f(12.f, 12.f, -76.f), FVector3f(8.f, -30.f, -56.f), Running);
	}

	StandingSpot = Meeting + AlongStrike(FVector3f(Move->Stand.X, Move->Stand.Y, 0.f));
	StandingSpot = Body + HipsReach + (StandingSpot - Body - HipsReach).GetClampedToMaxSize2D(44.0 + FMath::Max(0.f, Move->Reach - 24.f));
	StandingSpot.Z = 0.0;
}

/** A dive as high and as flat as it takes to get the gloves to the ball, then down on his side. */
void FTouchlineAnimProxy::AimDive()
{
	if (bOwnClock)
	{
		Meeting = Ball - BallVelocity * MoveTime + FVector(0.0, 0.0, -0.5 * Gravity * FMath::Square(MoveTime));
		// Too late for it, he still reaches for where it passes him, not behind himself.
		const double Behind = 25.0 - FVector::DotProduct(Meeting - Mesh.GetLocation(), Strike);
		const double Closing = -FVector::DotProduct(BallVelocity, Strike);
		if (Behind > 0.0) Meeting += Closing > 300.0 ? BallVelocity * (-Behind / Closing) : Strike * Behind;
	}
	Meeting.Z = FMath::Clamp(Meeting.Z, 12.0, 230.0);

	// The capsule is carried across the goal once the legs have loaded.
	const FVector Here = Mesh.GetLocation() * Flat;
	const FVector Body = Here + (FVector(DiveTo.X, DiveTo.Y, 0.0) - Here).GetClampedToMaxSize(600.0 * FMath::Max(0.f, -MoveTime - DiveDelay));
	const FVector Outward = AlongStrike(FVector3f(-1.f, 0.f, 0.f));
	// Sent the wrong way he stretches the way he went, not back at the ball.
	const double Beside = FVector::DotProduct(Meeting - Body, Outward);
	if (bOwnClock && Beside < -40.0) Meeting += Outward * (110.0 - Beside);
	const float Across = FMath::Clamp(static_cast<float>(FVector::DotProduct(Meeting - Body, Outward)), 10.f, 185.f);
	const float Height = static_cast<float>(Meeting.Z);

	constexpr float Length = 112.f;		// from the hips to a ball in outstretched gloves
	const float Hips = FMath::Clamp(30.f + 0.45f * Height, 32.f, 112.f);
	const float Rise = FMath::Clamp(Height - Hips, -Length, Length);
	const float Shift = FMath::Clamp(Across - FMath::Sqrt(FMath::Square(Length) - FMath::Square(Rise)), 8.f, 78.f);
	const float Flatness = FMath::RadiansToDegrees(FMath::Atan2(Across - Shift, Rise));
	const float Tip = FMath::Min(Flatness, 40.f + 50.f * FMath::Clamp(Across / 110.f, 0.f, 1.f));
	HipsReach = Outward * Shift;
	Plan.Contact.Height = Hips;
	Plan.Contact.HipsTip = -0.85f * Tip;
	Plan.Contact.ChestTip = -Tip;
	Plan.ThroughTime = FMath::Sqrt(2.f * FMath::Max(4.f, Hips - LyingHeight) / Gravity);
	Plan.EndTime = Plan.ThroughTime + 0.2f;
}

/** Puts the toe where the thigh comes up under the ball with the shin hanging down. */
void FTouchlineAnimProxy::RaiseThigh()
{
	constexpr float Thigh = 39.f, Shin = 42.5f, Sole = 15.f, Below = 19.f;	// Below: ball and thigh are this thick together
	const float Behind = -Move->Hips.Y;
	const float Above = static_cast<float>(Meeting.Z) - Move->Contact.Height + 2.5f;
	const float Angle = FMath::Atan2(Above, Behind) - FMath::Asin(FMath::Min(0.95f, Below / FMath::Sqrt(Behind * Behind + Above * Above)));
	const FVector3f Knee(0.f, Thigh * FMath::Cos(Angle) - Behind, Thigh * FMath::Sin(Angle) - Above);
	const FVector3f Ankle = Knee + FVector3f(0.f, -0.2f, -0.98f) * Shin;
	Plan.ContactBoot = { Ankle + FVector3f(0.f, 0.82f, -0.57f) * Sole, 0.f, 35.f };
}

/** Plays a stretch of one clip by itself, whatever the run would call for. */
void FTouchlineAnimProxy::PlayThrough(const TCHAR* Name, float From, float To, float AtRate, bool bInMirror)
{
	const int32 Next = Library->FindClip(Name);
	if (Next == INDEX_NONE) return;
	SwitchTo(Next, From, bInMirror);
	Rate = AtRate;
	PlayUntil = To;
	bFromMove = false;
}

/** From (towards the standing side, along the strike, up) to the world. */
FVector FTouchlineAnimProxy::AlongStrike(const FVector3f& Local) const
{
	const FVector Aside = FVector(Strike.Y, -Strike.X, 0.0) * (Striker == 1 ? 1.0 : -1.0);
	return Aside * Local.X + Strike * Local.Y + FVector(0.0, 0.0, Local.Z);
}

// ---------------------------------------------------------------------------------------------
// Boots
// ---------------------------------------------------------------------------------------------

/** Where a boot goes next in the move and when it is due there. False while the leg stays with the run. */
bool FTouchlineAnimProxy::NextKey(int32 Side, FVector& To, FVector& ToSpeed, FQuat4f& Turn, float& Due) const
{
	const FVector Spot = Mesh.GetLocation() * Flat;
	const bool bRight = Side == 1;
	if (Side == Striker && (Move->Part == EBallPart::Boot || Move->Part == EBallPart::Thigh))
	{
		if (MoveTime < -Move->Lead) return false;
		const FVector Back = AlongStrike(Move->BackBoot.Toe) + HipsShift;
		const FVector From = Swings[Side].bActive ? Swings[Side].Toe : ToeShown[Side] - Spot;
		// At short notice there is no time for a full backswing: the boot goes straight at the ball from wherever it is.
		const bool bBack = bCocked || -Move->BackTime - MoveTime > FVector::Dist(From, Back) / QuickestSwing;
		const FBootKey& Key = bBack ? Move->BackBoot : MoveTime <= 0.f ? Move->ContactBoot : Move->ThroughBoot;
		Due = bCocked ? MoveTime + 0.12f : bBack ? -Move->BackTime : MoveTime <= 0.f ? 0.f : Move->ThroughTime;
		To = AlongStrike(Key.Toe);
		if (Due != 0.f)
		{
			To += HipsShift;
			ToSpeed = FVector::ZeroVector;
		}
		else
		{
			const float Force = FMath::Lerp(0.7f, 1.f, Action.Power);
			To += Meeting - (Spot - Velocity * MoveTime);
			ToSpeed = AlongStrike(FVector3f(0.f, Move->Speed * Force, -Move->Dip)) - Velocity;
		}
		const float Heading = StrikeHeading + FMath::DegreesToRadians(bRight ? Key.Out : -Key.Out);
		Turn = Attitude(Heading, 0.f, 0.f) * FQuat4f(Left, -FMath::DegreesToRadians(Key.Down)) * Rest[bRight ? Body::FootR : Body::FootL];
		return true;
	}
	if (!Move->bLeaves || MoveTime < -0.65f * Move->BackTime) return false;

	const bool bRising = MoveTime <= 0.f;
	const FBootKey& Key = (bRising ? Move->Air : Move->Land)[Side == Striker ? 0 : 1];
	const FStance& Stance = bRising ? Move->Contact : Move->Through;
	const float Sign = Striker == 1 ? 1.f : -1.f;
	const FQuat4f Hips = Attitude(StrikeHeading + Sign * FMath::DegreesToRadians(Stance.HipsTurn), Stance.HipsLean, Sign * Stance.HipsTip);
	Due = bRising ? 0.f : Move->ThroughTime;
	To = (bRising ? HipsReach : HipsShift) + FVector(0.0, 0.0, Stance.Height) + Mesh.TransformVectorNoScale(FVector(Hips.RotateVector(Key.Toe * FVector3f(Sign, 1.f, 1.f))));
	ToSpeed = FVector::ZeroVector;
	Turn = Hips * Attitude(FMath::DegreesToRadians(bRight ? Key.Out : -Key.Out), Key.Down, 0.f) * Rest[bRight ? Body::FootR : Body::FootL];
	return true;
}

/** Boots that have left the run go from wherever they are now through the keys of the move. */
void FTouchlineAnimProxy::SwingBoots()
{
	const FVector Spot = Mesh.GetLocation() * Flat;
	const FQuat4f ToWorld(Mesh.GetRotation());
	for (int32 Side = 0; Side < 2; ++Side)
	{
		FVector To, ToSpeed;
		FQuat4f Turn;
		float Due;
		if (!NextKey(Side, To, ToSpeed, Turn, Due)) continue;
		FBootSwing& Boot = Swings[Side];
		if (!Boot.bActive) Boot = { true, ToeShown[Side] - Spot + Velocity * MoveStep, ToeSpeed[Side] - Velocity, FootShown[Side] };
		const float Remaining = Due - MoveTime + MoveStep;
		if (Remaining <= 0.f) continue;
		const FVector Before = Boot.Toe;
		Follow(Boot.Toe, Boot.Velocity, To, ToSpeed, Remaining, MoveStep);
		// Faster than any leg: it was told too late, and misses.
		Boot.Toe = Before + (Boot.Toe - Before).GetClampedToMaxSize(FastestBoot * MoveStep);
		Boot.Velocity = Boot.Velocity.GetClampedToMaxSize(FastestBoot);
		Boot.Toe.Z = FMath::Max(Boot.Toe.Z, 2.0);
		const float Share = 1.f - FMath::Square(1.f - FMath::Min(1.f, MoveStep / Remaining));
		Boot.Turn = FQuat4f::Slerp(Boot.Turn, ToWorld * Turn, Share);
	}
}

// ---------------------------------------------------------------------------------------------
// Hips, trunk and arms
// ---------------------------------------------------------------------------------------------

/** Rotations of the trunk and arms for a stance, each against the bone above it. */
void FTouchlineAnimProxy::TakeStance(const FStance& Stance, float Heading, FQuat4f* Local) const
{
	const float Sign = Striker == 1 ? 1.f : -1.f;
	const FQuat4f Hips = Attitude(Heading + Sign * FMath::DegreesToRadians(Stance.HipsTurn), Stance.HipsLean, Sign * Stance.HipsTip);
	const FQuat4f Chest = Attitude(Heading + Sign * FMath::DegreesToRadians(Stance.ChestTurn), Stance.ChestLean, Sign * Stance.ChestTip);
	FQuat4f Whole[TrunkBones];
	for (int32 Bone = 0; Bone < TrunkBones; ++Bone)
	{
		const float Share = FMath::Min(1.f, (Bone - Body::Pelvis) / static_cast<float>(Body::Spine5 - Body::Pelvis));
		Whole[Bone] = FQuat4f::Slerp(Hips, Chest, Share) * Rest[Bone];
	}
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const int32 Upper = Side == 0 ? Body::UpperArmL : Body::UpperArmR;
		const FVector3f* Arm = Side == Striker ? Stance.KickArm : Stance.OtherArm;
		const FVector3f Mirror(Sign, 1.f, 1.f);
		const FVector3f Along = Chest.RotateVector(Arm[0] * Mirror).GetSafeNormal();
		const FVector3f Fore = Chest.RotateVector(Arm[1] * Mirror).GetSafeNormal();
		const FVector3f Hinge = FVector3f::CrossProduct(Along, Fore).GetSafeNormal();
		Whole[Upper] = ArmTurn(Along, Hinge, Side);
		Whole[Upper + 1] = ArmTurn(Fore, Hinge, Side);
	}
	for (int32 Bone = 0; Bone < TrunkBones; ++Bone)
	{
		if (Bone == Body::HandL || Bone == Body::HandR) continue;	// hands stay as the run holds them
		Local[Bone] = Parent[Bone] == INDEX_NONE ? Whole[Bone] : Whole[Parent[Bone]].Inverse() * Whole[Bone];
	}
}

/** From the hips to a ball touching the chest or forehead of a player held like this, in the mesh's space. */
FVector3f FTouchlineAnimProxy::BallAgainst(const FStance& Stance) const
{
	const bool bHead = Move->Part == EBallPart::Head;
	const int32 Last = bHead ? Body::Head : Body::Spine5;
	FQuat4f Local[TrunkBones];
	TakeStance(Stance, StrikeHeading, Local);
	FQuat4f Turn = Local[Body::Pelvis];
	FVector3f At = FVector3f::ZeroVector;
	for (int32 Bone = Body::Spine1; Bone <= Last; ++Bone)
	{
		At += Turn.RotateVector(Offset[Bone]);
		Turn = Turn * Local[Bone];
	}
	return At + (Turn * Rest[Last].Inverse()).RotateVector(bHead ? FVector3f(0.f, 21.f, 13.f) : FVector3f(0.f, 27.f, 2.f));
}

/** Leans the run into turns and against braking, and lets the chest rise and fall. */
void FTouchlineAnimProxy::Enliven(FQuat4f* Local, float Dt)
{
	Liveliness = FMath::Lerp((Move && Move->bWholeBody) || PlayUntil > 0.f ? 0.f : 1.f, Liveliness, Fade(0.08f, Dt));
	const float Pace = static_cast<float>(Velocity.Size2D());
	Effort = FMath::Lerp(FMath::Square(FMath::Min(1.f, Pace / 700.f)), Effort, Fade(6.f, Dt));
	Breath = FMath::Fmod(Breath + Dt * UE_TWO_PI * FMath::Lerp(0.27f, 0.75f, Effort), UE_TWO_PI);

	const FVector There = Mesh.InverseTransformVectorNoScale(Push);
	const FVector2f Way = Turned(FVector2f(There.X, There.Y), -Swivel) / Gravity;
	const float Aside = FMath::Clamp(CVarLean.GetValueOnAnyThread() * Way.X, -0.2f, 0.2f);
	const float Forwards = FMath::Clamp(CVarLean.GetValueOnAnyThread() * Way.Y, -0.17f, 0.12f);
	const float Chest = FMath::Sin(Breath) * FMath::Lerp(0.012f, 0.05f, Effort) * FMath::GetMappedRangeValueClamped(FVector2f(80.f, 350.f), FVector2f(1.f, 0.25f), Pace);
	const FQuat4f Lean = FQuat4f::MakeFromRotationVector(FVector3f(-Forwards, Aside, 0.f) * (0.25f * Liveliness));
	const FQuat4f Rise = FQuat4f::MakeFromRotationVector(FVector3f(Chest - OwnPosture.X, 0.f, 0.f) * (0.5f * Liveliness));

	FQuat4f Whole[TrunkBones];
	for (int32 Bone = 0; Bone < TrunkBones; ++Bone)
	{
		const FQuat4f Above = Parent[Bone] == INDEX_NONE ? FQuat4f::Identity : Whole[Parent[Bone]];
		FQuat4f Turn = FQuat4f::Identity;
		if (Bone <= Body::Spine3) Turn = Lean;
		else if (Bone <= Body::Spine5) Turn = Rise;
		else if (Bone == Body::ClavicleL || Bone == Body::ClavicleR) Turn = FQuat4f(Ahead, (Bone == Body::ClavicleL ? -0.7f : 0.7f) * Chest * Liveliness);
		else if (Bone == Body::UpperArmL || Bone == Body::UpperArmR) Turn = FQuat4f(Ahead, (Bone == Body::UpperArmL ? -1.f : 1.f) * OwnPosture.Y * Liveliness);
		Local[Bone] = Above.Inverse() * Turn * Above * Local[Bone];
		Whole[Bone] = Above * Local[Bone];
	}
}

/** Hips, trunk and arms: the run's, or a move's instead. Every change of plan starts from the pose on screen. */
void FTouchlineAnimProxy::HoldTrunk(float Dt)
{
	const FQuat4f Heading(Up, Swivel);
	FQuat4f Wanted[TrunkBones];
	for (int32 Bone = 0; Bone < TrunkBones; ++Bone) Wanted[Bone] = Pose.Rotation[Bone];
	Wanted[Body::Pelvis] = Heading.Inverse() * Wanted[Body::Pelvis];
	float Height = Pose.Pelvis.Z;

	const bool bMove = Move && Move->bWholeBody;
	const bool bFree = !bMove && PlayUntil <= 0.f;
	if (bFree && NextMood && NextMood != Mood)
	{
		bNewPlan |= MoodShare > 0.05f;
		Mood = NextMood;
	}
	MoodShare = bMove ? 0.f : FMath::Lerp(bFree && NextMood ? NextMoodShare : 0.f, MoodShare, Fade(0.08f, Dt));
	const float Share = bMove ? 1.f : MoodShare;
	float WantedSpread = 0.f;
	if (Share > 0.01f)
	{
		const FStance Stance = bMove ? Move->At(MoveTime) : *Mood;
		// Nearly behind him, he goes on turning the way he has begun.
		float Turn = FMath::UnwindRadians(StrikeHeading - Swivel);
		if (FMath::Abs(Turn) > 2.f && Turn * TrunkTurn < 0.f) Turn = TrunkTurn;
		TrunkTurn = bMove ? FMath::Clamp(Turn, -1.05f, 1.05f) : 0.f;
		FQuat4f Taking[TrunkBones];
		for (int32 Bone = 0; Bone < TrunkBones; ++Bone) Taking[Bone] = Wanted[Bone];
		TakeStance(Stance, TrunkTurn, Taking);
		for (int32 Bone = 0; Bone < TrunkBones; ++Bone) Wanted[Bone] = FQuat4f::Slerp(Wanted[Bone], Taking[Bone], Share);
		Height = FMath::Lerp(Height, Turf + Stance.Height, Share);
		WantedSpread = Stance.Spread * Share;
	}
	Spread = FMath::Lerp(WantedSpread, Spread, Fade(0.08f, Dt));
	Enliven(Wanted, Dt);

	// No joint leaps, whatever the reason: a sudden change is met like a new plan.
	for (int32 Bone = 0; Bone < TrunkBones && !bNewPlan && !bSnap; ++Bone)
	{
		bNewPlan = Difference(FQuat4f::MakeFromRotationVector(Lag[Bone]) * Wanted[Bone], Held[Bone]).Size() > 0.12f + 22.f * Dt;
	}
	bSnap = false;
	const float HalfLife = bMove && MoveTime <= 0.f ? FMath::Clamp(-0.3f * MoveTime, 0.015f, 0.07f) : 0.1f;
	if (bNewPlan)
	{
		for (int32 Bone = 0; Bone < TrunkBones; ++Bone)
		{
			Lag[Bone] = Difference(Held[Bone], Wanted[Bone]);
			LagSpeed[Bone] = (Difference(Held[Bone], HeldBefore[Bone]) / FMath::Max(Dt, 0.004f)).GetClampedToMaxSize(12.f);
		}
		HeightLag = HeldHeight - Height;
		HeightLagSpeed = 0.f;
		bNewPlan = false;
	}
	for (int32 Bone = 0; Bone < TrunkBones; ++Bone)
	{
		if (Lag[Bone].SizeSquared() + LagSpeed[Bone].SizeSquared() * 0.01f > 1e-6f)
		{
			// Hips and chest have to be there in time; the arms may follow.
			Settle(Lag[Bone], LagSpeed[Bone], Bone >= Body::ClavicleL ? FMath::Max(HalfLife, 0.05f) : HalfLife, Dt);
			Wanted[Bone] = FQuat4f::MakeFromRotationVector(Lag[Bone]) * Wanted[Bone];
		}
		HeldBefore[Bone] = Held[Bone];
		Held[Bone] = Wanted[Bone];
		Pose.Rotation[Bone] = Wanted[Bone];
	}
	Pose.Rotation[Body::Pelvis] = Heading * Wanted[Body::Pelvis];
	Settle(HeightLag, HeightLagSpeed, HalfLife, Dt);
	HeldHeight = Height + HeightLag;

	if (Move && MoveTime <= 0.f && MoveStep > 0.f) Follow(HipsShift, HipsShiftSpeed, HipsReach, FVector::ZeroVector, MoveStep - MoveTime, MoveStep);
	else if (!bDiving) Settle(HipsShift, HipsShiftSpeed, PlayUntil > 0.f ? 0.35f : 0.1f, Dt);
	const FVector3f Shift(Mesh.InverseTransformVector(HipsShift));
	Pose.Pelvis = FVector3f(Pose.Pelvis.X + Shift.X, Pose.Pelvis.Y + Shift.Y, HeldHeight);
}

// ---------------------------------------------------------------------------------------------
// Gloves and eyes
// ---------------------------------------------------------------------------------------------

/** Both hands to a ball being caught, carried or thrown; one if it is held out to the side. */
void FTouchlineAnimProxy::ReachForBall(float Dt)
{
	const bool bCatching = Move && Move->Part == EBallPart::Hands && MoveTime <= 0.f && Action.Motion != EFootballerMotion::ThrowRelease;
	if (!bCatching && !bCarries && FMath::Max(Grip[0], Grip[1]) < 0.01f) return;
	if (bCatching || bCarries)
	{
		const FVector3f Next(Mesh.InverseTransformPosition(bCatching ? Meeting : Ball));
		if (bCatching != bWasCatching || FVector3f::Dist(Next, GripPoint) > 25.f) GripLag += GripPoint - Next;
		GripPoint = Next;
		bWasCatching = bCatching;
	}
	Settle(GripLag, GripLagSpeed, 0.05f, Dt);
	const FVector3f Point = GripPoint + GripLag;

	const FQuat4f Chest = Posed.Rotation[Body::Spine5] * Rest[Body::Spine5].Inverse();
	const FVector3f Shoulders = (Posed.Position[Body::UpperArmL] + Posed.Position[Body::UpperArmR]) * 0.5f;
	const FVector3f Way = (Point - Shoulders).GetSafeNormal();
	const float Aside = Chest.UnrotateVector(Point - Shoulders).X;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const float Out = Side == 0 ? 1.f : -1.f;
		const bool bAlone = !bCatching && FMath::Abs(Aside) > 14.f;
		const bool bHolds = (bCatching || bCarries) && (!bAlone || Aside * Out > 0.f);
		Grip[Side] = FMath::Lerp(bHolds ? 1.f : 0.f, Grip[Side], Fade(bCatching ? FMath::Clamp(-0.2f * MoveTime, 0.008f, 0.06f) : 0.06f, Dt));
		if (Grip[Side] < 0.01f) continue;

		// Palms on either side of the ball and a little behind it, fingers carrying on from the forearm.
		const FVector3f Palm = bAlone ? Chest.RotateVector(FVector3f(0.f, -0.8f, -0.6f)) : (Chest.RotateVector(FVector3f(Out * 0.8f, 0.f, 0.f)) - Way * 0.55f).GetSafeNormal();
		const FVector3f Fingers = FVector3f::VectorPlaneProject(bAlone ? Up : Way, Palm).GetSafeNormal();
		const FVector3f Wrist = Point + Palm * 14.f - Fingers * 8.f;
		SolveArm(Side, Wrist, Fingers, Palm, Chest, Grip[Side]);
	}
}

void FTouchlineAnimProxy::SignalFoul()
{
	const FQuat4f Chest = Posed.Rotation[Body::Spine5] * Rest[Body::Spine5].Inverse();
	if (Signal.PointWeight > 0.f)
	{
		const FVector3f Way(-Signal.Point.Y, Signal.Point.X, Signal.Point.Z);
		SolveArm(0, Posed.Position[Body::UpperArmL] + Way * 72.f, Way,
			FVector3f::VectorPlaneProject(Up, Way).GetSafeNormal(), Chest, Signal.PointWeight);
	}
	if (Signal.Reach <= 0.f) return;

	// From the right hip, out in front of the chest, then straight up.
	const float T = Signal.Lift;
	const FVector3f Pocket = Pose.Pelvis + Chest.RotateVector(FVector3f(-19.f, 7.f, 6.f));
	const FVector3f High = Posed.Position[Body::UpperArmR] + FVector3f(-4.f, 8.f, 71.f);
	const FVector3f Wrist = FMath::Lerp(Pocket, High, T) + Ahead * (38.f * FMath::Sin(UE_PI * T));
	const float Angle = FMath::Lerp(-0.85f, UE_HALF_PI, T);
	SolveArm(1, Wrist, Ahead * FMath::Cos(Angle) + Up * FMath::Sin(Angle), Left, Chest, Signal.Reach);
}

/** Bends an arm so that the wrist gets to the target, as far as it reaches, with the palm on the ball. */
void FTouchlineAnimProxy::SolveArm(int32 Side, const FVector3f& Wrist, const FVector3f& Fingers, const FVector3f& Palm, const FQuat4f& Chest, float Weight)
{
	const int32 Upper = Side == 0 ? Body::UpperArmL : Body::UpperArmR;
	const int32 Collar = Upper - 1;
	const float Out = Side == 0 ? 1.f : -1.f;
	const float LengthA = Offset[Upper + 1].Size();
	const float LengthB = Offset[Upper + 2].Size();

	// The collar bone gives a little towards the target.
	const FVector3f Root = Posed.Position[Collar];
	const FQuat4f Shrug = FQuat4f::Slerp(FQuat4f::Identity, FQuat4f::FindBetweenVectors(Posed.Position[Upper] - Root, Wrist - Root), 0.22f * Weight);
	const FQuat4f CollarTurn = Shrug * Posed.Rotation[Collar];
	const FVector3f Shoulder = Root + CollarTurn.RotateVector(Offset[Upper]);

	const FVector3f Line = Wrist - Shoulder;
	const FVector3f Way = Line.GetSafeNormal();
	const float Span = FMath::Clamp(Line.Size(), 14.f, (LengthA + LengthB) * 0.995f);
	const float Raised = FMath::Clamp(Chest.UnrotateVector(Way).Z, 0.f, 1.f);
	const FVector3f ElbowWay = Chest.RotateVector(FVector3f(Out * 0.6f, FMath::Lerp(-0.3f, 0.5f, Raised), -0.8f * (1.f - Raised)));
	const FVector3f Pole = FVector3f::VectorPlaneProject(ElbowWay, Way).GetSafeNormal();
	const float Cos = FMath::Clamp((LengthA * LengthA + Span * Span - LengthB * LengthB) / (2.f * LengthA * Span), -1.f, 1.f);
	const FVector3f Along = Way * Cos + Pole * FMath::Sqrt(1.f - Cos * Cos);
	const FVector3f Fore = (Way * Span - Along * LengthA).GetSafeNormal();
	const FVector3f Hinge = FVector3f::CrossProduct(Along, Fore).GetSafeNormal();

	const FVector3f HandX = Fingers * Out;
	const FVector3f HandY = Palm * Out;		// the palm looks the other way
	const FQuat4f Hand = FMatrix44f(HandX, HandY, FVector3f::CrossProduct(HandX, HandY), FVector3f::ZeroVector).ToQuat();
	const FQuat4f Turned[3] = { ArmTurn(Along, Hinge, Side), ArmTurn(Fore, Hinge, Side), Hand };
	Pose.Rotation[Collar] = Posed.Rotation[Body::Spine5].Inverse() * CollarTurn;
	FQuat4f Above = CollarTurn;
	for (int32 i = 0; i < 3; ++i)
	{
		const FQuat4f Whole = FQuat4f::Slerp(Shrug * Posed.Rotation[Upper + i], Turned[i], Weight);
		Pose.Rotation[Upper + i] = Above.Inverse() * Whole;
		Above = Whole;
	}
}

/** Now and then a look away from the ball to another player. Runs on the game thread. */
void FTouchlineAnimProxy::Glance(const AFootballerCharacter& Player, const ATouchlineGameMode& Match, float Dt)
{
	const TArray<AFootballerCharacter*>& Players = Match.GetPlayers();
	// Nobody takes his eyes off a ball that is close or struck hard, and a keeper none that is in his half.
	const double Near = Player.Attributes.Role == EPlayerRole::GK ? 5000.0 : 700.0;
	const bool bBusy = Move || BallVelocity.Size() > 1300.0 || (FVector::Dist2D(Ball, Mesh.GetLocation()) < Near && !bCarries);
	GlanceTimer -= Dt;
	if (bBusy) GlancesAt = INDEX_NONE;
	else if (GlanceTimer <= 0.f)
	{
		const bool bBack = GlancesAt != INDEX_NONE;
		GlancesAt = bBack ? INDEX_NONE : Whims.RandHelper(Players.Num());
		GlanceTimer = bBack ? Whims.FRandRange(1.5f, 5.f) : Whims.FRandRange(0.45f, 1.f);
	}
	const bool bLooksAway = Players.IsValidIndex(GlancesAt) && Players[GlancesAt] && Players[GlancesAt] != &Player;
	EyesOn = bLooksAway ? Players[GlancesAt]->GetActorLocation() + FVector(0.0, 0.0, 50.0) : Ball;
}

/** Eyes on the ball, or on whom he glances at, within what a neck can do. */
void FTouchlineAnimProxy::LookAtBall(float Dt)
{
	const FQuat4f Chest = Posed.Rotation[Body::Spine5] * Rest[Body::Spine5].Inverse();
	const FVector3f There(Mesh.InverseTransformPosition(EyesOn));
	const FVector3f Seen = Chest.UnrotateVector(There - Posed.Position[Body::Head]).GetSafeNormal();
	FVector2f Wanted(FMath::Atan2(-Seen.X, Seen.Y), FMath::Asin(Seen.Z));
	const float Behind = FMath::GetMappedRangeValueClamped(FVector2f(1.9f, 2.6f), FVector2f(1.f, 0.f), FMath::Abs(Wanted.X));
	// The neck is stiff while the forehead goes through the ball.
	const float Loose = Move && Move->Part == EBallPart::Head ? FMath::Min(1.f, FMath::Abs(MoveTime) / 0.2f) : 1.f;
	Wanted.X = FMath::Clamp(Wanted.X, -1.2f, 1.2f) * Behind * Loose;
	Wanted.Y = FMath::Clamp(Wanted.Y, -0.95f, 0.5f) * Behind * Loose;

	FVector2f Off = Gaze - Wanted;
	Settle(Off, GazeSpeed, Loose < 1.f ? 0.04f : 0.09f, Dt);
	Gaze = Wanted + Off;

	const FQuat4f Facing = Chest * FQuat4f(Up, Gaze.X) * FQuat4f(Left, Gaze.Y) * Rest[Body::Head];
	const FQuat4f Turn = FQuat4f::Slerp(FQuat4f::Identity, Facing * Posed.Rotation[Body::Head].Inverse(), 0.9f);
	const FQuat4f Neck1 = FQuat4f::Slerp(FQuat4f::Identity, Turn, 0.3f) * Posed.Rotation[Body::Neck1];
	const FQuat4f Neck2 = FQuat4f::Slerp(FQuat4f::Identity, Turn, 0.6f) * Posed.Rotation[Body::Neck2];
	Pose.Rotation[Body::Neck1] = Posed.Rotation[Body::Spine5].Inverse() * Neck1;
	Pose.Rotation[Body::Neck2] = Neck1.Inverse() * Neck2;
	Pose.Rotation[Body::Head] = Neck2.Inverse() * Turn * Posed.Rotation[Body::Head];
}

/** How the player carries himself while he is not playing the ball. Runs on the game thread. */
void FTouchlineAnimProxy::PickMood(const AFootballerCharacter& Player, const ATouchlineGameMode& Match)
{
	const float Away = static_cast<float>(FVector::Dist2D(Ball, Player.GetActorLocation()));
	NextMood = nullptr;
	NextMoodShare = 0.f;
	if (Player.WindUpPower > 0.f)
	{
		if (!Move && (Mood != &FootballMoves::WindUp() || MoodShare < 0.05f)) Striker = Mesh.InverseTransformPosition(Ball).X < 14.0 ? 1 : 0;
		NextMood = &FootballMoves::WindUp();
		NextMoodShare = 0.5f;
	}
	else if (Match.Phase == EMatchPhase::Goal)
	{
		// The ball lies in the net of the team that let it in.
		const bool bScored = (Ball.X > 0.0) == (Player.Team == ETouchlineTeam::Coral);
		NextMood = !bScored ? &FootballMoves::Slump() : Player.PlayerId % 3 == 0 ? &FootballMoves::Wings() : &FootballMoves::ArmsUp();
		NextMoodShare = 0.85f;
	}
	else if (Player.Attributes.Role == EPlayerRole::GK && !bCarries)
	{
		NextMood = &FootballMoves::KeeperReady();
		NextMoodShare = 0.9f * FMath::GetMappedRangeValueClamped(FVector2f(3400.f, 2200.f), FVector2f(0.f, 1.f), Away)
			* FMath::GetMappedRangeValueClamped(FVector2f(350.f, 560.f), FVector2f(1.f, 0.f), static_cast<float>(Velocity.Size2D()));
	}
	else if (Player.bIsJockeying)
	{
		NextMood = &FootballMoves::Jockey();
		NextMoodShare = 0.6f;
	}
}
