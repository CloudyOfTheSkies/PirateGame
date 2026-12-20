#pragma once

#include "CoreMinimal.h"
#include "ProcWorldNoise.h"
#include "HAL/CriticalSection.h"
#include "Misc/Optional.h"
#include "ProcWorldGenerator.generated.h"

/** The eight kinds of place the world is made of. */
UENUM(BlueprintType)
enum class EProcBiome : uint8
{
	Ocean,
	Beach,
	Forest,
	Grassland,
	Desert,
	Mountain,
	DesertIsland,
	Hills,
	Count UMETA(Hidden)
};

constexpr int32 ProcBiomeCount = int32(EProcBiome::Count);

/** Everything that shapes the generated world. Same settings + same seed = same world. */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FProcWorldSettings
{
	GENERATED_BODY()

	/** Change this to get a completely different world. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	int32 Seed = 2026;

	/**
	 * Width and length of the square world, in kilometres (12,742 km, the Earth's width, unless the new-game screen
	 * says otherwise). Sea level is Z = 0, X is north and Y is east.
	 *
	 * Up to RegionSizeKm the world is a square round the origin with open ocean round its rim, and it stands for the
	 * northern hemisphere (the equator along its southern rim). A bigger world is a whole planet: the equator runs
	 * across its middle, the poles are its northern and southern rims, and the origin, where the player starts, is in
	 * the middle of the northern hemisphere (45 degrees north). Its land is built round the player as they go, as an
	 * endless world's is. Either way the coastline and the biomes are calibrated on the RegionSizeKm square round the
	 * origin, and the islands go on past it the same way; the rivers, lakes and valleys are worked out everywhere, tile by
	 * tile (ProcLandTiles.h).
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World", meta = (ClampMin = "2", ClampMax = "20000"))
	float WorldSizeKm = 12742.f;

	/**
	 * The sea and its islands go on in every direction, built round the player as they sail, with no rim and no poles.
	 * Off: a square world WorldSizeKm across with open ocean round its rim.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	bool bEndless = false;

	/** The world's width when nothing else says (the Earth's, in km). */
	static constexpr float DefaultWorldSizeKm = 12742.f;
	/** The square the coastline and the biomes are worked out on, and the biggest world that is not a planet (km). */
	static constexpr float RegionSizeKm = 100.f;

	/** Share of the world's area that is ocean (0.855 = 85.5 percent). The coastline is calibrated to hit this. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World", meta = (ClampMin = "0.05", ClampMax = "0.995"))
	float OceanFraction = 0.855f;

	/** Height the tallest mountain ranges reach, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World|Land", meta = (ClampMin = "100"))
	float MountainHeightM = 2400.f;

	/** How far down the sandy continental shelf around the islands goes, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World|Ocean", meta = (ClampMin = "5"))
	float ShelfDepthM = 45.f;

	/** Depth of the open ocean floor, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World|Ocean", meta = (ClampMin = "20"))
	float AbyssDepthM = 650.f;

	/** Height (metres) above which the mountains are snow covered. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World|Land", meta = (ClampMin = "50"))
	float SnowLineM = 1700.f;

	/** Height (metres) above which trees stop growing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World|Land", meta = (ClampMin = "50"))
	float TreeLineM = 1450.f;

	/** How deeply rivers have carved valleys into the hills and mountains (0 = no erosion). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World|Land", meta = (ClampMin = "0", ClampMax = "3"))
	float ErosionStrength = 1.f;

	/** Average spacing between underwater cave sites on the sea floor, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World|Ocean", meta = (ClampMin = "200"))
	float CaveSpacingM = 750.f;

	/** Average spacing between shipwrecks on the sea floor, in metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World|Ocean", meta = (ClampMin = "200"))
	float WreckSpacingM = 1300.f;

	bool operator==(const FProcWorldSettings& O) const
	{
		return Seed == O.Seed && WorldSizeKm == O.WorldSizeKm && bEndless == O.bEndless && OceanFraction == O.OceanFraction && MountainHeightM == O.MountainHeightM &&
			ShelfDepthM == O.ShelfDepthM && AbyssDepthM == O.AbyssDepthM && SnowLineM == O.SnowLineM && TreeLineM == O.TreeLineM &&
			ErosionStrength == O.ErosionStrength && CaveSpacingM == O.CaveSpacingM && WreckSpacingM == O.WreckSpacingM;
	}
};

/**
 * While one of these is alive on a thread, height samples on that thread leave out features smaller than about
 * twice MinFeatureM (they would fall between the vertices anyway): coarse terrain chunks far away build faster.
 */
struct INTROUNREALPROJECT_API FProcDetailScope
{
	explicit FProcDetailScope(double MinFeatureM);
	~FProcDetailScope();
	/** The smallest feature (m) worth working out on this thread now (0: everything). */
	static double Current();
private:
	double Previous;
};

/**
 * While one of these is alive on a thread, land samples on that thread are the land's broad shape: without the valleys,
 * the rivers and the lakes, whose tiles (FProcLandTiles) take a second or two to work out the first time. For looking
 * over wide stretches of country (where the settlements go), not for putting anything on the ground.
 */
struct INTROUNREALPROJECT_API FProcBroadScope
{
	FProcBroadScope();
	~FProcBroadScope();
	static bool IsActive();
private:
	bool bPrevious;
};

/** A place on the sea floor where an underwater cave is built. */
struct FProcCaveSite
{
	FIntPoint Cell;
	FVector Location; // on the sea floor, cm
	uint32 Seed = 0;
	float Size = 1.f; // 0.7 .. 1.4
};

/** A shipwreck lying on the sea floor. */
struct FProcWreckSite
{
	FIntPoint Cell;
	FVector Location; // on the sea floor, cm
	FRotator Rotation;
	uint32 Seed = 0;
	float Scale = 1.f;
};

/** A small round island of sand in the open sea with a little grass in its middle. */
struct FProcDesertIsland
{
	FVector2D Center; // metres
	float Radius = 100.f;
	float Height = 3.f;
	uint32 Seed = 0;
};

/** A lone mountain standing apart from the ranges. */
struct FProcPeak
{
	FVector2D Center; // metres
	float Radius = 2000.f;
	int32 Ridges = 4;        // sharp ridges running down from the summit, with faces between them
	float RidgePhase = 0.f;  // radians: which way the ridges point
	FVector2D Shoulder = FVector2D(1.0, 0.0); // a lower second summit, this far from the main one (in radii)
};

/** Terrain and biome information at one point. */
struct FProcWorldSample
{
	double Xcm = 0.0;
	double Ycm = 0.0;
	double HeightCm = 0.0;
	float Landness = 0.f;   // >0 on land, <0 at sea (normalised distance from the coast)
	float W[ProcBiomeCount] = {}; // how much of each biome this point is (sums to 1)
	float TreeCover = 0.f;  // 0..1, how wooded the area is
	float Sand = 0.f;       // 0..1, the ground is sand (beaches, deserts, desert islands)
	float Dryness = 0.f;    // 0 = lush green grass .. 1 = dry golden grass
	float Quicksand = 0.f;  // 0..1, inside a quicksand pit
	float Alpine = 0.f;     // 0..1, above the tree line on a mountain
	float IslandCore = 0.f; // 0..1, the grassy middle of a desert island
	float Ice = 0.f;        // 0..1, polar sea ice (over the sea, a little above the waves)
	float HillCountry = 0.f; // 0..1, among rolling hills
	float Water = 0.f;      // 0..1, under a river's or a lake's water (WaterZcm is its surface)
	float WaterBed = 0.f;   // 0..1, in a river's bed or on its banks, or on a lake's bed or shore (no plants grow there)
	float Lake = 0.f;       // 0..1, in a lake
	double WaterZcm = -1e9; // the river's or lake's surface here (cm), where Water > 0
	EProcBiome Biome = EProcBiome::Ocean;

	float Weight(EProcBiome B) const { return W[int32(B)]; }
};

/** What covers the ground at a point (each 0..1). Grass grows wherever the ground isn't sand, rock or snow. */
struct FProcGroundCover
{
	float Sand = 0.f;
	float Rock = 0.f;
	float Snow = 0.f;
	float Grass = 0.f;
};

struct FProcLandTile;
struct FProcWaterAt;
class FProcLandTiles;

/**
 * The deterministic world function: height, biomes, ground cover, cave and wreck sites and a spawn point for any XY.
 * Positions and heights are in centimetres with the world centred on the origin and sea level at Z = 0.
 * Read only after Initialize, so worker threads can share one instance.
 */
class INTROUNREALPROJECT_API FProcWorldGenerator
{
public:
	void Initialize(const FProcWorldSettings& InSettings);
	bool IsInitialized() const { return bInitialized; }
	const FProcWorldSettings& GetSettings() const { return Settings; }

	double GetHalfSizeCm() const { return HalfSizeM * 100.0; }

	/** Terrain height in cm at a world XY in cm. */
	double GetHeight(double Xcm, double Ycm) const;

	/** Height, biome and ground values at a world XY in cm. */
	FProcWorldSample Sample(double Xcm, double Ycm) const;

	/** Ground cover from a sample and the surface normal there. */
	FProcGroundCover GetGroundCover(const FProcWorldSample& S, const FVector& Normal) const;

	/** Unit surface normal from central differences, StepCm apart. */
	FVector GetNormal(double Xcm, double Ycm, double StepCm = 100.0) const;

	/** 0..1 woodland density. */
	float GetForest(double Xcm, double Ycm) const { return Sample(Xcm, Ycm).TreeCover; }

	/** 0..1, how deep into a quicksand pit this point is (0 = solid ground). */
	float GetQuicksand(double Xcm, double Ycm) const;

	/** The quicksand pit nearest to Near within RadiusCm (its centre, on the ground). */
	bool FindQuicksandPit(const FVector& Near, double RadiusCm, FVector& Out) const;

	/** Cave sites (if any) whose cave could touch the square [Min, Max] (cm). */
	void GetCaveSites(const FVector2D& Min, const FVector2D& Max, TArray<FProcCaveSite>& Out) const;
	bool GetCaveSiteInCell(const FIntPoint& Cell, FProcCaveSite& Out) const;
	double GetCaveCellSizeCm() const { return Settings.CaveSpacingM * 100.0; }

	/** Shipwrecks in the square [Min, Max] (cm). */
	void GetWreckSites(const FVector2D& Min, const FVector2D& Max, TArray<FProcWreckSite>& Out) const;
	bool GetWreckSiteInCell(const FIntPoint& Cell, FProcWreckSite& Out) const;
	double GetWreckCellSizeCm() const { return Settings.WreckSpacingM * 100.0; }

	/** The desert islands and lone peaks in the WorldSizeKm square round the middle (an endless world has more past it). */
	const TArray<FProcDesertIsland>& GetDesertIslands() const { return DesertIslands; }
	const TArray<FProcPeak>& GetLonePeaks() const { return LonePeaks; }

	/**
	 * Half the width (cm) of the square round the origin the terrain's quadtree covers: the world itself; for an endless
	 * world one 64 times wider than the region (6,400 km); for a planet, all of the planet (whose middle is south of the
	 * origin). Chunks of the last two are only built near the player.
	 */
	double GetTerrainHalfSizeCm() const;
	bool IsEndless() const { return Settings.bEndless; }
	/** A whole planet (bigger than the region square): its land is built round the player, and it has poles. */
	bool IsPlanet() const { return bPlanet; }
	/** The land is only built round the player (an endless world or a planet), not all of it at once. */
	bool BuildsRoundPlayer() const { return Settings.bEndless || bPlanet; }

	// --- Latitude and longitude (X is north, Y is east) ---

	/**
	 * Degrees north of the equator at a world X (cm), negative to the south. The origin (the start) is 35 to 55 degrees
	 * north, by the seed. A planet runs from the south pole (-90) to the north pole (90) over its width; an endless world is laid out
	 * like an Earth-sized planet but goes on past the poles (the latitude stops at 90 there).
	 */
	double GetLatitudeDeg(double Xcm) const;
	/** Degrees east (negative west) at a world Y (cm): 0 through the origin, 180 at the east and west rims. */
	double GetLongitudeDeg(double Ycm) const;
	/** World X (cm) of the equator. */
	double GetEquatorXcm() const;
	/** World X (cm) of a latitude (degrees). */
	double GetXAtLatitudeCm(double LatDeg) const;
	/** The world's rectangle (cm); false for an endless world, which has none. */
	bool GetWorldBoundsCm(FVector2D& OutMin, FVector2D& OutMax) const;
	/** Moves a point (cm) inside the world (an endless world leaves it as it is). */
	void ClampToWorld(double& Xcm, double& Ycm, double MarginCm = 0.0) const;
	/** "12 deg 30' N, 4 deg 10' W" for a place (cm). */
	FString FormatLatLong(double Xcm, double Ycm) const;

	/**
	 * Height (m) and a rough biome colour for the big map at a place, cheaply (no erosion, cliffs or small features):
	 * for drawing whole oceans, where Sample would be far too slow. Under 0 is sea.
	 */
	float MapHeightM(double Xcm, double Ycm) const;

	/** 0..1: how much a point belongs to a mountain range (not counting lone peaks). For statistics. */
	float GetRangeWeight(double Xcm, double Ycm) const;

	/**
	 * Where the player starts: open, level meadow on the island in the very middle of the world (every world has one), as
	 * close to the exact centre as the ground allows. OutYawDegrees + SpawnViewYawOffset looks at the grandest view.
	 */
	FVector FindSpawnPoint(float& OutYawDegrees) const;

	/** The player starts turned this far from OutYawDegrees (the level's sun is placed from the same yaw). */
	static constexpr float SpawnViewYawOffset = 50.f;

	/** Radius (m) of the gentle grassy island every world has in its middle, round the start. */
	static constexpr double CentralIslandRadiusM = 3200.0;

	/** Land share measured on the calibration grid (should equal 1 - OceanFraction). */
	float GetMeasuredLandFraction() const { return MeasuredLandFraction; }
	/** A planet's continents (none on smaller worlds), and the share of the whole planet that is land. */
	int32 GetContinentCount() const { return NumContinents; }
	float GetPlanetLandFraction() const { return PlanetLandFraction; }
	/** The nearest continent's shore (m), just inland of the coast, heading for it from a point; false if there are none. */
	bool FindContinentShoreM(double FromXm, double FromYm, double& OutXm, double& OutYm) const;
	/** Latitude (degrees) of the start, the world's origin: 35 to 55 north, by the seed. */
	double GetStartLatitudeDeg() const { return StartLatDeg; }
	/** 0..1: how well palms grow at a latitude (only in the tropics, fading out by 30 degrees). */
	float PalmClimate(double Xcm) const;
	/**
	 * The climate: the mean yearly temperature (C) at a place, from its latitude (27 C by the sea at the equator, about
	 * 11 C at 45 degrees, -25 C at the poles) and 6.5 C colder for every km up. Bands the trees go by (see
	 * ProcForest::ClimateFit): tropical over 22 C, warm 15 to 22, temperate 6 to 15, cold (the northern pine, spruce and
	 * fir woods) -6 to 6, and polar under that.
	 */
	float MeanTempC(double Xcm, double HeightM) const;
	/** Climate bands (C): colder than TemperateMinC is cold, warmer than TropicalMinC is tropical. */
	static constexpr float TemperateMinC = 6.f;
	static constexpr float WarmMinC = 15.f;
	static constexpr float TropicalMinC = 22.f;
	/** Which climate band a temperature is in, as a word ("Tropical", "Warm", "Temperate", "Cold", "Polar"). */
	static const TCHAR* ClimateName(float TempC);
	/** Height (m) of the polar sea ice at a point, or a negative number where the sea is open. */
	double SeaIceM(double Xm, double Ym) const;
	/** 0..1: how much a point is in the polar snows (all the land past about 65 degrees, even down at the shore). */
	double PolarSnow(double Xm, double Ym) const;

	const FProcNoise& GetNoise() const { return Noise; }

	/** The hamlets, villages, towns and cities of this world (see OceanSettlements.h). */
	const class FOceanSettlementMap* GetSettlements() const { return Settlements.Get(); }

	/** Direction (radians) the desert wind blows: the dunes and sand ripples lie across it. */
	double GetWindAngle() const { return WindAngle; }

	/**
	 * Where the sunshine comes from, as a horizontal direction pointing at the sun (sunny slopes keep less snow than
	 * shady ones). Set it before Initialize; the world actor takes it from the level's sun.
	 */
	void SetSunDirection(const FVector2D& ToSun) { SunDir2D = ToSun.GetSafeNormal(); }
	FVector2D GetSunDirection() const { return SunDir2D; }

	/** Height (m) where the snow starts at this point and on ground facing this way: it is not one level everywhere. */
	double GetSnowLineM(double Xcm, double Ycm, const FVector& Normal) const;

	static const TCHAR* BiomeName(EProcBiome B);

	/** For hunting steps in the ground: what the height at a point is made of, as text. */
	FString DebugHeightParts(double Xcm, double Ycm) const;

	/** For measuring: what a land sample's time goes on, over Count land points round the start (log lines). */
	void ProfileParts(int32 Count) const;

	/**
	 * The land worked out tile by tile: its valleys, rivers and lakes (see ProcLandTiles.h). Null before Initialize.
	 * Rivers start in the high ground and run downhill to a lake or the sea, wider and deeper downstream.
	 */
	const FProcLandTiles* GetLandTiles() const { return LandTiles.Get(); }

	/** A river's or a lake's surface at a point (cm), if the point is under one. */
	bool GetWaterSurface(double Xcm, double Ycm, double& OutZcm) const;

private:
	friend class FProcLandTiles;

	/** Everything about one land point that the height and the biomes both need. */
	struct FLandEval
	{
		double S = 0.0;          // normalised landness, 0 at the coast
		double Desert = 0.0;     // 0..1 arid climate
		double Forest = 0.0;     // 0..1 wet enough for woods
		double HillMask = 0.0;   // 0..1 rolling hill country
		double Range = 0.0;      // 0..1 mountain range belt (1 on the spine)
		double Foothills = 0.0;  // 0..1 foothill band around a range
		double Peak = 0.0;       // 0..1 lone peak
		double Mountain = 0.0;   // max(Range, Peak)
		double Pan = 0.0;        // 0..1 flat sand pan between the dunes
		double Quicksand = 0.0;  // 0..1 inside a quicksand pit
		double Arid = 0.0;       // raw climate value
		double Moist = 0.0;
		double MacroM = 0.0;     // height without small detail and erosion
		double Uplift = 0.0;     // how strongly the mountains are pushed up here (about 1 in a high range, 0 outside them)
		FVector2D RangeAway = FVector2D(1.0, 0.0); // downhill on a range: away from its crest
		double RangeSide = 1.0; // which side of the crest (RangeAway flips there)
		double RangeSure = 1.0; // 0..1: how steady RangeAway is (it swings round where ranges meet)
		FVector2D PeakAway = FVector2D(1.0, 0.0);  // downhill on a lone peak: away from its summit
		double PeakRadius = 2000.0;
		double PeakShape = 0.0;  // 0..1 the lone peak's height profile (ridges, faces and its shoulder summit)
		double PeakCrest = 0.0;  // 0..1 how near it is to the lone peak's crest (a short ridge, not a point)
		double PeakDistM = 1e9;  // from the lone peak's summit
		double Central = 0.0;    // 0..1 on the island in the middle of the world (no mountains or desert there)
		double Meadow = 0.0;     // 0..1 the open meadow right round the start
		// The mountain's parts (m), for hunting steps (DebugHeightParts).
		double DbgOctCut[5] = { 0, 0, 0, 0, 0 }, DbgOctDeg[5] = { 0, 0, 0, 0, 0 };
		double DbgRangeDistM = 0.0, DbgBase = 0.0, DbgRangeCut = 0.0, DbgPeakCut = 0.0, DbgPeakShare = 0.0, DbgRangeSlope = 0.0, DbgCrags = 0.0;
	};

	float RawLandness(double Xm, double Ym) const;
	/** Grooves running down a slope (see GullyNoise): -1..1, 1 on a rib between them, and its gradient. */
	double Gully(double Px, double Py, const FVector2D& Down, uint32 Salt, FVector2D& OutGrad) const;
	/** Raw climate noise: aridity, moisture, hill country and the mountain range field (and the way off its crest). */
	void ClimateRaw(double Xm, double Ym, double& Arid, double& Moist, double& Hill, double& RangeDist, FVector2D* OutRangeAway = nullptr, double* OutRangeSide = nullptr, double* OutRangeGrad = nullptr) const;
	/** The fields ClimateRaw works from: the range field itself (0 on a crest) and its slope (per m). */
	void ClimateFields(double Xm, double Ym, double& Arid, double& Moist, double& Hill, double& R0, double& R0x, double& R0y) const;
	/** The range distance and its direction from the range field and its slope (as ClimateRaw has them). */
	void RangeFromField(double R0, double R0x, double R0y, double& RangeDist, FVector2D* OutRangeAway, double* OutRangeSide, double* OutRangeGrad) const;
	double EdgeDistance(double Xm, double Ym) const; // 0 at the centre, 1 at the rim
	/** Distance (m) from the middle of the world, stretched the way the central island is (its outline sits near CentralIslandRadiusM * Scale). */
	double CentralDistM(double Xm, double Ym) const;
	/** Works out the start point and view (once, at the end of Initialize). */
	void ChooseSpawn();
	double HeightM(double Xm, double Ym) const;
	/** Tile: the land tile the point is in (its cached climate and peaks are used), or null to work everything out. */
	void EvalLand(double Xm, double Ym, double S, FLandEval& E, const FProcLandTile* Tile = nullptr) const;
	/** Tile (if any) adds the valleys, the lakes and the rivers; OutWater says what water is there. */
	double LandHeightM(double Xm, double Ym, const FLandEval& E, const FProcLandTile* Tile = nullptr, FProcWaterAt* OutWater = nullptr) const;
	/** Height and sample of a land point (D: its land field over the sea line). */
	double LandPointM(double Xm, double Ym, double D, FLandEval& E, FProcWaterAt* OutWater) const;
	/** The sea floor (m): deeper the further from the coast. S is how far below the sea line the land field is (scaled),
	 *  L the land field itself. */
	double SeaFloorM(double Xm, double Ym, double S, double L) const;
	/** About how far (m) a point at sea is from the nearest coast, from the land field L there and its slope. */
	double CoastDistanceM(double Xm, double Ym, double L) const;
	/** Height of a desert island (or the sandy slope around it) if one is near, else false. */
	bool DesertIslandHeightM(double Xm, double Ym, double SeaFloor, double& OutH, float& OutCore) const;
	float QuicksandAtM(double Xm, double Ym, const FLandEval& E) const;
	bool QuicksandPit(int32 Cx, int32 Cy, bool bCheckClimate, double& OutX, double& OutY, double& OutR, double& OutPhase) const;
	void FillLandSample(double Xm, double Ym, double D, FProcWorldSample& Out) const;
	/** The snow line (m) at a point: varies from range to range, with the way the slope faces and with the shape of the ground. */
	double SnowLineAtM(double Xm, double Ym, double Hm, const FVector& Normal) const;
	/** The tree line (m) at a point (it wanders up and down too). */
	double TreeLineAtM(double Xm, double Ym) const;

	/** 0 in the middle of a planet .. 1 at its rim (rounded square, like EdgeDistance). */
	double PlanetEdgeDistance(double Xm, double Ym) const;
	/** Islands, peaks and caves are worked out past the region square too (an endless world or a planet). */
	bool IsOpen() const { return Settings.bEndless || bPlanet; }

	/**
	 * A planet of 1,000 km or more has continents like the Earth's, made up from the seed (EarthMap.h) and laid out on it
	 * latitude for latitude: picks where the player starts (at sea a little off a coast, 35 to 55 degrees north).
	 */
	void ChooseEarthStart();
	/** How far (m) inside the coast of a continent a point is: negative at sea. bFade keeps the start's island clear. */
	double ContinentInsideM(double Xm, double Ym, bool bFade = true) const;
	/** Metres per degree of latitude (and of longitude: the planet's map is twice as wide as it is tall). */
	double MetresPerDeg() const { return LatitudeHalfM / 90.0; }
	bool bEarthContinents = false;
	TSharedPtr<class FEarthLikeMap, ESPMode::ThreadSafe> Continents;
	int32 NumContinents = 0;
	/** Off while the coast is calibrated on the islands alone. */
	bool bContinentsReady = false;
	float PlanetLandFraction = 0.f;

	TSharedPtr<class FOceanSettlementMap, ESPMode::ThreadSafe> Settlements;

	FProcWorldSettings Settings;
	FVector2D SunDir2D = FVector2D(-0.766, -0.643);
	FProcNoise Noise;
	FProcNoise DetailNoise;
	/** Half the width of the region square (m): the whole world, unless it is endless or a planet. */
	double HalfSizeM = 50000.0;
	/** A planet: its half width (m), and the X (m) of its middle, on the equator. */
	bool bPlanet = false;
	double PlanetHalfM = 6371000.0;
	double PlanetCenterXm = -3185500.0;
	/** Half its width east and west (m), and the Y of its middle (the start need not be in the middle). */
	double PlanetHalfYM = 6371000.0;
	double PlanetCenterYm = 0.0;
	/** Where the player starts, the world's origin (degrees), and the longitude of the planet's west edge. */
	double StartLatDeg = 45.0;
	double StartLonDeg = 0.0;
	double WestEdgeLonDeg = -180.0;
	/** Half the width (m) the longitudes are laid out over (all 360 degrees span twice this). */
	double LongitudeHalfM = 6371000.0;
	/** Half the width (m) of the planet the latitudes are laid out on (a planet's own, or an Earth for an endless world). */
	double LatitudeHalfM = 6371000.0;
	float Threshold = 0.f;
	float LandScale = 1.f;
	float OceanScale = 1.f;
	float MeasuredLandFraction = 0.f;
	bool bInitialized = false;
	double WindAngle = 0.6;

	// Biome thresholds on the raw climate noise, put at percentiles of the land so every seed gets the same mix.
	double DesertLo = 0.16, DesertHi = 0.24;
	double ForestLo = -0.05, ForestHi = 0.08;
	double HillLo = 0.02, HillHi = 0.14;
	double RangeHalfWidthM = 2500.0; // spine to the foot of a mountain range
	double RangeGradFloor = 0.0;     // per metre: keeps the distance from a range's spine steady where the field flattens out

	TArray<FProcDesertIsland> DesertIslands;
	double IslandCellM = 6000.0;
	int32 IslandGrid = 0;
	TArray<int32> IslandCellIndex; // per island cell: index into DesertIslands or -1

	FVector SpawnPoint = FVector::ZeroVector;
	float SpawnYaw = 0.f;

	TArray<FProcPeak> LonePeaks;
	double PeakCellM = 11000.0;
	int32 PeakGrid = 0;
	TArray<int32> PeakCellIndex;

	/** The lone peak or desert island a cell gets (the same answer every time: it comes from the seed and the cell). */
	bool MakeLonePeak(int32 Cx, int32 Cy, FProcPeak& Out) const;
	bool MakeDesertIsland(int32 Cx, int32 Cy, FProcDesertIsland& Out) const;
	/** The same, from the lists inside the middle square or, past it (endless world), worked out once and kept. */
	bool FindLonePeak(int32 Cx, int32 Cy, FProcPeak& Out) const;
	bool FindDesertIsland(int32 Cx, int32 Cy, FProcDesertIsland& Out) const;
	mutable FRWLock FarLock;
	mutable TMap<uint64, TOptional<FProcPeak>> FarPeaks;
	mutable TMap<uint64, TOptional<FProcDesertIsland>> FarIslands;

	// The valleys, rivers and lakes, tile by tile.
	TSharedPtr<FProcLandTiles, ESPMode::ThreadSafe> LandTiles;
};
