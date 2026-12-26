#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "TouchlineTypes.h"
#include "FootballerCharacter.generated.h"

class UStaticMeshComponent;
class AFootballBall;
class UTeamTacticalCoordinator;
class ATouchlineGameMode;
struct FBallMeeting;
struct FBallObstacle;
class UFootballerMovementComponent;
struct FRunIntent;

/**
 * Playable & AI-driven 11v11 footballer character.
 * Uses UCharacterMovementComponent for momentum, stamina-gated sprinting,
 * speed-modulated turn rates, and exposes clean animation/Motion-Matching state.
 */
class UAthleteVisualComponent;

/** Where a boot is, taken from the last drawn pose. */
struct FFootState
{
	FVector Toe = FVector::ZeroVector;
	FVector Ankle = FVector::ZeroVector;
	FVector Velocity = FVector::ZeroVector;	// of the toe, cm/s
	float SinceReach = 0.f;					// seconds since it last swung to its furthest forward
};

/** The run along the turf outlasts the swing at the ball. */
struct FFootballSlide
{
	static constexpr float StopTime = 0.94f;
	static constexpr float ContactSpeed = 250.f;
	static constexpr float Duration = 1.45f;

	FVector Direction = FVector::ZeroVector;
	float Launch = 0.f;
	float Age = 0.f;
	float WonAt = -1.f;
	TArray<int32, TInlineAllocator<4>> Hit;

	float Speed(float Time) const { return Launch * FMath::Max(0.f, 1.f - Time / StopTime); }
	float Distance(float Time) const { return FMath::Min(Time, StopTime) * (Launch + Speed(Time)) * 0.5f; }
	bool CanPlay(const FVector& Offset, float Time) const;
	float Reach(float Time) const { return FMath::Lerp(25.f, 90.f, FMath::Min(1.f, Time / 0.16f)); }
};

UCLASS()
class TOUCHLINEDUEL_API AFootballerCharacter : public ACharacter
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, Category = "Footballer|Visuals")
	TObjectPtr<UAthleteVisualComponent> AthleteVisual;

public:
	AFootballerCharacter(const FObjectInitializer& ObjectInitializer);

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	/** Optional fallback geometry shown only if no SkeletalMesh is assigned yet. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Footballer|Visuals")
	TObjectPtr<UStaticMeshComponent> PlaceholderBodyMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Footballer|Visuals")
	TObjectPtr<UStaticMeshComponent> SelectionRingMesh;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Footballer|Visuals")
	TObjectPtr<UStaticMeshComponent> SelectionArrowMesh;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Footballer|Identity")
	int32 PlayerId = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Footballer|Identity")
	ETouchlineTeam Team = ETouchlineTeam::Coral;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Footballer|Identity")
	FPlayerAttributes Attributes;

	// --- Athletic & Match State (BlueprintReadOnly for AnimBP / Motion Matching / HUD) ---
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float Stamina = 1.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bExhausted = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bIsSprinting = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bIsJockeying = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bIsSelectedByHuman = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bHasBall = false;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float ControlSettlingTime = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float ActionCooldown = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float TackleCooldown = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float SkillCooldown = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float DispossessedCooldown = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float PossessionTime = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float KeeperHoldTime = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	bool bSlideLunge = false;

	FFootballSlide Slide;
	FVector BeforeMove = FVector::ZeroVector;

	bool IsDown() const { return CurrentMotion == EFootballerMotion::SlideTackle || CurrentMotion == EFootballerMotion::Fall; }

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	EFootballerMotion CurrentMotion = EFootballerMotion::None;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float MotionTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float NormalizedSpeed = 0.f;

	/** Current kick, touch, header, tackle or save. Written by ball play, read by animation. */
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	FBallAction BallAction;

	/** Velocity the stick or the AI is asking for. Written by locomotion, read by animation. */
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	FVector DesiredVelocityCm = FVector::ZeroVector;

	/** Left and right boot. Updated from the skeleton every frame, read by ball play. */
	FFootState Feet[2];

	/** Kick button held: 0 when idle, otherwise the power building up. Written by the controller. */
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	float WindUpPower = 0.f;

	/** What the button held is for. */
	EKickKind WindUpKind = EKickKind::Pass;

	// --- Discipline ---
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Discipline")
	int32 FoulsCommitted = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Discipline")
	int32 YellowCards = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Discipline")
	bool bSentOff = false;

	bool bBeingBooked = false;

	// --- Tactical AI Scratch ---
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	ETacticalIntent TacticalIntent = ETacticalIntent::Shape;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	FVector TacticalTargetCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float TacticalTargetSpeedCm = 480.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float PlanRefreshTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float CpuDecisionTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float PassAndMoveTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	FVector PassAndMoveTargetCm = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|AI")
	float ChallengeCommitTimer = 0.f;

	// --- Keeper Dive ---
	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Keeper")
	float DiveTimer = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Keeper")
	float DiveDelay = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|Keeper")
	float DiveTargetYCm = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Footballer|State")
	FQueuedFootballAction QueuedAction;

	UFUNCTION(BlueprintCallable, Category = "Footballer|Setup")
	void InitializeIdentity(int32 InPlayerId, ETouchlineTeam InTeam, const FPlayerAttributes& InAttributes);

	UFUNCTION(BlueprintCallable, Category = "Footballer|Setup")
	void ResetForRestart(const FVector& WorldPos, const FVector& FacingDir);

	UFUNCTION(BlueprintCallable, Category = "Footballer|Setup")
	void SetHumanSelectedVisual(bool bSelected);

	/** The ring and the arrow step back while the player is on the ground. */
	void FadeMarks(float DeltaTime);
	float MarksShown = 1.f;

	// --- Movement (FootballerLocomotion.cpp) --------------------------------------------------

	/**
	 * Where this player will be at each time (seconds from now) if the current input is held.
	 * World-space capsule centre and facing. Uses the same acceleration limits as real movement.
	 */
	void PredictPath(TConstArrayView<float> Times, TArray<FTransform>& Out) const;

	/** The same, if from now on they were asked for this velocity instead. */
	void PredictRun(const FVector& AskedCm, TConstArrayView<float> Times, TArray<FTransform>& Out) const;

	/** Run with the stick: its tilt sets the pace, sprint pushes on from there. */
	void DriveLocomotion(const FFootballerInputState& Input, AFootballBall* Ball, float DeltaTime);

	/** Run to TacticalTargetCm and stop on it. */
	void DriveToTarget(AFootballBall* Ball, float DeltaTime);

	UFootballerMovementComponent* GetRunning() const;

	const AFootballerCharacter* FindNearestOpponent(float WithinCm) const;

private:
	/** Slides and dives: the body is committed and nothing else is listened to. */
	bool StepCommitted(AFootballBall* Ball, float DeltaTime);

	/** Spends or recovers stamina and returns the fastest this player goes just now, cm/s. */
	float StepPace(float SprintPush, float Drain, float Recovery, float DeltaTime);

	void Run(FRunIntent& Intent, float PaceCm, const AFootballBall* Ball);

	/** Bends a run round whoever is in the way, except the opponent it is meant for. */
	FVector2D GoRound(const FVector2D& Goal, const AFootballerCharacter* Carrier) const;

public:
	// --- Ball play (FootballerBallSkills.cpp) -------------------------------------------------

	/** The velocity the stick or the AI asks for, before the run is bent towards the ball, cm/s. */
	FVector RunIntentCm = FVector::ZeroVector;

	/** They have to go and fetch the ball, or have been left to receive it. */
	bool bChasingBall = false;

	/** The stick aims a pass or a kick just now, and says nothing about this player's run to the ball. */
	bool bStickOnlyAims = false;
	FVector2D RunBeforeKick = FVector2D::ZeroVector;

	/** The velocity that meets the ball, for a player who can run at PaceCm. */
	FVector2D SteerToBall(const AFootballBall* Ball, float PaceCm) const;

	/** Samples boots and joints from the pose just drawn. */
	void ReadPose(float DeltaTime);

	/** First time either shin meets the sliding legs this frame, or negative if both miss. */
	float SlideContact(const AFootballerCharacter& Tackler, float DeltaTime) const;

	/** Legs, trunk and head as things for the ball to come off. */
	void AddObstacles(TArray<FBallObstacle>& Out, float DeltaTime);

	/** Where the gloves hold the ball. */
	FVector GetHandsLocation() const;

	/**
	 * When the player on the ball should next touch it: as they catch it up, or at once if it is not going
	 * where they are. Nothing if there is no need, or if it is out of reach unless they go after it.
	 */
	FBallMeeting FindNextTouch(const AFootballBall* Ball);

	/** Best moment to play a ball that is on its way or lying near, for a player who keeps asking for RunCm. */
	FBallMeeting FindMeeting(const AFootballBall* Ball, const FVector& RunCm, bool bToStrike, float Soonest, float Latest);

	/** Announces, updates or calls off a meeting with the ball, so animation can get there in time. */
	void PrepareForBall(const FBallMeeting& Meeting, EFootballerMotion Motion, const FVector& Direction);

	/** With a kick button held: the leg goes back and stays there until it is let go, as long as the ball can be struck. */
	bool PrepareToStrike(const AFootballBall* Ball);

	/** Warning a queued kick is given: next to none for a short pass, a full swing for a long one. */
	float SwingFor(const AFootballBall* Ball) const;

	/** They do not play the ball after all. */
	void CallOff();

	/** The ball will still be within reach at the moment already announced, about where it was expected. */
	bool CanKeepTo(const AFootballBall* Ball, float Remaining) const;

	/** A contact has been announced and has not happened yet. */
	bool IsAboutToPlay() const { return BallAction.IsActive() && !BallAction.bPlayed; }

	/** Which boot is better placed for a ball at this point. */
	bool ChooseRightFoot(const FVector& Point) const;
	bool IsRightFooted() const { return PlayerId % 4 != 1; }

	/** Next time from After on that this boot swings through its furthest forward. */
	float NextReach(bool bRight, float After) const;

	/** Velocity and spin for a touch that has the ball and the player meet again a stride or two later. */
	void WeighTouch(const AFootballBall* Ball, const FVector& WantedCm, float Crowding, FVector& OutVelocity, FVector& OutSpin);

	/** The queued kick itself, at the moment boot (or head, or hands) and ball meet. Returns who it is meant for. */
	AFootballerCharacter* StrikeBall(AFootballBall* Ball, const TArray<AFootballerCharacter*>& AllPlayers,
		UTeamTacticalCoordinator* Coordinator, FMatchStats& InOutStats, float Crowding, bool bHuman);

	/**
	 * Asks for a pass, through ball, lob or shot. It is struck as soon as boot and ball can meet: at once
	 * with the ball at the feet, first time if it is on its way. The match selects the receiver when the
	 * ball is played, so OutSwitchReceiver is always null.
	 */
	bool TryExecuteKick(
		EKickKind Kind,
		const FVector2D& AimWorldDir,
		float Power,
		bool bFinesseModifier,
		AFootballBall* Ball,
		const TArray<AFootballerCharacter*>& AllPlayers,
		UTeamTacticalCoordinator* Coordinator,
		FMatchStats& InOutStats,
		AFootballerCharacter*& OutSwitchReceiver);

	/** Who a pass, through ball or lob released now would be meant for. Nobody if it is aimed into space. */
	AFootballerCharacter* FindReceiver(EKickKind Kind, const FVector2D& AimWorldDir, float Power,
		const AFootballBall* Ball, const TArray<AFootballerCharacter*>& AllPlayers);

	bool TryBodyFeint(const FVector2D& AimWorldDir, AFootballBall* Ball);

	bool TryTackle(
		bool bSlide,
		const FVector2D& AimWorldDir,
		AFootballBall* Ball,
		ATouchlineGameMode* GameMode);

	void TriggerMotion(EFootballerMotion Motion, float DurationSeconds);

	/** Starts a piece of footwork; also sets CurrentMotion for its duration. */
	void StartBallAction(const FBallAction& Action);

	// --- Appearance (FootballerAppearance.cpp) ------------------------------------------------

	/** Loads the player model once the player's identity is known. */
	void SetupAppearance();

	void RefreshTeamVisualColors();

	/** Skin gets wetter over the match, faster while the player is tired. */
	void UpdateSweat(float DeltaTime);
	float Sweat = 0.1f;
	float ShownSweat = -1.f;

	/** What the materials of a player seen from near show: eyes that turn to the ball ahead of the head, and cloth in the wind of running. */
	void UpdateLiveliness(float DeltaTime);
	FVector2f EyeTurn = FVector2f::ZeroVector;	// to his left, up
	float Airflow = 0.f;

private:
	/** Joints the ball can come off, in the last two poses. */
	static constexpr int32 NumJoints = 11;
	FVector Joints[NumJoints];
	FVector LastJoints[NumJoints];

	/** Time from one reach of a boot to its next. */
	float StrideSeconds = 0.7f;
	float LastToeAhead[2] = { 0.f, 0.f };
	bool bToeWasSwinging[2] = { false, false };
};
