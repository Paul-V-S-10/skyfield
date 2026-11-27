#include "UI/SRCWidgets.h"

#include "Widgets/Layout/SBackgroundBlur.h"
#include "Widgets/SOverlay.h"

using namespace RCUI;

// ------------------------------------------------------------------ canvas

void SRCCanvas::Construct(const FArguments& Args)
{
	DesiredSize = Args._DesiredSize;
	Painter = Args._Painter;
	OnHoverFn = Args._OnHover;
	OnPressFn = Args._OnPress;
	OnReleaseFn = Args._OnRelease;
	OnLeaveFn = Args._OnLeave;
	OnWheelFn = Args._OnWheel;
	// live data and animations: repaint every frame
	ForceVolatile(true);
}

int32 SRCCanvas::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
                         FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	if (!Painter) return LayerId;
	const FVector2D L = AllottedGeometry.GetLocalSize();
	const FPainter P(OutDrawElements, AllottedGeometry, LayerId, InWidgetStyle.GetColorAndOpacityTint().A);
	Painter(P, FVector2f(static_cast<float>(L.X), static_cast<float>(L.Y)));
	return P.End();
}

namespace
{
FVector2f LocalOf(const FGeometry& G, const FPointerEvent& E)
{
	const FVector2D L = G.AbsoluteToLocal(E.GetScreenSpacePosition());
	return FVector2f(static_cast<float>(L.X), static_cast<float>(L.Y));
}
} // namespace

FReply SRCCanvas::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (OnPressFn && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton && OnPressFn(LocalOf(MyGeometry, MouseEvent)))
	{
		bPressed = true;
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}
	return FReply::Unhandled();
}

FReply SRCCanvas::OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (bPressed && MouseEvent.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		bPressed = false;
		if (OnReleaseFn) OnReleaseFn(LocalOf(MyGeometry, MouseEvent));
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

FReply SRCCanvas::OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (!OnHoverFn) return FReply::Unhandled();
	OnHoverFn(LocalOf(MyGeometry, MouseEvent));
	return bPressed ? FReply::Handled() : FReply::Unhandled();
}

void SRCCanvas::OnMouseLeave(const FPointerEvent& MouseEvent)
{
	SLeafWidget::OnMouseLeave(MouseEvent);
	if (OnLeaveFn && !bPressed) OnLeaveFn();
}

FReply SRCCanvas::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (OnWheelFn && OnWheelFn(MouseEvent.GetWheelDelta())) return FReply::Handled();
	return FReply::Unhandled();
}

void SRCCanvas::OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent)
{
	SLeafWidget::OnMouseCaptureLost(CaptureLostEvent);
	bPressed = false;
}

// ------------------------------------------------------------------ glass

void SRCGlass::Construct(const FArguments& Args)
{
	Style = Args._Style;
	FadeAttr = Args._Fade;
	EdgeAttr = Args._EdgeColor;
	const float R = Style.Radius;
	ChildSlot
	[
		SNew(SBackgroundBlur)
		.Visibility(EVisibility::SelfHitTestInvisible)
		.BlurStrength(Style.Blur)
		.bApplyAlphaToBlur(true)
		.CornerRadius(FVector4(R, R, R, R))
		.Padding(FMargin(0.f))
		[
			SNew(SOverlay)
			+ SOverlay::Slot()
			[
				SNew(SRCCanvas).Painter([this](const FPainter& P, const FVector2f& S) { PaintDecor(P, S); })
			]
			+ SOverlay::Slot().Padding(Args._Padding)
			[
				Args._Content.Widget
			]
		]
	];
}

void SRCGlass::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (FadeAttr.IsSet() || FadeAttr.IsBound()) SetRenderOpacity(FMath::Clamp(FadeAttr.Get(), 0.f, 1.f));
}

void SRCGlass::PaintDecor(const FPainter& P, const FVector2f& S) const
{
	const float R = FMath::Min(Style.Radius, FMath::Min(S.X, S.Y) * 0.5f);
	const FLinearColor Edge = EdgeAttr.IsSet() || EdgeAttr.IsBound() ? EdgeAttr.Get() : Style.Edge;
	const float Px = P.Px();

	// tinted glass, a little darker towards the bottom
	P.Rounded(0, FVector2f::ZeroVector, S, R, Style.Fill);
	P.VGradient(1, FVector2f(0.f, S.Y * 0.5f), FVector2f(S.X, S.Y * 0.5f), FLinearColor::Transparent,
	            FLinearColor(0.f, 0.f, 0.02f, 0.18f), R);
	// sheen: light falling on the top of the pane
	P.VGradient(1, FVector2f::ZeroVector, FVector2f(S.X, FMath::Min(S.Y * 0.45f, 150.f)), Fade(FLinearColor::White, 0.085f),
	            Fade(FLinearColor::White, 0.f), R);

	// CRT lines (every third screen pixel), kept inside the rounded corners
	if (Style.bScanlines)
	{
		const float Step = 3.f * Px;
		for (float Y = Step; Y < S.Y - Px; Y += Step)
		{
			float Inset = 0.f;
			const float Dy = Y < R ? R - Y : (Y > S.Y - R ? Y - (S.Y - R) : 0.f);
			if (Dy > 0.f) Inset = R - FMath::Sqrt(FMath::Max(0.f, R * R - Dy * Dy));
			P.Box(2, FVector2f(Inset, Y), FVector2f(S.X - 2.f * Inset, Px), Fade(FLinearColor::White, 0.022f));
		}
	}

	// bright rim along the top edge and the neon outline
	P.HGradient3(3, FVector2f(R, Px), FVector2f(S.X - 2.f * R, Px), Fade(FLinearColor::White, 0.f), Fade(FLinearColor::White, 0.38f));
	P.Rounded(3, FVector2f::ZeroVector, S, R, FLinearColor::Transparent, Edge, 1.2f);

	if (Style.bBrackets && S.X > 80.f && S.Y > 60.f)
	{
		FLinearColor B = Edge;
		B.A = FMath::Min(1.f, Edge.A * 2.1f);
		P.Brackets(4, FVector2f::ZeroVector, S, FMath::Min(18.f, S.Y * 0.2f), 2.f, B, 5.f);
	}
	if (Style.Accent.A > 0.f && S.X > 2.f * R + 60.f)
	{
		P.Rounded(4, FVector2f(R + 4.f, -3.f), FVector2f(54.f, 8.f), 4.f, Fade(Style.Accent, 0.28f));
		P.Box(5, FVector2f(R + 8.f, -0.5f), FVector2f(46.f, 3.f), Style.Accent);
	}
}
