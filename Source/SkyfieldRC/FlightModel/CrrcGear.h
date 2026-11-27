// Skyfield RC - hardpoints / wheels. Port of CRRCSim src/mod_fdm/gear01/gear.cpp
// (C) Jan Reucker, Jens Wilhelm Wulf et al. - GPL v2. Imperial units (ft, lbf).
#pragma once

#include <string>
#include <utility>
#include <vector>

#include "CrrcInputs.h"
#include "CrrcMath.h"
#include "CrrcXml.h"

namespace crrc
{
struct Animation
{
	std::string name;
	std::string type;
	double maxAngle = 0;
	std::vector<std::pair<Steering, double>> controls; // channel, gain (already doubled)
	V3 hinge[2];
};

std::vector<Animation> ParseAnimations(const XNode& Model);
double AnimationAngle(const Animation& A, const SimInputs& In);

/** Environment queries used by the gear and the airplane model. */
class GearEnvironment
{
public:
	virtual ~GearEnvironment() = default;
	/** Terrain height (ft, up positive) at north/east position (ft). */
	virtual double SceneryHeightFt(double NorthFt, double EastFt) = 0;
	virtual void OnCrash(const std::string& Info) = 0;
};

struct Wheel
{
	int id = 0;
	V3 p;
	int anim = -1; // index into WheelSystem::animations
	double springConstant = 0;
	double springDamping = 0;
	double maxForce = 9999;
	double percentBrake = 0;
	double casterAngle = 0;
	Steering steering = Steering::Nothing;
	double steeringMaxAngle = 0;
	V3 F, M;
	bool contact = false;
	double load = 0;
};

class WheelSystem
{
public:
	std::vector<Wheel> wheels;
	std::vector<Animation> animations;
	V3 forces, moments;
	double spanFt = 0;
	double zLow = 0;
	double zHigh = 0;
	double maxLoadRatio = 0;

	void Init(const XNode& Model, double DefSpan, const std::vector<Animation>& Anims);
	/** Hardpoint position in body axes (ft, CG relative) including animation. */
	V3 WheelPos(const Wheel& W, const SimInputs& In) const;
	void Update(const SimInputs& In, GearEnvironment& Env, const M3& L2B, const V3& PosCG, const V3& Omega, const V3& VLocal, double Psi);
	/** Lowest point below the CG (ft, positive down) for an attitude. */
	double LowestPoint(const M3& L2B, const SimInputs& In) const;
	bool AnyContact() const;
};
} // namespace crrc
