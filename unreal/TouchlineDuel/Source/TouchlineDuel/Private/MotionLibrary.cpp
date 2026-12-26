#include "MotionLibrary.h"
#include "Animation/AnimSequence.h"
#include "Animation/Skeleton.h"
#include "HAL/IConsoleManager.h"
#include "../TouchlineDuel.h"

static TAutoConsoleVariable<float> CVarPathWeight(TEXT("td.Anim.PathWeight"), 1.f, TEXT("How much the coming path counts when choosing a motion clip"));
static TAutoConsoleVariable<float> CVarFacingWeight(TEXT("td.Anim.FacingWeight"), 1.2f, TEXT("How much the coming facing counts"));
static TAutoConsoleVariable<float> CVarFeetWeight(TEXT("td.Anim.FeetWeight"), 1.f, TEXT("How much carrying on from where the feet are counts"));

const TArray<FName>& Body::Names()
{
	static const TArray<FName> List = {
		TEXT("pelvis"), TEXT("spine_01"), TEXT("spine_02"), TEXT("spine_03"), TEXT("spine_04"), TEXT("spine_05"), TEXT("neck_01"), TEXT("neck_02"), TEXT("head"),
		TEXT("clavicle_l"), TEXT("upperarm_l"), TEXT("lowerarm_l"), TEXT("hand_l"),
		TEXT("clavicle_r"), TEXT("upperarm_r"), TEXT("lowerarm_r"), TEXT("hand_r"),
		TEXT("thigh_l"), TEXT("calf_l"), TEXT("foot_l"), TEXT("ball_l"),
		TEXT("thigh_r"), TEXT("calf_r"), TEXT("foot_r"), TEXT("ball_r") };
	return List;
}

static FVector2f Turned(const FVector2f& V, float Angle)
{
	float Sin, Cos;
	FMath::SinCos(&Sin, &Cos, Angle);
	return FVector2f(V.X * Cos - V.Y * Sin, V.X * Sin + V.Y * Cos);
}

static FArchive& operator<<(FArchive& Ar, FMotionClip& Clip)
{
	return Ar << Clip.Name << Clip.First << Clip.Num << Clip.bLoop << Clip.bLocomotion;
}

static FArchive& operator<<(FArchive& Ar, FMotionFrame& Frame)
{
	return Ar << Frame.Root << Frame.Pelvis << Frame.Toe[0] << Frame.Toe[1];
}

UMotionLibrary* UMotionLibrary::Get()
{
	static TWeakObjectPtr<UMotionLibrary> Library;
	if (!Library.IsValid())
	{
		Library = LoadObject<UMotionLibrary>(nullptr, TEXT("/Game/Characters/Motion/FootballMotion.FootballMotion"));
	}
	return Library.Get();
}

void UMotionLibrary::Serialize(FArchive& Ar)
{
	Super::Serialize(Ar);
	if (Ar.IsLoading() || Ar.IsSaving())
	{
		Ar << Bones << Clips << Frames;
		Rotations.BulkSerialize(Ar);
	}
}

void UMotionLibrary::PostLoad()
{
	Super::PostLoad();
	PrepareSearch();
}

bool UMotionLibrary::Bake(const TArray<UAnimSequence*>& Sequences)
{
#if WITH_EDITOR
	Bones = Body::Names();
	Clips.Reset();
	Frames.Reset();
	Rotations.Reset();
	for (const UAnimSequence* Sequence : Sequences)
	{
		const IAnimationDataModel* Model = Sequence ? Sequence->GetDataModel() : nullptr;
		if (!Model || !Sequence->GetSkeleton()) return false;
		const FReferenceSkeleton& Skeleton = Sequence->GetSkeleton()->GetReferenceSkeleton();

		if (Clips.IsEmpty())
		{
			// Fingers and twist bones follow the main bones. Helpers for weapons and rigs are of no use here.
			for (const FMeshBoneInfo& Bone : Skeleton.GetRefBoneInfo())
			{
				const FString Name = Bone.Name.ToString();
				const bool bFinger = Name.Contains(TEXT("_0")) && (Name.StartsWith(TEXT("index")) || Name.StartsWith(TEXT("middle")) || Name.StartsWith(TEXT("ring")) || Name.StartsWith(TEXT("pinky")) || Name.StartsWith(TEXT("thumb")));
				if (bFinger || Name.Contains(TEXT("_twist_"))) Bones.Add(Bone.Name);
			}
			check(Bones.Num() <= Body::MaxBones);
		}

		FMotionClip Clip;
		Clip.Name = Sequence->GetFName();
		const FString Name = Clip.Name.ToString();
		Clip.First = Frames.Num();
		Clip.Num = FMath::RoundToInt32(Model->GetPlayLength() * FrameRate) + 1;
		Clip.bLoop = Name.Contains(TEXT("_Loop"));
		Clip.bLocomotion = !Name.Contains(TEXT("Slide")) && !Name.Contains(TEXT("ragdoll")) && !Name.Contains(TEXT("Jump")) && !Name.Contains(TEXT("Break"));

		// Each bone's track, resampled, or its rest pose if the clip does not move it.
		auto Track = [&](FName Bone)
		{
			TArray<FTransform> Out;
			const int32 Index = Skeleton.FindBoneIndex(Bone);
			TArray<FTransform> Keys;
			if (Model->IsValidBoneTrackName(Bone)) Model->GetBoneTrackTransforms(Bone, Keys);
			for (int32 Frame = 0; Frame < Clip.Num; ++Frame)
			{
				if (Keys.IsEmpty())
				{
					Out.Add(Skeleton.GetRefBonePose()[Index]);
					continue;
				}
				const double Key = FMath::Min(Frame / FrameRate * Model->GetFrameRate().AsDecimal(), Keys.Num() - 1.0);
				FTransform Blended;
				Blended.Blend(Keys[FMath::FloorToInt32(Key)], Keys[FMath::CeilToInt32(Key)], FMath::Frac(Key));
				Out.Add(Blended);
			}
			return Out;
		};

		TArray<TArray<FTransform>> Tracks;
		for (const FName Bone : Bones) Tracks.Add(Track(Bone));
		const TArray<FTransform> RootTrack = Track(TEXT("root"));

		float Heading = 0.f;
		for (int32 Frame = 0; Frame < Clip.Num; ++Frame)
		{
			FMotionFrame Out;
			const FVector Ahead = RootTrack[Frame].GetRotation().RotateVector(FVector::RightVector);
			Heading += FMath::FindDeltaAngleRadians(Heading, static_cast<float>(FMath::Atan2(-Ahead.X, Ahead.Y)));
			Out.Root = FVector3f(RootTrack[Frame].GetLocation().X, RootTrack[Frame].GetLocation().Y, Heading);

			const FTransform Ground(FQuat(FVector::UpVector, Heading), FVector(Out.Root.X, Out.Root.Y, 0.f));
			const FTransform Pelvis = (Tracks[Body::Pelvis][Frame] * RootTrack[Frame]).GetRelativeTransform(Ground);
			Out.Pelvis = FVector3f(Pelvis.GetLocation());
			for (int32 Side = 0; Side < 2; ++Side)
			{
				FTransform Joint = Pelvis;
				for (int32 Bone = Side == 0 ? Body::ThighL : Body::ThighR, End = Bone + 4; Bone < End; ++Bone)
				{
					const FVector Offset = Skeleton.GetRefBonePose()[Skeleton.FindBoneIndex(Bones[Bone])].GetLocation();
					Joint = FTransform(Tracks[Bone][Frame].GetRotation(), Offset) * Joint;
				}
				Out.Toe[Side] = FVector3f(Joint.GetLocation());
			}
			Frames.Add(Out);

			for (int32 Bone = 0; Bone < Bones.Num(); ++Bone)
			{
				const FQuat Rotation = (Bone == Body::Pelvis ? Pelvis : Tracks[Bone][Frame]).GetRotation().GetNormalized();
				for (const double Value : { Rotation.X, Rotation.Y, Rotation.Z, Rotation.W })
				{
					Rotations.Add(static_cast<int16>(FMath::RoundToInt32(Value * 32767.0)));
				}
			}
		}
		Clips.Add(Clip);
	}
	MarkPackageDirty();
	PrepareSearch();
	UE_LOG(LogTouchlineDuel, Display, TEXT("Motion library: %d clips, %d frames, %d bones, %d frames to search"), Clips.Num(), Frames.Num(), Bones.Num(), Candidates.Num());
	return !Clips.IsEmpty();
#else
	return false;
#endif
}

void UMotionLibrary::Sample(int32 ClipIndex, float Frame, FMotionPose& Out) const
{
	const FMotionClip& Clip = Clips[ClipIndex];
	Frame = FMath::Clamp(Frame, 0.f, static_cast<float>(Clip.Length()));
	const int32 A = FMath::Min(static_cast<int32>(Frame), Clip.Length() - 1);
	const float Alpha = Frame - A;
	Out.Pelvis = FMath::Lerp(Frames[Clip.First + A].Pelvis, Frames[Clip.First + A + 1].Pelvis, Alpha);

	const int32 Stride = Bones.Num() * 4;
	const int16* From = &Rotations[(Clip.First + A) * Stride];
	const int16* To = From + Stride;
	for (int32 Bone = 0; Bone < Bones.Num(); ++Bone, From += 4, To += 4)
	{
		const FQuat4f Start(From[0], From[1], From[2], From[3]);
		const FQuat4f End(To[0], To[1], To[2], To[3]);
		Out.Rotation[Bone] = FQuat4f::FastLerp(Start, End, Alpha).GetNormalized();
	}
}

FVector3f UMotionLibrary::RootAt(const FMotionClip& Clip, float Frame) const
{
	auto Compose = [](const FVector3f& Base, const FVector3f& Step)
	{
		const FVector2f Moved = Turned(FVector2f(Step.X, Step.Y), Base.Z);
		return FVector3f(Base.X + Moved.X, Base.Y + Moved.Y, Base.Z + Step.Z);
	};
	auto Between = [](const FVector3f& A, const FVector3f& B)
	{
		const FVector2f Moved = Turned(FVector2f(B.X - A.X, B.Y - A.Y), -A.Z);
		return FVector3f(Moved.X, Moved.Y, B.Z - A.Z);
	};

	const FVector3f& First = Frames[Clip.First].Root;
	const FVector3f& Last = Frames[Clip.First + Clip.Length()].Root;
	FVector3f Carried = FVector3f::ZeroVector;
	bool bCarried = false;
	if (Clip.bLoop)
	{
		for (; Frame > Clip.Length(); Frame -= Clip.Length())
		{
			Carried = Compose(Carried, Between(First, Last));
			bCarried = true;
		}
	}
	else if (Frame > Clip.Length())
	{
		// Past the end of a start or a turn the player simply runs on, and after a stop he stands.
		constexpr int32 Window = 5;
		const FVector3f Step = Between(Frames[Clip.First + Clip.Length() - Window].Root, Last);
		return Compose(Last, Step * ((Frame - Clip.Length()) / Window));
	}

	const int32 A = FMath::Clamp(static_cast<int32>(Frame), 0, Clip.Length() - 1);
	const FVector3f Here = FMath::Lerp(Frames[Clip.First + A].Root, Frames[Clip.First + A + 1].Root, Frame - A);
	return bCarried ? Compose(Compose(First, Carried), Between(First, Here)) : Here;
}

FVector3f UMotionLibrary::RootVelocity(int32 ClipIndex, float Frame) const
{
	const FMotionClip& Clip = Clips[ClipIndex];
	const int32 A = FMath::Clamp(static_cast<int32>(Frame), 0, Clip.Length() - 1);
	const FVector3f& From = Frames[Clip.First + A].Root;
	const FVector3f& To = Frames[Clip.First + A + 1].Root;
	const FVector2f Moved = Turned(FVector2f(To.X - From.X, To.Y - From.Y), -FMath::Lerp(From.Z, To.Z, 0.5f));
	return FVector3f(Moved.X, Moved.Y, To.Z - From.Z) * FrameRate;
}

FVector3f UMotionLibrary::ToePosition(int32 ClipIndex, float Frame, int32 Side) const
{
	const FMotionClip& Clip = Clips[ClipIndex];
	const int32 A = FMath::Clamp(static_cast<int32>(Frame), 0, Clip.Length() - 1);
	return FMath::Lerp(Frames[Clip.First + A].Toe[Side], Frames[Clip.First + A + 1].Toe[Side], FMath::Clamp(Frame - A, 0.f, 1.f));
}

FVector3f UMotionLibrary::ToeVelocity(int32 ClipIndex, float Frame, int32 Side) const
{
	const FMotionClip& Clip = Clips[ClipIndex];
	const int32 A = FMath::Clamp(static_cast<int32>(Frame), 0, Clip.Length() - 1);
	return (Frames[Clip.First + A + 1].Toe[Side] - Frames[Clip.First + A].Toe[Side]) * FrameRate;
}

bool UMotionLibrary::IsToeDown(int32 ClipIndex, float Frame, int32 Side) const
{
	const FMotionClip& Clip = Clips[ClipIndex];
	return (ToesDown[Clip.First + FMath::Clamp(FMath::RoundToInt32(Frame), 0, Clip.Length())] >> Side) & 1;
}

float UMotionLibrary::TimeToLanding(int32 ClipIndex, float Frame, int32 Side) const
{
	const FMotionClip& Clip = Clips[ClipIndex];
	bool bLifted = !IsToeDown(ClipIndex, Frame, Side);
	for (int32 Ahead = 1; Ahead < FrameRate; ++Ahead)
	{
		float At = Frame + Ahead;
		if (At > Clip.Length())
		{
			if (!Clip.bLoop) break;
			At -= Clip.Length();
		}
		const bool bDown = IsToeDown(ClipIndex, At, Side);
		if (bLifted && bDown) return Ahead / FrameRate;
		bLifted |= !bDown;
	}
	return 1.f;
}

FMotionQuery UMotionLibrary::Describe(int32 ClipIndex, float Frame) const
{
	const FMotionClip& Clip = Clips[ClipIndex];
	const FVector3f Here = RootAt(Clip, Frame);
	FMotionQuery Out;
	for (int32 i = 0; i < FMotionQuery::Horizons; ++i)
	{
		const FVector3f Then = RootAt(Clip, Frame + FMotionQuery::Times[i] * FrameRate);
		Out.Position[i] = Turned(FVector2f(Then.X - Here.X, Then.Y - Here.Y), -Here.Z);
		Out.Facing[i] = Turned(FVector2f(0.f, 1.f), Then.Z - Here.Z);
	}
	const FVector3f Velocity = RootVelocity(ClipIndex, Frame);
	Out.Velocity = FVector2f(Velocity.X, Velocity.Y);
	for (int32 Side = 0; Side < 2; ++Side)
	{
		Out.Toe[Side] = ToePosition(ClipIndex, Frame, Side);
		Out.ToeVelocity[Side] = ToeVelocity(ClipIndex, Frame, Side);
	}
	return Out;
}

UMotionLibrary::FFeatures UMotionLibrary::Weigh(const FMotionQuery& Query)
{
	const float Path = CVarPathWeight.GetValueOnAnyThread();
	const float Facing = CVarFacingWeight.GetValueOnAnyThread();
	const float Feet = CVarFeetWeight.GetValueOnAnyThread();
	FFeatures Out;
	float* At = Out.Values;
	for (int32 i = FMotionQuery::Horizons - 1; i >= 0; --i)
	{
		// A path that is a metre per second off counts the same however far ahead it is looked at.
		const float PerCm = Path / (100.f * FMotionQuery::Times[i]);
		*At++ = Query.Position[i].X * PerCm;
		*At++ = Query.Position[i].Y * PerCm;
		*At++ = Query.Facing[i].X * Facing;
		*At++ = Query.Facing[i].Y * Facing;
	}
	*At++ = Query.Velocity.X * Path / 100.f;
	*At++ = Query.Velocity.Y * Path / 100.f;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		*At++ = Query.Toe[Side].X * Feet / 18.f;
		*At++ = Query.Toe[Side].Y * Feet / 18.f;
		*At++ = Query.Toe[Side].Z * Feet / 18.f;
		*At++ = Query.ToeVelocity[Side].X * Feet / 220.f;
		*At++ = Query.ToeVelocity[Side].Y * Feet / 220.f;
		*At++ = Query.ToeVelocity[Side].Z * Feet / 220.f;
	}
	while (At < Out.Values + 32) *At++ = 0.f;
	return Out;
}

float UMotionLibrary::Cost(const FMotionQuery& Query, int32 Clip, float Frame) const
{
	const FFeatures A = Weigh(Query);
	const FFeatures B = Weigh(Describe(Clip, Frame));
	float Sum = 0.f;
	for (int32 i = 0; i < 32; ++i) Sum += FMath::Square(A.Values[i] - B.Values[i]);
	return Sum;
}

float UMotionLibrary::Search(const FMotionQuery& Query, int32& OutClip, float& OutFrame) const
{
	const FFeatures Wanted = Weigh(Query);
	float Best = UE_BIG_NUMBER;
	int32 BestIndex = 0;
	for (int32 i = 0; i < Features.Num(); ++i)
	{
		const float* Have = Features[i].Values;
		float Sum = 0.f;
		for (int32 Block = 0; Block < 32 && Sum < Best; Block += 16)
		{
			VectorRegister4Float Total = VectorZeroFloat();
			for (int32 j = Block; j < Block + 16; j += 4)
			{
				const VectorRegister4Float Gap = VectorSubtract(VectorLoadAligned(Wanted.Values + j), VectorLoadAligned(Have + j));
				Total = VectorMultiplyAdd(Gap, Gap, Total);
			}
			Sum += VectorGetComponent(VectorDot4(Total, VectorOneFloat()), 0);
		}
		if (Sum < Best)
		{
			Best = Sum;
			BestIndex = i;
		}
	}
	OutClip = Candidates[BestIndex].X;
	OutFrame = Candidates[BestIndex].Y;
	return Best;
}

void UMotionLibrary::PrepareSearch()
{
	// A toe is down while it is low and still. Single-frame flickers are smoothed away.
	ToesDown.Init(0, Frames.Num());
	for (const FMotionClip& Clip : Clips)
	{
		for (int32 Side = 0; Side < 2; ++Side)
		{
			TArray<bool> Down;
			for (int32 Frame = 0; Frame < Clip.Num; ++Frame)
			{
				const int32 A = Clip.First + FMath::Min(Frame, Clip.Length() - 1);
				auto World = [this, Side](int32 Index)
				{
					const FMotionFrame& At = Frames[Index];
					return FVector2f(At.Root.X, At.Root.Y) + Turned(FVector2f(At.Toe[Side].X, At.Toe[Side].Y), At.Root.Z);
				};
				Down.Add((World(A + 1) - World(A)).Size() * FrameRate < 70.f && Frames[Clip.First + Frame].Toe[Side].Z < 4.5f);
			}
			for (int32 Frame = 1; Frame + 1 < Clip.Num; ++Frame)
			{
				if (Down[Frame - 1] == Down[Frame + 1]) Down[Frame] = Down[Frame - 1];
			}
			for (int32 Frame = 0; Frame < Clip.Num; ++Frame) ToesDown[Clip.First + Frame] |= Down[Frame] << Side;
		}
	}

	Candidates.Reset();
	Features.Reset();
	for (int32 Index = 0; Index < Clips.Num(); ++Index)
	{
		// Every other frame is fine enough to start from. Ends are left out: there is nothing after them.
		if (!Clips[Index].bLocomotion) continue;
		const int32 End = Clips[Index].bLoop ? Clips[Index].Length() : Clips[Index].Length() - 9;
		for (int32 Frame = 0; Frame < End; Frame += 2)
		{
			Candidates.Emplace(Index, Frame);
			Features.Add(Weigh(Describe(Index, Frame)));
		}
	}
}
