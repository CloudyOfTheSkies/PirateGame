#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Tasks/Task.h"
#include "ProcWorldGenerator.h"
#include "OceanWorldSave.h"
#include "Engine/GameViewportDelegates.h"
#include "OceanWorldHud.h"
#include "ProceduralOceanWorld.generated.h"

class UProceduralMeshComponent;
class UHierarchicalInstancedStaticMeshComponent;
class UStaticMeshComponent;
class UPostProcessComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class UStaticMesh;
class APhysicsVolume;
struct FProcTerrainChunkData;
struct FProcCaveBuildResult;
struct FProcNaniteChunk;
struct FProcFoliageCell;

/** How much a plant grows in each biome, relative to its density (0 = never there). */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FProcBiomeDensity
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0")) float Ocean = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0")) float Beach = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0")) float Forest = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0")) float Grassland = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0")) float Desert = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0")) float Mountain = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0")) float DesertIsland = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Biomes", meta = (ClampMin = "0")) float Hills = 0.f;

	/** Indexed like EProcBiome. */
	float Get(int32 Biome) const
	{
		const float V[ProcBiomeCount] = { Ocean, Beach, Forest, Grassland, Desert, Mountain, DesertIsland, Hills };
		return Biome >= 0 && Biome < ProcBiomeCount ? V[Biome] : 0.f;
	}
	float Max() const { return FMath::Max(FMath::Max(FMath::Max(Ocean, Beach), FMath::Max(Forest, Grassland)), FMath::Max(FMath::Max(Desert, Mountain), FMath::Max(DesertIsland, Hills))); }
};

/** What the ground must be made of for a plant to grow there. */
UENUM(BlueprintType)
enum class EProcGroundRule : uint8
{
	Any,
	Grass,   // only where grass grows (not on sand, rock or snow)
	Sand,
	NotRock,
	Rock,
	Meadow,  // where the ground shows a grass texture: grass, and not the bare floor deep in the woods
};

/** How a kind of tree lives through the years and the seasons (see OceanCalendar). */
UENUM(BlueprintType)
enum class EProcTreeLife : uint8
{
	None,      // not a tree (or one that is left as it is)
	Deciduous, // ages, grows and dies; loses its leaves in winter (the leaves are the material's business)
	Conifer,   // evergreen; drops pinecones once it is old enough, and seedlings come up from them
	Fruit,     // like a deciduous tree, and blossoms and bears fruit that falls under it
	Evergreen, // a broad-leaved tree that keeps its leaves all year (olives, the rainforest's canopy trees): ages and grows
};

/** Something a tree puts on the ground round it, placed from that tree type's own trees (Parent names the type). */
UENUM(BlueprintType)
enum class EProcFoliageChild : uint8
{
	None,
	Cones,       // pinecones lying under the conifers (more every year as they get older)
	Saplings,    // young conifers come up from the cones, growing year by year (the parent's own meshes)
	FallenFruit, // fruit lying under the fruit trees (the material shows it in its season)
};

/** One kind of plant, tree or rock that the world scatters over the terrain around the viewer. */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FProcFoliageType
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Foliage")
	FString Name;

	/**
	 * A plant of the species table (ProcPlantSpecies.h): its key. Where it grows, how thick and in which layer of the
	 * woods, and how it grows and ages, come from there (ProcPlantPlacement.h), not from the rules below.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Species")
	FString Species;

	/**
	 * A species' models, loaded only while it grows near the player (OceanPlantLoader.h): Meshes and BareMeshes are
	 * filled from these at runtime, and emptied again before the level is saved.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Species")
	TArray<TSoftObjectPtr<UStaticMesh>> SoftMeshes;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Species")
	TArray<TSoftObjectPtr<UStaticMesh>> SoftBareMeshes;

	/** Look-alike variants; each instance is one of them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Foliage")
	TArray<TObjectPtr<UStaticMesh>> Meshes;

	/** Trees: how they age through the years (None for everything else). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Seasons")
	EProcTreeLife TreeLife = EProcTreeLife::None;

	/** Placed round the trees of another type (named in Parent), not by the rules below. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Seasons")
	EProcFoliageChild Child = EProcFoliageChild::None;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Seasons")
	FString Parent;

	/**
	 * Trees that lose their leaves: each of Meshes again without its leaves (none where a variant keeps them, as the
	 * cypresses among the poplars). Drawn in winter, and far off whenever the leaves are less than half out.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Seasons")
	TArray<TObjectPtr<UStaticMesh>> BareMeshes;

	/** Use only this many of the variants in any one streaming cell (stands of similar trees); 0 = all. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Foliage", meta = (ClampMin = "0"))
	int32 VariantsPerCell = 0;

	/**
	 * The meshes come in four equal groups, lush, dry, alpine and clover grass, and each instance takes one from the
	 * group of the grass texture on the ground under it (so the grass matches the ground it grows on).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Foliage")
	bool bMatchGrassTexture = false;

	/** Where it grows: density multiplier per biome (all zero = everywhere). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules")
	FProcBiomeDensity Biomes;

	/** Only where the biomes it grows in make up at least this much of the place (0..1), e.g. deep in the woods. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	float MinBiomeWeight = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules")
	EProcGroundRule Ground = EProcGroundRule::Any;

	/**
	 * The climate it grows in: the mean yearly temperature (C) at the ground where it stands (FProcWorldGenerator::
	 * MeanTempC), with a soft edge of a degree or two. (bNorthOnly is no longer used: every tree grows where it really
	 * does, from the species table.)
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules")
	float MinTempC = -100.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules")
	float MaxTempC = 100.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules")
	bool bNorthOnly = false;
	/** Grass dryness window (0 lush .. 1 dry). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	float DryMin = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	float DryMax = 1.f;

	/** Keep out of quicksand pits. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules")
	bool bAvoidQuicksand = true;

	/** Average instances per 100 square metres where the rules allow it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Foliage", meta = (ClampMin = "0"))
	float DensityPer100m2 = 1.f;

	/** Instances exist only this far from the viewer (metres). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Foliage", meta = (ClampMin = "20"))
	float ViewDistanceM = 300.f;

	/** Size of the square streaming cells (metres). Bigger cells = fewer components. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Foliage", meta = (ClampMin = "8"))
	float CellSizeM = 64.f;

	/** Ground height range (metres, sea level = 0, negative = under water). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules")
	float MinHeightM = 1.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules")
	float MaxHeightM = 1000.f;

	/** Steepest ground it grows on, in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules", meta = (ClampMin = "0", ClampMax = "90"))
	float MaxSlopeDeg = 30.f;

	/** Tree cover window (0..1). Trees want woods, meadow flowers want open ground. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	float ForestMin = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	float ForestMax = 1.f;

	/** Patchiness: noise size in metres (0 = even cover) and how much of the area the patches cover (0..1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules", meta = (ClampMin = "0"))
	float PatchSizeM = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rules", meta = (ClampMin = "0", ClampMax = "1"))
	float PatchCoverage = 0.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	float ScaleMin = 0.8f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	float ScaleMax = 1.2f;

	/** Each instance's width varies this much (0..0.5) on top of its size, so no two look the same. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement", meta = (ClampMin = "0", ClampMax = "0.5"))
	float WidthVariation = 0.f;

	/** 0 = always upright, 1 = follows the slope. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement", meta = (ClampMin = "0", ClampMax = "1"))
	float AlignToSlope = 0.f;

	/** Random lean in degrees. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement", meta = (ClampMin = "0", ClampMax = "90"))
	float RandomTiltDeg = 3.f;

	/** How far it is pushed into the ground (metres). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Placement")
	float SinkM = 0.1f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rendering")
	bool bCollision = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Rendering")
	bool bCastShadow = true;
};

/** How much of the world is built right now (for the F12 debug screen). */
struct FOceanWorldStats
{
	int32 TerrainChunks = 0;
	int32 NaniteChunks = 0;
	int32 PlantGroups = 0;
	int32 Plants = 0;
	int32 Building = 0;
};

/**
 * A complete procedural ocean world: put one in an empty level and press Play.
 *
 * - Terrain: a 100 km square (configurable) of islands in a 90 percent ocean, built at runtime in a quadtree of
 *   procedural mesh chunks around the camera (fine near you, coarse far away; collision near you). It also builds
 *   around the editor camera so you can fly around it without playing.
 * - Ocean: a water surface, a swimmable water volume, and an underwater look when the camera is below sea level.
 * - Underwater caves: rock formations with tunnels and a chamber on the sandy sea floor, lit by glowing plants.
 * - Vegetation: trees, palms, bushes, grass and flowers on land; kelp, sea grass, coral and rocks under water.
 *
 * Everything comes from FProcWorldSettings::Seed, so the same seed always gives the same world.
 */
UCLASS(hidecategories = (Input, Replication, Collision, HLOD, Physics, Networking, LevelInstance, Cooking, DataLayers, WorldPartition))
class INTROUNREALPROJECT_API AProceduralOceanWorld : public AActor
{
	GENERATED_BODY()

public:
	AProceduralOceanWorld();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ocean World", meta = (ShowOnlyInnerProperties))
	FProcWorldSettings World;

	/** Build the world around the editor camera too (not only while playing). */
	UPROPERTY(EditAnywhere, Category = "Ocean World")
	bool bGenerateInEditor = true;

	/**
	 * The main menu level's backdrop: no land and no player, only the sea, the sky and a ship or two under a slow camera,
	 * with the menu over them (OceanMainMenu.cpp). Starting or loading a voyage opens the ocean world level.
	 */
	UPROPERTY(EditAnywhere, Category = "Ocean World")
	bool bMainMenu = false;

	// --- Terrain ---

	UPROPERTY(EditAnywhere, Category = "Ocean World|Terrain")
	TObjectPtr<UMaterialInterface> TerrainMaterial;

	/** Grid quads along each side of a terrain chunk. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Terrain", meta = (ClampMin = "8", ClampMax = "128"))
	int32 ChunkResolution = 64;

	/** Grid quads along each side of the two finest levels of chunks (right around the camera) when they are Nanite. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Terrain", meta = (ClampMin = "8", ClampMax = "256"))
	int32 NearChunkResolution = 128;

	/** Build the terrain as Nanite geometry (where the engine can: playing from the editor and in the editor). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Terrain")
	bool bNaniteTerrain = true;

	/**
	 * How many of the finest chunk levels around the camera become Nanite (2 = the finely detailed chunks nearest the camera). Each chunk
	 * first appears as an ordinary mesh and is swapped for its Nanite version once that is built in the background.
	 */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Terrain", meta = (ClampMin = "1", ClampMax = "16"))
	int32 NaniteTerrainLevels = 2;

	/** Size of the most detailed chunks (metres). Detail = this / ChunkResolution. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Terrain", meta = (ClampMin = "20"))
	float FinestChunkSizeM = 100.f;

	/** Chunks split into four when the camera is closer than this many chunk widths. Higher = more detail further out. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Terrain", meta = (ClampMin = "1.0", ClampMax = "6.0"))
	float DetailDistanceFactor = 2.4f;

	/** Most chunk meshes handed to the renderer per frame (the rest wait a frame). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Terrain", meta = (ClampMin = "1"))
	int32 MaxChunkUploadsPerFrame = 8;

	/** In an endless world, the land is built this far round the player (m); further out there is only the sea. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Terrain", meta = (ClampMin = "1000"))
	float GenerationRadiusM = 10000.f;

	// --- Ocean ---

	UPROPERTY(EditAnywhere, Category = "Ocean World|Ocean")
	TObjectPtr<UMaterialInterface> WaterMaterial;

	/** The sea surface as seen from under water (the water material itself is one-sided). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Ocean")
	TObjectPtr<UMaterialInterface> WaterUndersideMaterial;

	/** Post-process material applied while the camera is under water. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Ocean")
	TObjectPtr<UMaterialInterface> UnderwaterMaterial;

	/** The night sky's stars (see the SkyCycle component, which runs day and night). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Sky")
	TObjectPtr<UMaterialInterface> StarMaterial;

	/** Spawn a swimmable water volume under the sea surface when play starts (if the level has none). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Ocean")
	bool bCreateSwimVolume = true;

	// --- Caves ---

	UPROPERTY(EditAnywhere, Category = "Ocean World|Caves")
	TObjectPtr<UMaterialInterface> CaveMaterial;

	/** Shipwreck meshes lying on the sea floor. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Ocean")
	TArray<TObjectPtr<UStaticMesh>> WreckMeshes;

	UPROPERTY(EditAnywhere, Category = "Ocean World|Ocean", meta = (ClampMin = "100"))
	float WreckViewDistanceM = 1500.f;

	/** Ships out on the sea round the player: at anchor off the coasts (always the same ones in the same places) and under sail. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Ships", meta = (ClampMin = "500"))
	float ShipViewDistanceM = 3000.f;

	/** How many ships are under sail round the player at once (0: none). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Ships", meta = (ClampMin = "0"))
	int32 MaxSailingShips = 4;

	/** The share of 2.5 km squares of coastal water with a ship at anchor in them. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Ships", meta = (ClampMin = "0", ClampMax = "1"))
	float AnchoredShipChance = 0.4f;

	/** Glowing plants that light up the inside of the caves. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Caves")
	TObjectPtr<UStaticMesh> CaveGlowPlant;

	UPROPERTY(EditAnywhere, Category = "Ocean World|Caves", meta = (ClampMin = "100"))
	float CaveViewDistanceM = 1600.f;

	// --- Vegetation ---

	UPROPERTY(EditAnywhere, Category = "Ocean World|Vegetation")
	TArray<FProcFoliageType> Foliage;

	/** Multiplies every foliage density (lower it on slower machines). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Vegetation", meta = (ClampMin = "0", ClampMax = "4"))
	float FoliageDensityScale = 1.f;

	/**
	 * No two trees (of any kind) stand closer than this (m): every tree row places its trees on one shared set of spots
	 * this far apart (see ProcForest.h).
	 */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Vegetation", meta = (ClampMin = "1.5", ClampMax = "20"))
	float MinTreeSpacingM = 3.5f;

	/** Deep in the woods, this share of those spots has a tree (1 = every one). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Vegetation", meta = (ClampMin = "0", ClampMax = "1"))
	float ForestFill = 0.92f;

	// --- Editor preview (flying around the level without playing) ---

	/** In the editor (not playing), plants are shown only this share of their normal distance... */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Editor Preview", meta = (ClampMin = "0.1", ClampMax = "1"))
	float EditorFoliageDistanceScale = 0.6f;

	/** ...and this share of their normal density, so the editor stays smooth. Playing always shows everything. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Editor Preview", meta = (ClampMin = "0.1", ClampMax = "1"))
	float EditorFoliageDensityScale = 0.6f;

	/** Most milliseconds per frame spent handing finished terrain and plants to the renderer (the rest waits a frame). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Editor Preview", meta = (ClampMin = "0.5", ClampMax = "50"))
	float StreamingBudgetMs = 4.f;

	// --- Player ---

	/** When play starts, move the player to a sandy beach on a big island (chosen from the seed). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Player")
	bool bMovePlayerToSpawnBeach = true;

	/** Give the player swim/dive controls (and F to toggle flying). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Player")
	bool bAddExplorerControls = true;

	/** What the player character looks like in this world (it must use the mannequin skeleton). Empty: keep its own mesh. */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Player")
	TSoftObjectPtr<class USkeletalMesh> PlayerMesh = TSoftObjectPtr<class USkeletalMesh>(FSoftObjectPath(TEXT("/Game/OceanWorld/Characters/SKM_OW_PirateBlender.SKM_OW_PirateBlender")));

	/** How hard the wind blows the player's coat (1 = as hard as the weather's wind). */
	UPROPERTY(EditAnywhere, Category = "Ocean World|Player", meta = (ClampMin = "0"))
	float CoatWindStrength = 1.f;

	/** Rebuild everything (after changing settings). */
	UFUNCTION(CallInEditor, BlueprintCallable, Category = "Ocean World")
	void RegenerateWorld();

	/** Terrain height (cm) at a world location, for gameplay code. */
	UFUNCTION(BlueprintCallable, Category = "Ocean World")
	float GetTerrainHeight(FVector WorldLocation) const;

	/** Reload the level as a new world built from Seed (starts on the spawn beach). */
	UFUNCTION(BlueprintCallable, Category = "Ocean World")
	void RestartWorld(int32 Seed);

	/** Reload the level as the world built from Seed; bContinue puts the player back where they last were in it. */
	UFUNCTION(BlueprintCallable, Category = "Ocean World")
	void PlayWorld(int32 Seed, bool bContinue);

	/** Open the game menu on its Games screen (New Game / Play Another Game / Esc). */
	UFUNCTION(BlueprintCallable, Category = "Ocean World")
	void OpenMenu(bool bPauseGame = true);

	/** Show or hide the F12 debug screen (frames per second, coordinates, waypoints, computer). */
	UFUNCTION(BlueprintCallable, Category = "Ocean World")
	void ToggleDebugOverlay();

	/** Save a waypoint (cm, world space) under Name (empty = "Spot N"); kept with this world's save. */
	UFUNCTION(BlueprintCallable, Category = "Ocean World")
	void AddWaypoint(FVector Location, const FString& Name);

	/** Move the player to the next saved waypoint (F7). */
	UFUNCTION(BlueprintCallable, Category = "Ocean World")
	bool TravelToNextWaypoint();

	/** Move the player to a place (cm). bToGround: stand on the ground (or the sea) there, whatever Z says. */
	UFUNCTION(BlueprintCallable, Category = "Ocean World")
	void TeleportPlayer(FVector Location, bool bToGround);

	/**
	 * Remember this world, where the player is and their waypoints (the Ship's Log). bInBackground: the file is written
	 * on a worker thread (autosaves, the menu opening); leaving the game writes it at once.
	 */
	void SaveProgress(bool bInBackground = false);

	/**
	 * A message for the player on a strip of parchment at the top of the screen, for Seconds. One with the same Key (not
	 * -1) replaces the last, so a message sent every frame stays up and updates.
	 */
	void ShowMessage(const FString& Text, EOceanMessage Kind, float Seconds = 4.f, int32 Key = -1);

	// --- New worlds, admin and commands ---

	/**
	 * Starts a new world from the new-game screen: SizeKm across (0 = endless), with commands allowed (Admin) or not,
	 * starting in that season, under that name (empty: "Ocean world <seed>"). bCrew: a crew's voyage (only marked for
	 * now: there is no multiplayer yet).
	 */
	void StartNewWorld(int32 Seed, float SizeKm, bool bAdmin, int32 StartSeason, const FString& Name = FString(), bool bCrew = false);
	/** This world's name, as it was given on the new-game screen ("Ocean world <seed>" if it was given none). */
	FString GetWorldName() const;
	/** The menu's Game and Player settings, applied now (bSave: and kept for next time, in every world). */
	void ApplySettings(const FOceanSettings& InSettings, bool bSave);
	const FOceanSettings& GetGameSettings() const { return GameSettings; }
	/** Renames the player (their admin rights in this world go with the name), kept in the save. */
	void SetPlayerName(const FString& NewName);
	/** The small map in the corner is on (a Player setting). */
	bool IsMinimapOn() const { return GameSettings.bMinimap; }
	/** Runs a command typed in the "/" box (with or without its slash); what it says back goes in OutLines. */
	void RunCommand(const FString& Line, TArray<FString>& OutLines);
	/** Commands are on in this world and the player is one of its admins. */
	bool IsAdmin() const;
	bool IsAdminWorld() const { return bAdminWorld; }
	/** Turns commands (and teleporting from the chart) on or off in this world, with the player as its admin (Captain's Orders). */
	void SetAdminWorld(bool bOn);
	const FString& GetPlayerName() const { return PlayerName; }

	/** Where the player is and which way they look. */
	bool GetPlayerPosition(FVector& OutLocation, FRotator& OutView) const;
	const TArray<FOceanWaypoint>& GetWaypoints() const { return Waypoints; }
	FOceanWorldStats GetWorldStats() const;
	const class UOceanWorldMenu* GetMenu() const { return Menu; }

	/** How the player's pirate looks (the menu's Character page). bSave keeps it for next time (and every world). */
	const FPirateLook& GetPlayerLook() const { return PlayerLook; }
	void SetPlayerLook(const FPirateLook& Look, bool bSave);
	/** The Character page's camera: it swings round in front of the player, framed to the left of the page. */
	void BeginCharacterView();
	void EndCharacterView();
	/** Walks the Character page's camera round the player (degrees); 0 just eases it on to where it is going. */
	void TurnCharacterView(float DeltaYaw);
	/** What the Pirate page's camera frames: 0 all of the pirate, 1 the head and shoulders, 2 the coat. It eases there
	 *  (as TurnCharacterView(0) is called each frame). */
	void FocusCharacterView(int32 Part);
	bool IsCharacterViewOn() const { return bCharacterView; }
	bool IsDebugOverlayShown() const;
	/** Day and night (the time, how light it is). */
	const class UOceanSkyCycle* GetSkyCycle() const { return SkyCycle; }
	/** Wind and weather. */
	const class UOceanWeather* GetWeather() const { return Weather; }
	/** The buried treasure: what has been dug up, and the gold. */
	const class UOceanTreasureHunt* GetTreasureHunt() const { return TreasureHunt; }
	/** The ship the player has taken the helm of (sailed by the player: see OceanSailing.cpp), if any. */
	class AOceanShip* GetPlayerShip() const { return PlayerShip.Get(); }
	/** The screenshot tour is flying the camera (the map stays hidden, but at the stops that show it). */
	bool IsTourRunning() const { return bTourActive; }
	bool HidesMapForTour() const { return bTourActive && !bTourMap; }
	/** The map: the small one in the corner, or the big one (M). */
	void ToggleMap();
	bool IsBigMapShown() const;

	/**
	 * The settlement the player is in (within its reach), if any: for the map's line of text and the welcome. See
	 * OceanSettlements.h.
	 */
	bool GetSettlementHere(struct FOceanSettlement& Out) const;

	/**
	 * How far the land, plants, caves and wrecks are drawn (m, MinRenderDistanceM..MaxRenderDistanceM); the sea and the
	 * sky always reach the horizon, and a short distance thickens the haze so the land fades out instead of ending.
	 * Kept in the save (the Settings screen of the menu changes it).
	 */
	void SetRenderDistance(float Meters, bool bSave);
	float GetRenderDistance() const { return RenderDistanceM; }
	static constexpr float MinRenderDistanceM = 100.f;
	static constexpr float MaxRenderDistanceM = 12000.f;

#if WITH_EDITOR
	/**
	 * Playing in the editor: Esc reached Slate while the keyboard is in this game (its viewport, the menu or the play
	 * window around them). Opens or steps through the menu and returns true so the editor does not stop playing.
	 */
	bool HandleSlateEscape(bool bRepeat);
#endif

	/** The beach the player starts on. */
	UFUNCTION(BlueprintCallable, Category = "Ocean World")
	FVector GetSpawnLocation(float& OutYaw) const;

	const FProcWorldGenerator* GetGenerator() const { return Generator.Get(); }
	/** The same, to keep it alive while a background job (the map's drawing) reads it. */
	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> GetGeneratorShared() const { return Generator; }

	virtual void OnConstruction(const FTransform& Transform) override;
	/** (The species' models the plant loader filled in are not saved with the level: see OceanPlantLoader.h.) */
	virtual void Serialize(FArchive& Ar) override;
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual bool ShouldTickIfViewportsOnly() const override;
	virtual void Destroyed() override;
#if WITH_EDITOR
	virtual void PostEditChangeProperty(FPropertyChangedEvent& Event) override;
#endif

protected:
	UPROPERTY(VisibleAnywhere, Category = "Ocean World")
	TObjectPtr<USceneComponent> Root;

	UPROPERTY(VisibleAnywhere, Category = "Ocean World")
	TObjectPtr<UStaticMeshComponent> WaterSurface;

	UPROPERTY(VisibleAnywhere, Category = "Ocean World")
	TObjectPtr<UStaticMeshComponent> WaterUnderside;

	UPROPERTY(VisibleAnywhere, Category = "Ocean World")
	TObjectPtr<UPostProcessComponent> UnderwaterPostProcess;

	/** Day and night: a whole day in two hours of play. */
	UPROPERTY(VisibleAnywhere, Category = "Ocean World")
	TObjectPtr<class UOceanSkyCycle> SkyCycle;

	/** Wind and weather: clouds, rain, snow, fog, storms, and the wind in the trees and on the sea. */
	UPROPERTY(VisibleAnywhere, Category = "Ocean World")
	TObjectPtr<class UOceanWeather> Weather;

	/** The wind cloth feels (the pirate's coat): the weather's wind where the player is, with a quick flutter on top. */
	UPROPERTY(VisibleAnywhere, Category = "Ocean World")
	TObjectPtr<class UWindDirectionalSourceComponent> CoatWind;

	/** Buried treasure on the islands near the equator: the X marks, digging (E), and what has been found. */
	UPROPERTY(VisibleAnywhere, Category = "Ocean World")
	TObjectPtr<class UOceanTreasureHunt> TreasureHunt;

private:
	/** Ships put out on the water by /ships, to look at (they are not in the game yet). */
	TArray<TWeakObjectPtr<class AOceanShip>> ShowShips;

	// --- ships at sea (not saved: they come and go round the player) ---
	/** Where a ship lies at anchor (worked out once per 2.5 km square). */
	struct FShipAnchorage
	{
		bool bShip = false;
		FVector Location = FVector::ZeroVector;
		float Yaw = 0.f;
		uint8 Type = 0;
	};
	struct FSailingShip
	{
		TWeakObjectPtr<class AOceanShip> Ship;
		FVector Location = FVector::ZeroVector;
		double Yaw = 0.0;       // heading (degrees)
		double WantYaw = 0.0;   // the heading she is coming round to
		double Speed = 0.0;     // cm/s
		double NextLook = 0.0;  // when she next looks ahead for land (game seconds)
		double NextWander = 0.0;
	};
	void UpdateShips(const FVector& View, float DeltaSeconds);
	const FShipAnchorage& GetAnchorage(const FIntPoint& Cell);
	/** Deep enough all along her hull for this kind of ship to lie (or sail) here, heading this way. */
	bool ShipFits(const FVector& At, double Yaw, uint8 Type, double ExtraDepthCm) const;
	/** Puts her here, riding the waves under her (when bWaves), leaning over by Heel degrees. */
	void FloatShip(class AOceanShip* Ship, const FVector& At, double Yaw, double Heel, bool bWaves) const;
	void DestroySeaShips();
	/** The ship whose side the player is in the water by (or, bAnyDistance, the nearest one), or null. */
	class AOceanShip* FindShipToBoard(const FVector& Feet, bool bAnyDistance) const;
	/** Puts the player on her deck; false if there was no clear spot. */
	bool BoardShip(class AOceanShip* Ship);
	/** In the water by a ship: a hint, and E climbs aboard. True if E was used for that. */
	bool UpdateBoarding(APlayerController* PC);

	// --- the player's own ship, at the helm (OceanSailing.cpp), and the wrecks (OceanWrecks.cpp) ---
	/** On a ship's deck by her wheel (E takes the helm), or at it: steering, sail, anchor, alongside. True if E was used. */
	bool UpdateHelm(APlayerController* PC);
	/** The player's ship: kept off the bottom and out of the land and piers, let go far astern; the ships' windows lit at night. */
	void UpdatePlayerShip(const FVector& View, float DeltaSeconds);
	void TakeHelm(class AOceanShip* Ship, class ACharacter* Char);
	void LeaveHelm(class ACharacter* Char);
	/** The player's ship lies here (so no other ship is put out on top of her). */
	bool IsShipSpotTaken(const FVector& At) const;
	/** A pier or a ship at anchor near enough to lie alongside: where to lie and which way. */
	bool FindAlongside(const class AOceanShip* Ship, FVector& OutAt, double& OutYaw, FString& OutWhat) const;
	/** Leaves the helm and lets her go (the world is made again). */
	void ForgetPlayerShip();
	TWeakObjectPtr<class AOceanShip> PlayerShip;
	/** Ships the player has sailed and left: they lie at anchor until they are far astern. */
	TArray<TWeakObjectPtr<class AOceanShip>> LeftShips;
	bool bAtHelm = false;
	float HelmArmWas = -1.f;
	/** The ship the player is aboard (on her deck, at her helm, or in the air over her: then carried along), and where she was at the last tick. */
	void UpdateAboard();
	TWeakObjectPtr<class AOceanShip> AboardShip;
	FTransform AboardWas;
	/** The new wrecks (OceanWrecks.cpp); false when their meshes are missing (the old ones are put out instead). */
	bool UpdateShipwrecks(const FVector& View);
	TMap<FIntPoint, TWeakObjectPtr<class UStaticMeshComponent>> ShipwreckParts;
	FVector LastShipwreckView = FVector(1e30);
	/** The wreck meshes, one for each kind (loaded by path, held while the world lives); empty when they were missing. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<class UStaticMesh>> ShipwreckMeshes;
	bool bShipwrecksLooked = false;
	/** The ships' tour stops (-OceanWorldTourOnly=N): ships in a calm sea and in a storm, the view from the helm, wrecks. */
	void BuildShipTourStops(const FVector& Spawn, const FVector& Fwd);
	/** Sets up a ship stop (puts out its ships, takes the helm); true if it chose the view itself. */
	bool StartShipTourStop(class APlayerController* PC, const FString& StopName);
	/** -OceanWorldSailTest: boards, steers and sails with the real keys, and logs what it measured (OceanSailTest.cpp). */
	void UpdateSailTest();
	TArray<TWeakObjectPtr<class AOceanShip>> TourShips;
	/** The open water the ship stops are at, and which way the row of ships is seen. */
	FVector TourSeaAt = FVector::ZeroVector;
	float TourSeaYaw = 0.f;

	// --- sand and snow kicked up underfoot ---
	/** Grains of sand or snow flicked up behind the player's feet as they walk (and a spray when they land). */
	void UpdateFootKick(float DeltaSeconds);
	struct FKickGrain
	{
		FVector P = FVector::ZeroVector;
		FVector V = FVector::ZeroVector;
		float Age = 0.f, Life = 1.f, Size = 1.f;
		float FloorZ = 0.f;
	};
	TArray<FKickGrain> KickGrains[2]; // sand, snow
	UPROPERTY(Transient)
	TObjectPtr<class UInstancedStaticMeshComponent> KickMesh[2];
	double KickSampleTime = 0.0;
	float KickSand = 0.f, KickSnow = 0.f;
	float KickStride = 0.f;
	int32 KickFoot = 0;
	bool bKickWasFalling = false;
	TMap<FIntPoint, FShipAnchorage> Anchorages;
	TMap<FIntPoint, TWeakObjectPtr<class AOceanShip>> AnchoredShips;
	TArray<FSailingShip> SailingShips;
	FVector LastShipView = FVector(1e30);
	double NextSailSpawn = 0.0;
	bool bShipsStarted = false;
	int32 SailSpawns = 0;
	uint32 ShipSeed = 0;

	// --- shared ---
	void EnsureGenerator();
	void ResetWorld();
	bool GetViewLocation(FVector& Out) const;
	void DestroyGeneratedComponents();

	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> Generator;
	FProcWorldSettings GeneratorSettings;
	uint32 GenerationId = 1;

	// --- terrain quadtree ---
	struct FChunk
	{
		/** The procedural mesh: drawn, or (under a Nanite chunk) kept only for collision. */
		TObjectPtr<UProceduralMeshComponent> Mesh = nullptr;
		/** The same chunk as a Nanite mesh, when it could be built. */
		TObjectPtr<UStaticMeshComponent> NaniteComp = nullptr;
		bool bBuilt = false;
		bool bHasCollision = false;
		/** Which build of this chunk the meshes are (a Nanite version only replaces the build it was made from). */
		uint32 Serial = 0;
		/** How its edges were stitched to coarser neighbours; rebuilt when the neighbours change. */
		uint64 EdgeSignature = 0;
	};
	/** For each side, how much coarser the neighbouring chunk in the current selection is (see BuildTerrainChunk). */
	uint64 ComputeEdgeSignature(uint64 Key) const;
	struct FPendingNanite
	{
		UE::Tasks::TTask<TSharedPtr<FProcNaniteChunk>> Task;
		uint32 Serial = 0;
	};
	/** Swaps finished Nanite builds in and starts new ones for the nearest chunks that still lack one. */
	void UpdateNaniteUpgrades(const FVector& View);
	bool IsNaniteLevel(int32 Level) const;
	TMap<uint64, FPendingNanite> PendingNanite;
	uint32 NextChunkSerial = 1;
	void UpdateTerrain(const FVector& View, bool bSynchronous);
	void SelectNodes(int32 Level, int32 X, int32 Y, const FVector& View, double ViewAboveGround, TArray<uint64>& Out) const;
	void ApplyChunk(uint64 Key, FProcTerrainChunkData& Data, bool bAsyncCollision);
	UProceduralMeshComponent* AcquireMeshComponent();
	void ReleaseMeshComponent(UProceduralMeshComponent* Comp);
	UStaticMeshComponent* AcquireNaniteComponent();
	void ReleaseNaniteComponent(UStaticMeshComponent* Comp);
	void ReleaseChunk(FChunk& Chunk);
	static bool IsChunkVisible(const FChunk& Chunk);
	static void SetChunkVisible(FChunk& Chunk, bool bVisible);
	bool UseNaniteTerrain() const;
	int32 ChunkResolutionFor(int32 Level) const;
	int32 GetMaxLevel() const;
	bool ShouldHaveCollision(int32 Level) const;

	TMap<uint64, FChunk> Chunks;
	TSet<uint64> Desired;
	TMap<uint64, UE::Tasks::TTask<TSharedPtr<FProcTerrainChunkData>>> PendingChunks;
	TArray<TSharedPtr<FProcTerrainChunkData>> ReadyChunks;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> MeshPool;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UProceduralMeshComponent>> LiveMeshes;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> NanitePool;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> LiveNanite;

	// --- caves ---
	struct FCave
	{
		TObjectPtr<UProceduralMeshComponent> Mesh = nullptr;
		TObjectPtr<UHierarchicalInstancedStaticMeshComponent> Glow = nullptr;
	};
	void UpdateCaves(const FVector& View);
	TMap<FIntPoint, FCave> Caves;
	TMap<FIntPoint, UE::Tasks::TTask<TSharedPtr<FProcCaveBuildResult>>> PendingCaves;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UActorComponent>> CaveComponents;

	// --- wrecks ---
	void UpdateWrecks(const FVector& View);
	TMap<FIntPoint, TObjectPtr<UStaticMeshComponent>> Wrecks;
	FVector LastWreckView = FVector(1e30);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UActorComponent>> WreckComponents;

	// --- foliage ---
	struct FFoliageCellKey
	{
		int32 Type = 0;
		FIntPoint Cell;
		bool operator==(const FFoliageCellKey& O) const { return Type == O.Type && Cell == O.Cell; }
		friend uint32 GetTypeHash(const FFoliageCellKey& K) { return HashCombine(uint32(K.Type) * 2654435761u, HashCombine(uint32(K.Cell.X), uint32(K.Cell.Y) * 40503u)); }
	};
	void UpdateFoliage(const FVector& View);
	class UInstancedStaticMeshComponent* AcquireFoliageComponent(int32 Type, int32 Variant);
	/** Draws the player's camera in under the crowns of the trees around them, where it would end up in the leaves. */
	void KeepCameraOutOfCrowns(float DeltaSeconds);
	struct FCrown { FVector Center; FVector Radii; };
	TArray<FCrown> NearCrowns;
	FVector NearCrownsAt = FVector(1e30);
	double NearCrownsTime = 0.0;
	float CrownArmSet = -1.f;  // the camera arm's length as we last set it
	float CrownArmFull = 0.f;  // and as it is when there is nothing in the way
	/**
	 * Hides the player's pirate from their own camera while the camera is inside him or right up against him (its arm
	 * pulled in by a wall, a tree, or the ground when they look up), where it would show his insides. His shadow stays.
	 */
	void HidePlayerFromInsideCamera();
	bool bPlayerHiddenFromCamera = false;
	/** True for the trees, whose roots are laid along the slope of the ground (two custom floats per instance, see M_OW_Vegetation). */
	bool HasRoots(const FProcFoliageType& Type) const;
	/**
	 * How far away a foliage type's plants still move (world position offset). Trees stop at 90 m for speed; leaves
	 * coming or going are drawn in to their stalks by it, so trees near the player keep it further while they do (see
	 * ApplyTreeLook).
	 */
	int32 FoliageMotionDistance(const FProcFoliageType& Type) const;
	/**
	 * How much of a tree type is out (leaves, and a fruit tree's blossom and fruit): 1 all of it, 0 bare. Trees near the
	 * player show it leaf by leaf; further off they are drawn bare below a half (BareMeshes), whole above.
	 */
	float TreeLeafState(const FProcFoliageType& Type) const;
	/** Gives one cell's component of a tree type the model (leafy or bare) and the motion its distance from View needs. */
	void ApplyTreeLook(int32 TypeIndex, const FVector2D& CellCenter, const FVector& View, class UInstancedStaticMeshComponent* C) const;
	/** Which band the leaves are in (all out / changing, more or less than half / bare): a change looks at every tree again. */
	int32 LeafBand = -1;
	/** Per cell, one component per variant that has instances there (owned through FoliageComponents). */
	TMap<FFoliageCellKey, TArray<class UInstancedStaticMeshComponent*>> FoliageCells;
	/** Cells built for an earlier season: they stay up until the new ones are ready (see RefreshSeasonalFoliage). */
	TSet<FFoliageCellKey> StaleFoliageCells;
	TMap<FFoliageCellKey, UE::Tasks::TTask<TSharedPtr<FProcFoliageCell>>> PendingFoliage;
	/** Spare components per (type << 16 | variant). */
	TMap<uint32, TArray<class UInstancedStaticMeshComponent*>> FoliagePool;
	/** The woods' shared tree spots (see ProcForest.h), for this generator. */
	TSharedPtr<class FProcForest, ESPMode::ThreadSafe> ForestSpots;
	const FProcWorldGenerator* ForestSpotsFor = nullptr;
	/** Loads the models of the species that grow near the view (OceanPlantLoader.h). */
	TSharedPtr<class FOceanPlantLoader> PlantLoader;
	/** Drops a species row's cells and spare components and lets go of its models (it is reloaded when wanted again). */
	void ForgetPlantRow(int32 TypeIndex);
	/** Every tree near the player with a trunk of its own (OceanNearTrunks.h); told when the plants' cells change. */
	TSharedPtr<class FOceanNearTrunks> NearTrunks;
	bool bNearTreesChanged = true;
	void UpdatePlantRows(const FVector& View);
	void UpdateNearTrunks(const FVector& View);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UActorComponent>> FoliageComponents;

	// --- far trees ---
	/** Stand-ins for the woods past where the trees are drawn, out to the render distance (see ProcFarTrees.h). */
	TSharedPtr<class FOceanFarTrees> FarTrees;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UActorComponent>> FarTreeComponents;

	// --- rivers and lakes ---
	/** The water of the rivers and lakes round the view (see ProcRiverWater.h; where they run: ProcLandTiles.h). */
	TSharedPtr<class FProcRiverWater> RiverWater;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UActorComponent>> RiverWaterComponents;

	// --- sea plants and corals ---
	/** Seagrass, kelp, wracks, mangroves, sargassum and coral reefs round the view (see OceanSeaPlants.h). */
	TSharedPtr<class FOceanSeaPlants> SeaPlants;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UActorComponent>> SeaPlantComponents;

	// --- settlements (OceanSettlements.h) ---
	/** The hamlets, villages, towns and cities round the view: their buildings near, blocks far off (OceanSettlementStream.h). */
	TSharedPtr<class FOceanSettlementStream> Settlements;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UActorComponent>> SettlementComponents;
	void UpdateSettlements(const FVector& View);
	/** Welcomes the player to a settlement, and brings its people out (game worlds only). */
	void UpdateTownLife(float DeltaSeconds);
	void ClearTownsfolk();
	TArray<TWeakObjectPtr<class AOceanTownsfolk>> Townsfolk;
	uint64 TownsfolkFor = 0;
	uint64 WelcomedTo = 0;
	uint64 HereId = 0;
	double NextTownCheck = 0.0;
	/** /town [go] [hamlet|village|town|city] */
	void RunTownCommand(const TArray<FString>& Words, TArray<FString>& Out);

	/**
	 * The settlements' boats and ships (their layouts' berths): put out when the player comes within reach of the place,
	 * floated on the tide and the waves (settling on the sand at low water where it is shallow), taken in again behind.
	 */
	struct FMooredShip
	{
		TWeakObjectPtr<class AOceanShip> Ship;
		uint64 Town = 0;
		FVector2D Pos = FVector2D::ZeroVector;
		double Yaw = 0.0;
		double FloorCm = -1000.0;
		uint8 Type = 0;
		bool bAnchored = false;
	};
	TArray<FMooredShip> MooredShips;
	/** Which settlements' boats are out (or being put out: the next berth to fill). */
	TMap<uint64, int32> MooredTowns;
	void UpdateMooredShips(const FVector& View);
	void DestroyMooredShips();
	/** A moored ship the player, on a pier or a quay beside her, can climb aboard. */
	class AOceanShip* FindMooredShipFromPier(const FVector& Feet) const;
	/** Floats a settlement's boat at her berth: on the tide and (near the view) the waves, or sitting on the sea floor. */
	void FloatMoored(const FMooredShip& M, bool bWaves) const;
	/** Where a new voyage starts: the square of the village on the start's island (false if the world has none). */
	bool FindStartSettlement(FVector& OutAt, float& OutYaw) const;

	/**
	 * After a teleport onto the ground the player is held where they were put until the ground's collision under them is
	 * there (after a long one it comes a moment later, and they used to drop into the ground and stick there).
	 */
	void UpdateLandingHold();
	double LandingHoldUntil = 0.0;
	FVector LandingSpot = FVector::ZeroVector;

	// --- ocean / player ---
	void UpdateOcean(const FVector& CameraLocation);
	/**
	 * Keeps the sky's planet (the atmosphere, and the clouds on it) under the camera: it is a ball the size of the Earth,
	 * and left round the origin, a player a few thousand km away would stand on its side, above the air, in a black sky.
	 * The sky light (which lights the land with the sky as seen from where it stands) goes along with it.
	 */
	void KeepSkyOverhead(const FVector& View);
	TWeakObjectPtr<class USkyAtmosphereComponent> SkyAtmosphere;
	/** The sky light goes along too: it lights the land with the sky as seen from where it stands. */
	TWeakObjectPtr<class USkyLightComponent> SkyLightFollows;
	double SkyLightHeight = 0.0;
	bool bSkyAtmosphereLooked = false;
	FVector SkyAtmosphereAt = FVector(1e30);
	/** Makes the round sea meshes (in place of the flat planes, which are too coarse to carry waves). */
	void CreateSeaMeshes();
	/** Our own copies of the sea's materials (so their painted sky can dim at night), then the sea meshes. */
	void SetupSeaMaterials();

	// --- The main menu level (bMainMenu; OceanMainMenu.cpp) ---
	void BeginMainMenu();
	void TickMainMenu(float DeltaSeconds);
	/** -OceanMenuShots: steps through the title screen's pages, a screenshot of each, then quits. */
	void UpdateMenuShots();
	UPROPERTY(Transient)
	TObjectPtr<class ACameraActor> MenuCamera;
	struct FMenuShip
	{
		TWeakObjectPtr<class AOceanShip> Ship;
		FVector Location = FVector::ZeroVector;
		double Yaw = 0.0;
		double Speed = 0.0; // cm/s
	};
	TArray<FMenuShip> MenuShips;
	FVector MenuSpot = FVector::ZeroVector;
	double MenuYaw = 0.0;
	double MenuClock = 0.0;
	int32 MenuShot = -1;
	double MenuShotAt = 0.0;

	/** Closing the game's window: the voyage is saved first (as it is by quitting from the menu). */
	void OnViewportCloseRequested(class FViewport* Viewport);
	FDelegateHandle CloseRequestedHandle;
	void SetupPlayer();
	/** Puts PlayerMesh on the player's character (again after a respawn). */
	void ApplyPlayerMesh();
	TWeakObjectPtr<class ACharacter> PlayerMeshAppliedTo;
	FPirateLook PlayerLook;
	bool bPlayerLookLoaded = false;
	/** The Character page's camera, and how far it has been walked round from the player's front. */
	UPROPERTY(Transient)
	TObjectPtr<class ACameraActor> CharacterCamera;
	float CharacterViewYaw = 0.f;
	int32 CharacterViewFocus = 0;
	FVector CharacterViewAim = FVector::ZeroVector;
	bool bCharacterView = false;
	void PlaceCharacterCamera(bool bJump);
	/** Blows the coat (and any other cloth) about with the weather's wind. */
	void UpdateCoatWind(float DeltaSeconds);
	double CoatWindTime = 0.0;
	void KeepPlayerAboveGround();
	void HandleGameKeys();
	void OnEscapePressed();
	void SaveWaypoints();

	UPROPERTY(Transient)
	TObjectPtr<class UOceanWorldMenu> Menu;

	UPROPERTY(Transient)
	TObjectPtr<class UOceanWorldDebugOverlay> DebugOverlay;

	UPROPERTY(Transient)
	TObjectPtr<class UOceanWorldHud> Hud;

	/** The map in the top right corner, and big over most of the screen (M). */
	UPROPERTY(Transient)
	TObjectPtr<class UOceanWorldMap> WorldMap;
	void EnsureMap();
	/** Digging for treasure and the map's keys, each frame while playing. */
	void UpdateTreasureAndMap(class APlayerController* PC);

	TArray<FOceanWaypoint> Waypoints;
	int32 NextWaypoint = 0;
	/** Started from Play Another Game: put the player back where they were. */
	bool bContinueWorld = false;
	bool bHasContinuePosition = false;
	FVector ContinueLocation = FVector::ZeroVector;
	float ContinueYaw = 0.f;
	double PlayStartTime = 0.0;
	double LastAutoSave = 0.0;
	// Where the player was last seen (saved even if the pawn is already gone when the level ends).
	bool bHasLastPlayerPos = false;
	FVector LastPlayerLoc = FVector::ZeroVector;
	float LastPlayerYaw = 0.f;

#if WITH_EDITOR
	// While playing in the editor, Esc normally stops the game. It opens the menu here instead (Shift+Esc still stops).
	void HookEditorEscape();
	void UnhookEditorEscape();
	bool HandleEditorViewportKey(FKey Key, FModifierKeysState Modifiers, EInputEvent Event);
	FOnGameViewportInputKey EditorKeyHandler;
	TWeakObjectPtr<class UGameViewportClient> HookedViewport;
	/** Sees Esc before any editor widget does (the play window's own Esc shortcut would stop the game). */
	TSharedPtr<class IInputProcessor> EscapeProcessor;
#endif

	// --- how far things are built and drawn ---
	float RenderDistanceM = 10000.f;
	/** The render distance (cm); unlimited in the editor preview. */
	double RenderDistanceCm() const;
	/** Land is built this far round the player (cm): GenerationRadiusM, or further if it is drawn further. */
	double GenerationRadiusCm() const { return double(FMath::Max(GenerationRadiusM, RenderDistanceM)) * 100.0; }
	/** How far a kind of plant is drawn (cm). */
	double FoliageReachCm(const FProcFoliageType& Type) const;

	// --- streaming budget ---
	/** True while this frame still has time to hand finished pieces to the renderer. */
	bool HasStreamingTime() const;
	double FrameWorkStart = 0.0;
	/** How fast the view is moving (cm/s, smoothed); plants wait while the camera races past. */
	double ViewSpeed = 0.0;
	FVector LastTickView = FVector(1e30);
	bool IsEditorPreview() const;
	float FoliageDistanceScale() const;
	/** Streaming cell size (cm) for a kind of plant. */
	double FoliageCellCm(int32 TypeIndex) const;
	/** The type a child type is placed from (or INDEX_NONE). */
	int32 FoliageParent(int32 TypeIndex) const;
	/** Builds the trees' cells (and their cones, seedlings and fallen fruit) again for a new date. */
	void RefreshSeasonalFoliage();
	/** Bumped by RefreshSeasonalFoliage: cells built for an earlier one are thrown away. */
	int32 FoliageEpoch = 0;
	/** The season (Year * 16 + season) the trees' cells were last built for. */
	int32 SeasonalFoliageKey = -1;
	/** The world day this world began on (its trees' ages count from it). */
	double WorldStartDay = 0.0;
	/** The name the new-game screen gave this world, and whether it was made as a crew's voyage. */
	FString WorldName;
	bool bCrewWorld = false;
	/** The menu's settings (see ApplySettings). */
	FOceanSettings GameSettings;
	bool bFpsShown = false;
	int32 AppliedWeatherMode = -1;
	/** The pawn the view settings were last put on (a new one gets them too). */
	TWeakObjectPtr<APawn> ViewSettingsPawn;
	/** Puts the view settings on the player: field of view, camera distance, mouse sensitivity and invert look. */
	void ApplyPlayerViewSettings();
	/** Takes the look settings' modifiers off the input mappings again (they are the project's assets). */
	void RemoveLookSettings();
	bool bAdminWorld = false;
	TArray<FString> Admins;
	FString PlayerName = TEXT("Captain");
	/** The "/" box. */
	TSharedPtr<class SOceanCommandBox> CommandBox;
	void OpenCommandBox();
	void CloseCommandBox();

	// --- performance test: -OceanWorldEditorPerf (editor viewport) or -OceanWorldGamePerf (playing) ---
	void UpdatePerfTest(float DeltaSeconds);
	bool GetPerfCamera(double T, FVector& OutLoc, FRotator& OutRot) const;
	bool bPerfTest = false;
	bool bPerfChecked = false;
	double PerfStart = 0.0;
	double PerfLastReport = 0.0;
	FVector PerfSpot = FVector::ZeroVector;
	float PerfYaw = 0.f;
	TArray<float> PerfFrames;
	FString PerfPhase;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> UnderwaterMID;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> TerrainMID;
	// The sea's sky reflection and the view up through it from below are painted colours: dimmed at night.
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> WaterMID;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> UndersideMID;
	/** The sea while playing: a round mesh round the camera, fine close by and coarse far off, for the waves to move. */
	UPROPERTY(Transient)
	TObjectPtr<class UProceduralMeshComponent> SeaMesh;
	UPROPERTY(Transient)
	TObjectPtr<class UProceduralMeshComponent> SeaUnderMesh;
	TWeakObjectPtr<class UTexture2D> SeaShoreTexSet;
	TWeakObjectPtr<class UTexture2D> SeaBedTexSet;
	FLinearColor WaterSkyReflection = FLinearColor(0.25f, 0.38f, 0.6f);
	float UndersideBrightness = 1.2f;
	UPROPERTY(Transient)
	TObjectPtr<APhysicsVolume> SwimVolume;
	double SwimDepthCm = 0.0;
	FVector LastSwimAt = FVector(1e30);
	double LastSwimSurface = 0.0;
	/** Keeps the sea to swim in round the player, its top at the waves, and carries a swimmer up and down with them. */
	void UpdateSwimWater();

	FVector LastFoliageView = FVector(1e30);
	FVector LastCaveView = FVector(1e30);
	bool bPlayerSetUp = false;
	bool bInitialBuildDone = false;
	double LastPlayerFixTime = 0.0;

	// --- screenshot tour: start the game with -OceanWorldTour to fly a camera past the sights and save screenshots ---
	struct FTourStop
	{
		FString Name;
		FVector Location;
		FRotator Rotation;
		float Hour = -1.f; // the time of day for this shot (-1: leave it)
		float Season = -1.f; // the season for this shot (0..12: early spring .. late winter, the fraction how far into it; -1: leave it)
		int32 Weather = -1; // the weather for this shot (an EOceanWeather; -1: leave it)
		bool bLog = false;  // with the captain's log (F12) up
		float RenderM = -1.f; // the render distance for this shot (m; -1: 10 km)
		double WorldDay = -1.0; // the day and time for this shot (world days, for the moon and the tide; -1: leave it)
	};
	void ProbeTourPixels(class APlayerController* PC, const FString& StopName);
	void UpdateTour();
	void BuildTourStops();
	void BuildGalleryStops();
	/** -OceanWorldPirateTest: three pirates (standing, jogging, swinging) near the start, from several sides. */
	void BuildPirateStops();
	bool bGallery = false;
	bool IsStreamingSettled() const;
	TArray<FTourStop> TourStops;
	int32 TourIndex = -2;
	double TourPhaseStart = 0.0;
	double TourFrameMs = 16.0;
	bool bTourShotTaken = false;
	bool bTourActive = false;
	/** This stop of the tour shows the map. */
	bool bTourMap = false;

	UPROPERTY(Transient)
	TObjectPtr<class ACameraActor> TourCamera;
};
