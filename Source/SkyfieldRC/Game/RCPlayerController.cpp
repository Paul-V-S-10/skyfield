#include "Game/RCPlayerController.h"

#include "Aircraft/RCAircraftPawn.h"
#include "AudioMixerBlueprintLibrary.h"
#include "Components/AudioComponent.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Game/RCGameMode.h"
#include "ImageUtils.h"
#include "InputCoreTypes.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Sound/SoundBase.h"
#include "TimerManager.h"
#include "UI/RCQRCode.h"
#include "UI/SRCScreens.h"
#include "UnrealClient.h"
#include "View/RCCameraRig.h"
#include "Widgets/SWindow.h"

namespace
{
/** Music volume steps (title / hangar / pause menus). */
constexpr float GRCMusicSteps[] = {0.f, 0.3f, 0.6f, 1.f};
/** Sound volume steps (aircraft, wind, clicks); M cycles them in flight. */
constexpr float GRCSoundSteps[] = {0.f, 0.5f, 1.f};

template <int32 N>
int32 NearestStep(const float (&Steps)[N], float V)
{
	int32 Best = 0;
	for (int32 i = 1; i < N; ++i)
		if (FMath::Abs(Steps[i] - V) < FMath::Abs(Steps[Best] - V)) Best = i;
	return Best;
}

/** Saves the game window, menus included, to Saved/Screenshots. Slate is asked directly:
 *  FScreenshotRequest drops a failed capture without a word. */
void SaveWindowShot(const TCHAR* Name)
{
	const FString File = FPaths::ScreenShotDir() / FString::Printf(TEXT("UITour_%s.png"), Name);
	const TSharedPtr<SWindow> Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
	TArray<FColor> Pixels;
	FIntVector Size = FIntVector::ZeroValue;
	const bool bTaken = Window.IsValid() && FSlateApplication::Get().TakeScreenshot(Window.ToSharedRef(), Pixels, Size);
	bool bSaved = false;
	if (bTaken && Size.X > 0 && Size.Y > 0 && Pixels.Num() == Size.X * Size.Y)
	{
		for (FColor& C : Pixels) C.A = 255;
		bSaved = FImageUtils::SaveImageByExtension(*File, FImageView(Pixels.GetData(), Size.X, Size.Y));
	}
	if (bSaved)
	{
		UE_LOG(LogTemp, Display, TEXT("SkyfieldRC: UI tour screenshot %s"), Name);
		return;
	}
	UE_LOG(LogTemp, Warning, TEXT("SkyfieldRC: UI tour screenshot %s FAILED (window %d, taken %d, %d x %d, %d pixels)"), Name,
	       Window.IsValid() ? 1 : 0, bTaken ? 1 : 0, Size.X, Size.Y, Pixels.Num());
}

FString PercentOrOff(float V) { return V <= 0.001f ? FString(TEXT("OFF")) : FString::Printf(TEXT("%.0f%%"), V * 100.f); }
} // namespace

ARCPlayerController::ARCPlayerController()
{
	// the camera rig is the view target, not the pawn
	bAutoManageActiveCameraTarget = false;
	bShowMouseCursor = false;
}

void ARCPlayerController::BeginPlay()
{
	Super::BeginPlay();
	if (!IsLocalController()) return;
	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	CameraRig = GetWorld()->SpawnActor<ARCCameraRig>(ARCCameraRig::StaticClass(), FTransform::Identity, P);
	if (CameraRig)
	{
		CameraRig->SetTarget(Aircraft());
		SetViewTarget(CameraRig);
	}

	// the window may have been created larger than this screen (e.g. 1920 x 1080 asked for on a
	// laptop with 125 % display scaling): shrink it and move it so all of it is visible. Again a
	// moment later, in case the engine applies a saved resolution after the first frame.
	FitWindowToScreen();
	GetWorldTimerManager().SetTimer(FitTimer, FTimerDelegate::CreateWeakLambda(this, [this]() { FitWindowToScreen(); }), 1.0f, false);

	LoadUIAssets();
	if (GEngine && GEngine->GameViewport)
	{
		RootUI = SNew(SRCRootUI).Owner(this);
		GEngine->GameViewport->AddViewportWidgetContent(RootUI.ToSharedRef(), 10);
	}
	if (const ARCGameMode* GM = GameMode())
	{
		if (GM->bPhoneController || FParse::Param(FCommandLine::Get(), TEXT("rcphone"))) StartPhoneLink();
	}
	// -rcfly skips the menus (tests)
	SetUIState(FParse::Param(FCommandLine::Get(), TEXT("rcfly")) ? ERCUIState::Flying : ERCUIState::Title);
	// -rcuitour: the screen tour (tests), once the level has streamed in
	if (FParse::Param(FCommandLine::Get(), TEXT("rcuitour")))
	{
		GetWorldTimerManager().SetTimer(TourTimer, FTimerDelegate::CreateWeakLambda(this, [this]() { RCUITour(); }), 25.f, false);
	}
	// -rcviewtour: photographs the building viewpoints, then quits (tests)
	if (FParse::Param(FCommandLine::Get(), TEXT("rcviewtour")))
	{
		bQuitAfterViews = true;
		GetWorldTimerManager().SetTimer(ViewTimer, FTimerDelegate::CreateWeakLambda(this, [this]() { RCViewTour(); }), 25.f, false);
	}
}

void ARCPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (RootUI.IsValid() && GEngine && GEngine->GameViewport) GEngine->GameViewport->RemoveViewportWidgetContent(RootUI.ToSharedRef());
	RootUI.Reset();
	Input.Phone = nullptr;
	Phone.StopServer();
	Super::EndPlay(EndPlayReason);
}

void ARCPlayerController::LoadUIAssets()
{
	auto Load = [](const TCHAR* Name) {
		return LoadObject<USoundBase>(nullptr, *FString::Printf(TEXT("/Game/SkyfieldRC/Audio/%s.%s"), Name, Name), nullptr, LOAD_NoWarn);
	};
	// in ERCUISound order
	static const TCHAR* Names[] = {TEXT("UI_Hover"), TEXT("UI_Click"), TEXT("UI_Swipe"), TEXT("UI_Back"), TEXT("UI_Start")};
	static_assert(UE_ARRAY_COUNT(Names) == static_cast<int32>(ERCUISound::Count), "one sound per ERCUISound");
	UISounds.Reset();
	for (const TCHAR* N : Names) UISounds.Add(Load(N));
	MusicTracks.Reset();
	MusicTracks.Add(Load(TEXT("MUS_Title")));  // 8-bit title screen (Joth, CC0)
	MusicTracks.Add(Load(TEXT("MUS_Hangar"))); // Dreaming of Victory (Joth, CC0)
	if (!MusicTracks[0] || !UISounds[1]) UE_LOG(LogTemp, Warning, TEXT("SkyfieldRC: menu sounds not found in /Game/SkyfieldRC/Audio (run the level script)"));
}

void ARCPlayerController::FitWindowToScreen()
{
	if (!FSlateApplication::IsInitialized() || !GEngine || !GEngine->GameViewport) return;
	const TSharedPtr<SWindow> Win = GEngine->GameViewport->GetWindow();
	if (!Win.IsValid() || Win->GetWindowMode() != EWindowMode::Windowed) return;

	FDisplayMetrics Metrics;
	FSlateApplication::Get().GetDisplayMetrics(Metrics);
	const FVector2D Pos = Win->GetPositionInScreen();
	const FVector2D Size = Win->GetSizeInScreen();
	const FVector2D Centre = Pos + Size * 0.5;
	// work area (screen minus the taskbar) of the monitor the window is on
	FPlatformRect Work = Metrics.PrimaryDisplayWorkAreaRect;
	for (const FMonitorInfo& Mon : Metrics.MonitorInfo)
	{
		if (Centre.X >= Mon.DisplayRect.Left && Centre.X < Mon.DisplayRect.Right && Centre.Y >= Mon.DisplayRect.Top && Centre.Y < Mon.DisplayRect.Bottom)
		{
			Work = Mon.WorkArea;
			break;
		}
	}
	// room for the OS frame and title bar around the client area
	const float Dpi = Win->GetDPIScaleFactor();
	const float Side = 8.f * Dpi;
	const float Top = 32.f * Dpi;
	const bool bFits = Pos.X - Side >= Work.Left && Pos.Y - Top >= Work.Top && Pos.X + Size.X + Side <= Work.Right && Pos.Y + Size.Y + Side <= Work.Bottom;
	if (bFits) return;

	const FVector2D Avail(Work.Right - Work.Left - 2.f * Side, Work.Bottom - Work.Top - Top - Side);
	const float Scale = FMath::Min3(1.f, static_cast<float>(Avail.X / Size.X), static_cast<float>(Avail.Y / Size.Y));
	const FVector2D NewSize(FMath::FloorToDouble(Size.X * Scale), FMath::FloorToDouble(Size.Y * Scale));
	Win->Resize(NewSize);
	Win->MoveWindowTo(FVector2D(Work.Left + FMath::Max(Side, (Work.Right - Work.Left - NewSize.X) * 0.5f), Work.Top + Top));
	UE_LOG(LogTemp, Display, TEXT("SkyfieldRC: window %.0fx%.0f did not fit the screen work area %dx%d - now %.0fx%.0f"), Size.X, Size.Y,
	       Work.Right - Work.Left, Work.Bottom - Work.Top, NewSize.X, NewSize.Y);
}

void ARCPlayerController::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	if (CameraRig)
	{
		CameraRig->SetTarget(Cast<ARCAircraftPawn>(InPawn));
		SetViewTarget(CameraRig);
	}
}

ARCAircraftPawn* ARCPlayerController::Aircraft() const { return Cast<ARCAircraftPawn>(GetPawn()); }

ARCGameMode* ARCPlayerController::GameMode() const { return GetWorld() ? GetWorld()->GetAuthGameMode<ARCGameMode>() : nullptr; }

double ARCPlayerController::RealTime() const { return GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0; }

void ARCPlayerController::ShowToast(const FString& Text)
{
	Toast = Text;
	ToastTime = RealTime();
	if (Phone.IsConnected())
	{
		const FString E = Text.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\""));
		Phone.SendText(FString::Printf(TEXT("{\"t\":\"toast\",\"s\":\"%s\"}"), *E));
	}
}

bool ARCPlayerController::AnyPressed(std::initializer_list<FKey> Keys) const
{
	for (const FKey& K : Keys)
		if (WasInputKeyJustPressed(K)) return true;
	return false;
}

// ------------------------------------------------------------------ screens

void ARCPlayerController::SetUIState(ERCUIState S)
{
	static const TCHAR* Names[] = {TEXT("title"), TEXT("hangar"), TEXT("flying"), TEXT("paused")};
	UE_LOG(LogTemp, Display, TEXT("SkyfieldRC: screen %s -> %s"), Names[static_cast<int32>(UIState)], Names[static_cast<int32>(S)]);
	const ERCUIState Old = UIState;
	UIState = S;
	UIStateTime = RealTime();
	bShowControls = false;
	bShowPhone = false;
	MenuIndex = 0;
	ARCAircraftPawn* Ac = Aircraft();
	const bool bShowroom = S == ERCUIState::Title || S == ERCUIState::Hangar;
	if (Ac)
	{
		if (bShowroom)
		{
			Ac->bPaused = false;
			Ac->SetShowcase(true);
		}
		else
		{
			Ac->SetShowcase(false); // back at the launch point when coming from the hangar
			if (S == ERCUIState::Paused)
			{
				bPausedBeforeMenu = Ac->bPaused;
				Ac->bPaused = true;
			}
			else if (Old == ERCUIState::Paused) Ac->bPaused = bPausedBeforeMenu;
		}
	}
	if (CameraRig)
	{
		CameraRig->SetShowroom(S == ERCUIState::Title ? ERCShowroom::Title : S == ERCUIState::Hangar ? ERCShowroom::Hangar : ERCShowroom::Off);
	}
	if (S == ERCUIState::Hangar)
	{
		if (const ARCGameMode* GM = GameMode())
		{
			HangarFile = GM->AircraftFile;
			HangarConfig = GM->AircraftConfig;
		}
		SwipeTime = -100;
	}
	if (S == ERCUIState::Flying)
	{
		SetInputMode(FInputModeGameOnly());
		bShowMouseCursor = false;
		if (Old != ERCUIState::Paused) FlightStartTime = RealTime();
	}
	else
	{
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		SetInputMode(Mode);
		bShowMouseCursor = true;
	}
}

TArray<ERCMenuAction> ARCPlayerController::MenuActions() const
{
	using A = ERCMenuAction;
	if (UIState == ERCUIState::Paused) return {A::Resume, A::Restart, A::ChangeAircraft, A::Phone, A::Controls, A::Music, A::Sound, A::MainMenu, A::Quit};
	return {A::Start, A::Phone, A::Controls, A::Music, A::Sound, A::Quit};
}

FString ARCPlayerController::MenuLabel(ERCMenuAction A) const
{
	switch (A)
	{
	case ERCMenuAction::Start: return TEXT("START FLIGHT");
	case ERCMenuAction::Resume: return TEXT("RESUME");
	case ERCMenuAction::Restart: return TEXT("RESTART FLIGHT");
	case ERCMenuAction::ChangeAircraft: return TEXT("CHANGE AIRCRAFT");
	case ERCMenuAction::Phone: return TEXT("PHONE CONTROLLER");
	case ERCMenuAction::Controls: return TEXT("CONTROLS");
	case ERCMenuAction::Music: return TEXT("MUSIC");
	case ERCMenuAction::Sound: return TEXT("SOUND");
	case ERCMenuAction::MainMenu: return TEXT("MAIN MENU");
	case ERCMenuAction::Quit: return TEXT("QUIT");
	default: return FString();
	}
}

FString ARCPlayerController::MenuValue(ERCMenuAction A) const
{
	const ARCGameMode* GM = GameMode();
	if (!GM) return FString();
	if (A == ERCMenuAction::Music) return PercentOrOff(GM->MusicVolume);
	if (A == ERCMenuAction::Sound) return PercentOrOff(GM->SoundVolume);
	return FString();
}

void ARCPlayerController::HoverMenu(int32 Index)
{
	if (bShowControls || bShowPhone || Index == MenuIndex || !MenuActions().IsValidIndex(Index)) return;
	MenuIndex = Index;
	PlayUISound(ERCUISound::Hover);
}

void ARCPlayerController::ActivateMenu(int32 Index)
{
	const TArray<ERCMenuAction> Items = MenuActions();
	if (bShowControls || bShowPhone || !Items.IsValidIndex(Index)) return;
	MenuIndex = Index;
	DoMenu(Items[Index], 0);
}

void ARCPlayerController::DoMenu(ERCMenuAction A, int32 Dir)
{
	ARCGameMode* GM = GameMode();
	ARCAircraftPawn* Ac = Aircraft();
	switch (A)
	{
	case ERCMenuAction::Start:
		PlayUISound(ERCUISound::Start);
		HangarReturn = ERCUIState::Title;
		SetUIState(ERCUIState::Hangar);
		break;
	case ERCMenuAction::Resume:
		PlayUISound(ERCUISound::Click);
		SetUIState(ERCUIState::Flying);
		break;
	case ERCMenuAction::Restart:
		PlayUISound(ERCUISound::Start);
		SetUIState(ERCUIState::Flying);
		if (Ac) Ac->ResetFlight();
		break;
	case ERCMenuAction::ChangeAircraft:
		PlayUISound(ERCUISound::Click);
		HangarReturn = ERCUIState::Paused;
		SetUIState(ERCUIState::Hangar);
		break;
	case ERCMenuAction::Controls:
		PlayUISound(ERCUISound::Click);
		bShowControls = true;
		break;
	case ERCMenuAction::Phone:
		PlayUISound(ERCUISound::Click);
		OpenPhoneScreen();
		break;
	case ERCMenuAction::Music:
	case ERCMenuAction::Sound:
	{
		if (!GM) break;
		const bool bMusic = A == ERCMenuAction::Music;
		float& V = bMusic ? GM->MusicVolume : GM->SoundVolume;
		const int32 N = bMusic ? UE_ARRAY_COUNT(GRCMusicSteps) : UE_ARRAY_COUNT(GRCSoundSteps);
		const int32 Cur = bMusic ? NearestStep(GRCMusicSteps, V) : NearestStep(GRCSoundSteps, V);
		const int32 Next = Dir == 0 ? (Cur + 1) % N : FMath::Clamp(Cur + Dir, 0, N - 1);
		V = bMusic ? GRCMusicSteps[Next] : GRCSoundSteps[Next];
		GM->Save();
		PlayUISound(ERCUISound::Click); // at the new volume
		break;
	}
	case ERCMenuAction::MainMenu:
		PlayUISound(ERCUISound::Back);
		SetUIState(ERCUIState::Title);
		break;
	case ERCMenuAction::Quit:
		PlayUISound(ERCUISound::Back);
		// a moment for the click, then a normal exit (settings are saved)
		GetWorldTimerManager().SetTimer(QuitTimer, FTimerDelegate::CreateWeakLambda(this, [this]() {
			UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
		}), 0.25f, false);
		break;
	}
}

void ARCPlayerController::BrowseAircraft(int32 Dir)
{
	ARCGameMode* GM = GameMode();
	ARCAircraftPawn* Ac = Aircraft();
	if (!GM || !Ac || UIState != ERCUIState::Hangar) return;
	GM->CycleAircraft(Ac, Dir);
	SwipeDir = Dir;
	SwipeTime = RealTime();
	PlayUISound(ERCUISound::Swipe, FMath::FRandRange(0.97f, 1.03f));
}

void ARCPlayerController::ShowAircraft(int32 Index)
{
	ARCGameMode* GM = GameMode();
	ARCAircraftPawn* Ac = Aircraft();
	if (!GM || !Ac || UIState != ERCUIState::Hangar || !GM->GetModels().IsValidIndex(Index)) return;
	const int32 Cur = AircraftIndex();
	if (Index == Cur) return;
	if (!GM->SelectAircraft(Ac, GM->GetModels()[Index].File, 0)) return;
	SwipeDir = Index > Cur ? 1 : -1;
	SwipeTime = RealTime();
	PlayUISound(ERCUISound::Swipe);
}

void ARCPlayerController::CycleSetup(int32 Dir)
{
	ARCGameMode* GM = GameMode();
	ARCAircraftPawn* Ac = Aircraft();
	if (!GM || !Ac) return;
	const int32 N = Ac->ConfigNames().Num();
	if (N < 2) return;
	// some CRRCSim setups name engine files the distribution never had: skip those
	const int32 Cur = Ac->ConfigIndex();
	for (int32 Step = 1; Step < N; ++Step)
	{
		const int32 Next = ((Cur + Dir * Step) % N + N) % N;
		if (GM->SelectAircraft(Ac, GM->AircraftFile, Next)) break;
	}
	SwipeDir = 0;
	SwipeTime = RealTime();
	PlayUISound(ERCUISound::Click);
}

void ARCPlayerController::StartFlying()
{
	if (UIState != ERCUIState::Hangar) return;
	PlayUISound(ERCUISound::Start);
	SetUIState(ERCUIState::Flying);
	if (CameraRig) CameraRig->ResetSmoothing();
}

void ARCPlayerController::LeaveHangar()
{
	if (UIState != ERCUIState::Hangar) return;
	PlayUISound(ERCUISound::Back);
	// back to the paused flight: the aircraft it was flying, not the one last looked at
	ARCGameMode* GM = GameMode();
	if (HangarReturn == ERCUIState::Paused && GM && (GM->AircraftFile != HangarFile || GM->AircraftConfig != HangarConfig))
	{
		GM->SelectAircraft(Aircraft(), HangarFile, HangarConfig);
	}
	SetUIState(HangarReturn);
}

void ARCPlayerController::CloseControls()
{
	if (!bShowControls && !bShowPhone) return;
	bShowControls = false;
	bShowPhone = false;
	PlayUISound(ERCUISound::Back);
}

int32 ARCPlayerController::AircraftIndex() const
{
	const ARCGameMode* GM = GameMode();
	if (!GM) return INDEX_NONE;
	return GM->GetModels().IndexOfByPredicate([GM](const FRCModelEntry& E) { return E.File == GM->AircraftFile; });
}

int32 ARCPlayerController::AircraftCount() const
{
	const ARCGameMode* GM = GameMode();
	return GM ? GM->GetModels().Num() : 0;
}

void ARCPlayerController::PlayUISound(ERCUISound S, float Pitch)
{
	const ARCGameMode* GM = GameMode();
	const float Vol = (GM ? GM->SoundVolume : 1.f) * 0.8f;
	const int32 i = static_cast<int32>(S);
	if (Vol <= 0.f || !UISounds.IsValidIndex(i) || !UISounds[i]) return;
	UGameplayStatics::PlaySound2D(this, UISounds[i], Vol, Pitch);
}

void ARCPlayerController::UpdateMusic()
{
	const ARCGameMode* GM = GameMode();
	// title track on the title screen, the calmer one while choosing and paused, none in flight
	const int32 Want = UIState == ERCUIState::Title ? 0 : UIState == ERCUIState::Flying ? -1 : 1;
	const float Level = (GM ? GM->MusicVolume : 0.6f) * (UIState == ERCUIState::Paused ? 0.55f : 1.f);
	UAudioComponent* Cur = bMusicOnA ? MusicA : MusicB;
	if (Want != MusicTrack)
	{
		if (Cur) Cur->FadeOut(Want < 0 ? 1.6f : 1.0f, 0.f);
		MusicTrack = Want;
		MusicLevel = Level;
		if (Want >= 0 && MusicTracks.IsValidIndex(Want) && MusicTracks[Want])
		{
			bMusicOnA = !bMusicOnA;
			TObjectPtr<UAudioComponent>& Next = bMusicOnA ? MusicA : MusicB;
			if (!Next)
			{
				Next = UGameplayStatics::CreateSound2D(this, MusicTracks[Want], 1.f, 1.f, 0.f, nullptr, false, false);
				if (Next) Next->bIsUISound = true;
			}
			else Next->SetSound(MusicTracks[Want]);
			if (Next) Next->FadeIn(1.2f, FMath::Max(Level, 0.0001f));
		}
	}
	else if (Want >= 0 && Cur && !FMath::IsNearlyEqual(Level, MusicLevel, 0.01f))
	{
		MusicLevel = Level;
		Cur->AdjustVolume(0.4f, FMath::Max(Level, 0.0001f));
	}
}

// ------------------------------------------------------------------ tick and keys

void ARCPlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);
	const double Now = RealTime();
	if (ViewIndex >= 0)
	{
		ViewFrameSum += FApp::GetDeltaTime();
		++ViewFrames;
	}
	PhoneKeys.Reset();
	UpdatePhone(Now);
	// the menus use the arrows and W / S: only read the sticks in flight
	if (UIState == ERCUIState::Flying)
	{
		Input.Phone = Phone.IsRunning() ? &Phone : nullptr;
		Input.Update(this, DeltaTime, Now);
		if (!Input.Message.IsEmpty())
		{
			ShowToast(Input.Message);
			Input.Message.Reset();
			// the detection sequence moves on to the next stick
			if (DetectStep >= 0 && !Input.IsDetecting())
			{
				if (DetectStep < 3)
				{
					++DetectStep;
					Input.StartDetect(static_cast<ERCChannel>(DetectStep));
				}
				else
				{
					if (DetectStep == 3) ShowToast(TEXT("All four sticks assigned - now press F5 to calibrate"));
					DetectStep = -1;
				}
			}
		}
	}

	// the aircraft may be loaded after the screen was chosen: keep it in the right pose
	if (ARCAircraftPawn* Ac = Aircraft())
	{
		const bool bShowroom = UIState == ERCUIState::Title || UIState == ERCUIState::Hangar;
		if (Ac->HasAircraft() && Ac->IsShowcase() != bShowroom) Ac->SetShowcase(bShowroom);
	}

	switch (UIState)
	{
	case ERCUIState::Title:
	case ERCUIState::Paused: HandleMenuKeys(); break;
	case ERCUIState::Hangar: HandleHangarKeys(); break;
	case ERCUIState::Flying: HandleFlightKeys(); break;
	}
	UpdateMusic();
}

void ARCPlayerController::HandleMenuKeys()
{
	if (bShowControls || bShowPhone)
	{
		if (AnyPressed({EKeys::Escape, EKeys::F1, EKeys::F8, EKeys::Enter, EKeys::BackSpace, EKeys::SpaceBar, EKeys::Gamepad_FaceButton_Right}) || PK(TEXT("back")) ||
		    PK(TEXT("ok")) || PK(TEXT("menu")))
			CloseControls();
		return;
	}
	const TArray<ERCMenuAction> Items = MenuActions();
	const int32 N = Items.Num();
	if (N == 0) return;
	MenuIndex = FMath::Clamp(MenuIndex, 0, N - 1);
	if (AnyPressed({EKeys::Up, EKeys::W, EKeys::Gamepad_DPad_Up}) || PK(TEXT("up")))
	{
		MenuIndex = (MenuIndex + N - 1) % N;
		PlayUISound(ERCUISound::Hover);
	}
	if (AnyPressed({EKeys::Down, EKeys::S, EKeys::Gamepad_DPad_Down}) || PK(TEXT("down")))
	{
		MenuIndex = (MenuIndex + 1) % N;
		PlayUISound(ERCUISound::Hover);
	}
	const ERCMenuAction Cur = Items[MenuIndex];
	const bool bAdjustable = Cur == ERCMenuAction::Music || Cur == ERCMenuAction::Sound;
	if (bAdjustable && (AnyPressed({EKeys::Left, EKeys::A, EKeys::Gamepad_DPad_Left}) || PK(TEXT("left")))) DoMenu(Cur, -1);
	if (bAdjustable && (AnyPressed({EKeys::Right, EKeys::D, EKeys::Gamepad_DPad_Right}) || PK(TEXT("right")))) DoMenu(Cur, 1);
	if (AnyPressed({EKeys::Enter, EKeys::SpaceBar, EKeys::Gamepad_FaceButton_Bottom}) || PK(TEXT("ok")))
	{
		DoMenu(Cur, 0);
		return;
	}
	if (AnyPressed({EKeys::Escape, EKeys::BackSpace, EKeys::Gamepad_FaceButton_Right, EKeys::Gamepad_Special_Right}) || PK(TEXT("back")) || PK(TEXT("menu")))
	{
		if (UIState == ERCUIState::Paused)
		{
			PlayUISound(ERCUISound::Click);
			SetUIState(ERCUIState::Flying);
		}
		else if (Cur != ERCMenuAction::Quit)
		{
			// Esc on the title screen points at QUIT (a second Esc does not quit by accident)
			MenuIndex = Items.IndexOfByKey(ERCMenuAction::Quit);
			PlayUISound(ERCUISound::Hover);
		}
	}
}

void ARCPlayerController::HandleHangarKeys()
{
	if (bShowControls || bShowPhone)
	{
		if (AnyPressed({EKeys::Escape, EKeys::F1, EKeys::F8, EKeys::Enter, EKeys::BackSpace, EKeys::SpaceBar, EKeys::Gamepad_FaceButton_Right}) || PK(TEXT("back")) ||
		    PK(TEXT("ok")) || PK(TEXT("menu")))
			CloseControls();
		return;
	}
	if (AnyPressed({EKeys::Left, EKeys::A, EKeys::Gamepad_DPad_Left, EKeys::Gamepad_LeftShoulder}) || PK(TEXT("left"))) BrowseAircraft(-1);
	if (AnyPressed({EKeys::Right, EKeys::D, EKeys::Gamepad_DPad_Right, EKeys::Gamepad_RightShoulder}) || PK(TEXT("right"))) BrowseAircraft(1);
	if (AnyPressed({EKeys::Up, EKeys::W, EKeys::Gamepad_DPad_Up}) || PK(TEXT("up"))) CycleSetup(-1);
	if (AnyPressed({EKeys::Down, EKeys::S, EKeys::Gamepad_DPad_Down}) || PK(TEXT("down"))) CycleSetup(1);
	if (AnyPressed({EKeys::F1})) DoMenu(ERCMenuAction::Controls, 0);
	if (AnyPressed({EKeys::Enter, EKeys::SpaceBar, EKeys::Gamepad_FaceButton_Bottom}) || PK(TEXT("ok"))) StartFlying();
	else if (AnyPressed({EKeys::Escape, EKeys::BackSpace, EKeys::Gamepad_FaceButton_Right}) || PK(TEXT("back")) || PK(TEXT("menu"))) LeaveHangar();
}

void ARCPlayerController::HandleFlightKeys()
{
	ARCAircraftPawn* Ac = Aircraft();
	ARCGameMode* GM = GameMode();
	if (!GM) return;

	// --- transmitter setup
	if (Pressed(EKeys::F5))
	{
		if (Input.IsCalibrating())
		{
			Input.FinishCalibration();
		}
		else if (!Input.Joy.bConnected)
		{
			ShowToast(TEXT("No transmitter / joystick found - plug it in (USB joystick mode)"));
		}
		else
		{
			DetectStep = -1;
			Input.StartCalibration();
		}
	}
	if (Pressed(EKeys::Enter) && Input.IsCalibrating()) Input.FinishCalibration();
	if (Pressed(EKeys::F6))
	{
		if (!Input.Joy.bConnected) ShowToast(TEXT("No transmitter / joystick found - plug it in (USB joystick mode)"));
		else
		{
			DetectStep = 0;
			Input.StartDetect(ERCChannel::Roll);
		}
	}
	if (Pressed(EKeys::F7) && Input.Joy.bConnected)
	{
		// optional channels
		DetectStep = 4; // ends the sequence after this one
		Input.StartDetect(Input.IsDetecting() && Input.DetectingChannel() == ERCChannel::Flap ? ERCChannel::Spoiler : ERCChannel::Flap);
	}

	// --- menu, controls sheet, HUD
	if (AnyPressed({EKeys::Escape, EKeys::Gamepad_Special_Right}) || PK(TEXT("menu")))
	{
		if (Input.IsCalibrating() || Input.IsDetecting())
		{
			Input.CancelCalibration();
			Input.CancelDetect();
			DetectStep = -1;
			ShowToast(TEXT("Cancelled"));
		}
		else if (bShowControls || bShowPhone) CloseControls();
		else
		{
			PlayUISound(ERCUISound::Click);
			SetUIState(ERCUIState::Paused);
			return;
		}
	}
	if (Pressed(EKeys::F1))
	{
		if (bShowControls) CloseControls();
		else
		{
			bShowControls = true;
			PlayUISound(ERCUISound::Click);
		}
	}
	if (Pressed(EKeys::F8))
	{
		if (bShowPhone) CloseControls();
		else
		{
			PlayUISound(ERCUISound::Click);
			OpenPhoneScreen();
		}
	}
	if (Pressed(EKeys::H) || PK(TEXT("hud"))) bHideHud = !bHideHud;
	if (Pressed(EKeys::M))
	{
		GM->SoundVolume = GM->SoundVolume > 0.75f ? 0.5f : GM->SoundVolume > 0.25f ? 0.f : 1.f;
		GM->Save();
		ShowToast(GM->SoundVolume > 0.f ? FString::Printf(TEXT("Sound %.0f %%"), GM->SoundVolume * 100.f) : FString(TEXT("Sound off")));
	}

	// --- flight
	if (Ac)
	{
		if (Pressed(EKeys::R) || Pressed(EKeys::SpaceBar) || PK(TEXT("reset"))) Ac->ResetFlight();
		if (Pressed(EKeys::P) || PK(TEXT("pause")))
		{
			Ac->bPaused = !Ac->bPaused;
			ShowToast(Ac->bPaused ? TEXT("Paused") : TEXT("Running"));
		}
		if (Pressed(EKeys::G) || PK(TEXT("gear"))) Ac->ToggleGear();
		const bool bShift = IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift);
		if (Pressed(EKeys::N))
		{
			GM->CycleAircraft(Ac, bShift ? -1 : 1);
			ShowToast(Ac->Entry().Name);
		}
		if (Pressed(EKeys::K) && Ac->ConfigNames().Num() > 1)
		{
			GM->CycleConfig(Ac);
			ShowToast(Ac->ConfigNames().IsValidIndex(Ac->ConfigIndex()) ? Ac->ConfigNames()[Ac->ConfigIndex()] : FString());
		}
		if (Pressed(EKeys::L) || PK(TEXT("site")))
		{
			const bool bToRidge = GM->Location == ERCLocation::Airfield;
			GM->SetLocation(bToRidge ? ERCLocation::Ridge : ERCLocation::Airfield, Ac);
			ShowToast(bToRidge ? TEXT("Ridge - wind set to blow up the slope") : TEXT("Airfield"));
			if (CameraRig) CameraRig->ResetSmoothing();
		}
		if (Pressed(EKeys::T) || PK(TEXT("launch")))
		{
			GM->CycleLaunch(Ac);
			static const TCHAR* Names[] = {TEXT("Auto"), TEXT("Hand launch"), TEXT("Runway"), TEXT("In the air")};
			ShowToast(FString::Printf(TEXT("Launch: %s"), Names[static_cast<int32>(GM->LaunchMode)]));
		}
	}

	// --- wind
	bool bWind = false;
	if (Pressed(EKeys::LeftBracket)) { GM->WindDirection = FMath::Fmod(GM->WindDirection + 345.f, 360.f); bWind = true; }
	if (Pressed(EKeys::RightBracket)) { GM->WindDirection = FMath::Fmod(GM->WindDirection + 15.f, 360.f); bWind = true; }
	if (Pressed(EKeys::Hyphen) || Pressed(EKeys::Subtract)) { GM->WindSpeed = FMath::Max(0.f, GM->WindSpeed - 0.5f); bWind = true; }
	if (Pressed(EKeys::Equals) || Pressed(EKeys::Add)) { GM->WindSpeed = FMath::Min(15.f, GM->WindSpeed + 0.5f); bWind = true; }
	if (Pressed(EKeys::U))
	{
		GM->Turbulence = GM->Turbulence >= 1.2f ? 0.f : GM->Turbulence + 0.4f;
		bWind = true;
	}
	if (Pressed(EKeys::Y))
	{
		GM->bThermals = !GM->bThermals;
		bWind = true;
	}
	if (bWind)
	{
		GM->ApplyWind();
		GM->Save();
		ShowToast(FString::Printf(TEXT("Wind %.1f m/s from %.0f deg, turbulence %.1f, thermals %s"), GM->WindSpeed, GM->WindDirection, GM->Turbulence,
		                          GM->bThermals ? TEXT("on") : TEXT("off")));
	}

	// --- view
	if (CameraRig)
	{
		if (Pressed(EKeys::C) || PK(TEXT("cam"))) CameraRig->NextMode();
		const FKey ModeKeys[] = {EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five};
		for (int32 i = 0; i < 5; ++i)
		{
			if (Pressed(ModeKeys[i])) CameraRig->SetMode(static_cast<ERCCameraMode>(i));
		}
		if (Pressed(EKeys::C) || PK(TEXT("cam")) || Pressed(EKeys::One) || Pressed(EKeys::Two) || Pressed(EKeys::Three) || Pressed(EKeys::Four) || Pressed(EKeys::Five))
		{
			ShowToast(ARCCameraRig::ModeName(CameraRig->GetMode()));
		}
		if (Pressed(EKeys::V) || PK(TEXT("view")))
		{
			GM->InsetMode = static_cast<ERCInsetMode>((static_cast<int32>(GM->InsetMode) + 1) % 3);
			GM->Save();
			static const TCHAR* Names[] = {TEXT("Zoom window: auto (beyond 55 m)"), TEXT("Zoom window: always"), TEXT("Zoom window: off")};
			ShowToast(Names[static_cast<int32>(GM->InsetMode)]);
		}
		if (Pressed(EKeys::Z))
		{
			GM->bAutoZoom = !GM->bAutoZoom;
			GM->Save();
			ShowToast(GM->bAutoZoom ? TEXT("Auto zoom on") : TEXT("Auto zoom off"));
		}
		const float Wheel = GetInputAnalogKeyState(EKeys::MouseWheelAxis);
		if (Wheel != 0.f) CameraRig->AddZoom(Wheel);
		if (IsInputKeyDown(EKeys::LeftMouseButton) || IsInputKeyDown(EKeys::RightMouseButton))
		{
			float DX = 0, DY = 0;
			GetInputMouseDelta(DX, DY);
			CameraRig->AddOrbit(DX, DY);
		}
	}
}

void ARCPlayerController::RCViewTour()
{
	Views.Reset();
	const FString File = FPaths::ProjectContentDir() / TEXT("Raw/Valley_BuildingViews.json");
	FString Text;
	TArray<TSharedPtr<FJsonValue>> Items;
	if (!FFileHelper::LoadFileToString(Text, *File) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Items))
	{
		UE_LOG(LogTemp, Warning, TEXT("SkyfieldRC: no viewpoints in %s"), *File);
		if (bQuitAfterViews) UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
		return;
	}
	// metres in the game frame (x north, y east, z up from the airfield) -> Unreal cm
	auto Vec = [](const TSharedPtr<FJsonObject>& O, const TCHAR* Key) {
		const TArray<TSharedPtr<FJsonValue>>* A = nullptr;
		if (O->TryGetArrayField(Key, A) && A->Num() == 3) return FVector((*A)[0]->AsNumber(), (*A)[1]->AsNumber(), (*A)[2]->AsNumber()) * 100.0;
		return FVector::ZeroVector;
	};
	for (const TSharedPtr<FJsonValue>& V : Items)
	{
		const TSharedPtr<FJsonObject> O = V.IsValid() ? V->AsObject() : nullptr;
		if (!O.IsValid()) continue;
		FRCView View;
		View.Name = O->GetStringField(TEXT("name"));
		View.Eye = Vec(O, TEXT("eye"));
		View.Target = Vec(O, TEXT("target"));
		double Fov = 40.0;
		O->TryGetNumberField(TEXT("fov"), Fov);
		View.Fov = static_cast<float>(Fov);
		Views.Add(View);
	}
	UE_LOG(LogTemp, Display, TEXT("SkyfieldRC: view tour, %d viewpoints"), Views.Num());
	ViewIndex = 0;
	ViewStep();
}

void ARCPlayerController::ViewStep()
{
	if (!CameraRig || ViewIndex < 0) return;
	const int32 Shot = ViewIndex / 3;
	if (Shot >= Views.Num())
	{
		CameraRig->ClearDebugView();
		ViewIndex = -1;
		UE_LOG(LogTemp, Display, TEXT("SkyfieldRC: view tour finished"));
		if (bQuitAfterViews) UKismetSystemLibrary::QuitGame(this, this, EQuitPreference::Quit, false);
		return;
	}
	const FRCView& V = Views[Shot];
	float Next = 0.5f;
	if (ViewIndex % 3 == 0)
	{
		// jump there, then give streaming, the shadow pages and the anti-aliasing a few seconds
		CameraRig->SetDebugView(V.Eye, V.Target, V.Fov);
		if (ARCGameMode* GM = GameMode()) GM->RefreshShadows();
		Next = 2.5f;
	}
	else if (ViewIndex % 3 == 1)
	{
		// settled: measure the frame rate for two seconds
		ViewFrameSum = 0.0;
		ViewFrames = 0;
		Next = 2.0f;
	}
	else
	{
		const double Fps = ViewFrameSum > 0.0 ? ViewFrames / ViewFrameSum : 0.0;
		FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("View_%s"), *V.Name), false, false);
		UE_LOG(LogTemp, Display, TEXT("SkyfieldRC: view %s, %.1f fps (%.2f ms)"), *V.Name, Fps, Fps > 0.0 ? 1000.0 / Fps : 0.0);
	}
	++ViewIndex;
	GetWorldTimerManager().SetTimer(ViewTimer, FTimerDelegate::CreateUObject(this, &ARCPlayerController::ViewStep), Next, false);
}

void ARCPlayerController::RCUITour()
{
	UE_LOG(LogTemp, Display, TEXT("SkyfieldRC: UI tour started"));
	TourIndex = 0;
	TourStep();
}

void ARCPlayerController::TourStep()
{
	ARCGameMode* GM = GameMode();
	ARCAircraftPawn* Ac = Aircraft();
	if (!GM || !Ac || TourIndex < 0) return;
	auto Shot = [](const TCHAR* Name) { SaveWindowShot(Name); };
	auto ModelIndex = [GM](const TCHAR* File) {
		return GM->GetModels().IndexOfByPredicate([File](const FRCModelEntry& E) { return E.File == File; });
	};
	// each screenshot gets a step of its own, so the change before it has been drawn
	float Next = 1.f;
	switch (TourIndex++)
	{
	case 0: SetUIState(ERCUIState::Title); Next = 3.f; break;
	case 1: Shot(TEXT("01_title")); RCRecordAudio(4.f, TEXT("tour_title")); Next = 0.3f; break;
	case 2: HoverMenu(1); Next = 0.7f; break;
	case 3: Shot(TEXT("02_title_menu")); Next = 0.3f; break;
	case 4: DoMenu(ERCMenuAction::Controls, 0); Next = 0.8f; break;
	case 5: Shot(TEXT("03_controls")); Next = 0.3f; break;
	case 6: CloseControls(); Next = 3.5f; break; // the recording ends meanwhile
	case 7: MenuIndex = 0; DoMenu(ERCMenuAction::Start, 0); Next = 3.f; break;
	case 8: Shot(TEXT("04_hangar")); Next = 0.3f; break;
	case 9: BrowseAircraft(1); Next = 0.12f; break;
	case 10: Shot(TEXT("05_hangar_swipe")); Next = 1.5f; break;
	case 11: ShowAircraft(ModelIndex(TEXT("Generic_F3F.xml"))); Next = 2.f; break;
	case 12: Shot(TEXT("06_hangar_glider")); Next = 0.3f; break;
	case 13: ShowAircraft(ModelIndex(TEXT("zagi-xs.xml"))); Next = 2.f; break;
	case 14: Shot(TEXT("07_hangar_wing")); Next = 0.3f; break;
	case 15: ShowAircraft(ModelIndex(TEXT("Angel_S30E.xml"))); Next = 1.5f; break;
	case 16: StartFlying(); Next = 3.f; break;
	case 17: Shot(TEXT("08_flight")); Next = 0.3f; break;
	case 18: PlayUISound(ERCUISound::Click); SetUIState(ERCUIState::Paused); Next = 1.f; break;
	case 19: Shot(TEXT("09_pause")); Next = 0.3f; break;
	case 20: MenuIndex = 2; DoMenu(ERCMenuAction::ChangeAircraft, 0); Next = 1.5f; break;
	case 21: BrowseAircraft(1); Next = 1.2f; break;
	case 22: Shot(TEXT("10_hangar_from_pause")); Next = 0.3f; break;
	case 23: LeaveHangar(); Next = 1.f; break;
	case 24: Shot(TEXT("11_back_in_pause")); Next = 0.3f; break;
	case 25: DoMenu(ERCMenuAction::Resume, 0); Next = 0.6f; break;
	case 26: Ac->RCCrashTest(60.f, TEXT("left")); Next = 0.8f; break;
	case 27: Shot(TEXT("12_crash")); Next = 5.f; break;
	// transmitter setup panels (sample stick positions stand in for a radio, for the user guide)
	case 28:
	{
		const float Demo[FRCJoystickState::MaxAxes] = {0.85f, 0.02f, -0.97f, -0.04f, 0.f, 0.f};
		FMemory::Memcpy(Input.Joy.Axes, Demo, sizeof(Demo));
		Input.StartDetect(ERCChannel::Roll);
		Next = 0.8f;
		break;
	}
	case 29: Shot(TEXT("14_detect")); Next = 0.3f; break;
	case 30:
	{
		Input.CancelDetect();
		Input.StartCalibration();
		const float Demo[FRCJoystickState::MaxAxes] = {-0.62f, 0.71f, 0.35f, 0.48f, -1.f, 0.f};
		FMemory::Memcpy(Input.Joy.Axes, Demo, sizeof(Demo));
		Next = 0.8f;
		break;
	}
	case 31: Shot(TEXT("15_calibrate")); Next = 0.3f; break;
	case 32:
		Input.CancelCalibration();
		FMemory::Memzero(Input.Joy.Axes, sizeof(Input.Joy.Axes));
		SetUIState(ERCUIState::Title);
		Next = 2.f;
		break;
	case 33: Shot(TEXT("13_title_again")); Next = 0.5f; break;
	default:
		UE_LOG(LogTemp, Display, TEXT("SkyfieldRC: UI tour finished"));
		TourIndex = -1;
		return;
	}
	GetWorldTimerManager().SetTimer(TourTimer, FTimerDelegate::CreateUObject(this, &ARCPlayerController::TourStep), Next, false);
}

void ARCPlayerController::RCRecordAudio(float Seconds, const FString& Name)
{
	Seconds = FMath::Clamp(Seconds, 1.f, 120.f);
	UAudioMixerBlueprintLibrary::StartRecordingOutput(this, Seconds);
	ShowToast(FString::Printf(TEXT("Recording sound for %.0f s"), Seconds));
	const FString File = TEXT("RCAudio_") + Name;
	GetWorldTimerManager().SetTimer(RecordTimer, FTimerDelegate::CreateWeakLambda(this, [this, File]()
	{
		UAudioMixerBlueprintLibrary::StopRecordingOutput(this, EAudioRecordingExportType::WavFile, File, FString());
		UE_LOG(LogTemp, Display, TEXT("RCRecordAudio: wrote Saved/BouncedWavFiles/%s.wav"), *File);
		ShowToast(TEXT("Sound recorded: Saved/BouncedWavFiles/") + File + TEXT(".wav"));
	}), Seconds, false);
}

// ------------------------------------------------------------------ phone controller

namespace
{
FString JsonStr(const FString& S)
{
	FString O;
	O.Reserve(S.Len() + 2);
	O += TEXT('"');
	for (const TCHAR C : S)
	{
		if (C == TEXT('"') || C == TEXT('\\')) { O += TEXT('\\'); O += C; }
		else if (C < 0x20) O += TEXT(' ');
		else O += C;
	}
	O += TEXT('"');
	return O;
}
} // namespace

void ARCPlayerController::StartPhoneLink()
{
	if (Phone.IsRunning()) return;
	ARCGameMode* GM = GameMode();
	if (!Phone.StartServer(GM ? GM->PhonePort : 8650))
	{
		ShowToast(TEXT("Phone controller: could not open a network port"));
		return;
	}
}

void ARCPlayerController::OpenPhoneScreen()
{
	StartPhoneLink();
	// used once: the phone can connect right away at every later start
	ARCGameMode* GM = GameMode();
	if (GM && Phone.IsRunning() && !GM->bPhoneController)
	{
		GM->bPhoneController = true;
		GM->Save();
	}
	bShowControls = false;
	bShowPhone = true;
	PhoneAddrTime = -100; // fresh addresses now
}

void ARCPlayerController::RefreshPhoneAddresses()
{
	TArray<FRCPhoneQR> Out;
	for (const FRCNetAddress& A : FRCPhoneLink::LocalAddresses())
	{
		FRCPhoneQR Q;
		Q.Label = A.Label;
		Q.Url = FString::Printf(TEXT("http://%s:%d"), *A.Ip, Phone.Port());
		// same address as before: keep its code
		if (const FRCPhoneQR* Old = PhoneAddrs.FindByPredicate([&Q](const FRCPhoneQR& P) { return P.Url == Q.Url; })) Q = *Old;
		else
		{
			std::vector<bool> M;
			int N = 0;
			if (rcqr::Encode(std::string(TCHAR_TO_UTF8(*Q.Url)), M, N))
			{
				Q.Size = N;
				Q.Dark.SetNumUninitialized(N * N);
				for (int32 i = 0; i < N * N; ++i) Q.Dark[i] = M[i] ? 1 : 0;
			}
		}
		Q.Label = A.Label;
		Out.Add(MoveTemp(Q));
	}
	PhoneAddrs = MoveTemp(Out);
}

void ARCPlayerController::UpdatePhone(double Now)
{
	if (!Phone.IsRunning()) return;
	if (bShowPhone && Now - PhoneAddrTime > 3.0)
	{
		PhoneAddrTime = Now;
		RefreshPhoneAddresses();
	}

	// (re)connections
	const bool bConn = Phone.IsConnected();
	const int32 Count = Phone.ConnectionCount();
	if (Count != PhoneConnections)
	{
		PhoneConnections = Count;
		bPhoneGreeted = false;
		PhoneStateSent.Reset(); // send the full state to the new phone
		PhoneStateTime = -100;
	}
	if (bConn && !bPhoneGreeted && (!Phone.DeviceName().IsEmpty() || Phone.PacketAge() < 1.0))
	{
		bPhoneGreeted = true;
		PlayUISound(ERCUISound::Start);
		const FString Dev = Phone.DeviceName();
		ShowToast(Dev.IsEmpty() ? FString(TEXT("Phone connected")) : FString::Printf(TEXT("Phone connected: %s"), *Dev));
		if (bShowPhone && UIState == ERCUIState::Flying) bShowPhone = false; // straight to flying
	}
	if (!bConn && bPhoneWasConnected) ShowToast(TEXT("Phone disconnected"));
	bPhoneWasConnected = bConn;
	if (!bConn) return;

	// its keys and menu taps
	for (const FString& Msg : Phone.TakeCommands())
	{
		TSharedPtr<FJsonObject> J;
		if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Msg), J) || !J.IsValid()) continue;
		const FString T = J->GetStringField(TEXT("t"));
		if (T == TEXT("key")) PhoneKeys.Add(J->GetStringField(TEXT("k")));
		else if (T == TEXT("menu") && (UIState == ERCUIState::Title || UIState == ERCUIState::Paused))
		{
			if (bShowControls || bShowPhone) CloseControls();
			else ActivateMenu(static_cast<int32>(J->GetNumberField(TEXT("i"))));
		}
		else if (T == TEXT("aircraft") && UIState == ERCUIState::Hangar) ShowAircraft(static_cast<int32>(J->GetNumberField(TEXT("i"))));
		else if (T == TEXT("phone")) OpenPhoneScreen();
	}
	SendPhoneState(Now);
}

void ARCPlayerController::SendPhoneState(double Now)
{
	const ARCGameMode* GM = GameMode();
	const ARCAircraftPawn* Ac = Aircraft();
	static const TCHAR* UiNames[] = {TEXT("title"), TEXT("hangar"), TEXT("flying"), TEXT("paused")};

	// screen state: whenever it changes, and once a second
	FString Menu, Vals;
	for (const ERCMenuAction A : MenuActions())
	{
		Menu += (Menu.IsEmpty() ? TEXT("") : TEXT(",")) + JsonStr(MenuLabel(A));
		Vals += (Vals.IsEmpty() ? TEXT("") : TEXT(",")) + JsonStr(MenuValue(A));
	}
	FString AcName, Setup;
	bool bMotor = false;
	if (Ac && Ac->HasAircraft())
	{
		AcName = Ac->Entry().Name;
		bMotor = Ac->HasMotor();
		if (Ac->ConfigNames().Num() > 1 && Ac->ConfigNames().IsValidIndex(Ac->ConfigIndex())) Setup = Ac->ConfigNames()[Ac->ConfigIndex()];
	}
	const TCHAR* Src = Input.Source == ERCInputSource::Phone ? TEXT("phone") : Input.Source == ERCInputSource::Joystick ? TEXT("tx") : TEXT("keyboard");
	const FString State = FString::Printf(
		TEXT("{\"t\":\"state\",\"ui\":\"%s\",\"overlay\":\"%s\",\"menu\":[%s],\"vals\":[%s],\"sel\":%d,\"ac\":%s,\"setup\":%s,\"aci\":%d,\"acn\":%d,")
		TEXT("\"cam\":%s,\"src\":\"%s\",\"fs\":%s,\"motor\":%s,\"paused\":%s,\"launch\":%d,\"ridge\":%s}"),
		UiNames[static_cast<int32>(UIState)], bShowPhone ? TEXT("phone") : bShowControls ? TEXT("controls") : TEXT("none"), *Menu, *Vals, MenuIndex,
		*JsonStr(AcName), *JsonStr(Setup), AircraftIndex(), AircraftCount(), *JsonStr(CameraRig ? ARCCameraRig::ModeName(CameraRig->GetMode()) : TEXT("")),
		Src, Input.bFailsafe ? TEXT("true") : TEXT("false"), bMotor ? TEXT("true") : TEXT("false"), Ac && Ac->bPaused ? TEXT("true") : TEXT("false"),
		GM ? static_cast<int32>(GM->LaunchMode) : 0, GM && GM->Location == ERCLocation::Ridge ? TEXT("true") : TEXT("false"));
	if (State != PhoneStateSent || Now - PhoneStateTime > 1.0)
	{
		Phone.SendText(State);
		PhoneStateSent = State;
		PhoneStateTime = Now;
	}

	// flight numbers, 10 per second
	if (UIState != ERCUIState::Flying || !Ac || !Ac->HasAircraft() || !GM || Now - PhoneTeleTime < 0.1) return;
	PhoneTeleTime = Now;
	const double Dist = FVector::Dist(Ac->GetActorLocation(), GM->PilotEyeUE()) / 100.0;
	Phone.SendText(FString::Printf(TEXT("{\"t\":\"tele\",\"spd\":%.1f,\"alt\":%.1f,\"dist\":%.0f,\"thr\":%.3f,\"bat\":%.3f,\"vario\":%.2f,\"crash\":%s}"),
	                               Ac->AirspeedMs() * 3.6, Ac->HeightAglM(), Dist, Input.Sticks.Throttle, bMotor ? Ac->BatteryLeft() : 1.0,
	                               Ac->VelocityUE().Z / 100.0, Ac->State() == ERCFlightState::Crashed ? TEXT("true") : TEXT("false")));
}
