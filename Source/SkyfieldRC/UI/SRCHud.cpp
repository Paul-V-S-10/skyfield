// Skyfield RC - the flight HUD: telemetry, sticks, zoom window, messages, transmitter setup.
#include "UI/SRCScreens.h"

#include "Aircraft/RCAircraftPawn.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Game/RCGameMode.h"
#include "UI/SRCWidgets.h"
#include "View/RCCameraRig.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

using namespace RCUI;

namespace
{
FRCGlassStyle HudStyle()
{
	FRCGlassStyle S;
	S.Radius = 18.f;
	S.Blur = 12.f;
	S.Fill = Fade(Deep, 0.36f);
	return S;
}

FRCGlassStyle HudPill(float Radius = 22.f)
{
	FRCGlassStyle S = HudStyle();
	S.Radius = Radius;
	S.Accent = FLinearColor::Transparent;
	S.bBrackets = false;
	S.bScanlines = false;
	return S;
}

const TCHAR* ShortMode(ERCCameraMode M)
{
	switch (M)
	{
	case ERCCameraMode::Pilot: return TEXT("PILOT");
	case ERCCameraMode::Chase: return TEXT("CHASE");
	case ERCCameraMode::FPV: return TEXT("FPV");
	case ERCCameraMode::Orbit: return TEXT("ORBIT");
	case ERCCameraMode::Flyby: return TEXT("FLY-BY");
	default: return TEXT("");
	}
}

FPixelStyle ValueStyle(float Dot)
{
	FPixelStyle S = Pix(Dot, FLinearColor::White);
	S.Shadow = Fade(Magenta, 0.55f);
	S.ShadowOffset = FVector2f(0.45f, 0.45f);
	S.Glow = Fade(Cyan, 0.05f);
	return S;
}

bool Blink(double Now, double Period = 0.9) { return FMath::Fmod(Now, Period) < Period * 0.62; }

const FSlateFontInfo& ToastFont()
{
	static const FSlateFontInfo F = Font("Bold", 17);
	return F;
}

const FSlateFontInfo& InfoFont()
{
	static const FSlateFontInfo F = Font("Bold", 18);
	return F;
}

const FSlateFontInfo& StatusFont()
{
	static const FSlateFontInfo F = Font("Regular", 15);
	return F;
}
} // namespace

TSharedRef<SWidget> SRCRootUI::MakeHud()
{
	FRCGlassStyle ZoomStyle = HudPill(12.f);
	ZoomStyle.Blur = 0.f;
	ZoomStyle.Fill = Fade(Deep, 0.7f);

	return SNew(SOverlay)
		.Visibility_Lambda([this] {
			const ARCPlayerController* C = PC.Get();
			return C && (C->UIState == ERCUIState::Flying || C->UIState == ERCUIState::Paused) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		})

		// telemetry
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(FMargin(28.f, 0.f, 0.f, 28.f))
		[
			SNew(SRCGlass)
			.Style(HudStyle())
			.Padding(FMargin(22.f, 18.f, 22.f, 14.f))
			.Visibility_Lambda([this] { return HudPanelVisibility(); })
			[
				SNew(SRCCanvas)
				.DesiredSize_Lambda([this] { return FVector2D(470.0, TelemetryHeight()); })
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintTelemetry(P, S); })
			]
		]

		// sticks
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(FMargin(0.f, 0.f, 28.f, 28.f))
		[
			SNew(SRCGlass)
			.Style(HudStyle())
			.Padding(FMargin(18.f, 16.f, 18.f, 12.f))
			.Visibility_Lambda([this] { return HudPanelVisibility(); })
			[
				SNew(SRCCanvas)
				.DesiredSize(FVector2D(236.0, 134.0))
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintSticks(P, S); })
			]
		]

		// zoom window
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0.f, 28.f, 28.f, 0.f))
		[
			SNew(SRCGlass)
			.Style(ZoomStyle)
			.Padding(FMargin(5.f))
			.Visibility_Lambda([this] {
				const ARCPlayerController* C = PC.Get();
				const ARCCameraRig* Rig = C ? C->Rig() : nullptr;
				return Rig && Rig->IsInsetVisible() && Rig->InsetTexture() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
			})
			[
				SNew(SRCCanvas)
				.DesiredSize_Lambda([this] { return FVector2D(ZoomSize.X, ZoomSize.Y); })
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintZoom(P, S); })
			]
		]

		// status line (terrain / aircraft load problems)
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(FMargin(28.f, 28.f, 0.f, 0.f))
		[
			SNew(SRCGlass)
			.Style(HudPill())
			.EdgeColor(Fade(Red, 0.75f))
			.Padding(FMargin(16.f, 10.f))
			.Visibility_Lambda([this] {
				const ARCPlayerController* C = PC.Get();
				const ARCGameMode* GM = C ? C->GameMode() : nullptr;
				return GM && !GM->StatusMessage.IsEmpty() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
			})
			[
				SNew(SRCCanvas)
				.DesiredSize_Lambda([this] { return StatusSize(); })
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintStatus(P, S); })
			]
		]

		// toast
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin(0.f, 30.f, 0.f, 0.f))
		[
			SNew(SRCGlass)
			.Style(HudPill())
			.Padding(FMargin(22.f, 12.f))
			.Fade_Lambda([this] { return ToastAlpha(); })
			.Visibility_Lambda([this] { return ToastAlpha() > 0.f ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
			[
				SNew(SRCCanvas)
				.DesiredSize_Lambda([this] { return ToastSize(); })
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintToast(P, S); })
			]
		]

		// simulation paused with P
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(FMargin(0.f, 98.f, 0.f, 0.f))
		[
			SNew(SRCGlass)
			.Style(HudPill(20.f))
			.EdgeColor(Fade(Amber, 0.6f))
			.Padding(FMargin(18.f, 10.f))
			.Visibility_Lambda([this] {
				const ARCPlayerController* C = PC.Get();
				const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
				return Ac && Ac->bPaused && C->UIState == ERCUIState::Flying ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
			})
			[
				SNew(SRCCanvas)
				.DesiredSize(FVector2D(330.0, 20.0))
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintSimPaused(P, S); })
			]
		]

		// crash
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(FMargin(0.f, 0.f, 0.f, 250.f))
		[
			SNew(SVerticalBox)
			.Visibility_Lambda([this] {
				const ARCPlayerController* C = PC.Get();
				const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
				return Ac && Ac->State() == ERCFlightState::Crashed ? EVisibility::HitTestInvisible : EVisibility::Collapsed;
			})
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
			[
				SNew(SRCCanvas)
				.DesiredSize(FVector2D(640.0, 100.0))
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintCrash(P, S); })
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(FMargin(0.f, 8.f, 0.f, 0.f))
			[
				SNew(SRCGlass)
				.Style(HudPill(24.f))
				.EdgeColor(Fade(Red, 0.7f))
				.Padding(FMargin(26.f, 14.f))
				[
					SNew(SRCCanvas)
					.DesiredSize_Lambda([this] { return CrashInfoSize(); })
					.Painter([this](const FPainter& P, const FVector2f& S) { PaintCrashInfo(P, S); })
				]
			]
		]

		// transmitter calibration / stick detection
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SRCGlass)
			.Style(HudStyle())
			.EdgeColor(Fade(Amber, 0.65f))
			.Padding(FMargin(28.f, 24.f))
			.Visibility_Lambda([this] {
				const ARCPlayerController* C = PC.Get();
				return C && C->UIState == ERCUIState::Flying && (C->Input.IsCalibrating() || C->Input.IsDetecting()) ? EVisibility::SelfHitTestInvisible
				                                                                                                     : EVisibility::Collapsed;
			})
			[
				SNew(SRCCanvas)
				.DesiredSize(FVector2D(660.0, 196.0))
				.Painter([this](const FPainter& P, const FVector2f& S) { PaintCalibration(P, S); })
			]
		]

		// key hints for the first seconds of a flight
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(FMargin(0.f, 0.f, 0.f, 30.f))
		[
			SNew(SRCGlass)
			.Style(HudPill(24.f))
			.Padding(FMargin(22.f, 11.f))
			.Fade_Lambda([this] { return FlightHintAlpha(); })
			.Visibility_Lambda([this] { return FlightHintAlpha() > 0.f ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; })
			[
				SNew(SRCCanvas)
				.DesiredSize(FVector2D(600.0, 26.0))
				.Painter([this](const FPainter& P, const FVector2f& S) {
					PaintHints(P, S, {{TEXT("ESC"), TEXT("MENU")}, {TEXT("F1"), TEXT("CONTROLS")}, {TEXT("R"), TEXT("RESET")}, {TEXT("C"), TEXT("CAMERA")}, {TEXT("H"), TEXT("HUD")}});
				})
			]
		];
}

void SRCRootUI::TickHud()
{
	ARCPlayerController* C = PC.Get();
	ARCCameraRig* Rig = C ? C->Rig() : nullptr;
	if (Rig)
	{
		// the zoom window renders at exactly its size on screen
		const float W = FMath::Clamp(0.24f * Screen.X, 240.f, 440.f);
		ZoomSize = FVector2f(FMath::RoundToFloat(W), FMath::RoundToFloat(W * 0.62f));
		Rig->SetInsetRect(FVector2D(ZoomSize.X * ScreenScale, ZoomSize.Y * ScreenScale));
		if (UTextureRenderTarget2D* T = Rig->InsetTexture())
		{
			if (ZoomBrush.GetResourceObject() != T) ZoomBrush.SetResourceObject(T);
			ZoomBrush.DrawAs = ESlateBrushDrawType::Image;
			ZoomBrush.ImageSize = FVector2D(ZoomSize.X, ZoomSize.Y);
		}
	}
	const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
	const bool bCrashed = Ac && Ac->State() == ERCFlightState::Crashed;
	if (bCrashed && !bWasCrashed) CrashSeen = Now;
	bWasCrashed = bCrashed;
}

EVisibility SRCRootUI::HudPanelVisibility() const
{
	const ARCPlayerController* C = PC.Get();
	const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
	return C && !C->bHideHud && Ac && Ac->HasAircraft() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
}

float SRCRootUI::TelemetryHeight() const
{
	const ARCPlayerController* C = PC.Get();
	const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
	return Ac && Ac->HasMotor() ? 206.f : 180.f;
}

float SRCRootUI::ToastAlpha() const
{
	const ARCPlayerController* C = PC.Get();
	if (!C || C->Toast.IsEmpty()) return 0.f;
	const float T = static_cast<float>(Now - C->ToastTime);
	if (T < 0.f || T > 2.6f) return 0.f;
	return FMath::Min(T / 0.12f, 1.f) * FMath::Clamp((2.6f - T) / 0.45f, 0.f, 1.f);
}

FVector2D SRCRootUI::ToastSize() const
{
	const ARCPlayerController* C = PC.Get();
	const FVector2f S = C ? Measure(C->Toast, ToastFont()) : FVector2f::ZeroVector;
	return FVector2D(S.X + 30.0, 26.0);
}

FVector2D SRCRootUI::CrashInfoSize() const
{
	const ARCPlayerController* C = PC.Get();
	const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
	const FVector2f S = Ac ? Measure(Ac->CrashInfo(), InfoFont()) : FVector2f::ZeroVector;
	return FVector2D(FMath::Max(S.X, 260.f), 56.0);
}

FVector2D SRCRootUI::StatusSize() const
{
	const ARCPlayerController* C = PC.Get();
	const ARCGameMode* GM = C ? C->GameMode() : nullptr;
	const FVector2f S = GM ? Measure(GM->StatusMessage, StatusFont()) : FVector2f::ZeroVector;
	return FVector2D(S.X + 36.0, 24.0);
}

float SRCRootUI::FlightHintAlpha() const
{
	const ARCPlayerController* C = PC.Get();
	if (!C || C->UIState != ERCUIState::Flying || C->bHideHud || C->bShowControls) return 0.f;
	const float T = static_cast<float>(Now - C->FlightStartTime);
	if (T < 0.4f || T > 10.f) return 0.f;
	return FMath::Min((T - 0.4f) / 0.4f, 1.f) * FMath::Clamp((10.f - T) / 1.f, 0.f, 1.f);
}

void SRCRootUI::PaintTelemetry(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
	const ARCGameMode* GM = C ? C->GameMode() : nullptr;
	if (!Ac || !GM || !Ac->HasAircraft()) return;
	const FRCInputProcessor& In = C->Input;
	const ARCCameraRig* Rig = C->Rig();

	// name, setup, camera
	const FString Mode = Rig ? ShortMode(Rig->GetMode()) : TEXT("");
	const float ChipW = PixelSize(Mode, 2.f).X + 22.f;
	P.Rounded(1, FVector2f(S.X - ChipW, 0.f), FVector2f(ChipW, 22.f), 11.f, Fade(Cyan, 0.1f), Fade(Cyan, 0.55f), 1.f);
	P.Pixel(2, FVector2f(S.X - ChipW + 11.f, 4.f), Mode, Pix(2.f, Cyan));
	const FString Name = Ac->Entry().Name.ToUpper();
	const float NameDot = PixelSize(Name, 3.f).X <= S.X - ChipW - 20.f ? 3.f : 2.f;
	FPixelStyle NS = Pix(NameDot, FLinearColor::White);
	NS.Bottom = Cyan;
	NS.Shadow = Fade(Magenta, 0.6f);
	NS.ShadowOffset = FVector2f(0.5f, 0.5f);
	const float NameW = P.Pixel(2, FVector2f(0.f, NameDot == 3.f ? 0.f : 4.f), Name, NS).X;
	if (Ac->ConfigNames().Num() > 1 && Ac->ConfigNames().IsValidIndex(Ac->ConfigIndex()))
	{
		const FString Cfg = Ac->ConfigNames()[Ac->ConfigIndex()];
		if (NameW + 12.f + Measure(Cfg, Font("Regular", 13)).X < S.X - ChipW - 10.f) P.Text(2, FVector2f(NameW + 12.f, 2.f), Cfg, Font("Regular", 13), Dim);
	}

	// big readouts
	const double Dist = FVector::Dist(Ac->GetActorLocation(), GM->PilotEyeUE()) / 100.0;
	struct FReadout
	{
		const TCHAR* Label;
		FString Value;
		const TCHAR* Unit;
	};
	const FReadout Read[] = {
		{TEXT("SPEED"), FString::Printf(TEXT("%03d"), FMath::Clamp(FMath::RoundToInt32(Ac->AirspeedMs() * 3.6), 0, 999)), TEXT("KM/H")},
		{TEXT("HEIGHT"), FString::Printf(TEXT("%03d"), FMath::Clamp(FMath::RoundToInt32(Ac->HeightAglM()), 0, 999)), TEXT("M")},
		{TEXT("DISTANCE"), FString::Printf(TEXT("%03d"), FMath::Clamp(FMath::RoundToInt32(Dist), 0, 9999)), TEXT("M")},
	};
	for (int32 i = 0; i < 3; ++i)
	{
		const float X = i * 160.f;
		P.Pixel(2, FVector2f(X, 36.f), Read[i].Label, Pix(2.f, Dim));
		const float VW = P.Pixel(2, FVector2f(X, 54.f), Read[i].Value, ValueStyle(5.f)).X;
		P.Pixel(2, FVector2f(X + VW + 7.f, 75.f), Read[i].Unit, Pix(2.f, Dim));
	}
	P.HGradient(1, FVector2f(0.f, 102.f), FVector2f(S.X, 1.f), Fade(Cyan, 0.45f), Fade(Cyan, 0.f));

	float Y = 114.f;
	const FSlateFontInfo Small = Font("Regular", 14);
	if (Ac->HasMotor())
	{
		const float Thr = FMath::Clamp(In.Sticks.Throttle, 0.f, 1.f);
		P.Pixel(2, FVector2f(0.f, Y + 1.f), TEXT("THR"), Pix(2.f, Dim));
		P.Segments(1, FVector2f(44.f, Y), FVector2f(196.f, 14.f), 16, Thr, Cyan, Magenta);
		P.Pixel(2, FVector2f(296.f, Y + 1.f), FString::Printf(TEXT("%d%%"), FMath::RoundToInt32(Thr * 100.f)), Pix(2.f, Ink), 1.f);
		P.Text(2, FVector2f(S.X, Y - 3.f), FString::Printf(TEXT("%.0f rpm"), Ac->PropRpm()), Small, Dim, 1.f);
		Y += 26.f;
		const float Bat = FMath::Clamp(static_cast<float>(Ac->BatteryLeft()), 0.f, 1.f);
		const FLinearColor BatHi = Bat > 0.5f ? Lime : Bat > 0.2f ? Amber : Red;
		const bool bShow = Bat > 0.2f || Blink(Now, 0.7);
		P.Pixel(2, FVector2f(0.f, Y + 1.f), TEXT("BAT"), Pix(2.f, Dim));
		P.Segments(1, FVector2f(44.f, Y), FVector2f(196.f, 14.f), 16, bShow ? Bat : 0.f, Fade(BatHi, 0.75f), BatHi);
		P.Pixel(2, FVector2f(296.f, Y + 1.f), FString::Printf(TEXT("%d%%"), FMath::RoundToInt32(Bat * 100.f)), Pix(2.f, Ink), 1.f);
		P.Text(2, FVector2f(S.X, Y - 3.f), FString::Printf(TEXT("%.1f A"), Ac->MotorCurrentA()), Small, Dim, 1.f);
		Y += 26.f;
	}
	else
	{
		// gliders: the vario
		const float Climb = static_cast<float>(Ac->VelocityUE().Z / 100.0);
		P.Pixel(2, FVector2f(0.f, Y + 1.f), TEXT("VARIO"), Pix(2.f, Dim));
		P.CentreSegments(1, FVector2f(56.f, Y), FVector2f(184.f, 14.f), 16, Climb / 4.f, Lime, Magenta);
		P.Pixel(2, FVector2f(320.f, Y + 1.f), FString::Printf(TEXT("%+.1f M/S"), Climb), Pix(2.f, Climb >= 0.f ? Lime : Magenta), 1.f);
		Y += 26.f;
	}

	// wind: the arrow shows where it blows to, as seen from this camera
	{
		const float CamYaw = Rig ? static_cast<float>(Rig->GetActorRotation().Yaw) : 0.f;
		const float Rel = FMath::DegreesToRadians(GM->WindDirection + 180.f - CamYaw);
		const FVector2f Dir(FMath::Sin(Rel), -FMath::Cos(Rel));
		const FVector2f Ctr(9.f, Y + 8.f);
		const FVector2f Tip = Ctr + Dir * 8.f;
		const FVector2f Side(-Dir.Y, Dir.X);
		if (GM->WindSpeed > 0.05f)
		{
			P.Lines(2, {Ctr - Dir * 8.f, Tip}, Cyan, 2.f);
			P.Lines(2, {Tip - Dir * 5.f + Side * 4.f, Tip, Tip - Dir * 5.f - Side * 4.f}, Cyan, 2.f);
		}
		else P.Rounded(2, Ctr - FVector2f(3.f, 3.f), FVector2f(6.f, 6.f), 3.f, Cyan);
		P.Text(2, FVector2f(28.f, Y - 3.f), FString::Printf(TEXT("%.1f m/s from %.0f°"), GM->WindSpeed, GM->WindDirection), Small, Ink);
		P.Pixel(2, FVector2f(S.X, Y + 1.f), FString::Printf(TEXT("TURB %.1f · THERMALS %s"), GM->Turbulence, GM->bThermals ? TEXT("ON") : TEXT("OFF")),
		        Pix(2.f, Dim), 1.f);
		Y += 28.f;
	}

	// input, launch, place
	static const TCHAR* LaunchNames[] = {TEXT("AUTO"), TEXT("HAND"), TEXT("RUNWAY"), TEXT("AIR")};
	FString Src = In.Source == ERCInputSource::Joystick ? TEXT("TX ") + In.Joy.Name.Left(18).ToUpper()
	                                                    : FString(In.Joy.bConnected ? TEXT("KEYBOARD (MOVE A STICK FOR THE TX)") : TEXT("KEYBOARD"));
	if (In.Source == ERCInputSource::Phone)
	{
		const FRCPhoneLink& Ph = C->Phone;
		Src = In.bFailsafe ? FString(TEXT("PHONE LOST - FAILSAFE"))
		                   : FString::Printf(TEXT("PHONE %s %d MS"), *Ph.DeviceName().Left(16).ToUpper(), FMath::RoundToInt32(Ph.RoundTripMs()));
	}
	P.Pixel(2, FVector2f(0.f, Y + 2.f),
	        FString::Printf(TEXT("%s · LAUNCH %s · %s"), *Src, LaunchNames[static_cast<int32>(GM->LaunchMode)],
	                        GM->Location == ERCLocation::Ridge ? TEXT("RIDGE") : TEXT("AIRFIELD")),
	        Pix(2.f, Faint));
}

void SRCRootUI::PaintSticks(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	if (!C) return;
	const FRCSticks& Raw = C->Input.Raw;
	const float Sz = 104.f;
	struct FGimbal
	{
		float H, V;
		const TCHAR* Label;
	};
	const FGimbal G[] = {
		{Raw.Yaw, Raw.Throttle * 2.f - 1.f, TEXT("RUD · THR")},
		{Raw.Roll, -Raw.Pitch, TEXT("AIL · ELE")},
	};
	const float Px = P.Px();
	for (int32 i = 0; i < 2; ++i)
	{
		const FVector2f Pos(i * (Sz + 28.f), 0.f);
		const FVector2f Ctr = Pos + FVector2f(Sz, Sz) * 0.5f;
		P.Rounded(0, Pos, FVector2f(Sz, Sz), 14.f, Fade(FLinearColor::White, 0.04f), Fade(Cyan, 0.32f), 1.f);
		P.Box(1, FVector2f(Ctr.X - Px * 0.5f, Pos.Y + 10.f), FVector2f(Px, Sz - 20.f), Fade(FLinearColor::White, 0.14f));
		P.Box(1, FVector2f(Pos.X + 10.f, Ctr.Y - Px * 0.5f), FVector2f(Sz - 20.f, Px), Fade(FLinearColor::White, 0.14f));
		P.Rounded(1, Ctr - FVector2f(20.f, 20.f), FVector2f(40.f, 40.f), 20.f, FLinearColor::Transparent, Fade(FLinearColor::White, 0.1f), 1.f);
		const FVector2f D = Ctr + FVector2f(FMath::Clamp(G[i].H, -1.f, 1.f), -FMath::Clamp(G[i].V, -1.f, 1.f)) * (Sz * 0.5f - 12.f);
		P.Lines(1, {Ctr, D}, Fade(Cyan, 0.35f), 1.5f);
		P.Rounded(2, D - FVector2f(12.f, 12.f), FVector2f(24.f, 24.f), 12.f, Fade(Cyan, 0.22f));
		P.Rounded(3, D - FVector2f(6.f, 6.f), FVector2f(12.f, 12.f), 6.f, Cyan);
		P.Rounded(4, D - FVector2f(3.f, 4.f), FVector2f(4.f, 4.f), 2.f, Fade(FLinearColor::White, 0.8f));
		P.Pixel(2, FVector2f(Ctr.X, Sz + 12.f), G[i].Label, Pix(2.f, Dim), 0.5f);
	}
}

void SRCRootUI::PaintZoom(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	const ARCCameraRig* Rig = C ? C->Rig() : nullptr;
	if (!Rig || !ZoomBrush.GetResourceObject()) return;
	P.Image(0, FVector2f::ZeroVector, S, &ZoomBrush, ESlateDrawEffect::IgnoreTextureAlpha);
	P.Brackets(1, FVector2f::ZeroVector, S, 18.f, 2.f, Fade(Cyan, 0.9f), 6.f);
	const FString Label = FString::Printf(TEXT("ZOOM %.0f×"), Rig->InsetZoom());
	const float W = PixelSize(Label, 2.f).X + 20.f;
	P.Rounded(1, FVector2f(12.f, 12.f), FVector2f(W, 22.f), 11.f, Fade(Deep, 0.7f), Fade(Amber, 0.5f), 1.f);
	P.Pixel(2, FVector2f(22.f, 16.f), Label, Pix(2.f, Amber));
}

void SRCRootUI::PaintToast(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	if (!C) return;
	P.Pixel(0, FVector2f(0.f, (S.Y - 14.f) * 0.5f), TEXT("►"), Pix(2.f, Cyan));
	const FVector2f TS = Measure(C->Toast, ToastFont());
	P.Text(0, FVector2f(30.f, (S.Y - TS.Y) * 0.5f), C->Toast, ToastFont(), Ink);
}

void SRCRootUI::PaintCrash(const FPainter& P0, const FVector2f& S) const
{
	const float T = static_cast<float>(Now - CrashSeen);
	FPainter P = P0;
	P.Opacity *= FMath::Clamp(T / 0.12f, 0.f, 1.f);
	const float Dot = 11.f;
	FPixelStyle St = Pix(Dot, FLinearColor::White);
	St.Bottom = Hex(0xFFB3C0);
	St.Shadow = Fade(Red, 0.9f);
	St.ShadowOffset = FVector2f(0.6f, 0.45f);
	St.Glow = Fade(Red, 0.08f);
	St.Gap = 0.08f;
	// glitches hard on impact, then now and then
	St.Jitter = T < 0.7f ? (1.f - T / 0.7f) * 2.f : (FMath::Fmod(Now, 2.7) < 0.09 ? 1.f : 0.f);
	St.Seed = static_cast<int32>(Now * 24.0);
	const FString Word = TEXT("CRASH");
	const FVector2f WS = PixelSize(Word, Dot);
	const FVector2f Pos((S.X - WS.X) * 0.5f, (S.Y - WS.Y) * 0.5f);
	P.Pixel(0, Pos - FVector2f(Dot * 0.5f, 0.f), Word, Pix(Dot, Fade(Cyan, 0.4f))); // RGB split
	P.Pixel(3, Pos, Word, St);
}

void SRCRootUI::PaintCrashInfo(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	const ARCAircraftPawn* Ac = C ? C->Aircraft() : nullptr;
	if (!Ac) return;
	P.Text(0, FVector2f(S.X * 0.5f, 0.f), Ac->CrashInfo(), InfoFont(), Ink, 0.5f);
	if (Ac->bAutoReset)
	{
		const int32 Dots = static_cast<int32>(FMath::Fmod(Now * 3.0, 4.0));
		P.Pixel(0, FVector2f(S.X * 0.5f, 36.f), FString(TEXT("RESETTING")) + FString::ChrN(Dots, TEXT('.')), Pix(2.f, Amber), 0.5f);
	}
	else
	{
		const float CapW = KeyCapWidth(TEXT("R"), 22.f);
		const float LW = PixelSize(TEXT("TO RESET"), 2.f).X;
		const float X = (S.X - CapW - 10.f - LW) * 0.5f;
		P.KeyCap(0, FVector2f(X, 30.f), TEXT("R"), 22.f);
		P.Pixel(0, FVector2f(X + CapW + 10.f, 34.f), TEXT("TO RESET"), Pix(2.f, Amber));
	}
}

void SRCRootUI::PaintStatus(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	const ARCGameMode* GM = C ? C->GameMode() : nullptr;
	if (!GM) return;
	P.Rounded(0, FVector2f(0.f, (S.Y - 22.f) * 0.5f), FVector2f(22.f, 22.f), 11.f, Red);
	P.Pixel(1, FVector2f(11.f, (S.Y - 14.f) * 0.5f), TEXT("!"), Pix(2.f, FLinearColor::White), 0.5f);
	const FVector2f TS = Measure(GM->StatusMessage, StatusFont());
	P.Text(1, FVector2f(36.f, (S.Y - TS.Y) * 0.5f), GM->StatusMessage, StatusFont(), Ink);
}

void SRCRootUI::PaintSimPaused(const FPainter& P, const FVector2f& S) const
{
	if (Blink(Now, 1.2))
	{
		P.Rounded(0, FVector2f(0.f, 3.f), FVector2f(5.f, 14.f), 2.f, Amber);
		P.Rounded(0, FVector2f(8.f, 3.f), FVector2f(5.f, 14.f), 2.f, Amber);
	}
	P.Pixel(0, FVector2f(26.f, 3.f), TEXT("SIMULATION PAUSED · P TO RUN"), Pix(2.f, Amber));
}

void SRCRootUI::PaintCalibration(const FPainter& P, const FVector2f& S) const
{
	const ARCPlayerController* C = PC.Get();
	if (!C) return;
	const FRCInputProcessor& In = C->Input;
	FPixelStyle T = Pix(3.f, Amber);
	T.Shadow = Fade(Magenta, 0.6f);
	T.ShadowOffset = FVector2f(0.5f, 0.5f);
	const FSlateFontInfo Body = Font("Regular", 15);
	if (In.IsCalibrating())
	{
		P.Pixel(1, FVector2f::ZeroVector, TEXT("CALIBRATE THE TRANSMITTER"), T);
		P.Text(1, FVector2f(0.f, 36.f), TEXT("Move every stick and switch to both ends of its travel,"), Body, Ink);
		P.Text(1, FVector2f(0.f, 58.f), TEXT("then let the sticks centre and press Enter (or F5). Esc cancels."), Body, Ink);
	}
	else
	{
		P.Pixel(1, FVector2f::ZeroVector, FString(TEXT("DETECT: ")) + FString(FRCInputProcessor::ChannelName(In.DetectingChannel())).ToUpper(), T);
		P.Text(1, FVector2f(0.f, 36.f), FRCInputProcessor::DetectPrompt(In.DetectingChannel()), Body, Ink);
		P.Text(1, FVector2f(0.f, 58.f), TEXT("Esc cancels."), Body, Dim);
	}
	const int32 N = FRCJoystickState::MaxAxes;
	const float Gap = 14.f;
	const float BarW = (S.X - Gap * (N - 1)) / N;
	for (int32 i = 0; i < N; ++i)
	{
		const float X = i * (BarW + Gap);
		P.CentreSegments(1, FVector2f(X, 120.f), FVector2f(BarW, 14.f), 10, In.Joy.Axes[i], Amber, Amber);
		P.Pixel(2, FVector2f(X + BarW * 0.5f, 146.f), FString::Printf(TEXT("AXIS %d"), i + 1), Pix(2.f, Dim), 0.5f);
		P.Pixel(2, FVector2f(X + BarW * 0.5f, 166.f), FString::Printf(TEXT("%+.2f"), In.Joy.Axes[i]), Pix(2.f, Faint), 0.5f);
	}
}
