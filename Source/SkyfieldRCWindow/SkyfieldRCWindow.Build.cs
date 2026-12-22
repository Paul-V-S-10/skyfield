// Skyfield RC - the game window's icon; a module of its own because it has to load before the window exists.
using UnrealBuildTool;

public class SkyfieldRCWindow : ModuleRules
{
	public SkyfieldRCWindow(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "ApplicationCore" });
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.Add("shell32.lib");
		}
	}
}
