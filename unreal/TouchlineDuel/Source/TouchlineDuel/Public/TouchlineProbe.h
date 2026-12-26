#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "TouchlineTypes.h"
#include "TouchlineProbe.generated.h"

class AFootballBall;
class AFootballerCharacter;
class UInputAction;
class ATouchlineGameMode;
class ATouchlinePlayerController;
class ACameraActor;
class FJsonObject;

/**
 * Development harness: plays scripted scenarios and writes measurements to JSON so tuning can be
 * compared run to run (see Tools/td.py). Does nothing unless started with -TDProbe=<mode>.
 *
 *   -TDProbe=match    CPU v CPU, football statistics and ball sanity checks
 *   -TDProbe=control  scripted stick input: acceleration, stopping, turning, dribbling, input latency
 *   -TDProbe=kicks    isolated passes, lobs and shots across distance and power
 *   -TDProbe=visual   screenshots from fixed cameras (needs a GPU; do not combine with -nullrhi)
 *   -TDProbe=strips   short runs of frames of one player in motion, for judging animation (needs a GPU)
 *   -TDProbe=camera   a scripted person against the CPU: how steady the broadcast picture is and what it shows
 *   -TDProbe=hud      pictures of the graphics, the menus and the shots around a goal (needs a GPU)
 *   -TDProbe=movement forecasts against what happens, bodies meeting, the AI arriving on a spot
 *   -TDProbe=keeper   shots of every kind at a lone goalkeeper: how often does he save them?
 *   -TDProbe=feel     dribbling, shooting and first touches by one player at 30, 60 and 144 frames a second
 *   -TDProbe=passes   a person's passes one by one: do they get there, how soon are they struck, how fast do they arrive?
 *   -TDProbe=rules    awkward moments of a match, staged one by one: does each come out right?
 *
 *   -TDOut=<file.json or folder>  -TDSeconds=<n>  -TDSeed=<n>  -TDFps=<n>  -TDShots=<comma separated names>
 */
UCLASS()
class TOUCHLINEDUEL_API UTouchlineProbeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** True when the process was started as a probe; menus and pausing are skipped. */
	static bool IsProbeRun();

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual TStatId GetStatId() const override;

private:
	enum class EMode : uint8 { None, Match, Control, Kicks, Visual, Strips, Movement, Camera, Hud, Keeper, Sound, Feel, Tackles, Person, Penalties, Binds, Switching, Rules, Passes };

	struct FSeries
	{
		TArray<float> Values;
		void Add(float V) { Values.Add(V); }
		float Mean() const;
		float Percentile(float P) const;
		float Max() const;
	};

	EMode Mode = EMode::None;
	FString OutPath;
	float Seconds = 60.f;
	int32 Seed = 7;
	float FrameRate = 60.f;
	double Clock = 0.0;
	double WallStart = 0.0;
	int64 Frames = 0;
	bool bFinished = false;
	bool bStarted = false;
	TSharedPtr<FJsonObject> Report;

	ATouchlineGameMode* Game = nullptr;
	AFootballBall* Ball = nullptr;
	ATouchlinePlayerController* Controller = nullptr;

	void Finish();
	void Isolate(AFootballerCharacter* Keep, AFootballerCharacter* AlsoKeep = nullptr) const;
	void SetNumber(const TCHAR* Key, double Value) const;

	// --- Animation: do the boots grip the turf, and are they where the ball is? ---
	struct FFootSample { float Height = 0.f; float Speed = 0.f; };
	TArray<FFootSample> FootSamples;
	FVector LastToe[2] = { FVector::ZeroVector, FVector::ZeroVector };
	bool bHaveToes = false;
	float FootPeakSpeed = 0.f;
	FSeries TouchFootGap;
	FVector LastTouchBallPos = FVector::ZeroVector;
	FVector LastTouchBallVel = FVector::ZeroVector;

	/** Records this frame's boots; returns the gap between the ball's surface and the nearer one, cm. */
	float SampleFeet(const AFootballerCharacter* Player, const FVector& BallPos, float Dt);
	/** Mean speed of the boots while planted, as a share of BodySpeed. */
	float PlantedSlide(float BodySpeed) const;

	// --- Match ---
	FSeries LaunchSpeeds, PassSpeeds, LobSpeeds, ShotSpeeds, CarryDistances, Apexes, DribbleGap, LooseDurations;
	FSeries PlayerTopSpeed, PassLengths;
	FVector LastBallPos = FVector::ZeroVector;
	FVector LastBallVel = FVector::ZeroVector;
	FVector FlightStart = FVector::ZeroVector;
	float FlightApex = 0.f;
	float FlightTime = 0.f;
	float LooseTime = 0.f;
	float TotalLoose = 0.f;
	float TotalOwned = 0.f;
	float TotalDead = 0.f;
	float MaxCurlG = 0.f;
	float MaxBallSpeed = 0.f;
	int32 Teleports = 0;
	int32 Touches = 0;
	int32 LongFlights = 0;
	int32 Turnovers = 0;
	int32 PassAttempts = 0;
	int32 PassCompleted = 0;
	int32 BadNumbers = 0;
	bool bInFlight = false;
	bool bFlightWasShot = false;
	bool bFlightWasPass = false;
	bool bFlightWasLob = false;
	bool bSkipJumpCheck = true;
	int32 PendingPassTeam = -1;
	int32 PendingPasser = -1;
	int32 LastOwnerTeam = -1;
	EMatchPhase LastPhase = EMatchPhase::Kickoff;
	TMap<FString, int32> EventCounts;

	UFUNCTION()
	void HandleMatchEvent(FName EventName, FString DetailText);
	void TickMatch(float Dt);
	void ReportMatch();

	// --- Football: shape, possession, shots and restarts, part of match (TouchlineProbeFootball.cpp) ---
	struct FFootball
	{
		FSeries NearBall, LineSpread, LineDepth, BlockLength, BlockWidth, AttackWidth, Options, CarrierSpace;
		FSeries ShotDistance, ChainPasses, ChainSeconds, HoldSeconds;
		TMap<FString, FSeries> DeadTime;
		TArray<FVector> LastPlayerPos;
		FVector LastBall = FVector::ZeroVector;
		FString DeadLabel;
		float DeadSeconds = 0.f;
		float ChainTime = 0.f;
		float HoldTime = 0.f;
		float ThirdTime[3] = { 0.f, 0.f, 0.f };
		int32 ChainTeam = -1;
		int32 ChainCount = 0;
		int32 Holder = -1;
		int32 Swarmed = 0;
		int32 PlayerJumps = 0;
		int32 DeadBallJumps = 0;
		int32 Shots = 0;
		bool bWasPlaying = false;

		// What the side on the ball did with it last, and how that turned out.
		FString LastAct, LastPassAct;
		TMap<FString, FIntPoint> Acts;	// tried, and still theirs afterwards
		TMap<FString, int32> SpellEnds;
		int32 Chosen = 0;		// passes meant for one man when they were decided on
		int32 ChosenKept = 0;	// and still for him when they were struck
		int32 BoxEntries = 0;
		int32 ThirdEntries = 0;
		int32 BoxShots = 0;
		bool bInBox = false;
		bool bInThird = false;
	};
	FFootball Football;
	void TickFootball(float Dt);
	void NoteBallPlay(FName EventName);
	void ReportFootball();

	// --- Keeper: a striker, a goalkeeper and an empty pitch ---
	struct FKeeperCase
	{
		FString Name;
		float DistanceM = 16.f;
		float LateralM = 0.f;
		float AimY = 0.f;
		float Power = 0.7f;
		bool bFinesse = false;
	};
	TArray<FKeeperCase> KeeperCases;
	TMap<FString, FIntVector> KeeperTally;	// goals, saves, off target
	int32 KeeperIndex = -1;
	int32 KeeperRound = 0;
	float KeeperTime = 0.f;
	bool bKeeperStruck = false;
	void BuildKeeperCases();
	void BeginKeeperCase();
	void TickKeeper(float Dt);

	// --- Feel (TouchlineProbeFeel.cpp): announcements, touches and loose balls, part of match ---
	struct FPlan
	{
		EFootballerMotion Motion = EFootballerMotion::None;
		float Age = 0.f;
		float Remaining = 0.f;
		FVector Point = FVector::ZeroVector;
		bool bWaiting = false;
		double CalledOffAt = -1.0;
	};
	struct FFeel
	{
		TArray<FPlan> Plans;
		TMap<FString, FSeries> Notice;		// how long before contact it was announced
		TMap<FString, float> OnBall, Loose;	// seconds, by pace and by reason
		TMap<FString, int32> Touches;
		int32 Contacts = 0;
		int32 CalledOff = 0;
		int32 Switched = 0;		// a touch that became a kick
		int32 Blinks = 0;		// called off and announced again
		int32 Jumps = 0;		// the meeting point moved, just before contact
		int32 TimeSlips = 0;	// or its time did
		int32 FirstTouches = 0;
		int32 FirstTouchLoose = 0;
		float SlowLoose = 0.f;
		float JogBehind = 0.f;
		float Jogging = 0.f;
		float LongestJog = 0.f;
	};
	FFeel Feel;
	void WatchPlans(float Dt);
	void WatchLooseBall(float Dt);
	void WatchTouch(FName Event);
	void ReportFeel();

	enum class EFeelAct : uint8 { Dribble, Shot, Feed, Handover, Loose, Turn };
	struct FFeelAct
	{
		FString Name;
		EFeelAct Kind = EFeelAct::Dribble;
		float FrameRate = 60.f;
		float Duration = 3.f;
		float Tilt = 1.f;
		float Hold = 0.f;
		float FeedCm = 0.f;
		bool bSprint = false;
		bool bJockey = false;
		bool bPass = false;
		FVector2D Pull = FVector2D::ZeroVector;	// the stick while a team-mate's pass is on its way
	};
	TArray<FFeelAct> FeelActs;
	int32 FeelIndex = 0;
	float FeelTime = 0.f;
	float FeelLost = 0.f;
	float FeelOwned = 0.f;
	TArray<float> ActTouches;
	FSeries ActGaps, ActTurns;
	FVector2D TurnWay = FVector2D::ZeroVector;
	float TurnAge = -1.f;
	float ActLeft = 0.f, ActSpeed = 0.f, ActAsked = 0.f, ActNotice = 0.f;
	AFootballerCharacter* GetFeelPlayer() const;
	void BuildFeelActs();
	void BeginFeelAct();
	void EndFeelAct();
	void TickFeel(float Dt);
	FVector2D FeelStick(const FFeelAct& Act, const AFootballerCharacter& Mine) const;

	// --- Slide tackles (TouchlineProbeTackles.cpp) ---
	int32 TackleIndex = -1;
	float TackleTime = 0.f;
	float TackleSlid = -1.f;
	FVector TackleFrom = FVector::ZeroVector;
	bool bTackleFell = false;
	TMap<FString, int32> TackleBefore;
	TMap<FString, TMap<FString, float>> TackleSums;
	void BeginTackle();
	void TickTackles(float Dt);

	// --- A person's match (TouchlineProbePerson.cpp) ---
	TMap<FString, float> PersonSums;
	FString PersonPass;		// what kind is on its way, empty when none is
	TWeakObjectPtr<AFootballerCharacter> PersonPasser, PersonFor;
	const UInputAction* PersonButton = nullptr;
	FVector2D PersonAim = FVector2D::ZeroVector;
	float PersonPassAge = 0.f;
	float PersonHold = 0.f;
	float PersonThinks = 1.f;
	bool bPersonHadBall = false;
	bool bPersonStruck = false;
	float PersonStruckAt = 0.f;
	FString PersonStrike;	// where everybody was as it left the boot
	TArray<TSharedPtr<class FJsonValue>> PersonLosses;
	FVector PersonPlaces[22];
	float PersonNearest = 0.f;	// the ball came to the man it was for
	FString PersonTouches;	// who it came off on its way
	TWeakObjectPtr<const AFootballerCharacter> PersonLastTouch;
	TWeakObjectPtr<AFootballerCharacter> PersonMeant;	// the man he had in mind
	void NotePersonStrike();
	void EndPersonPass(bool bKept);
	void TickPerson(float Dt);

	// Fouls and cards all the time, with the pictures that go with them.
	float TroubleIn = 6.f;
	float DeadFor = 0.f;
	EMatchPhase DeadPhase = EMatchPhase::Playing;
	void StirTrouble(float Dt);

	// --- Penalties (TouchlineProbePenalties.cpp) ---
	int32 PenaltyIndex = -1;
	float PenaltyTime = 0.f;
	float PenaltyAsked = 0.f;	// how long the stick has been held
	float PenaltyRunUp = -1.f;	// s since it began, and since the strike
	float PenaltyFlight = -1.f;
	float PenaltyWent = 0.f;	// how far the goalkeeper dived, to the right of the picture
	bool bPenaltyStruck = false;
	FVector PenaltyAim = FVector::ZeroVector;
	int32 PenaltySaves = 0;
	int32 PenaltyShots = 0;
	TMap<FString, TMap<FString, float>> PenaltySums;
	void BeginPenalty();
	void StagePenalty(ETouchlineTeam Team);	// everybody in his place already
	void NoteDive();
	void TickPenalties(float Dt);

	// --- Passes (TouchlineProbePasses.cpp) ---
	struct FPassCase
	{
		enum class ECarrier : uint8 { Stands, Jogs, Sprints, FirstTime };
		FString Group;
		EKickKind Kind = EKickKind::Pass;
		ECarrier Carrier = ECarrier::Jogs;
		float FarM = 15.f;
		float OffDeg = 0.f;		// how badly the stick is aimed
		float Hold = 0.1f;
		FVector2D Run = FVector2D::ZeroVector;	// what the receiver is doing, cm/s
	};
	struct FPassGroup
	{
		int32 Tried = 0;
		int32 Reached = 0;
		FSeries Strike, Arrival, Travel15;
	};
	TArray<FPassCase> PassCases;
	TMap<FString, FPassGroup> PassGroups;
	int32 PassIndex = 0;
	float PassTime = 0.f;
	float PassStruck = -1.f;
	float PassLaunch = 0.f;
	float PassArrival = 0.f;
	void BuildPassCases();
	void BeginPassCase();
	void EndPassCase(bool bReached);
	void TickPasses(float Dt);

	// --- Controls (TouchlineProbeBinds.cpp): real key events, one a frame ---
	TArray<TFunction<void()>> BindSteps;
	int32 BindStep = 0;
	int32 BindWait = 0;
	void PlanBinds();
	void PlanSwitching();		// TouchlineProbeSwitching.cpp
	void SendKey(FKey Key, EInputEvent Event);
	TWeakObjectPtr<const AFootballerCharacter> SwitchFrom;
	TArray<const AFootballerCharacter*> SwitchMen;
	void TickBinds();

	// --- Rules (TouchlineProbeRules.cpp) ---
	enum class ERuling : uint8 { Open, Right, Wrong };
	struct FRulesCase
	{
		FString Name;
		float Limit = 10.f;
		TFunction<void()> Begin;
		TFunction<ERuling()> Watch;
	};
	TArray<FRulesCase> RulesCases;
	int32 RulesIndex = -1;
	int32 RulesCount = 0;
	float RulesTime = 0.f;
	float RulesSince = 0.f;
	void BuildRulesCases();
	void TickRules(float Dt);

	// --- Control ---
	struct FControlStep
	{
		FString Name;
		FVector2D Stick = FVector2D::ZeroVector;
		bool bSprint = false;
		float Duration = 1.f;
		bool bMeasureStop = false;
		bool bMeasureTurn = false;
	};
	TArray<FControlStep> Steps;
	int32 StepIndex = -1;
	float StepTime = 0.f;
	bool bControlWithBall = false;
	int32 ControlPass = 0;
	FVector StepStartPos = FVector::ZeroVector;
	FVector2D StepStartDir = FVector2D::ZeroVector;
	float StepStartSpeed = 0.f;
	float StepPeakSpeed = 0.f;
	float StepResponse = -1.f;
	float StepReach90 = -1.f;
	float StepTurnTime = -1.f;
	float StepFacingTime = -1.f;
	float StepStopTime = -1.f;
	float StepOvershoot = 0.f;
	FSeries StepSpeedTrace;
	FSeries ControlGap;
	float ControlLostTime = 0.f;
	float ControlOwnedTime = 0.f;
	float ControlMaxAccel = 0.f;
	int32 ControlTouches = 0;
	FVector ControlLastVel = FVector::ZeroVector;

	void BuildControlSteps();
	void BeginControlPass(bool bWithBall);
	void BeginStep(int32 Index);
	void EndStep();
	void TickControl(float Dt);

	// --- Kicks ---
	struct FKickCase
	{
		FString Name;
		EKickKind Kind = EKickKind::Pass;
		float DistanceM = 20.f;
		float LateralM = 0.f;
		float Power = 0.5f;
		bool bFinesse = false;
		float ReceiverAngleDeg = 0.f;
	};
	TArray<FKickCase> KickCases;
	int32 KickIndex = -1;
	float KickTime = 0.f;
	bool bKickReleased = false;
	bool bKickRequested = false;
	float KickLatency = 0.f;
	FVector KickOrigin = FVector::ZeroVector;
	FVector KickLaunch = FVector::ZeroVector;
	FVector KickLast = FVector::ZeroVector;
	float KickApex = 0.f;
	float KickCarry = 0.f;
	float KickMaxLateral = 0.f;
	float KickArrival = -1.f;
	float KickArrivalSpeed = 0.f;
	float KickMissCm = 0.f;
	float KickCurlG = 0.f;
	bool bKickLanded = false;
	bool bKickReachedGoalLine = false;
	float KickGoalLineSpeed = 0.f;
	TArray<TSharedPtr<class FJsonValue>> KickRows;
	TWeakObjectPtr<AFootballerCharacter> KickTarget;

	float KickFootGap = -1.f;
	float KickFootSpeed = 0.f;
	float LastFootGap = -1.f;

	float KickDragSum = 0.f;
	int32 KickDragSamples = 0;

	// --- Feeds: a ball sent at a waiting player (runs after the kicks) ---
	struct FFeedCase
	{
		FString Name;
		float SpeedCm = 800.f;
		float HeightCm = 0.f;	// height at which it reaches the player; 0 rolls
		bool bOpponent = false;	// true: an opponent is simply in the way
		bool bRunning = false;	// true: the receiver is running across the ball
	};
	TArray<FFeedCase> FeedCases;
	int32 FeedIndex = -1;
	float FeedTime = 0.f;
	float FeedContactTime = -1.f;
	float FeedContactGap = 0.f;
	float FeedContactHeight = 0.f;
	float FeedSpeedBefore = 0.f;
	float FeedSpeedAfter = 0.f;
	float FeedMaxAway = 0.f;
	float FeedSettle = -1.f;
	bool bFeedPassedThrough = false;

	void BuildFeedCases();
	void BeginFeed(int32 Index);
	void EndFeed();
	void TickFeeds(float Dt);

	void BuildKickCases();
	void BeginKick(int32 Index);
	void EndKick();
	void TickKicks(float Dt);

	// --- Visual ---
	struct FShotSpec
	{
		FString Name;
		float Time = 0.f;
		int32 Kind = 0;
		int32 Preset = -1;
	};
	TArray<FShotSpec> Shots;
	int32 ShotIndex = 0;
	int32 ShotSettle = -1;
	bool bCheerStarted = false;
	UPROPERTY(Transient) TObjectPtr<ACameraActor> ShotCamera;
	// --- Strips ---
	enum class EStrip : uint8 { Run, Sprint, Turn, Stop, Dribble, Pass, Shot, Lob, Slide, Felled, Tackle, Keeper, Receive, Header, Shoulder, Card, ThrowIn };
	struct FStripSpec
	{
		FString Name;
		EStrip Kind = EStrip::Run;
		float First = 1.f;		// time of the first frame
		int32 Every = 5;		// game frames between pictures
		int32 Count = 8;
	};
	TArray<FStripSpec> Strips;
	int32 StripIndex = -1;
	int32 StripTick = 0;
	bool bStripKicked = false;
	void BuildStrips();
	void BeginStrip(int32 Index);
	void TickStrips(float Dt);

	// --- Movement (TouchlineProbeMovement.cpp) ---
	enum class EMovementAct : uint8 { Forecast, Duel, Arrive, Dive, Pass, Play };
	struct FMovementAct
	{
		FString Name;
		EMovementAct Kind = EMovementAct::Forecast;
		float Duration = 2.f;
		FVector2D Stick = FVector2D::ZeroVector;
		bool bSprint = false;
		bool bJockey = false;
		bool bBall = false;
		float FrameRate = 60.f;
		FVector2D OtherFrom = FVector2D::ZeroVector;	// the second player, from where the first one starts
		FVector2D OtherTo = FVector2D::ZeroVector;
		float OtherSpeed = 0.f;
	};
	struct FForecast { float Due = 0.f; FTransform Expected; bool bHeld = true; };
	struct FBodySample { FVector2D Position; FVector2D Velocity; float Yaw = 0.f; float TurnRate = 0.f; bool bStumbling = false; };
	TArray<FMovementAct> MovementActs;
	TArray<FForecast> Forecasts;
	TArray<FBodySample> LastBodies;
	FSeries ForecastError, ForecastTurnError, BodyJolts, Restless;
	int32 MovementIndex = 0;
	float MovementTime = 0.f;
	float MovementHeld = 0.f;
	FVector2D MovementStick = FVector2D::ZeroVector;
	bool bMovementSprint = false;
	float ClosestCm = 0.f;
	float OverlapCm = 0.f;
	float LastClosing = 0.f;
	float LastClosingChange = 0.f;
	float Overshoot = 0.f;
	float ArrivedAt = -1.f;
	float DiveReach[2] = { 0.f, 0.f };	// 0.2 and 0.4 s after he takes off
	int32 Pops = 0;
	int32 Shakes = 0;
	int32 Stumbles = 0;
	int32 TurnSnaps = 0;
	int32 TurnFlips = 0;
	int32 Jolts = 0;
	int32 MatesFrames = 0;
	int32 OverlapFrames = 0;
	int32 CloseFrames = 0;

	void BuildMovementActs();
	void BeginMovementAct(int32 Index);
	void EndMovementAct();
	void TickMovement(float Dt);
	AFootballerCharacter* GetMovementPartner(const FMovementAct& Act) const;
	void WatchForecasts(const AFootballerCharacter& Player);
	void WatchDuel(const AFootballerCharacter& A, const AFootballerCharacter& B, float Dt);
	void WatchArrival(const AFootballerCharacter& Player, const FMovementAct& Act);
	void WatchPass(const AFootballerCharacter& Receiver);
	void WatchBodies(float Dt, const FMovementAct& Act);

	void BuildShots();
	void TickVisual(float Dt);
	void AimShotCamera(const FShotSpec& Shot) const;

	// --- Camera (TouchlineProbeCamera.cpp) ---
	struct FCameraWatch
	{
		FTransform View;
		float Fov = 0.f;			// 0 until the first sample
		FVector Centre = FVector::ZeroVector;	// turf in the middle of the last picture
		FVector2D Pan = FVector2D::ZeroVector;
		FVector2D Accel = FVector2D::ZeroVector;
		FSeries PanSpeed;			// how fast the turf slides past, picture widths per second
		FSeries PanAccel;			// widths per second squared
		FSeries PanJerk;			// widths per second cubed
		FSeries ZoomRate;			// relative change of the angle of view per second
		FSeries PlayerSize;			// height of a player at the ball, share of the picture height
		FSeries Room;				// picture ahead of the ball in the direction of attack, 0.5 when centred
		int32 Frames = 0;
		int32 BallCentral = 0;		// inside the middle 80%
		int32 BallSeen = 0;
		int32 PlayerCentral = 0;
		int32 PlayerSeen = 0;
		int32 Cuts = 0;
		int32 Swings = 0;			// changes of panning direction
		int32 PanSign = 0;
	};
	FCameraWatch Watch;
	FString CameraTrace;
	float HoldTime = 0.f;
	float HoldLimit = 1.2f;
	float KickPower = 0.5f;
	EKickKind NextKick = EKickKind::Pass;

	void SampleCamera(float Dt);
	void ReportCamera() const;
	void PlayAsPerson(float Dt);
	void TickCamera(float Dt);

	// --- Graphics and menus (TouchlineProbeCamera.cpp) ---
	int32 HudStep = 0;
	float HudTime = 0.f;	// since the step began
	int32 HudShots = 0;
	void TakePicture(const TCHAR* Name) const;
	void TickHud(float Dt);

	// --- Sound (TouchlineProbeSound.cpp) ---
	FString SoundTrace;		// what there was to hear, and when
	bool bGoalShot = false;

	void TickSound(float Dt);
	void SaveSound() const;
};
