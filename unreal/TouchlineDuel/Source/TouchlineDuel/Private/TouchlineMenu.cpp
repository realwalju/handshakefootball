// Title, match setup, controls, pause and full time.
#include "TouchlineHUD.h"

#include "BroadcastCameraActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FootballerCharacter.h"
#include "GameFramework/GameUserSettings.h"
#include "GameFramework/PlayerController.h"
#include "HudPainter.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "TouchlineAtmosphere.h"
#include "TouchlineAudioComponent.h"
#include "TouchlineControls.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"
#include "TouchlineProbe.h"

using namespace HudColor;

namespace
{
	const TCHAR* const DifficultyNames[] = { TEXT("EASY"), TEXT("MEDIUM"), TEXT("HARD") };
	const TCHAR* const LightNames[] = { TEXT("DAY"), TEXT("DUSK"), TEXT("NIGHT") };
	const TCHAR* const CameraNames[] = { TEXT("BROADCAST"), TEXT("SIDELINE"), TEXT("FULL PITCH") };
	const TCHAR* const QualityNames[] = { TEXT("LOW"), TEXT("MEDIUM"), TEXT("HIGH"), TEXT("EPIC") };
	const TCHAR* const VibrationNames[] = { TEXT("OFF"), TEXT("LOW"), TEXT("FULL") };
	constexpr int32 ControlOptionCount = 4; // swap sticks, vibration, reset, back
	constexpr float ControlGap = 16.f;
	constexpr double ListenTimeoutSec = 6.0;

	FString BindHelp(ETouchlineBind Action, bool bPad)
	{
		const FString Bound = UTouchlineControls::Get().Hint(Action, bPad);
		return Bound == TEXT("-") ? TEXT("Unbound for this device.") : FString::Printf(TEXT("%s changes it during a match."), *Bound);
	}

	/** The engine's quality levels; anything it has no name for counts as the best. */
	int32 GetQuality()
	{
		const int32 Level = UGameUserSettings::GetGameUserSettings()->GetOverallScalabilityLevel();
		return Level < 0 || Level > 3 ? 3 : Level;
	}

	void SetQuality(int32 Level)
	{
		UGameUserSettings* Settings = UGameUserSettings::GetGameUserSettings();
		Settings->SetOverallScalabilityLevel(Level);
		Settings->ApplyNonResolutionSettings();
		if (!UTouchlineProbeSubsystem::IsProbeRun()) Settings->SaveSettings();
	}

	bool IsFullScreen()
	{
		return UGameUserSettings::GetGameUserSettings()->GetFullscreenMode() != EWindowMode::Windowed;
	}

	void ToggleFullScreen()
	{
		UGameUserSettings* Settings = UGameUserSettings::GetGameUserSettings();
		const bool bFull = !IsFullScreen();
		const FIntPoint Desktop = Settings->GetDesktopResolution();
		Settings->SetFullscreenMode(bFull ? EWindowMode::WindowedFullscreen : EWindowMode::Windowed);
		Settings->SetScreenResolution(bFull ? Desktop : Desktop * 3 / 4);
		Settings->ApplyResolutionSettings(false);
		Settings->SaveSettings();
	}
}

TConstArrayView<ATouchlineHUD::EOption> ATouchlineHUD::Options() const
{
	static constexpr EOption TitleRows[] = { EOption::Cpu, EOption::Local, EOption::Settings, EOption::Controls, EOption::Quit };
	static constexpr EOption CpuRows[] = { EOption::KickOff, EOption::Difficulty, EOption::Length, EOption::Light, EOption::Camera, EOption::Back };
	static constexpr EOption LocalRows[] = { EOption::KickOff, EOption::Length, EOption::Light, EOption::Camera, EOption::Back };
	static constexpr EOption SettingsRows[] = { EOption::Quality, EOption::Display, EOption::Sound, EOption::Crowd, EOption::Back };
	static constexpr EOption ControlsRows[] = { EOption::Back };
	static constexpr EOption PauseRows[] = { EOption::Resume, EOption::Camera, EOption::Light, EOption::Settings, EOption::Controls, EOption::Restart, EOption::MainMenu };
	static constexpr EOption ResultRows[] = { EOption::Restart, EOption::MainMenu };
	switch (Screen)
	{
	case EScreen::Title: return TitleRows;
	case EScreen::Setup: return bTwoPlayers ? MakeArrayView(LocalRows) : MakeArrayView(CpuRows);
	case EScreen::Settings: return SettingsRows;
	case EScreen::Controls: return ControlsRows;
	case EScreen::Paused: return PauseRows;
	case EScreen::FullTime: return ResultRows;
	default: return {};
	}
}

bool ATouchlineHUD::IsMenuOpen() const
{
	const ATouchlineHUD* Primary = PrimaryHUD();
	return Primary && Primary->Screen != EScreen::Match;
}

void ATouchlineHUD::ShowScreen(EScreen Next, int32 Row)
{
	if (Screen == EScreen::Match && Next != EScreen::Match)
	{
		if (const auto* Mine = Cast<ATouchlinePlayerController>(GetOwningPlayerController())) bUsingPad = Mine->UsingPad();
		for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
		{
			if (ATouchlinePlayerController* PC = Cast<ATouchlinePlayerController>(It->Get())) PC->LatchMenuStick();
		}
	}
	Screen = Next;
	Selection = Row;
	bListening = false;
	ControlNote.Reset();
	if (Next == EScreen::Controls) BindColumn = 0;
	// Behind the title a match goes on for show; every other menu stops the one being played.
	const bool bStop = Next == EScreen::Paused || Next == EScreen::FullTime
		|| ((Next == EScreen::Settings || Next == EScreen::Controls) && CameFrom == EScreen::Paused);
	if (UGameplayStatics::IsGamePaused(this) != bStop) UGameplayStatics::SetGamePaused(this, bStop);
	if (APlayerController* PC = GetOwningPlayerController()) PC->SetShowMouseCursor(Next != EScreen::Match);
}

void ATouchlineHUD::StartShowcase(ATouchlineGameMode& Game)
{
	Game.GetBroadcastCamera()->Director.SetShowcase(true); // first, because it ends a replay
	Game.StartDemoMatch(ECpuDifficulty::Normal, 900.f);
	bShowcaseRunning = true;
	ShowScreen(Screen, Selection);
}

void ATouchlineHUD::StartMatch(ATouchlineGameMode& Game)
{
	UTouchlineControls& Saved = UTouchlineControls::Get();
	if (Saved.Difficulty != Difficulty || Saved.MatchMinutes != MatchMinutes)
	{
		Saved.Difficulty = Difficulty;
		Saved.MatchMinutes = MatchMinutes;
		Saved.Save();
	}
	ShowScreen(EScreen::Match);
	Game.GetBroadcastCamera()->Director.SetShowcase(false);
	bShowcaseRunning = false;
	if (bTwoPlayers) Game.StartTwoPlayerLocalMatch(MatchMinutes * 60.f);
	else Game.StartCpuMatch(Difficulty, MatchMinutes * 60.f);
	Game.GetBroadcastCamera()->SnapToTargets();
	Game.GetBroadcastCamera()->Director.OpenMatch();
	ForgetMatch();
}

int32 ATouchlineHUD::GetLight() const
{
	const TActorIterator<ATouchlineAtmosphere> It(GetWorld());
	return It ? It->GetPreset() : 0;
}

void ATouchlineHUD::SetLight(int32 Preset) const
{
	for (TActorIterator<ATouchlineAtmosphere> It(GetWorld()); It; ++It) It->SetPreset(Preset);
}

// ---------------------------------------------------------------------------------------------
// Input: keyboard and gamepad arrive through the controller, the mouse is read here
// ---------------------------------------------------------------------------------------------

int32 ATouchlineHUD::ControlsRowCount() const
{
	return UTouchlineControls::Get().Rows().Num() + ControlOptionCount;
}

float ATouchlineHUD::ControlRowTop(int32 Row) const
{
	const int32 BindCount = UTouchlineControls::Get().Rows().Num();
	return ControlsArea.Y + Row * ControlsArea.W + (Row >= BindCount ? ControlGap : 0.f);
}

void ATouchlineHUD::ApplyControlsAll() const
{
	if (!GetWorld()) return;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ATouchlinePlayerController* PC = Cast<ATouchlinePlayerController>(It->Get())) PC->ApplyMappingContext();
	}
}

void ATouchlineHUD::ClearControlSlot(int32 Row, int32 Column)
{
	UTouchlineControls& Profile = UTouchlineControls::Get();
	const TConstArrayView<FTouchlineBinding> Rows = Profile.Rows();
	if (!Rows.IsValidIndex(Row) || (Column == 2 && Rows[Row].IsMovement())) return;
	ControlNote.Reset();
	if (Profile.Change(Row, Column, FKey(), ControlNote))
	{
		Profile.Save();
		ApplyControlsAll();
	}
	else if (ControlNote.IsEmpty())
	{
		ControlNote = TEXT("Already unbound.");
	}
}

void ATouchlineHUD::MenuMove(int32 Direction)
{
	ATouchlineHUD* Primary = PrimaryHUD();
	if (!Primary || !Direction || Primary->bListening) return;
	if (Primary->Screen == EScreen::Controls)
	{
		const int32 Count = Primary->ControlsRowCount();
		if (Count <= 0) return;
		Primary->ControlNote.Reset();	// it was about the row he is leaving
		Primary->Selection = (Primary->Selection + (Direction > 0 ? 1 : -1) + Count) % Count;
		const TConstArrayView<FTouchlineBinding> Rows = UTouchlineControls::Get().Rows();
		if (Rows.IsValidIndex(Primary->Selection) && Rows[Primary->Selection].IsMovement() && Primary->BindColumn == 2)
		{
			Primary->BindColumn = 1;
		}
		return;
	}
	if (const int32 Count = Primary->Options().Num(); Count > 0)
	{
		Primary->Selection = (Primary->Selection + (Direction > 0 ? 1 : -1) + Count) % Count;
	}
}

void ATouchlineHUD::MenuAdjust(int32 Direction)
{
	ATouchlineHUD* Primary = PrimaryHUD();
	if (!Primary || !Direction || Primary->bListening) return;
	if (Primary->Screen == EScreen::Controls)
	{
		UTouchlineControls& Profile = UTouchlineControls::Get();
		const int32 BindCount = Profile.Rows().Num();
		const int32 Step = Direction > 0 ? 1 : -1;
		if (Primary->Selection < BindCount)
		{
			const int32 ColCount = Profile.Rows()[Primary->Selection].IsMovement() ? 2 : 3;
			Primary->BindColumn = (Primary->BindColumn + Step + ColCount) % ColCount;
		}
		else if (Primary->Selection == BindCount)
		{
			Profile.bSwapSticks = !Profile.bSwapSticks;
			Profile.Save();
			Primary->ApplyControlsAll();
			Primary->ControlNote = Profile.bSwapSticks ? TEXT("Sticks swapped.") : TEXT("Normal sticks.");
		}
		else if (Primary->Selection == BindCount + 1)
		{
			Profile.Vibration = (Profile.Vibration + Step + 3) % 3;
			Profile.Save();
			Primary->ControlNote.Reset();
		}
		return;
	}
	auto* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!Game || !Primary->Options().IsValidIndex(Primary->Selection)) return;
	const int32 Step = Direction > 0 ? 1 : -1;
	switch (Primary->Options()[Primary->Selection])
	{
	case EOption::Difficulty:
		Primary->Difficulty = static_cast<ECpuDifficulty>((static_cast<int32>(Primary->Difficulty) + Step + 3) % 3);
		break;
	case EOption::Length:
		Primary->MatchMinutes = (Primary->MatchMinutes - 1 + Step + MaxMinutes) % MaxMinutes + 1;
		break;
	case EOption::Light:
		SetLight((GetLight() + Step + 3) % 3);
		break;
	case EOption::Camera:
		if (ABroadcastCameraActor* Camera = Game->GetBroadcastCamera())
		{
			Camera->CameraMode = static_cast<ECameraViewMode>((static_cast<int32>(Camera->CameraMode) + Step + 3) % 3);
			Camera->ShowNow();
		}
		break;
	case EOption::Quality:
		SetQuality((GetQuality() + Step + 4) % 4);
		break;
	case EOption::Display:
		ToggleFullScreen();
		break;
	case EOption::Crowd:
		if (auto* Audio = Game->FindComponentByClass<UTouchlineAudioComponent>()) Audio->SetCrowdVolume(Audio->GetCrowdVolume() + Step);
		break;
	case EOption::Sound:
		if (auto* Audio = Game->FindComponentByClass<UTouchlineAudioComponent>()) Audio->SetVolume(Audio->GetVolume() + Step);
		break;
	default:
		break;
	}
}

void ATouchlineHUD::MenuConfirm()
{
	ATouchlineHUD* Primary = PrimaryHUD();
	if (!Primary || Primary->bListening) return;
	if (Primary->Screen == EScreen::Controls)
	{
		UTouchlineControls& Profile = UTouchlineControls::Get();
		const int32 BindCount = Profile.Rows().Num();
		if (Primary->Selection < BindCount)
		{
			const int32 MaxCol = Profile.Rows()[Primary->Selection].IsMovement() ? 1 : 2;
			Primary->BindColumn = FMath::Min(Primary->BindColumn, MaxCol);
			Primary->bListening = true;
			Primary->ListenUntil = FPlatformTime::Seconds() + ListenTimeoutSec;
			Primary->ControlNote = Primary->BindColumn == 2
				? TEXT("Press a gamepad button or trigger. Start or Esc cancels.")
				: TEXT("Press a key or mouse button. Esc or Start cancels.");
		}
		else if (Primary->Selection == BindCount || Primary->Selection == BindCount + 1)
		{
			Primary->MenuAdjust(1);
		}
		else if (Primary->Selection == BindCount + 2)
		{
			Profile.Reset();
			Profile.Save();
			Primary->ApplyControlsAll();
			Primary->ControlNote = TEXT("Defaults restored.");
		}
		else if (Primary->Selection == BindCount + 3)
		{
			Primary->MenuBack();
		}
		return;
	}
	auto* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!Game || !Game->GetBroadcastCamera() || !Primary->Options().IsValidIndex(Primary->Selection)) return;
	switch (Primary->Options()[Primary->Selection])
	{
	case EOption::Cpu:
	case EOption::Local:
		Primary->bTwoPlayers = Primary->Options()[Primary->Selection] == EOption::Local;
		Primary->ShowScreen(EScreen::Setup);
		break;
	case EOption::Settings:
		Primary->CameFrom = Primary->Screen;
		Primary->ShowScreen(EScreen::Settings);
		break;
	case EOption::Controls:
		Primary->CameFrom = Primary->Screen;
		Primary->ShowScreen(EScreen::Controls);
		break;
	case EOption::KickOff:
	case EOption::Restart:
		Primary->StartMatch(*Game);
		break;
	case EOption::Resume:
	case EOption::Back:
		Primary->MenuBack();
		break;
	case EOption::MainMenu:
		Primary->Screen = EScreen::Title;
		Primary->StartShowcase(*Game);
		Primary->Selection = 0;
		break;
	case EOption::Quit:
		UKismetSystemLibrary::QuitGame(this, Primary->GetOwningPlayerController(), EQuitPreference::Quit, false);
		break;
	default:
		MenuAdjust(1);
		break;
	}
}

void ATouchlineHUD::MenuBack()
{
	ATouchlineHUD* Primary = PrimaryHUD();
	if (!Primary) return;
	if (Primary->Screen == EScreen::Controls && Primary->bListening)
	{
		Primary->bListening = false;
		Primary->ControlNote = TEXT("Cancelled.");
		return;
	}
	switch (Primary->Screen)
	{
	case EScreen::Setup:
		Primary->ShowScreen(EScreen::Title, Primary->bTwoPlayers ? 1 : 0);
		break;
	case EScreen::Settings:
	case EScreen::Controls:
	{
		const EOption Left = Primary->Screen == EScreen::Settings ? EOption::Settings : EOption::Controls;
		Primary->Screen = Primary->CameFrom;
		const int32 Row = Primary->Options().Find(Left);
		Primary->ShowScreen(Primary->CameFrom, Row);
		break;
	}
	case EScreen::Paused:
		Primary->ShowScreen(EScreen::Match);
		break;
	default:
		break;
	}
}

void ATouchlineHUD::TogglePause()
{
	ATouchlineHUD* Primary = PrimaryHUD();
	if (!Primary) return;
	if (Primary->Screen == EScreen::Match) Primary->ShowScreen(EScreen::Paused);
	else Primary->MenuBack();
}

void ATouchlineHUD::MenuKey(FKey Key, bool bFromStick)
{
	ATouchlineHUD* Primary = PrimaryHUD();
	if (!Primary || Primary->Screen == EScreen::Match) return;

	if (Key == EKeys::LeftMouseButton || Key == EKeys::RightMouseButton) Primary->bUsingPad = false;
	else Primary->bUsingPad = Key.IsGamepadKey();

	if (Primary->bListening)
	{
		if (bFromStick) return;
		if (Key == EKeys::Escape || Key == EKeys::Gamepad_Special_Right)
		{
			Primary->bListening = false;
			Primary->ControlNote = TEXT("Cancelled.");
			return;
		}
		if (Key.IsGamepadKey() != (Primary->BindColumn == 2))
		{
			Primary->ControlNote = Primary->BindColumn == 2
				? TEXT("Press a gamepad button or trigger.")
				: TEXT("Press a keyboard key or mouse button.");
			return;
		}
		UTouchlineControls& Profile = UTouchlineControls::Get();
		FString Note;
		if (Profile.Change(Primary->Selection, Primary->BindColumn, Key, Note))
		{
			Profile.Save();
			Primary->ApplyControlsAll();
		}
		Primary->ControlNote = Note.IsEmpty() ? TEXT("Unchanged.") : Note;
		Primary->bListening = false;
		return;
	}

	if (Key == EKeys::RightMouseButton) { Primary->MenuBack(); return; }
	if (Key == EKeys::LeftMouseButton) { Primary->HandleMenuClick(); return; }

	if (Primary->Screen == EScreen::Controls && (Key == EKeys::Delete || Key == EKeys::BackSpace || Key == EKeys::Gamepad_FaceButton_Top))
	{
		Primary->ClearControlSlot(Primary->Selection, Primary->BindColumn);
		return;
	}

	if (Key == EKeys::Up || Key == EKeys::W || Key == EKeys::Gamepad_DPad_Up) Primary->MenuMove(-1);
	else if (Key == EKeys::Down || Key == EKeys::S || Key == EKeys::Gamepad_DPad_Down) Primary->MenuMove(1);
	else if (Key == EKeys::Left || Key == EKeys::A || Key == EKeys::Gamepad_DPad_Left) Primary->MenuAdjust(-1);
	else if (Key == EKeys::Right || Key == EKeys::D || Key == EKeys::Gamepad_DPad_Right) Primary->MenuAdjust(1);
	else if (Key == EKeys::Enter || Key == EKeys::Gamepad_FaceButton_Bottom) Primary->MenuConfirm();
	else if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right) Primary->MenuBack();
	else if (Key == EKeys::Gamepad_Special_Right || UTouchlineControls::Get().IsFor(ETouchlineBind::Pause, Key)) Primary->TogglePause();
}

void ATouchlineHUD::HandleMenuClick()
{
	if (LastMouse.X < 0.0) return;
	if (Screen == EScreen::Controls)
	{
		const float X = ControlsArea.X, W = ControlsArea.Z, RowH = ControlsArea.W;
		if (LastMouse.X <= X || LastMouse.X >= X + W || LastMouse.Y < ControlsArea.Y) return;
		const TConstArrayView<FTouchlineBinding> Rows = UTouchlineControls::Get().Rows();
		const int32 BindCount = Rows.Num();
		const int32 Total = BindCount + ControlOptionCount;
		for (int32 I = 0; I < Total; ++I)
		{
			const float Top = ControlRowTop(I);
			if (LastMouse.Y < Top || LastMouse.Y >= Top + RowH) continue;
			Selection = I;
			const float ColStart = X + W * 0.42f;
			const float ColStep = W * 0.19f;
			if (I < BindCount)
			{
				const int32 ColCount = Rows[I].IsMovement() ? 2 : 3;
				if (LastMouse.X >= ColStart)
				{
					const int32 HitCol = FMath::FloorToInt((LastMouse.X - ColStart) / FMath::Max(1.f, ColStep));
					if (HitCol < 0 || HitCol >= ColCount) return;
					BindColumn = HitCol;
				}
				else if (BindColumn >= ColCount) BindColumn = ColCount - 1;
				MenuConfirm();
			}
			else if (I == BindCount + 1 && LastMouse.X > ColStart && LastMouse.X < ColStart + W * 0.0875f)
			{
				MenuAdjust(-1);
			}
			else
			{
				MenuConfirm();
			}
			return;
		}
		return;
	}

	const int32 Row = FMath::FloorToInt((LastMouse.Y - RowArea.Y) / FMath::Max(1.f, RowArea.W));
	const bool bOver = LastMouse.X > RowArea.X && LastMouse.X < RowArea.X + RowArea.Z && LastMouse.Y > RowArea.Y && Options().IsValidIndex(Row);
	if (!bOver) return;
	Selection = Row;
	// The left part of a value steps back, the rest of the row forward or in.
	static constexpr EOption Values[] = { EOption::Difficulty, EOption::Length, EOption::Light, EOption::Camera, EOption::Quality, EOption::Display, EOption::Sound, EOption::Crowd };
	if (MakeArrayView(Values).Contains(Options()[Row]) && LastMouse.X > RowArea.X + RowArea.Z * 0.5f && LastMouse.X < RowArea.X + RowArea.Z * 0.75f) MenuAdjust(-1);
	else MenuConfirm();
}

void ATouchlineHUD::ReadDevices(const FHudPainter& Paint)
{
	const APlayerController* PC = GetOwningPlayerController();
	if (!PC) return;

	float MouseX = 0.f, MouseY = 0.f;
	if (!PC->GetMousePosition(MouseX, MouseY)) return;
	const FVector2D Mouse = Paint.FromPixels(FVector2D(MouseX, MouseY));
	if (Mouse.Equals(LastMouse, 1.0)) return;
	const bool bHadMouse = LastMouse.X >= 0.0;
	LastMouse = Mouse;
	if (!bHadMouse || bListening) return;
	bUsingPad = false;

	if (Screen == EScreen::Controls)
	{
		const float X = ControlsArea.X, W = ControlsArea.Z, RowH = ControlsArea.W;
		if (Mouse.X <= X || Mouse.X >= X + W || Mouse.Y < ControlsArea.Y) return;
		const TConstArrayView<FTouchlineBinding> Rows = UTouchlineControls::Get().Rows();
		const int32 BindCount = Rows.Num();
		const int32 Total = BindCount + ControlOptionCount;
		for (int32 I = 0; I < Total; ++I)
		{
			const float Top = ControlRowTop(I);
			if (Mouse.Y < Top || Mouse.Y >= Top + RowH) continue;
			Selection = I;
			if (I < BindCount)
			{
				const float ColStart = X + W * 0.42f;
				const float ColStep = W * 0.19f;
				const int32 ColCount = Rows[I].IsMovement() ? 2 : 3;
				if (Mouse.X >= ColStart)
				{
					const int32 HitCol = FMath::FloorToInt((Mouse.X - ColStart) / FMath::Max(1.f, ColStep));
					if (HitCol >= 0 && HitCol < ColCount) BindColumn = HitCol;
				}
				else if (BindColumn >= ColCount) BindColumn = ColCount - 1;
			}
			break;
		}
		return;
	}

	const int32 Row = FMath::FloorToInt((Mouse.Y - RowArea.Y) / FMath::Max(1.f, RowArea.W));
	const bool bOver = Mouse.X > RowArea.X && Mouse.X < RowArea.X + RowArea.Z && Mouse.Y > RowArea.Y && Options().IsValidIndex(Row);
	if (bOver) Selection = Row;
}

// ---------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------

void ATouchlineHUD::DescribeRow(EOption Row, FString& Title, FString& Value, FString& Help) const
{
	switch (Row)
	{
	case EOption::Cpu: Title = TEXT("PLAY VS CPU"); Help = TEXT("You are Coral FC, attacking to the right."); break;
	case EOption::Local: Title = TEXT("TWO PLAYERS"); Help = TEXT("One screen. The second player needs a gamepad."); break;
	case EOption::Controls: Title = TEXT("CONTROLS"); Help = TEXT("Keyboard and gamepad."); break;
	case EOption::Quit: Title = TEXT("QUIT"); break;
	case EOption::Settings: Title = TEXT("SETTINGS"); Help = TEXT("Picture quality, full screen and sound."); break;
	case EOption::Quality:
		Title = TEXT("PICTURE QUALITY");
		Value = QualityNames[GetQuality()];
		Help = TEXT("Lower it if the match does not run smoothly.");
		break;
	case EOption::Display:
		Title = TEXT("DISPLAY");
		Value = IsFullScreen() ? TEXT("FULL SCREEN") : TEXT("WINDOW");
		break;
	case EOption::Sound:
	{
		Title = TEXT("SOUND");
		const auto* Audio = GetWorld()->GetAuthGameMode()->FindComponentByClass<UTouchlineAudioComponent>();
		Value = Audio && Audio->GetVolume() > 0 ? FString::FromInt(Audio->GetVolume()) : TEXT("OFF");
		Help = TEXT("From off to 10.");
		break;
	}
	case EOption::Crowd:
	{
		Title = TEXT("CROWD");
		const auto* Audio = GetWorld()->GetAuthGameMode()->FindComponentByClass<UTouchlineAudioComponent>();
		Value = Audio && Audio->GetCrowdVolume() > 0 ? FString::FromInt(Audio->GetCrowdVolume()) : TEXT("OFF");
		Help = TEXT("Only the stands. The ball and the referee stay as they are.");
		break;
	}
	case EOption::KickOff: Title = TEXT("KICK OFF"); Help = bTwoPlayers ? TEXT("Coral FC against Sky United, on one screen.") : TEXT("Coral FC against Sky United."); break;
	case EOption::Difficulty:
		Title = TEXT("DIFFICULTY");
		Value = DifficultyNames[static_cast<int32>(Difficulty)];
		Help = Difficulty == ECpuDifficulty::Easy ? TEXT("They give you time and room, and your shots get some help.")
			: Difficulty == ECpuDifficulty::Hard ? TEXT("They close you down, read your passes and finish.") : TEXT("A fair game.");
		break;
	case EOption::Length:
		Title = TEXT("MATCH LENGTH");
		Value = FString::Printf(TEXT("%d MIN"), MatchMinutes);
		Help = TEXT("Real minutes for the ninety on the clock.");
		break;
	case EOption::Light:
		Title = TEXT("STADIUM LIGHT");
		Value = LightNames[FMath::Clamp(GetLight(), 0, 2)];
		Help = BindHelp(ETouchlineBind::Light, bUsingPad);
		break;
	case EOption::Camera:
	{
		Title = TEXT("CAMERA");
		const auto* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
		Value = CameraNames[static_cast<int32>(Game->GetBroadcastCamera()->CameraMode)];
		Help = BindHelp(ETouchlineBind::Camera, bUsingPad);
		break;
	}
	case EOption::Back: Title = TEXT("BACK"); break;
	case EOption::Resume: Title = TEXT("RESUME"); break;
	case EOption::Restart: Title = Screen == EScreen::FullTime ? TEXT("PLAY AGAIN") : TEXT("RESTART MATCH"); Help = TEXT("Same sides and settings."); break;
	case EOption::MainMenu: Title = TEXT("MAIN MENU"); Help = Screen == EScreen::Paused ? TEXT("Ends this match.") : TEXT(""); break;
	}
}

void ATouchlineHUD::DrawRows(const FHudPainter& Paint, float X, float Y, float W, float RowHeight)
{
	const TConstArrayView<EOption> Rows = Options();
	RowArea = FVector4f(X, Y, W, RowHeight);
	for (int32 I = 0; I < Rows.Num(); ++I)
	{
		FString Title, Value, Help;
		DescribeRow(Rows[I], Title, Value, Help);
		const bool bFocus = I == Selection;
		const float Top = Y + I * RowHeight, Middle = Top + (RowHeight - 8.f) * 0.5f;
		const FLinearColor& Tint = bFocus ? InkSolid : White;
		if (bFocus) Paint.Bar(X, Top, W, RowHeight - 8.f, Accent, 8.f);
		Paint.Text(Title, X + 24.f, Middle, 34.f, Tint, 0.f, EHudFace::Condensed);
		if (Value.IsEmpty()) continue;

		const float From = X + W * 0.55f, To = X + W - 26.f;
		Paint.Text(Value, (From + To) * 0.5f, Middle, 30.f, Tint, 0.5f, EHudFace::Condensed);
		const FLinearColor Arrow = Fade(Tint, bFocus ? 1.f : 0.4f);
		Paint.Shape({ { From, Middle }, { From + 11.f, Middle - 9.f }, { From + 11.f, Middle + 9.f } }, Arrow);
		Paint.Shape({ { To, Middle }, { To - 11.f, Middle + 9.f }, { To - 11.f, Middle - 9.f } }, Arrow);
	}
	if (!Rows.IsValidIndex(Selection)) return;
	FString Title, Value, Help;
	DescribeRow(Rows[Selection], Title, Value, Help);
	Paint.Text(Help, X + 24.f, Y + Rows.Num() * RowHeight + 22.f, 21.f, Muted, 0.f, EHudFace::Regular);
}

void ATouchlineHUD::DrawKeys(const FHudPainter& Paint) const
{
	float X = Paint.Left;
	const float Y = Paint.Bottom - 16.f;
	auto Key = [&](const TCHAR* Name, const TCHAR* Does)
	{
		const float W = FMath::Max(32.f, Paint.Measure(Name, 18.f) + 18.f);
		Paint.Rounded(X, Y - 16.f, W, 32.f, bUsingPad ? 16.f : 5.f, Hex(0xFFFFFF, 0.16f));
		Paint.Text(Name, X + W * 0.5f, Y, 18.f, White, 0.5f);
		X += W + 10.f;
		X += Paint.Text(Does, X, Y, 20.f, Muted, 0.f, EHudFace::Regular) + 34.f;
	};
	if (bListening)
	{
		Key(bUsingPad ? TEXT("Menu / Options") : TEXT("Esc"), TEXT("Cancel"));
		return;
	}
	const bool bBindRow = Screen == EScreen::Controls && Selection < UTouchlineControls::Get().Rows().Num();
	Key(bUsingPad ? TEXT("A / Cross") : TEXT("Enter"), bBindRow ? TEXT("Rebind") : TEXT("Select"));
	if (Screen != EScreen::Title && Screen != EScreen::FullTime)
	{
		Key(bUsingPad ? TEXT("B / Circle") : TEXT("Esc"), Screen == EScreen::Paused ? TEXT("Resume") : TEXT("Back"));
	}
	if (bBindRow)
	{
		Key(bUsingPad ? TEXT("Y / Triangle") : TEXT("Del / Backspace"), TEXT("Clear"));
		Key(bUsingPad ? TEXT("D-pad") : TEXT("Arrows"), TEXT("Move and column"));
	}
	else
	{
		Key(bUsingPad ? TEXT("D-pad") : TEXT("Arrows"), Screen == EScreen::Title || Screen == EScreen::FullTime ? TEXT("Move") : TEXT("Move and change"));
	}
}

void ATouchlineHUD::DrawMenu(const FHudPainter& Paint, const ATouchlineGameMode& Game)
{
	if (bListening && FPlatformTime::Seconds() >= ListenUntil)
	{
		bListening = false;
		ControlNote = TEXT("Timed out.");
	}
	const float X = Paint.Left + 24.f;
	constexpr float ColumnW = 560.f;
	const bool bWide = Screen == EScreen::Controls;
	Paint.Bar(0.f, 0.f, Paint.Width, Paint.Height, Hex(0x060A14, bWide ? 0.78f : 0.18f));
	Paint.Gradient(0.f, 0.f, Paint.Left + ColumnW * 1.9f, Paint.Height, Hex(0x060A14, 0.94f), Hex(0x060A14, 0.f));

	const TCHAR* Heading = Screen == EScreen::Setup ? (bTwoPlayers ? TEXT("TWO PLAYERS") : TEXT("PLAY VS CPU"))
		: Screen == EScreen::Settings ? TEXT("SETTINGS") : Screen == EScreen::Controls ? TEXT("CONTROLS") : Screen == EScreen::Paused ? TEXT("PAUSED") : TEXT("FULL TIME");
	if (Screen == EScreen::Title)
	{
		Paint.Text(TEXT("TOUCHLINE"), X, 222.f, 150.f, White, 0.f, EHudFace::Condensed);
		Paint.Text(TEXT("DUEL"), X, 350.f, 150.f, Accent, 0.f, EHudFace::Condensed);
		const float After = X + Paint.Measure(TEXT("DUEL"), 150.f, EHudFace::Condensed) + 34.f;
		Paint.Bar(After, 297.f, 26.f, 107.f, Coral, 22.f);
		Paint.Bar(After + 40.f, 297.f, 26.f, 107.f, Sky, 22.f);
		DrawRows(Paint, X - 24.f, 500.f, ColumnW, 72.f);
	}
	else
	{
		Paint.Text(Heading, X, bWide ? 96.f : 150.f, bWide ? 72.f : 84.f, White, 0.f, EHudFace::Condensed);
		Paint.Bar(X, bWide ? 142.f : 206.f, 60.f, 6.f, Coral);
		Paint.Bar(X + 66.f, bWide ? 142.f : 206.f, 60.f, 6.f, Sky);
		if (bWide) DrawControls(Paint);
		else DrawRows(Paint, X - 24.f, 280.f, ColumnW, 72.f);
	}
	if (Screen == EScreen::Paused || Screen == EScreen::FullTime)
	{
		const float W = FMath::Min(780.f, Paint.Right - X - ColumnW - 60.f);
		DrawResult(Paint, Game, Paint.Right - W, 150.f, W);
	}
	DrawKeys(Paint);
}

void ATouchlineHUD::DrawResult(const FHudPainter& Paint, const ATouchlineGameMode& Game, float X, float Y, float W) const
{
	const TArray<FGoalRecord>& Goals = Game.GetBroadcastCamera()->Director.GetGoals();
	int32 Scorers[2] = { 0, 0 };
	for (const FGoalRecord& Goal : Goals) ++Scorers[TouchlinePitch::TeamIndex(Goal.Team)];
	constexpr float Head = 116.f, Line = 30.f, Row = 58.f;
	constexpr int32 MostScorers = 5;
	const float ScorersH = FMath::Min(MostScorers, FMath::Max(Scorers[0], Scorers[1])) * Line + (Goals.IsEmpty() ? 0.f : 24.f);
	const float Middle = X + W * 0.5f;

	Paint.Bar(X, Y, W, Head + ScorersH + Row * 8.f + 26.f, Hex(0x0A101C, 0.86f));
	Paint.Bar(X, Y, W * 0.5f, 6.f, Coral);
	Paint.Bar(Middle, Y, W * 0.5f, 6.f, Sky);
	Paint.Text(TEXT("CORAL FC"), Middle - 118.f, Y + Head * 0.55f, 42.f, White, 1.f, EHudFace::Condensed);
	Paint.Text(TEXT("SKY UNITED"), Middle + 118.f, Y + Head * 0.55f, 42.f, White, 0.f, EHudFace::Condensed);
	Paint.Text(FString::Printf(TEXT("%d - %d"), Game.CoralScore, Game.SkyScore), Middle, Y + Head * 0.55f, 74.f, White, 0.5f, EHudFace::Condensed);

	int32 Shown[2] = { 0, 0 };
	for (const FGoalRecord& Goal : Goals)
	{
		const int32 Team = TouchlinePitch::TeamIndex(Goal.Team);
		if (Shown[Team] >= MostScorers) continue;
		const FString Name = Goal.Scorer.IsValid() ? Goal.Scorer->Attributes.Surname.ToString() : FString();
		Paint.Text(FString::Printf(TEXT("%s %d'%s"), *Name, Goal.Minute, Goal.bOwnGoal ? TEXT(" (OG)") : TEXT("")),
			Middle + (Team == 0 ? -118.f : 118.f), Y + Head + 14.f + Line * Shown[Team]++, 23.f, Muted, Team == 0 ? 1.f : 0.f, EHudFace::Condensed);
	}

	const FTeamMatchStats& A = Game.Stats.Coral;
	const FTeamMatchStats& B = Game.Stats.Sky;
	const float Held = A.PossessionTime + B.PossessionTime;
	const int32 Share = Held > 0.f ? FMath::RoundToInt(100.f * A.PossessionTime / Held) : 50;
	float RowY = Y + Head + ScorersH + 20.f;
	auto Stat = [&](const TCHAR* Name, int32 L, int32 R, const TCHAR* Unit = TEXT(""))
	{
		Paint.Text(FString::Printf(TEXT("%d%s"), L, Unit), X + 36.f, RowY, 30.f, White, 0.f, EHudFace::Condensed);
		Paint.Text(Name, Middle, RowY, 21.f, Muted, 0.5f);
		Paint.Text(FString::Printf(TEXT("%d%s"), R, Unit), X + W - 36.f, RowY, 30.f, White, 1.f, EHudFace::Condensed);
		// Both bars grow outwards from the middle.
		const float Half = W * 0.5f - 40.f, Most = FMath::Max(1, L + R);
		Paint.Bar(X + 36.f, RowY + 21.f, W - 72.f, 4.f, Track);
		Paint.Bar(Middle - 4.f - Half * L / Most, RowY + 21.f, Half * L / Most, 4.f, Coral);
		Paint.Bar(Middle + 4.f, RowY + 21.f, Half * R / Most, 4.f, Sky);
		RowY += Row;
	};
	Stat(TEXT("POSSESSION"), Share, 100 - Share, TEXT("%"));
	Stat(TEXT("SHOTS"), A.Shots, B.Shots);
	Stat(TEXT("ON TARGET"), A.OnTarget, B.OnTarget);
	Stat(TEXT("PASSES"), A.Passes, B.Passes);
	Stat(TEXT("TACKLES WON"), A.Tackles, B.Tackles);
	Stat(TEXT("FOULS"), A.Fouls, B.Fouls);
	Stat(TEXT("YELLOW CARDS"), A.YellowCards, B.YellowCards);
	Stat(TEXT("RED CARDS"), A.RedCards, B.RedCards);
}

void ATouchlineHUD::DrawControls(const FHudPainter& Paint)
{
	const UTouchlineControls& Profile = UTouchlineControls::Get();
	const TConstArrayView<FTouchlineBinding> Rows = Profile.Rows();
	const int32 BindCount = Rows.Num();

	const float X = Paint.Left + 24.f;
	const float W = FMath::Min(1400.f, Paint.Right - X);
	constexpr float RowH = 36.f;
	constexpr float Y0 = 202.f;
	ControlsArea = FVector4f(X, Y0, W, RowH);

	const float ColStart = X + W * 0.42f;
	const float ColStep = W * 0.19f;
	const float ColW = W * 0.175f;
	static const TCHAR* const ColHeaders[3] = { TEXT("KEYBOARD"), TEXT("ALT"), TEXT("GAMEPAD") };
	for (int32 Col = 0; Col < 3; ++Col)
	{
		Paint.Text(ColHeaders[Col], ColStart + Col * ColStep + ColW * 0.5f, 178.f, 19.f, Accent, 0.5f);
	}

	for (int32 I = 0; I < BindCount; ++I)
	{
		const FTouchlineBinding& Row = Rows[I];
		const float Top = ControlRowTop(I);
		const float Mid = Top + (RowH - 4.f) * 0.5f;
		const bool bRowFocus = Selection == I;

		Paint.Bar(X, Top, W, 1.f, Track);
		if (bRowFocus) Paint.Bar(X, Top, W * 0.40f, RowH - 4.f, Hex(0xFFFFFF, 0.08f), 6.f);
		Paint.Text(Row.Label, X + 16.f, Mid, 22.f, bRowFocus ? Accent : White, 0.f, EHudFace::Condensed);

		for (int32 Col = 0; Col < 3; ++Col)
		{
			const float CellX = ColStart + Col * ColStep;
			const bool bFixedPad = Col == 2 && Row.IsMovement();
			const bool bFocus = bRowFocus && BindColumn == Col && !bFixedPad;
			const FKey Bound = Col == 2 ? Row.Pad : Col == 1 ? Row.Alternate : Row.Keyboard;
			FString Label = bFixedPad && Profile.UsesPadKey(Row.Pad) ? TEXT("Taken") : UTouchlineControls::KeyName(Bound);
			if (bFocus && bListening) Label = Col == 2 ? TEXT("PRESS A BUTTON") : TEXT("PRESS A KEY");

			if (bFocus)
			{
				Paint.Rounded(CellX, Top + 1.f, ColW, RowH - 6.f, 5.f, bListening ? Warning : Accent);
				Paint.Text(Label, CellX + ColW * 0.5f, Mid, 20.f, InkSolid, 0.5f, EHudFace::Condensed);
			}
			else
			{
				Paint.Rounded(CellX, Top + 1.f, ColW, RowH - 6.f, 5.f, Hex(0xFFFFFF, bFixedPad ? 0.04f : 0.08f));
				Paint.Text(Label, CellX + ColW * 0.5f, Mid, 20.f, bFixedPad ? Fade(Muted, 0.7f) : White, 0.5f, EHudFace::Condensed);
			}
		}
	}

	const FString OptionLabels[ControlOptionCount] = { TEXT("SWAP STICKS"), TEXT("VIBRATION"), TEXT("RESET TO DEFAULTS"), TEXT("BACK") };
	const FString OptionValues[ControlOptionCount] = {
		Profile.bSwapSticks ? TEXT("ON") : TEXT("OFF"),
		VibrationNames[FMath::Clamp(Profile.Vibration, 0, 2)],
		FString(),
		FString()
	};
	for (int32 Opt = 0; Opt < ControlOptionCount; ++Opt)
	{
		const int32 RowIndex = BindCount + Opt;
		const float Top = ControlRowTop(RowIndex);
		const float Mid = Top + (RowH - 4.f) * 0.5f;
		const bool bFocus = Selection == RowIndex;
		const FLinearColor& Tint = bFocus ? InkSolid : White;
		if (bFocus) Paint.Bar(X, Top, W * 0.62f, RowH - 4.f, Accent, 6.f);
		Paint.Text(OptionLabels[Opt], X + 16.f, Mid, 22.f, Tint, 0.f, EHudFace::Condensed);
		if (OptionValues[Opt].IsEmpty()) continue;

		const float From = ColStart;
		const float To = ColStart + ColW;
		Paint.Text(OptionValues[Opt], (From + To) * 0.5f, Mid, 22.f, Tint, 0.5f, EHudFace::Condensed);
		const FLinearColor Arrow = Fade(Tint, bFocus ? 1.f : 0.45f);
		Paint.Shape({ { From, Mid }, { From + 9.f, Mid - 7.f }, { From + 9.f, Mid + 7.f } }, Arrow);
		Paint.Shape({ { To, Mid }, { To - 9.f, Mid + 7.f }, { To - 9.f, Mid - 7.f } }, Arrow);
	}

	FString Help = ControlNote;
	if (Help.IsEmpty())
	{
		if (Selection < BindCount)
		{
			const FTouchlineBinding& Row = Rows[Selection];
			if (Row.IsMovement()) Help = TEXT("Gamepads use the left stick (and D-pad when free). Picking a used key swaps them.");
			else if (Row.Required()) Help = Row.Side() == EBindSide::Attack ? TEXT("Required on both devices. Can share a button with a defending action.")
				: TEXT("Required on both devices. Picking a used key swaps them.");
			else if (Row.Action == ETouchlineBind::Tackle || Row.Action == ETouchlineBind::Slide) Help = TEXT("Can share a button with pass, through, lob or shoot. Unbound on pad uses shoot / lob when defending.");
			else if (Row.Action == ETouchlineBind::Switch)
			{
				const bool bBoth = (Row.Pad == EKeys::Gamepad_LeftShoulder && !Profile.UsesPadKey(EKeys::Gamepad_RightShoulder))
					|| (Row.Pad == EKeys::Gamepad_RightShoulder && !Profile.UsesPadKey(EKeys::Gamepad_LeftShoulder));
				Help = FString::Printf(TEXT("Can share a button with an attacking action. Or point the %s stick at a player.%s"), Profile.bSwapSticks ? TEXT("left") : TEXT("right"), bBoth ? TEXT(" LB and RB both switch.") : TEXT(""));
			}
			else if (Row.Side() == EBindSide::Attack) Help = TEXT("Can share a button with a defending action: jockey, switch, tackle or slide.");
			else if (Row.Side() == EBindSide::Defence) Help = TEXT("Can share a button with pass, through, lob or shoot. Then it only works without the ball.");
			else Help = TEXT("Picking a used key swaps the two bindings.");
		}
		else if (Selection == BindCount) Help = TEXT("Swaps left and right sticks on gamepads. Menus stay on the left stick.");
		else if (Selection == BindCount + 1) Help = TEXT("Controller rumble strength. Applies when using a gamepad.");
		else if (Selection == BindCount + 2) Help = TEXT("Restores all keys, buttons, sticks and vibration.");
	}
	Paint.Text(Help, X + 16.f, ControlRowTop(BindCount + ControlOptionCount) + 22.f, 21.f, bListening ? Accent : Muted, 0.f, EHudFace::Regular);
}
