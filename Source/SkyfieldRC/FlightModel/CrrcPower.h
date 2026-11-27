// Skyfield RC - electric power system: battery -> shaft -> (engine, propeller, simplethrust).
// Port of CRRCSim src/mod_fdm/power/*.cpp, (C) Jens Wilhelm Wulf et al. - GPL v2.
// All values are SI; the airplane model converts to imperial.
#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "CrrcInputs.h"
#include "CrrcMath.h"
#include "CrrcXml.h"

namespace crrc
{
/** External library files referenced by filename="..." keyed "engine/Name", "battery/Name", "propeller/Name". */
using ExternalFiles = std::map<std::string, const XNode*>;

struct PowerValuesStep
{
	double dt = 0;
	SimInputs* inputs = nullptr;
	V3 VRelAir;
	V3* force = nullptr;
	V3* moment = nullptr;
	double omega = 0;
	double momentShaft = 0;
	double U = 0;
	double I = 0;
	double propFreq = 0;
	double batCapLeftMin = 1;
};

struct AutomagicCtx
{
	double nP = 0, MP = 0, U = 0, I = 0;
};

class Gearing
{
public:
	virtual ~Gearing() = default;
	double i = 1;
	double J_G = 0;
	double J = 0;
	double GetJ() const { return J_G + J * i * i; }
	virtual void ReloadParams(const XNode& Xml, const ExternalFiles& Files) = 0;
	virtual void ReloadAutomagic(const XNode& Xml, AutomagicCtx& Ctx) = 0;
	virtual void Step(PowerValuesStep& V) = 0;
	/** returns true and sets Omega if this part dictates the initial shaft speed */
	virtual bool InitStates(const V3& VInit, double& Omega) = 0;
	/** RTTI-free downcast (Unreal builds without RTTI). */
	virtual const class Propeller* AsPropeller() const { return nullptr; }

protected:
	void ReloadGearing(const XNode& Xml);
};

class EngineDCM : public Gearing
{
public:
	double R_I = 0, k_M = 0, M_r = 0, k_r = 0;
	double throttleVal = 0, throttleRateMax = 3.0;
	double current = 0;
	void ReloadParams(const XNode& Xml, const ExternalFiles& Files) override;
	void ReloadAutomagic(const XNode& Xml, AutomagicCtx& Ctx) override;
	void Step(PowerValuesStep& V) override;
	bool InitStates(const V3& VInit, double& Omega) override;
};

class Propeller : public Gearing
{
public:
	double D = 0, H = 0, rot = 1, omegaFold = 5;
	double k_F = 1, k_V = 1, k_P = 1, k_Pfac = 1;
	double downthrust = 0, rightthrust = 0;
	V3 dirThrust{1, 0, 0}, mulForce{1, 0, 0}, mulMoment{0, 0, 0};
	double filterVal = 0;
	bool folded = true;
	double thrust = 0;
	void ReloadParams(const XNode& Xml, const ExternalFiles& Files) override;
	void ReloadAutomagic(const XNode& Xml, AutomagicCtx& Ctx) override;
	void Step(PowerValuesStep& V) override;
	bool InitStates(const V3& VInit, double& Omega) override;
	const Propeller* AsPropeller() const override { return this; }

private:
	void ReloadTune(const XNode& Xml);
	void CalcDownthrust(const XNode& Xml);
};

class SimpleThrust : public Gearing
{
public:
	double k_F = 0, k_M = 0;
	void ReloadParams(const XNode& Xml, const ExternalFiles& Files) override;
	void ReloadAutomagic(const XNode&, AutomagicCtx&) override {}
	void Step(PowerValuesStep& V) override;
	bool InitStates(const V3&, double&) override { return false; }
};

class Shaft
{
public:
	std::vector<std::unique_ptr<Gearing>> gear;
	bool brake = true;
	double J_inv = 0;
	double omega = 0, omegaDotOld = 0;

	Shaft(); // default: propeller + engine (automagic)
	explicit Shaft(const XNode& Xml);
	void ReloadParams(const XNode& Xml, const ExternalFiles& Files);
	void ReloadAutomagic(const XNode& Xml, AutomagicCtx& Ctx);
	void Step(PowerValuesStep& V);
	void InitStates(const V3& VInit);
};

class Battery
{
public:
	std::vector<std::unique_ptr<Shaft>> shafts;
	double throttleMin = 0, C_0 = 1, R_I = 0, U_off = 0, U = 0;
	std::vector<double> voltage;
	double C = 0, CDotOld = 0;
	double throttleOld = 0;
	int uOffStatus = 0;

	Battery(); // automagic
	explicit Battery(const XNode& Xml);
	void ReloadParams(const XNode& Xml, const ExternalFiles& Files);
	void ReloadAutomagic(const XNode& Xml);
	void Step(PowerValuesStep& V);
	void InitStates(const V3& VInit);
};

class Power
{
public:
	std::vector<std::unique_ptr<Battery>> batteries;
	double propFreq = 0;
	double batCapLeft = 1;
	double voltage = 0;
	double current = 0;

	Power() = default;
	Power(const XNode& Config, const ExternalFiles& Files);

	bool HasEngine() const { return !batteries.empty(); }
	double PropDiameter() const;
	bool PropFolding() const;
	bool PropFolded() const;
	double ThrustN() const;

	/** Forces & moments (SI, body axes) are accumulated into Force / Moment. */
	void Step(double Dt, SimInputs& Inputs, const V3& VRelAir, V3& Force, V3& Moment);
	void InitStates(const V3& VInit);
};

/** filename="..." references in a config's power section ("engine/X", ...). */
std::vector<std::string> ExternalRefs(const XNode& Config);
} // namespace crrc
