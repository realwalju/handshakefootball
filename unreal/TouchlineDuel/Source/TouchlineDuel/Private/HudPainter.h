#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"

class UCanvas;

/** Colours of the broadcast graphics. */
namespace HudColor
{
	inline FLinearColor Hex(uint32 Rgb, float Alpha = 1.f)
	{
		FLinearColor Out = FLinearColor::FromSRGBColor(FColor((Rgb >> 16) & 255, (Rgb >> 8) & 255, Rgb & 255));
		Out.A = Alpha;
		return Out;
	}
	inline FLinearColor Fade(const FLinearColor& Colour, float Alpha)
	{
		return FLinearColor(Colour.R, Colour.G, Colour.B, Colour.A * Alpha);
	}

	inline const FLinearColor Ink = Hex(0x0A101C, 0.9f);
	inline const FLinearColor InkSolid = Hex(0x0A101C);
	inline const FLinearColor Track = Hex(0xFFFFFF, 0.14f);
	inline const FLinearColor White = Hex(0xF5F7FA);
	inline const FLinearColor Muted = Hex(0xAEB9CA);
	inline const FLinearColor Accent = Hex(0xCBF35C);
	inline const FLinearColor Coral = Hex(0xE4472F);
	inline const FLinearColor Sky = Hex(0x2C86E0);
	inline const FLinearColor Warning = Hex(0xFFB02E);
	inline const FLinearColor YellowCard = Hex(0xFFD83A);
	inline const FLinearColor RedCard = Hex(0xE3202F);
}

enum class EHudFace : uint8 { Bold, Condensed, Regular };

/**
 * Smooth-edged shapes and crisp type on the HUD canvas, in units of 1/1080 of the picture's height, so the
 * same layout holds from a small window to 4K and on wide screens.
 */
class FHudPainter
{
public:
	explicit FHudPainter(UCanvas& InCanvas);

	float Scale;
	float Width;
	float Height;
	float Left;		// edges of the area graphics keep to
	float Right;
	float Top;
	float Bottom;

	FVector2D FromPixels(const FVector2D& Pixels) const { return Pixels / Scale; }

	/** Any convex outline, clockwise. The second colour, if given, is reached at the right edge. */
	void Shape(TConstArrayView<FVector2D> Outline, const FLinearColor& Colour, const FLinearColor* RightColour = nullptr) const;

	/** Slant leans both ends to the right, by this much over the full height. */
	void Bar(float X, float Y, float W, float H, const FLinearColor& Colour, float Slant = 0.f) const;
	void Gradient(float X, float Y, float W, float H, const FLinearColor& From, const FLinearColor& To) const;
	void Rounded(float X, float Y, float W, float H, float Radius, const FLinearColor& Colour) const;
	void Disc(const FVector2D& Centre, float Radius, const FLinearColor& Colour) const;
	void Line(const FVector2D& A, const FVector2D& B, float Thickness, const FLinearColor& Colour) const;
	void Ring(const FVector2D& Centre, float Radius, float Thickness, const FLinearColor& Colour) const;

	/** Capitals are centred on Y. Align 0 starts at X, 0.5 centres on it, 1 ends there. Returns the width. */
	float Text(const FString& Value, float X, float Y, float Size, const FLinearColor& Colour, float Align = 0.f,
		EHudFace Face = EHudFace::Bold) const;
	float Measure(const FString& Value, float Size, EHudFace Face = EHudFace::Bold) const;

private:
	UCanvas& Canvas;
	FSlateFontInfo Font(float Size, EHudFace Face) const;
};
