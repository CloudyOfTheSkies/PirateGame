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
			// (Those times are taken with every thread busy: the water again for a few tiles, one at a time, on this thread.)
			{
				double Sum = 0.0, Most = 0.0;
				int32 Count = 0;
				for (int32 Ty = -2; Ty <= 1; ++Ty)
				{
					for (int32 Tx = -2; Tx <= 1; Tx += 3)
					{
						const double Ms1 = LT->TimeWaterStage(FIntPoint(Tx, Ty));
						Sum += Ms1;
						Most = FMath::Max(Most, Ms1);
						++Count;
					}
				}
				UE_LOG(LogTerrainStats, Display, TEXT("Water stage alone on one thread: %d tiles, %.0f ms on average, %.0f ms at most"), Count, Sum / FMath::Max(Count, 1), Most);
				UE_LOG(LogTerrainStats, Display, TEXT("Ground cost: %s"), *LT->ProfileGround(FIntPoint(-1, -1), 20000));
			}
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
			int32 Looked = 0, Deep8 = 0, Deep20 = 0, DeepValley = 0, DeepCut = 0, DeepSteep = 0, DeepWinds = 0;
			double SumValley = 0.0, SumCut = 0.0;
			TArray<TPair<double, FVector2D>> Slots;
			for (int32 Ty = -3; Ty <= 2; ++Ty)
			{
				for (int32 Tx = -3; Tx <= 2; ++Tx)
				{
					const TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> A = Tiles->GetTile(FIntPoint(Tx, Ty), 3);
					for (const int32 q : A->OwnSegs)
					{
						const FProcRiverSeg& G = A->Segs[q];
						if (G.Flags & FProcRiverSeg::FlagOutOfLake)
						{
							continue; // (half of it is in the lake)
						}
						const FVector2D At(A->X0 + G.P[2].X, A->Y0 + G.P[2].Y), Way = FVector2D(G.P[3] - G.P[1]).GetSafeNormal(), Across(-Way.Y, Way.X);
						// (Measured as far out as before the meanders, so the numbers stay comparable: the reach a straight river had.)
						const double OldReach = G.Half() + G.BankW() + G.ValleyReach() + FMath::Min(0.8 * G.Width + 0.8, 22.0) + 2.0;
						const double Aside = OldReach * 0.8 + 4.0;
						const double Lower = FMath::Min(Gen.GetHeight((At.X + Across.X * Aside) * 100.0, (At.Y + Across.Y * Aside) * 100.0),
							Gen.GetHeight((At.X - Across.X * Aside) * 100.0, (At.Y - Across.Y * Aside) * 100.0)) * 0.01 - G.Wl[2];
						++Looked;
						Deep8 += Lower > 8.0 ? 1 : 0;
						Deep20 += Lower > 20.0 ? 1 : 0;
						if (Lower > 8.0)
						{
							// Why: the valley itself deep there (its sides over its floor on the land without its rivers), or the water cut
							// down under that land at its line; and how steep it falls.
							const double Floor = Tiles->DryLandM(*A, At.X, At.Y);
							const double Sides = FMath::Min(Tiles->DryLandM(*A, At.X + Across.X * Aside, At.Y + Across.Y * Aside), Tiles->DryLandM(*A, At.X - Across.X * Aside, At.Y - Across.Y * Aside));
							const double Fall = FMath::Max(double(G.Wl[0] - G.Wl[4]), 0.0) / FMath::Max(double(G.Cum[4]), 1.0);
							DeepValley += Sides - Floor > 6.0 ? 1 : 0;
							DeepCut += Floor - G.Wl[2] > 4.0 ? 1 : 0;
							DeepSteep += Fall > 0.03 ? 1 : 0;
							DeepWinds += G.Winds() ? 1 : 0;
							SumValley += Sides - Floor;
							SumCut += Floor - G.Wl[2];
						}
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
			UE_LOG(LogTerrainStats, Display, TEXT("  of those over 8 m: in a valley over 6 m deep on the land without its rivers at %d (%.1f m on average), the water cut over 4 m under that land at its line at %d (%.1f m on average); falling over 3%% at %d; winding at %d"),
				DeepValley, SumValley / FMath::Max(Deep8, 1), DeepCut, SumCut / FMath::Max(Deep8, 1), DeepSteep, DeepWinds);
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

		// The rivers' own checks, over the 6 x 6 tiles round the start.
		{
			const FProcLandTiles* Tiles = Gen.GetLandTiles();
			TArray<TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>> Ts;
			for (int32 Ty = -3; Ty <= 2; ++Ty)
			{
				for (int32 Tx = -3; Tx <= 2; ++Tx)
				{
					Ts.Add(Tiles->GetTile(FIntPoint(Tx, Ty), 3));
				}
			}
			auto Line = [&](const FProcLandTile& T, const FProcRiverSeg& S, TArray<FVector3f>& Out)
			{
				Out.Reset();
				Tiles->ChannelLine(T, S, 2.0, Out);
			};
			auto Length = [](const TArray<FVector3f>& L)
			{
				double Sum = 0.0;
				for (int32 i = 1; i < L.Num(); ++i)
				{
					Sum += FVector2f::Distance(FVector2f(L[i - 1]), FVector2f(L[i]));
				}
				return Sum;
			};

			// How much they wind by how steep: over reaches of at least 25 widths (and 150 m), the length of the channel over the
			// straight line from end to end, by the water's fall over that line.
			{
				static const double Edges[] = { 0.001, 0.003, 0.01, 0.03, 0.1 };
				constexpr int32 NBins = 6;
				double SumSin[NBins] = {}, SumSinW[NBins] = {};
				int32 Count[NBins] = {}, Straight[NBins] = {}, CountW[NBins] = {};
				TArray<FVector3f> L;
				for (const TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>& T : Ts)
				{
					TMap<FIntPoint, int32> ByNode;
					for (int32 s = 0; s < T->Segs.Num(); ++s)
					{
						ByNode.Add(FIntPoint(T->Segs[s].NodeX, T->Segs[s].NodeY), s);
					}
					for (const int32 First : T->OwnSegs)
					{
						const FProcRiverSeg& S0 = T->Segs[First];
						const double Want = FMath::Max(25.0 * S0.Width, 150.0);
						double Run = 0.0;
						FVector2f Start(0.f, 0.f), End(0.f, 0.f);
						float W0 = 0.f, W1 = 0.f;
						int32 s = First;
						bool bFirst = true;
						while (Run < Want)
						{
							const FProcRiverSeg& S = T->Segs[s];
							Line(*T, S, L);
							if (bFirst)
							{
								Start = FVector2f(L[0]);
								W0 = L[0].Z;
								bFirst = false;
							}
							Run += Length(L);
							End = FVector2f(L.Last());
							W1 = L.Last().Z;
							const int32* Next = ByNode.Find(FIntPoint(S.ToX, S.ToY));
							if (!Next || (S.Flags & (FProcRiverSeg::FlagIntoLake | FProcRiverSeg::FlagIntoSea)))
							{
								break;
							}
							s = *Next;
						}
						const double Chord = FVector2f::Distance(Start, End);
						if (Run < Want || Chord < 1.0)
						{
							continue;
						}
						const double Sin = Run / Chord, Slope = FMath::Max(double(W0 - W1), 0.0) / Chord;
						int32 b = 0;
						while (b < NBins - 1 && Slope >= Edges[b])
						{
							++b;
						}
						SumSin[b] += Sin;
						Count[b]++;
						Straight[b] += Sin < 1.05 ? 1 : 0;
						if (S0.Width >= 5.f)
						{
							SumSinW[b] += Sin;
							CountW[b]++;
						}
					}
				}
				FString Bins;
				static const TCHAR* Names[NBins] = { TEXT("<0.1%"), TEXT("0.1-0.3%"), TEXT("0.3-1%"), TEXT("1-3%"), TEXT("3-10%"), TEXT(">10%") };
				for (int32 b = 0; b < NBins; ++b)
				{
					Bins += FString::Printf(TEXT("  %s: %.2f (%d reaches, %.0f%% under 1.05; 5 m wide and over %.2f of %d)"), Names[b], SumSin[b] / FMath::Max(Count[b], 1), Count[b],
						100.0 * Straight[b] / FMath::Max(Count[b], 1), SumSinW[b] / FMath::Max(CountW[b], 1), CountW[b]);
				}
				UE_LOG(LogTerrainStats, Display, TEXT("Rivers' sinuosity by slope (channel over straight line, reaches of 25 widths):%s"), *Bins);
			}

			// How many stretches meander (and how widely), and the oxbow lakes.
			{
				int32 Own = 0, Winding = 0, Wide = 0, Oxbows = 0;
				FString OxWhere, LoopWhere;
				FVector2f LastLoop(-1e9f, -1e9f);
				double Len = 0.0, LenWinding = 0.0;
				for (const TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>& T : Ts)
				{
					for (const int32 q : T->OwnSegs)
					{
						const FProcRiverSeg& S = T->Segs[q];
						++Own;
						Len += S.Cum[4];
						if (S.Omega[0] > 0.f || S.Omega[1] > 0.f)
						{
							++Winding;
							LenWinding += S.Cum[4];
							Wide += FMath::Min(S.Omega[0], S.Omega[1]) >= 1.4f ? 1 : 0;
						}
						if (S.OxR > 0.f && Oxbows < 6)
						{
							OxWhere += FString::Printf(TEXT(" %.2f,%.2f (%.0f m wide);"), (T->X0 + S.OxC.X) / 1000.0, (T->Y0 + S.OxC.Y) / 1000.0, S.Width);
						}
						Oxbows += S.OxR > 0.f ? 1 : 0;
						if (S.Width >= 8.f && FMath::Min(S.Omega[0], S.Omega[1]) >= 1.4f && LoopWhere.Len() < 200 && FVector2f::Distance(S.P[2], LastLoop) > 3000.f)
						{
							LoopWhere += FString::Printf(TEXT(" %.2f,%.2f (%.0f m wide);"), (T->X0 + S.P[2].X) / 1000.0, (T->Y0 + S.P[2].Y) / 1000.0, S.Width);
							LastLoop = S.P[2];
						}
					}
				}
				UE_LOG(LogTerrainStats, Display, TEXT("Rivers' meanders: %d of %d stretches wind (%.0f%% of the length), %d in wide loops (turning up to 1.4 rad and over); %d oxbow lakes"),
					Winding, Own, 100.0 * LenWinding / FMath::Max(Len, 1.0), Wide, Oxbows);
				UE_LOG(LogTerrainStats, Display, TEXT("  oxbows at (km):%s  wide loops on rivers 8 m wide and over at:%s"), *OxWhere, *LoopWhere);
			}

			// How tight their bends are, and whether a river's channel crosses its own or another's (4 m wide and over; a stream
			// runs into the river it joins, so not where they meet).
			{
				struct FLineOf
				{
					TArray<FVector3f> Pts;
					FBox2f Box = FBox2f(ForceInit);
				};
				int32 Bends = 0, Tight2 = 0, Tight15 = 0, Tight1 = 0, Looked = 0, OwnCross = 0, OtherCross = 0;
				FString OwnWhere, OtherWhere;
				auto Crosses = [](const TArray<FVector3f>& La, const TArray<FVector3f>& Lb, bool bSame, FVector2f& Where)
				{
					auto Side = [](const FVector3f& P, const FVector3f& Q, const FVector3f& R) { return (Q.X - P.X) * (R.Y - P.Y) - (Q.Y - P.Y) * (R.X - P.X); };
					for (int32 i = 1; i < La.Num(); ++i)
					{
						for (int32 j = bSame ? i + 2 : 1; j < Lb.Num(); ++j)
						{
							if (Side(La[i - 1], La[i], Lb[j - 1]) * Side(La[i - 1], La[i], Lb[j]) < 0.f && Side(Lb[j - 1], Lb[j], La[i - 1]) * Side(Lb[j - 1], Lb[j], La[i]) < 0.f)
							{
								Where = FVector2f(La[i]);
								return true;
							}
						}
					}
					return false;
				};
				for (const TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>& T : Ts)
				{
					TArray<FLineOf> Lines;
					Lines.SetNum(T->Segs.Num());
					for (int32 s = 0; s < T->Segs.Num(); ++s)
					{
						Tiles->ChannelLine(*T, T->Segs[s], 20.0, Lines[s].Pts);
						for (const FVector3f& P : Lines[s].Pts)
						{
							Lines[s].Box += FVector2f(P);
						}
					}
					for (const int32 q : T->OwnSegs)
					{
						const FProcRiverSeg& S = T->Segs[q];
						const TArray<FVector3f>& La = Lines[q].Pts;
						if (S.Omega[0] > 0.f && S.Omega[1] > 0.f && S.JoinFrom >= 1.f)
						{
							double Least = 1e9;
							for (int32 i = 1; i + 1 < La.Num(); ++i)
							{
								const FVector2f A(La[i] - La[i - 1]), B(La[i + 1] - La[i]);
								const double Len = 0.5 * (A.Size() + B.Size());
								if (Len > 0.1 * S.Width)
								{
									Least = FMath::Min(Least, Len / FMath::Max(double(FMath::Acos(FMath::Clamp(A.GetSafeNormal() | B.GetSafeNormal(), -1.f, 1.f))), 1e-4));
								}
							}
							++Bends;
							Tight2 += Least < 2.0 * S.Width ? 1 : 0;
							Tight15 += Least < 1.5 * S.Width ? 1 : 0;
							Tight1 += Least < S.Width ? 1 : 0;
						}
						if (S.Width < 4.f)
						{
							continue;
						}
						++Looked;
						bool bOwn = false, bOther = false;
						FVector2f At(0.f, 0.f);
						for (int32 o = 0; o < T->Segs.Num(); ++o)
						{
							const FProcRiverSeg& O = T->Segs[o];
							if (!Lines[o].Box.Intersect(Lines[q].Box))
							{
								continue;
							}
							// (Those that meet at a node share its place: on the same river they count as itself, a side stream not at all.)
							const FIntPoint Sf(S.NodeX, S.NodeY), St(S.ToX, S.ToY), Of(O.NodeX, O.NodeY), To(O.ToX, O.ToY);
							const bool bNext = St == Of || To == Sf;
							if ((To == St && o != q) || !Crosses(La, Lines[o].Pts, o == q, At))
							{
								continue;
							}
							const bool bSelf = o == q || (bNext && FMath::Max(S.Width, O.Width) < 1.4f * FMath::Min(S.Width, O.Width));
							if (bSelf && !bOwn)
							{
								bOwn = true;
								++OwnCross;
								OwnWhere += OwnWhere.Len() < 200 ? FString::Printf(TEXT(" %.2f,%.2f (%.0f m wide);"), (T->X0 + At.X) / 1000.0, (T->Y0 + At.Y) / 1000.0, S.Width) : FString();
							}
							else if (!bSelf && !bNext && !bOther)
							{
								bOther = true;
								++OtherCross;
								OtherWhere += OtherWhere.Len() < 200 ? FString::Printf(TEXT(" %.2f,%.2f (%.0f and %.0f m wide);"), (T->X0 + At.X) / 1000.0, (T->Y0 + At.Y) / 1000.0, S.Width, O.Width) : FString();
							}
						}
					}
				}
				UE_LOG(LogTerrainStats, Display, TEXT("Rivers' tightest bends: of %d winding stretches, a radius under 2 widths on %d, under 1.5 on %d, under 1 on %d"), Bends, Tight2, Tight15, Tight1);
				UE_LOG(LogTerrainStats, Display, TEXT("Rivers crossing: of %d stretches 4 m wide and over, %d cross their own river,%s %d another away from where they meet:%s"), Looked, OwnCross, *OwnWhere, OtherCross, *OtherWhere);
			}

			// The water's edge: is the ground beside the water mesh above it (no water hanging in the air), and under it in the
			// middle (no channel buried)? At the middle of each stretch.
			{
				int32 Looked = 0, Float03 = 0, Float2 = 0, Buried = 0, Joins = 0, JoinsBuried = 0, BroadLow = 0, Hanging = 0;
				FString JoinsWhere, BuriedWhere;
				TArray<TPair<double, FVector2D>> Worst;
				TArray<FVector3f> L;
				for (const TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>& T : Ts)
				{
					TMap<FIntPoint, int32> ByNode;
					for (int32 s = 0; s < T->Segs.Num(); ++s)
					{
						ByNode.Add(FIntPoint(T->Segs[s].NodeX, T->Segs[s].NodeY), s);
					}
					for (const int32 q : T->OwnSegs)
					{
						const FProcRiverSeg& S = T->Segs[q];
						Line(*T, S, L);
						if (L.Num() < 3 || (S.Flags & FProcRiverSeg::FlagOutOfLake))
						{
							continue;
						}
						// (Does its water end where the next stretch's begins?)
						if (const int32* Into = (S.Flags & FProcRiverSeg::FlagIntoLake) ? nullptr : ByNode.Find(FIntPoint(S.ToX, S.ToY)))
						{
							Hanging += FMath::Abs(T->Segs[*Into].Wl[0] - S.Wl[4]) > 0.5f ? 1 : 0;
						}
						// (And all along a side stream's bend into the river it joins: its bed must be there under its water.)
						if (S.JoinFrom < 1.f)
						{
							bool bBuried = false;
							for (int32 i = FMath::FloorToInt32(S.JoinFrom * (L.Num() - 1)); i < L.Num() && !bBuried; i += FMath::Max(1, L.Num() / 40))
							{
								bBuried = Gen.GetHeight((T->X0 + L[i].X) * 100.0, (T->Y0 + L[i].Y) * 100.0) * 0.01 > L[i].Z + 0.05;
								if (bBuried && JoinsWhere.Len() < 200)
								{
									JoinsWhere += FString::Printf(TEXT(" %.2f,%.2f;"), (T->X0 + L[i].X) / 1000.0, (T->Y0 + L[i].Y) / 1000.0);
								}
							}
							++Joins;
							JoinsBuried += bBuried ? 1 : 0;
						}
						const int32 m = L.Num() / 2;
						const FVector2D Mid(T->X0 + L[m].X, T->Y0 + L[m].Y);
						const FVector2D Way = FVector2D(FVector2f(L[m + 1]) - FVector2f(L[m - 1])).GetSafeNormal(), Across(-Way.Y, Way.X);
						const double Edge = S.Half() + 0.5 * S.BankW() + 0.5;
						const double Water = L[m].Z;
						const double Low = FMath::Min(Gen.GetHeight((Mid.X + Across.X * Edge) * 100.0, (Mid.Y + Across.Y * Edge) * 100.0), Gen.GetHeight((Mid.X - Across.X * Edge) * 100.0, (Mid.Y - Across.Y * Edge) * 100.0)) * 0.01;
						const double Bed = Gen.GetHeight(Mid.X * 100.0, Mid.Y * 100.0) * 0.01;
						++Looked;
						Float03 += Low < Water - 0.3 ? 1 : 0;
						Float2 += Low < Water - 2.0 ? 1 : 0;
						Buried += Bed > Water + 0.05 ? 1 : 0;
						if (Bed > Water + 0.05 && BuriedWhere.Len() < 400)
						{
							BuriedWhere += FString::Printf(TEXT(" %.1f m at %.3f,%.3f (%.1f m wide, water %.1f, flags %d);"), Bed - Water, Mid.X / 1000.0, Mid.Y / 1000.0, S.Width, Water, S.Flags);
						}
						if (Low < Water - 2.0)
						{
							// (The broad ground itself under the water there, or cut away or roughened since.)
							BroadLow += Tiles->SmoothHeightM(*T, Mid.X, Mid.Y) < Water - 1.0 ? 1 : 0;
						}
						if (Low < Water - 2.0)
						{
							Worst.Add({ Water - Low, Mid / 1000.0 });
						}
					}
				}
				Worst.Sort([](const TPair<double, FVector2D>& A, const TPair<double, FVector2D>& B) { return A.Key > B.Key; });
				FString Where;
				for (int32 i = 0; i < FMath::Min(5, Worst.Num()); ++i)
				{
					Where += FString::Printf(TEXT(" %.1f m at %.2f,%.2f;"), Worst[i].Key, Worst[i].Value.X, Worst[i].Value.Y);
				}
				UE_LOG(LogTerrainStats, Display, TEXT("Rivers' water edge: of %d stretches, the ground beside the water lower than it by over 0.3 m at %d, over 2 m at %d; the bed above the water at %d.%s"),
					Looked, Float03, Float2, Buried, *Where);
				UE_LOG(LogTerrainStats, Display, TEXT("  of those over 2 m, the broad ground itself lower than the water at %d; stretches whose water ends over 0.5 m off the next one's: %d; side streams bending into a river: %d, the ground over their water somewhere along the bend at %d.%s"),
					BroadLow, Hanging, Joins, JoinsBuried, *JoinsWhere);
				if (!BuriedWhere.IsEmpty())
				{
					UE_LOG(LogTerrainStats, Display, TEXT("  the bed above the water:%s"), *BuriedWhere);
				}
			}

			// Do neighbouring tiles draw the same river where they meet? (A stretch near the edge is worked out by both.)
			{
				int32 Pairs = 0, Off05 = 0, OffArea = 0;
				FString SameWidth;
				double WorstOff = 0.0;
				FVector2D WorstAt(0.0, 0.0);
				TArray<FVector3f> La, Lb;
				for (int32 a = 0; a < Ts.Num(); ++a)
				{
					for (int32 b = 0; b < Ts.Num(); ++b)
					{
						const FProcLandTile& A = *Ts[a];
						const FProcLandTile& B = *Ts[b];
						if (a == b || FMath::Abs(A.Key.X - B.Key.X) > 1 || FMath::Abs(A.Key.Y - B.Key.Y) > 1)
						{
							continue;
						}
						TMap<FIntPoint, int32> ByNode;
						for (int32 s = 0; s < B.Segs.Num(); ++s)
						{
							ByNode.Add(FIntPoint(B.Segs[s].NodeX, B.Segs[s].NodeY), s);
						}
						for (const int32 q : A.OwnSegs)
						{
							const FProcRiverSeg& Sa = A.Segs[q];
							const int32* Found = ByNode.Find(FIntPoint(Sa.NodeX, Sa.NodeY));
							if (!Found)
							{
								continue;
							}
							const FProcRiverSeg& Sb = B.Segs[*Found];
							Line(A, Sa, La);
							Line(B, Sb, Lb);
							double Off = FMath::Abs(Sa.Width - Sb.Width);
							if (La.Num() != Lb.Num())
							{
								Off = 1e3;
							}
							else
							{
								for (int32 i = 0; i < La.Num(); ++i)
								{
									const FVector2D Pa(A.X0 + La[i].X, A.Y0 + La[i].Y), Pb(B.X0 + Lb[i].X, B.Y0 + Lb[i].Y);
									Off = FMath::Max3(Off, FVector2D::Distance(Pa, Pb), double(FMath::Abs(La[i].Z - Lb[i].Z)));
								}
							}
							++Pairs;
							Off05 += Off > 0.5 ? 1 : 0;
							// (A different width: the land draining into it differs, as the two windows see it.)
							OffArea += Off > 0.5 && FMath::Abs(Sa.Width - Sb.Width) > 0.01f ? 1 : 0;
							if (Off > 0.5 && FMath::Abs(Sa.Width - Sb.Width) <= 0.01f && SameWidth.Len() < 400)
							{
								SameWidth += FString::Printf(TEXT(" %.2f,%.2f (%.1f m wide, %.1f m off);"), (A.X0 + Sa.P[0].X) / 1000.0, (A.Y0 + Sa.P[0].Y) / 1000.0, Sa.Width, Off);
							}
							if (Off > WorstOff)
							{
								WorstOff = Off;
								WorstAt = FVector2D(A.X0 + Sa.P[0].X, A.Y0 + Sa.P[0].Y) / 1000.0;
							}
						}
					}
				}
				UE_LOG(LogTerrainStats, Display, TEXT("Rivers where tiles meet: %d stretches drawn by two tiles, %d differ by over 0.5 m (%d of them in width: the land draining into them differs), at most %.2f m (at %.2f, %.2f km)"), Pairs, Off05, OffArea, WorstOff, WorstAt.X, WorstAt.Y);
				if (!SameWidth.IsEmpty())
				{
					UE_LOG(LogTerrainStats, Display, TEXT("  the same width but drawn apart:%s"), *SameWidth);
				}
			}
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
