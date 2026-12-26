#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "TouchlineTypes.h"
#include "TouchlinePlayerController.generated.h"

class UInputMappingContext;
class UInputAction;
struct FInputActionValue;
class AFootballerCharacter;
class ATouchlineGameMode;
class ATouchlineHUD;
enum class ETouchlineBind : uint8;

/**
 * Handles Enhanced Input (keyboard + gamepad) with hold-to-charge kicks,
 * right-stick directional switching/feints, and shared broadcast camera framing
 * for both solo vs CPU and 2-player local couch co-op.
 */
UCLASS()
class TOUCHLINEDUEL_API ATouchlinePlayerController : public APlayerController
{
	GENERATED_BODY()

	friend class UTouchlineProbeSubsystem;

	UPROPERTY()
	TObjectPtr<class UInputAction> PauseAction;

	UPROPERTY()
	TObjectPtr<UInputAction> LightAction;

	void OnLightPressed();
	bool bMenuStickLatched = false;
	void OnPausePressed();
	void OnDeviceChanged(EInputDeviceConnectionState State, FPlatformUserId User, FInputDeviceId Device);
	ATouchlineHUD* GetMenuHUD() const;

public:
	ATouchlinePlayerController();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void ReceivedPlayer() override;
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaTime) override;
	virtual bool InputKey(const FInputKeyEventArgs& Params) override;
	void ResetMatchInput();

	/** What was pressed, or is being charged, when play stops is not meant for the restart. */
	void DropPresses();
	void ApplyMappingContext();
	bool UsingPad() const { return bLastInputPad; }
	void LatchMenuStick();

	/** False for the second controller once a match against the computer has begun. */
	bool IsTakingPart() const;

	enum class EImpact : uint8 { Sharp, Heavy };
	void Rumble(float Strength, float Seconds, EImpact Impact);
	void ShoulderContact(float Knock);
	static void RumbleFor(const AFootballerCharacter* Player, float Strength, float Seconds, EImpact Impact);
	static void ShoulderFor(const AFootballerCharacter* Player, float Knock);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Touchline|Team")
	ETouchlineTeam ControlledTeam = ETouchlineTeam::Coral;

	/** Current movement/modifier snapshot read each tick by TouchlineGameMode. */
	UPROPERTY(BlueprintReadOnly, Category = "Touchline|Input")
	FFootballerInputState CurrentInputState;

	/** Active player charge progress (0..1) while holding Pass/Through/Lob/Shoot. */
	UPROPERTY(BlueprintReadOnly, Category = "Touchline|Input")
	float CurrentChargePower = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Touchline|Input")
	bool bIsChargingKick = false;
	bool bWasWaiting = false;	// for the ball to be ready at a restart

	UPROPERTY(BlueprintReadOnly, Category = "Touchline|Input")
	EKickKind ChargingKickKind = EKickKind::Pass;

	// --- Optional Blueprint Enhanced Input Assets (falls back to runtime bindings if unset) ---
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputMappingContext> DefaultMappingContext;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> MoveAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> RightStickAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> SprintAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> JockeyFinesseAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> PassAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> ThroughAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> LobAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> ShootAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> SwitchAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> TackleAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> SlideOrFeintAction;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Touchline|Input")
	TObjectPtr<UInputAction> ToggleCameraAction;

	/** Where a kick would go now: the stick, or the way he faces while it is at rest. */
	FVector2D GetWorldAimDirection() const;

private:
	double ChargeStartSeconds = 0.0;
	float GetChargePower() const;

	/** The right stick: which way it was last flicked, and how long it has been pointing where it does. */
	bool bRightStickLatched = false;
	FVector2D FlickWay = FVector2D::ZeroVector;
	FVector2D SteadyWay = FVector2D::ZeroVector;
	float SteadyFor = 0.f;

	/** Who was selected last frame, and the stick as it was when he took over. */
	TWeakObjectPtr<const AFootballerCharacter> LastSelected;
	FVector2D StickAtSelection = FVector2D::ZeroVector;
	bool IsStickLeftOver(const ATouchlineGameMode& GM);

	/** A press and until when it is retried, so that one made a moment too early is not lost. */
	struct FPress
	{
		TFunction<bool(ATouchlineGameMode&)> Do;
		double Until = 0.0;
	};
	FPress PendingSwitch;	// comes first and does not push out the other one: switch and tackle at once is one idea
	FPress PendingPress;
	void Remember(FPress& Slot, TFunction<bool(ATouchlineGameMode&)> Do);

	void EnsureRuntimeInputAssets();
	bool bLastInputPad = false;
	FInputDeviceId LastPad;
	TSet<FKey> MenuHeld;
	FDynamicForceFeedbackHandle RumbleHandle = 0;
	double NextShoulderTime = 0.0;
	double RumbleUntil = 0.0;
	float RumbleStrength = 0.f;
	void StopRumble();
	bool CanRumble() const;

	UFUNCTION()
	void HandleMatchEvent(FName EventName, FString DetailText);

	FInputActionValue Read(const UInputAction* Action) const;
	FVector2D ShapeStick(const FVector2D& Raw, float DeltaTime) const;
	void StepMenu(ATouchlineHUD& Hud, const FVector2D& Stick);
	void StepFlick(const FVector2D& Stick, float DeltaTime);
	bool OpponentHasBall(const ATouchlineGameMode& GM) const;
	/** An airborne ball that the selected player gets to in a moment. */
	bool CanMeetInTheAir(const ATouchlineGameMode& GM) const;
	/** Whether a button for both sides of the game does its attacking action now. */
	bool IsAttacking(const ATouchlineGameMode& GM) const;
	/** The button just pressed is shared, and it is the other action's turn. */
	bool GivesWay(ETouchlineBind Action) const;
	bool WantsJockeyOrFinesse() const;

	void BeginKickCharge(const FInputActionValue& Value, EKickKind Kind);
	void ReleaseKickCharge(const FInputActionValue& Value, EKickKind Kind);
	void OnSwitchPressed();
	void OnTackleButton();
	void OnSlideOrFeintButton();
	void OnTacklePressed();
	void OnSlideOrFeintPressed();
	void OnToggleCameraPressed();
};
