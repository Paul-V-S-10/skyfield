#include "View/RCCameraRig.h"

#include "Aircraft/RCAircraftPawn.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Game/RCGameMode.h"

namespace
{
double RCExpK(double Rate, double Dt) { return 1.0 - FMath::Exp(-Rate * Dt); }

/** Vertical -> horizontal field of view (Unreal cameras use horizontal FOV). */
double RCHFov(double VFovDeg, double Aspect)
{
	return FMath::RadiansToDegrees(2.0 * FMath::Atan(FMath::Tan(FMath::DegreesToRadians(VFovDeg) * 0.5) * Aspect));
}
} // namespace

ARCCameraRig::ARCCameraRig()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	RootComponent = Camera;
	Camera->bConstrainAspectRatio = false;
	Camera->SetFieldOfView(70.f);

	InsetCapture = CreateDefaultSubobject<USceneCaptureComponent2D>(TEXT("ZoomWindow"));
	InsetCapture->SetupAttachment(Camera);
	InsetCapture->SetUsingAbsoluteLocation(true);
	InsetCapture->SetUsingAbsoluteRotation(true);
	InsetCapture->CaptureSource = ESceneCaptureSource::SCS_FinalColorLDR;
	InsetCapture->bCaptureEveryFrame = false;
	InsetCapture->bCaptureOnMovement = false;
	// keeps temporal anti-aliasing / exposure history between frames
	InsetCapture->bAlwaysPersistRenderingState = true;
}

const TCHAR* ARCCameraRig::ModeName(ERCCameraMode M)
{
	switch (M)
	{
	case ERCCameraMode::Pilot: return TEXT("Pilot (line of sight)");
	case ERCCameraMode::Chase: return TEXT("Chase");
	case ERCCameraMode::FPV: return TEXT("FPV / cockpit");
	case ERCCameraMode::Orbit: return TEXT("Orbit (drag with the mouse)");
	case ERCCameraMode::Flyby: return TEXT("Fly-by");
	default: return TEXT("");
	}
}

void ARCCameraRig::SetTarget(ARCAircraftPawn* InTarget)
{
	Target = InTarget;
	if (Target) AddTickPrerequisiteActor(Target);
	bInitialised = false;
}

void ARCCameraRig::SetMode(ERCCameraMode InMode)
{
	Mode = InMode;
	bInitialised = false;
}

void ARCCameraRig::SetShowroom(ERCShowroom S)
{
	if (S == Showroom) return;
	// coming back from the menus: the flight cameras start afresh
	if (S == ERCShowroom::Off) bInitialised = false;
	else if (Showroom == ERCShowroom::Off) bShowInit = false;
	Showroom = S;
}

void ARCCameraRig::UpdateShowroom(float Dt)
{
	const bool bHangar = Showroom == ERCShowroom::Hangar;
	const FVector T = Target->GetActorLocation();
	const double Span = FMath::Max(0.3, Target->Spec().Span);
	// framing: the hangar shows the model large left of the card, the title wide right of the menu
	const double WantDist = bHangar ? FMath::Max(1.0, 0.35 + Span * 1.7) : FMath::Max(3.0, 1.6 + Span * 2.6);
	const double WantPitch = bHangar ? 0.13 : 0.09;
	const double WantX = bHangar ? 0.37 : 0.67; // where the model sits on the screen, 0 = left edge
	const double WantY = bHangar ? 0.55 : 0.60;
	const double K = bShowInit ? RCExpK(2.2, Dt) : 1.0;
	ShowDist += (WantDist - ShowDist) * K;
	ShowPitch += (WantPitch - ShowPitch) * K;
	ShowX += (WantX - ShowX) * K;
	ShowY += (WantY - ShowY) * K;
	ShowYaw += Dt * (bHangar ? 0.2 : 0.07); // slow turntable

	const FVector Off(-FMath::Cos(ShowYaw) * FMath::Cos(ShowPitch), FMath::Sin(ShowYaw) * FMath::Cos(ShowPitch), FMath::Sin(ShowPitch));
	FVector Pos = T + Off * ShowDist * 100.0;
	const double G = GroundCm(Pos) + 35.0;
	if (Pos.Z < G) Pos.Z = G;
	const double VFovDeg = bHangar ? 34.0 : 40.0;
	SetVerticalFov(VFovDeg, Dt, true);
	// aim past the model so it appears at (ShowX, ShowY) instead of the centre
	const double HalfH = FMath::DegreesToRadians(static_cast<double>(Camera->FieldOfView)) * 0.5;
	const double HalfV = FMath::DegreesToRadians(VFovDeg) * 0.5;
	FRotator R = (T - Pos).Rotation();
	R.Yaw += FMath::RadiansToDegrees(FMath::Atan((0.5 - ShowX) * 2.0 * FMath::Tan(HalfH)));
	R.Pitch += FMath::RadiansToDegrees(FMath::Atan((ShowY - 0.5) * 2.0 * FMath::Tan(HalfV)));
	SetActorLocationAndRotation(Pos, R);
	bShowInit = true;
}

void ARCCameraRig::AddZoom(float WheelDelta)
{
	if (Mode == ERCCameraMode::Orbit) OrbitDist = FMath::Clamp(OrbitDist * FMath::Exp(-WheelDelta * 0.12), 1.0, 200.0);
	else UserZoom = FMath::Clamp(UserZoom * FMath::Exp(WheelDelta * 0.12f), 0.4f, 4.f);
}

void ARCCameraRig::AddOrbit(float DX, float DY)
{
	if (Mode != ERCCameraMode::Orbit) return;
	OrbitYaw += DX * 0.005;
	OrbitPitch = FMath::Clamp(OrbitPitch + DY * 0.005, -1.2, 1.4);
}

double ARCCameraRig::Aspect() const
{
	FVector2D Size(16, 9);
	if (GEngine && GEngine->GameViewport) GEngine->GameViewport->GetViewportSize(Size);
	return Size.Y > 1 ? Size.X / Size.Y : 16.0 / 9.0;
}

double ARCCameraRig::GroundCm(const FVector& P) const
{
	const ARCGameMode* GM = GetWorld()->GetAuthGameMode<ARCGameMode>();
	const FRCEnvironment* Env = GM ? GM->GetEnvironment() : nullptr;
	return Env ? Env->GroundHeightM(P.X / 100.0, P.Y / 100.0) * 100.0 : 0.0;
}

void ARCCameraRig::SetVerticalFov(double Deg, float Dt, bool bInstant)
{
	VFov = bInstant ? Deg : VFov + (Deg - VFov) * RCExpK(4.0, Dt);
	Camera->SetFieldOfView(static_cast<float>(FMath::Min(170.0, RCHFov(VFov, Aspect()))));
}

void ARCCameraRig::PlaceFlyby(const FVector& T, const FVector& V, double Span)
{
	FVector Dir = V.SizeSquared() < 1e4 ? FVector(1, 0, 0) : V.GetSafeNormal();
	FVector Side = FVector::CrossProduct(Dir, FVector::UpVector).GetSafeNormal();
	if (Side.IsNearlyZero()) Side = FVector(0, 1, 0);
	const double Ahead = FMath::Max(25.0, Span * 25.0) * 100.0;
	FVector P = T + Dir * Ahead + Side * (FMath::RandBool() ? 1.0 : -1.0) * Ahead * 0.35;
	P.Z = FMath::Max(P.Z - Ahead * 0.1, GroundCm(P) + 160.0);
	FlybyPos = P;
}

void ARCCameraRig::SetDebugView(const FVector& Eye, const FVector& Target_, float VFovDeg)
{
	bDebugView = true;
	DebugEye = Eye;
	DebugTarget = Target_;
	DebugFov = FMath::Clamp(VFovDeg, 5.f, 120.f);
}

void ARCCameraRig::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bDebugView)
	{
		SetActorLocationAndRotation(DebugEye, (DebugTarget - DebugEye).Rotation());
		SetVerticalFov(DebugFov, DeltaSeconds, true);
		bInsetVisible = false;
		InsetCapture->bCaptureEveryFrame = false;
		return;
	}
	if (!Target || !Target->HasAircraft()) return;
	UpdateCamera(DeltaSeconds);
	UpdateInset();
}

void ARCCameraRig::UpdateCamera(float Dt)
{
	if (Showroom != ERCShowroom::Off)
	{
		UpdateShowroom(Dt);
		return;
	}
	const ARCGameMode* GM = GetWorld()->GetAuthGameMode<ARCGameMode>();
	const FVector T = Target->GetActorLocation();
	const FQuat Q = Target->GetActorQuat();
	const FVector V = Target->VelocityUE();
	const double Span = Target->Spec().Span;
	const FVector Pilot = GM ? GM->PilotEyeUE() : FVector(0, 0, 170);
	const bool bAutoZoom = GM ? GM->bAutoZoom : true;

	if (!bInitialised)
	{
		SmoothTarget = T;
		ChasePos = T + Q.RotateVector(FVector(-800, 0, 200));
		OrbitDist = FMath::Max(2.5, Span * 3.0);
		PlaceFlyby(T, V, Span);
	}
	auto Blend = [this, Dt](double Rate) { return bInitialised ? RCExpK(Rate, Dt) : 1.0; };
	FVector Pos;
	FQuat Rot;
	switch (Mode)
	{
	case ERCCameraMode::Pilot:
	default:
	{
		Pos = Pilot;
		// slight lag, like a human tracking the model
		SmoothTarget = FMath::Lerp(SmoothTarget, T, Blend(14));
		Rot = (SmoothTarget - Pos).ToOrientationQuat();
		const double Dist = FVector::Dist(Pos, T) / 100.0;
		double Fov = 55;
		// Keep the model readable, like CRRCSim's zoom, but not so narrow that the scenery looks
		// like a telephoto shot: 45 deg near the pilot, never below 26 deg. Far away the zoom window
		// (top right) shows the model large.
		if (bAutoZoom) Fov = FMath::Clamp(FMath::RadiansToDegrees(2.0 * FMath::Atan(Span * 16.0 / FMath::Max(1.0, Dist))), 26.0, 55.0);
		SetVerticalFov(Fov / UserZoom, Dt, false);
		break;
	}
	case ERCCameraMode::Chase:
	{
		FVector Flat = Q.GetForwardVector();
		Flat.Z = 0;
		if (Flat.SizeSquared() < 1e-4) Flat = FVector(1, 0, 0);
		Flat.Normalize();
		const double Back = FMath::Max(3.0, Span * 4.5) / UserZoom * 100.0;
		const FVector Want = T - Flat * Back + FVector(0, 0, Back * 0.32);
		ChasePos = FMath::Lerp(ChasePos, Want, Blend(4));
		Pos = ChasePos;
		SmoothTarget = FMath::Lerp(SmoothTarget, T, Blend(18));
		Rot = (SmoothTarget - Pos).ToOrientationQuat();
		SetVerticalFov(62, Dt, false);
		break;
	}
	case ERCCameraMode::FPV:
	{
		Pos = T + Q.RotateVector(FVector(Span * 0.22, 0, Span * 0.04) * 100.0);
		Rot = Q * FQuat(FVector(0, 1, 0), 0.1); // tilted slightly down
		SetVerticalFov(100.0 / UserZoom, Dt, true);
		break;
	}
	case ERCCameraMode::Orbit:
	{
		const FVector Off(-FMath::Cos(OrbitYaw) * FMath::Cos(OrbitPitch), FMath::Sin(OrbitYaw) * FMath::Cos(OrbitPitch), FMath::Sin(OrbitPitch));
		Pos = T + Off * OrbitDist * 100.0;
		Rot = (T - Pos).ToOrientationQuat();
		SetVerticalFov(50, Dt, false);
		break;
	}
	case ERCCameraMode::Flyby:
	{
		if (FVector::Dist(FlybyPos, T) > FMath::Max(60.0, Span * 70.0) * 100.0 && V.Size() > 200.0) PlaceFlyby(T, V, Span);
		Pos = FlybyPos;
		SmoothTarget = FMath::Lerp(SmoothTarget, T, Blend(20));
		Rot = (SmoothTarget - Pos).ToOrientationQuat();
		const double Dist = FVector::Dist(Pos, T) / 100.0;
		const double Want = FMath::Clamp(FMath::RadiansToDegrees(2.0 * FMath::Atan(Span * 6.0 / FMath::Max(1.0, Dist))), 10.0, 60.0);
		SetVerticalFov(Want / UserZoom, Dt, false);
		break;
	}
	}
	// never below the ground
	const double G = GroundCm(Pos) + 30.0;
	if (Pos.Z < G) Pos.Z = G;
	SetActorLocationAndRotation(Pos, Rot);
	bInitialised = true;
}

void ARCCameraRig::SetInsetRect(const FVector2D& Size)
{
	const FIntPoint Want(FMath::Max(16, FMath::RoundToInt32(Size.X)), FMath::Max(16, FMath::RoundToInt32(Size.Y)));
	if (Want == InsetSize && InsetTarget) return;
	InsetSize = Want;
	if (!InsetTarget)
	{
		InsetTarget = NewObject<UTextureRenderTarget2D>(this, TEXT("ZoomWindowTarget"));
		InsetTarget->RenderTargetFormat = ETextureRenderTargetFormat::RTF_RGBA8_SRGB;
		InsetTarget->ClearColor = FLinearColor::Black;
		InsetTarget->InitAutoFormat(Want.X, Want.Y);
		InsetTarget->UpdateResourceImmediate(true);
		InsetCapture->TextureTarget = InsetTarget;
	}
	else
	{
		InsetTarget->ResizeTarget(Want.X, Want.Y);
	}
}

void ARCCameraRig::UpdateInset()
{
	const ARCGameMode* GM = GetWorld()->GetAuthGameMode<ARCGameMode>();
	const ERCInsetMode InsetMode = GM ? GM->InsetMode : ERCInsetMode::Auto;
	const FVector Eye = GM ? GM->PilotEyeUE() : FVector(0, 0, 170);
	const FVector T = Target->GetActorLocation();
	const double DistM = FVector::Dist(Eye, T) / 100.0;
	const bool bAllowAuto = Mode == ERCCameraMode::Pilot || Mode == ERCCameraMode::Flyby;
	bInsetVisible = InsetTarget && Showroom == ERCShowroom::Off &&
	                (InsetMode == ERCInsetMode::On || (InsetMode == ERCInsetMode::Auto && bAllowAuto && DistM > 55.0));
	InsetCapture->bCaptureEveryFrame = bInsetVisible;
	if (!bInsetVisible) return;
	// frame the wing span over ~55 % of the window width
	const double Span = FMath::Max(0.3, Target->Spec().Span);
	const double HFov = FMath::RadiansToDegrees(2.0 * FMath::Atan(Span / 0.55 * 0.5 / FMath::Max(1.0, DistM)));
	const double MainH = Camera->FieldOfView;
	const double Fov = FMath::Clamp(HFov, 0.3, MainH);
	InsetCapture->FOVAngle = static_cast<float>(Fov);
	InsetCapture->SetWorldLocationAndRotation(Eye, (T - Eye).ToOrientationQuat());
	InsetZoomFactor = static_cast<float>(FMath::Tan(FMath::DegreesToRadians(MainH) * 0.5) / FMath::Tan(FMath::DegreesToRadians(Fov) * 0.5));
}
