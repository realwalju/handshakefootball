#include "TouchlineHUD.h"

#include "Containers/ArrayView.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"

namespace TouchlineUI
{
	const FLinearColor Ink(0.006f, 0.012f, 0.028f);
	const FLinearColor Panel(0.012f, 0.026f, 0.052f, 0.96f);
	const FLinearColor Track(0.065f, 0.10f, 0.15f);
	const FLinearColor Muted(0.56f, 0.68f, 0.78f);
	const FLinearColor Mint(0.21f, 1.f, 0.67f);
	const FLinearColor Coral(1.f, 0.17f, 0.13f);
	const FLinearColor Sky(0.13f, 0.62f, 1.f);
	const FLinearColor Gold(1.f, 0.72f, 0.10f);
	const FLinearColor White = FLinearColor::White;

	const TCHAR* DifficultyName(ECpuDifficulty Level)
	{
		switch (Level)
		{
		case ECpuDifficulty::Easy: return TEXT("EASY");
		case ECpuDifficulty::Hard: return TEXT("HARD");
		default: return TEXT("MEDIUM");
		}
	}

	const TCHAR* KickName(EKickKind Kind)
	{
		switch (Kind)
		{
		case EKickKind::Through: return TEXT("THROUGH");
		case EKickKind::Lob: return TEXT("LOB");
		case EKickKind::Shoot: return TEXT("SHOT");
		default: return TEXT("PASS");
		}
	}

	// Uniform virtual pixels preserve the radar aspect ratio on any viewport.
	struct FOverlay
	{
		AHUD& HUD;
		const float Scale;
		const float Width;
		const float Height;

		FOverlay(AHUD& InHUD, const UCanvas& Surface)
			: HUD(InHUD)
			, Scale(FMath::Min(Surface.ClipX / 1280.f, Surface.ClipY / 720.f))
			, Width(Surface.ClipX / Scale)
			, Height(Surface.ClipY / Scale)
		{}

		void Box(float X, float Y, float W, float H, FLinearColor Tint) const
		{
			if (W > 0.f && H > 0.f)
			{
				HUD.DrawRect(Tint, X * Scale, Y * Scale, W * Scale, H * Scale);
			}
		}

		void Line(float X, float Y, float X2, float Y2, FLinearColor Tint, float Thickness = 1.f) const
		{
			HUD.DrawLine(X * Scale, Y * Scale, X2 * Scale, Y2 * Scale, Tint, FMath::Max(1.f, Thickness * Scale));
		}

		// X is the horizontal anchor (0 = left, 0.5 = centre, 1 = right). Y is the midline.
		void Label(const FString& Value, float X, float Y, float Size, FLinearColor Tint,
			float Align = 0.5f, float MaxWidth = 0.f) const
		{
			if (Value.IsEmpty()) return;
			UFont* Font = UEngine::GetLargeFont();
			float W = 0.f, H = 0.f;
			HUD.GetTextSize(Value, W, H, Font);
			if (W <= 0.f || H <= 0.f) return;
			const float Factor = MaxWidth > 0.f ? FMath::Min(Size / H, MaxWidth / W) : Size / H;
			HUD.DrawText(Value, Tint, (X - W * Factor * Align) * Scale,
				(Y - H * Factor * 0.5f) * Scale, Font, Factor * Scale);
		}

		void Meter(float X, float Y, float W, float H, float Amount, FLinearColor Tint) const
		{
			Box(X, Y, W, H, Track);
			Box(X, Y, W * FMath::Clamp(Amount, 0.f, 1.f), H, Tint);
		}

		void Score(const ATouchlineGameMode& Game, float X, float Y) const
		{
			Box(X, Y, 320, 44, Ink);
			Box(X, Y, 5, 44, Coral);
			Box(X + 315, Y, 5, 44, Sky);
			Label(TEXT("CORAL FC"), X + 58, Y + 22, 18, White, 0.5f, 92);
			Label(TEXT("SKY UNITED"), X + 262, Y + 22, 18, White, 0.5f, 96);
			Box(X + 113, Y, 94, 44, White);
			Label(FString::Printf(TEXT("%d - %d"), Game.CoralScore, Game.SkyScore),
				X + 160, Y + 22, 28, Ink, 0.5f, 86);
		}

		void PlayerCard(const AFootballerCharacter& Player, const ATouchlinePlayerController* PC) const
		{
			const bool bCoral = Player.Team == ETouchlineTeam::Coral;
			const FLinearColor TeamColor = bCoral ? Coral : Sky;
			const float X = bCoral ? 36.f : Width - 300.f;
			const float Y = Height - 100.f;
			const FPlayerAttributes& Info = Player.Attributes;
			Box(X, Y, 264, 68, Panel);
			Box(X, Y, 46, 68, TeamColor);
			Label(FString::FromInt(Info.SquadNumber), X + 23, Y + 34, 26, Ink, 0.5f, 40);
			Label(Info.Surname.ToString(), X + 60, Y + 21, 21, White, 0, 166);
			if (Player.bHasBall) Box(X + 240, Y + 17, 9, 9, Gold);
			const float Energy = FMath::Clamp(Player.Stamina, 0.f, 1.f);
			const FLinearColor EnergyColor = Player.bExhausted || Energy < 0.2f ? Coral : Mint;
			Label(TEXT("STAMINA"), X + 60, Y + 43, 12, Muted, 0);
			Label(FString::Printf(TEXT("%d%%"), FMath::RoundToInt(Energy * 100.f)), X + 250, Y + 43, 13, White, 1);
			Meter(X + 60, Y + 54, 190, 5, Energy, EnergyColor);

			if (PC && PC->bIsChargingKick)
			{
				Box(X, Y - 36, 264, 32, Ink);
				Label(KickName(PC->ChargingKickKind), X + 10, Y - 20, 14, Gold, 0, 76);
				Meter(X + 94, Y - 24, 156, 8, PC->CurrentChargePower, Gold);
				for (int32 I = 1; I < 4; ++I) Box(X + 94 + I * 39, Y - 24, 2, 8, Ink);
			}
		}

		void Radar(const ATouchlineGameMode& Game, const TArray<TWeakObjectPtr<AFootballerCharacter>>& Players) const;
		void Stats(const FMatchStats& Match, float X, float Y) const;
	};

	void FOverlay::Radar(const ATouchlineGameMode& Game, const TArray<TWeakObjectPtr<AFootballerCharacter>>& Players) const
	{
		constexpr float Units = 210.f / TouchlinePitch::LengthCm;
		constexpr float W = TouchlinePitch::LengthCm * Units;
		constexpr float H = TouchlinePitch::WidthCm * Units;
		const float CX = Width * 0.5f;
		const float CY = Height - 40.f - H * 0.5f;
		const float Left = CX - W * 0.5f;
		const float Top = CY - H * 0.5f;
		const FLinearColor Mark(0.64f, 0.80f, 0.90f, 0.45f);
		Box(Left - 9, Top - 9, W + 18, H + 18, FLinearColor(0.004f, 0.016f, 0.032f, 0.74f));
		Line(Left, Top, Left + W, Top, Mark);
		Line(Left, Top + H, Left + W, Top + H, Mark);
		Line(CX, Top, CX, Top + H, Mark);
		for (int32 Side : { -1, 1 })
		{
			const float GoalX = CX + Side * W * 0.5f;
			const float BoxX = GoalX - Side * TouchlinePitch::BoxDepthCm * Units;
			const float Extent = TouchlinePitch::BoxHalfWidthCm * Units;
			Line(GoalX, Top, GoalX, Top + H, Mark);
			Line(GoalX, CY - Extent, BoxX, CY - Extent, Mark);
			Line(GoalX, CY + Extent, BoxX, CY + Extent, Mark);
			Line(BoxX, CY - Extent, BoxX, CY + Extent, Mark);
			const float Post = TouchlinePitch::GoalHalfWidthCm * Units;
			Line(GoalX, CY - Post, GoalX, CY + Post, Side < 0 ? Coral : Sky, 3);
		}
		constexpr float Radius = 915.f * Units;
		float PX = CX + Radius, PY = CY;
		for (int32 I = 1; I <= 24; ++I)
		{
			const float Angle = I * UE_TWO_PI / 24.f;
			const float X = CX + Radius * FMath::Cos(Angle);
			const float Y = CY + Radius * FMath::Sin(Angle);
			Line(PX, PY, X, Y, Mark);
			PX = X;
			PY = Y;
		}

		auto Marker = [&](const FVector& Pos, float Size, FLinearColor Tint, bool bSelected)
		{
			const float X = CX + FMath::Clamp(static_cast<float>(Pos.X), -TouchlinePitch::HalfLengthCm, TouchlinePitch::HalfLengthCm) * Units;
			const float Y = CY + FMath::Clamp(static_cast<float>(Pos.Y), -TouchlinePitch::HalfWidthCm, TouchlinePitch::HalfWidthCm) * Units;
			const float R = Size * 0.5f;
			if (bSelected) Box(X - R - 3, Y - R - 3, Size + 6, Size + 6, White);
			Box(X - R - 1, Y - R - 1, Size + 2, Size + 2, Ink);
			Box(X - R, Y - R, Size, Size, Tint);
		};
		for (const auto& WeakPlayer : Players)
		{
			const AFootballerCharacter* Player = WeakPlayer.Get();
			if (!Player || Player->bSentOff) continue;
			const bool bCoral = Player->Team == ETouchlineTeam::Coral;
			const bool bSelected = (bCoral || Game.bSpawnSecondLocalPlayer) && Player == Game.GetSelectedPlayer(Player->Team);
			Marker(Player->GetActorLocation(), 6, bCoral ? Coral : Sky, bSelected);
		}
		if (const AFootballBall* Ball = Game.GetBall(); IsValid(Ball))
		{
			Marker(Ball->GetActorLocation(), 5, Gold, false);
		}
	}

	void FOverlay::Stats(const FMatchStats& Match, float X, float Y) const
	{
		const FTeamMatchStats& A = Match.Coral;
		const FTeamMatchStats& B = Match.Sky;
		const float Total = A.PossessionTime + B.PossessionTime;
		const int32 Share = Total > 0.f ? FMath::RoundToInt(100.f * A.PossessionTime / Total) : 0;
		auto Row = [&](const TCHAR* Title, int32 L, int32 R, bool bPercent = false)
		{
			const float Ratio = L + R > 0 ? static_cast<float>(L) / (L + R) : 0.f;
			const FString Suffix = bPercent ? TEXT("%") : TEXT("");
			Label(FString::FromInt(L) + Suffix, X - 232, Y, 18, White, 0);
			Label(Title, X, Y, 15, Muted);
			Label(FString::FromInt(R) + Suffix, X + 232, Y, 18, White, 1);
			Box(X - 232, Y + 13, 464, 3, Track);
			if (L + R > 0)
			{
				Box(X - 232, Y + 13, 464 * Ratio, 3, Coral);
				Box(X - 232 + 464 * Ratio, Y + 13, 464 * (1.f - Ratio), 3, Sky);
			}
			Y += 34;
		};
		Row(TEXT("POSSESSION"), Share, Total > 0.f ? 100 - Share : 0, true);
		Row(TEXT("SHOTS"), A.Shots, B.Shots);
		Row(TEXT("ON TARGET"), A.OnTarget, B.OnTarget);
		Row(TEXT("PASSES"), A.Passes, B.Passes);
		Row(TEXT("TACKLES"), A.Tackles, B.Tackles);
		Row(TEXT("FOULS"), A.Fouls, B.Fouls);
		Row(TEXT("YELLOW CARDS"), A.YellowCards, B.YellowCards);
		Row(TEXT("RED CARDS"), A.RedCards, B.RedCards);
	}
}

// The second local controller can receive its own AHUD even with splitscreen disabled.
// Route both sets of menu actions to the one visible instance.
ATouchlineHUD* ATouchlineHUD::PrimaryHUD() const
{
	APlayerController* First = GetWorld()->GetFirstPlayerController();
	return First ? Cast<ATouchlineHUD>(First->GetHUD()) : nullptr;
}

void ATouchlineHUD::BeginPlay()
{
	Super::BeginPlay();
	if (GetOwningPlayerController() != GetWorld()->GetFirstPlayerController()) return;
	if (const auto* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>())
	{
		Difficulty = Game->CpuDifficulty;
		MatchMinutes = FMath::Clamp(FMath::RoundToInt(Game->MatchDurationSeconds / 60.f), 1, 15);
		Selection = Game->bSpawnSecondLocalPlayer ? 1 : 0;
		UGameplayStatics::SetGamePaused(this, true);
	}
}

bool ATouchlineHUD::IsMenuOpen() const
{
	const ATouchlineHUD* Primary = PrimaryHUD();
	return Primary && Primary->Screen != EScreen::Match;
}

TConstArrayView<ATouchlineHUD::EOption> ATouchlineHUD::Options() const
{
	static constexpr EOption Main[] = { EOption::Cpu, EOption::Local, EOption::Length, EOption::Quit };
	static constexpr EOption PauseRows[] = { EOption::Resume, EOption::Rematch, EOption::MainMenu, EOption::Quit };
	static constexpr EOption Results[] = { EOption::Rematch, EOption::MainMenu, EOption::Quit };
	switch (Screen)
	{
	case EScreen::Main: return MakeArrayView(Main);
	case EScreen::Paused: return MakeArrayView(PauseRows);
	case EScreen::FullTime: return MakeArrayView(Results);
	default: return {};
	}
}

void ATouchlineHUD::ShowScreen(EScreen Next)
{
	if ((Screen == EScreen::Match) != (Next == EScreen::Match))
	{
		UGameplayStatics::SetGamePaused(this, Next != EScreen::Match);
	}
	Screen = Next;
	Selection = 0;
}

void ATouchlineHUD::StartMatch(ATouchlineGameMode& Game, bool bLocal, float Seconds)
{
	if (bLocal) Game.StartTwoPlayerLocalMatch(Seconds);
	else Game.StartCpuMatch(Difficulty, Seconds);

	RadarPlayers.Reset();
	for (TActorIterator<AFootballerCharacter> It(GetWorld()); It; ++It)
	{
		RadarPlayers.Add(*It);
	}
	LastStatus.Reset();
	ShowScreen(EScreen::Match);
}

void ATouchlineHUD::MenuMove(int32 Direction)
{
	ATouchlineHUD* Primary = PrimaryHUD();
	if (!Primary || !Direction) return;
	const int32 Count = Primary->Options().Num();
	if (Count > 0)
	{
		Primary->Selection = (Primary->Selection + (Direction > 0 ? 1 : -1) + Count) % Count;
	}
}

void ATouchlineHUD::MenuAdjust(int32 Direction)
{
	ATouchlineHUD* Primary = PrimaryHUD();
	if (!Primary || !Direction || Primary->Screen != EScreen::Main) return;
	const int32 Step = Direction > 0 ? 1 : -1;
	const EOption Row = Primary->Options()[Primary->Selection];
	if (Row == EOption::Cpu)
	{
		const int32 Index = (static_cast<int32>(Primary->Difficulty) + Step + 3) % 3;
		Primary->Difficulty = static_cast<ECpuDifficulty>(Index);
	}
	else if (Row == EOption::Length)
	{
		Primary->MatchMinutes = (Primary->MatchMinutes - 1 + Step + 15) % 15 + 1;
	}
}

void ATouchlineHUD::MenuConfirm()
{
	ATouchlineHUD* Primary = PrimaryHUD();
	auto* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!Primary || !Game || Primary->Screen == EScreen::Match) return;
	const EOption Row = Primary->Options()[Primary->Selection];
	switch (Row)
	{
	case EOption::Cpu:
	case EOption::Local:
		Primary->StartMatch(*Game, Row == EOption::Local, Primary->MatchMinutes * 60.f);
		break;
	case EOption::Length:
		Primary->MenuAdjust(1);
		break;
	case EOption::Resume:
		Primary->ShowScreen(EScreen::Match);
		break;
	case EOption::Rematch:
		Primary->Difficulty = Game->CpuDifficulty;
		Primary->StartMatch(*Game, Game->bSpawnSecondLocalPlayer, Game->MatchDurationSeconds);
		break;
	case EOption::MainMenu:
		Primary->ShowScreen(EScreen::Main);
		Primary->Selection = Game->bSpawnSecondLocalPlayer ? 1 : 0;
		break;
	case EOption::Quit:
		UKismetSystemLibrary::QuitGame(this, Primary->GetOwningPlayerController(), EQuitPreference::Quit, false);
		break;
	}
}

void ATouchlineHUD::TogglePause()
{
	ATouchlineHUD* Primary = PrimaryHUD();
	if (!Primary) return;
	if (Primary->Screen == EScreen::Match) Primary->ShowScreen(EScreen::Paused);
	else if (Primary->Screen == EScreen::Paused) Primary->ShowScreen(EScreen::Match);
}

void ATouchlineHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas || Canvas->ClipX <= 0.f || Canvas->ClipY <= 0.f || PrimaryHUD() != this) return;
	const auto* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!Game) return;

	if ((Screen == EScreen::Match || Screen == EScreen::Paused) && Game->Phase == EMatchPhase::Ended)
	{
		ShowScreen(EScreen::FullTime);
	}
	if (Screen == EScreen::Match) DrawMatch(*Game);
	else DrawMenu(*Game);
}

void ATouchlineHUD::DrawMatch(const ATouchlineGameMode& Game)
{
	using namespace TouchlineUI;
	const FOverlay UI(*this, *Canvas);
	const int32 Seconds = FMath::Max(0, FMath::CeilToInt(Game.RemainingClockSeconds));
	UI.Box(36, 30, 88, 44, Mint);
	UI.Label(FString::Printf(TEXT("%02d:%02d"), Seconds / 60, Seconds % 60), 80, 52, 22, Ink);
	UI.Score(Game, 124, 30);

	// Gameplay keeps the last save or tackle message until the next event.
	const double Now = GetWorld()->GetTimeSeconds();
	if (LastStatus != Game.StatusMessage)
	{
		LastStatus = Game.StatusMessage;
		StatusStart = Now;
	}
	const bool bPlaying = Game.Phase == EMatchPhase::Playing;
	if (!LastStatus.IsEmpty() && LastStatus != TEXT("PLAY") && (!bPlaying || Now - StatusStart < 2.2))
	{
		const bool bGoal = Game.Phase == EMatchPhase::Goal;
		const float X = UI.Width * 0.5f;
		UI.Box(X - 160, 30, 320, 44, bGoal ? Gold : Panel);
		UI.Box(X - 160, 74, 320, 3, bGoal ? White : Mint);
		UI.Label(LastStatus, X, 52, bGoal ? 24 : 18, bGoal ? Ink : White, 0.5f, 292);
	}

	UI.Radar(Game, RadarPlayers);
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const auto* PC = Cast<ATouchlinePlayerController>(It->Get());
		if (!PC || (PC->ControlledTeam == ETouchlineTeam::Sky && !Game.bSpawnSecondLocalPlayer)) continue;
		const auto* Player = Game.GetSelectedPlayer(PC->ControlledTeam);
		if (IsValid(Player) && !Player->bSentOff) UI.PlayerCard(*Player, PC);
	}
}

void ATouchlineHUD::DrawMenu(const ATouchlineGameMode& Game)
{
	using namespace TouchlineUI;
	const FOverlay UI(*this, *Canvas);
	const bool bMain = Screen == EScreen::Main;
	const bool bResults = Screen == EScreen::FullTime;
	const float X = UI.Width * 0.5f;
	const float H = bResults ? 608.f : 424.f;
	const float Y = (UI.Height - H) * 0.5f;
	UI.Box(0, 0, UI.Width, UI.Height, FLinearColor(0.002f, 0.006f, 0.015f, 0.66f));
	UI.Box(X - 270, Y + 8, 540, H, FLinearColor(0.f, 0.f, 0.f, 0.26f));
	UI.Box(X - 270, Y, 540, H, Panel);
	UI.Box(X - 270, Y, 270, 5, Coral);
	UI.Box(X, Y, 270, 5, Sky);

	if (bMain)
	{
		UI.Label(TEXT("11  v  11     /     EXHIBITION"), X, Y + 37, 15, Mint);
		UI.Label(TEXT("TOUCHLINE DUEL"), X, Y + 80, 46, White, 0.5f, 464);
		UI.Label(TEXT("CORAL FC"), X - 32, Y + 125, 18, Coral, 1);
		UI.Label(TEXT("VS"), X, Y + 125, 14, Muted);
		UI.Label(TEXT("SKY UNITED"), X + 32, Y + 125, 18, Sky, 0);
	}
	else
	{
		const TCHAR* Heading = TEXT("MATCH PAUSED");
		if (bResults)
		{
			Heading = Game.CoralScore == Game.SkyScore ? TEXT("FULL TIME   /   DRAW")
				: Game.CoralScore > Game.SkyScore ? TEXT("FULL TIME   /   CORAL FC WIN") : TEXT("FULL TIME   /   SKY UNITED WIN");
		}
		UI.Label(Heading, X, Y + 35, 26, Mint, 0.5f, 464);
		UI.Score(Game, X - 160, Y + 62);
		if (bResults)
		{
			UI.Stats(Game.Stats, X, Y + 132);
		}
		else
		{
			const int32 Seconds = FMath::Max(0, FMath::CeilToInt(Game.RemainingClockSeconds));
			const FString Opponent = Game.bSpawnSecondLocalPlayer
				? FString(TEXT("2 PLAYER LOCAL"))
				: FString::Printf(TEXT("CPU  /  %s"), DifficultyName(Game.CpuDifficulty));
			UI.Label(FString::Printf(TEXT("%s     /     %02d:%02d LEFT"), *Opponent, Seconds / 60, Seconds % 60),
				X, Y + 132, 16, Muted);
		}
	}

	const auto Rows = Options();
	for (int32 I = 0; I < Rows.Num(); ++I)
	{
		const bool bFocus = I == Selection;
		const float RowY = Y + (bResults ? 409.f : 160.f) + 53.f * I;
		const FLinearColor TextColor = bFocus ? Ink : White;
		UI.Box(X - 232, RowY, 464, 46, bFocus ? Mint : Track);
		FString Title;
		FString Value;
		switch (Rows[I])
		{
		case EOption::Cpu:
			Title = TEXT("PLAY VS CPU");
			Value = DifficultyName(Difficulty);
			break;
		case EOption::Local: Title = TEXT("2 PLAYER LOCAL"); break;
		case EOption::Length:
			Title = TEXT("MATCH LENGTH");
			Value = FString::Printf(TEXT("%d MIN"), MatchMinutes);
			break;
		case EOption::Resume: Title = TEXT("RESUME"); break;
		case EOption::Rematch: Title = TEXT("REMATCH"); break;
		case EOption::MainMenu: Title = TEXT("MAIN MENU"); break;
		case EOption::Quit: Title = TEXT("QUIT GAME"); break;
		}
		UI.Label(Title, X - 212, RowY + 23, 19, TextColor, 0, 260);
		if (!Value.IsEmpty())
		{
			UI.Label(Value, X + 145, RowY + 23, 18, TextColor, 0.5f, 108);
			UI.Label(TEXT("<"), X + 78, RowY + 23, 20, TextColor);
			UI.Label(TEXT(">"), X + 212, RowY + 23, 20, TextColor);
		}
		else if (bFocus)
		{
			UI.Label(TEXT(">"), X + 212, RowY + 23, 20, TextColor);
		}
	}
	UI.Label(bMain ? TEXT("UP / DOWN   Move       LEFT / RIGHT   Adjust       CONFIRM   Select")
		: TEXT("UP / DOWN   Move       CONFIRM   Select"), X, Y + H - 28, 14, Muted, 0.5f, 464);
}
