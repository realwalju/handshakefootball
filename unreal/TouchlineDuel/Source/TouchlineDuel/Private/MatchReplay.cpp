#include "MatchReplay.h"
#include "MatchReferee.h"

#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

namespace
{
	constexpr float FrameSeconds = 1.f / 60.f;
}

void FMatchReplay::Forget()
{
	First = Count = 0;
}

void FMatchReplay::Record(const ATouchlineGameMode& Game, float DeltaTime)
{
	Clock += DeltaTime;
	const AFootballBall* Ball = Game.GetBall();
	const bool bPlayed = (Ball->GetLastContact().Events & BallPhysics::Played) != 0;
	if (Count > 0 && Clock - GetEnd() < FrameSeconds * 0.9f)
	{
		// Faster than the recording runs, but do not miss a kick.
		if (bPlayed) Frames[(First + Count - 1) % Frames.Num()].Kicker = Ball->LastTouchPlayer;
		return;
	}

	// The ball was put down somewhere else: what came before is another story.
	if (Count > 0 && FVector::Dist(Ball->GetActorLocation(), At(Count - 1).Ball.GetLocation()) > 300.f) Forget();

	if (Frames.IsEmpty())
	{
		Frames.SetNum(FMath::CeilToInt(KeepSeconds / FrameSeconds));
	}
	if (Count == 0)
	{
		BoneStart.Reset();
		int32 Bones = 0;
		for (const AFootballerCharacter* Player : Game.GetPlayers())
		{
			BoneStart.Add(Bones);
			Bones += Player->GetMesh()->GetNumComponentSpaceTransforms();
		}
		BoneStart.Add(Bones);
	}
	if (Count == Frames.Num())
	{
		First = (First + 1) % Frames.Num();
		--Count;
	}
	FFrame& Frame = Frames[(First + Count++) % Frames.Num()];
	Frame.Time = Clock;
	Frame.Kicker = bPlayed ? Ball->LastTouchPlayer.Get() : nullptr;
	Capture(Game, Frame);
}

void FMatchReplay::Capture(const ATouchlineGameMode& Game, FFrame& Out) const
{
	const TArray<TObjectPtr<AFootballerCharacter>>& Players = Game.GetPlayers();
	Out.Ball = FTransform(Game.GetBall()->BallMesh->GetComponentQuat(), Game.GetBall()->GetActorLocation());
	Out.Bodies.SetNumUninitialized(Players.Num());
	Out.Hidden.SetNumUninitialized(Players.Num());
	Out.Bones.SetNumUninitialized(BoneStart.Last());
	for (int32 I = 0; I < Players.Num(); ++I)
	{
		Out.Bodies[I] = FTransform3f(Players[I]->GetActorTransform());
		Out.Hidden[I] = Players[I]->IsHidden();
		const TArray<FTransform>& Pose = Players[I]->GetMesh()->GetComponentSpaceTransforms();
		const int32 Num = FMath::Min(Pose.Num(), BoneStart[I + 1] - BoneStart[I]);
		for (int32 Bone = 0; Bone < Num; ++Bone)
		{
			Out.Bones[BoneStart[I] + Bone] = FTransform3f(Pose[Bone]);
		}
	}
}

int32 FMatchReplay::FindBefore(double Time) const
{
	int32 Low = 0, High = Count - 2;
	while (Low < High)
	{
		const int32 Middle = (Low + High + 1) / 2;
		if (At(Middle).Time <= Time) Low = Middle;
		else High = Middle - 1;
	}
	return Low;
}

double FMatchReplay::FindStrike(const AFootballerCharacter* By) const
{
	for (int32 I = Count - 1; I >= 0; --I)
	{
		if (By && At(I).Kicker == By) return At(I).Time;
	}
	return GetEnd();
}

FVector FMatchReplay::GetBallNear(double Time, float Before, float After) const
{
	FVector Sum = FVector::ZeroVector;
	constexpr int32 Samples = 16;
	for (int32 I = 0; I < Samples; ++I)
	{
		const double Moment = FMath::Clamp(Time - Before + (Before + After) * I / (Samples - 1.0), GetStart(), GetEnd());
		const int32 Frame = FindBefore(Moment);
		const FFrame& A = At(Frame);
		const FFrame& B = At(Frame + 1);
		Sum += FMath::Lerp(A.Ball.GetLocation(), B.Ball.GetLocation(), FMath::Clamp((Moment - A.Time) / (B.Time - A.Time), 0.0, 1.0));
	}
	return Sum / Samples;
}

FVector FMatchReplay::GetPlayerAt(const AFootballerCharacter* Player, double Time) const
{
	const int32 Index = Stage.IsValid() ? Stage->GetPlayers().IndexOfByKey(Player) : INDEX_NONE;
	return Index == INDEX_NONE ? GetBallNear(Time, 0.f, 0.f) : FVector(At(FindBefore(Time)).Bodies[Index].GetLocation());
}

void FMatchReplay::Begin(ATouchlineGameMode& Game)
{
	Stage = &Game;
	Capture(Game, Live);
	SetMatchRunning(false);
}

void FMatchReplay::Show(double Time)
{
	const int32 Frame = FindBefore(Time);
	const FFrame& A = At(Frame);
	const FFrame& B = At(Frame + 1);
	Pose(A, B, FMath::Clamp(static_cast<float>((Time - A.Time) / (B.Time - A.Time)), 0.f, 1.f));
}

void FMatchReplay::End()
{
	if (!Stage.IsValid()) return;
	Pose(Live, Live, 0.f);
	SetMatchRunning(true);
	Stage = nullptr;
}

void FMatchReplay::SetMatchRunning(bool bRunning) const
{
	Stage->SetActorTickEnabled(bRunning);
	Stage->GetBall()->SetActorTickEnabled(bRunning);
	if (AMatchReferee* Referee = Stage->GetReferee()) Referee->SetActorHiddenInGame(!bRunning);	// he is not in the recording
	for (AFootballerCharacter* Player : Stage->GetPlayers())
	{
		Player->SetActorTickEnabled(bRunning);
		Player->GetCharacterMovement()->SetComponentTickEnabled(bRunning);
		Player->GetMesh()->SetComponentTickEnabled(bRunning);
		Player->SelectionRingMesh->SetHiddenInGame(!bRunning);
		Player->SelectionArrowMesh->SetHiddenInGame(!bRunning);
	}
}

void FMatchReplay::Pose(const FFrame& A, const FFrame& B, float Blend) const
{
	AFootballBall* Ball = Stage->GetBall();
	Ball->SetActorLocation(FMath::Lerp(A.Ball.GetLocation(), B.Ball.GetLocation(), Blend));
	Ball->BallMesh->SetWorldRotation(FQuat::Slerp(A.Ball.GetRotation(), B.Ball.GetRotation(), Blend));

	const TArray<TObjectPtr<AFootballerCharacter>>& Players = Stage->GetPlayers();
	for (int32 I = 0; I < Players.Num(); ++I)
	{
		AFootballerCharacter* Player = Players[I];
		FTransform3f Body;
		Body.Blend(A.Bodies[I], B.Bodies[I], Blend);
		Player->SetActorTransform(FTransform(Body));
		Player->SetActorHiddenInGame(A.Hidden[I] != 0);

		USkeletalMeshComponent* Mesh = Player->GetMesh();
		// The pose on show. Writing it directly needs no animation graph and works the same in a packaged game.
		TArray<FTransform>& Shown = const_cast<TArray<FTransform>&>(Mesh->GetComponentSpaceTransforms());
		const int32 Num = FMath::Min(Shown.Num(), BoneStart[I + 1] - BoneStart[I]);
		for (int32 Bone = 0; Bone < Num; ++Bone)
		{
			FTransform3f Mixed;
			Mixed.Blend(A.Bones[BoneStart[I] + Bone], B.Bones[BoneStart[I] + Bone], Blend);
			Shown[Bone] = FTransform(Mixed);
		}
		if (Num > 0)
		{
			Mesh->ForceMotionVector();
			Mesh->UpdateChildTransforms();
			Mesh->InvalidateCachedBounds();
			Mesh->UpdateBounds();
			Mesh->MarkRenderTransformDirty();
			for (const TWeakObjectPtr<USkinnedMeshComponent>& Follower : Mesh->GetFollowerPoseComponents())
			{
				if (Follower.IsValid()) Follower->UpdateFollowerComponent();
			}
		}
	}
}
