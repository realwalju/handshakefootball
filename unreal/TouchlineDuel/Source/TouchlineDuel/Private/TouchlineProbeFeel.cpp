// Feel probe: how the ball behaves at a player's feet, alone at three frame rates and all through a match.
#include "TouchlineProbe.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"

#include "Dom/JsonObject.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "InputActionValue.h"

namespace
{
	constexpr float SettleSec = 0.4f;		// before the first button of a shot
	constexpr float FeedDistance = 1200.f;

	FVector2D OnPitch(const AActor* Actor) { return FVector2D(Actor->GetActorLocation()); }
	FVector2D SpeedOf(const AActor* Actor) { return FVector2D(Actor->GetVelocity()); }

	float DegreesOff(const FVector2D& A, const FVector2D& B)
	{
		return FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(FVector2D::DotProduct(A.GetSafeNormal(), B.GetSafeNormal()), -1.0, 1.0)));
	}

	const TCHAR* PaceName(float SpeedCm)
	{
		return SpeedCm < 320.f ? TEXT("slow") : (SpeedCm < 580.f ? TEXT("jog") : TEXT("sprint"));
	}
}

// ---------------------------------------------------------------------------------------------
// Part of every match: announcements, touches, loose balls
// ---------------------------------------------------------------------------------------------

void UTouchlineProbeSubsystem::WatchPlans(float Dt)
{
	const TArray<TObjectPtr<AFootballerCharacter>>& Players = Game->GetPlayers();
	Feel.Plans.SetNum(Players.Num());
	for (int32 i = 0; i < Players.Num(); ++i)
	{
		const FBallAction& Action = Players[i]->BallAction;
		FPlan& Was = Feel.Plans[i];
		const bool bSame = Was.Motion == Action.Motion && Action.Age > Was.Age;
		if (Was.bWaiting && !bSame)
		{
			const bool bSwitched = Players[i]->IsAboutToPlay();
			++(bSwitched ? Feel.Switched : Feel.CalledOff);
			if (!bSwitched) Was.CalledOffAt = Clock;
		}
		if (Was.bWaiting && bSame && Action.bPlayed)
		{
			++Feel.Contacts;
			const bool bTouch = Action.Motion == EFootballerMotion::Touch;
			const bool bHard = Action.Motion == EFootballerMotion::Lob || (Action.Motion == EFootballerMotion::Kick && Action.Kind == EKickKind::Shoot);
			Feel.Notice.FindOrAdd(bTouch ? TEXT("touch") : bHard ? TEXT("shot_lob") : Action.Motion == EFootballerMotion::Kick ? TEXT("pass") : TEXT("other")).Add(Action.ContactTime);
		}

		const bool bWaiting = Players[i]->IsAboutToPlay();
		const float Remaining = Action.ContactTime - Action.Age;
		if (bWaiting && !(Was.bWaiting && bSame)) Feel.Blinks += Clock - Was.CalledOffAt < 0.25;
		if (bWaiting && Was.bWaiting && bSame && Remaining < 0.15f)
		{
			Feel.Jumps += FVector::Dist(Action.BallPoint, Was.Point) > 25.f;
			Feel.TimeSlips += FMath::Abs(Was.Remaining - Dt - Remaining) > 0.04f;
		}
		Was = { Action.Motion, Action.Age, Remaining, Action.BallPoint, bWaiting, Was.CalledOffAt };
	}
}

void UTouchlineProbeSubsystem::WatchLooseBall(float Dt)
{
	const AFootballerCharacter* Carrier = Ball->OwnerPlayer;
	if (Carrier && !Ball->bInHands)
	{
		Feel.OnBall.FindOrAdd(PaceName(Carrier->GetVelocity().Size2D())) += Dt;
	}
	if (Carrier)
	{
		Feel.Jogging = 0.f;
		return;
	}

	const float Pace = Ball->GetBallVelocity().Size2D();
	const TCHAR* Why = Ball->bIsActiveShot ? TEXT("shot") : Ball->bHasActivePass ? TEXT("pass") : TEXT("other");
	Feel.Loose.FindOrAdd(Why) += Dt;

	// A ball rolling slowly with nobody bothering to run for it.
	const AFootballerCharacter* Nearest = nullptr;
	float Gap = 3000.f;
	for (const AFootballerCharacter* P : Game->GetPlayers())
	{
		if (P->bSentOff || P->Attributes.Role == EPlayerRole::GK) continue;
		const float Distance = FVector::Dist2D(P->GetActorLocation(), Ball->GetActorLocation());
		if (Distance < Gap)
		{
			Gap = Distance;
			Nearest = P;
		}
	}
	const bool bSlow = Pace < 450.f && Ball->GetBallHeightAboveTurf() < 60.f;
	Feel.SlowLoose += bSlow ? Dt : 0.f;
	const bool bJogs = bSlow && Nearest && Gap > 200.f && Nearest->GetVelocity().Size2D() < 620.f && FVector::DotProduct(Nearest->GetVelocity(), Ball->GetActorLocation() - Nearest->GetActorLocation()) < 620.f * Gap;
	Feel.Jogging = bJogs ? Feel.Jogging + Dt : 0.f;
	Feel.LongestJog = FMath::Max(Feel.LongestJog, Feel.Jogging);
	Feel.JogBehind += bJogs ? Dt : 0.f;
}

void UTouchlineProbeSubsystem::WatchTouch(FName Event)
{
	const AFootballerCharacter* Player = Ball->LastTouchPlayer;
	if (Mode == EMode::Feel)
	{
		if (Player == GetFeelPlayer() && (Event == TEXT("Dribble") || Event == TEXT("Touch"))) ActTouches.Add(FeelTime);
		return;
	}
	if (Event == TEXT("Dribble")) ++Feel.Touches.FindOrAdd(PaceName(Player->GetVelocity().Size2D()));
	if (Event == TEXT("Touch")) Feel.FirstTouchLoose += Ball->OwnerPlayer == nullptr;
	if (Event == TEXT("Touch")) ++Feel.FirstTouches;
}

void UTouchlineProbeSubsystem::ReportFeel()
{
	const TSharedRef<FJsonObject> Out = MakeShared<FJsonObject>();
	auto Put = [&Out](const FString& Name, double V) { Out->SetNumberField(Name, FMath::RoundToDouble(V * 1000.0) / 1000.0); };
	const float Minutes = FMath::Max(1.f, TotalLoose + TotalOwned) / 60.f;
	Put(TEXT("contacts_per_min"), Feel.Contacts / Minutes);
	Put(TEXT("called_off_per_min"), Feel.CalledOff / Minutes);
	Put(TEXT("switched_per_min"), Feel.Switched / Minutes);
	Put(TEXT("blinks_per_min"), Feel.Blinks / Minutes);
	Put(TEXT("late_jumps_per_min"), Feel.Jumps / Minutes);
	Put(TEXT("late_time_slips_per_min"), Feel.TimeSlips / Minutes);
	for (const TPair<FString, FSeries>& Pair : Feel.Notice)
	{
		Put(TEXT("notice_p10_") + Pair.Key, Pair.Value.Percentile(0.1f));
		Put(TEXT("notice_p50_") + Pair.Key, Pair.Value.Percentile(0.5f));
	}
	for (const TPair<FString, float>& Pair : Feel.OnBall)
	{
		Put(TEXT("share_") + Pair.Key, Pair.Value / FMath::Max(1.f, TotalOwned));
		Put(TEXT("touches_per_s_") + Pair.Key, Feel.Touches.FindRef(Pair.Key) / FMath::Max(0.1f, Pair.Value));
	}
	for (const TPair<FString, float>& Pair : Feel.Loose) Put(TEXT("loose_") + Pair.Key, Pair.Value / FMath::Max(1.f, TotalLoose + TotalOwned));
	Put(TEXT("first_touch_runs_loose"), Feel.FirstTouchLoose / FMath::Max(1.f, static_cast<float>(Feel.FirstTouches)));
	Put(TEXT("slow_loose_s_per_min"), Feel.SlowLoose / Minutes);
	Put(TEXT("jog_behind_s_per_min"), Feel.JogBehind / Minutes);
	Put(TEXT("jog_behind_longest_s"), Feel.LongestJog);
	Report->SetObjectField(TEXT("feel"), Out);
}

// ---------------------------------------------------------------------------------------------
// Scripted: one player, one ball, at 30, 60 and 144 frames a second
// ---------------------------------------------------------------------------------------------

void UTouchlineProbeSubsystem::BuildFeelActs()
{
	for (const float Rate : { 30.f, 60.f, 144.f })
	{
		auto Add = [this, Rate](const FString& Name, EFeelAct Kind, float Duration) -> FFeelAct&
		{
			FFeelAct& Act = FeelActs.AddDefaulted_GetRef();
			Act.Name = FString::Printf(TEXT("%s_%d"), *Name, FMath::RoundToInt32(Rate));
			Act.Kind = Kind;
			Act.FrameRate = Rate;
			Act.Duration = Duration;
			return Act;
		};
		Add(TEXT("dribble_walk"), EFeelAct::Dribble, 18.f).Tilt = 0.5f;
		Add(TEXT("dribble_jockey"), EFeelAct::Dribble, 18.f).bJockey = true;
		Add(TEXT("dribble_jog"), EFeelAct::Dribble, 18.f);
		Add(TEXT("dribble_sprint"), EFeelAct::Dribble, 18.f).bSprint = true;
		for (const float Hold : { 0.1f, 0.35f, 0.7f })
		{
			Add(FString::Printf(TEXT("shot_standing_%.2f"), Hold), EFeelAct::Shot, 4.f).Hold = Hold;
			FeelActs.Last().Tilt = 0.f;
			FFeelAct& Running = Add(FString::Printf(TEXT("shot_running_%.2f"), Hold), EFeelAct::Shot, 4.f);
			Running.Hold = Hold;
		}
		Add(TEXT("pass_running"), EFeelAct::Shot, 4.f).bPass = true;
		FeelActs.Last().Hold = 0.15f;
		for (const float Speed : { 900.f, 1300.f, 1600.f, 1900.f, 2300.f })
		{
			Add(FString::Printf(TEXT("feed_%.0f"), Speed / 100.f), EFeelAct::Feed, 3.f).FeedCm = Speed;
		}
		Add(TEXT("feed_left_over"), EFeelAct::Handover, 3.5f);
		Add(TEXT("receive_pulled_aside"), EFeelAct::Handover, 3.5f).Pull = FVector2D(0.0, 1.0);
		Add(TEXT("receive_pulled_away"), EFeelAct::Handover, 3.5f).Pull = FVector2D(1.0, 0.0);
		Add(TEXT("receive_pulled_sprinting"), EFeelAct::Handover, 3.5f).Pull = FVector2D(-0.7, -0.7);
		FeelActs.Last().bSprint = true;
		Add(TEXT("loose_ball"), EFeelAct::Loose, 5.f).Tilt = 0.f;
		Add(TEXT("turn_from_rest"), EFeelAct::Turn, 1.f);
	}
}

AFootballerCharacter* UTouchlineProbeSubsystem::GetFeelPlayer() const
{
	return Game->GetPlayers()[FeelActs[FeelIndex].Kind == EFeelAct::Handover ? 8 : 9];
}

void UTouchlineProbeSubsystem::BeginFeelAct()
{
	const FFeelAct& Act = FeelActs[FeelIndex];
	FApp::SetFixedDeltaTime(1.0 / Act.FrameRate);
	FeelTime = FeelLost = FeelOwned = 0.f;
	ActTouches.Reset();
	ActGaps.Values.Reset();
	ActTurns.Values.Reset();
	TurnWay = FVector2D::ZeroVector;
	TurnAge = -1.f;
	ActLeft = -1.f;
	bHaveToes = false;
	FootPeakSpeed = 0.f;

	AFootballerCharacter* Mine = Game->GetPlayers()[9];
	AFootballerCharacter* Mate = Game->GetPlayers()[8];
	const bool bHandover = Act.Kind == EFeelAct::Handover;
	const FVector Start(Act.Kind == EFeelAct::Shot ? 2300.f : -1500.f, 0.f, 0.f);
	Isolate(Mine, bHandover ? Mate : nullptr);
	Mine->ResetForRestart(Start, Act.Kind == EFeelAct::Feed ? -FVector::ForwardVector : FVector::ForwardVector);
	Mate->ResetForRestart(Start + FVector(1400.f, 0.f, 0.f), -FVector::ForwardVector);
	Game->ProbeSetup(Mine, Start + FVector(60.f, 0.f, 0.f));
	if (Act.Kind == EFeelAct::Turn) Ball->ResetBallAt(FVector(4900.f, 3100.f, 0.f));
	if (Act.Kind == EFeelAct::Loose)
	{
		// Rolling away from him, slowly.
		Ball->ReleaseForKick(Start + FVector(350.f, 0.f, TouchlinePitch::BallRadiusCm), FVector(400.f, 0.f, 0.f), FVector::ZeroVector, false, false, nullptr, 0.05f);
	}
	if (Act.Kind == EFeelAct::Feed)
	{
		// Sent so that it reaches him at the pace named, whatever the grass takes off it.
		const BallPhysics::Launch Pass = BallPhysics::SolveGroundPass(AFootballBall::GetTuning(), {}, { FeedDistance * 0.01, 0.0, 0.0 }, Act.FeedCm * 0.01, 1.0, 60.0);
		Ball->ReleaseForKick(Start - FVector(FeedDistance, 0.f, -TouchlinePitch::BallRadiusCm), BallToWorld(Pass.Vel), FVector(Pass.Spin.X, Pass.Spin.Y, Pass.Spin.Z), false, false, nullptr, 0.05f);
		Mine->SetActorRotation(FRotator(0.f, 180.f, 0.f));
	}
}

FVector2D UTouchlineProbeSubsystem::FeelStick(const FFeelAct& Act, const AFootballerCharacter& Mine) const
{
	// Waits for the ball, then asks for it to be taken away to the side.
	if (Act.Kind == EFeelAct::Feed) return FVector2D(0.0, (OnPitch(Ball) - OnPitch(&Mine)).Size() < 250.0 || !ActTouches.IsEmpty() ? Act.Tilt : 0.0);
	if (Act.Kind == EFeelAct::Turn) return FeelTime > 0.249f ? FVector2D(-0.766, 0.643) : FVector2D::ZeroVector;	// 140 degrees round
	if (!Act.Pull.IsZero() && FeelTime > SettleSec + 0.3f) return Act.Pull;
	if (Act.Kind != EFeelAct::Dribble) return FVector2D(Act.Tilt, 0.0);
	// Straight on, gentle and sharp turns, and right round, the same way every time.
	static const float Turns[] = { 0.f, 45.f, 90.f, 0.f, 180.f, -45.f, -90.f, 135.f, 180.f, -45.f, 0.f, 180.f };
	float Way = 0.f;
	for (int32 i = 0; i <= FMath::Min(FMath::FloorToInt32(FeelTime / 1.5f), static_cast<int32>(UE_ARRAY_COUNT(Turns)) - 1); ++i) Way += Turns[i];
	const float Angle = FMath::DegreesToRadians(Way);
	return FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Act.Tilt;
}

void UTouchlineProbeSubsystem::TickFeel(float Dt)
{
	const FFeelAct& Act = FeelActs[FeelIndex];
	AFootballerCharacter* Mine = GetFeelPlayer();
	Mine->Stamina = 1.f;
	const FVector2D Stick = FeelStick(Act, *Mine);

	if (FeelTime > 0.f)
	{
		const bool bMine = Ball->OwnerPlayer == Mine;
		if (Act.Kind == EFeelAct::Dribble)
		{
			(bMine ? FeelOwned : FeelLost) += Dt;
			ActGaps.Add((OnPitch(Ball) - OnPitch(Mine)).Size());
			// From the stick to man and ball both going the new way.
			if (!TurnWay.IsZero() && DegreesOff(Stick, TurnWay) > 40.f) TurnAge = 0.f;
			TurnWay = Stick;
			if (TurnAge >= 0.f)
			{
				TurnAge += Dt;
				if ((DegreesOff(SpeedOf(Mine), Stick) < 30.f && DegreesOff(FVector2D(Ball->GetBallVelocity()), Stick) < 35.f) || TurnAge > 1.45f)
				{
					ActTurns.Add(TurnAge);
					TurnAge = -1.f;
				}
			}
		}
		else if (Act.Kind == EFeelAct::Shot)
		{
			if (FeelTime < SettleSec) FootPeakSpeed = 0.f;
			if (ActLeft < 0.f) SampleFeet(Mine, Ball->GetActorLocation(), Dt);
			if (ActLeft < 0.f && !Ball->OwnerPlayer && FeelTime > SettleSec + Act.Hold)
			{
				ActLeft = FeelTime - SettleSec - Act.Hold;
				ActSpeed = Ball->GetBallVelocity().Size();
				ActAsked = Mine->BallAction.Power;
				ActNotice = Mine->BallAction.ContactTime;
			}
		}
		else if (Act.Kind == EFeelAct::Turn)
		{
			if (FeelTime - Dt < 0.25f + 1.f / 6.f + 0.001f) ActAsked = Mine->GetActorRotation().Yaw;
			if (ActLeft < 0.f && Mine->GetActorRotation().Yaw > 126.f) ActLeft = FeelTime - Dt - 0.25f;	// the stick is felt one frame after it is moved
		}
		else if (!ActTouches.IsEmpty() && FeelTime < ActTouches[0] + 0.9f)
		{
			if (ActGaps.Values.IsEmpty())
			{
				ActSpeed = (FVector2D(Ball->GetBallVelocity()) - SpeedOf(Mine)).Size();
				ActAsked = DegreesOff(FVector2D(Ball->GetBallVelocity()), Act.Kind == EFeelAct::Handover ? Stick : FVector2D(0.0, 1.0));
			}
			ActGaps.Add((OnPitch(Ball) - OnPitch(Mine)).Size());
			(bMine ? FeelOwned : FeelLost) += Dt;
		}
	}

	if (FeelTime >= Act.Duration)
	{
		EndFeelAct();
		if (++FeelIndex < FeelActs.Num()) BeginFeelAct();
		else Finish();
		return;
	}

	auto* Input = Controller->GetLocalPlayer()->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	if (!Stick.IsZero()) Input->InjectInputForAction(Controller->MoveAction, FInputActionValue(FVector2D(Stick.X, -Stick.Y)), {}, {});
	if (Act.bSprint) Input->InjectInputForAction(Controller->SprintAction, FInputActionValue(true), {}, {});
	if (Act.bJockey) Input->InjectInputForAction(Controller->JockeyFinesseAction, FInputActionValue(true), {}, {});
	const float Hold = Act.Kind == EFeelAct::Handover ? 0.12f : Act.Hold;
	const bool bPress = (Act.Kind == EFeelAct::Shot || Act.Kind == EFeelAct::Handover) && FeelTime >= SettleSec - 0.001f && FeelTime < SettleSec + Hold - 0.001f;
	if (bPress) Input->InjectInputForAction(Act.bPass || Act.Kind == EFeelAct::Handover ? Controller->PassAction : Controller->ShootAction, FInputActionValue(true), {}, {});
	FeelTime += Dt;
}

void UTouchlineProbeSubsystem::EndFeelAct()
{
	const FFeelAct& Act = FeelActs[FeelIndex];
	const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
	auto Put = [&Row](const TCHAR* Name, double V) { Row->SetNumberField(Name, FMath::RoundToDouble(V * 1000.0) / 1000.0); };
	if (Act.Kind == EFeelAct::Dribble)
	{
		Put(TEXT("touches_per_s"), ActTouches.Num() / Act.Duration);
		Put(TEXT("turn_p50"), ActTurns.Percentile(0.5f));
		Put(TEXT("turn_max"), ActTurns.Max());
		Put(TEXT("gap_p50"), ActGaps.Percentile(0.5f));
		Put(TEXT("gap_p90"), ActGaps.Percentile(0.9f));
		Put(TEXT("gap_max"), ActGaps.Max());
		Put(TEXT("lost"), FeelLost / FMath::Max(0.1f, FeelLost + FeelOwned));
	}
	else if (Act.Kind == EFeelAct::Shot)
	{
		Put(TEXT("latency"), ActLeft);
		Put(TEXT("power"), ActAsked);
		Put(TEXT("ball_speed"), ActSpeed / 100.f);
		Put(TEXT("boot_speed"), FootPeakSpeed / 100.f);
		Put(TEXT("notice"), ActNotice);
	}
	else if (Act.Kind == EFeelAct::Turn)
	{
		Put(TEXT("yaw_after_sixth_s"), ActAsked);
		Put(TEXT("round_s"), ActLeft);
	}
	else
	{
		Put(TEXT("contact"), ActTouches.IsEmpty() ? -1.f : ActTouches[0]);
		Put(TEXT("ball_speed"), ActSpeed / 100.f);
		Put(TEXT("off_stick_deg"), ActAsked);
		Put(TEXT("next_touch"), ActTouches.Num() > 1 ? ActTouches[1] - ActTouches[0] : -1.f);
		Put(TEXT("gap_max"), ActGaps.Max());
		Put(TEXT("lost"), FeelLost / FMath::Max(0.1f, FeelLost + FeelOwned));
	}
	Report->SetObjectField(Act.Name, Row);
}
