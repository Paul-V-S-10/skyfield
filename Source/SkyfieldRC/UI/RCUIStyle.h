// Skyfield RC - the retro-glass look shared by the menus and the HUD: a neon palette on
// deep-blue frosted glass, fonts, a built-in 5x7 pixel font (arcade lettering) and small
// drawing helpers for custom-painted Slate widgets.
#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Layout/Geometry.h"
#include "Rendering/RenderingCommon.h"

class FSlateWindowElementList;
struct FSlateBrush;

namespace RCUI
{
/** sRGB 0xRRGGBB -> linear colour. */
FLinearColor Hex(uint32 Rgb, float Alpha = 1.f);
inline FLinearColor Fade(const FLinearColor& C, float A) { return FLinearColor(C.R, C.G, C.B, C.A * A); }

// ---- palette
extern const FLinearColor Cyan;    ///< main neon
extern const FLinearColor Magenta; ///< second neon (shadows, accents)
extern const FLinearColor Amber;   ///< values
extern const FLinearColor Lime;    ///< done / good
extern const FLinearColor Red;     ///< crash / danger
extern const FLinearColor Ink;     ///< main text
extern const FLinearColor Dim;     ///< secondary text
extern const FLinearColor Faint;   ///< hints
extern const FLinearColor Deep;    ///< glass tint

/** Engine font (Roboto): "Regular", "Bold", "Light", "Italic"...; size in Slate units. */
FSlateFontInfo Font(const ANSICHAR* Typeface, int32 Size, int32 LetterSpacing = 0);
FVector2f Measure(const FString& Text, const FSlateFontInfo& Font);
/** Word-wraps Text to MaxWidth; MaxLines > 0 cuts it with an ellipsis. */
TArray<FString> Wrap(const FString& Text, const FSlateFontInfo& Font, float MaxWidth, int32 MaxLines = 0);

/** Arcade lettering with the built-in 5x7 pixel font. */
struct FPixelStyle
{
	float Dot = 3.f;                                      ///< size of one font pixel
	FLinearColor Color = FLinearColor::White;             ///< top row
	FLinearColor Bottom = FLinearColor::Transparent;      ///< bottom row (vertical gradient), A = 0: Color
	float Gap = 0.f;                                      ///< LED look: gap between dots, fraction of a dot
	float Spacing = 1.f;                                  ///< between letters, dots
	FLinearColor Shadow = FLinearColor::Transparent;      ///< offset copy behind (RGB split / drop shadow)
	FVector2f ShadowOffset = FVector2f(0.6f, 0.6f);       ///< dots
	FLinearColor Glow = FLinearColor::Transparent;        ///< soft halo
	float Jitter = 0.f;                                   ///< glitch: rows shift sideways up to this many dots
	int32 Seed = 0;
};
FPixelStyle Pix(float Dot, const FLinearColor& Color);
FVector2f PixelSize(const FString& Text, float Dot, float Spacing = 1.f);
/** Width of FPainter::KeyCap for this key. */
float KeyCapWidth(const FString& Key, float Height = 26.f);

/** Draws into one widget's element list; positions are local to the widget (plus Offset).
 *  L is a layer offset: higher layers draw on top. */
struct FPainter
{
	FPainter(FSlateWindowElementList& InOut, const FGeometry& InGeo, int32 InLayer, float InOpacity);

	FSlateWindowElementList& Out;
	const FGeometry& Geo;
	int32 Layer;
	float Opacity;
	FVector2f Offset = FVector2f::ZeroVector;
	/** Highest layer used so far (the widget's OnPaint result). */
	int32 End() const { return Layer + *MaxL; }
	/** Size of one screen pixel in local units (for crisp 1 px lines). */
	float Px() const;

	void Box(int32 L, FVector2f Pos, FVector2f Size, const FLinearColor& C) const;
	void Rounded(int32 L, FVector2f Pos, FVector2f Size, float Radius, const FLinearColor& Fill,
	             const FLinearColor& Outline = FLinearColor::Transparent, float OutlineWidth = 0.f) const;
	/** Top -> bottom. */
	void VGradient(int32 L, FVector2f Pos, FVector2f Size, const FLinearColor& Top, const FLinearColor& Bottom, float Radius = 0.f) const;
	/** Left -> right. */
	void HGradient(int32 L, FVector2f Pos, FVector2f Size, const FLinearColor& Left, const FLinearColor& Right, float Radius = 0.f) const;
	/** Left -> middle -> right. */
	void HGradient3(int32 L, FVector2f Pos, FVector2f Size, const FLinearColor& Edge, const FLinearColor& Middle) const;
	void Lines(int32 L, TArray<FVector2f> Points, const FLinearColor& C, float Thickness = 1.f) const;
	/** Returns the size. AlignX: 0 left, 0.5 centred, 1 right of Pos. */
	FVector2f Text(int32 L, FVector2f Pos, const FString& Str, const FSlateFontInfo& Font, const FLinearColor& C, float AlignX = 0.f) const;
	/** Text with a soft dark shadow, readable over the bright sky (uses L and L + 1). */
	FVector2f ShadowText(int32 L, FVector2f Pos, const FString& Str, const FSlateFontInfo& Font, const FLinearColor& C, float AlignX = 0.f) const;
	/** Pixel-font text (uses L .. L + 2). */
	FVector2f Pixel(int32 L, FVector2f Pos, const FString& Str, const FPixelStyle& S, float AlignX = 0.f) const;
	void Image(int32 L, FVector2f Pos, FVector2f Size, const FSlateBrush* Brush, ESlateDrawEffect Effects = ESlateDrawEffect::None,
	           const FLinearColor& Tint = FLinearColor::White) const;
	/** A small key cap ("ESC", "F1"); returns its width (uses L .. L + 2). */
	float KeyCap(int32 L, FVector2f Pos, const FString& Key, float Height = 26.f, const FLinearColor& Edge = FLinearColor::Transparent) const;
	/** A retro LED meter: Count segments, Value 0..1 lit from the left, coloured From -> To. */
	void Segments(int32 L, FVector2f Pos, FVector2f Size, int32 Count, float Value, const FLinearColor& From, const FLinearColor& To) const;
	/** Centre-zero LED meter (vario, axis bars): Value -1..1. */
	void CentreSegments(int32 L, FVector2f Pos, FVector2f Size, int32 Count, float Value, const FLinearColor& Up, const FLinearColor& Down) const;
	/** Corner brackets around a rectangle (HUD frame accents). */
	void Brackets(int32 L, FVector2f Pos, FVector2f Size, float Leg, float Thickness, const FLinearColor& C, float Inset = 0.f) const;

private:
	void Use(int32 L) const { *MaxL = FMath::Max(*MaxL, L); }
	TSharedRef<int32> MaxL;
};
} // namespace RCUI
