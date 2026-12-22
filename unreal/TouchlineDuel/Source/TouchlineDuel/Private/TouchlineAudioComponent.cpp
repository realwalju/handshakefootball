#include "TouchlineAudioComponent.h"
#include "TouchlineGameMode.h"
#include "FootballBall.h"
#include "AudioDevice.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundWaveProcedural.h"

namespace TouchlineAudioDsp
{
	constexpr int32 SampleRate = 32000;
	constexpr float InvSampleRate = 1.f / static_cast<float>(SampleRate);
	constexpr int32 MaxVoices = 16;

	inline int32 Samples(float Seconds)
	{
		return FMath::RoundToInt(Seconds * SampleRate);
	}

	inline int16 ToPcm(float X)
	{
		const float C = FMath::Clamp(X, -1.f, 1.f);
		const float Soft = C * (1.5f - 0.5f * C * C); // gentle soft clip
		return static_cast<int16>(Soft * 32000.f);
	}

	/** Linear attack/release envelope. */
	inline float Envelope(float T, float Duration, float Attack, float Release)
	{
		return FMath::Clamp(FMath::Min(T / Attack, (Duration - T) / Release), 0.f, 1.f);
	}

	inline float SvfCoefficient(float CutoffHz)
	{
		return 2.f * FMath::Sin(UE_PI * CutoffHz * InvSampleRate);
	}
}

UTouchlineAudioComponent::UTouchlineAudioComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UTouchlineAudioComponent::BeginPlay()
{
	Super::BeginPlay();

	Match = Cast<ATouchlineGameMode>(GetOwner());
	if (!Match)
	{
		SetComponentTickEnabled(false);
		return;
	}

	BuildSoundBank();
	Voices.Reserve(TouchlineAudioDsp::MaxVoices);

	CreateStream(CrowdWave, CrowdPlayer);
	CreateStream(EffectsWave, EffectsPlayer);

	// Prefill before Play() so neither source starts in underflow.
	FillCrowd(0.35f);
	FillEffects(0.08f);
	if (CrowdPlayer) CrowdPlayer->Play();
	if (EffectsPlayer) EffectsPlayer->Play();

	Match->OnMatchEvent.AddUniqueDynamic(this, &UTouchlineAudioComponent::HandleMatchEvent);
}

void UTouchlineAudioComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (Match)
	{
		Match->OnMatchEvent.RemoveDynamic(this, &UTouchlineAudioComponent::HandleMatchEvent);
	}
	if (CrowdPlayer) CrowdPlayer->Stop();
	if (EffectsPlayer) EffectsPlayer->Stop();
	if (CrowdWave) CrowdWave->ResetAudio();
	if (EffectsWave) EffectsWave->ResetAudio();

	Super::EndPlay(EndPlayReason);
}

void UTouchlineAudioComponent::CreateStream(TObjectPtr<USoundWaveProcedural>& OutWave, TObjectPtr<UAudioComponent>& OutPlayer)
{
	USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(this);
	Wave->SetSampleRate(TouchlineAudioDsp::SampleRate);
	Wave->NumChannels = 1;
	Wave->Duration = INDEFINITELY_LOOPING_DURATION;
	Wave->SoundGroup = SOUNDGROUP_Default;
	// Not bLooping: the stream is endless because we keep queueing PCM.
	Wave->bLooping = false;
	Wave->VirtualizationMode = EVirtualizationMode::PlayWhenSilent;
	OutWave = Wave;

	// Returns null when there is no audio device (dedicated server, -nosound).
	OutPlayer = UGameplayStatics::CreateSound2D(this, Wave, 1.f, 1.f, 0.f, nullptr, false, false);
}

void UTouchlineAudioComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	WatchBall();

	// Crowd excitement follows surges and how close the ball is to a goal.
	if (SurgeHold > 0.f)
	{
		SurgeHold -= DeltaTime;
	}
	else
	{
		SurgeLevel *= FMath::Exp(-DeltaTime * 0.8f);
	}

	// Lead covers at least a couple of slow frames. Underflow is silent, not fatal.
	if (CrowdPlayer)
	{
		FillCrowd(FMath::Clamp(DeltaTime * 4.f, 0.35f, 0.5f));
	}
	if (EffectsPlayer)
	{
		FillEffects(FMath::Clamp(DeltaTime * 2.5f, 0.08f, 0.2f));
	}
}

void UTouchlineAudioComponent::WatchBall()
{
	const AFootballBall* Ball = Match ? Match->GetBall() : nullptr;
	if (!Ball)
	{
		return;
	}

	const FVector Location = Ball->GetActorLocation();
	const FVector Velocity = Ball->GetBallVelocity();
	const bool bHasOwner = Ball->OwnerPlayer != nullptr;
	const double Now = GetWorld()->GetTimeSeconds();
	const bool bPlaying = Match->Phase == EMatchPhase::Playing;

	PressureLevel = bPlaying
		? FMath::Clamp((static_cast<float>(FMath::Abs(Location.X)) / TouchlinePitch::HalfLengthCm - 0.55f) / 0.45f, 0.f, 1.f)
		: 0.f;

	// CPU and buffered kicks emit no "Kick" event, so detect the release itself.
	if (bPlaying && bHadOwner && !bHasOwner && Velocity.Size() > 600.0 && Now - LastImpactTime > 0.15)
	{
		LastImpactTime = Now;
		PlaySfx(ESfx::Kick, Ball->bIsActiveShot ? 1.f : 0.65f);
		if (Ball->bIsActiveShot)
		{
			Surge(0.45f, 0.5f);
		}
	}

	// Woodwork: sharp velocity change next to a post or the crossbar.
	if (bPlaying && !bHasOwner && !bHadOwner && Now - LastPostTime > 0.4 && (Velocity - PrevBallVelocity).Size() > 700.0)
	{
		auto NearFrame = [](const FVector& P, float Height)
		{
			const float DX = FMath::Abs(static_cast<float>(FMath::Abs(P.X)) - TouchlinePitch::HalfLengthCm);
			const float AbsY = static_cast<float>(FMath::Abs(P.Y));
			const bool bPost = FMath::Abs(AbsY - TouchlinePitch::GoalHalfWidthCm) < 45.f && Height < TouchlinePitch::CrossbarHeightCm + 30.f;
			const bool bBar = AbsY < TouchlinePitch::GoalHalfWidthCm + 30.f && FMath::Abs(Height - TouchlinePitch::CrossbarHeightCm) < 45.f;
			return DX < 80.f && (bPost || bBar);
		};

		const float Height = Ball->GetBallHeightAboveTurf();
		const float PrevHeight = Height + static_cast<float>(PrevBallLocation.Z - Location.Z);
		if (NearFrame(Location, Height) || NearFrame(PrevBallLocation, PrevHeight))
		{
			LastPostTime = Now;
			PlaySfx(ESfx::Post);
			Surge(0.6f, 0.6f);
		}
	}

	bHadOwner = bHasOwner;
	PrevBallLocation = Location;
	PrevBallVelocity = Velocity;
}

void UTouchlineAudioComponent::HandleMatchEvent(FName EventName, FString DetailText)
{
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;

	if (EventName == FName(TEXT("Kick")))
	{
		const bool bShot = DetailText == TEXT("Shot");
		LastImpactTime = Now;
		PlaySfx(ESfx::Kick, bShot ? 1.f : 0.65f);
		if (bShot)
		{
			Surge(0.45f, 0.5f);
		}
	}
	else if (EventName == FName(TEXT("Touch")))
	{
		PlaySfx(ESfx::Touch, 0.5f);
	}
	else if (EventName == FName(TEXT("Tackle")))
	{
		LastImpactTime = Now;
		PlaySfx(ESfx::Tackle, 0.8f);
		Surge(0.15f, 0.2f);
	}
	else if (EventName == FName(TEXT("Save")))
	{
		LastImpactTime = Now;
		const bool bKeeper = DetailText.Contains(TEXT("SAVE"));
		PlaySfx(ESfx::Save, bKeeper ? 1.f : 0.7f);
		Surge(bKeeper ? 0.65f : 0.35f, 0.8f);
	}
	else if (EventName == FName(TEXT("Goal")))
	{
		PlaySfx(ESfx::Net, 0.9f);
		PlaySfx(ESfx::WhistleLong, 0.7f, 0.25f);
		Surge(1.f, 3.5f);
	}
	else if (EventName == FName(TEXT("Whistle")))
	{
		if (DetailText == TEXT("Kickoff"))
		{
			PlaySfx(ESfx::WhistleShort, 0.8f);
		}
		else if (DetailText == TEXT("FullTime"))
		{
			PlaySfx(ESfx::WhistleFullTime, 0.9f);
			Surge(0.6f, 2.5f);
		}
		else // foul / card text
		{
			PlaySfx(ESfx::WhistleLong, 0.85f);
			Surge(0.3f, 0.8f);
		}
	}
	else if (EventName == FName(TEXT("Restart")))
	{
		// Fouls already sent "Whistle"; offside only sends "Restart".
		if (DetailText == TEXT("OFFSIDE"))
		{
			PlaySfx(ESfx::WhistleShort, 0.8f);
		}
	}
}

void UTouchlineAudioComponent::Surge(float Amount, float HoldSeconds)
{
	SurgeLevel = FMath::Min(1.f, FMath::Max(SurgeLevel, Amount));
	SurgeHold = FMath::Max(SurgeHold, HoldSeconds);
}

void UTouchlineAudioComponent::PlaySfx(ESfx Sound, float Gain, float DelaySeconds)
{
	if (!EffectsPlayer)
	{
		return;
	}
	if (Voices.Num() >= TouchlineAudioDsp::MaxVoices)
	{
		Voices.RemoveAt(0);
	}
	FVoice Voice;
	Voice.Sound = Sound;
	Voice.Position = -TouchlineAudioDsp::Samples(DelaySeconds);
	Voice.Gain = Gain;
	Voices.Add(Voice);
}

float UTouchlineAudioComponent::Noise()
{
	// xorshift32, returns -1..1
	NoiseState ^= NoiseState << 13;
	NoiseState ^= NoiseState >> 17;
	NoiseState ^= NoiseState << 5;
	return static_cast<float>(NoiseState & 0xFFFFu) / 32767.5f - 1.f;
}

void UTouchlineAudioComponent::FillCrowd(float LeadSeconds)
{
	using namespace TouchlineAudioDsp;
	if (!CrowdWave)
	{
		return;
	}

	const int32 Queued = CrowdWave->GetAvailableAudioByteCount() / static_cast<int32>(sizeof(int16));
	const int32 Needed = Samples(LeadSeconds) - Queued;
	if (Needed <= 0)
	{
		return;
	}

	const bool bEnded = Match && Match->Phase == EMatchPhase::Ended;
	const float Target = FMath::Clamp((bEnded ? 0.12f : 0.2f + 0.25f * PressureLevel) + SurgeLevel, 0.f, 1.f);
	const float Rise = 1.f / (0.2f * SampleRate);
	const float Fall = 1.f / (0.8f * SampleRate);
	const float MurmurF = SvfCoefficient(420.f);
	const float RoarLowF = SvfCoefficient(650.f);
	const float RoarHighF = SvfCoefficient(1500.f);

	Scratch.SetNumUninitialized(Needed);
	for (int32 i = 0; i < Needed; ++i)
	{
		CrowdLevel += (Target - CrowdLevel) * (Target > CrowdLevel ? Rise : Fall);

		// Two slow, unrelated swells keep the bed from sounding like static.
		WobblePhaseA = FMath::Fmod(WobblePhaseA + UE_TWO_PI * 0.23f * InvSampleRate, UE_TWO_PI);
		WobblePhaseB = FMath::Fmod(WobblePhaseB + UE_TWO_PI * 0.61f * InvSampleRate, UE_TWO_PI);
		const float Wobble = 1.f + 0.18f * FMath::Sin(WobblePhaseA) + 0.10f * FMath::Sin(WobblePhaseB);

		const float In = Noise();
		auto BandPass = [In](FFilter& S, float F, float Damping)
		{
			S.Low += F * S.Band;
			const float High = In - S.Low - Damping * S.Band;
			S.Band += F * High;
			return S.Band;
		};

		const float Murmur = BandPass(MurmurFilter, MurmurF, 1.2f);
		const float RoarLow = BandPass(RoarLowFilter, RoarLowF, 0.6f);
		const float RoarHigh = BandPass(RoarHighFilter, RoarHighF, 0.8f);

		const float Mix = Murmur * (0.10f + 0.10f * CrowdLevel)
			+ (RoarLow * 0.22f + RoarHigh * 0.12f) * CrowdLevel * CrowdLevel;
		Scratch[i] = ToPcm(Mix * Wobble * CrowdVolume * 3.2f); // makeup gain: filtered noise is quiet
	}

	CrowdWave->QueueAudio(reinterpret_cast<const uint8*>(Scratch.GetData()), Needed * static_cast<int32>(sizeof(int16)));
}

void UTouchlineAudioComponent::FillEffects(float LeadSeconds)
{
	using namespace TouchlineAudioDsp;
	if (!EffectsWave)
	{
		return;
	}

	const int32 Queued = EffectsWave->GetAvailableAudioByteCount() / static_cast<int32>(sizeof(int16));
	const int32 Needed = Samples(LeadSeconds) - Queued;
	if (Needed <= 0)
	{
		return;
	}

	Scratch.SetNumUninitialized(Needed);
	for (int32 i = 0; i < Needed; ++i)
	{
		float Mix = 0.f;
		for (FVoice& Voice : Voices)
		{
			const TArray<float>& Data = Bank[static_cast<int32>(Voice.Sound)];
			if (Data.IsValidIndex(Voice.Position))
			{
				Mix += Data[Voice.Position] * Voice.Gain;
			}
			++Voice.Position;
		}
		Scratch[i] = ToPcm(Mix * EffectsVolume);
	}

	for (int32 v = Voices.Num() - 1; v >= 0; --v)
	{
		if (Voices[v].Position >= Bank[static_cast<int32>(Voices[v].Sound)].Num())
		{
			Voices.RemoveAt(v);
		}
	}

	EffectsWave->QueueAudio(reinterpret_cast<const uint8*>(Scratch.GetData()), Needed * static_cast<int32>(sizeof(int16)));
}

void UTouchlineAudioComponent::BuildSoundBank()
{
	using namespace TouchlineAudioDsp;

	auto Buffer = [this](ESfx Sound) -> TArray<float>&
	{
		return Bank[static_cast<int32>(Sound)];
	};

	// Pitch-dropping body thump plus a filtered noise click.
	auto Thump = [this](TArray<float>& Out, float Duration, float StartHz, float EndHz, float Body, float Click, float Smoothing)
	{
		Out.SetNumZeroed(Samples(Duration));
		float Phase = 0.f;
		float Lp = 0.f;
		for (int32 i = 0; i < Out.Num(); ++i)
		{
			const float T = i * InvSampleRate;
			const float Hz = EndHz + (StartHz - EndHz) * FMath::Exp(-T * 35.f);
			Phase += UE_TWO_PI * Hz * InvSampleRate;
			Lp += (Noise() - Lp) * Smoothing;
			const float Tone = FMath::Sin(Phase) * FMath::Exp(-T * 5.f / Duration) * Body;
			const float Snap = Lp * FMath::Exp(-T * 90.f) * Click;
			Out[i] = (Tone + Snap) * Envelope(T, Duration, 0.002f, 0.02f);
		}
	};

	Thump(Buffer(ESfx::Kick), 0.20f, 190.f, 55.f, 0.85f, 0.7f, 0.45f);
	Thump(Buffer(ESfx::Touch), 0.08f, 240.f, 130.f, 0.45f, 0.35f, 0.25f);
	Thump(Buffer(ESfx::Save), 0.22f, 160.f, 80.f, 0.55f, 1.1f, 0.6f);

	// Tackle: turf scrape with a dull thud.
	{
		TArray<float>& Out = Buffer(ESfx::Tackle);
		Out.SetNumZeroed(Samples(0.32f));
		float Lp = 0.f;
		for (int32 i = 0; i < Out.Num(); ++i)
		{
			const float T = i * InvSampleRate;
			Lp += (Noise() - Lp) * 0.18f;
			const float Thud = FMath::Sin(UE_TWO_PI * 85.f * T) * FMath::Exp(-T * 22.f) * 0.6f;
			Out[i] = (Lp * FMath::Exp(-T * 9.f) * 0.9f + Thud) * Envelope(T, 0.32f, 0.01f, 0.08f);
		}
	}

	// Post: inharmonic metallic partials.
	{
		TArray<float>& Out = Buffer(ESfx::Post);
		Out.SetNumZeroed(Samples(0.9f));
		for (int32 i = 0; i < Out.Num(); ++i)
		{
			const float T = i * InvSampleRate;
			const float Ring = FMath::Sin(UE_TWO_PI * 523.f * T) * FMath::Exp(-T * 5.f) * 0.40f
				+ FMath::Sin(UE_TWO_PI * 1381.f * T) * FMath::Exp(-T * 7.f) * 0.28f
				+ FMath::Sin(UE_TWO_PI * 2417.f * T) * FMath::Exp(-T * 10.f) * 0.18f
				+ FMath::Sin(UE_TWO_PI * 3893.f * T) * FMath::Exp(-T * 16.f) * 0.10f;
			Out[i] = Ring * Envelope(T, 0.9f, 0.001f, 0.1f);
		}
	}

	// Net ripple: soft bright noise swish.
	{
		TArray<float>& Out = Buffer(ESfx::Net);
		Out.SetNumZeroed(Samples(0.45f));
		float Lp = 0.f;
		for (int32 i = 0; i < Out.Num(); ++i)
		{
			const float T = i * InvSampleRate;
			const float In = Noise();
			Lp += (In - Lp) * 0.3f;
			Out[i] = (In - Lp) * 0.35f * FMath::Exp(-T * 7.f) * Envelope(T, 0.45f, 0.03f, 0.1f);
		}
	}

	// Pea whistle: two close tones with a fast trill and a little breath.
	auto Blast = [this](TArray<float>& Out, float Start, float Duration)
	{
		const int32 First = Samples(Start);
		const int32 Count = Samples(Duration);
		if (Out.Num() < First + Count)
		{
			Out.SetNumZeroed(First + Count);
		}
		float PhaseA = 0.f;
		float PhaseB = 0.f;
		for (int32 i = 0; i < Count; ++i)
		{
			const float T = i * InvSampleRate;
			const float Trill = FMath::Sin(UE_TWO_PI * 34.f * T);
			PhaseA += UE_TWO_PI * (2850.f + 90.f * Trill) * InvSampleRate;
			PhaseB += UE_TWO_PI * (3120.f + 90.f * Trill) * InvSampleRate;
			const float Tone = FMath::Sin(PhaseA) * 0.32f + FMath::Sin(PhaseB) * 0.20f + Noise() * 0.05f;
			Out[First + i] += Tone * (0.78f + 0.22f * Trill) * Envelope(T, Duration, 0.012f, 0.04f);
		}
	};

	Blast(Buffer(ESfx::WhistleShort), 0.f, 0.35f);
	Blast(Buffer(ESfx::WhistleLong), 0.f, 0.65f);
	Blast(Buffer(ESfx::WhistleFullTime), 0.f, 0.30f);
	Blast(Buffer(ESfx::WhistleFullTime), 0.45f, 0.30f);
	Blast(Buffer(ESfx::WhistleFullTime), 0.90f, 0.95f);
}
