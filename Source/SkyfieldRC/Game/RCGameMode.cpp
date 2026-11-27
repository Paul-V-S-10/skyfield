#include "Game/RCGameMode.h"


#include "DynamicWindParameters.h"
#include "DynamicWindSubsystem.h"
#include "Game/RCPlayerController.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/Paths.h"
#include "GameFramework/HUD.h"

ARCGameMode::ARCGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	DefaultPawnClass = ARCAircraftPawn::StaticClass();
	PlayerControllerClass = ARCPlayerController::StaticClass();
	// the Slate UI (UI/SRCScreens) is added by the player controller
	HUDClass = AHUD::StaticClass();
}

void ARCGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	Environment = MakeUnique<FRCEnvironment>();
	FString Err;
	if (!Environment->LoadTerrain(Err)) StatusMessage = Err;
	ApplyWind();
	Models = ARCAircraftPawn::LoadModelIndex();
	if (Models.Num() == 0) StatusMessage = TEXT("No aircraft found in Content/CRRCSim/Models/index.json");
}

void ARCGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Environment) Environment->Tick(FMath::Min(DeltaSeconds, 0.1f));
	UpdateShadowRefresh(DeltaSeconds);
}

namespace
{
/** Shadow pages are refreshed this many seconds after play starts. */
constexpr double GRCShadowRefreshTimes[] = {2.0, 5.0, 10.0, 20.0};
} // namespace

void ARCGameMode::RefreshShadows()
{
	if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Cache.ForceInvalidateDirectional")))
	{
		CVar->Set(1, ECVF_SetByCode);
		bShadowInvalidating = true;
	}
}

void ARCGameMode::UpdateShadowRefresh(float DeltaSeconds)
{
	// Everything in the valley is static, so the sun's virtual shadow map is cached and never
	// redrawn. Pages cached while the Nanite landscape is still streaming in hold its coarse
	// version, which shadows hollows on the far slopes as big dark blobs. Redraw a few times
	// while streaming settles (one frame each), then leave the cache alone.
	if (bShadowInvalidating)
	{
		if (IConsoleVariable* CVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Shadow.Virtual.Cache.ForceInvalidateDirectional")))
		{
			CVar->Set(0, ECVF_SetByCode);
		}
		bShadowInvalidating = false;
	}
	PlayTime += DeltaSeconds;
	if (ShadowRefreshIndex < UE_ARRAY_COUNT(GRCShadowRefreshTimes) && PlayTime >= GRCShadowRefreshTimes[ShadowRefreshIndex])
	{
		++ShadowRefreshIndex;
		RefreshShadows();
	}
}

FVector ARCGameMode::PilotEyeNEU() const
{
	const bool bRidge = Location == ERCLocation::Ridge;
	const FVector2D Ridge = Environment ? Environment->RidgePilot : FVector2D(RCWorld::RidgePilotN, RCWorld::RidgePilotE);
	const double N = bRidge ? Ridge.X : RCWorld::AirfieldPilotN;
	const double E = bRidge ? Ridge.Y : RCWorld::AirfieldPilotE;
	const double Ground = Environment ? Environment->GroundHeightM(N, E) : 0.0;
	return FVector(N, E, Ground + RCWorld::EyeHeight);
}

FVector ARCGameMode::PilotEyeUE() const { return PilotEyeNEU() * RCWorld::MToCm; }

void ARCGameMode::ApplyWind()
{
	if (!Environment) return;
	FRCWindSettings& W = Environment->Wind;
	const bool bThermalsChanged = W.bThermals != bThermals;
	W.SpeedMs = WindSpeed;
	W.DirectionDeg = WindDirection;
	W.Turbulence = Turbulence;
	W.bThermals = bThermals;
	Environment->gust.intensity = Turbulence;
	if (bThermalsChanged && bThermals) Environment->RespawnThermals();

	// grass and trees sway with the same wind the aircraft flies in (M_RCFoliage / M_RCBark)
	static UMaterialParameterCollection* WindMPC =
		LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/SkyfieldRC/Materials/MPC_RCWind.MPC_RCWind"));
	if (WindMPC && GetWorld())
	{
		const FVector2D To = Environment->BaseWindNE().GetSafeNormal(); // direction the air moves to (N, E)
		UKismetMaterialLibrary::SetVectorParameterValue(this, WindMPC, TEXT("WindDir"), FLinearColor(To.X, To.Y, 0.f, 0.f));
		UKismetMaterialLibrary::SetScalarParameterValue(this, WindMPC, TEXT("WindSpeed"), WindSpeed);
		UKismetMaterialLibrary::SetScalarParameterValue(this, WindMPC, TEXT("Turbulence"), Turbulence);
		UE_LOG(LogTemp, Verbose, TEXT("RCWind: MPC WindSpeed=%.2f Turbulence=%.2f WindDir=%s"),
		       UKismetMaterialLibrary::GetScalarParameterValue(this, WindMPC, TEXT("WindSpeed")),
		       UKismetMaterialLibrary::GetScalarParameterValue(this, WindMPC, TEXT("Turbulence")),
		       *UKismetMaterialLibrary::GetVectorParameterValue(this, WindMPC, TEXT("WindDir")).ToString());
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("RCWind: wind collection %s, world %s"), WindMPC ? TEXT("ok") : TEXT("NOT LOADED"),
		       GetWorld() ? TEXT("ok") : TEXT("none"));
	}

	// Megaplants trees (spruce, birch) are bent on the GPU by the DynamicWind plugin. Its speed
	// is a 0-100 scale (15 = a light breeze, 100 = a storm); map the sim wind in m/s onto it.
	if (UWorld* World = GetWorld())
	{
		if (UDynamicWindSubsystem* TreeWind = World->GetSubsystem<UDynamicWindSubsystem>())
		{
			const FVector2D To = Environment->BaseWindNE().GetSafeNormal();
			FDynamicWindParameters P;
			P.WindDirection = To.IsNearlyZero() ? FVector::ForwardVector : FVector(To.X, To.Y, 0.0);
			P.WindSpeed = FMath::Clamp(WindSpeed * 4.5f + Turbulence * 10.f, 3.f, 100.f);
			P.WindAmplitude = 1.0f;
			TreeWind->UpdateWindParameters(P);
		}
	}
}

bool ARCGameMode::LoadByFile(ARCAircraftPawn* Pawn, const FString& File, int32 Config)
{
	if (!Pawn) return false;
	FRCModelEntry Entry;
	if (const FRCModelEntry* Found = Models.FindByPredicate([&File](const FRCModelEntry& E) { return E.File == File; })) Entry = *Found;
	else
	{
		Entry.File = File;
		Entry.Name = FPaths::GetBaseFilename(File);
	}
	FString Err;
	if (!Pawn->LoadAircraft(Entry, Config, Err))
	{
		StatusMessage = Err;
		bStatusFromAircraft = true;
		UE_LOG(LogTemp, Warning, TEXT("SkyfieldRC: %s"), *Err);
		return false;
	}
	if (bStatusFromAircraft)
	{
		StatusMessage.Reset();
		bStatusFromAircraft = false;
	}
	Pawn->bAutoReset = bAutoReset;
	AircraftFile = File;
	AircraftConfig = Pawn->ConfigIndex();
	Save();
	return true;
}

void ARCGameMode::LoadSavedAircraft(ARCAircraftPawn* Pawn)
{
	if (LoadByFile(Pawn, AircraftFile, AircraftConfig)) return;
	if (LoadByFile(Pawn, TEXT("Angel_S30E.xml"), 0)) return;
	if (Models.Num() > 0) LoadByFile(Pawn, Models[0].File, 0);
}

void ARCGameMode::CycleAircraft(ARCAircraftPawn* Pawn, int32 Delta)
{
	if (!Pawn || Models.Num() == 0) return;
	int32 Index = Models.IndexOfByPredicate([this](const FRCModelEntry& E) { return E.File == AircraftFile; });
	if (Index == INDEX_NONE) Index = 0;
	// some CRRCSim models use other flight models (helicopters): skip any that fail
	for (int32 Tries = 0; Tries < Models.Num(); ++Tries)
	{
		Index = (Index + Delta + Models.Num()) % Models.Num();
		if (LoadByFile(Pawn, Models[Index].File, 0)) return;
	}
}

void ARCGameMode::CycleConfig(ARCAircraftPawn* Pawn)
{
	if (!Pawn || Pawn->ConfigNames().Num() < 2) return;
	LoadByFile(Pawn, AircraftFile, (Pawn->ConfigIndex() + 1) % Pawn->ConfigNames().Num());
}

void ARCGameMode::SetLocation(ERCLocation NewLocation, ARCAircraftPawn* Pawn)
{
	const bool bChanged = NewLocation != Location;
	Location = NewLocation;
	if (bChanged)
	{
		// the view jumps ~1 km: let shadow pages around the new pilot station be redrawn
		// once their Nanite data has streamed in
		PlayTime = 0.0;
		ShadowRefreshIndex = 0;
	}
	if (bChanged && NewLocation == ERCLocation::Ridge)
	{
		// slope lift needs wind blowing up the ridge's south face
		WindDirection = 180.f;
		WindSpeed = FMath::Max(WindSpeed, 7.f);
		ApplyWind();
	}
	Save();
	if (Pawn) Pawn->ResetFlight();
}

void ARCGameMode::CycleLaunch(ARCAircraftPawn* Pawn)
{
	LaunchMode = static_cast<ERCLaunchMode>((static_cast<int32>(LaunchMode) + 1) % 4);
	Save();
	if (Pawn) Pawn->ResetFlight();
}

void ARCGameMode::Save()
{
	// written to Saved/Config/<platform>/Game.ini (the section is listed in [SectionsToSave], DefaultGame.ini)
	SaveConfig();
}
