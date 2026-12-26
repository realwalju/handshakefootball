// Seats, the people in them, and what the match does to their mood.
#include "StadiumBuilder.h"
#include "FootballBall.h"
#include "StadiumLayout.h"
#include "TouchlineGameMode.h"
#include "TouchlineTypes.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

using namespace StadiumLayout;

namespace
{
	struct FSeat
	{
		FVector Position;	// on the step, facing the pitch
		float Yaw;
		int32 Row;
		bool bUpper;
		bool bEnd;			// behind a goal
		bool bSouth;
	};

	constexpr float SeatWidth = 51.f;
	constexpr float SeatBack = 50.f;	// from the edge of the step to the seat

	/** Seats of one tier of a straight stand, block by block, leaving out stairways and entrances. */
	void AddTier(TArray<FSeat>& Seats, const FTransform& Stand, float Half, int32 Sections, bool bUpper, bool bEnd, bool bSouth)
	{
		const float Width = 2.f * Half / Sections;
		const int32 Rows = bUpper ? UpperRows : LowerRows;
		const int32 FirstCut = bUpper ? UpperVomitoryFirst : LowerVomitoryFirst;
		const int32 LastCut = bUpper ? UpperVomitoryLast : LowerVomitoryLast;
		const float Yaw = Stand.Rotator().Yaw + 90.f;
		for (int32 Row = 0; Row < Rows; ++Row)
		{
			const float Back = (bUpper ? UpperBack : 0.f) + Row * RowDepth + SeatBack;
			const float Z = bUpper ? UpperZ + Row * UpperRise : LowerZ + Row * LowerRise;
			const bool bCut = Row >= FirstCut && Row <= LastCut;
			for (int32 Section = 0; Section < Sections; ++Section)
			{
				// Every second stairway, starting with the first, has an entrance.
				auto Margin = [&](int32 Stairway)
				{
					if (Stairway == 0 || Stairway == Sections) return 20.f;
					return bCut && Stairway % 2 == 1 ? VomitoryHalf + 12.f : AisleHalf + 6.f;
				};
				const float From = -Half + Width * Section + Margin(Section);
				const float To = -Half + Width * (Section + 1) - Margin(Section + 1);
				const int32 Count = FMath::FloorToInt((To - From) / SeatWidth);
				for (int32 i = 0; i < Count; ++i)
				{
					const float Along = (From + To) * 0.5f + (i - (Count - 1) * 0.5f) * SeatWidth;
					Seats.Add({ Stand.TransformPosition(FVector(Along, -Back, Z)), Yaw, Row, bUpper, bEnd, bSouth });
				}
			}
		}
	}

	/** The corner's lower tier, on both sides of the floodlight tower. SX, SY: which corner. */
	void AddCorner(TArray<FSeat>& Seats, float SX, float SY)
	{
		const FVector2D Center(FrontX - CornerRadius, FrontY - CornerRadius);
		const float Tower = FMath::Atan2(TowerX - Center.X, TowerY - Center.Y);
		for (int32 Row = 0; Row < LowerRows; ++Row)
		{
			const float Radius = CornerRadius + Row * RowDepth + SeatBack;
			const float Margin = 30.f / Radius;
			const float Gap = FMath::Asin(TowerGapHalf / Radius) + Margin;
			for (int32 Part = 0; Part < 2; ++Part)
			{
				const float From = Part == 0 ? Margin : Tower + Gap;
				const float To = Part == 0 ? Tower - Gap : HALF_PI - Margin;
				const int32 Count = FMath::FloorToInt((To - From) * Radius / SeatWidth);
				for (int32 i = 0; i < Count; ++i)
				{
					const float Angle = (From + To) * 0.5f + (i - (Count - 1) * 0.5f) * SeatWidth / Radius;
					const FVector2D Out(SX * FMath::Sin(Angle), SY * FMath::Cos(Angle));
					const FVector Position(SX * Center.X + Out.X * Radius, SY * Center.Y + Out.Y * Radius, LowerZ + Row * LowerRise);
					Seats.Add({ Position, static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(-Out.Y, -Out.X))), Row, false, false, SY > 0.f });
				}
			}
		}
	}

	const FLinearColor SeatCoral(0.50f, 0.075f, 0.05f), SeatSky(0.08f, 0.27f, 0.50f), SeatNavy(0.025f, 0.04f, 0.085f);

	const TCHAR* const FanMeshes[] = { TEXT("SM_Fan_Man"), TEXT("SM_Fan_Woman"), TEXT("SM_Fan_Cap"), TEXT("SM_Fan_Scarf"), TEXT("SM_Fan_ScarfUp") };
	constexpr int32 NumFanMeshes = UE_ARRAY_COUNT(FanMeshes);
	constexpr int32 FanData = 6;

	/** Mostly dark coats, now and then something brighter. */
	FLinearColor PickClothes(FRandomStream& Rng)
	{
		static const FLinearColor Dark[] = {
			{ 0.018f, 0.018f, 0.020f }, { 0.018f, 0.028f, 0.065f }, { 0.055f, 0.058f, 0.063f }, { 0.075f, 0.078f, 0.045f }, { 0.13f, 0.022f, 0.032f }, { 0.05f, 0.09f, 0.16f }
		};
		static const FLinearColor Light[] = {
			{ 0.50f, 0.49f, 0.46f }, { 0.20f, 0.21f, 0.22f }, { 0.38f, 0.27f, 0.07f }, { 0.06f, 0.12f, 0.055f }, { 0.36f, 0.16f, 0.18f }, { 0.30f, 0.12f, 0.05f }, { 0.08f, 0.06f, 0.12f }, { 0.30f, 0.24f, 0.17f }, { 0.27f, 0.18f, 0.05f }, { 0.045f, 0.10f, 0.09f }, { 0.24f, 0.035f, 0.03f }, { 0.17f, 0.12f, 0.14f }, { 0.11f, 0.17f, 0.25f }
		};
		const FLinearColor Pick = Rng.FRand() < 0.6f ? Dark[Rng.RandHelper(UE_ARRAY_COUNT(Dark))] : Light[Rng.RandHelper(UE_ARRAY_COUNT(Light))];
		return Pick * Rng.FRandRange(0.75f, 1.25f);
	}
}

void AStadiumBuilder::BuildSeatsAndCrowd()
{
	TArray<FSeat> Seats;
	for (const bool bUpper : { false, true })
	{
		AddTier(Seats, FTransform(FRotator::ZeroRotator, FVector(0.f, -FrontY, 0.f)), FrontX - CornerRadius, SectionsLong, bUpper, false, false);
		AddTier(Seats, FTransform(FRotator(0.f, 180.f, 0.f), FVector(0.f, FrontY, 0.f)), FrontX - CornerRadius, SectionsLong, bUpper, false, true);
		AddTier(Seats, FTransform(FRotator(0.f, 90.f, 0.f), FVector(FrontX, 0.f, 0.f)), FrontY - CornerRadius, SectionsShort, bUpper, true, false);
		AddTier(Seats, FTransform(FRotator(0.f, -90.f, 0.f), FVector(-FrontX, 0.f, 0.f)), FrontY - CornerRadius, SectionsShort, bUpper, true, false);
	}
	for (const float SX : { -1.f, 1.f })
	{
		for (const float SY : { -1.f, 1.f })
		{
			AddCorner(Seats, SX, SY);
		}
	}

	// Coral's supporters fill the west end and sky's the east; along the touchlines they thin out towards halfway.
	FRandomStream Rng(RandomSeed);
	TArray<FTransform> SeatPlaces[2], Fans[2][NumFanMeshes], Flags;
	TArray<float> SeatColors[2], FanLooks[2][NumFanMeshes], FlagColors;
	for (const FSeat& Seat : Seats)
	{
		const int32 Group = Seat.bSouth ? 1 : 0;
		const float West = -Seat.Position.X / FrontX;	// 1 behind coral's goal, -1 behind sky's
		SeatPlaces[Group].Emplace(FRotator(0.f, Seat.Yaw, 0.f), Seat.Position);
		const FLinearColor SeatColor = FMath::Abs(West) > 0.83f ? (West > 0.f ? SeatCoral : SeatSky) : SeatNavy;
		SeatColors[Group].Append({ SeatColor.R, SeatColor.G, SeatColor.B });
		if (!bPopulateCrowd) continue;

		// Friends sit together, so gaps come in clusters, and more of them high up.
		const float Clump = FMath::PerlinNoise2D(FVector2D(Seat.Position.X + Seat.Position.Y * 0.7f, Seat.Position.Z * 3.f) * 0.0021f);
		const float Empty = (Seat.bEnd ? 0.03f : 0.07f) + (Seat.bUpper ? 0.05f + 0.012f * Seat.Row : 0.f) + FMath::Max(0.f, Clump - 0.15f) * 0.9f;
		if (Rng.FRand() < Empty) continue;

		const float Loyal = Seat.bEnd ? 0.82f : FMath::Clamp(FMath::Abs(West) * 0.75f, 0.12f, 0.6f);
		const float Side = Rng.FRand() < (Seat.bEnd ? 1.f : 0.86f) ? West : -West;
		const float Team = Rng.FRand() > Loyal ? 0.f : (Side > 0.f ? 1.f : 2.f);
		const bool bSingingEnd = Seat.bEnd && !Seat.bUpper;
		float Fervour = bSingingEnd ? Rng.FRandRange(0.6f, 1.f) : Rng.FRandRange(0.f, Seat.bEnd ? 0.9f : 0.82f);

		int32 Mesh = Rng.FRand() < 0.42f ? 1 : (Rng.FRand() < 0.28f ? 2 : 0);
		if (Team > 0.f && Rng.FRand() < 0.4f) Mesh = 3;
		if (Team > 0.f && Rng.FRand() < (bSingingEnd ? 0.05f : 0.004f))
		{
			Mesh = 4;
			Fervour = 2.f;
		}
		const float Scale = Rng.FRand() < 0.06f ? Rng.FRandRange(0.72f, 0.85f) : Rng.FRandRange(0.92f, 1.05f) * (Mesh == 1 ? 0.95f : 1.f);
		const FVector Shuffle = FRotator(0.f, Seat.Yaw, 0.f).RotateVector(FVector(Rng.FRandRange(-3.f, 5.f), Rng.FRandRange(-5.f, 5.f), 0.f));
		Fans[Group][Mesh].Emplace(FRotator(0.f, Seat.Yaw + Rng.FRandRange(-15.f, 15.f), 0.f), Seat.Position + Shuffle, FVector(Scale));
		const FLinearColor Clothes = PickClothes(Rng);
		FanLooks[Group][Mesh].Append({ Clothes.R, Clothes.G, Clothes.B, Team, Fervour, Rng.FRand() });

		if (bSingingEnd && Seat.Row > 2 && Rng.FRand() < 0.012f)
		{
			Flags.Emplace(FRotator(0.f, Seat.Yaw, 0.f), Seat.Position + FVector(0.f, 0.f, 75.f), FVector(Rng.FRandRange(0.8f, 1.15f)));
			const FLinearColor Cloth = West > 0.f ? FLinearColor(0.62f, 0.075f, 0.045f) : FLinearColor(0.10f, 0.36f, 0.66f);
			FlagColors.Append({ Cloth.R, Cloth.G, Cloth.B });
		}
	}

	int32 People = 0;
	for (int32 Group = 0; Group < 2; ++Group)
	{
		AddStandInstances(TEXT("SM_Seat"), SeatPlaces[Group], SeatColors[Group], 3, Group == 1);
		for (int32 Mesh = 0; Mesh < NumFanMeshes; ++Mesh)
		{
			People += Fans[Group][Mesh].Num();
			UInstancedStaticMeshComponent* Comp = AddStandInstances(FanMeshes[Mesh], Fans[Group][Mesh], FanLooks[Group][Mesh], FanData, Group == 1);
			if (!Comp) continue;
			if (!CrowdMaterial) CrowdMaterial = UMaterialInstanceDynamic::Create(Comp->GetMaterial(0), this);
			Comp->SetMaterial(0, CrowdMaterial);
		}
	}
	AddStandInstances(TEXT("SM_Flag"), Flags, FlagColors, 3, false);

	// Painted sheets over the front of the upper tier at both ends.
	TArray<FTransform> Banners;
	TArray<float> BannerRows;
	for (const float Side : { -1.f, 1.f })
	{
		for (int32 i = -2; i <= 2; ++i)
		{
			Banners.Emplace(FRotator(0.f, Side * 90.f, 0.f), FVector(Side * (FrontX + UpperBack - 22.f), i * 1380.f + 300.f, UpperZ - 122.f));
			BannerRows.Add(Side < 0.f ? 6.f : 7.f);
		}
	}
	AddStandInstances(TEXT("SM_Banner"), Banners, BannerRows, 1, false);
	SeatBenches();
	UE_LOG(LogTemp, Log, TEXT("Stadium: %d seats, %d people"), Seats.Num(), People);

	if (ATouchlineGameMode* Match = GetWorld()->GetAuthGameMode<ATouchlineGameMode>())
	{
		Match->OnMatchEvent.AddUniqueDynamic(this, &AStadiumBuilder::HandleMatchEvent);
	}
}

void AStadiumBuilder::SeatBenches()
{
	// Substitutes and staff in tracksuits, and a manager on his feet at the edge of his technical area.
	const FLinearColor Tracksuits[] = { { 0.16f, 0.02f, 0.016f }, { 0.02f, 0.05f, 0.13f } };
	const FLinearColor Coat(0.02f, 0.021f, 0.026f);
	FRandomStream Rng(RandomSeed + 1);
	TArray<FTransform> Bench, Managers;
	TArray<float> BenchLooks, ManagerLooks;
	auto Add = [&Rng](TArray<FTransform>& Places, TArray<float>& Looks, const FVector& At, const FLinearColor& Clothes, float Fervour)
	{
		Places.Emplace(FRotator(0.f, 90.f + Rng.FRandRange(-12.f, 12.f), 0.f), At, FVector(Rng.FRandRange(0.97f, 1.04f)));
		Looks.Append({ Clothes.R, Clothes.G, Clothes.B, 0.f, Fervour, Rng.FRand() });
	};
	for (int32 Team = 0; Team < 2; ++Team)
	{
		for (int32 i = 0; i < DugoutSeats; ++i)
		{
			if (i != 4) Add(Bench, BenchLooks, DugoutSeat(Team, i), Tracksuits[Team] * Rng.FRandRange(0.8f, 1.2f), Rng.FRandRange(0.2f, 0.7f));
		}
		Add(Managers, ManagerLooks, FVector(DugoutX(Team) + (Team == 0 ? 170.f : -220.f), DugoutY + 190.f, 0.f), Coat, 1.4f);
	}
	UInstancedStaticMeshComponent* Seated = AddStandInstances(TEXT("SM_Fan_Man"), Bench, BenchLooks, FanData, false);
	UInstancedStaticMeshComponent* Standing = AddStandInstances(TEXT("SM_Fan_Man"), Managers, ManagerLooks, FanData, false);
	if (!Seated || !Standing) return;
	Seated->SetMaterial(0, CrowdMaterial);
	Standing->SetMaterial(0, CrowdMaterial);
	Standing->SetCastShadow(true);
}

void AStadiumBuilder::HandleMatchEvent(FName EventName, FString DetailText)
{
	const ATouchlineGameMode* Match = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	const AFootballBall* Ball = Match ? Match->GetBall() : nullptr;
	if (!Ball) return;

	const int32 Attackers = TouchlinePitch::TeamIndex(Ball->LastTouchTeam);
	if (EventName == TEXT("Goal"))
	{
		const int32 Scorers = Match->CoralScore > LastScore[0] ? 0 : 1;
		Cheer[Scorers] = 7.f;
		Cheer[1 - Scorers] = 0.f;
		Gasp[0] = Gasp[1] = 0.f;
	}
	else if (EventName == TEXT("Kick") && DetailText == TEXT("Shot"))
	{
		Gasp[Attackers] = 2.2f;
	}
	else if (EventName == TEXT("Whistle") && DetailText == TEXT("Kickoff"))
	{
		Gasp[0] = Gasp[1] = 1.5f;
	}
	LastScore[0] = Match->CoralScore;
	LastScore[1] = Match->SkyScore;
}

void AStadiumBuilder::UpdateCrowdMood(float DeltaTime)
{
	const ATouchlineGameMode* Match = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	const AFootballBall* Ball = Match ? Match->GetBall() : nullptr;
	if (!Ball || !CrowdMaterial) return;

	// The nearer the ball is to the goal being attacked, the higher the tension.
	const FVector BallAt = Ball->GetActorLocation();
	const float ToGoal = FVector2D(BallAt.X - TouchlinePitch::AttackGoalX(Ball->LastTouchTeam), BallAt.Y).Size();
	Tension = FMath::FInterpTo(Tension, FMath::Clamp((3600.f - ToGoal) / 2600.f, 0.f, 1.f), DeltaTime, 1.5f);

	for (int32 Team = 0; Team < 2; ++Team)
	{
		const bool bAttacking = TouchlinePitch::TeamIndex(Ball->LastTouchTeam) == Team;
		float Target = 0.2f + Tension * (bAttacking ? 0.3f : 0.12f);
		if (Gasp[Team] > 0.f) Target = 0.6f;
		if (Cheer[Team] > 0.f) Target = 1.f;
		else if (Cheer[1 - Team] > 0.f) Target = 0.f;
		// Up in half a second, back down over several.
		Mood[Team] = FMath::FInterpTo(Mood[Team], Target, DeltaTime, Target > Mood[Team] ? 5.f : 0.9f);
		Cheer[Team] -= DeltaTime;
		Gasp[Team] -= DeltaTime;
	}
	const float Songs = 0.5f + 0.5f * FMath::Sin(GetWorld()->GetTimeSeconds() * 0.13f);
	CrowdMaterial->SetVectorParameterValue(TEXT("Mood"), FLinearColor(Mood[0], Mood[1], Songs, Tension));
	CrowdMaterial->SetVectorParameterValue(TEXT("Ball"), FLinearColor(BallAt));
}
