// Skyfield RC - camera behaviours (port of render/cameras.ts) and the zoom
// window: a telephoto scene capture from the pilot's position that keeps a
// distant aircraft large and sharp in a corner of the screen.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"

#include "RCCameraRig.generated.h"

class ARCAircraftPawn;
class UCameraComponent;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;

UENUM()
enum class ERCCameraMode : uint8
{
	Pilot,
	Chase,
	FPV,
	Orbit,
	Flyby,
	Count UMETA(Hidden)
};

/** Menu backdrops: a slow turntable shot of the parked aircraft. */
enum class ERCShowroom : uint8
{
	Off,
	Title,  ///< wide, the aircraft right of the menu column
	Hangar  ///< close, the aircraft left of the selection card
};

UCLASS()
class SKYFIELDRC_API ARCCameraRig : public AActor
{
	GENERATED_BODY()

public:
	ARCCameraRig();

	virtual void Tick(float DeltaSeconds) override;

	void SetTarget(ARCAircraftPawn* InTarget);
	void SetMode(ERCCameraMode InMode);
	void NextMode() { SetMode(static_cast<ERCCameraMode>((static_cast<int32>(Mode) + 1) % static_cast<int32>(ERCCameraMode::Count))); }
	ERCCameraMode GetMode() const { return Mode; }
	static const TCHAR* ModeName(ERCCameraMode M);
	void ResetSmoothing() { bInitialised = false; }

	/** Off returns to the flight cameras (with a cut); Title <-> Hangar glide over. */
	void SetShowroom(ERCShowroom S);
	ERCShowroom GetShowroom() const { return Showroom; }

	/** Tests: a fixed camera at Eye looking at Target (Unreal world, cm), vertical field of view in degrees. */
	void SetDebugView(const FVector& Eye, const FVector& Target, float VFovDeg);
	void ClearDebugView() { bDebugView = false; bInitialised = false; }

	/** Mouse wheel (zoom, or orbit distance) and drag (orbit). */
	void AddZoom(float WheelDelta);
	void AddOrbit(float DX, float DY);

	/** Inset rectangle in viewport pixels; set by the HUD every frame. */
	void SetInsetRect(const FVector2D& Size);
	bool IsInsetVisible() const { return bInsetVisible; }
	/** Telephoto factor of the zoom window relative to the main view. */
	float InsetZoom() const { return InsetZoomFactor; }
	UTextureRenderTarget2D* InsetTexture() const { return InsetTarget; }

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneCaptureComponent2D> InsetCapture;

	float UserZoom = 1.f;

private:
	void UpdateCamera(float Dt);
	void UpdateShowroom(float Dt);
	void UpdateInset();
	void PlaceFlyby(const FVector& T, const FVector& V, double Span);
	void SetVerticalFov(double Deg, float Dt, bool bInstant);
	double GroundCm(const FVector& P) const;
	double Aspect() const;

	UPROPERTY(Transient)
	TObjectPtr<UTextureRenderTarget2D> InsetTarget;

	UPROPERTY(Transient)
	TObjectPtr<ARCAircraftPawn> Target;

	ERCCameraMode Mode = ERCCameraMode::Pilot;
	bool bInitialised = false;
	FVector SmoothTarget = FVector::ZeroVector;
	FVector ChasePos = FVector::ZeroVector;
	FVector FlybyPos = FVector::ZeroVector;
	double OrbitYaw = 0.6, OrbitPitch = 0.25, OrbitDist = 6;
	double VFov = 50;
	ERCShowroom Showroom = ERCShowroom::Off;
	bool bDebugView = false;
	FVector DebugEye = FVector::ZeroVector, DebugTarget = FVector::ZeroVector;
	float DebugFov = 40.f;
	bool bShowInit = false;
	double ShowYaw = 2.3, ShowDist = 4, ShowPitch = 0.1, ShowX = 0.5, ShowY = 0.5;
	bool bInsetVisible = false;
	float InsetZoomFactor = 1.f;
	FIntPoint InsetSize = FIntPoint(0, 0);
};
