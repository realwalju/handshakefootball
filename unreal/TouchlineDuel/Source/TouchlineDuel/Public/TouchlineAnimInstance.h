#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "FootballMoves.h"
#include "MotionLibrary.h"
#include "MatchReferee.h"
#include "TouchlineTypes.h"
#include "TouchlineAnimInstance.generated.h"

class AFootballerCharacter;
class ATouchlineGameMode;

/** The main joints in the mesh's own space: +Y is ahead of the capsule, +X its left, Z up. */
struct FBodyPose
{
	FQuat4f Rotation[Body::Num];
	FVector3f Position[Body::Num];
};

/** One boot's hold on the turf. */
struct FFootHold
{
	bool bPlanted = false;
	FVector Spot = FVector::ZeroVector;		// world position of the planted toe
	FVector Gap = FVector::ZeroVector;		// how far the toe was from its animation when it lifted; closes during the swing
	float Twist = 0.f;						// turn of the foot against its animation while the body turns above it
	float LiftedTwist = 0.f;
	float SwingAge = 0.f;
	float SwingLength = 0.f;
	float Hop = 0.f;						// extra height for a step the clip did not have
};

/** A leg while a move has taken it out of the run. Followed from the body's spot on the turf, in the world's directions. */
struct FBootSwing
{
	bool bActive = false;
	FVector Toe = FVector::ZeroVector;
	FVector Velocity = FVector::ZeroVector;
	FQuat4f Turn = FQuat4f::Identity;		// of the foot
};

/**
 * Worker-thread side. Motion matching picks the motion-capture frame that best continues what the player is
 * doing; its stride is stretched and turned to the capsule's real velocity and the boots are held on the turf.
 * Moves with the ball take over the trunk and the legs they need, and hand them back to the run afterwards.
 */
struct FTouchlineAnimProxy : public FAnimInstanceProxy
{
	FTouchlineAnimProxy() = default;
	explicit FTouchlineAnimProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}

	virtual void PreUpdate(UAnimInstance* Instance, float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;

private:
	void MapBones(const FBoneContainer& Container);

	void TurnBody(float Dt);
	void ChooseClip();
	void PlayClip(float Dt);
	void SwitchTo(int32 NewClip, float NewFrame, bool bInMirror);
	void PlayThrough(const TCHAR* Name, float From, float To, float AtRate, bool bInMirror);
	void SampleClip(int32 AtClip, float AtFrame, bool bInMirror, FMotionPose& Out) const;
	FMotionQuery Ask() const;

	void PlaceFeet(float Dt);
	FVector3f FitToe(int32 Side, float Dt);
	void HoldFoot(int32 Side, float Dt, bool bDown, float StepTime, FVector3f& Toe);
	void SolveLeg(int32 Side, const FVector3f& Toe, const FQuat4f& FootRotation, const FQuat4f& ToeRotation, const FVector3f& Hinge, float Dt);

	void ChainFrom(int32 FirstBone);

	// Moves with the ball (TouchlineAnimActions.cpp).
	void FollowAction(float Dt);
	void StartMove();
	void StartMotion();
	void DrawLegBack();
	void StartDive(const FVector& Towards);
	void StartSlide(float TimeToBall);
	void Begin(const FMove& Next);
	void EndMove();
	void AimMove();
	void AimDive();
	void RaiseThigh();
	FVector AlongStrike(const FVector3f& Local) const;
	bool NextKey(int32 Side, FVector& To, FVector& ToSpeed, FQuat4f& Turn, float& Due) const;
	void SwingBoots();
	void PickMood(const AFootballerCharacter& Player, const ATouchlineGameMode& Match);
	void Glance(const AFootballerCharacter& Player, const ATouchlineGameMode& Match, float Dt);
	void HoldTrunk(float Dt);
	void Enliven(FQuat4f* Local, float Dt);
	void TakeStance(const FStance& Stance, float Heading, FQuat4f* Local) const;
	FVector3f BallAgainst(const FStance& Stance) const;
	void ReachForBall(float Dt);
	void SignalFoul();
	void SolveArm(int32 Side, const FVector3f& Wrist, const FVector3f& Fingers, const FVector3f& Palm, const FQuat4f& Chest, float Weight);
	void StayAboveTurf(float Dt);
	void LookAtBall(float Dt);

	const UMotionLibrary* Library = nullptr;

	// Bone tables for the mesh in use.
	uint16 MappedSerial = 0;
	int32 BoneCount = 0;
	int32 Compact[Body::MaxBones];
	int32 Twin[Body::MaxBones];				// the same bone on the other side of the body
	int32 Parent[Body::Num];
	FVector3f Offset[Body::Num];
	FQuat4f Rest[Body::Num];				// standing at attention, in the mesh's space

	// Copied from the player each frame.
	FTransform Mesh = FTransform::Identity;
	FRefereeSignal Signal;
	bool bBooked = false;
	FVector Velocity = FVector::ZeroVector;
	FVector WantedBefore = FVector::ZeroVector;
	TArray<FTransform> Path;
	float PendingTime = 0.f;
	float SearchTimer = 0.f;
	bool bSearch = false;
	bool bFromMove = false;						// the run has to pick up from wherever a move left the legs
	bool bJumpedAway = true;
	FBallAction Action;
	bool bNewAction = false;
	EFootballerMotion Motion = EFootballerMotion::None;
	float MotionLeft = 0.f;
	bool bNewMotion = false;					// one that comes without a ball action
	FVector Ball = FVector::ZeroVector;
	FVector BallVelocity = FVector::ZeroVector;
	bool bCarries = false;						// the ball is in his hands
	FVector DiveTo = FVector::ZeroVector;
	float DiveDelay = 0.f;
	float WindUp = 0.f;							// above zero while the kick button is held

	// What is playing.
	int32 Clip = 0;
	float Frame = 0.f;
	float Rate = 1.f;
	bool bMirrored = false;
	float PlayUntil = 0.f;						// above zero a clip runs by itself up to this frame
	float SinceSwitch = 1.f;
	FMotionPose Pose;
	FVector3f Bend[Body::MaxBones];			// what is left of the previous clip: rotation still to be worked off, and its speed
	FVector3f BendSpeed[Body::MaxBones];
	FVector3f PelvisGap = FVector3f::ZeroVector;
	FVector3f PelvisGapSpeed = FVector3f::ZeroVector;

	// How it is fitted to the capsule.
	FVector2f Speed = FVector2f::ZeroVector;	// over the ground, in the mesh's space
	float Swivel = 0.f;							// body heading against the capsule's
	float SwivelSpeed = 0.f;
	float HeadingBefore = 0.f;
	float BodyTurn = 0.f;						// how far the legs turned this frame beyond what the clip shows
	float Stride = 1.f;
	float Steer = 0.f;							// turn of the stride against the clip's
	FVector2f FitBefore[2] = { FVector2f::ZeroVector, FVector2f::ZeroVector };	// correction of each toe for stride and steer
	FVector2f FitGap[2] = { FVector2f::ZeroVector, FVector2f::ZeroVector };		// what a change of clip would have made it jump
	FFootHold Feet[2];
	float Sink = 0.f;							// how far the hips drop so that both boots can reach the turf
	float Turf = 0.f;							// its height in the mesh's space
	float LyingLift = 0.f;							// how far a lying body is lifted to lie on it, not in it
	FBodyPose Posed;

	// The move being made.
	FMove Plan;									// fitted to this ball
	const FMove* Move = nullptr;				// Plan, while there is one
	EFootballerMotion Making = EFootballerMotion::None;
	float Missing = 0.f;						// for how long its ball action has been gone
	bool bRetimed = false;						// the moment of contact has just been changed
	bool bOwnClock = false;						// it runs by itself rather than by a ball action
	bool bCocked = false;						// it waits at the end of the backswing
	bool bDiving = false;
	bool bSliding = false;
	int32 Striker = 1;							// its leg, or the side it goes to
	float MoveClock = 0.f;						// time from contact before rounding to a frame
	float MoveTime = 0.f;						// from contact, negative before
	float MoveStep = 0.f;						// how far that has come since the last pose
	FVector Strike = FVector::ForwardVector;	// the way the ball is sent
	float StrikeHeading = 0.f;					// the same as a heading in the mesh's space
	float TrunkTurn = 0.f;					// how far the trunk turns to it from the run
	FVector Meeting = FVector::ZeroVector;		// the ball at contact
	FVector StandingSpot = FVector::ZeroVector;	// for the toe of the other foot
	bool bStanding = false;						// that foot is held there
	FVector ComesFrom = FVector::ForwardVector;	// where the ball came from
	FVector HipsReach = FVector::ZeroVector;	// how far the hips go to meet the ball
	FBootSwing Swings[2];
	bool bLedKnee[2] = { false, false };		// the move rather than the run decides where a knee points
	FVector3f KneeShown[2] = { FVector3f::ZeroVector, FVector3f::ZeroVector };	// as last drawn, off the line from hip to ankle
	float KneeLag[2] = { 0.f, 0.f };			// what is left of a change of that, as an angle about the line
	FVector HipsShift = FVector::ZeroVector;
	FVector HipsShiftSpeed = FVector::ZeroVector;

	// What makes a runner a person: he leans, breathes and looks around, each in his own way.
	FVector Push = FVector::ZeroVector;			// how his velocity has been changing lately, cm/s2
	FVector2f OwnPosture = FVector2f::ZeroVector;	// chest forwards, arms away from the body, radians
	float Liveliness = 0.f;						// 0 while a move or clip runs by itself
	float Effort = 0.f;							// out of breath, 0..1
	float Breath = 0.f;
	FRandomStream Whims;						// his own, so that match play is not disturbed
	float GlanceTimer = 2.f;
	int32 GlancesAt = INDEX_NONE;				// a player, or the ball
	FVector EyesOn = FVector::ZeroVector;

	// Trunk and arms as last drawn, and what is left of the pose before the last change of plan.
	bool bNewPlan = false;
	bool bSnap = true;							// put somewhere else: nothing to carry on from
	const FStance* Mood = nullptr;				// how he carries himself while he is not playing the ball
	const FStance* NextMood = nullptr;
	float MoodShare = 0.f;
	float NextMoodShare = 0.f;
	float Spread = 0.f;
	FQuat4f Held[Body::ThighL];
	FQuat4f HeldBefore[Body::ThighL];
	FVector3f Lag[Body::ThighL];
	FVector3f LagSpeed[Body::ThighL];
	float HeldHeight = 90.f;
	float HeightLag = 0.f;
	float HeightLagSpeed = 0.f;

	// Boots as last drawn, in the world, and what is left of a boot's attitude before a change of plan.
	FVector ToeShown[2] = { FVector::ZeroVector, FVector::ZeroVector };
	FVector ToeSpeed[2] = { FVector::ZeroVector, FVector::ZeroVector };
	FQuat4f FootShown[2] = { FQuat4f::Identity, FQuat4f::Identity };
	bool bLegChanged[2] = { false, false };
	FVector3f FootLag[2] = { FVector3f::ZeroVector, FVector3f::ZeroVector };
	FVector3f FootLagSpeed[2] = { FVector3f::ZeroVector, FVector3f::ZeroVector };

	// Hands on the ball.
	float Grip[2] = { 0.f, 0.f };
	FVector3f GripPoint = FVector3f::ZeroVector;
	FVector3f GripLag = FVector3f::ZeroVector;
	FVector3f GripLagSpeed = FVector3f::ZeroVector;
	bool bWasCatching = false;

	FVector2f Gaze = FVector2f::ZeroVector;		// of the head against the chest: to the right, up
	FVector2f GazeSpeed = FVector2f::ZeroVector;

	friend class UTouchlineAnimInstance;
};

/** Everything a footballer's body does, built in C++ on top of the motion library, so no AnimBlueprint asset is needed. */
UCLASS(Transient)
class TOUCHLINEDUEL_API UTouchlineAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	virtual void NativeInitializeAnimation() override;

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FTouchlineAnimProxy(this); }

private:
	UPROPERTY() TObjectPtr<UMotionLibrary> Library;

	friend struct FTouchlineAnimProxy;
};
