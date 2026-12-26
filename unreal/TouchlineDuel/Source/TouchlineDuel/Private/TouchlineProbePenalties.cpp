// Penalties: taken and faced by the computer and by a person, at both ends.
#include "TouchlineProbe.h"
#include "BroadcastCameraActor.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"
#include "Dom/JsonObject.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "HAL/IConsoleManager.h"
#include "InputActionValue.h"

namespace
{
	TAutoConsoleVariable<FString> CVarCases(TEXT("td.Probe.Cases"), TEXT(""), TEXT("Penalties probe: only the cases with this in their name, so that several can run side by side."));

	enum class EPush : uint8 { Always, FromRunUp, FromStrike };
	struct FPenaltyCase
	{
		const TCHAR* Name;
		int32 Count;
		bool bShoots;		// the person takes it, otherwise faces it
		bool bPerson;		// or the computer does both
		FVector2D Stick;	// in the picture, up is positive
		float Hold;			// of the stick, s
		EPush Push = EPush::Always;
		float After = 0.f;	// s from there to the push
		bool bButton = false;	// pressed for a moment as the run-up begins
		bool bOtherWayFirst = false;
	};
	const FPenaltyCase Cases[] = {
		{ TEXT("computers"), 40, false, false, FVector2D(0.0, 0.0), 0.f },
		{ TEXT("person_low_left"), 6, true, true, FVector2D(-1.0, -0.8), 0.45f },
		{ TEXT("person_high_right"), 6, true, true, FVector2D(1.0, 0.8), 0.45f },
		{ TEXT("person_high_left"), 6, true, true, FVector2D(-1.0, 0.8), 0.45f },
		{ TEXT("person_middle"), 6, true, true, FVector2D(0.0, 0.0), 0.f },
		{ TEXT("keeper_picks_a_side"), 24, false, true, FVector2D(1.0, 0.0), 9.f, EPush::Always, 0.f, true },
		{ TEXT("keeper_does_nothing"), 8, false, true, FVector2D(0.0, 0.0), 0.f },
		{ TEXT("keeper_only_holds"), 48, false, true, FVector2D(1.0, 0.0), 9.f },
		{ TEXT("keeper_lets_go"), 24, false, true, FVector2D(1.0, 0.0), 0.2f, EPush::FromRunUp, 0.1f },
		{ TEXT("keeper_late_100ms"), 24, false, true, FVector2D(1.0, 0.0), 9.f, EPush::FromStrike, 0.1f },
		{ TEXT("keeper_late_200ms"), 24, false, true, FVector2D(1.0, 0.0), 9.f, EPush::FromStrike, 0.2f },
		{ TEXT("keeper_button_then_push"), 24, false, true, FVector2D(1.0, 0.0), 9.f, EPush::FromRunUp, 0.25f, true },
		{ TEXT("keeper_changes_his_mind"), 24, false, true, FVector2D(1.0, 0.0), 9.f, EPush::FromRunUp, 0.25f, false, true }
	};

	int32 CaseOf(int32 Index)
	{
		const FString Only = CVarCases.GetValueOnGameThread();
		int32 Case = 0;
		for (; Case < UE_ARRAY_COUNT(Cases); ++Case)
		{
			const int32 Count = Only.IsEmpty() || FString(Cases[Case].Name).Contains(Only) ? Cases[Case].Count : 0;
			if (Index < Count) break;
			Index -= Count;
		}
		return Case;
	}
}

void UTouchlineProbeSubsystem::BeginPenalty()
{
	const FPenaltyCase& Case = Cases[CaseOf(PenaltyIndex)];
	const int32 Level = IConsoleManager::Get().FindConsoleVariable(TEXT("td.Probe.Level"))->GetInt();
	Game->StartCpuMatch(static_cast<ECpuDifficulty>(FMath::Clamp(Level, 0, 2)), 900.f);
	// A goalkeeper has to find his way at both ends.
	const bool bFarEnd = Case.bPerson && !Case.bShoots && PenaltyIndex / 2 % 2;
	Controller->ControlledTeam = bFarEnd ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
	Game->bTeamIsBot[0] = !Case.bPerson || bFarEnd;
	Game->bTeamIsBot[1] = !bFarEnd;
	const ETouchlineTeam Team = Case.bShoots || bFarEnd || (!Case.bPerson && PenaltyIndex % 2) ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
	StagePenalty(Team);
	PenaltyTime = PenaltyAsked = 0.f;
	PenaltyRunUp = PenaltyFlight = -1.f;
	bPenaltyStruck = false;
	PenaltySaves = EventCounts.FindRef(TEXT("Save: SAVE · HELD")) + EventCounts.FindRef(TEXT("Save: SAVE · LOOSE BALL"));
}

void UTouchlineProbeSubsystem::StagePenalty(ETouchlineTeam Team)
{
	Game->SetupQuickRestart(Team, FVector::ZeroVector, TEXT("PENALTY"));
	const float Sign = TouchlinePitch::AttackSign(Team);
	for (AFootballerCharacter* P : Game->GetPlayers())
	{
		const FVector* Place = Game->Restart.Places.Find(P->PlayerId);
		if (P == Game->Restart.Taker.Get()) P->ResetForRestart(Game->Restart.Spot - FVector(Sign * 330.f, 0.f, 0.f), FVector(Sign, 0.f, 0.f));
		else if (Place) P->ResetForRestart(*Place, Game->Restart.Spot - *Place);
	}
	PenaltyWent = 0.f;
}

void UTouchlineProbeSubsystem::NoteDive()
{
	const ABroadcastCameraActor* Camera = Game->GetBroadcastCamera();
	if (!Camera->IsShowingPenalty()) return;
	const AFootballerCharacter* Keeper = nullptr;
	for (const AFootballerCharacter* P : Game->GetPlayers()) if (P->Team != Game->Restart.Team && P->Attributes.Role == EPlayerRole::GK) Keeper = P;
	const float Away = FVector::DotProduct(Keeper->GetActorLocation() * FVector(0.f, 1.f, 0.f), Camera->GetActorRightVector());
	if (Keeper->DiveTimer > 0.f && FMath::Abs(Away) > FMath::Abs(PenaltyWent)) PenaltyWent = Away;
}

void UTouchlineProbeSubsystem::TickPenalties(float Dt)
{
	if (PenaltyIndex < 0)
	{
		PenaltyIndex = 0;
		BeginPenalty();
		return;
	}
	const FPenaltyCase& Case = Cases[CaseOf(PenaltyIndex)];
	const bool bPictures = !OutPath.EndsWith(TEXT(".json"));
	auto* Input = Controller->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	PenaltyTime += Dt;

	if (Case.bPerson && Input)
	{
		if (Case.bShoots && Game->IsPenaltyAimed(ETouchlineTeam::Coral))
		{
			PenaltyAsked += Dt;
			if (PenaltyAsked < Case.Hold) Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(Case.Stick), {}, {});
			else if (PenaltyAsked < 0.6f + 0.32f)
			{
				PenaltyAim = Game->Restart.Penalty.Target;
				if (PenaltyAsked > 0.6f) Input->InjectInputForAction(Controller->ShootAction, FInputActionValue(true), {}, {});
			}
		}
		else if (!Case.bShoots && Case.Hold > 0.f)
		{
			// Half of the time one way, half of the time the other.
			if (Game->Restart.bTaking) PenaltyRunUp = FMath::Max(0.f, PenaltyRunUp + Dt);
			if (bPenaltyStruck) PenaltyFlight = FMath::Max(0.f, PenaltyFlight + Dt);
			const FVector2D Stick = PenaltyIndex % 2 ? Case.Stick : -Case.Stick;
			const float Since = Case.Push == EPush::Always ? 0.f : (Case.Push == EPush::FromRunUp ? PenaltyRunUp : PenaltyFlight) - Case.After;
			if (Since >= 0.f && Since < Case.Hold) Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(Stick), {}, {});
			else if (Case.bOtherWayFirst) Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(-Stick), {}, {});
			if (Case.bButton && PenaltyRunUp >= 0.f && (Case.Push == EPush::Always || PenaltyRunUp < 0.1f)) Input->InjectInputForAction(Controller->ShootAction, FInputActionValue(true), {}, {});
		}
	}

	TMap<FString, float>& Sum = PenaltySums.FindOrAdd(Case.Name);
	const bool bStruck = Game->Phase == EMatchPhase::Playing && !Game->Restart.bBeingStruck && !Ball->OwnerPlayer;
	if (Case.bPerson && !Case.bShoots) NoteDive();
	if (bStruck && !bPenaltyStruck)
	{
		bPenaltyStruck = true;
		if (PenaltyRunUp >= 0.f) Sum.FindOrAdd(TEXT("run_up_s")) += PenaltyRunUp;
		Sum.FindOrAdd(TEXT("taken")) += 1.f;
		Sum.FindOrAdd(TEXT("speed_ms")) += Ball->GetBallVelocity().Size() / 100.f;
		const float Goal = TouchlinePitch::HalfLengthCm;
		for (float T = 0.05f; T < 1.5f; T += 0.01f)
		{
			const FVector At = Ball->LocationIn(T);
			if (FMath::Abs(At.X) < Goal) continue;
			const bool bFrame = FMath::Abs(At.Y) < TouchlinePitch::GoalHalfWidthCm && At.Z < TouchlinePitch::CrossbarHeightCm;
			Sum.FindOrAdd(TEXT("on_target")) += bFrame;
			if (Case.bShoots) Sum.FindOrAdd(TEXT("off_the_aim_cm")) += FVector2D::Distance(FVector2D(At.Y, At.Z), FVector2D(PenaltyAim.Y, PenaltyAim.Z));
			// Was it the way the person had chosen?
			const float Right = At.Y * TouchlinePitch::AttackSign(Game->Restart.Team);
			if (!Case.bShoots && Case.bPerson && Case.Hold > 0.f && bFrame) Sum.FindOrAdd(Right * (PenaltyIndex % 2 ? 1.f : -1.f) > 60.f ? TEXT("right_side") : TEXT("wrong_side")) += 1.f;
			PenaltyAim.Y = bFrame ? Right * (PenaltyIndex % 2 ? 1.f : -1.f) : 0.f;
			break;
		}
	}
	if (bPictures && PenaltyIndex % 6 == 1)
	{
		const FString Name = FString::Printf(TEXT("penalty_%s_%s"), Case.Name, Game->Restart.Team == ETouchlineTeam::Coral ? TEXT("far") : TEXT("near"));
		const float Marks[] = { 0.7f, 1.5f, 2.6f, 3.4f, 3.7f, 3.9f, 4.1f, 4.4f, 5.f, 6.f };
		for (int32 i = 0; i < UE_ARRAY_COUNT(Marks); ++i)
		{
			if (PenaltyTime >= Marks[i] && PenaltyTime < Marks[i] + Dt) TakePicture(*FString::Printf(TEXT("%s_%d"), *Name, i));
		}
	}

	const int32 Saves = EventCounts.FindRef(TEXT("Save: SAVE · HELD")) + EventCounts.FindRef(TEXT("Save: SAVE · LOOSE BALL"));
	const bool bGoal = Game->CoralScore + Game->SkyScore > 0;
	const bool bSaved = Saves > PenaltySaves;
	if (PenaltyTime < 14.f && !bGoal && !bSaved && !(bPenaltyStruck && Game->Phase == EMatchPhase::SetPiece)) return;
	if (bPictures && PenaltyTime < 6.2f && PenaltyIndex % 6 == 1) return;
	Sum.FindOrAdd(TEXT("goals")) += bGoal;
	Sum.FindOrAdd(TEXT("saved")) += bSaved && !bGoal;
	if (Case.bPerson && !Case.bShoots && Case.Hold > 0.f)
	{
		const float Meant = PenaltyWent * (PenaltyIndex % 2 ? 1.f : -1.f);
		Sum.FindOrAdd(Meant > 60.f ? TEXT("went_the_way_of_the_stick") : Meant < -60.f ? TEXT("WENT_THE_OTHER_WAY") : TEXT("STAYED")) += 1.f;
	}
	if (bSaved && !Case.bShoots && Case.Hold > 0.f && PenaltyAim.Y > 60.f) Sum.FindOrAdd(TEXT("right_side_saved")) += 1.f;
	Sum.FindOrAdd(TEXT("never")) += !bPenaltyStruck;

	PenaltyIndex += bPictures && PenaltyIndex % 6 == 1 ? 6 : 1;
	if (CaseOf(PenaltyIndex) < UE_ARRAY_COUNT(Cases))
	{
		BeginPenalty();
		return;
	}
	Controller->ControlledTeam = ETouchlineTeam::Coral;
	for (const TPair<FString, TMap<FString, float>>& Row : PenaltySums)
	{
		const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
		const float Taken = FMath::Max(1.f, Row.Value.FindRef(TEXT("taken")));
		for (const TPair<FString, float>& Pair : Row.Value)
		{
			const bool bMean = Pair.Key == TEXT("speed_ms") || Pair.Key == TEXT("run_up_s") || Pair.Key == TEXT("off_the_aim_cm");
			Out->SetNumberField(Pair.Key, FMath::RoundToDouble(Pair.Value / (bMean ? Taken : 1.f) * 100.0) / 100.0);
		}
		Report->SetObjectField(Row.Key, Out);
	}
	Finish();
}
