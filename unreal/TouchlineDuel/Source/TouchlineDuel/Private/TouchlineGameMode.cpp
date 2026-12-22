#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "BroadcastCameraActor.h"
#include "TeamTacticalCoordinator.h"
#include "TouchlineHUD.h"
#include "TouchlineAudioComponent.h"
#include "StadiumBuilder.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "../TouchlineDuel.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include <cfloat>

ATouchlineGameMode::ATouchlineGameMode()
{
	PrimaryActorTick.bCanEverTick = true;

	PlayerControllerClass = ATouchlinePlayerController::StaticClass();
	DefaultPawnClass = nullptr; // Controllers drive selected AFootballerCharacter pawns via GameMode
	HUDClass = ATouchlineHUD::StaticClass();
	MatchAudio = CreateDefaultSubobject<UTouchlineAudioComponent>(TEXT("MatchAudio"));

	TacticalCoordinator = CreateDefaultSubobject<UTeamTacticalCoordinator>(TEXT("TacticalCoordinator"));
}

void ATouchlineGameMode::BeginPlay()
{
	Super::BeginPlay();

	if (!UGameplayStatics::GetActorOfClass(this, AStadiumBuilder::StaticClass()))
	{
		GetWorld()->SpawnActor<AStadiumBuilder>();
	}
	SpawnFallbackPitchIfEmpty();
	SpawnMatchActors();
	EnsureLocalPlayers();

	bTeamIsBot[0] = false;
	bTeamIsBot[1] = !bSpawnSecondLocalPlayer;
	RemainingClockSeconds = MatchDurationSeconds;

	ResetForKickoff(ETouchlineTeam::Coral);
	if (BroadcastCamera)
	{
		BroadcastCamera->SnapToTargets();
	}
}

void ATouchlineGameMode::StartCpuMatch(ECpuDifficulty Difficulty, float DurationSec)
{
	CpuDifficulty = Difficulty;
	bSpawnSecondLocalPlayer = false;
	bTeamIsBot[0] = false;
	bTeamIsBot[1] = true;
	MatchDurationSeconds = FMath::Clamp(DurationSec, 60.f, 900.f);
	RemainingClockSeconds = MatchDurationSeconds;
	CoralScore = SkyScore = 0;
	Stats = FMatchStats{};
	ResetPlayersForNewMatch();
	ResetForKickoff(ETouchlineTeam::Coral);
}

void ATouchlineGameMode::StartTwoPlayerLocalMatch(float DurationSec)
{
	bSpawnSecondLocalPlayer = true;
	bTeamIsBot[0] = false;
	bTeamIsBot[1] = false;
	EnsureLocalPlayers();
	MatchDurationSeconds = FMath::Clamp(DurationSec, 60.f, 900.f);
	RemainingClockSeconds = MatchDurationSeconds;
	CoralScore = SkyScore = 0;
	Stats = FMatchStats{};
	ResetPlayersForNewMatch();
	ResetForKickoff(ETouchlineTeam::Coral);
}

void ATouchlineGameMode::ResetPlayersForNewMatch()
{
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P)) continue;
		P->bSentOff = false;
		P->SetActorHiddenInGame(false);
		P->SetActorEnableCollision(true);
		P->YellowCards = 0;
		P->FoulsCommitted = 0;
		P->Stamina = 1.f;
		P->bExhausted = false;
	}
}

void ATouchlineGameMode::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	const float Dt = FMath::Clamp(DeltaTime, 0.f, 0.05f);
	if (Dt <= 0.f || !MatchBall) return;

	if (Phase == EMatchPhase::Ended)
	{
		return;
	}

	if (Phase != EMatchPhase::Playing)
	{
		PauseTimer -= Dt;
		if (PauseTimer <= 0.f)
		{
			if (Phase == EMatchPhase::Goal)
			{
				ResetForKickoff(KickoffTeam);
			}
			else
			{
				Phase = EMatchPhase::Playing;
				StatusMessage = TEXT("PLAY");
				EmitEvent(TEXT("Whistle"), TEXT("Kickoff"));
			}
		}
		return;
	}

	RemainingClockSeconds = FMath::Max(0.f, RemainingClockSeconds - Dt);
	if (RemainingClockSeconds <= 0.f)
	{
		Phase = EMatchPhase::Ended;
		StatusMessage = CoralScore == SkyScore
			? TEXT("FULL TIME · DRAW")
			: (CoralScore > SkyScore ? TEXT("FULL TIME · CORAL WINS") : TEXT("FULL TIME · SKY WINS"));
		EmitEvent(TEXT("Whistle"), TEXT("FullTime"));
		return;
	}

	if (AFootballerCharacter* BallOwner = MatchBall->OwnerPlayer)
	{
		Stats.ForTeam(BallOwner->Team).PossessionTime += Dt;
	}

	StepAutoSwitching(Dt);

	FFootballerInputState TeamInputs[2];
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ATouchlinePlayerController* PC = Cast<ATouchlinePlayerController>(It->Get()))
		{
			const int32 Idx = TouchlinePitch::TeamIndex(PC->ControlledTeam);
			TeamInputs[Idx] = PC->CurrentInputState;
		}
	}

	const float Elapsed = MatchDurationSeconds - RemainingClockSeconds;
	for (int32 TeamIdx = 0; TeamIdx < 2; ++TeamIdx)
	{
		const ETouchlineTeam Team = TeamIdx == 0 ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
		TacticalCoordinator->UpdateTeamContext(Team, Players, MatchBall, bTeamIsBot[TeamIdx], GetSelectedPlayer(Team), TeamInputs[TeamIdx], Dt);
	}

	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P) || P->bSentOff) continue;

		const int32 TeamIdx = TouchlinePitch::TeamIndex(P->Team);
		if (P->Attributes.Role == EPlayerRole::GK && MatchBall->OwnerPlayer != P)
		{
			TacticalCoordinator->EvaluateKeeperDive(P, MatchBall, CpuDifficulty, Elapsed);
		}

		const bool bHuman = !bTeamIsBot[TeamIdx] && P == GetSelectedPlayer(P->Team) && (P->Attributes.Role != EPlayerRole::GK || MatchBall->OwnerPlayer == P);
		if (bHuman)
		{
			const FFootballerInputState& Inp = TeamInputs[TeamIdx];
			P->DriveLocomotion(Inp.MoveAxis, Inp.bSprint, Inp.bJockeyOrFinesse, MatchBall, true, Dt);
		}
		else
		{
			if (P->PlanRefreshTimer <= 0.f || P->Attributes.Role == EPlayerRole::GK || P == MatchBall->OwnerPlayer || MatchBall->IntendedReceiver == P)
			{
				TacticalCoordinator->PlanPlayerMovement(P, Players, MatchBall, Elapsed);
			}
			const FVector Delta = P->TacticalTargetCm - P->GetActorLocation();
			const float Dist2D = Delta.Size2D();
			const FVector2D Dir = Dist2D > 15.f ? FVector2D(Delta.X, Delta.Y).GetSafeNormal() : FVector2D::ZeroVector;
			const bool bReqSprint = P->TacticalTargetSpeedCm > 650.f && Dist2D > 450.f;
			P->DriveLocomotion(Dir, bReqSprint, false, MatchBall, false, Dt);
		}

		if (P->ActiveLungeTime > 0.f)
		{
			ResolveChallenge(P, P->bSlideLunge);
		}
	}

	// Execute buffered one-touch kicks or CPU carrier decisions
	if (AFootballerCharacter* Carrier = MatchBall->OwnerPlayer)
	{
		if (Carrier->QueuedAction.bValid && Carrier->ControlSettlingTime <= 0.f && Carrier->ActionCooldown <= 0.f)
		{
			const FQueuedFootballAction Q = Carrier->QueuedAction;
			Carrier->QueuedAction.bValid = false;
			AFootballerCharacter* SwitchTarget = nullptr;
			if (Carrier->TryExecuteKick(Q.Kind, Q.AimDirection, Q.Power, Q.bModifier, MatchBall, Players, TacticalCoordinator, Stats, SwitchTarget))
			{
				if (SwitchTarget && !bTeamIsBot[TouchlinePitch::TeamIndex(Carrier->Team)])
				{
					SetSelectedPlayer(Carrier->Team, SwitchTarget);
				}
			}
		}
		else if (bTeamIsBot[TouchlinePitch::TeamIndex(Carrier->Team)] || Carrier->Attributes.Role == EPlayerRole::GK)
		{
			if (bTeamIsBot[TouchlinePitch::TeamIndex(Carrier->Team)])
			{
				TacticalCoordinator->EvaluateCpuCarrierDecision(Carrier, Players, MatchBall, CpuDifficulty, Elapsed, Stats, this);
			}
		}

		// AI pressing tackle when close enough (never auto-tackle for a human-controlled outfield defender)
		for (AFootballerCharacter* Opp : Players)
		{
			if (!IsValid(Opp) || Opp->bSentOff || Opp->Team == Carrier->Team || Opp->ActionCooldown > 0.f || Opp->TackleCooldown > 0.f) continue;
			const int32 OppTeamIdx = TouchlinePitch::TeamIndex(Opp->Team);
			const bool bHumanControlled = !bTeamIsBot[OppTeamIdx] && Opp == GetSelectedPlayer(Opp->Team) && Opp->Attributes.Role != EPlayerRole::GK;
			if (bHumanControlled) continue;
			const FTeamTacticalContext& OppCtx = TacticalCoordinator->GetContext(Opp->Team);
			const bool bIsPresser = (Opp == OppCtx.Presser || Opp->Attributes.Role == EPlayerRole::GK);
			if (!bIsPresser) continue;

			const float DistToBall = FVector::Dist2D(Opp->GetActorLocation(), MatchBall->GetActorLocation());
			if (DistToBall < (Opp->Attributes.Role == EPlayerRole::GK ? 210.f : 195.f))
			{
				Opp->ChallengeCommitTimer += Dt;
				if (Opp->ChallengeCommitTimer > (Opp->Attributes.Role == EPlayerRole::GK ? 0.18f : 0.36f / TouchlinePitch::DifficultyScale(CpuDifficulty)))
				{
					const FVector ToBall3D = MatchBall->GetActorLocation() - Opp->GetActorLocation();
					// Hold off when the only route is through the carrier's back; that is an automatic foul.
					const FVector2D FromCarrier = FVector2D(Opp->GetActorLocation() - Carrier->GetActorLocation()).GetSafeNormal();
					if (FVector2D::DotProduct(FVector2D(Carrier->GetActorForwardVector().GetSafeNormal2D()), FromCarrier) < -0.55f) continue;
					// Square up to the ball first so the reach test is judged on a facing tackler.
					Opp->SetActorRotation(FVector(ToBall3D.X, ToBall3D.Y, 0.f).Rotation());
					Opp->TryTackle(false, FVector2D(ToBall3D.X, ToBall3D.Y).GetSafeNormal(), MatchBall, Players, this);
				}
			}
			else
			{
				Opp->ChallengeCommitTimer = 0.f;
			}
		}
	}

	StepPlayerSeparation(Dt);
	StepBallPickupAndGoalChecks(Dt);
}

void ATouchlineGameMode::SpawnFallbackPitchIfEmpty()
{
	TArray<AActor*> TaggedPitch;
	UGameplayStatics::GetAllActorsWithTag(GetWorld(), TEXT("TouchlinePitch"), TaggedPitch);
	if (TaggedPitch.Num() > 0)
	{
		return;
	}

	UStaticMesh* CubeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	if (!CubeMesh) return;
	UMaterialInterface* BasicMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	// Pitch surface (105m x 68m + runnable apron)
	AStaticMeshActor* Turf = GetWorld()->SpawnActor<AStaticMeshActor>(FVector(0.f, 0.f, -50.f), FRotator::ZeroRotator);
	if (Turf && Turf->GetStaticMeshComponent())
	{
		Turf->Tags.Add(TEXT("TouchlinePitch"));
		Turf->GetStaticMeshComponent()->SetStaticMesh(CubeMesh);
		Turf->GetStaticMeshComponent()->SetWorldScale3D(FVector(115.f, 78.f, 1.f));
		if (BasicMat)
		{
			UMaterialInstanceDynamic* Dyn = UMaterialInstanceDynamic::Create(BasicMat, Turf);
			Dyn->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.11f, 0.34f, 0.15f));
			Dyn->SetVectorParameterValue(TEXT("BaseColor"), FLinearColor(0.11f, 0.34f, 0.15f));
			Turf->GetStaticMeshComponent()->SetMaterial(0, Dyn);
		}
	}

	// Goal frames (7.32m wide x 2.44m tall) on both goal lines
	auto SpawnPost = [&](const FVector& Pos, const FVector& Scale)
	{
		AStaticMeshActor* Post = GetWorld()->SpawnActor<AStaticMeshActor>(Pos, FRotator::ZeroRotator);
		if (Post && Post->GetStaticMeshComponent())
		{
			Post->GetStaticMeshComponent()->SetStaticMesh(CubeMesh);
			Post->GetStaticMeshComponent()->SetWorldScale3D(Scale);
			if (BasicMat)
			{
				UMaterialInstanceDynamic* Dyn = UMaterialInstanceDynamic::Create(BasicMat, Post);
				Dyn->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.95f, 0.95f, 0.95f));
				Post->GetStaticMeshComponent()->SetMaterial(0, Dyn);
			}
		}
	};

	for (const float Side : { -1.f, 1.f })
	{
		const float GX = Side * TouchlinePitch::HalfLengthCm;
		SpawnPost(FVector(GX, -TouchlinePitch::GoalHalfWidthCm, TouchlinePitch::CrossbarHeightCm * 0.5f), FVector(0.14f, 0.14f, TouchlinePitch::CrossbarHeightCm / 100.f));
		SpawnPost(FVector(GX, TouchlinePitch::GoalHalfWidthCm, TouchlinePitch::CrossbarHeightCm * 0.5f), FVector(0.14f, 0.14f, TouchlinePitch::CrossbarHeightCm / 100.f));
		SpawnPost(FVector(GX, 0.f, TouchlinePitch::CrossbarHeightCm), FVector(0.14f, (TouchlinePitch::GoalHalfWidthCm * 2.f) / 100.f, 0.14f));
	}
}

void ATouchlineGameMode::SpawnMatchActors()
{
	UWorld* World = GetWorld();
	if (!World) return;

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	UClass* BallUClass = BallClass ? *BallClass : AFootballBall::StaticClass();
	MatchBall = World->SpawnActor<AFootballBall>(BallUClass, FVector(0.f, 0.f, TouchlinePitch::BallRadiusCm), FRotator::ZeroRotator, Params);

	UClass* CamUClass = BroadcastCameraClass ? *BroadcastCameraClass : ABroadcastCameraActor::StaticClass();
	BroadcastCamera = World->SpawnActor<ABroadcastCameraActor>(CamUClass, FVector(0.f, 4500.f, 2500.f), FRotator::ZeroRotator, Params);
	if (BroadcastCamera)
	{
		BroadcastCamera->TrackedBall = MatchBall;
	}

	UClass* PlayerUClass = FootballerClass ? *FootballerClass : AFootballerCharacter::StaticClass();
	Players.Empty(22);

	for (int32 TeamIdx = 0; TeamIdx < 2; ++TeamIdx)
	{
		const ETouchlineTeam Team = TeamIdx == 0 ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
		for (int32 Slot = 0; Slot < 11; ++Slot)
		{
			const FPlayerAttributes Attr = TouchlinePitch::GetDefaultRosterTemplate(Team, Slot);
			AFootballerCharacter* Char = World->SpawnActor<AFootballerCharacter>(PlayerUClass, Attr.HomePositionCm + FVector(0.f, 0.f, 90.f), FRotator::ZeroRotator, Params);
			if (Char)
			{
				Char->InitializeIdentity(TeamIdx * 11 + Slot, Team, Attr);
				Players.Add(Char);
			}
		}
	}
}

void ATouchlineGameMode::EnsureLocalPlayers()
{
	UWorld* World = GetWorld();
	if (!World) return;

	if (ATouchlinePlayerController* P0 = Cast<ATouchlinePlayerController>(UGameplayStatics::GetPlayerController(World, 0)))
	{
		P0->ControlledTeam = ETouchlineTeam::Coral;
		if (BroadcastCamera) P0->SetViewTarget(BroadcastCamera);
	}

	if (bSpawnSecondLocalPlayer && UGameplayStatics::GetPlayerController(World, 1) == nullptr)
	{
		if (APlayerController* P1Raw = UGameplayStatics::CreatePlayer(World, 1, true))
		{
			if (ATouchlinePlayerController* P1 = Cast<ATouchlinePlayerController>(P1Raw))
			{
				P1->ControlledTeam = ETouchlineTeam::Sky;
				if (BroadcastCamera) P1->SetViewTarget(BroadcastCamera);
			}
		}
	}
}

void ATouchlineGameMode::ResetForKickoff(ETouchlineTeam KickingTeam)
{
	KickoffTeam = KickingTeam;
	const float Sign = TouchlinePitch::AttackSign(KickingTeam);

	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P)) continue;
		const FVector Facing(TouchlinePitch::AttackSign(P->Team), 0.f, 0.f);
		P->ResetForRestart(P->Attributes.HomePositionCm, Facing);
		if (P->Team != KickingTeam)
		{
			FVector Pos = P->GetActorLocation();
			Pos.X = KickingTeam == ETouchlineTeam::Coral ? FMath::Max(Pos.X, 450.f) : FMath::Min(Pos.X, -450.f);
			P->SetActorLocation(Pos);
		}
	}

	const int32 KickTeamIdx = TouchlinePitch::TeamIndex(KickingTeam);
	AFootballerCharacter* Kicker = Players.IsValidIndex(KickTeamIdx * 11 + 9) ? Players[KickTeamIdx * 11 + 9] : nullptr;
	AFootballerCharacter* Support = Players.IsValidIndex(KickTeamIdx * 11 + 10) ? Players[KickTeamIdx * 11 + 10] : nullptr;
	if (Kicker)
	{
		Kicker->SetActorLocation(FVector(-Sign * 150.f, 0.f, 90.f));
	}
	if (Support && Support != Kicker)
	{
		Support->SetActorLocation(FVector(-Sign * 750.f, 600.f, 90.f));
	}

	if (MatchBall)
	{
		MatchBall->ResetBallAt(FVector(0.f, 0.f, 0.f));
		if (Kicker)
		{
			MatchBall->SetPossession(Kicker, 0.f);
		}
	}

	SetSelectedPlayer(KickingTeam, Kicker);
	const ETouchlineTeam OppTeam = KickingTeam == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
	const int32 OppIdx = TouchlinePitch::TeamIndex(OppTeam);
	SetSelectedPlayer(OppTeam, Players.IsValidIndex(OppIdx * 11 + 9) ? Players[OppIdx * 11 + 9] : nullptr);

	Phase = EMatchPhase::Kickoff;
	PauseTimer = 1.1f;
	StatusMessage = TEXT("KICKOFF");
}

void ATouchlineGameMode::SetSelectedPlayer(ETouchlineTeam Team, AFootballerCharacter* NewSelected)
{
	TObjectPtr<AFootballerCharacter>& Slot = (Team == ETouchlineTeam::Coral) ? CoralSelectedPlayer : SkySelectedPlayer;
	if (IsValid(Slot))
	{
		Slot->SetHumanSelectedVisual(false);
	}
	Slot = NewSelected;
	if (IsValid(NewSelected))
	{
		NewSelected->SetHumanSelectedVisual(true);
	}
	if (BroadcastCamera)
	{
		BroadcastCamera->PrimaryTrackedPlayer = CoralSelectedPlayer;
		BroadcastCamera->SecondaryTrackedPlayer = bSpawnSecondLocalPlayer ? SkySelectedPlayer : nullptr;
	}
}

AFootballerCharacter* ATouchlineGameMode::GetSelectedPlayer(ETouchlineTeam Team) const
{
	return Team == ETouchlineTeam::Coral ? CoralSelectedPlayer : SkySelectedPlayer;
}

bool ATouchlineGameMode::DoesTeamHavePossession(ETouchlineTeam Team) const
{
	if (!MatchBall) return false;
	if (IsValid(MatchBall->OwnerPlayer)) return MatchBall->OwnerPlayer->Team == Team;
	return MatchBall->bHasActivePass && MatchBall->PassTeam == Team;
}

void ATouchlineGameMode::HandlePlayerKick(ETouchlineTeam Team, EKickKind Kind, const FVector2D& AimWorldDir, float Power, bool bFinesse)
{
	if (Phase != EMatchPhase::Playing || !MatchBall) return;
	AFootballerCharacter* Selected = GetSelectedPlayer(Team);
	if (!IsValid(Selected)) return;

	AFootballerCharacter* SwitchTarget = nullptr;
	if (Selected->TryExecuteKick(Kind, AimWorldDir, Power, bFinesse, MatchBall, Players, TacticalCoordinator, Stats, SwitchTarget))
	{
		if (SwitchTarget)
		{
			SetSelectedPlayer(Team, SwitchTarget);
		}
		EmitEvent(TEXT("Kick"), Kind == EKickKind::Shoot ? TEXT("Shot") : TEXT("Pass"));
	}
}

void ATouchlineGameMode::HandlePlayerSwitch(ETouchlineTeam Team, const FVector2D& StickDir)
{
	if (Phase == EMatchPhase::Ended || !MatchBall) return;
	if (IsValid(MatchBall->OwnerPlayer) && MatchBall->OwnerPlayer->Team == Team)
	{
		SetSelectedPlayer(Team, MatchBall->OwnerPlayer);
		return;
	}

	AFootballerCharacter* Cur = GetSelectedPlayer(Team);
	AFootballerCharacter* Next = TacticalCoordinator->FindBestDefenderForSwitch(Team, Cur, StickDir, Players, MatchBall, Cur);
	if (!Next && !StickDir.IsNearlyZero())
	{
		Next = TacticalCoordinator->FindBestDefenderForSwitch(Team, Cur, FVector2D::ZeroVector, Players, MatchBall, Cur);
	}
	if (Next)
	{
		SetSelectedPlayer(Team, Next);
		SwitchLockTimer[TouchlinePitch::TeamIndex(Team)] = 0.55f;
	}
}

void ATouchlineGameMode::HandlePlayerStandingTackle(ETouchlineTeam Team, const FVector2D& AimWorldDir)
{
	if (Phase != EMatchPhase::Playing) return;
	if (AFootballerCharacter* Selected = GetSelectedPlayer(Team))
	{
		Selected->TryTackle(false, AimWorldDir, MatchBall, Players, this);
	}
}

void ATouchlineGameMode::HandlePlayerSlideOrFeint(ETouchlineTeam Team, const FVector2D& AimWorldDir)
{
	if (Phase != EMatchPhase::Playing || !MatchBall) return;
	AFootballerCharacter* Selected = GetSelectedPlayer(Team);
	if (!IsValid(Selected)) return;

	if (MatchBall->OwnerPlayer == Selected)
	{
		Selected->TryBodyFeint(AimWorldDir, MatchBall);
	}
	else
	{
		Selected->TryTackle(true, AimWorldDir, MatchBall, Players, this);
	}
}

void ATouchlineGameMode::HandlePlayerRightStickFlick(ETouchlineTeam Team, const FVector2D& StickDir)
{
	if (Phase != EMatchPhase::Playing || !MatchBall) return;
	AFootballerCharacter* Selected = GetSelectedPlayer(Team);
	if (IsValid(Selected) && MatchBall->OwnerPlayer == Selected)
	{
		Selected->TryBodyFeint(StickDir, MatchBall);
	}
	else
	{
		HandlePlayerSwitch(Team, StickDir);
	}
}

void ATouchlineGameMode::ResolveChallenge(AFootballerCharacter* Tackler, bool bSlide)
{
	if (!IsValid(Tackler) || !MatchBall) return;
	AFootballerCharacter* BallOwner = MatchBall->OwnerPlayer;
	if (IsValid(BallOwner) && BallOwner->Team == Tackler->Team) return;
	if (MatchBall->PickupLockTimer > 0.f || (!IsValid(BallOwner) && !bSlide) || MatchBall->GetBallHeightAboveTurf() > 50.f) return;

	const FVector DeltaBall = MatchBall->GetActorLocation() - Tackler->GetActorLocation();
	const FVector2D ToBall = FVector2D(DeltaBall.X, DeltaBall.Y).GetSafeNormal();
	const FVector TacklerFwd = Tackler->GetActorForwardVector().GetSafeNormal2D();
	const float DistBall = FVector::Dist2D(Tackler->GetActorLocation(), MatchBall->GetActorLocation());
	const bool bReach = DistBall <= (bSlide ? 250.f : 190.f) && FVector2D::DotProduct(ToBall, FVector2D(TacklerFwd.X, TacklerFwd.Y)) >= -0.15f;

	auto IsFromBehind = [&](const AFootballerCharacter* Victim)
	{
		const FVector DeltaVictim = Tackler->GetActorLocation() - Victim->GetActorLocation();
		const FVector2D Offset = FVector2D(DeltaVictim.X, DeltaVictim.Y).GetSafeNormal();
		const FVector VictimFwd = Victim->GetActorForwardVector().GetSafeNormal2D();
		return FVector2D::DotProduct(FVector2D(VictimFwd.X, VictimFwd.Y), Offset) < -0.55f;
	};

	if (IsValid(BallOwner) && FVector::Dist2D(Tackler->GetActorLocation(), BallOwner->GetActorLocation()) < (bSlide ? 230.f : 170.f) && (IsFromBehind(BallOwner) || !bReach))
	{
		Tackler->ActiveLungeTime = 0.f;
		CommitFoul(Tackler, BallOwner, bSlide, IsFromBehind(BallOwner));
		return;
	}

	if (!bReach || (IsValid(BallOwner) && IsFromBehind(BallOwner))) return;

	Tackler->ActiveLungeTime = 0.f;
	if (IsValid(BallOwner))
	{
		Stats.ForTeam(Tackler->Team).Tackles++;
		BallOwner->DispossessedCooldown = 0.25f;
		BallOwner->ActionCooldown = 0.38f;
		BallOwner->ControlSettlingTime = 0.f;
		BallOwner->QueuedAction.bValid = false;
	}

	const FVector TacklerVel = Tackler->GetVelocity();
	const float PokeSpeed = bSlide ? 1050.f : (320.f + FMath::Min(160.f, TacklerVel.Size2D() * 0.22f));
	FVector LaunchVel(ToBall.X * PokeSpeed + TacklerVel.X * 0.25f, ToBall.Y * PokeSpeed + TacklerVel.Y * 0.25f, bSlide ? 140.f : 40.f);
	if (!bSlide && IsValid(BallOwner))
	{
		// A standing poke also knocks the ball off to one side of the carrier, so it isn't rolled straight back to them.
		const FVector ToOwner = BallOwner->GetActorLocation() - MatchBall->GetActorLocation();
		float Side = FMath::Sign(ToBall.X * ToOwner.Y - ToBall.Y * ToOwner.X);
		if (Side == 0.f) Side = (Tackler->PlayerId % 2) ? 1.f : -1.f;
		LaunchVel.X += ToBall.Y * Side * 240.f;
		LaunchVel.Y -= ToBall.X * Side * 240.f;
	}
	MatchBall->ReleaseForKick(MatchBall->GetActorLocation(), LaunchVel, 0.f, false, false, Tackler, 0.09f);
	StatusMessage = bSlide ? TEXT("SLIDE TACKLE") : TEXT("BALL CHALLENGED");
	EmitEvent(TEXT("Tackle"), StatusMessage);
}

void ATouchlineGameMode::CommitFoul(AFootballerCharacter* Offender, AFootballerCharacter* Victim, bool bSlide, bool bFromBehind)
{
	FTeamMatchStats& TeamStats = Stats.ForTeam(Offender->Team);
	Offender->FoulsCommitted++;
	TeamStats.Fouls++;

	const bool bStraightRed = bSlide && bFromBehind && Offender->GetVelocity().Size2D() > 740.f;
	const bool bYellow = !bStraightRed && ((bFromBehind && (bSlide || Offender->GetVelocity().Size2D() > 400.f))
		|| (bSlide && FMath::FRand() < 0.55f) || Offender->FoulsCommitted >= 2);

	if (bStraightRed)
	{
		Offender->bSentOff = true;
		Offender->SetActorHiddenInGame(true);
		Offender->SetActorEnableCollision(false);
		TeamStats.RedCards++;
		StatusMessage = TEXT("RED CARD");
	}
	else if (bYellow)
	{
		Offender->YellowCards++;
		TeamStats.YellowCards++;
		if (Offender->YellowCards >= 2)
		{
			Offender->bSentOff = true;
			Offender->SetActorHiddenInGame(true);
			Offender->SetActorEnableCollision(false);
			TeamStats.RedCards++;
			StatusMessage = TEXT("RED CARD · 2ND YELLOW");
		}
		else
		{
			StatusMessage = TEXT("YELLOW CARD");
		}
	}
	else
	{
		StatusMessage = TEXT("FOUL · FREE KICK");
	}

	EmitEvent(TEXT("Whistle"), StatusMessage);
	SetupQuickRestart(Victim->Team, Victim->GetActorLocation(), StatusMessage);
}

void ATouchlineGameMode::StepAutoSwitching(float DeltaTime)
{
	const FVector BallLoc = MatchBall->GetActorLocation();
	const FVector BallVel = MatchBall->GetBallVelocity();
	const AFootballerCharacter* BallOwner = MatchBall->OwnerPlayer;

	for (int32 TeamIdx = 0; TeamIdx < 2; ++TeamIdx)
	{
		SwitchLockTimer[TeamIdx] = FMath::Max(0.f, SwitchLockTimer[TeamIdx] - DeltaTime);
		if (bTeamIsBot[TeamIdx] || SwitchLockTimer[TeamIdx] > 0.f) continue;

		const ETouchlineTeam Team = TeamIdx == 0 ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
		AFootballerCharacter* Sel = GetSelectedPlayer(Team);
		if (!IsValid(Sel)) continue;

		if (!IsValid(BallOwner) && !MatchBall->bHasActivePass)
		{
			AFootballerCharacter* Best = TacticalCoordinator->FindBestDefenderForSwitch(Team, nullptr, FVector2D::ZeroVector, Players, MatchBall, Sel);
			const FVector2D PredXY(BallLoc.X + BallVel.X * 0.25f, BallLoc.Y + BallVel.Y * 0.25f);
			if (Best && Best != Sel && FVector::Dist2D(Sel->GetActorLocation(), BallLoc) > 360.f &&
				TacticalCoordinator->ComputeSwitchScore(Team, Best, PredXY, nullptr, MatchBall) + 40.f < TacticalCoordinator->ComputeSwitchScore(Team, Sel, PredXY, nullptr, MatchBall))
			{
				SetSelectedPlayer(Team, Best);
				SwitchLockTimer[TeamIdx] = 0.22f;
			}
		}
		else if (!IsValid(BallOwner) && MatchBall->bHasActivePass && MatchBall->PassTeam != Team)
		{
			AFootballerCharacter* Best = TacticalCoordinator->FindBestDefenderForSwitch(Team, nullptr, FVector2D::ZeroVector, Players, MatchBall, Sel);
			const FVector2D InterceptXY = MatchBall->bPassIsLob
				? FMath::Lerp(FVector2D(BallLoc.X, BallLoc.Y), FVector2D(MatchBall->PassTargetLocation.X, MatchBall->PassTargetLocation.Y), 0.5f)
				: FVector2D(
					FMath::Clamp(BallLoc.X + BallVel.X * 0.3f, -TouchlinePitch::HalfLengthCm + 200.f, TouchlinePitch::HalfLengthCm - 200.f),
					FMath::Clamp(BallLoc.Y + BallVel.Y * 0.3f, -TouchlinePitch::HalfWidthCm + 200.f, TouchlinePitch::HalfWidthCm - 200.f));
			const float SelDist = FVector2D::Distance(FVector2D(Sel->GetActorLocation().X, Sel->GetActorLocation().Y), InterceptXY);
			const float BestDist = Best ? FVector2D::Distance(FVector2D(Best->GetActorLocation().X, Best->GetActorLocation().Y), InterceptXY) : FLT_MAX;
			if (Best && Best != Sel && (BestDist + 460.f < SelDist || (MatchBall->bPassIsLob && SelDist > 950.f)))
			{
				SetSelectedPlayer(Team, Best);
				SwitchLockTimer[TeamIdx] = 0.28f;
			}
		}
		else if (IsValid(BallOwner) && BallOwner->Team != Team)
		{
			const bool bBehind = Team == ETouchlineTeam::Sky ? (Sel->GetActorLocation().X < BallOwner->GetActorLocation().X - 180.f) : (Sel->GetActorLocation().X > BallOwner->GetActorLocation().X + 180.f);
			if (FVector::Dist2D(Sel->GetActorLocation(), BallLoc) > 780.f && (bBehind || FVector::Dist2D(Sel->GetActorLocation(), BallLoc) > 1750.f))
			{
				AFootballerCharacter* Best = TacticalCoordinator->FindBestDefenderForSwitch(Team, nullptr, FVector2D::ZeroVector, Players, MatchBall, Sel);
				if (Best && Best != Sel && FVector::Dist2D(Best->GetActorLocation(), BallLoc) + 650.f < FVector::Dist2D(Sel->GetActorLocation(), BallLoc))
				{
					SetSelectedPlayer(Team, Best);
					SwitchLockTimer[TeamIdx] = 0.42f;
				}
			}
		}
	}
}

void ATouchlineGameMode::StepPlayerSeparation(float DeltaTime)
{
	const float MinDist = 95.f; // shoulder to shoulder
	for (int32 i = 0; i < Players.Num(); ++i)
	{
		AFootballerCharacter* A = Players[i];
		if (!IsValid(A) || A->bSentOff) continue;
		for (int32 j = i + 1; j < Players.Num(); ++j)
		{
			AFootballerCharacter* B = Players[j];
			if (!IsValid(B) || B->bSentOff) continue;
			const FVector Delta = B->GetActorLocation() - A->GetActorLocation();
			const float D = Delta.Size2D();
			if (D < MinDist && D > 1.f)
			{
				const FVector Dir = FVector(Delta.X, Delta.Y, 0.f) / D;
				const float Push = (MinDist - D) * (1.f - FMath::Exp(-12.f * DeltaTime)) * 0.5f;
				A->SetActorLocation(A->GetActorLocation() - Dir * Push);
				B->SetActorLocation(B->GetActorLocation() + Dir * Push);

				// Bodies colliding trade momentum; the stronger player gives up less of theirs.
				UCharacterMovementComponent* MoveA = A->GetCharacterMovement();
				UCharacterMovementComponent* MoveB = B->GetCharacterMovement();
				const float Closing = FVector::DotProduct(MoveA->Velocity - MoveB->Velocity, Dir);
				if (Closing > 0.f)
				{
					// Whoever has the ball braces against the challenge and gives up less speed.
				const float ShareA = A->bHasBall ? 0.35f : (B->bHasBall ? 0.65f : 0.5f);
					MoveA->Velocity -= Dir * Closing * 0.7f * ShareA;
					MoveB->Velocity += Dir * Closing * 0.7f * (1.f - ShareA);
				}
			}
		}
	}
}

void ATouchlineGameMode::StepBallPickupAndGoalChecks(float DeltaTime)
{
	const FVector BallLoc = MatchBall->GetActorLocation();
	const FVector BallVel = MatchBall->GetBallVelocity();
	const float BallHeight = MatchBall->GetBallHeightAboveTurf();

	if (MatchBall->OwnerPlayer == nullptr && MatchBall->PickupLockTimer <= 0.f)
	{
		AFootballerCharacter* BestClaimer = nullptr;
		float BestDist = FLT_MAX;

		for (AFootballerCharacter* P : Players)
		{
			if (!IsValid(P) || P->bSentOff || P->DispossessedCooldown > 0.f) continue;
			if (P->ActionCooldown > 0.f && P->Team == MatchBall->LastTouchTeam) continue;

			const bool bKeeperInBox = P->Attributes.Role == EPlayerRole::GK && TouchlinePitch::IsInPenaltyBox(P->Team, P->GetActorLocation());
			const float Radius = bKeeperInBox ? (MatchBall->bIsActiveShot ? 135.f : 220.f) : (MatchBall->IntendedReceiver == P ? 180.f : 120.f);
			const float MaxReachZ = bKeeperInBox ? 270.f : 250.f;
			const float D = FVector::Dist2D(P->GetActorLocation(), BallLoc);

			if (D < Radius && BallHeight <= MaxReachZ && D < BestDist)
			{
				BestDist = D;
				BestClaimer = P;
			}
		}

		if (BestClaimer)
		{
			if (MatchBall->OffsideFlaggedPlayerIds.Contains(BestClaimer->PlayerId) && MatchBall->LastTouchTeam == BestClaimer->Team)
			{
				const ETouchlineTeam Opp = BestClaimer->Team == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
				SetupQuickRestart(Opp, BestClaimer->GetActorLocation(), TEXT("OFFSIDE"));
				return;
			}

			const float Speed2D = BallVel.Size2D();
			if (MatchBall->bIsActiveShot && !(BestClaimer->Attributes.Role == EPlayerRole::GK && Speed2D < 2150.f && BestClaimer->DiveTimer <= 0.f))
			{
				const FVector DeflectDir = (-BallVel.GetSafeNormal2D() + FVector(0.f, FMath::Sign(BallLoc.Y - BestClaimer->GetActorLocation().Y) * 0.5f, 0.f)).GetSafeNormal();
				const float ParrySpeed = Speed2D * (BestClaimer->Attributes.Role == EPlayerRole::GK ? 0.44f : 0.32f);
				MatchBall->ReleaseForKick(BallLoc, DeflectDir * ParrySpeed + FVector(0.f, 0.f, 150.f), 0.f, false, false, BestClaimer, 0.13f);
				BestClaimer->ActionCooldown = 0.35f;
				BestClaimer->TriggerMotion(EFootballerMotion::Block, 0.34f);
				StatusMessage = BestClaimer->Attributes.Role == EPlayerRole::GK ? TEXT("SAVE · LOOSE BALL") : TEXT("SHOT BLOCKED");
				EmitEvent(TEXT("Save"), StatusMessage);
			}
			else
			{
				const float Settle = FMath::Clamp(0.07f + (BallVel - BestClaimer->GetVelocity()).Size2D() / 22000.f, 0.07f, 0.28f);
				BestClaimer->ControlSettlingTime = Settle;
				BestClaimer->TriggerMotion(EFootballerMotion::Touch, FMath::Max(0.18f, Settle));
				MatchBall->SetPossession(BestClaimer, 0.07f);
				SetSelectedPlayer(BestClaimer->Team, BestClaimer);
				EmitEvent(TEXT("Touch"), BestClaimer->Attributes.Surname.ToString());
			}
		}
	}

	// Goal line and boundary checks
	if (FMath::Abs(BallLoc.X) > TouchlinePitch::HalfLengthCm)
	{
		if (FMath::Abs(BallLoc.Y) < TouchlinePitch::GoalHalfWidthCm && BallHeight < TouchlinePitch::CrossbarHeightCm)
		{
			const ETouchlineTeam ScorerTeam = BallLoc.X > TouchlinePitch::HalfLengthCm ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
			if (ScorerTeam == ETouchlineTeam::Coral) CoralScore++; else SkyScore++;
			Phase = EMatchPhase::Goal;
			PauseTimer = 2.0f;
			KickoffTeam = ScorerTeam == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
			StatusMessage = ScorerTeam == ETouchlineTeam::Coral ? TEXT("GOAL · CORAL FC") : TEXT("GOAL · SKY UNITED");
			EmitEvent(TEXT("Goal"), StatusMessage);
			return;
		}

		const ETouchlineTeam Defending = BallLoc.X < 0.f ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
		const ETouchlineTeam Attacking = Defending == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
		if (MatchBall->LastTouchTeam == Defending)
		{
			const FVector CornerPos(BallLoc.X < 0.f ? -TouchlinePitch::HalfLengthCm + 100.f : TouchlinePitch::HalfLengthCm - 100.f, BallLoc.Y < 0.f ? -TouchlinePitch::HalfWidthCm + 100.f : TouchlinePitch::HalfWidthCm - 100.f, 0.f);
			SetupQuickRestart(Attacking, CornerPos, TEXT("CORNER KICK"));
		}
		else
		{
			const FVector GoalKickPos(Defending == ETouchlineTeam::Coral ? -TouchlinePitch::HalfLengthCm + 520.f : TouchlinePitch::HalfLengthCm - 520.f, 0.f, 0.f);
			SetupQuickRestart(Defending, GoalKickPos, TEXT("GOAL KICK"));
		}
	}
	else if (FMath::Abs(BallLoc.Y) > TouchlinePitch::HalfWidthCm)
	{
		const ETouchlineTeam ThrowTeam = MatchBall->LastTouchTeam == ETouchlineTeam::Coral ? ETouchlineTeam::Sky : ETouchlineTeam::Coral;
		const FVector ThrowPos(FMath::Clamp(BallLoc.X, -TouchlinePitch::HalfLengthCm + 420.f, TouchlinePitch::HalfLengthCm - 420.f), BallLoc.Y < 0.f ? -TouchlinePitch::HalfWidthCm + 90.f : TouchlinePitch::HalfWidthCm - 90.f, 0.f);
		SetupQuickRestart(ThrowTeam, ThrowPos, TEXT("THROW IN"));
	}
}

void ATouchlineGameMode::SetupQuickRestart(ETouchlineTeam RestartTeam, const FVector& WorldPos, const FString& Label)
{
	AFootballerCharacter* Nearest = nullptr;
	float BestDist = FLT_MAX;
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P) || P->bSentOff || P->Team != RestartTeam) continue;
		if (Label != TEXT("GOAL KICK") && P->Attributes.Role == EPlayerRole::GK) continue;
		const float D = FVector::Dist2D(P->GetActorLocation(), WorldPos);
		if (D < BestDist) { BestDist = D; Nearest = P; }
	}

	if (MatchBall)
	{
		MatchBall->ResetBallAt(WorldPos);
		MatchBall->bDirectRestart = true;
		if (Nearest)
		{
			Nearest->ResetForRestart(WorldPos - FVector(TouchlinePitch::AttackSign(RestartTeam) * 60.f, 0.f, 0.f), FVector(TouchlinePitch::AttackSign(RestartTeam), 0.f, 0.f));
			MatchBall->SetPossession(Nearest, 0.1f);
			SetSelectedPlayer(RestartTeam, Nearest);
		}
	}

	Phase = EMatchPhase::Playing;
	StatusMessage = Label;
	EmitEvent(TEXT("Restart"), Label);
}

void ATouchlineGameMode::EmitEvent(FName Name, const FString& Detail)
{
	OnMatchEvent.Broadcast(Name, Detail);
}
