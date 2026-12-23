#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "ProcWorldGenerator.h"

struct FProcFoliageType;
struct FPlantSpecies;
enum class EProcGroundRule : uint8;

/**
 * Where the trees and bushes stand: woods in layers, as real woods grow (ProcPlantSpecies.h has the species).
 *
 * - The canopy: the big trees, on spots no two closer than the tree spacing (about 3 m), as thick as the species there
 *   grow in a grown stand of their own (their stems a hectare), thinner where the woods open out.
 * - The understorey: small trees that grow under the canopy (holly, hazel, yew, dogwood...) and the young of the canopy's
 *   own trees, on closer spots (2 m) that keep off the canopy's trunks; the shadier the woods, the fewer, and only the
 *   ones that stand shade.
 * - The shrubs: bushes on closer spots still (1.4 m), most where light gets in (clearings, the woods' edges, open woods),
 *   and the heaths' and the scrub's own in the open.
 *
 * Each layer's spots: every square of a fine grid (Spacing / sqrt 2 wide) has one candidate at a random place in it with
 * a random priority; a candidate becomes a spot only if no candidate of higher priority stands within the spacing (as
 * even as a wood, never as regular as a grid, and the same answer whichever cell asks). Then the species on a spot: the
 * ones whose climate it is (temperature, rain, the ground, the region's flora: ProcPlantSpecies::Fit), the best suited
 * most often, as common as they are. Every row of the foliage table with a species of the canopy, understorey or shrub
 * layer stands on these spots (the young of a canopy species on the understorey's).
 */
namespace ProcForest
{
	enum class ELayer : uint8
	{
		Canopy,
		Understorey,
		Shrub,
		Count
	};

	/** 0..1: how much a row with that climate (FProcFoliageType::MinTempC, MaxTempC) grows at a place, soft edged. */
	float ClimateFit(const FProcWorldGenerator& Gen, float MinTempC, float MaxTempC, double Xcm, float HeightM);
	/** The row has a climate of its own (not all of them do). */
	bool HasClimate(float MinTempC, float MaxTempC);

	/** Spots per 100 m2 the pattern has at a spacing (m). */
	float SpotsPer100m2(float SpacingM);

	/** How close the spots are for a spacing asked for. */
	float SpotSpacing(float SpacingM);

	/** 0..1: the share of the trees the woods would have here that open country keeps (fewer on grassland, none in water). */
	float OpenCountry(const FProcWorldSample& Smp);

	/** 0..1: how closed the woods are, from the tree cover (0 open country .. 1 the thick of the woods). */
	float Closed(float TreeCover);

	/** 0..1: the light on the woods' floor (1 in the open, about a sixth under a closed canopy). */
	float FloorLight(float Closed);

	/** 0..1: how well a plant that stands so much shade (FPlantSpecies::Shade) does in that much light. */
	float ShadeFit(float Shade, float Light);

	/** The layer a row's plants stand in, and whether it is one of the woods' rows at all. */
	bool LayerOf(const FProcFoliageType& Type, ELayer& Out);

	/** The trees a hectare there are in the canopy where the species there would have StemsPerHa (for far trees). */
	float CanopyPer100m2(float StemsPerHa, const FProcWorldSample& Smp, float SpacingM, float Fill);
}

/** The woods' spots and which kind of tree or bush stands on each, shared by the cells of all the rows (thread safe). */
class FProcForest
{
public:
	struct FSite
	{
		double X = 0.0, Y = 0.0, Z = 0.0; // cm, on the ground
		FVector3f Normal = FVector3f::UpVector;
		int32 TypeIndex = INDEX_NONE;     // the foliage row whose plant stands here (none: an empty spot)
		uint32 Hash = 0;                  // the spot's own random number
		uint8 Layer = 0;                  // ProcForest::ELayer
		bool bYoung = false;              // a canopy tree's young, in the understorey
		float Closed = 0.f;               // how closed the woods are here (ProcForest::Closed)
	};

	/**
	 * Foliage: the foliage table (only its species rows of the woods' layers are used). DensityScale: as for the cells.
	 * SpacingM: no two canopy trees closer than this. Fill: deep in the woods, at most this share of the spots has a tree.
	 */
	FProcForest(const TArray<FProcFoliageType>& Foliage, float InDensityScale, float InSpacingM, float InFill, float InTreeLineM);

	/** This row's plants are placed on the shared spots. */
	bool IsForestRow(int32 TypeIndex) const { return RowOfType.Contains(TypeIndex); }

	/** Which layers' spots this row's plants stand on (a bit per ProcForest::ELayer). */
	uint32 LayersOfRow(int32 TypeIndex) const;

	/** The species of a row of the woods (or null). */
	const FPlantSpecies* SpeciesOfRow(int32 TypeIndex) const
	{
		const int32* R = RowOfType.Find(TypeIndex);
		return R ? Rows[*R].Species : nullptr;
	}

	/** The spots of those layers (a bit per ELayer) in the square [Min, Max) (cm), each with its row (or none). */
	void GetSites(const FProcWorldGenerator& Gen, const FVector2D& Min, const FVector2D& Max, TArray<FSite>& Out, uint32 LayerMask = 1u) const;

	/** Made with these settings (a change of any of them needs a new one). */
	bool Matches(float InDensityScale, float InSpacingM, float InFill, int32 NumRows) const
	{
		return DensityScale == InDensityScale && AskedSpacingM == InSpacingM && Fill == InFill && NumTypes == NumRows;
	}

	/** Spacing (m) of a layer's spots. */
	float LayerSpacingM(ProcForest::ELayer Layer) const { return Layers[int32(Layer)].SpacingM; }

private:
	struct FRow
	{
		int32 TypeIndex = INDEX_NONE;
		const FPlantSpecies* Species = nullptr;
		ProcForest::ELayer Layer = ProcForest::ELayer::Canopy;
		float MinH = 0.f, MaxH = 1e6f;
		float MaxSlopeCos = 0.f;
	};

	/** The square tiles the spots are worked out (and kept) in. */
	struct FTile
	{
		FCriticalSection Lock;
		bool bBuilt = false;
		TArray<FSite> Sites;
		uint64 LastUse = 0;
	};

	struct FLayer
	{
		float SpacingM = 3.f;
		double CandidateCm = 212.0;
		int32 CandidatesPerTile = 40;
		TArray<int32> Rows; // indices into Rows
		mutable FCriticalSection TilesLock;
		mutable TMap<FIntPoint, TSharedRef<FTile, ESPMode::ThreadSafe>> Tiles;
		mutable uint64 UseCounter = 0;
	};

	TSharedRef<FTile, ESPMode::ThreadSafe> GetTile(const FProcWorldGenerator& Gen, int32 Layer, const FIntPoint& Tile) const;
	void BuildTile(const FProcWorldGenerator& Gen, int32 Layer, const FIntPoint& Tile, TArray<FSite>& Out) const;
	/** Which row's plant stands on a spot (or INDEX_NONE). Trunks: the canopy's trees round about (for the lower layers). */
	int32 ChooseRow(const FProcWorldGenerator& Gen, int32 Layer, FSite& Site, const float Realms[5], const TArray<FVector2D>& Trunks) const;

	TArray<FRow> Rows;
	TMap<int32, int32> RowOfType;
	FLayer Layers[int32(ProcForest::ELayer::Count)];
	int32 NumTypes = 0;
	float DensityScale = 1.f;
	float AskedSpacingM = 3.5f;
	float Fill = 0.92f;
	float TreeLineM = 1450.f;
};
