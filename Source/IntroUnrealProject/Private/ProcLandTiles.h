#pragma once

#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"
#include "ProcWorldGenerator.h"
#include <atomic>

/**
 * The land worked out tile by tile, as the world is asked for (the same answer whichever thread asks first):
 *
 * 1. The climate: the slow climate fields (aridity, moisture, hill country, the mountain ranges' field and its slope) and
 *    how steeply the land rises from the coast, on a 200 m lattice, read back with a smooth (B-spline) blend. They change
 *    over kilometres, so this is as good as working them out at every point, and much cheaper.
 * 2. The broad shape of the land on a 100 m lattice (everything but the small detail).
 * 3. Its drainage, over a window of 3 x 3 tiles round it (so a river is the same seen from either tile): the water's way
 *    down to the sea (a priority flood fills the hollows first), how much land drains through each point, a few rounds
 *    of stream-power erosion with the sediment laid down where the slope eases (fans and flat valley floors) and a little
 *    hillslope creep. Out of that come the valleys (as a height change on the 100 m lattice), the lakes (hollows deep
 *    enough to hold water, filled to where they spill) and the rivers: every point that enough land drains through, as a
 *    smooth line from node to node, getting wider and deeper downstream, with a water surface that only ever runs
 *    downhill, from the high ground to a lake or the sea.
 *
 * Tiles are kept while they are used (a few dozen, a couple of MB each) and worked out again if needed later.
 */

/**
 * One stretch of a river: from a node of the 100 m drainage lattice to the node it runs into.
 *
 * Its valley's line runs through the lowest ground between the nodes. The channel swings from side to side of that line
 * in meanders where the valley is gentle (none where it is steep): a sine-generated curve (the way real meanders bend), no
 * two loops alike, its swing carried on down the river from stretch to stretch, so it runs on unbroken into the next stretch
 * and the next tile.
 * The valley floor is levelled into a floodplain as wide as the swing.
 */
struct FProcRiverSeg
{
	FVector2f P[5];              // its valley's line (m from the tile's corner), in four pieces
	float Wl[5] = { 0, 0, 0, 0, 0 }; // the water surface (m) at those points: it only ever falls, and stays under the banks
	float Cum[5] = { 0, 0, 0, 0, 0 }; // how far along the line each point is (m)
	FVector2f Nrm[5];            // the way across the line at each point (to the left of the flow): the channel swings along it
	float Width = 1.f;           // m
	float Depth = 0.3f;          // m
	float AreaKm2 = 0.f;         // the land draining into it (weighted by the rain)
	float Reach = 10.f;          // how far from its line it shapes the ground (m)
	float BoxMin[2] = { 0, 0 }, BoxMax[2] = { 0, 0 }; // its line's bounds and the reach round them (m from the tile's corner)
	// The meanders, at its two ends (in between, a blend): where the channel is in its swing (loops), a loop's length along
	// the valley (m) and the most the channel turns from the valley's line (radians: 0 straight, over 1.4 wide loops).
	float Phase[2] = { 0, 0 };
	float Lambda[2] = { 10, 10 };
	float Omega[2] = { 0, 0 };
	// A tributary bends into the main river's channel at its end: where that is, from the line's end (m), and from where
	// along the stretch (0..1) it bends towards it (1: no bend).
	FVector2f Join = FVector2f::ZeroVector;
	float JoinFrom = 1.f;
	float Belt = 1.f;            // half the floodplain's width (m): as far as the channel swings, and its banks
	// An oxbow lake (a loop the river has cut off) beside it, if OxR > 0: a ring round OxC (m from the tile's corner), open
	// towards the river.
	FVector2f OxC = FVector2f::ZeroVector;
	float OxR = 0.f, OxHalfW = 0.f, OxOpen = 0.f, OxLevel = 0.f; // radius, half the water's width, the way to its gap (rad), its level (m)
	int32 NodeX = 0, NodeY = 0;  // the node it starts from, counted over the whole world (the same stretch in every tile)
	int32 ToX = 0, ToY = 0;      // and the node it runs into
	uint8 Flags = 0;             // FlagIntoLake, FlagIntoSea, FlagOutOfLake, FlagRunsOn (from a stretch above it)
	static constexpr uint8 FlagIntoLake = 1, FlagIntoSea = 2, FlagOutOfLake = 4, FlagRunsOn = 8;
	static constexpr float OxGap = 1.3f; // half the oxbow's gap (rad)

	// The shape of its bed and banks (m), from the width.
	float Half() const { return Width * 0.5f; }
	float BankW() const { return FMath::Max(1.f, 0.4f * Width); }
	float BankH() const { return 0.3f + 0.05f * Width; }
	float ValleyReach() const { return 8.f + 3.f * Width; }
	/** How far from its valley line its channel and floodplain shape the ground (m). */
	float ChannelReach() const { return Belt + ValleyReach() + 2.f; }
	// Its oxbow's shape (m): its banks' outer edge from the water's middle, its level floor from its middle, the sides beyond.
	float OxNear() const { return OxHalfW + FMath::Max(1.f, 0.8f * OxHalfW); }
	float OxFlat() const { return OxR + OxNear() + 2.f; }
	float OxValley() const { return 8.f + 2.f * Width; }
	float OxReach() const { return OxFlat() + OxValley() + 2.f; }
	/** Whether its channel leaves the valley's line (meanders, or a tributary bending into the main river). */
	bool Winds() const { return Omega[0] > 0.f || Omega[1] > 0.f || JoinFrom < 1.f; }
	/** The water surface (m) a way along one of its pieces (0..3, Frac 0..1). */
	double WaterAt(int32 Piece, double Frac) const { return FMath::Lerp(double(Wl[Piece]), double(Wl[Piece + 1]), Frac); }
};

/** What the water does at a point. */
struct FProcWaterAt
{
	double WaterZ = -1e9; // the surface (m) of the river or lake the point is under
	float Water = 0.f;    // 0..1: under a river's or a lake's water
	float Bed = 0.f;      // 0..1: in a river's bed or on its banks, or on a lake's bed or shore (sand and gravel)
	float Lake = 0.f;     // 0..1: in a lake
};

/** Everything worked out for one tile (see FProcLandTiles). */
struct FProcLandTile
{
	FIntPoint Key = FIntPoint::ZeroValue;
	double X0 = 0.0, Y0 = 0.0; // its corner (m)
	std::atomic<int32> Stage{ 0 };
	std::atomic<uint64> LastUse{ 0 };
	FCriticalSection Lock1, Lock2, Lock3;

	// 1. The climate (200 m lattice with a border: see FProcLandTiles::ClimN).
	TArray<FFloat16> Arid, Moist, Hill, R0, R0x, R0y, LGrad; // (half floats: smooth fields, a few MB saved over the tiles kept)
	// The lone peaks of the cells round the tile.
	int32 PeakCx0 = 0, PeakCy0 = 0, PeakNx = 0, PeakNy = 0;
	TArray<FProcPeak> Peaks;
	TArray<uint8> HasPeak;

	// 2. The broad shape of the land (100 m lattice with a border: see FProcLandTiles::MacN): height (m; 0 at sea), how
	// much it rains (0 desert .. 1), how easily it wears away (0 at the coast .. 1), land or sea.
	TArray<float> Macro;
	TArray<uint8> Rain, Erode, Land; // (0..255 for 0..1)
	TArray<uint8> Uplift; // how strongly the mountains are pushed up (hundredths)

	// 3. The valleys (the height change, m), the lakes (1 in a lake, and the lake's level in m), the rivers.
	TArray<float> Erosion, LakeLevel;
	TArray<uint8> LakeMask;
	TArray<uint8> Crag; // where the mountains' slopes are broken into gullies and crags (not along their streams)
	TArray<FProcRiverSeg> Segs;
	TArray<int32> CellStart, CellSegs; // the segments that reach into each 100 m cell of the tile
	TArray<int32> OwnSegs;             // the segments that start inside the tile (for the water meshes)
	int32 NumLakes = 0;
	int32 NumMouths = 0;
	float BuildMs[3] = { 0.f, 0.f, 0.f };
};

/** The water surfaces of a square of land, as triangles (built off the game thread for the water meshes). */
struct FProcWaterMesh
{
	TArray<FVector> Vertices;   // cm, from Origin
	TArray<int32> Triangles;
	TArray<FVector2D> UV0;      // along the flow (m / 10) and across (0..1); lakes: world position (m / 10)
	TArray<FVector2D> UV1;      // flow speed (m/s) and the river's width (m)
	TArray<FColor> Colors;      // R: white water (steep), G: lake (255) or river (0)
	TArray<FVector3f> TangentX; // the way the water flows (east on a lake)
	FVector Origin = FVector::ZeroVector;
};

class FProcLandTiles
{
public:
	static constexpr double TileM = 20000.0;
	static constexpr double NodeM = 100.0;                // the land's lattice
	static constexpr int32 TileNodes = 200;               // its nodes along a tile
	static constexpr int32 MacPad = 2;                    // extra nodes round a tile (for the smooth blend)
	static constexpr int32 MacN = TileNodes + 2 * MacPad;
	static constexpr double ClimM = 200.0;                // the climate's lattice
	static constexpr int32 ClimNodes = 100;
	static constexpr int32 ClimPad = 4;
	static constexpr int32 ClimN = ClimNodes + 2 * ClimPad;
	static constexpr int32 SegPad = 6;                    // river nodes this far outside the tile are kept too (their reach)
	static constexpr double WaterCellM = 2500.0;          // the squares the water meshes are built in

	/** Rivers start where this much land (km2, weighted by the rain) drains through: "many streams". */
	static constexpr double RiverStartKm2 = 0.5;

	explicit FProcLandTiles(const FProcWorldGenerator& InGen);

	/** The tile a point (m) is in, worked out as far as it needs to be for everything there (thread safe). */
	TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> Find(double Xm, double Ym) const;
	/** A tile worked out at least to Stage (1 climate, 2 land, 3 water). */
	TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> GetTile(const FIntPoint& Key, int32 Stage) const;
	static FIntPoint TileOf(double Xm, double Ym) { return FIntPoint(FMath::FloorToInt32(Xm / TileM), FMath::FloorToInt32(Ym / TileM)); }

	/** Works out the tiles within RadiusM of a point at once, in parallel (at the start, before the land is asked for). */
	void Prewarm(double Xm, double Ym, double RadiusM) const;

	// --- Reading a tile (the point must be in it) ---

	/** The climate at a point (raw values, as FProcWorldGenerator::ClimateRaw gives them) and the land field's slope. */
	void Climate(const FProcLandTile& T, double Xm, double Ym, double& Arid, double& Moist, double& Hill, double& R0, double& R0x, double& R0y, double& LGrad) const;
	/** The lone peak of a peak cell, if any (from the cells kept round the tile; false and no peak outside them). */
	bool Peak(const FProcLandTile& T, int32 Cx, int32 Cy, FProcPeak& Out, bool& bKnown) const;
	/** The valleys' height change (m) at a point. */
	double ErosionM(const FProcLandTile& T, double Xm, double Ym) const;
	/** The gullies, ribs and crags on the mountains' slopes (m): finer than the lattice, they run down its slopes. */
	double CragsM(const FProcLandTile& T, double Xm, double Ym) const;
	/** The land's broad shape with its valleys (m): no small detail, no rivers. */
	double SmoothHeightM(const FProcLandTile& T, double Xm, double Ym) const;
	/** Lakes and rivers: fills and carves the ground at a point (InOutH, m), and says what water is there. */
	void ApplyWater(const FProcLandTile& T, double Xm, double Ym, double& InOutH, FProcWaterAt& Out) const;

	/** The water surfaces in a square WaterCellM wide (Cell: its index from the origin); bNear: the small streams too. */
	void BuildWaterMesh(const FIntPoint& Cell, bool bNear, FProcWaterMesh& Out) const;

	/** The middle of a stretch's channel (m from the tile's corner; Z: the water surface), a point at least every MaxStepM. */
	void ChannelLine(const FProcLandTile& T, const FProcRiverSeg& S, double MaxStepM, TArray<FVector3f>& Out) const;

	/** How many tiles are kept now. */
	int32 NumTiles() const;

	// --- Checks (-TerrainStats) ---

	/** Works the water out again for a tile on this thread alone, into a scratch tile: how long it took (ms). */
	double TimeWaterStage(const FIntPoint& Key) const;
	/** The land at a point (m) as it is without its rivers and lakes (nor the small bumps), whatever they carve into it. */
	double DryLandM(const FProcLandTile& T, double Xm, double Ym) const;
	/** What a full-detail land sample costs (us) and how far the full-detail land strays from the 100 m lattice (m). */
	FString ProfileGround(const FIntPoint& Key, int32 Count) const;

private:
	void BuildStage1(FProcLandTile& T) const;
	void BuildStage2(FProcLandTile& T) const;
	void BuildStage3(FProcLandTile& T) const;
	/**
	 * The mountains, as real ones come about: the land is pushed up while the streams cut down into it and the slopes slip
	 * where they get too steep, until the two balance. That leaves branching valleys, spurs, sharp ridges and summits.
	 * On the window round a tile (W nodes a side): H0 the land's broad shape; H comes out as the worn land, and Streams as
	 * how much land (km2) drains through each node of the mountains (0 outside them).
	 */
	void GrowMountains(const FIntPoint& Window0, int32 W, const TArray<float>& H0, const TArray<uint8>& Land, const TArray<uint8>& Uplift, TArray<float>& H, TArray<float>& Streams) const;
	void Index(FProcLandTile& T) const;

	const FProcWorldGenerator& Gen;
	uint32 InstanceId = 0;
	mutable FCriticalSection TilesLock;
	mutable TMap<FIntPoint, TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>> Tiles;
	mutable std::atomic<uint64> UseCounter{ 0 };
	static constexpr int32 MaxTiles = 160;
};
