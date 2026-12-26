// Slide tackles by a person: run in from behind, the side or the front, press the button, see what the referee thinks.
#include "TouchlineProbe.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"
#include "Dom/JsonObject.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "InputActionValue.h"

namespace
{
	constexpr int32 Trials = 40;
	constexpr float TrialSeconds = 2.4f;
	struct FTackleKind
	{
		const TCHAR* Name;
		float Angle;		// where the tackler comes from, degrees off the way the carrier runs: 180 is from behind
		float Distance;
		bool bAtBall;		// aimed at the ball, otherwise at the man
	};
	constexpr FTackleKind Kinds[] = {
		{ TEXT("behind_at_the_man"), 180.f, 230.f, false }, { TEXT("side_at_the_ball"), 48.f, 520.f, true },
		{ TEXT("side_at_the_man"), 58.f, 460.f, false }, { TEXT("front_at_the_ball"), 20.f, 420.f, true },
		{ TEXT("front_at_the_man"), 12.f, 460.f, false }
	};
}

void UTouchlineProbeSubsystem::BeginTackle()
{
	const FTackleKind& Kind = Kinds[TackleIndex / Trials];
	AFootballerCharacter* Tackler = Game->GetPlayers()[4];
	AFootballerCharacter* Carrier = Game->GetPlayers()[20];
	Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
	Isolate(Tackler, Carrier);
	// The computer's man runs with the ball at Coral's goal, in midfield, so that no chance is denied.
	const FVector Ahead(-1.f, 0.f, 0.f);
	const FVector Start(1500.f, 300.f * ((TackleIndex % 5) - 2), 0.f);
	const FVector From = Start + Ahead.RotateAngleAxis(Kind.Angle, FVector::UpVector) * (Kind.Distance + 6.f * (TackleIndex % 7));
	Carrier->ResetForRestart(Start, Ahead);
	Tackler->ResetForRestart(From, (Start - From).GetSafeNormal());
	Game->ProbeSetup(Carrier, Start + Ahead * 60.f);
	Game->SetSelectedPlayer(ETouchlineTeam::Coral, Tackler);
	TackleTime = 0.f;
	TackleBefore = EventCounts;
	TackleFrom = FVector::ZeroVector;
	TackleSlid = -1.f;
	bTackleFell = false;
}

void UTouchlineProbeSubsystem::TickTackles(float Dt)
{
	if (TackleIndex < 0)
	{
		TackleIndex = 0;
		BeginTackle();
		return;
	}
	const FTackleKind& Kind = Kinds[TackleIndex / Trials];
	AFootballerCharacter* Tackler = Game->GetPlayers()[4];
	const AFootballerCharacter* Carrier = Game->GetPlayers()[20];
	// Run to cut him off, not to where he was.
	const float Lead = FMath::Clamp(FVector::Dist2D(Tackler->GetActorLocation(), Carrier->GetActorLocation()) / 900.f, 0.12f, 0.6f);
	const FVector2D Way((Kind.bAtBall ? Ball->LocationIn(Lead) : Carrier->GetActorLocation() + Carrier->GetVelocity() * Lead) - Tackler->GetActorLocation());
	if (auto* Input = Controller->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
	{
		const FVector2D Stick = Way.GetSafeNormal();
		Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(FVector2D(Stick.X, -Stick.Y)), {}, {});
		Input->InjectInputForAction(Controller->SprintAction, FInputActionValue(true), {}, {});
		if (Way.Size() < 210.0 && TackleTime > 0.15f && TackleTime < 1.2f) Input->InjectInputForAction(Controller->SlideOrFeintAction, FInputActionValue(true), {}, {});
	}
	if (Tackler->CurrentMotion == EFootballerMotion::SlideTackle)
	{
		if (TackleFrom.IsZero()) TackleFrom = Tackler->GetActorLocation();
		TackleSlid = FMath::Max(TackleSlid, static_cast<float>(FVector::Dist2D(TackleFrom, Tackler->GetActorLocation())));
	}
	bTackleFell |= Carrier->CurrentMotion == EFootballerMotion::Fall;

	TackleTime += Dt;
	if (TackleTime < TrialSeconds) return;

	auto Happened = [this](const TCHAR* Part)
	{
		for (const TPair<FString, int32>& Pair : EventCounts)
		{
			if (Pair.Key.Contains(Part) && Pair.Value > TackleBefore.FindRef(Pair.Key)) return true;
		}
		return false;
	};
	TMap<FString, float>& Sum = TackleSums.FindOrAdd(Kind.Name);
	const bool bRed = Happened(TEXT("Whistle: RED"));
	const bool bYellow = Happened(TEXT("Whistle: YELLOW"));
	Sum.FindOrAdd(TEXT("slid")) += TackleSlid > 0.f;
	Sum.FindOrAdd(TEXT("slide_m")) += FMath::Max(0.f, TackleSlid) / 100.f;
	Sum.FindOrAdd(TEXT("ball_won")) += Happened(TEXT("SLIDE TACKLE"));
	Sum.FindOrAdd(TEXT("foul")) += bRed || bYellow || Happened(TEXT("Whistle: FOUL")) || Happened(TEXT("Whistle: PENALTY"));
	Sum.FindOrAdd(TEXT("yellow")) += bYellow;
	Sum.FindOrAdd(TEXT("red")) += bRed;
	Sum.FindOrAdd(TEXT("man_down")) += bTackleFell;
	if (++TackleIndex < Trials * UE_ARRAY_COUNT(Kinds))
	{
		BeginTackle();
		return;
	}
	for (const TPair<FString, TMap<FString, float>>& Row : TackleSums)
	{
		const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		for (const TPair<FString, float>& Pair : Row.Value) Out->SetNumberField(Pair.Key, FMath::RoundToDouble(Pair.Value / Trials * 100.0) / 100.0);
		Report->SetObjectField(Row.Key, Out);
	}
	Finish();
}
