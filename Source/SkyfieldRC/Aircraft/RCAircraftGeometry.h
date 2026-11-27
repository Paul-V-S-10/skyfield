// Skyfield RC - procedural 3D aircraft built from each CRRCSim model's real
// span, chord, area, gear and propeller data (port of aircraft/builder.ts).
//
// Geometry is generated in CRRCSim body axes (metres; x forward, y right,
// z down) and converted to Unreal component space (cm; X forward, Y right,
// Z up) with RCBodyToUE.
#pragma once

#include "CoreMinimal.h"
#include "CrrcInputs.h"

enum class ERCAircraftKind : uint8
{
	Sport,
	Biplane,
	Glider,
	Wing
};

/** Material slots used by the aircraft. */
enum class ERCMat : uint8
{
	Primary,   ///< main paint colour
	Secondary, ///< trim colour (control surfaces, tail)
	Accent,    ///< struts, details
	Canopy,
	Prop,
	Tyre,
	Metal,
	Wing,  ///< wings and tail planes: main colour with tip, underside and rib scheme
	Pilot, ///< helmet and shoulders under the canopy
	Count
};

/** Triangle mesh in body axes (metres). */
struct FRCMesh
{
	TArray<FVector> P;
	TArray<FVector2D> UV;
	TArray<int32> I;

	void Append(const FRCMesh& O);
	void Translate(const FVector& D);
	/** Plain coordinate rotation (Rodrigues) in body axes. */
	void Rotate(const FQuat& Q);
	void Scale(const FVector& S);
	/** Flips triangles so the closed shell's normals point outward (signed volume). */
	void OrientOutward();
	/** Area-weighted vertex normals (outward, body axes). */
	TArray<FVector> Normals() const;
};

enum class ERCSurfaceDrive : uint8
{
	Aileron,
	Flap,
	Elevator,
	Rudder,
	Elevon
};

/** A hinged control surface: Mesh is relative to Pivot. */
struct FRCSurface
{
	FRCMesh Mesh;
	FVector Pivot = FVector::ZeroVector; ///< body metres
	FVector Axis = FVector(0, 1, 0);     ///< hinge axis, body axes (unit)
	ERCSurfaceDrive Drive = ERCSurfaceDrive::Elevator;
	double Side = 1;
	ERCMat Material = ERCMat::Secondary;
};

struct FRCPart
{
	FRCMesh Mesh;
	ERCMat Material = ERCMat::Primary;
};

struct FRCGearPoint
{
	int32 WheelIndex = -1; ///< index into crrc::WheelSystem::wheels
	FVector Pos = FVector::ZeroVector; ///< body metres (contact point)
	bool bHinged = false;
	FVector Hinge0 = FVector::ZeroVector, Hinge1 = FVector::ZeroVector;
};

struct FRCAircraftSpec
{
	FString Name;
	ERCAircraftKind Kind = ERCAircraftKind::Sport;
	double Span = 1, Chord = 0.2, Area = 0.2; ///< m, m, m^2
	double PropD = 0;                         ///< m, 0 = no propeller
	bool bPusher = false;
	bool bFolding = false;
	bool bFlaps = false;
	/** Two-channel gliders: the aileron stick moves the rudder. */
	bool bAileronDrivesRudder = false;
	uint32 Seed = 0;
	TArray<FRCGearPoint> Wheels;
};

struct FRCWheelVisual
{
	FRCGearPoint Gear;
	double Radius = 0.03;
	FVector Top = FVector::ZeroVector; ///< strut top, body metres
};

struct FRCAircraftGeometry
{
	TArray<FRCPart> Parts;
	TArray<FRCSurface> Surfaces;

	// propeller (body metres, relative to PropPos)
	FVector PropPos = FVector::ZeroVector;
	double PropD = 0;
	FRCMesh Spinner;
	FRCMesh Blades[2];
	FRCMesh Disc;

	// landing gear (unit meshes, placed every frame)
	TArray<FRCWheelVisual> Wheels;
	FRCMesh Tyre;  ///< radius 1 m, axle along y
	FRCMesh Strut; ///< radius 1 m, length 1 m along x

	FLinearColor Palette[3];
	FVector TailPoint = FVector::ZeroVector;
};

FRCAircraftGeometry BuildAircraftGeometry(const FRCAircraftSpec& Spec);

/** Deflection (rad, about FRCSurface::Axis in body axes) for the current inputs. */
double RCSurfaceAngle(const FRCSurface& S, const crrc::SimInputs& In, bool bAileronDrivesRudder);

/** Body metres (x fwd, y right, z down) -> Unreal component cm (X fwd, Y right, Z up). */
inline FVector RCBodyToUE(const FVector& P) { return FVector(P.X * 100.0, P.Y * 100.0, -P.Z * 100.0); }

/** Rotation about a body-axes hinge, expressed in Unreal component space. */
inline FQuat RCBodyRotationToUE(const FVector& BodyAxis, double AngleRad)
{
	// the z mirror between the frames reverses the sense of rotation
	return FQuat(FVector(BodyAxis.X, BodyAxis.Y, -BodyAxis.Z).GetSafeNormal(), -AngleRad);
}

/** Converts a body-axes mesh to Unreal vertex buffers (cm, Unreal winding). */
void RCMeshToUE(const FRCMesh& M, TArray<FVector>& OutPos, TArray<FVector>& OutNormals, TArray<FVector2D>& OutUV, TArray<int32>& OutIdx);
