// Graphics over the match: score, clock, events, players, radar.
#include "TouchlineHUD.h"

#include "BroadcastCameraActor.h"
#include "Engine/Canvas.h"
#include "Engine/World.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "HudPainter.h"
#include "TouchlineControls.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"
#include "TouchlineProbe.h"

using namespace HudColor;

namespace
{
	const FLinearColor& TeamColor(ETouchlineTeam Team) { return Team == ETouchlineTeam::Coral ? Coral : Sky; }
	const TCHAR* TeamName(ETouchlineTeam Team) { return Team == ETouchlineTeam::Coral ? TEXT("CORAL FC") : TEXT("SKY UNITED"); }
	const TCHAR* TeamShort(ETouchlineTeam Team) { return Team == ETouchlineTeam::Coral ? TEXT("COR") : TEXT("SKY"); }

	/** 0 to 1 while something comes in, 1 while it stays, back to 0 as it leaves. */
	float InAndOut(float Age, float Hold, float Move = 0.35f)
	{
		const float T = FMath::Clamp(FMath::Min(Age, Hold - Age) / Move, 0.f, 1.f);
		return 1.f - FMath::Cube(1.f - T);
	}

	/** What the stadium screen would say about this status, or nothing if it is only commentary. */
	FString NoticeFor(const FString& Status)
	{
		static const TCHAR* const Notices[][2] = {
			{ TEXT("OFFSIDE"), TEXT("OFFSIDE") }, { TEXT("PENALTY"), TEXT("PENALTY") }, { TEXT("CARD"), TEXT("FREE KICK") },
			{ TEXT("FREE KICK"), TEXT("FREE KICK") }, { TEXT("CORNER"), TEXT("CORNER") }, { TEXT("THROW"), TEXT("THROW-IN") },
			{ TEXT("GOAL KICK"), TEXT("GOAL KICK") }, { TEXT("HALF TIME"), TEXT("HALF TIME") }, { TEXT("KICKOFF"), TEXT("KICK-OFF") }
		};
		for (const auto& Notice : Notices)
		{
			if (Status.Contains(Notice[0])) return Notice[1];
		}
		return FString();
	}
}

ATouchlineHUD* ATouchlineHUD::PrimaryHUD() const
{
	// The second player's controller has a HUD of its own; both use the first one.
	const APlayerController* First = GetWorld()->GetFirstPlayerController();
	return First ? Cast<ATouchlineHUD>(First->GetHUD()) : nullptr;
}

void ATouchlineHUD::BeginPlay()
{
	Super::BeginPlay();
	if (UTouchlineProbeSubsystem::IsProbeRun())
	{
		Screen = EScreen::Match; // measurement runs start straight into play
	}
	else
	{
		const UTouchlineControls& Saved = UTouchlineControls::Get();
		Difficulty = Saved.Difficulty;
		MatchMinutes = FMath::Clamp(Saved.MatchMinutes, 1, MaxMinutes);
	}
}

void ATouchlineHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas || Canvas->ClipX <= 0.f || Canvas->ClipY <= 0.f || PrimaryHUD() != this) return;
	auto* Game = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	if (!Game || !Game->GetBall() || !Game->GetBroadcastCamera()) return;

	const FHudPainter Paint(*Canvas);
	const float DeltaTime = FMath::Min(0.1f, static_cast<float>(FApp::GetDeltaTime()));
	if ((Screen == EScreen::Title || Screen == EScreen::Setup) && (!bShowcaseRunning || Game->Phase == EMatchPhase::Ended))
	{
		StartShowcase(*Game);
	}
	if ((Screen == EScreen::Match || Screen == EScreen::Paused) && Game->Phase == EMatchPhase::Ended)
	{
		ShowScreen(EScreen::FullTime);
	}

	if (Screen == EScreen::Match) DrawMatch(Paint, *Game, DeltaTime);
	else
	{
		ReadDevices(Paint);
		DrawMenu(Paint, *Game);
	}
}

// ---------------------------------------------------------------------------------------------
// What has happened
// ---------------------------------------------------------------------------------------------

void ATouchlineHUD::ForgetMatch()
{
	LastStatus.Reset();
	Notice.Reset();
	NoticeAge = BannerAge = 100.f;
	Banner = EBanner::None;
	GoalsShown = 0;
	CardsSeen.Reset();
	PlateAlpha[0] = PlateAlpha[1] = 0.f;
}

void ATouchlineHUD::ShowBanner(EBanner Kind, const AFootballerCharacter* Player, ETouchlineTeam Team, int32 Minute)
{
	Banner = Kind;
	BannerAge = 0.f;
	BannerTeam = Team;
	BannerName = Player ? Player->Attributes.Surname.ToString() : FString(TeamName(Team));
	BannerDetail = FString::Printf(TEXT("%d'"), Minute);
}

void ATouchlineHUD::ReadEvents(const ATouchlineGameMode& Game, float DeltaTime)
{
	NoticeAge += DeltaTime;
	BannerAge += DeltaTime;

	if (LastStatus != Game.StatusMessage)
	{
		LastStatus = Game.StatusMessage;
		if (const FString Text = NoticeFor(LastStatus); !Text.IsEmpty())
		{
			Notice = Text;
			NoticeAge = 0.f;
			NoticeTeam = -1;
		}
	}
	if (const AFootballerCharacter* Taker = Game.GetBall()->OwnerPlayer; Taker && NoticeTeam < 0)
	{
		NoticeTeam = TouchlinePitch::TeamIndex(Taker->Team);
	}

	for (const AFootballerCharacter* Player : Game.GetPlayers())
	{
		const int32 Cards = Player->bSentOff ? 10 : Player->YellowCards;
		int32& Seen = CardsSeen.FindOrAdd(Player);
		if (Cards > Seen) ShowBanner(Player->bSentOff ? EBanner::Red : EBanner::Yellow, Player, Player->Team, Game.GetMatchMinute());
		Seen = Cards;
	}

	const TArray<FGoalRecord>& Goals = Game.GetBroadcastCamera()->Director.GetGoals();
	if (Goals.Num() > GoalsShown)
	{
		const FGoalRecord& Goal = Goals.Last();
		ShowBanner(Goal.bOwnGoal ? EBanner::OwnGoal : EBanner::Goal, Goal.Scorer.Get(), Goal.Team, Goal.Minute);
	}
	GoalsShown = Goals.Num();
}

// ---------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------

void ATouchlineHUD::DrawMatch(const FHudPainter& Paint, const ATouchlineGameMode& Game, float DeltaTime)
{
	const FMatchDirector& Director = Game.GetBroadcastCamera()->Director;
	ReadEvents(Game, DeltaTime);

	if (Game.GetBroadcastCamera()->IsShowingPenalty())
	{
		if (Game.IsPenaltyInPicture()) DrawPenalty(Paint, Game);
	}
	else if (Director.IsLive())
	{
		for (const ETouchlineTeam Team : { ETouchlineTeam::Coral, ETouchlineTeam::Sky })
		{
			const int32 Index = TouchlinePitch::TeamIndex(Team);
			if (const AFootballerCharacter* Player = PlayerOnPlate(Game, Team))
			{
				PlateOf[Index] = Player;
				PlateAlpha[Index] = FMath::Min(1.f, PlateAlpha[Index] + DeltaTime * 6.f);
			}
			else PlateAlpha[Index] = FMath::Max(0.f, PlateAlpha[Index] - DeltaTime * 1.5f);
			if (PlateOf[Index].IsValid()) DrawPlate(Paint, *PlateOf[Index], PlateAlpha[Index]);

			if (const ATouchlinePlayerController* Human = FindHuman(Game, Team)) DrawAim(Paint, Game, *Human);
		}
		if (Game.GetBroadcastCamera()->CameraMode != ECameraViewMode::FullPitch)
		{
			DrawPointer(Paint, Game.GetBall()->GetActorLocation(), White, TEXT("BALL"));
		}
		DrawRadar(Paint, Game);
	}
	if (Director.IsOpening())
	{
		const float Show = FMath::Min(1.f, NoticeAge / 0.5f);
		const float X = Paint.Width * 0.5f, Y = Paint.Bottom - 120.f;
		Paint.Bar(X - 430.f * Show, Y, 860.f * Show, 84.f, Ink, 14.f);
		Paint.Bar(X - 430.f * Show, Y, 12.f, 84.f, Coral, 14.f);
		Paint.Bar(X + 418.f * Show, Y, 12.f, 84.f, Sky, 14.f);
		Paint.Text(TEXT("CORAL FC"), X - 40.f, Y + 42.f, 46.f, Fade(White, Show), 1.f, EHudFace::Condensed);
		Paint.Text(TEXT("V"), X + 5.f, Y + 42.f, 26.f, Fade(Muted, Show), 0.5f, EHudFace::Condensed);
		Paint.Text(TEXT("SKY UNITED"), X + 50.f, Y + 42.f, 46.f, Fade(White, Show), 0.f, EHudFace::Condensed);
	}
	else DrawScore(Paint, Game);

	if (Director.IsReplay())
	{
		Paint.Bar(Paint.Right - 158.f, Paint.Top, 150.f, 46.f, Ink, 8.f);
		Paint.Disc(FVector2D(Paint.Right - 132.f, Paint.Top + 23.f), 6.f, RedCard);
		Paint.Text(TEXT("REPLAY"), Paint.Right - 114.f, Paint.Top + 23.f, 24.f, White, 0.f, EHudFace::Condensed);
	}
	if (const ATouchlinePlayerController* Human = !Director.IsLive() ? FindHuman(Game, ETouchlineTeam::Coral) : nullptr)
	{
		const FString Skip = FString::Printf(TEXT("PRESS %s TO SKIP"), *UTouchlineControls::Get().Hint(ETouchlineBind::Pass, Human->UsingPad()).ToUpper());
		Paint.Text(Skip, Paint.Right, Paint.Bottom - 8.f, 18.f, Fade(White, 0.7f), 1.f);
	}
	DrawBanner(Paint, Director.IsShowingCard());
	DrawWipe(Paint, Director.GetWipe());
}

void ATouchlineHUD::DrawScore(const FHudPainter& Paint, const ATouchlineGameMode& Game) const
{
	const float X = Paint.Left, Y = Paint.Top, H = 46.f, Middle = Y + H * 0.5f;
	constexpr float ClockW = 98.f, TeamW = 84.f, ScoreW = 104.f;

	Paint.Bar(X, Y, ClockW + TeamW * 2.f + ScoreW, H, Ink);
	const int32 Seconds = FMath::FloorToInt(Game.GetMatchClockSeconds());
	Paint.Text(FString::Printf(TEXT("%02d:%02d"), Seconds / 60, Seconds % 60), X + ClockW * 0.5f, Middle, 27.f, White, 0.5f, EHudFace::Condensed);

	auto Side = [&](ETouchlineTeam Team, float At)
	{
		Paint.Bar(At, Y, 6.f, H, TeamColor(Team));
		Paint.Text(TeamShort(Team), At + 6.f + (TeamW - 6.f) * 0.5f, Middle, 27.f, White, 0.5f, EHudFace::Condensed);
		int32 Off = 0;
		for (const AFootballerCharacter* Player : Game.GetPlayers())
		{
			if (Player->Team == Team && Player->bSentOff) Paint.Bar(At + 12.f + 10.f * Off++, Y + H - 7.f, 7.f, 4.f, RedCard);
		}
	};
	Side(ETouchlineTeam::Coral, X + ClockW);
	const float ScoreX = X + ClockW + TeamW;
	Paint.Bar(ScoreX, Y, ScoreW, H, White);
	Paint.Text(FString::FromInt(Game.CoralScore), ScoreX + ScoreW * 0.27f, Middle, 34.f, InkSolid, 0.5f, EHudFace::Condensed);
	Paint.Text(FString::FromInt(Game.SkyScore), ScoreX + ScoreW * 0.73f, Middle, 34.f, InkSolid, 0.5f, EHudFace::Condensed);
	Paint.Bar(ScoreX + ScoreW * 0.5f - 7.f, Middle - 1.5f, 14.f, 3.f, Fade(InkSolid, 0.5f));
	Side(ETouchlineTeam::Sky, ScoreX + ScoreW);

	// The restart being taken slides out from under it.
	if (const float Show = InAndOut(NoticeAge, 3.2f); Show > 0.f && !Notice.IsEmpty() && Game.GetBroadcastCamera()->Director.IsLive())
	{
		const float W = Paint.Measure(Notice, 22.f, EHudFace::Condensed) + 44.f;
		const float Top = Y + H + 6.f;
		Paint.Bar(X, Top, W * Show, 34.f, Ink);
		Paint.Bar(X, Top, 6.f * Show, 34.f, NoticeTeam < 0 ? White : TeamColor(NoticeTeam == 0 ? ETouchlineTeam::Coral : ETouchlineTeam::Sky));
		Paint.Text(Notice, X + 24.f, Top + 17.f, 22.f, Fade(White, FMath::Max(0.f, Show * 2.f - 1.f)), 0.f, EHudFace::Condensed);
	}
}

void ATouchlineHUD::DrawBanner(const FHudPainter& Paint, bool bCardLow) const
{
	const bool bGoal = Banner == EBanner::Goal || Banner == EBanner::OwnGoal;
	const float Show = InAndOut(BannerAge, bGoal ? 4.6f : 3.6f, 0.45f);
	if (Banner == EBanner::None || Show <= 0.f) return;

	const float Words = Fade(White, FMath::Clamp(Show * 3.f - 2.f, 0.f, 1.f)).A;
	const float H = bGoal ? 92.f : 66.f;
	const float Y = Paint.Bottom - H - (bGoal || bCardLow ? 0.f : 180.f); // the radar is off for a goal or a card
	const float NameSize = bGoal ? 56.f : 38.f;
	const float NameW = Paint.Measure(BannerName, NameSize, EHudFace::Condensed);
	const FString Head = Banner == EBanner::Goal ? TEXT("GOAL") : Banner == EBanner::OwnGoal ? TEXT("OWN GOAL") : FString();
	const float HeadW = bGoal ? Paint.Measure(Head, 56.f, EHudFace::Condensed) + 64.f : 66.f;
	const float W = HeadW + 32.f + NameW + 40.f + 76.f;
	const float X = Paint.Width * 0.5f - W * 0.5f;

	Paint.Bar(X, Y, W * Show, H, Ink, 14.f);
	Paint.Bar(X, Y, HeadW * FMath::Min(1.f, Show * 1.6f), H, bGoal ? TeamColor(BannerTeam) : Hex(0x1A2436), 14.f);
	if (bGoal) Paint.Text(Head, X + HeadW * 0.5f + 7.f, Y + H * 0.5f, 56.f, Fade(White, Words), 0.5f, EHudFace::Condensed);
	else Paint.Bar(X + HeadW * 0.5f - 7.f, Y + 14.f, 26.f * FMath::Min(1.f, Show * 1.6f), H - 28.f, Banner == EBanner::Red ? RedCard : YellowCard, 5.f);
	Paint.Text(BannerName, X + HeadW + 34.f, Y + H * 0.5f, NameSize, Fade(White, Words), 0.f, EHudFace::Condensed);
	Paint.Text(BannerDetail, X + W - 22.f, Y + H * 0.5f, NameSize * 0.68f, Fade(Accent, Words), 1.f, EHudFace::Condensed);
}

const ATouchlinePlayerController* ATouchlineHUD::FindHuman(const ATouchlineGameMode& Game, ETouchlineTeam Team) const
{
	if (Game.IsBotTeam(Team)) return nullptr;
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		const auto* PC = Cast<ATouchlinePlayerController>(It->Get());
		if (PC && PC->ControlledTeam == Team) return PC;
	}
	return nullptr;
}

const AFootballerCharacter* ATouchlineHUD::PlayerOnPlate(const ATouchlineGameMode& Game, ETouchlineTeam Team) const
{
	const AFootballerCharacter* Player = Game.IsBotTeam(Team) ? Game.GetBall()->OwnerPlayer.Get() : Game.GetSelectedPlayer(Team);
	return Player && Player->Team == Team && !Player->bSentOff ? Player : nullptr;
}

namespace
{
	FString DiveHint(bool bPad)
	{
		const UTouchlineControls& Profile = UTouchlineControls::Get();
		if (bPad) return Profile.bSwapSticks ? TEXT("RIGHT STICK: DIVE LEFT OR RIGHT") : TEXT("LEFT STICK: DIVE LEFT OR RIGHT");
		return FString::Printf(TEXT("DIVE LEFT: %s  ·  DIVE RIGHT: %s"), *Profile.Hint(ETouchlineBind::Left, false).ToUpper(), *Profile.Hint(ETouchlineBind::Right, false).ToUpper());
	}
}

void ATouchlineHUD::DrawPenalty(const FHudPainter& Paint, const ATouchlineGameMode& Game) const
{
	const ETouchlineTeam Taking = Game.GetPenalty()->Team;
	const ETouchlineTeam Saving = Taking == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
	const ATouchlinePlayerController* Shooter = FindHuman(Game, Taking);
	const ATouchlinePlayerController* Keeper = FindHuman(Game, Saving);
	const bool bAiming = Shooter && Game.IsPenaltyAimed(Taking);

	// With both on one screen the aim would give it away.
	if (FVector2D At; bAiming && !Keeper && OnPicture(Paint, Game.GetPenalty()->Target, At))
	{
		Paint.Ring(At, 25.f, 10.f, Fade(InkSolid, 0.8f));
		Paint.Ring(At, 25.f, 5.f, Accent);
		Paint.Disc(At, 7.f, InkSolid);
		Paint.Disc(At, 5.f, Accent);
	}

	const float X = Paint.Width * 0.5f;
	if (bAiming && Shooter->bIsChargingKick)
	{
		constexpr float W = 340.f, H = 16.f;
		const float Power = FMath::Clamp(Shooter->CurrentChargePower, 0.f, 1.f);
		const float Y = Paint.Bottom - 104.f;
		Paint.Rounded(X - W * 0.5f - 5.f, Y - 5.f, W + 10.f, H + 10.f, 11.f, InkSolid);
		Paint.Rounded(X - W * 0.5f, Y, W, H, 8.f, Track);
		Paint.Rounded(X - W * 0.5f, Y, FMath::Max(H, W * Power), H, 8.f, Power < 0.85f ? Accent : RedCard);
		Paint.Bar(X - W * 0.5f + W * 0.85f, Y - 3.f, 3.f, H + 6.f, White);	// beyond this it gets wild
	}

	auto Hint = [&](ETouchlineTeam Team, const FString& Words, float Y)
	{
		const float W = Paint.Measure(Words, 24.f, EHudFace::Condensed) + 56.f;
		Paint.Bar(X - W * 0.5f, Y, W, 42.f, Ink, 8.f);
		Paint.Bar(X - W * 0.5f, Y, 7.f, 42.f, TeamColor(Team), 8.f);
		Paint.Text(Words, X + 4.f, Y + 21.f, 24.f, White, 0.5f, EHudFace::Condensed);
	};
	if (Game.Phase != EMatchPhase::Penalty) return;
	if (Shooter) Hint(Taking, FString::Printf(TEXT("MOVE TO AIM  ·  HOLD %s FOR POWER"), *UTouchlineControls::Get().Hint(ETouchlineBind::Shoot, Shooter->UsingPad()).ToUpper()), Paint.Bottom - 50.f);
	if (Keeper) Hint(Saving, DiveHint(Keeper->UsingPad()), Paint.Bottom - (Shooter ? 98.f + (bAiming && Shooter->bIsChargingKick ? 66.f : 0.f) : 50.f));
}

void ATouchlineHUD::DrawPlate(const FHudPainter& Paint, const AFootballerCharacter& Player, float Alpha) const
{
	if (Alpha <= 0.f) return;
	const bool bLeft = Player.Team == ETouchlineTeam::Coral;
	constexpr float W = 292.f, H = 54.f, NumberW = 54.f;
	const float X = bLeft ? Paint.Left : Paint.Right - W;
	const float Y = Paint.Bottom - H;
	const float NumberX = bLeft ? X : X + W - NumberW;
	const float NameX = bLeft ? X + NumberW + 16.f : X + W - NumberW - 16.f;

	Paint.Bar(X, Y, W, H, Fade(Ink, Alpha * 0.92f));
	Paint.Bar(NumberX, Y, NumberW, H, Fade(TeamColor(Player.Team), Alpha));
	Paint.Text(FString::FromInt(Player.Attributes.SquadNumber), NumberX + NumberW * 0.5f, Y + H * 0.5f, 32.f, Fade(White, Alpha), 0.5f, EHudFace::Condensed);
	Paint.Text(Player.Attributes.Surname.ToString(), NameX, Y + 21.f, 28.f, Fade(White, Alpha), bLeft ? 0.f : 1.f, EHudFace::Condensed);

	const float Energy = FMath::Clamp(Player.Stamina, 0.f, 1.f);
	const float BarW = W - NumberW - 32.f;
	const float BarX = bLeft ? NameX : X + 16.f;
	const FLinearColor& Tint = Player.bExhausted || Energy < 0.2f ? RedCard : Energy < 0.45f ? Warning : Accent;
	Paint.Bar(BarX, Y + 41.f, BarW, 4.f, Fade(Track, Alpha));
	Paint.Bar(bLeft ? BarX : BarX + BarW * (1.f - Energy), Y + 41.f, BarW * Energy, 4.f, Fade(Tint, Alpha));
	if (Player.YellowCards > 0) Paint.Bar(bLeft ? X + W - 26.f : X + 14.f, Y + 12.f, 11.f, 16.f, Fade(YellowCard, Alpha));
}

void ATouchlineHUD::DrawRadar(const FHudPainter& Paint, const ATouchlineGameMode& Game) const
{
	constexpr float W = 238.f, H = W * TouchlinePitch::WidthCm / TouchlinePitch::LengthCm, Units = W / TouchlinePitch::LengthCm;
	const FVector2D Centre(Paint.Width * 0.5f, Paint.Bottom - H * 0.5f);
	const FLinearColor Mark = Fade(White, 0.3f);
	auto Spot = [&](double Xcm, double Ycm) { return Centre + FVector2D(Xcm, Ycm) * Units; };

	Paint.Rounded(Centre.X - W * 0.5f - 8.f, Centre.Y - H * 0.5f - 8.f, W + 16.f, H + 16.f, 6.f, Hex(0x0A101C, 0.42f));
	const float L = TouchlinePitch::HalfLengthCm, D = TouchlinePitch::HalfWidthCm;
	Paint.Line(Spot(-L, -D), Spot(L, -D), 1.4f, Mark);
	Paint.Line(Spot(L, -D), Spot(L, D), 1.4f, Mark);
	Paint.Line(Spot(L, D), Spot(-L, D), 1.4f, Mark);
	Paint.Line(Spot(-L, D), Spot(-L, -D), 1.4f, Mark);
	Paint.Line(Spot(0.f, -D), Spot(0.f, D), 1.4f, Mark);
	Paint.Ring(Centre, 915.f * Units, 1.4f, Mark);
	for (const float Side : { -1.f, 1.f })
	{
		const float Front = Side * (L - TouchlinePitch::BoxDepthCm), Half = TouchlinePitch::BoxHalfWidthCm;
		Paint.Line(Spot(Side * L, -Half), Spot(Front, -Half), 1.4f, Mark);
		Paint.Line(Spot(Front, -Half), Spot(Front, Half), 1.4f, Mark);
		Paint.Line(Spot(Front, Half), Spot(Side * L, Half), 1.4f, Mark);
	}

	auto At = [&](const FVector& World)
	{
		return Spot(FMath::Clamp(World.X, -L - 100.0, L + 100.0), FMath::Clamp(World.Y, -D - 100.0, D + 100.0));
	};
	for (const AFootballerCharacter* Player : Game.GetPlayers())
	{
		if (Player->bSentOff) continue;
		const FVector2D P = At(Player->GetActorLocation());
		if (Game.IsHumanControlled(Player)) Paint.Disc(P, 7.f, White);
		Paint.Disc(P, 4.6f, TeamColor(Player->Team));
	}
	const FVector2D P = At(Game.GetBall()->GetActorLocation());
	Paint.Disc(P, 4.6f, InkSolid);
	Paint.Disc(P, 3.3f, White);
}

bool ATouchlineHUD::OnPicture(const FHudPainter& Paint, const FVector& World, FVector2D& Out) const
{
	const FVector Point = Canvas->Project(World, false);
	Out = Paint.FromPixels(FVector2D(Point.X, Point.Y));
	return Point.Z > 0.f;
}

void ATouchlineHUD::DrawAim(const FHudPainter& Paint, const ATouchlineGameMode& Game, const ATouchlinePlayerController& Human) const
{
	AFootballerCharacter* Player = Game.GetSelectedPlayer(Human.ControlledTeam);
	if (!Player || Player->bSentOff) return;
	const FVector Body = Player->GetActorLocation();
	if (Game.GetBroadcastCamera()->CameraMode != ECameraViewMode::FullPitch)
	{
		DrawPointer(Paint, Body, TeamColor(Player->Team), FString::FromInt(Player->Attributes.SquadNumber));
	}
	if (!Human.bIsChargingKick) return;

	// Power over the kicker's head, where the player is already looking.
	const float Power = FMath::Clamp(Human.CurrentChargePower, 0.f, 1.f);
	if (FVector2D Head; OnPicture(Paint, Body + FVector(0.f, 0.f, 124.f), Head))
	{
		constexpr float W = 132.f, H = 13.f;
		const float X = Head.X - W * 0.5f, Y = Head.Y - 40.f; // clear of the arrow
		const FLinearColor Tint = Power < 0.6f ? FMath::Lerp(Accent, Warning, Power / 0.6f) : FMath::Lerp(Warning, RedCard, (Power - 0.6f) / 0.4f);
		Paint.Rounded(X - 4.f, Y - 4.f, W + 8.f, H + 8.f, 9.f, InkSolid);
		Paint.Rounded(X, Y, W, H, 6.f, Track);
		Paint.Rounded(X, Y, FMath::Max(H, W * Power), H, 6.f, Tint);
	}

	if (Human.ChargingKickKind == EKickKind::Shoot || Game.GetBall()->OwnerPlayer != Player) return;
	TArray<AFootballerCharacter*> Everyone;
	for (AFootballerCharacter* P : Game.GetPlayers()) Everyone.Add(P);
	const AFootballerCharacter* Receiver = Player->FindReceiver(Human.ChargingKickKind, Human.GetWorldAimDirection(), Power, Game.GetBall(), Everyone);
	if (!Receiver) return;
	const FVector Feet = Receiver->GetActorLocation() - FVector(0.f, 0.f, 88.f);
	FVector2D Last = FVector2D::ZeroVector;
	bool bLast = false;
	for (int32 I = 0; I <= 28; ++I)
	{
		const float Angle = UE_TWO_PI * I / 28.f;
		FVector2D Next;
		const bool bNext = OnPicture(Paint, Feet + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.f) * 62.f, Next);
		if (bLast && bNext) Paint.Line(Last, Next, 2.6f, Fade(White, 0.85f));
		Last = Next;
		bLast = bNext;
	}
}

void ATouchlineHUD::DrawPointer(const FHudPainter& Paint, const FVector& World, const FLinearColor& Colour, const FString& Label) const
{
	FVector2D At;
	const bool bAhead = OnPicture(Paint, World, At);
	constexpr float Edge = 46.f;
	if (bAhead && At.X > 0.f && At.X < Paint.Width && At.Y > 0.f && At.Y < Paint.Height) return;

	const FVector2D Middle(Paint.Width * 0.5f, Paint.Height * 0.5f);
	FVector2D Way = (At - Middle) * (bAhead ? 1.0 : -1.0);
	Way *= FMath::Min((Middle.X - Edge) / FMath::Max(1.0, FMath::Abs(Way.X)), (Middle.Y - Edge) / FMath::Max(1.0, FMath::Abs(Way.Y)));
	const FVector2D Spot = Middle + Way;
	const FVector2D Out = Way.GetSafeNormal(), Side(Out.Y, -Out.X);
	Paint.Shape({ Spot + Out * 40.0, Spot + Out * 20.0 - Side * 15.0, Spot + Out * 20.0 + Side * 15.0 }, Colour);
	Paint.Disc(Spot, 21.f, Colour);
	Paint.Disc(Spot, 18.f, InkSolid);
	Paint.Text(Label, Spot.X, Spot.Y, Label.Len() > 2 ? 14.f : 22.f, White, 0.5f, EHudFace::Condensed);
}

void ATouchlineHUD::DrawWipe(const FHudPainter& Paint, float Progress) const
{
	if (Progress < 0.f) return;
	// A slanted sheet crosses the picture, its front and back edges in the teams' colours.
	const float Slant = 260.f, W = Paint.Width + Slant * 2.f;
	const float X = FMath::Lerp(-W - Slant * 2.f, Paint.Width + Slant * 2.f, Progress);
	Paint.Bar(X - 90.f, 0.f, W + 180.f, Paint.Height, InkSolid, Slant);
	Paint.Bar(X - 130.f, 0.f, 60.f, Paint.Height, Coral, Slant);
	Paint.Bar(X + W + 70.f, 0.f, 60.f, Paint.Height, Sky, Slant);
	Paint.Text(TEXT("TOUCHLINE DUEL"), X + W * 0.5f + Slant * 0.5f, Paint.Height * 0.5f, 110.f, White, 0.5f, EHudFace::Condensed);
}
