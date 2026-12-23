#include "ProcForest.h"

#include "ProceduralOceanWorld.h"
#include "ProcPlantSpecies.h"

namespace ProcForest
{
	namespace
	{
		float HashUnit(uint32 H, uint32 A)
		{
			return float(FProcNoise::Hash(H, A, 0x0F0Eu, 0x57u) & 0xFFFFFFu) / float(0x1000000);
		}

		/** The layers' spacings, as a share of the canopy's. */
		constexpr float LayerSpacing[int32(ELayer::Count)] = { 1.f, 0.62f, 0.44f };
	}

	bool HasClimate(float MinTempC, float MaxTempC)
	{
		return MinTempC > -60.f || MaxTempC < 60.f;
	}

	float ClimateFit(const FProcWorldGenerator& Gen, float MinTempC, float MaxTempC, double Xcm, float HeightM)
	{
		if (!HasClimate(MinTempC, MaxTempC))
		{
			return 1.f;
		}
		const float T = Gen.MeanTempC(Xcm, HeightM);
		constexpr float Soft = 0.75f;
		return FMath::SmoothStep(MinTempC - Soft, MinTempC + Soft, T) * (1.f - FMath::SmoothStep(MaxTempC - Soft, MaxTempC + Soft, T));
	}

	float SpotsPer100m2(float SpacingM)
	{
		// A hard-core pattern thinned from one candidate per (Spacing / sqrt 2)-wide square: (1 - e^-2pi) / (pi d^2).
		return 100.f * 0.99813f / (PI * FMath::Square(FMath::Max(SpacingM, 0.5f)));
	}

	float SpotSpacing(float SpacingM)
	{
		return FMath::Max(SpacingM * 0.85f, 1.f);
	}

	float OpenCountry(const FProcWorldSample& Smp)
	{
		// Open grassland keeps only a fifth of the trees (the odd copse and lone tree), desert fewer still, and nothing grows
		// in a river's bed or a lake.
		return (1.f - 0.8f * Smp.Weight(EProcBiome::Grassland)) * (1.f - 0.85f * Smp.Weight(EProcBiome::Desert))
			* (1.f - FMath::Clamp(Smp.WaterBed * 2.f, 0.f, 1.f));
	}

	float Closed(float TreeCover)
	{
		return FMath::SmoothStep(0.2f, 0.75f, TreeCover);
	}

	float FloorLight(float InClosed)
	{
		return 1.f - 0.84f * InClosed;
	}

	float ShadeFit(float Shade, float Light)
	{
		// A plant does in the light it gets as well as it stands the shade: a pioneer (0) wants nearly full light, a shade
		// plant (1) does anywhere (and a little better in the shade, out of the competition).
		const float Need = 1.f - Shade;
		return FMath::Clamp(0.15f + (Light - Need * 0.85f) * 2.2f, 0.f, 1.f) * (Shade > 0.75f ? FMath::Lerp(1.f, 0.7f, Light) : 1.f);
	}

	bool LayerOf(const FProcFoliageType& Type, ELayer& Out)
	{
		if (Type.Child != EProcFoliageChild::None || Type.Species.IsEmpty() || Type.DensityPer100m2 <= 0.f)
		{
			return false;
		}
		const FPlantSpecies* Sp = ProcPlantSpecies::Find(Type.Species);
		if (!Sp)
		{
			return false;
		}
		switch (Sp->Layer)
		{
		case EPlantLayer::Canopy: Out = ELayer::Canopy; return true;
		case EPlantLayer::Understorey: Out = ELayer::Understorey; return true;
		case EPlantLayer::Shrub: Out = ELayer::Shrub; return true;
		default: return false;
		}
	}

	float CanopyPer100m2(float StemsPerHa, const FProcWorldSample& Smp, float SpacingM, float Fill)
	{
		const float Spots = SpotsPer100m2(SpotSpacing(SpacingM));
		return FMath::Min(StemsPerHa * 0.01f, Fill * Spots) * FMath::Lerp(0.12f, 1.f, Closed(Smp.TreeCover)) * OpenCountry(Smp);
	}
}

FProcForest::FProcForest(const TArray<FProcFoliageType>& Foliage, float InDensityScale, float InSpacingM, float InFill, float InTreeLineM)
	: NumTypes(Foliage.Num()), DensityScale(InDensityScale), AskedSpacingM(InSpacingM), Fill(FMath::Clamp(InFill, 0.f, 1.f)), TreeLineM(InTreeLineM)
{
	using namespace ProcForest;
	for (int32 l = 0; l < int32(ELayer::Count); ++l)
	{
		FLayer& L = Layers[l];
		L.SpacingM = SpotSpacing(InSpacingM) * LayerSpacing[l];
		L.SpacingM = FMath::Max(L.SpacingM, 0.9f);
		L.CandidateCm = L.SpacingM * 100.0 / 1.4142135623730951;
		L.CandidatesPerTile = FMath::Max(8, FMath::RoundToInt32(8000.0 / L.CandidateCm)); // tiles of about 80 m
	}
	for (int32 i = 0; i < Foliage.Num(); ++i)
	{
		const FProcFoliageType& T = Foliage[i];
		ELayer Layer;
		if (!LayerOf(T, Layer))
		{
			continue;
		}
		FRow& R = Rows.AddDefaulted_GetRef();
		R.TypeIndex = i;
		R.Species = ProcPlantSpecies::Find(T.Species);
		R.Layer = Layer;
		R.MinH = T.MinHeightM;
		R.MaxH = T.MaxHeightM;
		R.MaxSlopeCos = FMath::Cos(FMath::DegreesToRadians(T.MaxSlopeDeg));
		RowOfType.Add(i, Rows.Num() - 1);
		Layers[int32(Layer)].Rows.Add(Rows.Num() - 1);
	}
}

uint32 FProcForest::LayersOfRow(int32 TypeIndex) const
{
	const int32* R = RowOfType.Find(TypeIndex);
	if (!R)
	{
		return 0u;
	}
	const ProcForest::ELayer L = Rows[*R].Layer;
	// (A canopy tree's young come up in the understorey.)
	return L == ProcForest::ELayer::Canopy ? 3u : (1u << uint32(L));
}

void FProcForest::GetSites(const FProcWorldGenerator& Gen, const FVector2D& Min, const FVector2D& Max, TArray<FSite>& Out, uint32 LayerMask) const
{
	for (int32 l = 0; l < int32(ProcForest::ELayer::Count); ++l)
	{
		if (!(LayerMask & (1u << l)))
		{
			continue;
		}
		const FLayer& L = Layers[l];
		if (L.Rows.Num() == 0 && !(l == int32(ProcForest::ELayer::Understorey) && Layers[0].Rows.Num() > 0))
		{
			continue;
		}
		const double TileCm = L.CandidateCm * L.CandidatesPerTile;
		const int32 X0 = FMath::FloorToInt32(Min.X / TileCm), X1 = FMath::FloorToInt32((Max.X - 0.01) / TileCm);
		const int32 Y0 = FMath::FloorToInt32(Min.Y / TileCm), Y1 = FMath::FloorToInt32((Max.Y - 0.01) / TileCm);
		for (int32 Ty = Y0; Ty <= Y1; ++Ty)
		{
			for (int32 Tx = X0; Tx <= X1; ++Tx)
			{
				TSharedRef<FTile, ESPMode::ThreadSafe> Tile = GetTile(Gen, l, FIntPoint(Tx, Ty));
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
}

TSharedRef<FProcForest::FTile, ESPMode::ThreadSafe> FProcForest::GetTile(const FProcWorldGenerator& Gen, int32 Layer, const FIntPoint& At) const
{
	const FLayer& L = Layers[Layer];
	TSharedPtr<FTile, ESPMode::ThreadSafe> Tile;
	{
		FScopeLock Lock(&L.TilesLock);
		if (TSharedRef<FTile, ESPMode::ThreadSafe>* Found = L.Tiles.Find(At))
		{
			Tile = *Found;
		}
		else
		{
			// Keep the tiles round the player (a few thousand, a few MB): forget the ones not asked for longest.
			if (L.Tiles.Num() >= 6144)
			{
				TArray<TPair<uint64, FIntPoint>> Ages;
				for (const TPair<FIntPoint, TSharedRef<FTile, ESPMode::ThreadSafe>>& P : L.Tiles)
				{
					Ages.Add({ P.Value->LastUse, P.Key });
				}
				Ages.Sort([](const TPair<uint64, FIntPoint>& A, const TPair<uint64, FIntPoint>& B) { return A.Key < B.Key; });
				for (int32 i = 0; i < Ages.Num() / 2; ++i)
				{
					L.Tiles.Remove(Ages[i].Value);
				}
			}
			Tile = MakeShared<FTile, ESPMode::ThreadSafe>();
			L.Tiles.Add(At, Tile.ToSharedRef());
		}
		Tile->LastUse = ++L.UseCounter;
	}
	// The first to ask builds it; any other cell that wants it meanwhile waits (it is the same for all of them).
	{
		FScopeLock Lock(&Tile->Lock);
		if (!Tile->bBuilt)
		{
			BuildTile(Gen, Layer, At, Tile->Sites);
			Tile->bBuilt = true;
		}
	}
	return Tile.ToSharedRef();
}

void FProcForest::BuildTile(const FProcWorldGenerator& Gen, int32 Layer, const FIntPoint& At, TArray<FSite>& Out) const
{
	const FLayer& L = Layers[Layer];
	const uint32 Seed = uint32(Gen.GetSettings().Seed) + uint32(Layer) * 0x9E3779B1u;
	const double C = L.CandidateCm;
	const double TileCm = C * L.CandidatesPerTile;
	// Most of the world is open sea: a quick look over the tile first (every 20 m, enough for the smallest islets).
	{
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
	// The region's flora changes over thousands of kilometres: once for the tile.
	float Realms[EPlantRealm::Count];
	ProcPlantSpecies::RealmsAt(Gen, (At.X + 0.5) * TileCm, (At.Y + 0.5) * TileCm, Realms);
	// The lower layers keep off the canopy's trunks: those round the tile.
	TArray<FVector2D> Trunks;
	if (Layer != int32(ProcForest::ELayer::Canopy) && Layers[0].Rows.Num() > 0)
	{
		TArray<FSite> Canopy;
		const FVector2D Min(At.X * TileCm - 250.0, At.Y * TileCm - 250.0);
		GetSites(Gen, Min, Min + FVector2D(TileCm + 500.0, TileCm + 500.0), Canopy, 1u);
		Trunks.Reserve(Canopy.Num());
		for (const FSite& S : Canopy)
		{
			Trunks.Emplace(S.X, S.Y);
		}
	}
	const double MinDist2 = FMath::Square(L.SpacingM * 100.0);
	// One candidate per square of the fine grid: where in it, and how much it counts.
	auto Candidate = [Seed, C](int32 I, int32 J, FVector2D& P) -> uint32
	{
		const uint32 H = FProcNoise::Hash(Seed, uint32(I), uint32(J), 0xF0E57u);
		P.X = (I + FProcNoise::HashToUnit(H)) * C;
		P.Y = (J + FProcNoise::HashToUnit(H * 2654435761u + 0x9E37u)) * C;
		return FProcNoise::Hash(H, 0xB1A5u);
	};
	const int32 I0 = At.X * L.CandidatesPerTile, J0 = At.Y * L.CandidatesPerTile;
	for (int32 J = J0; J < J0 + L.CandidatesPerTile; ++J)
	{
		for (int32 I = I0; I < I0 + L.CandidatesPerTile; ++I)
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
			S.Layer = uint8(Layer);
			S.Hash = FProcNoise::Hash(Priority, Seed, 0x7EE5u);
			S.TypeIndex = ChooseRow(Gen, Layer, S, Realms, Trunks);
			if (S.TypeIndex != INDEX_NONE)
			{
				Out.Add(S);
			}
		}
	}
}

int32 FProcForest::ChooseRow(const FProcWorldGenerator& Gen, int32 Layer, FSite& Site, const float Realms[5], const TArray<FVector2D>& Trunks) const
{
	using namespace ProcForest;
	const FLayer& L = Layers[Layer];
	const bool bUnder = Layer == int32(ELayer::Understorey);
	const TArray<int32>& Canopy = Layers[0].Rows;
	if (L.Rows.Num() == 0 && !(bUnder && Canopy.Num() > 0))
	{
		return INDEX_NONE;
	}
	const double Half = Gen.GetTerrainHalfSizeCm();
	if (FMath::Abs(Site.X) > Half || FMath::Abs(Site.Y) > Half)
	{
		return INDEX_NONE;
	}
	// The lower layers keep off the canopy's trunks (and their roots).
	if (Layer != int32(ELayer::Canopy))
	{
		const double Keep2 = FMath::Square(bUnder ? 170.0 : 120.0);
		for (const FVector2D& T : Trunks)
		{
			if (FMath::Square(T.X - Site.X) + FMath::Square(T.Y - Site.Y) < Keep2)
			{
				return INDEX_NONE;
			}
		}
	}
	const FProcWorldSample Smp = Gen.Sample(Site.X, Site.Y);
	const double Hc = Smp.HeightCm;
	const float Hm = float(Hc * 0.01);
	if (Hm < 0.3f || Smp.WaterBed > 0.3f || Smp.Water > 0.2f || Smp.Quicksand > 0.02f)
	{
		return INDEX_NONE; // (the sea and the wet sand at its edge; rivers, lakes and their banks; quicksand)
	}
	const float Rh = HashUnit(Site.Hash, 1u);
	if (Layer != int32(ELayer::Shrub) && Hm > TreeLineM + (Rh - 0.5f) * 120.f)
	{
		return INDEX_NONE; // (only the dwarf shrubs go higher than the trees)
	}
	const double Step = 150.0;
	const FVector Nrm = FVector(Hc - Gen.GetHeight(Site.X + Step, Site.Y), Hc - Gen.GetHeight(Site.X, Site.Y + Step), Step).GetSafeNormal();
	Site.Z = Hc;
	Site.Normal = FVector3f(Nrm);
	const FProcGroundCover G = Gen.GetGroundCover(Smp, Nrm);
	const float Ground = (1.f - G.Rock) * (1.f - G.Snow);
	if (Ground <= 0.02f)
	{
		return INDEX_NONE;
	}
	const float Cl = Closed(Smp.TreeCover);
	const float Light = FloorLight(Cl);
	Site.Closed = Cl;

	// The climate here, as the plants feel it.
	FPlantClimate Cm;
	Cm.HeightM = Hm;
	Cm.TempC = Gen.MeanTempC(Site.X, Hm);
	Cm.Wet = FMath::Clamp(1.f - Smp.Dryness, 0.f, 1.f);
	Cm.Soil = FMath::Clamp(0.2f + 0.45f * Cm.Wet + 2.f * Smp.WaterBed + 0.5f * Smp.Lake - 0.35f * Smp.Sand, 0.f, 1.f);
	Cm.bCoast = Smp.Weight(EProcBiome::Beach) > 0.15f || (Hm < 6.f && Smp.Landness < 0.08f);
	Cm.bSouth = Gen.GetLatitudeDeg(Site.X) < 0.0;
	for (int32 r = 0; r < EPlantRealm::Count; ++r)
	{
		Cm.Realm[r] = Realms[r];
	}

	// How much each species wants this spot: suited to the climate (the best suited much more often), as common as it is,
	// and in the lower layers as well as it stands the shade there.
	auto Want = [&](const FRow& R) -> float
	{
		const FPlantSpecies& Sp = *R.Species;
		if (Hm < R.MinH || Hm > R.MaxH || Nrm.Z < R.MaxSlopeCos || Cm.TempC < Sp.MinTempC - 2.5f || Cm.TempC > Sp.MaxTempC + 2.5f)
		{
			return 0.f;
		}
		const float F = ProcPlantSpecies::Fit(Sp, Cm);
		return F < 0.05f ? 0.f : F * F * FMath::Max(Sp.Abundance, 0.01f);
	};
	TArray<float, TInlineAllocator<64>> W;
	W.SetNumZeroed(L.Rows.Num());
	float Sum = 0.f, StemSum = 0.f;
	for (int32 k = 0; k < L.Rows.Num(); ++k)
	{
		const FRow& R = Rows[L.Rows[k]];
		float w = Want(R);
		if (w > 0.f && Layer != int32(ELayer::Canopy))
		{
			w *= ShadeFit(R.Species->Shade, Light);
		}
		W[k] = w;
		Sum += w;
		StemSum += w * R.Species->StemsPerHa;
	}
	// (Only a few of a wood's trees are dead ones, however few living kinds suit the place.)
	for (int32 k = 0; k < L.Rows.Num(); ++k)
	{
		const FRow& R = Rows[L.Rows[k]];
		if (W[k] > 0.f && R.Species->Form == EPlantForm::Dead)
		{
			const float Less = W[k] - FMath::Min(W[k], 0.04f * (Sum - W[k]));
			W[k] -= Less;
			Sum -= Less;
			StemSum -= Less * R.Species->StemsPerHa;
		}
	}
	// The understorey has the canopy's young too: those that stand the shade there.
	TArray<float, TInlineAllocator<64>> Young;
	float YoungSum = 0.f;
	if (bUnder)
	{
		Young.SetNumZeroed(Canopy.Num());
		for (int32 k = 0; k < Canopy.Num(); ++k)
		{
			const FRow& R = Rows[Canopy[k]];
			if (R.Species->Form == EPlantForm::Dead)
			{
				continue;
			}
			const float w = Want(R);
			Young[k] = w > 0.f ? w * 0.7f * ShadeFit(R.Species->Shade, Light) : 0.f;
			YoungSum += Young[k];
		}
	}
	const float Total = Sum + YoungSum;
	if (Total <= 1e-5f)
	{
		return INDEX_NONE;
	}

	// A plant here, or not: as thick as the layer is here, as a share of the spots.
	const float Spots = SpotsPer100m2(L.SpacingM);
	const float Suits = FMath::Min(Total / 0.12f, 1.f); // (thinning out where little suits the place)
	float Per100 = 0.f;
	if (Layer == int32(ELayer::Canopy))
	{
		// As thick as a grown stand of these trees, thinner as the woods open out (the odd copse and lone tree in the open).
		const float Stems = StemSum / Sum;
		Per100 = FMath::Min(Stems * 0.01f * DensityScale, Fill * Spots) * FMath::Lerp(0.12f, 1.f, Cl) * OpenCountry(Smp) * Suits;
		if (Cm.bCoast)
		{
			// (Palms and the like along the shore, wooded or not.)
			Per100 = FMath::Max(Per100, FMath::Min(Stems * 0.01f * DensityScale, Fill * Spots) * 0.35f * Suits);
		}
	}
	else if (bUnder)
	{
		// Small trees and saplings: a few hundred a hectare in the woods, fewer in the open.
		Per100 = DensityScale * FMath::Lerp(0.5f, 3.4f, Cl) * OpenCountry(Smp) * Suits;
	}
	else
	{
		// Bushes: most where light gets into the woods, and the scrub and heath in the open.
		const float Stems = StemSum / FMath::Max(Sum, 1e-6f);
		const float Habitat = Cl * (0.25f + 0.75f * Light) + (1.f - Cl) * 0.3f;
		Per100 = FMath::Min(Stems * 0.01f * DensityScale, 0.8f * Spots) * Habitat * (1.f - FMath::Clamp(Smp.WaterBed * 2.f, 0.f, 1.f)) * Suits;
	}
	Per100 *= Ground;
	if (HashUnit(Site.Hash, 2u) >= Per100 / Spots)
	{
		return INDEX_NONE;
	}

	// Which: the ones that suit the spot best most often.
	float Pick = HashUnit(Site.Hash, 5u) * Total;
	for (int32 k = 0; k < L.Rows.Num(); ++k)
	{
		if (W[k] > 0.f)
		{
			if (Pick < W[k])
			{
				return Rows[L.Rows[k]].TypeIndex;
			}
			Pick -= W[k];
		}
	}
	for (int32 k = 0; k < Young.Num(); ++k)
	{
		if (Young[k] > 0.f)
		{
			if (Pick < Young[k])
			{
				Site.bYoung = true;
				return Rows[Canopy[k]].TypeIndex;
			}
			Pick -= Young[k];
		}
	}
	// (Rounding: the last that wants it.)
	for (int32 k = L.Rows.Num() - 1; k >= 0; --k)
	{
		if (W[k] > 0.f)
		{
			return Rows[L.Rows[k]].TypeIndex;
		}
	}
	return INDEX_NONE;
}
