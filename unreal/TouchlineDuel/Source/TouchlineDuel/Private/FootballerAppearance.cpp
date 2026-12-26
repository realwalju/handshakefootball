// Body, kit and colours.
#include "FootballerCharacter.h"
#include "MatchReferee.h"
#include "AthleteVisualComponent.h"
#include "FootballBall.h"
#include "MotionLibrary.h"
#include "TouchlineAnimInstance.h"
#include "TouchlineGameMode.h"
#include "AnimationRuntime.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"

namespace
{
	/** Colours of one team's outfield or goalkeeper kit. Names match the parameters of M_Kit. */
	struct FKitLook
	{
		FLinearColor Shirt, Pattern, Sleeve, Trim, PrintColor, Badge, Shorts, ShortsTrim, Sock, SockTrim, Glove, GloveTrim;
		float Style;	// 0 stripes, 1 bars that fade upwards, 2 slashes
	};

	const FKitLook& KitLookFor(ETouchlineTeam Team, bool bKeeper)
	{
		static const FLinearColor White(0.74f, 0.74f, 0.72f), Coral(0.62f, 0.05f, 0.035f), DeepCoral(0.46f, 0.03f, 0.025f), Wine(0.16f, 0.008f, 0.012f);
		static const FLinearColor Sky(0.15f, 0.42f, 0.74f), PaleSky(0.34f, 0.60f, 0.80f), Navy(0.022f, 0.044f, 0.125f);
		static const FLinearColor Amber(0.80f, 0.50f, 0.02f), DeepAmber(0.70f, 0.36f, 0.01f), Charcoal(0.035f, 0.035f, 0.040f);
		static const FLinearColor Violet(0.25f, 0.045f, 0.46f), DeepViolet(0.15f, 0.02f, 0.32f), Lime(0.50f, 0.74f, 0.05f);
		static const FKitLook Looks[2][2] =
		{
			{ { Coral, DeepCoral, Coral, White, White, Wine, White, Coral, Coral, White, White, Coral, 0.f },
			  { Amber, DeepAmber, Charcoal, Charcoal, Charcoal, White, Charcoal, Amber, Amber, Charcoal, White, Amber, 2.f } },
			{ { Sky, PaleSky, Sky, Navy, Navy, White, Navy, Sky, Sky, Navy, White, Navy, 1.f },
			  { Violet, DeepViolet, Violet, Lime, White, DeepViolet, DeepViolet, Lime, Violet, Lime, Lime, Charcoal, 2.f } }
		};
		return Looks[Team == ETouchlineTeam::Sky ? 1 : 0][bKeeper ? 1 : 0];
	}

	/** Spells the surname on the back: a cell of the glyph sheet per letter, and the letters' edges in cm from the middle. */
	void PrintName(UMaterialInstanceDynamic& Kit, const FString& Surname)
	{
		constexpr int32 MaxLetters = 11, BlankCell = 63;
		constexpr float LetterCm = 3.7f, GapCm = 0.7f, WidestCm = 30.f;
		float Cells[12], Edges[12];
		for (int32 i = 0; i < 12; ++i) { Cells[i] = BlankCell; Edges[i] = 99.f; }

		float Width = 0.f;
		int32 Count = 0;
		for (const TCHAR Raw : Surname)
		{
			const TCHAR Letter = FChar::ToUpper(Raw);
			if (Letter < 'A' || Letter > 'Z' || Count == MaxLetters) continue;
			Cells[Count] = Letter - 'A';
			Edges[Count++] = Width;
			Width += GapCm + LetterCm * (Letter == 'I' ? 0.42f : Letter == 'M' ? 1.22f : Letter == 'W' ? 1.28f : 1.f);	// as in Tools/players/layout.py
		}
		Edges[Count] = Width;
		const float Squeeze = FMath::Min(1.f, WidestCm / FMath::Max(Width, 1.f));
		for (int32 i = 0; i <= Count; ++i) Edges[i] = (Edges[i] - Width * 0.5f) * Squeeze;

		static const FName Names[] = { TEXT("Name0"), TEXT("Name1"), TEXT("Name2") }, Sides[] = { TEXT("Edge0"), TEXT("Edge1"), TEXT("Edge2") };
		for (int32 i = 0; i < 3; ++i)
		{
			Kit.SetVectorParameterValue(Names[i], FLinearColor(Cells[i * 4], Cells[i * 4 + 1], Cells[i * 4 + 2], Cells[i * 4 + 3]));
			Kit.SetVectorParameterValue(Sides[i], FLinearColor(Edges[i * 4], Edges[i * 4 + 1], Edges[i * 4 + 2], Edges[i * 4 + 3]));
		}
		Kit.SetScalarParameterValue(TEXT("Squeeze"), Squeeze);
	}

	/** Height and build of each player. The models are 171 cm tall, the players 173 to 192 cm. */
	FVector BodyScale(int32 PlayerId)
	{
		static const FVector2f Sizes[] = {	// height in cm, width against the average for that height
			{ 191, 1.05f }, { 181, 1.02f }, { 187, 1.00f }, { 188, 1.05f }, { 177, 0.98f }, { 184, 1.00f }, { 181, 0.97f }, { 174, 0.97f }, { 179, 1.03f }, { 175, 0.98f }, { 185, 1.04f },
			{ 192, 1.03f }, { 179, 0.99f }, { 186, 1.00f }, { 184, 1.06f }, { 177, 1.01f }, { 188, 1.02f }, { 181, 0.97f }, { 177, 1.00f }, { 173, 0.97f }, { 183, 1.03f }, { 176, 0.98f } };
		const FVector2f Size = Sizes[PlayerId % UE_ARRAY_COUNT(Sizes)];
		const float Tall = Size.X / 171.f, Wide = FMath::Lerp(Tall, 181.f / 171.f, 0.4f) * Size.Y;
		return FVector(Wide, Wide, Tall);
	}

	void PaintKit(UMaterialInstanceDynamic& Kit, const FKitLook& Look, int32 ModelId, const FPlayerAttributes* Identity, bool bCoral)
	{
		const TPair<const TCHAR*, FLinearColor> Colors[] = {
			{ TEXT("Shirt"), Look.Shirt }, { TEXT("Pattern"), Look.Pattern }, { TEXT("Sleeve"), Look.Sleeve }, { TEXT("Trim"), Look.Trim },
			{ TEXT("PrintColor"), Look.PrintColor }, { TEXT("Badge"), Look.Badge }, { TEXT("Shorts"), Look.Shorts }, { TEXT("ShortsTrim"), Look.ShortsTrim },
			{ TEXT("Sock"), Look.Sock }, { TEXT("SockTrim"), Look.SockTrim }, { TEXT("Glove"), Look.Glove }, { TEXT("GloveTrim"), Look.GloveTrim } };
		for (const auto& Color : Colors) Kit.SetVectorParameterValue(Color.Key, Color.Value);
		Kit.SetScalarParameterValue(TEXT("Style"), Look.Style);
		Kit.SetScalarParameterValue(TEXT("Crest"), !Identity ? 62.f : bCoral ? 40.f : 42.f);
		Kit.SetScalarParameterValue(TEXT("Number"), Identity ? Identity->SquadNumber : -1);
		PrintName(Kit, Identity ? Identity->Surname.ToString() : FString());

		static const FLinearColor Boots[][2] = {	// upper, laces and flash
			{ { 0.72f, 0.72f, 0.70f }, { 0.02f, 0.02f, 0.02f } }, { { 0.018f, 0.018f, 0.02f }, { 0.72f, 0.72f, 0.70f } }, { { 0.60f, 0.78f, 0.02f }, { 0.02f, 0.02f, 0.02f } },
			{ { 0.80f, 0.16f, 0.01f }, { 0.72f, 0.72f, 0.70f } }, { { 0.02f, 0.45f, 0.62f }, { 0.60f, 0.78f, 0.02f } }, { { 0.75f, 0.06f, 0.25f }, { 0.02f, 0.02f, 0.02f } },
			{ { 0.018f, 0.018f, 0.02f }, { 0.75f, 0.35f, 0.02f } } };
		const FLinearColor* Boot = Boots[(ModelId * 5 + ModelId / 7) % UE_ARRAY_COUNT(Boots)];
		Kit.SetVectorParameterValue(TEXT("Boot"), Boot[0]);
		Kit.SetVectorParameterValue(TEXT("BootTrim"), Boot[1]);
	}

	USkeletalMesh* LoadModel(const FString& Path)
	{
		return FPackageName::DoesPackageExist(Path) ? LoadObject<USkeletalMesh>(nullptr, *Path) : nullptr;
	}

	void FitBody(USkeletalMeshComponent& Mesh, UAthleteVisualComponent& Simple, int32 PlayerId)
	{
		// The footballer made by Tools/make_players.py if there is one, else the bare mannequin. Neither can move without the
		// motion library: then, and without any model, a figure of simple shapes plays.
		const bool bCanMove = UMotionLibrary::Get() != nullptr;
		USkeletalMesh* Model = bCanMove ? LoadModel(FString::Printf(TEXT("/Game/Characters/Players/SKM_Player_%02d"), PlayerId)) : nullptr;
		const bool bFootballer = Model != nullptr;
		if (!Model && bCanMove) Model = LoadModel(TEXT("/Game/Characters/UEFN_Mannequin/Meshes/SKM_UEFN_Mannequin"));
		if (!Model)
		{
			Simple.Build();
			return;
		}

		Mesh.SetSkeletalMeshAsset(Model);
		Mesh.SetRelativeLocationAndRotation(FVector(0.f, 0.f, -90.f), FRotator(0.f, -90.f, 0.f));
		if (bFootballer)
		{
			Mesh.SetRelativeScale3D(BodyScale(PlayerId));
			// Share of the screen's height below which the next simpler model takes over. The engine's own guess shows them far too near.
			static const float ScreenSizes[] = { 1.f, 0.24f, 0.045f, 0.02f };
			for (int32 Lod = 0; Lod < FMath::Min<int32>(Model->GetLODNum(), UE_ARRAY_COUNT(ScreenSizes)); ++Lod) Model->GetLODInfo(Lod)->ScreenSize = ScreenSizes[Lod];
		}
		Mesh.SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh.VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
		if (UMaterialInterface* Tint = bFootballer ? nullptr : LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Characters/UEFN_Mannequin/Materials/MI_UEFN_Mannequin_CMC.MI_UEFN_Mannequin_CMC")))
		{
			for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
			{
				Mesh.SetMaterial(Slot, Tint);
			}
		}
		Mesh.SetAnimInstanceClass(UTouchlineAnimInstance::StaticClass());
	}

	void DressBody(USkeletalMeshComponent& Mesh, UAthleteVisualComponent& Simple, int32 PlayerId,
		const FKitLook& Look, const FPlayerAttributes* Identity, bool bCoral)
	{
		if (!Mesh.GetSkeletalMeshAsset())
		{
			static const FLinearColor Skins[] = { {0.72f,0.48f,0.33f}, {0.48f,0.28f,0.16f}, {0.22f,0.11f,0.06f}, {0.60f,0.38f,0.24f} };
			static const FLinearColor Hairs[] = { {0.02f,0.015f,0.01f}, {0.12f,0.06f,0.02f}, {0.55f,0.38f,0.12f} };
			Simple.SetKit(Look.Shirt, Look.Shorts, Skins[PlayerId % 4], Hairs[(PlayerId / 2) % 3], Identity ? Identity->SquadNumber : 0, Identity && Identity->Role == EPlayerRole::GK);
		}

		const int32 KitSlot = Mesh.GetMaterialIndex(TEXT("Kit"));
		for (int32 Slot = 0; Slot < Mesh.GetNumMaterials(); ++Slot)
		{
			UMaterialInstanceDynamic* Material = Mesh.CreateDynamicMaterialInstance(Slot);
			if (!Material) continue;
			if (Slot == KitSlot)
			{
				PaintKit(*Material, Look, PlayerId, Identity, bCoral);
			}
			else if (KitSlot == INDEX_NONE)
			{
				Material->SetVectorParameterValue(TEXT("Primary Color"), Look.Shirt);
				Material->SetVectorParameterValue(TEXT("Secondary Color"), Look.Shorts);
			}
		}
	}
}

void AMatchReferee::Dress()
{
	const FLinearColor Green(0.025f, 0.72f, 0.22f), Black(0.012f, 0.014f, 0.018f);
	const FKitLook Plain{ Green, Green, Green, Green, Green, Green, Black, Black, Black, Black, Black, Black, 0.f };
	constexpr int32 Model = 1;
	FitBody(*BodyMesh, *Figure, Model);
	DressBody(*BodyMesh, *Figure, Model, Plain, nullptr, false);
}

void AFootballerCharacter::SetupAppearance()
{
	FitBody(*GetMesh(), *AthleteVisual, PlayerId);
}

void AFootballerCharacter::RefreshTeamVisualColors()
{
	const FKitLook& Look = KitLookFor(Team, Attributes.Role == EPlayerRole::GK);
	DressBody(*GetMesh(), *AthleteVisual, PlayerId, Look, &Attributes, Team == ETouchlineTeam::Coral);

	const FLinearColor MarkerColor = Team == ETouchlineTeam::Coral ? FLinearColor(1.f, 0.27f, 0.16f) : FLinearColor(0.18f, 0.68f, 1.f);
	for (UStaticMeshComponent* Marker : { SelectionRingMesh.Get(), SelectionArrowMesh.Get() })
	{
		if (UMaterialInstanceDynamic* Material = Marker->CreateDynamicMaterialInstance(0)) Material->SetVectorParameterValue(TEXT("Color"), MarkerColor);
	}
}

void AFootballerCharacter::UpdateSweat(float DeltaTime)
{
	Sweat = FMath::Min(1.f, Sweat + (0.003f + 0.02f * (1.f - Stamina)) * DeltaTime);
	if (Sweat - ShownSweat < 0.02f) return;
	ShownSweat = Sweat;
	for (const TCHAR* Name : { TEXT("Skin"), TEXT("Kit") })
	{
		const int32 Slot = GetMesh()->GetMaterialIndex(Name);
		if (Slot == INDEX_NONE) continue;
		if (UMaterialInstanceDynamic* Material = GetMesh()->CreateDynamicMaterialInstance(Slot)) Material->SetScalarParameterValue(TEXT("Sweat"), Sweat);
	}
}

void AFootballerCharacter::UpdateLiveliness(float DeltaTime)
{
	USkeletalMeshComponent* Body = GetMesh();
	const USkeletalMesh* Model = Body->GetSkeletalMeshAsset();
	if (!Model || Body->GetPredictedLODLevel() > 1 || !Body->WasRecentlyRendered(0.2f)) return;

	Airflow = FMath::FInterpTo(Airflow, FMath::Min(1.2f, GetVelocity().Size() / TouchlinePitch::SprintSpeedCm), DeltaTime, 5.f);
	Body->SetCustomPrimitiveDataFloat(2, Airflow);
	if (Body->GetPredictedLODLevel() > 0) return;

	FVector2f Wanted = FVector2f::ZeroVector;
	const ATouchlineGameMode* Match = GetWorld()->GetAuthGameMode<ATouchlineGameMode>();
	const int32 Head = Body->GetBoneIndex(TEXT("head"));
	if (const AFootballBall* Ball = Match ? Match->GetBall() : nullptr; Ball && Head != INDEX_NONE)
	{
		// In the model's rest pose the head looks along +Y, with +X on its left.
		const FQuat Rest = FAnimationRuntime::GetComponentSpaceTransformRefPose(Model->GetRefSkeleton(), Head).GetRotation();
		const FTransform Now = Body->GetBoneTransform(Head);
		const FVector Seen = (Now.GetRotation() * Rest.Inverse()).UnrotateVector(Ball->GetActorLocation() - Now.GetLocation()).GetSafeNormal();
		if (Seen.Y > 0.2) Wanted = FVector2f(FMath::Clamp(Seen.X, -0.42, 0.42), FMath::Clamp(Seen.Z, -0.3, 0.2));
	}
	EyeTurn = FVector2f(FMath::Vector2DInterpTo(FVector2D(EyeTurn), FVector2D(Wanted), DeltaTime, 22.f));
	Body->SetCustomPrimitiveDataVector2(0, FVector2D(EyeTurn));
}
