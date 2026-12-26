// Rebinding, played through the keys themselves: the menus, the match afterwards, and the rumble.
#include "TouchlineProbe.h"
#include "BroadcastCameraActor.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineControls.h"
#include "TouchlineGameMode.h"
#include "TouchlineHUD.h"
#include "TouchlinePlayerController.h"
#include "Dom/JsonObject.h"
#include "InputKeyEventArgs.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"

void UTouchlineProbeSubsystem::SendKey(FKey Key, EInputEvent Event)
{
	Controller->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0), Key, Event, Event == IE_Released ? 0.f : 1.f, false, FPlatformTime::Cycles64()));
}

void UTouchlineProbeSubsystem::PlanBinds()
{
	using EBind = ETouchlineBind;
	auto Send = [this](FKey Key, EInputEvent Event) { BindSteps.Add([this, Key, Event]() { SendKey(Key, Event); }); };
	auto Tap = [Send](FKey Key, int32 Times = 1) { while (Times-- > 0) { Send(Key, IE_Pressed); Send(Key, IE_Released); } };
	auto Wait = [this](int32 Frames) { BindSteps.Add([this, Frames]() { BindWait = Frames; }); };
	auto Expect = [this](const TCHAR* Name, TFunction<FString()> Got, const FString& Want)
	{
		BindSteps.Add([this, Name, Got, Want]()
		{
			const FString Value = Got();
			Report->SetStringField(Name, Value == Want ? FString(TEXT("right")) : FString::Printf(TEXT("WRONG: %s, not %s"), *Value, *Want));
		});
	};
	auto Bound = [](EBind Action, int32 Column)
	{
		return [Action, Column]() -> FString
		{
			for (FTouchlineBinding Row : UTouchlineControls::Get().Rows()) if (Row.Action == Action) return Row.Slot(Column).ToString();
			return FString();
		};
	};
	auto Menu = [this]() -> FString { return Cast<ATouchlineHUD>(Controller->GetHUD())->IsMenuOpen() ? TEXT("open") : TEXT("closed"); };
	auto Charging = [this]() -> FString { return !Controller->bIsChargingKick ? FString(TEXT("nothing")) : StaticEnum<EKickKind>()->GetNameStringByValue(static_cast<int64>(Controller->ChargingKickKind)); };
	auto Hold = [&](const TCHAR* Name, FKey Key, const FString& Want)
	{
		BindSteps.Add([this]()
		{
			AFootballerCharacter* Mine = Game->GetPlayers()[9];
			Mine->ResetForRestart(FVector(-500.f, 0.f, 0.f), FVector::ForwardVector);
			Controller->ResetMatchInput();
			Game->ProbeSetup(Mine, FVector(-440.f, 0.f, 0.f));
		});
		Send(Key, IE_Pressed);
		Wait(4);
		Expect(Name, Charging, Want);
		Send(Key, IE_Released);
		Wait(25);
	};

	BindSteps.Add([]() { UTouchlineControls::Get().Reset(); });
	Hold(TEXT("default_pass"), EKeys::J, TEXT("Pass"));
	Hold(TEXT("default_pass_on_the_pad"), EKeys::Gamepad_FaceButton_Bottom, TEXT("Pass"));

	// A controller that goes quiet stops the match, but only the one being played with. Reported as Windows does.
	auto Unplug = [&](int32 Device)
	{
		BindSteps.Add([Device]()
		{
			IPlatformInputDeviceMapper& Mapper = IPlatformInputDeviceMapper::Get();
			Mapper.Internal_MapInputDeviceToUser(FInputDeviceId::CreateFromInternalId(Device), Mapper.GetUserForUnpairedInputDevices(), EInputDeviceConnectionState::Disconnected);
		});
		Wait(3);
	};
	Tap(EKeys::Gamepad_RightThumbstick);
	Unplug(3);
	Expect(TEXT("another_controller_may_go"), Menu, TEXT("closed"));
	Unplug(0);
	Expect(TEXT("lost_controller_pauses"), Menu, TEXT("open"));
	Tap(EKeys::Escape);
	Wait(3);
	Tap(EKeys::B);
	Unplug(0);
	Expect(TEXT("not_while_on_the_keyboard"), Menu, TEXT("closed"));

	// Pausing on the run leaves the menu where it opens.
	auto Row = [this]() -> FString { return LexToString(Cast<ATouchlineHUD>(Controller->GetHUD())->Selection); };
	auto Axis = [this](FKey Key, float Value)
	{
		BindSteps.Add([this, Key, Value]() { Controller->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0), Key, Value, 1.f / 60.f, 1, FPlatformTime::Cycles64())); });
	};
	Axis(EKeys::Gamepad_LeftY, 1.f);
	Wait(3);
	Tap(EKeys::Gamepad_Special_Right);
	Axis(EKeys::Gamepad_LeftY, 1.f);
	Wait(5);
	Expect(TEXT("held_stick_leaves_the_menu_alone"), Row, TEXT("0"));
	Axis(EKeys::Gamepad_LeftY, 0.f);
	Wait(3);
	Axis(EKeys::Gamepad_LeftY, -1.f);
	Wait(3);
	Expect(TEXT("then_it_moves_it"), Row, TEXT("1"));
	Axis(EKeys::Gamepad_LeftY, 0.f);
	Tap(EKeys::Escape);
	Wait(3);

	// Pause on a trigger, which reports itself twice.
	auto PauseOn = [&](FKey Key)
	{
		BindSteps.Add([this, Key]()
		{
			UTouchlineControls& Profile = UTouchlineControls::Get();
			FString Note;
			for (int32 I = 0; I < Profile.Rows().Num(); ++I) if (Profile.Rows()[I].Action == EBind::Pause) { Profile.Change(I, 2, Key, Note); break; }
			Controller->ApplyMappingContext();
		});
		Wait(3);
	};
	PauseOn(EKeys::Gamepad_LeftTrigger);
	Axis(EKeys::Gamepad_LeftTriggerAxis, 0.2f);
	Send(EKeys::Gamepad_LeftTrigger, IE_Pressed);
	Wait(2);
	Axis(EKeys::Gamepad_LeftTriggerAxis, 1.f);
	Wait(3);
	Expect(TEXT("trigger_pauses_and_stays"), Menu, TEXT("open"));
	Axis(EKeys::Gamepad_LeftTriggerAxis, 0.f);
	Send(EKeys::Gamepad_LeftTrigger, IE_Released);
	Tap(EKeys::Escape);
	Wait(3);
	Tap(EKeys::Escape);
	Wait(3);
	Axis(EKeys::Gamepad_LeftTriggerAxis, 1.f);
	Send(EKeys::Gamepad_LeftTrigger, IE_Pressed);
	Wait(3);
	Expect(TEXT("trigger_resumes_at_once"), Menu, TEXT("closed"));
	Axis(EKeys::Gamepad_LeftTriggerAxis, 0.f);
	Send(EKeys::Gamepad_LeftTrigger, IE_Released);
	BindSteps.Add([this]() { UTouchlineControls::Get().Reset(); Controller->ApplyMappingContext(); });
	Wait(3);

	Tap(EKeys::Escape);
	Wait(3);
	Expect(TEXT("escape_pauses"), Menu, TEXT("open"));
	Tap(EKeys::Down, 4);
	Tap(EKeys::Enter);
	Tap(EKeys::Down, 10);	// switch
	Wait(3);
	BindSteps.Add([this]() { TakePicture(TEXT("controls_switch")); });
	Wait(3);
	Tap(EKeys::Up, 4);		// pass
	Tap(EKeys::Enter);
	Tap(EKeys::T);
	Expect(TEXT("pass_on_T"), Bound(EBind::Pass, 0), TEXT("T"));
	Tap(EKeys::Enter);
	Tap(EKeys::K);
	Expect(TEXT("pass_on_K"), Bound(EBind::Pass, 0), TEXT("K"));
	Expect(TEXT("shoot_swapped_to_T"), Bound(EBind::Shoot, 0), TEXT("T"));
	Tap(EKeys::Enter);
	Tap(EKeys::Escape);
	Expect(TEXT("escape_cancels"), Bound(EBind::Pass, 0), TEXT("K"));
	Expect(TEXT("and_stays_on_the_screen"), Menu, TEXT("open"));
	Tap(EKeys::Right);
	Tap(EKeys::Delete);
	Expect(TEXT("second_key_cleared"), Bound(EBind::Pass, 1), TEXT("None"));
	Tap(EKeys::Right);
	Tap(EKeys::Gamepad_FaceButton_Bottom);
	Tap(EKeys::Gamepad_LeftThumbstick);
	Expect(TEXT("pad_pass_on_the_stick"), Bound(EBind::Pass, 2), EKeys::Gamepad_LeftThumbstick.ToString());
	Tap(EKeys::Gamepad_FaceButton_Top);
	Expect(TEXT("pad_pass_cannot_be_cleared"), Bound(EBind::Pass, 2), EKeys::Gamepad_LeftThumbstick.ToString());
	Tap(EKeys::Gamepad_DPad_Up, 2);	// sprint
	Tap(EKeys::Gamepad_FaceButton_Bottom);
	Tap(EKeys::Gamepad_LeftShoulder);
	Expect(TEXT("sprint_on_the_shoulder"), Bound(EBind::Sprint, 2), EKeys::Gamepad_LeftShoulder.ToString());
	Expect(TEXT("switch_swapped_to_the_trigger"), Bound(EBind::Switch, 2), EKeys::Gamepad_RightTrigger.ToString());
	BindSteps.Add([this]() { TakePicture(TEXT("controls_changed")); });
	BindSteps.Add([this]()
	{
		// Written to a file of its own and read back, as after a restart.
		const FString File = FPaths::ConvertRelativePathToFull(OutPath.EndsWith(TEXT(".json")) ? OutPath + TEXT(".ini") : OutPath / TEXT("controls.ini"));
		UTouchlineControls& Profile = UTouchlineControls::Get();
		Profile.Vibration = 1;
		Profile.Difficulty = ECpuDifficulty::Easy;
		Profile.NoteKeys();
		Profile.SaveConfig(CPF_Config, *File);
		Profile.Reset();
		Profile.Difficulty = ECpuDifficulty::Normal;
		Profile.SavedKeys.Reset();
		GConfig->UnloadFile(File);
		Profile.LoadConfig(Profile.GetClass(), *File);
		Profile.LoadBindings();
		Report->SetNumberField(TEXT("vibration_read_back"), Profile.Vibration);
		Report->SetNumberField(TEXT("difficulty_read_back"), static_cast<int32>(Profile.Difficulty));
	});
	Expect(TEXT("damaged_difficulty_is_mended"), []() -> FString
	{
		UTouchlineControls& Profile = UTouchlineControls::Get();
		TGuardValue<ECpuDifficulty> Keep(Profile.Difficulty, static_cast<ECpuDifficulty>(9));
		Profile.LoadBindings();
		return LexToString(static_cast<int32>(Profile.Difficulty));
	}, TEXT("1"));
	Expect(TEXT("read_back_pass"), Bound(EBind::Pass, 0), TEXT("K"));
	Expect(TEXT("read_back_cleared"), Bound(EBind::Pass, 1), TEXT("None"));
	Expect(TEXT("read_back_pad"), Bound(EBind::Sprint, 2), EKeys::Gamepad_LeftShoulder.ToString());
	Tap(EKeys::Gamepad_FaceButton_Right);
	Expect(TEXT("back_to_pause"), Menu, TEXT("open"));
	Tap(EKeys::Escape);
	Wait(3);
	Expect(TEXT("escape_resumes"), Menu, TEXT("closed"));

	Hold(TEXT("K_passes"), EKeys::K, TEXT("Pass"));
	Hold(TEXT("T_shoots"), EKeys::T, TEXT("Shoot"));
	Hold(TEXT("J_does_nothing"), EKeys::J, TEXT("nothing"));
	Hold(TEXT("stick_click_passes"), EKeys::Gamepad_LeftThumbstick, TEXT("Pass"));
	Hold(TEXT("A_does_nothing"), EKeys::Gamepad_FaceButton_Bottom, TEXT("nothing"));
	Send(EKeys::Gamepad_LeftShoulder, IE_Pressed);
	Wait(4);
	Expect(TEXT("shoulder_sprints"), [this]() -> FString { return Controller->CurrentInputState.Sprint > 0.9f ? TEXT("sprint") : TEXT("no sprint"); }, TEXT("sprint"));
	Send(EKeys::Gamepad_LeftShoulder, IE_Released);

	auto Knock = [&](const TCHAR* Name, FKey Last, TFunction<void(AFootballerCharacter*, AFootballerCharacter*)> What, const FString& Want)
	{
		Tap(Last);
		Wait(30);
		BindSteps.Add([this, What]()
		{
			AFootballerCharacter* Mine = Game->GetPlayers()[9];
			AFootballerCharacter* Other = Game->GetPlayers()[18];
			Mine->ResetForRestart(FVector(-500.f, 0.f, 0.f), FVector::ForwardVector);
			Other->ResetForRestart(FVector(-380.f, 0.f, 0.f), -FVector::ForwardVector);
			Game->ProbeSetup(Mine, FVector(-440.f, 0.f, 0.f));
			Controller->StopRumble();
			What(Mine, Other);
		});
		Expect(Name, [this]() -> FString { return Controller->RumbleHandle != 0 ? TEXT("rumble") : TEXT("still"); }, Want);
	};
	auto Won = [this](AFootballerCharacter* Mine, AFootballerCharacter* Other) { Ball->SetPossession(Other); Game->PokeBall(Mine, true); };
	auto Stood = [this](AFootballerCharacter* Mine, AFootballerCharacter* Other) { Ball->SetPossession(Other); Game->PokeBall(Mine, false); };
	auto Lost = [this](AFootballerCharacter*, AFootballerCharacter* Other) { Game->PokeBall(Other, false); };
	Knock(TEXT("slide_won_rumbles"), EKeys::Gamepad_RightShoulder, Won, TEXT("rumble"));
	Knock(TEXT("standing_tackle_rumbles"), EKeys::Gamepad_RightShoulder, Stood, TEXT("rumble"));
	Knock(TEXT("being_tackled_rumbles"), EKeys::Gamepad_RightShoulder, Lost, TEXT("rumble"));
	Knock(TEXT("not_with_the_keyboard"), EKeys::B, Won, TEXT("still"));
	BindSteps.Add([]() { UTouchlineControls::Get().Vibration = 0; });
	Knock(TEXT("not_when_off"), EKeys::Gamepad_RightShoulder, Won, TEXT("still"));

	// One action with the ball and one without it on the same button, chosen in the menu like any other.
	const FKey A = EKeys::Gamepad_FaceButton_Bottom, B = EKeys::Gamepad_FaceButton_Right, X = EKeys::Gamepad_FaceButton_Left, Y = EKeys::Gamepad_FaceButton_Top;
	BindSteps.Add([this]() { UTouchlineControls::Get().Reset(); Controller->ApplyMappingContext(); });
	Wait(3);
	Tap(EKeys::Escape);
	Wait(3);
	Tap(EKeys::Down, 4);
	Tap(EKeys::Enter);
	Tap(EKeys::Down, 11);	// standing tackle
	BindSteps.Add([this]() { Cast<ATouchlineHUD>(Controller->GetHUD())->BindColumn = 2; });
	Tap(A);
	Tap(A);
	Expect(TEXT("tackle_shares_A"), Bound(EBind::Tackle, 2), A.ToString());
	Expect(TEXT("pass_keeps_A"), Bound(EBind::Pass, 2), A.ToString());
	Wait(3);
	BindSteps.Add([this]() { TakePicture(TEXT("controls_shared")); });
	Wait(3);
	Tap(EKeys::Escape);
	Tap(EKeys::Escape);
	Wait(3);
	Expect(TEXT("shared_menu_closed"), Menu, TEXT("closed"));

	auto Bind = [&](EBind Action, int32 Column, FKey Key)
	{
		BindSteps.Add([this, Action, Column, Key]()
		{
			FString Note;
			UTouchlineControls::Get().Change(static_cast<int32>(Action), Column, Key, Note);
			Controller->ApplyMappingContext();
		});
		Wait(3);
	};
	Bind(EBind::Switch, 2, Y);
	Bind(EBind::Slide, 2, B);
	Bind(EBind::Jockey, 2, X);
	Bind(EBind::Switch, 0, EKeys::J);
	Expect(TEXT("all_four_shared"), [Bound]() -> FString
	{
		return Bound(EBind::Through, 2)() + Bound(EBind::Switch, 2)() + Bound(EBind::Shoot, 2)() + Bound(EBind::Slide, 2)() + Bound(EBind::Lob, 2)() + Bound(EBind::Jockey, 2)() + Bound(EBind::Pass, 0)() + Bound(EBind::Switch, 0)();
	}, Y.ToString() + Y.ToString() + B.ToString() + B.ToString() + X.ToString() + X.ToString() + TEXT("JJ"));
	BindSteps.Add([]()
	{
		UTouchlineControls& Profile = UTouchlineControls::Get();
		Profile.NoteKeys();
		Profile.LoadBindings();
	});
	Expect(TEXT("sharing_is_remembered"), [Bound]() -> FString { return Bound(EBind::Tackle, 2)() + Bound(EBind::Switch, 2)() + Bound(EBind::Switch, 0)(); }, A.ToString() + Y.ToString() + TEXT("J"));

	enum { Ours, Theirs, TheirPass, OurRebound, TheirRebound };
	auto Press = [&](const TCHAR* Name, FKey Key, int32 Who, const TCHAR* Want)
	{
		BindSteps.Add([this, Who]()
		{
			AFootballerCharacter* Mine = Game->GetPlayers()[9];
			AFootballerCharacter* Other = Game->GetPlayers()[18];
			Mine->ResetForRestart(FVector(-500.f, 0.f, 0.f), FVector::ForwardVector);
			Other->ResetForRestart(FVector(Who == TheirPass ? 600.f : -330.f, 0.f, 0.f), -FVector::ForwardVector);
			Controller->ResetMatchInput();
			Game->ProbeSetup(Who == Ours ? Mine : Who == Theirs ? Other : nullptr, FVector(Who == TheirPass ? 500.f : -430.f, 0.f, 0.f));
			Game->SetSelectedPlayer(ETouchlineTeam::Coral, Mine);
			Mine->TackleCooldown = 0.f;
			Mine->bSlideLunge = false;
			if (Who == OurRebound) Ball->LastTouchPlayer = Mine;
			if (Who == TheirPass || Who == TheirRebound) Ball->LastTouchPlayer = Other;
			if (Who == TheirPass)
			{
				Ball->bHasActivePass = true;
				Ball->PassTeam = ETouchlineTeam::Sky;
				Ball->IntendedReceiver = Game->GetPlayers()[19];
			}
		});
		Send(Key, IE_Pressed);
		Wait(2);
		Expect(Name, [this, Charging]() -> FString
		{
			const AFootballerCharacter* Mine = Game->GetPlayers()[9];
			FString Did = Controller->bIsChargingKick ? Charging() : FString();
			if (Mine->TackleCooldown > 0.f) Did += Mine->bSlideLunge ? TEXT("Slide") : TEXT("Tackle");
			if (Game->GetSelectedPlayer(ETouchlineTeam::Coral) != Mine) Did += TEXT("Switch");
			if (Controller->CurrentInputState.bJockeyOrFinesse) Did += TEXT("Jockey");
			return Did;
		}, Want);
		Send(Key, IE_Released);
		Wait(25);
	};
	Press(TEXT("shared_A_ours"), A, Ours, TEXT("Pass"));
	Press(TEXT("shared_A_theirs"), A, Theirs, TEXT("Tackle"));
	Press(TEXT("shared_A_our_rebound"), A, OurRebound, TEXT("Pass"));
	Press(TEXT("shared_Y_ours"), Y, Ours, TEXT("Through"));
	Press(TEXT("shared_Y_theirs"), Y, Theirs, TEXT("Switch"));
	Press(TEXT("shared_Y_their_pass"), Y, TheirPass, TEXT("Switch"));
	Press(TEXT("shared_B_ours"), B, Ours, TEXT("Shoot"));
	Press(TEXT("shared_B_theirs"), B, Theirs, TEXT("Slide"));
	Press(TEXT("shared_B_their_rebound"), B, TheirRebound, TEXT("Shoot"));
	Press(TEXT("shared_X_ours"), X, Ours, TEXT("Lob"));
	Press(TEXT("shared_X_theirs"), X, Theirs, TEXT("Jockey"));
	Press(TEXT("shared_J_ours"), EKeys::J, Ours, TEXT("Pass"));
	Press(TEXT("shared_J_theirs"), EKeys::J, Theirs, TEXT("Switch"));
	Press(TEXT("own_key_tackles_still"), EKeys::E, Theirs, TEXT("Tackle"));

	// Whatever cannot share still changes places, and nobody is left with a button that somebody else has.
	Bind(EBind::Camera, 2, A);
	Expect(TEXT("camera_takes_a_shared_button"), [Bound]() -> FString { return Bound(EBind::Camera, 2)() + Bound(EBind::Pass, 2)() + Bound(EBind::Tackle, 2)(); },
		A.ToString() + EKeys::Gamepad_Special_Left.ToString() + EKeys::Gamepad_Special_Left.ToString());
	Bind(EBind::Tackle, 2, A);
	Expect(TEXT("it_does_not_take_the_partners"), [Bound]() -> FString { return Bound(EBind::Tackle, 2)() + Bound(EBind::Camera, 2)() + Bound(EBind::Pass, 2)(); },
		A.ToString() + TEXT("None") + EKeys::Gamepad_Special_Left.ToString());
	Bind(EBind::Switch, 2, EKeys::Gamepad_Special_Right);
	Expect(TEXT("pause_is_not_lost"), [Bound]() -> FString { return Bound(EBind::Switch, 2)() + Bound(EBind::Pause, 2)(); }, Y.ToString() + EKeys::Gamepad_Special_Right.ToString());
	Bind(EBind::Slide, 2, Y);
	Expect(TEXT("two_defending_ones_swap"), [Bound]() -> FString { return Bound(EBind::Slide, 2)() + Bound(EBind::Switch, 2)() + Bound(EBind::Through, 2)() + Bound(EBind::Shoot, 2)(); },
		Y.ToString() + B.ToString() + Y.ToString() + B.ToString());
	Expect(TEXT("damaged_double_is_mended"), [Bound]() -> FString
	{
		UTouchlineControls& Profile = UTouchlineControls::Get();
		Profile.Reset();
		Profile.Bindings[static_cast<int32>(EBind::Sprint)].Pad = EKeys::Gamepad_FaceButton_Bottom;
		Profile.NoteKeys();
		Profile.LoadBindings();
		return Bound(EBind::Sprint, 2)() + Bound(EBind::Pass, 2)();
	}, EKeys::Gamepad_RightTrigger.ToString() + A.ToString());
	BindSteps.Add([this]() { UTouchlineControls::Get().Reset(); UTouchlineControls::Get().Vibration = 0; Controller->ApplyMappingContext(); });
	Wait(3);

	// The difficulty chosen in the menu is the one played, also in a rematch and after a visit to the title.
	auto Played = [this]() -> FString { return StaticEnum<ECpuDifficulty>()->GetNameStringByValue(static_cast<int64>(Game->CpuDifficulty)); };
	auto ToSetup = [&]()
	{
		Tap(EKeys::Escape);
		Wait(3);
		Tap(EKeys::Down, 6);	// main menu
		Tap(EKeys::Enter);
		Wait(3);
		Tap(EKeys::Enter);		// against the computer
	};
	ToSetup();
	Tap(EKeys::Down);
	Tap(EKeys::Left);
	Tap(EKeys::Up);
	Tap(EKeys::Enter);
	Wait(3);
	Expect(TEXT("kick_off_starts"), Menu, TEXT("closed"));
	Expect(TEXT("easy_is_played"), Played, TEXT("Easy"));
	Tap(EKeys::Escape);
	Wait(3);
	Tap(EKeys::Down, 5);	// restart
	Tap(EKeys::Enter);
	Wait(3);
	Expect(TEXT("easy_in_the_rematch"), Played, TEXT("Easy"));
	ToSetup();
	Expect(TEXT("title_match_is_even"), Played, TEXT("Normal"));
	Tap(EKeys::Enter);
	Wait(3);
	Expect(TEXT("easy_after_the_title"), Played, TEXT("Easy"));
	BindSteps.Add([]() { UTouchlineControls::Get().Reset(); });
}

void UTouchlineProbeSubsystem::TickBinds()
{
	if (BindSteps.IsEmpty())
	{
		Game->bTeamIsBot[0] = false;
		if (Mode == EMode::Binds) PlanBinds();
		else PlanSwitching();
	}
	if (BindWait-- > 0) return;
	BindWait = 0;
	if (BindStep < BindSteps.Num()) BindSteps[BindStep++]();
	else Finish();
}
