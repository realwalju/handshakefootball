// Plays a match as an ordinary person would: roughly aimed passes, guessed power, a late tackle now and then.
#include "TouchlineProbe.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "BroadcastCameraActor.h"
#include "TouchlinePlayerController.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "HAL/IConsoleManager.h"
#include "InputActionValue.h"

namespace
{
	TAutoConsoleVariable<int32> CVarTrouble(TEXT("td.Probe.Trouble"), 0, TEXT("Person probe with all scenes on and a foul every few seconds: is there always a way on?"));
	TAutoConsoleVariable<int32> CVarLevel(TEXT("td.Probe.Level"), 1, TEXT("Opponent in the person probe: 0 easy, 1 normal, 2 hard."));

	float Roughly(float Spread) { return Spread * (FMath::FRand() + FMath::FRand() + FMath::FRand() - 1.5f) * 1.15f; }

	float LaneGap(const FVector& From, const FVector& To, const TArray<TObjectPtr<AFootballerCharacter>>& Players, ETouchlineTeam Mine)
	{
		float Gap = 2000.f;
		for (const AFootballerCharacter* P : Players)
		{
			if (P->bSentOff || P->Team == Mine) continue;
			Gap = FMath::Min(Gap, static_cast<float>(FMath::PointDistToSegment(P->GetActorLocation(), From, To)));
		}
		return Gap;
	}
}

void UTouchlineProbeSubsystem::NotePersonStrike()
{
	if (PersonPass.IsEmpty() || bPersonStruck || !Ball->bHasActivePass || Ball->LastTouchPlayer != PersonPasser.Get()) return;
	PersonFor = Ball->IntendedReceiver;
	bPersonStruck = true;
	PersonSums.FindOrAdd(TEXT("struck")) += 1.f;
	PersonSums.FindOrAdd(TEXT("struck_after")) += PersonPassAge;
	PersonSums.FindOrAdd(TEXT("struck_for_meant_man")) += Ball->IntendedReceiver == PersonMeant.Get();
	PersonSums.FindOrAdd(TEXT("struck_for_offside_man")) += Ball->IntendedReceiver && Ball->OffsideFlaggedPlayerIds.Contains(Ball->IntendedReceiver->PlayerId);
	PersonSums.FindOrAdd(TEXT("struck_for_nobody")) += !Ball->IntendedReceiver;
	PersonStruckAt = PersonPassAge;
	PersonNearest = 1.e6f;
	PersonTouches.Reset();
	PersonLastTouch = Ball->LastTouchPlayer;
	PersonSums.FindOrAdd(TEXT("struck_late")) += PersonPassAge > 0.3f;
	for (int32 i = 0; i < 22; ++i) PersonPlaces[i] = Game->GetPlayers()[i]->GetActorLocation();
	if (AFootballerCharacter* For = Ball->IntendedReceiver)
	{
		float Marked;
		Game->NearestOpponent(For, Marked);
		PersonStrike = FString::Printf(TEXT("%.1f m to a man marked at %.1f m running %.1f m/s, played %.1f m/s to %.1f m from him"), FVector::Dist2D(Ball->GetActorLocation(), For->GetActorLocation()) / 100.f,
			Marked / 100.f, For->GetVelocity().Size2D() / 100.f, Ball->GetBallVelocity().Size() / 100.f, FVector::Dist2D(Ball->PassTargetLocation, For->GetActorLocation()) / 100.f);
	}
}

void UTouchlineProbeSubsystem::EndPersonPass(bool bKept)
{
	if (PersonPass.IsEmpty()) return;
	for (const FString& Key : { PersonPass, FString(TEXT("all")) })
	{
		PersonSums.FindOrAdd(Key + TEXT("_tried")) += 1.f;
		PersonSums.FindOrAdd(Key + TEXT("_kept")) += bKept;
	}
	PersonPass.Reset();
	PersonFor.Reset();
}

void UTouchlineProbeSubsystem::StirTrouble(float Dt)
{
	FMatchDirector& Director = Game->GetBroadcastCamera()->Director;
	Director.bInterrupts = true;
	auto Worst = [this](const FString& Name, float Value) { float& Most = PersonSums.FindOrAdd(Name); Most = FMath::Max(Most, Value); };

	const EMatchPhase Phase = Game->Phase;
	const bool bDead = Phase != EMatchPhase::Playing && Phase != EMatchPhase::Ended;
	DeadFor = bDead ? DeadFor + Dt : 0.f;
	if (bDead) Worst(TEXT("longest_wait_") + StaticEnum<EMatchPhase>()->GetNameStringByValue(static_cast<int64>(Phase)), DeadFor);
	for (const AFootballerCharacter* P : Game->GetPlayers())
	{
		if (Director.IsLive() && P->bBeingBooked) PersonSums.FindOrAdd(TEXT("left_booked")) += 1.f;
		if (Director.IsLive() && P->bSentOff != P->IsHidden()) PersonSums.FindOrAdd(TEXT("wrongly_hidden_or_shown")) += 1.f;
	}

	TroubleIn -= Dt;
	if (TroubleIn > 0.f) return;
	TroubleIn = FMath::FRandRange(2.f, 9.f);
	if (Phase == EMatchPhase::Playing)
	{
		const TArray<TObjectPtr<AFootballerCharacter>>& All = Game->GetPlayers();
		AFootballerCharacter* Offender = All[FMath::RandRange(0, All.Num() - 1)];
		float Gap;
		AFootballerCharacter* Victim = Offender->bSentOff ? nullptr : Game->NearestOpponent(Offender, Gap);
		if (!Victim) return;
		int32 Off = 0;
		for (const AFootballerCharacter* P : All) Off += P->bSentOff;
		const bool bCard = FMath::FRand() < 0.6f && (Off < 5 || Offender->YellowCards == 0);
		const bool bBox = FMath::FRand() < 0.4f;
		const FVector Spot = bBox ? FVector(TouchlinePitch::OwnGoalX(Offender->Team) * 0.86f, FMath::FRandRange(-900.f, 900.f), 0.f) : Offender->GetActorLocation();
		PersonSums.FindOrAdd(bBox ? TEXT("made_penalties") : TEXT("made_fouls")) += 1.f;
		Game->CommitFoul(Offender, Victim, bCard, bCard && Off < 4 && FMath::FRand() < 0.2f, Spot);
	}
	else if (FMath::FRand() < 0.12f && Phase != EMatchPhase::Ended)
	{
		// In the middle of whatever is going on.
		PersonSums.FindOrAdd(TEXT("made_new_matches")) += 1.f;
		Game->StartCpuMatch(static_cast<ECpuDifficulty>(FMath::Clamp(CVarLevel.GetValueOnGameThread(), 0, 2)), FMath::Clamp(Seconds, 60.f, 900.f));
	}
}

void UTouchlineProbeSubsystem::TickPerson(float Dt)
{
	constexpr ETouchlineTeam Me = ETouchlineTeam::Coral;
	if (Frames == 1)
	{
		Game->StartCpuMatch(static_cast<ECpuDifficulty>(FMath::Clamp(CVarLevel.GetValueOnGameThread(), 0, 2)), FMath::Clamp(Seconds, 60.f, 900.f));
	}
	if (CVarTrouble.GetValueOnGameThread()) StirTrouble(Dt);
	auto* Input = Controller->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	AFootballerCharacter* Man = Game->GetSelectedPlayer(Me);
	if (!Input || !Man) return;
	auto Press = [Input](const UInputAction* Action) { Input->InjectInputForAction(Action, FInputActionValue(true), {}, {}); };
	const AFootballerCharacter* Owner = Ball->OwnerPlayer;
	const bool bPlaying = Game->Phase == EMatchPhase::Playing;

	const FVector Here = Man->GetActorLocation();

	// What became of the last pass?
	if (!PersonPass.IsEmpty())
	{
		PersonPassAge += Dt;
		const bool bStruck = PersonPassAge > 0.1f && Ball->LastTouchPlayer != PersonPasser.Get();
		// Why it failed: never struck, out of play or offside, or cut out, and by how far it missed the man it was for.
		if (bStruck && Ball->IntendedReceiver && Ball->LastTouchTeam == Me) PersonFor = Ball->IntendedReceiver;
		if (bPersonStruck && PersonFor.IsValid())
		{
			PersonNearest = FMath::Min(PersonNearest, static_cast<float>(FVector::Dist2D(PersonFor->GetActorLocation(), Ball->GetActorLocation())));
			if (Ball->LastTouchPlayer != PersonLastTouch.Get())
			{
				PersonLastTouch = Ball->LastTouchPlayer;
				PersonTouches += FString::Printf(TEXT(" %s%s at %.2f s"), Ball->LastTouchTeam == Me ? TEXT("our ") : TEXT(""), *Ball->LastTouchPlayer->Attributes.Surname.ToString(), PersonPassAge - PersonStruckAt);
			}
		}
		const bool bLost = !bPlaying || (Owner && (bStruck || Owner != PersonPasser.Get()) && Owner->Team != Me);
		if (bLost)
		{
			const FString Why = !PersonFor.IsValid() ? FString::Printf(TEXT("not_struck_%s_%s"), PersonPassAge < 0.f ? TEXT("held") : TEXT("asked"), Game->StatusMessage.Contains(TEXT("CHALL")) || Game->StatusMessage.Contains(TEXT("SLIDE")) ? TEXT("tackled") : TEXT("other")) : !bPlaying ? TEXT("dead_") + Game->StatusMessage.Replace(TEXT(" "), TEXT("_")) : FString(TEXT("cut_out"));
			PersonSums.FindOrAdd(TEXT("why_") + Why) += 1.f;
			PersonSums.FindOrAdd(PersonPass + TEXT("_lost_") + Why) += 1.f;
			if (!PersonFor.IsValid())
			{
				PersonLosses.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%5.1f s %s: %s after %.2f s, he and the ball %.1f m apart, last plan %.2f s old and due at %.2f s"), Clock, *PersonPass, *Why, PersonPassAge,
					FVector::Dist2D(PersonPasser->GetActorLocation(), Ball->GetActorLocation()) / 100.f, PersonPasser->BallAction.Age, PersonPasser->BallAction.ContactTime)));
			}
			if (Why == TEXT("cut_out"))
			{
				PersonSums.FindOrAdd(TEXT("cut_out_age")) += PersonPassAge;
				const FVector To = Ball->GetActorLocation(), From = PersonPlaces[Owner->PlayerId];
				PersonLosses.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%5.1f s %s: %s; taken after %.2f s, %.1f m from the man and %.1f m up the line, by %s who came %.1f m and stood %.1f m off it; nearest %.1f m, touched by%s"), Clock, *PersonPass, *PersonStrike,
					PersonPassAge - PersonStruckAt, FVector::Dist2D(PersonFor->GetActorLocation(), To) / 100.f, FVector::Dist2D(PersonPlaces[PersonPasser->PlayerId], To) / 100.f, *Owner->Attributes.Surname.ToString(),
					FVector::Dist2D(From, To) / 100.f, FMath::PointDistToSegment(From, PersonPlaces[PersonPasser->PlayerId], PersonPlaces[PersonFor->PlayerId]) / 100.f, PersonNearest / 100.f, *PersonTouches)));
				PersonSums.FindOrAdd(TEXT("cut_out_m_from_man")) += FVector::Dist2D(PersonFor->GetActorLocation(), Ball->GetActorLocation()) / 100.f;
				PersonSums.FindOrAdd(TEXT("cut_out_m_from_passer")) += FVector::Dist2D(PersonPasser->GetActorLocation(), Ball->GetActorLocation()) / 100.f;
			}
		}
		if (!bPlaying) EndPersonPass(false);
		else if (Owner && (bStruck || Owner != PersonPasser.Get())) EndPersonPass(Owner->Team == Me);
		else if (PersonPassAge > 6.f) EndPersonPass(false);
	}
	if (bPlaying && Owner) PersonSums.FindOrAdd(Owner->Team == Me ? TEXT("seconds_with_ball") : TEXT("seconds_against")) += Dt;

	const FVector Goal(TouchlinePitch::AttackGoalX(Me), 0.f, 0.f);
	FVector2D Stick(Goal - Here);
	bool bSprint = false;

	PersonThinks -= Dt;
	if (PersonHold > 0.f)
	{
		PersonHold -= Dt;
		Stick = PersonAim;
		if (PersonHold > 0.f) Press(PersonButton);	// let go of with the stick still held
		else PersonThinks = 0.5f;
	}
	else if (!bPlaying)
	{
		Stick = FVector2D::ZeroVector;
		if (PersonThinks <= 0.f && CVarTrouble.GetValueOnGameThread() != 2)	// 2: let every scene run
		{
			PersonButton = Controller->PassAction;
			PersonHold = 0.2f;
			PersonAim = FVector2D::ZeroVector;
			PersonThinks = 1.f;
		}
	}
	else if (Owner == Man)
	{
		float Room;
		const AFootballerCharacter* Rival = Game->NearestOpponent(Man, Room);
		if (Rival && Room < 450.f) Stick = Stick.GetSafeNormal() + FVector2D(Here - Rival->GetActorLocation()).GetSafeNormal() * 0.8;
		bSprint = Room > 500.f;
		if (!bPersonHadBall) PersonThinks = FMath::FRandRange(0.35f, 1.2f);
		if (PersonThinks <= 0.f)
		{
			const float Range = FVector::Dist2D(Here, Goal);
			if (Range < 2100.f && FMath::Abs(Here.Y) < 1500.f)
			{
				PersonButton = Controller->ShootAction;
				PersonAim = FVector2D(1.f, FMath::FRandRange(-0.9f, 0.9f)).GetSafeNormal();
				PersonHold = FMath::FRandRange(0.2f, 0.5f);
			}
			else
			{
				// The best of what is on, by eye.
				const AFootballerCharacter* Best = nullptr;
				float BestScore = -1.f;
				for (const AFootballerCharacter* Mate : Game->GetPlayers())
				{
					if (Mate->Team != Me || Mate == Man || Mate->bSentOff || Mate->Attributes.Role == EPlayerRole::GK) continue;
					const float Far = FVector::Dist2D(Here, Mate->GetActorLocation());
					if (Far < 600.f || Far > 4200.f) continue;
					const float Score = FMath::Min(1.f, LaneGap(Here, Mate->GetActorLocation(), Game->GetPlayers(), Me) / 250.f)
						+ (Mate->GetActorLocation().X - Here.X) / 4000.f + 0.6f * FMath::FRand();
					if (Score > BestScore) { BestScore = Score; Best = Mate; }
				}
				if (Best)
				{
					const FVector2D Way(Best->GetActorLocation() - Here);
					const float Far = Way.Size();
					const bool bLob = Far > 3000.f;
					const bool bThrough = !bLob && Best->GetVelocity().X > 250.f && FMath::FRand() < 0.4f;
					const float Power = bLob ? (Far - 1200.f) / 3600.f : bThrough ? (Far - 700.f) / 2700.f : (Far - 400.f) / 2400.f;
					PersonButton = bLob ? Controller->LobAction : bThrough ? Controller->ThroughAction : Controller->PassAction;
					PersonAim = Way.GetSafeNormal().GetRotated(Roughly(22.f));
					PersonHold = FMath::Clamp((Power - 0.18f) * 0.5f * FMath::FRandRange(0.5f, 1.3f), 0.06f, 0.6f);
					PersonPass = bLob ? TEXT("lob") : bThrough ? TEXT("through") : Far > 2000.f ? TEXT("long") : TEXT("short");
					PersonPassAge = -PersonHold;
					PersonPasser = Man;
					PersonMeant = const_cast<AFootballerCharacter*>(Best);
					bPersonStruck = false;
				}
				else PersonThinks = 0.3f;
			}
		}
	}
	else
	{
		const float Away = FVector::Dist2D(Here, Ball->GetActorLocation());
		Stick = FVector2D(Ball->LocationIn(FMath::Clamp(Away / 900.f, 0.f, 0.8f)) - Here);
		bSprint = Away > 350.f;
		if (Owner && Owner->Team != Me && PersonThinks <= 0.f)
		{
			if (Away < 170.f) { Press(Controller->TackleAction); PersonThinks = 0.9f; }
			else if (Away > 1100.f) { Press(Controller->SwitchAction); PersonThinks = 0.8f; }
		}
	}
	bPersonHadBall = Owner == Man;

	Stick = Stick.GetSafeNormal();
	Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(FVector2D(Stick.X, -Stick.Y)), {}, {});
	if (bSprint) Press(Controller->SprintAction);

	if (Game->Phase != EMatchPhase::Ended && Clock < Seconds + 60.f) return;
	Report->SetArrayField(TEXT("losses"), PersonLosses);
	for (const TPair<FString, float>& Pair : PersonSums) SetNumber(*Pair.Key, Pair.Value);
	SetNumber(TEXT("goals_for"), Game->CoralScore);
	SetNumber(TEXT("goals_against"), Game->SkyScore);
	SetNumber(TEXT("shots_for"), Game->Stats.Coral.Shots);
	SetNumber(TEXT("shots_against"), Game->Stats.Sky.Shots);
	SetNumber(TEXT("tackles_for"), Game->Stats.Coral.Tackles);
	SetNumber(TEXT("tackles_against"), Game->Stats.Sky.Tackles);
	Finish();
}
