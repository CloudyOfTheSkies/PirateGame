#include "ProcWorldGenerator.h"
#include "ProcLandTiles.h"
#include "EarthMap.h"
#include "OceanSettlements.h"
#include "Misc/ScopeRWLock.h"

#include "Async/ParallelFor.h"

DEFINE_LOG_CATEGORY_STATIC(LogProcWorld, Log, All);

namespace
{
	/** Smallest feature worth computing on this thread (see FProcDetailScope); 0 = everything. */
	thread_local double GMinFeatureM = 0.0;
	/** The land without its tiles on this thread (see FProcBroadScope). */
	thread_local bool GBroadOnly = false;

	/** True if a feature of this wavelength would show at the current sampling detail. */
	FORCEINLINE bool ShowsAt(double WavelengthM)
	{
		return WavelengthM >= 2.0 * GMinFeatureM;
	}

	/** How many octaves (halving from Lambda0) of a fractal are worth working out here (at least one). */
	FORCEINLINE int32 OctavesFor(double Lambda0, int32 Max)
	{
		int32 Count = 1;
		while (Count < Max && ShowsAt(Lambda0 / double(1 << Count)))
		{
			++Count;
		}
		return Count;
	}
}

FProcDetailScope::FProcDetailScope(double MinFeatureM) : Previous(GMinFeatureM)
{
	GMinFeatureM = MinFeatureM;
}

FProcDetailScope::~FProcDetailScope()
{
	GMinFeatureM = Previous;
}

double FProcDetailScope::Current()
{
	return GMinFeatureM;
}

FProcBroadScope::FProcBroadScope() : bPrevious(GBroadOnly)
{
	GBroadOnly = true;
}

FProcBroadScope::~FProcBroadScope()
{
	GBroadOnly = bPrevious;
}

bool FProcBroadScope::IsActive()
{
	return GBroadOnly;
}

namespace ProcWorldGen
{
	FORCEINLINE double SmoothStep(double A, double B, double X)
	{
		const double T = FMath::Clamp((X - A) / (B - A), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	}
	FORCEINLINE double Saturate(double X) { return FMath::Clamp(X, 0.0, 1.0); }

	/** Percentile (0..1) of an unsorted array (sorts a copy). */
	static float Percentile(TArray<float> Values, double P)
	{
		if (Values.Num() == 0)
		{
			return 0.f;
		}
		Values.Sort();
		const int32 Index = FMath::Clamp(int32(P * (Values.Num() - 1)), 0, Values.Num() - 1);
		return Values[Index];
	}

	/**
	 * Gully noise: wavy grooves that run straight down a slope, blended over a jittered grid so they start, stop and
	 * wander like real erosion gullies. P is in cells (one groove per cell), Down the downhill unit direction.
	 * Returns -1..1 (1 on a rib between grooves) and its gradient with respect to P.
	 */
	FORCEINLINE double GullyNoise(double Px, double Py, const FVector2D& Down, uint32 Seed, FVector2D& OutGrad)
	{
		const double Fx = FMath::FloorToDouble(Px), Fy = FMath::FloorToDouble(Py);
		const FVector2D Across(-Down.Y, Down.X);
		double V = 0.0, W = 0.0;
		FVector2D G(0.0, 0.0);
		for (int32 j = -2; j <= 2; ++j)
		{
			for (int32 i = -2; i <= 2; ++i)
			{
				const int32 Cx = int32(Fx) + i, Cy = int32(Fy) + j;
				const uint32 H = FProcNoise::Hash(uint32(Cx), uint32(Cy), Seed);
				const double Jx = Cx + 0.5 + (FProcNoise::HashToUnit(H) - 0.5) * 0.9;
				const double Jy = Cy + 0.5 + (FProcNoise::HashToUnit(H * 2654435761u + 1u) - 0.5) * 0.9;
				const double Dx = Px - Jx, Dy = Py - Jy;
				const double D2 = Dx * Dx + Dy * Dy;
				if (D2 >= 4.0)
				{
					continue; // outside the cell's reach (the window below is exactly zero there: no seams)
				}
				const double Window = 1.0 - D2 * 0.25;
				const double Wt = FMath::Exp(-D2 * 1.6) * Window * Window * Window;
				const double M = (Dx * Across.X + Dy * Across.Y) * 2.0 * PI;
				V += FMath::Cos(M) * Wt;
				G += Across * (-FMath::Sin(M) * 2.0 * PI * Wt);
				W += Wt;
			}
		}
		W = FMath::Max(W, 1e-6);
		OutGrad = G / W;
		return V / W;
	}

	/** Uniform cubic B-spline weights: smooth (C2) and never overshoots, so a carved trench stays a smooth valley. */
	FORCEINLINE void BSplineWeights(double T, double W[4])
	{
		const double T2 = T * T;
		const double T3 = T2 * T;
		const double U = 1.0 - T;
		W[0] = U * U * U / 6.0;
		W[1] = (3.0 * T3 - 6.0 * T2 + 4.0) / 6.0;
		W[2] = (-3.0 * T3 + 3.0 * T2 + 3.0 * T + 1.0) / 6.0;
		W[3] = T3 / 6.0;
	}
}

const TCHAR* FProcWorldGenerator::BiomeName(EProcBiome B)
{
	switch (B)
	{
	case EProcBiome::Ocean: return TEXT("Ocean");
	case EProcBiome::Beach: return TEXT("Beach");
	case EProcBiome::Forest: return TEXT("Forest");
	case EProcBiome::Grassland: return TEXT("Grassland");
	case EProcBiome::Desert: return TEXT("Desert");
	case EProcBiome::Mountain: return TEXT("Mountain");
	case EProcBiome::DesertIsland: return TEXT("Desert island");
	case EProcBiome::Hills: return TEXT("Hills");
	default: return TEXT("?");
	}
}

void FProcWorldGenerator::Initialize(const FProcWorldSettings& InSettings)
{
	using namespace ProcWorldGen;
	bInitialized = false;
	bContinentsReady = false;
	Settings = InSettings;
	Noise.Init(Settings.Seed);
	DetailNoise.Init(Settings.Seed * 7919 + 101);
	// The region square the coastline and the biomes are worked out on: the world itself, up to 100 km; a bigger world
	// is a planet whose islands go on past the region as an endless world's do.
	HalfSizeM = FMath::Min(double(Settings.WorldSizeKm), double(FProcWorldSettings::RegionSizeKm)) * 500.0;
	bPlanet = !Settings.bEndless && Settings.WorldSizeKm > FProcWorldSettings::RegionSizeKm + 0.5f;
	PlanetHalfM = bPlanet ? double(Settings.WorldSizeKm) * 500.0 : HalfSizeM;
	// The origin (where the player starts) is 35 to 55 degrees north, by the seed: the planet's middle, on the equator,
	// is that far south of it. A planet of 1,000 km and more has continents like the Earth's: it is twice as wide as it
	// is tall, so a degree of longitude is as long as one of latitude, its west and east edges cross as little land as
	// they can, and the start is a little off a coast (ChooseEarthStart).
	{
		FProcRandom R(FProcNoise::Hash(uint32(Settings.Seed), 0x57A7u));
		StartLatDeg = 35.0 + 20.0 * R.Unit();
	}
	StartLonDeg = 0.0;
	WestEdgeLonDeg = -180.0;
	bEarthContinents = bPlanet && Settings.WorldSizeKm >= 1000.f;
	LatitudeHalfM = bPlanet ? PlanetHalfM : double(FProcWorldSettings::DefaultWorldSizeKm) * 500.0;
	PlanetHalfYM = bEarthContinents ? PlanetHalfM * 2.0 : PlanetHalfM;
	LongitudeHalfM = bPlanet ? PlanetHalfYM : LatitudeHalfM;
	Continents.Reset();
	if (bEarthContinents)
	{
		Continents = MakeShared<FEarthLikeMap, ESPMode::ThreadSafe>();
		Continents->Build(Settings.Seed);
		ChooseEarthStart();
	}
	PlanetCenterXm = bPlanet ? -StartLatDeg / 90.0 * PlanetHalfM : 0.0;
	PlanetCenterYm = bEarthContinents ? (WestEdgeLonDeg + 180.0 - StartLonDeg) * MetresPerDeg() : 0.0;
	{
		FProcRandom R(FProcNoise::Hash(uint32(Settings.Seed), 0x3141u));
		WindAngle = R.Range(0.f, 2.f * PI);
	}

	// Calibrate the coastline: sample the raw "landness" field over the whole world and put sea level at the
	// percentile that leaves exactly OceanFraction of the area under water.
	constexpr int32 Grid = 512;
	TArray<float> Values;
	Values.SetNumUninitialized(Grid * Grid);
	TArray<uint8> Interior;
	Interior.SetNumZeroed(Grid * Grid);
	const double Step = (HalfSizeM * 2.0) / Grid;
	ParallelFor(Grid, [&](int32 Y)
	{
		for (int32 X = 0; X < Grid; ++X)
		{
			const double Xm = -HalfSizeM + (X + 0.5) * Step;
			const double Ym = -HalfSizeM + (Y + 0.5) * Step;
			Values[Y * Grid + X] = RawLandness(Xm, Ym);
			Interior[Y * Grid + X] = EdgeDistance(Xm, Ym) < 0.75 ? 1 : 0;
		}
	});

	Threshold = Percentile(Values, Settings.OceanFraction);
	LandScale = FMath::Max(Percentile(Values, 0.998) - Threshold, 0.01f);
	// Depth scale from the open sea between the islands (not the deep rim of the world).
	TArray<float> InteriorValues;
	for (int32 i = 0; i < Values.Num(); ++i)
	{
		if (Interior[i])
		{
			InteriorValues.Add(Values[i]);
		}
	}
	OceanScale = FMath::Max(Threshold - Percentile(InteriorValues, 0.3), 0.01f);

	int32 LandCount = 0;
	for (float V : Values)
	{
		LandCount += V > Threshold ? 1 : 0;
	}
	MeasuredLandFraction = float(LandCount) / float(Values.Num());

	// A planet's continents, now the sea level they rise out of is known (they stay out of the region square, so the
	// calibration above is the islands' alone).
	NumContinents = Continents.IsValid() ? Continents->GetContinentCount() : 0;
	bContinentsReady = bEarthContinents;

	// The range field's usual gradient on land (see ClimateRaw).
	{
		TArray<float> Grads;
		for (int32 Y = 0; Y < Grid; Y += 2)
		{
			for (int32 X = 0; X < Grid; X += 2)
			{
				if (Values[Y * Grid + X] > Threshold)
				{
					double A, M, H, R, G = 0.0;
					ClimateRaw(-HalfSizeM + (X + 0.5) * Step, -HalfSizeM + (Y + 0.5) * Step, A, M, H, R, nullptr, nullptr, &G);
					Grads.Add(float(G));
				}
			}
		}
		RangeGradFloor = Grads.Num() > 100 ? 0.5 * Percentile(Grads, 0.5) : 0.0;
	}

	// Biome mix: thresholds at percentiles of the land so the shares come out about the same for every seed:
	// desert ~13 %, mountain ranges ~14 %, hill country ~35 % of the rest, woods on ~45 % of the plains and hills.
	{
		TArray<float> Arid, Moist, Hill, Range;
		for (int32 Y = 0; Y < Grid; ++Y)
		{
			for (int32 X = 0; X < Grid; ++X)
			{
				if (Values[Y * Grid + X] <= Threshold)
				{
					continue;
				}
				double A, M, H, R;
				ClimateRaw(-HalfSizeM + (X + 0.5) * Step, -HalfSizeM + (Y + 0.5) * Step, A, M, H, R);
				Arid.Add(float(A));
				Moist.Add(float(M));
				Hill.Add(float(H));
				Range.Add(float(R));
			}
		}
		if (Arid.Num() > 100)
		{
			DesertLo = Percentile(Arid, 0.835);
			DesertHi = Percentile(Arid, 0.875);
			ForestLo = Percentile(Moist, 0.47);
			ForestHi = Percentile(Moist, 0.60);
			HillLo = Percentile(Hill, 0.36);
			HillHi = Percentile(Hill, 0.50);
			// The upper part of a range (mountain biome) reaches ~0.6 of its half width from the spine.
			RangeHalfWidthM = FMath::Clamp(Percentile(Range, 0.17) / 0.6, 3400.0, 4800.0);
		}
	}

	// Lone mountains: a few solitary peaks well inland, away from the ranges (most mountains stand in ranges).
	LonePeaks.Reset();
	PeakGrid = FMath::Max(1, FMath::CeilToInt32(2.0 * HalfSizeM / PeakCellM));
	PeakCellIndex.Init(-1, PeakGrid * PeakGrid);
	{
		FWriteScopeLock Lock(FarLock);
		FarPeaks.Reset();
		FarIslands.Reset();
	}
	for (int32 Cy = 0; Cy < PeakGrid; ++Cy)
	{
		for (int32 Cx = 0; Cx < PeakGrid; ++Cx)
		{
			FProcPeak P;
			if (MakeLonePeak(Cx, Cy, P))
			{
				PeakCellIndex[Cy * PeakGrid + Cx] = LonePeaks.Add(P);
			}
		}
	}

	// Desert islands: little sandy islands out in the open sea.
	DesertIslands.Reset();
	IslandGrid = FMath::Max(1, FMath::CeilToInt32(2.0 * HalfSizeM / IslandCellM));
	IslandCellIndex.Init(-1, IslandGrid * IslandGrid);
	for (int32 Cy = 0; Cy < IslandGrid; ++Cy)
	{
		for (int32 Cx = 0; Cx < IslandGrid; ++Cx)
		{
			FProcDesertIsland I;
			if (MakeDesertIsland(Cx, Cy, I))
			{
				IslandCellIndex[Cy * IslandGrid + Cx] = DesertIslands.Add(I);
			}
		}
	}

	// The valleys, rivers and lakes, worked out tile by tile as the land is asked for; the tiles within 30 km of the start
	// now, all at once (the start, its view and the nearest settlements are chosen from them).
	LandTiles = MakeShared<FProcLandTiles, ESPMode::ThreadSafe>(*this);
	{
		const double T0 = FPlatformTime::Seconds();
		LandTiles->Prewarm(0.0, 0.0, 30000.0);
		UE_LOG(LogProcWorld, Display, TEXT("Land tiles round the start: %d in %.2f s"), LandTiles->NumTiles(), FPlatformTime::Seconds() - T0);
	}
	ChooseSpawn();

	// The land share of the whole planet, continents and islands (for the log).
	PlanetLandFraction = MeasuredLandFraction;
	if (bPlanet)
	{
		constexpr int32 PG = 256;
		const int32 PGY = bEarthContinents ? PG * 2 : PG;
		TArray<uint8> IsLand;
		IsLand.SetNumZeroed(PG * PGY);
		const double PStep = PlanetHalfM * 2.0 / PG;
		ParallelFor(PGY, [&](int32 Y)
		{
			for (int32 X = 0; X < PG; ++X)
			{
				IsLand[Y * PG + X] = RawLandness(PlanetCenterXm - PlanetHalfM + (X + 0.5) * PStep, PlanetCenterYm - PlanetHalfYM + (Y + 0.5) * PStep) > Threshold ? 1 : 0;
			}
		});
		int32 Count = 0;
		for (uint8 V : IsLand)
		{
			Count += V;
		}
		PlanetLandFraction = float(Count) / float(PG * PGY);
	}
	// The hamlets, villages, towns and cities (worked out as they are asked for: see OceanSettlements.h).
	Settlements = MakeShared<FOceanSettlementMap, ESPMode::ThreadSafe>(*this);
	bInitialized = true;
}

void FProcWorldGenerator::ChooseEarthStart()
{
	using namespace ProcWorldGen;
	// Somewhere at sea 15 to 60 km off a coast, between 35 and 55 degrees north, out of the inland seas and away from
	// the planet's edges (the seed picks; the first spot that fits). The edges go where the fewest land masses are cut.
	const double Scale = PlanetHalfM / 6371000.0;
	const double Lat0 = StartLatDeg;
	FProcRandom R(FProcNoise::Hash(uint32(Settings.Seed), 0xEA27u));
	WestEdgeLonDeg = Continents->GetQuietestMeridian();
	for (int32 Try = 0; Try < 20000; ++Try)
	{
		const double Lat = Try < 6000 ? FMath::Clamp(Lat0 + (R.Unit() - 0.5) * 4.0, 35.0, 55.0) : 35.0 + 20.0 * R.Unit();
		const double Lon = -180.0 + 360.0 * R.Unit();
		const double EdgeGap = FMath::Abs(FMath::Fmod(Lon - WestEdgeLonDeg + 540.0, 360.0) - 180.0);
		if (EdgeGap < 30.0 || Continents->IsInlandSea(Lat, Lon))
		{
			continue;
		}
		const double Inside = Continents->InsideDeg(Lat, Lon) * MetresPerDeg();
		if (Inside > -15000.0 * Scale || Inside < -60000.0 * Scale)
		{
			continue;
		}
		// The same with the coast's own wiggles (ContinentInsideM, from the origin there).
		StartLatDeg = Lat;
		StartLonDeg = Lon;
		const double Here = ContinentInsideM(0.0, 0.0, false);
		if (Here < -12000.0 * Scale && Here > -70000.0 * Scale)
		{
			break;
		}
		// (Hardly ever: a world with no coast at those latitudes starts in the open sea, in the middle.)
		StartLonDeg = WestEdgeLonDeg + 180.0;
	}
	// East of the west edge, within the 360 degrees round from it.
	StartLonDeg = WestEdgeLonDeg + FMath::Fmod(FMath::Fmod(StartLonDeg - WestEdgeLonDeg, 360.0) + 360.0, 360.0);
}

bool FProcWorldGenerator::FindContinentShoreM(double FromXm, double FromYm, double& OutXm, double& OutYm) const
{
	if (!Continents.IsValid())
	{
		return false;
	}
	// The nearest point a little inside a coast on the planet (a quarter-degree search of the map), then out from
	// there along the way from the start point until there is dry land a couple of km in.
	const double MPD = MetresPerDeg();
	FVector2D Best(0.0, 0.0);
	double BestD = -1.0;
	for (double Lat = -89.875; Lat < 90.0; Lat += 0.25)
	{
		const double Xm = (Lat - StartLatDeg) * MPD;
		for (double Lon = WestEdgeLonDeg + 0.125; Lon < WestEdgeLonDeg + 360.0; Lon += 0.25)
		{
			const double Ym = (Lon - StartLonDeg) * MPD;
			const double Ymw = Ym + (Ym < PlanetCenterYm - PlanetHalfYM ? 360.0 * MPD : (Ym > PlanetCenterYm + PlanetHalfYM ? -360.0 * MPD : 0.0));
			const double D = FMath::Square(Xm - FromXm) + FMath::Square(Ymw - FromYm);
			if (BestD >= 0.0 && D >= BestD)
			{
				continue;
			}
			const double In = Continents->InsideDeg(Lat, Lon);
			if (In > 0.08 && In < 0.6 && PlanetEdgeDistance(Xm, Ymw) < 0.95)
			{
				Best = FVector2D(Xm, Ymw);
				BestD = D;
			}
		}
	}
	if (BestD < 0.0)
	{
		return false;
	}
	const FVector2D From(FromXm, FromYm);
	const FVector2D Dir = (Best - From).GetSafeNormal();
	const double Far = FVector2D::Distance(From, Best);
	for (double Rr = FMath::Max(Far - 150000.0, 0.0); Rr < Far + 150000.0; Rr += 2000.0)
	{
		const FVector2D P = From + Dir * Rr;
		if (ContinentInsideM(P.X, P.Y) > 2000.0 && RawLandness(P.X, P.Y) > Threshold + 0.05f * LandScale)
		{
			OutXm = P.X;
			OutYm = P.Y;
			return true;
		}
	}
	OutXm = Best.X;
	OutYm = Best.Y;
	return true;
}

double FProcWorldGenerator::ContinentInsideM(double Xm, double Ym, bool bFade) const
{
	using namespace ProcWorldGen;
	if (!Continents.IsValid())
	{
		return -1e9;
	}
	const double Scale = PlanetHalfM / 6371000.0;
	// The coasts, made more ragged: bays, headlands and coves, warped at three scales.
	const double F1 = 1.0 / (420000.0 * Scale), F2 = 1.0 / (110000.0 * Scale), F3 = 1.0 / (28000.0 * Scale);
	const double Wx = Xm + Scale * (55000.0 * Noise.Fbm2(Xm * F1 + 3.1, Ym * F1 - 7.7, 3) + 16000.0 * Noise.Fbm2(Xm * F2 - 12.4, Ym * F2 + 4.6, 3)
		+ 5000.0 * Noise.Fbm2(Xm * F3 + 9.9, Ym * F3 + 1.7, 2));
	const double Wy = Ym + Scale * (55000.0 * Noise.Fbm2(Xm * F1 - 15.2, Ym * F1 + 2.9, 3) + 16000.0 * Noise.Fbm2(Xm * F2 + 6.8, Ym * F2 - 9.3, 3)
		+ 5000.0 * Noise.Fbm2(Xm * F3 - 4.4, Ym * F3 - 13.6, 2));
	const double MPD = MetresPerDeg();
	double Dm = Continents->InsideDeg(FMath::Clamp(StartLatDeg + Wx / MPD, -90.0, 90.0), StartLonDeg + Wy / MPD) * MPD;
	// The start's own island stays an island (the coast is never closer than a dozen km to it).
	if (bFade)
	{
		Dm -= (1.0 - SmoothStep(6000.0, 12000.0, FMath::Sqrt(Xm * Xm + Ym * Ym))) * 60000.0;
	}
	return Dm;
}

float FProcWorldGenerator::PalmClimate(double Xcm) const
{
	using namespace ProcWorldGen;
	return float(1.0 - SmoothStep(23.0, 30.0, FMath::Abs(GetLatitudeDeg(Xcm))));
}

float FProcWorldGenerator::MeanTempC(double Xcm, double HeightM) const
{
	// The Earth's yearly means at sea level, latitude by latitude (degrees, C).
	static const float Lat[] = { 0.f, 15.f, 25.f, 35.f, 45.f, 55.f, 65.f, 75.f, 90.f };
	static const float Temp[] = { 27.f, 26.5f, 23.f, 17.f, 11.f, 4.5f, -2.f, -12.f, -25.f };
	const float A = float(FMath::Min(FMath::Abs(GetLatitudeDeg(Xcm)), 90.0));
	int32 i = 0;
	while (i < UE_ARRAY_COUNT(Lat) - 2 && A > Lat[i + 1])
	{
		++i;
	}
	const float T = FMath::Lerp(Temp[i], Temp[i + 1], FMath::Clamp((A - Lat[i]) / (Lat[i + 1] - Lat[i]), 0.f, 1.f));
	return T - 0.0065f * float(FMath::Max(HeightM, 0.0));
}

const TCHAR* FProcWorldGenerator::ClimateName(float TempC)
{
	return TempC >= TropicalMinC ? TEXT("Tropical") : (TempC >= WarmMinC ? TEXT("Warm") : (TempC >= TemperateMinC ? TEXT("Temperate") : (TempC >= -6.f ? TEXT("Cold") : TEXT("Polar"))));
}

double FProcWorldGenerator::PolarSnow(double Xm, double Ym) const
{
	using namespace ProcWorldGen;
	if (!IsOpen())
	{
		return 0.0;
	}
	// A ragged line round about 62 to 66 degrees (wandering hundreds of km).
	if (FMath::Abs(GetLatitudeDeg(Xm * 100.0)) < 58.5)
	{
		return 0.0;
	}
	const double Lat = FMath::Abs(GetLatitudeDeg(Xm * 100.0)) + 2.5 * Noise.Fbm2(Xm / 260000.0 + 4.4, Ym / 260000.0 - 8.1, 3)
		+ 0.4 * DetailNoise.Fbm2(Xm / 4000.0 - 1.3, Ym / 4000.0 + 6.6, 2);
	return SmoothStep(62.0, 66.0, Lat);
}

double FProcWorldGenerator::SeaIceM(double Xm, double Ym) const
{
	using namespace ProcWorldGen;
	if (!IsOpen())
	{
		return -1.0;
	}
	// The pack ice: solid past about 75 degrees, broken into floes towards its edge at 68 or so.
	if (FMath::Abs(GetLatitudeDeg(Xm * 100.0)) < 64.5)
	{
		return -1.0;
	}
	const double Lat = FMath::Abs(GetLatitudeDeg(Xm * 100.0)) + 2.0 * Noise.Fbm2(Xm / 300000.0 - 6.2, Ym / 300000.0 + 1.9, 3);
	if (Lat < 67.0)
	{
		return -1.0;
	}
	const double Solid = SmoothStep(67.0, 75.0, Lat);
	// Floes a few hundred metres across with leads of open water between them, fewer and smaller towards the edge.
	const double Floe = Noise.Fbm2(Xm / 700.0 + 2.3, Ym / 700.0 - 5.1, 3) + 0.35 * DetailNoise.Fbm2(Xm / 160.0, Ym / 160.0, 2);
	if (Floe + Solid * 1.6 - 0.8 < 0.0)
	{
		return -1.0;
	}
	// A metre or so out of the water, a little uneven (pressure ridges here and there).
	return 1.1 + 0.25 * DetailNoise.Fbm2(Xm / 45.0 + 7.7, Ym / 45.0 - 2.2, 2) + 0.9 * FMath::Max(DetailNoise.Ridged2(Xm / 300.0 - 3.3, Ym / 300.0 + 9.1, 2) - 0.75, 0.0);
}

bool FProcWorldGenerator::MakeLonePeak(int32 Cx, int32 Cy, FProcPeak& Out) const
{
	using namespace ProcWorldGen;
	{
		{
			FProcRandom Rng(FProcNoise::Hash(uint32(Settings.Seed), uint32(Cx), uint32(Cy), 0x9EA4u));
			if (Rng.Unit() > 0.75f)
			{
				return false;
			}
			for (int32 Try = 0; Try < 12; ++Try)
			{
				const FVector2D C(-HalfSizeM + (Cx + 0.25 + 0.5 * Rng.Unit()) * PeakCellM, -HalfSizeM + (Cy + 0.25 + 0.5 * Rng.Unit()) * PeakCellM);
				// Broad enough to stand as a massif rather than a needle.
				const float Radius = Rng.Range(2400.f, 3600.f);
				const int32 Ridges = Rng.RangeInt(3, 5);
				const float RidgePhase = Rng.Range(0.f, 2.f * PI);
				const float ShoulderAngle = RidgePhase + (Rng.RangeInt(0, Ridges - 1) * 2.f * PI) / Ridges; // along one of the ridges
				const float ShoulderDist = Rng.Range(0.3f, 0.42f);
				const double S = (double(RawLandness(C.X, C.Y)) - Threshold) / LandScale;
				// (Never on the gentle island in the middle of the world.)
				if (S < 0.06 || GetRangeWeight(C.X * 100.0, C.Y * 100.0) > 0.2f || C.Size() < CentralIslandRadiusM * (HalfSizeM / 50000.0) * 1.3 + Radius)
				{
					continue;
				}
				// The whole mountain stands on land, clear of the ranges.
				bool bOk = true;
				for (int32 k = 0; k < 8 && bOk; ++k)
				{
					const double A = k * PI / 4.0;
					const double Px = C.X + FMath::Cos(A) * Radius * 0.6, Py = C.Y + FMath::Sin(A) * Radius * 0.6;
					bOk = (double(RawLandness(Px, Py)) - Threshold) / LandScale > 0.0 && GetRangeWeight(Px * 100.0, Py * 100.0) < 0.45f;
				}
				if (bOk)
				{
					Out.Center = C;
					Out.Radius = Radius;
					Out.Ridges = Ridges;
					Out.RidgePhase = RidgePhase;
					Out.Shoulder = FVector2D(FMath::Cos(ShoulderAngle), FMath::Sin(ShoulderAngle)) * ShoulderDist;
					return true;
				}
			}
		}
	}
	return false;
}

bool FProcWorldGenerator::MakeDesertIsland(int32 Cx, int32 Cy, FProcDesertIsland& Out) const
{
	FProcRandom Rng(FProcNoise::Hash(uint32(Settings.Seed), uint32(Cx), uint32(Cy), 0xD15Eu));
	if (Rng.Unit() > 0.38f)
	{
		return false;
	}
	const FVector2D C(-HalfSizeM + (Cx + 0.08 + 0.84 * Rng.Unit()) * IslandCellM, -HalfSizeM + (Cy + 0.08 + 0.84 * Rng.Unit()) * IslandCellM);
	if ((!IsOpen() && EdgeDistance(C.X, C.Y) > 0.86) || (bPlanet && PlanetEdgeDistance(C.X, C.Y) > 0.96))
	{
		return false;
	}
	auto SeaS = [&](double X, double Y) { return (double(Threshold) - RawLandness(X, Y)) / OceanScale; };
	bool bOpenSea = SeaS(C.X, C.Y) > 0.12;
	for (int32 k = 0; k < 8 && bOpenSea; ++k)
	{
		const double A = k * PI / 4.0;
		bOpenSea = SeaS(C.X + FMath::Cos(A) * 2500.0, C.Y + FMath::Sin(A) * 2500.0) > 0.05;
	}
	if (!bOpenSea)
	{
		return false;
	}
	Out.Center = C;
	Out.Radius = Rng.Range(70.f, 210.f);
	Out.Height = Rng.Range(2.2f, 4.5f);
	Out.Seed = Rng.NextUInt();
	return true;
}

bool FProcWorldGenerator::FindLonePeak(int32 Cx, int32 Cy, FProcPeak& Out) const
{
	if (Cx >= 0 && Cy >= 0 && Cx < PeakGrid && Cy < PeakGrid)
	{
		const int32 Index = PeakCellIndex[Cy * PeakGrid + Cx];
		if (Index >= 0)
		{
			Out = LonePeaks[Index];
		}
		return Index >= 0;
	}
	if (!IsOpen())
	{
		return false;
	}
	const uint64 Key = (uint64(uint32(Cx)) << 32) | uint64(uint32(Cy));
	{
		FReadScopeLock Lock(FarLock);
		if (const TOptional<FProcPeak>* Found = FarPeaks.Find(Key))
		{
			if (Found->IsSet())
			{
				Out = Found->GetValue();
			}
			return Found->IsSet();
		}
	}
	FProcPeak P;
	const bool bHas = MakeLonePeak(Cx, Cy, P);
	FWriteScopeLock Lock(FarLock);
	FarPeaks.Add(Key, bHas ? TOptional<FProcPeak>(P) : TOptional<FProcPeak>());
	if (bHas)
	{
		Out = P;
	}
	return bHas;
}

bool FProcWorldGenerator::FindDesertIsland(int32 Cx, int32 Cy, FProcDesertIsland& Out) const
{
	if (Cx >= 0 && Cy >= 0 && Cx < IslandGrid && Cy < IslandGrid)
	{
		const int32 Index = IslandCellIndex[Cy * IslandGrid + Cx];
		if (Index >= 0)
		{
			Out = DesertIslands[Index];
		}
		return Index >= 0;
	}
	if (!IsOpen())
	{
		return false;
	}
	const uint64 Key = (uint64(uint32(Cx)) << 32) | uint64(uint32(Cy));
	{
		FReadScopeLock Lock(FarLock);
		if (const TOptional<FProcDesertIsland>* Found = FarIslands.Find(Key))
		{
			if (Found->IsSet())
			{
				Out = Found->GetValue();
			}
			return Found->IsSet();
		}
	}
	FProcDesertIsland I;
	const bool bHas = MakeDesertIsland(Cx, Cy, I);
	FWriteScopeLock Lock(FarLock);
	FarIslands.Add(Key, bHas ? TOptional<FProcDesertIsland>(I) : TOptional<FProcDesertIsland>());
	if (bHas)
	{
		Out = I;
	}
	return bHas;
}

float FProcWorldGenerator::RawLandness(double Xm, double Ym) const
{
	using namespace ProcWorldGen;
	// An archipelago: many separate islands of all sizes rather than one or two big land masses. Big features scale
	// with the world so a smaller world still gets several islands.
	const double Scale = HalfSizeM / 50000.0;
	// Warped first, so the outlines get bays, capes and wandering coasts instead of ellipses.
	const double WarpF = 1.0 / (7000.0 * Scale);
	const double WarpF2 = 1.0 / 2200.0;
	const double Wx = Xm + 3800.0 * Scale * Noise.Fbm2(Xm * WarpF + 11.3, Ym * WarpF + 7.1, 3) + 700.0 * Noise.Fbm2(Xm * WarpF2 - 5.5, Ym * WarpF2 + 2.4, 2);
	const double Wy = Ym + 3800.0 * Scale * Noise.Fbm2(Xm * WarpF - 3.7, Ym * WarpF + 21.9, 3) + 700.0 * Noise.Fbm2(Xm * WarpF2 + 8.1, Ym * WarpF2 - 6.6, 2);

	// At most one island per cell: round or long, at any angle, most of them small and a few big. The value is
	// roughly how far inside the island's outline the point is (in units of 8 km), so a big island rises further
	// above the sea line than a small one; islands that touch blend smoothly instead of leaving a crease.
	const double Cell = 13000.0 * Scale;
	const int32 Cx0 = FMath::FloorToInt32((Wx + HalfSizeM) / Cell);
	const int32 Cy0 = FMath::FloorToInt32((Wy + HalfSizeM) / Cell);
	constexpr double K = 7.0;
	double SumExp = 0.0;
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			const int32 Cx = Cx0 + Dx, Cy = Cy0 + Dy;
			FProcRandom R(FProcNoise::Hash(uint32(Settings.Seed), uint32(Cx), uint32(Cy), 0x15A1Du));
			if (R.Unit() > 0.8f)
			{
				continue;
			}
			const double Ix = -HalfSizeM + (Cx + 0.2 + 0.6 * R.Unit()) * Cell;
			const double Iy = -HalfSizeM + (Cy + 0.2 + 0.6 * R.Unit()) * Cell;
			const double Radius = (2200.0 + 6800.0 * FMath::Pow(double(R.Unit()), 1.7)) * Scale;
			const double Aspect = 1.0 + 1.3 * R.Unit();
			const double Angle = R.Unit() * PI;
			const double Px = Wx - Ix, Py = Wy - Iy;
			const double U = Px * FMath::Cos(Angle) + Py * FMath::Sin(Angle);
			const double V = (-Px * FMath::Sin(Angle) + Py * FMath::Cos(Angle)) * Aspect;
			const double Value = (Radius - FMath::Sqrt(U * U + V * V)) / (8000.0 * Scale);
			SumExp += FMath::Exp(K * FMath::Max(Value, -3.0));
		}
	}
	// Every world has an island right in the middle, where the player starts. Its outline is warped only gently (not
	// with the big warp above, which would push it kilometres off the centre).
	{
		const double Value = (CentralIslandRadiusM * Scale - CentralDistM(Xm, Ym)) / (8000.0 * Scale);
		SumExp += FMath::Exp(K * FMath::Max(Value, -3.0));
	}
	double L = SumExp > 0.0 ? FMath::Loge(SumExp) / K : -3.0;
	// A planet's continents: great land masses rising out of the sea on shallow shelves, then falling away to the deep.
	if (bContinentsReady)
	{
		const double CS = FMath::Clamp(PlanetHalfM / 6371000.0, 0.15, 1.0);
		const double Dm = ContinentInsideM(Xm, Ym);
		// Islands gather on the shelves off the continents and thin out in the open ocean (never round the start).
		const double Off = -Dm;
		const double Fade = FMath::Clamp(PlanetHalfM / 6371000.0 * 4.0, 0.3, 1.0);
		const double NearStart = SmoothStep(80000.0 * Fade, 200000.0 * Fade, FMath::Sqrt(Xm * Xm + Ym * Ym));
		// Out in the open ocean only scattered island groups (like the Pacific's), with empty sea between them.
		const double Groups = SmoothStep(0.12, 0.42, Noise.Fbm2(Xm / (900000.0 * CS) + 17.3, Ym / (900000.0 * CS) - 5.8, 3));
		L += (0.10 * (1.0 - SmoothStep(300000.0 * CS, 700000.0 * CS, Off)) - SmoothStep(150000.0 * CS, 550000.0 * CS, Off) * (0.42 - 0.34 * Groups)) * NearStart;
		if (Dm > -500000.0 * CS)
		{
			double Lc;
			if (Dm >= 0.0)
			{
				// Low near the coast, rising inland to uplands and lowlands (with the ranges and hills on top as on any land).
				Lc = Threshold + LandScale * (0.62 * FMath::Tanh(Dm / (45000.0 * CS))
					+ 0.22 * Noise.Fbm2(Xm / (420000.0 * CS) - 2.7, Ym / (420000.0 * CS) + 6.1, 3) * SmoothStep(0.0, 150000.0 * CS, Dm));
			}
			else
			{
				Lc = Threshold - OceanScale * (0.22 * SmoothStep(0.0, 50000.0 * CS, Off) + 3.0 * SmoothStep(70000.0 * CS, 400000.0 * CS, Off));
			}
			L = FMath::Loge(FMath::Exp(K * L) + FMath::Exp(K * Lc)) / K;
		}
	}
	// Lumps and dents: extra islets off the coasts, lagoons and peninsulas.
	L += 0.24 * Noise.Fbm2(Wx / (5000.0 * Scale) + 5.2, Wy / (5000.0 * Scale) - 1.3, 4);
	L += 0.09 * Noise.Fbm2(Wx / 1800.0 - 9.1, Wy / 1800.0 + 3.3, 3);

	// Keep the rim of the world ocean (rounded-square falloff so the deep rim doesn't look boxy). An endless world
	// has no rim; a planet's is the last couple of hundred km round its poles and its east and west edges.
	if (bPlanet)
	{
		L -= SmoothStep(0.97, 0.995, PlanetEdgeDistance(Xm, Ym)) * 1.6;
	}
	else if (!Settings.bEndless)
	{
		L -= SmoothStep(0.78, 0.97, EdgeDistance(Xm, Ym)) * 1.6;
	}
	return float(L);
}

double FProcWorldGenerator::PlanetEdgeDistance(double Xm, double Ym) const
{
	const double Ax = FMath::Abs(Xm - PlanetCenterXm) / PlanetHalfM;
	const double Ay = FMath::Abs(Ym - PlanetCenterYm) / PlanetHalfYM;
	const double Ax2 = Ax * Ax;
	const double Ay2 = Ay * Ay;
	return FMath::Pow(Ax2 * Ax2 + Ay2 * Ay2, 0.25);
}

double FProcWorldGenerator::GetTerrainHalfSizeCm() const
{
	if (!BuildsRoundPlayer())
	{
		return HalfSizeM * 100.0;
	}
	// The region square doubled until it holds the whole planet (the same finest chunks as an endless world: 64 times
	// the region holds an Earth-sized planet's northern half, 256 times all of it).
	const double Need = bPlanet ? FMath::Max(FMath::Abs(PlanetCenterXm) + PlanetHalfM, FMath::Abs(PlanetCenterYm) + PlanetHalfYM) : HalfSizeM * 64.0;
	double Half = HalfSizeM;
	while (Half < Need * 0.999)
	{
		Half *= 2.0;
	}
	return Half * 100.0;
}

double FProcWorldGenerator::GetLatitudeDeg(double Xcm) const
{
	const double Xm = Xcm * 0.01;
	const double Lat = BuildsRoundPlayer() ? StartLatDeg + Xm / LatitudeHalfM * 90.0 : StartLatDeg + Xm / HalfSizeM * 45.0;
	return FMath::Clamp(Lat, -90.0, 90.0);
}

double FProcWorldGenerator::GetXAtLatitudeCm(double LatDeg) const
{
	return (BuildsRoundPlayer() ? (LatDeg - StartLatDeg) / 90.0 * LatitudeHalfM : (LatDeg - StartLatDeg) / 45.0 * HalfSizeM) * 100.0;
}

double FProcWorldGenerator::GetEquatorXcm() const
{
	return GetXAtLatitudeCm(0.0);
}

double FProcWorldGenerator::GetLongitudeDeg(double Ycm) const
{
	double Lon = Ycm * 0.01 / (BuildsRoundPlayer() ? LongitudeHalfM : HalfSizeM) * 180.0;
	if (bEarthContinents)
	{
		// (The longitude round the globe: the world's west edge is somewhere out at sea, so it goes past 180 east and comes round.)
		Lon = FMath::Fmod(StartLonDeg + Lon + 540.0, 360.0);
		return (Lon < 0.0 ? Lon + 360.0 : Lon) - 180.0;
	}
	if (!Settings.bEndless)
	{
		return FMath::Clamp(Lon, -180.0, 180.0);
	}
	// (Round an endless world, the longitudes come round again.)
	Lon = FMath::Fmod(Lon + 180.0, 360.0);
	return (Lon < 0.0 ? Lon + 360.0 : Lon) - 180.0;
}

bool FProcWorldGenerator::GetWorldBoundsCm(FVector2D& OutMin, FVector2D& OutMax) const
{
	if (Settings.bEndless)
	{
		return false;
	}
	if (bPlanet)
	{
		OutMin = FVector2D(PlanetCenterXm - PlanetHalfM, PlanetCenterYm - PlanetHalfYM) * 100.0;
		OutMax = FVector2D(PlanetCenterXm + PlanetHalfM, PlanetCenterYm + PlanetHalfYM) * 100.0;
	}
	else
	{
		OutMin = FVector2D(-HalfSizeM, -HalfSizeM) * 100.0;
		OutMax = FVector2D(HalfSizeM, HalfSizeM) * 100.0;
	}
	return true;
}

void FProcWorldGenerator::ClampToWorld(double& Xcm, double& Ycm, double MarginCm) const
{
	FVector2D Min, Max;
	if (GetWorldBoundsCm(Min, Max))
	{
		Xcm = FMath::Clamp(Xcm, Min.X + MarginCm, Max.X - MarginCm);
		Ycm = FMath::Clamp(Ycm, Min.Y + MarginCm, Max.Y - MarginCm);
	}
}

FString FProcWorldGenerator::FormatLatLong(double Xcm, double Ycm) const
{
	auto Part = [](double Deg, TCHAR Pos, TCHAR Neg)
	{
		const double A = FMath::Abs(Deg);
		int32 D = FMath::FloorToInt32(A);
		int32 M = FMath::RoundToInt32((A - D) * 60.0);
		if (M == 60)
		{
			++D;
			M = 0;
		}
		return FString::Printf(TEXT("%d %02d'%c"), D, M, Deg >= 0.0 ? Pos : Neg);
	};
	return Part(GetLatitudeDeg(Xcm), TEXT('N'), TEXT('S')) + TEXT("  ") + Part(GetLongitudeDeg(Ycm), TEXT('E'), TEXT('W'));
}

float FProcWorldGenerator::MapHeightM(double Xcm, double Ycm) const
{
	// The islands' outlines (as the coast is calibrated on), scaled roughly to their heights: enough for a chart.
	const double Xm = Xcm * 0.01, Ym = Ycm * 0.01;
	const double L = double(RawLandness(Xm, Ym)) - Threshold;
	if (L >= 0.0)
	{
		return float(FMath::Min(L / LandScale, 1.0) * Settings.MountainHeightM * 0.6 + 1.0);
	}
	return float(-FMath::Min(-L / OceanScale, 1.0) * Settings.AbyssDepthM);
}

double FProcWorldGenerator::CentralDistM(double Xm, double Ym) const
{
	// A wobbly coast, a little longer than it is wide, at an angle of the seed's.
	const double Qx = Xm + 520.0 * Noise.Fbm2(Xm / 1900.0 + 41.3, Ym / 1900.0 - 17.9, 3) + 120.0 * Noise.Fbm2(Xm / 450.0 - 2.6, Ym / 450.0 + 8.4, 2);
	const double Qy = Ym + 520.0 * Noise.Fbm2(Xm / 1900.0 - 23.1, Ym / 1900.0 + 33.7, 3) + 120.0 * Noise.Fbm2(Xm / 450.0 + 6.2, Ym / 450.0 - 1.5, 2);
	const double Angle = double(FProcNoise::Hash(uint32(Settings.Seed), 0xCE47u) % 1000u) * (PI / 1000.0);
	const double U = Qx * FMath::Cos(Angle) + Qy * FMath::Sin(Angle);
	const double V = (-Qx * FMath::Sin(Angle) + Qy * FMath::Cos(Angle)) * 1.25;
	return FMath::Sqrt(U * U + V * V);
}

double FProcWorldGenerator::EdgeDistance(double Xm, double Ym) const
{
	const double Ax = FMath::Abs(Xm) / HalfSizeM;
	const double Ay = FMath::Abs(Ym) / HalfSizeM;
	const double Ax2 = Ax * Ax;
	const double Ay2 = Ay * Ay;
	return FMath::Pow(Ax2 * Ax2 + Ay2 * Ay2, 0.25);
}

// ------------------------------------------------------------------------------------------------
// Land
// ------------------------------------------------------------------------------------------------

float FProcWorldGenerator::GetRangeWeight(double Xcm, double Ycm) const
{
	using namespace ProcWorldGen;
	const double Xm = Xcm * 0.01, Ym = Ycm * 0.01;
	double A, M, Hn, R;
	ClimateRaw(Xm, Ym, A, M, Hn, R);
	const double S = (double(RawLandness(Xm, Ym)) - Threshold) / LandScale;
	const double CentralR = CentralIslandRadiusM * (HalfSizeM / 50000.0);
	const double Central = 1.0 - SmoothStep(0.75 * CentralR, 1.3 * CentralR, CentralDistM(Xm, Ym));
	return float(Saturate(1.0 - R / RangeHalfWidthM) * SmoothStep(0.06, 0.32, S) * (1.0 - Central));
}

void FProcWorldGenerator::ClimateRaw(double Xm, double Ym, double& Arid, double& Moist, double& Hill, double& RangeDist, FVector2D* OutRangeAway, double* OutRangeSide, double* OutRangeGrad) const
{
	double R0, Gx, Gy;
	ClimateFields(Xm, Ym, Arid, Moist, Hill, R0, Gx, Gy);
	RangeFromField(R0, Gx, Gy, RangeDist, OutRangeAway, OutRangeSide, OutRangeGrad);
}

void FProcWorldGenerator::RangeFromField(double R0, double Gx, double Gy, double& RangeDist, FVector2D* OutRangeAway, double* OutRangeSide, double* OutRangeGrad) const
{
	const double GLen = FMath::Max(FMath::Sqrt(Gx * Gx + Gy * Gy), 1e-9);
	// Midway between two ranges the field levels out and value over gradient shoots up (the foot of the range
	// came out as a wall there), so the gradient never counts as less than about half its usual size.
	RangeDist = FMath::Abs(R0) / FMath::Sqrt(GLen * GLen + RangeGradFloor * RangeGradFloor);
	if (OutRangeGrad)
	{
		*OutRangeGrad = GLen;
	}
	if (OutRangeAway)
	{
		// Moving along the field's gradient takes it further from zero on the positive side, nearer on the other.
		*OutRangeAway = FVector2D(Gx, Gy) / GLen * (R0 >= 0.0 ? 1.0 : -1.0);
	}
	if (OutRangeSide)
	{
		*OutRangeSide = R0 >= 0.0 ? 1.0 : -1.0;
	}
}

void FProcWorldGenerator::ClimateFields(double Xm, double Ym, double& Arid, double& Moist, double& Hill, double& R0Out, double& GxOut, double& GyOut) const
{
	// Warped so the regions get irregular outlines instead of round blobs.
	const double Wx = Xm + 2600.0 * Noise.Fbm2(Xm / 8000.0 + 31.7, Ym / 8000.0 - 8.3, 2);
	const double Wy = Ym + 2600.0 * Noise.Fbm2(Xm / 8000.0 - 14.2, Ym / 8000.0 + 27.5, 2);
	Arid = Noise.Fbm2(Wx / 24000.0 + 61.3, Wy / 24000.0 - 44.1, 3);
	Moist = Noise.Fbm2(Wx / 6500.0 - 23.9, Wy / 6500.0 + 71.2, 3) - 0.5 * Arid;
	Hill = Noise.Fbm2(Wx / 9000.0 + 5.5, Wy / 9000.0 + 90.1, 3);
	// Mountain ranges follow the winding zero lines of a broad noise field: long chains of peaks. Value over
	// gradient is the distance to the line, so every range gets the same width however the field varies. The
	// gradient is measured over a broad span and the winding is gentle, so that distance grows steadily away from the
	// line: where it jumped ahead (a sharp local change in the gradient) the flank of the range became a wall.
	auto RangeField = [this](double X, double Y)
	{
		const double Rx = X + 900.0 * Noise.Fbm2(X / 8000.0 - 2.9, Y / 8000.0 + 8.1, 2);
		const double Ry = Y + 900.0 * Noise.Fbm2(X / 8000.0 + 9.4, Y / 8000.0 - 6.6, 2);
		return double(Noise.Fbm2(Rx / 22000.0 + 17.0, Ry / 22000.0 - 3.0, 2));
	};
	constexpr double Hd = 600.0;
	R0Out = RangeField(Xm, Ym);
	GxOut = (RangeField(Xm + Hd, Ym) - RangeField(Xm - Hd, Ym)) / (2.0 * Hd);
	GyOut = (RangeField(Xm, Ym + Hd) - RangeField(Xm, Ym - Hd)) / (2.0 * Hd);
}

double FProcWorldGenerator::Gully(double Px, double Py, const FVector2D& Down, uint32 Salt, FVector2D& OutGrad) const
{
	using namespace ProcWorldGen;
	return GullyNoise(Px, Py, Down, uint32(Settings.Seed) * 31u + Salt, OutGrad);
}

void FProcWorldGenerator::EvalLand(double Xm, double Ym, double S, FLandEval& E, const FProcLandTile* Tile) const
{
	using namespace ProcWorldGen;
	E.S = S;

	double HillN, R;
	double RangeGrad = 0.0;
	double LGrad = -1.0; // how fast the land field rises from the coast (from the tile), for the mountains near the sea
	if (Tile)
	{
		// (The slow climate fields, cached on the tile's lattice: the same values, far cheaper.)
		double R0, R0x, R0y;
		LandTiles->Climate(*Tile, Xm, Ym, E.Arid, E.Moist, HillN, R0, R0x, R0y, LGrad);
		RangeFromField(R0, R0x, R0y, R, &E.RangeAway, &E.RangeSide, &RangeGrad);
	}
	else
	{
		ClimateRaw(Xm, Ym, E.Arid, E.Moist, HillN, R, &E.RangeAway, &E.RangeSide, &RangeGrad);
	}
	// Where the range field flattens out (ranges meeting or forking) its direction swings round within metres, and
	// grooves following it came out as walls: they fade out there instead.
	E.RangeSure = RangeGradFloor > 0.0 ? SmoothStep(0.3, 0.9, RangeGrad / (2.0 * RangeGradFloor)) : 1.0;
	// The island in the middle of the world is gentle green country: no mountains or desert, and open meadow with
	// only low swells right round the start (woods further out, if the climate has them there).
	const double CentralR = CentralIslandRadiusM * (HalfSizeM / 50000.0);
	const double CentralD = CentralDistM(Xm, Ym);
	E.Central = 1.0 - SmoothStep(0.75 * CentralR, 1.3 * CentralR, CentralD);
	E.Meadow = 1.0 - SmoothStep(700.0, 1500.0, CentralD);
	E.Desert = SmoothStep(DesertLo, DesertHi, E.Arid) * (1.0 - E.Central);
	E.Forest = SmoothStep(ForestLo, ForestHi, E.Moist) * (1.0 - E.Meadow);
	E.HillMask = SmoothStep(HillLo, HillHi, HillN) * (1.0 - 0.75 * E.Meadow);
	const double Inland = SmoothStep(0.06, 0.32, S) * (1.0 - E.Central);
	// A spine of peaks along the middle of the belt, falling away to either side (1 on the spine, 0 at the
	// foot of the range), and a band of foothills around it.
	const double SpineDist = R / RangeHalfWidthM;
	E.DbgRangeDistM = R;
	E.Range = Saturate(1.0 - SpineDist) * Inland;
	E.Foothills = SmoothStep(2.0, 0.8, SpineDist) * Inland;

	// A few lone peaks stand on their own.
	E.Peak = 0.0;
	E.PeakCrest = 0.0;
	{
		const int32 Cx = FMath::FloorToInt32((Xm + HalfSizeM) / PeakCellM);
		const int32 Cy = FMath::FloorToInt32((Ym + HalfSizeM) / PeakCellM);
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dx = -1; Dx <= 1; ++Dx)
			{
				FProcPeak P;
				bool bHas = false, bKnown = false;
				if (Tile)
				{
					bHas = LandTiles->Peak(*Tile, Cx + Dx, Cy + Dy, P, bKnown);
				}
				if (!bKnown)
				{
					bHas = FindLonePeak(Cx + Dx, Cy + Dy, P);
				}
				if (!bHas)
				{
					continue;
				}
				// Irregular outline: measure the distance from a warped point.
				const double Wf = 1.0 / (P.Radius * 0.8);
				const double Qx = Xm + P.Radius * 0.35 * Noise.Fbm2(Xm * Wf + 3.3, Ym * Wf - 1.9, 3);
				const double Qy = Ym + P.Radius * 0.35 * Noise.Fbm2(Xm * Wf - 7.4, Ym * Wf + 5.6, 3);
				const FVector2D Rel = FVector2D(Qx, Qy) - P.Center;
				const double D = Rel.Size() / P.Radius;
				const double Mask = SmoothStep(0.05, 0.2, S) * (1.0 - E.Central);
				// A horn rather than a cone: the mountain reaches further out along a few sharp ridges from the summit,
				// with steep faces between them, and a lower shoulder summit stands out along one ridge.
				const double Ridge = 0.5 + 0.5 * FMath::Cos(P.Ridges * (FMath::Atan2(Rel.Y, Rel.X) - P.RidgePhase));
				const double Main = Saturate(1.0 - D * (1.0 - 0.24 * Ridge * Ridge * Ridge));
				const double ThisPeak = Main * Mask;
				{
					// Pushed up along a crest a couple of kilometres long: a massif, not a cone.
					const FVector2D Along(FMath::Cos(P.RidgePhase), FMath::Sin(P.RidgePhase));
					const double U = FVector2D::DotProduct(Rel, Along) / P.Radius, V = (Rel.X * -Along.Y + Rel.Y * Along.X) / P.Radius;
					const double Crest = FMath::Sqrt(FMath::Square(FMath::Max(FMath::Abs(U) - 0.4, 0.0) * 1.5) + FMath::Square(V * 1.35));
					E.PeakCrest = FMath::Max(E.PeakCrest, Saturate(1.0 - Crest) * Mask);
				}
				if (ThisPeak > E.Peak)
				{
					E.Peak = ThisPeak;
					E.PeakAway = Rel.GetSafeNormal();
					E.PeakRadius = P.Radius;
					E.PeakDistM = D * P.Radius;
					const double Shoulder = Saturate(1.0 - FVector2D::Distance(FVector2D(Qx, Qy), P.Center + P.Shoulder * P.Radius) / (0.5 * P.Radius));
					const double A = FMath::Pow(Main, 1.7), B = 0.72 * FMath::Pow(Shoulder, 1.7);
					// (Joined by a rounded saddle: a smooth maximum, sharpening to a plain one where either summit's slope
					// runs out, or the rounding would lift the ground round the whole foot of the mountain.)
					double Shape = FMath::Max(A, B);
					const double Kc = 0.05 * Saturate(FMath::Min(A, B) / 0.05);
					if (Kc > 1e-6)
					{
						const double Hc = FMath::Max(Kc - FMath::Abs(A - B), 0.0) / Kc;
						Shape += Hc * Hc * Kc * 0.25;
					}
					E.PeakShape = Shape * Mask;
				}
			}
		}
	}
	E.Mountain = FMath::Max(E.Range, E.Peak);

	// Flat sand pans between the dune fields.
	E.Pan = SmoothStep(0.1, 0.4, Noise.Fbm2(Xm / 2000.0 - 3.3, Ym / 2000.0 + 12.4, 3));

	// --- Height without small detail ---
	const double In = SmoothStep(0.02, 0.25, S);
	// Plains: a gentle rise inland, rolling everywhere in long swells (bigger further inland, gentler right round the
	// start and in the desert), worn smooth on their slopes like downland. (The rivers cut their valleys into them.)
	const double Swell = Noise.ErodedFbm2(Xm / 1200.0 + 4.1, Ym / 1200.0 - 6.6, OctavesFor(1200.0, 4), 1.2);
	const double SwellAmp = (14.0 + 76.0 * SmoothStep(0.04, 0.45, S)) * (1.0 - 0.8 * E.Meadow) * (1.0 - 0.6 * E.Desert);
	const double Plain = 3.0 + 40.0 * FMath::Min(S, 1.2) + (Swell * SwellAmp + Noise.Fbm2(Xm / 2600.0 - 1.9, Ym / 2600.0 + 3.4, 2) * 10.0) * In;

	// Hills: rounded tops, steep flanks and hollows between them, worn into spurs and dells.
	const double HillAmp = 45.0 + 65.0 * (Noise.Fbm2(Xm / 5000.0 + 9.9, Ym / 5000.0 - 1.1, 2) * 0.5 + 0.5);
	const double Hv = 0.5 + 0.75 * Noise.ErodedFbm2(Xm / 900.0 + 2.2, Ym / 900.0 - 7.7, OctavesFor(900.0, 4), 1.5);
	const double Hills = HillAmp * SmoothStep(0.12, 1.0, Hv) * E.HillMask * (1.0 - E.Desert) * In;

	// Desert dunes: long crests across the wind, flat pans in between (where the quicksand lies).
	double Dunes = 0.0;
	E.Quicksand = 0.0;
	if (E.Desert > 0.0)
	{
		E.Quicksand = QuicksandAtM(Xm, Ym, E);
		const double Ca = FMath::Cos(WindAngle), Sa = FMath::Sin(WindAngle);
		const double U = Xm * Ca + Ym * Sa;
		const double V = -Xm * Sa + Ym * Ca;
		const double Warp = 70.0 * Noise.Fbm2(Xm / 700.0 + 8.8, Ym / 700.0 - 0.4, 2);
		const double Crest = Noise.Ridged2((U + Warp) / 240.0 + 3.7, V / 1100.0 - 8.1, 3);
		const double Amp = 3.0 + 16.0 * SmoothStep(-0.25, 0.35, Noise.Fbm2(Xm / 4200.0 - 2.0, Ym / 4200.0 + 6.0, 2));
		Dunes = (Amp * FMath::Pow(Crest, 1.7) * (1.0 - E.Pan) * (1.0 - 0.9 * E.Quicksand) +
			8.0 * Noise.Fbm2(Xm / 3200.0 + 1.0, Ym / 3200.0 + 2.0, 2) + 6.0) * E.Desert * In;
	}

	// Mountains: the broad mass of a range, whose crest rises and falls along it, and of the lone peaks, with foothills
	// leading up to them. (Its valleys, ridges and summits are worn out of it on the land tiles.)
	double Mountain = 0.0;
	if (E.Foothills > 0.0 || E.Mountain > 0.0)
	{
		const double Massif = Noise.Fbm2(Xm / 9000.0 - 17.3, Ym / 9000.0 + 4.9, 3) * 0.5 + 0.5;
		const double FootAmp = (120.0 + 220.0 * Massif) * (0.75 + 0.5 * Noise.Fbm2(Xm / 1400.0 + 6.1, Ym / 1400.0 - 3.3, 3));
		const double Peaks = Noise.Fbm2(Xm / 3800.0 + 3.1, Ym / 3800.0 - 6.2, 3) * 0.5 + 0.5;
		const double CrestH = Settings.MountainHeightM * (0.65 + 0.35 * Massif + 0.55 * Peaks);
		// The range and its foothills as one profile across the crest (Sd = distance from the crest in half widths).
		auto RangeProfile = [&](double Sd)
		{
			const double Foot = SmoothStep(2.0, 0.8, Sd) * Inland;
			const double Rg = Saturate(1.0 - Sd) * Inland;
			// Added, not maxed: the slope stays smooth where the range meets its foothills (no crease for the gullies).
			return Foot * Foot * FootAmp + CrestH * FMath::Pow(Rg, 1.7);
		};
		const double RangeBase = RangeProfile(SpineDist);
		const double RangeSlope = FMath::Abs(RangeProfile(SpineDist + 0.01) - RangeBase) / (0.01 * RangeHalfWidthM);
		const double PeakH = Settings.MountainHeightM * (0.75 + 0.4 * Massif);
		const double Cone = PeakH * E.PeakShape;
		const double PeakShare = SmoothStep(-0.45, 0.45, (Cone - RangeBase) / FMath::Max3(Cone, RangeBase, 50.0));
		// (A smooth maximum: where a lone peak's cone meets the range, a plain one left a crease, a long seam down the
		// mountain once the finer grooves no longer hid it.)
		double Base = FMath::Max(RangeBase, Cone);
		{
			const double Kb = 0.25 * FMath::Min(FMath::Max(RangeBase, Cone), 600.0);
			if (Kb > 1e-3)
			{
				const double Hb = FMath::Max(Kb - FMath::Abs(RangeBase - Cone), 0.0) / Kb;
				Base += Hb * Hb * Kb * 0.25;
			}
		}
		double Uncapped = Base;
		// Near the sea a mountain is only as high as a steady climb from the shore allows (about 37 degrees on
		// average): a range running out to the coast used to fade over a few hundred metres and drop as a wall.
		// Distance from the shore is land value over its gradient, measured over a broad span so it grows steadily.
		{
			double G = LGrad;
			if (G < 0.0)
			{
				constexpr double Hs = 400.0;
				const double Gsx = (double(RawLandness(Xm + Hs, Ym)) - double(RawLandness(Xm - Hs, Ym))) / (2.0 * Hs);
				const double Gsy = (double(RawLandness(Xm, Ym + Hs)) - double(RawLandness(Xm, Ym - Hs))) / (2.0 * Hs);
				G = FMath::Sqrt(Gsx * Gsx + Gsy * Gsy);
			}
			const double ShoreM = FMath::Max(S, 0.0) * LandScale / FMath::Max(G, 1e-7);
			Uncapped = Base;
			const double Cap = 80.0 + 0.75 * ShoreM;
			const double Knee = 0.6 * Cap;
			if (Base > Knee)
			{
				Base = Knee + (Cap - Knee) * (1.0 - FMath::Exp(-(Base - Knee) / (Cap - Knee)));
			}
		}
		// Only the broad mass is worked out here: the valleys, ridges and summits are worn out of it on the land tiles
		// (FProcLandTiles::GrowMountains), which push the ground up by this much while the streams cut it down.
		{
			const double Ur = SmoothStep(0.02, 0.4, E.Range) * (0.3 + 1.1 * E.Range * E.Range) * CrestH * (0.45 + 1.1 * Peaks);
			const double Up = SmoothStep(0.02, 0.45, E.PeakCrest) * (0.35 + 1.2 * E.PeakCrest * E.PeakCrest) * PeakH;
			E.Uplift = FMath::Max(Ur, Up) / 2400.0 * Saturate(Base / FMath::Max(Uncapped, 1.0));
		}
		E.DbgBase = Base;
		E.DbgPeakShare = PeakShare;
		E.DbgRangeSlope = RangeSlope;
		Mountain = Base;
	}

	const double InlandH = Plain + Hills + Dunes + Mountain;
	// A gently sloping sandy beach right at the coast.
	const double Beach = 0.05 + FMath::Min(S / 0.05, 1.0) * 3.0;
	E.MacroM = FMath::Lerp(Beach, InlandH, SmoothStep(0.02, 0.1, S));
}

namespace ProcWorldGen
{
	constexpr double QuicksandCellM = 220.0;
}

bool FProcWorldGenerator::QuicksandPit(int32 Cx, int32 Cy, bool bCheckClimate, double& OutX, double& OutY, double& OutR, double& OutPhase) const
{
	using namespace ProcWorldGen;
	FProcRandom Rng(FProcNoise::Hash(uint32(Settings.Seed), uint32(Cx), uint32(Cy), 0x05A4Du));
	if (Rng.Unit() > 0.35f)
	{
		return false;
	}
	OutX = -HalfSizeM + (Cx + 0.2 + 0.6 * Rng.Unit()) * QuicksandCellM;
	OutY = -HalfSizeM + (Cy + 0.2 + 0.6 * Rng.Unit()) * QuicksandCellM;
	OutR = Rng.Range(4.5f, 10.f);
	OutPhase = Rng.Range(0.f, 2.f * PI);
	if (!bCheckClimate)
	{
		return true;
	}
	// Only on a flat sand pan deep in the desert (checked at the pit's centre so the whole pit agrees).
	const double Px = OutX, Py = OutY;
	const double Wx = Px + 2600.0 * Noise.Fbm2(Px / 8000.0 + 31.7, Py / 8000.0 - 8.3, 2);
	const double Wy = Py + 2600.0 * Noise.Fbm2(Px / 8000.0 - 14.2, Py / 8000.0 + 27.5, 2);
	const double DesertC = SmoothStep(DesertLo, DesertHi, Noise.Fbm2(Wx / 24000.0 + 61.3, Wy / 24000.0 - 44.1, 3));
	const double PanC = SmoothStep(0.1, 0.4, Noise.Fbm2(Px / 2000.0 - 3.3, Py / 2000.0 + 12.4, 3));
	return DesertC >= 0.9 && PanC >= 0.8;
}

bool FProcWorldGenerator::FindQuicksandPit(const FVector& Near, double RadiusCm, FVector& Out) const
{
	using namespace ProcWorldGen;
	const double Xm = Near.X * 0.01, Ym = Near.Y * 0.01, Rm = RadiusCm * 0.01;
	const int32 C0x = FMath::FloorToInt32((Xm - Rm + HalfSizeM) / QuicksandCellM), C1x = FMath::FloorToInt32((Xm + Rm + HalfSizeM) / QuicksandCellM);
	const int32 C0y = FMath::FloorToInt32((Ym - Rm + HalfSizeM) / QuicksandCellM), C1y = FMath::FloorToInt32((Ym + Rm + HalfSizeM) / QuicksandCellM);
	double Best = 1e30;
	for (int32 Cy = C0y; Cy <= C1y; ++Cy)
	{
		for (int32 Cx = C0x; Cx <= C1x; ++Cx)
		{
			double Px, Py, R, Phase;
			if (!QuicksandPit(Cx, Cy, false, Px, Py, R, Phase))
			{
				continue;
			}
			const double D = FMath::Square(Px - Xm) + FMath::Square(Py - Ym);
			if (D >= Best || !QuicksandPit(Cx, Cy, true, Px, Py, R, Phase) || GetQuicksand(Px * 100.0, Py * 100.0) < 0.9f)
			{
				continue;
			}
			Best = D;
			Out = FVector(Px * 100.0, Py * 100.0, GetHeight(Px * 100.0, Py * 100.0));
		}
	}
	return Best < 1e29;
}

float FProcWorldGenerator::QuicksandAtM(double Xm, double Ym, const FLandEval& E) const
{
	using namespace ProcWorldGen;
	if (E.Desert < 0.5 || E.Mountain > 0.3)
	{
		return 0.f;
	}
	const int32 Cx = FMath::FloorToInt32((Xm + HalfSizeM) / QuicksandCellM);
	const int32 Cy = FMath::FloorToInt32((Ym + HalfSizeM) / QuicksandCellM);
	double Px, Py, R, Phase;
	if (!QuicksandPit(Cx, Cy, false, Px, Py, R, Phase))
	{
		return 0.f;
	}
	const double Dx = Xm - Px, Dy = Ym - Py;
	const double D2 = Dx * Dx + Dy * Dy;
	if (D2 > R * R * 1.6 || !QuicksandPit(Cx, Cy, true, Px, Py, R, Phase))
	{
		return 0.f;
	}
	// A wobbly round outline.
	const double Ang = FMath::Atan2(Dy, Dx);
	const double Rr = R * (1.0 + 0.16 * FMath::Sin(3.0 * Ang + Phase) + 0.08 * FMath::Sin(5.0 * Ang - Phase * 1.7));
	return float(1.0 - SmoothStep(0.72 * Rr, Rr, FMath::Sqrt(D2)));
}

double FProcWorldGenerator::LandPointM(double Xm, double Ym, double D, FLandEval& E, FProcWaterAt* OutWater) const
{
	TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> Tile = LandTiles.IsValid() && !GBroadOnly ? LandTiles->Find(Xm, Ym) : nullptr;
	EvalLand(Xm, Ym, D / LandScale, E, Tile.Get());
	return LandHeightM(Xm, Ym, E, Tile.Get(), OutWater);
}

double FProcWorldGenerator::LandHeightM(double Xm, double Ym, const FLandEval& E, const FProcLandTile* Tile, FProcWaterAt* OutWater) const
{
	using namespace ProcWorldGen;
	const double S = E.S;
	double H = E.MacroM;
	// The valleys the rivers wore and the fans and flats they laid down (worked out on the tile).
	if (Tile)
	{
		// (All of it but for the beach itself: the rivers' levels count on it.)
		H += LandTiles->ErosionM(*Tile, Xm, Ym) * SmoothStep(0.0, 0.03, S);
		// The gullies, ribs and crags of the mountains' slopes.
		if (E.Mountain > 0.0)
		{
			H += LandTiles->CragsM(*Tile, Xm, Ym);
		}
	}

	// Rough ground and small bumps away from the beach; sand is smoother.
	const double Rough = SmoothStep(0.03, 0.12, S) * FMath::Lerp(1.0, 0.3, E.Desert);
	if (ShowsAt(30.0))
	{
		H += DetailNoise.Fbm2(Xm / 120.0, Ym / 120.0, 4) * 2.5 * Rough;
	}
	if (ShowsAt(8.0))
	{
		H += DetailNoise.Fbm2(Xm / 17.0 + 4.4, Ym / 17.0 - 2.2, 3) * 0.35 * Rough;
	}
	// Fine detail that only shows close up (the chunks right around the camera have a vertex every 0.8 m): little
	// bumps and hollows in the ground.
	if (ShowsAt(4.0))
	{
		H += DetailNoise.Fbm2(Xm / 5.5 + 9.3, Ym / 5.5 - 4.1, 2) * 0.12 * Rough;
	}
	// Broken, rocky ground on the mountains.
	if (E.Mountain > 0.2)
	{
		if (ShowsAt(20.0))
		{
			H += (DetailNoise.Ridged2(Xm / 45.0 + 2.2, Ym / 45.0 - 1.1, 3) - 0.3) * 5.0 * SmoothStep(0.2, 0.7, E.Mountain);
		}
		// Lumpy rock close up.
		if (ShowsAt(6.0))
		{
			H += (DetailNoise.Ridged2(Xm / 8.0 - 3.3, Ym / 8.0 + 6.6, 2) - 0.35) * 0.8 * SmoothStep(0.2, 0.7, E.Mountain);
		}
	}
	// Quicksand pits sit a little lower than the sand around them.
	H -= 0.35 * E.Quicksand;
	H = FMath::Max(H, 0.05);
	// Lakes and rivers: their beds, banks and shores.
	if (Tile)
	{
		FProcWaterAt Water;
		LandTiles->ApplyWater(*Tile, Xm, Ym, H, Water);
		if (OutWater)
		{
			*OutWater = Water;
		}
	}
	return H;
}

bool FProcWorldGenerator::GetWaterSurface(double Xcm, double Ycm, double& OutZcm) const
{
	const double Xm = Xcm * 0.01, Ym = Ycm * 0.01;
	const double D = double(RawLandness(Xm, Ym)) - Threshold;
	if (D < 0.0 || !LandTiles.IsValid())
	{
		return false;
	}
	FLandEval E;
	FProcWaterAt Water;
	LandPointM(Xm, Ym, D, E, &Water);
	if (Water.Water <= 0.f)
	{
		return false;
	}
	OutZcm = Water.WaterZ * 100.0;
	return true;
}

// ------------------------------------------------------------------------------------------------
// Sea
// ------------------------------------------------------------------------------------------------

double FProcWorldGenerator::CoastDistanceM(double Xm, double Ym, double L) const
{
	using namespace ProcWorldGen;
	// How far below the sea line the land field is, over how fast it falls away from the coast here (measured over the
	// next 120 m). Where the field hardly slopes (a sandbank, a broad bay) a usual coast's slope stands in for it, so a
	// shoal near the surface stays a shoal instead of becoming a hole.
	constexpr double Span = 120.0;
	const double Gx = (double(RawLandness(Xm + Span, Ym)) - L) / Span;
	const double Gy = (double(RawLandness(Xm, Ym + Span)) - L) / Span;
	const double Usual = 1.0 / (8000.0 * FMath::Max(HalfSizeM / 50000.0, 0.05));
	const double G = FMath::Max(FMath::Sqrt(Gx * Gx + Gy * Gy), 0.35 * Usual);
	return FMath::Max(double(Threshold) - L, 0.0) / G;
}

double FProcWorldGenerator::SeaFloorM(double Xm, double Ym, double S, double L) const
{
	using namespace ProcWorldGen;
	// Deeper the further from the coast: a beach's gentle slope through the surf, then on down like a sandy coast's
	// (depth growing as the distance to the 2/3 power: about 1.3 m 25 m out, 3 m at 100 m, 6 m at 250 m, 15 m at 1 km,
	// 44 m at 5 km), and out in the open ocean the deep floor.
	const double CoastM = FMath::Min(CoastDistanceM(Xm, Ym, L), 30000.0);
	const double Coastal = 0.15 * FMath::Pow(CoastM, 2.0 / 3.0);
	const double Shelf = Settings.ShelfDepthM * SmoothStep(0.0, 0.12, S);
	const double Abyss = Settings.AbyssDepthM * SmoothStep(0.1, 0.6, S);
	const double Depth = FMath::Max(Coastal, Shelf + Abyss);
	const double Near = SmoothStep(0.0, 0.02, S);

	// Sand dunes on the shelf (not so near the shore that they would break the surface), broad undulation further out.
	const double Dunes = (Noise.Ridged2(Xm / 45.0, Ym / 70.0, 2) - 0.3) * 1.4 * (1.0 - SmoothStep(0.15, 0.4, S)) * SmoothStep(1.0, 5.0, Depth);
	const double Undulation = Noise.Fbm2(Xm / 1400.0 + 3.3, Ym / 1400.0 - 8.8, 4) * 30.0 * SmoothStep(0.05, 0.35, S) * FMath::Min(Depth / 75.0, 1.0);
	const double Bumps = DetailNoise.Fbm2(Xm / 25.0 + 1.7, Ym / 25.0 + 9.4, 3) * 0.3 * Near * SmoothStep(0.2, 1.5, Depth);
	const double Base = -Depth + Dunes + Undulation + Bumps;

	// Underwater mountain ranges (seamounts) rising from the deep floor.
	const double SeamountMask = SmoothStep(0.5, 0.75, Noise.Fbm2(Xm / 15000.0 + 50.0, Ym / 15000.0 - 30.0, 3) * 0.5 + 0.5);
	double Seamount = 0.0;
	if (SeamountMask > 0.0)
	{
		const double Ridge = Saturate(Noise.Ridged2(Xm / 4200.0 + 7.0, Ym / 4200.0 - 3.0, 5) / 0.55);
		Seamount = SeamountMask * FMath::Pow(Ridge, 1.5) * Settings.AbyssDepthM * 0.97 * SmoothStep(0.12, 0.45, S);
	}
	if (Seamount <= 0.01)
	{
		return FMath::Min(Base, -0.02);
	}
	// Seamount tops ease out a couple of metres below the surface instead of breaking it (keeps the ocean share exact).
	double H = Base + Seamount;
	if (H > -6.0)
	{
		H = -6.0 + 4.5 * (1.0 - FMath::Exp(-(H + 6.0) / 4.5));
	}
	return FMath::Min(FMath::Max(Base, H), -0.02);
}

bool FProcWorldGenerator::DesertIslandHeightM(double Xm, double Ym, double SeaFloor, double& OutH, float& OutCore) const
{
	using namespace ProcWorldGen;
	if (DesertIslands.Num() == 0 && !IsOpen())
	{
		return false;
	}
	const int32 Cx = FMath::FloorToInt32((Xm + HalfSizeM) / IslandCellM);
	const int32 Cy = FMath::FloorToInt32((Ym + HalfSizeM) / IslandCellM);
	double Best = SeaFloor;
	float BestCore = 0.f;
	bool bAny = false;
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			FProcDesertIsland I;
			if (!FindDesertIsland(Cx + Dx, Cy + Dy, I))
			{
				continue;
			}
			const double Ox = Xm - I.Center.X, Oy = Ym - I.Center.Y;
			const double Reach = I.Radius + 2600.0;
			if (Ox * Ox + Oy * Oy > Reach * Reach)
			{
				continue;
			}
			// A wobbly coastline.
			const double F = 1.0 / (I.Radius * 0.7);
			const double Qx = Ox + I.Radius * 0.28 * Noise.Noise2(Xm * F + (I.Seed % 97), Ym * F);
			const double Qy = Oy + I.Radius * 0.28 * Noise.Noise2(Xm * F - 11.3, Ym * F + (I.Seed % 89));
			const double D = FMath::Sqrt(Qx * Qx + Qy * Qy);
			double H;
			float Core = 0.f;
			if (D < I.Radius)
			{
				const double T = 1.0 - D / I.Radius;
				H = 0.05 + I.Height * FMath::Pow(SmoothStep(0.0, 1.0, T), 1.3);
				H += DetailNoise.Fbm2(Xm / 9.0, Ym / 9.0, 2) * 0.15 * SmoothStep(0.1, 0.4, T);
				Core = float(SmoothStep(0.52, 0.72, T));
			}
			else
			{
				// A shallow sandy apron with a ragged edge, then a steeper slope down to the sea floor.
				const double Out = (D - I.Radius) * (1.0 + 0.45 * Noise.Fbm2(Xm / 600.0 + (I.Seed % 53), Ym / 600.0 - (I.Seed % 31), 3));
				H = Out < 260.0 ? -Out * 0.07 : -18.2 - (Out - 260.0) * 0.32;
				H += DetailNoise.Fbm2(Xm / 30.0, Ym / 30.0, 2) * 0.4 * SmoothStep(5.0, 40.0, Out);
				H = FMath::Min(H, -0.02);
			}
			if (H > Best)
			{
				Best = H;
				BestCore = Core;
				bAny = true;
			}
		}
	}
	if (!bAny)
	{
		return false;
	}
	OutH = Best;
	OutCore = BestCore;
	return true;
}

double FProcWorldGenerator::HeightM(double Xm, double Ym) const
{
	const double D = double(RawLandness(Xm, Ym)) - Threshold;
	if (D >= 0.0)
	{
		FLandEval E;
		return LandPointM(Xm, Ym, D, E, nullptr);
	}
	const double Floor = SeaFloorM(Xm, Ym, -D / OceanScale, D + Threshold);
	double H;
	float Core;
	double Out = DesertIslandHeightM(Xm, Ym, Floor, H, Core) ? H : Floor;
	// The polar seas freeze over. (SeaIceM is -1 where there is no ice: that must not lift the sea floor to -1 m.)
	if (Out < 1.0)
	{
		const double Ice = SeaIceM(Xm, Ym);
		if (Ice > 0.0)
		{
			Out = FMath::Max(Out, Ice);
		}
	}
	return Out;
}

FString FProcWorldGenerator::DebugHeightParts(double Xcm, double Ycm) const
{
	const double Xm = Xcm * 0.01, Ym = Ycm * 0.01;
	const double D = double(RawLandness(Xm, Ym)) - Threshold;
	if (D < 0.0)
	{
		return FString::Printf(TEXT("sea, height %.1f"), HeightM(Xm, Ym));
	}
	FLandEval E;
	const double Hm = LandPointM(Xm, Ym, D, E, nullptr);
	return FString::Printf(TEXT("h %.1f macro %.1f | rdist %.0f base %.1f rangecut %.1f peakcut %.1f share %.2f | range %.2f peak %.2f side %+.0f slope %.2f S %.3f"),
		Hm, E.MacroM, E.DbgRangeDistM, E.DbgBase, E.DbgRangeCut, E.DbgPeakCut, E.DbgPeakShare, E.Range, E.Peak, E.RangeSide, E.DbgRangeSlope, E.S) +
		FString::Printf(TEXT(" sure %.2f | oct %.0f/%.0f %.0f/%.0f %.0f/%.0f %.0f/%.0f %.0f/%.0f | crags %.0f"), E.RangeSure, E.DbgOctCut[0], E.DbgOctDeg[0], E.DbgOctCut[1], E.DbgOctDeg[1],
			E.DbgOctCut[2], E.DbgOctDeg[2], E.DbgOctCut[3], E.DbgOctDeg[3], E.DbgOctCut[4], E.DbgOctDeg[4], E.DbgCrags);
}

void FProcWorldGenerator::ProfileParts(int32 Count) const
{
	// Land points round the start, at random (the same ones every run).
	TArray<FVector2D> Pts;
	FProcRandom R(1234u);
	while (Pts.Num() < Count)
	{
		const double Xm = (R.Unit() - 0.5) * 2.0 * HalfSizeM, Ym = (R.Unit() - 0.5) * 2.0 * HalfSizeM;
		if (RawLandness(Xm, Ym) > Threshold)
		{
			Pts.Add(FVector2D(Xm, Ym));
		}
	}
	double Sink = 0.0;
	auto Time = [&](const TCHAR* Name, TFunctionRef<double(const FVector2D&)> F)
	{
		const double T0 = FPlatformTime::Seconds();
		for (const FVector2D& P : Pts)
		{
			Sink += F(P);
		}
		UE_LOG(LogProcWorld, Display, TEXT("Profile %-22s %8.2f us"), Name, (FPlatformTime::Seconds() - T0) * 1e6 / Pts.Num());
	};
	Time(TEXT("RawLandness"), [&](const FVector2D& P) { return double(RawLandness(P.X, P.Y)); });
	Time(TEXT("ClimateRaw"), [&](const FVector2D& P) { double A, M, H, Rd; FVector2D Aw; double Sd, G; ClimateRaw(P.X, P.Y, A, M, H, Rd, &Aw, &Sd, &G); return Rd; });
	Time(TEXT("EvalLand"), [&](const FVector2D& P) { FLandEval E; EvalLand(P.X, P.Y, 0.3, E); return E.MacroM; });
	Time(TEXT("HeightM"), [&](const FVector2D& P) { return HeightM(P.X, P.Y); });
	Time(TEXT("Sample"), [&](const FVector2D& P) { return Sample(P.X * 100.0, P.Y * 100.0).HeightCm; });
	Time(TEXT("Sample+GroundCover"), [&](const FVector2D& P) { const FProcWorldSample S = Sample(P.X * 100.0, P.Y * 100.0); return double(GetGroundCover(S, FVector::UpVector).Snow); });
	int32 Mtn = 0;
	for (const FVector2D& P : Pts)
	{
		FLandEval E;
		EvalLand(P.X, P.Y, (double(RawLandness(P.X, P.Y)) - Threshold) / LandScale, E);
		Mtn += (E.Foothills > 0.0 || E.Mountain > 0.0) ? 1 : 0;
	}
	UE_LOG(LogProcWorld, Display, TEXT("Profile: %d of %d land points have mountain work (%.0f)"), Mtn, Pts.Num(), Sink * 0.0);
}

double FProcWorldGenerator::GetHeight(double Xcm, double Ycm) const
{
	return HeightM(Xcm * 0.01, Ycm * 0.01) * 100.0;
}

// ------------------------------------------------------------------------------------------------
// Samples and ground cover
// ------------------------------------------------------------------------------------------------

void FProcWorldGenerator::FillLandSample(double Xm, double Ym, double D, FProcWorldSample& Out) const
{
	using namespace ProcWorldGen;
	FLandEval E;
	FProcWaterAt Water;
	const double H = LandPointM(Xm, Ym, D, E, &Water);
	Out.HeightCm = H * 100.0;
	Out.Landness = float(E.S);
	Out.Water = Water.Water;
	Out.WaterBed = Water.Bed;
	Out.Lake = Water.Lake;
	Out.WaterZcm = Water.WaterZ * 100.0;

	// Biome weights: mountains first, then deserts, then hills; woods grow on the hills and the plains alike.
	const double M = SmoothStep(0.22, 0.55, E.Mountain);
	const double Rest = 1.0 - M;
	const double De = Rest * E.Desert;
	const double Rest2 = Rest - De;
	const double Hi = Rest2 * E.HillMask;
	const double Flat = Rest2 - Hi;
	const double F = E.Forest;
	double W[ProcBiomeCount] = {};
	W[int32(EProcBiome::Forest)] = (Flat + Hi) * F;
	W[int32(EProcBiome::Grassland)] = Flat * (1.0 - F);
	W[int32(EProcBiome::Hills)] = Hi * (1.0 - F);
	W[int32(EProcBiome::Desert)] = De;
	W[int32(EProcBiome::Mountain)] = M;
	// Sand along the shore.
	const double Beach = (1.0 - SmoothStep(0.035, 0.08, E.S)) * (1.0 - SmoothStep(3.0, 5.0, H));
	for (double& V : W)
	{
		V *= 1.0 - Beach;
	}
	W[int32(EProcBiome::Beach)] = Beach;

	float Best = -1.f;
	for (int32 b = 0; b < ProcBiomeCount; ++b)
	{
		Out.W[b] = float(W[b]);
		if (Out.W[b] > Best)
		{
			Best = Out.W[b];
			Out.Biome = EProcBiome(b);
		}
	}

	const double TreeLine = TreeLineAtM(Xm, Ym);
	const double BelowTreeLine = 1.0 - SmoothStep(TreeLine - 150.0, TreeLine + 100.0, H);
	Out.TreeCover = float(Saturate((W[int32(EProcBiome::Forest)] + 0.3 * W[int32(EProcBiome::Hills)] + 0.04 * W[int32(EProcBiome::Grassland)] +
		0.6 * W[int32(EProcBiome::Mountain)] * F) * BelowTreeLine * (1.0 - double(Water.Bed))));
	Out.Sand = float(Saturate(W[int32(EProcBiome::Beach)] + W[int32(EProcBiome::Desert)]));
	Out.Dryness = float(Saturate(0.35 + 1.4 * E.Arid - 0.8 * FMath::Max(E.Moist, 0.0)));
	// The island in the middle is lush and green.
	Out.Dryness = FMath::Lerp(Out.Dryness, FMath::Min(Out.Dryness, 0.18f), float(E.Central));
	// Round the houses of a settlement the grass is grazed and watered: green, not dry scrub.
	if (const FOceanSettlementMap* Towns = GetSettlements())
	{
		const float Town = float(Towns->TownGround(Xm * 100.0, Ym * 100.0));
		Out.Dryness = FMath::Lerp(Out.Dryness, FMath::Min(Out.Dryness, 0.22f), Town);
	}
	Out.Quicksand = float(E.Quicksand);
	Out.HillCountry = float(E.HillMask * (1.0 - E.Desert) * (1.0 - M));
	Out.Alpine = float(M * SmoothStep(TreeLine - 200.0, TreeLine + 300.0, H));
}

double FProcWorldGenerator::TreeLineAtM(double Xm, double Ym) const
{
	return Settings.TreeLineM + 170.0 * Noise.Fbm2(Xm / 6000.0 - 17.3, Ym / 6000.0 + 5.9, 2);
}

double FProcWorldGenerator::SnowLineAtM(double Xm, double Ym, double Hm, const FVector& Normal) const
{
	using namespace ProcWorldGen;
	double Line = Settings.SnowLineM;
	// Some ranges and peaks are snowier than others, and the line wanders up and down spur by spur.
	Line += 200.0 * Noise.Fbm2(Xm / 9000.0 + 11.3, Ym / 9000.0 - 4.2, 2);
	Line += 110.0 * Noise.Fbm2(Xm / 1500.0 - 2.7, Ym / 1500.0 + 8.8, 3);
	// Shady slopes keep their snow far lower down than slopes facing the sun.
	const FVector2D Flat(Normal.X, Normal.Y);
	if (Flat.SizeSquared() > 1e-10)
	{
		const double Steep = SmoothStep(0.0, 0.18, 1.0 - Normal.Z);
		const double Sun = FVector2D::DotProduct(Flat.GetSafeNormal(), SunDir2D);
		Line += Steep * Sun * (Sun > 0.0 ? 130.0 : 280.0);
	}
	// A ragged edge rather than a clean line.
	Line += 40.0 * DetailNoise.Fbm2(Xm / 70.0 + 1.9, Ym / 70.0 - 6.4, 2);
	// Snow drifts into hollows and gullies and lies there in long tongues, while sharp ridges are blown a little barer.
	// (Only worked out near the snow, it costs eight more height samples.)
	constexpr double MaxDrift = 380.0, MaxScour = 90.0;
	if (Hm > Line - MaxDrift - 100.0 && Hm < Line + MaxScour + 100.0)
	{
		// (On the land's broad shape from the tiles: four full height samples per ring cost more than the rest of the point.)
		auto Smooth = [&](double X, double Y)
		{
			if (LandTiles.IsValid())
			{
				TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> T = LandTiles->Find(X, Y);
				return LandTiles->SmoothHeightM(*T, X, Y);
			}
			return HeightM(X, Y);
		};
		const double Mid = Smooth(Xm, Ym);
		auto Ring = [&](double R) { return (Smooth(Xm + R, Ym) + Smooth(Xm - R, Ym) + Smooth(Xm, Ym + R) + Smooth(Xm, Ym - R)) * 0.25 - Mid; };
		const double Hollow = 0.6 * Ring(110.0) / 110.0 + Ring(220.0) / 220.0; // > 0 in a hollow, < 0 on a ridge
		Line -= FMath::Clamp(Hollow * 1600.0, -MaxScour, MaxDrift);
	}
	return Line;
}

double FProcWorldGenerator::GetSnowLineM(double Xcm, double Ycm, const FVector& Normal) const
{
	const double Xm = Xcm * 0.01, Ym = Ycm * 0.01;
	return SnowLineAtM(Xm, Ym, HeightM(Xm, Ym), Normal);
}

FProcWorldSample FProcWorldGenerator::Sample(double Xcm, double Ycm) const
{
	const double Xm = Xcm * 0.01;
	const double Ym = Ycm * 0.01;
	FProcWorldSample S;
	S.Xcm = Xcm;
	S.Ycm = Ycm;
	const double D = double(RawLandness(Xm, Ym)) - Threshold;
	if (D >= 0.0)
	{
		FillLandSample(Xm, Ym, D, S);
		return S;
	}
	const double SeaS = -D / OceanScale;
	const double Floor = SeaFloorM(Xm, Ym, SeaS, D + Threshold);
	double H = Floor;
	float Core = 0.f;
	const bool bIsland = DesertIslandHeightM(Xm, Ym, Floor, H, Core) && H > 0.0;
	S.HeightCm = H * 100.0;
	const double Ice = H < 1.0 ? SeaIceM(Xm, Ym) : -1.0;
	if (Ice > 0.0 && Ice > H)
	{
		// Pack ice: white, flat and a little above the waves.
		S.HeightCm = Ice * 100.0;
		S.Landness = 0.01f;
		S.W[int32(EProcBiome::Ocean)] = 1.f;
		S.Biome = EProcBiome::Ocean;
		S.Ice = 1.f;
		return S;
	}
	if (bIsland)
	{
		S.Landness = 0.01f;
		S.W[int32(EProcBiome::DesertIsland)] = 1.f;
		S.Biome = EProcBiome::DesertIsland;
		S.Sand = 1.f - Core;
		S.IslandCore = Core;
		S.Dryness = 0.4f;
	}
	else
	{
		S.Landness = float(-SeaS);
		S.W[int32(EProcBiome::Ocean)] = 1.f;
		S.Biome = EProcBiome::Ocean;
		S.Sand = 1.f;
	}
	return S;
}

FProcGroundCover FProcWorldGenerator::GetGroundCover(const FProcWorldSample& S, const FVector& Normal) const
{
	using namespace ProcWorldGen;
	FProcGroundCover G;
	const double Hm = S.HeightCm * 0.01;
	if (Hm < 0.0)
	{
		G.Sand = 1.f;
		return G;
	}
	if (S.Ice > 0.f)
	{
		G.Snow = 1.f;
		return G;
	}
	const double Xm = S.Xcm * 0.01, Ym = S.Ycm * 0.01;
	const double Slope = 1.0 - Normal.Z;
	// Rock on cliffs and steep slopes; sand holds up to its angle of repose.
	const double Breakup = DetailNoise.Fbm2(Xm / 60.0 + 3.1, Ym / 60.0 - 7.7, 2) * 0.03;
	const double RockN = FMath::Lerp(SmoothStep(0.17, 0.27, Slope + Breakup), SmoothStep(0.3, 0.42, Slope + Breakup), double(S.HillCountry));
	const double RockD = SmoothStep(0.19, 0.30, Slope + Breakup); // (sand slides off past about 35 degrees)
	// Sand lies on the beaches and dunes, not up a mountainside: a few hundred metres up it gives way to rock and dry
	// ground (desert ranges used to be dunes right up to the cliffs, with cacti on them).
	const double SandHere = double(S.Sand) * (1.0 - SmoothStep(80.0, 260.0, Hm));
	double Rock = FMath::Lerp(RockN, RockD, SandHere);
	// Above the tree line: bare rock and scree in broad patches, alpine grass between them.
	if (S.Alpine > 0.f)
	{
		const double Patch = SmoothStep(-0.15, 0.2, Noise.Fbm2(Xm / 350.0 + 7.0, Ym / 350.0 - 3.0, 3));
		Rock = FMath::Max(Rock, double(S.Alpine) * FMath::Lerp(0.2, 1.0, Patch));
	}
	// Snow above the snow line, which is not one level (see SnowLineAtM); cliffs are too steep to hold it, though
	// deep snow high up clings to steeper ground than the thin snow at its edge.
	double Snow = 0.0;
	if (Hm > Settings.SnowLineM - 1300.0)
	{
		const double Line = SnowLineAtM(Xm, Ym, Hm, Normal);
		const double SnowH = SmoothStep(Line - 80.0, Line + 80.0, Hm);
		const double Deep = SmoothStep(Line, Line + 450.0, Hm);
		// (High up it plasters steep faces too, so the summits stand out white from far off; sheer cliffs stay bare.)
		Snow = SnowH * (1.0 - SmoothStep(0.22 + 0.18 * Deep + Breakup, 0.38 + 0.16 * Deep + Breakup, Slope));
	}
	// Round the poles the snow lies everywhere, right down to the shore (but not on cliffs).
	const double Polar = PolarSnow(Xm, Ym);
	if (Polar > 0.0)
	{
		Snow = FMath::Max(Snow, Polar * (1.0 - SmoothStep(0.42 + Breakup, 0.58 + Breakup, Slope)));
	}
	double Sand = FMath::Max(SandHere * (1.0 - Rock) * (1.0 - Snow), double(S.Quicksand));
	// Lake beds and shores: sand. River beds and banks: gravel and stones (the rock), a little sand.
	if (S.WaterBed > 0.f)
	{
		const double Bed = double(S.WaterBed);
		if (S.Lake > 0.5f || (S.Water <= 0.f && S.Lake > 0.f))
		{
			Sand = FMath::Max(Sand, Bed * (1.0 - Rock));
		}
		else
		{
			Rock = FMath::Max(Rock, 0.75 * Bed);
			Sand = FMath::Max(Sand, 0.25 * Bed * (1.0 - Rock));
		}
		Snow *= 1.0 - double(S.Water);
	}
	// In a settlement the ground is trodden earth and grass, not the beach sand or dunes it stands on (but for its own beach,
	// down where the waves reach).
	if (Sand > 0.0 && Hm > 0.9 && S.WaterBed <= 0.f)
	{
		if (const FOceanSettlementMap* Towns = GetSettlements())
		{
			Sand *= 1.0 - Towns->TownGround(S.Xcm, S.Ycm) * SmoothStep(0.85, 1.25, Hm);
		}
	}
	G.Rock = float(Rock);
	G.Snow = float(Snow);
	G.Sand = float(Sand);
	G.Grass = float((1.0 - Sand) * (1.0 - Rock) * (1.0 - Snow) * SmoothStep(0.3, 0.8, Hm));
	return G;
}

FVector FProcWorldGenerator::GetNormal(double Xcm, double Ycm, double StepCm) const
{
	const double Hx0 = GetHeight(Xcm - StepCm, Ycm);
	const double Hx1 = GetHeight(Xcm + StepCm, Ycm);
	const double Hy0 = GetHeight(Xcm, Ycm - StepCm);
	const double Hy1 = GetHeight(Xcm, Ycm + StepCm);
	return FVector(Hx0 - Hx1, Hy0 - Hy1, 2.0 * StepCm).GetSafeNormal();
}

float FProcWorldGenerator::GetQuicksand(double Xcm, double Ycm) const
{
	const double Xm = Xcm * 0.01;
	const double Ym = Ycm * 0.01;
	const double D = double(RawLandness(Xm, Ym)) - Threshold;
	if (D < 0.0)
	{
		return 0.f;
	}
	FLandEval E;
	TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> Tile = LandTiles.IsValid() && !GBroadOnly ? LandTiles->Find(Xm, Ym) : nullptr;
	EvalLand(Xm, Ym, D / LandScale, E, Tile.Get());
	return float(E.Quicksand);
}

// ------------------------------------------------------------------------------------------------
// Caves and wrecks
// ------------------------------------------------------------------------------------------------

bool FProcWorldGenerator::GetCaveSiteInCell(const FIntPoint& Cell, FProcCaveSite& Out) const
{
	const double CellSize = GetCaveCellSizeCm();
	FProcRandom Rng(FProcNoise::Hash(uint32(Settings.Seed), uint32(Cell.X), uint32(Cell.Y), 0xCA7Eu));
	if (Rng.Unit() > 0.65f)
	{
		return false;
	}
	const double X = -GetHalfSizeCm() + (Cell.X + 0.15 + 0.7 * Rng.Unit()) * CellSize;
	const double Y = -GetHalfSizeCm() + (Cell.Y + 0.15 + 0.7 * Rng.Unit()) * CellSize;
	if (!IsOpen() && (FMath::Abs(X) > GetHalfSizeCm() * 0.95 || FMath::Abs(Y) > GetHalfSizeCm() * 0.95))
	{
		return false;
	}
	const double H = GetHeight(X, Y);
	// Only on the sea floor a swimmer can reach: 9 m to 260 m down.
	if (H > -900.0 || H < -26000.0)
	{
		return false;
	}
	if (GetNormal(X, Y, 800.0).Z < 0.8)
	{
		return false;
	}
	Out.Cell = Cell;
	Out.Location = FVector(X, Y, H);
	Out.Seed = Rng.NextUInt();
	Out.Size = Rng.Range(0.75f, 1.35f);
	return true;
}

void FProcWorldGenerator::GetCaveSites(const FVector2D& Min, const FVector2D& Max, TArray<FProcCaveSite>& Out) const
{
	const double CellSize = GetCaveCellSizeCm();
	const double Pad = 12000.0; // biggest cave radius
	const int32 X0 = FMath::FloorToInt32((Min.X - Pad + GetHalfSizeCm()) / CellSize);
	const int32 X1 = FMath::FloorToInt32((Max.X + Pad + GetHalfSizeCm()) / CellSize);
	const int32 Y0 = FMath::FloorToInt32((Min.Y - Pad + GetHalfSizeCm()) / CellSize);
	const int32 Y1 = FMath::FloorToInt32((Max.Y + Pad + GetHalfSizeCm()) / CellSize);
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		for (int32 X = X0; X <= X1; ++X)
		{
			FProcCaveSite Site;
			if (GetCaveSiteInCell(FIntPoint(X, Y), Site))
			{
				Out.Add(Site);
			}
		}
	}
}

bool FProcWorldGenerator::GetWreckSiteInCell(const FIntPoint& Cell, FProcWreckSite& Out) const
{
	const double CellSize = GetWreckCellSizeCm();
	FProcRandom Rng(FProcNoise::Hash(uint32(Settings.Seed), uint32(Cell.X), uint32(Cell.Y), 0x5419u));
	if (Rng.Unit() > 0.55f)
	{
		return false;
	}
	const double X = -GetHalfSizeCm() + (Cell.X + 0.15 + 0.7 * Rng.Unit()) * CellSize;
	const double Y = -GetHalfSizeCm() + (Cell.Y + 0.15 + 0.7 * Rng.Unit()) * CellSize;
	const float Yaw = Rng.Range(0.f, 360.f);
	const float Roll = Rng.Range(-24.f, 24.f);
	const float Pitch = Rng.Range(-6.f, 6.f);
	const float Sink = Rng.Range(60.f, 200.f);
	Out.Seed = Rng.NextUInt();
	Out.Scale = Rng.Range(0.85f, 1.2f);
	if (!IsOpen() && (FMath::Abs(X) > GetHalfSizeCm() * 0.95 || FMath::Abs(Y) > GetHalfSizeCm() * 0.95))
	{
		return false;
	}
	const double H = GetHeight(X, Y);
	// From 7 m down (the masts may break the surface in the shallows) to 220 m.
	if (H > -700.0 || H < -22000.0)
	{
		return false;
	}
	const FVector N = GetNormal(X, Y, 1500.0);
	if (N.Z < 0.93)
	{
		return false;
	}
	// Not inside a cave's rocks.
	TArray<FProcCaveSite> Caves;
	GetCaveSites(FVector2D(X - 1.0, Y - 1.0), FVector2D(X + 1.0, Y + 1.0), Caves);
	for (const FProcCaveSite& C : Caves)
	{
		if (FVector::Dist2D(C.Location, FVector(X, Y, 0.0)) < 12000.0)
		{
			return false;
		}
	}
	const FVector Forward = FRotator(0.f, Yaw, 0.f).Vector();
	FRotator Rot = FRotationMatrix::MakeFromZX(N, Forward).Rotator();
	Rot = (FQuat(Rot) * FQuat(FRotator(Pitch, 0.f, Roll))).Rotator();
	Out.Cell = Cell;
	Out.Location = FVector(X, Y, H - Sink);
	Out.Rotation = Rot;
	return true;
}

void FProcWorldGenerator::GetWreckSites(const FVector2D& Min, const FVector2D& Max, TArray<FProcWreckSite>& Out) const
{
	const double CellSize = GetWreckCellSizeCm();
	const double Pad = 6000.0;
	const int32 X0 = FMath::FloorToInt32((Min.X - Pad + GetHalfSizeCm()) / CellSize);
	const int32 X1 = FMath::FloorToInt32((Max.X + Pad + GetHalfSizeCm()) / CellSize);
	const int32 Y0 = FMath::FloorToInt32((Min.Y - Pad + GetHalfSizeCm()) / CellSize);
	const int32 Y1 = FMath::FloorToInt32((Max.Y + Pad + GetHalfSizeCm()) / CellSize);
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		for (int32 X = X0; X <= X1; ++X)
		{
			FProcWreckSite Site;
			if (GetWreckSiteInCell(FIntPoint(X, Y), Site))
			{
				Out.Add(Site);
			}
		}
	}
}

// ------------------------------------------------------------------------------------------------
// Spawn
// ------------------------------------------------------------------------------------------------

FVector FProcWorldGenerator::FindSpawnPoint(float& OutYawDegrees) const
{
	OutYawDegrees = SpawnYaw;
	return SpawnPoint;
}

void FProcWorldGenerator::ChooseSpawn()
{
	// 1) The open, level meadow nearest the exact middle of the world (on the island every world has there): grass
	//    underfoot, out of the woods and well above the shore. Rings of points outward from the centre.
	auto Good = [this](double Xm, double Ym)
	{
		const FProcWorldSample S = Sample(Xm * 100.0, Ym * 100.0);
		if (S.HeightCm < 300.0 || S.TreeCover > 0.2f || S.Quicksand > 0.f)
		{
			return false;
		}
		const FVector N = GetNormal(Xm * 100.0, Ym * 100.0, 150.0);
		return N.Z > 0.985 && GetGroundCover(S, N).Grass > 0.9f;
	};
	FVector2D Spot(0.0, 0.0);
	bool bFound = false;
	for (double R = 0.0; R <= 6000.0 && !bFound; R += 20.0)
	{
		const int32 Count = R <= 0.0 ? 1 : FMath::Max(8, FMath::CeilToInt32(2.0 * PI * R / 30.0));
		for (int32 k = 0; k < Count && !bFound; ++k)
		{
			const double A = R * 0.0137 + 2.0 * PI * k / Count;
			const FVector2D P(R * FMath::Cos(A), R * FMath::Sin(A));
			if (Good(P.X, P.Y))
			{
				Spot = P;
				bFound = true;
			}
		}
	}
	// 1b) A small world (a kilometre or two across) may have no such meadow: then the most open, level dry ground near
	//     the middle (a beach will do).
	if (!bFound)
	{
		double LandScore = -1e30;
		const double Reach = FMath::Min(6000.0, FMath::Max(HalfSizeM * 1.2, 500.0));
		for (double R = 0.0; R <= Reach; R += 20.0)
		{
			const int32 Count = R <= 0.0 ? 1 : FMath::Max(8, FMath::CeilToInt32(2.0 * PI * R / 30.0));
			for (int32 k = 0; k < Count; ++k)
			{
				const double A = R * 0.0137 + 2.0 * PI * k / Count;
				const FVector2D P(R * FMath::Cos(A), R * FMath::Sin(A));
				const double H = HeightM(P.X, P.Y);
				if (H < 1.5)
				{
					continue;
				}
				// Level over a few metres, and open: no wall or drop within 8 m (the camera stands behind the player).
				const double Flat = GetNormal(P.X * 100.0, P.Y * 100.0, 500.0).Z;
				double Rough = 0.0;
				for (int32 d = 0; d < 8; ++d)
				{
					const double B = d * (PI / 4.0);
					Rough = FMath::Max(Rough, FMath::Abs(HeightM(P.X + 8.0 * FMath::Cos(B), P.Y + 8.0 * FMath::Sin(B)) - H));
				}
				const double Score = Flat * 100.0 - FMath::Min(Rough, 30.0) * 8.0 + FMath::Min(H, 4.0) * 3.0 - R * 0.003;
				if (Score > LandScore)
				{
					LandScore = Score;
					Spot = P;
				}
			}
		}
	}

	// 2) Face the grandest sight around: the direction in which the ground within 16 km stands highest in view (a
	//    snowy range across the sea, say), averaged over a few neighbouring directions so it isn't one lone spike.
	constexpr int32 Dirs = 72;
	double Rise[Dirs];
	for (int32 d = 0; d < Dirs; ++d)
	{
		const double A = d * (2.0 * PI / Dirs);
		const FVector2D Dir(FMath::Cos(A), FMath::Sin(A));
		const double H0 = HeightM(Spot.X, Spot.Y) + 1.7;
		double Best = -1.0;
		for (double Dist = 400.0; Dist <= 16000.0; Dist += 200.0)
		{
			const FVector2D P = Spot + Dir * Dist;
			Best = FMath::Max(Best, (HeightM(P.X, P.Y) - H0) / Dist);
		}
		Rise[d] = Best;
	}
	double BestScore = -1e30;
	int32 BestDir = 0;
	for (int32 d = 0; d < Dirs; ++d)
	{
		double Score = 0.0;
		for (int32 o = -2; o <= 2; ++o)
		{
			Score += Rise[(d + o + Dirs) % Dirs] * (o == 0 ? 2.0 : 1.0);
		}
		if (Score > BestScore)
		{
			BestScore = Score;
			BestDir = d;
		}
	}
	SpawnYaw = float(BestDir * (360.0 / Dirs)) - SpawnViewYawOffset;
	SpawnPoint = FVector(Spot.X * 100.0, Spot.Y * 100.0, FMath::Max(HeightM(Spot.X, Spot.Y), 0.0) * 100.0);
}
