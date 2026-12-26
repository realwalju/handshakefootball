#include "HudPainter.h"

#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "TextureResource.h"

FHudPainter::FHudPainter(UCanvas& InCanvas)
	: Scale(FMath::Min(InCanvas.ClipY / 1080.f, InCanvas.ClipX / 1440.f))
	, Width(InCanvas.ClipX / Scale)
	, Height(InCanvas.ClipY / Scale)
	, Canvas(InCanvas)
{
	// Very wide screens keep the graphics within 21:9, where the eyes are.
	const float Side = FMath::Max(56.f, (Width - Height * 21.f / 9.f) * 0.5f + 56.f);
	Left = Side;
	Right = Width - Side;
	Top = 44.f;
	Bottom = Height - 44.f;
}

void FHudPainter::Shape(TConstArrayView<FVector2D> Outline, const FLinearColor& Colour, const FLinearColor* RightColour) const
{
	const int32 Num = Outline.Num();
	if (Num < 3 || (Colour.A <= 0.f && !RightColour)) return;

	double MinX = Outline[0].X, MaxX = Outline[0].X;
	for (const FVector2D& P : Outline)
	{
		MinX = FMath::Min(MinX, P.X);
		MaxX = FMath::Max(MaxX, P.X);
	}
	auto ColourAt = [&](const FVector2D& P)
	{
		return RightColour ? FMath::Lerp(Colour, *RightColour, static_cast<float>((P.X - MinX) / FMath::Max(1.0, MaxX - MinX))) : Colour;
	};

	// A rim one pixel wide fades to nothing, which is what smooths the edge.
	TArray<FVector2D, TInlineAllocator<64>> Inner, Outer;
	TArray<FLinearColor, TInlineAllocator<64>> Tint;
	for (int32 I = 0; I < Num; ++I)
	{
		const FVector2D In = (Outline[I] - Outline[(I + Num - 1) % Num]).GetSafeNormal();
		const FVector2D Out = (Outline[(I + 1) % Num] - Outline[I]).GetSafeNormal();
		const FVector2D NormalIn(In.Y, -In.X), NormalOut(Out.Y, -Out.X);
		FVector2D Miter = NormalIn + NormalOut;
		Miter *= FMath::Min(2.0, 1.0 / FMath::Max(0.1, FVector2D::DotProduct(Miter, NormalIn)));
		Inner.Add(Outline[I] * Scale - Miter * 0.5);
		Outer.Add(Outline[I] * Scale + Miter * 0.5);
		Tint.Add(ColourAt(Outline[I]));
	}

	TArray<FCanvasUVTri> Triangles;
	Triangles.Reserve(Num * 3);
	auto Add = [&Triangles](const FVector2D& A, const FLinearColor& CA, const FVector2D& B, const FLinearColor& CB, const FVector2D& C, const FLinearColor& CC)
	{
		FCanvasUVTri& T = Triangles.AddDefaulted_GetRef();
		T.V0_Pos = A; T.V1_Pos = B; T.V2_Pos = C;
		T.V0_Color = CA; T.V1_Color = CB; T.V2_Color = CC;
	};
	for (int32 I = 0; I < Num; ++I)
	{
		const int32 J = (I + 1) % Num;
		if (I > 0 && J > 0) Add(Inner[0], Tint[0], Inner[I], Tint[I], Inner[J], Tint[J]);
		const FLinearColor ClearI = HudColor::Fade(Tint[I], 0.f), ClearJ = HudColor::Fade(Tint[J], 0.f);
		Add(Inner[I], Tint[I], Outer[I], ClearI, Outer[J], ClearJ);
		Add(Inner[I], Tint[I], Outer[J], ClearJ, Inner[J], Tint[J]);
	}
	FCanvasTriangleItem Item(Triangles, GWhiteTexture);
	Item.BlendMode = SE_BLEND_Translucent;
	Canvas.DrawItem(Item);
}

void FHudPainter::Bar(float X, float Y, float W, float H, const FLinearColor& Colour, float Slant) const
{
	if (W <= 0.f) return;
	Shape({ { X + Slant, Y }, { X + W + Slant, Y }, { X + W, Y + H }, { X, Y + H } }, Colour);
}

void FHudPainter::Gradient(float X, float Y, float W, float H, const FLinearColor& From, const FLinearColor& To) const
{
	Shape({ { X, Y }, { X + W, Y }, { X + W, Y + H }, { X, Y + H } }, From, &To);
}

void FHudPainter::Rounded(float X, float Y, float W, float H, float Radius, const FLinearColor& Colour) const
{
	if (W <= 0.f) return;
	const float R = FMath::Min3(Radius, W * 0.5f, H * 0.5f);
	TArray<FVector2D, TInlineAllocator<32>> Outline;
	const FVector2D Corners[4] = { { X + W - R, Y + R }, { X + W - R, Y + H - R }, { X + R, Y + H - R }, { X + R, Y + R } };
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		for (int32 I = 0; I <= 5; ++I)
		{
			const float Angle = UE_HALF_PI * (Corner - 1 + I / 5.f);
			const FVector2D P = Corners[Corner] + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * R;
			if (Outline.IsEmpty() || !P.Equals(Outline.Last(), 0.05)) Outline.Add(P);
		}
	}
	Shape(Outline, Colour);
}

void FHudPainter::Disc(const FVector2D& Centre, float Radius, const FLinearColor& Colour) const
{
	const int32 Num = FMath::Clamp(FMath::RoundToInt(Radius * Scale * 1.5f), 10, 40);
	TArray<FVector2D, TInlineAllocator<40>> Outline;
	for (int32 I = 0; I < Num; ++I)
	{
		const float Angle = UE_TWO_PI * I / Num;
		Outline.Add(Centre + FVector2D(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius);
	}
	Shape(Outline, Colour);
}

void FHudPainter::Line(const FVector2D& A, const FVector2D& B, float Thickness, const FLinearColor& Colour) const
{
	const FVector2D Along = (B - A).GetSafeNormal();
	const FVector2D Side = FVector2D(Along.Y, -Along.X) * Thickness * 0.5;
	Shape({ A + Side, B + Side, B - Side, A - Side }, Colour);
}

void FHudPainter::Ring(const FVector2D& Centre, float Radius, float Thickness, const FLinearColor& Colour) const
{
	const int32 Num = 36;
	for (int32 I = 0; I < Num; ++I)
	{
		const float A = UE_TWO_PI * I / Num, B = UE_TWO_PI * (I + 1) / Num;
		Line(Centre + FVector2D(FMath::Cos(A), FMath::Sin(A)) * Radius, Centre + FVector2D(FMath::Cos(B), FMath::Sin(B)) * Radius, Thickness, Colour);
	}
}

FSlateFontInfo FHudPainter::Font(float Size, EHudFace Face) const
{
	const TCHAR* Name = Face == EHudFace::Condensed ? TEXT("BoldCondensed") : Face == EHudFace::Regular ? TEXT("Regular") : TEXT("Bold");
	return FCoreStyle::GetDefaultFontStyle(Name, FMath::Max(1.f, Size * Scale * 0.75f)); // pixels to points
}

float FHudPainter::Measure(const FString& Value, float Size, EHudFace Face) const
{
	return FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Value, Font(Size, Face)).X / Scale;
}

float FHudPainter::Text(const FString& Value, float X, float Y, float Size, const FLinearColor& Colour, float Align, EHudFace Face) const
{
	if (Value.IsEmpty()) return 0.f;
	const FSlateFontInfo Info = Font(Size, Face);
	const TSharedRef<FSlateFontMeasure> Service = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const float W = Service->Measure(Value, Info).X;
	const float Ascent = Service->GetMaxCharacterHeight(Info) + Service->GetBaseline(Info);
	const float Capital = 0.711f * Size * Scale; // Roboto's
	const FVector2D At(FMath::RoundToFloat(X * Scale - W * Align), FMath::RoundToFloat(Y * Scale + Capital * 0.5f - Ascent));
	FCanvasTextItem Item(At, FText::AsCultureInvariant(Value), Info, Colour);
	Item.Font = UEngine::GetLargeFont(); // only says that glyphs are drawn as needed; the face is the one above
	Canvas.DrawItem(Item);
	return W / Scale;
}
