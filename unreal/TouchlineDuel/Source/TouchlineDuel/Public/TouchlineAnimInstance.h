#pragma once

#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimInstanceProxy.h"
#include "TouchlineAnimInstance.generated.h"

class UAnimSequence;

/** Worker-thread side: blends the motion-capture loops and layers a kicking leg on top. */
struct FTouchlineAnimProxy : public FAnimInstanceProxy
{
	FTouchlineAnimProxy() = default;
	explicit FTouchlineAnimProxy(UAnimInstance* Instance) : FAnimInstanceProxy(Instance) {}

	virtual void PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds) override;
	virtual bool Evaluate(FPoseContext& Output) override;

	const UAnimSequence* ClipA = nullptr;
	const UAnimSequence* ClipB = nullptr;
	float Phase = 0.f;
	float BlendB = 0.f;
	float KickAngle = 0.f; // radians, positive swings the right leg forward
	float KneeAngle = 0.f;
};

/**
 * Speed-driven locomotion (idle, walk, run, sprint, slide) built entirely in C++ so no
 * AnimBlueprint asset is needed. Also leans the body into acceleration and turns.
 */
UCLASS(Transient)
class TOUCHLINEDUEL_API UTouchlineAnimInstance : public UAnimInstance
{
	GENERATED_BODY()

public:
	virtual void NativeInitializeAnimation() override;
	virtual void NativeUpdateAnimation(float DeltaSeconds) override;

	UPROPERTY() TObjectPtr<UAnimSequence> Idle;
	UPROPERTY() TObjectPtr<UAnimSequence> Walk;
	UPROPERTY() TObjectPtr<UAnimSequence> Run;
	UPROPERTY() TObjectPtr<UAnimSequence> Sprint;
	UPROPERTY() TObjectPtr<UAnimSequence> Slide;

	const UAnimSequence* ClipA = nullptr;
	const UAnimSequence* ClipB = nullptr;
	float Phase = 0.f;
	float BlendB = 0.f;
	float KickAngle = 0.f;
	float KneeAngle = 0.f;

protected:
	virtual FAnimInstanceProxy* CreateAnimInstanceProxy() override { return new FTouchlineAnimProxy(this); }

private:
	float SmoothedSpeed = 0.f;
	FVector LastVelocity = FVector::ZeroVector;
	FRotator Lean = FRotator::ZeroRotator;
};
