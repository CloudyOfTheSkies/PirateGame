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

/** One kind of plant, tree or rock that the world scatters over the terrain around the viewer. */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FProcFoliageType
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Foliage")
	FString Name;

	/** Look-alike variants; each instance is one of them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Foliage")
	TArray<TObjectPtr<UStaticMesh>> Meshes;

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

	/** Remember this world, where the player is and their waypoints (for Play Another Game). */
	void SaveProgress();

	/**
	 * A message for the player on a strip of parchment at the top of the screen, for Seconds. One with the same Key (not
	 * -1) replaces the last, so a message sent every frame stays up and updates.
	 */
	void ShowMessage(const FString& Text, EOceanMessage Kind, float Seconds = 4.f, int32 Key = -1);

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
	/** Walks the Character page's camera round the player (degrees). */
	void TurnCharacterView(float DeltaYaw);
	bool IsCharacterViewOn() const { return bCharacterView; }
	bool IsDebugOverlayShown() const;
	/** Day and night (the time, how light it is). */
	const class UOceanSkyCycle* GetSkyCycle() const { return SkyCycle; }
	/** Wind and weather. */
	const class UOceanWeather* GetWeather() const { return Weather; }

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

	virtual void OnConstruction(const FTransform& Transform) override;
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

private:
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
	/** True for the trees, whose roots are laid along the slope of the ground (two custom floats per instance, see M_OW_Vegetation). */
	bool HasRoots(const FProcFoliageType& Type) const;
	/** Per cell, one component per variant that has instances there (owned through FoliageComponents). */
	TMap<FFoliageCellKey, TArray<class UInstancedStaticMeshComponent*>> FoliageCells;
	TMap<FFoliageCellKey, UE::Tasks::TTask<TSharedPtr<FProcFoliageCell>>> PendingFoliage;
	/** Spare components per (type << 16 | variant). */
	TMap<uint32, TArray<class UInstancedStaticMeshComponent*>> FoliagePool;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UActorComponent>> FoliageComponents;

	// --- ocean / player ---
	void UpdateOcean(const FVector& CameraLocation);
	/** Makes the round sea meshes (in place of the flat planes, which are too coarse to carry waves). */
	void CreateSeaMeshes();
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
		int32 Weather = -1; // the weather for this shot (an EOceanWeather; -1: leave it)
		bool bLog = false;  // with the captain's log (F12) up
		float RenderM = -1.f; // the render distance for this shot (m; -1: 10 km)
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

	UPROPERTY(Transient)
	TObjectPtr<class ACameraActor> TourCamera;
};
