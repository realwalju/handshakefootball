#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FootballGoal.generated.h"

class AFootballBall;
class UProceduralMeshComponent;

/**
 * One goal. In its own space the goal line is the Y axis, X points into the net and Z is up.
 *
 * The netting is a small cloth of knots and cords. It hangs from the frame, is pushed out by the ball, swings back and
 * settles, and costs nothing until it is hit again. BallPhysics stops the ball; this only follows it.
 */
UCLASS()
class TOUCHLINEDUEL_API AFootballGoal : public AActor
{
	GENERATED_BODY()

public:
	AFootballGoal();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

private:
	struct FKnot
	{
		FVector3f At, Before;
		FVector3f Out;			// away from the inside of the goal
		bool bTied = false;		// held by the frame
	};
	struct FCord
	{
		int32 A, B;
		float Length;
	};

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Net;

	UPROPERTY(Transient)
	TObjectPtr<AFootballBall> Ball;

	TArray<FKnot> Knots;
	TArray<FCord> Cords;
	TArray<FVector> Drawn;
	FVector3f LastBall = FVector3f::ZeroVector;
	float Still = 0.f;			// seconds since the net last moved
	bool bRinging = false;		// from this touch of the ball on the frame

	void BuildFrame();
	void BuildNet();
	void AddPanel(int32 Columns, int32 Rows, TArray<FVector2D>& UVs, TArray<int32>& Triangles,
		TFunctionRef<FKnot(int32 Column, int32 Row, FVector2D& OutUV)> Place);
	float StepNet(float Dt, const FVector3f& BallAt, bool bInside);
	void DrawNet();
};
