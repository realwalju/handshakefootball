#pragma once

#include "CoreMinimal.h"
#include "TouchlineTypes.generated.h"

UENUM(BlueprintType)
enum class ETouchlineTeam : uint8
{
	Coral = 0 UMETA(DisplayName = "Coral FC"),
	Sky   = 1 UMETA(DisplayName = "Sky United")
};

UENUM(BlueprintType)
enum class EPlayerRole : uint8
{
	GK UMETA(DisplayName = "Goalkeeper"),
	LB UMETA(DisplayName = "Left Back"),
	CB UMETA(DisplayName = "Centre Back"),
	RB UMETA(DisplayName = "Right Back"),
	LM UMETA(DisplayName = "Left Midfielder"),
	CM UMETA(DisplayName = "Centre Midfielder"),
	RM UMETA(DisplayName = "Right Midfielder"),
	ST UMETA(DisplayName = "Striker")
};

UENUM(BlueprintType)
enum class EMatchPhase : uint8
{
	Kickoff,
	Playing,
	SetPiece,
	Penalty,
	Goal,
	Ended
};

UENUM(BlueprintType)
enum class ESetPieceKind : uint8
{
	None,
	ThrowIn,
	Corner,
	FreeKick,
	GoalKick,
	Penalty
};

UENUM(BlueprintType)
enum class EKickKind : uint8
{
	Pass,
	Through,
	Lob,
	Shoot
};

UENUM(BlueprintType)
enum class EFootballerMotion : uint8
{
	None,
	Touch,
	Kick,
	Lob,
	Header,
	StandTackle,
	SlideTackle,
	Feint,
	Block,
	KeeperDive,
	ThrowIn,
	ThrowRelease,
	Celebrate,
	Stumble,
	Fall
};

UENUM(BlueprintType)
enum class ETacticalIntent : uint8
{
	Shape,
	Keeper,
	Receive,
	Contest,
	Carry,
	Press,
	Cover,
	PassAndMove,
	LineBreakingRun,
	WallPassOption,
	ForwardDiagonal,
	RecycleOption,
	Overlap,
	WideRun,
	SupportRun,
	ShowForPass,
	ChannelRun,
	DropForPass,
	TrackRunner
};

UENUM(BlueprintType)
enum class ECameraViewMode : uint8
{
	Broadcast,
	Sideline,
	FullPitch
};

UENUM(BlueprintType)
enum class ECpuDifficulty : uint8
{
	Easy,
	Normal,
	Hard
};

class AFootballerCharacter;

USTRUCT(BlueprintType)
struct FQueuedFootballAction
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite)
	bool bValid = false;

	UPROPERTY(BlueprintReadWrite)
	EKickKind Kind = EKickKind::Pass;

	UPROPERTY(BlueprintReadWrite)
	FVector2D AimDirection = FVector2D(1.f, 0.f);

	UPROPERTY(BlueprintReadWrite)
	float Power = 0.55f;

	UPROPERTY(BlueprintReadWrite)
	bool bModifier = false;

	UPROPERTY(BlueprintReadWrite)
	float TimeToLive = 0.32f;

	/** Who a pass is for, when that has been decided. Nobody: whoever is best placed along the aim. */
	TWeakObjectPtr<AFootballerCharacter> Target;

	/** A placed shot, in world centimetres. */
	TOptional<FVector> ShotPoint;
	bool bChip = false;
};

/**
 * One piece of footwork. Ball play writes it and animation reads it, so the boot is where the ball is
 * at the moment they meet.
 */
USTRUCT(BlueprintType)
struct FBallAction
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	EFootballerMotion Motion = EFootballerMotion::None;

	UPROPERTY(BlueprintReadOnly)
	EKickKind Kind = EKickKind::Pass;

	UPROPERTY(BlueprintReadOnly)
	bool bRightFoot = true;

	/** Seconds since it began. */
	UPROPERTY(BlueprintReadOnly)
	float Age = 0.f;

	/** Age at which foot (or head, or glove) and ball meet. */
	UPROPERTY(BlueprintReadOnly)
	float ContactTime = 0.f;

	/** Age at which the movement is finished. */
	UPROPERTY(BlueprintReadOnly)
	float Duration = 0.f;

	UPROPERTY(BlueprintReadOnly)
	float Power = 0.5f;

	/** World position of the ball at contact, and the way it is sent. */
	UPROPERTY(BlueprintReadOnly)
	FVector BallPoint = FVector::ZeroVector;

	UPROPERTY(BlueprintReadOnly)
	FVector Direction = FVector::ForwardVector;

	/** The leg is drawn back and waits for the kick button to be let go. */
	bool bHeld = false;

	/** The moment of contact is over, whether or not the ball was there. */
	bool bPlayed = false;

	bool IsActive() const { return Motion != EFootballerMotion::None && Age < Duration; }
	bool HasStruck() const { return Age >= ContactTime; }
};

USTRUCT(BlueprintType)
struct FPlayerAttributes
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	int32 SquadNumber = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FName Surname = NAME_None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	EPlayerRole Role = EPlayerRole::CM;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Pace = 0.9f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Control = 0.85f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	float Awareness = 0.9f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite)
	FVector HomePositionCm = FVector::ZeroVector;
};

USTRUCT(BlueprintType)
struct FTeamMatchStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	float PossessionTime = 0.f;

	UPROPERTY(BlueprintReadOnly)
	int32 Shots = 0;

	UPROPERTY(BlueprintReadOnly)
	int32 OnTarget = 0;

	UPROPERTY(BlueprintReadOnly)
	int32 Passes = 0;

	UPROPERTY(BlueprintReadOnly)
	int32 Tackles = 0;

	UPROPERTY(BlueprintReadOnly)
	int32 Fouls = 0;

	UPROPERTY(BlueprintReadOnly)
	int32 YellowCards = 0;

	UPROPERTY(BlueprintReadOnly)
	int32 RedCards = 0;
};

USTRUCT(BlueprintType)
struct FMatchStats
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly)
	FTeamMatchStats Coral;

	UPROPERTY(BlueprintReadOnly)
	FTeamMatchStats Sky;

	FTeamMatchStats& ForTeam(ETouchlineTeam Team)
	{
		return Team == ETouchlineTeam::Coral ? Coral : Sky;
	}

	const FTeamMatchStats& ForTeam(ETouchlineTeam Team) const
	{
		return Team == ETouchlineTeam::Coral ? Coral : Sky;
	}
};

USTRUCT(BlueprintType)
struct FFootballerInputState
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadWrite)
	FVector2D MoveAxis = FVector2D::ZeroVector; // X = Right (+X), Y = Up (-Y in pitch world)

	UPROPERTY(BlueprintReadWrite)
	float Sprint = 0.f; // how far the trigger is pulled, 0..1

	UPROPERTY(BlueprintReadWrite)
	bool bJockeyOrFinesse = false;

	UPROPERTY(BlueprintReadWrite)
	bool bStickLeftOver = false; // held since before this player was selected: it aimed the pass, it does not steer him
};

/**
 * Exact pitch & calibration constants translated from public/engine.js.
 * Browser sim uses 10 units = 1 meter; Unreal uses 1 unit = 1 cm (100 cm = 1 m),
 * so every browser simulation length/speed scales by 10x into UE centimeters.
 */
namespace TouchlinePitch
{
	inline constexpr float SimLength = 1050.f;
	inline constexpr float SimWidth  = 680.f;
	inline constexpr float SimToCm   = 10.f;

	inline constexpr float LengthCm        = 10500.f; // 105.0 m (-5250 .. +5250)
	inline constexpr float WidthCm         = 6800.f;  // 68.0 m  (-3400 .. +3400)
	inline constexpr float HalfLengthCm    = 5250.f;
	inline constexpr float HalfWidthCm     = 3400.f;
	inline constexpr float GoalHalfWidthCm = 366.f;   // 7.32 m goal width / 2
	inline constexpr float CrossbarHeightCm= 244.f;   // 2.44 m goal height
	inline constexpr float BoxDepthCm      = 1650.f;  // 16.5 m penalty box
	inline constexpr float BoxHalfWidthCm  = 2020.f;  // 40.4 m penalty box width / 2
	inline constexpr float PenaltySpotCm   = 1100.f;  // 11.0 m from goal line
	inline constexpr float BallRadiusCm    = 11.f;    // size 5
	inline constexpr float GoalPostRadiusCm= 6.f;
	inline constexpr float NetDepthCm      = 220.f;   // goal line to the foot of the net
	inline constexpr float NetTopDepthCm   = 95.f;    // goal line to its top edge; it slopes between the two
	inline constexpr float BoardXCm        = 6188.f;  // inner faces of the perimeter boards
	inline constexpr float BoardYCm        = 4138.f;
	inline constexpr float BoardHeightCm   = 105.f;

	// Locomotion & kick speed targets (cm/s, matching docs/gameplay-analysis.md)
	inline constexpr float JogSpeedCm          = 580.f;
	inline constexpr float SprintSpeedCm       = 880.f;
	inline constexpr float DribbleSpeedCm      = 500.f;
	inline constexpr float DribbleSprintCm     = 720.f;
	inline constexpr float JockeyCarryCm       = 290.f;
	inline constexpr float JockeyDefendCm      = 390.f;

	// Limits of a human leg, as total launch speed. Nothing kicks harder than this to reach a target.
	inline constexpr float PassMaxSpeedCm      = 2150.f;
	inline constexpr float LoftMaxSpeedCm      = 2900.f;
	inline constexpr float ShotMinSpeedCm      = 1900.f;
	inline constexpr float ShotMaxSpeedCm      = 3150.f;

	inline FVector SimToWorld(float SimX, float SimY, float SimZ = 0.f)
	{
		return FVector((SimX - SimLength * 0.5f) * SimToCm, (SimY - SimWidth * 0.5f) * SimToCm, SimZ * SimToCm);
	}

	inline FVector WorldToSim(const FVector& WorldPos)
	{
		return FVector(WorldPos.X / SimToCm + SimLength * 0.5f, WorldPos.Y / SimToCm + SimWidth * 0.5f, WorldPos.Z / SimToCm);
	}

	inline bool IsInPenaltyBox(ETouchlineTeam DefendingTeam, const FVector& WorldPos)
	{
		const float DistFromGoalLine = DefendingTeam == ETouchlineTeam::Coral
			? (WorldPos.X + HalfLengthCm)
			: (HalfLengthCm - WorldPos.X);
		return DistFromGoalLine >= 0.f && DistFromGoalLine <= BoxDepthCm && FMath::Abs(WorldPos.Y) <= BoxHalfWidthCm;
	}

	inline int32 TeamIndex(ETouchlineTeam Team)
	{
		return Team == ETouchlineTeam::Coral ? 0 : 1;
	}

	inline float AttackSign(ETouchlineTeam Team)
	{
		return Team == ETouchlineTeam::Coral ? 1.f : -1.f;
	}

	inline float AttackGoalX(ETouchlineTeam Team)
	{
		return Team == ETouchlineTeam::Coral ? HalfLengthCm : -HalfLengthCm;
	}

	inline float OwnGoalX(ETouchlineTeam Team)
	{
		return Team == ETouchlineTeam::Coral ? -HalfLengthCm : HalfLengthCm;
	}

	/** How a side of computer players goes about it. As it stands: a match between computers. */
	struct FDifficulty
	{
		float Wits = 1.f;			// how soon and how clearly the man on the ball decides
		float Stray = 1.f;			// how far kicks go astray
		float Finishing = 1.f;		// how readily they shoot, and how close to the corners
		float Reaction = 1.f;		// time to see where the ball has been played
		float StepInSec = 0.f;		// how much sooner than the receiver they must be there to go for a pass
		float Pace = 1.f;			// share of their speed
		float StandOffCm = 0.f;		// extra room for the man on the ball
		float TackleWait = 1.f;		// time with the ball in reach before they go in
		float Slides = 1.f;			// how often they slide
		float KeeperReaction = 1.f;
		float KeeperReach = 1.f;
		float Poise = 0.f;			// 0 to 1: gives it before he is caught, takes men on when it pays, works a proper chance before he shoots
		float Pressing = 0.f;		// 0 to 1: closes down in the other half too, with the cover near and the men around tightly marked
		float ShotHelp = 0.f;		// for the person against them: shots stray less and find the side the goalkeeper leaves
	};

	inline const FDifficulty& GetDifficulty(ECpuDifficulty Difficulty)
	{
		static const FDifficulty Levels[] = {
			//  wits  stray  finish react  stepin pace   room   wait  slides keeper reach  poise press help
			{ 0.42f, 1.4f,  0.4f,  2.1f,  0.5f,  0.88f, 130.f, 2.8f,  0.1f,  1.75f, 0.8f,  0.f,  0.f,  0.75f },
			{ 1.f,   1.f,   1.f,   1.7f,  0.3f,  0.93f, 40.f,  2.1f,  0.3f,  1.5f,  0.9f,  0.f,  0.f,  0.5f },
			{ 2.f,   0.9f,  1.f,   1.f,   0.f,   1.f,   0.f,   0.9f,  1.f,   1.f,   1.f,   1.f,  1.f,  0.f },
		};
		return Levels[static_cast<int32>(Difficulty)];
	}

	inline FPlayerAttributes GetDefaultRosterTemplate(ETouchlineTeam Team, int32 IndexZeroToTen)
	{
		static const FVector2D FormationSim[11] = {
			{55.f, 340.f}, {230.f, 95.f}, {200.f, 255.f}, {200.f, 425.f}, {230.f, 585.f},
			{430.f, 130.f}, {385.f, 275.f}, {385.f, 405.f}, {430.f, 550.f}, {650.f, 260.f}, {650.f, 420.f}
		};
		static const EPlayerRole Roles[11] = {
			EPlayerRole::GK, EPlayerRole::LB, EPlayerRole::CB, EPlayerRole::CB, EPlayerRole::RB,
			EPlayerRole::LM, EPlayerRole::CM, EPlayerRole::CM, EPlayerRole::RM, EPlayerRole::ST, EPlayerRole::ST
		};
		static const float Traits[11][3] = {
			{0.80f, 0.74f, 0.90f}, {0.96f, 0.80f, 0.84f}, {0.84f, 0.78f, 0.91f}, {0.86f, 0.80f, 0.92f}, {0.95f, 0.79f, 0.84f},
			{1.00f, 0.90f, 0.86f}, {0.90f, 0.92f, 0.92f}, {0.92f, 0.94f, 0.94f}, {0.99f, 0.90f, 0.87f}, {0.97f, 0.89f, 0.94f}, {0.95f, 0.87f, 0.92f}
		};
		static const TCHAR* Surnames[2][11] = {
			{TEXT("MARLOW"), TEXT("DUARTE"), TEXT("KESSLER"), TEXT("ADEBAYO"), TEXT("VIDAL"), TEXT("HOLM"), TEXT("OKORO"), TEXT("FONTAINE"), TEXT("BRANDT"), TEXT("SILVA"), TEXT("RENNER")},
			{TEXT("ASHBY"), TEXT("MORENO"), TEXT("LINDQVIST"), TEXT("OSEI"), TEXT("CALVO"), TEXT("HARTMANN"), TEXT("DIALLO"), TEXT("PRICE"), TEXT("NAKAMURA"), TEXT("FERRO"), TEXT("QUINN")}
		};

		const int32 Clamped = FMath::Clamp(IndexZeroToTen, 0, 10);
		const int32 TeamIdx = TeamIndex(Team);
		const float SimX = Team == ETouchlineTeam::Sky ? (SimLength - FormationSim[Clamped].X) : FormationSim[Clamped].X;
		const float SimY = FormationSim[Clamped].Y;

		FPlayerAttributes Attr;
		Attr.SquadNumber = Clamped + 1;
		Attr.Surname = FName(Surnames[TeamIdx][Clamped]);
		Attr.Role = Roles[Clamped];
		Attr.Pace = Traits[Clamped][0];
		Attr.Control = Traits[Clamped][1];
		Attr.Awareness = Traits[Clamped][2];
		Attr.HomePositionCm = SimToWorld(SimX, SimY, 0.f);
		return Attr;
	}
}
