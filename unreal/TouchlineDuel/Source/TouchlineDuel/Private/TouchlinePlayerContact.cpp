// Bodies meeting: shoulder charges, holding a player off, and the stumble after a heavy hit.
#include "TouchlineGameMode.h"
#include "FootballerCharacter.h"
#include "FootballerMovementComponent.h"
#include "TouchlinePlayerController.h"

namespace
{
	constexpr float ShoulderCm = 30.f;		// room a body needs to the side
	constexpr float StrideCm = 40.f;		// and in front and behind
	constexpr float SoftHz = 3.5f;			// a touch gives like an arm
	constexpr float HardHz = 9.f;			// chest on chest does not
	constexpr float HardAtCm = 18.f;
	constexpr float Rubbing = 0.3f;			// how much a shoulder drags on what slides past it
	constexpr float StumbleCm = 280.f;		// speed knocked out of a player at once that costs the balance
	constexpr float FloorCm = 700.f;

	struct FMeetingBody
	{
		AFootballerCharacter* Player = nullptr;
		FVector2D Position;
		FVector2D Facing;
		FVector2D Velocity;		// what this frame's own effort will make it
		FVector2D Before;
		float InverseMass = 0.f;

		float Reach(const FVector2D& Way) const
		{
			const float Ahead = FVector2D::DotProduct(Facing, Way);
			return FMath::Sqrt(FMath::Square(StrideCm * Ahead) + FMath::Square(ShoulderCm) * (1.f - Ahead * Ahead));
		}
	};

	struct FMeeting
	{
		int32 A = 0;
		int32 B = 0;
		FVector2D Way;			// from A to B
		float Gap = 0.f;		// negative while pressed together
		float Press = 0.f;		// impulses so far this frame
		float Rub = 0.f;
	};

	float MassOf(const AFootballerCharacter& Player)
	{
		float Mass = 74.f;
		switch (Player.Attributes.Role)
		{
		case EPlayerRole::GK:
		case EPlayerRole::CB: Mass = 86.f; break;
		case EPlayerRole::ST: Mass = 82.f; break;
		case EPlayerRole::LM:
		case EPlayerRole::RM: Mass = 70.f; break;
		default: break;
		}
		// Low and braced over the ball a player is hard to move.
		if (Player.bHasBall) Mass *= Player.bIsJockeying ? 1.8f : 1.25f;
		return Mass;
	}
}

void ATouchlineGameMode::StepPlayerSeparation(float DeltaTime)
{
	TArray<FMeetingBody, TInlineAllocator<22>> Bodies;
	for (AFootballerCharacter* Player : Players)
	{
		if (!IsValid(Player) || Player->bSentOff || Player->bBeingBooked || Player->IsDown()) continue;
		FMeetingBody& Body = Bodies.AddDefaulted_GetRef();
		Body.Player = Player;
		Body.Position = FVector2D(Player->GetActorLocation());
		Body.Facing = FVector2D(Player->GetActorForwardVector());
		Body.Velocity = Body.Before = Player->GetRunning()->GetNextVelocity(DeltaTime);
		Body.InverseMass = 1.f / MassOf(*Player);
	}

	TArray<FMeeting, TInlineAllocator<16>> Meetings;
	for (int32 A = 0; A < Bodies.Num(); ++A)
	{
		for (int32 B = A + 1; B < Bodies.Num(); ++B)
		{
			const FVector2D Between = Bodies[B].Position - Bodies[A].Position;
			if (Between.SizeSquared() > FMath::Square(4.f * StrideCm)) continue;
			const FVector2D Way = Between.IsNearlyZero() ? Bodies[A].Facing : Between.GetSafeNormal();
			Meetings.Add({ A, B, Way, static_cast<float>(Between.Size()) - Bodies[A].Reach(Way) - Bodies[B].Reach(Way) });
		}
	}

	// Each touch is a damped spring solved for the end of the frame, so it cannot overshoot and shake.
	constexpr int32 Passes = 4;
	for (int32 Pass = 0; Pass < Passes; ++Pass)
	{
		for (FMeeting& Meeting : Meetings)
		{
			FMeetingBody& A = Bodies[Meeting.A];
			FMeetingBody& B = Bodies[Meeting.B];
			const float Mass = 1.f / (A.InverseMass + B.InverseMass);
			const FVector2D Relative = B.Velocity - A.Velocity;

			const float Hz = FMath::Lerp(SoftHz, HardHz, FMath::Clamp(-Meeting.Gap / HardAtCm, 0.f, 1.f));
			const float Omega = 2.f * PI * Hz;
			const float Stiff = DeltaTime * Omega * (2.f + DeltaTime * Omega);
			const float Give = 1.f / (1.f + Stiff);
			// Until they touch, the part of the frame spent closing the gap is free.
			const float Parting = FVector2D::DotProduct(Relative, Meeting.Way)
				+ (Meeting.Gap > 0.f ? Meeting.Gap / DeltaTime : Meeting.Gap * Omega / (2.f + DeltaTime * Omega));
			const float Press = FMath::Max(0.f, Meeting.Press - Mass * Stiff * Give * Parting - Give * Meeting.Press);
			const FVector2D Along = Meeting.Way * (Press - Meeting.Press);
			Meeting.Press = Press;

			const FVector2D Side(-Meeting.Way.Y, Meeting.Way.X);
			const float Rub = FMath::Clamp(Meeting.Rub - Mass * static_cast<float>(FVector2D::DotProduct(Relative, Side)), -Rubbing * Press, Rubbing * Press);
			const FVector2D Across = Side * (Rub - Meeting.Rub);
			Meeting.Rub = Rub;

			A.Velocity -= (Along + Across) * A.InverseMass;
			B.Velocity += (Along + Across) * B.InverseMass;
		}
	}

	for (const FMeetingBody& Body : Bodies)
	{
		const FVector2D Change = Body.Velocity - Body.Before;
		if (Change.IsNearlyZero()) continue;
		const float Knock = Body.Player->GetRunning()->Shove(Change);
		ATouchlinePlayerController::ShoulderFor(Body.Player, Knock);
		if (Knock > StumbleCm)
		{
			Body.Player->GetRunning()->LoseFooting(FMath::GetMappedRangeValueClamped(FVector2f(StumbleCm, FloorCm), FVector2f(0.35f, 0.85f), Knock));
			if (Body.Player->CurrentMotion == EFootballerMotion::None) Body.Player->TriggerMotion(EFootballerMotion::Stumble, 0.45f);
		}
	}
}
