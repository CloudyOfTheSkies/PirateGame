#include "OceanWorldCommandlet.h"
#include "OceanSettlements.h"
#include "ProcNaniteTerrain.h"
#include "ProcWorldBuilders.h"

#if WITH_EDITOR
#include "Engine/Blueprint.h"
#include "EdGraph/EdGraph.h"
#include "EdGraph/EdGraphNode.h"
#include "EdGraph/EdGraphPin.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/SCS_Node.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptBlueprint.h"
#include "Engine/Texture2D.h"
#include "Engine/StaticMesh.h"
#include "PhysicsEngine/BodySetup.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "LandscapeGrassType.h"
#include "ProcWorldGenerator.h"
#include "Async/ParallelFor.h"
#include "ImageUtils.h"
#include "ImageCore.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "OceanWorldAssetBuilder.h"
#include "ProcTextures.h"
#endif

DEFINE_LOG_CATEGORY_STATIC(LogOceanWorld, Log, All);

UOceanWorldCommandlet::UOceanWorldCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

#if WITH_EDITOR
namespace OceanWorldCmd
{
	static void DumpBlueprint(const FString& Path)
	{
		UBlueprint* BP = nullptr;
		if (UWorld* MapWorld = LoadObject<UWorld>(nullptr, *Path))
		{
			BP = MapWorld->PersistentLevel ? MapWorld->PersistentLevel->GetLevelScriptBlueprint(true) : nullptr;
		}
		else
		{
			BP = LoadObject<UBlueprint>(nullptr, *Path);
		}
		if (!BP)
		{
			UE_LOG(LogOceanWorld, Error, TEXT("Could not load blueprint %s"), *Path);
			return;
		}
		UE_LOG(LogOceanWorld, Display, TEXT("==== Blueprint %s (parent %s)"), *BP->GetPathName(), *GetNameSafe(BP->ParentClass));
		for (const FBPVariableDescription& Var : BP->NewVariables)
		{
			UE_LOG(LogOceanWorld, Display, TEXT("VAR %s : %s %s default='%s'"), *Var.VarName.ToString(), *Var.VarType.PinCategory.ToString(),
				*GetNameSafe(Var.VarType.PinSubCategoryObject.Get()), *Var.DefaultValue);
		}
		if (BP->SimpleConstructionScript)
		{
			for (USCS_Node* Node : BP->SimpleConstructionScript->GetAllNodes())
			{
				UE_LOG(LogOceanWorld, Display, TEXT("COMPONENT %s : %s"), *Node->GetVariableName().ToString(), *GetNameSafe(Node->ComponentClass));
			}
		}
		TArray<UEdGraph*> Graphs;
		BP->GetAllGraphs(Graphs);
		for (UEdGraph* Graph : Graphs)
		{
			UE_LOG(LogOceanWorld, Display, TEXT("== GRAPH %s (%s) nodes=%d"), *Graph->GetName(), *Graph->GetClass()->GetName(), Graph->Nodes.Num());
			for (UEdGraphNode* Node : Graph->Nodes)
			{
				if (!Node)
				{
					continue;
				}
				UE_LOG(LogOceanWorld, Display, TEXT("  NODE [%s] %s  '%s'  @(%d,%d)%s"), *Node->GetName(), *Node->GetClass()->GetName(),
					*Node->GetNodeTitle(ENodeTitleType::ListView).ToString().Replace(TEXT("\n"), TEXT(" | ")), Node->NodePosX, Node->NodePosY,
					Node->NodeComment.IsEmpty() ? TEXT("") : *FString::Printf(TEXT("  // %s"), *Node->NodeComment));
				for (UEdGraphPin* Pin : Node->Pins)
				{
					if (!Pin || (Pin->LinkedTo.Num() == 0 && Pin->DefaultValue.IsEmpty() && !Pin->DefaultObject))
					{
						continue;
					}
					FString Links;
					for (UEdGraphPin* Linked : Pin->LinkedTo)
					{
						if (Linked && Linked->GetOwningNode())
						{
							Links += FString::Printf(TEXT(" -> %s.%s"), *Linked->GetOwningNode()->GetName(), *Linked->PinName.ToString());
						}
					}
					UE_LOG(LogOceanWorld, Display, TEXT("      %s %s (%s) def='%s'%s%s"), Pin->Direction == EGPD_Input ? TEXT("in ") : TEXT("out"),
						*Pin->PinName.ToString(), *Pin->PinType.PinCategory.ToString(), *Pin->DefaultValue,
						Pin->DefaultObject ? *FString::Printf(TEXT(" obj=%s"), *Pin->DefaultObject->GetPathName()) : TEXT(""), *Links);
				}
			}
		}
	}
}
#endif

#if WITH_EDITOR
namespace OceanWorldCmd
{
	static FLinearColor BiomeColor(EProcBiome B)
	{
		switch (B)
		{
		case EProcBiome::Beach: return FLinearColor(0.93f, 0.85f, 0.60f);
		case EProcBiome::Forest: return FLinearColor(0.10f, 0.36f, 0.12f);
		case EProcBiome::Grassland: return FLinearColor(0.50f, 0.72f, 0.28f);
		case EProcBiome::Desert: return FLinearColor(0.90f, 0.64f, 0.36f);
		case EProcBiome::Mountain: return FLinearColor(0.52f, 0.49f, 0.47f);
		case EProcBiome::DesertIsland: return FLinearColor(1.00f, 0.92f, 0.50f);
		case EProcBiome::Hills: return FLinearColor(0.72f, 0.74f, 0.30f);
		default: return FLinearColor(0.02f, 0.08f, 0.30f);
		}
	}

	/**
	 * Writes a top-down biome map of the generated world (and prints statistics) to check its shape.
	 * PreviewCenterKm=X,Y and PreviewSizeKm=S zoom in on a part of it.
	 */
	static void PreviewWorld(const FString& OutFile, int32 Seed, const FString& Params)
	{
		FProcWorldSettings Settings;
		if (Seed != INDEX_NONE)
		{
			Settings.Seed = Seed;
		}
		FProcWorldGenerator Gen;
		const double T0 = FPlatformTime::Seconds();
		Gen.Initialize(Settings);
		{
			// The level's sun shines from 150 degrees round from the spawn beach's inland direction (see the asset builder).
			float SpawnYaw = 0.f;
			Gen.FindSpawnPoint(SpawnYaw);
			const FVector SunForward = FRotator(-38.f, SpawnYaw + 150.f, 0.f).Vector();
			Gen.SetSunDirection(FVector2D(-SunForward.X, -SunForward.Y));
		}
		UE_LOG(LogOceanWorld, Display, TEXT("Generator init %.2fs, calibrated land fraction %.4f, %d desert islands, %d lone peaks, %d continents, planet land %.3f"),
			FPlatformTime::Seconds() - T0, Gen.GetMeasuredLandFraction(), Gen.GetDesertIslands().Num(), Gen.GetLonePeaks().Num(), Gen.GetContinentCount(), Gen.GetPlanetLandFraction());

		{
			FVector2D Wmin, Wmax;
			Gen.GetWorldBoundsCm(Wmin, Wmax);
			UE_LOG(LogOceanWorld, Display, TEXT("Start at %s; the world runs %.0f to %.0f km north, %.0f to %.0f km east"), *Gen.FormatLatLong(0.0, 0.0),
				Wmin.X / 100000.0, Wmax.X / 100000.0, Wmin.Y / 100000.0, Wmax.Y / 100000.0);
			double Sx = 0.0, Sy = 0.0;
			if (Gen.FindContinentShoreM(0.0, 0.0, Sx, Sy))
			{
				UE_LOG(LogOceanWorld, Display, TEXT("Nearest continent shore %.0f km from the start, at %s"), FMath::Sqrt(Sx * Sx + Sy * Sy) / 1000.0,
					*Gen.FormatLatLong(Sx * 100.0, Sy * 100.0));
			}
		}
		const int32 Res = 1024;
		const double Half = Gen.GetHalfSizeCm();
		FVector2D Center(0, 0);
		double Size = 2.0 * Half;
		FString CenterStr;
		if (FParse::Value(*Params, TEXT("PreviewCenterKm="), CenterStr, false))
		{
			FString A, B;
			if (CenterStr.Split(TEXT(","), &A, &B))
			{
				Center = FVector2D(FCString::Atod(*A) * 100000.0, FCString::Atod(*B) * 100000.0);
			}
		}
		double SizeKm = 0.0;
		if (FParse::Value(*Params, TEXT("PreviewSizeKm="), SizeKm) && SizeKm > 0.0)
		{
			Size = SizeKm * 100000.0;
		}
		// -PreviewProfileKm=X,Y0,Y1: print heights along a north-south line (for hunting steps and creases).
		FString ProfileStr;
		if (FParse::Value(*Params, TEXT("PreviewProfileKm="), ProfileStr, false))
		{
			TArray<FString> Parts;
			ProfileStr.ParseIntoArray(Parts, TEXT(","));
			if (Parts.Num() == 3)
			{
				const double X = FCString::Atod(*Parts[0]) * 100000.0, Y0 = FCString::Atod(*Parts[1]) * 100000.0, Y1 = FCString::Atod(*Parts[2]) * 100000.0;
				FString Line;
				for (int32 i = 0; i <= 120; ++i)
				{
					const double Y = FMath::Lerp(Y0, Y1, i / 120.0);
					Line += FString::Printf(TEXT("%.1f "), Gen.GetHeight(X, Y) * 0.01);
					if (i % 20 == 19)
					{
						UE_LOG(LogOceanWorld, Display, TEXT("Profile: %s"), *Line);
						Line.Reset();
					}
				}
				UE_LOG(LogOceanWorld, Display, TEXT("Profile: %s"), *Line);
			}
		}
		// -PreviewChart: the whole planet as the big map draws it (quick: no full samples), 2:1 like the planet.
		if (FParse::Param(*Params, TEXT("PreviewChart")))
		{
			FVector2D Wmin, Wmax;
			if (!Gen.GetWorldBoundsCm(Wmin, Wmax))
			{
				Wmin = FVector2D(-Half, -Half);
				Wmax = FVector2D(Half, Half);
			}
			const int32 CW = 1600, CH = FMath::Max(1, FMath::RoundToInt32(CW * (Wmax.X - Wmin.X) / (Wmax.Y - Wmin.Y)));
			TArray<FColor> Chart;
			Chart.SetNumUninitialized(CW * CH);
			ParallelFor(CH, [&](int32 Y)
			{
				for (int32 X = 0; X < CW; ++X)
				{
					const double Wx = Wmax.X - (Y + 0.5) * (Wmax.X - Wmin.X) / CH;
					const double Wy = Wmin.Y + (X + 0.5) * (Wmax.Y - Wmin.Y) / CW;
					const float Hm = Gen.MapHeightM(Wx, Wy);
					FLinearColor C = Hm < 0.f ? FMath::Lerp(FLinearColor(0.10f, 0.30f, 0.55f), FLinearColor(0.02f, 0.07f, 0.22f), FMath::Min(-Hm / 1500.f, 1.f))
						: FMath::Lerp(FLinearColor(0.35f, 0.55f, 0.22f), FLinearColor(0.50f, 0.42f, 0.32f), FMath::Min(Hm / 1500.f, 1.f));
					if (Hm >= 0.f)
					{
						C = FMath::Lerp(C, FLinearColor(0.95f, 0.96f, 0.98f), float(Gen.PolarSnow(Wx * 0.01, Wy * 0.01)) * 0.9f);
					}
					else if (Gen.SeaIceM(Wx * 0.01, Wy * 0.01) > 0.0)
					{
						C = FLinearColor(0.80f, 0.88f, 0.94f);
					}
					if (FMath::Abs(Gen.GetLatitudeDeg(Wx)) < 0.08 || (Wx * Wx + Wy * Wy) < FMath::Square(60000.0 * 100.0))
					{
						C = FLinearColor(0.9f, 0.1f, 0.1f); // the equator, and the start
					}
					Chart[Y * CW + X] = C.ToFColor(true);
				}
			});
			FImageUtils::SaveImageByExtension(*OutFile, FImageView(Chart.GetData(), CW, CH));
			UE_LOG(LogOceanWorld, Display, TEXT("Chart %dx%d written to %s"), CW, CH, *OutFile);
			return;
		}
		const bool bWhole = Size >= 2.0 * Half * 0.999;
		const bool bShadeOnly = FParse::Param(*Params, TEXT("PreviewShade"));
		const double Px = Size / Res;

		TArray<FProcWorldSample> Samples;
		Samples.SetNum(Res * Res);
		const double T1 = FPlatformTime::Seconds();
		ParallelFor(Res, [&](int32 Y)
		{
			for (int32 X = 0; X < Res; ++X)
			{
				const double Wx = Center.X - Size * 0.5 + (X + 0.5) * Px;
				const double Wy = Center.Y - Size * 0.5 + (Y + 0.5) * Px;
				Samples[Y * Res + X] = Gen.Sample(Wx, Wy);
			}
		});
		UE_LOG(LogOceanWorld, Display, TEXT("%d samples in %.2fs (%.0f m per pixel)"), Res * Res, FPlatformTime::Seconds() - T1, Px * 0.01);

		TArray<FColor> Pixels;
		Pixels.SetNumUninitialized(Res * Res);
		int32 Land = 0, SnowCount = 0, Shallow = 0, Quick = 0;
		double BiomeArea[ProcBiomeCount] = {};
		int32 BiomeCount[ProcBiomeCount] = {};
		double MaxH = -1e9, MinH = 1e9;
		auto Hat = [&](int32 X, int32 Y) { return Samples[FMath::Clamp(Y, 0, Res - 1) * Res + FMath::Clamp(X, 0, Res - 1)].HeightCm * 0.01; };
		for (int32 Y = 0; Y < Res; ++Y)
		{
			for (int32 X = 0; X < Res; ++X)
			{
				const FProcWorldSample& S = Samples[Y * Res + X];
				const double H = S.HeightCm * 0.01;
				MaxH = FMath::Max(MaxH, H);
				MinH = FMath::Min(MinH, H);
				// Hill shading: light from the north-west.
				const double Gx = (Hat(X + 1, Y) - Hat(X - 1, Y)) / (2.0 * Px * 0.01);
				const double Gy = (Hat(X, Y + 1) - Hat(X, Y - 1)) / (2.0 * Px * 0.01);
				const FVector Nrm = FVector(-Gx, -Gy, 1.0).GetSafeNormal();
				const float Shade = 0.15f + 0.95f * FMath::Max(float(FVector::DotProduct(Nrm, FVector(-1.0, 1.0, 1.4).GetSafeNormal())), 0.f);
				FLinearColor C;
				if (H < 0)
				{
					const float D = float(-H);
					Shallow += D < 60 ? 1 : 0;
					C = FMath::Lerp(FLinearColor(0.35f, 0.75f, 0.8f), FLinearColor(0.02f, 0.08f, 0.3f), FMath::Clamp(D / 300.f, 0.f, 1.f));
					C *= FMath::Lerp(1.f, Shade, 0.5f);
					BiomeArea[0] += 1.0;
					BiomeCount[0]++;
				}
				else
				{
					++Land;
					C = FLinearColor::Black;
					for (int32 b = 0; b < ProcBiomeCount; ++b)
					{
						C += BiomeColor(EProcBiome(b)) * S.W[b];
						BiomeArea[b] += S.W[b];
					}
					BiomeCount[int32(S.Biome)]++;
					if (S.IslandCore > 0.5f)
					{
						C = FLinearColor(0.3f, 0.7f, 0.2f);
					}
					const FProcGroundCover G = Gen.GetGroundCover(S, Nrm);
					C = FMath::Lerp(C, FLinearColor(0.42f, 0.40f, 0.38f), G.Rock * 0.6f);
					if (S.Quicksand > 0.5f)
					{
						C = FLinearColor(1.f, 0.f, 0.f);
						++Quick;
					}
					C *= Shade;
					if (G.Snow > 0.5f)
					{
						// Snow stays bright on the shaded side too, so it can be seen on every face.
						C = FLinearColor(0.97f, 0.97f, 1.f) * (0.8f + 0.2f * FMath::Min(Shade, 1.f));
						++SnowCount;
					}
				}
				if (bShadeOnly)
				{
					C = FLinearColor(Shade * 0.75f, Shade * 0.75f, Shade * 0.75f) * (H < 0 ? 0.5f : 1.f);
				}
				Pixels[(Res - 1 - Y) * Res + X] = C.ToFColor(false);
			}
		}

		// Cave sites (red), wrecks (yellow) and the spawn point (magenta cross).
		auto Plot = [&](double Wx, double Wy, FColor Col, int32 R)
		{
			const int32 Px2 = int32((Wx - (Center.X - Size * 0.5)) / Size * Res);
			const int32 Py2 = Res - 1 - int32((Wy - (Center.Y - Size * 0.5)) / Size * Res);
			for (int32 dy = -R; dy <= R; ++dy)
			{
				for (int32 dx = -R; dx <= R; ++dx)
				{
					if ((dx == 0 || dy == 0 || R <= 1) && Px2 + dx >= 0 && Px2 + dx < Res && Py2 + dy >= 0 && Py2 + dy < Res)
					{
						Pixels[(Py2 + dy) * Res + Px2 + dx] = Col;
					}
				}
			}
		};
		const FVector2D Min(Center.X - Size * 0.5, Center.Y - Size * 0.5), Max(Center.X + Size * 0.5, Center.Y + Size * 0.5);
		TArray<FProcCaveSite> Caves;
		Gen.GetCaveSites(Min, Max, Caves);
		TArray<FProcWreckSite> Wrecks;
		Gen.GetWreckSites(Min, Max, Wrecks);
		if (bWhole)
		{
			for (const FProcCaveSite& C : Caves) Plot(C.Location.X, C.Location.Y, FColor::Red, 0);
			for (const FProcWreckSite& W : Wrecks) Plot(W.Location.X, W.Location.Y, FColor::Yellow, 0);
		}
		float Yaw = 0.f;
		const FVector Spawn = Gen.FindSpawnPoint(Yaw);
		Plot(Spawn.X, Spawn.Y, FColor::Magenta, 6);

		// Mountains: peaks are the highest point within ~1.5 km and over 900 m; are they in a range or alone?
		int32 RangePeaks = 0, LonePeaks = 0;
		if (bWhole)
		{
			const int32 Rad = FMath::Max(2, int32(150000.0 / Px));
			for (int32 Y = Rad; Y < Res - Rad; ++Y)
			{
				for (int32 X = Rad; X < Res - Rad; ++X)
				{
					const double H = Hat(X, Y);
					if (H < 900.0)
					{
						continue;
					}
					bool bMax = true;
					for (int32 dy = -Rad; dy <= Rad && bMax; ++dy)
					{
						for (int32 dx = -Rad; dx <= Rad && bMax; ++dx)
						{
							if ((dx || dy) && dx * dx + dy * dy <= Rad * Rad)
							{
								const double O = Hat(X + dx, Y + dy);
								bMax = O < H || (O == H && (dy > 0 || (dy == 0 && dx > 0)));
							}
						}
					}
					if (bMax)
					{
						const double Wx = Center.X - Size * 0.5 + (X + 0.5) * Px;
						const double Wy = Center.Y - Size * 0.5 + (Y + 0.5) * Px;
						(Gen.GetRangeWeight(Wx, Wy) > 0.3f ? RangePeaks : LonePeaks)++;
					}
				}
			}
		}

		const double LandD = FMath::Max(Land, 1);
		FString BiomeStats;
		for (int32 b = 1; b < ProcBiomeCount; ++b)
		{
			BiomeStats += FString::Printf(TEXT("%s %.1f%% (%.1f%% dominant)  "), FProcWorldGenerator::BiomeName(EProcBiome(b)), 100.0 * BiomeArea[b] / LandD, 100.0 * BiomeCount[b] / LandD);
		}
		UE_LOG(LogOceanWorld, Display, TEXT("Land %.2f%%  ocean %.2f%%  snow %.3f%%  shallow(<60m) sea %.2f%%  height range %.0f..%.0f m  caves %d  wrecks %d  quicksand px %d  spawn %s yaw %.0f"),
			100.0 * Land / (Res * Res), 100.0 - 100.0 * Land / (Res * Res), 100.0 * SnowCount / (Res * Res), 100.0 * Shallow / (Res * Res), MinH, MaxH, Caves.Num(), Wrecks.Num(), Quick,
			*Spawn.ToString(), Yaw);
		UE_LOG(LogOceanWorld, Display, TEXT("Land biomes: %s"), *BiomeStats);
		if (bWhole)
		{
			UE_LOG(LogOceanWorld, Display, TEXT("Mountain peaks over 900 m: %d in ranges, %d alone (%.0f%% in ranges)"), RangePeaks, LonePeaks,
				100.0 * RangePeaks / FMath::Max(RangePeaks + LonePeaks, 1));
		}

		FImageView View(Pixels.GetData(), Res, Res);
		FImageUtils::SaveImageByExtension(*OutFile, View);
		UE_LOG(LogOceanWorld, Display, TEXT("Wrote %s"), *OutFile);
	}
}
#endif

#if WITH_EDITOR
namespace OceanWorldCmd
{
	/** -TownStats: the settlements round the start of a world, tier by tier, and why the squares without one have none. */
	static void TownStats(int32 Seed, double Km)
	{
		FProcWorldSettings Settings;
		if (Seed != INDEX_NONE)
		{
			Settings.Seed = Seed;
		}
		FProcWorldGenerator Gen;
		Gen.Initialize(Settings);
		const FOceanSettlementMap* Map = Gen.GetSettlements();
		UE_LOG(LogOceanWorld, Display, TEXT("Settlements of world %d, round the start at %s:"), Settings.Seed, *Gen.FormatLatLong(0.0, 0.0));
		for (int32 t = 0; t < int32(EOceanSettlementTier::Count); ++t)
		{
			const double R = (t == 0 ? FMath::Min(Km, 30.0) : (t == 1 ? FMath::Min(Km, 80.0) : Km)) * 100000.0;
			const double T0 = FPlatformTime::Seconds();
			TArray<FOceanSettlement> Found;
			Map->SitesIn(FBox2D(FVector2D(-R, -R), FVector2D(R, R)), 1u << t, Found);
			Found.Sort([](const FOceanSettlement& A, const FOceanSettlement& B) { return A.Center.Size2D() < B.Center.Size2D(); });
			UE_LOG(LogOceanWorld, Display, TEXT("  %d %s within %.0f km (looked over in %.1f s)"), Found.Num(), t == 3 ? TEXT("cities") : *(FString(FOceanSettlement::TierName(EOceanSettlementTier(t))) + TEXT("s")),
				R / 100000.0, FPlatformTime::Seconds() - T0);
			for (int32 i = 0; i < FMath::Min(6, Found.Num()); ++i)
			{
				const FOceanSettlement& S = Found[i];
				UE_LOG(LogOceanWorld, Display, TEXT("    %s: %.1f km from the start at %s, %s, %s, %.0f m up, %.0f C"), *S.Describe(), S.Center.Size2D() / 100000.0,
					*Gen.FormatLatLong(S.Center.X, S.Center.Y), S.Style == 0 ? TEXT("colonial") : (S.Style == 1 ? TEXT("timber") : TEXT("northern")),
					S.bCoastal ? TEXT("on the coast") : TEXT("inland"), S.Center.Z / 100.0, S.TempC);
			}
		}
		UE_LOG(LogOceanWorld, Display, TEXT("How the squares fared:%s"), *OceanSettlements::DebugCounters());
	}
}
#endif

int32 UOceanWorldCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
	// -TownStats [-Seed=N] [-TownStatsKm=400]: the settlements round the start.
	if (FParse::Param(*Params, TEXT("TownStats")))
	{
		int32 Seed = INDEX_NONE;
		FParse::Value(*Params, TEXT("Seed="), Seed);
		double Km = 400.0;
		FParse::Value(*Params, TEXT("TownStatsKm="), Km);
		OceanWorldCmd::TownStats(Seed, Km);
	}
	FString PreviewFile;
	if (FParse::Value(*Params, TEXT("Preview="), PreviewFile))
	{
		int32 Seed = INDEX_NONE;
		FParse::Value(*Params, TEXT("Seed="), Seed);
		OceanWorldCmd::PreviewWorld(PreviewFile, Seed, Params);
	}

	// -NaniteBench: time building terrain chunks (sampling, Nanite) one at a time, with nothing else running.
	if (FParse::Param(*Params, TEXT("NaniteBench")))
	{
		FProcWorldGenerator Gen;
		Gen.Initialize(FProcWorldSettings());
		const bool bNanite = ProcNaniteTerrain::Initialize(true);
		float Yaw = 0.f;
		const FVector Spawn = Gen.FindSpawnPoint(Yaw);
		const double Half = Gen.GetHalfSizeCm();
		for (const int32 Level : { 10, 9, 7, 5 })
		{
			for (const int32 Res : { 64, 128 })
			{
				const double Size = 2.0 * Half / double(1 << Level);
				const int32 X = FMath::FloorToInt32((Spawn.X + Half) / Size), Y = FMath::FloorToInt32((Spawn.Y + Half) / Size);
				FProcTerrainChunkData Data;
				const double T0 = FPlatformTime::Seconds();
				ProcWorldBuild::BuildTerrainChunk(Gen, ProcWorldBuild::MakeKey(Level, X, Y), Res, false, Data);
				const double T1 = FPlatformTime::Seconds();
				TSharedPtr<FProcNaniteChunk> N = bNanite ? ProcNaniteTerrain::Build(Data.Surface, Data.Skirt) : nullptr;
				const double T2 = FPlatformTime::Seconds();
				UE_LOG(LogOceanWorld, Display, TEXT("Bench level %d (%.0f m) res %d: %d triangles, sampling %.1f ms, Nanite %.1f ms (%s)"), Level, Size * 0.01, Res,
					(Data.Surface.Triangles.Num() + Data.Skirt.Triangles.Num()) / 3, (T1 - T0) * 1000.0, (T2 - T1) * 1000.0, N.IsValid() ? TEXT("ok") : TEXT("failed"));
			}
		}
	}

	// -PartsAtKm=X,Y[,StepM]: what the height is made of along a north-south line through a spot (for hunting creases).
	FString PartsStr;
	if (FParse::Value(*Params, TEXT("PartsAtKm="), PartsStr, false))
	{
		TArray<FString> Parts;
		PartsStr.ParseIntoArray(Parts, TEXT(","));
		if (Parts.Num() >= 2)
		{
			FProcWorldGenerator Gen;
			Gen.Initialize(FProcWorldSettings());
			const FVector2D Spot(FCString::Atod(*Parts[0]) * 100000.0, FCString::Atod(*Parts[1]) * 100000.0);
			const double StepCm = Parts.Num() >= 3 ? FCString::Atod(*Parts[2]) * 100.0 : 1000.0;
			for (int32 k = -12; k <= 12; ++k)
			{
				const FVector2D P = Spot + FVector2D(0.0, k * StepCm);
				UE_LOG(LogOceanWorld, Display, TEXT("  %+5.0f m: %s"), k * StepCm * 0.01, *Gen.DebugHeightParts(P.X, P.Y));
			}
		}
	}

	// -SeamScan: walk lines across the mountains in 2 m steps and report places where the height jumps (cliffs that
	// come from the maths rather than the shape: they show as dark walls with bright lines).
	if (FParse::Param(*Params, TEXT("SeamScan")))
	{
		FProcWorldGenerator Gen;
		Gen.Initialize(FProcWorldSettings());
		const double Half = Gen.GetHalfSizeCm();
		const double StepCm = 200.0, JumpCm = 1500.0;
		int32 Jumps = 0, Samples = 0, HighSamples = 0;
		const double SteepBins[4] = { 1.0, 2.0, 4.0, 7.5 };
		int32 SteepCount[4] = { 0, 0, 0, 0 };
		double Worst = 0.0;
		FVector2D WorstAt(0, 0), FirstAt(0, 0);
		TArray<FString> Examples;
		auto Walk = [&](const FVector2D& A, const FVector2D& Dir, double LengthCm)
		{
			double Prev = Gen.GetHeight(A.X, A.Y);
			for (double T = StepCm; T <= LengthCm; T += StepCm)
			{
				const FVector2D P = A + Dir * T;
				const double H = Gen.GetHeight(P.X, P.Y);
				++Samples;
				const double D = FMath::Abs(H - Prev);
				if (H > 30000.0)
				{
					++HighSamples;
					for (int32 b = 0; b < 4; ++b)
					{
						SteepCount[b] += D / StepCm > SteepBins[b] ? 1 : 0;
					}
				}
				if (D > JumpCm)
				{
					++Jumps;
					if (Examples.Num() == 0)
					{
						FirstAt = P;
					}
					if (Examples.Num() < 12)
					{
						Examples.Add(FString::Printf(TEXT("(%.0f, %.0f) m: %.0f m step"), P.X * 0.01, P.Y * 0.01, D * 0.01));
					}
				}
				if (D > Worst)
				{
					Worst = D;
					WorstAt = P;
				}
				Prev = H;
			}
		};
		const double T0 = FPlatformTime::Seconds();
		// Lines both ways every 600 m, walked only through mountains (checked every 100 m).
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			for (double U = -Half; U < Half; U += 60000.0)
			{
				for (double V = -Half; V < Half; V += 10000.0)
				{
					const FVector2D A = Axis == 0 ? FVector2D(V, U) : FVector2D(U, V);
					if (Gen.GetRangeWeight(A.X, A.Y) <= 0.f && Gen.GetRangeWeight(A.X + (Axis == 0 ? 10000.0 : 0.0), A.Y + (Axis == 1 ? 10000.0 : 0.0)) <= 0.f)
					{
						bool bPeak = false;
						for (const FProcPeak& Pk : Gen.GetLonePeaks())
						{
							bPeak |= FVector2D::Distance(Pk.Center * 100.0, A) < Pk.Radius * 100.0 * 1.3 + 10000.0;
						}
						if (!bPeak)
						{
							continue;
						}
					}
					Walk(A, Axis == 0 ? FVector2D(1, 0) : FVector2D(0, 1), 10000.0);
				}
			}
		}
		// Straight over the top of every lone peak, both ways and diagonally (where its grooves all meet).
		for (const FProcPeak& Pk : Gen.GetLonePeaks())
		{
			const FVector2D C = Pk.Center * 100.0;
			const double Rc = Pk.Radius * 100.0;
			for (const FVector2D& Dir : { FVector2D(1, 0), FVector2D(0, 1), FVector2D(1, 1).GetSafeNormal(), FVector2D(1, -1).GetSafeNormal() })
			{
				Walk(C - Dir * Rc, Dir, 2.0 * Rc);
			}
		}
		// And across the spot where the in-game probe found a cliff.
		Walk(FVector2D(-437000.0, 919100.0) - FVector2D(30000.0, 30000.0) * 0.5, FVector2D(1, 1).GetSafeNormal(), 42000.0);
		Walk(FVector2D(-437000.0, 919100.0) - FVector2D(30000.0, -30000.0) * 0.5, FVector2D(1, -1).GetSafeNormal(), 42000.0);
		UE_LOG(LogOceanWorld, Display, TEXT("Seam scan: %d samples in %.1f s, %d steps over %.0f m; worst %.1f m at (%.0f, %.0f) m"), Samples,
			FPlatformTime::Seconds() - T0, Jumps, JumpCm * 0.01, Worst * 0.01, WorstAt.X * 0.01, WorstAt.Y * 0.01);
		UE_LOG(LogOceanWorld, Display, TEXT("Above 300 m (%d samples), share steeper than 45 / 63 / 76 / 82 degrees: %.2f%% / %.3f%% / %.4f%% / %.4f%%"), HighSamples,
			100.0 * SteepCount[0] / FMath::Max(1, HighSamples), 100.0 * SteepCount[1] / FMath::Max(1, HighSamples),
			100.0 * SteepCount[2] / FMath::Max(1, HighSamples), 100.0 * SteepCount[3] / FMath::Max(1, HighSamples));
		for (const FString& E : Examples)
		{
			UE_LOG(LogOceanWorld, Display, TEXT("  %s"), *E);
		}
		// What the height is made of across the worst step and the first one found.
		TArray<FVector2D> Spots = { WorstAt };
		if (Examples.Num() > 0)
		{
			Spots.Add(FirstAt);
			Spots.Add(FVector2D(-3478400.0, 880000.0));
		}
		for (const FVector2D& Spot : Spots)
		{
			for (int32 Axis = 0; Axis < 2; ++Axis)
			{
				UE_LOG(LogOceanWorld, Display, TEXT("Parts along %s through (%.0f, %.0f) m:"), Axis == 0 ? TEXT("X") : TEXT("Y"), Spot.X * 0.01, Spot.Y * 0.01);
				for (int32 k = -6; k <= 6; ++k)
				{
					const FVector2D P = Spot + (Axis == 0 ? FVector2D(k * 200.0, 0.0) : FVector2D(0.0, k * 200.0));
					UE_LOG(LogOceanWorld, Display, TEXT("  %+3d m: %s"), k * 2, *Gen.DebugHeightParts(P.X, P.Y));
				}
			}
		}
	}

	FString TextureDir;
	if (FParse::Value(*Params, TEXT("TexturePreview="), TextureDir))
	{
		TArray<FColor> Pixels;
		for (int32 i = 0; i < ProcTextures::NumSand + ProcTextures::NumGrass; ++i)
		{
			const bool bSand = i < ProcTextures::NumSand;
			const int32 Style = bSand ? i : i - ProcTextures::NumSand;
			if (bSand)
			{
				ProcTextures::Sand(Style, 512, Pixels);
			}
			else
			{
				ProcTextures::Grass(Style, 512, Pixels);
			}
			const FString File = TextureDir / FString::Printf(TEXT("%s_%s.png"), bSand ? TEXT("Sand") : TEXT("Grass"), bSand ? ProcTextures::SandName(Style) : ProcTextures::GrassName(Style));
			FImageUtils::SaveImageByExtension(*File, FImageView(Pixels.GetData(), 512, 512));
			UE_LOG(LogOceanWorld, Display, TEXT("Wrote %s"), *File);
		}
		// Bark and leaf vein detail maps (and their normal maps).
		TArray<FColor> Normal;
		for (int32 b = 0; b < int32(ProcTextures::EBark::Count); ++b)
		{
			ProcTextures::Bark(ProcTextures::EBark(b), 256, Pixels, Normal);
			FImageUtils::SaveImageByExtension(*(TextureDir / FString::Printf(TEXT("Bark_%s.png"), ProcTextures::BarkName(ProcTextures::EBark(b)))), FImageView(Pixels.GetData(), 256, 256));
			FImageUtils::SaveImageByExtension(*(TextureDir / FString::Printf(TEXT("Bark_%s_N.png"), ProcTextures::BarkName(ProcTextures::EBark(b)))), FImageView(Normal.GetData(), 256, 256));
		}
		for (int32 v = 0; v < int32(ProcTextures::EVeins::Count); ++v)
		{
			ProcTextures::LeafVeins(ProcTextures::EVeins(v), 256, Pixels, Normal);
			FImageUtils::SaveImageByExtension(*(TextureDir / FString::Printf(TEXT("Leaf_%s.png"), ProcTextures::VeinsName(ProcTextures::EVeins(v)))), FImageView(Pixels.GetData(), 256, 256));
		}
	}

	FString InspectDir;
	if (FParse::Value(*Params, TEXT("Inspect="), InspectDir))
	{
		TArray<FString> Dirs;
		InspectDir.ParseIntoArray(Dirs, TEXT("+"));
		IAssetRegistry& AR = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry").Get();
		AR.SearchAllAssets(true);
		for (const FString& Dir : Dirs)
		{
			TArray<FAssetData> Assets;
			AR.GetAssetsByPath(FName(*Dir), Assets, true);
			for (const FAssetData& A : Assets)
			{
				UObject* Obj = A.GetAsset();
				if (UTexture2D* Tex = Cast<UTexture2D>(Obj))
				{
					UE_LOG(LogOceanWorld, Display, TEXT("TEX %s %dx%d VT=%d sRGB=%d comp=%d"), *A.GetObjectPathString(), int32(Tex->Source.GetSizeX()), int32(Tex->Source.GetSizeY()),
						Tex->VirtualTextureStreaming ? 1 : 0, Tex->SRGB ? 1 : 0, (int32)Tex->CompressionSettings.GetValue());
				}
				else if (UStaticMesh* SM = Cast<UStaticMesh>(Obj))
				{
					FString Mats;
					for (const FStaticMaterial& M : SM->GetStaticMaterials())
					{
						Mats += GetNameSafe(M.MaterialInterface) + TEXT(" ");
					}
					UE_LOG(LogOceanWorld, Display, TEXT("MESH %s nanite=%d tris=%d bounds=%s collision=%d mats=%s"), *A.GetObjectPathString(), SM->IsNaniteEnabled() ? 1 : 0,
						SM->GetNumTriangles(0), *SM->GetBoundingBox().GetSize().ToString(), SM->GetBodySetup() ? SM->GetBodySetup()->AggGeom.GetElementCount() : -1, *Mats);
				}
				else if (ULandscapeGrassType* GT = Cast<ULandscapeGrassType>(Obj))
				{
					for (const FGrassVariety& V : GT->GrassVarieties)
					{
						UE_LOG(LogOceanWorld, Display, TEXT("GRASS %s mesh=%s density=%.2f"), *A.GetObjectPathString(), *GetPathNameSafe(V.GrassMesh), V.GrassDensity.Default);
					}
				}
				else if (UMaterialInterface* MI = Cast<UMaterialInterface>(Obj))
				{
					UE_LOG(LogOceanWorld, Display, TEXT("MAT %s parent=%s blend=%d twosided=%d"), *A.GetObjectPathString(), *GetNameSafe(MI->GetMaterial()),
						(int32)MI->GetBlendMode(), MI->IsTwoSided() ? 1 : 0);
				}
			}
		}
	}

	FString DumpPath;
	if (FParse::Value(*Params, TEXT("Dump="), DumpPath))
	{
		TArray<FString> Paths;
		DumpPath.ParseIntoArray(Paths, TEXT("+"));
		for (const FString& P : Paths)
		{
			OceanWorldCmd::DumpBlueprint(P);
		}
	}

	bool bOk = true;
	if (FParse::Param(*Params, TEXT("RemoveHealthSprint")))
	{
		bOk &= OceanWorldAssets::RemoveHealthAndSprint();
	}
	if (FParse::Param(*Params, TEXT("Build")))
	{
		bOk &= OceanWorldAssets::BuildAll();
	}
	else if (FParse::Param(*Params, TEXT("Ground")))
	{
		bOk &= OceanWorldAssets::BuildGround();
	}
	else if (FParse::Param(*Params, TEXT("Weather")))
	{
		bOk &= OceanWorldAssets::BuildWeather();
	}
	else if (FParse::Param(*Params, TEXT("TreeModels")))
	{
		FString OnlyTrees;
		int32 First = MAX_int32;
		FParse::Value(*Params, TEXT("OnlyTrees="), OnlyTrees);
		FParse::Value(*Params, TEXT("First="), First);
		// (-BareOnly: only the bare models of the trees that lose their leaves.)
		bOk &= OceanWorldAssets::BuildTreeModels(OnlyTrees, First, FParse::Param(*Params, TEXT("BareOnly")));
	}
	else if (FParse::Param(*Params, TEXT("GrassTrees")))
	{
		FString OnlyTrees;
		FParse::Value(*Params, TEXT("OnlyTrees="), OnlyTrees);
		bOk &= OceanWorldAssets::BuildGrassAndTrees(OnlyTrees);
	}
	else if (FParse::Param(*Params, TEXT("Seasons")))
	{
		FString OnlyTrees;
		FParse::Value(*Params, TEXT("OnlyTrees="), OnlyTrees);
		bOk &= OceanWorldAssets::BuildSeasons(OnlyTrees);
	}
	FString PiratePreviewDir;
	const bool bPiratePreview = FParse::Value(*Params, TEXT("PiratePreview="), PiratePreviewDir);
	if (FParse::Param(*Params, TEXT("PirateBlender")))
	{
		bOk &= OceanWorldAssets::ImportBlenderPirate();
	}
	if (FParse::Param(*Params, TEXT("FarTrees")))
	{
		bOk &= OceanWorldAssets::BuildFarTrees();
	}
	if (FParse::Param(*Params, TEXT("Settlements")))
	{
		bOk &= OceanWorldAssets::BuildSettlements();
	}
	if (FParse::Param(*Params, TEXT("Pirate")) || bPiratePreview)
	{
		bOk &= OceanWorldAssets::BuildPirate(PiratePreviewDir, FParse::Param(*Params, TEXT("Pirate")));
	}
	UE_LOG(LogOceanWorld, Display, TEXT("OceanWorld commandlet finished: %s"), bOk ? TEXT("OK") : TEXT("FAILED"));
	return bOk ? 0 : 1;
#else
	return 1;
#endif
}
