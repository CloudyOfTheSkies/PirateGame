using UnrealBuildTool;

public class IntroUnrealProjectEditorTarget : TargetRules
{
	public IntroUnrealProjectEditorTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("IntroUnrealProject");
	}
}
