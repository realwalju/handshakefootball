#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "MotionLibrary.generated.h"

class UAnimSequence;

/** The bones the animation code reasons about, parents first. They lead every library's bone list. */
namespace Body
{
	enum EBone : int32
	{
		Pelvis, Spine1, Spine2, Spine3, Spine4, Spine5, Neck1, Neck2, Head,
		ClavicleL, UpperArmL, LowerArmL, HandL,
		ClavicleR, UpperArmR, LowerArmR, HandR,
		ThighL, CalfL, FootL, ToeL,
		ThighR, CalfR, FootR, ToeR,
		Num
	};
	constexpr int32 MaxBones = 80;	// with fingers and twist bones

	const TArray<FName>& Names();
}

/** One motion-capture clip inside the library. */
struct FMotionClip
{
	FName Name;
	int32 First = 0;
	int32 Num = 0;
	bool bLoop = false;
	bool bLocomotion = false;	// open to Search

	/** Frames until the end, or until a loop starts again: a loop's last frame repeats its first. */
	int32 Length() const { return Num - 1; }
};

/** Everything about a frame except the joint rotations. The clip's own ground track is Root; the rest is relative to it. */
struct FMotionFrame
{
	FVector3f Root = FVector3f::ZeroVector;		// x, y and heading in radians
	FVector3f Pelvis = FVector3f::ZeroVector;
	FVector3f Toe[2];							// left, right
};

/** What a player is doing and about to do, seen from his own feet: +Y is ahead, +X is left, as on the mannequin. */
struct FMotionQuery
{
	static constexpr int32 Horizons = 4;
	static constexpr float Times[Horizons] = { 0.15f, 0.3f, 0.5f, 0.8f };

	FVector2f Position[Horizons];
	FVector2f Facing[Horizons];
	FVector2f Velocity = FVector2f::ZeroVector;
	FVector3f Toe[2];
	FVector3f ToeVelocity[2];
};

/** A pose as rotations relative to each parent, plus where the pelvis is. */
struct FMotionPose
{
	FQuat4f Rotation[Body::MaxBones];
	FVector3f Pelvis = FVector3f::ZeroVector;
};

/**
 * Motion capture baked into one compact asset by Tools/import_animations.py: joint rotations at 30 frames
 * a second, with the features needed to find the frame that best continues what a player is doing.
 */
UCLASS(BlueprintType)
class TOUCHLINEDUEL_API UMotionLibrary : public UDataAsset
{
	GENERATED_BODY()

public:
	static constexpr float FrameRate = 30.f;

	static UMotionLibrary* Get();

	/** Editor only: replaces the contents with these clips. */
	UFUNCTION(BlueprintCallable, Category = "Motion")
	bool Bake(const TArray<UAnimSequence*>& Sequences);

	virtual void Serialize(FArchive& Ar) override;
	virtual void PostLoad() override;

	const TArray<FName>& GetBones() const { return Bones; }
	const FMotionClip& GetClip(int32 Clip) const { return Clips[Clip]; }
	int32 FindClip(FName Name) const { return Clips.IndexOfByPredicate([Name](const FMotionClip& Clip) { return Clip.Name == Name; }); }

	/** Frame is counted from the start of the clip and may fall between two frames. */
	void Sample(int32 Clip, float Frame, FMotionPose& Out) const;

	/** Speed over the ground (x, y, in the body's own directions) and turning rate at normal playback. */
	FVector3f RootVelocity(int32 Clip, float Frame) const;
	FVector3f ToePosition(int32 Clip, float Frame, int32 Side) const;
	FVector3f ToeVelocity(int32 Clip, float Frame, int32 Side) const;
	bool IsToeDown(int32 Clip, float Frame, int32 Side) const;
	/** Seconds of playback until this toe next lands; a second if it does not. */
	float TimeToLanding(int32 Clip, float Frame, int32 Side) const;

	/** How badly a frame continues the query. Zero is perfect, one is a metre or so out of step. */
	float Cost(const FMotionQuery& Query, int32 Clip, float Frame) const;
	/** The locomotion frame that continues the query best. Returns its cost. */
	float Search(const FMotionQuery& Query, int32& OutClip, float& OutFrame) const;

private:
	/** A query as weighted numbers, ordered so that the most telling differences come first. */
	struct alignas(16) FFeatures { float Values[32]; };

	static FFeatures Weigh(const FMotionQuery& Query);
	FMotionQuery Describe(int32 Clip, float Frame) const;
	/** Ground track at any frame, carried on past the ends of the clip. */
	FVector3f RootAt(const FMotionClip& Clip, float Frame) const;
	void PrepareSearch();

	TArray<FName> Bones;
	TArray<FMotionClip> Clips;
	TArray<FMotionFrame> Frames;
	TArray<int16> Rotations;

	// Worked out on load.
	TArray<uint8> ToesDown;
	TArray<FFeatures> Features;
	TArray<FIntPoint> Candidates;	// clip and frame, one for each entry of Features
};
