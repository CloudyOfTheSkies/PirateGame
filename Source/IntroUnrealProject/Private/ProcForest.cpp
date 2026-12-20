#include "ProcForest.h"

#include "ProceduralOceanWorld.h"
#include "Algo/BinarySearch.h"

namespace ProcForest
{
	namespace
	{
		float HashUnit(uint32 H, uint32 A)
		{
			return float(FProcNoise::Hash(H, A, 0x0F0Eu, 0x57u) & 0xFFFFFFu) / float(0x1000000);
		}

		/**
		 * The fractal noise's values, sorted: a value's place among them is how much of the land lies under it, so the
		 * stands of evergreens cover just the share EvergreenShare asks for. (The noise is spread the same for every seed.)
		 */
		const TArray<float>& StandValues()
		{
			static const TArray<float> Table = []()
			{
				const FProcNoise N(424242);
				FProcRandom R(0x5EA5u);
				TArray<float> V;
				V.Reserve(4096);
				for (int32 i = 0; i < 4096; ++i)
				{
					V.Add(N.Fbm2(R.Unit() * 4000.0 - 2000.0, R.Unit() * 4000.0 - 2000.0, 3));
				}
				V.Sort();
				return V;
			}();
			return Table;
		}

		/** 0..1: how much of the land has a smaller stand noise than V (spread evenly over 0..1). */
		float StandRank(float V)
		{
			const TArray<float>& T = StandValues();
			return float(Algo::LowerBound(T, V)) / float(T.Num());
		}
	}

	EKind KindOf(const FProcFoliageType& Type)
	{
		if (Type.Child != EProcFoliageChild::None || Type.DensityPer100m2 <= 0.f)
		{
			return EKind::None;
		}
		switch (Type.TreeLife)
		{
		case EProcTreeLife::Deciduous:
		case EProcTreeLife::Fruit:
		case EProcTreeLife::Evergreen: // (broad-leaved: olives and the rainforest's trees)
			return EKind::Deciduous;
		case EProcTreeLife::Conifer:
			// (The tree table calls every tree that keeps its leaves a conifer, palms and acacias too.)
			return Type.Name.Contains(TEXT("palm")) || Type.Name.Contains(TEXT("Acacia")) ? EKind::Other : EKind::Evergreen;
		default:
			return Type.Name == TEXT("Dead trees") ? EKind::Other : EKind::None;
		}
	}

	float EvergreenShareAt(const FProcWorldGenerator& Gen, double Xcm, float HeightM)
	{
		// Only in the north, and only where it is colder than temperate: none at 6.5 C and over (the start's latitudes by
		// the sea), most of the woods at 3 C (high on the slopes there, or the far north), nearly all colder still.
		if (Gen.GetLatitudeDeg(Xcm) < 0.0)
		{
			return 0.f;
		}
		const float T = Gen.MeanTempC(Xcm, HeightM);
		return 0.97f * (1.f - FMath::SmoothStep(FProcWorldGenerator::TemperateMinC - 3.5f, FProcWorldGenerator::TemperateMinC + 0.5f, T));
	}

	bool HasClimate(float MinTempC, float MaxTempC, bool bNorthOnly)
	{
		return bNorthOnly || MinTempC > -60.f || MaxTempC < 60.f;
	}

	float ClimateFit(const FProcWorldGenerator& Gen, float MinTempC, float MaxTempC, bool bNorthOnly, double Xcm, float HeightM)
	{
		if (bNorthOnly && Gen.GetLatitudeDeg(Xcm) < 0.0)
		{
			return 0.f;
		}
		if (MinTempC <= -60.f && MaxTempC >= 60.f)
		{
			return 1.f;
		}
		const float T = Gen.MeanTempC(Xcm, HeightM);
		constexpr float Soft = 0.75f;
		return FMath::SmoothStep(MinTempC - Soft, MinTempC + Soft, T) * (1.f - FMath::SmoothStep(MaxTempC - Soft, MaxTempC + Soft, T));
	}

	bool IsEvergreenSpot(const FProcNoise& Noise, double Xcm, double Ycm, float Share, float Rand)
	{
		if (Share <= 0.001f)
		{
			return false;
		}
		if (Share >= 0.999f)
		{
			return true;
		}
		// Stands about 150 m across, which spread and join as the ground rises.
		const float Stand = StandRank(Noise.Fbm2(Xcm / 15000.0 + 71.3, Ycm / 15000.0 - 29.7, 3));
		return Stand + (Rand - 0.5f) * 0.3f < Share;
	}

	float SpotsPer100m2(float SpacingM)
	{
		// A hard-core pattern thinned from one candidate per (Spacing / sqrt 2)-wide square: (1 - e^-2pi) / (pi d^2).
		return 100.f * 0.99813f / (PI * FMath::Square(FMath::Max(SpacingM, 0.5f)));
	}

	float WoodsPer100m2(float TablePer100m2, float TreeCover, float SpacingM, float Fill)
	{
		// The thick of the woods gets up to nearly three times what the table says, as far as the spots allow (the spots
		// are closer than the spacing asked for: see SpotSpacing).
		const float Boost = 1.f + 1.8f * FMath::SmoothStep(0.3f, 0.8f, TreeCover);
		return FMath::Min(TablePer100m2 * Boost, Fill * SpotsPer100m2(SpotSpacing(SpacingM)));
	}

	float SpotSpacing(float SpacingM)
	{
		return FMath::Max(SpacingM * 0.85f, 1.f);
	}

	float OpenCountry(const FProcWorldSample& Smp)
	{
		// Open grassland keeps only a fifth of the trees the table gives it (the odd copse and lone tree), and nothing grows
		// in a river's bed or a lake.
		return (1.f - 0.8f * Smp.Weight(EProcBiome::Grassland)) * (1.f - FMath::Clamp(Smp.WaterBed * 2.f, 0.f, 1.f));
	}
}

FProcForest::FProcForest(const TArray<FProcFoliageType>& Foliage, float InDensityScale, float InSpacingM, float InFill, float InTreeLineM)
	: NumTypes(Foliage.Num()), DensityScale(InDensityScale), AskedSpacingM(InSpacingM), SpacingM(ProcForest::SpotSpacing(InSpacingM)), Fill(FMath::Clamp(InFill, 0.f, 1.f)), TreeLineM(InTreeLineM)
{
	CandidateCm = SpacingM * 100.0 / 1.4142135623730951;
	CandidatesPerTile = FMath::Max(8, FMath::RoundToInt32(10000.0 / CandidateCm)); // tiles of about 100 m
	for (int32 i = 0; i < Foliage.Num(); ++i)
	{
		const FProcFoliageType& T = Foliage[i];
		const ProcForest::EKind Kind = ProcForest::KindOf(T);
		if (Kind == ProcForest::EKind::None || T.Meshes.Num() == 0)
		{
			continue;
		}
		FRow& R = Rows.AddDefaulted_GetRef();
		R.TypeIndex = i;
		R.Kind = Kind;
		R.Density = T.DensityPer100m2;
		R.bPalm = T.Name.Contains(TEXT("palm"));
		R.bClimate = ProcForest::HasClimate(T.MinTempC, T.MaxTempC, T.bNorthOnly);
		R.MinTempC = T.MinTempC;
		R.MaxTempC = T.MaxTempC;
		R.bNorthOnly = T.bNorthOnly;
		R.bBiomes = T.Biomes.Max() > 0.f;
		for (int32 b = 0; b < ProcBiomeCount; ++b)
		{
			R.Biome[b] = T.Biomes.Get(b);
		}
		R.MinBiome = T.MinBiomeWeight;
		R.Ground = T.Ground;
		R.DryMin = T.DryMin;
		R.DryMax = T.DryMax;
		R.bAvoidQuicksand = T.bAvoidQuicksand;
		R.MinH = T.MinHeightM;
		R.MaxH = T.MaxHeightM;
		R.MaxSlopeCos = FMath::Cos(FMath::DegreesToRadians(T.MaxSlopeDeg));
		R.ForestMin = T.ForestMin;
		R.ForestMax = T.ForestMax;
		R.PatchSizeM = T.PatchSizeM;
		R.PatchCoverage = T.PatchCoverage;
		RowOfType.Add(i, Rows.Num() - 1);
	}
}

void FProcForest::GetSites(const FProcWorldGenerator& Gen, const FVector2D& Min, const FVector2D& Max, TArray<FSite>& Out) const
{
	const double TileCm = CandidateCm * CandidatesPerTile;
	const int32 X0 = FMath::FloorToInt32(Min.X / TileCm), X1 = FMath::FloorToInt32((Max.X - 0.01) / TileCm);
	const int32 Y0 = FMath::FloorToInt32(Min.Y / TileCm), Y1 = FMath::FloorToInt32((Max.Y - 0.01) / TileCm);
	for (int32 Ty = Y0; Ty <= Y1; ++Ty)
	{
		for (int32 Tx = X0; Tx <= X1; ++Tx)
		{
			TSharedRef<FTile, ESPMode::ThreadSafe> Tile = GetTile(Gen, FIntPoint(Tx, Ty));
			for (const FSite& S : Tile->Sites)
			{
				if (S.X >= Min.X && S.X < Max.X && S.Y >= Min.Y && S.Y < Max.Y)
				{
					Out.Add(S);
				}
			}
		}
	}
}

TSharedRef<FProcForest::FTile, ESPMode::ThreadSafe> FProcForest::GetTile(const FProcWorldGenerator& Gen, const FIntPoint& At) const
{
	TSharedPtr<FTile, ESPMode::ThreadSafe> Tile;
	{
		FScopeLock Lock(&TilesLock);
		if (TSharedRef<FTile, ESPMode::ThreadSafe>* Found = Tiles.Find(At))
		{
			Tile = *Found;
		}
		else
		{
			// Keep the tiles round the player (a few thousand, a few MB): forget the ones not asked for longest.
			if (Tiles.Num() >= 4096)
			{
				TArray<TPair<uint64, FIntPoint>> Ages;
				for (const TPair<FIntPoint, TSharedRef<FTile, ESPMode::ThreadSafe>>& P : Tiles)
				{
					Ages.Add({ P.Value->LastUse, P.Key });
				}
				Ages.Sort([](const TPair<uint64, FIntPoint>& A, const TPair<uint64, FIntPoint>& B) { return A.Key < B.Key; });
				for (int32 i = 0; i < Ages.Num() / 2; ++i)
				{
					Tiles.Remove(Ages[i].Value);
				}
			}
			Tile = MakeShared<FTile, ESPMode::ThreadSafe>();
			Tiles.Add(At, Tile.ToSharedRef());
		}
		Tile->LastUse = ++UseCounter;
	}
	// The first to ask builds it; any other cell that wants it meanwhile waits (it is the same for all of them).
	{
		FScopeLock Lock(&Tile->Lock);
		if (!Tile->bBuilt)
		{
			BuildTile(Gen, At, Tile->Sites);
			Tile->bBuilt = true;
		}
	}
	return Tile.ToSharedRef();
}

void FProcForest::BuildTile(const FProcWorldGenerator& Gen, const FIntPoint& At, TArray<FSite>& Out) const
{
	const uint32 Seed = uint32(Gen.GetSettings().Seed);
	const double C = CandidateCm;
	// Most of the world is open sea: a quick look over the tile first (every 25 m, enough for the smallest islets).
	{
		const double TileCm = C * CandidatesPerTile;
		bool bLand = false;
		for (int32 j = 0; j <= 4 && !bLand; ++j)
		{
			for (int32 i = 0; i <= 4 && !bLand; ++i)
			{
				bLand = Gen.GetHeight((At.X + i * 0.25) * TileCm, (At.Y + j * 0.25) * TileCm) > -300.0;
			}
		}
		if (!bLand)
		{
			return;
		}
	}
	const double MinDist2 = FMath::Square(SpacingM * 100.0);
	// One candidate per square of the fine grid: where in it, and how much it counts.
	auto Candidate = [Seed, C](int32 I, int32 J, FVector2D& P) -> uint32
	{
		const uint32 H = FProcNoise::Hash(Seed, uint32(I), uint32(J), 0xF0E57u);
		P.X = (I + FProcNoise::HashToUnit(H)) * C;
		P.Y = (J + FProcNoise::HashToUnit(H * 2654435761u + 0x9E37u)) * C;
		return FProcNoise::Hash(H, 0xB1A5u);
	};
	const int32 I0 = At.X * CandidatesPerTile, J0 = At.Y * CandidatesPerTile;
	for (int32 J = J0; J < J0 + CandidatesPerTile; ++J)
	{
		for (int32 I = I0; I < I0 + CandidatesPerTile; ++I)
		{
			FVector2D P;
			const uint32 Priority = Candidate(I, J, P);
			// It stands only if nothing that counts for more is within the spacing (two squares round reach that far).
			bool bStands = true;
			for (int32 Dj = -2; Dj <= 2 && bStands; ++Dj)
			{
				for (int32 Di = -2; Di <= 2 && bStands; ++Di)
				{
					if (Di == 0 && Dj == 0)
					{
						continue;
					}
					FVector2D Q;
					const uint32 Other = Candidate(I + Di, J + Dj, Q);
					if (FVector2D::DistSquared(P, Q) < MinDist2 && (Other > Priority || (Other == Priority && (Dj > 0 || (Dj == 0 && Di > 0)))))
					{
						bStands = false;
					}
				}
			}
			if (!bStands)
			{
				continue;
			}
			FSite S;
			S.X = P.X;
			S.Y = P.Y;
			S.Hash = FProcNoise::Hash(Priority, Seed, 0x7EE5u);
			S.TypeIndex = ChooseRow(Gen, S);
			if (S.TypeIndex != INDEX_NONE)
			{
				Out.Add(S);
			}
		}
	}
}

int32 FProcForest::ChooseRow(const FProcWorldGenerator& Gen, FSite& Site) const
{
	using namespace ProcForest;
	if (Rows.Num() == 0)
	{
		return INDEX_NONE;
	}
	const double Half = Gen.GetTerrainHalfSizeCm();
	if (FMath::Abs(Site.X) > Half || FMath::Abs(Site.Y) > Half)
	{
		return INDEX_NONE;
	}
	const FProcWorldSample Smp = Gen.Sample(Site.X, Site.Y);
	const double Hc = Smp.HeightCm;
	const float Hm = float(Hc * 0.01);
	if (Hm < 0.3f || Smp.WaterBed > 0.3f)
	{
		return INDEX_NONE; // (the sea, and the wet sand at its edge; rivers, lakes and their banks)
	}
	const double Step = 150.0;
	const FVector Nrm = FVector(Hc - Gen.GetHeight(Site.X + Step, Site.Y), Hc - Gen.GetHeight(Site.X, Site.Y + Step), Step).GetSafeNormal();
	Site.Z = Hc;
	Site.Normal = FVector3f(Nrm);
	const float Rh = HashUnit(Site.Hash, 1u);
	const FProcGroundCover G = Gen.GetGroundCover(Smp, Nrm);
	const FProcNoise& Noise = Gen.GetNoise();

	// Palms only near the equator.
	const float Palms = Gen.PalmClimate(Site.X);
	// How much each row's trees want this spot (the tree table's rules, as BuildFoliageCell has them).
	TArray<float, TInlineAllocator<16>> W;
	W.SetNumZeroed(Rows.Num());
	float Sum[4] = { 0.f, 0.f, 0.f, 0.f }; // by kind
	for (int32 r = 0; r < Rows.Num(); ++r)
	{
		const FRow& R = Rows[r];
		const float Fuzz = (Rh - 0.5f) * 0.1f * FMath::Max(R.MaxH - R.MinH, 1.f);
		if (Hm < R.MinH || Hm > R.MaxH + FMath::Min(Fuzz, 0.f) || Nrm.Z < R.MaxSlopeCos || (R.bAvoidQuicksand && Smp.Quicksand > 0.02f))
		{
			continue;
		}
		if (R.bPalm && Rh >= Palms)
		{
			continue;
		}
		// Each kind of tree in its own climate (the evergreens only in the cold north, olives where it is temperate, the
		// canopy trees in the rainforest).
		if (R.bClimate && HashUnit(Site.Hash, 6u) >= ClimateFit(Gen, R.MinTempC, R.MaxTempC, R.bNorthOnly, Site.X, Hm))
		{
			continue;
		}
		if (R.ForestMin > 0.f || R.ForestMax < 1.f)
		{
			const float Forest = Smp.TreeCover + (Rh - 0.5f) * 0.1f;
			if (Forest < R.ForestMin || Forest > R.ForestMax)
			{
				continue;
			}
		}
		if (R.DryMin > 0.f || R.DryMax < 1.f)
		{
			const float Dry = Smp.Dryness + (Rh - 0.5f) * 0.12f;
			if (Dry < R.DryMin || Dry > R.DryMax)
			{
				continue;
			}
		}
		float Want = R.Density;
		switch (R.Ground)
		{
		case EProcGroundRule::Grass: Want *= G.Grass; break;
		case EProcGroundRule::Sand: Want *= G.Sand * (1.f - G.Rock); break;
		case EProcGroundRule::NotRock: Want *= (1.f - G.Rock) * (1.f - G.Snow); break;
		case EProcGroundRule::Rock: Want *= G.Rock; break;
		case EProcGroundRule::Meadow: Want *= G.Grass * (1.f - 0.45f * FMath::SmoothStep(0.3f, 0.75f, Smp.TreeCover)); break;
		default: break;
		}
		if (R.bBiomes)
		{
			float Mult = 0.f, Match = 0.f;
			for (int32 b = 0; b < ProcBiomeCount; ++b)
			{
				Mult += Smp.W[b] * R.Biome[b];
				Match += R.Biome[b] > 0.f ? Smp.W[b] : 0.f;
			}
			if (Match < R.MinBiome)
			{
				continue;
			}
			Want *= Mult;
		}
		// Groves (palms along a beach, an oasis, an orchard): the row's own patches. The evergreens' stands come from
		// the height instead (IsEvergreenSpot).
		if (R.PatchSizeM > 0.f && R.Kind != EKind::Evergreen)
		{
			const double Ps = R.PatchSizeM * 100.0;
			const float Pv = Noise.Fbm2(Site.X / Ps + R.TypeIndex * 13.17, Site.Y / Ps - R.TypeIndex * 7.31, 3) * 0.5f + 0.5f;
			const float Edge = 1.f - R.PatchCoverage;
			Want *= FMath::SmoothStep(Edge - 0.04f, Edge + 0.04f, Pv);
		}
		W[r] = FMath::Max(Want, 0.f);
		Sum[int32(R.Kind)] += W[r];
	}
	const float Total = Sum[int32(EKind::Evergreen)] + Sum[int32(EKind::Deciduous)] + Sum[int32(EKind::Other)];
	if (Total <= 1e-6f)
	{
		return INDEX_NONE;
	}

	// A tree here, or not: as thick as the woods are here, as a share of the spots.
	const float Per100 = WoodsPer100m2(Total * DensityScale, Smp.TreeCover, AskedSpacingM, Fill) * OpenCountry(Smp);
	if (HashUnit(Site.Hash, 2u) >= Per100 / SpotsPer100m2(SpacingM))
	{
		return INDEX_NONE;
	}

	// Which kind: palms and the like as often as the table has them; the rest evergreen or broadleaf by the height.
	EKind Kind = EKind::Other;
	if (HashUnit(Site.Hash, 3u) * Total >= Sum[int32(EKind::Other)])
	{
		Kind = IsEvergreenSpot(Noise, Site.X, Site.Y, EvergreenShareAt(Gen, Site.X, Hm), HashUnit(Site.Hash, 4u)) ? EKind::Evergreen : EKind::Deciduous;
		if (Sum[int32(Kind)] <= 1e-6f)
		{
			// (None of that kind grows here: the other.)
			Kind = Kind == EKind::Evergreen ? EKind::Deciduous : EKind::Evergreen;
		}
	}
	if (Sum[int32(Kind)] <= 1e-6f)
	{
		return INDEX_NONE;
	}
	// And which tree of that kind: the ones that suit the spot best most often.
	float Pick = HashUnit(Site.Hash, 5u) * Sum[int32(Kind)];
	int32 Last = INDEX_NONE;
	for (int32 r = 0; r < Rows.Num(); ++r)
	{
		if (Rows[r].Kind != Kind || W[r] <= 0.f)
		{
			continue;
		}
		Last = r;
		if (Pick < W[r])
		{
			break;
		}
		Pick -= W[r];
	}
	return Last != INDEX_NONE ? Rows[Last].TypeIndex : INDEX_NONE;
}
