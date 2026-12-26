// Sound: records what a match sounds like, next to a list of what there was to hear.
#include "TouchlineProbe.h"

#include "Audio.h"
#include "AudioDevice.h"
#include "FootballBall.h"
#include "FootballerCharacter.h"
#include "TouchlineGameMode.h"

#include "Misc/FileHelper.h"

void UTouchlineProbeSubsystem::TickSound(float Dt)
{
	FAudioDeviceHandle Device = GetWorld()->GetAudioDevice();
	if (!Device)
	{
		Report->SetStringField(TEXT("error"), TEXT("no audio device"));
		Finish();
		return;
	}
	if (Frames == 1) Device->StartRecording(nullptr, Seconds + 10.f);

	// The clock stops at full time, which is still worth hearing.
	KickTime += Dt;
	const BallPhysics::Contact& Hit = Ball->GetLastContact();
	if (Hit.Events != BallPhysics::None && !GetWorld()->IsPaused())
	{
		SoundTrace += FString::Printf(TEXT("%.3f,Ball,%u,%.1f\n"), Clock, Hit.Events, Hit.Speed);
	}
	if (!bGoalShot && Clock > Seconds - 16.f && Game->Phase == EMatchPhase::Playing)
	{
		// A certain goal, so that every recording has one.
		bGoalShot = true;
		AFootballerCharacter* Striker = Game->GetPlayers()[9];
		Ball->ReleaseForKick(FVector(TouchlinePitch::HalfLengthCm - 450.f, 280.f, 12.f), FVector(2400.f, 150.f, 750.f), FVector::ZeroVector, true, false, Striker);
		Game->OnMatchEvent.Broadcast(TEXT("Kick"), TEXT("Shot"));
	}
	if (KickTime > Seconds) Game->RemainingClockSeconds = FMath::Min(Game->RemainingClockSeconds, 0.01f);
	if (KickTime > Seconds + 8.f)
	{
		SaveSound();
		Finish();
	}
}

void UTouchlineProbeSubsystem::SaveSound() const
{
	float Channels = 0.f, Rate = 0.f;
	const Audio::FAlignedFloatBuffer& Heard = GetWorld()->GetAudioDevice()->StopRecording(nullptr, Channels, Rate);
	TArray<int16> Samples;
	Samples.Reserve(Heard.Num());
	float Peak = 0.f;
	for (const float Value : Heard)
	{
		Peak = FMath::Max(Peak, FMath::Abs(Value));
		Samples.Add(static_cast<int16>(FMath::Clamp(Value, -1.f, 1.f) * 32767.f));
	}
	SetNumber(TEXT("peak"), Peak);
	SetNumber(TEXT("recorded_seconds"), Heard.Num() / FMath::Max(1.f, Channels * Rate));
	TArray<uint8> Wave;
	SerializeWaveFile(Wave, reinterpret_cast<const uint8*>(Samples.GetData()), Samples.Num() * sizeof(int16), static_cast<int32>(Channels), static_cast<int32>(Rate));
	const FString Base = FPaths::GetBaseFilename(OutPath, false);
	FFileHelper::SaveArrayToFile(Wave, *(Base + TEXT(".wav")));
	FFileHelper::SaveStringToFile(SoundTrace, *(Base + TEXT(".csv")), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
