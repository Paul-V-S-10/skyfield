// Standalone test for the C++ CRRCSim flight model (no Unreal needed).
// Flies every fixed-wing model hands-off from an air start over flat ground
// in still air and prints the state, for comparison with the TypeScript port.
//
// Build (any C++17 compiler), from this folder:
//   zig c++ -std=c++17 -O2 -I../../Source/SkyfieldRC/FlightModel FdmTest.cpp ../../Source/SkyfieldRC/FlightModel/*.cpp -o FdmTest.exe
//   cl /std:c++17 /O2 /EHsc /I..\..\Source\SkyfieldRC\FlightModel FdmTest.cpp ..\..\Source\SkyfieldRC\FlightModel\*.cpp
// Run:
//   FdmTest.exe <models-folder> [model.xml ...]
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "CrrcLarcsim.h"

using namespace crrc;

class FlatEnv : public FdmEnvironment
{
public:
	std::string crash;
	double SceneryHeightFt(double, double) override { return 0.0; }
	V3 AirmassVelocityFt(double, double, double) override { return V3(); }
	void OnCrash(const std::string& Info) override
	{
		if (crash.empty()) crash = Info;
	}
};

static bool ReadAll(const std::string& Path, std::string& Out)
{
	std::ifstream F(Path, std::ios::binary);
	if (!F) return false;
	std::stringstream Ss;
	Ss << F.rdbuf();
	Out = Ss.str();
	return true;
}

int main(int Argc, char** Argv)
{
	if (Argc < 2)
	{
		std::printf("usage: FdmTest <models-folder> [model.xml ...]\n");
		return 1;
	}
	const std::string Dir = Argv[1];
	std::vector<std::string> Models;
	for (int i = 2; i < Argc; ++i) Models.push_back(Argv[i]);
	if (Models.empty())
		Models = {"Angel_S30E.xml", "FlexiflyXLM.xml", "Generic_F3F.xml", "PilatusB4.xml", "PilatusB4_26.xml", "allegro.xml",
		          "apogee.xml", "biplane2.xml", "fireworks3_d.xml", "gap65.xml", "k2.xml", "mav.xml", "melyan_01.xml",
		          "outrage.xml", "quickie01.xml", "sovereign.xml", "sport.xml", "superzagi.xml", "supra_a.xml", "wasabi.xml",
		          "zagi-xs.xml", "zipper.xml"};
	int Failures = 0;
	for (const std::string& M : Models)
	{
		XmlErrors().clear();
		AircraftDefinition Def = LoadAircraftDefinition(M, 0, [&](const std::string& Rel, std::string& Out) { return ReadAll(Dir + "/" + Rel, Out); });
		if (!Def.model || !Def.error.empty())
		{
			std::printf("%-18s LOAD ERROR: %s\n", M.c_str(), Def.error.c_str());
			++Failures;
			continue;
		}
		FlatEnv Env;
		Env.gust.intensity = 0;
		LarcsimAirplane Ac(*Def.model, *Def.config, Def.files, Env);
		if (!XmlErrors().empty())
		{
			std::printf("%-18s XML: %s\n", M.c_str(), XmlErrors()[0].c_str());
			++Failures;
		}
		LaunchState S;
		S.relVel = 1;
		S.psi = kPi;
		S.pos = V3(0, 0, -80 * M_TO_FT);
		Ac.InitState(S);
		SimInputs In;
		const double Dt = 1.0 / 360.0;
		for (int k = 0; k < 200; ++k)
		{
			Ac.Update(In, Dt, 36);
			if (!Env.crash.empty()) break;
		}
		std::printf("%-18s trim=%5.1f V=%5.1f sink=%5.2f pitch=%4.0f roll=%4.0f alt=%4.0f prop=%s%s\n", M.c_str(),
		            Ac.trimmedFlightVelocity * FT_TO_M, Ac.Vrel * FT_TO_M, Ac.vLocal[2] * FT_TO_M, Ac.theta * 57.2958, Ac.phi * 57.2958,
		            -Ac.pos[2] * FT_TO_M, Ac.power.HasEngine() ? "yes" : "no", Env.crash.empty() ? "" : (" CRASH: " + Env.crash).c_str());
	}

	// powered take-off check (Angel S30E, full throttle on the ground)
	{
		XmlErrors().clear();
		AircraftDefinition Def = LoadAircraftDefinition("Angel_S30E.xml", 0, [&](const std::string& Rel, std::string& Out) { return ReadAll(Dir + "/" + Rel, Out); });
		if (Def.model && Def.error.empty())
		{
			FlatEnv Env;
			Env.gust.intensity = 0;
			LarcsimAirplane Ac(*Def.model, *Def.config, Def.files, Env);
			LaunchState S;
			S.relVel = 0;
			S.theta = 0.22;
			S.psi = 1.5 * kPi;
			const M3 L2B = EulerToLocalToBody(0, S.theta, S.psi);
			S.pos = V3(0, 0, -Ac.wheels.LowestPoint(L2B, SimInputs()) - 0.02);
			Ac.InitState(S);
			SimInputs In;
			In.throttle = 1;
			for (int t = 0; t <= 6; ++t)
			{
				std::printf("takeoff t=%ds V=%5.1f alt=%5.1f pitch=%5.1f rpm=%6.0f I=%5.1fA thrust=%5.1fN%s\n", t, Ac.Vrel * FT_TO_M, -Ac.pos[2] * FT_TO_M,
				            Ac.theta * 57.2958, Ac.PropRpm(), Ac.power.current, Ac.power.ThrustN(), Env.crash.empty() ? "" : " CRASH");
				In.elevator = t >= 3 ? -0.06 : 0;
				for (int k = 0; k < 10; ++k) Ac.Update(In, 1.0 / 360.0, 36);
			}
		}
	}
	return Failures ? 2 : 0;
}
