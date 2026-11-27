// Skyfield RC - the world as the flight model sees it: terrain height from the
// landscape heightmap, and the air mass (boundary-layer wind, slope lift,
// drifting thermals). Port of the web version's world/wind.ts.
//
// Coordinates: metres north / east / up. Unreal world = (north, east, up) * 100.
#pragma once

#include "CoreMinimal.h"
#include "CrrcLarcsim.h"
#include "HeightField.h"

/** Fixed places in the Skyfield valley (metres, north / east). */
namespace RCWorld
{
constexpr double AirfieldPilotN = -30.0;
constexpr double AirfieldPilotE = 0.0;
constexpr double RidgePilotN = 940.0;
constexpr double RidgePilotE = 180.0;
/** Runway centred on the origin, running east-west. */
constexpr double RunwayLength = 150.0;
constexpr double RunwayWidth = 12.0;
constexpr double LakeN = -330.0;
constexpr double LakeE = -700.0;
constexpr double LakeRadius = 230.0;
constexpr double WaterLevel = -1.6;
/** Leaving this square (|north|, |east|) ends the flight. */
constexpr double WorldHalf = 2900.0;
constexpr double EyeHeight = 1.7;
constexpr double MToCm = 100.0;
} // namespace RCWorld

struct FRCWindSettings
{
	/** m/s */
	double SpeedMs = 3.0;
	/** Direction the wind comes FROM, degrees (0 = north, 90 = east). */
	double DirectionDeg = 270.0;
	/** 0..1.5 relative turbulence (CRRCSim Dryden model). */
	double Turbulence = 0.4;
	bool bThermals = true;
};

struct FRCThermal
{
	double N = 0, E = 0;
	double Radius = 50;
	/** Core climb rate, m/s. */
	double Strength = 2;
	double Age = 0;
	double Life = 300;
};

class FRCEnvironment : public crrc::FdmEnvironment
{
public:
	FRCEnvironment();

	/** Reads Content/Raw/Valley_Heightmap.r16 (+ .json). Without it the ground is flat at 0 m. */
	bool LoadTerrain(FString& OutError);
	bool HasTerrain() const { return Terrain.IsValid(); }

	/** Ground (or lake surface) height, metres. */
	double GroundHeightM(double N, double E) const;

	/** Horizontal wind in m/s as (north, east): the direction the air moves to. */
	FVector2D BaseWindNE() const;

	/** Air velocity (north, east, up) in m/s at a point (metres, up = height). */
	FVector AirVelocityNEU(double N, double E, double Up) const;

	/** Advances thermals. */
	void Tick(double Dt);
	void RespawnThermals();

	FRCWindSettings Wind;
	TArray<FRCThermal> Thermals;

	/** Slope-soaring pilot station (north, east metres); from Valley_Heightmap.json when present. */
	FVector2D RidgePilot = FVector2D(RCWorld::RidgePilotN, RCWorld::RidgePilotE);

	/** Called by the flight model when a hardpoint is overloaded. */
	TFunction<void(const FString&)> OnCrashed;

	// crrc::FdmEnvironment
	virtual double SceneryHeightFt(double NorthFt, double EastFt) override;
	virtual void OnCrash(const std::string& Info) override;
	virtual crrc::V3 AirmassVelocityFt(double NorthFt, double EastFt, double DownFt) override;

private:
	FRCThermal NewThermal(bool bAnyAge);

	crrc::HeightField Terrain;
	FRandomStream Rng;
};
