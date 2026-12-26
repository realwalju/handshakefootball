#include "TouchlinePlayerController.h"

#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "EnhancedInputSubsystems.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "InputModifiers.h"
#include "TouchlineAtmosphere.h"
#include "TouchlineControls.h"
#include "TouchlineHUD.h"

void ATouchlinePlayerController::ApplyMappingContext()
{
	ULocalPlayer* Local = GetLocalPlayer();
	if (!Local) return;
	auto* Subsystem = Local->GetSubsystem<UEnhancedInputLocalPlayerSubsystem>();
	if (!Subsystem) return;
	if (DefaultMappingContext) Subsystem->RemoveMappingContext(DefaultMappingContext);
	DefaultMappingContext = NewObject<UInputMappingContext>(this);
	const UTouchlineControls& Profile = UTouchlineControls::Get();

	auto AddStick = [&](UInputAction* Action, FKey Key)
	{
		auto* Zone = NewObject<UInputModifierDeadZone>(DefaultMappingContext);
		Zone->LowerThreshold = 0.15f;
		Zone->UpperThreshold = 0.95f;
		DefaultMappingContext->MapKey(Action, Key).Modifiers.Add(Zone);
	};
	AddStick(MoveAction, Profile.bSwapSticks ? EKeys::Gamepad_Right2D : EKeys::Gamepad_Left2D);
	AddStick(RightStickAction, Profile.bSwapSticks ? EKeys::Gamepad_Left2D : EKeys::Gamepad_Right2D);

	using EBind = ETouchlineBind;
	for (const FTouchlineBinding& Row : Profile.Rows())
	{
		UInputAction* Action = nullptr;
		switch (Row.Action)
		{
		case EBind::Up:
		case EBind::Down:
		case EBind::Left:
		case EBind::Right: Action = MoveAction; break;
		case EBind::Sprint: Action = SprintAction; break;
		case EBind::Jockey: Action = JockeyFinesseAction; break;
		case EBind::Pass: Action = PassAction; break;
		case EBind::Through: Action = ThroughAction; break;
		case EBind::Lob: Action = LobAction; break;
		case EBind::Shoot: Action = ShootAction; break;
		case EBind::Switch: Action = SwitchAction; break;
		case EBind::Tackle: Action = TackleAction; break;
		case EBind::Slide: Action = SlideOrFeintAction; break;
		case EBind::Camera: Action = ToggleCameraAction; break;
		case EBind::Light: Action = LightAction; break;
		case EBind::Pause: Action = PauseAction; break;
		}

		auto Map = [&](FKey Key)
		{
			if (!Key.IsValid()) return;
			if (Row.Action == EBind::Sprint)
			{
				if (Key == EKeys::Gamepad_LeftTrigger) Key = EKeys::Gamepad_LeftTriggerAxis;
				if (Key == EKeys::Gamepad_RightTrigger) Key = EKeys::Gamepad_RightTriggerAxis;
			}
			FEnhancedActionKeyMapping& Mapping = DefaultMappingContext->MapKey(Action, Key);
			if (Row.Action == EBind::Up || Row.Action == EBind::Down)
			{
				auto* Swizzle = NewObject<UInputModifierSwizzleAxis>(DefaultMappingContext);
				Swizzle->Order = EInputAxisSwizzle::YXZ;
				Mapping.Modifiers.Add(Swizzle);
			}
			if (Row.Action == EBind::Down || Row.Action == EBind::Left)
			{
				Mapping.Modifiers.Add(NewObject<UInputModifierNegate>(DefaultMappingContext));
			}
		};
		if (Local->IsPrimaryPlayer())
		{
			Map(Row.Keyboard);
			Map(Row.Alternate);
		}
		if (!Row.IsMovement() || !Profile.UsesPadKey(Row.Pad)) Map(Row.Pad);
		if (Row.Action == EBind::Switch && (Row.Pad == EKeys::Gamepad_LeftShoulder || Row.Pad == EKeys::Gamepad_RightShoulder))
		{
			// The other shoulder button does the same for as long as it is free.
			const FKey Other = Row.Pad == EKeys::Gamepad_LeftShoulder ? EKeys::Gamepad_RightShoulder : EKeys::Gamepad_LeftShoulder;
			if (!Profile.UsesPadKey(Other)) Map(Other);
		}
	}
	Subsystem->AddMappingContext(DefaultMappingContext, 0);
}

void ATouchlinePlayerController::OnLightPressed()
{
	if (ATouchlineHUD* Hud = GetMenuHUD(); Hud && Hud->IsMenuOpen()) return;
	for (TActorIterator<ATouchlineAtmosphere> It(GetWorld()); It; ++It) It->SetPreset((It->GetPreset() + 1) % 3);
}

bool ATouchlinePlayerController::InputKey(const FInputKeyEventArgs& Params)
{
	const FKey Key = Params.Key;
	if (!IsTakingPart())
	{
		if (Params.Event != IE_Released && Key.IsDigital()) return true;
		FInputKeyEventArgs Neutral = Params;
		Neutral.AmountDepressed = 0.f;
		return Super::InputKey(Neutral);
	}
	const bool bPad = Key.IsGamepadKey();
	const bool bPress = Params.Event == IE_Pressed || Params.Event == IE_DoubleClick;
	const bool bTriggerAxis = Key == EKeys::Gamepad_LeftTriggerAxis || Key == EKeys::Gamepad_RightTriggerAxis;
	if (bPress || (bPad && Key.IsAnalog() && FMath::Abs(Params.AmountDepressed) > 0.2f)) bLastInputPad = bPad;
	if (bPad && bLastInputPad) LastPad = Params.InputDevice;

	ATouchlineHUD* Hud = GetMenuHUD();
	const bool bMenu = Hud && Hud->IsMenuOpen();
	// Triggers arrive as both an axis and a button. Keep the axis neutral until released.
	if (bTriggerAxis)
	{
		const FKey Button = Key == EKeys::Gamepad_LeftTriggerAxis ? EKeys::Gamepad_LeftTrigger : EKeys::Gamepad_RightTrigger;
		if (Params.AmountDepressed < 0.05f) MenuHeld.Remove(Key);
		else if (bMenu && Params.AmountDepressed > 0.25f && !MenuHeld.Contains(Key))
		{
			MenuHeld.Add(Key);
			if (!MenuHeld.Contains(Button)) Hud->MenuKey(Button);
		}
		if (bMenu || MenuHeld.Contains(Key))
		{
			FInputKeyEventArgs Neutral = Params;
			Neutral.AmountDepressed = 0.f;
			return Super::InputKey(Neutral);
		}
	}
	// A new press outside the menu means that the release of the last one got lost, with the window out of focus for example.
	if (Params.Event == IE_Released || (!bMenu && Params.Event == IE_Pressed)) MenuHeld.Remove(Key);
	// The axis may have been read first and have closed the menu: the button is the same pull.
	const bool bAxisSeen = (Key == EKeys::Gamepad_LeftTrigger && MenuHeld.Contains(EKeys::Gamepad_LeftTriggerAxis))
		|| (Key == EKeys::Gamepad_RightTrigger && MenuHeld.Contains(EKeys::Gamepad_RightTriggerAxis));
	if (Params.Event != IE_Released && Key.IsDigital() && (bMenu || bAxisSeen || MenuHeld.Contains(Key)))
	{
		if (bMenu && bPress && UTouchlineControls::CanBind(Key))
		{
			MenuHeld.Add(Key);
			// The second click of a double click is not the key that was asked for.
			if (!bAxisSeen && !(Params.Event == IE_DoubleClick && Hud->IsListening())) Hud->MenuKey(Key);
		}
		return true;
	}
	return Super::InputKey(Params);
}
