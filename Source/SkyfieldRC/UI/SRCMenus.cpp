// Skyfield RC - title screen, hangar (aircraft selection), pause menu, controls sheet.
#include "UI/SRCScreens.h"

#include "Aircraft/RCAircraftPawn.h"
#include "Brushes/SlateImageBrush.h"
#include "Game/RCGameMode.h"
#include "Misc/Paths.h"
#include "UI/SRCWidgets.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

using namespace RCUI;

namespace
{
constexpr float GTitleRowH = 56.f;
constexpr float GPauseRowH = 50.f;
constexpr float GCardW = 600.f;
constexpr float GCardRight = 48.f;
constexpr float GStageGap = 16.f;
constexpr float GFlyH = 70.f;
constexpr float GStatRowH = 40.f;

float Ease(float T)
{
	T = FMath::Clamp(T, 0.f, 1.f);
	return 1.f - FMath::Pow(1.f - T, 3.f);
}

bool Blink(double Now, double Period = 0.9) { return FMath::Fmod(Now, Period) < Period * 0.62; }

FRCGlassStyle PanelStyle(float Radius = 22.f, float Fill = 0.5f)
{
	FRCGlassStyle S;
	S.Radius = Radius;
	S.Blur = 20.f;
	S.Fill = Fade(Deep, Fill);
	return S;
}

FRCGlassStyle PillStyle(float Radius)
{
	FRCGlassStyle S;
	S.Radius = Radius;
	S.Blur = 14.f;
	S.Fill = Fade(Deep, 0.42f);
	S.Accent = FLinearColor::Transparent;
	S.bBrackets = false;
	S.bScanlines = false;
	return S;
}

FPixelStyle TitleStyle(float Dot)
{
	FPixelStyle S = Pix(Dot, FLinearColor::White);
	S.Bottom = Cyan;
	S.Gap = 0.1f;
	S.Shadow = Fade(Magenta, 0.85f);
	S.ShadowOffset = FVector2f(0.55f, 0.45f);
	S.Glow = Fade(Cyan, 0.06f);
	return S;
}

/** Keys separated by spaces (one cap each); a leading '|' marks a section header. */
struct FKeyRow
{
	const TCHAR* Keys;
	const TCHAR* Action;
};

const FKeyRow GControlsLeft[] = {
	{TEXT("|FLYING"), TEXT("")},
	{TEXT("← →"), TEXT("Aileron (roll)")},
	{TEXT("↑ ↓"), TEXT("Elevator (pitch)")},
	{TEXT("A D"), TEXT("Rudder (yaw)")},
	{TEXT("W S"), TEXT("Throttle")},
	{TEXT("Q E"), TEXT("Flaps")},
	{TEXT("B"), TEXT("Spoiler")},
	{TEXT("G"), TEXT("Landing gear")},
	{TEXT("R SPACE"), TEXT("Back to the launch point")},
	{TEXT("|VIEW"), TEXT("")},
	{TEXT("C 1-5"), TEXT("Camera: pilot, chase, FPV, orbit, fly-by")},
	{TEXT("V"), TEXT("Zoom window: auto / on / off")},
	{TEXT("Z"), TEXT("Auto zoom")},
	{TEXT("WHEEL"), TEXT("Zoom")},
	{TEXT("DRAG"), TEXT("Turn the orbit camera")},
	{TEXT("H"), TEXT("Hide the HUD")},
};

const FKeyRow GControlsRight[] = {
	{TEXT("|SIMULATION"), TEXT("")},
	{TEXT("N"), TEXT("Next aircraft (Shift+N: previous)")},
	{TEXT("K"), TEXT("Aircraft setup")},
	{TEXT("T"), TEXT("Launch: auto / hand / runway / air")},
	{TEXT("L"), TEXT("Airfield or ridge")},
	{TEXT("[ ]"), TEXT("Wind direction")},
	{TEXT("- ="), TEXT("Wind speed")},
	{TEXT("U Y"), TEXT("Turbulence, thermals")},
	{TEXT("P"), TEXT("Pause the simulation")},
	{TEXT("|TRANSMITTER"), TEXT("")},
	{TEXT("F6"), TEXT("Detect the sticks")},
	{TEXT("F7"), TEXT("Flap / spoiler channel")},
	{TEXT("F5"), TEXT("Calibrate")},
	{TEXT("|SYSTEM"), TEXT("")},
	{TEXT("ESC"), TEXT("Menu")},
	{TEXT("M"), TEXT("Sound volume")},
	{TEXT("F8"), TEXT("Phone as controller")},
	{TEXT("F1"), TEXT("This sheet")},
};

/** Layout of the carousel dots under the stage. */
struct FDots
{
	float X0 = 0.f, Y = 0.f;
	static constexpr float W = 10.f, SelW = 30.f, Gap = 9.f, H = 10.f;
	FDots(const FVector2f& S, int32 N)
	{
		const float Total = N > 0 ? (N - 1) * (W + Gap) + SelW : 0.f;
		X0 = (S.X - Total) * 0.5f;
		Y = S.Y - 104.f;
	}
	float XOf(int32 i, int32 Sel) const { return X0 + i * (W + Gap) + (Sel >= 0 && i > Sel ? SelW - W : 0.f); }
	float WOf(int32 i, int32 Sel) const { return i == Sel ? SelW : W; }
};

/** Vertical layout of the hangar card (from its bottom up). */
struct FCardLayout
{
	float FlyY, SetupY, StatsY, DividerY;
	explicit FCardLayout(const FVector2f& S)
	{
		FlyY = S.Y - GFlyH;
		SetupY = FlyY - 24.f - GStatRowH;
		StatsY = SetupY - 5.f * GStatRowH;
		DividerY = StatsY - 18.f;
	}
};

/** Blueprint-style top view of the aircraft, drawn from its span, area and type. */
void PaintPlanform(const FPainter& P, const FVector2f& Pos, const FVector2f& Size, const FRCAircraftSpec& Spec, double Now)
{
	const float Px = P.Px();
	P.Rounded(0, Pos, Size, 12.f, Fade(Cyan, 0.035f), Fade(Cyan, 0.2f), 1.f);
	for (float X = 20.f; X < Size.X - 2.f; X += 20.f) P.Box(0, Pos + FVector2f(X, 2.f), FVector2f(Px, Size.Y - 4.f), Fade(Cyan, 0.05f));
	for (float Y = 20.f; Y < Size.Y - 2.f; Y += 20.f) P.Box(0, Pos + FVector2f(2.f, Y), FVector2f(Size.X - 4.f, Px), Fade(Cyan, 0.05f));
	P.Pixel(1, Pos + FVector2f(12.f, 10.f), TEXT("PLANFORM"), Pix(2.f, Faint));

	const bool bWing = Spec.Kind == ERCAircraftKind::Wing;
	const bool bGlider = Spec.Kind == ERCAircraftKind::Glider;
	const double B = FMath::Max(0.2, Spec.Span);
	const double Cm = FMath::Clamp(Spec.Area / B, 0.03, 0.6); // mean chord
	const double Taper = bWing ? 0.55 : bGlider ? 0.45 : 0.72;
	const double Cr = 2.0 * Cm / (1.0 + Taper);
	const double Ct = Cr * Taper;
	const double Sweep = bWing ? 0.36 * B * 0.5 : (Cr - Ct) * 0.25; // tip leading edge behind the root's
	const double Lf = bWing ? 0.0 : (bGlider ? 0.5 : 0.85) * B;     // fuselage
	const double Yle = bWing ? 0.0 : Lf * (bGlider ? 0.27 : 0.24);
	const double Length = bWing ? FMath::Max(Sweep + Ct, Cr) : Lf;
	const double Prop = Spec.PropD;

	// fit the drawing between the label and the span dimension
	const float AvailW = Size.X - 64.f;
	const float AvailH = Size.Y - 76.f;
	const float K = static_cast<float>(FMath::Min(AvailW / B, AvailH / FMath::Max(Length, 0.05)));
	const FVector2f O = Pos + FVector2f(Size.X * 0.5f, 36.f + (AvailH - static_cast<float>(Length) * K) * 0.5f);
	auto Pt = [&](double X, double Y) { return O + FVector2f(static_cast<float>(X) * K, static_cast<float>(Y) * K); };
	const FLinearColor Line = Fade(Cyan, 0.85f);

	P.Lines(2, {Pt(0, Yle), Pt(-B / 2, Yle + Sweep), Pt(-B / 2, Yle + Sweep + Ct), Pt(0, Yle + Cr), Pt(B / 2, Yle + Sweep + Ct), Pt(B / 2, Yle + Sweep),
	            Pt(0, Yle)},
	        Line, 1.5f);
	if (!bWing)
	{
		const double W = Lf * (bGlider ? 0.055 : 0.1) * 0.5;
		P.Lines(2, {Pt(0, 0), Pt(W * 0.7, Lf * 0.03), Pt(W, Lf * 0.14), Pt(W, Lf * 0.42), Pt(W * 0.35, Lf * 0.9), Pt(W * 0.25, Lf), Pt(-W * 0.25, Lf),
		            Pt(-W * 0.35, Lf * 0.9), Pt(-W, Lf * 0.42), Pt(-W, Lf * 0.14), Pt(-W * 0.7, Lf * 0.03), Pt(0, 0)},
		        Line, 1.5f);
		const double Bt = B * (bGlider ? 0.2 : 0.36);
		const double Cr2 = Cm * (bGlider ? 0.55 : 0.62), Ct2 = Cr2 * 0.7;
		const double Yt = Lf - Cr2 - Lf * 0.015;
		const double Sw2 = (Cr2 - Ct2) * 0.4;
		P.Lines(2, {Pt(0, Yt), Pt(-Bt / 2, Yt + Sw2), Pt(-Bt / 2, Yt + Sw2 + Ct2), Pt(0, Yt + Cr2), Pt(Bt / 2, Yt + Sw2 + Ct2), Pt(Bt / 2, Yt + Sw2), Pt(0, Yt)},
		        Line, 1.5f);
	}
	else
	{
		// flying wing: centre pod and fins at the tips
		P.Lines(2, {Pt(-Cr * 0.12, Cr * 0.05), Pt(-Cr * 0.12, Cr * 0.85), Pt(Cr * 0.12, Cr * 0.85), Pt(Cr * 0.12, Cr * 0.05), Pt(-Cr * 0.12, Cr * 0.05)},
		        Fade(Cyan, 0.6f), 1.2f);
	}
	if (Prop > 0.0)
	{
		const double Yp = Spec.bPusher ? (bWing ? Cr * 0.92 : Lf + 0.02) : -0.015 * FMath::Max(B, 1.0);
		P.Lines(3, {Pt(-Prop / 2, Yp), Pt(Prop / 2, Yp)}, Fade(Amber, 0.95f), 2.f);
	}

	// span dimension
	const float DimY = Pos.Y + Size.Y - 22.f;
	const float X0 = Pt(-B / 2, 0).X, X1 = Pt(B / 2, 0).X;
	P.Lines(2, {FVector2f(X0, DimY), FVector2f(X1, DimY)}, Fade(Magenta, 0.75f), 1.f);
	P.Lines(2, {FVector2f(X0, DimY - 6.f), FVector2f(X0, DimY + 6.f)}, Fade(Magenta, 0.75f), 1.f);
	P.Lines(2, {FVector2f(X1, DimY - 6.f), FVector2f(X1, DimY + 6.f)}, Fade(Magenta, 0.75f), 1.f);
	const FString Label = FString::Printf(TEXT("%.2f M"), B);
	const FVector2f LS = PixelSize(Label, 2.f);
	const float Mx = (X0 + X1) * 0.5f;
	P.Rounded(3, FVector2f(Mx - LS.X * 0.5f - 8.f, DimY - 10.f), FVector2f(LS.X + 16.f, 20.f), 6.f, Fade(Deep, 0.95f));
	P.Pixel(4, FVector2f(Mx, DimY - 7.f), Label, Pix(2.f, Magenta), 0.5f);

	// radar-like sweep
	const float Sy = static_cast<float>(FMath::Fmod(Now * 0.3, 1.0)) * (Size.Y - 4.f);
	P.HGradient3(1, Pos + FVector2f(2.f, 2.f + Sy), FVector2f(Size.X - 4.f, 1.5f), Fade(Cyan, 0.f), Fade(Cyan, 0.4f));
}
} // namespace

// ------------------------------------------------------------------ root

void SRCRootUI::Construct(const FArguments& Args)
{
	PC = Args._Owner;
	ZoomBrush.DrawAs = ESlateBrushDrawType::Image;
	ChildSlot
	[
		SNew(SOverlay)
		+ SOverlay::Slot()[MakeBackdrop()]
		+ SOverlay::Slot()[MakeHud()]
		+ SOverlay::Slot()[MakeTitle()]
		+ SOverlay::Slot()[MakeHangar()]
		+ SOverlay::Slot()[MakePause()]
		+ SOverlay::Slot()[MakeControls()]
		+ SOverlay::Slot()[MakePhone()]
		+ SOverlay::Slot()[MakeTransition()]
	];
}

void SRCRootUI::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	const ARCPlayerController* C = PC.Get();
	if (!C) return;
	Now = C->RealTime();
	const FVector2D L = AllottedGeometry.GetLocalSize();
	Screen = FVector2f(static_cast<float>(L.X), static_cast<float>(L.Y));
	ScreenScale = AllottedGeometry.Scale;
	MenuSelY += (C->MenuIndex - MenuSelY) * (1.f - FMath::Exp(-20.f * InDeltaTime));
	if (C->UIState == ERCUIState::Flying) MenuSelY = 0.f;
	TickHud();
}

EVisibility SRCRootUI::VisibleIn(ERCUIState State) const
{
	const ARCPlayerController* C = PC.Get();
	return C && C->UIState == State ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
}

float SRCRootUI::Intro(float Seconds) const
{
	const ARCPlayerController* C = PC.Get();
	return C ? Ease(static_cast<float>((Now - C->UIStateTime) / Seconds)) : 1.f;
}

void SRCRootUI::SetHover(int32 Hit)
{
	if (Hit == Hover) return;
	Hover = Hit;
	if (Hit != HitNone)
	{
		if (ARCPlayerController* C = PC.Get()) C->PlayUISound(ERCUISound::Hover);
	}
}

// ------------------------------------------------------------------ backdrop and transitions

TSharedRef<SWidget> SRCRootUI::MakeBackdrop()
{
	return SNew(SRCCanvas)
		.Visibility_Lambda([this] {
			const ARCPlayerController* C = PC.Get();
			return C && (C->UIState == ERCUIState::Title || C->UIState == ERCUIState::Hangar) ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
		})
		.Painter([this](const FPainter& P, const FVector2f& S) { PaintBackdrop(P, S); });
}

void SRCRootUI::PaintBackdrop(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	const bool bTitle = C && C->UIState == ERCUIState::Title;
	const FLinearColor Black(0.f, 0.f, 0.f, 1.f);
	// vignette: dark behind the panels, the aircraft stays bright
	if (bTitle) P.HGradient(0, FVector2f::ZeroVector, FVector2f(S.X * 0.55f, S.Y), Fade(Black, 0.6f), Fade(Black, 0.f));
	else P.HGradient(0, FVector2f(S.X * 0.5f, 0.f), FVector2f(S.X * 0.5f, S.Y), Fade(Black, 0.f), Fade(Black, 0.55f));
	P.VGradient(0, FVector2f::ZeroVector, FVector2f(S.X, S.Y * 0.22f), Fade(Black, 0.45f), Fade(Black, 0.f));
	P.VGradient(0, FVector2f(0.f, S.Y * 0.66f), FVector2f(S.X, S.Y * 0.34f), Fade(Black, 0.f), Fade(Black, 0.5f));
	// synthwave haze low on the screen
	P.VGradient(1, FVector2f(0.f, S.Y * 0.6f), FVector2f(S.X, S.Y * 0.4f), Fade(Magenta, 0.f), Fade(Magenta, 0.09f));
	// CRT lines, every third screen pixel
	const float Px = P.Px();
	for (float Y = 0.f; Y < S.Y; Y += 3.f * Px) P.Box(2, FVector2f(0.f, Y), FVector2f(S.X, Px), Fade(Black, 0.12f));
}

TSharedRef<SWidget> SRCRootUI::MakeTransition()
{
	return SNew(SRCCanvas)
		.Visibility_Lambda([this] {
			const ARCPlayerController* C = PC.Get();
			return C && Now - C->UIStateTime < 0.6 ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
		})
		.Painter([this](const FPainter& P, const FVector2f& S) { PaintTransition(P, S); });
}

void SRCRootUI::PaintTransition(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	if (!C) return;
	const float T = static_cast<float>((Now - C->UIStateTime) / 0.55);
	if (T < 0.f || T >= 1.f) return;
	// a quick blackout with a neon scan beam sweeping down: covers the camera cut
	const float A = 1.f - Ease(T);
	P.Box(0, FVector2f::ZeroVector, S, FLinearColor(0.004f, 0.006f, 0.02f, 0.9f * A));
	const float By = S.Y * Ease(FMath::Min(1.f, T * 1.25f));
	P.VGradient(1, FVector2f(0.f, By - 90.f), FVector2f(S.X, 90.f), Fade(Cyan, 0.f), Fade(Cyan, 0.16f * A));
	P.Box(2, FVector2f(0.f, By - 1.5f), FVector2f(S.X, 3.f), Fade(Cyan, 0.85f * A));
}

// ------------------------------------------------------------------ menu list (title, pause)

TSharedRef<SWidget> SRCRootUI::MakeMenuList(float RowH)
{
	return SNew(SRCCanvas)
		.Visibility(EVisibility::Visible)
		.DesiredSize_Lambda([this, RowH] {
			const ARCPlayerController* C = PC.Get();
			return FVector2D(470.0, (C ? C->MenuActions().Num() : 5) * RowH);
		})
		.Painter([this, RowH](const FPainter& P, const FVector2f& S) { PaintMenu(P, S, RowH); })
		.OnHover([this, RowH](const FVector2f& L) {
			if (ARCPlayerController* C = PC.Get())
			{
				if (L.Y >= 0.f) C->HoverMenu(FMath::FloorToInt32(L.Y / RowH));
			}
		})
		.OnPress([this, RowH](const FVector2f& L) {
			PressRow = FMath::FloorToInt32(L.Y / RowH);
			return true;
		})
		.OnRelease([this, RowH](const FVector2f& L) {
			const int32 Row = FMath::FloorToInt32(L.Y / RowH);
			if (Row == PressRow && L.Y >= 0.f && L.X >= 0.f)
			{
				if (ARCPlayerController* C = PC.Get()) C->ActivateMenu(Row);
			}
			PressRow = -1;
		});
}

void SRCRootUI::PaintMenu(const FPainter& P, const FVector2f& S, float RowH) const
{
	const ARCPlayerController* C = PC.Get();
	if (!C) return;
	const TArray<ERCMenuAction> Items = C->MenuActions();
	if (Items.Num() == 0) return;
	const int32 Sel = FMath::Clamp(C->MenuIndex, 0, Items.Num() - 1);
	const bool bDanger = Items[Sel] == ERCMenuAction::Quit;
	const FLinearColor Hi = bDanger ? Red : Cyan;

	// highlight bar gliding to the selected row
	const float HY = FMath::Clamp(MenuSelY, 0.f, Items.Num() - 1.f) * RowH;
	P.HGradient(0, FVector2f(0.f, HY + 4.f), FVector2f(S.X, RowH - 8.f), Fade(Hi, 0.26f), Fade(Hi, 0.02f), 10.f);
	P.Rounded(1, FVector2f(0.f, HY + 4.f), FVector2f(S.X, RowH - 8.f), 10.f, FLinearColor::Transparent, Fade(Hi, 0.3f), 1.f);
	P.Rounded(1, FVector2f(-4.f, HY + 9.f), FVector2f(11.f, RowH - 18.f), 5.f, Fade(Hi, 0.3f));
	P.Box(2, FVector2f(0.f, HY + 12.f), FVector2f(3.f, RowH - 24.f), Hi);

	const float Dot = 3.f;
	const float TextY = (RowH - 7.f * Dot) * 0.5f;
	for (int32 i = 0; i < Items.Num(); ++i)
	{
		const bool bSel = i == Sel;
		const float Y = i * RowH + TextY;
		FPixelStyle St = Pix(Dot, bSel ? FLinearColor::White : Dim);
		if (bSel)
		{
			St.Shadow = Fade(bDanger ? Red : Magenta, 0.75f);
			St.ShadowOffset = FVector2f(0.7f, 0.7f);
			St.Glow = Fade(Hi, 0.07f);
			if (Blink(Now, 0.8)) P.Pixel(3, FVector2f(18.f, Y), TEXT("►"), Pix(Dot, Hi));
		}
		P.Pixel(3, FVector2f(bSel ? 46.f : 40.f, Y), C->MenuLabel(Items[i]), St);
		const FString Val = C->MenuValue(Items[i]);
		if (!Val.IsEmpty())
		{
			const FPixelStyle V = Pix(Dot, bSel ? Amber : Fade(Amber, 0.65f));
			const float VX = S.X - (bSel ? 44.f : 22.f);
			const float VW = P.Pixel(3, FVector2f(VX, Y), Val, V, 1.f).X;
			if (bSel)
			{
				P.Pixel(3, FVector2f(S.X - 20.f, Y), TEXT("►"), Pix(Dot, Fade(Amber, 0.8f)), 1.f);
				P.Pixel(3, FVector2f(VX - VW - 12.f, Y), TEXT("◄"), Pix(Dot, Fade(Amber, 0.8f)), 1.f);
			}
		}
	}
}

void SRCRootUI::PaintHints(const FPainter& P, const FVector2f& S, const TArray<FRCHint>& Items) const
{
	const float H = 26.f;
	float W = 0.f;
	for (const FRCHint& I : Items) W += KeyCapWidth(I.Key, H) + 8.f + PixelSize(I.Label, 2.f).X + 26.f;
	W -= 26.f;
	float X = FMath::Max(0.f, (S.X - W) * 0.5f);
	const float Y = (S.Y - H) * 0.5f;
	for (const FRCHint& I : Items)
	{
		X += P.KeyCap(0, FVector2f(X, Y), I.Key, H) + 8.f;
		X += P.Pixel(0, FVector2f(X, Y + (H - 14.f) * 0.5f), I.Label, Pix(2.f, Dim)).X + 26.f;
	}
}

// ------------------------------------------------------------------ title screen

TSharedRef<SWidget> SRCRootUI::MakeTitle()
{
	return SNew(SOverlay)
		.Visibility_Lambda([this] { return VisibleIn(ERCUIState::Title); })
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Fill).Padding(FMargin(48.f, 44.f, 0.f, 44.f))
		[
			SNew(SBox).WidthOverride(560.f)
			[
				SNew(SRCGlass)
				.Style(PanelStyle())
				.Padding(FMargin(30.f, 34.f, 30.f, 26.f))
				.Fade_Lambda([this] { return Intro(0.5f); })
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SRCCanvas)
						.DesiredSize(FVector2D(500.0, 150.0))
						.Painter([this](const FPainter& P, const FVector2f& S) { PaintLogo(P, S); })
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 30.f, 0.f, 0.f))
					[
						MakeMenuList(GTitleRowH)
					]
					+ SVerticalBox::Slot().FillHeight(1.f)
					[
						SNew(SSpacer)
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SRCCanvas)
						.DesiredSize(FVector2D(500.0, 128.0))
						.Painter([this](const FPainter& P, const FVector2f& S) { PaintTitleInfo(P, S); })
					]
				]
			]
		]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(FMargin(0.f, 0.f, 48.f, 44.f))
		[
			SNew(SRCGlass)
			.Style(PillStyle(24.f))
			.Padding(FMargin(22.f, 11.f))
			.Fade_Lambda([this] { return Intro(0.8f); })
			[
				SNew(SRCCanvas)
				.DesiredSize(FVector2D(420.0, 26.0))
				.Painter([this](const FPainter& P, const FVector2f& S) {
					PaintHints(P, S, {{TEXT("▲▼"), TEXT("SELECT")}, {TEXT("◄►"), TEXT("ADJUST")}, {TEXT("ENTER"), TEXT("OK")}});
				})
			]
		];
}

void SRCRootUI::PaintLogo(const FPainter& P, const FVector2f& S) const
{
	const float Bob = FMath::Sin(static_cast<float>(Now) * 1.4f) * 2.f;

	// striped retro sun
	const float D = 5.f;
	const int32 R = 10;
	const FVector2f Sun(0.f, 6.f + Bob);
	P.Rounded(0, Sun - FVector2f(12.f, 12.f), FVector2f(2 * R * D + 24.f, 2 * R * D + 24.f), R * D + 12.f, Fade(Magenta, 0.10f));
	P.Rounded(0, Sun + FVector2f(14.f, 10.f), FVector2f(2 * R * D - 28.f, 2 * R * D - 28.f), R * D - 14.f, Fade(Amber, 0.08f));
	for (int32 r = 0; r < 2 * R; ++r)
	{
		// the stripes get wider towards the horizon
		if (r == 11 || r == 13 || r == 15 || r == 17 || r == 18) continue;
		const float Yc = r + 0.5f - R;
		const int32 Half = FMath::RoundToInt32(FMath::Sqrt(FMath::Max(0.f, R * R - Yc * Yc)));
		if (Half <= 0) continue;
		const FLinearColor Col = FMath::Lerp(Amber, Magenta, r / (2.f * R - 1.f));
		P.Box(1, Sun + FVector2f((R - Half) * D, r * D), FVector2f(2 * Half * D, D), Col);
	}

	// the falcon, flying across the sun; the dark copy behind it keeps the white readable on the amber
	static const FSlateVectorImageBrush Falcon(FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir() / TEXT("UI/skyfield_logo.svg")),
	                                           FVector2D(128.0, 128.0));
	const FVector2f FalconSize(116.f, 116.f);
	const FVector2f FalconPos = Sun + FVector2f(R * D, R * D) - FalconSize * 0.5f;
	P.Image(2, FalconPos + FVector2f(3.f, 4.f), FalconSize, &Falcon, ESlateDrawEffect::None, Fade(Deep, 0.85f));
	P.Image(3, FalconPos, FalconSize, &Falcon);

	// SKYFIELD / RC lettering with an RGB split, and a rare glitch flicker
	const float TX = 2 * R * D + 22.f;
	FPixelStyle Big = TitleStyle(7.f);
	if (FMath::Fmod(Now, 7.0) < 0.12)
	{
		Big.Jitter = 1.f;
		Big.Seed = static_cast<int32>(Now * 30.0);
	}
	P.Pixel(2, FVector2f(TX, 2.f + Bob), TEXT("SKYFIELD"), Big);
	FPixelStyle Rc = TitleStyle(7.f);
	Rc.Color = Amber;
	Rc.Bottom = Magenta;
	Rc.Shadow = Fade(Cyan, 0.7f);
	Rc.Glow = Fade(Magenta, 0.07f);
	const float Y2 = 2.f + 7.f * 7.f + 14.f + Bob;
	const float RcW = P.Pixel(2, FVector2f(TX, Y2), TEXT("RC"), Rc).X;
	FPixelStyle Sub = Pix(2.f, Dim);
	Sub.Spacing = 1.6f;
	P.Pixel(2, FVector2f(TX + RcW + 22.f, Y2 + 9.f), TEXT("ALPINE RC"), Sub);
	P.Pixel(2, FVector2f(TX + RcW + 22.f, Y2 + 9.f + 22.f), TEXT("FLIGHT SIMULATOR"), Sub);

	// neon horizon line
	const float LineY = Y2 + 7.f * 7.f + 18.f;
	P.HGradient(0, FVector2f(0.f, LineY - 4.f), FVector2f(S.X, 10.f), Fade(Cyan, 0.22f), Fade(Cyan, 0.f));
	P.HGradient(1, FVector2f(0.f, LineY), FVector2f(S.X, 2.f), Cyan, Fade(Cyan, 0.f));
}

void SRCRootUI::PaintTitleInfo(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	P.HGradient(0, FVector2f::ZeroVector, FVector2f(S.X, 1.f), Fade(Cyan, 0.5f), Fade(Cyan, 0.f));
	P.Pixel(1, FVector2f(0.f, 18.f), TEXT("FLYING SITE"), Pix(2.f, Dim));
	P.Text(1, FVector2f(0.f, 36.f), TEXT("Urseren Valley"), Font("Bold", 20), Ink);
	P.Text(1, FVector2f(0.f, 66.f), TEXT("Andermatt, Switzerland  ·  swisstopo terrain and 10 cm aerial photo"), Font("Regular", 12), Dim);
	const int32 N = C ? C->AircraftCount() : 0;
	P.Pixel(1, FVector2f(0.f, 94.f), FString::Printf(TEXT("%d AIRCRAFT · CRRCSIM FLIGHT MODELS"), N), Pix(2.f, Faint));
	P.Pixel(1, FVector2f(0.f, 114.f), TEXT("MUSIC: JOTH (CC0) · OPENGAMEART.ORG"), Pix(2.f, Faint));
}

// ------------------------------------------------------------------ hangar

TSharedRef<SWidget> SRCRootUI::MakeHangar()
{
	return SNew(SOverlay)
		.Visibility_Lambda([this] { return VisibleIn(ERCUIState::Hangar); })

		// the stage, left of the card: browse arrows, drag to swipe, carousel dots
		+ SOverlay::Slot().Padding(FMargin(0.f, 0.f, GCardW + GCardRight + GStageGap, 0.f))
		[
			SNew(SRCCanvas)
			.Visibility(EVisibility::Visible)
			.Painter([this](const FPainter& P, const FVector2f& S) { PaintStage(P, S); })
			.OnHover([this](const FVector2f& L) {
				ARCPlayerController* C = PC.Get();
				if (bDragging)
				{
					// swiping: left brings the next aircraft, like a carousel
					const float Dx = L.X - DragX;
					if (C && FMath::Abs(Dx) > 90.f)
					{
						C->BrowseAircraft(Dx < 0.f ? 1 : -1);
						DragX = L.X;
					}
					return;
				}
				SetHover(StageHit(L, StageSize));
			})
			.OnPress([this](const FVector2f& L) {
				PressHit = StageHit(L, StageSize);
				bDragging = PressHit == HitNone;
				DragX = L.X;
				return true;
			})
			.OnRelease([this](const FVector2f& L) {
				ARCPlayerController* C = PC.Get();
				const int32 Hit = StageHit(L, StageSize);
				if (C && !bDragging && Hit == PressHit && Hit != HitNone)
				{
					if (Hit == HitPrev) C->BrowseAircraft(-1);
					else if (Hit == HitNext) C->BrowseAircraft(1);
					else if (Hit >= HitDot0) C->ShowAircraft(Hit - HitDot0);
				}
				bDragging = false;
				PressHit = HitNone;
			})
			.OnLeave([this] { SetHover(HitNone); })
			.OnWheel([this](float Delta) {
				if (ARCPlayerController* C = PC.Get()) C->BrowseAircraft(Delta < 0.f ? 1 : -1);
				return true;
			})
		]

		// steps: site (done) - aircraft - fly
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin(0.f, 30.f, 0.f, 0.f))
		[
			SNew(SRCGlass)
			.Style(PillStyle(26.f))
			.Padding(FMargin(24.f, 13.f))
			.Fade_Lambda([this] { return Intro(0.4f); })
			[
				SNew(SRCCanvas)
				.DesiredSize(FVector2D(640.0, 26.0))
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintSteps(P, S); })
			]
		]

		// aircraft card
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Fill).Padding(FMargin(0.f, 104.f, GCardRight, 40.f))
		[
			SNew(SBox).WidthOverride(GCardW)
			[
				SNew(SRCGlass)
				.Style(PanelStyle(24.f, 0.52f))
				.Padding(FMargin(30.f, 26.f, 30.f, 28.f))
				.Fade_Lambda([this] { return Intro(0.45f); })
				[
					SNew(SRCCanvas)
					.Visibility(EVisibility::Visible)
					.Painter([this](const FPainter& P, const FVector2f& S) { PaintCard(P, S); })
					.OnHover([this](const FVector2f& L) { SetHover(CardHit(L, CardSize)); })
					.OnPress([this](const FVector2f& L) {
						PressHit = CardHit(L, CardSize);
						return PressHit != HitNone;
					})
					.OnRelease([this](const FVector2f& L) {
						ARCPlayerController* C = PC.Get();
						const int32 Hit = CardHit(L, CardSize);
						if (C && Hit == PressHit)
						{
							if (Hit == HitFly) C->StartFlying();
							else if (Hit == HitSetupPrev) C->CycleSetup(-1);
							else if (Hit == HitSetupNext) C->CycleSetup(1);
						}
						PressHit = HitNone;
					})
					.OnLeave([this] { SetHover(HitNone); })
				]
			]
		]

		// back
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(FMargin(48.f, 0.f, 0.f, 40.f))
		[
			SNew(SRCGlass)
			.Style(PillStyle(28.f))
			.Padding(FMargin(0.f))
			.Fade_Lambda([this] { return Intro(0.6f); })
			[
				SNew(SRCCanvas)
				.Visibility(EVisibility::Visible)
				.DesiredSize(FVector2D(196.0, 56.0))
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintBack(P, S); })
				.OnHover([this](const FVector2f&) { SetHover(HitBack); })
				.OnPress([this](const FVector2f&) {
					PressHit = HitBack;
					return true;
				})
				.OnRelease([this](const FVector2f& L) {
					const bool bInside = L.X >= 0.f && L.Y >= 0.f && L.X <= 196.f && L.Y <= 56.f;
					if (bInside && PressHit == HitBack)
					{
						if (ARCPlayerController* C = PC.Get()) C->LeaveHangar();
					}
					PressHit = HitNone;
				})
				.OnLeave([this] { SetHover(HitNone); })
			]
		];
}

int32 SRCRootUI::StageHit(const FVector2f& L, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	if (!C) return HitNone;
	const float Cy = S.Y * 0.5f;
	if (FVector2f::Distance(L, FVector2f(76.f, Cy)) < 46.f) return HitPrev;
	if (FVector2f::Distance(L, FVector2f(S.X - 76.f, Cy)) < 46.f) return HitNext;
	const int32 N = C->AircraftCount();
	const int32 Sel = C->AircraftIndex();
	const FDots Dots(S, N);
	if (FMath::Abs(L.Y - (Dots.Y + FDots::H * 0.5f)) < 14.f)
	{
		for (int32 i = 0; i < N; ++i)
		{
			const float X = Dots.XOf(i, Sel);
			if (L.X >= X - FDots::Gap * 0.5f && L.X < X + Dots.WOf(i, Sel) + FDots::Gap * 0.5f) return HitDot0 + i;
		}
	}
	return HitNone;
}

void SRCRootUI::PaintStage(const FPainter& P, const FVector2f& S) const
{
	StageSize = S;
	const ARCPlayerController* C = PC.Get();
	if (!C) return;

	// browse arrows
	for (int32 k = 0; k < 2; ++k)
	{
		const bool bHov = Hover == (k == 0 ? HitPrev : HitNext);
		const FVector2f Ctr(k == 0 ? 76.f : S.X - 76.f, S.Y * 0.5f);
		const float R = bHov ? 38.f : 35.f;
		P.Rounded(0, Ctr - FVector2f(R + 9.f, R + 9.f), FVector2f(2.f * R + 18.f, 2.f * R + 18.f), R + 9.f, Fade(Cyan, bHov ? 0.16f : 0.05f));
		P.Rounded(1, Ctr - FVector2f(R, R), FVector2f(2.f * R, 2.f * R), R, Fade(Deep, 0.55f), Fade(Cyan, bHov ? 0.95f : 0.5f), 1.5f);
		const FString Arrow = k == 0 ? TEXT("◄") : TEXT("►");
		FPixelStyle A = Pix(5.f, bHov ? FLinearColor::White : Cyan);
		A.Shadow = Fade(Magenta, 0.6f);
		A.ShadowOffset = FVector2f(0.5f, 0.5f);
		const float Nudge = (bHov ? FMath::Sin(static_cast<float>(Now) * 6.f) * 2.5f : 0.f) * (k == 0 ? -1.f : 1.f);
		const FVector2f AS = PixelSize(Arrow, 5.f);
		P.Pixel(2, Ctr - AS * 0.5f + FVector2f(Nudge + (k == 0 ? -2.f : 2.f), 0.f), Arrow, A);
	}

	// carousel dots
	const int32 N = C->AircraftCount();
	const int32 Sel = C->AircraftIndex();
	const FDots Dots(S, N);
	for (int32 i = 0; i < N; ++i)
	{
		const FVector2f Pos(Dots.XOf(i, Sel), Dots.Y);
		const FVector2f Size(Dots.WOf(i, Sel), FDots::H);
		if (i == Sel)
		{
			P.Rounded(0, Pos - FVector2f(5.f, 5.f), Size + FVector2f(10.f, 10.f), 10.f, Fade(Cyan, 0.25f));
			P.HGradient(1, Pos, Size, Cyan, Magenta, 5.f);
		}
		else
		{
			const bool bHov = Hover == HitDot0 + i;
			P.Rounded(1, Pos, Size, 5.f, Fade(FLinearColor::White, bHov ? 0.7f : 0.24f));
		}
	}
	P.Pixel(1, FVector2f(S.X * 0.5f, Dots.Y + 30.f), TEXT("◄ ►  OR DRAG TO BROWSE   ·   ▲▼ SETUP"), Pix(2.f, Faint), 0.5f);
}

void SRCRootUI::PaintSteps(const FPainter& P, const FVector2f& S) const
{
	struct FStep
	{
		const TCHAR* Num;
		const TCHAR* Label;
		const TCHAR* Detail;
		int32 State; // 0 done, 1 current, 2 to come
	};
	// only one flying site so far: its step is already done (the site screen appears once there are more)
	const FStep Steps[] = {
		{TEXT("✓"), TEXT("SITE"), TEXT("Urseren Valley"), 0},
		{TEXT("2"), TEXT("AIRCRAFT"), TEXT(""), 1},
		{TEXT("3"), TEXT("FLY"), TEXT(""), 2},
	};
	const FSlateFontInfo DetailFont = Font("Bold", 13);
	const float Circle = 26.f, Link = 44.f;
	auto StepW = [&](const FStep& St) {
		const float D = FCString::Strlen(St.Detail) > 0 ? 10.f + Measure(St.Detail, DetailFont).X : 0.f;
		return Circle + 10.f + PixelSize(St.Label, 2.f).X + D;
	};
	float W = 0.f;
	for (const FStep& St : Steps) W += StepW(St);
	const int32 NumSteps = static_cast<int32>(UE_ARRAY_COUNT(Steps));
	W += (NumSteps - 1) * (Link + 28.f);
	float X = (S.X - W) * 0.5f;
	const float Y = (S.Y - Circle) * 0.5f;
	for (int32 i = 0; i < NumSteps; ++i)
	{
		const FStep& St = Steps[i];
		const FLinearColor Col = St.State == 0 ? Lime : St.State == 1 ? Cyan : Faint;
		const FVector2f NumSize = PixelSize(St.Num, 2.f);
		if (St.State == 1)
		{
			P.Rounded(0, FVector2f(X - 5.f, Y - 5.f), FVector2f(Circle + 10.f, Circle + 10.f), 18.f, Fade(Cyan, 0.25f));
			P.Rounded(1, FVector2f(X, Y), FVector2f(Circle, Circle), Circle * 0.5f, Cyan);
			P.Pixel(2, FVector2f(X + (Circle - NumSize.X) * 0.5f, Y + (Circle - NumSize.Y) * 0.5f), St.Num, Pix(2.f, Deep));
		}
		else
		{
			P.Rounded(1, FVector2f(X, Y), FVector2f(Circle, Circle), Circle * 0.5f, Fade(Col, 0.12f), Fade(Col, 0.85f), 1.2f);
			P.Pixel(2, FVector2f(X + (Circle - NumSize.X) * 0.5f, Y + (Circle - NumSize.Y) * 0.5f), St.Num, Pix(2.f, Col));
		}
		X += Circle + 10.f;
		FPixelStyle L = Pix(2.f, St.State == 1 ? FLinearColor::White : Col);
		if (St.State == 1) L.Glow = Fade(Cyan, 0.08f);
		X += P.Pixel(2, FVector2f(X, (S.Y - 14.f) * 0.5f), St.Label, L).X;
		if (FCString::Strlen(St.Detail) > 0)
		{
			const FVector2f TS = Measure(St.Detail, DetailFont);
			P.Text(2, FVector2f(X + 10.f, (S.Y - TS.Y) * 0.5f), St.Detail, DetailFont, Ink);
			X += 10.f + TS.X;
		}
		if (i + 1 < NumSteps)
		{
			const FLinearColor Next = Steps[i + 1].State == 1 ? Cyan : Faint;
			P.HGradient(1, FVector2f(X + 14.f, S.Y * 0.5f - 1.f), FVector2f(Link, 2.f), Col, Next);
			X += Link + 28.f;
		}
	}
}

int32 SRCRootUI::CardHit(const FVector2f& L, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
	if (!Ac || L.X < 0.f || L.X > S.X) return HitNone;
	const FCardLayout Lay(S);
	if (L.Y >= Lay.FlyY && L.Y <= Lay.FlyY + GFlyH) return HitFly;
	if (Ac->ConfigNames().Num() > 1 && L.Y >= Lay.SetupY && L.Y <= Lay.SetupY + GStatRowH)
	{
		if (L.X >= 150.f && L.X <= 200.f) return HitSetupPrev;
		if (L.X >= S.X - 50.f) return HitSetupNext;
	}
	return HitNone;
}

void SRCRootUI::PaintCard(const FPainter& P0, const FVector2f& S) const
{
	CardSize = S;
	const ARCPlayerController* C = PC.Get();
	const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
	if (!Ac || !Ac->HasAircraft()) return;

	// the new aircraft's details slide in after a swipe
	const float T = Ease(static_cast<float>((Now - C->SwipeTime) / 0.32));
	FPainter P = P0;
	P.Offset = FVector2f(C->SwipeDir * 40.f * (1.f - T), 0.f);
	P.Opacity *= 0.2f + 0.8f * T;
	const FCardLayout Lay(S);

	// header: index
	const int32 Index = C->AircraftIndex();
	P.Pixel(1, FVector2f::ZeroVector, TEXT("SELECT AIRCRAFT"), Pix(2.f, Dim));
	P.Pixel(1, FVector2f(S.X, 0.f), FString::Printf(TEXT("%02d / %02d"), Index + 1, C->AircraftCount()), Pix(2.f, Cyan), 1.f);
	float Y = 30.f;

	// name, as large as fits
	const FString Name = Ac->Entry().Name.ToUpper();
	float Dot = 6.f;
	while (Dot > 3.f && PixelSize(Name, Dot).X > S.X) Dot -= 1.f;
	FPixelStyle NS = TitleStyle(Dot);
	NS.Gap = 0.f;
	P.Pixel(2, FVector2f(0.f, Y), Name, NS);
	Y += 7.f * Dot + 16.f;

	// categories
	float X = 0.f;
	for (const FString& Cat : Ac->Entry().Categories)
	{
		const FString Label = Cat.ToUpper();
		const float W = PixelSize(Label, 2.f).X + 22.f;
		if (X > 0.f && X + W > S.X)
		{
			X = 0.f;
			Y += 32.f;
		}
		P.Rounded(1, FVector2f(X, Y), FVector2f(W, 24.f), 12.f, Fade(Cyan, 0.10f), Fade(Cyan, 0.5f), 1.f);
		P.Pixel(2, FVector2f(X + 11.f, Y + 5.f), Label, Pix(2.f, Cyan));
		X += W + 8.f;
	}
	Y += 24.f + 20.f;

	// description, as many lines as fit above the stats
	const FSlateFontInfo DescFont = Font("Regular", 15);
	const float LineH = 22.f;
	// at most five lines: the rest of the space shows the planform
	const int32 MaxLines = FMath::Clamp(FMath::FloorToInt32((Lay.DividerY - 14.f - Y) / LineH), 0, 5);
	const FString Key = FString::Printf(TEXT("%s|%.0f|%d"), *Ac->Entry().Description, S.X, MaxLines);
	if (Key != DescKey)
	{
		DescKey = Key;
		DescLines = Wrap(Ac->Entry().Description, DescFont, S.X, MaxLines);
	}
	for (const FString& Line : DescLines)
	{
		P.Text(2, FVector2f(0.f, Y), Line, DescFont, Dim);
		Y += LineH;
	}

	// planform sketch in the space left above the stats
	{
		const float Top = Y + 14.f;
		const float Bottom = Lay.DividerY - 20.f;
		if (Bottom - Top > 120.f) PaintPlanform(P, FVector2f(0.f, Top), FVector2f(S.X, Bottom - Top), Ac->Spec(), Now);
	}

	// stats
	P.HGradient(1, FVector2f(0.f, Lay.DividerY), FVector2f(S.X, 1.f), Fade(Cyan, 0.6f), Fade(Cyan, 0.f));
	const FRCAircraftSpec& Spec = Ac->Spec();
	const double Mass = Ac->MassKg();
	const double Loading = Spec.Area > 0.0 ? Mass * 1000.0 / (Spec.Area * 100.0) : 0.0; // g/dm^2
	struct FStat
	{
		const TCHAR* Label;
		FString Value;
		float Frac; // < 0: no meter
	};
	const FString Power = Ac->HasMotor() ? (Spec.PropD > 0.0 ? FString::Printf(TEXT("Electric · %.0f cm prop"), Spec.PropD * 100.0) : FString(TEXT("Electric")))
	                                     : FString(TEXT("None · glider"));
	const FStat Stats[] = {
		{TEXT("WINGSPAN"), FString::Printf(TEXT("%.2f m"), Spec.Span), static_cast<float>(Spec.Span / 4.6)},
		{TEXT("WING AREA"), FString::Printf(TEXT("%.2f m²"), Spec.Area), static_cast<float>(Spec.Area / 1.2)},
		{TEXT("WEIGHT"), Mass < 1.0 ? FString::Printf(TEXT("%.0f g"), Mass * 1000.0) : FString::Printf(TEXT("%.2f kg"), Mass), static_cast<float>(Mass / 6.0)},
		{TEXT("LOADING"), FString::Printf(TEXT("%.0f g/dm²"), Loading), static_cast<float>(Loading / 90.0)},
		{TEXT("POWER"), Power, -1.f},
	};
	const FSlateFontInfo ValFont = Font("Bold", 16);
	for (int32 i = 0; i < static_cast<int32>(UE_ARRAY_COUNT(Stats)); ++i)
	{
		const float RY = Lay.StatsY + i * GStatRowH;
		P.Pixel(2, FVector2f(0.f, RY + 12.f), Stats[i].Label, Pix(2.f, Dim));
		P.Text(2, FVector2f(150.f, RY + 4.f), Stats[i].Value, ValFont, Ink);
		if (Stats[i].Frac >= 0.f) P.Segments(1, FVector2f(312.f, RY + 11.f), FVector2f(S.X - 312.f, 12.f), 14, FMath::Max(0.08f, Stats[i].Frac), Cyan, Magenta);
		else if (Ac->HasMotor()) P.Rounded(2, FVector2f(S.X - 70.f, RY + 7.f), FVector2f(70.f, 22.f), 11.f, Fade(Lime, 0.12f), Fade(Lime, 0.6f), 1.f);
		if (Stats[i].Frac < 0.f && Ac->HasMotor()) P.Pixel(3, FVector2f(S.X - 35.f, RY + 11.f), TEXT("MOTOR"), Pix(2.f, Lime), 0.5f);
	}

	// setup
	{
		const float RY = Lay.SetupY;
		P.Box(1, FVector2f(0.f, RY - 2.f), FVector2f(S.X, P.Px()), Fade(FLinearColor::White, 0.08f));
		const TArray<FString>& Cfg = Ac->ConfigNames();
		const bool bMany = Cfg.Num() > 1;
		P.Pixel(2, FVector2f(0.f, RY + 14.f), bMany ? FString::Printf(TEXT("SETUP %d/%d"), Ac->ConfigIndex() + 1, Cfg.Num()) : FString(TEXT("SETUP")), Pix(2.f, Dim));
		const FString CfgName = Cfg.IsValidIndex(Ac->ConfigIndex()) && !Cfg[Ac->ConfigIndex()].IsEmpty() ? Cfg[Ac->ConfigIndex()] : FString(TEXT("Standard"));
		const float Mid = 150.f + (S.X - 150.f) * 0.5f;
		P.Text(2, FVector2f(bMany ? Mid : 150.f, RY + 8.f), CfgName, ValFont, bMany ? Ink : Dim, bMany ? 0.5f : 0.f);
		if (bMany)
		{
			P.Pixel(2, FVector2f(160.f, RY + 12.f), TEXT("◄"), Pix(3.f, Hover == HitSetupPrev ? FLinearColor::White : Cyan));
			P.Pixel(2, FVector2f(S.X - 10.f, RY + 12.f), TEXT("►"), Pix(3.f, Hover == HitSetupNext ? FLinearColor::White : Cyan), 1.f);
		}
	}

	// FLY
	{
		const bool bHov = Hover == HitFly;
		const float Pulse = 0.5f + 0.5f * FMath::Sin(static_cast<float>(Now) * 3.2f);
		const FVector2f Pos(0.f, Lay.FlyY);
		const FVector2f Size(S.X, GFlyH);
		const FPainter& B = P0; // the button does not slide
		B.Rounded(0, Pos - FVector2f(7.f, 7.f), Size + FVector2f(14.f, 14.f), 22.f, Fade(Magenta, 0.10f + 0.12f * Pulse + (bHov ? 0.1f : 0.f)));
		B.HGradient(1, Pos, Size, Fade(Magenta, bHov ? 1.f : 0.88f), Fade(Hex(0x1C8FD0), bHov ? 1.f : 0.88f), 15.f);
		B.VGradient(2, Pos, FVector2f(S.X, GFlyH * 0.5f), Fade(FLinearColor::White, 0.24f), Fade(FLinearColor::White, 0.f), 15.f);
		B.Rounded(3, Pos, Size, 15.f, FLinearColor::Transparent, Fade(FLinearColor::White, 0.6f), 1.2f);
		FPixelStyle F = Pix(5.f, FLinearColor::White);
		F.Shadow = Fade(Hex(0x1A0630), 0.55f);
		F.ShadowOffset = FVector2f(0.6f, 0.6f);
		const float Nudge = bHov ? FMath::Sin(static_cast<float>(Now) * 7.f) * 2.f : 0.f;
		B.Pixel(4, FVector2f(30.f, Pos.Y + (GFlyH - 35.f) * 0.5f), TEXT("FLY"), F);
		B.Pixel(4, FVector2f(30.f + PixelSize(TEXT("FLY"), 5.f).X + 18.f + Nudge, Pos.Y + (GFlyH - 35.f) * 0.5f), TEXT("►"), F);
		const float CapW = KeyCapWidth(TEXT("ENTER"), 26.f);
		B.KeyCap(4, FVector2f(S.X - 26.f - CapW, Pos.Y + (GFlyH - 26.f) * 0.5f), TEXT("ENTER"), 26.f, FLinearColor::White);
	}
}

void SRCRootUI::PaintBack(const FPainter& P, const FVector2f& S) const
{
	const bool bHov = Hover == HitBack;
	if (bHov) P.Rounded(0, FVector2f::ZeroVector, S, S.Y * 0.5f, Fade(Cyan, 0.14f), Fade(Cyan, 0.8f), 1.2f);
	P.Pixel(1, FVector2f(24.f, (S.Y - 21.f) * 0.5f), TEXT("◄ BACK"), Pix(3.f, bHov ? FLinearColor::White : Ink));
	const float CapW = KeyCapWidth(TEXT("ESC"), 24.f);
	P.KeyCap(1, FVector2f(S.X - 20.f - CapW, (S.Y - 24.f) * 0.5f), TEXT("ESC"), 24.f);
}

// ------------------------------------------------------------------ pause

TSharedRef<SWidget> SRCRootUI::MakePause()
{
	return SNew(SOverlay)
		.Visibility_Lambda([this] { return VisibleIn(ERCUIState::Paused); })
		+ SOverlay::Slot()
		[
			SNew(SRCCanvas).Painter([this](const FPainter& P, const FVector2f& S) {
				const float A = Intro(0.3f);
				P.Box(0, FVector2f::ZeroVector, S, FLinearColor(0.f, 0.f, 0.01f, 0.42f * A));
				P.VGradient(0, FVector2f(0.f, S.Y * 0.6f), FVector2f(S.X, S.Y * 0.4f), Fade(Magenta, 0.f), Fade(Magenta, 0.08f * A));
				const float Px = P.Px();
				for (float Y = 0.f; Y < S.Y; Y += 3.f * Px) P.Box(1, FVector2f(0.f, Y), FVector2f(S.X, Px), FLinearColor(0.f, 0.f, 0.f, 0.12f * A));
			})
		]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(540.f)
			[
				SNew(SRCGlass)
				.Style(PanelStyle(24.f, 0.55f))
				.Padding(FMargin(34.f, 30.f, 34.f, 24.f))
				.Fade_Lambda([this] { return Intro(0.3f); })
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SRCCanvas)
						.DesiredSize(FVector2D(472.0, 102.0))
						.Painter([this](const FPainter& P, const FVector2f& S) { PaintPauseHeader(P, S); })
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(FMargin(0.f, 10.f, 0.f, 14.f))
					[
						MakeMenuList(GPauseRowH)
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SRCCanvas)
						.DesiredSize(FVector2D(472.0, 26.0))
						.Painter([this](const FPainter& P, const FVector2f& S) {
							PaintHints(P, S, {{TEXT("▲▼"), TEXT("SELECT")}, {TEXT("ENTER"), TEXT("OK")}, {TEXT("ESC"), TEXT("RESUME")}});
						})
					]
				]
			]
		];
}

void SRCRootUI::PaintPauseHeader(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
	const ARCGameMode* GM = C ? C->GameMode() : nullptr;
	P.Pixel(1, FVector2f(0.f, 2.f), TEXT("PAUSED"), TitleStyle(6.f));
	// blinking pause bars
	if (Blink(Now, 1.2))
	{
		P.Rounded(1, FVector2f(S.X - 30.f, 6.f), FVector2f(10.f, 34.f), 3.f, Amber);
		P.Rounded(1, FVector2f(S.X - 12.f, 6.f), FVector2f(10.f, 34.f), 3.f, Amber);
	}
	if (Ac)
	{
		FString Name = Ac->Entry().Name;
		if (Ac->ConfigNames().Num() > 1 && Ac->ConfigNames().IsValidIndex(Ac->ConfigIndex())) Name += TEXT("  ·  ") + Ac->ConfigNames()[Ac->ConfigIndex()];
		P.Text(1, FVector2f(0.f, 54.f), Name, Font("Bold", 16), Ink);
	}
	const bool bRidge = GM && GM->Location == ERCLocation::Ridge;
	P.Text(1, FVector2f(0.f, 80.f), bRidge ? TEXT("Urseren Valley  ·  ridge") : TEXT("Urseren Valley  ·  airfield"), Font("Regular", 13), Dim);
}

// ------------------------------------------------------------------ controls sheet

TSharedRef<SWidget> SRCRootUI::MakeControls()
{
	return SNew(SOverlay)
		.Visibility_Lambda([this] {
			const ARCPlayerController* C = PC.Get();
			return C && C->bShowControls ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		})
		+ SOverlay::Slot()
		[
			SNew(SRCCanvas)
			.Visibility(EVisibility::Visible)
			.Painter([](const FPainter& P, const FVector2f& S) { P.Box(0, FVector2f::ZeroVector, S, FLinearColor(0.f, 0.f, 0.01f, 0.4f)); })
			.OnPress([](const FVector2f&) { return true; })
			.OnRelease([this](const FVector2f&) {
				if (ARCPlayerController* C = PC.Get()) C->CloseControls();
			})
		]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SRCGlass)
			.Style(PanelStyle(24.f, 0.62f))
			.Padding(FMargin(40.f, 32.f, 40.f, 30.f))
			[
				SNew(SRCCanvas)
				.DesiredSize(FVector2D(1000.0, 630.0))
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintControls(P, S); })
			]
		];
}

void SRCRootUI::PaintControls(const FPainter& P, const FVector2f& S) const
{
	P.Pixel(1, FVector2f::ZeroVector, TEXT("CONTROLS"), TitleStyle(5.f));
	P.Pixel(1, FVector2f(S.X, 12.f), TEXT("ESC / F1 / CLICK TO CLOSE"), Pix(2.f, Dim), 1.f);
	P.HGradient(0, FVector2f(0.f, 52.f), FVector2f(S.X, 1.f), Fade(Cyan, 0.6f), Fade(Cyan, 0.f));
	const FSlateFontInfo ActFont = Font("Regular", 14);
	auto Column = [&](const FKeyRow* Rows, int32 Num, float X0) {
		float Y = 70.f;
		for (int32 i = 0; i < Num; ++i)
		{
			const FString Keys = Rows[i].Keys;
			if (Keys.StartsWith(TEXT("|")))
			{
				if (i > 0) Y += 8.f;
				P.Pixel(1, FVector2f(X0, Y + 6.f), Keys.Mid(1), Pix(2.f, Magenta));
				P.HGradient(0, FVector2f(X0, Y + 24.f), FVector2f(440.f, 1.f), Fade(Magenta, 0.4f), Fade(Magenta, 0.f));
				Y += 32.f;
				continue;
			}
			TArray<FString> Caps;
			Keys.ParseIntoArray(Caps, TEXT(" "));
			float X = X0;
			for (const FString& K : Caps) X += P.KeyCap(1, FVector2f(X, Y), K, 24.f) + 6.f;
			P.Text(1, FVector2f(X0 + 172.f, Y + 2.f), Rows[i].Action, ActFont, Ink);
			Y += 29.f;
		}
	};
	Column(GControlsLeft, static_cast<int32>(UE_ARRAY_COUNT(GControlsLeft)), 0.f);
	Column(GControlsRight, static_cast<int32>(UE_ARRAY_COUNT(GControlsRight)), 520.f);
}

// ------------------------------------------------------------------ phone controller sheet

TSharedRef<SWidget> SRCRootUI::MakePhone()
{
	return SNew(SOverlay)
		.Visibility_Lambda([this] {
			const ARCPlayerController* C = PC.Get();
			return C && C->bShowPhone ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		})
		+ SOverlay::Slot()
		[
			SNew(SRCCanvas)
			.Visibility(EVisibility::Visible)
			.Painter([](const FPainter& P, const FVector2f& S) { P.Box(0, FVector2f::ZeroVector, S, FLinearColor(0.f, 0.f, 0.01f, 0.45f)); })
			.OnPress([](const FVector2f&) { return true; })
			.OnRelease([this](const FVector2f&) {
				if (ARCPlayerController* C = PC.Get()) C->CloseControls();
			})
		]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SRCGlass)
			.Style(PanelStyle(24.f, 0.66f))
			.Padding(FMargin(40.f, 32.f, 40.f, 30.f))
			[
				SNew(SRCCanvas)
				.DesiredSize(FVector2D(1000.0, 610.0))
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintPhone(P, S); })
			]
		];
}

void SRCRootUI::PaintPhone(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	if (!C) return;
	P.Pixel(1, FVector2f::ZeroVector, TEXT("PHONE CONTROLLER"), TitleStyle(5.f));
	P.Pixel(1, FVector2f(S.X, 12.f), TEXT("ESC / F8 / CLICK TO CLOSE"), Pix(2.f, Dim), 1.f);
	P.HGradient(0, FVector2f(0.f, 52.f), FVector2f(S.X, 1.f), Fade(Cyan, 0.6f), Fade(Cyan, 0.f));

	// link status
	const FRCPhoneLink& Ph = C->Phone;
	FString St;
	FLinearColor Col = Amber;
	bool bLit = true;
	if (!Ph.IsRunning())
	{
		St = TEXT("THE NETWORK PORT COULD NOT BE OPENED");
		Col = Red;
	}
	else if (Ph.IsConnected())
	{
		const FString Dev = Ph.DeviceName().ToUpper();
		St = FString::Printf(TEXT("CONNECTED%s%s  ·  %d MS"), Dev.IsEmpty() ? TEXT("") : TEXT("  ·  "), *Dev, FMath::RoundToInt32(Ph.RoundTripMs()));
		Col = Lime;
	}
	else
	{
		St = TEXT("WAITING FOR A PHONE...");
		bLit = Blink(Now, 1.0);
	}
	P.Rounded(1, FVector2f(0.f, 68.f), FVector2f(14.f, 14.f), 7.f, Fade(Col, bLit ? 1.f : 0.25f));
	P.Pixel(2, FVector2f(26.f, 69.f), St, Pix(2.f, Col));

	// one card per address: what it is, the code to scan, the address to type
	const TArray<ARCPlayerController::FRCPhoneQR>& A = C->PhoneAddrs;
	const int32 N = FMath::Min(A.Num(), 3);
	const float CardW = 300.f, CardH = 316.f, Gap = 20.f, Y = 100.f;
	if (N == 0)
	{
		P.Rounded(1, FVector2f(0.f, Y), FVector2f(S.X, CardH), 16.f, Fade(Deep, 0.5f), Fade(Red, 0.4f), 1.f);
		P.Pixel(2, FVector2f(S.X * 0.5f, Y + CardH * 0.5f - 24.f), TEXT("NO NETWORK FOUND"), Pix(3.f, Red), 0.5f);
		P.Text(2, FVector2f(S.X * 0.5f, Y + CardH * 0.5f + 8.f), TEXT("Connect to Wi-Fi, or plug in the phone and turn on USB tethering / Personal Hotspot"),
		       Font("Regular", 15), Ink, 0.5f);
	}
	const float X0 = (S.X - (N * CardW + (N - 1) * Gap)) * 0.5f;
	for (int32 i = 0; i < N; ++i)
	{
		const ARCPlayerController::FRCPhoneQR& Q = A[i];
		const float X = X0 + i * (CardW + Gap);
		const FLinearColor Edge = Q.Label.StartsWith(TEXT("USB")) ? Magenta : Cyan;
		P.Rounded(1, FVector2f(X, Y), FVector2f(CardW, CardH), 16.f, Fade(Deep, 0.55f), Fade(Edge, 0.45f), 1.f);
		P.Pixel(2, FVector2f(X + CardW * 0.5f, Y + 16.f), Q.Label, Pix(2.f, Edge), 0.5f);
		const float Box = 220.f;
		const FVector2f QPos(X + (CardW - Box) * 0.5f, Y + 42.f);
		P.Rounded(2, QPos, FVector2f(Box, Box), 10.f, FLinearColor::White);
		if (Q.Size > 0)
		{
			// whole units per module, with at least a four-module quiet zone
			const float M = FMath::FloorToFloat(Box / (Q.Size + 8));
			const float Off = FMath::RoundToFloat((Box - M * Q.Size) * 0.5f);
			const FLinearColor Ink0(0.f, 0.f, 0.f, 1.f);
			for (int32 Yy = 0; Yy < Q.Size; ++Yy)
			{
				for (int32 Xx = 0; Xx < Q.Size;)
				{
					if (!Q.Dark[Yy * Q.Size + Xx]) { ++Xx; continue; }
					int32 Run = 1; // a run of dark modules is one box
					while (Xx + Run < Q.Size && Q.Dark[Yy * Q.Size + Xx + Run]) ++Run;
					P.Box(3, QPos + FVector2f(Off + Xx * M, Off + Yy * M), FVector2f(M * Run, M), Ink0);
					Xx += Run;
				}
			}
		}
		P.Text(2, FVector2f(X + CardW * 0.5f, Y + 274.f), Q.Url.Replace(TEXT("http://"), TEXT("")), Font("Bold", 18), FLinearColor::White, 0.5f);
	}

	// how to
	struct FStep
	{
		const TCHAR* Num;
		const TCHAR* Text;
	};
	const FStep Steps[] = {
		{TEXT("1"), TEXT("Phone and this computer on the same Wi-Fi - or a USB cable with USB tethering on (Android) or Personal Hotspot on (iPhone).")},
		{TEXT("2"), TEXT("Scan a code with the phone's camera, or type the address into its browser.")},
		{TEXT("3"), TEXT("Turn the phone sideways and fly. Tap the full-screen button; Add to Home Screen keeps it as an app.")},
	};
	const FSlateFontInfo F = Font("Regular", 15);
	float Sy = Y + CardH + 20.f;
	for (const FStep& St2 : Steps)
	{
		P.Pixel(2, FVector2f(0.f, Sy + 2.f), St2.Num, Pix(2.f, Cyan));
		for (const FString& L : Wrap(St2.Text, F, S.X - 30.f, 2))
		{
			P.Text(2, FVector2f(26.f, Sy - 2.f), L, F, Ink);
			Sy += 22.f;
		}
		Sy += 4.f;
	}
	P.Text(2, FVector2f(0.f, Sy + 4.f), TEXT("Hotel or public Wi-Fi often keeps devices apart: then use the cable, or connect this computer to the phone's hotspot."),
	       Font("Italic", 14), Dim);
}
