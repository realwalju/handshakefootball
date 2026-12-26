// Floodlight masts. The light itself belongs to ATouchlineAtmosphere.
#include "StadiumBuilder.h"
#include "TouchlineAtmosphere.h"

void AStadiumBuilder::BuildFloodlights()
{
	using namespace TouchlineFloodlights;
	const FLinearColor Concrete(0.30f, 0.30f, 0.29f);
	const FLinearColor Steel(0.36f, 0.38f, 0.40f);
	const FLinearColor Housing(0.035f, 0.037f, 0.04f);
	const float BankWidth = LampColumns * LampSpacingCm + 60.f;
	const float BankHeight = LampRows * LampSpacingCm + 40.f;

	for (const float SideX : { -1.f, 1.f })
	{
		for (const float SideY : { -1.f, 1.f })
		{
			const FTransform Bank = Head(SideX, SideY);
			const FVector Foot(Bank.GetLocation().X, Bank.GetLocation().Y, 0.f);
			const FVector Back = Bank.GetUnitAxis(EAxis::X) * -1.f;
			auto At = [&Bank](float X, float Y, float Z) { return Bank.TransformPosition(FVector(X, Y, Z)); };

			AddCylinderInstance(TEXT("TowerBase"), Concrete, Foot + FVector(0.f, 0.f, 60.f), 190.f, 120.f, FRotator::ZeroRotator, true, false);
			// A mast that narrows towards the top, standing just behind the bank it carries.
			const FVector Mast = Foot + FVector(Back.X, Back.Y, 0.f) * 130.f;
			AddCylinderInstance(TEXT("TowerMast"), Steel, Mast + FVector(0.f, 0.f, HeadZ * 0.2f), 78.f, HeadZ * 0.4f, FRotator::ZeroRotator, true, false);
			AddCylinderInstance(TEXT("TowerMast"), Steel, Mast + FVector(0.f, 0.f, HeadZ * 0.55f), 62.f, HeadZ * 0.3f, FRotator::ZeroRotator, true, false);
			AddCylinderInstance(TEXT("TowerMast"), Steel, Mast + FVector(0.f, 0.f, HeadZ * 0.85f), 47.f, HeadZ * 0.3f, FRotator::ZeroRotator, true, false);

			// Rows of lamps on horizontal rails, with a deep housing behind every lamp.
			const FRotator Tilt = Bank.Rotator();
			for (int32 Row = 0; Row < LampRows; ++Row)
			{
				const float Z = (Row - 0.5f * (LampRows - 1)) * LampSpacingCm;
				AddBoxInstance(TEXT("TowerRail"), Steel, At(-28.f, 0.f, Z - 48.f), FVector(16.f, BankWidth, 10.f), Tilt, true, false);
				for (int32 Column = 0; Column < LampColumns; ++Column)
				{
					const float Y = (Column - 0.5f * (LampColumns - 1)) * LampSpacingCm;
					AddCylinderInstance(TEXT("TowerHousing"), Housing, At(22.f, Y, Z), 47.f, 76.f, (Tilt.Quaternion() * FRotator(90.f, 0.f, 0.f).Quaternion()).Rotator(), true, false);
				}
			}
			for (const float Y : { -0.42f, -0.14f, 0.14f, 0.42f })
			{
				AddBoxInstance(TEXT("TowerRail"), Steel, At(-44.f, Y * BankWidth, 0.f), FVector(16.f, 16.f, BankHeight), Tilt, true, false);
			}
		}
	}
}
