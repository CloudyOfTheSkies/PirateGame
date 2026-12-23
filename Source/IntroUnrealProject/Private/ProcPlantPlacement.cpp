#include "ProcPlantPlacement.h"

#include "ProceduralOceanWorld.h"
#include "ProcWorldBuilders.h"
#include "ProcForest.h"
#include "ProcPlantSpecies.h"
#include "OceanCalendar.h"

namespace ProcPlantPlacement
{
	namespace
	{
		float HashUnit(uint32 H, uint32 A)
		{
			return float(FProcNoise::Hash(H, A, 0x9A17u, 0x3Du) & 0xFFFFFFu) / float(0x1000000);
		}

		double YearsOf(const FProcFoliageCell& Out)
		{
			return Out.bSeasons ? FMath::Max((Out.WorldDay - Out.StartDay) / OceanCalendar::AverageYearDays, 0.0) : 0.0;
		}

		/** Slopes under a tree, for its material (its rise along world X and Y). */
		FVector2f SlopeAt(const FProcWorldGenerator& Gen, double X, double Y)
		{
			const double Step = 150.0;
			return FVector2f(float((Gen.GetHeight(X + Step, Y) - Gen.GetHeight(X - Step, Y)) / (2.0 * Step)),
				float((Gen.GetHeight(X, Y + Step) - Gen.GetHeight(X, Y - Step)) / (2.0 * Step)));
		}

		bool IsBankPlant(const FPlantSpecies& Sp)
		{
			return Sp.Form == EPlantForm::Grassy && Sp.Soil >= 0.85f;
		}

		/** Trees and bushes on the woods' shared spots. */
		void BuildForestRow(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, const FPlantSpecies& Sp, int32 TypeIndex, int32 NumVariants,
			const FIntPoint& Cell, FProcFoliageCell& OutCell)
		{
			TArray<TArray<FTransform>>& Out = OutCell.Instances;
			const double CellSize = Type.CellSizeM * 100.0;
			const FVector2D Min(Cell.X * CellSize, Cell.Y * CellSize);
			TArray<FProcForest::FSite> Sites;
			OutCell.Forest->GetSites(Gen, Min, Min + FVector2D(CellSize, CellSize), Sites, OutCell.Forest->LayersOfRow(TypeIndex));
			const double Years = YearsOf(OutCell);
			for (const FProcForest::FSite& S : Sites)
			{
				if (S.TypeIndex != TypeIndex)
				{
					continue;
				}
				const FGrown Gw = Grow(Sp, S.Hash, Years, S.bYoung, S.Closed, NumVariants);
				if (!Gw.bAlive)
				{
					continue;
				}
				const float Ryaw = HashUnit(S.Hash, 11u), Rt1 = HashUnit(S.Hash, 12u), Rt2 = HashUnit(S.Hash, 13u), Rw = HashUnit(S.Hash, 15u);
				const FVector Nrm(S.Normal);
				const FVector Up = FMath::Lerp(FVector::UpVector, Nrm, Type.AlignToSlope).GetSafeNormal();
				const FQuat Align = FQuat::FindBetweenNormals(FVector::UpVector, Up);
				// (Young trees under the canopy lean towards the light more than the grown ones.)
				const float TiltDeg = Type.RandomTiltDeg * (S.bYoung ? 2.f : 1.f) * Rt2;
				const FQuat Tilt = FQuat(FVector(FMath::Cos(Rt1 * 2 * PI), FMath::Sin(Rt1 * 2 * PI), 0), FMath::DegreesToRadians(TiltDeg));
				const FQuat Yaw(FVector::UpVector, Ryaw * 2.0 * PI);
				const float Scale = Gw.Scale;
				// (A trunk thickens all its life: a tree grown tall but not yet old is slimmer than an ancient one.)
				const bool bThickens = Sp.IsTree() && Sp.Form != EPlantForm::Palm && Sp.Form != EPlantForm::Banana && Sp.Form != EPlantForm::Bamboo;
				const float Girth = bThickens ? FMath::Lerp(0.55f, 1.05f, FMath::Clamp(float(Gw.AgeYears) / (0.5f * FMath::Max(Sp.LifeYears, 1.f)), 0.f, 1.f)) : 1.f;
				const float Wide = Scale * Girth * (1.f + (Rw * 2.f - 1.f) * Type.WidthVariation);
				const float Broad = Scale * Girth * (1.f + (FMath::Frac(Rw * 17.31f) * 2.f - 1.f) * Type.WidthVariation);
				const int32 Variant = FMath::Clamp(Gw.Variant, 0, NumVariants - 1);
				Out[Variant].Add(FTransform(Align * Tilt * Yaw, FVector(S.X, S.Y, S.Z - Type.SinkM * 100.0 * Scale), FVector(Wide, Broad, Scale)));
				if (OutCell.bWantSlopes)
				{
					OutCell.Slopes[Variant].Add(SlopeAt(Gen, S.X, S.Y));
				}
			}
		}

		/** Ferns, flowers, mosses, ivy, fallen leaves, reeds and water lilies: scattered by their own rules. */
		void BuildGroundRow(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, const FPlantSpecies& Sp, int32 TypeIndex, int32 NumVariants,
			const FIntPoint& Cell, float DensityScale, FProcFoliageCell& OutCell)
		{
			TArray<TArray<FTransform>>& Out = OutCell.Instances;
			const double CellSize = Type.CellSizeM * 100.0;
			const double Cx = Cell.X * CellSize, Cy = Cell.Y * CellSize;
			const double Half = Gen.GetTerrainHalfSizeCm();
			const double Expected = Sp.Per100m2 * 0.01 * Type.CellSizeM * Type.CellSizeM * DensityScale * (Sp.PatchM > 0.f ? 1.0 / FMath::Max(Sp.PatchCover, 0.1f) : 1.0);
			if (Expected <= 0.0 || NumVariants <= 0)
			{
				return;
			}
			// The cell as a whole first: the region's flora, the hemisphere, and the temperature over it (most cells are out).
			float Realms[EPlantRealm::Count];
			ProcPlantSpecies::RealmsAt(Gen, Cx + CellSize * 0.5, Cy + CellSize * 0.5, Realms);
			float RealmW = 0.f;
			for (int32 r = 0; r < EPlantRealm::Count; ++r)
			{
				RealmW += (Sp.Realms & (1 << r)) ? Realms[r] : 0.f;
			}
			if (RealmW <= 0.01f)
			{
				return;
			}
			const bool bSouth = Gen.GetLatitudeDeg(Cx + CellSize * 0.5) < 0.0;
			if ((Sp.Hemi > 0 && bSouth) || (Sp.Hemi < 0 && !bSouth))
			{
				return;
			}
			{
				float Lo = 1e9f, Hi = -1e9f;
				bool bLand = false;
				for (int32 k = 0; k < 5; ++k)
				{
					const double X = Cx + CellSize * (k == 4 ? 0.5 : (k & 1 ? 0.95 : 0.05));
					const double Y = Cy + CellSize * (k == 4 ? 0.5 : (k & 2 ? 0.95 : 0.05));
					const double H = Gen.GetHeight(X, Y);
					bLand |= H > -200.0;
					const float T = Gen.MeanTempC(X, FMath::Max(H * 0.01, 0.0));
					Lo = FMath::Min(Lo, T);
					Hi = FMath::Max(Hi, T);
				}
				if (!bLand || Hi < Sp.MinTempC - 2.f || Lo > Sp.MaxTempC + 2.f)
				{
					return;
				}
			}
			const int32 Grid = FMath::Max(1, FMath::CeilToInt32(FMath::Sqrt(Expected)));
			const double Spacing = CellSize / Grid;
			const double Keep = Expected / double(Grid * Grid);
			const double MaxSlopeCos = FMath::Cos(FMath::DegreesToRadians(Type.MaxSlopeDeg));
			const FProcNoise& Noise = Gen.GetNoise();
			const bool bLily = Sp.Form == EPlantForm::WaterLily;
			const bool bBank = IsBankPlant(Sp);
			FProcRandom Rng(FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(Cell.X), uint32(Cell.Y), uint32(TypeIndex) * 7919u + 23u));
			for (int32 Gy = 0; Gy < Grid; ++Gy)
			{
				for (int32 Gx = 0; Gx < Grid; ++Gx)
				{
					// Every random number up front, so the pattern doesn't shift when a rule turns a point down.
					const float Rk = Rng.Unit();
					const double X = Cx + (Gx + Rng.Unit()) * Spacing;
					const double Y = Cy + (Gy + Rng.Unit()) * Spacing;
					const float Rh = Rng.Unit(), Rs = Rng.Unit(), Ryaw = Rng.Unit(), Rt1 = Rng.Unit(), Rt2 = Rng.Unit();
					const float Rf = Rng.Unit(), Rg = Rng.Unit(), Rv = Rng.Unit();
					if (Rk > Keep || FMath::Abs(X) > Half || FMath::Abs(Y) > Half)
					{
						continue;
					}
					if (Sp.PatchM > 0.f)
					{
						const double Ps = Sp.PatchM * 100.0;
						const float Pv = Noise.Fbm2(X / Ps + TypeIndex * 13.17, Y / Ps - TypeIndex * 7.31, 3) * 0.5f + 0.5f;
						if (Pv < 1.f - Sp.PatchCover + (Rh - 0.5f) * 0.08f)
						{
							continue;
						}
					}
					const FProcWorldSample Smp = Gen.Sample(X, Y);
					double Z = Smp.HeightCm;
					const float Hm = float(Smp.HeightCm * 0.01);
					const double Depth = Smp.Water > 0.f ? Smp.WaterZcm - Smp.HeightCm : 0.0;
					if (bLily)
					{
						// On still water: a lake, or a slow stretch of river, not too deep.
						if (Smp.Water < 0.7f || Depth < 25.0 || Depth > 260.0 || (Smp.Lake < 0.3f && Rh > 0.35f))
						{
							continue;
						}
						Z = Smp.WaterZcm + 1.0;
					}
					else if (bBank)
					{
						// Reeds and the like on the banks and in the shallows.
						const bool bShallows = Smp.Water > 0.f && Depth < 55.0;
						const bool bShore = Smp.WaterBed > 0.12f && Smp.Water < 0.5f;
						if (!bShallows && !bShore && Rh > 0.04f)
						{
							continue;
						}
					}
					else if (Smp.Water > 0.25f || Smp.WaterBed > 0.45f || Smp.Quicksand > 0.02f)
					{
						continue;
					}
					if (Hm < 0.4f && !bLily && !(bBank && Smp.Water > 0.f))
					{
						continue; // (not in the sea)
					}
					// The climate here, as the plants feel it, and the light on the ground.
					FPlantClimate Cm;
					Cm.HeightM = Hm;
					Cm.TempC = Gen.MeanTempC(X, FMath::Max(Hm, 0.f));
					Cm.Wet = FMath::Clamp(1.f - Smp.Dryness, 0.f, 1.f);
					Cm.Soil = FMath::Clamp(0.2f + 0.45f * Cm.Wet + 2.f * Smp.WaterBed + 0.5f * Smp.Lake + (bLily || bBank ? 0.6f : 0.f) - 0.35f * Smp.Sand, 0.f, 1.f);
					Cm.bCoast = Smp.Weight(EProcBiome::Beach) > 0.15f || (Hm < 6.f && Smp.Landness < 0.08f);
					Cm.bSouth = bSouth;
					for (int32 r = 0; r < EPlantRealm::Count; ++r)
					{
						Cm.Realm[r] = Realms[r];
					}
					float F = ProcPlantSpecies::Fit(Sp, Cm);
					const float Closed = ProcForest::Closed(Smp.TreeCover);
					F *= ProcForest::ShadeFit(Sp.Shade, ProcForest::FloorLight(Closed));
					if (Sp.Form == EPlantForm::Litter)
					{
						F *= Closed; // (fallen leaves and needles lie under trees)
					}
					if (Rf >= F * 1.15f)
					{
						continue;
					}
					const double Step = 120.0;
					const FVector Nrm = FVector(Smp.HeightCm - Gen.GetHeight(X + Step, Y), Smp.HeightCm - Gen.GetHeight(X, Y + Step), Step).GetSafeNormal();
					if (!bLily)
					{
						if (Nrm.Z < MaxSlopeCos)
						{
							continue;
						}
						const FProcGroundCover G = Gen.GetGroundCover(Smp, Nrm);
						const float Allowed = Sp.Form == EPlantForm::Moss ? (1.f - G.Snow) : (1.f - G.Rock) * (1.f - G.Snow);
						if (Rg >= Allowed)
						{
							continue;
						}
					}
					const float Scale = FMath::Lerp(Type.ScaleMin, Type.ScaleMax, Rs);
					const FVector Up = bLily ? FVector::UpVector : FMath::Lerp(FVector::UpVector, Nrm, Type.AlignToSlope).GetSafeNormal();
					const FQuat Align = FQuat::FindBetweenNormals(FVector::UpVector, Up);
					const FQuat Tilt = FQuat(FVector(FMath::Cos(Rt1 * 2 * PI), FMath::Sin(Rt1 * 2 * PI), 0), FMath::DegreesToRadians(bLily ? 0.f : Type.RandomTiltDeg * Rt2));
					const FQuat Yaw(FVector::UpVector, Ryaw * 2.0 * PI);
					const int32 Variant = FMath::Min(int32(Rv * NumVariants), NumVariants - 1);
					Out[Variant].Add(FTransform(Align * Tilt * Yaw, FVector(X, Y, Z - (bLily ? 0.0 : Type.SinkM * 100.0 * Scale)), FVector(Scale)));
				}
			}
		}
	}

	bool IsSpeciesRow(const FProcFoliageType& Type)
	{
		return !Type.Species.IsEmpty() || (Type.Child == EProcFoliageChild::Cones && Type.SoftMeshes.Num() > 0);
	}

	float TreeRandom(int32 Seed, double Xcm, double Ycm)
	{
		const uint32 H = FProcNoise::Hash(uint32(Seed), uint32(FMath::FloorToInt32(Xcm)), uint32(FMath::FloorToInt32(Ycm)), 0x7A3Du);
		return 0.001f + 0.998f * (float(H & 0xFFFFFFu) / float(0x1000000));
	}

	FGrown Grow(const FPlantSpecies& Sp, uint32 H, double Years, bool bYoung, float Closed, int32 NumVariants)
	{
		FGrown G;
		// (Some spots grow better trees than others.)
		const float Quality = FMath::Lerp(0.86f, 1.1f, HashUnit(H, 22u));
		float Height = 0.f;
		if (bYoung)
		{
			// A canopy tree's young in the shade: it grows two to four times slower than in the open, and most die before
			// they reach the canopy. Each lives till it is about 7 m tall; a few years later the next comes up on its spot.
			const float Slow = FMath::Lerp(1.4f, 4.f, Closed);
			const float Reach = FMath::Min(7.f, Sp.HeightM * 0.6f);
			const float Span = FMath::Max(ProcPlantSpecies::AgeAtHeight(Sp, Reach) * Slow, 1.f);
			const float Cycle = Span + 2.f + 8.f * HashUnit(H, 23u);
			const float T = float(FMath::Fmod(double(HashUnit(H, 24u)) * Cycle + Years, double(Cycle)));
			if (T > Span)
			{
				return G;
			}
			Height = ProcPlantSpecies::HeightAt(Sp, T / Slow) * Quality;
			G.AgeYears = T;
		}
		else
		{
			// The tree on the spot when the world began is anything from young to old (most of them grown); it dies at the
			// end of its own lifespan, and after a gap of a few years a new one comes up from seed and grows.
			float Life = FMath::Max(Sp.LifeYears * FMath::Lerp(0.75f, 1.2f, HashUnit(H, 20u)), 2.f);
			float T = Life * (0.03f + 0.92f * FMath::Pow(HashUnit(H, 21u), 1.7f)) + float(Years); // (more young than old)
			for (uint32 g = 0; T > Life && g < 64; ++g)
			{
				T -= Life + 1.f + 6.f * HashUnit(H, 50u + g);
				Life = FMath::Max(Sp.LifeYears * FMath::Lerp(0.75f, 1.2f, HashUnit(H, 30u + g)), 2.f);
			}
			if (T < 0.f)
			{
				return G;
			}
			Height = ProcPlantSpecies::HeightAt(Sp, T) * Quality;
			G.AgeYears = T;
		}
		if (Height < FMath::Min(0.25f, Sp.HeightM * 0.3f))
		{
			return G; // (a seedling, too small to see)
		}
		// The model: a young one while it is small; grown, the tall narrow ones in the woods, the wide one in the open.
		int32 V = 0;
		const bool bFourModels = Sp.IsTree() && Sp.Form != EPlantForm::Banana && Sp.Form != EPlantForm::Bamboo && Sp.Form != EPlantForm::Dead;
		if (bFourModels && NumVariants >= 4)
		{
			if (Height < ProcPlantSpecies::YoungModelMaxM && Sp.HeightM > ProcPlantSpecies::YoungModelMaxM * 1.1f)
			{
				V = 3;
			}
			else
			{
				const float Open = FMath::Clamp((0.6f - Closed) / 0.35f, 0.f, 1.f);
				V = HashUnit(H, 25u) < Open ? 2 : (HashUnit(H, 26u) < 0.5f ? 0 : 1);
			}
		}
		else
		{
			V = FMath::Min(int32(HashUnit(H, 25u) * NumVariants), NumVariants - 1);
		}
		G.Variant = FMath::Max(V, 0);
		G.Scale = Height * 100.f / FMath::Max(ProcPlantSpecies::ModelHeightCm(Sp, G.Variant), 1.f);
		if (!Sp.IsTree())
		{
			G.Scale = FMath::Clamp(G.Scale, 0.3f, 1.35f);
		}
		G.HeightM = Height;
		G.bAlive = true;
		return G;
	}

	void BuildCell(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 TypeIndex, int32 NumVariants, const FIntPoint& Cell,
		float DensityScale, FProcFoliageCell& Out)
	{
		Out.Instances.SetNum(FMath::Max(NumVariants, 1));
		Out.Slopes.SetNum(Out.bWantSlopes ? Out.Instances.Num() : 0);
		const FPlantSpecies* Sp = ProcPlantSpecies::Find(Type.Species);
		if (!Sp || NumVariants <= 0)
		{
			return;
		}
		if (Out.Forest.IsValid() && Out.Forest->IsForestRow(TypeIndex))
		{
			BuildForestRow(Gen, Type, *Sp, TypeIndex, NumVariants, Cell, Out);
		}
		else if (Sp->Layer == EPlantLayer::Ground)
		{
			BuildGroundRow(Gen, Type, *Sp, TypeIndex, NumVariants, Cell, DensityScale, Out);
		}
	}

	void BuildChildCell(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 NumVariants, const FIntPoint& Cell, FProcFoliageCell& OutCell,
		int32 ParentIndex)
	{
		TArray<TArray<FTransform>>& Out = OutCell.Instances;
		Out.SetNum(FMath::Max(NumVariants, 1));
		if (!OutCell.Forest.IsValid() || NumVariants <= 0)
		{
			return;
		}
		const double CellSize = Type.CellSizeM * 100.0;
		const FVector2D Min(Cell.X * CellSize, Cell.Y * CellSize);
		TArray<FProcForest::FSite> Sites;
		// (The spots of the parent's layers: an understorey fruit tree's fruit too; conifers stand in both upper layers.)
		const uint32 Layers = ParentIndex != INDEX_NONE ? OutCell.Forest->LayersOfRow(ParentIndex) : 3u;
		OutCell.Forest->GetSites(Gen, Min, Min + FVector2D(CellSize, CellSize), Sites, Layers);
		const double Years = YearsOf(OutCell);
		const double Half = Gen.GetTerrainHalfSizeCm();
		const bool bCones = Type.Child == EProcFoliageChild::Cones;
		auto PlaceOnGround = [&](double X, double Y, const FQuat& Rot, float Scale, int32 Variant)
		{
			if (FMath::Abs(X) > Half || FMath::Abs(Y) > Half)
			{
				return;
			}
			const double Z = Gen.GetHeight(X, Y);
			if (Z < 30.0)
			{
				return; // not in the sea
			}
			Out[FMath::Clamp(Variant, 0, NumVariants - 1)].Add(FTransform(Rot, FVector(X, Y, Z - 2.0 * Scale), FVector(Scale)));
		};
		for (const FProcForest::FSite& S : Sites)
		{
			if (S.TypeIndex == INDEX_NONE || S.bYoung || (ParentIndex != INDEX_NONE && S.TypeIndex != ParentIndex))
			{
				continue;
			}
			const FPlantSpecies* Sp = OutCell.Forest->SpeciesOfRow(S.TypeIndex);
			if (!Sp || (bCones && Sp->Fruit != EPlantFruit::Cone) || (!bCones && !Sp->HasFruit()))
			{
				continue;
			}
			// (Only grown trees bear: from their first fruit or cones on, more as they get older.)
			const FGrown Gw = Grow(*Sp, S.Hash, Years, false, S.Closed, ProcPlantSpecies::NumModels(*Sp));
			if (!Gw.bAlive || Gw.AgeYears < Sp->FruitYears || Gw.HeightM < 2.5f)
			{
				continue;
			}
			const uint32 H = S.Hash;
			const float Grown = Gw.AgeYears - Sp->FruitYears;
			const int32 Count = bCones ? FMath::Min(4 + FMath::FloorToInt32(Grown * 0.8f), 28) : FMath::Clamp(FMath::FloorToInt32(Grown * 2.5f) + 2, 0, 30);
			// Under the crown: as wide as the tree's crown is (narrower in the woods).
			const float CrownCm = FMath::Max(Gw.HeightM * Sp->CrownWidth * 50.f * FMath::Lerp(1.f, 0.65f, S.Closed), 120.f);
			for (int32 k = 0; k < Count; ++k)
			{
				const float A = HashUnit(H, 1000u + k) * 2.f * PI;
				const float R = 40.f + CrownCm * FMath::Sqrt(HashUnit(H, 1200u + k));
				// (Hardly tipped: out of season the material sinks it along its own up, which has to stay about the world's.)
				const FQuat Rot = FQuat(FVector::UpVector, HashUnit(H, 1400u + k) * 2.f * PI) * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-8.f + 16.f * HashUnit(H, 1500u + k)));
				PlaceOnGround(S.X + FMath::Cos(A) * R, S.Y + FMath::Sin(A) * R, Rot, 0.8f + 0.4f * HashUnit(H, 1600u + k), int32(HashUnit(H, 1700u + k) * NumVariants));
			}
		}
	}
}
