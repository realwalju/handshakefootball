#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "TouchlineAudioComponent.generated.h"

class ATouchlineGameMode;
class UAudioComponent;
class USoundAttenuation;
class USoundBase;
class USoundConcurrency;

/**
 * What the match sounds like. Whatever the ball meets is heard there and then, as hard as it was hit; the crowd
 * follows the play, sings when it is quiet and answers what happens. The sounds come from Tools/make_sounds.py.
 */
UCLASS(Config = GameUserSettings)
class TOUCHLINEDUEL_API UTouchlineAudioComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UTouchlineAudioComponent();

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	/** 0 to 10, remembered between sessions. */
	int32 GetVolume() const { return Volume; }
	void SetVolume(int32 NewVolume);

	/** The stands alone, 0 to 10. */
	int32 GetCrowdVolume() const { return CrowdVolume; }
	void SetCrowdVolume(int32 NewVolume);

private:
	enum class EPitchSound : uint8 { Touch, Kick, KickHard, Header, Glove, Body, Tackle, Slide, Bounce, Post, Net, Board, Count };
	enum class ECrowdSound : uint8 { Goal, Ooh, Groan, Boo, Applause, WhistleShort, WhistleLong, WhistleEnd, Count };
	enum class ELoop : uint8 { Murmur, Buzz, SongCoral, SongSky, Count };

	UPROPERTY(Config)
	int32 Volume = 8;

	UPROPERTY(Config)
	int32 CrowdVolume = 7;

	float CrowdGain() const;

	void ApplyVolume() const;

	UPROPERTY(Transient)
	TObjectPtr<ATouchlineGameMode> Match;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundBase>> Kept;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UAudioComponent>> Loops;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundBase>> Calls;

	UPROPERTY(Transient)
	TObjectPtr<USoundAttenuation> Placed;

	UPROPERTY(Transient)
	TObjectPtr<USoundConcurrency> FewAtOnce;

	TArray<USoundBase*> PitchSounds[static_cast<int32>(EPitchSound::Count)];	// each with its variations
	USoundBase* CrowdSounds[static_cast<int32>(ECrowdSound::Count)] = {};
	float PitchSince[static_cast<int32>(EPitchSound::Count)];
	float CrowdSince[static_cast<int32>(ECrowdSound::Count)];

	struct FCue
	{
		ECrowdSound Sound;
		float Gain;
		float Wait;
	};
	TArray<FCue> Cues;

	FRandomStream Dice;				// its own, so that sound never changes how a match plays out
	TSet<int32> Sliding;
	float Tension = 0.f;			// how near the ball is to the goal under attack
	float Excitement = 0.f;			// jumps with events, then dies away
	float ShotInAir = 0.f;			// seconds left in which a miss counts as one
	float Presence = 0.f;			// everything: lower behind menus
	int32 Singing = -1;				// team
	int32 NextToSing = 0;
	float NextCall = 4.f;			// seconds to the next voice on its own
	int32 LastCall = -1;

	USoundBase* Load(const FString& Name);
	void Play(EPitchSound Sound, float Gain, const FVector& Place);
	void Say(ECrowdSound Sound, float Gain, float Wait = 0.f);

	UFUNCTION()
	void HandleMatchEvent(FName EventName, FString DetailText);

	void ListenToBall();
	void ListenToSlides();
	void LeadSongs(bool bPlaying);
	void CallOut(float DeltaTime, float Heat);
	void MixCrowd(float DeltaTime);
};
