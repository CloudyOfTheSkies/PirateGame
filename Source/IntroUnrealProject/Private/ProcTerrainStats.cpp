#include "ProcTerrainStats.h"

#if WITH_EDITOR
#include "ProcWorldGenerator.h"
#include "ProcForest.h"
#include "OceanPlantMap.h"
#include "ProcPlantSpecies.h"
#include "ProceduralOceanWorld.h"
#include "Engine/World.h"
#include "Engine/Level.h"
#include "Async/ParallelFor.h"
// (0 only to measure the terrain as it was, built against the old generator: no rivers, lakes or tiles there.)
#ifndef PROC_TERRAIN_STATS_TILES
#define PROC_TERRAIN_STATS_TILES 1
#endif
#if PROC_TERRAIN_STATS_TILES
#include "ProcLandTiles.h"
#endif
#include "ImageUtils.h"
#include "ImageCore.h"

DEFINE_LOG_CATEGORY_STATIC(LogTerrainStats, Log, All);

namespace ProcTerrainStats
{
	/** The world actor saved in the OceanWorld level (for its foliage table and tree settings). */
	static AProceduralOceanWorld* FindLevelActor()
	{
		UWorld* W = LoadObject<UWorld>(nullptr, TEXT("/Game/Levels/OceanWorld.OceanWorld"));
		if (!W || !W->PersistentLevel)
		{
			return nullptr;
		}
		for (AActor* A : W->PersistentLevel->Actors)
		{
			if (AProceduralOceanWorld* O = Cast<AProceduralOceanWorld>(A))
			{
				return O;
			}
		}
		return nullptr;
	}

	void Run(const FString& Params)
	{
		int32 Seed = 2026;
		FParse::Value(*Params, TEXT("Seed="), Seed);
		FProcWorldSettings Settings;
		Settings.Seed = Seed;
		FProcWorldGenerator Gen;
		const double T0 = FPlatformTime::Seconds();
		Gen.Initialize(Settings);
		UE_LOG(LogTerrainStats, Display, TEXT("TerrainStats: seed %d, generator init %.2f s"), Seed, FPlatformTime::Seconds() - T0);

#if PROC_TERRAIN_STATS_TILES
		// Rivers and lakes over the 100 km square round the start (and what the tiles cost to work out).
		if (const FProcLandTiles* LT = Gen.GetLandTiles())
		{
			const double Half = Gen.GetHalfSizeCm() * 0.01;
			const FIntPoint A = FProcLandTiles::TileOf(-Half, -Half), B = FProcLandTiles::TileOf(Half - 1.0, Half - 1.0);
			TArray<FIntPoint> Keys;
			for (int32 Y = A.Y; Y <= B.Y; ++Y)
			{
				for (int32 X = A.X; X <= B.X; ++X)
				{
					Keys.Add(FIntPoint(X, Y));
				}
			}
			const double TT = FPlatformTime::Seconds();
			TArray<TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>> Tiles;
			Tiles.SetNum(Keys.Num());
			ParallelFor(Keys.Num(), [&](int32 i) { Tiles[i] = LT->GetTile(Keys[i], 3); });
			const double TileSecs = FPlatformTime::Seconds() - TT;
			int32 Segs = 0, Mouths = 0, Lakes = 0, Built = 0;
			int64 ErosionLand = 0, ErosionDeep = 0, ErosionFill = 0, MtnLand = 0, MtnDeep = 0;
			double ErosionMin = 0.0, ErosionMax = 0.0, ErosionSum = 0.0, MtnSum = 0.0;
			double LenKm = 0.0, MaxWidth = 0.0, MaxArea = 0.0, Ms[3] = { 0, 0, 0 };
			int32 WidthBins[4] = {};
			for (const TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>& T : Tiles)
			{
				for (int32 Si : T->OwnSegs)
				{
					const FProcRiverSeg& S = T->Segs[Si];
					++Segs;
					for (int32 p = 0; p < 4; ++p)
					{
						LenKm += FVector2f::Distance(S.P[p], S.P[p + 1]) * 0.001;
					}
					MaxWidth = FMath::Max(MaxWidth, double(S.Width));
					MaxArea = FMath::Max(MaxArea, double(S.AreaKm2));
					WidthBins[S.Width < 3.f ? 0 : (S.Width < 8.f ? 1 : (S.Width < 15.f ? 2 : 3))]++;
				}
				Mouths += T->NumMouths;
				Lakes += T->NumLakes;
				for (int32 j = FProcLandTiles::MacPad; j < FProcLandTiles::MacPad + FProcLandTiles::TileNodes; ++j)
				{
					for (int32 i = FProcLandTiles::MacPad; i < FProcLandTiles::MacPad + FProcLandTiles::TileNodes; ++i)
					{
						const int32 k = j * FProcLandTiles::MacN + i;
						if (T->Land[k])
						{
							const float D = T->Erosion[k];
							ErosionLand++;
							ErosionMin = FMath::Min(ErosionMin, double(D));
							ErosionMax = FMath::Max(ErosionMax, double(D));
							ErosionSum += D;
							ErosionDeep += D < -20.f ? 1 : 0;
							ErosionFill += D > 5.f ? 1 : 0;
							if (T->Uplift[k] > 50)
							{
								MtnLand++;
								MtnSum += D;
								MtnDeep += D < -50.f ? 1 : 0;
							}
						}
					}
				}
				if (T->BuildMs[2] > 0.f)
				{
					++Built;
					for (int32 k = 0; k < 3; ++k)
					{
						Ms[k] += T->BuildMs[k];
					}
				}
			}
			UE_LOG(LogTerrainStats, Display, TEXT("Rivers over the 100 km square: %.0f km of them (%d stretches), %d mouths, %d lakes; widest %.1f m (%.0f km2 draining); stretches by width <3 m %d, 3-8 m %d, 8-15 m %d, wider %d"),
				LenKm, Segs, Mouths, Lakes, MaxWidth, MaxArea, WidthBins[0], WidthBins[1], WidthBins[2], WidthBins[3]);
			UE_LOG(LogTerrainStats, Display, TEXT("Erosion: deepest cut %.0f m, highest fill %.0f m, mean %.1f m; %.1f%% of the land cut over 20 m, %.1f%% raised over 5 m; mountains: mean %.1f m, %.1f%% cut over 50 m"),
				ErosionMin, ErosionMax, ErosionSum / FMath::Max<double>(double(ErosionLand), 1.0), 100.0 * ErosionDeep / FMath::Max<double>(double(ErosionLand), 1.0),
				100.0 * ErosionFill / FMath::Max<double>(double(ErosionLand), 1.0), MtnSum / FMath::Max<double>(double(MtnLand), 1.0), 100.0 * MtnDeep / FMath::Max<double>(double(MtnLand), 1.0));
			UE_LOG(LogTerrainStats, Display, TEXT("Land tiles: %d worked out in %.2f s (16 threads); each on one thread: climate %.0f ms, land %.0f ms, water %.0f ms"),
				Tiles.Num(), TileSecs, Ms[0] / FMath::Max(Built, 1), Ms[1] / FMath::Max(Built, 1), Ms[2] / FMath::Max(Built, 1));
		}
#endif
		if (FParse::Param(*Params, TEXT("StatsMapsOnly")) == false)
		{
			Gen.ProfileParts(20000);
		}
#if PROC_TERRAIN_STATS_TILES

		// -StatsProbe=X,Y: the ground in parts (m) along 200 m northwards through a point (km).
		FString Probe;
		if (FParse::Value(*Params, TEXT("StatsProbe="), Probe, false))
		{
			TArray<FString> Parts;
			Probe.ParseIntoArray(Parts, TEXT(","));
			const FProcLandTiles* Tiles = Gen.GetLandTiles();
			for (int32 i = -25; i <= 25 && Parts.Num() == 2; ++i)
			{
				const double X = FCString::Atod(*Parts[0]) * 1000.0 + i * 4.0, Y = FCString::Atod(*Parts[1]) * 1000.0;
				const TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> A = Tiles->Find(X, Y);
				const double H = Gen.GetHeight(X * 100.0, Y * 100.0) * 0.01, Crags = Tiles->CragsM(*A, X, Y), Broad = Tiles->SmoothHeightM(*A, X, Y);
				UE_LOG(LogTerrainStats, Display, TEXT("%4d m: ground %.1f, broad %.1f, crags %.1f, rest %.1f"), i * 4, H, Broad, Crags, H - Broad - Crags);
			}
		}

		// How far the rivers' water lies under the ground beside them (a river in a slot has been cut through something).
		{
			const FProcLandTiles* Tiles = Gen.GetLandTiles();
			int32 Looked = 0, Deep8 = 0, Deep20 = 0;
			TArray<TPair<double, FVector2D>> Slots;
			for (int32 Ty = -3; Ty <= 2; ++Ty)
			{
				for (int32 Tx = -3; Tx <= 2; ++Tx)
				{
					const TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> A = Tiles->GetTile(FIntPoint(Tx, Ty), 3);
					for (const int32 q : A->OwnSegs)
					{
						const FProcRiverSeg& G = A->Segs[q];
						const FVector2D At(A->X0 + G.P[2].X, A->Y0 + G.P[2].Y), Way = FVector2D(G.P[3] - G.P[1]).GetSafeNormal(), Across(-Way.Y, Way.X);
						const double Aside = G.Reach * 0.8 + 4.0;
						const double Lower = FMath::Min(Gen.GetHeight((At.X + Across.X * Aside) * 100.0, (At.Y + Across.Y * Aside) * 100.0),
							Gen.GetHeight((At.X - Across.X * Aside) * 100.0, (At.Y - Across.Y * Aside) * 100.0)) * 0.01 - G.Wl[2];
						++Looked;
						Deep8 += Lower > 8.0 ? 1 : 0;
						Deep20 += Lower > 20.0 ? 1 : 0;
						if (Lower > 12.0)
						{
							Slots.Add({ Lower, At / 1000.0 });
						}
					}
				}
			}
			Slots.Sort([](const TPair<double, FVector2D>& L, const TPair<double, FVector2D>& R) { return L.Key > R.Key; });
			FString Where;
			for (int32 i = 0; i < FMath::Min(8, Slots.Num()); ++i)
			{
				Where += FString::Printf(TEXT(" %.0f m at %.2f,%.2f;"), Slots[i].Key, Slots[i].Value.X, Slots[i].Value.Y);
			}
			UE_LOG(LogTerrainStats, Display, TEXT("Rivers under both their banks: of %d stretches, %d by over 8 m, %d by over 20 m.%s"), Looked, Deep8, Deep20, *Where);
		}

		// Do neighbouring tiles agree where they meet? (Each is worked out on its own window: the ground must not step.)
		{
			const FProcLandTiles* Tiles = Gen.GetLandTiles();
			int32 Nodes = 0, Off1 = 0, Off10 = 0;
			double Worst = 0.0;
			FVector2D WorstAt(0.0, 0.0);
			for (int32 Ty = -3; Ty <= 2; ++Ty)
			{
				for (int32 Tx = -3; Tx <= 2; ++Tx)
				{
					const TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> A = Tiles->GetTile(FIntPoint(Tx, Ty), 3), B = Tiles->GetTile(FIntPoint(Tx + 1, Ty), 3), D = Tiles->GetTile(FIntPoint(Tx, Ty + 1), 3);
					constexpr int32 Mn = FProcLandTiles::MacN, Tn = FProcLandTiles::TileNodes;
					for (int32 q = 2; q < Mn - 2; ++q)
					{
						for (int32 e = 0; e < 4; ++e)
						{
							const float Dx = A->Erosion[q * Mn + Tn + e] - B->Erosion[q * Mn + e], Dy = A->Erosion[(Tn + e) * Mn + q] - D->Erosion[e * Mn + q];
							for (const float V : { FMath::Abs(Dx), FMath::Abs(Dy) })
							{
								++Nodes;
								Off1 += V > 1.f ? 1 : 0;
								Off10 += V > 10.f ? 1 : 0;
								if (V > Worst)
								{
									Worst = V;
									WorstAt = FVector2D(A->X0 + (V == FMath::Abs(Dx) ? FProcLandTiles::TileM : q * 100.0), A->Y0 + (V == FMath::Abs(Dx) ? q * 100.0 : FProcLandTiles::TileM)) / 1000.0;
								}
							}
						}
					}
				}
			}
			UE_LOG(LogTerrainStats, Display, TEXT("Where tiles meet: %d nodes, %d differ by over 1 m, %d by over 10 m, at most %.1f m (at %.1f, %.1f km)"), Nodes, Off1, Off10, Worst, WorstAt.X, WorstAt.Y);
		}

		// -StatsMaps=X,Y,S+X,Y,S... -StatsDir=<folder>: shaded maps of squares (km: middle north, east; width) with the
		// rivers and lakes in them, as Map_<n>.png.
		FString MapList, MapDir;
		FParse::Value(*Params, TEXT("StatsMaps="), MapList, false);
		FParse::Value(*Params, TEXT("StatsDir="), MapDir, false);
		TArray<FString> Maps;
		MapList.ParseIntoArray(Maps, TEXT("+"));
		for (int32 MapIndex = 0; MapIndex < Maps.Num() && !MapDir.IsEmpty(); ++MapIndex)
		{
			TArray<FString> Parts;
			Maps[MapIndex].ParseIntoArray(Parts, TEXT(","));
			if (Parts.Num() < 3)
			{
				continue;
			}
			const double Cx = FCString::Atod(*Parts[0]), Cy = FCString::Atod(*Parts[1]), SizeKm = FCString::Atod(*Parts[2]);
			const FString Png = MapDir / FString::Printf(TEXT("Map_%d.png"), MapIndex);
			constexpr int32 Res = 1024;
			const double Px = SizeKm * 100000.0 / Res;
			TArray<FProcWorldSample> Smp;
			Smp.SetNum(Res * Res);
			ParallelFor(Res, [&](int32 Row)
			{
				for (int32 Col = 0; Col < Res; ++Col)
				{
					// North up, east right.
					Smp[Row * Res + Col] = Gen.Sample(Cx * 100000.0 + SizeKm * 50000.0 - (Row + 0.5) * Px, Cy * 100000.0 - SizeKm * 50000.0 + (Col + 0.5) * Px);
				}
			});
			TArray<FColor> Img;
			Img.SetNumUninitialized(Res * Res);
			auto Hat = [&](int32 C, int32 R) { return Smp[FMath::Clamp(R, 0, Res - 1) * Res + FMath::Clamp(C, 0, Res - 1)].HeightCm * 0.01; };
			for (int32 Row = 0; Row < Res; ++Row)
			{
				for (int32 Col = 0; Col < Res; ++Col)
				{
					const FProcWorldSample& S = Smp[Row * Res + Col];
					const double H = S.HeightCm * 0.01;
					const double Gx = (Hat(Col + 1, Row) - Hat(Col - 1, Row)) / (2.0 * Px * 0.01);
					const double Gy = (Hat(Col, Row - 1) - Hat(Col, Row + 1)) / (2.0 * Px * 0.01);
					const FVector Nrm = FVector(-Gx, -Gy, 1.0).GetSafeNormal();
					const float Shade = 0.25f + 0.85f * FMath::Max(float(FVector::DotProduct(Nrm, FVector(-0.6, 0.6, 0.8).GetSafeNormal())), 0.f);
					FLinearColor C;
					if ((S.Water > 0.5f || S.WaterBed > 0.7f) && H > -2.0)
					{
						C = S.Lake > 0.5f ? FLinearColor(0.10f, 0.30f, 0.75f) : FLinearColor(0.15f, 0.45f, 0.95f);
					}
					else if (H < 0.0)
					{
						C = FMath::Lerp(FLinearColor(0.35f, 0.7f, 0.8f), FLinearColor(0.03f, 0.1f, 0.3f), FMath::Clamp(float(-H) / 120.f, 0.f, 1.f));
					}
					else
					{
						const float Hn = FMath::Clamp(float(H) / 1800.f, 0.f, 1.f);
						C = FMath::Lerp(FLinearColor(0.42f, 0.58f, 0.30f), FLinearColor(0.55f, 0.48f, 0.38f), FMath::Min(Hn * 2.f, 1.f));
						C = FMath::Lerp(C, FLinearColor(0.2f, 0.38f, 0.18f), S.TreeCover * 0.6f);
						C = FMath::Lerp(C, FLinearColor(0.85f, 0.78f, 0.55f), S.Sand * 0.8f);
						C = FMath::Lerp(C, FLinearColor(0.95f, 0.95f, 0.97f), FMath::Clamp((float(H) - 1700.f) / 200.f, 0.f, 1.f));
						C *= Shade;
						C = FMath::Lerp(C, FLinearColor(0.6f, 0.62f, 0.5f), S.WaterBed * 0.5f * (1.f - S.Water));
					}
					Img[Row * Res + Col] = C.ToFColor(true);
				}
			}
			FImageUtils::SaveImageByExtension(*Png, FImageView(Img.GetData(), Res, Res));
			UE_LOG(LogTerrainStats, Display, TEXT("Map of %.1f km round %.1f,%.1f km written to %s"), SizeKm, Cx, Cy, *Png);
		}

#endif
		// -StatsViews=X,Y,D,A,U+...: quick drawings of the land (no plants): looking at X, Y (km) from D km off, standing A
		// degrees round from north, U metres above the ground there (or the sea), as View_<n>.png.
		FString ViewList;
		FParse::Value(*Params, TEXT("StatsViews="), ViewList, false);
		TArray<FString> Views;
		ViewList.ParseIntoArray(Views, TEXT("+"));
		for (int32 ViewIndex = 0; ViewIndex < Views.Num() && !MapDir.IsEmpty(); ++ViewIndex)
		{
			TArray<FString> Parts;
			Views[ViewIndex].ParseIntoArray(Parts, TEXT(","));
			if (Parts.Num() < 5)
			{
				continue;
			}
			const FVector2D At(FCString::Atod(*Parts[0]) * 1000.0, FCString::Atod(*Parts[1]) * 1000.0);
			const double Dist = FCString::Atod(*Parts[2]) * 1000.0, Round = FMath::DegreesToRadians(FCString::Atod(*Parts[3])), UpM = FCString::Atod(*Parts[4]);
			const FVector2D Eye2 = At + FVector2D(FMath::Cos(Round), FMath::Sin(Round)) * Dist;
			const FVector2D Fwd = (At - Eye2).GetSafeNormal(), Side(-Fwd.Y, Fwd.X);
			// The land as a raster in the view's own frame: finer near the target.
			constexpr int32 Rx = 1800, Ry = 1500;
			const double Wide = Dist * 1.5, Deep = Dist * 2.2, Sx = Wide / Rx, Sy = Deep / Ry;
			TArray<float> Hm;
			TArray<FColor> Cover;
			Hm.SetNumUninitialized(Rx * Ry);
			Cover.SetNumUninitialized(Rx * Ry);
			const double Began = FPlatformTime::Seconds();
			ParallelFor(Ry, [&](int32 j)
			{
				const FProcDetailScope Detail(FMath::Min(Sx, Sy) * 0.5);
				for (int32 i = 0; i < Rx; ++i)
				{
					const FVector2D Q = Eye2 + Fwd * ((j + 0.5) * Sy) + Side * ((i + 0.5) * Sx - Wide * 0.5);
					const FProcWorldSample Sm = Gen.Sample(Q.X * 100.0, Q.Y * 100.0);
					Hm[j * Rx + i] = float(FMath::Max(Sm.HeightCm * 0.01, 0.0));
					Cover[j * Rx + i] = FColor(uint8(Sm.TreeCover * 255.f), uint8(Sm.Sand * 255.f), uint8(FMath::Clamp(Sm.Water + Sm.Lake, 0.f, 1.f) * 255.f), Sm.HeightCm <= 0.0 ? 0 : 255);
				}
			});
			auto Hat = [&](double U, double V)
			{
				const double Gx = FMath::Clamp((U + Wide * 0.5) / Sx - 0.5, 0.0, Rx - 1.001), Gy = FMath::Clamp(V / Sy - 0.5, 0.0, Ry - 1.001);
				const int32 X = int32(Gx), Y = int32(Gy);
				const double Fx = Gx - X, Fy = Gy - Y;
				const float* R0 = &Hm[Y * Rx + X];
				return FMath::Lerp(FMath::Lerp(double(R0[0]), double(R0[1]), Fx), FMath::Lerp(double(R0[Rx]), double(R0[Rx + 1]), Fx), Fy);
			};
			const double EyeZ = Hat(0.0, 0.0) + UpM;
			double TopZ = 0.0;
			for (int32 i = -20; i <= 20; ++i)
			{
				TopZ = FMath::Max(TopZ, Hat(i * Dist * 0.02, Dist));
			}
			constexpr int32 Px = 1280, Py = 640;
			const double Tan = FMath::Tan(FMath::DegreesToRadians(27.0));
			const double Pitch = FMath::Atan2(TopZ * 0.5 - EyeZ, Dist);
			const FVector Sun = FVector(-0.35, 0.72, 0.6).GetSafeNormal(); // (ahead, right, up: over the right shoulder)
			TArray<FColor> Img;
			Img.SetNumUninitialized(Px * Py);
			ParallelFor(Px, [&](int32 x)
			{
				for (int32 y = 0; y < Py; ++y)
				{
					const double Cx = (2.0 * (x + 0.5) / Px - 1.0) * Tan, Cy = (1.0 - 2.0 * (y + 0.5) / Py) * Tan * Py / Px;
					const FVector D = FVector(FMath::Cos(Pitch) - Cy * FMath::Sin(Pitch), Cx, FMath::Sin(Pitch) + Cy * FMath::Cos(Pitch));
					double t = Dist * 0.02;
					bool bHit = false;
					while (t < Deep * 0.97)
					{
						const double Z = EyeZ + D.Z * t, G = Hat(D.Y * t, D.X * t);
						if (Z <= G)
						{
							bHit = true;
							break;
						}
						t += FMath::Max((Z - G) * 0.25, FMath::Min(Sx, Sy) * 0.6);
					}
					FLinearColor C = FMath::Lerp(FLinearColor(0.62f, 0.74f, 0.88f), FLinearColor(0.2f, 0.36f, 0.66f), FMath::Clamp(float(D.Z) * 2.2f, 0.f, 1.f));
					if (bHit)
					{
						const double U = D.Y * t, V = D.X * t, E = FMath::Max(Sx, Sy) * 0.8, G = Hat(U, V);
						const FVector N = FVector((Hat(U, V - E) - Hat(U, V + E)) / (2.0 * E), (Hat(U - E, V) - Hat(U + E, V)) / (2.0 * E), 1.0).GetSafeNormal();
						const FColor Cv = Cover[FMath::Clamp(int32(V / Sy), 0, Ry - 1) * Rx + FMath::Clamp(int32((U + Wide * 0.5) / Sx), 0, Rx - 1)];
						FLinearColor Ground = FMath::Lerp(FLinearColor(0.16f, 0.24f, 0.07f), FLinearColor(0.05f, 0.1f, 0.03f), Cv.R / 255.f);
						Ground = FMath::Lerp(Ground, FLinearColor(0.62f, 0.5f, 0.32f), Cv.G / 255.f);
						Ground = FMath::Lerp(Ground, FLinearColor(0.23f, 0.21f, 0.19f), FMath::Clamp(float(0.86 - N.Z) * 8.f, 0.f, 1.f));
						Ground = FMath::Lerp(Ground, FLinearColor(0.8f, 0.84f, 0.9f), FMath::Clamp(float(G - 1500.0) / 250.f, 0.f, 1.f) * FMath::Clamp(float(N.Z - 0.6) * 6.f, 0.f, 1.f));
						Ground = Cv.B > 120 || Cv.A == 0 ? FLinearColor(0.03f, 0.1f, 0.2f) : Ground;
						// (The shadow of what stands between it and the sun.)
						double Lit = FMath::Max(FVector::DotProduct(N, Sun), 0.0);
						for (double q = E * 2.0; q < 6000.0 && Lit > 0.0 && Cv.A; q *= 1.18)
						{
							if (Hat(U + Sun.Y * q, V + Sun.X * q) > G + Sun.Z * q + 2.0)
							{
								Lit = 0.0;
							}
						}
						C = Ground * float(0.28 + 0.16 * N.Z + 1.35 * Lit);
						C = FMath::Lerp(C, FLinearColor(0.55f, 0.66f, 0.8f), float(1.0 - FMath::Exp(-t / 45000.0)));
					}
					C.A = 1.f;
					Img[y * Px + x] = C.ToFColor(true);
				}
			});
			const FString ViewPng = MapDir / FString::Printf(TEXT("View_%d.png"), ViewIndex);
			FImageUtils::SaveImageByExtension(*ViewPng, FImageView(Img.GetData(), Px, Py));
			UE_LOG(LogTerrainStats, Display, TEXT("%s: top %.0f m, eye %.0f m up, land worked out in %.2f s"), *ViewPng, TopZ, EyeZ, FPlatformTime::Seconds() - Began);
		}
		if (FParse::Param(*Params, TEXT("StatsMapsOnly")))
		{
			return;
		}
		// Land shape over the 100 km square round the start: how much is hilly, how rough, how high.
		{
			constexpr int32 N = 400;
			const double Half = Gen.GetHalfSizeCm();
			const double Step = 2.0 * Half / N;
			TArray<float> H;
			H.SetNumZeroed(N * N);
			TArray<uint8> Biome;
			Biome.SetNumZeroed(N * N);
			ParallelFor(N, [&](int32 Y)
			{
				for (int32 X = 0; X < N; ++X)
				{
					const FProcWorldSample S = Gen.Sample(-Half + (X + 0.5) * Step, -Half + (Y + 0.5) * Step);
					H[Y * N + X] = float(S.HeightCm * 0.01);
					Biome[Y * N + X] = uint8(S.Biome);
				}
			});
			// Local relief: the spread of height within 1 km (5 x 5 samples of 250 m), on land away from the beach.
			int32 Land = 0, Flat = 0, Rolling = 0, Hilly = 0, Steep = 0;
			double SumRelief[ProcBiomeCount] = {};
			int32 CountRelief[ProcBiomeCount] = {};
			for (int32 Y = 2; Y < N - 2; ++Y)
			{
				for (int32 X = 2; X < N - 2; ++X)
				{
					const float Hc = H[Y * N + X];
					if (Hc < 4.f)
					{
						continue;
					}
					float Lo = 1e9f, Hi = -1e9f;
					for (int32 j = -2; j <= 2; ++j)
					{
						for (int32 i = -2; i <= 2; ++i)
						{
							Lo = FMath::Min(Lo, H[(Y + j) * N + X + i]);
							Hi = FMath::Max(Hi, H[(Y + j) * N + X + i]);
						}
					}
					const float Relief = Hi - Lo;
					++Land;
					Flat += Relief < 10.f ? 1 : 0;
					Rolling += Relief >= 10.f && Relief < 40.f ? 1 : 0;
					Hilly += Relief >= 40.f && Relief < 150.f ? 1 : 0;
					Steep += Relief >= 150.f ? 1 : 0;
					SumRelief[Biome[Y * N + X]] += Relief;
					CountRelief[Biome[Y * N + X]]++;
				}
			}
			const double L = FMath::Max(Land, 1);
			UE_LOG(LogTerrainStats, Display, TEXT("Relief within 1 km (land over 4 m): flat <10 m %.1f%%, rolling 10-40 m %.1f%%, hilly 40-150 m %.1f%%, mountainous %.1f%%"),
				100.0 * Flat / L, 100.0 * Rolling / L, 100.0 * Hilly / L, 100.0 * Steep / L);
			FString Line;
			for (int32 b = 1; b < ProcBiomeCount; ++b)
			{
				if (CountRelief[b] > 0)
				{
					Line += FString::Printf(TEXT("  %s %.0f m"), FProcWorldGenerator::BiomeName(EProcBiome(b)), SumRelief[b] / CountRelief[b]);
				}
			}
			UE_LOG(LogTerrainStats, Display, TEXT("Mean relief by biome:%s"), *Line);
		}

		// Walking-scale relief: the rise and fall within 200 m (a 100 m grid), on land over 4 m.
		{
			constexpr int32 N = 1000;
			const double Half = Gen.GetHalfSizeCm();
			const double Step = 2.0 * Half / N;
			TArray<float> H;
			H.SetNumZeroed(N * N);
			TArray<uint8> Bi;
			Bi.SetNumZeroed(N * N);
			const double TH = FPlatformTime::Seconds();
			ParallelFor(N, [&](int32 Y)
			{
				for (int32 X = 0; X < N; ++X)
				{
					H[Y * N + X] = float(Gen.GetHeight(-Half + (X + 0.5) * Step, -Half + (Y + 0.5) * Step) * 0.01);
				}
			});
			// (The biome on a coarser grid, for the lowland's own numbers.)
			ParallelFor(N / 4, [&](int32 Y4)
			{
				for (int32 X4 = 0; X4 < N / 4; ++X4)
				{
					const uint8 B = uint8(Gen.Sample(-Half + (X4 * 4 + 2) * Step, -Half + (Y4 * 4 + 2) * Step).Biome);
					for (int32 j = 0; j < 4; ++j)
					{
						for (int32 i = 0; i < 4; ++i)
						{
							Bi[(Y4 * 4 + j) * N + X4 * 4 + i] = B;
						}
					}
				}
			});
			const double Secs = FPlatformTime::Seconds() - TH;
			int64 Bins[5] = {};
			int64 Land = 0;
			int64 LowBins[5] = {};
			int64 Low = 0;
			for (int32 Y = 2; Y < N - 2; ++Y)
			{
				for (int32 X = 2; X < N - 2; ++X)
				{
					if (H[Y * N + X] < 4.f)
					{
						continue;
					}
					float Lo = 1e9f, Hi = -1e9f;
					for (int32 j = -2; j <= 2; ++j)
					{
						for (int32 i = -2; i <= 2; ++i)
						{
							Lo = FMath::Min(Lo, H[(Y + j) * N + X + i]);
							Hi = FMath::Max(Hi, H[(Y + j) * N + X + i]);
						}
					}
					const float R = Hi - Lo;
					const int32 Bin = R < 5.f ? 0 : (R < 15.f ? 1 : (R < 40.f ? 2 : (R < 100.f ? 3 : 4)));
					Bins[Bin]++;
					++Land;
					const EProcBiome B = EProcBiome(Bi[Y * N + X]);
					if (B == EProcBiome::Grassland || B == EProcBiome::Forest || B == EProcBiome::Hills)
					{
						LowBins[Bin]++;
						++Low;
					}
				}
			}
			const double L = FMath::Max<double>(double(Land), 1.0);
			UE_LOG(LogTerrainStats, Display, TEXT("Relief within 200 m (land over 4 m, %lld points): flat <5 m %.1f%%, gentle 5-15 m %.1f%%, rolling 15-40 m %.1f%%, hilly 40-100 m %.1f%%, steep %.1f%%  (heights took %.2f s)"),
				Land, 100.0 * Bins[0] / L, 100.0 * Bins[1] / L, 100.0 * Bins[2] / L, 100.0 * Bins[3] / L, 100.0 * Bins[4] / L, Secs);
			const double Lo = FMath::Max<double>(double(Low), 1.0);
			UE_LOG(LogTerrainStats, Display, TEXT("  the lowland only (grassland, forest and hills, %lld points): flat %.1f%%, gentle %.1f%%, rolling %.1f%%, hilly %.1f%%, steep %.1f%%"),
				Low, 100.0 * LowBins[0] / Lo, 100.0 * LowBins[1] / Lo, 100.0 * LowBins[2] / Lo, 100.0 * LowBins[3] / Lo, 100.0 * LowBins[4] / Lo);
		}

		// Trees per hectare by biome, from the level's own foliage table and tree settings.
		if (AProceduralOceanWorld* Actor = FindLevelActor())
		{
			FProcForest Forest(Actor->Foliage, Actor->FoliageDensityScale, Actor->MinTreeSpacingM, Actor->ForestFill, Settings.TreeLineM);
			// Squares of 100 m on a 2.5 km grid over the 100 km square (the trees in each, by the biome at each tree).
			const double Half = Gen.GetHalfSizeCm();
			const double Grid = 250000.0, Sq = 10000.0;
			const int32 NG = FMath::FloorToInt32(2.0 * Half / Grid);
			double Trees[ProcBiomeCount] = {}, Under[ProcBiomeCount] = {}, Shrubs[ProcBiomeCount] = {}, Area[ProcBiomeCount] = {};
			FCriticalSection Lock;
			ParallelFor(NG, [&](int32 Gy)
			{
				double LocalTrees[ProcBiomeCount] = {}, LocalUnder[ProcBiomeCount] = {}, LocalShrubs[ProcBiomeCount] = {}, LocalArea[ProcBiomeCount] = {};
				for (int32 Gx = 0; Gx < NG; ++Gx)
				{
					const FVector2D Min(-Half + Gx * Grid, -Half + Gy * Grid);
					// The square's biome mix from a 5 x 5 look over it.
					int32 Votes[ProcBiomeCount] = {};
					for (int32 j = 0; j < 5; ++j)
					{
						for (int32 i = 0; i < 5; ++i)
						{
							Votes[int32(Gen.Sample(Min.X + (i + 0.5) * Sq / 5.0, Min.Y + (j + 0.5) * Sq / 5.0).Biome)]++;
						}
					}
					int32 Best = 0;
					for (int32 b = 1; b < ProcBiomeCount; ++b)
					{
						Best = Votes[b] > Votes[Best] ? b : Best;
					}
					if (Votes[Best] < 20 || Best == int32(EProcBiome::Ocean))
					{
						continue; // a mixed square: left out
					}
					TArray<FProcForest::FSite> Sites;
					Forest.GetSites(Gen, Min, Min + FVector2D(Sq, Sq), Sites, 7u); // canopy, understorey, shrubs
					for (const FProcForest::FSite& S : Sites)
					{
						(S.Layer == 0 ? LocalTrees : S.Layer == 1 ? LocalUnder : LocalShrubs)[Best] += 1.0;
					}
					LocalArea[Best] += 1.0; // hectares
				}
				FScopeLock L(&Lock);
				for (int32 b = 0; b < ProcBiomeCount; ++b)
				{
					Trees[b] += LocalTrees[b];
					Under[b] += LocalUnder[b];
					Shrubs[b] += LocalShrubs[b];
					Area[b] += LocalArea[b];
				}
			});
			FString Line;
			for (int32 b = 1; b < ProcBiomeCount; ++b)
			{
				if (Area[b] > 0.0)
				{
					Line += FString::Printf(TEXT("  %s %.0f+%.0f+%.0f/ha (%.0f ha)"), FProcWorldGenerator::BiomeName(EProcBiome(b)),
						Trees[b] / Area[b], Under[b] / Area[b], Shrubs[b] / Area[b], Area[b]);
				}
			}
			UE_LOG(LogTerrainStats, Display, TEXT("Canopy trees + small trees and saplings + bushes per hectare (spacing %.1f m, fill %.2f):%s"), Actor->MinTreeSpacingM, Actor->ForestFill, *Line);

			// -StatsWoods=X,Y (km): the climate at a place, and what stands in the 100 m square there.
			FString At;
			TArray<FString> Parts;
			if (FParse::Value(*Params, TEXT("StatsWoods="), At, false) && At.ParseIntoArray(Parts, TEXT(",")) == 2)
			{
				const FVector2D P(FCString::Atod(*Parts[0]) * 100000.0, FCString::Atod(*Parts[1]) * 100000.0);
				const FProcWorldSample Smp = Gen.Sample(P.X, P.Y);
				TArray<FProcForest::FSite> Sites;
				Forest.GetSites(Gen, P - FVector2D(5000.0, 5000.0), P + FVector2D(5000.0, 5000.0), Sites, 7u);
				TMap<FString, int32> Count;
				for (const FProcForest::FSite& S : Sites)
				{
					const FPlantSpecies* Sp = Forest.SpeciesOfRow(S.TypeIndex);
					Count.FindOrAdd(Sp ? Sp->Name : FString(TEXT("?")))++;
				}
				FString List;
				for (const TPair<FString, int32>& C : Count)
				{
					List += FString::Printf(TEXT("  %s %d"), *C.Key, C.Value);
				}
				UE_LOG(LogTerrainStats, Display, TEXT("Woods at %s: %s | biome %s, tree cover %.2f, dryness %.2f, %d spots filled:%s"), *At,
					*OceanPlantMap::Describe(Gen, P.X, P.Y).Replace(TEXT("\n"), TEXT(" / ")), FProcWorldGenerator::BiomeName(Smp.Biome), Smp.TreeCover, Smp.Dryness, Sites.Num(), *List);
			}
		}
		else
		{
			UE_LOG(LogTerrainStats, Warning, TEXT("TerrainStats: no world actor in /Game/Levels/OceanWorld, no tree counts"));
		}
	}
}
#endif
