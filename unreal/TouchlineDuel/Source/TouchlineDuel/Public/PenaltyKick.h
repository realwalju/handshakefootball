#pragma once

#include "CoreMinimal.h"
#include "TouchlineTypes.h"

/** One kick from the spot. Stick X is picture right, negative Y is up. */
struct FPenaltyKick
{
	ETouchlineTeam Team = ETouchlineTeam::Coral;
	FVector Target = FVector::ZeroVector;
	bool bWaiting = false;
	bool bChip = false;

	// The goalkeeper
	FVector2D Choice = FVector2D::ZeroVector;
	float ChoiceAge = 0.f;	// since the stick was last pushed to a side
	float Across = 0.f;		// how far to a side he gets, and how high; cm
	float Highest = 152.f;
	float Lean = 0.f;
	float Reaction = 0.08f;
	bool bPressed = false;
	bool bCommitted = false;
	bool bPersonInGoal = false;

	void SetUp(ETouchlineTeam Attacking, bool bCpuKeeper, ECpuDifficulty Difficulty);
	void Aim(const FVector2D& Stick, float DeltaTime);
	/** A person's goalkeeper follows the latest clear push to a side, also for a moment after the stick is let go. */
	void ChooseSide(const FVector2D& Stick, float DeltaTime);
	bool CanReach(const FVector& Body, const FVector& Ball) const;
};
