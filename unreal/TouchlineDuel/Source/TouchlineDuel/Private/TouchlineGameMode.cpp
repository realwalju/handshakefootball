#include "TouchlineGameMode.h"
#include "TouchlinePlayerController.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "MatchReferee.h"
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

void ATouchlineGameMode::StartDemoMatch(ECpuDifficulty Difficulty, float DurationSec)
{
	StartCpuMatch(Difficulty, DurationSec);
	bTeamIsBot[0] = true;
	if (IsValid(CoralSelectedPlayer)) CoralSelectedPlayer->SetHumanSelectedVisual(false);
}

void ATouchlineGameMode::ProbeSetup(AFootballerCharacter* Carrier, const FVector& BallGroundPos)
{
	Phase = EMatchPhase::Playing;
	PauseTimer = 0.f;
	RemainingClockSeconds = MatchDurationSeconds;
	if (!MatchBall) return;
	MatchBall->ResetBallAt(FVector(BallGroundPos.X, BallGroundPos.Y, 0.f));
	if (IsValid(Carrier))
	{
		MatchBall->SetPossession(Carrier, 0.f);
		SetSelectedPlayer(Carrier->Team, Carrier);
	}
}

void ATouchlineGameMode::ResetMatchInput()
{
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (ATouchlinePlayerController* PC = Cast<ATouchlinePlayerController>(It->Get())) PC->ResetMatchInput();
	}
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P)) continue;
		P->WindUpPower = 0.f;
		if (P->BallAction.bHeld) P->CallOff();
	}
}

void ATouchlineGameMode::ResetPlayersForNewMatch()
{
	ResetMatchInput();
	if (BroadcastCamera) BroadcastCamera->Director.DropCoverage();
	if (Referee) Referee->FinishBooking();
	SwitchLockTimer[0] = SwitchLockTimer[1] = 0.f;
	AddedTime = 0.f;
	Scorer = nullptr;
	MatchBall->LastTouchPlayer = nullptr;
	TacticalCoordinator->ForgetMatch();
	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P)) continue;
		const FPlayerAttributes Own = TouchlinePitch::GetDefaultRosterTemplate(P->Team, P->PlayerId % 11);
		if (P->Attributes.Role != Own.Role)
		{
			// He finished the last match in goal.
			P->Attributes = Own;
			P->RefreshTeamVisualColors();
		}
		P->Sweat = 0.1f;
		P->ShownSweat = -1.f;
		P->bSentOff = false;
		P->bBeingBooked = false;
		P->DesiredVelocityCm = FVector::ZeroVector;
		P->SetActorHiddenInGame(false);
		P->SetActorEnableCollision(true);
		P->YellowCards = 0;
		P->FoulsCommitted = 0;
		P->Stamina = 1.f;
		P->bExhausted = false;
	}
}

bool ATouchlineGameMode::IsShowingCard() const
{
	return BroadcastCamera && BroadcastCamera->Director.IsShowingCard();
}

void ATouchlineGameMode::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	const float Dt = FMath::Clamp(DeltaTime, 0.f, 0.05f);
	if (Dt <= 0.f || !MatchBall) return;

	if (Phase == EMatchPhase::Ended)
	{
		if (Referee) Referee->Step(*this, Dt);
		return;
	}

	if (Phase == EMatchPhase::Goal)
	{
		PauseTimer -= Dt;
		StepCelebration(Dt);
		if (Referee) Referee->Step(*this, Dt);
		if (PauseTimer > 0.f) return;
		if (RemainingClockSeconds > 0.f) ResetForKickoff(KickoffTeam);
		else EndMatch();
		return;
	}
	if (Phase != EMatchPhase::Playing)
	{
		StepRestart(Dt);
		if (Referee) Referee->Step(*this, Dt);
		return;
	}

	// Where the ball went at the end of the last frame counts before the clock does.
	StepBoundaryChecks();
	if (Phase != EMatchPhase::Playing)
	{
		if (Referee) Referee->Step(*this, Dt);
		return;
	}

	const AFootballerCharacter* Taker = Restart.Taker.Get();
	Restart.bBeingStruck &= Taker && MatchBall->OwnerPlayer == Taker && Taker->QueuedAction.bValid;
	if (Restart.bPenaltyPending)
	{
		if (const AFootballerCharacter* Carrier = MatchBall->OwnerPlayer)
		{
			Restart.bPenaltyPending = Carrier == Restart.Taker.Get() && Carrier->QueuedAction.bValid;
		}
		else
		{
			const float Sign = TouchlinePitch::AttackSign(Restart.Team);
			Restart.bPenaltyPending = MatchBall->GetBallVelocity().X * Sign > 0.f
				&& (MatchBall->bIsActiveShot || MatchBall->IsHeadedForGoal(Sign));
		}
	}

	RemainingClockSeconds = FMath::Max(0.f, RemainingClockSeconds - Dt);
	if (RemainingClockSeconds <= 0.f)
	{
		AddedTime += Dt;
		if (!IsLastAttackOn())
		{
			EndMatch();
			return;
		}
	}

	if (AFootballerCharacter* BallOwner = MatchBall->OwnerPlayer)
	{
		Stats.ForTeam(BallOwner->Team).PossessionTime += Dt;
	}

	TacticalCoordinator->ObserveBall(MatchBall, Players, Dt);
	const FPenaltyKick* Penalty = GetPenalty();
	if (!Penalty) StepAutoSwitching(Dt);

	const FFootballerInputState TeamInputs[2] = { GetTeamInput(ETouchlineTeam::Coral), GetTeamInput(ETouchlineTeam::Sky) };
	for (int32 TeamIdx = 0; TeamIdx < 2; ++TeamIdx)
	{
		const ETouchlineTeam Team = TeamIdx == 0 ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
		TacticalCoordinator->UpdateTeamContext(Team, Players, MatchBall, bTeamIsBot[TeamIdx], GetSelectedPlayer(Team), TeamInputs[TeamIdx], Dt);
	}

	for (AFootballerCharacter* P : Players)
	{
		if (!IsValid(P) || P->bSentOff) continue;

		P->BeforeMove = P->GetActorLocation();
		if (Penalty && P->Team != Penalty->Team && P->Attributes.Role == EPlayerRole::GK)
		{
			StepPenaltyKeeper(P, Dt);
			continue;
		}
		if (P->Attributes.Role == EPlayerRole::GK && MatchBall->OwnerPlayer != P && !P->IsDown())
		{
			TacticalCoordinator->EvaluateKeeperDive(P, MatchBall, GetLevel(P->Team));
		}

		if (IsSteered(P) && (!Penalty || P->Team == Penalty->Team))
		{
			P->DriveLocomotion(TeamInputs[TouchlinePitch::TeamIndex(P->Team)], MatchBall, Dt);
			constexpr float KeeperPatience = 6.f;
			if (MatchBall->bInHands && P->KeeperHoldTime > KeeperPatience && !P->QueuedAction.bValid)
			{
				AFootballerCharacter* Unused = nullptr;
				P->TryExecuteKick(EKickKind::Pass, FVector2D(TouchlinePitch::AttackSign(P->Team), 0.f), 0.4f, false, MatchBall, Players, TacticalCoordinator, Stats, Unused);
			}
		}
		else
		{
			if (P->PlanRefreshTimer <= 0.f || P->Attributes.Role == EPlayerRole::GK || P == MatchBall->OwnerPlayer || MatchBall->IntendedReceiver == P)
			{
				TacticalCoordinator->PlanPlayerMovement(P, Players, MatchBall);
			}
			P->DriveToTarget(MatchBall, Dt);
		}
	}

	if (AFootballerCharacter* Carrier = MatchBall->OwnerPlayer)
	{
		if (bTeamIsBot[TouchlinePitch::TeamIndex(Carrier->Team)])
		{
			TacticalCoordinator->EvaluateCpuCarrierDecision(Carrier, Players, MatchBall, GetLevel(Carrier->Team), Stats);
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
			const bool bKeeper = Opp->Attributes.Role == EPlayerRole::GK;
			const TouchlinePitch::FDifficulty Level = GetLevel(Opp->Team);
			const FVector FromCarrier = (Opp->GetActorLocation() - Carrier->GetActorLocation()).GetSafeNormal2D();
			const float Facing = FVector::DotProduct(Carrier->GetActorForwardVector(), FromCarrier);
			const float LosingGround = FVector::DotProduct(Opp->GetVelocity() - Carrier->GetVelocity(), FromCarrier);
			if (!bKeeper && DistToBall <= 280.f && !MatchBall->bInHands && (FMath::Abs(Facing) < 0.55f || LosingGround > 80.f))
			{
				const float Rate = (Facing < -0.55f ? 0.015f : 0.23f) * Level.Slides;
				if (FMath::FRand() < 1.f - FMath::Exp(-Rate * Dt))
				{
					const float Lead = FMath::Clamp((DistToBall - 100.f) / 800.f, 0.06f, 0.28f);
					const FVector2D Aim(MatchBall->LocationIn(Lead) - Opp->GetActorLocation());
					if (Opp->TryTackle(true, Aim, MatchBall, this)) continue;
				}
			}
			if (DistToBall >= (bKeeper ? 210.f : 195.f))
			{
				Opp->ChallengeCommitTimer = 0.f;
				continue;
			}
			Opp->ChallengeCommitTimer += Dt;
			if (Facing >= -0.55f && Opp->ChallengeCommitTimer > (bKeeper ? 0.18f : 0.36f) * Level.TackleWait)
			{
				Opp->TryTackle(false, FVector2D::ZeroVector, MatchBall, this);
			}
		}
	}

	StepPlayerSeparation(Dt);
	if (Referee) Referee->Step(*this, Dt);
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

				// Input, then running, then the pose, then the ball, so boots and ball are compared in the same frame.
				Char->GetCharacterMovement()->AddTickPrerequisiteActor(this);
				MatchBall->AddTickPrerequisiteActor(Char);
				MatchBall->AddTickPrerequisiteComponent(Char->GetMesh());
			}
		}
	}
	MatchBall->AddTickPrerequisiteActor(this);
	Referee = World->SpawnActor<AMatchReferee>(AMatchReferee::StaticClass(), FVector(0.f, -1450.f, 90.f), FRotator::ZeroRotator, Params);
	if (BroadcastCamera) BroadcastCamera->AddTickPrerequisiteActor(MatchBall);
	MatchAudio->AddTickPrerequisiteActor(MatchBall); // or some contacts are gone before they are heard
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
		NewSelected->SetHumanSelectedVisual(!IsBotTeam(Team));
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

bool ATouchlineGameMode::HandlePlayerKick(ETouchlineTeam Team, EKickKind Kind, const FVector2D& AimWorldDir, float Power, bool bFinesse, bool bAimed)
{
	if (!MatchBall || IsBotTeam(Team)) return false;
	if (const FPenaltyKick* Penalty = GetPenalty())
	{
		if (Team != Penalty->Team) return PressPenaltyButton(Team, GetTeamInput(Team).MoveAxis);
		if (Penalty->bWaiting) ChoosePenalty(Kind, Power);
		return Restart.bTaking;
	}
	const bool bRestart = Phase == EMatchPhase::Kickoff || Phase == EMatchPhase::SetPiece || Phase == EMatchPhase::Penalty;
	if (bRestart && Team == Restart.Team && Restart.ReadyFor > 0.f && !Restart.bTaking)
	{
		Restart.Kick = Kind;
		Restart.Power = Power;
		Restart.bFinesse = bFinesse;
		if (Kind != EKickKind::Shoot && (bAimed || GetTeamInput(Team).MoveAxis.Size() > 0.3f)) Restart.Aim = Restart.GetAllowedAim(AimWorldDir);
		if (Kind == EKickKind::Shoot) Restart.Aim = FVector2D(TouchlinePitch::AttackSign(Team), FMath::Clamp(AimWorldDir.Y, -0.95f, 0.95f)).GetSafeNormal();
		Restart.bTaking = true;
		return true;
	}
	if (Phase != EMatchPhase::Playing) return false;
	if (Restart.bBeingStruck && Team == Restart.Team && MatchBall->OwnerPlayer == Restart.Taker) return true;	// he is on his way to it already
	AFootballerCharacter* Selected = GetSelectedPlayer(Team);
	if (!IsValid(Selected)) return false;

	// Struck, announced and passed on to the receiver at contact (KickBall).
	AFootballerCharacter* SwitchTarget = nullptr;
	const bool bFarCorner = bFinesse && FMath::Abs(AimWorldDir.Y) < 0.12f;	// chosen by the shot itself
	const FVector2D Aim = Kind == EKickKind::Shoot && !bFarCorner ? TacticalCoordinator->HelpShot(Selected, AimWorldDir, Players, GetLevel(Team).ShotHelp) : AimWorldDir;
	return Selected->TryExecuteKick(Kind, Aim, Power, bFinesse, MatchBall, Players, TacticalCoordinator, Stats, SwitchTarget);
}

bool ATouchlineGameMode::HandlePlayerSwitch(ETouchlineTeam Team, const FVector2D& StickDir)
{
	if (GetPenalty()) return PressPenaltyButton(Team, GetTeamInput(Team).MoveAxis);
	if (Phase == EMatchPhase::Ended || Phase == EMatchPhase::Goal || !MatchBall || IsBotTeam(Team)) return false;
	AFootballerCharacter* BallOwner = MatchBall->OwnerPlayer;
	if (AFootballerCharacter* OnTheBall = IsValid(BallOwner) && BallOwner->Team == Team ? BallOwner : GetReceiver(Team))
	{
		SetSelectedPlayer(Team, OnTheBall);
		return true;
	}

	if (Phase != EMatchPhase::Playing)
	{
		if (Team == Restart.Team) return false;
		TacticalCoordinator->ObserveSpot(Restart.Spot, Players);
	}
	FHandPick& Pick = HandPicks[TouchlinePitch::TeamIndex(Team)];
	AFootballerCharacter* Current = GetSelectedPlayer(Team);
	AFootballerCharacter* Next = nullptr;
	if (!StickDir.IsNearlyZero())
	{
		Next = IsValid(Current) ? TacticalCoordinator->FindTeamMateTowards(Current, StickDir, Players) : nullptr;
		if (!Next) return true;	// nobody there
		Pick.PressedAt = -10.0;
	}
	else
	{
		// Pressed again soon, it goes on to the next best instead of back.
		constexpr double Soon = 1.5;
		constexpr int32 Useful = 4;
		const double Now = GetWorld()->GetTimeSeconds();
		if (Now - Pick.PressedAt > Soon || Pick.Seen.Num() >= Useful) Pick.Seen.Reset();
		Pick.PressedAt = Now;
		Pick.Seen.AddUnique(Current);
		Next = TacticalCoordinator->FindBestDefenderForSwitch(Team, Players, MatchBall, Pick.Seen);
		if (!Next)
		{
			// Been through all that are left: start again.
			Pick.Seen = { Current };
			Next = TacticalCoordinator->FindBestDefenderForSwitch(Team, Players, MatchBall, Pick.Seen);
		}
		if (!Next) return false;
	}
	SetSelectedPlayer(Team, Next);
	Pick.bHolds = true;
	Pick.FarOff = 0.f;
	return true;
}

bool ATouchlineGameMode::HandlePlayerStandingTackle(ETouchlineTeam Team, const FVector2D& AimWorldDir)
{
	if (GetPenalty()) return PressPenaltyButton(Team, GetTeamInput(Team).MoveAxis);
	if (Phase != EMatchPhase::Playing || IsBotTeam(Team)) return false;
	AFootballerCharacter* Selected = GetSelectedPlayer(Team);
	return IsValid(Selected) && Selected->TryTackle(false, AimWorldDir, MatchBall, this);
}

bool ATouchlineGameMode::HandlePlayerSlideOrFeint(ETouchlineTeam Team, const FVector2D& AimWorldDir)
{
	if (GetPenalty()) return PressPenaltyButton(Team, GetTeamInput(Team).MoveAxis);
	if (Phase != EMatchPhase::Playing || !MatchBall || IsBotTeam(Team)) return false;
	AFootballerCharacter* Selected = GetSelectedPlayer(Team);
	if (!IsValid(Selected)) return false;
	if (GetReceiver(Team) == Selected) return true;	// no slide at a pass that is for him

	return MatchBall->OwnerPlayer == Selected
		? Selected->TryBodyFeint(AimWorldDir, MatchBall)
		: Selected->TryTackle(true, AimWorldDir, MatchBall, this);
}

bool ATouchlineGameMode::HandlePlayerRightStickFlick(ETouchlineTeam Team, const FVector2D& StickDir)
{
	if (GetPenalty()) return true;
	if (!MatchBall || IsBotTeam(Team)) return false;
	AFootballerCharacter* Selected = GetSelectedPlayer(Team);
	if (Phase == EMatchPhase::Playing && IsValid(Selected) && MatchBall->OwnerPlayer == Selected)
	{
		Selected->TryBodyFeint(StickDir, MatchBall);
		return true;	// tried again after he has lost the ball it would change players
	}
	return HandlePlayerSwitch(Team, StickDir);
}

AFootballerCharacter* ATouchlineGameMode::GetReceiver(ETouchlineTeam Team) const
{
	const bool bPass = Phase == EMatchPhase::Playing && !MatchBall->OwnerPlayer && MatchBall->bHasActivePass && MatchBall->PassTeam == Team;
	return bPass && IsValid(MatchBall->IntendedReceiver) ? MatchBall->IntendedReceiver.Get() : nullptr;
}

void ATouchlineGameMode::StepAutoSwitching(float DeltaTime)
{
	const AFootballerCharacter* BallOwner = MatchBall->OwnerPlayer;
	for (int32 TeamIdx = 0; TeamIdx < 2; ++TeamIdx)
	{
		SwitchLockTimer[TeamIdx] = FMath::Max(0.f, SwitchLockTimer[TeamIdx] - DeltaTime);
		if (bTeamIsBot[TeamIdx]) continue;
		const ETouchlineTeam Team = TeamIdx == 0 ? ETouchlineTeam::Coral : ETouchlineTeam::Sky;
		AFootballerCharacter* Sel = GetSelectedPlayer(Team);

		// A pass takes the player's control along with it, straight away.
		FHandPick& Pick = HandPicks[TeamIdx];
		if (AFootballerCharacter* Receiver = GetReceiver(Team))
		{
			Pick.bHolds = false;
			if (Receiver != Sel && SwitchLockTimer[TeamIdx] <= 0.f) SetSelectedPlayer(Team, Receiver);
			continue;
		}
		if (BallOwner && BallOwner->Team == Team)
		{
			Pick.bHolds = false;
			continue;
		}
		if (SwitchLockTimer[TeamIdx] > 0.f) continue;

		AFootballerCharacter* Best = TacticalCoordinator->FindBestDefenderForSwitch(Team, Players, MatchBall, { Sel });
		if (!Best) continue;
		if (IsValid(Sel) && !Sel->bSentOff)
		{
			// Never in the middle of something, nor while he is near enough to do it himself.
			if (Sel->ActionCooldown > 0.f || Sel->BallAction.IsActive() || Sel->CurrentMotion != EFootballerMotion::None) continue;
			const bool bSteering = GetTeamInput(Team).MoveAxis.Size() > 0.2f;
			const float Gain = TacticalCoordinator->TimeToAffectPlay(Sel, MatchBall) - TacticalCoordinator->TimeToAffectPlay(Best, MatchBall);
			if (Pick.bHolds)
			{
				Pick.FarOff = Gain > 1.5f && !bSteering ? Pick.FarOff + DeltaTime : 0.f;
				if (Pick.FarOff < 4.f) continue;
			}
			if (Gain < (BallOwner ? 0.8f : 0.4f) + (bSteering ? 0.3f : 0.f)) continue;
			if (FVector::Dist2D(Sel->GetActorLocation(), MatchBall->GetActorLocation()) < (BallOwner ? 600.f : 250.f)) continue;
		}
		Pick.bHolds = false;
		SetSelectedPlayer(Team, Best);
		SwitchLockTimer[TeamIdx] = 0.6f;
	}
}

void ATouchlineGameMode::EmitEvent(FName Name, const FString& Detail)
{
	OnMatchEvent.Broadcast(Name, Detail);
}
