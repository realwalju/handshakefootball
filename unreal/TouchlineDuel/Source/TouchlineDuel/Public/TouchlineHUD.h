#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "TouchlineTypes.h"
#include "TouchlineHUD.generated.h"

class AFootballerCharacter;
class ATouchlineGameMode;

/** Shared broadcast HUD. Bind menu actions so they also execute while paused. */
UCLASS()
class TOUCHLINEDUEL_API ATouchlineHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void BeginPlay() override;
	virtual void DrawHUD() override;

	UFUNCTION(BlueprintPure, Category = "Touchline|Menu")
	bool IsMenuOpen() const;

	/** Negative moves up, positive moves down. */
	UFUNCTION(BlueprintCallable, Category = "Touchline|Menu")
	void MenuMove(int32 Direction);

	/** Negative selects the previous value, positive selects the next. */
	UFUNCTION(BlueprintCallable, Category = "Touchline|Menu")
	void MenuAdjust(int32 Direction);

	UFUNCTION(BlueprintCallable, Category = "Touchline|Menu")
	void MenuConfirm();

	UFUNCTION(BlueprintCallable, Category = "Touchline|Menu")
	void TogglePause();

private:
	enum class EScreen : uint8 { Main, Match, Paused, FullTime };
	enum class EOption : uint8 { Cpu, Local, Length, Resume, Rematch, MainMenu, Quit };

	EScreen Screen = EScreen::Main;
	int32 Selection = 0;
	int32 MatchMinutes = 3;
	ECpuDifficulty Difficulty = ECpuDifficulty::Normal;
	TArray<TWeakObjectPtr<AFootballerCharacter>> RadarPlayers;
	FString LastStatus;
	double StatusStart = 0.0;

	ATouchlineHUD* PrimaryHUD() const;
	TConstArrayView<EOption> Options() const;
	void ShowScreen(EScreen Next);
	void StartMatch(ATouchlineGameMode& Game, bool bLocal, float Seconds);
	void DrawMatch(const ATouchlineGameMode& Game);
	void DrawMenu(const ATouchlineGameMode& Game);
};
