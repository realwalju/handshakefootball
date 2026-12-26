#include "TouchlineAudioComponent.h"

#include "AudioDevice.h"
#include "BroadcastCameraActor.h"
#include "Components/AudioComponent.h"
#include "Engine/World.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundConcurrency.h"
#include "TouchlineGameMode.h"
#include "TouchlineProbe.h"

namespace
{
	TAutoConsoleVariable<float> CVarCrowd(TEXT("td.Audio.Crowd"), 1.5f, TEXT("Loudness of the crowd."));
	TAutoConsoleVariable<float> CVarPitch(TEXT("td.Audio.Pitch"), 1.6f, TEXT("Loudness of the ball and the players."));

	constexpr float LongAgo = 100.f;

	/** 0 at Low, 1 at High. */
	float Rise(float Value, float Low, float High)
	{
		return FMath::Clamp((Value - Low) / (High - Low), 0.f, 1.f);
	}
}

UTouchlineAudioComponent::UTouchlineAudioComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bTickEvenWhenPaused = true;
}

USoundBase* UTouchlineAudioComponent::Load(const FString& Name)
{
	USoundBase* Sound = LoadObject<USoundBase>(nullptr, *FString::Printf(TEXT("/Game/Touchline/Sounds/%s.%s"), *Name, *Name));
	if (Sound) Kept.Add(Sound);
	return Sound;
}

void UTouchlineAudioComponent::BeginPlay()
{
	Super::BeginPlay();

	Match = Cast<ATouchlineGameMode>(GetOwner());
	if (!Match || !GetWorld()->GetAudioDeviceRaw())
	{
		SetComponentTickEnabled(false);
		return;
	}

	static const TPair<const TCHAR*, int32> Pitch[] = {
		{ TEXT("Touch"), 3 }, { TEXT("Kick"), 3 }, { TEXT("KickHard"), 3 }, { TEXT("Header"), 2 }, { TEXT("Glove"), 2 }, { TEXT("Body"), 2 },
		{ TEXT("Tackle"), 2 }, { TEXT("Slide"), 2 }, { TEXT("Bounce"), 3 }, { TEXT("Post"), 1 }, { TEXT("Net"), 2 }, { TEXT("Board"), 1 }
	};
	for (int32 I = 0; I < UE_ARRAY_COUNT(Pitch); ++I)
	{
		for (int32 Variation = 0; Variation < Pitch[I].Value; ++Variation)
		{
			if (USoundBase* Sound = Load(FString::Printf(TEXT("S_%s%d"), Pitch[I].Key, Variation))) PitchSounds[I].Add(Sound);
		}
		PitchSince[I] = LongAgo;
	}
	static const TCHAR* const Crowd[] = { TEXT("S_Goal"), TEXT("S_Ooh"), TEXT("S_Groan"), TEXT("S_Boo"), TEXT("S_Applause"),
		TEXT("S_WhistleShort"), TEXT("S_WhistleLong"), TEXT("S_WhistleEnd") };
	for (int32 I = 0; I < UE_ARRAY_COUNT(Crowd); ++I)
	{
		CrowdSounds[I] = Load(Crowd[I]);
		CrowdSince[I] = LongAgo;
	}
	for (int32 I = 0; I < 5; ++I)
	{
		if (USoundBase* Call = Load(FString::Printf(TEXT("S_Call%d"), I))) Calls.Add(Call);
	}
	for (const TCHAR* Name : { TEXT("S_Murmur"), TEXT("S_Buzz"), TEXT("S_SongCoral"), TEXT("S_SongSky") })
	{
		UAudioComponent* Loop = UGameplayStatics::CreateSound2D(this, Load(Name), 0.f, 1.f, 0.f, nullptr, false, false);
		if (Loop) Loop->bIsUISound = true; // the crowd stays while the match is paused
		Loops.Add(Loop);
	}
	for (const ELoop Bed : { ELoop::Murmur, ELoop::Buzz })
	{
		if (UAudioComponent* Loop = Loops[static_cast<int32>(Bed)]) Loop->Play();
	}

	Placed = NewObject<USoundAttenuation>(this);
	Placed->Attenuation.bAttenuate = false; // how loud is decided here, by the blow
	Placed->Attenuation.bSpatialize = true;
	FewAtOnce = NewObject<USoundConcurrency>(this);
	FewAtOnce->Concurrency.MaxCount = 10;
	FewAtOnce->Concurrency.ResolutionRule = EMaxConcurrentResolutionRule::StopQuietest;
	FewAtOnce->Concurrency.VoiceStealReleaseTime = 0.05f;

	ApplyVolume();
	Match->OnMatchEvent.AddUniqueDynamic(this, &UTouchlineAudioComponent::HandleMatchEvent);
}

void UTouchlineAudioComponent::SetVolume(int32 NewVolume)
{
	Volume = FMath::Clamp(NewVolume, 0, 10);
	ApplyVolume();
	if (!UTouchlineProbeSubsystem::IsProbeRun()) SaveConfig();
}

void UTouchlineAudioComponent::SetCrowdVolume(int32 NewVolume)
{
	CrowdVolume = FMath::Clamp(NewVolume, 0, 10);
	if (!UTouchlineProbeSubsystem::IsProbeRun()) SaveConfig();
}

float UTouchlineAudioComponent::CrowdGain() const
{
	return FMath::Square(CrowdVolume / 10.f) * CVarCrowd.GetValueOnGameThread();
}

void UTouchlineAudioComponent::ApplyVolume() const
{
	// The ear hears loudness roughly as the square root.
	if (FAudioDeviceHandle Device = GetWorld()->GetAudioDevice()) Device->SetTransientPrimaryVolume(FMath::Square(Volume / 10.f));
}

void UTouchlineAudioComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	for (float& Since : PitchSince) Since += DeltaTime;
	for (float& Since : CrowdSince) Since += DeltaTime;
	for (int32 I = Cues.Num() - 1; I >= 0; --I)
	{
		Cues[I].Wait -= DeltaTime;
		if (Cues[I].Wait > 0.f) continue;
		const FCue Cue = Cues[I];
		Cues.RemoveAt(I);
		Say(Cue.Sound, Cue.Gain);
	}

	const ABroadcastCameraActor* Camera = Match->GetBroadcastCamera();
	if (Match->GetBall() && Camera && !GetWorld()->IsPaused() && !Camera->Director.IsReplay())
	{
		ListenToBall();
		ListenToSlides();
	}
	MixCrowd(DeltaTime);
}

// ---------------------------------------------------------------------------------------------
// On the pitch
// ---------------------------------------------------------------------------------------------

void UTouchlineAudioComponent::Play(EPitchSound Sound, float Gain, const FVector& Place)
{
	const int32 Index = static_cast<int32>(Sound);
	const float Rest = Sound == EPitchSound::Net ? 0.5f : Sound == EPitchSound::Body || Sound == EPitchSound::Board ? 0.2f : 0.07f;
	if (PitchSounds[Index].IsEmpty() || PitchSince[Index] < Rest) return;
	PitchSince[Index] = 0.f;

	// A long lens squeezes the pitch into a few degrees, so left and right are drawn further apart.
	const FTransform View = Match->GetBroadcastCamera()->GetActorTransform();
	FVector Seen = View.InverseTransformPositionNoScale(Place);
	Seen.Y *= 2.0;
	const float Near = FMath::Clamp(5000.f / static_cast<float>(FMath::Max(1.0, Seen.Size())), 0.6f, 1.f);
	USoundBase* Wave = PitchSounds[Index][Dice.RandHelper(PitchSounds[Index].Num())];
	UGameplayStatics::PlaySoundAtLocation(this, Wave, View.TransformPositionNoScale(Seen), Gain * Near * Presence * CVarPitch.GetValueOnGameThread(),
		Dice.FRandRange(0.94f, 1.06f), 0.f, Placed, FewAtOnce);
}

void UTouchlineAudioComponent::ListenToBall()
{
	const AFootballBall* Ball = Match->GetBall();
	const BallPhysics::Contact& Hit = Ball->GetLastContact();
	if (Hit.Events == BallPhysics::None) return;
	const FVector Place = BallToWorld(Hit.Point);
	const float Speed = static_cast<float>(Hit.Speed);

	if ((Hit.Events & BallPhysics::Played) && Speed > 0.7f)
	{
		const AFootballerCharacter* By = Ball->LastTouchPlayer;
		switch (By ? By->BallAction.Motion : EFootballerMotion::Kick)
		{
		case EFootballerMotion::Header:
			Play(EPitchSound::Header, 0.35f + 0.55f * Rise(Speed, 3.f, 20.f), Place);
			break;
		case EFootballerMotion::Block:
		case EFootballerMotion::KeeperDive:
			Play(EPitchSound::Glove, 0.35f + 0.65f * Rise(Speed, 3.f, 25.f), Place);
			break;
		case EFootballerMotion::StandTackle:
		case EFootballerMotion::SlideTackle:
			Play(EPitchSound::Tackle, 0.75f, Place);
			break;
		case EFootballerMotion::ThrowIn:
		case EFootballerMotion::ThrowRelease:
			break;
		default:
			if (Speed > 19.f) Play(EPitchSound::KickHard, 0.75f + 0.25f * Rise(Speed, 19.f, 30.f), Place);
			else if (Speed > 7.f) Play(EPitchSound::Kick, 0.4f + 0.45f * Rise(Speed, 7.f, 19.f), Place);
			else Play(EPitchSound::Touch, 0.14f + 0.26f * Rise(Speed, 0.7f, 7.f), Place);
			break;
		}
	}
	if ((Hit.Events & BallPhysics::HitTurf) && Speed > 1.5f) Play(EPitchSound::Bounce, 0.12f + 0.7f * Rise(Speed, 1.5f, 14.f), Place);
	if ((Hit.Events & BallPhysics::HitBody) && Speed > 2.f) Play(EPitchSound::Body, 0.3f + 0.6f * Rise(Speed, 2.f, 20.f), Place);
	if ((Hit.Events & BallPhysics::HitNet) && Speed > 2.f) Play(EPitchSound::Net, 0.35f + 0.65f * Rise(Speed, 2.f, 20.f), Place);
	if ((Hit.Events & BallPhysics::HitBoard) && Speed > 2.f) Play(EPitchSound::Board, 0.3f + 0.6f * Rise(Speed, 2.f, 18.f), Place);
	if ((Hit.Events & BallPhysics::HitFrame) && Speed > 1.5f)
	{
		Play(EPitchSound::Post, 0.35f + 0.65f * Rise(Speed, 1.5f, 18.f), Place);
		if (Match->Phase == EMatchPhase::Playing && Speed > 6.f) Say(ECrowdSound::Ooh, 0.9f);
	}
}

void UTouchlineAudioComponent::ListenToSlides()
{
	for (const AFootballerCharacter* Player : Match->GetPlayers())
	{
		if (!Player->bSlideLunge) Sliding.Remove(Player->PlayerId);
		else if (!Sliding.Contains(Player->PlayerId))
		{
			Sliding.Add(Player->PlayerId);
			Play(EPitchSound::Slide, 0.5f, Player->GetActorLocation());
		}
	}
}

// ---------------------------------------------------------------------------------------------
// In the stands
// ---------------------------------------------------------------------------------------------

void UTouchlineAudioComponent::Say(ECrowdSound Sound, float Gain, float Wait)
{
	if (Wait > 0.f)
	{
		Cues.Add({ Sound, Gain, Wait });
		return;
	}
	const int32 Index = static_cast<int32>(Sound);
	const bool bWhistle = Sound >= ECrowdSound::WhistleShort;
	if (!CrowdSounds[Index] || CrowdSince[Index] < (bWhistle ? 0.5f : 3.f)) return;
	CrowdSince[Index] = 0.f;
	const float Loudness = bWhistle ? 0.35f * CVarPitch.GetValueOnGameThread() : CrowdGain();
	UGameplayStatics::PlaySound2D(this, CrowdSounds[Index], Gain * Loudness * Presence, bWhistle ? 1.f : Dice.FRandRange(0.96f, 1.04f));
}

void UTouchlineAudioComponent::HandleMatchEvent(FName EventName, FString DetailText)
{
	if (EventName == TEXT("Kick"))
	{
		const bool bShot = DetailText == TEXT("Shot");
		ShotInAir = bShot ? 3.f : 0.f;
		if (bShot) Excitement = FMath::Max(Excitement, 0.8f);
	}
	else if (EventName == TEXT("Save"))
	{
		const bool bKeeper = DetailText.Contains(TEXT("SAVE"));
		Say(ECrowdSound::Ooh, bKeeper ? 0.8f : 0.45f, 0.08f);
		if (bKeeper) Say(ECrowdSound::Applause, 0.55f, 0.9f);
		ShotInAir = 0.f;
	}
	else if (EventName == TEXT("Tackle"))
	{
		Excitement = FMath::Max(Excitement, 0.35f);
	}
	else if (EventName == TEXT("Goal"))
	{
		Say(ECrowdSound::Goal, 1.f, 0.05f);
		Say(ECrowdSound::WhistleShort, 0.6f, 0.9f);
		Excitement = 1.f;
		ShotInAir = 0.f;
	}
	else if (EventName == TEXT("Restart"))
	{
		// Offside, a corner or a goal kick after a shot; a foul has had its whistle already.
		if (DetailText == TEXT("OFFSIDE")) Say(ECrowdSound::WhistleShort, 0.9f);
		else if (ShotInAir > 0.f) Say(DetailText == TEXT("CORNER KICK") ? ECrowdSound::Ooh : ECrowdSound::Groan, 0.75f);
		if (DetailText == TEXT("CORNER KICK")) Say(ECrowdSound::Applause, 0.45f, 0.7f);
		ShotInAir = 0.f;
	}
	else if (EventName == TEXT("Whistle"))
	{
		if (DetailText == TEXT("Kickoff"))
		{
			Say(ECrowdSound::WhistleShort, 0.9f);
			Say(ECrowdSound::Applause, 0.5f, 0.2f);
		}
		else if (DetailText == TEXT("FullTime"))
		{
			Say(ECrowdSound::WhistleEnd, 1.f);
			Say(ECrowdSound::Applause, 0.9f, 1.4f);
			Excitement = 0.7f;
		}
		else
		{
			Say(ECrowdSound::WhistleLong, 1.f);
			Say(ECrowdSound::Boo, DetailText.Contains(TEXT("CARD")) ? 0.8f : 0.5f, 0.35f);
		}
	}
}

void UTouchlineAudioComponent::LeadSongs(bool bPlaying)
{
	// The same slow wave that sets the stands bouncing (AStadiumBuilder::UpdateCrowdMood).
	const float Wave = FMath::Sin(GetWorld()->GetTimeSeconds() * 0.13f);
	if (Singing < 0 && bPlaying && Wave > 0.1f && Excitement < 0.3f && Tension < 0.5f)
	{
		Singing = NextToSing;
		NextToSing = 1 - NextToSing;
		if (UAudioComponent* Song = Loops[static_cast<int32>(ELoop::SongCoral) + Singing]) Song->FadeIn(2.5f, 1.f);
	}
	else if (Singing >= 0 && (Match->Phase == EMatchPhase::Ended || Wave < -0.1f || Excitement > 0.9f)) // a throw-in or a pause does not end a song
	{
		if (UAudioComponent* Song = Loops[static_cast<int32>(ELoop::SongCoral) + Singing]) Song->FadeOut(2.f, 0.f);
		Singing = -1;
	}
}

void UTouchlineAudioComponent::CallOut(float DeltaTime, float Heat)
{
	// Single voices and a bit of clapping, now here and now there in the stands: more of them as the ball comes near a goal.
	NextCall -= DeltaTime * (1.f + 2.f * Heat);
	if (NextCall > 0.f || Calls.IsEmpty()) return;
	NextCall = Dice.FRandRange(2.5f, 9.f);

	int32 Index = Dice.RandHelper(Calls.Num());
	if (Index == LastCall) Index = (Index + 1) % Calls.Num();
	LastCall = Index;
	const FTransform View = Match->GetBroadcastCamera()->GetActorTransform();
	const FVector From = View.TransformPositionNoScale(FVector(2000.f, Dice.FRandRange(-2500.f, 2500.f), 0.f));
	UGameplayStatics::PlaySoundAtLocation(this, Calls[Index], From, Dice.FRandRange(0.35f, 0.9f) * Presence * CrowdGain(),
		Dice.FRandRange(0.88f, 1.12f), 0.f, Placed);
}

void UTouchlineAudioComponent::MixCrowd(float DeltaTime)
{
	const ABroadcastCameraActor* Camera = Match->GetBroadcastCamera();
	const AFootballBall* Ball = Match->GetBall();
	if (!Camera || !Ball) return;
	const bool bPaused = GetWorld()->IsPaused();
	const bool bPlaying = !bPaused && Match->Phase == EMatchPhase::Playing;

	const float Wanted = Camera->Director.IsShowcase() ? 0.45f : bPaused && Match->Phase != EMatchPhase::Ended ? 0.4f : 1.f;
	Presence = FMath::FInterpTo(Presence, Wanted, DeltaTime, 3.f);

	const FVector At = Ball->GetActorLocation();
	const float ToGoal = FVector2D(At.X - TouchlinePitch::AttackGoalX(Ball->LastTouchTeam), At.Y).Size();
	Tension = FMath::FInterpTo(Tension, bPlaying ? Rise(-ToGoal, -3600.f, -1000.f) : 0.f, DeltaTime, 1.5f);
	Excitement *= FMath::Exp(-0.45f * DeltaTime);
	ShotInAir -= DeltaTime;
	LeadSongs(bPlaying);

	const float Heat = FMath::Max(Tension, Excitement);
	if (!bPaused && Match->Phase != EMatchPhase::Ended) CallOut(DeltaTime, Heat);

	// Quiet while nothing happens. The noise belongs to the play: it swells as an attack builds and drops when it is over.
	const float Song = 0.7f - 0.35f * Tension;
	const float Gains[] = { (Singing >= 0 ? 0.12f : 0.2f) + 0.3f * Heat, 0.03f + 0.9f * Heat * Heat, Song, Song };
	for (int32 I = 0; I < Loops.Num(); ++I)
	{
		if (Loops[I]) Loops[I]->SetVolumeMultiplier(FMath::Max(0.001f, Gains[I] * Presence * CrowdGain()));
	}
}
