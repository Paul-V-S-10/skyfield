// Skyfield RC - the game's Slate UI, retro arcade lettering on frosted glass:
//   title screen   logo, main menu, music
//   hangar         choose the aircraft: live model on a turntable, a stats card, swipe to browse
//   pause menu     Esc in flight
//   controls sheet F1 / CONTROLS
//   flight HUD     telemetry, sticks, zoom window, messages, transmitter setup
// The player controller (Game/RCPlayerController) owns the state; this only draws it and
// forwards clicks.
#pragma once

#include "CoreMinimal.h"
#include "Game/RCPlayerController.h"
#include "Styling/SlateBrush.h"
#include "UI/RCUIStyle.h"
#include "Widgets/SCompoundWidget.h"

/** A key hint: key cap + what it does. */
struct FRCHint
{
	FString Key;
	FString Label;
};

class SRCRootUI : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SRCRootUI) { _Visibility = EVisibility::SelfHitTestInvisible; }
		SLATE_ARGUMENT(TWeakObjectPtr<ARCPlayerController>, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TWeakObjectPtr<ARCPlayerController> PC;
	double Now = 0;                               ///< real seconds (animations)
	FVector2f Screen = FVector2f(1920.f, 1080.f); ///< viewport in Slate units
	float ScreenScale = 1.f;                      ///< pixels per Slate unit
	float MenuSelY = 0.f;                         ///< animated menu highlight, rows

	EVisibility VisibleIn(ERCUIState State) const;
	float Intro(float Seconds = 0.35f) const; ///< 0 -> 1 after the last screen change

	// ---- screens (SRCMenus.cpp)
	TSharedRef<SWidget> MakeBackdrop();
	TSharedRef<SWidget> MakeTitle();
	TSharedRef<SWidget> MakeHangar();
	TSharedRef<SWidget> MakePause();
	TSharedRef<SWidget> MakeControls();
	TSharedRef<SWidget> MakePhone();
	TSharedRef<SWidget> MakeTransition();
	TSharedRef<SWidget> MakeMenuList(float RowH);

	void PaintBackdrop(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintLogo(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintTitleInfo(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintHints(const RCUI::FPainter& P, const FVector2f& S, const TArray<FRCHint>& Items) const;
	void PaintMenu(const RCUI::FPainter& P, const FVector2f& S, float RowH) const;
	void PaintPauseHeader(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintSteps(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintStage(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintCard(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintBack(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintControls(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintPhone(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintTransition(const RCUI::FPainter& P, const FVector2f& S) const;

	// hangar hit areas (shared by painting and clicks)
	enum EHit : int32
	{
		HitNone = -1,
		HitPrev = 0,
		HitNext = 1,
		HitFly = 2,
		HitSetupPrev = 3,
		HitSetupNext = 4,
		HitBack = 5,
		HitDot0 = 100 ///< + aircraft index
	};
	int32 StageHit(const FVector2f& L, const FVector2f& S) const;
	int32 CardHit(const FVector2f& L, const FVector2f& S) const;
	void SetHover(int32 Hit);
	int32 Hover = HitNone;
	int32 PressHit = HitNone;
	int32 PressRow = -1;
	bool bDragging = false;
	float DragX = 0.f;
	mutable FVector2f StageSize = FVector2f::ZeroVector;
	mutable FVector2f CardSize = FVector2f::ZeroVector;
	mutable FString DescKey;
	mutable TArray<FString> DescLines;

	// ---- flight HUD (SRCHud.cpp)
	TSharedRef<SWidget> MakeHud();
	void TickHud();
	EVisibility HudPanelVisibility() const;
	float TelemetryHeight() const;
	FVector2D ToastSize() const;
	float ToastAlpha() const;
	FVector2D CrashInfoSize() const;
	FVector2D StatusSize() const;
	float FlightHintAlpha() const;
	void PaintTelemetry(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintSticks(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintZoom(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintToast(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintCrash(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintCrashInfo(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintStatus(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintCalibration(const RCUI::FPainter& P, const FVector2f& S) const;
	void PaintSimPaused(const RCUI::FPainter& P, const FVector2f& S) const;
	FVector2f ZoomSize = FVector2f(400.f, 248.f);
	FSlateBrush ZoomBrush;
	double CrashSeen = -100;
	bool bWasCrashed = false;
};
