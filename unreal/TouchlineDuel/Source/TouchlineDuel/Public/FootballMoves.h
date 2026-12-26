#pragma once

#include "CoreMinimal.h"
#include "TouchlineTypes.h"

/** What a player meets the ball with. */
enum class EBallPart : uint8 { None, Boot, Thigh, Chest, Head, Hands };

/**
 * How the trunk and arms are held at one moment of a move. All moves are written for the right foot and mirrored
 * for the left: X points to the standing side, Y ahead along the strike, Z up. Angles in degrees, distances in cm.
 */
struct FStance
{
	float Height = 86.f;									// of the hips
	float HipsTurn = 0.f, HipsLean = 0.f, HipsTip = 0.f;	// towards the kicking side, forwards, towards the standing side
	float ChestTurn = 0.f, ChestLean = 0.f, ChestTip = 0.f;
	FVector3f KickArm[2] = { FVector3f(-0.4f, 0.f, -0.9f), FVector3f(-0.2f, 0.6f, -0.75f) };	// upper arm and forearm, seen from the chest
	FVector3f OtherArm[2] = { FVector3f(0.4f, 0.f, -0.9f), FVector3f(0.2f, 0.6f, -0.75f) };
	float Spread = 0.f;										// each boot stands this much further out than in the run

	static FStance Between(const FStance& A, const FStance& B, float Alpha);
};

/** Where the toe is and how the foot is held: turned out and pointing down, in degrees. */
struct FBootKey
{
	FVector3f Toe = FVector3f::ZeroVector;
	float Out = 0.f;
	float Down = 0.f;
};

/** One way of playing the ball, or of moving without it. Times are seconds from contact. */
struct FMove
{
	FStance Back, Contact, Through;
	EBallPart Part = EBallPart::Boot;
	FBootKey BackBoot;							// from the body's spot on the turf
	FBootKey ContactBoot;						// from the centre of the ball
	FBootKey ThroughBoot;						// from the body's spot on the turf
	FBootKey Air[2], Land[2];					// off the ground, from the hips and leaning with them: the striking side's boot, the other
	float Speed = 600.f;						// of the boot along the strike as it meets the ball, cm/s
	float Dip = 150.f;							// and downwards
	float KneeOut = 10.f;
	FVector2f Stand = FVector2f(22.f, -4.f);	// standing toe from the ball
	FVector2f Hips = FVector2f(8.f, -34.f);		// hips from the ball
	float Reach = 24.f;							// how far the hips may leave the run to get there
	float Lead = 0.32f;							// how long before contact the leg leaves the run
	float BackTime = 0.13f;						// from the end of the backswing to contact
	float ThroughTime = 0.16f;
	float EndTime = 0.22f;
	bool bWholeBody = true;						// otherwise only one leg reaches for the ball and the run goes on
	bool bMeetsBall = false;					// set across the way the ball comes, not the way it goes
	bool bLeaves = false;						// both boots leave the ground

	FStance At(float Time) const;
};

/** The ball as it will be met. */
struct FMeetingBall
{
	float Height = 11.f;		// of its centre above the turf, cm
	float Closing = 0.f;		// how fast it comes at the player, cm/s
	float Outward = 0.f;		// how far a touch turns it off the run, towards the striking side, degrees
};

/** Every way a player moves apart from running. Dives are aimed at the ball by the animation. */
namespace FootballMoves
{
	FMove Pick(const FBallAction& Action, const FMeetingBall& Ball);
	const FMove& Feint();
	const FMove& Stagger();
	const FMove& Fall();
	const FMove& Dive();
	const FMove& Cocked();

	// How players carry themselves without playing the ball.
	const FStance& WindUp();
	const FStance& KeeperReady();
	const FStance& Jockey();
	const FStance& ArmsUp();
	const FStance& Wings();
	const FStance& Slump();
}
