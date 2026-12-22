#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "TouchlineTypes.h"
#include "TouchlinePlayerController.generated.h"

class UInputMappingContext;
class UInputAction;
struct FInputActionValue;
class AFootballerCharacter;

/**
 * Handles Enhanced Input (keyboard + gamepad) with hold-to-charge kicks,
 * right-stick directional switching/feints, and shared broadcast camera framing
 * for both solo vs CPU and 2-player local couch co-op.
 */
UCLASS()
class TOUCHLINEDUEL_API ATouchlinePlayerController : public APlayerController
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<class UInputAction> PauseAction;

	bool bMenuStickLatched = false;
	void OnPausePressed();
	class ATouchlineHUD* GetMenuHUD() const;

public:
	ATouchlinePlayerController();

	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaTime) override;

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

private:
	double ChargeStartSeconds = 0.0;
	bool bRightStickLatched = false;
	double RightStickCooldownUntil = 0.0;

	void EnsureRuntimeInputAssets();
	void ApplyMappingContext();

	void OnMoveTriggered(const FInputActionValue& Value);
	void OnMoveCompleted(const FInputActionValue& Value);
	void OnRightStickTriggered(const FInputActionValue& Value);
	void OnSprintChanged(const FInputActionValue& Value, bool bPressed);
	void OnJockeyChanged(const FInputActionValue& Value, bool bPressed);

	void BeginKickCharge(const FInputActionValue& Value, EKickKind Kind);
	void ReleaseKickCharge(const FInputActionValue& Value, EKickKind Kind);
	void OnSwitchPressed();
	void OnTacklePressed();
	void OnSlideOrFeintPressed();
	void OnToggleCameraPressed();

	FVector2D GetWorldAimDirection() const;
};
