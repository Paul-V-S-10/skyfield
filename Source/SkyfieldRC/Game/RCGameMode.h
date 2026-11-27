// Skyfield RC - game mode: owns the flight-model environment (terrain, wind)
// and the persistent settings (aircraft, location, launch, wind).
#pragma once

#include "CoreMinimal.h"
#include "Aircraft/RCAircraftPawn.h"
#include "GameFramework/GameModeBase.h"
#include "Sim/RCEnvironment.h"

#include "RCGameMode.generated.h"

UENUM()
enum class ERCLocation : uint8
{
	Airfield,
	Ridge
};

UENUM()
enum class ERCInsetMode : uint8
{
	Auto,
	On,
	Off
};

/** Settings are saved in Saved/Config/Windows/Game.ini. */
UCLASS(Config = Game)
class SKYFIELDRC_API ARCGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ARCGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual void Tick(float DeltaSeconds) override;

	FRCEnvironment* GetEnvironment() const { return Environment.Get(); }
	const TArray<FRCModelEntry>& GetModels() const { return Models; }

	/** Pilot's eye: metres (north, east, up). */
	FVector PilotEyeNEU() const;
	/** Pilot's eye in the Unreal world (cm). */
	FVector PilotEyeUE() const;

	/** Loads the saved aircraft into the pawn (falls back to the Angel S30E). */
	void LoadSavedAircraft(ARCAircraftPawn* Pawn);
	/** Next / previous model in the list. */
	void CycleAircraft(ARCAircraftPawn* Pawn, int32 Delta);
	void CycleConfig(ARCAircraftPawn* Pawn);
	/** Loads a model file (relative to Content/CRRCSim/Models) with one of its setups. */
	bool SelectAircraft(ARCAircraftPawn* Pawn, const FString& File, int32 Config) { return LoadByFile(Pawn, File, Config); }
	void SetLocation(ERCLocation NewLocation, ARCAircraftPawn* Pawn);
	void CycleLaunch(ARCAircraftPawn* Pawn);
	/** Copies the wind settings into the environment. */
	void ApplyWind();
	/** Writes the settings to Saved/Config/<platform>/Game.ini. */
	void Save();

	UPROPERTY(Config)
	FString AircraftFile = TEXT("Angel_S30E.xml");

	UPROPERTY(Config)
	int32 AircraftConfig = 0;

	UPROPERTY(Config)
	ERCLocation Location = ERCLocation::Airfield;

	UPROPERTY(Config)
	ERCLaunchMode LaunchMode = ERCLaunchMode::Auto;

	/** m/s */
	UPROPERTY(Config)
	float WindSpeed = 3.f;

	/** Degrees the wind comes from (0 = north, 90 = east). */
	UPROPERTY(Config)
	float WindDirection = 270.f;

	UPROPERTY(Config)
	float Turbulence = 0.4f;

	UPROPERTY(Config)
	bool bThermals = true;

	UPROPERTY(Config)
	bool bAutoReset = true;

	UPROPERTY(Config)
	bool bAutoZoom = true;

	UPROPERTY(Config)
	ERCInsetMode InsetMode = ERCInsetMode::Auto;

	/** Sound volume, 0..1 (M cycles 100 % / 50 % / off). */
	UPROPERTY(Config)
	float SoundVolume = 1.f;

	/** Menu music volume, 0..1. */
	UPROPERTY(Config)
	float MusicVolume = 0.6f;

	/** Phone controller server: turned on the first time its screen is opened, then at every start. */
	UPROPERTY(Config)
	bool bPhoneController = false;

	/** First port tried for the phone controller page (the next free one of 10 is used). */
	UPROPERTY(Config)
	int32 PhonePort = 8650;

	/** Status line for the HUD (terrain / aircraft load problems). */
	FString StatusMessage;
	/** StatusMessage is an aircraft load error: cleared by the next successful load. */
	bool bStatusFromAircraft = false;

	/** Re-renders the sun's (virtual) shadow map once; call after the view jumps far (new location). */
	void RefreshShadows();

private:
	bool LoadByFile(ARCAircraftPawn* Pawn, const FString& File, int32 Config);
	void UpdateShadowRefresh(float DeltaSeconds);

	TUniquePtr<FRCEnvironment> Environment;
	TArray<FRCModelEntry> Models;

	/** Seconds since play started, and the next time the shadow cache is refreshed (< 0: done). */
	double PlayTime = 0.0;
	int32 ShadowRefreshIndex = 0;
	bool bShadowInvalidating = false;
};
