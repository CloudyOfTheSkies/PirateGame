using UnrealBuildTool;

public class IntroUnrealProjectTarget : TargetRules
{
	public IntroUnrealProjectTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("IntroUnrealProject");
	}
}
