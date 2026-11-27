// Skyfield RC - building blocks of the Slate UI: a custom-painted canvas (with optional
// mouse handling) and the frosted-glass panel every screen is made of.
#pragma once

#include "CoreMinimal.h"
#include "UI/RCUIStyle.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

using FRCPaintFn = TFunction<void(const RCUI::FPainter&, const FVector2f&)>;
using FRCPointFn = TFunction<void(const FVector2f&)>;
using FRCPressFn = TFunction<bool(const FVector2f&)>;
using FRCWheelFn = TFunction<bool(float)>;
using FRCVoidFn = TFunction<void()>;

/** A leaf widget drawn by a painter function; mouse handlers make it clickable. */
class SRCCanvas : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SRCCanvas) : _DesiredSize(FVector2D(0.0, 0.0)) { _Visibility = EVisibility::HitTestInvisible; }
		SLATE_ATTRIBUTE(FVector2D, DesiredSize)
		SLATE_ARGUMENT(FRCPaintFn, Painter)
		/** Mouse moved over the widget (or anywhere while pressed): local position. */
		SLATE_ARGUMENT(FRCPointFn, OnHover)
		/** Left button down: return true to take it (the widget then gets the moves until release). */
		SLATE_ARGUMENT(FRCPressFn, OnPress)
		SLATE_ARGUMENT(FRCPointFn, OnRelease)
		SLATE_ARGUMENT(FRCVoidFn, OnLeave)
		/** Wheel delta (+ = away from the user); return true when used. */
		SLATE_ARGUMENT(FRCWheelFn, OnWheel)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
	                      FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return DesiredSize.Get(); }
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseLeave(const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;

private:
	TAttribute<FVector2D> DesiredSize;
	FRCPaintFn Painter;
	FRCPointFn OnHoverFn;
	FRCPressFn OnPressFn;
	FRCPointFn OnReleaseFn;
	FRCVoidFn OnLeaveFn;
	FRCWheelFn OnWheelFn;
	bool bPressed = false;
};

struct FRCGlassStyle
{
	float Radius = 18.f;
	float Blur = 16.f;
	FLinearColor Fill = RCUI::Fade(RCUI::Deep, 0.46f);
	FLinearColor Edge = RCUI::Fade(RCUI::Cyan, 0.42f);
	/** Short neon tab on the top edge (A = 0: none). */
	FLinearColor Accent = RCUI::Magenta;
	bool bBrackets = true;
	bool bScanlines = true;
};

/** Frosted glass: blurs what is behind it, then tint, sheen, CRT lines, neon edge and corner brackets. */
class SRCGlass : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SRCGlass) : _Padding(FMargin(20.f)), _Fade(1.f) { _Visibility = EVisibility::SelfHitTestInvisible; }
		SLATE_DEFAULT_SLOT(FArguments, Content)
		SLATE_ARGUMENT(FRCGlassStyle, Style)
		SLATE_ARGUMENT(FMargin, Padding)
		/** Opacity of the whole panel (fades in and out). */
		SLATE_ATTRIBUTE(float, Fade)
		/** Overrides the style's edge colour (e.g. red for a warning). */
		SLATE_ATTRIBUTE(FLinearColor, EdgeColor)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	void PaintDecor(const RCUI::FPainter& P, const FVector2f& S) const;

	FRCGlassStyle Style;
	TAttribute<float> FadeAttr;
	TAttribute<FLinearColor> EdgeAttr;
};
