#include "UI/RCUIStyle.h"

#include "Brushes/SlateColorBrush.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"

namespace RCUI
{
FLinearColor Hex(uint32 Rgb, float Alpha)
{
	FLinearColor C = FLinearColor::FromSRGBColor(FColor((Rgb >> 16) & 0xFF, (Rgb >> 8) & 0xFF, Rgb & 0xFF));
	C.A = Alpha;
	return C;
}

const FLinearColor Cyan = Hex(0x3CF0FF);
const FLinearColor Magenta = Hex(0xFF3FB4);
const FLinearColor Amber = Hex(0xFFC447);
const FLinearColor Lime = Hex(0x8DFF7C);
const FLinearColor Red = Hex(0xFF4D62);
const FLinearColor Ink = Hex(0xEEF3FF);
const FLinearColor Dim = Hex(0x9AA9D1);
const FLinearColor Faint = Hex(0x66729A);
const FLinearColor Deep = Hex(0x070B22);

FSlateFontInfo Font(const ANSICHAR* Typeface, int32 Size, int32 LetterSpacing)
{
	FSlateFontInfo F = FCoreStyle::GetDefaultFontStyle(FName(Typeface), Size);
	F.LetterSpacing = LetterSpacing;
	return F;
}

FVector2f Measure(const FString& Text, const FSlateFontInfo& Font)
{
	if (!FSlateApplication::IsInitialized() || Text.IsEmpty()) return FVector2f::ZeroVector;
	const TSharedRef<FSlateFontMeasure> M = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FVector2D S = M->Measure(Text, Font, 1.f);
	return FVector2f(static_cast<float>(S.X), static_cast<float>(S.Y));
}

TArray<FString> Wrap(const FString& Text, const FSlateFontInfo& Font, float MaxWidth, int32 MaxLines)
{
	TArray<FString> Words, Lines;
	Text.ParseIntoArrayWS(Words);
	FString Cur;
	for (const FString& W : Words)
	{
		const FString Try = Cur.IsEmpty() ? W : Cur + TEXT(" ") + W;
		if (!Cur.IsEmpty() && Measure(Try, Font).X > MaxWidth)
		{
			Lines.Add(Cur);
			Cur = W;
		}
		else Cur = Try;
	}
	if (!Cur.IsEmpty()) Lines.Add(Cur);
	if (MaxLines > 0 && Lines.Num() > MaxLines)
	{
		Lines.SetNum(MaxLines);
		FString& Last = Lines.Last();
		while (Last.Len() > 1 && Measure(Last + TEXT("…"), Font).X > MaxWidth) Last.LeftChopInline(1);
		Last = Last.TrimEnd() + TEXT("…");
	}
	return Lines;
}

// ------------------------------------------------------------------ pixel font

namespace
{
/** 5 x 7 glyphs, rows top to bottom, '#' = lit. */
struct FGlyphDef
{
	uint32 Ch;
	const char* Rows;
};

const FGlyphDef GGlyphDefs[] = {
	{' ', ".....|.....|.....|.....|.....|.....|....."},
	{'A', ".###.|#...#|#...#|#####|#...#|#...#|#...#"},
	{'B', "####.|#...#|#...#|####.|#...#|#...#|####."},
	{'C', ".###.|#...#|#....|#....|#....|#...#|.###."},
	{'D', "####.|#...#|#...#|#...#|#...#|#...#|####."},
	{'E', "#####|#....|#....|####.|#....|#....|#####"},
	{'F', "#####|#....|#....|####.|#....|#....|#...."},
	{'G', ".###.|#...#|#....|#.###|#...#|#...#|.####"},
	{'H', "#...#|#...#|#...#|#####|#...#|#...#|#...#"},
	{'I', ".###.|..#..|..#..|..#..|..#..|..#..|.###."},
	{'J', "..###|...#.|...#.|...#.|...#.|#..#.|.##.."},
	{'K', "#...#|#..#.|#.#..|##...|#.#..|#..#.|#...#"},
	{'L', "#....|#....|#....|#....|#....|#....|#####"},
	{'M', "#...#|##.##|#.#.#|#.#.#|#...#|#...#|#...#"},
	{'N', "#...#|#...#|##..#|#.#.#|#..##|#...#|#...#"},
	{'O', ".###.|#...#|#...#|#...#|#...#|#...#|.###."},
	{'P', "####.|#...#|#...#|####.|#....|#....|#...."},
	{'Q', ".###.|#...#|#...#|#...#|#.#.#|#..#.|.##.#"},
	{'R', "####.|#...#|#...#|####.|#.#..|#..#.|#...#"},
	{'S', ".####|#....|#....|.###.|....#|....#|####."},
	{'T', "#####|..#..|..#..|..#..|..#..|..#..|..#.."},
	{'U', "#...#|#...#|#...#|#...#|#...#|#...#|.###."},
	{'V', "#...#|#...#|#...#|#...#|#...#|.#.#.|..#.."},
	{'W', "#...#|#...#|#...#|#.#.#|#.#.#|#.#.#|.#.#."},
	{'X', "#...#|#...#|.#.#.|..#..|.#.#.|#...#|#...#"},
	{'Y', "#...#|#...#|.#.#.|..#..|..#..|..#..|..#.."},
	{'Z', "#####|....#|...#.|..#..|.#...|#....|#####"},
	{'0', ".###.|#...#|#..##|#.#.#|##..#|#...#|.###."},
	{'1', "..#..|.##..|..#..|..#..|..#..|..#..|.###."},
	{'2', ".###.|#...#|....#|...#.|..#..|.#...|#####"},
	{'3', "#####|...#.|..#..|...#.|....#|#...#|.###."},
	{'4', "...#.|..##.|.#.#.|#..#.|#####|...#.|...#."},
	{'5', "#####|#....|####.|....#|....#|#...#|.###."},
	{'6', "..##.|.#...|#....|####.|#...#|#...#|.###."},
	{'7', "#####|....#|...#.|..#..|.#...|.#...|.#..."},
	{'8', ".###.|#...#|#...#|.###.|#...#|#...#|.###."},
	{'9', ".###.|#...#|#...#|.####|....#|...#.|.##.."},
	{'.', ".....|.....|.....|.....|.....|##...|##..."},
	{',', ".....|.....|.....|.....|.##..|..#..|.#..."},
	{':', ".....|##...|##...|.....|##...|##...|....."},
	{';', ".....|.##..|.##..|.....|.##..|..#..|.#..."},
	{'!', "#....|#....|#....|#....|#....|.....|#...."},
	{'?', ".###.|#...#|....#|...#.|..#..|.....|..#.."},
	{'-', ".....|.....|.....|####.|.....|.....|....."},
	{'+', ".....|..#..|..#..|#####|..#..|..#..|....."},
	{'=', ".....|.....|####.|.....|####.|.....|....."},
	{'/', ".....|....#|...#.|..#..|.#...|#....|....."},
	{'(', "..#..|.#...|#....|#....|#....|.#...|..#.."},
	{')', "#....|.#...|..#..|..#..|..#..|.#...|#...."},
	{'[', "###..|#....|#....|#....|#....|#....|###.."},
	{']', "###..|..#..|..#..|..#..|..#..|..#..|###.."},
	{'%', "##...|##..#|...#.|..#..|.#...|#..##|...##"},
	{'\'', "#....|#....|.....|.....|.....|.....|....."},
	{'"', "#.#..|#.#..|.....|.....|.....|.....|....."},
	{'#', ".#.#.|.#.#.|#####|.#.#.|#####|.#.#.|.#.#."},
	{'&', ".##..|#..#.|#.#..|.#...|#.#.#|#..#.|.##.#"},
	{'*', ".....|..#..|#.#.#|.###.|#.#.#|..#..|....."},
	{'<', "...#.|..#..|.#...|#....|.#...|..#..|...#."},
	{'>', "#....|.#...|..#..|...#.|..#..|.#...|#...."},
	{'_', ".....|.....|.....|.....|.....|.....|#####"},
	{'|', "#....|#....|#....|#....|#....|#....|#...."},
	{'@', ".###.|#...#|....#|.##.#|#.#.#|#.#.#|.###."},
	{0x00B0, ".##..|#..#.|#..#.|.##..|.....|.....|....."}, // degree
	{0x00B2, "##...|..#..|.#...|###..|.....|.....|....."}, // squared
	{0x00B7, ".....|.....|.....|##...|##...|.....|....."}, // middle dot
	{0x00D7, ".....|#...#|.#.#.|..#..|.#.#.|#...#|....."}, // multiply
	{0x2026, ".....|.....|.....|.....|.....|.....|#.#.#"}, // ellipsis
	{0x25BA, "#....|##...|###..|####.|###..|##...|#...."}, // play / right
	{0x25C4, "...#.|..##.|.###.|####.|.###.|..##.|...#."}, // left
	{0x25B2, ".....|..#..|.###.|#####|.....|.....|....."}, // up
	{0x25BC, ".....|#####|.###.|..#..|.....|.....|....."}, // down
	{0x2713, ".....|....#|...##|#.##.|###..|.#...|....."}, // check
	{0x2022, ".....|.....|.##..|.##..|.....|.....|....."}, // bullet
};

struct FGlyph
{
	uint8 Rows[7] = {};
	int32 Left = 0;  ///< first used column
	int32 Width = 5; ///< used columns
};

struct FGlyphTable
{
	TMap<uint32, FGlyph> Map;
	FGlyph Space;

	FGlyphTable()
	{
		for (const FGlyphDef& D : GGlyphDefs)
		{
			FGlyph G;
			int32 MinC = 5, MaxC = -1;
			const char* S = D.Rows;
			for (int32 r = 0; r < 7; ++r)
			{
				for (int32 c = 0; c < 5; ++c)
				{
					if (S[c] == '#')
					{
						G.Rows[r] |= static_cast<uint8>(0x10 >> c);
						MinC = FMath::Min(MinC, c);
						MaxC = FMath::Max(MaxC, c);
					}
				}
				S += 6; // 5 columns + '|'
			}
			const bool bAlnum = (D.Ch >= 'A' && D.Ch <= 'Z') || (D.Ch >= '0' && D.Ch <= '9');
			if (D.Ch == ' ')
			{
				G.Width = 3;
			}
			else if (!bAlnum && MaxC >= MinC)
			{
				// punctuation is narrow; letters and digits stay 5 wide (numbers line up)
				G.Left = MinC;
				G.Width = MaxC - MinC + 1;
			}
			Map.Add(D.Ch, G);
		}
		Space = Map.FindChecked(' ');
	}

	const FGlyph& Get(TCHAR C) const
	{
		uint32 Code = static_cast<uint32>(C);
		if (Code >= 'a' && Code <= 'z') Code -= 32;
		// a few accented letters fold to their base letter
		switch (Code)
		{
		case 0x00C4: case 0x00E4: case 0x00C0: case 0x00E0: case 0x00C1: case 0x00E1: case 0x00C2: case 0x00E2: Code = 'A'; break;
		case 0x00D6: case 0x00F6: case 0x00D3: case 0x00F3: case 0x00D4: case 0x00F4: Code = 'O'; break;
		case 0x00DC: case 0x00FC: case 0x00DA: case 0x00FA: Code = 'U'; break;
		case 0x00C9: case 0x00E9: case 0x00C8: case 0x00E8: case 0x00CA: case 0x00EA: Code = 'E'; break;
		case 0x2190: Code = 0x25C4; break; // arrows -> triangles
		case 0x2192: Code = 0x25BA; break;
		case 0x2191: Code = 0x25B2; break;
		case 0x2193: Code = 0x25BC; break;
		case 0x2013: case 0x2014: Code = '-'; break;
		default: break;
		}
		if (const FGlyph* G = Map.Find(Code)) return *G;
		return Map.FindChecked('?');
	}
};

const FGlyphTable& Glyphs()
{
	static const FGlyphTable Table;
	return Table;
}

/** -1, 0 or 1: how far a row shifts in the glitch effect. */
int32 JitterOf(int32 Row, int32 Char, int32 Seed)
{
	const uint32 H = static_cast<uint32>(Row * 73856093) ^ static_cast<uint32>((Char / 3) * 19349663) ^ static_cast<uint32>(Seed * 83492791);
	return static_cast<int32>((H >> 7) % 5) - 2 > 0 ? 1 : (static_cast<int32>((H >> 11) % 4) == 0 ? -1 : 0);
}

const FSlateBrush* WhiteBrush()
{
	static const FSlateColorBrush Brush(FLinearColor::White);
	return &Brush;
}
} // namespace

FPixelStyle Pix(float Dot, const FLinearColor& Color)
{
	FPixelStyle S;
	S.Dot = Dot;
	S.Color = Color;
	return S;
}

FVector2f PixelSize(const FString& Text, float Dot, float Spacing)
{
	if (Text.IsEmpty()) return FVector2f(0.f, 7.f * Dot);
	const FGlyphTable& T = Glyphs();
	float W = 0.f;
	for (const TCHAR C : Text) W += T.Get(C).Width + Spacing;
	return FVector2f((W - Spacing) * Dot, 7.f * Dot);
}

// ------------------------------------------------------------------ painter

FPainter::FPainter(FSlateWindowElementList& InOut, const FGeometry& InGeo, int32 InLayer, float InOpacity)
	: Out(InOut), Geo(InGeo), Layer(InLayer), Opacity(InOpacity), MaxL(MakeShared<int32>(0))
{
}

float FPainter::Px() const { return 1.f / FMath::Max(0.25f, Geo.Scale); }

void FPainter::Box(int32 L, FVector2f Pos, FVector2f Size, const FLinearColor& C) const
{
	if (C.A * Opacity <= 0.002f || Size.X <= 0.f || Size.Y <= 0.f) return;
	FSlateDrawElement::MakeBox(Out, Layer + L, Geo.ToPaintGeometry(Size, FSlateLayoutTransform(Offset + Pos)), WhiteBrush(), ESlateDrawEffect::None,
	                           Fade(C, Opacity));
	Use(L);
}

void FPainter::Rounded(int32 L, FVector2f Pos, FVector2f Size, float Radius, const FLinearColor& Fill, const FLinearColor& Outline,
                       float OutlineWidth) const
{
	if (Size.X <= 0.f || Size.Y <= 0.f) return;
	if (Fill.A * Opacity <= 0.002f && (Outline.A * Opacity <= 0.002f || OutlineWidth <= 0.f)) return;
	// the element copies what it needs from the brush, so one scratch brush serves every call
	static FSlateBrush Brush;
	const float R = FMath::Min(Radius, FMath::Min(Size.X, Size.Y) * 0.5f);
	Brush.DrawAs = ESlateBrushDrawType::RoundedBox;
	Brush.TintColor = FSlateColor(FLinearColor::White);
	Brush.OutlineSettings.CornerRadii = FVector4(R, R, R, R);
	Brush.OutlineSettings.RoundingType = ESlateBrushRoundingType::FixedRadius;
	Brush.OutlineSettings.Color = FSlateColor(Fade(Outline, Opacity));
	Brush.OutlineSettings.Width = OutlineWidth;
	Brush.OutlineSettings.bUseBrushTransparency = false;
	FSlateDrawElement::MakeBox(Out, Layer + L, Geo.ToPaintGeometry(Size, FSlateLayoutTransform(Offset + Pos)), &Brush, ESlateDrawEffect::None,
	                           Fade(Fill, Opacity));
	Use(L);
}

void FPainter::VGradient(int32 L, FVector2f Pos, FVector2f Size, const FLinearColor& Top, const FLinearColor& Bottom, float Radius) const
{
	if (Size.X <= 0.f || Size.Y <= 0.f || (Top.A + Bottom.A) * Opacity <= 0.002f) return;
	TArray<FSlateGradientStop> Stops;
	Stops.Emplace(FVector2f(0.f, 0.f), Fade(Top, Opacity));
	Stops.Emplace(FVector2f(0.f, Size.Y), Fade(Bottom, Opacity));
	const float R = FMath::Min(Radius, FMath::Min(Size.X, Size.Y) * 0.5f);
	// Orient_Horizontal: the stops run down the box
	FSlateDrawElement::MakeGradient(Out, Layer + L, Geo.ToPaintGeometry(Size, FSlateLayoutTransform(Offset + Pos)), MoveTemp(Stops), Orient_Horizontal,
	                                ESlateDrawEffect::None, FVector4f(R, R, R, R));
	Use(L);
}

void FPainter::HGradient(int32 L, FVector2f Pos, FVector2f Size, const FLinearColor& Left, const FLinearColor& Right, float Radius) const
{
	if (Size.X <= 0.f || Size.Y <= 0.f || (Left.A + Right.A) * Opacity <= 0.002f) return;
	TArray<FSlateGradientStop> Stops;
	Stops.Emplace(FVector2f(0.f, 0.f), Fade(Left, Opacity));
	Stops.Emplace(FVector2f(Size.X, 0.f), Fade(Right, Opacity));
	const float R = FMath::Min(Radius, FMath::Min(Size.X, Size.Y) * 0.5f);
	FSlateDrawElement::MakeGradient(Out, Layer + L, Geo.ToPaintGeometry(Size, FSlateLayoutTransform(Offset + Pos)), MoveTemp(Stops), Orient_Vertical,
	                                ESlateDrawEffect::None, FVector4f(R, R, R, R));
	Use(L);
}

void FPainter::HGradient3(int32 L, FVector2f Pos, FVector2f Size, const FLinearColor& Edge, const FLinearColor& Middle) const
{
	if (Size.X <= 0.f || Size.Y <= 0.f) return;
	TArray<FSlateGradientStop> Stops;
	Stops.Emplace(FVector2f(0.f, 0.f), Fade(Edge, Opacity));
	Stops.Emplace(FVector2f(Size.X * 0.5f, 0.f), Fade(Middle, Opacity));
	Stops.Emplace(FVector2f(Size.X, 0.f), Fade(Edge, Opacity));
	FSlateDrawElement::MakeGradient(Out, Layer + L, Geo.ToPaintGeometry(Size, FSlateLayoutTransform(Offset + Pos)), MoveTemp(Stops), Orient_Vertical);
	Use(L);
}

void FPainter::Lines(int32 L, TArray<FVector2f> Points, const FLinearColor& C, float Thickness) const
{
	if (Points.Num() < 2 || C.A * Opacity <= 0.002f) return;
	for (FVector2f& P : Points) P += Offset;
	FSlateDrawElement::MakeLines(Out, Layer + L, Geo.ToPaintGeometry(), MoveTemp(Points), ESlateDrawEffect::None, Fade(C, Opacity), true, Thickness);
	Use(L);
}

FVector2f FPainter::Text(int32 L, FVector2f Pos, const FString& Str, const FSlateFontInfo& Font, const FLinearColor& C, float AlignX) const
{
	const FVector2f S = Measure(Str, Font);
	if (Str.IsEmpty() || C.A * Opacity <= 0.002f) return S;
	FSlateDrawElement::MakeText(Out, Layer + L, Geo.ToPaintGeometry(S, FSlateLayoutTransform(Offset + Pos - FVector2f(S.X * AlignX, 0.f))), Str, Font,
	                            ESlateDrawEffect::None, Fade(C, Opacity));
	Use(L);
	return S;
}

FVector2f FPainter::ShadowText(int32 L, FVector2f Pos, const FString& Str, const FSlateFontInfo& Font, const FLinearColor& C, float AlignX) const
{
	Text(L, Pos + FVector2f(1.2f, 1.4f), Str, Font, FLinearColor(0.f, 0.f, 0.f, 0.55f * C.A), AlignX);
	return Text(L + 1, Pos, Str, Font, C, AlignX);
}

FVector2f FPainter::Pixel(int32 L, FVector2f Pos, const FString& Str, const FPixelStyle& S, float AlignX) const
{
	const FVector2f Size = PixelSize(Str, S.Dot, S.Spacing);
	if (Str.IsEmpty()) return Size;
	const FGlyphTable& T = Glyphs();
	const float D = S.Dot;
	const bool bGrad = S.Bottom.A > 0.f;
	const bool bShadow = S.Shadow.A > 0.f;
	const bool bGlow = S.Glow.A > 0.f;
	const float DotSize = D * (1.f - S.Gap);
	const float GapOff = D * S.Gap * 0.5f;
	float X = Pos.X - Size.X * AlignX;
	for (int32 i = 0; i < Str.Len(); ++i)
	{
		const FGlyph& G = T.Get(Str[i]);
		for (int32 r = 0; r < 7; ++r)
		{
			const uint8 Bits = G.Rows[r];
			if (!Bits) continue;
			const float Jx = S.Jitter > 0.f ? JitterOf(r, i, S.Seed) * S.Jitter * D : 0.f;
			const FLinearColor C = bGrad ? FMath::Lerp(S.Color, S.Bottom, r / 6.f) : S.Color;
			const float Y = Pos.Y + r * D;
			int32 c = 0;
			while (c < 5)
			{
				if (!(Bits & (0x10 >> c)))
				{
					++c;
					continue;
				}
				int32 e = c;
				while (e + 1 < 5 && (Bits & (0x10 >> (e + 1)))) ++e;
				const FVector2f P0(X + (c - G.Left) * D + Jx, Y);
				const FVector2f Run((e - c + 1) * D, D);
				if (bGlow) Rounded(L, P0 - FVector2f(D, D) * 0.9f, Run + FVector2f(D, D) * 1.8f, D * 1.2f, S.Glow);
				if (S.Gap <= 0.f)
				{
					if (bShadow) Box(L + 1, P0 + S.ShadowOffset * D, Run, S.Shadow);
					Box(L + 2, P0, Run, C);
				}
				else
				{
					for (int32 k = c; k <= e; ++k)
					{
						const FVector2f Dp(P0.X + (k - c) * D + GapOff, Y + GapOff);
						if (bShadow) Box(L + 1, Dp + S.ShadowOffset * D, FVector2f(DotSize, DotSize), S.Shadow);
						Box(L + 2, Dp, FVector2f(DotSize, DotSize), C);
					}
				}
				c = e + 1;
			}
		}
		X += (G.Width + S.Spacing) * D;
	}
	return Size;
}

void FPainter::Image(int32 L, FVector2f Pos, FVector2f Size, const FSlateBrush* Brush, ESlateDrawEffect Effects,
                     const FLinearColor& Tint) const
{
	if (!Brush || Size.X <= 0.f || Size.Y <= 0.f) return;
	FSlateDrawElement::MakeBox(Out, Layer + L, Geo.ToPaintGeometry(Size, FSlateLayoutTransform(Offset + Pos)), Brush, Effects,
	                           Fade(Tint, Opacity));
	Use(L);
}

float KeyCapWidth(const FString& Key, float Height)
{
	const float Dot = FMath::Max(1.f, FMath::RoundToFloat(Height / 13.f));
	return FMath::Max(Height, PixelSize(Key, Dot).X + Height * 0.7f);
}

float FPainter::KeyCap(int32 L, FVector2f Pos, const FString& Key, float Height, const FLinearColor& Edge) const
{
	const float Dot = FMath::Max(1.f, FMath::RoundToFloat(Height / 13.f));
	const FVector2f TS = PixelSize(Key, Dot);
	const float W = KeyCapWidth(Key, Height);
	const FLinearColor E = Edge.A > 0.f ? Edge : Cyan;
	Rounded(L, Pos, FVector2f(W, Height), Height * 0.24f, Fade(FLinearColor::White, 0.08f), Fade(E, 0.55f), 1.f);
	// the key's lower lip
	Box(L + 1, Pos + FVector2f(Height * 0.24f, Height - 3.f), FVector2f(W - Height * 0.48f, Px() * 1.5f), Fade(E, 0.45f));
	Pixel(L, Pos + FVector2f((W - TS.X) * 0.5f, (Height - TS.Y) * 0.5f - 1.f), Key, Pix(Dot, Ink));
	return W;
}

void FPainter::Segments(int32 L, FVector2f Pos, FVector2f Size, int32 Count, float Value, const FLinearColor& From, const FLinearColor& To) const
{
	if (Count <= 0) return;
	const float Gap = FMath::Max(2.f, Size.X * 0.012f);
	const float W = (Size.X - Gap * (Count - 1)) / Count;
	const int32 Lit = FMath::RoundToInt32(FMath::Clamp(Value, 0.f, 1.f) * Count);
	for (int32 i = 0; i < Count; ++i)
	{
		const FVector2f P(Pos.X + i * (W + Gap), Pos.Y);
		if (i < Lit)
		{
			const FLinearColor C = FMath::Lerp(From, To, Count > 1 ? i / static_cast<float>(Count - 1) : 0.f);
			Rounded(L, P - FVector2f(1.5f, 1.5f), FVector2f(W + 3.f, Size.Y + 3.f), 3.f, Fade(C, 0.22f)); // glow
			Rounded(L + 1, P, FVector2f(W, Size.Y), 2.f, C);
			Box(L + 2, P + FVector2f(1.f, 1.f), FVector2f(FMath::Max(0.f, W - 2.f), Px()), Fade(FLinearColor::White, 0.45f));
		}
		else
		{
			Rounded(L + 1, P, FVector2f(W, Size.Y), 2.f, Fade(FLinearColor::White, 0.08f));
		}
	}
}

void FPainter::CentreSegments(int32 L, FVector2f Pos, FVector2f Size, int32 Count, float Value, const FLinearColor& Up, const FLinearColor& Down) const
{
	if (Count < 2) return;
	const int32 Half = Count / 2;
	const float Gap = FMath::Max(2.f, Size.X * 0.012f);
	const float W = (Size.X - Gap * (Count - 1)) / Count;
	const int32 Lit = FMath::RoundToInt32(FMath::Clamp(FMath::Abs(Value), 0.f, 1.f) * Half);
	for (int32 i = 0; i < Count; ++i)
	{
		const FVector2f P(Pos.X + i * (W + Gap), Pos.Y);
		const bool bRight = i >= Half;
		const int32 FromCentre = bRight ? i - Half : Half - 1 - i;
		const bool bOn = FromCentre < Lit && ((Value > 0.f) == bRight);
		const FLinearColor C = Value > 0.f ? Up : Down;
		if (bOn)
		{
			Rounded(L, P - FVector2f(1.5f, 1.5f), FVector2f(W + 3.f, Size.Y + 3.f), 3.f, Fade(C, 0.22f));
			Rounded(L + 1, P, FVector2f(W, Size.Y), 2.f, C);
		}
		else
		{
			Rounded(L + 1, P, FVector2f(W, Size.Y), 2.f, Fade(FLinearColor::White, (FromCentre == 0) ? 0.16f : 0.08f));
		}
	}
}

void FPainter::Brackets(int32 L, FVector2f Pos, FVector2f Size, float Leg, float Thickness, const FLinearColor& C, float Inset) const
{
	const FVector2f A = Pos + FVector2f(Inset, Inset);
	const FVector2f B = Pos + Size - FVector2f(Inset, Inset);
	const float T = Thickness;
	Box(L, A, FVector2f(Leg, T), C);
	Box(L, A, FVector2f(T, Leg), C);
	Box(L, FVector2f(B.X - Leg, A.Y), FVector2f(Leg, T), C);
	Box(L, FVector2f(B.X - T, A.Y), FVector2f(T, Leg), C);
	Box(L, FVector2f(A.X, B.Y - T), FVector2f(Leg, T), C);
	Box(L, FVector2f(A.X, B.Y - Leg), FVector2f(T, Leg), C);
	Box(L, FVector2f(B.X - Leg, B.Y - T), FVector2f(Leg, T), C);
	Box(L, FVector2f(B.X - T, B.Y - Leg), FVector2f(T, Leg), C);
}
} // namespace RCUI
