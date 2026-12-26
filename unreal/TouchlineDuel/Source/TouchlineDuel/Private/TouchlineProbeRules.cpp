// Rules: awkward moments of a match, staged one after the other. Each has to come out right within a time limit.
#include "TouchlineProbe.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"
#include "Dom/JsonObject.h"
#include "EnhancedInputSubsystems.h"
#include "Engine/LocalPlayer.h"
#include "InputActionValue.h"

namespace
{
	constexpr int32 CoralForward = 9, SkyKeeper = 11, SkyBack = 13, SkyForward = 20;
	constexpr float RadiusCm = TouchlinePitch::BallRadiusCm;
	constexpr ETouchlineTeam Me = ETouchlineTeam::Coral;
}

void UTouchlineProbeSubsystem::BuildRulesCases()
{
	auto Add = [this](const FString& Name, float Limit, TFunction<void()> Begin, TFunction<ERuling()> Watch)
	{
		RulesCases.Add({ Name, Limit, MoveTemp(Begin), MoveTemp(Watch) });
	};
	auto Player = [this](int32 Index) { return Game->GetPlayers()[Index].Get(); };
	auto Playing = [this]() { return Game->Phase == EMatchPhase::Playing; };
	// Live play with the ball on its way, last played by this man.
	auto Send = [this](const FVector& From, const FVector& Velocity, AFootballerCharacter* By, bool bShot = false)
	{
		Game->ProbeSetup(nullptr, From);
		Ball->ReleaseForKick(From, Velocity, FVector::ZeroVector, bShot, false, By);
	};
	auto SendOff = [this](AFootballerCharacter* Offender, AFootballerCharacter* Victim)
	{
		Offender->YellowCards = 1;
		Game->CommitFoul(Offender, Victim, true, true);
	};

	Add(TEXT("goal_kick_without_the_keeper"), 14.f, [=, this]
	{
		SendOff(Player(SkyKeeper), Player(CoralForward));
		Send(FVector(TouchlinePitch::HalfLengthCm - 50.f, 900.f, RadiusCm), FVector(1500.f, 0.f, 0.f), Player(CoralForward));
	}, [=, this]
	{
		if (RulesTime < 0.5f) return ERuling::Open;
		if (!Playing()) return ERuling::Open;
		int32 Keepers = 0;
		for (const AFootballerCharacter* P : Game->GetPlayers()) Keepers += P->Team == ETouchlineTeam::Sky && !P->bSentOff && P->Attributes.Role == EPlayerRole::GK;
		return Keepers == 1 ? ERuling::Right : ERuling::Wrong;
	});

	// Thrown by either side on either touchline: it has to come in and stay in for a second.
	for (int32 i = 0; i < 6; ++i)
	{
		const float Side = i % 2 ? 1.f : -1.f;
		const int32 By = i < 3 ? CoralForward : SkyForward;
		Add(FString::Printf(TEXT("throw_in_%d"), i), 14.f, [=, this]
		{
			Send(FVector(-3000.f + 1200.f * i, Side * 3380.f, RadiusCm), FVector(0.f, Side * 900.f, 0.f), Player(By));
			RulesCount = EventCounts.FindRef(TEXT("Restart: THROW IN"));
			RulesSince = 0.f;
		}, [=, this]
		{
			if (EventCounts.FindRef(TEXT("Restart: THROW IN")) > RulesCount + 1) return ERuling::Wrong;
			RulesSince = RulesTime > 0.5f && Playing() ? RulesSince + 1.f / FrameRate : 0.f;
			return RulesSince > 1.2f ? ERuling::Right : ERuling::Open;
		});
	}

	Add(TEXT("taker_was_chasing_the_ball"), 9.f, [=, this]
	{
		// Stopped with everybody on his way to a loose ball.
		Send(FVector(300.f, 0.f, RadiusCm), FVector(200.f, 300.f, 0.f), Player(CoralForward));
		for (AFootballerCharacter* P : Game->GetPlayers()) P->bChasingBall = true;
		Game->SetupQuickRestart(ETouchlineTeam::Sky, FVector(300.f, 0.f, 0.f), TEXT("FOUL · FREE KICK"));
	}, [=, this]
	{
		return Playing() ? ERuling::Right : ERuling::Open;
	});

	Add(TEXT("cut_back_to_a_man_behind_the_ball"), 1.f, [=, this]
	{
		// He will be onside when it is struck, though he is ahead of the ball now.
		for (int32 i = 12; i < 22; ++i) Player(i)->ResetForRestart(FVector(i < 16 ? 3800.f : 1000.f, -2600.f + 200.f * i, 90.f), -FVector::ForwardVector);
		Player(CoralForward)->ResetForRestart(FVector(4500.f, 1500.f, 90.f), FVector::ForwardVector);
		Player(8)->ResetForRestart(FVector(4250.f, 0.f, 90.f), FVector::ForwardVector);
		Player(7)->ResetForRestart(FVector(3700.f, 100.f, 90.f), FVector::ForwardVector);
		Send(FVector(3500.f, 1500.f, RadiusCm), FVector(1500.f, 0.f, 0.f), Player(7));
	}, [=, this]
	{
		TArray<AFootballerCharacter*> Everyone;
		for (const auto& P : Game->GetPlayers()) Everyone.Add(P);
		const AFootballerCharacter* To = Player(CoralForward)->FindReceiver(EKickKind::Pass, FVector2D(-250.f, -1500.f).GetSafeNormal(), 0.5f, Ball, Everyone);
		return To == Player(8) ? ERuling::Right : ERuling::Wrong;
	});

	Add(TEXT("goal_into_the_side_netting"), 3.f, [=, this]
	{
		Player(SkyKeeper)->SetActorLocation(FVector(TouchlinePitch::HalfLengthCm - 60.f, -350.f, 90.f));
		Send(FVector(TouchlinePitch::HalfLengthCm - 1.f, 341.f, 100.f), FVector(1600.f, 1900.f, 0.f), Player(CoralForward), true);
	}, [=, this]
	{
		return Playing() ? ERuling::Open : Game->CoralScore == 1 ? ERuling::Right : ERuling::Wrong;
	});

	Add(TEXT("full_time_lets_a_late_shot_in"), 12.f, [=, this]
	{
		Send(FVector(TouchlinePitch::HalfLengthCm - 900.f, 0.f, 60.f), FVector(2600.f, 850.f, 150.f), Player(CoralForward), true);
		Player(SkyKeeper)->SetActorLocation(FVector(TouchlinePitch::HalfLengthCm - 60.f, -350.f, 90.f));
		Game->RemainingClockSeconds = 0.f;
		Game->AddedTime = 7.9f;
	}, [=, this]
	{
		if (Game->Phase != EMatchPhase::Ended) return ERuling::Open;
		return Game->CoralScore == 1 ? ERuling::Right : ERuling::Wrong;
	});

	Add(TEXT("tackle_leaves_a_team_mate_the_ball"), 1.f, [=, this]
	{
		const FVector Spot(-2500.f, 2200.f, 0.f);
		Player(SkyForward)->ResetForRestart(Spot + FVector(30.f, 0.f, 90.f), -FVector::ForwardVector);
		Player(7)->ResetForRestart(Spot + FVector(-110.f, 0.f, 90.f), FVector::ForwardVector);
		Player(CoralForward)->ResetForRestart(Spot + FVector(-10.f, 60.f, 90.f), FVector(0.f, -1.f, 0.f));
		Game->ProbeSetup(Player(SkyForward), Spot);
		RulesCount = Player(7)->TryTackle(false, FVector2D(1.f, 0.f), Ball, Game);
		Ball->SetPossession(Player(CoralForward));
	}, [=, this]
	{
		if (!RulesCount || Ball->LastTouchPlayer == Player(7)) return ERuling::Wrong;
		return RulesTime > 0.5f ? ERuling::Right : ERuling::Open;
	});

	Add(TEXT("feint_does_not_become_a_slide"), 1.f, [=, this]
	{
		Game->ProbeSetup(Player(CoralForward), Player(CoralForward)->GetActorLocation());
		Player(CoralForward)->SkillCooldown = 1.f;
		Controller->OnSlideOrFeintPressed();
		RulesCount = 0;
	}, [=, this]
	{
		if (++RulesCount == 3)
		{
			Ball->ReleaseForKick(Ball->GetActorLocation(), FVector(300.f, 0.f, 0.f), FVector::ZeroVector, false, false, Player(SkyBack));
			Game->SetSelectedPlayer(ETouchlineTeam::Coral, Player(CoralForward));
		}
		if (Player(CoralForward)->CurrentMotion == EFootballerMotion::SlideTackle) return ERuling::Wrong;
		return RulesTime > 0.4f ? ERuling::Right : ERuling::Open;
	});

	Add(TEXT("team_mate_challenges_when_the_person_runs_off"), 2.f, [=, this]
	{
		const FVector Spot(-2500.f, 2200.f, 0.f);
		Player(SkyForward)->ResetForRestart(Spot + FVector(60.f, 0.f, 90.f), -FVector::ForwardVector);
		Player(5)->ResetForRestart(Spot + FVector(-350.f, 0.f, 90.f), FVector::ForwardVector);
		Player(7)->ResetForRestart(Spot + FVector(200.f, -600.f, 90.f), FVector::ForwardVector);
		Game->ProbeSetup(Player(SkyForward), Spot);
	}, [=, this]
	{
		Game->SetSelectedPlayer(ETouchlineTeam::Coral, Player(7));
		if (auto* Input = Controller->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
		{
			Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(FVector2D(0.f, 1.f)), {}, {});	// up the picture, away from the ball
		}
		if (RulesTime < 0.3f) return ERuling::Open;
		const AFootballerCharacter* Presser = Game->TacticalCoordinator->GetContext(ETouchlineTeam::Coral).Presser;
		return Presser && Presser != Player(7) ? ERuling::Right : ERuling::Wrong;
	});

	Add(TEXT("shielding_takes_the_ball_away"), 2.5f, [=, this]
	{
		const FVector Spot(-2500.f, 2200.f, 0.f);
		Player(CoralForward)->ResetForRestart(Spot + FVector(0.f, 0.f, 90.f), FVector::ForwardVector);
		Player(SkyForward)->ResetForRestart(Spot + FVector(230.f, 0.f, 90.f), -FVector::ForwardVector);
		Game->ProbeSetup(Player(CoralForward), Spot + FVector(55.f, 0.f, 0.f));
		RulesSince = 0.f;
	}, [=, this]
	{
		AFootballerCharacter* Mine = Player(CoralForward);
		AFootballerCharacter* Other = Player(SkyForward);
		Other->TackleCooldown = Other->ActionCooldown = 1.f;
		if (auto* Input = Controller->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
		{
			Input->InjectInputForAction(Controller->JockeyFinesseAction, FInputActionValue(true), {}, {});
		}
		const FVector2D ToBall(Ball->GetActorLocation() - Mine->GetActorLocation()), ToOther(Other->GetActorLocation() - Mine->GetActorLocation());
		const bool bSafe = Ball->OwnerPlayer == Mine && FVector2D::DotProduct(ToBall, ToOther) < 0.0;
		RulesSince = bSafe ? RulesSince + 1.f / 60.f : 0.f;
		return RulesSince > 0.4f ? ERuling::Right : ERuling::Open;
	});

	Add(TEXT("deflected_goal_is_the_shooters"), 5.f, [=, this]
	{
		Player(SkyKeeper)->SetActorLocation(FVector(TouchlinePitch::HalfLengthCm - 60.f, -350.f, 90.f));
		const FVector Spot(TouchlinePitch::HalfLengthCm - 900.f, 100.f, 0.f);
		Player(7)->ResetForRestart(Spot + FVector(-40.f, 0.f, 90.f), FVector::ForwardVector);
		Game->ProbeSetup(Player(7), Spot);
		Game->HandlePlayerKick(ETouchlineTeam::Coral, EKickKind::Shoot, FVector2D(1.f, 0.f), 0.6f, false);
		RulesCount = 0;
		RulesSince = -1.f;
	}, [=, this]
	{
		if (Ball->bIsActiveShot && ++RulesCount == 4) Game->BallCameOff(Player(SkyBack));
		if (Game->Phase != EMatchPhase::Goal) return ERuling::Open;
		if (RulesSince < 0.f) RulesSince = Player(7)->Stamina;
		if (Game->PauseTimer > 2.5f) return ERuling::Open;
		const bool bLeads = FMath::Abs(Player(7)->TacticalTargetCm.X - (TouchlinePitch::HalfLengthCm - 550.f)) < 1.f;
		return bLeads && Player(7)->Stamina >= RulesSince ? ERuling::Right : ERuling::Wrong;
	});

	Add(TEXT("goal_on_the_whistle"), 12.f, [=, this]
	{
		Send(FVector(TouchlinePitch::HalfLengthCm - 30.f, 100.f, 60.f), FVector(2500.f, 0.f, 0.f), Player(CoralForward), true);
		Game->RemainingClockSeconds = 1.5f / 60.f;
	}, [=, this]
	{
		if (Game->Phase != EMatchPhase::Ended) return ERuling::Open;
		return Game->CoralScore == 1 ? ERuling::Right : ERuling::Wrong;
	});

	Add(TEXT("full_time_waits_for_a_shot"), 12.f, [=, this]
	{
		Send(FVector(TouchlinePitch::HalfLengthCm - 900.f, 0.f, 60.f), FVector(2600.f, 850.f, 150.f), Player(CoralForward), true);
		Player(SkyKeeper)->SetActorLocation(FVector(TouchlinePitch::HalfLengthCm - 60.f, -350.f, 90.f));
		Game->RemainingClockSeconds = 0.1f;
	}, [=, this]
	{
		if (Game->Phase != EMatchPhase::Ended) return ERuling::Open;
		return Game->CoralScore == 1 ? ERuling::Right : ERuling::Wrong;
	});

	Add(TEXT("full_time_comes"), 10.f, [=, this]
	{
		Game->ProbeSetup(Player(SkyBack), Player(SkyBack)->GetActorLocation());
		Game->RemainingClockSeconds = 0.1f;
	}, [=, this]
	{
		return Game->Phase == EMatchPhase::Ended ? ERuling::Right : ERuling::Open;
	});

	Add(TEXT("nobody_steers_the_computer"), 2.f, [=, this]
	{
		Game->ProbeSetup(Player(SkyForward), Player(SkyForward)->GetActorLocation());
	}, [=, this]
	{
		const FVector2D Way(1.f, 0.f);
		const bool bListened = Game->HandlePlayerSwitch(ETouchlineTeam::Sky, Way) || Game->HandlePlayerKick(ETouchlineTeam::Sky, EKickKind::Lob, Way, 0.9f, false)
			|| Game->HandlePlayerSlideOrFeint(ETouchlineTeam::Sky, Way);
		return bListened ? ERuling::Wrong : ERuling::Right;
	});

	Add(TEXT("sent_off_player_is_not_selected"), 14.f, [=, this]
	{
		Game->ProbeSetup(Player(CoralForward), Player(CoralForward)->GetActorLocation());
		SendOff(Player(CoralForward), Player(SkyBack));
		RulesCount = Game->GetSelectedPlayer(ETouchlineTeam::Coral) == Player(CoralForward);
		Game->ResetForKickoff(ETouchlineTeam::Sky);
	}, [=, this]
	{
		const AFootballerCharacter* Selected = Game->GetSelectedPlayer(ETouchlineTeam::Coral);
		return RulesCount || !Selected || Selected->bSentOff ? ERuling::Wrong : RulesTime > 1.f ? ERuling::Right : ERuling::Open;
	});

	Add(TEXT("kick_off_aim_turns_right_round"), 4.f, [this] {}, [this]
	{
		if (auto* Input = Controller->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>())
		{
			Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(FVector2D(1.f, 0.f)), {}, {});
		}
		return Game->Restart.ReadyFor > 0.6f ? (Game->Restart.Aim.X > 0.9f ? ERuling::Right : ERuling::Wrong) : ERuling::Open;
	});

	auto HoldStick = [this](const FVector2D& Way)
	{
		// Stick up is world -Y.
		auto* Input = Controller->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
		if (Input) Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(FVector2D(Way.X, -Way.Y)), {}, {});
	};

	auto ClearAway = [this](const AFootballerCharacter* Except)
	{
		for (AFootballerCharacter* P : Game->GetPlayers()) if (P != Except) P->ResetForRestart(FVector(3000.f * FMath::Sign(-Except->GetActorLocation().X), -2000.f + 180.f * P->PlayerId, 0.f), FVector::ForwardVector);
	};

	// A cross that comes by at chest height, asked to be shot first time.
	for (const float Height : { 125.f, 140.f, 155.f })
	{
		Add(FString::Printf(TEXT("cross_at_%.0f_cm_is_shot"), Height), 4.f, [=, this]
		{
			AFootballerCharacter* Mine = Player(CoralForward);
			Mine->ResetForRestart(FVector(3830.f, 0.f, 0.f), FVector::ForwardVector);
			ClearAway(Mine);
			for (float Up = 200.f; Up < 700.f; Up += 5.f)
			{
				Send(FVector(3940.f, -1500.f, RadiusCm), FVector(0.f, 1700.f, Up), Player(5));
				float T = 0.1f;
				while (T < 2.f && Ball->LocationIn(T).Y < -30.f) T += 0.01f;
				if (Ball->LocationIn(T).Z >= Height) break;
			}
			Game->SetSelectedPlayer(Me, Mine);
			RulesCount = 0;
		}, [=, this]
		{
			HoldStick(FVector2D(0.2, 0.0));	// he is steered, so he does not wait for it to drop
			if (!RulesCount) RulesCount = Game->HandlePlayerKick(Me, EKickKind::Shoot, FVector2D(1.0, 0.3), 0.5f, false);
			return Game->Stats.Coral.Shots > 0 ? ERuling::Right : ERuling::Open;
		});
	}

	// Played back to one's own goalkeeper: it dies at his feet, or goes where the stick says.
	for (const FVector2D Way : { FVector2D(0.0, 0.0), FVector2D(1.0, 0.0), FVector2D(0.0, 1.0) })
	{
		const FString Name = Way.IsZero() ? TEXT("back_pass_dies_at_his_feet") : Way.X > 0.0 ? TEXT("back_pass_taken_forward") : TEXT("back_pass_taken_to_the_side");
		Add(Name, 5.f, [=, this]
		{
			AFootballerCharacter* Keeper = Player(0);
			Keeper->ResetForRestart(FVector(-4300.f, 500.f, 0.f), FVector::ForwardVector);
			ClearAway(Keeper);
			Send(FVector(-2800.f, 1300.f, RadiusCm), FVector(-1250.f, -670.f, 0.f), Player(2));
			Ball->PassTeam = Me;
			Ball->bHasActivePass = true;
			Ball->PassWindowTimer = 3.f;
			Ball->IntendedReceiver = Keeper;
			Game->SetSelectedPlayer(Me, Keeper);
		}, [=, this]
		{
			HoldStick(Way);
			if (Ball->OwnerPlayer != Player(0)) return ERuling::Open;
			const FVector2D Speed(Ball->GetBallVelocity());
			SetNumber(*(Name + TEXT("_x_ms")), Speed.X / 100.0);
			SetNumber(*(Name + TEXT("_y_ms")), Speed.Y / 100.0);
			const bool bRight = Way.IsZero() ? Speed.Size() < 250.0 : FVector2D::DotProduct(Speed.GetSafeNormal(), Way) > 0.7;
			return bRight ? ERuling::Right : ERuling::Wrong;
		});
	}

	// Their restarts, with the person running at the ball all the time, and then with the taker held up for good.
	struct FTheirs { const TCHAR* Name; const TCHAR* Label; FVector Spot; float Least; };
	for (const FTheirs& T : { FTheirs{ TEXT("free_kick"), TEXT("FREE KICK"), FVector(800.f, 600.f, 0.f), 915.f },
		FTheirs{ TEXT("free_kick_by_the_line"), TEXT("FREE KICK"), FVector(800.f, 3200.f, 0.f), 915.f },
		FTheirs{ TEXT("corner"), TEXT("CORNER KICK"), FVector(-TouchlinePitch::HalfLengthCm + 45.f, TouchlinePitch::HalfWidthCm - 45.f, 0.f), 915.f },
		FTheirs{ TEXT("throw"), TEXT("THROW IN"), FVector(500.f, TouchlinePitch::HalfWidthCm, 0.f), 200.f } })
	{
		Add(FString::Printf(TEXT("they_get_their_distance_at_a_%s"), T.Name), 14.f, [=, this]
		{
			Player(CoralForward)->ResetForRestart(T.Spot + FVector(30.f, -40.f, 0.f), FVector::ForwardVector);
			Game->ProbeSetup(nullptr, T.Spot);
			Game->SetSelectedPlayer(Me, Player(CoralForward));
			Game->SetupQuickRestart(ETouchlineTeam::Sky, T.Spot, T.Label);
		}, [=, this]
		{
			const float Distance = FVector::Dist2D(Player(CoralForward)->GetActorLocation(), T.Spot);
			if (Playing())
			{
				SetNumber(*FString::Printf(TEXT("their_%s_m"), T.Name), Distance / 100.f);
				return Distance > T.Least - 20.f ? ERuling::Right : ERuling::Wrong;
			}
			HoldStick(FVector2D(T.Spot - Player(CoralForward)->GetActorLocation()).GetSafeNormal());
			return ERuling::Open;
		});
		Add(FString::Printf(TEXT("a_held_up_%s_is_taken"), T.Name), 32.f, [=, this]
		{
			Game->ProbeSetup(nullptr, T.Spot);
			Game->SetupQuickRestart(ETouchlineTeam::Sky, T.Spot, T.Label);
		}, [=, this]
		{
			if (Playing()) return ERuling::Right;
			if (AFootballerCharacter* Taker = Game->Restart.Taker.Get()) Taker->SetActorLocation(FVector(T.Spot.X * 0.8f, T.Spot.Y * 0.6f, 90.f));
			return ERuling::Open;
		});
	}

	Add(TEXT("next_match_starts_clean"), 2.f, [=, this]
	{
		SendOff(Player(SkyKeeper), Player(CoralForward));
		Send(FVector(500.f, 0.f, RadiusCm), FVector(900.f, 0.f, 0.f), Player(SkyForward));
		Game->SwitchLockTimer[0] = 0.5f;
		Player(CoralForward)->Sweat = 0.9f;
		Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
	}, [=, this]
	{
		int32 Keepers = 0, Off = 0;
		for (const AFootballerCharacter* P : Game->GetPlayers())
		{
			Keepers += P->Attributes.Role == EPlayerRole::GK;
			Off += P->bSentOff || P->YellowCards > 0 || P->Sweat > 0.5f;
		}
		return Keepers == 2 && Off == 0 && !Ball->LastTouchPlayer && Game->SwitchLockTimer[0] <= 0.f ? ERuling::Right : ERuling::Wrong;
	});
}

void UTouchlineProbeSubsystem::TickRules(float Dt)
{
	RulesTime += Dt;
	ERuling Ruling = RulesIndex < 0 ? ERuling::Right : RulesCases[RulesIndex].Watch();
	if (Ruling == ERuling::Open && RulesTime < RulesCases[RulesIndex].Limit) return;
	if (RulesIndex >= 0)
	{
		const TCHAR* Verdict = Ruling == ERuling::Right ? TEXT("right") : Ruling == ERuling::Wrong ? TEXT("WRONG") : TEXT("NEVER HAPPENED");
		Report->SetStringField(RulesCases[RulesIndex].Name, FString::Printf(TEXT("%s after %.1f s"), Verdict, RulesTime));
	}
	if (++RulesIndex >= RulesCases.Num())
	{
		Finish();
		return;
	}
	Game->StartCpuMatch(ECpuDifficulty::Normal, 900.f);
	RulesTime = 0.f;
	RulesCases[RulesIndex].Begin();
}
