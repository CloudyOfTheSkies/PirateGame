#include "OceanWrecks.h"

#include "OceanShipModels.h"
#include "ProcWorldGenerator.h"
#include "ProcWorldNoise.h"
#include "ProceduralOceanWorld.h"

#include "Components/StaticMeshComponent.h"
#include "Engine/CollisionProfile.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"

namespace OceanWrecks
{
const TCHAR* MeshDir = TEXT("/Game/OceanWorld/Meshes/Wrecks");

const TCHAR* KindName(EKind Kind)
{
	static const TCHAR* Names[] = { TEXT("SloopOnSide"), TEXT("BrigantineBroken"), TEXT("FrigateHulk"), TEXT("GalleonStern"), TEXT("SchoonerRibs"),
		TEXT("SchoonerDeep"), TEXT("LongboatCapsized"), TEXT("RowboatBeached") };
	static_assert(UE_ARRAY_COUNT(Names) == int32(EKind::Count), "a name for each wreck");
	return Names[FMath::Clamp(int32(Kind), 0, int32(EKind::Count) - 1)];
}

FString MeshName(EKind Kind) { return FString(TEXT("SM_OW_Wreck_")) + KindName(Kind); }
FString MeshPath(EKind Kind) { const FString N = MeshName(Kind); return FString(MeshDir) / N + TEXT(".") + N; }
double CellSizeCm() { return 70000.0; }

// ----------------------------------------------------------------------------------------------------
// The models
// ----------------------------------------------------------------------------------------------------

namespace
{
	using OceanShipModels::FHull;
	namespace Kit = OceanShipModels::Kit;
	using Kit::ESurf;

	/** Weathered and grown over: grey-brown planks, darker ribs, rusty iron. */
	struct FWorn
	{
		FColor Out = Kit::Col(98, 90, 76, ESurf::Planks);
		FColor In = Kit::Col(72, 62, 50, ESurf::Planks);
		FColor Rib = Kit::Col(66, 56, 45, ESurf::Timber);
		FColor Deck = Kit::Col(112, 102, 86, ESurf::Planks);
		FColor Iron = Kit::Col(62, 46, 38, ESurf::Iron);
		FColor Cask = Kit::Col(108, 84, 58, ESurf::Timber);
		FColor Chest = Kit::Col(92, 60, 40, ESurf::Timber);
		FColor Paint = Kit::Col(70, 40, 32, ESurf::Planks);
		FColor Gilt = Kit::Col(176, 140, 64, ESurf::Iron);
		FColor Glass = Kit::Col(40, 48, 44, ESurf::Glass);
	};

	/** The sizes the loose things' meshes are made at (cm): a barrel's height, a gun's length, a chest's, a mast's and its radius. */
	constexpr double BarrelCm = 100.0, GunCm = 200.0, ChestCm = 80.0, MastCm = 1000.0, MastR = 16.0;

	double Hash01(uint32 Seed, double A, double B, double C)
	{
		const uint32 H = FProcNoise::Hash(Seed, uint32(int32(FMath::FloorToInt32(A))), uint32(int32(FMath::FloorToInt32(B))), uint32(int32(FMath::FloorToInt32(C))));
		return double(H & 0xFFFFFF) / double(0x1000000);
	}

	/** A hole stove in her side: an ellipse over the stations and heights, on one side (or both: Side 0). */
	struct FHole
	{
		double T = 0.5, Z = 0.0, RT = 0.05, RZ = 60.0, Side = 0.0;
	};

	/** What is left of her: her length between the breaks, her sides up to the broken upper works, and the holes. */
	struct FDamage
	{
		TArray<FHole> Holes;
		double BreakAft = -1.0, BreakFore = 2.0; // the ragged ends where she broke
		double TopCut = 1e9;                     // the upper works gone above this (ragged)
		double Sprung = 0.04;                    // a share of planks sprung here and there
		double KeepBelow = 1e9;                  // (the ribs on the beach: only the planks by the keel are left)
		uint32 Seed = 1;

		bool Keep(double T, double Z, double Side) const
		{
			for (const FHole& Ho : Holes)
			{
				if ((Ho.Side == 0.0 || Ho.Side == Side) && FMath::Square((T - Ho.T) / Ho.RT) + FMath::Square((Z - Ho.Z) / Ho.RZ) < 1.0)
				{
					return false;
				}
			}
			const double R = Hash01(Seed, T * 180.0, Z / 32.0, Side + 3.0);
			if (T < BreakAft + 0.06 * R || T > BreakFore - 0.06 * R)
			{
				return false;
			}
			if (Z > TopCut - 90.0 * R || Z > KeepBelow + 60.0 * R)
			{
				return false;
			}
			return Hash01(Seed + 7u, T * 90.0, Z / 25.0, Side + 5.0) > Sprung;
		}
		bool KeepRib(double T) const
		{
			return T > BreakAft - 0.01 && T < BreakFore + 0.01 && Hash01(Seed + 11u, T * 300.0, 0.0, 0.0) > 0.12;
		}
	};

	/** Her outside and inside planking with its holes, the ribs, and the collision over what is left of her sides. */
	void Shell(FProcModel& M, const FHull& H, const FTransform& Xf, double T0, double T1, const FDamage& Dm, const FWorn& W, bool bRibs = true)
	{
		auto Keep = [&Dm](double T, double Z, double Side) { return Dm.Keep(T, Z, Side); };
		Kit::Planking(M, H, Xf, T0, T1, W.Out, Keep, false);
		Kit::Planking(M, H, Xf, T0, T1, W.In, Keep, true);
		if (bRibs)
		{
			Kit::Frames(M, H, Xf, FMath::Max(T0, 0.03), FMath::Min(T1, 0.97), H.bBoat ? 35.0 : 70.0, W.Rib, [&Dm](double T) { return Dm.KeepRib(T); });
		}
		// The collision: a thin slab for each panel of planking that is still there (none where the holes are).
		const int32 Nt = FMath::Max(2, FMath::RoundToInt32((T1 - T0) * H.L / 170.0));
		for (const double Side : { -1.0, 1.0 })
		{
			for (int32 i = 0; i < Nt; ++i)
			{
				const double Ta = FMath::Lerp(T0, T1, double(i) / Nt), Tb = FMath::Lerp(T0, T1, double(i + 1) / Nt);
				const double Tm = (Ta + Tb) * 0.5;
				const double Zlo = H.Keel(Tm), Zhi = FMath::Min(H.Top(Tm), Dm.TopCut);
				const int32 Nz = FMath::Max(2, FMath::RoundToInt32((Zhi - Zlo) / 130.0));
				for (int32 j = 0; j < Nz; ++j)
				{
					const double Za = FMath::Lerp(Zlo, Zhi, double(j) / Nz), Zb = FMath::Lerp(Zlo, Zhi, double(j + 1) / Nz);
					if (!Dm.Keep(Tm, (Za + Zb) * 0.5, Side) || !Dm.Keep(Ta + 0.002, Za + 5.0, Side) || !Dm.Keep(Tb - 0.002, Zb - 5.0, Side))
					{
						continue;
					}
					TArray<FVector>& Pts = M.ConvexHulls.AddDefaulted_GetRef();
					for (const double T : { Ta, Tb })
					{
						for (const double Z : { Za, Zb })
						{
							const double Y = H.HalfAtZ(T, Z);
							Pts.Add(Xf.TransformPosition(FVector(H.X(T), Side * Y, Z)));
							Pts.Add(Xf.TransformPosition(FVector(H.X(T), Side * FMath::Max(Y - 16.0, 0.0), Z + (Y < 16.0 ? 16.0 : 0.0))));
						}
					}
				}
			}
		}
		// The keel.
		const double Tk = (T0 + T1) * 0.5;
		constexpr int32 Lengths = 16; // (following her curve up to the stem and the stern)
		for (int32 i = 0; i < Lengths; ++i)
		{
			const double Ta = FMath::Lerp(T0, T1, double(i) / Lengths), Tb = FMath::Lerp(T0, T1, double(i + 1) / Lengths);
			const FVector A(H.X(Ta), 0.0, H.Keel(Ta) - 8.0), B(H.X(Tb), 0.0, H.Keel(Tb) - 8.0);
			Kit::Box(M, FTransform(FRotationMatrix::MakeFromXZ(B - A, FVector::UpVector).ToQuat(), (A + B) * 0.5) * Xf, FVector((B - A).Size() * 0.5 + 1.0, 9.0, 9.0), W.Rib);
		}
		Kit::CollideBox(M, FTransform(FVector(H.X(Tk), 0.0, H.Keel(Tk) + 10.0)) * Xf, FVector((T1 - T0) * H.L * 0.5, H.bBoat ? 8.0 : 30.0, 22.0));
	}

	/** The deck (or a gun deck) at Z(T), its planks fore and aft, many missing; collision under the stretches that are mostly whole. */
	void Decking(FProcModel& M, const FHull& H, const FTransform& Xf, double T0, double T1, TFunctionRef<double(double)> Zd, double Missing, const FWorn& W, uint32 Seed)
	{
		const double Seg = 150.0, Plank = 28.0;
		const int32 Ns = FMath::Max(1, FMath::RoundToInt32((T1 - T0) * H.L / Seg));
		for (int32 i = 0; i < Ns; ++i)
		{
			const double Ta = FMath::Lerp(T0, T1, double(i) / Ns), Tb = FMath::Lerp(T0, T1, double(i + 1) / Ns), Tm = (Ta + Tb) * 0.5;
			const double Z = Zd(Tm);
			const double Half = FMath::Min(H.HalfAtZ(Ta, Z), H.HalfAtZ(Tb, Z)) - 10.0;
			if (Half < Plank)
			{
				continue;
			}
			const int32 Np = FMath::FloorToInt32(2.0 * Half / Plank);
			int32 Kept = 0;
			for (int32 p = 0; p < Np; ++p)
			{
				// (Each plank three stretches long, the butts staggered from one plank to the next.)
				if (Hash01(Seed, (i + (p * 2) % 3) / 3, p, 1.0) < Missing)
				{
					continue;
				}
				++Kept;
				const double Y = -Half + (p + 0.5) * Plank;
				// (Some lie askew, sprung at one end.)
				const double Tilt = Hash01(Seed, i, p, 2.0) < 0.15 ? 9.0 : 0.0;
				Kit::Box(M, FTransform(FRotator(Tilt, 0.0, 0.0), FVector((H.X(Ta) + H.X(Tb)) * 0.5, Y, Z - 3.0)) * Xf, FVector((H.X(Tb) - H.X(Ta)) * 0.5 - 2.0, Plank * 0.5 - 1.5, 3.5), W.Deck);
			}
			if (Kept > Np * 2 / 3)
			{
				Kit::CollideBox(M, FTransform(FVector((H.X(Ta) + H.X(Tb)) * 0.5, 0.0, Z - 4.0)) * Xf, FVector((H.X(Tb) - H.X(Ta)) * 0.5, Half, 5.0));
			}
		}
	}

	/** Where she comes to rest: turned by Rot, moved by At (X, Y), let down until her lowest point is Bury below the floor. */
	FTransform Settle(const FHull& H, const FRotator& Rot, const FVector2D& At, double T0, double T1, double Bury, double TopCut = 1e9)
	{
		const FQuat Q(Rot);
		double MinZ = 1e9;
		for (int32 i = 0; i <= 20; ++i)
		{
			const double T = FMath::Lerp(T0, T1, i / 20.0);
			const double Zt = FMath::Min(H.Top(T), TopCut);
			for (int32 j = 0; j <= 8; ++j)
			{
				const double Z = FMath::Lerp(H.Keel(T), Zt, j / 8.0);
				for (const double Side : { -1.0, 1.0 })
				{
					MinZ = FMath::Min(MinZ, Q.RotateVector(H.At(T, Z, Side)).Z);
				}
			}
		}
		return FTransform(Q, FVector(At.X, At.Y, -MinZ - Bury));
	}

	/** Barrels, guns and chests spilled about in Area (cm, in the wreck's frame), each lying where it fell. */
	void Spill(TArray<FLoose>& Out, const FBox2D& Area, int32 Barrels, int32 Guns, int32 Chests, int32 OpenChests, double GunLength, uint32 Seed)
	{
		FProcRandom Rng(Seed);
		auto Add = [&](ELoose What) -> FLoose&
		{
			FLoose& L = Out.AddDefaulted_GetRef();
			L.What = What;
			L.A = FVector2D(FMath::Lerp(Area.Min.X, Area.Max.X, double(Rng.Unit())), FMath::Lerp(Area.Min.Y, Area.Max.Y, double(Rng.Unit())));
			return L;
		};
		for (int32 k = 0; k < Barrels; ++k)
		{
			const double Hgt = Rng.Range(80.f, 110.f);
			const bool bStanding = Rng.Unit() < 0.25f;
			FLoose& L = Add(ELoose::Barrel);
			L.Rot = bStanding ? FRotator(86.0, Rng.Range(0.f, 360.f), 0.0) : FRotator(Rng.Range(-8.f, 8.f), Rng.Range(0.f, 360.f), 0.f);
			L.Size = Hgt / BarrelCm;
			L.Lift = bStanding ? Hgt * 0.5 - 14.0 : Hgt * 0.36 - 12.0;
		}
		for (int32 k = 0; k < Guns; ++k)
		{
			FLoose& L = Add(ELoose::Gun);
			L.Rot = FRotator(Rng.Range(-5.f, 5.f), Rng.Range(0.f, 360.f), Rng.Range(-20.f, 20.f));
			L.Size = GunLength / GunCm;
			L.Lift = GunLength * -0.045;
		}
		for (int32 k = 0; k < Chests + OpenChests; ++k)
		{
			const double Size = Rng.Range(70.f, 95.f);
			FLoose& L = Add(k >= Chests ? ELoose::ChestOpen : ELoose::Chest);
			L.Rot = FRotator(Rng.Range(-8.f, 8.f), Rng.Range(0.f, 360.f), Rng.Range(-6.f, 6.f));
			L.Size = Size / ChestCm;
			L.Lift = -12.0;
		}
	}
	/** The broken-off length of a mast, lying from A to B. */
	void Fallen(TArray<FLoose>& Out, const FVector2D& A, const FVector2D& B, double R)
	{
		FLoose& L = Out.AddDefaulted_GetRef();
		L.What = ELoose::Mast;
		L.A = A;
		L.B = B;
		L.Size = R / MastR;
		L.Lift = R * 0.4;
	}

	/** A mast broken off: its stump up from the deck (the rest of it lies on the floor: Fallen). */
	void BrokenMast(FProcModel& M, const FHull& H, const FTransform& Xf, double T, double Stump, double R, const FWorn& W)
	{
		const FVector Foot = Xf.TransformPosition(FVector(H.X(T), 0.0, H.DeckZ(T) - 30.0));
		const FVector Top = Xf.TransformPosition(FVector(H.X(T), 0.0, H.DeckZ(T) + Stump));
		Kit::Spar(M, Foot, Top, R, R * 0.92, 10, W.Rib, true);
		// (Splintered at the break.)
		for (int32 k = 0; k < 4; ++k)
		{
			const double A = k * HALF_PI + 0.4;
			const FVector Off = Xf.TransformVector(FVector(FMath::Cos(A), FMath::Sin(A), 0.0) * R * 0.5);
			Kit::Spar(M, Top + Off, Top + Off * 1.2 + Xf.TransformVector(FVector(0.0, 0.0, R * (1.2 + 0.6 * (k % 2)))), R * 0.3, R * 0.05, 4, W.Rib);
		}
	}

	/** Her transom across the stern (the cut-away planking leaves it open otherwise), with dark windows and a gilt rail. */
	void Stern(FProcModel& M, const FHull& H, const FTransform& Xf, double Zlo, const FWorn& W, int32 Windows)
	{
		const double Zhi = H.Top(0.0);
		constexpr int32 N = 8;
		for (int32 j = 0; j < N; ++j)
		{
			const double Za = FMath::Lerp(Zlo, Zhi, double(j) / N), Zb = FMath::Lerp(Zlo, Zhi, double(j + 1) / N);
			const double Half = FMath::Min(H.HalfAtZ(0.0, Za), H.HalfAtZ(0.0, Zb));
			if (Half < 10.0)
			{
				continue;
			}
			Kit::Box(M, FTransform(FVector(H.X(0.0) + 4.0, 0.0, (Za + Zb) * 0.5)) * Xf, FVector(5.0, Half, (Zb - Za) * 0.5), j > N / 2 ? W.Paint : W.Out);
		}
		Kit::CollideBox(M, FTransform(FVector(H.X(0.0) + 6.0, 0.0, (Zlo + Zhi) * 0.5)) * Xf, FVector(8.0, H.HalfAtZ(0.0, (Zlo + Zhi) * 0.5), (Zhi - Zlo) * 0.5));
		const double Zw = Zhi - 140.0;
		const double Half = H.HalfAtZ(0.0, Zw) * 0.75;
		for (int32 i = 0; i < Windows; ++i)
		{
			const double Y = FMath::Lerp(-Half, Half, (i + 0.5) / Windows);
			Kit::Box(M, FTransform(FVector(H.X(0.0) - 2.0, Y, Zw)) * Xf, FVector(2.0, 26.0, 34.0), W.Glass);
			Kit::Box(M, FTransform(FVector(H.X(0.0) - 1.0, Y, Zw)) * Xf, FVector(2.5, 30.0, 38.0), W.Gilt);
		}
		Kit::Box(M, FTransform(FVector(H.X(0.0) - 3.0, 0.0, Zhi + 8.0)) * Xf, FVector(6.0, H.HalfAtZ(0.0, Zhi), 10.0), W.Gilt);
	}

	FProcModel BuildSloopOnSide(const FWorn& W)
	{
		FProcModel M;
		const FHull H(EOceanShipType::Sloop);
		FDamage Dm;
		Dm.Seed = 101;
		Dm.Holes = { { 0.33, -100.0, 0.07, 75.0, -1.0 }, { 0.6, 40.0, 0.05, 55.0, -1.0 }, { 0.5, -60.0, 0.06, 60.0, 1.0 } };
		// On her beam ends, starboard side down in the sand.
		const FTransform Xf = Settle(H, FRotator(2.0, 0.0, 76.0), FVector2D::ZeroVector, 0.0, 1.0, 60.0);
		Shell(M, H, Xf, 0.0, 1.0, Dm, W);
		Decking(M, H, Xf, 0.06, 0.94, [&H](double T) { return H.DeckZ(T); }, 0.3, W, 5u);
		BrokenMast(M, H, Xf, 0.6, 320.0, 16.0, W);
		return M;
	}

	FProcModel BuildBrigantineBroken(const FWorn& W)
	{
		FProcModel M;
		const FHull H(EOceanShipType::Brigantine);
		// The bow half, heeled a little, and the stern half lying apart, turned and over the other way.
		FDamage Bow;
		Bow.Seed = 202;
		Bow.BreakAft = 0.5;
		Bow.Holes = { { 0.78, -80.0, 0.05, 70.0, 1.0 } };
		const FTransform BowXf = Settle(H, FRotator(-3.0, 0.0, 18.0), FVector2D(500.0, 0.0), 0.5, 1.0, 70.0);
		Shell(M, H, BowXf, 0.47, 1.0, Bow, W);
		Decking(M, H, BowXf, 0.53, 0.95, [&H](double T) { return H.DeckZ(T); }, 0.35, W, 6u);
		FDamage Aft;
		Aft.Seed = 203;
		Aft.BreakFore = 0.46;
		Aft.Holes = { { 0.2, -40.0, 0.05, 60.0, -1.0 } };
		const FTransform AftXf = Settle(H, FRotator(4.0, 28.0, -14.0), FVector2D(-900.0, 500.0), 0.0, 0.46, 60.0);
		Shell(M, H, AftXf, 0.0, 0.49, Aft, W);
		Decking(M, H, AftXf, 0.04, 0.44, [&H](double T) { return H.DeckZ(T); }, 0.35, W, 7u);
		Stern(M, H, AftXf, H.MaxBeamZ - 60.0, W, 3);
		// The foremast's stump on the bow.
		BrokenMast(M, H, BowXf, 0.7, 420.0, 20.0, W);
		return M;
	}

	FProcModel BuildFrigateHulk(const FWorn& W)
	{
		FProcModel M;
		const FHull H(EOceanShipType::Frigate);
		FDamage Dm;
		Dm.Seed = 303;
		// Her upper works and spar deck gone down to the gun deck's ports; holes stove in her sides.
		const double GunFloor = H.TopMain(0.5) - H.Bulwark - 190.0;
		Dm.TopCut = GunFloor + 130.0;
		Dm.Holes = { { 0.3, 20.0, 0.04, 90.0, 1.0 }, { 0.62, -120.0, 0.05, 90.0, -1.0 }, { 0.82, 60.0, 0.03, 70.0, 1.0 } };
		const FTransform Xf = Settle(H, FRotator(-2.0, 0.0, 7.0), FVector2D::ZeroVector, 0.0, 1.0, 150.0, Dm.TopCut);
		Shell(M, H, Xf, 0.0, 1.0, Dm, W);
		Decking(M, H, Xf, 0.06, 0.92, [&](double T) { return H.TopMain(T) - H.Bulwark - 190.0; }, 0.4, W, 8u);
		// Some of her guns still on their carriages on the gun deck, run out; more spilled round her.
		for (int32 k = 0; k < 6; ++k)
		{
			const double T = FMath::Lerp(0.2, 0.8, k / 5.0);
			const double Side = (k % 2) ? 1.0 : -1.0;
			const double Zf = H.TopMain(T) - H.Bulwark - 190.0;
			const FVector P(H.X(T), Side * (H.HalfAtZ(T, Zf + 70.0) - 120.0), Zf);
			Kit::Cannon(M, FTransform(FRotator(0.0, Side * 90.0, 0.0), P) * Xf, 230.0, W.Iron, true);
		}
		BrokenMast(M, H, Xf, 0.5, 260.0, 32.0, W);
		BrokenMast(M, H, Xf, 0.76, 180.0, 28.0, W);
		return M;
	}

	FProcModel BuildGalleonStern(const FWorn& W)
	{
		FProcModel M;
		const FHull H(EOceanShipType::Galleon);
		FDamage Dm;
		Dm.Seed = 404;
		Dm.BreakFore = 0.42;
		Dm.Holes = { { 0.22, 120.0, 0.04, 80.0, 1.0 }, { 0.3, -200.0, 0.05, 100.0, -1.0 } };
		const FTransform Xf = Settle(H, FRotator(6.0, 0.0, 26.0), FVector2D::ZeroVector, 0.0, 0.42, 160.0);
		Shell(M, H, Xf, 0.0, 0.45, Dm, W);
		Decking(M, H, Xf, 0.03, 0.4, [&H](double T) { return H.DeckZ(T); }, 0.3, W, 9u);
		Decking(M, H, Xf, 0.05, 0.4, [&H](double T) { return H.TopMain(T) - H.Bulwark - 190.0; }, 0.45, W, 10u);
		Stern(M, H, Xf, H.MaxBeamZ - 60.0, W, 5);
		BrokenMast(M, H, Xf, 0.22, 300.0, 24.0, W);
		return M;
	}

	FProcModel BuildSchoonerRibs(const FWorn& W)
	{
		FProcModel M;
		const FHull H(EOceanShipType::Schooner);
		FDamage Dm;
		Dm.Seed = 505;
		Dm.KeepBelow = H.Keel(0.5) + 70.0;
		Dm.Sprung = 0.25;
		const FTransform Xf = Settle(H, FRotator(-1.0, 0.0, 9.0), FVector2D::ZeroVector, 0.0, 1.0, 100.0);
		// Her keel, the bare ribs sticking up out of the sand, a few planks by the keel, the stem post.
		Shell(M, H, Xf, 0.03, 0.97, Dm, W);
		Kit::Spar(M, Xf.TransformPosition(FVector(H.X(0.97), 0.0, H.Keel(0.97))), Xf.TransformPosition(FVector(H.X(1.0) + 30.0, 0.0, H.Top(1.0))), 12.0, 9.0, 8, W.Rib, true);
		Kit::Spar(M, Xf.TransformPosition(FVector(H.X(0.0), 0.0, H.Keel(0.0))), Xf.TransformPosition(FVector(H.X(0.0) - 20.0, 0.0, H.Top(0.0) * 0.6)), 12.0, 9.0, 8, W.Rib, true);
		return M;
	}

	FProcModel BuildSchoonerDeep(const FWorn& W)
	{
		FProcModel M;
		const FHull H(EOceanShipType::Schooner);
		FDamage Dm;
		Dm.Seed = 606;
		Dm.Holes = { { 0.42, -60.0, 0.06, 90.0, 1.0 }, { 0.7, 0.0, 0.03, 45.0, -1.0 } };
		const FTransform Xf = Settle(H, FRotator(1.5, 0.0, -11.0), FVector2D::ZeroVector, 0.0, 1.0, 80.0);
		Shell(M, H, Xf, 0.0, 1.0, Dm, W);
		Decking(M, H, Xf, 0.05, 0.95, [&H](double T) { return H.DeckZ(T); }, 0.18, W, 11u);
		Stern(M, H, Xf, H.MaxBeamZ - 40.0, W, 2);
		BrokenMast(M, H, Xf, 0.68, 520.0, 18.0, W);
		BrokenMast(M, H, Xf, 0.38, 900.0, 19.0, W);
		return M;
	}

	FProcModel BuildLongboatCapsized(const FWorn& W)
	{
		FProcModel M;
		const FHull H(EOceanShipType::Longboat);
		FDamage Dm;
		Dm.Seed = 707;
		Dm.Holes = { { 0.55, -10.0, 0.06, 18.0, 1.0 } };
		Dm.Sprung = 0.03;
		// Bottom up, resting on her gunwales.
		const FTransform Xf = Settle(H, FRotator(3.0, 0.0, 180.0), FVector2D::ZeroVector, 0.0, 1.0, 15.0);
		Shell(M, H, Xf, 0.0, 1.0, Dm, W);
		for (int32 k = 0; k < 4; ++k)
		{
			const double T = FMath::Lerp(0.25, 0.75, k / 3.0);
			const double Zt = H.Top(T) - 25.0;
			Kit::Box(M, FTransform(FVector(H.X(T), 0.0, Zt)) * Xf, FVector(10.0, H.HalfAtZ(T, Zt) - 3.0, 2.0), W.Deck);
		}
		return M;
	}

	FProcModel BuildRowboatBeached(const FWorn& W)
	{
		FProcModel M;
		const FHull H(EOceanShipType::Rowboat);
		FDamage Dm;
		Dm.Seed = 808;
		Dm.Holes = { { 0.3, -5.0, 0.07, 14.0, -1.0 } };
		const FTransform Xf = Settle(H, FRotator(9.0, 0.0, 16.0), FVector2D::ZeroVector, 0.0, 1.0, 22.0);
		Shell(M, H, Xf, 0.0, 1.0, Dm, W);
		for (const double T : { 0.35, 0.62 })
		{
			const double Zt = H.Top(T) - 18.0;
			Kit::Box(M, FTransform(FVector(H.X(T), 0.0, Zt)) * Xf, FVector(9.0, H.HalfAtZ(T, Zt) - 2.0, 1.8), W.Deck);
		}
		// An oar left lying by her.
		Kit::Spar(M, FVector(-200.0, 140.0, 4.0), FVector(120.0, 190.0, 3.0), 2.4, 2.0, 5, W.Rib);
		Kit::Box(M, FTransform(FRotator(0.0, 9.0, 0.0), FVector(90.0, 186.0, 3.0)), FVector(30.0, 6.5, 1.0), W.Rib);
		return M;
	}
}

FProcModel Build(EKind Kind)
{
	FWorn W;
	if (Kind == EKind::SloopOnSide || Kind == EKind::SchoonerRibs || Kind == EKind::LongboatCapsized || Kind == EKind::RowboatBeached)
	{
		// (Those cast up on beaches: bleached silver-grey by sun and salt.)
		W.Out = Kit::Col(150, 141, 126, ESurf::Planks);
		W.In = Kit::Col(116, 105, 90, ESurf::Planks);
		W.Rib = Kit::Col(122, 111, 96, ESurf::Timber);
		W.Deck = Kit::Col(164, 155, 140, ESurf::Planks);
	}
	switch (Kind)
	{
	case EKind::SloopOnSide: return BuildSloopOnSide(W);
	case EKind::BrigantineBroken: return BuildBrigantineBroken(W);
	case EKind::FrigateHulk: return BuildFrigateHulk(W);
	case EKind::GalleonStern: return BuildGalleonStern(W);
	case EKind::SchoonerRibs: return BuildSchoonerRibs(W);
	case EKind::SchoonerDeep: return BuildSchoonerDeep(W);
	case EKind::LongboatCapsized: return BuildLongboatCapsized(W);
	default: return BuildRowboatBeached(W);
	}
}

const TCHAR* LooseName(ELoose What)
{
	static const TCHAR* Names[] = { TEXT("Barrel"), TEXT("Gun"), TEXT("Chest"), TEXT("ChestOpen"), TEXT("Mast") };
	static_assert(UE_ARRAY_COUNT(Names) == int32(ELoose::Count), "a name for each loose thing");
	return Names[FMath::Clamp(int32(What), 0, int32(ELoose::Count) - 1)];
}
FString LooseMeshName(ELoose What) { return FString(TEXT("SM_OW_Wreck_")) + LooseName(What); }
FString LooseMeshPath(ELoose What) { const FString N = LooseMeshName(What); return FString(MeshDir) / N + TEXT(".") + N; }

FProcModel BuildLoose(ELoose What)
{
	FProcModel M;
	const FWorn W;
	switch (What)
	{
	case ELoose::Barrel: // (on its side, its middle at the origin)
		Kit::Barrel(M, FTransform::Identity, BarrelCm, W.Cask);
		Kit::CollideBox(M, FTransform::Identity, FVector(BarrelCm * 0.48, BarrelCm * 0.3, BarrelCm * 0.3));
		break;
	case ELoose::Gun:
		Kit::Cannon(M, FTransform::Identity, GunCm, W.Iron, false);
		break;
	case ELoose::Chest:
	case ELoose::ChestOpen:
		Kit::Chest(M, FTransform::Identity, ChestCm, W.Chest, What == ELoose::ChestOpen);
		Kit::CollideBox(M, FTransform(FVector(0.0, 0.0, ChestCm * 0.28)), FVector(ChestCm * 0.5, ChestCm * 0.3, ChestCm * 0.26));
		break;
	default: // (from the origin along X)
		Kit::Spar(M, FVector::ZeroVector, FVector(MastCm, 0.0, 0.0), MastR * 0.9, MastR * 0.6, 10, W.Rib, true);
		M.Capsules.Add({ FVector(MastCm * 0.5, 0.0, 0.0), FRotationMatrix::MakeFromZ(FVector::ForwardVector).Rotator(), float(MastR * 0.8), float(MastCm - 2.0 * MastR) });
		break;
	}
	return M;
}

const TArray<FLoose>& LooseOf(EKind Kind)
{
	static TArray<FLoose> All[int32(EKind::Count)];
	static bool bMade = false;
	if (!bMade)
	{
		bMade = true;
		auto Of = [](EKind K) -> TArray<FLoose>& { return All[int32(K)]; };
		auto Box = [](double X0, double Y0, double X1, double Y1) { return FBox2D(FVector2D(X0, Y0), FVector2D(X1, Y1)); };
		// (The sloop's mast lies away from her deck, which faces that side.)
		Fallen(Of(EKind::SloopOnSide), FVector2D(150.0, 480.0), FVector2D(1500.0, 1050.0), 16.0);
		Spill(Of(EKind::SloopOnSide), Box(-900.0, -1400.0, 900.0, -500.0), 5, 2, 1, 0, 150.0, 17u);
		// (The brigantine's mainmast fallen across the sand between her halves.)
		Fallen(Of(EKind::BrigantineBroken), FVector2D(-300.0, -900.0), FVector2D(1500.0, -1700.0), 20.0);
		Spill(Of(EKind::BrigantineBroken), Box(-600.0, -500.0, 700.0, 900.0), 9, 3, 2, 0, 170.0, 29u);
		Fallen(Of(EKind::FrigateHulk), FVector2D(-600.0, 1300.0), FVector2D(2600.0, 1900.0), 32.0);
		Spill(Of(EKind::FrigateHulk), Box(-2000.0, -1600.0, 2000.0, -900.0), 6, 6, 1, 0, 230.0, 31u);
		// (The galleon's treasure: chests burst open on the sand; and her guns.)
		Spill(Of(EKind::GalleonStern), Box(800.0, -1200.0, 2400.0, 900.0), 6, 4, 2, 4, 240.0, 41u);
		Spill(Of(EKind::SchoonerRibs), Box(-1000.0, 400.0, 800.0, 900.0), 3, 0, 0, 0, 150.0, 51u);
		Fallen(Of(EKind::SchoonerDeep), FVector2D(-200.0, -800.0), FVector2D(1100.0, -1600.0), 19.0);
		Spill(Of(EKind::SchoonerDeep), Box(-700.0, 500.0, 700.0, 1100.0), 4, 1, 1, 0, 150.0, 61u);
		Spill(Of(EKind::LongboatCapsized), Box(-300.0, 200.0, 300.0, 400.0), 1, 0, 0, 0, 120.0, 71u);
	}
	return All[FMath::Clamp(int32(Kind), 0, int32(EKind::Count) - 1)];
}

FTransform PlaceLoose(const FProcWorldGenerator& Gen, const FSite& Site, const FLoose& L)
{
	// On the ground where it lies, however uneven that is round the wreck.
	const FQuat Turn(FRotator(0.0, Site.Rotation.Yaw, 0.0));
	auto Ground = [&](const FVector2D& P)
	{
		FVector At = Site.Location + Turn.RotateVector(FVector(P, 0.0) * Site.Scale);
		At.Z = Gen.GetHeight(At.X, At.Y);
		return At;
	};
	const FVector A = Ground(L.A);
	if (L.What == ELoose::Mast)
	{
		const FVector B = Ground(L.B);
		return FTransform(FRotationMatrix::MakeFromXZ(B - A, FVector::UpVector).ToQuat(), A + FVector(0.0, 0.0, L.Lift), FVector((B - A).Size() / MastCm, L.Size, L.Size));
	}
	const FVector N = Gen.GetNormal(A.X, A.Y, 100.0);
	return FTransform(FQuat::FindBetweenNormals(FVector::UpVector, N) * Turn * FQuat(L.Rot), A + N * L.Lift, FVector(L.Size));
}

// ----------------------------------------------------------------------------------------------------
// Where they lie
// ----------------------------------------------------------------------------------------------------

bool GetSiteInCell(const FProcWorldGenerator& Gen, const FIntPoint& Cell, FSite& Out)
{
	const double Cs = CellSizeCm();
	FProcRandom Rng(FProcNoise::Hash(uint32(Gen.GetSettings().Seed), uint32(Cell.X), uint32(Cell.Y), 0x77EC4u));
	FVector2D Min, Max;
	const bool bBounded = Gen.GetWorldBoundsCm(Min, Max);
	// A few tries in the square for a place a ship could have come to grief (or drifted ashore).
	for (int32 Try = 0; Try < 4; ++Try)
	{
		const double X = (Cell.X + 0.1 + 0.8 * Rng.Unit()) * Cs, Y = (Cell.Y + 0.1 + 0.8 * Rng.Unit()) * Cs;
		const float Roll = Rng.Unit();
		const float Pick = Rng.Unit();
		if (bBounded && (X < Min.X * 0.97 || Y < Min.Y * 0.97 || X > Max.X * 0.97 || Y > Max.Y * 0.97))
		{
			continue;
		}
		const double H = Gen.GetHeight(X, Y);
		EPlace Place;
		double Chance;
		if (H > -150.0 && H < 120.0)
		{
			Place = EPlace::Beach;
			Chance = 0.3;
		}
		else if (H <= -150.0 && H > -1000.0)
		{
			Place = EPlace::Reef;
			Chance = 0.55;
		}
		else if (H <= -1000.0 && H > -6000.0)
		{
			Place = EPlace::Floor;
			Chance = 0.4;
		}
		else if (H <= -6000.0 && H > -22000.0)
		{
			Place = EPlace::Deep;
			Chance = 0.12;
		}
		else
		{
			continue;
		}
		if (Roll > Chance)
		{
			return false;
		}
		const FVector N = Gen.GetNormal(X, Y, 800.0);
		if (N.Z < (Place == EPlace::Floor || Place == EPlace::Deep ? 0.9 : 0.82))
		{
			continue;
		}
		// The reefs and rocks: off a coast, land within 400 m.
		if (Place == EPlace::Reef)
		{
			bool bLand = false;
			for (int32 d = 0; d < 8 && !bLand; ++d)
			{
				const FVector Dir = FRotator(0.0, d * 45.0, 0.0).Vector();
				for (const double R : { 10000.0, 25000.0, 40000.0 })
				{
					bLand = bLand || Gen.GetHeight(X + Dir.X * R, Y + Dir.Y * R) > 0.0;
				}
			}
			if (!bLand)
			{
				continue;
			}
		}
		// Not in a cave's rocks.
		TArray<FProcCaveSite> Caves;
		Gen.GetCaveSites(FVector2D(X - 1.0, Y - 1.0), FVector2D(X + 1.0, Y + 1.0), Caves);
		bool bCave = false;
		for (const FProcCaveSite& C : Caves)
		{
			bCave = bCave || FVector::Dist2D(C.Location, FVector(X, Y, 0.0)) < 12000.0;
		}
		if (bCave)
		{
			continue;
		}
		static const EKind Beach[] = { EKind::SchoonerRibs, EKind::RowboatBeached, EKind::SloopOnSide, EKind::LongboatCapsized };
		static const EKind Reef[] = { EKind::SloopOnSide, EKind::BrigantineBroken, EKind::LongboatCapsized, EKind::FrigateHulk, EKind::SchoonerDeep };
		static const EKind Floor[] = { EKind::FrigateHulk, EKind::GalleonStern, EKind::SchoonerDeep, EKind::BrigantineBroken, EKind::SloopOnSide };
		static const EKind Deep[] = { EKind::GalleonStern, EKind::SchoonerDeep, EKind::FrigateHulk };
		switch (Place)
		{
		case EPlace::Beach: Out.Kind = Beach[FMath::Min(int32(Pick * UE_ARRAY_COUNT(Beach)), int32(UE_ARRAY_COUNT(Beach)) - 1)]; break;
		case EPlace::Reef: Out.Kind = Reef[FMath::Min(int32(Pick * UE_ARRAY_COUNT(Reef)), int32(UE_ARRAY_COUNT(Reef)) - 1)]; break;
		case EPlace::Floor: Out.Kind = Floor[FMath::Min(int32(Pick * UE_ARRAY_COUNT(Floor)), int32(UE_ARRAY_COUNT(Floor)) - 1)]; break;
		default: Out.Kind = Deep[FMath::Min(int32(Pick * UE_ARRAY_COUNT(Deep)), int32(UE_ARRAY_COUNT(Deep)) - 1)]; break;
		}
		const double Yaw = Rng.Range(0.f, 360.f);
		Out.Cell = Cell;
		Out.Place = Place;
		Out.Location = FVector(X, Y, H);
		// Lying along the ground under her.
		Out.Rotation = FRotationMatrix::MakeFromZX(N, FRotator(0.0, Yaw, 0.0).Vector()).Rotator();
		Out.Scale = Rng.Range(0.92f, 1.08f);
		return true;
	}
	return false;
}

void GetSites(const FProcWorldGenerator& Gen, const FVector2D& Min, const FVector2D& Max, TArray<FSite>& Out)
{
	const double Cs = CellSizeCm();
	for (int32 Y = FMath::FloorToInt32(Min.Y / Cs); Y <= FMath::FloorToInt32(Max.Y / Cs); ++Y)
	{
		for (int32 X = FMath::FloorToInt32(Min.X / Cs); X <= FMath::FloorToInt32(Max.X / Cs); ++X)
		{
			FSite Site;
			if (GetSiteInCell(Gen, FIntPoint(X, Y), Site))
			{
				Out.Add(Site);
			}
		}
	}
}
}

// ----------------------------------------------------------------------------------------------------
// Putting them out round the player
// ----------------------------------------------------------------------------------------------------

bool AProceduralOceanWorld::UpdateShipwrecks(const FVector& View)
{
	using namespace OceanWrecks;
	constexpr int32 NumMeshes = int32(EKind::Count) + int32(ELoose::Count);
	if (!bShipwrecksLooked)
	{
		bShipwrecksLooked = true;
		ShipwreckMeshes.Reset();
		// (The wrecks, then the loose things.)
		for (int32 k = 0; k < NumMeshes; ++k)
		{
			const FString Path = k < int32(EKind::Count) ? MeshPath(EKind(k)) : LooseMeshPath(ELoose(k - int32(EKind::Count)));
			UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (!Mesh)
			{
				UE_LOG(LogTemp, Warning, TEXT("OceanWrecks: %s is missing (run the asset step -Ships): the old wrecks are put out instead"), *Path);
				ShipwreckMeshes.Reset();
				break;
			}
			ShipwreckMeshes.Add(Mesh);
		}
	}
	if (ShipwreckMeshes.Num() != NumMeshes || !Generator.IsValid())
	{
		return false;
	}
	if (FVector::Dist2D(View, LastShipwreckView) < 3000.0)
	{
		return true;
	}
	LastShipwreckView = View;
	const double Range = FMath::Min(WreckViewDistanceM * 100.0, RenderDistanceCm());
	TArray<FSite> Sites;
	GetSites(*Generator, FVector2D(View.X - Range, View.Y - Range), FVector2D(View.X + Range, View.Y + Range), Sites);
	TSet<FIntPoint> Wanted;
	for (const FSite& Site : Sites)
	{
		if (FVector::Dist2D(Site.Location, View) > Range)
		{
			continue;
		}
		Wanted.Add(Site.Cell);
		if (const TWeakObjectPtr<UStaticMeshComponent>* Have = ShipwreckParts.Find(Site.Cell); Have && Have->IsValid())
		{
			continue;
		}
		auto PutOut = [this](UStaticMesh* Mesh, const FTransform& At, USceneComponent* Parent)
		{
			UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
			C->SetStaticMesh(Mesh);
			C->SetMobility(EComponentMobility::Movable);
			C->SetUsingAbsoluteLocation(true);
			C->SetUsingAbsoluteRotation(true);
			C->SetUsingAbsoluteScale(true);
			C->SetCanEverAffectNavigation(false);
			C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			if (IsEditorPreview())
			{
				C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			}
			C->SetupAttachment(Parent);
			C->SetWorldTransform(At);
			C->RegisterComponent();
			WreckComponents.Add(C);
			return C;
		};
		UStaticMeshComponent* Hull = PutOut(ShipwreckMeshes[int32(Site.Kind)], FTransform(Site.Rotation, Site.Location, FVector(Site.Scale)), GetRootComponent());
		ShipwreckParts.Add(Site.Cell, Hull);
		// (Her loose things hang on her, to go when she goes.)
		for (const FLoose& L : LooseOf(Site.Kind))
		{
			PutOut(ShipwreckMeshes[int32(EKind::Count) + int32(L.What)], PlaceLoose(*Generator, Site, L), Hull);
		}
	}
	for (auto It = ShipwreckParts.CreateIterator(); It; ++It)
	{
		if (Wanted.Contains(It->Key))
		{
			continue;
		}
		UStaticMeshComponent* C = It->Value.Get();
		if (!C || FVector::Dist2D(C->GetComponentLocation(), View) > Range * 1.15)
		{
			if (C)
			{
				const TArray<TObjectPtr<USceneComponent>> Loose = C->GetAttachChildren();
				for (USceneComponent* Part : Loose)
				{
					if (Part)
					{
						WreckComponents.Remove(Part);
						Part->DestroyComponent();
					}
				}
				WreckComponents.Remove(C);
				C->DestroyComponent();
			}
			It.RemoveCurrent();
		}
	}
	return true;
}
