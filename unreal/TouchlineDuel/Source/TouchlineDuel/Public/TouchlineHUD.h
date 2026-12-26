#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "InputCoreTypes.h"
#include "TouchlineTypes.h"
#include "TouchlineHUD.generated.h"

class AFootballerCharacter;
class ATouchlineGameMode;
class ATouchlinePlayerController;
class FHudPainter;

/**
 * Broadcast graphics over the match (TouchlineHUD.cpp) and the menus (TouchlineMenu.cpp), shared by both
 * players. Menu actions work while the game is paused.
 */
UCLASS()
class TOUCHLINEDUEL_API ATouchlineHUD : public AHUD
{
	GENERATED_BODY()
	friend class UTouchlineProbeSubsystem;

public:
	virtual void BeginPlay() override;
	virtual void DrawHUD() override;

	UFUNCTION(BlueprintPure, Category = "Touchline|Menu")
	bool IsMenuOpen() const;
	bool IsListening() const { return bListening; }	// for the key of a control

	/** Negative moves up, positive moves down. */
	UFUNCTION(BlueprintCallable, Category = "Touchline|Menu")
	void MenuMove(int32 Direction);

	/** Negative selects the previous value, positive selects the next. */
	UFUNCTION(BlueprintCallable, Category = "Touchline|Menu")
	void MenuAdjust(int32 Direction);

	UFUNCTION(BlueprintCallable, Category = "Touchline|Menu")
	void MenuConfirm();

	/** One screen back, if there is one. */
	UFUNCTION(BlueprintCallable, Category = "Touchline|Menu")
	void MenuBack();

	/** The pause key: pauses the match, and goes back in a menu. */
	UFUNCTION(BlueprintCallable, Category = "Touchline|Menu")
	void TogglePause();

	/** Raw key press from PlayerController::InputKey; bFromStick is true for left-stick menu steps. */
	void MenuKey(FKey Key, bool bFromStick = false);

private:
	enum class EScreen : uint8 { Title, Setup, Settings, Controls, Match, Paused, FullTime };
	enum class EOption : uint8
	{
		Cpu, Local, Settings, Controls, Quit,					// title
		KickOff, Difficulty, Length, Light, Camera, Back,		// before a match
		Resume, Restart, MainMenu,								// during and after
		Quality, Display, Sound, Crowd									// settings
	};
	enum class EBanner : uint8 { None, Goal, OwnGoal, Yellow, Red };

	// --- Menus ---
	EScreen Screen = EScreen::Title;
	EScreen CameFrom = EScreen::Title;						// where settings and controls go back to
	int32 Selection = 0;
	static constexpr int32 MaxMinutes = 15;
	int32 MatchMinutes = 6;
	ECpuDifficulty Difficulty = ECpuDifficulty::Normal;
	bool bTwoPlayers = false;
	bool bUsingPad = false;
	bool bShowcaseRunning = false;
	FVector2D LastMouse = FVector2D(-1.0, -1.0);
	FVector4f RowArea = FVector4f(0.f, 0.f, 0.f, 0.f);		// first row: left, top, width, distance to the next
	int32 BindColumn = 0;									// 0 keyboard, 1 alternate, 2 gamepad
	bool bListening = false;
	double ListenUntil = 0.0;								// wall-clock seconds, works while paused
	FString ControlNote;
	FVector4f ControlsArea = FVector4f(0.f, 0.f, 0.f, 0.f);

	ATouchlineHUD* PrimaryHUD() const;
	TConstArrayView<EOption> Options() const;
	int32 ControlsRowCount() const;
	float ControlRowTop(int32 Row) const;
	void HandleMenuClick();
	void ClearControlSlot(int32 Row, int32 Column);
	void ApplyControlsAll() const;
	void ShowScreen(EScreen Next, int32 Row = 0);
	void StartMatch(ATouchlineGameMode& Game);
	void StartShowcase(ATouchlineGameMode& Game);
	void ReadDevices(const FHudPainter& Paint);
	int32 GetLight() const;
	void SetLight(int32 Preset) const;

	void DescribeRow(EOption Row, FString& Title, FString& Value, FString& Help) const;
	void DrawMenu(const FHudPainter& Paint, const ATouchlineGameMode& Game);
	void DrawRows(const FHudPainter& Paint, float X, float Y, float W, float RowHeight);
	void DrawControls(const FHudPainter& Paint);
	void DrawResult(const FHudPainter& Paint, const ATouchlineGameMode& Game, float X, float Y, float W) const;
	void DrawKeys(const FHudPainter& Paint) const;

	// --- Match ---
	FString LastStatus;
	FString Notice;							// restart being taken, under the score
	int32 NoticeTeam = -1;
	float NoticeAge = 100.f;
	EBanner Banner = EBanner::None;
	FString BannerName;
	FString BannerDetail;
	ETouchlineTeam BannerTeam = ETouchlineTeam::Coral;
	float BannerAge = 100.f;
	int32 GoalsShown = 0;
	TMap<TWeakObjectPtr<const AFootballerCharacter>, int32> CardsSeen;
	TWeakObjectPtr<const AFootballerCharacter> PlateOf[2];
	float PlateAlpha[2] = { 0.f, 0.f };

	void ForgetMatch();
	void ReadEvents(const ATouchlineGameMode& Game, float DeltaTime);
	void ShowBanner(EBanner Kind, const AFootballerCharacter* Player, ETouchlineTeam Team, int32 Minute);
	const AFootballerCharacter* PlayerOnPlate(const ATouchlineGameMode& Game, ETouchlineTeam Team) const;
	const ATouchlinePlayerController* FindHuman(const ATouchlineGameMode& Game, ETouchlineTeam Team) const;
	bool OnPicture(const FHudPainter& Paint, const FVector& World, FVector2D& Out) const;

	void DrawMatch(const FHudPainter& Paint, const ATouchlineGameMode& Game, float DeltaTime);
	void DrawScore(const FHudPainter& Paint, const ATouchlineGameMode& Game) const;
	void DrawBanner(const FHudPainter& Paint, bool bCardLow) const;
	void DrawPenalty(const FHudPainter& Paint, const ATouchlineGameMode& Game) const;
	void DrawPlate(const FHudPainter& Paint, const AFootballerCharacter& Player, float Alpha) const;
	void DrawRadar(const FHudPainter& Paint, const ATouchlineGameMode& Game) const;
	void DrawAim(const FHudPainter& Paint, const ATouchlineGameMode& Game, const ATouchlinePlayerController& Human) const;
	void DrawPointer(const FHudPainter& Paint, const FVector& World, const FLinearColor& Colour, const FString& Label) const;
	void DrawWipe(const FHudPainter& Paint, float Progress) const;
};
