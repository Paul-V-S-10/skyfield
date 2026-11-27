// Skyfield RC - fixed-wing flight dynamics model (port of CRRCSim fdm_larcsim + eom01, GPL v2).
#include "CrrcLarcsim.h"

#include <algorithm>
#include <cmath>

namespace crrc
{
namespace
{
constexpr double kGravityFt = 32.174;
}

double RhoSlugFt3(double AltFt)
{
	// ISA troposphere, sea level 0.0023769 slug/ft^3
	const double Sigma = std::pow(std::max(0.1, 1 - 6.8755856e-6 * AltFt), 4.2558797);
	return 0.0023769 * Sigma;
}

LarcsimAirplane::LarcsimAirplane(const XNode& Model, const XNode& Config, const ExternalFiles& Files, FdmEnvironment& InEnv)
	: Env(InEnv)
{
	LoadFromXml(Model, Config);
	if (Config.HasChild("power")) power = Power(Config, Files);
}

void LarcsimAirplane::LoadFromXml(const XNode& Model, const XNode& Config)
{
	const XNode* Aero = Config.FindChild("aero");
	if (!Aero) Aero = Model.FindChild("aero");
	if (!Aero)
	{
		XmlErrors().push_back("no <aero> section");
		return;
	}
	const double ToFt = Aero->GetInt("units", 0) == 1 ? M_TO_FT : 1.0;
	const XNode Empty;
	auto Child = [&](const char* N) -> const XNode& {
		const XNode* C = Aero->FindChild(N);
		if (!C) XmlErrors().push_back(std::string("aero: missing <") + N + ">");
		return C ? *C : Empty;
	};
	const XNode& Ref = Child("ref");
	C_ref = Ref.GetDouble("chord") * ToFt;
	B_ref = Ref.GetDouble("span") * ToFt;
	S_ref = Ref.GetDouble("area") * ToFt * ToFt;
	U_ref = Ref.GetDouble("speed") * ToFt;
	const XNode& Misc = Child("misc");
	Alpha_0 = Misc.GetDouble("Alpha_0");
	eta_loc = Misc.GetDouble("eta_loc");
	CG_arm = Misc.GetDouble("CG_arm");
	span_eff = Misc.GetDouble("span_eff");
	const XNode& Mo = Child("m");
	Cm_0 = Mo.GetDouble("Cm_0"); Cm_a = Mo.GetDouble("Cm_a"); Cm_q = Mo.GetDouble("Cm_q"); Cm_de = Mo.GetDouble("Cm_de");
	const XNode& Li = Child("lift");
	CL_0 = Li.GetDouble("CL_0"); CL_max = Li.GetDouble("CL_max"); CL_min = Li.GetDouble("CL_min");
	CL_a = Li.GetDouble("CL_a"); CL_q = Li.GetDouble("CL_q"); CL_de = Li.GetDouble("CL_de");
	CL_drop = Li.GetDouble("CL_drop"); CL_CD0 = Li.GetDouble("CL_CD0");
	const XNode& Dr = Child("drag");
	CD_prof = Dr.GetDouble("CD_prof"); Uexp_CD = Dr.GetDouble("Uexp_CD"); CD_stall = Dr.GetDouble("CD_stall");
	CD_CLsq = Dr.GetDouble("CD_CLsq"); CD_AIsq = Dr.GetDouble("CD_AIsq"); CD_ELsq = Dr.GetDouble("CD_ELsq");
	const XNode& Y = Child("Y");
	CY_b = Y.GetDouble("CY_b"); CY_p = Y.GetDouble("CY_p"); CY_r = Y.GetDouble("CY_r"); CY_dr = Y.GetDouble("CY_dr"); CY_da = Y.GetDouble("CY_da");
	const XNode& L = Child("l");
	Cl_b = L.GetDouble("Cl_b"); Cl_p = L.GetDouble("Cl_p"); Cl_r = L.GetDouble("Cl_r"); Cl_dr = L.GetDouble("Cl_dr"); Cl_da = L.GetDouble("Cl_da");
	const XNode& N = Child("n");
	Cn_b = N.GetDouble("Cn_b"); Cn_p = N.GetDouble("Cn_p"); Cn_r = N.GetDouble("Cn_r"); Cn_dr = N.GetDouble("Cn_dr"); Cn_da = N.GetDouble("Cn_da");
	flap_drag = Aero->GetDouble("flap.drag", 0);
	flap_lift = Aero->GetDouble("flap.lift", 0);
	flap_moment = Aero->GetDouble("flap.moment", 0);
	flap_eff_ratio = Aero->GetDouble("flap.eff_ratio", 1.0);
	spoiler_drag = Aero->GetDouble("spoiler.drag", 0);
	spoiler_lift = Aero->GetDouble("spoiler.lift", 0);
	spoiler_moment = Aero->GetDouble("spoiler.moment", 0);
	retract_drag = Aero->GetDouble("retract.drag", 0);
	retract_lift = Aero->GetDouble("retract.lift", 0);
	propTorqueFactor = Aero->GetDouble("prop.torquefactor", 0.25);

	if (const XNode* Mi = Config.FindChild("mass_inertia"))
	{
		const bool Si = Mi->GetInt("units", 0) == 1;
		const double ToSlug = Si ? KG_TO_SLUG : 1.0;
		const double ToSlugFtFt = Si ? KG_M_M_TO_SLUG_FT_FT : 1.0;
		Mass = Mi->GetDouble("Mass") * ToSlug;
		I_xx = Mi->GetDouble("I_xx") * ToSlugFtFt;
		I_yy = Mi->GetDouble("I_yy") * ToSlugFtFt;
		I_zz = Mi->GetDouble("I_zz") * ToSlugFtFt;
		I_xz = Mi->GetDouble("I_xz") * ToSlugFtFt;
	}
	else
		XmlErrors().push_back("config: missing <mass_inertia>");

	wheels.Init(Model, B_ref, ParseAnimations(Model));

	// approximate trimmed flight velocity
	const double A = (Cm_a * Alpha_0 - Cm_0) / Cm_a;
	double Cl = CL_0 + CL_a * (A - Alpha_0);
	if (!(Cl >= 0.1)) Cl = 0.1;
	trimmedFlightVelocity = std::sqrt(Mass * kGravityFt * 2.0 / (S_ref * Cl * RhoSlugFt3(Env.originAltitudeFt)));
}

void LarcsimAirplane::InitState(const LaunchState& S)
{
	const double Vel = S.relVel * trimmedFlightVelocity;
	phi = S.phi;
	theta = S.theta;
	psi = S.psi;
	alpha = beta = 0;
	pos = S.pos;
	const double VHor = Vel * std::cos(S.theta);
	vLocal = V3(std::cos(S.psi) * VHor, std::sin(S.psi) * VHor, Vel * std::sin(-S.theta));
	omega = S.omega;
	vDot = V3();
	inputs = SimInputs();
	Env.gust.Reset();
	StepInit();
	power.InitStates(vWindBody * FT_TO_M);
}

void LarcsimAirplane::StepInit()
{
	vDotPast = posDotPast = omegaDotPast = V3();
	for (double& E : edotPast) E = 0;
	const double Cps = std::cos(psi * 0.5), Sps = std::sin(psi * 0.5);
	const double Cth = std::cos(theta * 0.5), Sth = std::sin(theta * 0.5);
	const double Cph = std::cos(phi * 0.5), Sph = std::sin(phi * 0.5);
	e0 = Cps * Cth * Cph + Sps * Sth * Sph;
	e1 = Cps * Cth * Sph - Sps * Sth * Cph;
	e2 = Cps * Sth * Cph + Sps * Cth * Sph;
	e3 = -Cps * Sth * Sph + Sps * Cth * Cph;
	UpdateL2B();

	SimInputs Zero;
	Aux(V3(), V3());
	V3 Fa, Ma, Fe, Me;
	Aero(Zero, M3(), V3(), Fa, Ma);
	Engine(0, Zero, Fe, Me);
	wheels.Update(Zero, Env, L2B, pos, omega, vRelGround, psi);
	Accel(Fa + Fe + wheels.forces, Ma + Me + wheels.moments);
	Aux(V3(), V3());
}

void LarcsimAirplane::UpdateL2B()
{
	M3& m = L2B;
	m.v[0][0] = e0 * e0 + e1 * e1 - e2 * e2 - e3 * e3;
	m.v[0][1] = 2 * (e1 * e2 + e0 * e3);
	m.v[0][2] = 2 * (e1 * e3 - e0 * e2);
	m.v[1][0] = 2 * (e1 * e2 - e0 * e3);
	m.v[1][1] = e0 * e0 - e1 * e1 + e2 * e2 - e3 * e3;
	m.v[1][2] = 2 * (e2 * e3 + e0 * e1);
	m.v[2][0] = 2 * (e1 * e3 + e0 * e2);
	m.v[2][1] = 2 * (e2 * e3 - e0 * e1);
	m.v[2][2] = e0 * e0 - e1 * e1 - e2 * e2 + e3 * e3;
}

void LarcsimAirplane::Update(const SimInputs& Inputs, double Dt, int Multiloop)
{
	const V3 VAir = Env.AirmassVelocityFt(pos[0], pos[1], pos[2]);
	const M3 Grad = WindGrad(0.5 * B_ref);
	for (int n = 0; n < Multiloop; ++n)
	{
		Step(Dt);
		const double Agl = -pos[2] - Env.SceneryHeightFt(pos[0], pos[1]);
		V3 GV, GW;
		Env.gust.Calc(Dt, std::max(0.0, Agl), vRelAirmass.Length(), B_ref, VAir, L2B, GV, GW);
		Aux(VAir, GV);
		SimInputs In = Inputs; // the battery may modify the throttle
		V3 Fa, Ma, Fe, Me;
		Aero(In, Grad, GW, Fa, Ma);
		Engine(Dt, In, Fe, Me);
		wheels.Update(In, Env, L2B, pos, omega, vRelGround, psi);
		Me[0] *= propTorqueFactor;
		Accel(Fa + Fe + wheels.forces, Ma + Me + wheels.moments);
		inputs = In;
	}
	if (!pos.IsFinite() || !std::isfinite(e0)) Env.OnCrash("numerical instability");
}

M3 LarcsimAirplane::WindGrad(double D)
{
	const double X = pos[0], Y = pos[1], Z = pos[2];
	const V3 Xp = Env.AirmassVelocityFt(X + D, Y, Z), Xm = Env.AirmassVelocityFt(X - D, Y, Z);
	const V3 Yp = Env.AirmassVelocityFt(X, Y + D, Z), Ym = Env.AirmassVelocityFt(X, Y - D, Z);
	const V3 Zp = Env.AirmassVelocityFt(X, Y, Z + D), Zm = Env.AirmassVelocityFt(X, Y, Z - D);
	M3 M;
	for (int i = 0; i < 3; ++i)
	{
		M.v[i][0] = (Xp[i] - Xm[i]) / (2 * D);
		M.v[i][1] = (Yp[i] - Ym[i]) / (2 * D);
		M.v[i][2] = (Zp[i] - Zm[i]) / (2 * D);
	}
	return M;
}

/** ls_step: Adams-Bashforth integration of accelerations, quaternion kinematics. */
void LarcsimAirplane::Step(double Dt)
{
	const double Dth = 0.5 * Dt;
	for (int i = 0; i < 3; ++i) vLocal[i] += (vDot[i] * 3 - vDotPast[i]) * Dth;
	vDotPast = vDot;
	const V3 PosDot = vLocal;

	for (int i = 0; i < 3; ++i) omega[i] += (omegaDot[i] * 3 - omegaDotPast[i]) * Dth;
	const double MaxW = 0.5 * kPi / Dt;
	const double Wl = omega.Length();
	if (Wl > MaxW) omega *= MaxW / Wl;
	omegaDotPast = omegaDot;

	const double P = omega[0], Q = omega[1], R = omega[2];
	const double Ed0 = 0.5 * (-P * e1 - Q * e2 - R * e3);
	const double Ed1 = 0.5 * (P * e0 - Q * e3 + R * e2);
	const double Ed2 = 0.5 * (P * e3 + Q * e0 - R * e1);
	const double Ed3 = 0.5 * (-P * e2 + Q * e1 + R * e0);
	double N0 = e0 + Dth * (Ed0 + edotPast[0]);
	double N1 = e1 + Dth * (Ed1 + edotPast[1]);
	double N2 = e2 + Dth * (Ed2 + edotPast[2]);
	double N3 = e3 + Dth * (Ed3 + edotPast[3]);
	const double Inv = 1.0 / std::sqrt(N0 * N0 + N1 * N1 + N2 * N2 + N3 * N3);
	e0 = N0 * Inv; e1 = N1 * Inv; e2 = N2 * Inv; e3 = N3 * Inv;
	edotPast[0] = Ed0; edotPast[1] = Ed1; edotPast[2] = Ed2; edotPast[3] = Ed3;
	UpdateL2B();
	theta = std::asin(std::max(-1.0, std::min(1.0, -L2B.v[0][2])));
	psi = L2B.v[0][0] == 0 ? 0 : std::atan2(L2B.v[0][1], L2B.v[0][0]);
	phi = L2B.v[2][2] == 0 ? 0 : std::atan2(L2B.v[1][2], L2B.v[2][2]);
	if (psi < 0) psi += 2 * kPi;

	for (int i = 0; i < 3; ++i) pos[i] += Dth * (PosDot[i] + posDotPast[i]);
	posDotPast = PosDot;
}

/** ls_aux: relative velocities, alpha/beta, atmosphere. */
void LarcsimAirplane::Aux(const V3& VAirmass, const V3& VGustBody)
{
	vRelGround = vLocal;
	vRelAirmass = vLocal - VAirmass;
	vWindBody = L2B.Mul(vRelAirmass) - VGustBody;
	Vrel = vWindBody.Length();
	alpha = vWindBody[0] == 0 ? 0 : std::atan2(vWindBody[2], vWindBody[0]);
	beta = Vrel == 0 ? 0 : std::asin(std::max(-1.0, std::min(1.0, vWindBody[1] / Vrel)));
	gravity = kGravityFt;
	density = RhoSlugFt3(-pos[2] + Env.originAltitudeFt);
}

/** ls_accel: forces & moments (body axes) to accelerations. */
void LarcsimAirplane::Accel(V3 F, V3 M)
{
	if (!F.IsFinite()) F = V3();
	if (!M.IsFinite()) M = V3();
	const V3 Fl = L2B.MulT(F);
	const double Im = 1.0 / Mass;
	vDot = V3(Im * Fl[0], Im * Fl[1], Im * Fl[2] + gravity);
	const double Ixz2 = I_xz * I_xz;
	const double C0 = 1 / (I_xx * I_zz - Ixz2);
	const double C1 = C0 * ((I_yy - I_zz) * I_zz - Ixz2);
	const double C4 = C0 * I_xz;
	const double C2 = C4 * (I_xx - I_yy + I_zz);
	const double C3 = C0 * I_zz;
	const double C7 = 1 / I_yy;
	const double C5 = C7 * (I_zz - I_xx);
	const double C6 = C7 * I_xz;
	const double C8 = C0 * ((I_xx - I_yy) * I_xx + Ixz2);
	const double C9 = C4 * (I_yy - I_zz - I_xx);
	const double C10 = C0 * I_xx;
	const double P = omega[0], Q = omega[1], R = omega[2];
	omegaDot = V3((C1 * R + C2 * P) * Q + C3 * M[0] + C4 * M[2],
	              C5 * R * P + C6 * (R * R - P * P) + C7 * M[1],
	              (C8 * P + C9 * R) * Q + C4 * M[0] + C10 * M[2]);
}

void LarcsimAirplane::Engine(double Dt, SimInputs& In, V3& F, V3& M)
{
	In.pitch = 1;
	V3 Fs, Ms;
	power.Step(Dt, In, vWindBody * FT_TO_M, Fs, Ms);
	F = Fs * N_TO_LBF;
	M = Ms * NM_TO_LBFFT;
}

/** Aerodynamic forces & moments (crrc_aero.c by Jan Kansky). */
void LarcsimAirplane::Aero(const SimInputs& In, const M3& GradLocal, const V3& WGustBody, V3& F, V3& M)
{
	const double Ca = std::cos(alpha), Sa = std::sin(alpha), Cb = std::cos(beta);
	const double Elevator = In.elevator, Aileron = In.aileron, Rudder = In.rudder, Flap = In.flap, Spoiler = In.spoiler;
	const double FlapEff = 1 - (1 - flap_eff_ratio) * Flap;
	const double GearExt = 1 - In.retract;
	const M3 Mb = L2B * (GradLocal * L2B.Transposed());
	const V3 WAtmo(Mb.v[2][1] + WGustBody[0], -Mb.v[2][0] + WGustBody[1], Mb.v[1][0] + WGustBody[2]);
	double Phat = 0, Qhat = 0, Rhat = 0;
	const double V = Vrel;
	if (V != 0)
	{
		Phat = (omega[0] - WAtmo[0]) * B_ref / (2 * V);
		Qhat = (omega[1] - WAtmo[1]) * C_ref / (2 * V);
		Rhat = (omega[2] - WAtmo[2]) * B_ref / (2 * V);
	}
	const double ClFlapOffset = flap_lift * FlapEff * Flap;
	const double ClOffset = ClFlapOffset + spoiler_lift * Spoiler + retract_lift * GearExt;
	const double ClLeft = CL_0 + CL_a * (alpha - Alpha_0 - Phat * eta_loc) + ClOffset;
	const double ClCent = CL_0 + CL_a * (alpha - Alpha_0) + ClOffset;
	const double ClRight = CL_0 + CL_a * (alpha - Alpha_0 + Phat * eta_loc) + ClOffset;
	double DL = 0, DC = 0, DR = 0;
	stalling = 0;
	const double ClMaxF = CL_max + 0.5 * ClFlapOffset;
	const double ClMinF = CL_min + 0.5 * ClFlapOffset;
	const double DropNeg = CL_drop * CL_min / CL_max;
	if (ClLeft > ClMaxF) { DL = ClMaxF - ClLeft - CL_drop; stalling = 1; }
	if (ClCent > ClMaxF) { DC = ClMaxF - ClCent - CL_drop; stalling = 1; }
	if (ClRight > ClMaxF) { DR = ClMaxF - ClRight - CL_drop; stalling = 1; }
	if (ClLeft < ClMinF) { DL = ClMinF - ClLeft - DropNeg; stalling = 1; }
	if (ClCent < ClMinF) { DC = ClMinF - ClCent - DropNeg; stalling = 1; }
	if (ClRight < ClMinF) { DR = ClMinF - ClRight - DropNeg; stalling = 1; }

	const double ClWing = 0.5 * (ClCent + DC) + 0.25 * (ClLeft + DL) + 0.25 * (ClRight + DR);
	const double CL = (ClWing + CL_q * Qhat + CL_de * Elevator) * Ca;
	flightCL = CL;
	const double CdAll = CD_prof + CD_CLsq * (ClWing - CL_CD0) * (ClWing - CL_CD0) + CD_AIsq * Aileron * Aileron +
	                     CD_ELsq * Elevator * Elevator + flap_drag * FlapEff * Flap * Flap + spoiler_drag * Spoiler + retract_drag * GearExt;
	const double CdScaled = V > 0.1 ? CdAll * std::pow(V / U_ref, Uexp_CD) : CdAll;
	const double ClRMod = Cl_r * ClWing / CL_0;
	const double CnPMod = Cn_p * ClWing / CL_0;
	const double DCdL = CD_stall * (1 - std::exp(-4 * std::fabs(DL) / 0.4));
	const double DCdC = CD_stall * (1 - std::exp(-4 * std::fabs(DC) / 0.4));
	const double DCdR = CD_stall * (1 - std::exp(-4 * std::fabs(DR) / 0.4));
	const double DCl = -0.25 * (DR - DL) * eta_loc;
	const double DCn = 0.25 * (DCdR - DCdL) * eta_loc;
	const double DClStall = DCl * Ca - DCn * Sa;
	const double DCnStall = DCl * Sa + DCn * Ca;
	const double DCmStall = (0.25 * DL + 0.5 * DC + 0.25 * DR) * CG_arm;
	const double ClW = Cl_b * beta + Cl_p * Phat + ClRMod * Rhat + DClStall + Cl_da * Aileron;
	const double CD = CdScaled + std::pow(std::fabs(CL) + std::fabs(2 * ClW), 2) * S_ref / (B_ref * B_ref * kPi * span_eff) + 0.25 * DCdL + 0.5 * DCdC + 0.25 * DCdR;

	const double Cx = -CD * Ca + CL * Sa * Cb * Cb;
	const double Cz = -CD * Sa - CL * Ca * Cb * Cb;
	const double Cy = CY_b * beta + CY_p * Phat + CY_r * Rhat + CY_dr * Rudder;
	const double Cl = Cl_b * beta + Cl_p * Phat + ClRMod * Rhat + Cl_dr * Rudder + Cl_da * Aileron + DClStall;
	const double Cn = Cn_b * beta + CnPMod * Phat + Cn_r * Rhat + Cn_dr * Rudder + Cn_da * Aileron + DCnStall;
	const double Cm = Cm_0 + Cm_a * (alpha - Alpha_0) + Cm_q * Qhat + Cm_de * Elevator + DCmStall + flap_moment * FlapEff * Flap * (1 - stalling) + spoiler_moment * Spoiler;
	const double QS = 0.5 * density * V * V * S_ref;
	F = V3(Cx * QS, Cy * QS, Cz * QS);
	M = V3(Cl * QS * B_ref, Cm * QS * C_ref, Cn * QS * B_ref);
}

double LarcsimAirplane::GroundSpeedFt() const
{
	return std::sqrt(vLocal[0] * vLocal[0] + vLocal[1] * vLocal[1]);
}
} // namespace crrc
