#pragma once

#include "CoreMinimal.h"

class ATouchlineGameMode;
class AFootballerCharacter;

/**
 * The last seconds of play: where everybody and the ball were, and every player's pose. Shown by putting the
 * real players back through it while the match itself stands still.
 */
class FMatchReplay
{
public:
	static constexpr float KeepSeconds = 7.f;

	void Record(const ATouchlineGameMode& Game, float DeltaTime);
	void Forget();

	/** False without the modelled players, whose stand-ins have no pose to record. */
	bool CanShow() const { return Count > 1 && BoneStart.Last() > 0; }
	double GetStart() const { return At(0).Time; }
	double GetEnd() const { return At(Count - 1).Time; }

	/** When the ball was last kicked by this player, or the end if it never was. */
	double FindStrike(const AFootballerCharacter* By) const;

	/** Where the ball was, averaged over a stretch of time so that a camera can follow it. */
	FVector GetBallNear(double Time, float Before, float After) const;
	FVector GetPlayerAt(const AFootballerCharacter* Player, double Time) const;

	/** Takes the players and the ball out of the match, shows a moment of the past, and puts them back. */
	void Begin(ATouchlineGameMode& Game);
	void Show(double Time);
	void End();
	bool IsShowing() const { return Stage.IsValid(); }

private:
	struct FFrame
	{
		double Time = 0.0;
		FTransform Ball;
		TWeakObjectPtr<AFootballerCharacter> Kicker;	// played the ball during this frame
		TArray<FTransform3f> Bodies;
		TArray<uint8> Hidden;
		TArray<FTransform3f> Bones;						// component space, player after player
	};
	TArray<FFrame> Frames;		// a ring
	int32 First = 0;
	int32 Count = 0;
	double Clock = 0.0;
	TArray<int32> BoneStart;	// of each player in Bones

	TWeakObjectPtr<ATouchlineGameMode> Stage;
	FFrame Live;				// what to put back

	const FFrame& At(int32 Index) const { return Frames[(First + Index) % Frames.Num()]; }
	int32 FindBefore(double Time) const;
	void Capture(const ATouchlineGameMode& Game, FFrame& Out) const;
	void Pose(const FFrame& A, const FFrame& B, float Blend) const;
	void SetMatchRunning(bool bRunning) const;
};
