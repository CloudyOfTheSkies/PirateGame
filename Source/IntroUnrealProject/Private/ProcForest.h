#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "ProcWorldGenerator.h"

struct FProcFoliageType;
enum class EProcGroundRule : uint8;

/**
 * Where the trees stand: one set of spots shared by every kind of tree, worked out the same everywhere (whatever cell
 * asks), so that no two trees of any kind stand closer than a minimum spacing, and woods can be thick without trunks
 * growing through each other.
 *
 * 1. The spots: every square of a fine grid (Spacing / sqrt 2 wide) has one candidate at a random place in it with a
 *    random priority. A candidate becomes a spot only if no candidate of higher priority stands within Spacing of it
 *    (a "hard-core" pattern: as even as a forest, never as regular as a grid, and the same answer from any cell).
 * 2. Each spot gets a tree, or not, as thick as the tree table makes the woods there; deep in the woods nearly every
 *    spot gets one (ForestFill).
 * 3. Which kind: palms, acacias and dead trees as often as the table has them. The rest are evergreen or broadleaf by
 *    height: stands of evergreens (a slow noise) take a bigger share the higher the ground, from about one tree in six
 *    by the sea to every tree near the tree line. Then the kind of evergreen or broadleaf that suits the spot best.
 */
namespace ProcForest
{
	enum class EKind : uint8
	{
		None,      // not a tree (bushes, grass, rocks...), or something that lies round trees
		Evergreen, // pines, spruces, firs, cedars
		Deciduous, // broadleaf trees, willows, poplars, fruit trees
		Other,     // palms, acacias and dead trees: placed as the table has them, whatever the height
	};

	/** How a row of the foliage table counts in the woods. */
	EKind KindOf(const FProcFoliageType& Type);

	/** Share of the woods (not counting palms and the like) that are evergreens at a height (m), 0.15 by the sea .. 1. */
	float EvergreenShare(float HeightM, float TreeLineM);

	/**
	 * Is a tree at this place an evergreen (rather than broadleaf)? Stands of them: true where a slow noise is under
	 * EvergreenShare, with Rand (0..1, the tree's own) softening the stands' edges.
	 */
	bool IsEvergreenSpot(const FProcNoise& Noise, double Xcm, double Ycm, float HeightM, float TreeLineM, float Rand);

	/**
	 * How many trees per 100 m2 there are where the table says TablePer100m2: more in the thick of the woods (by the
	 * tree cover), up to Fill of the spots at that Spacing (m).
	 */
	float WoodsPer100m2(float TablePer100m2, float TreeCover, float SpacingM, float Fill);

	/** Spots per 100 m2 the pattern has at a spacing (m). */
	float SpotsPer100m2(float SpacingM);
}

/** The woods' spots and which kind of tree stands on each, shared by the cells of all the tree rows (thread safe). */
class FProcForest
{
public:
	struct FSite
	{
		double X = 0.0, Y = 0.0, Z = 0.0; // cm, on the ground
		FVector3f Normal = FVector3f::UpVector;
		int32 TypeIndex = INDEX_NONE;     // the foliage row whose tree stands here (none: an empty spot)
		uint32 Hash = 0;                  // the spot's own random number
	};

	/**
	 * Foliage: the foliage table (only its tree rows are used). DensityScale: as for the cells. SpacingM: no two trees
	 * closer than this. Fill: deep in the woods, this share of the spots has a tree.
	 */
	FProcForest(const TArray<FProcFoliageType>& Foliage, float InDensityScale, float InSpacingM, float InFill, float InTreeLineM);

	/** This row's trees are placed on the shared spots. */
	bool IsForestRow(int32 TypeIndex) const { return RowOfType.Contains(TypeIndex); }

	/** The spots in the square [Min, Max) (cm), each with the row whose tree stands there (or none). */
	void GetSites(const FProcWorldGenerator& Gen, const FVector2D& Min, const FVector2D& Max, TArray<FSite>& Out) const;

	/** Made with these settings (a change of any of them needs a new one). */
	bool Matches(float InDensityScale, float InSpacingM, float InFill, int32 NumRows) const
	{
		return DensityScale == InDensityScale && SpacingM == InSpacingM && Fill == InFill && NumTypes == NumRows;
	}

private:
	struct FRow
	{
		int32 TypeIndex = INDEX_NONE;
		ProcForest::EKind Kind = ProcForest::EKind::None;
		bool bPalm = false; // only in the tropics (FProcWorldGenerator::PalmClimate)
		float Density = 0.f; // per 100 m2
		float Biome[ProcBiomeCount] = {};
		bool bBiomes = false;
		float MinBiome = 0.f;
		EProcGroundRule Ground{};
		float DryMin = 0.f, DryMax = 1.f;
		bool bAvoidQuicksand = true;
		float MinH = 0.f, MaxH = 1e6f;
		float MaxSlopeCos = 0.f;
		float ForestMin = 0.f, ForestMax = 1.f;
		float PatchSizeM = 0.f, PatchCoverage = 0.5f;
	};

	/** The square tiles the spots are worked out (and kept) in. */
	struct FTile
	{
		FCriticalSection Lock;
		bool bBuilt = false;
		TArray<FSite> Sites;
		uint64 LastUse = 0;
	};
	TSharedRef<FTile, ESPMode::ThreadSafe> GetTile(const FProcWorldGenerator& Gen, const FIntPoint& Tile) const;
	void BuildTile(const FProcWorldGenerator& Gen, const FIntPoint& Tile, TArray<FSite>& Out) const;
	/** Which row's tree stands on a spot (or INDEX_NONE). */
	int32 ChooseRow(const FProcWorldGenerator& Gen, FSite& Site) const;

	TArray<FRow> Rows;
	TMap<int32, int32> RowOfType;
	int32 NumTypes = 0;
	float DensityScale = 1.f;
	float SpacingM = 3.5f;
	float Fill = 0.92f;
	float TreeLineM = 1450.f;
	double CandidateCm = 250.0; // the candidates' grid
	int32 CandidatesPerTile = 40;

	mutable FCriticalSection TilesLock;
	mutable TMap<FIntPoint, TSharedRef<FTile, ESPMode::ThreadSafe>> Tiles;
	mutable uint64 UseCounter = 0;
};
