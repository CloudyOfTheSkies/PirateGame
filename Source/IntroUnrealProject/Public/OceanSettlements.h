#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "Templates/SharedPointer.h"

class FProcWorldGenerator;

/** How big a place is. */
enum class EOceanSettlementTier : uint8
{
	Hamlet,  // 3 to 6 cottages round a well, a track and a jetty
	Village, // 10 to 20 buildings: a chapel, a tavern, a little square, a pier, a windmill
	Town,    // 30 to 60: a church, a market square, taverns, warehouses and piers
	City,    // 100 and more: townhouses, churches, a harbour with quays and piers, a fort with cannons
	Count
};

/** A settlement: where it is, how big, what it is called and how it looks. */
struct INTROUNREALPROJECT_API FOceanSettlement
{
	/** Its tier and grid cell: the same settlement always has the same id. */
	uint64 Id = 0;
	EOceanSettlementTier Tier = EOceanSettlementTier::Hamlet;
	/** OceanBuildings::EStyle: 0 colonial (warm lands), 1 timber and thatch (temperate), 2 northern (the cold north). */
	uint8 Style = 1;
	/** Its middle (cm), on the ground. */
	FVector Center = FVector::ZeroVector;
	/** Where its waterfront meets the sea (cm), and which way the sea is from there (zero for a place inland). */
	FVector2D Shore = FVector2D::ZeroVector;
	FVector2D SeaDir = FVector2D::ZeroVector;
	bool bCoastal = false;
	/** How far round its middle it reaches (cm). */
	double RadiusCm = 10000.0;
	uint32 Seed = 0;
	FString Name;
	/** The climate's mean temperature there (C). */
	float TempC = 10.f;
	/** What it has at hand to build with, 0..1 (OceanBuildings::FLocalStuff): woods, stone, flat lowland clay, dry land. */
	float Woods = 0.5f, Stone = 0.3f, Clay = 0.3f, Dry = 0.f;
	/** The village on the start's island. */
	bool bHome = false;

	static const TCHAR* TierName(EOceanSettlementTier T);
	/** "Ashford, a village". */
	FString Describe() const;
};

/** One piece of a settlement: a mesh of the building kit (OceanBuildingKit.h) where it stands. */
struct FOceanPlaced
{
	int32 Mesh = 0;           // OceanBuildings::Catalogue() index
	FTransform Transform;     // world (cm)
};

/** Ground kept clear of plants: a turned rectangle (world cm). */
struct FOceanClearing
{
	FVector2D Center = FVector2D::ZeroVector;
	FVector2D Axis = FVector2D(1.0, 0.0); // unit, its X
	FVector2D Half = FVector2D(100.0, 100.0);
	/** 0: a lane or a yard; 1: a building, a square or a fort (nothing grows on either); 2: a green (no trees: grass and flowers stay). */
	uint8 Kind = 1;

	bool Contains(const FVector2D& P, double Pad) const
	{
		const FVector2D D = P - Center;
		const double X = FVector2D::DotProduct(D, Axis), Y = FVector2D::DotProduct(D, FVector2D(-Axis.Y, Axis.X));
		return FMath::Abs(X) <= Half.X + Pad && FMath::Abs(Y) <= Half.Y + Pad;
	}
};

/**
 * A boat or a ship belonging to a settlement: tied up alongside a pier, drawn up on the beach, or at anchor off the
 * harbour. The world actor puts an AOceanShip there when the player comes near and floats her on the tide.
 */
struct FOceanBerth
{
	FVector2D Pos = FVector2D::ZeroVector; // her middle (world cm)
	double Yaw = 0.0;                      // her bow's way (degrees)
	uint8 Ship = 0;                        // EOceanShipType
	/** The sea floor under her (cm): at low water she settles on it. */
	double FloorCm = -1000.0;
	bool bAnchored = false;
};

/** Everything of a settlement, laid out on the land. */
struct INTROUNREALPROJECT_API FOceanSettlementLayout
{
	TArray<FOceanPlaced> Placed;
	TArray<FOceanClearing> Clearings;
	/** Its boats and ships. */
	TArray<FOceanBerth> Berths;
	/** The lanes' middles (world cm, on the ground): where its people walk. */
	TArray<TPair<FVector, FVector>> Paths;
	/** A good spot to arrive at (the square, or the main street), on the ground, and the way to look (degrees): at the place. */
	FVector Arrival = FVector::ZeroVector;
	double ArrivalYaw = 0.0;
	/** Where its middle came to be (its site's may be a hundred metres off: see FOceanSettlementMap::LayOut). */
	FVector Middle = FVector::ZeroVector;
	FBox Bounds = FBox(ForceInit);
	int32 Buildings = 0;
	double BuildSeconds = 0.0;

	/** Clearings by grid square (for testing many points quickly). */
	double GridCm = 1600.0;
	TMap<FIntPoint, TArray<int32>> Grid;
	void IndexClearings();
	/** Whether a tree (or, bTree false, a small plant) must go from P: it is in a clearing, or within Pad of one. */
	bool InClearing(const FVector2D& P, bool bTree, double Pad) const;
};

/**
 * A world's settlements, worked out from its seed: placed on land, mostly on coasts and rarer the further inland (the
 * bigger the place, the faster they thin out), never on steep slopes, in the sea or in the polar snows; a hamlet per
 * 4.5 km square at most, a village per 11 km, a town per 32 km and a city per 90 km, each kept clear of the bigger
 * ones; their looks by the climate. The world generator owns one
 * (FProcWorldGenerator::GetSettlements): the trees, the far trees, the map and the world actor all ask it, from any
 * thread. What it has worked out it keeps.
 */
class INTROUNREALPROJECT_API FOceanSettlementMap
{
public:
	explicit FOceanSettlementMap(const FProcWorldGenerator& InGen);

	/** The grid each tier is placed on (cm): at most one settlement of that tier in a square. */
	static double CellCm(EOceanSettlementTier T);
	/** The settlement in a square of a tier's grid, if it has one. */
	bool SiteInCell(EOceanSettlementTier T, const FIntPoint& Cell, FOceanSettlement& Out) const;
	/** The settlements of the tiers in TierMask (a bit per tier) whose middles lie in the box (cm). */
	void SitesIn(const FBox2D& Box, uint32 TierMask, TArray<FOceanSettlement>& Out) const;
	/** All the settlements that reach into the box. */
	void SitesTouching(const FBox2D& Box, TArray<FOceanSettlement>& Out) const;
	/** The nearest of the tiers in TierMask, looking out to MaxRadiusCm (slow far out: for commands). */
	bool FindNearest(const FVector2D& From, uint32 TierMask, double MaxRadiusCm, FOceanSettlement& Out) const;
	/** Where a new voyage starts: the village on the start's island (or failing that, the settlement nearest the start). */
	bool FindStart(FOceanSettlement& Out) const;

	/** A settlement's buildings, lanes and docks (worked out the first time, then kept: a city's takes a moment). */
	TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> GetLayout(const FOceanSettlement& S) const;
	/** The layout if it has been worked out already. */
	TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> FindLayout(uint64 Id) const;

	/**
	 * Takes the plants that would stand in a settlement out of a foliage cell's instances (and their slopes, if any):
	 * trees out of buildings, lanes and squares with room round them, small plants out of buildings and lanes. bStones:
	 * they are boulders, long since cleared from all over the place's middle (and built with).
	 */
	void FilterFoliage(const FBox2D& CellBox, bool bTrees, TArray<TArray<FTransform>>& Instances, TArray<TArray<FVector2f>>* Slopes,
		bool bStones = false) const;
	/**
	 * 0..1: how much a point is in a settlement's own ground (its lanes, yards, gardens and greens, out a little past its
	 * houses), where the land is trodden earth and grass rather than the beach sand or dunes round it. From the sites
	 * alone (the same before and after a place is laid out); cached per 400 m square on each thread. 0 while sites are
	 * being looked for (no recursion).
	 */
	double TownGround(double Xcm, double Ycm) const;
	/** False where far-off woods must not be drawn (in a settlement's built-up middle). Settlements: SitesTouching's. */
	static bool OpenForWoods(const TArray<FOceanSettlement>& Near, double Xcm, double Ycm);

	/** All the settlements worked out so far (for the debug screen). */
	int32 NumKnown() const;

private:
	bool Evaluate(EOceanSettlementTier T, const FIntPoint& Cell, FOceanSettlement& Out) const;
	/** Where a square's settlement would be, before it is kept clear of its neighbours (worked out once, then kept). */
	bool RawSite(EOceanSettlementTier T, const FIntPoint& Cell, FOceanSettlement& Out) const;
	mutable TMap<uint64, TOptional<FOceanSettlement>> RawSites;
	bool FindSpot(EOceanSettlementTier T, const FIntPoint& Cell, uint32 Seed, FOceanSettlement& Out) const;
	bool HomeSpot(uint32 Seed, FOceanSettlement& Out) const;
	/**
	 * Lays a settlement out on the true ground: a few places and turns close by its site are tried, and the one where the
	 * most of it fits on dry, level land is kept. Returns how well that went (1: every building it wants, and its boats).
	 */
	double LayOut(const FOceanSettlement& S, FOceanSettlementLayout& Out) const;
	bool CoastOf(const FVector2D& P, double SearchCm, FVector2D& OutShore, FVector2D& OutSeaDir) const;
	/** About how far inland a place is (km to the nearest sea, roughly: from the map's cheap heights). */
	double InlandKm(const FVector2D& P) const;
	bool FlatEnough(const FVector2D& C, double RadiusCm, double MaxRangeCm, double& OutGround) const;
	bool Habitable(double Xcm, double Ycm, double Hcm) const;
	void Finish(EOceanSettlementTier T, const FIntPoint& Cell, uint32 Seed, FOceanSettlement& S) const;

	const FProcWorldGenerator& Gen;
	/** Tells one map from the next (TownGround's per-thread cache). */
	uint32 MapId = 0;
	mutable FRWLock SiteLock;
	mutable TMap<uint64, TOptional<FOceanSettlement>> Sites;
	/** One lock per square being looked over (the foliage's threads all ask about the same squares at first). */
	mutable FCriticalSection EvalLock;
	mutable TMap<uint64, TSharedPtr<FCriticalSection, ESPMode::ThreadSafe>> Evaluating;
	bool FindSite(uint64 Id, FOceanSettlement& Out, bool& bKnown) const;
	mutable FRWLock LayoutLock;
	mutable TMap<uint64, TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe>> Layouts;
	/** One lock per layout being worked out, so two threads wanting it wait for one to finish. */
	mutable FCriticalSection BuildingLock;
	mutable TMap<uint64, TSharedPtr<FCriticalSection, ESPMode::ThreadSafe>> Building;
};

namespace OceanSettlements
{
	/** How the squares looked over so far fared, tier by tier (for -run=OceanWorld -TownStats). */
	INTROUNREALPROJECT_API FString DebugCounters();
	/** A settlement's name, from its seed and its look. */
	INTROUNREALPROJECT_API FString MakeName(uint32 Seed, uint8 Style, EOceanSettlementTier Tier);
	inline uint64 MakeId(EOceanSettlementTier T, const FIntPoint& Cell)
	{
		return (uint64(T) << 60) | (uint64(uint32(Cell.X) & 0x3FFFFFFFu) << 30) | uint64(uint32(Cell.Y) & 0x3FFFFFFFu);
	}
	inline EOceanSettlementTier TierOfId(uint64 Id) { return EOceanSettlementTier(Id >> 60); }
}
