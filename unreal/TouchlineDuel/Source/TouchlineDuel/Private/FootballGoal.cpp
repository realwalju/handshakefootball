#include "FootballGoal.h"
#include "FootballBall.h"
#include "TouchlineTypes.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/App.h"
#include "ProceduralMeshComponent.h"

namespace
{
	constexpr float PostY = TouchlinePitch::GoalHalfWidthCm + TouchlinePitch::GoalPostRadiusCm;
	constexpr float BarZ = TouchlinePitch::CrossbarHeightCm + TouchlinePitch::GoalPostRadiusCm;
	constexpr float CableSag = 5.f;			// of the cable along the back of the roof, as modelled in make_goal.py

	constexpr float StepSeconds = 1.f / 120.f;
	constexpr int32 Passes = 8;				// over the cords per step; fewer makes the net stretchier
	constexpr float CordSlack = 1.012f;			// cord length compared with a net pulled taut
	constexpr float AirDrag = 2.5f;			// 1/s
	constexpr float BallReach = TouchlinePitch::BallRadiusCm + 0.6f;

	/** Depth of the sloping back of the net at a height. */
	float BackAt(float Z)
	{
		return FMath::Lerp(TouchlinePitch::NetDepthCm, TouchlinePitch::NetTopDepthCm, Z / BarZ);
	}
}

AFootballGoal::AFootballGoal()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics; // after the ball has moved
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

void AFootballGoal::BeginPlay()
{
	Super::BeginPlay();
	BuildFrame();
	if (FApp::CanEverRender()) BuildNet();
	SetActorTickEnabled(Net != nullptr);
}

void AFootballGoal::BuildFrame()
{
	UStaticMeshComponent* Frame = NewObject<UStaticMeshComponent>(this, TEXT("Frame"));
	Frame->SetupAttachment(RootComponent);
	Frame->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Touchline/SM_GoalFrame.SM_GoalFrame")));
	Frame->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Frame->RegisterComponent();

	// What players run into: posts, bar, sides and the sloping back.
	auto Block = [this](const FVector& Centre, const FVector& Size, float Pitch = 0.f)
	{
		UBoxComponent* Box = NewObject<UBoxComponent>(this);
		Box->SetupAttachment(RootComponent);
		Box->SetRelativeLocationAndRotation(Centre, FRotator(Pitch, 0.f, 0.f));
		Box->SetBoxExtent(Size * 0.5f);
		Box->SetCollisionProfileName(TEXT("BlockAll"));
		Box->RegisterComponent();
	};
	constexpr float Thick = TouchlinePitch::GoalPostRadiusCm * 2.f;
	const float Lean = TouchlinePitch::NetDepthCm - TouchlinePitch::NetTopDepthCm;
	for (const float Side : { -PostY, PostY })
	{
		Block(FVector(0.f, Side, BarZ * 0.5f), FVector(Thick, Thick, BarZ));
		Block(FVector(TouchlinePitch::NetTopDepthCm * 0.5f, Side, BarZ * 0.5f), FVector(TouchlinePitch::NetTopDepthCm, Thick, BarZ));
		Block(FVector(TouchlinePitch::NetDepthCm * 0.5f, Side, 60.f), FVector(TouchlinePitch::NetDepthCm, Thick, 120.f));
	}
	Block(FVector(0.f, 0.f, BarZ), FVector(Thick, PostY * 2.f, Thick));
	Block(FVector(BackAt(BarZ * 0.5f), 0.f, BarZ * 0.5f), FVector(Thick, PostY * 2.f, FMath::Sqrt(BarZ * BarZ + Lean * Lean)), FMath::RadiansToDegrees(FMath::Atan2(Lean, BarZ)));
}

void AFootballGoal::AddPanel(int32 Columns, int32 Rows, TArray<FVector2D>& UVs, TArray<int32>& Triangles,
	TFunctionRef<FKnot(int32 Column, int32 Row, FVector2D& OutUV)> Place)
{
	const int32 First = Knots.Num();
	for (int32 Row = 0; Row <= Rows; ++Row)
	{
		for (int32 Column = 0; Column <= Columns; ++Column)
		{
			FKnot Knot = Place(Column, Row, UVs.AddDefaulted_GetRef());
			Knot.Before = Knot.At;
			Knots.Add(Knot);
			const int32 I = Knots.Num() - 1;
			if (Column > 0) Cords.Add({ I - 1, I, FVector3f::Dist(Knots[I - 1].At, Knot.At) * CordSlack });
			if (Row > 0) Cords.Add({ I - Columns - 1, I, FVector3f::Dist(Knots[I - Columns - 1].At, Knot.At) * CordSlack });
			if (Column > 0 && Row > 0) Triangles.Append({ I, I - 1, I - Columns - 1, I - 1, I - Columns - 2, I - Columns - 1 });
		}
	}
	// Cords between two tied knots never move.
	Cords.RemoveAll([this, First](const FCord& C) { return C.A >= First && Knots[C.A].bTied && Knots[C.B].bTied; });
}

void AFootballGoal::BuildNet()
{
	TArray<FVector2D> UVs; // centimetres along the untouched net
	TArray<int32> Triangles;

	// Roof and back in one piece: from the bar over the cable down to the turf.
	constexpr int32 RoofRows = 8, BackRows = 22, Across = 60;
	const float BackLength = FVector2D(TouchlinePitch::NetDepthCm - TouchlinePitch::NetTopDepthCm, BarZ).Size();
	const FVector3f BackOut = FVector3f(BarZ, 0.f, TouchlinePitch::NetDepthCm - TouchlinePitch::NetTopDepthCm) / BackLength;
	AddPanel(Across, RoofRows + BackRows, UVs, Triangles, [&](int32 Column, int32 Row, FVector2D& UV)
	{
		const float U = 2.f * Column / Across - 1.f;
		const float Down = FMath::Max(0.f, static_cast<float>(Row - RoofRows) / BackRows);
		const float Z = BarZ * (1.f - Down);
		const float X = Row < RoofRows ? TouchlinePitch::NetTopDepthCm * Row / RoofRows : BackAt(Z);
		const float Sag = CableSag * (1.f - U * U) * (Row < RoofRows ? static_cast<float>(Row) / RoofRows : 1.f - Down);
		FKnot Knot;
		Knot.At = FVector3f(X, U * PostY, Z - Sag);
		Knot.Out = Row < RoofRows ? FVector3f::UpVector : BackOut;
		Knot.bTied = Row == 0 || Row == RoofRows || Row == RoofRows + BackRows || Column == 0 || Column == Across;
		UV = FVector2D(U * PostY, Row < RoofRows ? X : TouchlinePitch::NetTopDepthCm + BackLength * Down);
		return Knot;
	});
	for (const float Side : { -1.f, 1.f })
	{
		constexpr int32 Deep = 17, High = 20;
		AddPanel(Deep, High, UVs, Triangles, [Side](int32 Column, int32 Row, FVector2D& UV)
		{
			const float Z = BarZ * (1.f - static_cast<float>(Row) / High);
			FKnot Knot;
			Knot.At = FVector3f(BackAt(Z) * Column / Deep, Side * PostY, Z);
			Knot.Out = FVector3f(0.f, Side, 0.f);
			Knot.bTied = Row == 0 || Row == High || Column == 0 || Column == Deep;
			UV = FVector2D(Knot.At.X, Z);
			return Knot;
		});
	}

	// Let it hang before anybody sees it.
	const FVector3f Nowhere(-1000.f, 0.f, 0.f);
	for (int32 i = 0; i < 300; ++i) StepNet(StepSeconds, Nowhere, false);

	Net = NewObject<UProceduralMeshComponent>(this, TEXT("Net"));
	Net->SetupAttachment(RootComponent);
	Net->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Net->SetVisibleInRayTracing(false);
	Net->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid; // only when it is redrawn
	Net->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Touchline/M_GoalNet.M_GoalNet")));
	Net->RegisterComponent();
	for (const FKnot& Knot : Knots) Drawn.Emplace(Knot.At);
	Net->CreateMeshSection(0, Drawn, Triangles, {}, UVs, {}, {}, false);
}

/** One step of the cloth. Returns how far the liveliest knot moved, in cm. */
float AFootballGoal::StepNet(float Dt, const FVector3f& BallAt, bool bInside)
{
	const float Keep = FMath::Exp(-AirDrag * Dt);
	const FVector3f Fall(0.f, 0.f, -981.f * Dt * Dt);
	float Moved = 0.f;
	TArray<FKnot*, TInlineAllocator<64>> Touching;
	for (FKnot& Knot : Knots)
	{
		if (Knot.bTied) continue;
		const FVector3f Move = (Knot.At - Knot.Before) * Keep;
		Moved = FMath::Max(Moved, Move.SizeSquared());
		Knot.Before = Knot.At;
		Knot.At += Move + Fall;

		const FVector3f From = Knot.At - BallAt;
		const float Ahead = bInside ? From | Knot.Out : -(From | Knot.Out);
		if (Ahead > -80.f && From.SizeSquared() - Ahead * Ahead < FMath::Square(BallReach + 10.f)) Touching.Add(&Knot);
	}
	for (int32 Pass = 0; Pass < Passes; ++Pass)
	{
		// Cords pull but never push.
		for (const FCord& Cord : Cords)
		{
			FKnot& A = Knots[Cord.A];
			FKnot& B = Knots[Cord.B];
			const FVector3f Along = B.At - A.At;
			const float SizeSquared = Along.SizeSquared();
			if (SizeSquared <= Cord.Length * Cord.Length) continue;
			const FVector3f Pull = Along * (1.f - Cord.Length / FMath::Sqrt(SizeSquared));
			if (A.bTied) B.At -= Pull;
			else if (B.bTied) A.At += Pull;
			else
			{
				A.At += Pull * 0.5f;
				B.At -= Pull * 0.5f;
			}
		}
		// The ball holds the netting out, or in when it came from behind. Knots are only moved square to their
		// own panel, so that even a fast shot cannot slip between them.
		for (FKnot* Knot : Touching)
		{
			const FVector3f Way = bInside ? Knot->Out : -Knot->Out;
			const FVector3f From = Knot->At - BallAt;
			const float Ahead = From | Way;
			const float Room = BallReach * BallReach - (From.SizeSquared() - Ahead * Ahead);
			if (Room > 0.f) Knot->At += Way * FMath::Max(0.f, FMath::Sqrt(Room) - Ahead);
		}
	}
	return FMath::Sqrt(Moved);
}

void AFootballGoal::DrawNet()
{
	// The material wants the way back to the last frame as well, for motion blur and temporal anti-aliasing.
	TArray<FVector2D> BackXY, BackZ;
	BackXY.Reserve(Knots.Num());
	BackZ.Reserve(Knots.Num());
	for (int32 i = 0; i < Knots.Num(); ++i)
	{
		const FVector At(Knots[i].At);
		const FVector Back = Drawn[i] - At;
		BackXY.Emplace(Back.X, Back.Y);
		BackZ.Emplace(Back.Z, 0.0);
		Drawn[i] = At;
	}
	Net->UpdateMeshSection(0, Drawn, {}, {}, BackXY, BackZ, {}, {}, {});
}

void AFootballGoal::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!Ball)
	{
		const TActorIterator<AFootballBall> Found(GetWorld());
		if (!Found) return;
		Ball = *Found;
	}
	if (DeltaTime <= 0.f) return;

	const FVector3f BallAt(ActorToWorld().InverseTransformPosition(Ball->GetActorLocation()));
	const bool bNear = BallAt.X > -40.f && BallAt.X < 320.f && FMath::Abs(BallAt.Y) < PostY + 100.f && BallAt.Z < BarZ + 100.f;
	if (bNear && !BallAt.Equals(LastBall, 0.1f)) Still = 0.f;
	const bool bFrameHit = bNear && (Ball->GetLastContact().Events & BallPhysics::HitFrame);
	if (bFrameHit && !bRinging)
	{
		// The whole frame rings, and the net with it.
		const float Shiver = Ball->GetLastContact().Speed * 0.08f;
		for (FKnot& Knot : Knots)
		{
			if (!Knot.bTied) Knot.Before += FVector3f(FMath::VRand()) * Shiver;
		}
		Still = 0.f;
	}
	bRinging = bFrameHit;
	const FVector3f From = BallAt.Equals(LastBall, 200.f) ? LastBall : BallAt;
	LastBall = BallAt;
	if (Still > 0.4f) return;

	const int32 Steps = FMath::Clamp(FMath::RoundToInt32(DeltaTime / StepSeconds), 1, 6);
	const bool bInside = Ball->GetMotion().bInNet;
	float Moved = 0.f;
	for (int32 i = 1; i <= Steps; ++i)
	{
		Moved = FMath::Max(Moved, StepNet(StepSeconds, FMath::Lerp(From, BallAt, static_cast<float>(i) / Steps), bInside));
	}
	Still = Moved > 0.04f ? 0.f : Still + DeltaTime;
	DrawNet();
}
