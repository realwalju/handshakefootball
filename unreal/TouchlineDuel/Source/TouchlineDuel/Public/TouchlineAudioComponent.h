#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "TouchlineAudioComponent.generated.h"

class ATouchlineGameMode;
class UAudioComponent;
class USoundWaveProcedural;

/**
 * Fully synthesized match audio (no asset files).
 * Two procedural mono streams, both fed from the game thread in TickComponent:
 *   - Crowd: continuous ambience with a long queue lead (hitch tolerant).
 *   - SFX:   software-mixed one-shots with a short queue lead (low latency).
 * Add to ATouchlineGameMode with CreateDefaultSubobject.
 */
UCLASS(ClassGroup = (Touchline), meta = (BlueprintSpawnableComponent))
class TOUCHLINEDUEL_API UTouchlineAudioComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UTouchlineAudioComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Touchline|Audio", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float CrowdVolume = 0.7f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Touchline|Audio", meta = (ClampMin = "0.0", ClampMax = "2.0"))
	float EffectsVolume = 1.0f;

private:
	enum class ESfx : uint8
	{
		Kick,
		Touch,
		Tackle,
		Save,
		Post,
		Net,
		WhistleShort,
		WhistleLong,
		WhistleFullTime,
		Count
	};

	struct FVoice
	{
		ESfx Sound = ESfx::Kick;
		int32 Position = 0; // negative = samples of delay remaining
		float Gain = 1.f;
	};

	/** Chamberlin state-variable filter. */
	struct FFilter
	{
		float Low = 0.f;
		float Band = 0.f;
	};

	UFUNCTION()
	void HandleMatchEvent(FName EventName, FString DetailText);

	void BuildSoundBank();
	void CreateStream(TObjectPtr<USoundWaveProcedural>& OutWave, TObjectPtr<UAudioComponent>& OutPlayer);
	void PlaySfx(ESfx Sound, float Gain = 1.f, float DelaySeconds = 0.f);
	void Surge(float Amount, float HoldSeconds);
	void WatchBall();
	void FillCrowd(float LeadSeconds);
	void FillEffects(float LeadSeconds);
	float Noise();

	UPROPERTY(Transient)
	TObjectPtr<USoundWaveProcedural> CrowdWave;

	UPROPERTY(Transient)
	TObjectPtr<USoundWaveProcedural> EffectsWave;

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> CrowdPlayer;

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> EffectsPlayer;

	UPROPERTY(Transient)
	TObjectPtr<ATouchlineGameMode> Match;

	TArray<float> Bank[static_cast<int32>(ESfx::Count)];
	TArray<FVoice> Voices;
	TArray<int16> Scratch;

	uint32 NoiseState = 0x9E3779B9u;

	// Crowd synthesis state
	FFilter MurmurFilter;
	FFilter RoarLowFilter;
	FFilter RoarHighFilter;
	float CrowdLevel = 0.2f;
	float SurgeLevel = 0.f;
	float SurgeHold = 0.f;
	float PressureLevel = 0.f;
	float WobblePhaseA = 0.f;
	float WobblePhaseB = 0.f;

	// Ball observation (kicks without events, post hits)
	bool bHadOwner = false;
	FVector PrevBallLocation = FVector::ZeroVector;
	FVector PrevBallVelocity = FVector::ZeroVector;
	double LastImpactTime = -10.0;
	double LastPostTime = -10.0;
};
