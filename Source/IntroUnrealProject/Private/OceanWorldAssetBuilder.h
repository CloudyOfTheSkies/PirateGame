#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR
/** Editor-only steps of the ocean world commandlet (see UOceanWorldCommandlet). */
namespace OceanWorldAssets
{
	/** Creates the generated meshes, textures and materials under /Game/OceanWorld and the /Game/Levels/OceanWorld map. */
	bool BuildAll();

	/**
	 * Builds only the weather's assets (MPC_OW_Weather, the cloud and rain materials and their textures) and the
	 * materials that read the weather (terrain, water, plants), over the existing ones.
	 */
	bool BuildWeather();
	/** Rebuilds only the ground's material (M_OW_Terrain). */
	bool BuildGround();

	/**
	 * Builds only the lawn, the bushes, the trees, the grass textures and the materials of the ground and the plants, over
	 * the existing ones (and of the trees only those kinds, given as Oak+Birch, if any are named), and brings the trees in
	 * the level's foliage table up to date.
	 */
	bool BuildGrassAndTrees(const FString& OnlyTrees);

	/**
	 * Builds only tree models (of those kinds, given as Oak+Birch, if any are named, and only the first so many of each).
	 * Several can run side by side, each with its own kinds, before one BuildGrassAndTrees("None") for all the rest.
	 */
	bool BuildTreeModels(const FString& OnlyTrees, int32 First);

	/** Removes the health, fall damage and sprint features (and their bars) from the third person character. */
	bool RemoveHealthAndSprint();

	/**
	 * Builds the pirate: /Game/OceanWorld/Characters/SKM_OW_Pirate, skinned to the UE5 mannequin skeleton (so the
	 * mannequin animations and physics asset work on it), and its material M_OW_Pirate. With a PreviewDir it also
	 * renders a preview sheet (Pirate.png) there; with bSave false nothing is saved.
	 */
	bool BuildPirate(const FString& PreviewDir, bool bSave);

	/**
	 * Imports the pirate made in Blender (SourceArt/Pirate, exported with Scripts/export_unreal.py):
	 * /Game/OceanWorld/Characters/SKM_OW_PirateBlender with baked textures, three LODs and a simulated cloth coat. The
	 * player wears it (AProceduralOceanWorld::PlayerMesh).
	 */
	bool ImportBlenderPirate();
}
#endif
