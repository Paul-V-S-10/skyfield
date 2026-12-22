// Skyfield RC - the falcon as the icon of the game window and its taskbar button.
// The game runs inside UnrealEditor.exe, so Windows would show Unreal's. The window's title is
// ProjectDisplayedTitle in Config/DefaultGame.ini.
#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsWindow.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include <shobjidl.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

class FSkyfieldRCWindowModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
#if PLATFORM_WINDOWS
		if (GIsEditor || IsRunningCommandlet()) return;
		// an identity of its own, or the taskbar groups the game with the Unreal editor
		SetCurrentProcessExplicitAppUserModelID(L"SkyfieldRC.Simulator");

		const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectDir() / TEXT("SkyfieldNavy.ico"));
		if (!IFileManager::Get().FileExists(*File)) return;
		// the icon belongs to the window class Unreal has just registered, and only a window gives
		// access to its class: an invisible one, for a moment
		const HWND Probe = CreateWindowExW(0, FWindowsWindow::AppWindowClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
		if (!Probe)
		{
			UE_LOG(LogTemp, Warning, TEXT("SkyfieldRC: the window keeps Unreal's icon (error %u)"), static_cast<uint32>(GetLastError()));
			return;
		}
		auto SetIcon = [&](int Which, int Metric) {
			const int Px = GetSystemMetrics(Metric);
			// in use until the game ends, so never destroyed here
			if (HANDLE Icon = LoadImageW(nullptr, *File, IMAGE_ICON, Px, Px, LR_LOADFROMFILE)) SetClassLongPtrW(Probe, Which, reinterpret_cast<LONG_PTR>(Icon));
		};
		SetIcon(GCLP_HICON, SM_CXICON);
		SetIcon(GCLP_HICONSM, SM_CXSMICON);
		DestroyWindow(Probe);
#endif
	}
};

IMPLEMENT_MODULE(FSkyfieldRCWindowModule, SkyfieldRCWindow)
