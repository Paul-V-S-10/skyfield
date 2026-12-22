using UnrealBuildTool;

public class SkyfieldRCEditorTarget : TargetRules
{
	public SkyfieldRCEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.AddRange(new string[] { "SkyfieldRC", "SkyfieldRCWindow" });
	}
}
