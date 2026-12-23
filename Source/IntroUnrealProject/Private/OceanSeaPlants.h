#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "UObject/ObjectPtr.h"
#include "UObject/StrongObjectPtr.h"
#include "ProcWorldNoise.h"

class AActor;
class UActorComponent;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UTexture;
class UOceanWeather;
class FProcWorldGenerator;
struct FProcModel;

/**
 * The sea's plants and its corals, each where it really grows (no sea animals: no fish, sponges or shells):
 *
 * - Sea grass meadows on shallow sand: eelgrass in cool and temperate seas, turtle grass in warm ones (0.3 to 10 m).
 * - Kelp forests on cool rocky coasts: giant kelp from 4 to 27 m, reaching up to the surface, and oarweed shallower.
 * - Wracks (bladderwrack) and sea lettuce on the rocks between the tides, so they show as the tide falls; on sandy
 *   cool shores, boulders draped in wrack.
 * - Mangroves on flat tropical shores between the tides, with their arching prop roots and breathing pegs.
 * - Floating sargassum in warm open sea, riding the waves in long windrows.
 * - Coral reefs in warm, clear, shallow water: a sandy lagoon by the beach with turtle grass and coral heads, a reef
 *   flat and crest of elkhorn and staghorn, and the fore reef down to 30 m with spurs and grooves of table, brain and
 *   mound corals, sea fans and soft corals.
 *
 * Where: from the generator's sea floor (FProcWorldGenerator::GetHeight, whose sea floor deepens with the distance
 * from the coast), the water's warmth (MeanTempC at sea level, by latitude), the bottom (sand, or rock where the floor
 * is steep and in rocky patches), the tide's reach (OceanMoon::SpringRangeM) and patches of noise. Streamed in square
 * cells round the camera, built off the game thread, as the land's foliage is.
 *
 * Models: Nanite meshes SM_OW_Sea_* in /Game/OceanWorld/Meshes (OceanSeaPlantModels.cpp), drawn with M_OW_SeaPlants
 * and its instances MI_OW_Sea_*, which sway with the waves' orbital motion under water, a slow current and the wind
 * above it; sargassum rides the sea's own waves and tide. The asset step -SeaPlants builds them (OceanSeaPlantAssets.inl).
 * They are loaded by path; without them nothing is drawn and the level's old sea foliage rows stay in use.
 */
namespace OceanSeaPlants
{
	enum class EKind : uint8
	{
		Eelgrass,
		TurtleGrass,
		GiantKelp,
		Oarweed,
		Wrack,
		WrackRock,
		SeaLettuce,
		Mangrove,
		MangroveYoung,
		MangrovePegs,
		Sargassum,
		ReefRock,
		ReefBed,
		TableCoral,
		Elkhorn,
		BrainCoral,
		MoundCoral,
		Staghorn,
		SeaFan,
		SoftCoral,
		Count
	};
	constexpr int32 NumKinds = int32(EKind::Count);

	/** Groups of kinds streamed together, each with its own cell size and reach. */
	enum class ELayer : uint8
	{
		Meadow,    // sea grass
		Kelp,      // giant kelp and oarweed
		Shore,     // wracks, wrack boulders, sea lettuce, mangrove pegs
		Mangrove,  // mangrove trees
		Reef,      // the big corals and the reef rock
		ReefSmall, // sea fans, soft corals and the reef bed (rubble, crusts and small colonies) under them
		Sargassum, // floating mats
		Count
	};
	constexpr int32 NumLayers = int32(ELayer::Count);

	/** The material instances the models use (MI_OW_Sea_<name>). */
	enum class ESkin : uint8
	{
		Grass,
		Kelp,
		Wrack,
		Lettuce,
		Rock,
		Sargassum,
		Coral,
		SoftCoral,
		MangroveBark,
		MangroveLeaves,
		Count
	};
	constexpr int32 NumSkins = int32(ESkin::Count);

	struct FKindDef
	{
		EKind Kind;
		const TCHAR* Name;      // SM_OW_Sea_<Name>_<variant>
		int32 Variants;
		ELayer Layer;
		TArray<ESkin> Slots;    // the material of each of the model's sections
		float DensityPer100m2;  // where it fits best
		float RadiusM;          // its footprint at scale 1 (0: it may overlap anything)
		float ScaleMin, ScaleMax;
		float AlignToSlope;     // 0 upright .. 1 square to the ground
		float SinkM;            // pushed this far into the ground
		bool bShadow;
		bool bCollision;
		bool bMoves;            // swayed by its material (else its WPO is never evaluated)
		float MotionM;          // ...out to this far
	};
	INTROUNREALPROJECT_API const FKindDef& Kind(EKind K);
	INTROUNREALPROJECT_API FString MeshName(EKind K, int32 Variant);
	INTROUNREALPROJECT_API const TCHAR* SkinName(ESkin S);

	struct FLayerDef
	{
		float CellM;
		float ReachM;
		float MinHeightM, MaxHeightM; // the ground this layer's plants grow on (sea level 0)
	};
	INTROUNREALPROJECT_API const FLayerDef& Layer(ELayer L);

	/** The model of a kind's variant (OceanSeaPlantModels.cpp). Centimetres, its base at the origin. */
	INTROUNREALPROJECT_API FProcModel BuildModel(EKind K, int32 Variant);

	/** What a world's sea plants need to know of it beyond the generator. */
	struct INTROUNREALPROJECT_API FSeaWorld
	{
		explicit FSeaWorld(int32 InSeed);
		int32 Seed = 0;
		FProcNoise Noise;
		/** Half the spring tides' range (m): the water runs from -TideHalfM to +TideHalfM round the mean. */
		float TideHalfM = 0.7f;
		/** The way the windrows of sargassum run (unit, xy). */
		FVector2D RowDir = FVector2D(1.0, 0.0);
	};

	/** One point of the sea floor, as the plants see it. */
	struct FSpot
	{
		double Xcm = 0.0, Ycm = 0.0;
		float HeightM = 0.f;  // the ground (sea level 0)
		float Slope = 0.f;    // 1 - the ground normal's z
		float TempC = 10.f;   // the water's mean yearly warmth at sea level
		FVector2D Seaward = FVector2D(1.0, 0.0); // downhill under water (unit)
	};

	/** How well a kind grows at a spot (0..1): its density there is this times the kind's DensityPer100m2. */
	INTROUNREALPROJECT_API float Fit(const FSeaWorld& W, EKind K, const FSpot& S);

	/** The bottom here: 0 sand .. 1 rock. */
	INTROUNREALPROJECT_API float Rockiness(const FSeaWorld& W, const FSpot& S);

	/** Instances of one cell of a layer: per kind, per variant, world transforms. */
	struct FCellPlants
	{
		TArray<TArray<FTransform>> Instances[NumKinds];
		int32 Num() const;
	};

	/** The plants of a layer's cell (any thread). Settlements are kept clear. */
	INTROUNREALPROJECT_API void PlaceCell(const FProcWorldGenerator& Gen, const FSeaWorld& W, ELayer L, const FIntPoint& Cell, FCellPlants& Out);

	/** A sample spot (ground from the generator, slope and seaward from neighbours StepCm away). */
	INTROUNREALPROJECT_API FSpot SpotAt(const FProcWorldGenerator& Gen, double Xcm, double Ycm, double StepCm = 400.0);

	/** The level's old foliage rows (by name) these plants stand in for while they are drawn. */
	INTROUNREALPROJECT_API bool ReplacesFoliageRow(const FString& RowName);

	/** Screenshot stops (-OceanWorldTourOnly=A): sea grass, kelp, wracks at low and high water, mangroves, a reef. */
	struct FTourStop
	{
		FString Name;
		FVector Location;
		FRotator Rotation;
		double WorldDay = -1.0; // for the tide
	};
	INTROUNREALPROJECT_API TArray<FTourStop> TourStops(const FProcWorldGenerator& Gen, const FVector& Spawn);

	/** -run=OceanWorld -SeaPlantStats: what grows round sample coasts at several latitudes, and what a cell costs. */
	INTROUNREALPROJECT_API void PrintStats(const FProcWorldGenerator& Gen);
}

/**
 * The sea plants round the view: cells of each layer built off the game thread, shown as instanced Nanite meshes,
 * dropped behind. One per world (a new world needs new plants).
 */
class INTROUNREALPROJECT_API FOceanSeaPlants
{
public:
	/** Keep: an array of the owner's that keeps the components alive (a UPROPERTY). */
	FOceanSeaPlants(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen, TArray<TObjectPtr<UActorComponent>>& InKeep);

	/** False if the asset step has not been run: then nothing is drawn. */
	bool HasMeshes() const { return bHasMeshes; }
	bool Uses(const FProcWorldGenerator* InGen) const { return Gen.Get() == InGen; }

	/** Builds, shows and drops cells round the view (game thread, every frame). Weather: for the waves near the shore. */
	void Update(const FVector& View, const UOceanWeather* Weather, double DistanceScale = 1.0);

	/** Nothing waiting to be built or shown. */
	bool IsSettled() const;

	/** Destroys the components (call before dropping this, on the game thread). */
	void Release();

	int32 NumInstances() const { return Instances; }
	int32 NumComponents() const;

private:
	struct FKey
	{
		uint8 Layer = 0;
		FIntPoint Cell;
		bool operator==(const FKey& O) const { return Layer == O.Layer && Cell == O.Cell; }
		friend uint32 GetTypeHash(const FKey& K) { return HashCombine(uint32(K.Layer) * 2654435761u, HashCombine(uint32(K.Cell.X), uint32(K.Cell.Y) * 40503u)); }
	};
	struct FShown
	{
		TArray<UInstancedStaticMeshComponent*> Comps;
		int32 Count = 0;
	};
	void Apply(const FKey& Key, const OceanSeaPlants::FCellPlants& Plants);
	void Free(FShown& Shown);
	UInstancedStaticMeshComponent* Acquire(int32 Kind, int32 Variant);

	TWeakObjectPtr<AActor> Owner;
	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> Gen;
	TSharedPtr<OceanSeaPlants::FSeaWorld, ESPMode::ThreadSafe> World;
	TArray<TObjectPtr<UActorComponent>>& Keep;
	bool bHasMeshes = false;
	TArray<TArray<UStaticMesh*>> Meshes;  // per kind, per variant
	TMap<UMaterialInterface*, UMaterialInstanceDynamic*> Moving; // materials that sway, and their copies given the shore map
	TArray<TStrongObjectPtr<UObject>> Hold; // keeps the meshes and those copies loaded
	TWeakObjectPtr<UTexture> ShoreTexSet;
	TMap<FKey, FShown> Shown;
	TMap<FKey, UE::Tasks::TTask<TSharedPtr<OceanSeaPlants::FCellPlants>>> Pending;
	TArray<FKey> Queue; // wanted, not yet started (nearest last)
	TMap<uint32, TArray<UInstancedStaticMeshComponent*>> Pool; // by kind << 8 | variant
	FVector LastView = FVector(1e30);
	double LastScale = 1.0;
	int32 Instances = 0;
};
