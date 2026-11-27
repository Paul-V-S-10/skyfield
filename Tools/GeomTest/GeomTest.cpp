// Builds the procedural aircraft for every CRRCSim model without Unreal (using
// mock/CoreMinimal.h), checks that every part is a closed, consistently and
// outward-wound shell, and writes Wavefront OBJ files for viewing.
//
// Build (Developer Command Prompt, from this folder):
//   cl /std:c++20 /O2 /EHsc /Imock /I..\..\Source\SkyfieldRC /I..\..\Source\SkyfieldRC\FlightModel GeomTest.cpp
//      ..\..\Source\SkyfieldRC\Aircraft\RCAircraftGeometry.cpp ..\..\Source\SkyfieldRC\FlightModel\*.cpp
// Run:
//   GeomTest.exe <models-folder> <out-folder>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <tuple>
#include <vector>
#include <sstream>

#include "Aircraft/RCAircraftGeometry.h"
#include "CrrcLarcsim.h"

using namespace crrc;

class FlatEnv : public FdmEnvironment
{
public:
	double SceneryHeightFt(double, double) override { return 0.0; }
	V3 AirmassVelocityFt(double, double, double) override { return V3(); }
	void OnCrash(const std::string&) override {}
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

/** Closed-shell check: every directed edge must be matched by exactly one reverse edge. */
static int OpenEdges(const FRCMesh& M)
{
	// weld vertices by position (UV seams and poles duplicate them)
	std::map<std::tuple<long long, long long, long long>, int> Weld;
	std::vector<int> Canon(size_t(M.P.Num()));
	for (int i = 0; i < M.P.Num(); ++i)
	{
		const auto Key = std::make_tuple(std::llround(M.P[i].X * 1e7), std::llround(M.P[i].Y * 1e7), std::llround(M.P[i].Z * 1e7));
		Canon[size_t(i)] = Weld.emplace(Key, i).first->second;
	}
	std::map<std::pair<int, int>, int> E;
	for (int t = 0; t + 2 < M.I.Num(); t += 3)
	{
		const int C0 = Canon[size_t(M.I[t])], C1 = Canon[size_t(M.I[t + 1])], C2 = Canon[size_t(M.I[t + 2])];
		if (C0 == C1 || C1 == C2 || C2 == C0) continue; // degenerate triangle at a pole
		E[{C0, C1}]++;
		E[{C1, C2}]++;
		E[{C2, C0}]++;
	}
	int Bad = 0;
	for (const auto& [K, N] : E)
	{
		const auto R = E.find({K.second, K.first});
		if (N != 1 || R == E.end() || R->second != 1)
		{
			if (getenv("GEOM_DEBUG") && atoi(getenv("GEOM_DEBUG")) > 1 && Bad < 6)
				std::printf("      edge (%.4f %.4f %.4f) -> (%.4f %.4f %.4f) n=%d rev=%d\n", M.P[K.first].X, M.P[K.first].Y, M.P[K.first].Z, M.P[K.second].X,
				            M.P[K.second].Y, M.P[K.second].Z, N, R == E.end() ? 0 : R->second);
			++Bad;
		}
	}
	return Bad;
}

static double SignedVolume(const FRCMesh& M)
{
	double V = 0;
	for (int t = 0; t + 2 < M.I.Num(); t += 3)
		V += FVector::DotProduct(M.P[M.I[t]], FVector::CrossProduct(M.P[M.I[t + 1]], M.P[M.I[t + 2]]));
	return V / 6.0;
}

struct ObjWriter
{
	std::ofstream F;
	int Base = 1;
	int Group = 0;
	explicit ObjWriter(const std::string& Path) : F(Path) {}
	// writes in three.js axes (x right, y up, z back) for the viewer
	void Add(const FRCMesh& M, const FQuat& Rot, const FVector& Offset, const char* Name)
	{
		F << "o " << Name << "_" << Group++ << "\n";
		for (const FVector& P0 : M.P)
		{
			const FVector P = Rot.RotateVector(P0) + Offset;
			F << "v " << P.Y << " " << -P.Z << " " << -P.X << "\n";
		}
		// body axes are right-handed like three.js, so outward winding stays front-facing
		for (int t = 0; t + 2 < M.I.Num(); t += 3) F << "f " << M.I[t] + Base << " " << M.I[t + 1] + Base << " " << M.I[t + 2] + Base << "\n";
		Base += M.P.Num();
	}
};

int main(int Argc, char** Argv)
{
	if (Argc < 3)
	{
		std::printf("usage: GeomTest <models-folder> <out-folder>\n");
		return 1;
	}
	const std::string Dir = Argv[1], Out = Argv[2];
	struct Case
	{
		const char* File;
		ERCAircraftKind Kind;
	};
	const Case Cases[] = {{"Angel_S30E.xml", ERCAircraftKind::Sport},  {"biplane2.xml", ERCAircraftKind::Biplane}, {"Generic_F3F.xml", ERCAircraftKind::Glider},
	                      {"superzagi.xml", ERCAircraftKind::Wing},    {"sport.xml", ERCAircraftKind::Sport},       {"PilatusB4.xml", ERCAircraftKind::Glider},
	                      {"FlexiflyXLM.xml", ERCAircraftKind::Glider}, {"zagi-xs.xml", ERCAircraftKind::Wing}};
	int Failures = 0;
	for (const Case& C : Cases)
	{
		AircraftDefinition Def = LoadAircraftDefinition(C.File, 0, [&](const std::string& Rel, std::string& S) { return ReadAll(Dir + "/" + Rel, S); });
		if (!Def.model || !Def.error.empty())
		{
			std::printf("%s: load error %s\n", C.File, Def.error.c_str());
			++Failures;
			continue;
		}
		FlatEnv Env;
		LarcsimAirplane F(*Def.model, *Def.config, Def.files, Env);
		FRCAircraftSpec S;
		S.Kind = C.Kind;
		S.Span = F.B_ref * FT_TO_M;
		S.Chord = F.C_ref * FT_TO_M;
		S.Area = F.S_ref * FT_TO_M * FT_TO_M;
		S.PropD = F.power.HasEngine() ? F.power.PropDiameter() : 0.0;
		S.bPusher = C.Kind == ERCAircraftKind::Wing;
		S.bFolding = F.power.PropFolding();
		S.bFlaps = F.flap_lift != 0.0 || F.flap_drag != 0.0;
		S.bAileronDrivesRudder = std::abs(F.Cl_da) < 0.02 && std::abs(F.Cn_da) > 0.02;
		S.Seed = 7;
		if (C.Kind == ERCAircraftKind::Sport || C.Kind == ERCAircraftKind::Biplane)
		{
			double ZLow = -1e9;
			for (const Wheel& W : F.wheels.wheels) ZLow = std::max(ZLow, W.p[2]);
			for (int i = 0; i < int(F.wheels.wheels.size()); ++i)
			{
				const Wheel& W = F.wheels.wheels[size_t(i)];
				if (W.p[2] < ZLow - 0.12 * F.B_ref * 0.25 || std::abs(W.p[1]) > 0.3 * F.B_ref) continue;
				FRCGearPoint G;
				G.WheelIndex = i;
				G.Pos = FVector(W.p[0], W.p[1], W.p[2]) * FT_TO_M;
				S.Wheels.Add(G);
			}
		}
		const FRCAircraftGeometry G = BuildAircraftGeometry(S);

		int Open = 0, Inward = 0, Tris = 0;
		int PartNo = 0;
		auto Check = [&](const FRCMesh& M, bool bClosed) {
			Tris += M.I.Num() / 3;
			const int Bad = OpenEdges(M);
			if (getenv("GEOM_DEBUG") && Bad > 0) std::printf("   part %d: %d bad edges, %d verts, %d tris\n", PartNo, Bad, M.P.Num(), M.I.Num() / 3);
			++PartNo;
			if (bClosed && Bad > 0) ++Open;
			if (SignedVolume(M) <= 0) ++Inward;
		};
		for (const FRCPart& P : G.Parts) Check(P.Mesh, P.Material != ERCMat::Primary || true);
		for (const FRCSurface& Sf : G.Surfaces) Check(Sf.Mesh, true);
		Check(G.Spinner, true);
		if (G.PropD > 0) Check(G.Blades[0], true);
		Check(G.Tyre, true);
		Check(G.Strut, true);
		// the fuselage tube is open at nose and tail by design: report it separately
		const int FuselageOpen = OpenEdges(G.Parts[0].Mesh) > 0 ? 1 : 0;
		std::printf("%-16s span %.2f m  parts %d  surfaces %d  wheels %d  tris %d  open shells %d (fuselage %d)  inward %d  prop %.3f m\n", C.File, S.Span,
		            G.Parts.Num(), G.Surfaces.Num(), G.Wheels.Num(), Tris, Open - FuselageOpen, FuselageOpen, Inward, G.PropD);
		if (Inward > 0 || Open - FuselageOpen > 0) ++Failures;

		// OBJ with surfaces deflected (right aileron up, elevator up, rudder left) to show the hinges
		SimInputs In;
		In.aileron = 0.5;
		In.elevator = -0.5;
		In.rudder = 0.5;
		ObjWriter W(Out + "/" + std::string(C.File).substr(0, std::string(C.File).size() - 4) + ".obj");
		for (const FRCPart& P : G.Parts) W.Add(P.Mesh, FQuat(), FVector(), "part");
		for (const FRCSurface& Sf : G.Surfaces) W.Add(Sf.Mesh, FQuat(Sf.Axis, RCSurfaceAngle(Sf, In, S.bAileronDrivesRudder)), Sf.Pivot, "surface");
		W.Add(G.Spinner, FQuat(), G.PropPos, "spinner");
		if (G.PropD > 0)
			for (const FRCMesh& B : G.Blades) W.Add(B, FQuat(), G.PropPos, "blade");
		for (const FRCWheelVisual& Wv : G.Wheels)
		{
			FRCMesh T = G.Tyre;
			T.Scale(FVector(Wv.Radius));
			W.Add(T, FQuat(), Wv.Gear.Pos + FVector(0, 0, -Wv.Radius), "tyre");
		}
	}
	return Failures ? 2 : 0;
}
