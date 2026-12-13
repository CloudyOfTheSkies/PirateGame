using UnrealBuildTool;

public class IntroUnrealProject : ModuleRules
{
	public IntroUnrealProject(ReadOnlyTargetRules Target) : base(Target)
	{
		// A private PCH instead of the shared UnrealEd one: the shared PCH's intermediate path is over
		// Windows' 260 character limit in this project folder, which stops UnrealBuildTool.
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivatePCHHeaderFile = "Private/IntroUnrealProjectPCH.h";
		// Each file on its own: lumped together, file-local helpers with the same names clash.
		bUseUnity = false;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "InputCore", "UMG", "Slate", "SlateCore" });
		// The blob's synthesized squish subclasses a procedural sound wave, whose base interfaces live here.
		PrivateDependencyModuleNames.Add("AudioExtensions");
		PrivateDependencyModuleNames.Add("EnhancedInput"); // (the mouse sensitivity and invert look settings)
		// The ocean world's terrain chunks and caves are procedural meshes.
		PublicDependencyModuleNames.Add("ProceduralMeshComponent");
		PrivateDependencyModuleNames.AddRange(new string[] { "PhysicsCore", "RenderCore" });
		// The F12 debug screen reads frame timings and the graphics card's name; the menu lists the project's levels.
		PrivateDependencyModuleNames.AddRange(new string[] { "RHI", "AssetRegistry", "ApplicationCore" });
		// Editor-only tools (the landscape hole cutter, the ocean world builder commandlet).
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(new string[] {
				"UnrealEd", "Landscape", "Foliage", "LevelEditor", "NaniteBuilder",
				"MaterialEditor", "BlueprintGraph", "KismetCompiler", "AssetTools",
				"MeshDescription", "StaticMeshDescription", "UMGEditor",
				// The pirate: a skeletal mesh built from a mesh description, previewed in mannequin animation poses.
				"SkeletalMeshDescription", "SkeletalMeshUtilitiesCommon", "AnimationCore", "AnimationBlueprintLibrary",
				// The pirate made in Blender: its import file and its coat's cloth.
				"Json", "ImageCore", "ClothingSystemRuntimeCommon", "ClothingSystemRuntimeInterface", "ChaosCloth"
			});
		}
	}
}
