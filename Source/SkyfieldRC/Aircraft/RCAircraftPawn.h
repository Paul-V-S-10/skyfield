// Skyfield RC - the flown aircraft: CRRCSim flight model + procedural mesh.
#pragma once

#include "CoreMinimal.h"
#include "Aircraft/RCAircraftGeometry.h"
#include "CrrcLarcsim.h"
#include "GameFramework/Pawn.h"

#include "RCAircraftPawn.generated.h"

class FRCEnvironment;
class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class URCSynthSound;

struct FRCModelEntry
{
	FString File;
	FString Name;
	FString Description;
	TArray<FString> Categories;
	double SpanM = 0;
	bool bHasPower = false;
};

struct FRCLaunchPreset
{
	FString Name;
	double AltitudeFt = 6;
	double VelocityRel = 1;
	double AngleRad = 0;
};

UENUM()
enum class ERCLaunchMode : uint8
{
	Auto,
	Hand,
	Runway,
	Air
};

UENUM()
enum class ERCFlightState : uint8
{
	Flying,
	Crashed
};

/** How badly a crash damaged the model, from the impact speed. */
enum class ERCDamage : uint8
{
	Bump,      ///< stops, nothing breaks (an obstacle touched slowly)
	Damaged,   ///< only the part that hit comes off: a wheel, the prop, that wing, the tail
	Broken,    ///< airframe impact 7-13 m/s: wings, tail, prop and wheels come off
	Wrecked,   ///< 13-20 m/s: the wings also snap at mid-span
	Destroyed  ///< over 20 m/s: shattered into fragments
};

/** A piece of a broken aircraft: tumbles, bounces on the terrain and comes to rest. */
struct FRCDebrisPiece
{
	UProceduralMeshComponent* C = nullptr; ///< kept alive by ARCAircraftPawn::DebrisComponents
	FVector Vel = FVector::ZeroVector;     ///< cm/s, world
	FVector Spin = FVector::ZeroVector;    ///< rad/s, world axis * rate
	FVector Lo = FVector::ZeroVector, Hi = FVector::ZeroVector; ///< local bounding box, cm
	double Friction = 0.6; ///< sliding friction coefficient on the ground
	bool bRest = false;
};

UCLASS()
class SKYFIELDRC_API ARCAircraftPawn : public APawn
{
	GENERATED_BODY()

public:
	ARCAircraftPawn();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void PossessedBy(AController* NewController) override;

	/** Models listed in Content/CRRCSim/Models/index.json. */
	static TArray<FRCModelEntry> LoadModelIndex();

	/** Loads a CRRCSim model file (relative to Content/CRRCSim/Models) and rebuilds the mesh. */
	bool LoadAircraft(const FRCModelEntry& Entry, int32 ConfigIndex, FString& OutError);

	/** Puts the aircraft back at its launch point (hand launch, runway or in the air). */
	void ResetFlight();
	/** Title screen / hangar: the model stands parked on the runway, frozen and silent.
	 *  Turning it off puts it back at the launch point. */
	void SetShowcase(bool bOn);
	bool IsShowcase() const { return bShowcase; }
	/** Take-off mass, kg. */
	double MassKg() const;
	/** ImpactBody: the point of the plane that hit (body metres), NaN when unknown. */
	/** ImpactBody: the point of the plane that hit (body metres); SurfaceNormal: the obstacle's (world).
	 *  NaN when unknown / for the ground. */
	void Crash(const FString& Info, const FVector& ImpactBody = FVector(NAN, NAN, NAN), const FVector& SurfaceNormal = FVector(NAN, NAN, NAN));
	void ToggleGear() { RetractTarget = RetractTarget > 0.5 ? 0.0 : 1.0; }

	ERCLaunchMode EffectiveLaunch() const;

	// --- state for cameras and the HUD
	bool HasAircraft() const { return Fdm.IsValid(); }
	const FRCAircraftSpec& Spec() const { return AircraftSpec; }
	const FRCModelEntry& Entry() const { return ModelEntry; }
	const TArray<FString>& ConfigNames() const { return Configs; }
	int32 ConfigIndex() const { return CurrentConfig; }
	ERCFlightState State() const { return FlightState; }
	const FString& CrashInfo() const { return CrashText; }
	/** Unreal world velocity, cm/s. */
	FVector VelocityUE() const;
	double AirspeedMs() const;
	double HeightAglM() const;
	double PropRpm() const;
	double MotorCurrentA() const;
	double BatteryLeft() const;
	bool HasMotor() const;
	const crrc::SimInputs& LastInputs() const { return Inputs; }
	bool bPaused = false;
	bool bAutoReset = true;

	/** Console: crash now at SpeedKmh onto 'nose', 'left', 'right', 'tail' or 'wheel' (tests the damage levels). */
	UFUNCTION(Exec)
	void RCCrashTest(float SpeedKmh = 40.f, const FString& Where = TEXT("nose"));

private:
	void BuildVisual();
	void ClearVisual();
	void PlaceShowcase();
	bool bShowcase = false;
	UProceduralMeshComponent* MakeMeshComponent(const FName& Name, USceneComponent* Parent, const FRCMesh& Mesh, ERCMat Material);
	void Simulate(float Dt);
	void UpdateVisual(float Dt);
	/** Feeds the procedural sound: motor, prop, airspeed, ground roll, Doppler at the camera. */
	void UpdateSound(float Dt);

	// --- crash damage: a hard crash breaks the model into tumbling pieces
	void BreakApart(ERCDamage Level, const FVector& HitBody, int32 HitWheel, int32 HitRegion, const FVector& SurfaceNormal, bool bObstacle);
	/** 0 body, 1 tail, 2 left wing, 3 right wing (body metres). */
	int32 RegionOfBody(const FVector& C) const;
	/** World velocity (cm/s) of a point of the airframe (body metres): CG motion plus rotation. */
	FVector PointVelocityUE(const FVector& BodyM) const;
	FVector GroundNormalUE(const FVector& WorldPos) const;
	double LastScrapeTime = -10.0;
	/** Flight model state at the start of the frame (crash impact speeds). */
	crrc::V3 PreVLocal, PreOmega;
	crrc::M3 PreL2B = crrc::M3::Identity();
	bool bHavePreImpact = false;
	void AddDebrisPiece(const TArray<FRCPart>& Sections, const FVector& BodyCentre, const FVector& VelUE, const FVector& Spin, double Friction);
	void UpdateDebris(float Dt);
	void ClearDebris();
	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> DebrisComponents;
	TArray<FRCDebrisPiece> Debris;
	bool bBroken = false;
	/** Impact velocity (cm/s) for RCCrashTest instead of the flight model's. */
	FVector TestVelocity = FVector::ZeroVector;
	void CheckObstacles(const FTransform& Prev, const FTransform& Cur);
	/** Aircraft transform in the Unreal world from the flight model state. */
	FTransform FdmTransform() const;
	bool bSkipObstacleCheck = true;
	crrc::SimInputs MakeSimInputs() const;
	FRCEnvironment* Env() const;
	UMaterialInstanceDynamic* MaterialFor(ERCMat Slot);

	UPROPERTY(VisibleAnywhere)
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USceneComponent>> VisualComponents;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> SurfaceComponents;

	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> PropHub;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> BladeComponents;

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> DiscComponent;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> TyreComponents;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> StrutComponents;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> Materials;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> DiscMaterial;

	/** Motor, propeller, air rush, wheels and crash (3D, on the aircraft). */
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<URCSynthSound> EngineSound;

	/** Wind in the pilot's ears (2D). */
	UPROPERTY(VisibleAnywhere)
	TObjectPtr<URCSynthSound> AmbienceSound;

	double PeakCurrentA = 0;
	FVector LastListenerPos = FVector::ZeroVector;
	bool bHaveListener = false;
	float SoundDebugTimer = 0.f;

	FRCModelEntry ModelEntry;
	FRCAircraftSpec AircraftSpec;
	FRCAircraftGeometry Geometry;
	TArray<FString> Configs;
	TArray<FRCLaunchPreset> Launches;
	int32 CurrentConfig = 0;

	TUniquePtr<crrc::AircraftDefinition> Def;
	TUniquePtr<crrc::LarcsimAirplane> Fdm;
	crrc::SimInputs Inputs;

	ERCFlightState FlightState = ERCFlightState::Flying;
	FString CrashText;
	double CrashTime = 0;
	double Accumulator = 0;
	double Retract = 0;
	double RetractTarget = 0;
	double PropAngle = 0;
};
