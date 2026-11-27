// Skyfield RC - electric power system. Port of CRRCSim src/mod_fdm/power/*.cpp (GPL v2).
#include "CrrcPower.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace crrc
{
namespace
{
constexpr double kEtaSteller = 0.95; // speed controller efficiency
constexpr double kThrPerS = 3.0;
constexpr double kRho = 1.225;
constexpr double kEtaProp = 0.65;

/** Least squares y = a + b*x */
void LinReg(const std::vector<std::pair<double, double>>& Pts, double& A, double& B)
{
	const double N = static_cast<double>(Pts.size());
	double Sx = 0, Sy = 0, Sxx = 0, Sxy = 0;
	for (const auto& Pt : Pts)
	{
		Sx += Pt.first;
		Sy += Pt.second;
		Sxx += Pt.first * Pt.first;
		Sxy += Pt.first * Pt.second;
	}
	const double Den = N * Sxx - Sx * Sx;
	B = Den != 0.0 ? (N * Sxy - Sx * Sy) / Den : 0.0;
	A = N > 0.0 ? (Sy - B * Sx) / N : 0.0;
}

const XNode& External(const XNode& Xml, const char* Folder, const ExternalFiles& Files)
{
	if (const std::string* Fn = Xml.Attr("filename"))
	{
		const auto It = Files.find(std::string(Folder) + "/" + *Fn);
		if (It != Files.end() && It->second) return *It->second;
		XmlErrors().push_back(std::string("missing external power file ") + Folder + "/" + *Fn + ".xml");
	}
	return Xml;
}
} // namespace

// ------------------------------------------------------------------ Gearing
void Gearing::ReloadGearing(const XNode& Xml)
{
	if (const XNode* G = Xml.FindChild("gearing"))
	{
		i = G->GetDouble("i", i);
		J_G = G->GetDouble("J", J);
	}
}

// ---------------------------------------------------------------- EngineDCM
void EngineDCM::ReloadParams(const XNode& Xml, const ExternalFiles& Files)
{
	ReloadGearing(Xml);
	const XNode& Eng = External(Xml, "engine", Files);
	if (Eng.GetInt("calc", 0) != 0)
	{
		std::vector<std::pair<double, double>> Pts;
		if (const XNode* Data = Eng.FindChild("data"))
			for (const auto& D : Data->Children)
			{
				const double UK = D->GetDouble("U_K"), IM = D->GetDouble("I_M");
				const double Om = D->GetDouble("n") * 2 * kPi;
				Pts.emplace_back(Om / IM, UK / IM);
			}
		LinReg(Pts, R_I, k_M);
		const XNode* Idle = Eng.FindChild("data_idle");
		if (Idle && Idle->Children.size() == 1)
		{
			M_r = Idle->Children[0]->GetDouble("I_M") * k_M;
			k_r = 0;
		}
		else if (Idle)
		{
			std::vector<std::pair<double, double>> P2;
			for (const auto& D : Idle->Children)
			{
				const double UK = D->GetDouble("U_K"), IM = D->GetDouble("I_M");
				P2.emplace_back((UK - R_I * IM) / k_M, IM);
			}
			double A = 0, B = 0;
			LinReg(P2, A, B);
			M_r = A * k_M;
			k_r = B * k_M;
		}
	}
	else
	{
		R_I = Eng.GetDouble("R_I");
		k_M = Eng.GetDouble("k_M");
		M_r = Eng.GetDouble("I_0") * k_M;
		k_r = 0;
	}
	J = Eng.GetDouble("J_M");
	throttleRateMax = Eng.GetDouble("rate_max", kThrPerS);
}

void EngineDCM::ReloadAutomagic(const XNode& Xml, AutomagicCtx& Ctx)
{
	const XNode* E = Xml.FindChild("battery.shaft.engine");
	if (!E)
	{
		XmlErrors().push_back("automagic: battery.shaft.engine missing");
		return;
	}
	throttleRateMax = E->GetDouble("rate_max", kThrPerS);
	const double Pmech = Ctx.MP * 2 * kPi * Ctx.nP;
	double U = 10;
	if (Pmech > 60) U = U + Pmech * (24 - U) / (1000 - 60);
	Ctx.U = U / kEtaSteller;
	const double OmegaP = E->GetDouble("automagic.omega_p");
	k_M = U / OmegaP;
	const double EtaOpt = E->GetDouble("automagic.eta_opt");
	const double RI_I0 = U * (EtaOpt - 2 * std::sqrt(EtaOpt) + 1);
	const double Eta = E->GetDouble("automagic.eta");
	auto Sq = [](double X) { return X * X; };
	const double OmegaNenn = (-std::sqrt(Sq(Eta - 1) * U * U - 2 * (Eta + 1) * RI_I0 * U + Sq(RI_I0)) + (Eta + 1) * U - RI_I0) / (2 * k_M);
	const double IM = Pmech / (U * Eta);
	Ctx.I = IM;
	R_I = (U - k_M * OmegaNenn) / IM;
	M_r = (RI_I0 / R_I) * k_M;
	k_r = 0;
	J_G = 0;
	i = OmegaNenn / 2.0 / kPi / Ctx.nP;
	J = Pmech / OmegaNenn * 0.5 / OmegaNenn;
}

void EngineDCM::Step(PowerValuesStep& V)
{
	const double Om = i * V.omega;
	if (V.U < 0.01)
		throttleVal = 0;
	else
	{
		const double In = std::min(1.0, V.inputs->throttle);
		const double DMax = throttleRateMax * V.dt;
		throttleVal += std::max(-DMax, std::min(DMax, In - throttleVal));
	}
	const double UK = throttleVal * V.U * kEtaSteller;
	const double IM = (UK - Om * k_M) / R_I;
	double MM = k_M * IM - k_r * Om;
	MM += Om > 0 ? -M_r : M_r;
	V.momentShaft += MM * i;
	if (IM > 0) V.I += IM * throttleVal;
	current = std::max(0.0, IM * throttleVal);
}

bool EngineDCM::InitStates(const V3&, double&)
{
	throttleVal = 0;
	return false;
}

// ---------------------------------------------------------------- Propeller
void Propeller::ReloadTune(const XNode& Xml)
{
	const XNode* T = Xml.FindChild("tune");
	if (!T)
	{
		k_F = k_V = k_P = k_Pfac = 1;
		return;
	}
	k_F = T->GetDouble("F_V0_scale", 1);
	k_V = T->GetDouble("V_F0_scale", 1);
	k_P = T->GetDouble("P_scale", 1);
	k_Pfac = T->GetDouble("Pfactor_scale", 1);
}

void Propeller::CalcDownthrust(const XNode& Xml)
{
	const XNode* P = Xml.FindChild("pos");
	if (!P)
	{
		downthrust = rightthrust = 0;
		dirThrust = mulForce = V3(1, 0, 0);
		mulMoment = V3(0, 0, 0);
		return;
	}
	downthrust = kPi * P->GetDouble("downthrust", 0) / 180.0;
	rightthrust = kPi * P->GetDouble("rightthrust", 0) / 180.0;
	const V3 Dir(std::cos(downthrust) * std::cos(rightthrust), std::cos(downthrust) * std::sin(rightthrust), std::sin(downthrust));
	const V3 Pos(P->GetDouble("x", 0), P->GetDouble("y", 0), P->GetDouble("z", 0));
	dirThrust = mulForce = Dir;
	mulMoment = V3(Dir[2] * Pos[1] - Dir[1] * Pos[2], -Dir[2] * Pos[0] + Dir[0] * Pos[2], Dir[1] * Pos[0] - Dir[0] * Pos[1]);
}

void Propeller::ReloadParams(const XNode& Xml, const ExternalFiles& Files)
{
	ReloadGearing(Xml);
	const XNode& Prop = External(Xml, "propeller", Files);
	D = Prop.GetDouble("D");
	H = Prop.GetDouble("H");
	J = Prop.GetDouble("J");
	rot = Prop.GetDouble("rotation", 1);
	omegaFold = Prop.GetDouble("n_fold", -1) * 2 * kPi;
	ReloadTune(Xml);
	CalcDownthrust(Xml);
}

void Propeller::ReloadAutomagic(const XNode& Xml, AutomagicCtx& Ctx)
{
	const XNode* Prop = Xml.FindChild("battery.shaft.propeller");
	if (!Prop)
	{
		XmlErrors().push_back("automagic: battery.shaft.propeller missing");
		return;
	}
	D = Prop->GetDouble("D");
	H = Prop->GetDouble("H");
	J = Prop->GetDouble("J");
	rot = Prop->GetDouble("rotation", 1);
	omegaFold = Prop->GetDouble("n_fold", -1) * 2 * kPi;
	ReloadTune(*Prop);
	k_F = k_V = k_P = 1;
	const double F = Xml.GetDouble("F");
	const double Vv = Xml.GetDouble("V");
	const double N = std::sqrt(8 * F / (kPi * D * D * kRho) + Vv * Vv) / H;
	const double M = F * (Vv + (Vv + H * N) / 2) / (2 * kPi * N) * i / kEtaProp;
	Ctx.nP = N;
	Ctx.MP = M;
	CalcDownthrust(*Prop);
}

void Propeller::Step(PowerValuesStep& V)
{
	const double Om = i * V.omega;
	const double N = Om / (2 * kPi);
	thrust = 0;
	if (Om < omegaFold && omegaFold > 0)
	{
		folded = true;
		V.propFreq = 0;
		return;
	}
	folded = false;
	V.propFreq = N;
	if (N <= 0) return;
	const double Vp = V.inputs->pitch * H * N;
	const double VX = V.VRelAir[0];
	const double Vw = std::sqrt(V.VRelAir[1] * V.VRelAir[1] + V.VRelAir[2] * V.VRelAir[2]);
	const double Vy = V.VRelAir[1] - rightthrust * VX;
	const double Vz = V.VRelAir[2] - downthrust * VX;
	filterVal = Vp - VX / (1.0 + (k_V - 1.0) * VX / Vp); // PT1 with tau = 0
	double FX = kPi * 0.25 * D * D * kRho * k_F * std::fabs(VX + 0.5 * filterVal) * filterVal;
	const double P = k_P * FX * (VX + 0.5 * filterVal) / kEtaProp;
	const double M = P / Om * i;
	double MPfac = 0;
	if (FX > 0)
	{
		double X = std::fabs(Vw / Vp);
		if (std::isfinite(X))
		{
			if (X > 3) X = 3;
			const double Fact = 1 - 0.20037 * X * X + 0.0825119 * X * X * X - 0.00997873 * X * X * X * X;
			FX = FX / Fact;
		}
		MPfac = -k_Pfac * kPi * 0.25 * D * D * 0.5 * Vp * Vp / Om;
	}
	thrust = FX;
	V.momentShaft -= M;
	*V.force += mulForce * FX;
	const V3 MulPfac(0, Vy, Vz);
	*V.moment += mulMoment * FX - dirThrust * (rot * M) + MulPfac * (rot * MPfac);
}

bool Propeller::InitStates(const V3& VInit, double& Omega)
{
	filterVal = 0;
	folded = true;
	if (omegaFold < 0)
	{
		Omega = 2 * kPi * VInit[0] / H;
		return true;
	}
	return false;
}

// ------------------------------------------------------------- SimpleThrust
void SimpleThrust::ReloadParams(const XNode& Xml, const ExternalFiles&)
{
	ReloadGearing(Xml);
	k_F = Xml.GetDouble("k_F");
	k_M = Xml.GetDouble("k_M");
}

void SimpleThrust::Step(PowerValuesStep& V)
{
	const double Om = i * V.omega;
	(*V.force)[0] += Om * k_F;
	V.momentShaft -= Om * k_M * i;
	V.propFreq = Om / (2 * kPi);
}

// -------------------------------------------------------------------- Shaft
Shaft::Shaft()
{
	gear.emplace_back(new Propeller());
	gear.emplace_back(new EngineDCM());
}

Shaft::Shaft(const XNode& Xml)
{
	for (const auto& C : Xml.Children)
	{
		if (C->Name == "engine") gear.emplace_back(new EngineDCM());
		else if (C->Name == "propeller") gear.emplace_back(new Propeller());
		else if (C->Name == "simplethrust") gear.emplace_back(new SimpleThrust());
	}
}

void Shaft::ReloadParams(const XNode& Xml, const ExternalFiles& Files)
{
	brake = Xml.GetDouble("brake", 1) != 0;
	double Jges = Xml.GetDouble("J", 0);
	size_t N = 0;
	for (const auto& C : Xml.Children)
	{
		if ((C->Name == "engine" || C->Name == "propeller" || C->Name == "simplethrust") && N < gear.size())
		{
			gear[N]->ReloadParams(*C, Files);
			Jges += gear[N++]->GetJ();
		}
	}
	J_inv = Jges > 0 ? 1 / Jges : 1e6;
}

void Shaft::ReloadAutomagic(const XNode& Xml, AutomagicCtx& Ctx)
{
	const XNode* S = Xml.FindChild("battery.shaft");
	brake = S ? S->GetDouble("brake", 1) != 0 : true;
	for (auto& G : gear) G->ReloadAutomagic(Xml, Ctx);
	J_inv = 1 / (gear[0]->GetJ() + gear[1]->GetJ());
}

void Shaft::Step(PowerValuesStep& V)
{
	V.omega = omega;
	V.momentShaft = 0;
	for (auto& G : gear) G->Step(V);
	if ((V.inputs->throttle < 0.05 || V.U < 0.01) && brake)
	{
		omega = 0;
		omegaDotOld = 0;
	}
	else
	{
		const double D = V.momentShaft * J_inv; // Adams-Bashforth 2
		omega += (D * 3 - omegaDotOld) * 0.5 * V.dt;
		omegaDotOld = D;
	}
}

void Shaft::InitStates(const V3& VInit)
{
	omega = 0;
	omegaDotOld = 0;
	double Om = 0;
	for (auto& G : gear)
	{
		double O = 0;
		if (G->InitStates(VInit, O)) Om = O;
	}
	omega = Om;
}

// ------------------------------------------------------------------ Battery
Battery::Battery() { shafts.emplace_back(new Shaft()); }

Battery::Battery(const XNode& Xml)
{
	for (const XNode* S : Xml.ChildrenNamed("shaft")) shafts.emplace_back(new Shaft(*S));
}

void Battery::ReloadParams(const XNode& Xml, const ExternalFiles& Files)
{
	throttleMin = Xml.GetDouble("throttle_min", 0);
	const XNode& Bat = External(Xml, "battery", Files);
	C_0 = Bat.GetDouble("C") * 3600;
	R_I = Bat.GetDouble("R_I");
	U_off = Bat.GetDouble("U_off");
	const double U0 = Bat.GetDouble("U_0");
	voltage.clear();
	if (const XNode* Tab = Bat.FindChild("U_0rel"))
	{
		const std::string& T = Tab->Text;
		size_t Start = 0, Pos;
		while ((Pos = T.find(';', Start)) != std::string::npos && Start < T.size())
		{
			voltage.push_back(U0 * std::strtod(T.substr(Start, Pos - Start).c_str(), nullptr));
			Start = Pos + 1;
		}
	}
	if (voltage.size() < 2) voltage.assign(2, U0);
	size_t N = 0;
	for (const XNode* S : Xml.ChildrenNamed("shaft"))
		if (N < shafts.size()) shafts[N++]->ReloadParams(*S, Files);
}

void Battery::ReloadAutomagic(const XNode& Xml)
{
	AutomagicCtx Ctx;
	shafts[0]->ReloadAutomagic(Xml, Ctx);
	R_I = 0;
	U_off = 1;
	const XNode* Descr = Xml.FindChild("battery");
	C_0 = Ctx.I * (Descr ? Descr->GetDouble("automagic.T") : 420.0);
	throttleMin = Descr ? Descr->GetDouble("throttle_min", 0) : 0.0;
	voltage.assign(2, Ctx.U);
}

void Battery::Step(PowerValuesStep& V)
{
	double Thr = V.inputs->throttle;
	if (Thr < throttleMin && throttleOld > 0)
	{
		Thr = throttleMin;
		V.inputs->throttle = throttleMin;
	}
	throttleOld = Thr;
	if (U < U_off || C <= 0 || uOffStatus == 1)
	{
		uOffStatus = (uOffStatus == 1 && Thr < 0.05) ? 0 : 1;
		V.U = 0;
	}
	else
		V.U = U;
	V.I = 0;
	for (auto& S : shafts) S->Step(V);
	const double D = -V.I; // capacity integrator (Adams-Bashforth 2)
	C += (D * 3 - CDotOld) * 0.5 * V.dt;
	CDotOld = D;
	if (C < 0)
	{
		C = 0;
		CDotOld = 0;
	}
	const double Rel = C / C_0;
	if (V.batCapLeftMin > Rel) V.batCapLeftMin = Rel;
	const size_t Size = voltage.size();
	const double F = std::min(static_cast<double>(Size - 1) - 1e-9, static_cast<double>(Size - 1) * (C_0 - C) / C_0);
	const size_t Idx = static_cast<size_t>(std::max(0.0, std::floor(F)));
	U = voltage[Idx] + (voltage[Idx + 1] - voltage[Idx]) * (F - static_cast<double>(Idx));
	U -= R_I * V.I;
}

void Battery::InitStates(const V3& VInit)
{
	U = voltage.empty() ? 0 : voltage[0];
	throttleOld = 0;
	uOffStatus = 0;
	C = C_0;
	CDotOld = 0;
	for (auto& S : shafts) S->InitStates(VInit);
}

// -------------------------------------------------------------------- Power
Power::Power(const XNode& Config, const ExternalFiles& Files)
{
	const XNode* P = Config.FindChild("power");
	if (!P) return;
	for (const auto& B : P->Children)
	{
		if (B->Name == "battery")
		{
			std::unique_ptr<Battery> Bat(new Battery(*B));
			Bat->ReloadParams(*B, Files);
			batteries.push_back(std::move(Bat));
		}
		else if (B->Name == "automagic")
		{
			std::unique_ptr<Battery> Bat(new Battery());
			Bat->ReloadAutomagic(*B);
			batteries.push_back(std::move(Bat));
		}
	}
	InitStates(V3());
}

template <typename F>
static void ForEachProp(const std::vector<std::unique_ptr<Battery>>& Bats, F Fn)
{
	for (const auto& B : Bats)
		for (const auto& S : B->shafts)
			for (const auto& G : S->gear)
				if (const Propeller* P = G->AsPropeller()) Fn(*P);
}

double Power::PropDiameter() const
{
	double D = 0;
	ForEachProp(batteries, [&](const Propeller& P) { if (D == 0) D = P.D; });
	return D;
}

bool Power::PropFolding() const
{
	bool F = false;
	ForEachProp(batteries, [&](const Propeller& P) { F = F || P.omegaFold > 0; });
	return F;
}

bool Power::PropFolded() const
{
	bool F = true;
	ForEachProp(batteries, [&](const Propeller& P) { F = P.folded; });
	return F;
}

double Power::ThrustN() const
{
	double T = 0;
	ForEachProp(batteries, [&](const Propeller& P) { T += P.thrust; });
	return T;
}

void Power::Step(double Dt, SimInputs& Inputs, const V3& VRelAir, V3& Force, V3& Moment)
{
	const int Mul = 2;
	V3 DummyF, DummyM;
	PowerValuesStep V;
	V.dt = Dt / Mul;
	V.inputs = &Inputs;
	V.VRelAir = VRelAir;
	V.force = &DummyF;
	V.moment = &DummyM;
	for (int M = 0; M < Mul - 1; ++M)
		for (auto& B : batteries) B->Step(V);
	V.force = &Force;
	V.moment = &Moment;
	double USum = 0, ISum = 0;
	for (auto& B : batteries)
	{
		B->Step(V);
		USum += V.U;
		ISum += V.I;
	}
	propFreq = V.propFreq;
	batCapLeft = V.batCapLeftMin;
	voltage = batteries.empty() ? 0 : USum / static_cast<double>(batteries.size());
	current = ISum;
}

void Power::InitStates(const V3& VInit)
{
	for (auto& B : batteries) B->InitStates(VInit);
	propFreq = 0;
}

std::vector<std::string> ExternalRefs(const XNode& Config)
{
	std::vector<std::string> Out;
	const XNode* P = Config.FindChild("power");
	if (!P) return Out;
	std::vector<const XNode*> Stack{P};
	while (!Stack.empty())
	{
		const XNode* N = Stack.back();
		Stack.pop_back();
		for (const auto& C : N->Children)
		{
			const std::string* Fn = C->Attr("filename");
			if (Fn && (C->Name == "battery" || C->Name == "engine" || C->Name == "propeller")) Out.push_back(C->Name + "/" + *Fn);
			Stack.push_back(C.get());
		}
	}
	return Out;
}
} // namespace crrc
