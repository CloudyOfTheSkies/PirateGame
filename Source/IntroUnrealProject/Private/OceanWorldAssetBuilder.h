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
	 * The seasons: the weather collection's season values and the materials that read them, the leaves' instances, the
	 * pinecones and fallen fruit, the bushes, and the trees' rows in the level (their ages, and what lies round them). Tree
	 * models are built only of the kinds named (as Oak+Birch; none if empty): -TreeModels builds them side by side.
	 */
	bool BuildSeasons(const FString& OnlyTrees);

	/**
	 * Builds only tree models (of those kinds, given as Oak+Birch, if any are named, and only the first so many of each).
	 * Several can run side by side, each with its own kinds, before one BuildGrassAndTrees("None") for all the rest.
	 */
	bool BuildTreeModels(const FString& OnlyTrees, int32 First, bool bBareOnly = false);
	/**
	 * The species table's models (ProcPlantSpecies.h): of those named in Only (keys as Oak+Birch, or Trees, Bushes,
	 * Ground; all if empty), every variant, the bare copies of those that lose their leaves, the fruit trees' fallen
	 * fruit. Shard i of n takes every n-th species (several commandlets side by side); bMissingOnly skips those built.
	 */
	bool BuildPlantModels(const FString& Only, bool bBareOnly, bool bMissingOnly, int32 Shard, int32 Shards);
	/**
	 * Only the plants: MPC_OW_Plants, M_OW_Vegetation and the plants' instances, and the species' rows in the level's
	 * foliage table (the old tree, bush and fern rows out). Touches nothing else.
	 */
	bool BuildPlants();

	/**
	 * Builds the woods past where the trees are drawn (ProcFarTrees.h): /Game/OceanWorld/Meshes/SM_OW_FarTrees_* and
	 * their material M_OW_FarTrees.
	 */
	bool BuildFarTrees();

	/**
	 * Builds the settlements' buildings (OceanBuildingKit.h): their material M_OW_Buildings, a mesh for every piece of the
	 * kit (/Game/OceanWorld/Meshes/SM_OW_Bld_*), and the far stand-ins SM_OW_FarBld_* in M_OW_FarBuildings.
	 */
	bool BuildSettlements(const FString& Only = FString());

	/**
	 * Builds only the sea's assets over the existing ones: the weather collection (its wave, tide and sea floor values),
	 * the foam texture T_OW_SeaFoam, the sea's materials M_OW_Water and M_OW_WaterUnderside, the moon's M_OW_Moon, and
	 * the ground's material (wet sand below the tide line).
	 */
	bool BuildSea();

	/** Builds only M_OW_River, the water of the rivers and lakes (ProcRiverWater.h). */
	bool BuildRivers();

	/**
	 * Builds /Game/Levels/MainMenu, the level the game opens on: the sea, the sky and a ship under the title menu, with
	 * the ocean world level's sea and sky materials (OceanMainMenuBuilder.cpp). Touches nothing else.
	 */
	bool BuildMainMenu();

	/**
	 * Rain only under the raining clouds, rain shafts, sand kicked up by the feet and wet clothes: the clouds' M_OW_Clouds,
	 * the drops' M_OW_Precip, M_OW_RainShafts, M_OW_SandGrains, and the pirate's M_OW_PirateBlender (and its coat's
	 * instance) and M_OW_PirateBeard, over the existing ones. It touches neither the weather collection nor the ground.
	 */
	bool BuildRainAndWet();

	/**
	 * The sea plants and corals (OceanSeaPlants.h): their material M_OW_SeaPlants (moved by the waves, the current, the
	 * wind and the tide), its instances MI_OW_Sea_* and the models SM_OW_Sea_* (of only those kinds, as Eelgrass+Wrack,
	 * if any are named). Touches nothing else. (OceanSeaPlantAssets.inl)
	 */
	bool BuildSeaPlants(const FString& OnlyKinds = FString());

	/**
	 * The ships and the shipwrecks (OceanShipAssets.cpp): every kind of ship's hull, the rig of each mast in three
	 * settings of sail, the headsails, the flags, the wheel and the tiller (/Game/OceanWorld/Meshes/Ships), and the wrecks
	 * (/Game/OceanWorld/Meshes/Wrecks), all Nanite, drawn by M_OW_Buildings. Touches nothing else; the game loads them by path.
	 */
	bool BuildShips();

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
