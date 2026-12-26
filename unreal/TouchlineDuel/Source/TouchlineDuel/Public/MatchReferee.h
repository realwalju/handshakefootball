#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "MatchReferee.generated.h"

class AFootballerCharacter;
class ATouchlineGameMode;
class UAthleteVisualComponent;
class USkeletalMeshComponent;
class UStaticMeshComponent;

/** Copied to the animation thread. Point is in the referee's local axes. */
struct FRefereeSignal
{
	FVector Point = FVector::ForwardVector;
	float PointWeight = 0.f;
	float Reach = 0.f;
	float Lift = 0.f;
};

UCLASS()
class TOUCHLINEDUEL_API AMatchReferee : public AActor
{
	GENERATED_BODY()

public:
	AMatchReferee();
	virtual void BeginPlay() override;
	virtual FVector GetVelocity() const override { return Pace; }

	void ResetPosition(const FVector& Ball);
	void Step(const ATouchlineGameMode& Match, float Dt);
	void Whistle(const FVector& Direction, bool bAtSpot);
	/** Where somebody may stand while a card is given: not between the two. */
	FVector KeepClear(const FVector& Place, const FVector& Camera) const;
	void Book(AFootballerCharacter& Player, bool bSecond);
	void FinishBooking();

	const FRefereeSignal& GetSignal() const { return Signal; }
	FVector GetFocus() const { return Focus; }
	FVector GetMark() const { return Mark; }
	const AFootballerCharacter* GetOffender() const { return Offender.Get(); }
	float GetCardTime() const { return CardTime; }
	float Duration() const { return RunUp + (bSecondYellow ? 3.6f : 2.6f); }

private:
	UPROPERTY() TObjectPtr<USkeletalMeshComponent> BodyMesh;
	UPROPERTY() TObjectPtr<UAthleteVisualComponent> Figure;
	UPROPERTY() TObjectPtr<UStaticMeshComponent> Card;

	FVector Pace = FVector::ZeroVector;
	FVector Focus = FVector::ZeroVector;
	FRefereeSignal Signal;
	FVector PointWay = FVector::ZeroVector;
	float WhistleTime = -1.f;

	static constexpr float RunUp = 0.45f;	// he gets there before he reaches for the card
	TWeakObjectPtr<AFootballerCharacter> Offender;
	FVector Mark = FVector::ZeroVector;
	FVector Approach = FVector::ForwardVector;
	float CardTime = 0.f;
	bool bSecondYellow = false;

	void Dress();
	void FollowPlay(const ATouchlineGameMode& Match, float Dt);
	void GiveCard(AFootballerCharacter& Player, float Dt);
};
