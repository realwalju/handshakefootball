#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"
#include "TouchlineTypes.h"
#include "TouchlineControls.generated.h"

UENUM()
enum class ETouchlineBind : uint8
{
	Up, Down, Left, Right, Sprint, Jockey, Pass, Through, Lob, Shoot, Switch, Tackle, Slide, Camera, Light, Pause
};

/** What an action is for. One of each may be on the same button: which of them it does depends on who has the ball. */
enum class EBindSide : uint8 { Always, Attack, Defence };

struct FTouchlineBinding
{
	ETouchlineBind Action;
	const TCHAR* Label;
	FKey Keyboard;
	FKey Alternate;
	FKey Pad;

	bool IsMovement() const { return Action <= ETouchlineBind::Right; }
	bool Required() const { return Action == ETouchlineBind::Pass || Action == ETouchlineBind::Pause; }
	EBindSide Side() const
	{
		switch (Action)
		{
		case ETouchlineBind::Pass: case ETouchlineBind::Through: case ETouchlineBind::Lob: case ETouchlineBind::Shoot: return EBindSide::Attack;
		case ETouchlineBind::Jockey: case ETouchlineBind::Switch: case ETouchlineBind::Tackle: case ETouchlineBind::Slide: return EBindSide::Defence;
		default: return EBindSide::Always;
		}
	}
	bool CanShareWith(const FTouchlineBinding& Other) const { return Side() != EBindSide::Always && Other.Side() != EBindSide::Always && Side() != Other.Side(); }
	FKey& Slot(int32 Column) { return Column == 2 ? Pad : Column == 1 ? Alternate : Keyboard; }
};

/** What is remembered between launches: one set of controls for the two local controllers, and the last match chosen. */
UCLASS(Config = GameUserSettings)
class UTouchlineControls : public UObject
{
	GENERATED_BODY()

public:
	static UTouchlineControls& Get();
	static bool CanBind(FKey Key);
	static FString KeyName(FKey Key);
	TConstArrayView<FTouchlineBinding> Rows() const { return Bindings; }
	FString Hint(ETouchlineBind Action, bool bPad) const;
	bool UsesPadKey(FKey Key) const;
	bool IsFor(ETouchlineBind Action, FKey Key) const;
	/** The keys that this action has in common with one for the other side of the game. */
	TArray<FKey, TInlineAllocator<3>> SharedKeys(ETouchlineBind Action) const;
	bool Change(int32 Row, int32 Column, FKey Key, FString& Message);
	void Reset();
	void Save();

	UPROPERTY(Config)
	bool bSwapSticks = false;

	UPROPERTY(Config)
	int32 Vibration = 2;

	UPROPERTY(Config)
	ECpuDifficulty Difficulty = ECpuDifficulty::Normal;

	UPROPERTY(Config)
	int32 MatchMinutes = 6;

private:
	friend class UTouchlineProbeSubsystem;

	UPROPERTY(Config)
	TMap<FString, FString> SavedKeys;

	TArray<FTouchlineBinding> Bindings;
	void LoadBindings();
	void NoteKeys();
};
