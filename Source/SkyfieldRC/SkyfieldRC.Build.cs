// Skyfield RC - Unreal build rules.
using System.IO;
using UnrealBuildTool;

public class SkyfieldRC : ModuleRules
{
	public SkyfieldRC(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		// Small module: build every file on its own so plain C++ (flight model)
		// and Windows API code never share a translation unit with Unreal code.
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput",
			"UMG", "Slate", "SlateCore", "ProceduralMeshComponent", "RenderCore",
			"Json", "Landscape"
		});

		// editor tools (level script): building meshes from mesh descriptions
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "UnrealEd", "MeshDescription", "StaticMeshDescription", "AssetRegistry" });
		}

		// procedural engine sound (USynthComponent) and recording the output for tests
		PrivateDependencyModuleNames.Add("AudioMixer");
		// phone controller: a small web / WebSocket server (Input/RCPhoneLink)
		PrivateDependencyModuleNames.AddRange(new string[] { "Sockets", "Networking" });
		// Megaplants trees: wind for instanced skinned meshes (experimental engine plugin)
		PrivateDependencyModuleNames.Add("DynamicWind");
		// its public subsystem header includes a header from the plugin's Internal folder
		PrivateIncludePaths.Add(Path.Combine(EngineDirectory, "Plugins", "Experimental", "DynamicWind", "Source", "DynamicWind", "Internal"));

		// Folders are included by path from the module root ("Sim/RCEnvironment.h").
		PublicIncludePaths.Add(ModuleDirectory);
		// The CRRCSim flight model is plain C++17 (no Unreal types) so it can
		// also be built and tested on its own (see Tools/FdmTest).
		PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "FlightModel"));

		// RC transmitters in USB joystick mode are read through the Windows
		// multimedia joystick API (works for any HID joystick, no setup).
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.Add("winmm.lib");
			// network adapter names for the phone controller's addresses
			PublicSystemLibraries.Add("iphlpapi.lib");
		}
	}
}
