// Skyfield RC - hardpoints / wheels. Port of CRRCSim gear01/gear.cpp (GPL v2).
#include "CrrcGear.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace crrc
{
std::vector<Animation> ParseAnimations(const XNode& Model)
{
	std::vector<Animation> Out;
	const XNode* A = Model.FindChild("animations");
	if (!A) return Out;
	for (const auto& An : A->Children)
	{
		const XNode* Obj = An->FindChild("object");
		if (!Obj) continue;
		Animation Anim;
		int NHinge = 0;
		for (const auto& C : An->Children)
		{
			if (C->Name == "hinge")
			{
				if (NHinge < 2) Anim.hinge[NHinge] = V3(C->GetDouble("x", 0), C->GetDouble("y", 0), C->GetDouble("z", 0));
				++NHinge;
			}
			else if (C->Name == "control")
			{
				const Steering Ch = SteeringFromString(C->GetString("mapping", "NOTHING"));
				if (Ch != Steering::Nothing) Anim.controls.emplace_back(Ch, C->GetDouble("gain", 1) * (IsDoubledChannel(Ch) ? 2 : 1));
			}
		}
		if (NHinge < 2 || Anim.controls.empty()) continue;
		Anim.name = Obj->GetString("name", "no_name_set");
		Anim.type = An->GetString("type", "");
		Anim.maxAngle = Obj->GetDouble("max_angle", 0);
		Out.push_back(Anim);
	}
	return Out;
}

double AnimationAngle(const Animation& A, const SimInputs& In)
{
	double Ang = 0;
	for (const auto& C : A.controls) Ang += InputValue(In, C.first) * C.second * A.maxAngle;
	const double M = std::fabs(A.maxAngle);
	return std::max(-M, std::min(M, Ang));
}

void WheelSystem::Init(const XNode& Model, double DefSpan, const std::vector<Animation>& Anims)
{
	animations = Anims;
	V3 PCG;
	if (const XNode* Cg = Model.FindChild("CG"))
	{
		PCG = V3(Cg->GetDouble("x", 0), Cg->GetDouble("y", 0), Cg->GetDouble("z", 0));
		if (Cg->GetDouble("units", 0) == 1) PCG *= M_TO_FT;
	}
	zLow = zHigh = 0;
	wheels.clear();
	const XNode* Ws = Model.FindChild("wheels");
	if (!Ws)
	{
		spanFt = DefSpan;
		return;
	}
	double ToFt = 1, ToLbfPerFt = 1, ToLbf = 1;
	if (Ws->GetInt("units", 0) == 1)
	{
		ToFt = M_TO_FT;
		ToLbfPerFt = FT_TO_M / LBF_TO_N;
		ToLbf = N_TO_LBF;
	}
	double Span = 0;
	int N = 0;
	for (const auto& E : Ws->Children)
	{
		Wheel W;
		W.id = N++;
		W.p = V3(E->GetDouble("pos.x") * ToFt - PCG[0], E->GetDouble("pos.y") * ToFt - PCG[1], E->GetDouble("pos.z") * ToFt - PCG[2]);
		const std::string AnimName = E->GetString("pos.animation", "");
		if (!AnimName.empty())
			for (size_t i = 0; i < animations.size(); ++i)
				if (animations[i].name == AnimName) W.anim = static_cast<int>(i);
		W.springConstant = E->GetDouble("spring.constant") * ToLbfPerFt;
		W.springDamping = E->GetDouble("spring.damping") * ToLbfPerFt;
		W.maxForce = E->GetDouble("spring.max_force", 9999) * ToLbf;
		W.percentBrake = E->GetDouble("percent_brake");
		W.casterAngle = E->GetDouble("caster_angle_rad");
		if (E->HasChild("steering"))
		{
			W.steering = SteeringFromString(E->GetString("steering.mapping", "NOTHING"));
			W.steeringMaxAngle = E->GetDouble("steering.max_angle", 1.0);
		}
		wheels.push_back(W);
		Span = std::max(Span, W.p[1]);
		zLow = std::max(zLow, W.p[2]);
		zHigh = std::min(zHigh, W.p[2]);
	}
	spanFt = Span > 0 ? 2 * Span : DefSpan;
}

V3 WheelSystem::WheelPos(const Wheel& W, const SimInputs& In) const
{
	if (W.anim < 0) return W.p;
	const Animation& A = animations[static_cast<size_t>(W.anim)];
	// CRRCSim applies the hinge (raw model units) to the CG-relative position
	return RotateAbout(W.p, A.hinge[0], A.hinge[1] - A.hinge[0], AnimationAngle(A, In));
}

void WheelSystem::Update(const SimInputs& In, GearEnvironment& Env, const M3& L2B, const V3& PosCG, const V3& Omega, const V3& VLocal, double Psi)
{
	constexpr double SlidingMu = 0.55, RollingMu = 0.01, MaxBrakeMu = 0.6, MaxMu = 0.8, BkoutV = 0.1, SkidV = 1.0;
	const double BetaMu = MaxMu / (SkidV - BkoutV);
	forces = moments = V3();
	maxLoadRatio = 0;
	for (Wheel& W : wheels)
	{
		const V3 PBody = WheelPos(W, In);
		const V3 PRwy = L2B.MulT(PBody) + PosCG;
		const V3 VWheel = L2B.MulT(Cross(Omega, PBody)) + VLocal;

		const double Steer = W.steering != Steering::Nothing ? 2 * InputValue(In, W.steering) * W.steeringMaxAngle : 0.0;
		const double Hdg = W.casterAngle + Steer + Psi;
		const double Ch = std::cos(Hdg), Sh = std::sin(Hdg);
		const double VFwd = VWheel[0] * Ch + VWheel[1] * Sh;
		const double VSide = VWheel[1] * Ch - VWheel[0] * Sh;

		double N = 0;
		const double ZEarth = -Env.SceneryHeightFt(PRwy[0], PRwy[1]);
		W.contact = false;
		if (PRwy[2] > ZEarth)
		{
			N = W.springConstant * (ZEarth - PRwy[2]) - VWheel[2] * W.springDamping;
			W.contact = true;
		}
		W.load = -N;
		if (W.maxForce < 9999) maxLoadRatio = std::max(maxLoadRatio, -N / W.maxForce);
		if (-N > W.maxForce)
		{
			char Buf[128];
			std::snprintf(Buf, sizeof(Buf), "hardpoint %d overloaded (%.1f lbf > %.1f lbf)", W.id, -N, W.maxForce);
			Env.OnCrash(Buf);
		}

		const double FwdMu = (MaxBrakeMu - RollingMu) * W.percentBrake + RollingMu;
		const double AbsSide = std::fabs(VSide);
		double SideMu = SlidingMu;
		if (AbsSide < SkidV) SideMu = (AbsSide - BkoutV) * BetaMu;
		if (AbsSide < BkoutV) SideMu = 0;
		double FF = FwdMu * N, FS = SideMu * N;
		if (VFwd < 0) FF = -FF;
		if (VSide < 0) FS = -FS;

		const V3 FLocal(FF * Ch - FS * Sh, FF * Sh + FS * Ch, N);
		W.F = L2B.Mul(FLocal);
		W.M = Cross(PBody, W.F);
		forces += W.F;
		moments += W.M;
	}
}

double WheelSystem::LowestPoint(const M3& L2B, const SimInputs& In) const
{
	double Z = -1e30;
	for (const Wheel& W : wheels) Z = std::max(Z, L2B.MulT(WheelPos(W, In))[2]);
	return Z > -1e29 ? Z : 0.0;
}

bool WheelSystem::AnyContact() const
{
	for (const Wheel& W : wheels)
		if (W.contact) return true;
	return false;
}
} // namespace crrc
