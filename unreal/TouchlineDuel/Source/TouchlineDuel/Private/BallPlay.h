#pragma once

#include "FootballerCharacter.h"

/** Where body and ball can meet. Distances are flat, from the middle of the body to the middle of the ball; cm. */
namespace BallReach
{
	// Height of the ball's centre above the pitch.
	inline constexpr float Foot = 50.f;
	inline constexpr float Thigh = 100.f;
	inline constexpr float Volley = 110.f;
	inline constexpr float Forehead = 165.f;
	inline constexpr float Head = 185.f;
	inline constexpr float Jump = 250.f;

	/** Where a player likes to take it. */
	inline float Easy(float Height) { return Height < Foot ? 55.f : (Height < Thigh ? 45.f : 30.f); }

	/** As far as they get to it at a stretch. */
	inline float Stretch(float Height) { return Height < Foot ? 100.f : (Height < Thigh ? 80.f : 50.f); }
}

namespace BallTiming
{
	/** Least warning a limb gets before it has to be at the ball. */
	inline constexpr float Lead = 0.075f;

	/** From here on a contact is kept to if it can be: the limb is on its way. */
	inline constexpr float Committed = 0.16f;

	/** A contact is announced this long ahead when it can be seen coming. */
	inline constexpr float Notice = 0.3f;

	/** A full kick has this much warning when nobody is waiting for it, and a leg drawn back stays this far from contact. */
	inline constexpr float Backswing = 0.2f;
	inline constexpr float Cocked = 0.15f;

	/** On the run a leg is held back no longer than this. */
	inline constexpr float Stride = 0.3f;

	/** Between one touch and the next by the same player. */
	inline constexpr float Between = 0.2f;

	/** It takes this long to see that somebody else has changed the ball's course. */
	inline constexpr float Reaction = 0.2f;
}

/** When a player can next play the ball, in seconds from now, and where it will be. */
struct FBallMeeting
{
	float Time = -1.f;
	FVector Point = FVector::ZeroVector;

	explicit operator bool() const { return Time >= 0.f; }
};

/** A player's run over the next second or so if they keep asking for the same velocity. */
class FRunForecast
{
public:
	FRunForecast(AFootballerCharacter* Player, const FVector& WantedCm, float Seconds);

	/** On the turf. */
	FVector Location(float Seconds) const;

private:
	TArray<FVector, TInlineAllocator<48>> Points;
	static constexpr float Step = 1.f / 30.f;
};

/** Normally distributed error, cut off at three deviations. */
inline float HumanError(float Deviation)
{
	return (FMath::FRand() + FMath::FRand() + FMath::FRand() - 1.5f) * 2.f * Deviation;
}
