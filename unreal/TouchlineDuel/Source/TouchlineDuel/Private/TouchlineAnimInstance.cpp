#include "TouchlineAnimInstance.h"
#include "FootballerCharacter.h"
#include "Animation/AnimSequence.h"
#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"

void FTouchlineAnimProxy::PreUpdate(UAnimInstance* InAnimInstance, float DeltaSeconds)
{
	FAnimInstanceProxy::PreUpdate(InAnimInstance, DeltaSeconds);
	const UTouchlineAnimInstance* Source = CastChecked<UTouchlineAnimInstance>(InAnimInstance);
	ClipA = Source->ClipA;
	ClipB = Source->ClipB;
	Phase = Source->Phase;
	BlendB = Source->BlendB;
	KickAngle = Source->KickAngle;
	KneeAngle = Source->KneeAngle;
}

bool FTouchlineAnimProxy::Evaluate(FPoseContext& Output)
{
	if (!ClipA)
	{
		Output.ResetToRefPose();
		return true;
	}

	FAnimationPoseData OutData(Output);
	auto Sample = [this](const UAnimSequence* Clip, FAnimationPoseData& Data)
	{
		Clip->GetAnimationPose(Data, FAnimExtractContext(static_cast<double>(Phase * Clip->GetPlayLength()), false));
	};

	if (ClipB && BlendB > 0.001f)
	{
		FPoseContext PoseA(Output);
		FPoseContext PoseB(Output);
		FAnimationPoseData DataA(PoseA);
		FAnimationPoseData DataB(PoseB);
		Sample(ClipA, DataA);
		Sample(ClipB, DataB);
		FAnimationRuntime::BlendTwoPosesTogether(DataA, DataB, 1.f - BlendB, OutData);
	}
	else
	{
		Sample(ClipA, OutData);
	}

	// The capsule drives movement, so pin the root bone to stop the loops walking away from it.
	const FBoneContainer& Bones = Output.Pose.GetBoneContainer();
	const FCompactPoseBoneIndex Root(0);
	Output.Pose[Root] = Bones.GetRefPoseTransform(Root);

	// Swing a leg about the mesh's sideways (X) axis, converted into each bone's parent space.
	auto Swing = [&Output, &Bones](const FName BoneName, float Angle)
	{
		const int32 MeshIndex = Bones.GetPoseBoneIndexForBoneName(BoneName);
		if (MeshIndex == INDEX_NONE || FMath::IsNearlyZero(Angle)) return;
		const FCompactPoseBoneIndex Bone = Bones.MakeCompactPoseIndex(FMeshPoseBoneIndex(MeshIndex));
		if (Bone.GetInt() == INDEX_NONE) return;

		FQuat ParentRotation = FQuat::Identity;
		for (FCompactPoseBoneIndex P = Bones.GetParentBoneIndex(Bone); P.GetInt() != INDEX_NONE; P = Bones.GetParentBoneIndex(P))
		{
			ParentRotation = Output.Pose[P].GetRotation() * ParentRotation;
		}
		const FQuat Delta(FVector::ForwardVector, Angle);
		FTransform& Local = Output.Pose[Bone];
		Local.SetRotation((ParentRotation.Inverse() * Delta * ParentRotation * Local.GetRotation()).GetNormalized());
	};

	Swing(TEXT("thigh_r"), KickAngle);
	Swing(TEXT("calf_r"), KneeAngle);
	return true;
}

void UTouchlineAnimInstance::NativeInitializeAnimation()
{
	Super::NativeInitializeAnimation();
	auto Load = [](const TCHAR* Folder, const TCHAR* Name)
	{
		const FString Path = FString::Printf(TEXT("/Game/Characters/UEFN_Mannequin/Animations/%s/%s.%s"), Folder, Name, Name);
		return LoadObject<UAnimSequence>(nullptr, *Path);
	};
	Idle = Load(TEXT("Idle"), TEXT("M_Neutral_Stand_Idle_Loop"));
	Walk = Load(TEXT("Walk"), TEXT("M_Neutral_Walk_Loop_F"));
	Run = Load(TEXT("Run"), TEXT("M_Neutral_Run_Loop_F"));
	Sprint = Load(TEXT("Sprint"), TEXT("M_Neutral_Sprint_Loop_F"));
	Slide = Load(TEXT("Slide"), TEXT("M_Neutral_Slide_FootOut_Loop"));
	Phase = FMath::FRand(); // stops 22 players moving in lockstep
}

void UTouchlineAnimInstance::NativeUpdateAnimation(float DeltaSeconds)
{
	Super::NativeUpdateAnimation(DeltaSeconds);
	const AFootballerCharacter* Player = Cast<AFootballerCharacter>(TryGetPawnOwner());
	USkeletalMeshComponent* Mesh = GetSkelMeshComponent();
	if (!Player || !Mesh || DeltaSeconds <= KINDA_SMALL_NUMBER) return;

	const FVector Velocity = Player->GetVelocity();
	SmoothedSpeed = FMath::FInterpTo(SmoothedSpeed, Velocity.Size2D(), DeltaSeconds, 10.f);

	const bool bSliding = Player->CurrentMotion == EFootballerMotion::SlideTackle && Player->MotionTimer > 0.f;

	// 1D blend by ground speed. Reference speeds are approximate speeds of the source loops.
	const UAnimSequence* Clips[] = { Idle, Walk, Run, Sprint };
	const float Speeds[] = { 0.f, 180.f, 500.f, 800.f };
	int32 Low = 0;
	while (Low < 2 && SmoothedSpeed > Speeds[Low + 1]) ++Low;
	const float Alpha = FMath::Clamp((SmoothedSpeed - Speeds[Low]) / (Speeds[Low + 1] - Speeds[Low]), 0.f, 1.f);
	ClipA = Clips[Low];
	ClipB = Clips[Low + 1];
	BlendB = Alpha;
	if (bSliding && Slide)
	{
		ClipA = Slide;
		ClipB = nullptr;
		BlendB = 0.f;
	}

	if (ClipA)
	{
		const float LengthA = ClipA->GetPlayLength();
		const float LengthB = ClipB ? ClipB->GetPlayLength() : LengthA;
		const float Reference = FMath::Lerp(Speeds[Low], Speeds[Low + 1], Alpha);
		const float Rate = Reference > 100.f && !bSliding ? FMath::Clamp(SmoothedSpeed / Reference, 0.75f, 1.35f) : 1.f;
		const float Length = FMath::Max(0.1f, FMath::Lerp(LengthA, LengthB, BlendB));
		Phase = FMath::Frac(Phase + DeltaSeconds * Rate / Length);
	}

	// Kick / tackle leg: short backswing, fast follow-through.
	float Kick = 0.f;
	float Knee = 0.f;
	float Duration = 0.f;
	switch (Player->CurrentMotion)
	{
	case EFootballerMotion::Kick: Duration = 0.32f; break;
	case EFootballerMotion::Lob: Duration = 0.38f; break;
	case EFootballerMotion::StandTackle: Duration = 0.40f; break;
	default: break;
	}
	if (Duration > 0.f && Player->MotionTimer > 0.f)
	{
		const float T = 1.f - FMath::Clamp(Player->MotionTimer / Duration, 0.f, 1.f);
		if (T < 0.25f)
		{
			Kick = FMath::Lerp(0.f, -0.7f, T / 0.25f);
			Knee = FMath::Lerp(0.f, -1.2f, T / 0.25f);
		}
		else
		{
			const float U = (T - 0.25f) / 0.75f;
			Kick = U < 0.45f ? FMath::Lerp(-0.7f, 1.15f, U / 0.45f) : FMath::Lerp(1.15f, 0.f, (U - 0.45f) / 0.55f);
			Knee = U < 0.45f ? FMath::Lerp(-1.2f, 0.f, U / 0.45f) : 0.f;
		}
	}
	KickAngle = Kick;
	KneeAngle = Knee;

	// Lean into acceleration and turns; keepers tip over sideways when diving.
	const FVector Acceleration = (Velocity - LastVelocity) / DeltaSeconds;
	LastVelocity = Velocity;
	const FVector LocalAccel = Player->GetActorRotation().UnrotateVector(Acceleration);
	FRotator Target(
		FMath::Clamp(-LocalAccel.X * 0.011f, -11.f, 11.f),
		0.f,
		FMath::Clamp(LocalAccel.Y * 0.014f, -16.f, 16.f));
	if (Player->CurrentMotion == EFootballerMotion::KeeperDive && Player->MotionTimer > 0.f)
	{
		const float Side = FMath::Sign(static_cast<float>(Player->DiveTargetYCm - Player->GetActorLocation().Y));
		Target.Roll = 70.f * Side * (Player->GetActorForwardVector().X >= 0.f ? 1.f : -1.f);
	}
	Lean = FMath::RInterpTo(Lean, Target, DeltaSeconds, 7.f);
	Mesh->SetRelativeRotation(Lean.Quaternion() * FRotator(0.f, -90.f, 0.f).Quaternion());
}
