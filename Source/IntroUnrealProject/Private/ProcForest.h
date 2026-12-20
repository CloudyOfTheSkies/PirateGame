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
 *    the climate: the evergreens (pines, spruces and firs) only grow where it is colder than temperate, and only north
 *    of the equator, in stands (a slow noise) that take nearly all the woods where it is cold (far north, or high up
 *    the mountains). Then the kind of evergreen or broadleaf that suits the spot best: each row of the table has the
 *    climate it grows in too (olives temperate, the canopy trees only in the rainforest by the equator).
 */
namespace ProcForest
{
	enum class EKind : uint8
	{
		None,      // not a tree (bushes, grass, rocks...), or something that lies round trees
		Evergreen, // pines, spruces and firs
		Deciduous, // broadleaf trees, willows, poplars, fruit trees, olives, the rainforest's canopy trees
		Other,     // palms, acacias and dead trees: placed as the table has them, whatever the height
	};

	/** How a row of the foliage table counts in the woods. */
	EKind KindOf(const FProcFoliageType& Type);

	/**
	 * Share of the woods (not counting palms and the like) that are evergreens at a place: none where it is temperate or
	 * warmer, or south of the equator; nearly all where it is cold (FProcWorldGenerator::MeanTempC).
	 */
	float EvergreenShareAt(const FProcWorldGenerator& Gen, double Xcm, float HeightM);

	/**
	 * Is a tree at this place an evergreen (rather than broadleaf)? Stands of them: true where a slow noise is under
	 * Share (EvergreenShareAt), with Rand (0..1, the tree's own) softening the stands' edges.
	 */
	bool IsEvergreenSpot(const FProcNoise& Noise, double Xcm, double Ycm, float Share, float Rand);

	/**
	 * 0..1: how well a row with that climate (FProcFoliageType::MinTempC, MaxTempC, bNorthOnly) grows at a place, with
	 * soft edges a degree and a half wide. A plant grows where its own random number (0..1) is under this.
	 */
	float ClimateFit(const FProcWorldGenerator& Gen, float MinTempC, float MaxTempC, bool bNorthOnly, double Xcm, float HeightM);
	/** The row has a climate of its own (not all of them do). */
	bool HasClimate(float MinTempC, float MaxTempC, bool bNorthOnly);

	/**
	 * How many trees per 100 m2 there are where the table says TablePer100m2: more in the thick of the woods (by the
	 * tree cover), up to Fill of the spots at that Spacing (m).
	 */
	float WoodsPer100m2(float TablePer100m2, float TreeCover, float SpacingM, float Fill);

	/** Spots per 100 m2 the pattern has at a spacing (m). */
	float SpotsPer100m2(float SpacingM);

	/** How close the spots are for a spacing asked for (closer: the thick of the woods is thicker than the spacing allows). */
	float SpotSpacing(float SpacingM);

	/** 0..1: the share of the trees the woods would have here that open country keeps (fewer on grassland, none in water). */
	float OpenCountry(const FProcWorldSample& Smp);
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
		return DensityScale == InDensityScale && AskedSpacingM == InSpacingM && Fill == InFill && NumTypes == NumRows;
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
		bool bClimate = false; // only in its own climate (ProcForest::ClimateFit)
		float MinTempC = -100.f, MaxTempC = 100.f;
		bool bNorthOnly = false;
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
	float AskedSpacingM = 3.5f;
	float SpacingM = 3.5f; // the spots' own (ProcForest::SpotSpacing)
	float Fill = 0.92f;
	float TreeLineM = 1450.f;
	double CandidateCm = 250.0; // the candidates' grid
	int32 CandidatesPerTile = 40;

	mutable FCriticalSection TilesLock;
	mutable TMap<FIntPoint, TSharedRef<FTile, ESPMode::ThreadSafe>> Tiles;
	mutable uint64 UseCounter = 0;
};
