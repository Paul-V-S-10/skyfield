#include "Sim/RCEnvironment.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

FRCEnvironment::FRCEnvironment()
	: Rng(9)
{
	gust.intensity = Wind.Turbulence;
	RespawnThermals();
}

bool FRCEnvironment::LoadTerrain(FString& OutError)
{
	const FString Dir = FPaths::ProjectContentDir() / TEXT("Raw");
	int32 Size = 4033;
	double Spacing = 1.5, ZScale = 150.0;
	double Water = RCWorld::WaterLevel;
	FString JsonText;
	if (FFileHelper::LoadFileToString(JsonText, *(Dir / TEXT("Valley_Heightmap.json"))))
	{
		TSharedPtr<FJsonObject> Obj;
		if (FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(JsonText), Obj) && Obj.IsValid())
		{
			Size = static_cast<int32>(Obj->GetNumberField(TEXT("size")));
			Spacing = Obj->GetNumberField(TEXT("spacingM"));
			ZScale = Obj->GetNumberField(TEXT("zScale"));
			// real terrain (Tools/TerrainBuild) has no lake: "waterLevelM": null
			double W = 0.0;
			Water = Obj->TryGetNumberField(TEXT("waterLevelM"), W) ? W : -100000.0;
			const TSharedPtr<FJsonObject>* Stations = nullptr;
			const TSharedPtr<FJsonObject>* Ridge = nullptr;
			if (Obj->TryGetObjectField(TEXT("pilotStations"), Stations) && (*Stations)->TryGetObjectField(TEXT("ridge"), Ridge))
			{
				RidgePilot = FVector2D((*Ridge)->GetNumberField(TEXT("northM")), (*Ridge)->GetNumberField(TEXT("eastM")));
			}
		}
	}
	TArray<uint8> Raw;
	if (!FFileHelper::LoadFileToArray(Raw, *(Dir / TEXT("Valley_Heightmap.r16"))))
	{
		OutError = TEXT("Content/Raw/Valley_Heightmap.r16 not found - flying over flat ground");
		return false;
	}
	std::vector<std::uint8_t> Bytes(Raw.GetData(), Raw.GetData() + Raw.Num());
	if (!Terrain.Load(Bytes, Size, Spacing, ZScale))
	{
		OutError = FString::Printf(TEXT("Valley_Heightmap.r16 has %d bytes, expected %d"), Raw.Num(), Size * Size * 2);
		return false;
	}
	Terrain.waterLevelM = Water;
	return true;
}

double FRCEnvironment::GroundHeightM(double N, double E) const
{
	if (!Terrain.IsValid()) return 0.0;
	return Terrain.HeightAtM(N, E);
}

FVector2D FRCEnvironment::BaseWindNE() const
{
	const double D = FMath::DegreesToRadians(Wind.DirectionDeg);
	// air moves away from the direction it comes from
	return FVector2D(-FMath::Cos(D) * Wind.SpeedMs, -FMath::Sin(D) * Wind.SpeedMs);
}

FRCThermal FRCEnvironment::NewThermal(bool bAnyAge)
{
	FRCThermal T;
	const double A = Rng.FRand() * 2.0 * UE_DOUBLE_PI;
	const double Dist = 150.0 + Rng.FRand() * 1400.0;
	T.N = FMath::Cos(A) * Dist;
	T.E = FMath::Sin(A) * Dist;
	T.Radius = 35.0 + Rng.FRand() * 55.0;
	T.Strength = 1.2 + Rng.FRand() * 2.6;
	T.Age = bAnyAge ? Rng.FRand() * 200.0 : 0.0;
	T.Life = 180.0 + Rng.FRand() * 240.0;
	return T;
}

void FRCEnvironment::RespawnThermals()
{
	Thermals.Reset();
	for (int32 i = 0; i < 10; ++i) Thermals.Add(NewThermal(true));
}

void FRCEnvironment::Tick(double Dt)
{
	gust.intensity = Wind.Turbulence;
	const FVector2D V = BaseWindNE();
	for (FRCThermal& T : Thermals)
	{
		T.Age += Dt;
		// thermals drift with the wind, a little slower than the air
		T.N += V.X * 0.8 * Dt;
		T.E += V.Y * 0.8 * Dt;
		if (T.Age > T.Life || FMath::Sqrt(T.N * T.N + T.E * T.E) > 2200.0) T = NewThermal(false);
	}
}

FVector FRCEnvironment::AirVelocityNEU(double N, double E, double Up) const
{
	const double Ground = GroundHeightM(N, E);
	const double Agl = FMath::Max(0.0, Up - Ground);
	// boundary layer (CRRCSim: 10 m thickness, 1/7 power law, linear sublayer)
	const double Zs = FMath::Min(1.0, Agl / 10.0);
	constexpr double Sub = 0.05;
	const double Fact = Zs < Sub ? Zs * FMath::Pow(Sub, -6.0 / 7.0) : FMath::Pow(Zs, 1.0 / 7.0);
	const FVector2D V = BaseWindNE();
	FVector Out(V.X * Fact, V.Y * Fact, 0.0);

	// slope lift: the flow follows the smoothed terrain, decaying with height
	if (Wind.SpeedMs > 0.01)
	{
		constexpr double D = 25.0;
		const double GradN = (GroundHeightM(N + D, E) - GroundHeightM(N - D, E)) / (2.0 * D);
		const double GradE = (GroundHeightM(N, E + D) - GroundHeightM(N, E - D)) / (2.0 * D);
		Out.Z += (V.X * GradN + V.Y * GradE) * FMath::Exp(-Agl / 70.0) * 1.15;
	}

	// thermals: smooth core with a weak sink ring, growing from the ground
	if (Wind.bThermals)
	{
		for (const FRCThermal& T : Thermals)
		{
			const double DN = N - T.N, DE = E - T.E;
			const double R2 = (DN * DN + DE * DE) / (T.Radius * T.Radius);
			if (R2 > 9.0) continue;
			const double Life = FMath::Min(1.0, T.Age / 30.0) * FMath::Min(1.0, (T.Life - T.Age) / 30.0);
			const double Ring = FMath::Sqrt(R2) - 1.6;
			const double Core = FMath::Exp(-R2 * 1.6) - 0.18 * FMath::Exp(-Ring * Ring * 2.0);
			const double Grow = FMath::Min(1.0, Agl / 15.0);
			Out.Z += T.Strength * Core * Life * Grow;
		}
	}
	return Out;
}

double FRCEnvironment::SceneryHeightFt(double NorthFt, double EastFt)
{
	return GroundHeightM(NorthFt * crrc::FT_TO_M, EastFt * crrc::FT_TO_M) * crrc::M_TO_FT;
}

void FRCEnvironment::OnCrash(const std::string& Info)
{
	if (OnCrashed) OnCrashed(FString(UTF8_TO_TCHAR(Info.c_str())));
}

crrc::V3 FRCEnvironment::AirmassVelocityFt(double NorthFt, double EastFt, double DownFt)
{
	const FVector V = AirVelocityNEU(NorthFt * crrc::FT_TO_M, EastFt * crrc::FT_TO_M, -DownFt * crrc::FT_TO_M);
	// NED, ft/s
	return crrc::V3(V.X * crrc::M_TO_FT, V.Y * crrc::M_TO_FT, -V.Z * crrc::M_TO_FT);
}
