// Choosing another man by hand, played through the buttons and sticks themselves.
#include "TouchlineProbe.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlineControls.h"
#include "TouchlineGameMode.h"
#include "TouchlineHUD.h"
#include "TouchlinePlayerController.h"
#include "Dom/JsonObject.h"
#include "InputKeyEventArgs.h"

void UTouchlineProbeSubsystem::PlanSwitching()
{
	constexpr ETouchlineTeam Me = ETouchlineTeam::Coral;
	auto Man = [this](int32 Slot) -> AFootballerCharacter* { return Game->GetPlayers()[Slot]; };
	auto Selected = [this]() -> FString { return FString::Printf(TEXT("man %d"), Game->GetSelectedPlayer(Me)->PlayerId); };
	auto Add = [this, Man](TFunction<void()> Step)
	{
		BindSteps.Add([this, Man, Step]()
		{
			// The dribbler goes on dribbling and nobody takes it off him.
			Man(20)->CpuDecisionTimer = 0.5f;
			for (int32 i = 0; i < 11; ++i) Man(i)->TackleCooldown = 0.5f;
			Step();
		});
	};
	auto Wait = [Add](int32 Frames) { while (Frames-- > 0) Add([] {}); };
	auto Tap = [this, Add](FKey Key) { Add([this, Key] { SendKey(Key, IE_Pressed); }); Add([this, Key] { SendKey(Key, IE_Released); }); };
	auto Stick = [this, Add](float X, float Y, int32 Frames, bool bLeft = false)
	{
		while (Frames-- > 0) Add([this, X, Y, bLeft]
		{
			const FInputDeviceId Pad = FInputDeviceId::CreateFromInternalId(0);
			Controller->InputKey(FInputKeyEventArgs(nullptr, Pad, bLeft ? EKeys::Gamepad_LeftX : EKeys::Gamepad_RightX, X, 1.f / 60.f, 1, FPlatformTime::Cycles64()));
			Controller->InputKey(FInputKeyEventArgs(nullptr, Pad, bLeft ? EKeys::Gamepad_LeftY : EKeys::Gamepad_RightY, Y, 1.f / 60.f, 1, FPlatformTime::Cycles64()));
		});
	};
	auto Say = [this, Add](const TCHAR* Name, TFunction<FString()> Wrong)
	{
		Add([this, Name, Wrong]
		{
			const FString Value = Wrong();
			Report->SetStringField(Name, Value.IsEmpty() ? FString(TEXT("right")) : TEXT("WRONG: ") + Value);
		});
	};
	auto Expect = [Say, Selected](const TCHAR* Name, int32 Slot)
	{
		Say(Name, [Selected, Slot]() -> FString { const FString Want = FString::Printf(TEXT("man %d"), Slot); return Selected() == Want ? FString() : Selected() + TEXT(", not ") + Want; });
	};
	auto Changed = [Say, this, Selected](const TCHAR* Name, bool bWant)
	{
		Say(Name, [this, Selected, bWant]() -> FString { return (Game->GetSelectedPlayer(Me) != SwitchFrom.Get()) == bWant ? FString() : Selected() + (bWant ? TEXT(" still") : TEXT(" instead")); });
	};
	auto Note = [this, Add] { Add([this] { SwitchFrom = Game->GetSelectedPlayer(Me); }); };

	// Man 7 in the middle of a ring: 9 to the right, 10 up and right, 5 up, 3 left, 6 down, and 8 close by but well off the
	// line to the right. An opponent dribbles towards them.
	auto Scene = [this, Add, Man, Stick](ECpuDifficulty Level = ECpuDifficulty::Normal)
	{
		Stick(0.f, 0.f, 2);
		Add([this, Man, Level]
		{
			Game->StartCpuMatch(Level, 900.f);
			const FVector2D Ring[] = { { -2500.0, 2500.0 }, { -4000.0, -2500.0 }, { -3400.0, 0.0 }, { -4200.0, 1500.0 }, { -2000.0, -1400.0 }, { -2000.0, 1300.0 }, { -2000.0, 0.0 }, { -1860.0, -380.0 }, { -800.0, 0.0 }, { -870.0, -1130.0 } };
			for (int32 i = 0; i < 10; ++i) Man(i + 1)->ResetForRestart(FVector(Ring[i], 0.0), FVector::ForwardVector);
			Man(20)->ResetForRestart(FVector(1500.f, 1500.f, 0.f), -FVector::ForwardVector);
			Game->ProbeSetup(Man(20), FVector(1440.f, 1500.f, 0.f));
			Game->SetSelectedPlayer(Me, Man(7));
			Game->SwitchLockTimer[0] = 0.2f;	// nobody else chooses before the button is down
		});
		Stick(0.f, 0.f, 3);
	};
	auto Loose = [this, Add, Wait](bool bPass, int32 For)
	{
		Add([this, bPass, For]
		{
			// High across the pitch, struck by a team-mate.
			Ball->ReleaseForKick(FVector(-1500.f, 1800.f, 60.f), FVector(500.f, -300.f, 1500.f), FVector::ZeroVector, false, false, Game->GetPlayers()[2]);
			Ball->PassTeam = Me;
			Ball->bHasActivePass = bPass;
			Ball->PassWindowTimer = 3.f;
			Ball->IntendedReceiver = bPass ? Game->GetPlayers()[For].Get() : nullptr;
			if (bPass) Game->SetSelectedPlayer(Me, Game->GetPlayers()[For]);
			else Game->SwitchLockTimer[0] = 0.2f;
		});
		Wait(2);
	};

	Add([] { UTouchlineControls::Get().Reset(); });
	Add([this] { Controller->ApplyMappingContext(); });

	// The button.
	for (const FKey Key : { EKeys::Gamepad_LeftShoulder, EKeys::Q })
	{
		const bool bPad = Key.IsGamepadKey();
		for (const int32 Gap : { 8, 40 })
		{
			Scene();
			Add([this] { SwitchMen = { Game->GetSelectedPlayer(Me) }; });
			for (int32 i = 0; i < 3; ++i)
			{
				Tap(Key);
				Wait(1);
				Add([this] { SwitchMen.AddUnique(Game->GetSelectedPlayer(Me)); });
				Wait(Gap);
			}
			Say(bPad ? Gap == 8 ? TEXT("LB_three_quick_presses_three_men") : TEXT("LB_three_slow_presses_three_men") : Gap == 8 ? TEXT("Q_three_quick_presses_three_men") : TEXT("Q_three_slow_presses_three_men"),
				[this]() -> FString { return SwitchMen.Num() == 4 ? FString() : FString::Printf(TEXT("%d"), SwitchMen.Num() - 1); });
		}
	}
	Scene();
	Add([this]
	{
		const AFootballerCharacter* Best = nullptr;
		for (const AFootballerCharacter* P : Game->GetPlayers())
		{
			if (P->Team != Me || P == Game->GetSelectedPlayer(Me) || P->Attributes.Role == EPlayerRole::GK) continue;
			if (!Best || Game->TacticalCoordinator->TimeToAffectPlay(P, Ball) < Game->TacticalCoordinator->TimeToAffectPlay(Best, Ball)) Best = P;
		}
		SwitchFrom = Best;
	});
	Tap(EKeys::Gamepad_LeftShoulder);
	Changed(TEXT("LB_takes_the_best_placed"), false);
	Scene();
	Note();
	Tap(EKeys::Gamepad_RightShoulder);
	Changed(TEXT("a_free_RB_switches_too"), true);

	// The stick.
	struct FFlick { const TCHAR* Name; float X, Y; int32 Slot; };
	for (const FFlick& F : { FFlick{ TEXT("stick_right"), 1.f, 0.f, 9 }, FFlick{ TEXT("stick_up"), 0.f, 1.f, 5 }, FFlick{ TEXT("stick_left"), -1.f, 0.f, 3 },
		FFlick{ TEXT("stick_down"), 0.f, -1.f, 6 }, FFlick{ TEXT("stick_up_and_right"), 0.71f, 0.71f, 10 }, FFlick{ TEXT("stick_roughly_right"), 0.95f, -0.25f, 9 } })
	{
		Scene();
		Stick(F.X, F.Y, 4);
		Expect(F.Name, F.Slot);
	}
	Scene();
	Stick(1.f, 0.f, 6);
	Stick(0.f, 1.f, 4);
	Expect(TEXT("stick_right_then_up_without_letting_go"), 10);
	Scene();
	Stick(1.f, 0.f, 6);
	for (int32 i = 1; i <= 5; ++i) Stick(FMath::Cos(i * 0.314f), FMath::Sin(i * 0.314f), 1);
	Stick(0.f, 1.f, 5);
	Expect(TEXT("stick_rolled_from_right_to_up"), 10);
	Scene();
	Stick(-1.f, 0.f, 4);
	Stick(0.f, 0.f, 3);
	Stick(1.f, 0.f, 4);
	Expect(TEXT("stick_left_and_back_again"), 7);

	// A choice holds.
	Scene();
	Stick(-1.f, 0.f, 4);
	Stick(0.f, 0.f, 120);
	Expect(TEXT("choice_holds_2s_stick_at_rest"), 3);
	Scene();
	Stick(-1.f, 0.f, 4);
	Stick(0.f, 0.f, 2);
	Stick(0.f, 1.f, 120, true);
	Expect(TEXT("choice_holds_2s_while_he_runs"), 3);
	Stick(0.f, 0.f, 2, true);
	Scene();
	Tap(EKeys::Gamepad_LeftShoulder);
	Wait(5);
	Tap(EKeys::Gamepad_LeftShoulder);
	Note();
	Wait(120);
	Changed(TEXT("choice_of_LB_holds_2s"), false);

	// Without the ball at anybody's feet.
	Scene();
	Loose(false, 0);
	Stick(0.f, -1.f, 4);
	Expect(TEXT("stick_while_a_clearance_is_in_the_air"), 6);
	Scene();
	Loose(false, 0);
	Note();
	Tap(EKeys::Gamepad_LeftShoulder);
	Changed(TEXT("LB_while_a_clearance_is_in_the_air"), true);
	Scene();
	Loose(true, 9);
	Tap(EKeys::Gamepad_LeftShoulder);
	Stick(0.f, 1.f, 4);
	Expect(TEXT("a_pass_keeps_its_receiver"), 9);

	// Their free kick.
	auto FreeKick = [this, Add, Scene, Stick]
	{
		Scene();
		Add([this] { Game->SetupQuickRestart(ETouchlineTeam::Sky, FVector(1000.f, 0.f, 0.f), TEXT("FREE KICK")); });
		Stick(0.f, 0.f, 20);
	};
	FreeKick();
	Note();
	Tap(EKeys::Gamepad_LeftShoulder);
	Changed(TEXT("LB_at_their_free_kick"), true);
	FreeKick();
	Note();
	Stick(-1.f, 0.f, 4);
	Changed(TEXT("stick_at_their_free_kick"), true);
	Scene();
	Add([this, Man]
	{
		// The ball has run on to the far side, the kick is to be taken in front of the others.
		Game->SetupQuickRestart(ETouchlineTeam::Sky, FVector(1000.f, 0.f, 0.f), TEXT("FREE KICK"));
		Ball->ResetBallAt(FVector(-4100.f, -2400.f, 0.f));
	});
	Stick(0.f, 0.f, 5);
	Add([this]
	{
		const FVector2D Spot(1000.0, 0.0);
		SwitchFrom = nullptr;
		for (const AFootballerCharacter* P : Game->GetPlayers())
		{
			if (P->Team != Me || P == Game->GetSelectedPlayer(Me) || P->Attributes.Role == EPlayerRole::GK) continue;
			if (!SwitchFrom.IsValid() || UTeamTacticalCoordinator::ReachTime(P, Spot) < UTeamTacticalCoordinator::ReachTime(SwitchFrom.Get(), Spot)) SwitchFrom = P;
		}
	});
	Tap(EKeys::Gamepad_LeftShoulder);
	Changed(TEXT("LB_at_their_free_kick_goes_by_the_spot"), false);
	Scene();
	Note();
	Add([this]
	{
		Controller->OnSwitchPressed();	// not carried out yet when the whistle goes
		Game->SetupQuickRestart(ETouchlineTeam::Sky, FVector(1000.f, 0.f, 0.f), TEXT("FREE KICK"));
	});
	Wait(3);
	Say(TEXT("LB_from_before_the_whistle_is_forgotten"), [this]() -> FString { return Game->GetSelectedPlayer(Me) == SwitchFrom.Get() && !Game->HandPicks[0].bHolds ? FString() : FString(TEXT("switched")); });

	// Presses that used to get lost.
	Scene();
	Note();
	Add([this] { SendKey(EKeys::Gamepad_LeftShoulder, IE_Pressed); SendKey(EKeys::E, IE_Pressed); });
	Add([this] { SendKey(EKeys::Gamepad_LeftShoulder, IE_Released); SendKey(EKeys::E, IE_Released); });
	Changed(TEXT("LB_and_a_tackle_at_once"), true);
	Scene();
	Tap(EKeys::Escape);
	Add([this] { SendKey(EKeys::Gamepad_LeftShoulder, IE_Pressed); });	// and its release never arrives
	Tap(EKeys::Escape);
	Wait(3);
	Note();
	Tap(EKeys::Gamepad_LeftShoulder);
	Changed(TEXT("LB_after_it_was_lost_in_the_menu"), true);
	Add([] { UTouchlineControls::Get().bSwapSticks = true; });
	Add([this] { Controller->ApplyMappingContext(); });
	Scene();
	Stick(1.f, 0.f, 4, true);
	Expect(TEXT("left_stick_when_swapped"), 9);
	Stick(0.f, 0.f, 2, true);
	Add([] { UTouchlineControls::Get().Reset(); });
	Add([this] { Controller->ApplyMappingContext(); });

	// Kick buttons around a restart of one's own.
	auto ThrowIn = [this, Add, Scene]
	{
		Scene();
		Add([this] { Game->SetupQuickRestart(Me, FVector(-1500.f, 3400.f, 0.f), TEXT("THROW IN")); });
	};
	ThrowIn();
	Wait(20);
	Tap(EKeys::Gamepad_FaceButton_Bottom);
	Wait(240);
	Say(TEXT("a_pass_pressed_too_early_is_taken_when_ready"), [this]() -> FString { return Game->Phase == EMatchPhase::Playing ? FString() : FString(TEXT("still waiting")); });
	Scene();
	Add([this] { SendKey(EKeys::Gamepad_FaceButton_Bottom, IE_Pressed); Game->ProbeSetup(Game->GetPlayers()[7], FVector(-1900.f, 0.f, 0.f)); });
	Wait(2);
	Add([this] { Game->SetupQuickRestart(Me, FVector(-1500.f, 3400.f, 0.f), TEXT("THROW IN")); });
	Wait(20);
	Add([this] { SendKey(EKeys::Gamepad_FaceButton_Bottom, IE_Released); });
	Wait(240);
	Say(TEXT("a_kick_from_open_play_is_not_the_throw_in"), [this]() -> FString { return Game->Phase == EMatchPhase::SetPiece ? FString() : FString(TEXT("thrown")); });

	// The goalkeeper with the ball in his hands.
	Scene();
	Add([this, Man]
	{
		Man(0)->ResetForRestart(FVector(-4600.f, 0.f, 0.f), FVector::ForwardVector);
		Game->ProbeSetup(Man(0), FVector(-4550.f, 0.f, 0.f));
		Ball->TakeInHands(Man(0));
		Game->SetSelectedPlayer(Me, Man(0));
	});
	Stick(1.f, 0.f, 240, true);
	Say(TEXT("keeper_stays_in_his_area"), [this, Man]() -> FString { return Ball->OwnerPlayer == Man(0) && TouchlinePitch::IsInPenaltyBox(Me, Man(0)->GetActorLocation()) && Man(0)->GetActorLocation().X > -4000.f ? FString() : Man(0)->GetActorLocation().ToString(); });
	Stick(-1.f, 0.f, 45, true);
	Say(TEXT("keeper_can_walk_back"), [this, Man]() -> FString { return Man(0)->GetActorLocation().X < -3850.f ? FString() : Man(0)->GetActorLocation().ToString(); });
	Stick(0.f, 0.f, 150, true);
	Say(TEXT("keeper_lets_go_after_a_while"), [this, Man]() -> FString { return Ball->OwnerPlayer != Man(0) ? FString() : FString(TEXT("still has it")); });

	// What the player asked for, one after the other, at the easiest level.
	Scene(ECpuDifficulty::Easy);
	Note();
	Tap(EKeys::Gamepad_LeftShoulder);
	Changed(TEXT("easy_LB_while_defending"), true);
	Scene(ECpuDifficulty::Easy);
	Stick(0.71f, 0.71f, 4);
	Expect(TEXT("easy_right_stick_to_a_man"), 10);
	for (const bool bTooFar : { false, true })
	{
		Scene(ECpuDifficulty::Easy);
		Add([this, Man, bTooFar]
		{
			Game->ProbeSetup(Man(7), FVector(-1940.f, 0.f, 0.f));
			if (!bTooFar) return;
			// Nobody near the line but one man the whole pitch away.
			Man(8)->ResetForRestart(FVector(-3000.f, 900.f, 0.f), FVector::ForwardVector);
			Man(9)->ResetForRestart(FVector(4800.f, 0.f, 0.f), FVector::ForwardVector);
		});
		Stick(1.f, 0.f, 3, true);
		Add([this] { SendKey(EKeys::Gamepad_FaceButton_Bottom, IE_Pressed); });
		Stick(1.f, 0.f, 8, true);
		Add([this] { SendKey(EKeys::Gamepad_FaceButton_Bottom, IE_Released); });
		Stick(1.f, 0.f, 20, true);
		Stick(0.f, 0.f, 100, true);
		Say(bTooFar ? TEXT("easy_pass_out_of_range_goes_to_the_next_man") : TEXT("easy_pass_to_a_man_in_range"), [this, Man, bTooFar]() -> FString
		{
			const AFootballerCharacter* Owner = Ball->OwnerPlayer;
			return Owner == Man(bTooFar ? 10 : 9) ? FString() : Owner ? FString::Printf(TEXT("man %d has it"), Owner->PlayerId) : FString(TEXT("nobody has it"));
		});
	}
	for (const float Way : { -1.f, 1.f })
	{
		Scene(ECpuDifficulty::Easy);
		Add([this] { StagePenalty(ETouchlineTeam::Sky); PenaltyWent = 0.f; });
		Stick(Way, 0.f, 90, true);
		Add([this, Way] { TakePicture(Way < 0.f ? TEXT("penalty_hint_left") : TEXT("penalty_hint_right")); });
		for (int32 i = 0; i < 240; ++i)
		{
			Stick(Way, 0.f, 1, true);
			Add([this] { NoteDive(); });
		}
		Say(Way < 0.f ? TEXT("easy_penalty_dive_left") : TEXT("easy_penalty_dive_right"), [this, Way]() -> FString { return PenaltyWent * Way > 60.f ? FString() : FString::Printf(TEXT("%.0f cm"), PenaltyWent); });
		Stick(0.f, 0.f, 2, true);
	}

	// Controls saved when switching was on the right shoulder by default, and by choice.
	auto ReadBack = [this](bool bOld)
	{
		UTouchlineControls& Profile = UTouchlineControls::Get();
		Profile.Bindings[static_cast<int32>(ETouchlineBind::Switch)].Pad = EKeys::Gamepad_RightShoulder;
		Profile.NoteKeys();
		if (bOld) Profile.SavedKeys.Remove(TEXT("ChosenSinceLB"));
		Profile.LoadBindings();
	};
	for (const bool bOld : { true, false })
	{
		Add([ReadBack, bOld] { ReadBack(bOld); });
		Say(bOld ? TEXT("old_default_RB_moves_to_LB") : TEXT("chosen_RB_stays"), [bOld]() -> FString
		{
			const FKey Pad = UTouchlineControls::Get().Bindings[static_cast<int32>(ETouchlineBind::Switch)].Pad;
			return Pad == (bOld ? EKeys::Gamepad_LeftShoulder : EKeys::Gamepad_RightShoulder) ? FString() : Pad.ToString();
		});
	}
	Add([] { UTouchlineControls::Get().Reset(); });
	Add([this] { Controller->ApplyMappingContext(); });
}
