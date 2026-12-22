using UnrealBuildTool;

public class SkyfieldRCTarget : TargetRules
{
	public SkyfieldRCTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.AddRange(new string[] { "SkyfieldRC", "SkyfieldRCWindow" });
	}
}
