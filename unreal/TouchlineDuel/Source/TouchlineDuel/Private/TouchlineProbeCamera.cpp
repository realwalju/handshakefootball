// Camera: what the operator's picture is like to watch and to play from.
#include "TouchlineProbe.h"

#include "BroadcastCameraActor.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"
#include "TouchlineHUD.h"
#include "TouchlinePlayerController.h"

#include "Camera/CameraComponent.h"
#include "Engine/LocalPlayer.h"
#include "EnhancedInputSubsystems.h"
#include "InputAction.h"
#include "InputActionValue.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"

namespace
{
	constexpr float PictureAspect = 16.f / 9.f;

	/** Position in the picture: X right, Y up, both -1..1 from edge to edge. */
	bool ToPicture(const FTransform& View, float Fov, const FVector& World, FVector2D& Out)
	{
		const FVector Local = View.InverseTransformPosition(World);
		if (Local.X < 10.0) return false;
		const double Half = FMath::Tan(FMath::DegreesToRadians(Fov * 0.5f));
		Out = FVector2D(Local.Y / (Local.X * Half), Local.Z * PictureAspect / (Local.X * Half));
		return true;
	}

	bool IsWithin(const FVector2D& P, double Limit)
	{
		return FMath::Abs(P.X) < Limit && FMath::Abs(P.Y) < Limit;
	}

	void PressStick(const APlayerController* PC, const UInputAction* Action, const FInputActionValue& Value)
	{
		const ULocalPlayer* LP = PC ? PC->GetLocalPlayer() : nullptr;
		if (auto* Input = LP ? LP->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>() : nullptr)
		{
			Input->InjectInputForAction(Action, Value, {}, {});
		}
	}
}

void UTouchlineProbeSubsystem::SampleCamera(float Dt)
{
	const ABroadcastCameraActor* Camera = Game->GetBroadcastCamera();
	if (!Camera || Dt <= 0.f) return;
	const FTransform View(Camera->GetActorRotation(), Camera->GetActorLocation());
	const float Fov = Camera->CameraComponent->FieldOfView;
	const FVector Look = View.GetRotation().GetForwardVector();
	const FVector Centre = View.GetLocation() + Look * (View.GetLocation().Z / FMath::Max(0.02, -Look.Z));

	FVector2D Moved = FVector2D::ZeroVector;
	bool bCut = Watch.Fov <= 0.f || !ToPicture(View, Fov, Watch.Centre, Moved);
	if (!bCut && Moved.Size() > 0.5)
	{
		bCut = true;
		++Watch.Cuts;
	}
	const FVector2D Pan = bCut ? FVector2D::ZeroVector : FVector2D(Moved.X, Moved.Y / PictureAspect) * (-0.5 / Dt);
	const FVector2D Accel = bCut ? FVector2D::ZeroVector : (Pan - Watch.Pan) / Dt;
	if (!bCut)
	{
		Watch.PanSpeed.Add(Pan.Size());
		Watch.PanAccel.Add(Accel.Size());
		Watch.PanJerk.Add((Accel - Watch.Accel).Size() / Dt);
		Watch.ZoomRate.Add(FMath::Abs(FMath::Loge(Fov / Watch.Fov)) / Dt);
		if (FMath::Abs(Pan.X) > 0.04)
		{
			const int32 Sign = Pan.X > 0.0 ? 1 : -1;
			Watch.Swings += Watch.PanSign == -Sign;
			Watch.PanSign = Sign;
		}
	}
	Watch.View = View;
	Watch.Fov = Fov;
	Watch.Centre = Centre;
	Watch.Pan = Pan;
	Watch.Accel = Accel;

	const FVector BallPos = Ball->GetActorLocation();
	const FVector Foot(BallPos.X, BallPos.Y, 0.0);
	const AFootballerCharacter* Selected = Game->GetSelectedPlayer(ETouchlineTeam::Coral);
	FVector2D BallAt(9.0, 9.0), PlayerAt(9.0, 9.0), Feet, Head;
	const bool bBall = ToPicture(View, Fov, BallPos, BallAt);
	const bool bPlayer = Selected && ToPicture(View, Fov, Selected->GetActorLocation(), PlayerAt);
	if (Game->Phase == EMatchPhase::Playing)
	{
		++Watch.Frames;
		Watch.BallSeen += bBall && IsWithin(BallAt, 1.0);
		Watch.BallCentral += bBall && IsWithin(BallAt, 0.8);
		Watch.PlayerSeen += bPlayer && IsWithin(PlayerAt, 1.0);
		Watch.PlayerCentral += bPlayer && IsWithin(PlayerAt, 0.8);
		if (ToPicture(View, Fov, Foot, Feet) && ToPicture(View, Fov, Foot + FVector(0.0, 0.0, 180.0), Head))
		{
			Watch.PlayerSize.Add((Head.Y - Feet.Y) * 0.5);
		}
		if (const AFootballerCharacter* Carrier = Ball->OwnerPlayer; Carrier && Carrier->PossessionTime > 1.f)
		{
			Watch.Room.Add(0.5 - 0.5 * BallAt.X * TouchlinePitch::AttackSign(Carrier->Team));
		}
	}

	CameraTrace += FString::Printf(TEXT("%.3f,%d,%.1f,%.1f,%.1f,%d,%.1f,%.1f,%.1f,%.1f,%.1f,%.3f,%.3f,%.3f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\n"),
		Clock, static_cast<int32>(Game->Phase), BallPos.X, BallPos.Y, BallPos.Z,
		Ball->OwnerPlayer ? TouchlinePitch::TeamIndex(Ball->OwnerPlayer->Team) : -1,
		Selected ? Selected->GetActorLocation().X : 0.0, Selected ? Selected->GetActorLocation().Y : 0.0,
		View.GetLocation().X, View.GetLocation().Y, View.GetLocation().Z, Camera->GetActorRotation().Yaw, Camera->GetActorRotation().Pitch, Fov,
		BallAt.X, BallAt.Y, PlayerAt.X, PlayerAt.Y, Pan.X, Pan.Y, Accel.Size());
}

void UTouchlineProbeSubsystem::ReportCamera() const
{
	const double Watched = FMath::Max(1, Watch.Frames);
	SetNumber(TEXT("cam_pan_p95"), Watch.PanSpeed.Percentile(0.95f));
	SetNumber(TEXT("cam_pan_max"), Watch.PanSpeed.Max());
	SetNumber(TEXT("cam_accel_p95"), Watch.PanAccel.Percentile(0.95f));
	SetNumber(TEXT("cam_accel_p99"), Watch.PanAccel.Percentile(0.99f));
	SetNumber(TEXT("cam_accel_max"), Watch.PanAccel.Max());
	SetNumber(TEXT("cam_jerk_p99"), Watch.PanJerk.Percentile(0.99f));
	SetNumber(TEXT("cam_zoom_rate_p95"), Watch.ZoomRate.Percentile(0.95f));
	SetNumber(TEXT("cam_swings_per_min"), Watch.Swings / FMath::Max(0.1, Clock / 60.0));
	SetNumber(TEXT("cam_cuts"), Watch.Cuts);
	SetNumber(TEXT("cam_ball_central"), Watch.BallCentral / Watched);
	SetNumber(TEXT("cam_ball_seen"), Watch.BallSeen / Watched);
	SetNumber(TEXT("cam_player_central"), Watch.PlayerCentral / Watched);
	SetNumber(TEXT("cam_player_seen"), Watch.PlayerSeen / Watched);
	SetNumber(TEXT("cam_player_size_p05"), Watch.PlayerSize.Percentile(0.05f));
	SetNumber(TEXT("cam_player_size_p50"), Watch.PlayerSize.Percentile(0.5f));
	SetNumber(TEXT("cam_player_size_p95"), Watch.PlayerSize.Percentile(0.95f));
	SetNumber(TEXT("cam_room_ahead"), Watch.Room.Mean());
	FFileHelper::SaveStringToFile(TEXT("t,phase,bx,by,bz,owner,px,py,cx,cy,cz,yaw,pitch,fov,bu,bv,pu,pv,pan_x,pan_y,accel\n") + CameraTrace,
		*(FPaths::GetBaseFilename(OutPath, false) + TEXT(".camera.csv")));
}

void UTouchlineProbeSubsystem::PlayAsPerson(float Dt)
{
	const AFootballerCharacter* Me = Game->GetSelectedPlayer(ETouchlineTeam::Coral);
	if (!Me || Game->Phase != EMatchPhase::Playing) return;

	const FVector Here = Me->GetActorLocation();
	FVector2D Stick = FVector2D::ZeroVector;
	bool bSprint = true;
	if (Ball->OwnerPlayer == Me)
	{
		// Carry it goalwards with a wander, then pass, or shoot when near enough.
		const FVector2D ToGoal(TouchlinePitch::HalfLengthCm - Here.X, -Here.Y);
		Stick = (ToGoal.GetSafeNormal() + FVector2D(0.0, 0.8 * FMath::Sin(Clock * 0.9))).GetSafeNormal();
		bSprint = FMath::Sin(Clock * 0.7) > 0.0;
		HoldTime += Dt;
		if (HoldTime > HoldLimit)
		{
			const UInputAction* Button = NextKick == EKickKind::Shoot ? Controller->ShootAction
				: NextKick == EKickKind::Lob ? Controller->LobAction
				: NextKick == EKickKind::Through ? Controller->ThroughAction : Controller->PassAction;
			if (!Controller->bIsChargingKick || Controller->CurrentChargePower < KickPower)
			{
				PressStick(Controller, Button, FInputActionValue(true));
			}
			else
			{
				HoldTime = 0.f;
			}
		}
		else
		{
			const float Roll = FMath::Frac(HoldLimit * 7.13f + Clock * 0.37);
			NextKick = ToGoal.Size() < 2300.0 ? EKickKind::Shoot : Roll < 0.6f ? EKickKind::Pass : Roll < 0.8f ? EKickKind::Through : EKickKind::Lob;
			KickPower = NextKick == EKickKind::Shoot ? 0.75f : 0.4f + 0.4f * Roll;
		}
	}
	else
	{
		HoldTime = 0.f;
		HoldLimit = 0.7f + 1.6f * FMath::Frac(Clock * 0.61);
		const FVector Chase = Ball->GetActorLocation() + Ball->GetBallVelocity() * 0.4 - Here;
		if (Chase.Size2D() > 60.0) Stick = FVector2D(Chase.X, Chase.Y).GetSafeNormal();
	}
	// World +Y is towards the camera, so stick-up is world -Y.
	PressStick(Controller, Controller->MoveAction, FInputActionValue(FVector2D(Stick.X, -Stick.Y)));
	if (bSprint) PressStick(Controller, Controller->SprintAction, FInputActionValue(true));
}

void UTouchlineProbeSubsystem::TickCamera(float Dt)
{
	if (Clock >= Seconds || Game->Phase == EMatchPhase::Ended)
	{
		SetNumber(TEXT("goals"), Game->CoralScore + Game->SkyScore);
		ReportCamera();
		Finish();
		return;
	}
	SampleCamera(Dt);
	PlayAsPerson(Dt);
}

void UTouchlineProbeSubsystem::TakePicture(const TCHAR* Name) const
{
	FScreenshotRequest::RequestScreenshot(OutPath / (FString(Name) + TEXT(".png")), false, false);
}

void UTouchlineProbeSubsystem::TickHud(float Dt)
{
	ATouchlineHUD* Hud = Cast<ATouchlineHUD>(Controller->GetHUD());
	const FMatchDirector& Director = Game->GetBroadcastCamera()->Director;
	HudTime += Dt;
	auto Next = [this]() { ++HudStep; HudTime = 0.f; HudShots = 0; };
	auto Once = [this](int32 Shot, float At, const TCHAR* Name)
	{
		if (HudShots == Shot && HudTime >= At) { if (Name) TakePicture(Name); ++HudShots; }
	};
	AFootballerCharacter* Striker = Game->GetPlayers()[9];

	switch (HudStep)
	{
	case 0: // to the title
		Hud->TogglePause();
		Hud->MenuMove(-1);
		Hud->MenuConfirm();
		Next();
		break;
	case 1:
		Once(0, 4.f, TEXT("menu_title"));
		if (HudTime > 4.3f) { Hud->MenuConfirm(); Next(); }
		break;
	case 2:
		Once(0, 0.5f, TEXT("menu_setup"));
		Once(1, 0.8f, nullptr);
		if (HudShots == 2) { Hud->MenuBack(); Hud->MenuMove(1); Hud->MenuMove(1); Hud->MenuConfirm(); ++HudShots; }
		Once(3, 1.3f, TEXT("menu_settings"));
		for (int32 Level = 0; Level < 4; ++Level) // once round, back to the best
		{
			Once(4 + 2 * Level, 1.5f + 2.f * Level, nullptr);
			if (HudShots == 5 + 2 * Level && HudTime < 1.5f + 2.f * Level + Dt) Hud->MenuAdjust(1);
			static const TCHAR* const Names[] = { TEXT("quality_low"), TEXT("quality_medium"), TEXT("quality_high"), TEXT("quality_epic") };
			Once(5 + 2 * Level, 3.3f + 2.f * Level, Names[Level]);
		}
		if (HudTime > 10.f) { Hud->MenuBack(); Hud->MenuMove(1); Hud->MenuConfirm(); Next(); }
		break;
	case 3:
		Once(0, 0.5f, TEXT("menu_controls"));
		if (HudTime > 0.8f) { Hud->MenuBack(); for (int32 I = 0; I < 3; ++I) Hud->MenuMove(-1); Hud->MenuConfirm(); Hud->MenuConfirm(); Next(); }
		break;
	case 4: // establishing shot, then play
		Once(0, 1.2f, TEXT("opening_1"));
		Once(1, 3.6f, TEXT("opening_2"));
		if (HudTime > 7.f) Next();
		break;
	case 5:
		PlayAsPerson(Dt);
		if (HudShots == 0 && Controller->bIsChargingKick && Controller->ChargingKickKind != EKickKind::Shoot)
		{
			TArray<AFootballerCharacter*> Everyone;
			for (AFootballerCharacter* P : Game->GetPlayers()) Everyone.Add(P);
			AFootballerCharacter* Me = Game->GetSelectedPlayer(ETouchlineTeam::Coral);
			if (Me->FindReceiver(Controller->ChargingKickKind, Controller->CurrentInputState.MoveAxis, Controller->CurrentChargePower, Ball, Everyone))
			{
				TakePicture(TEXT("hud_charge"));
				++HudShots;
			}
		}
		if (HudShots == 1 && HudTime > 12.f) { TakePicture(TEXT("hud_play")); ++HudShots; }
		if (HudShots == 2 && HudTime > 13.f) Next();
		break;
	case 6: // a goal, however many shots it takes
		if (HudTime <= Dt)
		{
			Striker->ResetForRestart(FVector(3650.f, 420.f, 0.f), FVector(1.f, 0.f, 0.f));
			Game->ProbeSetup(Striker, FVector(3710.f, 420.f, 0.f));
			Game->GetPlayers()[11]->SetActorLocation(FVector(4600.f, 1300.f, 90.f));
		}
		PressStick(Controller, Controller->MoveAction, FInputActionValue(FVector2D(0.9, 0.35)));
		if (HudTime > 0.9f && HudTime < 1.3f) PressStick(Controller, Controller->ShootAction, FInputActionValue(true));
		if (Game->Phase == EMatchPhase::Goal) Next();
		else if (HudTime > 4.f) HudTime = 0.f;
		break;
	case 7:
		Once(0, 0.9f, TEXT("goal_banner"));
		Once(1, 2.6f, TEXT("goal_scorer"));
		if (HudShots == 2 && Director.GetWipe() > 0.2f) { TakePicture(TEXT("goal_wipe")); ++HudShots; }
		if (Director.IsReplay() || Director.IsLive()) // there is no replay without the modelled players
		{
			HudTime = 0.f;
			++HudStep;
			HudShots = 0;
		}
		break;
	case 8:
		if (HudShots < 24 && HudTime > 0.35f * HudShots) TakePicture(*FString::Printf(TEXT("replay_%02d"), HudShots++));
		if (Director.IsLive() && Game->Phase == EMatchPhase::Playing) Next();
		break;
	case 9:
		PlayAsPerson(Dt);
		if (HudTime > 2.f) { Hud->TogglePause(); Next(); }
		break;
	case 10: // the clock stands still in a paused game
		if (++HudShots == 40) TakePicture(TEXT("menu_pause"));
		if (HudShots == 50) { Hud->TogglePause(); Game->RemainingClockSeconds = 0.01f; }
		if (HudShots == 100) TakePicture(TEXT("menu_fulltime"));
		if (HudShots == 112)
		{
			Hud->MenuMove(1); // main menu, two players, kick off
			Hud->MenuConfirm();
			Hud->MenuMove(1);
			Hud->MenuConfirm();
			Hud->MenuConfirm();
			Next();
		}
		break;
	case 11:
		Once(0, 7.5f, TEXT("hud_two_players"));
		if (HudTime > 7.8f) Finish();
		break;
	}
}
