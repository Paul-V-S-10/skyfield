// Skyfield RC - fixed-wing flight dynamics model.
// C++ port of CRRCSim's CRRC_AirplaneSim_Larcsim (fdm_larcsim.cpp) and EOM01
// (eom01.cpp), which are based on LaRCsim by Bruce Jackson (NASA Langley).
// (C) Jens Wilhelm Wulf, Jan Reucker, Todd Templeton, Jan Kansky - GPL v2.
//
// Engine independent: no Unreal types. Units inside the FDM are CRRCSim's:
// ft, slug, lbf, rad. Position is NED relative to the scenery origin.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "CrrcGear.h"
#include "CrrcGust.h"
#include "CrrcInputs.h"
#include "CrrcMath.h"
#include "CrrcPower.h"
#include "CrrcXml.h"

namespace crrc
{
class FdmEnvironment : public GearEnvironment
{
public:
	/** Airmass velocity in local NED (ft/s) at NED position (ft). */
	virtual V3 AirmassVelocityFt(double NorthFt, double EastFt, double DownFt) = 0;
	/** Height of the field above sea level (ft); used for air density. */
	double originAltitudeFt = 0;
	DrydenGust gust;
};

double RhoSlugFt3(double AltFt);

struct LaunchState
{
	double relVel = 1;
	double phi = 0, theta = 0, psi = 0;
	V3 pos;   ///< NED position of the CG (ft)
	V3 omega; ///< body rates (rad/s)
};

class LarcsimAirplane
{
public:
	/**
	 * @param Model  root of the CRRCSim model file
	 * @param Config the selected <config> child
	 * @param Files  external engine/battery/propeller files
	 */
	LarcsimAirplane(const XNode& Model, const XNode& Config, const ExternalFiles& Files, FdmEnvironment& Env);

	void InitState(const LaunchState& S);
	void Update(const SimInputs& Inputs, double Dt, int Multiloop);

	// --- aero
	double C_ref = 0, B_ref = 0, S_ref = 0, U_ref = 0;
	double Alpha_0 = 0, eta_loc = 0, CG_arm = 0, span_eff = 0;
	double Cm_0 = 0, Cm_a = 0, Cm_q = 0, Cm_de = 0;
	double CL_0 = 0, CL_max = 0, CL_min = 0, CL_a = 0, CL_q = 0, CL_de = 0, CL_drop = 0, CL_CD0 = 0;
	double CD_prof = 0, Uexp_CD = 0, CD_stall = 0, CD_CLsq = 0, CD_AIsq = 0, CD_ELsq = 0;
	double CY_b = 0, CY_p = 0, CY_r = 0, CY_dr = 0, CY_da = 0;
	double Cl_b = 0, Cl_p = 0, Cl_r = 0, Cl_dr = 0, Cl_da = 0;
	double Cn_b = 0, Cn_p = 0, Cn_r = 0, Cn_dr = 0, Cn_da = 0;
	double flap_drag = 0, flap_lift = 0, flap_moment = 0, flap_eff_ratio = 1;
	double spoiler_drag = 0, spoiler_lift = 0, spoiler_moment = 0;
	double retract_drag = 0, retract_lift = 0;
	double propTorqueFactor = 0.25;
	// --- mass
	double Mass = 1, I_xx = 1, I_yy = 1, I_zz = 1, I_xz = 0;
	double trimmedFlightVelocity = 30;

	WheelSystem wheels;
	Power power;

	// --- state (EOM01)
	M3 L2B = M3::Identity();
	double e0 = 1, e1 = 0, e2 = 0, e3 = 0;
	double edotPast[4] = {0, 0, 0, 0};
	double phi = 0, theta = 0, psi = 0;
	V3 omega, omegaDot, omegaDotPast;
	V3 vLocal, vDot, vDotPast;
	V3 pos, posDotPast;
	V3 vRelGround, vRelAirmass, vWindBody;
	double Vrel = 0, alpha = 0, beta = 0;
	double gravity = 32.174, density = 0.0023769;
	int stalling = 0;
	double flightCL = 0;
	SimInputs inputs;

	double GroundSpeedFt() const;
	double PropRpm() const { return power.propFreq * 60.0; }

private:
	FdmEnvironment& Env;

	void LoadFromXml(const XNode& Model, const XNode& Config);
	void StepInit();
	void UpdateL2B();
	M3 WindGrad(double D);
	void Step(double Dt);
	void Aux(const V3& VAirmass, const V3& VGustBody);
	void Accel(V3 F, V3 M);
	void Aero(const SimInputs& In, const M3& GradLocal, const V3& WGustBody, V3& F, V3& M);
	void Engine(double Dt, SimInputs& In, V3& F, V3& M);
};

/** Loaded model file with its selected config and library files. */
struct AircraftDefinition
{
	std::unique_ptr<XNode> model;
	std::vector<std::unique_ptr<XNode>> library; // owns external files
	ExternalFiles files;
	const XNode* config = nullptr;
	std::vector<std::string> configNames;
	std::string name;
	std::string type; // "larcsim", "heli01", ...
	std::string error;
};

/**
 * Reads a CRRCSim model file and its external engine/battery/propeller files.
 * @param ReadFile  callback returning the text of a file path relative to the models folder
 */
template <typename ReadFn>
AircraftDefinition LoadAircraftDefinition(const std::string& ModelFile, int ConfigIndex, ReadFn ReadFile)
{
	AircraftDefinition Def;
	std::string Text;
	if (!ReadFile(ModelFile, Text))
	{
		Def.error = "cannot read " + ModelFile;
		return Def;
	}
	Def.model = ParseXml(Text, &Def.error);
	if (!Def.model) return Def;
	Def.type = Def.model->GetString("type", "larcsim");
	if (const XNode* N = Def.model->FindChild("name.en")) Def.name = N->Text;
	std::vector<const XNode*> Configs = Def.model->ChildrenNamed("config");
	for (const XNode* C : Configs)
	{
		const XNode* D = C->FindChild("descr_short.en");
		Def.configNames.push_back(D ? D->Text : std::string("config"));
	}
	if (Configs.empty())
	{
		Def.error = "no <config> section";
		return Def;
	}
	const int Idx = ConfigIndex < 0 ? 0 : (ConfigIndex >= static_cast<int>(Configs.size()) ? static_cast<int>(Configs.size()) - 1 : ConfigIndex);
	Def.config = Configs[static_cast<size_t>(Idx)];
	for (const std::string& Ref : ExternalRefs(*Def.config))
	{
		std::string LibText, Err;
		if (!ReadFile(Ref + ".xml", LibText))
		{
			Def.error = "cannot read library file " + Ref + ".xml";
			return Def;
		}
		std::unique_ptr<XNode> Lib = ParseXml(LibText, &Err);
		if (!Lib)
		{
			Def.error = Ref + ": " + Err;
			return Def;
		}
		Def.files[Ref] = Lib.get();
		Def.library.push_back(std::move(Lib));
	}
	return Def;
}
} // namespace crrc
