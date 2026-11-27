// Skyfield RC - player controller: polls the transmitter / keyboard, handles
// the simulator keys, owns the camera rig and runs the screens (title, aircraft
// selection, flight, pause) with their music and click sounds.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Input/RCInput.h"
#include "Input/RCPhoneLink.h"

#include "RCPlayerController.generated.h"

class ARCAircraftPawn;
class ARCCameraRig;
class ARCGameMode;
class SRCRootUI;
class UAudioComponent;
class USoundBase;

/** Which screen is up. The game starts on the title screen. */
enum class ERCUIState : uint8
{
	Title,  ///< logo, music, main menu
	Hangar, ///< choose the aircraft (and, once there are several, the flying site)
	Flying,
	Paused  ///< Esc in flight
};

enum class ERCMenuAction : uint8
{
	Start,
	Resume,
	Restart,
	ChangeAircraft,
	Phone,
	Controls,
	Music,
	Sound,
	MainMenu,
	Quit
};

enum class ERCUISound : uint8
{
	Hover,
	Click,
	Swipe,
	Back,
	Start,
	Count
};

UCLASS()
class SKYFIELDRC_API ARCPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	ARCPlayerController();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnPossess(APawn* InPawn) override;
	virtual void PlayerTick(float DeltaTime) override;

	ARCAircraftPawn* Aircraft() const;
	ARCCameraRig* Rig() const { return CameraRig; }
	ARCGameMode* GameMode() const;
	double RealTime() const;

	/** Short message at the top of the screen. */
	void ShowToast(const FString& Text);

	/** Console: records the game's sound output for Seconds into Saved/BouncedWavFiles/RCAudio_<Name>.wav. */
	UFUNCTION(Exec)
	void RCRecordAudio(float Seconds = 8.f, const FString& Name = TEXT("test"));

	/** Console: walks through every screen by itself, saving screenshots (Saved/Screenshots, UITour_*)
	 *  and the title music (Saved/BouncedWavFiles) - a UI test that needs no keyboard. The -rcuitour
	 *  command-line switch runs it shortly after the start. */
	UFUNCTION(Exec)
	void RCUITour();

	/** Console: photographs the viewpoints in Content/Raw/Valley_BuildingViews.json (written by
	 *  Tools/TerrainBuild/build_buildings.py) without the UI, into Saved/Screenshots (View_*). The
	 *  -rcviewtour switch runs it shortly after the start and quits the game when it is done. */
	UFUNCTION(Exec)
	void RCViewTour();

	FRCInputProcessor Input;
	FString Toast;
	double ToastTime = -100;
	bool bHideHud = false;
	/** Channel-detection sequence position (roll, pitch, yaw, throttle), -1 = off. */
	int32 DetectStep = -1;

	// ---- screens (the Slate UI reads these and calls the actions below)
	ERCUIState UIState = ERCUIState::Title;
	double UIStateTime = -100; ///< real time of the last screen change (transitions)
	bool bShowControls = false; ///< the controls sheet (menus, or F1 in flight)
	bool bShowPhone = false;    ///< the phone controller sheet (menu, or F8 in flight)
	int32 MenuIndex = 0;        ///< selected row of the title / pause menu
	double SwipeTime = -100;    ///< last aircraft change in the hangar (card animation)
	int32 SwipeDir = 0;
	double FlightStartTime = -100;

	TArray<ERCMenuAction> MenuActions() const;
	FString MenuLabel(ERCMenuAction A) const;
	/** "60%" for the music / sound rows, empty otherwise. */
	FString MenuValue(ERCMenuAction A) const;
	/** The mouse is over a menu row. */
	void HoverMenu(int32 Index);
	void ActivateMenu(int32 Index);

	void BrowseAircraft(int32 Dir);
	void ShowAircraft(int32 Index);
	void CycleSetup(int32 Dir);
	void StartFlying();
	void LeaveHangar();
	void CloseControls();
	int32 AircraftIndex() const;
	int32 AircraftCount() const;

	void PlayUISound(ERCUISound S, float Pitch = 1.f);

	// ---- phone controller (Input/RCPhoneLink): the game serves the controller page to the phone
	FRCPhoneLink Phone;
	struct FRCPhoneQR
	{
		FString Label; ///< "WI-FI", "USB (ANDROID)" ...
		FString Url;
		int32 Size = 0;
		TArray<uint8> Dark; ///< Size x Size modules, row-major
	};
	/** Addresses the phone can open (refreshed while the phone sheet is up). */
	TArray<FRCPhoneQR> PhoneAddrs;
	void OpenPhoneScreen();

private:
	void SetUIState(ERCUIState S);
	void HandleMenuKeys();
	void HandleHangarKeys();
	void HandleFlightKeys();
	/** Dir 0: Enter / click; -1 / +1: left / right on an adjustable row. */
	void DoMenu(ERCMenuAction A, int32 Dir);
	void UpdateMusic();
	void StartPhoneLink();
	void UpdatePhone(double Now);
	void RefreshPhoneAddresses();
	void SendPhoneState(double Now);
	/** The phone pressed this key this frame ("up", "ok", "reset", ...). */
	bool PK(const TCHAR* K) const { return PhoneKeys.Contains(FString(K)); }
	TSet<FString> PhoneKeys;
	FString PhoneStateSent;
	double PhoneStateTime = -100;
	double PhoneTeleTime = -100;
	double PhoneAddrTime = -100;
	int32 PhoneConnections = 0;
	bool bPhoneWasConnected = false;
	bool bPhoneGreeted = false;
	void LoadUIAssets();
	bool Pressed(const FKey& Key) const { return WasInputKeyJustPressed(Key); }
	bool AnyPressed(std::initializer_list<FKey> Keys) const;

	UPROPERTY(Transient)
	TObjectPtr<ARCCameraRig> CameraRig;

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> MusicA;

	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> MusicB;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundBase>> UISounds;

	UPROPERTY(Transient)
	TArray<TObjectPtr<USoundBase>> MusicTracks;

	TSharedPtr<SRCRootUI> RootUI;
	int32 MusicTrack = -1;   ///< playing track, -1 = none
	bool bMusicOnA = false;
	float MusicLevel = -1.f; ///< volume the playing track was faded to
	ERCUIState HangarReturn = ERCUIState::Title; ///< where BACK leads from the hangar
	FString HangarFile;
	int32 HangarConfig = 0;
	bool bPausedBeforeMenu = false;

	FTimerHandle RecordTimer;
	FTimerHandle FitTimer;
	FTimerHandle QuitTimer;
	FTimerHandle TourTimer;
	int32 TourIndex = -1;
	void TourStep();

	struct FRCView
	{
		FString Name;
		FVector Eye = FVector::ZeroVector;    ///< Unreal world, cm
		FVector Target = FVector::ZeroVector; ///< Unreal world, cm
		float Fov = 40.f;
	};
	TArray<FRCView> Views;
	int32 ViewIndex = -1;
	bool bQuitAfterViews = false;
	double ViewFrameSum = 0.0; ///< frame times while a view is measured
	int32 ViewFrames = 0;
	FTimerHandle ViewTimer;
	void ViewStep();

	/** Shrinks / moves a game window that is larger than the screen so all of it is visible. */
	void FitWindowToScreen();
};
