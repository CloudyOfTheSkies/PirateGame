// The settlements' buildings (see OceanBuildingKit.h): the house builder (cottages, houses, townhouses, taverns,
// warehouses, the barracks), the churches, the windmills, the catalogue of every mesh and the far stand-ins.

#include "OceanBuildingKit.h"
#include "OceanBuildingGeo.h"
#include "ProcWorldNoise.h"

namespace OceanBuildings
{
using namespace Geo;

namespace
{
// ---------------------------------------------------------------------------------------------------------
// Colours
// ---------------------------------------------------------------------------------------------------------

FColor ThatchCol() { return Surf(172, 144, 88, ESurf::Thatch); }
FColor PalmThatch() { return Surf(150, 130, 76, ESurf::Thatch); }
FColor ThatchUnder() { return Surf(120, 98, 62, ESurf::Thatch); }
FColor ClayTiles(int32 V) { return V == 0 ? Surf(178, 92, 58, ESurf::Tiles) : (V == 1 ? Surf(162, 82, 52, ESurf::Tiles) : Surf(190, 112, 72, ESurf::Tiles)); }
FColor SlateCol() { return Surf(78, 82, 90, ESurf::Shingles); }
FColor WoodShingles() { return Surf(92, 72, 54, ESurf::Shingles); }
FColor TurfCol() { return Surf(86, 104, 52, ESurf::Turf); }
FColor Rafters() { return Surf(100, 74, 50, ESurf::Planks); }
FColor PlasterIn() { return Surf(228, 222, 206, ESurf::Plaster); }
FColor Whitewash() { return Surf(238, 236, 228, ESurf::Plaster); }
FColor Oak() { return Surf(64, 45, 31, ESurf::Timber); }
FColor Floorboards() { return Surf(126, 90, 56, ESurf::Planks); }
FColor Flags() { return Surf(146, 142, 134, ESurf::Ashlar); }
FColor TarBoards() { return Surf(64, 48, 36, ESurf::Planks); }
FColor RawBoards() { return Surf(150, 112, 72, ESurf::Planks); }
FColor WhiteBoards() { return Surf(232, 232, 226, ESurf::Planks); }
FColor RedBrick() { return Surf(150, 80, 60, ESurf::Ashlar); }
FColor Ashlar() { return Surf(170, 162, 148, ESurf::Ashlar); }
FColor GreyAshlar() { return Surf(150, 148, 142, ESurf::Ashlar); }
/** Red cut stone is drawn as brick (warm, pale stone is not red). */
bool IsBrick(const FColor& C) { return ESurf(C.A / 16) == ESurf::Ashlar && C.R > C.B + 55; }

/** A colour for the far stand-ins (linear), from a face's vertex colour (a palette's first colour for paint). */
FLinearColor FarCol(const FColor& C)
{
	if (C.A == uint8(int32(ESurf::Paint) * 16 + 8))
	{
		static const FColor First[] = { FColor(232, 222, 196), FColor(232, 226, 210), FColor(128, 40, 30), FColor(52, 96, 62), FColor(170, 44, 40) };
		return FLinearColor::FromSRGBColor(First[FMath::Min<int32>(C.R, UE_ARRAY_COUNT(First) - 1)]);
	}
	return FLinearColor::FromSRGBColor(FColor(C.R, C.G, C.B, 255));
}

// ---------------------------------------------------------------------------------------------------------
// The house builder
// ---------------------------------------------------------------------------------------------------------

/** What a house-like building is: its size, walls, roof, doors and windows, and what is in it. */
struct FHouse
{
	EStyle Style = EStyle::Timber;
	double D = 600, W = 800;     // outside: depth (X) and width along the street (Y)
	int32 Storeys = 1;
	double GroundH = 280, UpperH = 270;
	double WallT = 30;
	int32 Roof = 0;              // 0 gable (ridge along Y, eaves to the street), 1 gable to the street (ridge along X), 2 hipped, 3 flat behind a parapet
	double Pitch = 45, Overhang = 45, Verge = 35, RoofT = 18;
	FColor RoofTop = ClayTiles(0), RoofUnder = Rafters(), RoofEdge = Rafters();
	int32 Look = 0;              // 0 plaster, 1 timber frame, 2 boards with log corners, 3 ashlar, 4 rubble
	FColor Wall = Whitewash(), WallIn = PlasterIn(), Beam = Oak(), Floor = Floorboards(), Plinth = RubbleCol(), Chimney = RubbleCol();
	bool bQuoins = false;
	bool bShutters = false, bGrilles = false;
	double DoorY = 0, DoorW = 130, DoorH = 230;
	FOpening::EType DoorType = FOpening::Door;
	double WinW = 90, WinH = 120, Sill = 90, WinSpacing = 240;
	bool bFrontWindows = true, bSideWindows = true, bBackWindows = true;
	double TallWinH = 0;         // churches: tall leaded windows on the side walls, this high
	int32 Hearth = -1;           // -1 none, 0 on the -Y wall, 1 on the +Y wall
	double HearthX = 0;
	EFurnish Furnish = EFurnish::None;
	bool bSteppedGable = false, bVeranda = false, bBalcony = false, bOculus = false, bLantern = true, bSign = false, bHoist = false;
	bool bTieBeams = true;
	uint32 Seed = 1;

	double WallTop() const { return GroundH + (Storeys - 1) * UpperH; }
	int32 RidgeAxis() const { return Roof == 0 ? 1 : (Roof == 1 ? 0 : (W >= D ? 1 : 0)); }
	double Span() const { return RidgeAxis() == 1 ? D : W; }
	double RidgeZ() const { return Roof == 3 ? WallTop() + 95.0 : WallTop() + Span() * 0.5 * FMath::Tan(FMath::DegreesToRadians(Pitch)); }
	double VerandaDepth() const { return bVeranda ? 240.0 : 0.0; }
};

/** One of a house's four walls: 0 the front (+X), 1 the back, 2 the -Y side, 3 the +Y side. */
struct FWallDef
{
	int32 Axis = 1;
	double Plane = 0, Sign = 1, A0 = 0, A1 = 0;
	TArray<FOpening> Ops;

	FVector P(double A, double N, double Z) const { return Axis == 1 ? FVector(N, A, Z) : FVector(A, N, Z); }
	/** On the wall's face, D out from it (negative: into the wall). */
	FVector At(double A, double D, double Z) const { return P(A, Plane + Sign * D, Z); }
	/** A frame on the face looking out of the wall. */
	FFrame Out(double A, double Z) const { return FFrame(At(A, 0.0, Z), Axis == 1 ? (Sign > 0 ? 0.0 : 180.0) : (Sign > 0 ? 90.0 : -90.0)); }
};

/** Whether its walls are of whole logs, notched over each other at the corners (otherwise a Look 2 house is boarded). */
bool IsLogs(const FHouse& H)
{
	return H.Look == 2 && H.Style == EStyle::Northern && ESurf(H.Wall.A / 16) != ESurf::Paint;
}

void WBox(FKit& K, const FWallDef& W, double a0, double a1, double d0, double d1, double z0, double z1, const FColor& Col)
{
	const FVector A = W.At(a0, d0, z0), B = W.At(a1, d1, z1);
	K.Box(FVector::Min(A, B), FVector::Max(A, B), Col);
}

TArray<double> Slots(double A0, double A1, double Spacing, double Margin)
{
	TArray<double> Out;
	const double Len = A1 - A0 - 2.0 * Margin;
	if (Len < 0.0)
	{
		if (A1 - A0 > 140.0)
		{
			Out.Add((A0 + A1) * 0.5);
		}
		return Out;
	}
	const int32 N = FMath::Max(1, int32(Len / Spacing) + 1);
	for (int32 i = 0; i < N; ++i)
	{
		Out.Add(N == 1 ? (A0 + A1) * 0.5 : A0 + Margin + Len * i / (N - 1));
	}
	return Out;
}

/** The frames, sills, glazing, shutters and door of an opening. */
void Dress(FKit& K, const FWallDef& W, const FOpening& O, const FHouse& H)
{
	const double T = H.WallT;
	const double F = 8.0;
	const bool bStone = H.Look == 3 || H.Look == 4;
	const FColor Frame = bStone ? Ashlar() : H.Beam;
	// (The frames stand proud of what the wall is clad in.)
	const double Pr = IsLogs(H) ? 7.0 : (H.Look == 2 ? 4.5 : 3.0);
	const double Wd = O.A1 - O.A0, Am = (O.A0 + O.A1) * 0.5;
	const FColor DoorCol = H.Style == EStyle::Timber ? As(DarkWood(), ESurf::Planks) : Painted(EPaint::Shutters, true);
	switch (O.Type)
	{
	case FOpening::Window:
	case FOpening::Glazed:
	{
		WBox(K, W, O.A0 - F, O.A0, -10, Pr, O.Z0 - 4, O.Z1 + F, Frame);
		WBox(K, W, O.A1, O.A1 + F, -10, Pr, O.Z0 - 4, O.Z1 + F, Frame);
		WBox(K, W, O.A0 - F, O.A1 + F, -10, Pr, O.Z1, O.Z1 + F, Frame);
		WBox(K, W, O.A0 - F - 5, O.A1 + F + 5, -T, Pr + 5, O.Z0 - 7, O.Z0 + 1, Frame); // the sill
		const double Mid = -T * 0.5;
		if (O.Type == FOpening::Glazed)
		{
			WBox(K, W, O.A0, O.A1, Mid - 1, Mid + 1, O.Z0, O.Z1, Surf(54, 66, 72, ESurf::Glass));
			WBox(K, W, Am - 3, Am + 3, Mid - 3, Mid + 3, O.Z0, O.Z1, Frame);
			for (double t : { 0.33, 0.66 })
			{
				const double Z = FMath::Lerp(O.Z0, O.Z1, t);
				WBox(K, W, O.A0, O.A1, Mid + 1, Mid + 2, Z - 0.8, Z + 0.8, IronCol());
			}
		}
		else if (O.bLattice)
		{
			for (double a = O.A0 + 14.0; a < O.A1 - 4.0; a += 14.0)
			{
				WBox(K, W, a - 0.7, a + 0.7, Mid - 0.7, Mid + 0.7, O.Z0, O.Z1, IronCol());
			}
			for (double z = O.Z0 + 18.0; z < O.Z1 - 4.0; z += 18.0)
			{
				WBox(K, W, O.A0, O.A1, Mid - 0.7, Mid + 0.7, z - 0.7, z + 0.7, IronCol());
			}
		}
		else
		{
			WBox(K, W, Am - 3, Am + 3, Mid - 3, Mid + 3, O.Z0, O.Z1, Frame);
			const double Zt = FMath::Lerp(O.Z0, O.Z1, 0.62);
			WBox(K, W, O.A0, O.A1, Mid - 3, Mid + 3, Zt - 3, Zt + 3, Frame);
		}
		if (O.bShutters)
		{
			const double Sw = Wd * 0.5;
			const FColor Sh = Painted(EPaint::Shutters, true);
			WBox(K, W, O.A0 - F - Sw - 1, O.A0 - F - 1, Pr - 2, Pr + 1, O.Z0, O.Z1, Sh);
			WBox(K, W, O.A1 + F + 1, O.A1 + F + Sw + 1, Pr - 2, Pr + 1, O.Z0, O.Z1, Sh);
		}
		if (O.bGrille)
		{
			for (double a = O.A0 + 15.0; a < O.A1 - 5.0; a += 15.0)
			{
				K.Rod(W.At(a, -5, O.Z0), W.At(a, -5, O.Z1), 1.2, 5, IronCol(), false);
			}
		}
		break;
	}
	case FOpening::Door:
	case FOpening::BigDoor:
	{
		const double P = O.Type == FOpening::BigDoor ? 18.0 : 12.0;
		WBox(K, W, O.A0 - P, O.A0, -12, Pr, 0, O.Z1 + 15, Frame);
		WBox(K, W, O.A1, O.A1 + P, -12, Pr, 0, O.Z1 + 15, Frame);
		WBox(K, W, O.A0 - P, O.A1 + P, -12, Pr + 1, O.Z1, O.Z1 + 18, Frame);
		WBox(K, W, O.A0 - 10, O.A1 + 10, -T, 22, -8, 2, StoneCol()); // the threshold
		// The door stands open into the room (two leaves for a big door).
		auto Leaf = [&](double Hinge, double Dir, double Len)
		{
			// Hinged at Hinge on the inner face, swung in square to the wall.
			const double a0 = Dir > 0 ? Hinge : Hinge - 6.0, a1 = a0 + 6.0;
			WBox(K, W, a0, a1, -T - Len, -T, 2, O.Z1 - 3, DoorCol);
			for (double z : { 30.0, O.Z1 - 40.0 })
			{
				WBox(K, W, a0 - 0.8, a1 + 0.8, -T - Len * 0.7, -T, z, z + 5, IronCol());
			}
		};
		if (O.Type == FOpening::BigDoor)
		{
			Leaf(O.A0 + 2, 1, Wd * 0.5 - 6);
			Leaf(O.A1 - 2, -1, Wd * 0.5 - 6);
		}
		else
		{
			Leaf(O.A0 + 2, 1, Wd - 6);
		}
		break;
	}
	case FOpening::Arch:
	{
		const FColor St = Ashlar();
		WBox(K, W, O.A0 - 22, O.A0, -T - 2, 4, 0, O.Z1, St);
		WBox(K, W, O.A1, O.A1 + 22, -T - 2, 4, 0, O.Z1, St);
		WBox(K, W, O.A0 - 22, O.A1 + 22, -T - 2, 4, O.Z1, O.Z1 + 28, St);
		WBox(K, W, Am - 14, Am + 14, -T - 3, 6, O.Z1 - 4, O.Z1 + 34, St); // the keystone
		break;
	}
	}
}

/** Segments of A0..A1 not covered by the openings that cross the band Z0..Z1. */
TArray<FVector2D> FreeRuns(const FWallDef& W, double A0, double A1, double Z0, double Z1, double Pad)
{
	TArray<FVector2D> Cut;
	for (const FOpening& O : W.Ops)
	{
		if (O.Z1 > Z0 && O.Z0 < Z1)
		{
			Cut.Add(FVector2D(O.A0 - Pad, O.A1 + Pad));
		}
	}
	Cut.Sort([](const FVector2D& L, const FVector2D& R) { return L.X < R.X; });
	TArray<FVector2D> Out;
	double At = A0;
	for (const FVector2D& C : Cut)
	{
		if (C.X > At + 2.0)
		{
			Out.Add(FVector2D(At, FMath::Min(C.X, A1)));
		}
		At = FMath::Max(At, C.Y);
	}
	if (A1 > At + 2.0)
	{
		Out.Add(FVector2D(At, A1));
	}
	return Out;
}

/** Oak posts, rails and braces on a wall's outside (a timber-framed house). FA0..FA1: the whole face, corners and all. */
void TimberFrame(FKit& K, const FWallDef& W, const FHouse& H, double FA0, double FA1)
{
	const FColor C = H.Beam;
	const double Top = H.WallTop();
	TArray<double> Lv = { 0.0 };
	for (int32 s = 1; s < H.Storeys; ++s)
	{
		Lv.Add(H.GroundH + (s - 1) * H.UpperH);
	}
	Lv.Add(Top);
	for (double z : Lv)
	{
		const double z0 = FMath::Max(z - 9.0, 0.0), z1 = FMath::Min(z + 9.0, Top);
		for (const FVector2D& R : FreeRuns(W, FA0, FA1, z0, z1, 0.0))
		{
			WBox(K, W, R.X, R.Y, 0, 5, z0, z1, C);
		}
	}
	for (int32 b = 0; b + 1 < Lv.Num(); ++b)
	{
		const double z0 = Lv[b] + 9.0, z1 = Lv[b + 1] - 9.0;
		if (z1 - z0 < 40.0)
		{
			continue;
		}
		// Posts: at the corners, beside every opening, and in between where there is wall.
		TArray<double> Posts = { FA0 + 9.0, FA1 - 9.0 };
		for (const FOpening& O : W.Ops)
		{
			if (O.Z1 > z0 && O.Z0 < z1)
			{
				Posts.Add(O.A0 - 16.0);
				Posts.Add(O.A1 + 16.0);
			}
		}
		for (const FVector2D& R : FreeRuns(W, FA0 + 20.0, FA1 - 20.0, z0, z1, 30.0))
		{
			const int32 N = int32((R.Y - R.X) / 150.0);
			for (int32 i = 1; i <= N; ++i)
			{
				Posts.Add(R.X + (R.Y - R.X) * i / (N + 1));
			}
		}
		Posts.Sort();
		double Last = -1e9;
		TArray<double> Kept;
		for (double a : Posts)
		{
			if (a - Last < 30.0 || a < FA0 + 8.0 || a > FA1 - 8.0)
			{
				continue;
			}
			bool bHole = false;
			for (const FOpening& O : W.Ops)
			{
				bHole |= a > O.A0 - 10.0 && a < O.A1 + 10.0 && O.Z1 > z0 && O.Z0 < z1;
			}
			if (bHole)
			{
				continue;
			}
			WBox(K, W, a - 8.0, a + 8.0, 0, 5, z0, z1, C);
			Kept.Add(a);
			Last = a;
		}
		// Braces in the bays at either end that have no opening.
		for (int32 End = 0; End < 2 && Kept.Num() >= 2; ++End)
		{
			const double a0 = End == 0 ? Kept[0] : Kept.Last(), a1 = End == 0 ? Kept[1] : Kept[Kept.Num() - 2];
			bool bClear = FMath::Abs(a1 - a0) > 60.0 && FMath::Abs(a1 - a0) < 260.0;
			for (const FOpening& O : W.Ops)
			{
				bClear &= !(FMath::Max(O.A0, FMath::Min(a0, a1)) < FMath::Min(O.A1, FMath::Max(a0, a1)) && O.Z1 > z0 && O.Z0 < z1);
			}
			if (bClear)
			{
				K.Beam(W.At(a0 + (a1 > a0 ? 8.0 : -8.0), 2.5, z0 + 4.0), W.At(a1 + (a1 > a0 ? -8.0 : 8.0), 2.5, z1 - 4.0), 5.0, 15.0, C);
			}
		}
	}
}

/**
 * The dressings that make a wall look built rather than drawn: a plinth course standing out at its foot, string courses
 * where the floors are, a moulded cornice under the eaves, stone surrounds and keystones round the windows of a dressed
 * front (brick fronts dressed in stone), and stone lintels over the openings of a rubble wall.
 */
void Dressings(FKit& K, const FWallDef* Walls, const FHouse& H, int32 Rax)
{
	if (H.Look == 2)
	{
		return; // (logs and boards)
	}
	const double Top = H.WallTop();
	const bool bBrick = IsBrick(H.Wall);
	const bool bDressed = H.Look == 3;
	const FColor Trim = H.Look == 0 ? Surf(232, 226, 210, ESurf::Plaster) : ((bDressed && !bBrick) ? As(Tone(H.Wall, 1.16f), ESurf::Plaster) : Ashlar()); // (smooth-cut stone on a dressed front)
	for (int32 i = 0; i < 4; ++i)
	{
		const FWallDef& W = Walls[i];
		const double FA0 = i < 2 ? -H.W * 0.5 : -H.D * 0.5, FA1 = -FA0;
		// The plinth (not across a doorway).
		for (const FVector2D& R : FreeRuns(W, FA0 - 5.0, FA1 + 5.0, 0.0, 40.0, 0.0))
		{
			WBox(K, W, R.X, R.Y, -2.0, 5.0, 0.0, 40.0, H.Plinth);
		}
		if (H.Look == 1)
		{
			continue; // (the frame is the rest of it)
		}
		for (int32 s = 1; s < H.Storeys; ++s)
		{
			const double Z = H.GroundH + (s - 1) * H.UpperH;
			for (const FVector2D& R : FreeRuns(W, FA0 - 4.0, FA1 + 4.0, Z - 6.0, Z + 12.0, 0.0))
			{
				WBox(K, W, R.X, R.Y, -2.0, 4.0, Z - 6.0, Z + 12.0, Trim);
			}
		}
		const bool bEaves = H.Roof >= 2 || (Rax == 1 ? i < 2 : i >= 2);
		if (H.Roof == 3)
		{
			WBox(K, W, FA0 - 6.0, FA1 + 6.0, -2.0, 7.0, Top - 20.0, Top, Trim);
		}
		else if (bEaves && H.Look != 0)
		{
			WBox(K, W, FA0 - 8.0, FA1 + 8.0, -2.0, 8.0, Top - 30.0, Top - 16.0, Trim);
			WBox(K, W, FA0 - 13.0, FA1 + 13.0, -2.0, 13.0, Top - 16.0, Top - 2.0, Tone(Trim, 0.95f));
		}
		for (const FOpening& O : W.Ops)
		{
			const bool bWindow = O.Type == FOpening::Window || O.Type == FOpening::Glazed;
			if ((bDressed || bBrick) && bWindow && !O.bLattice)
			{
				const double Am = (O.A0 + O.A1) * 0.5;
				WBox(K, W, O.A0 - 21.0, O.A0 - 8.0, -2.0, 4.0, O.Z0 - 4.0, O.Z1 + 8.0, Trim);
				WBox(K, W, O.A1 + 8.0, O.A1 + 21.0, -2.0, 4.0, O.Z0 - 4.0, O.Z1 + 8.0, Trim);
				WBox(K, W, O.A0 - 21.0, O.A1 + 21.0, -2.0, 4.0, O.Z1 + 8.0, O.Z1 + 22.0, Trim);
				WBox(K, W, Am - 10.0, Am + 10.0, -2.0, 6.5, O.Z1 + 4.0, O.Z1 + 30.0, Tone(Trim, 1.05f));
			}
			else if (H.Look == 4 && (bWindow || O.Type == FOpening::Door))
			{
				WBox(K, W, O.A0 - 16.0, O.A1 + 16.0, -2.0, 2.5, O.Z1 + (bWindow ? 8.0 : 18.0), O.Z1 + (bWindow ? 26.0 : 36.0), Ashlar());
			}
		}
	}
}

/** Stone quoins up a corner, alternately long and short on its two faces. */
void Quoins(FKit& K, double X, double Y, double Sx, double Sy, double Top)
{
	const FColor St = Ashlar();
	int32 k = 0;
	for (double z = 0.0; z + 28.0 <= Top; z += 32.0, ++k)
	{
		const double La = (k & 1) ? 28.0 : 46.0, Lb = (k & 1) ? 46.0 : 28.0;
		K.Box(FVector::Min(FVector(X, Y, z), FVector(X + Sx * 2.0, Y - Sy * La, z + 30.0)), FVector::Max(FVector(X, Y, z), FVector(X + Sx * 2.0, Y - Sy * La, z + 30.0)), St);
		K.Box(FVector::Min(FVector(X, Y, z), FVector(X - Sx * Lb, Y + Sy * 2.0, z + 30.0)), FVector::Max(FVector(X, Y, z), FVector(X - Sx * Lb, Y + Sy * 2.0, z + 30.0)), St);
	}
}

constexpr double LogCm = 24.0;

/** The log ends crossing at a corner of a log house: each course's run on past the other wall's, half a log up. */
void LogCorner(FKit& K, double X, double Y, double Sx, double Sy, double Top, const FColor& C)
{
	FRandomStream Rng(int32(X * 3.0 + Y * 7.0));
	for (double z = LogCm * 0.5; z + 11.0 <= Top; z += LogCm)
	{
		// The front's and the back's (along Y), then the sides' (along X).
		K.Rod(FVector(X - Sx * 6.5, Y - Sy * 14.0, z), FVector(X - Sx * 6.5, Y + Sy * Rng.FRandRange(17.0, 26.0), z), 12.0, 10, Tone(C, Rng.FRandRange(0.86f, 1.1f)));
		if (z + LogCm * 0.5 + 11.0 <= Top)
		{
			K.Rod(FVector(X - Sx * 14.0, Y - Sy * 6.5, z + LogCm * 0.5), FVector(X + Sx * Rng.FRandRange(17.0, 26.0), Y - Sy * 6.5, z + LogCm * 0.5), 12.0, 10,
				Tone(C, Rng.FRandRange(0.86f, 1.1f)));
		}
	}
}

/** The colour of a log house's logs. */
FColor LogCol(const FHouse& H) { return As(Tone(H.Wall, 1.35f), ESurf::Timber); }

/**
 * One course of a wall's cladding on its face: a whole log's round, or a weatherboard, its foot standing proud of the one
 * below. A0..A1 at its foot and B0..B1 at its top (they differ on a gable).
 */
void CladCourse(FKit& K, const FWallDef& W, const FHouse& H, double A0, double A1, double B0, double B1, double z0, double z1, FRandomStream& Rng)
{
	const FVector N = (W.At(0, 1, 0) - W.At(0, 0, 0)).GetSafeNormal();
	if (IsLogs(H))
	{
		constexpr int32 NV = 7;
		const int32 NU = FMath::Max(1, FMath::RoundToInt32((A1 - A0) / 120.0)) + 1;
		const double Zc = (z0 + z1) * 0.5, Hz = (z1 - z0) * 0.5;
		const FColor C = Tone(LogCol(H), Rng.FRandRange(0.84f, 1.1f));
		const double R0 = Rng.FRandRange(4.6, 6.0), R1 = Rng.FRandRange(4.6, 6.0);
		TArray<FVector> P;
		for (int32 u = 0; u < NU; ++u)
		{
			const double F = double(u) / (NU - 1), D = FMath::Lerp(R0, R1, F);
			for (int32 v = 0; v < NV; ++v)
			{
				const double An = FMath::DegreesToRadians(-88.0 + 176.0 * v / (NV - 1));
				const double Z = Zc + Hz * FMath::Sin(An);
				const double T = (Z - z0) / (z1 - z0);
				P.Add(W.At(FMath::Lerp(FMath::Lerp(A0, B0, T), FMath::Lerp(A1, B1, T), F), D * FMath::Cos(An), Z));
			}
		}
		K.Sheet(P, NU, NV, N, [&C](int32, int32) { return C; });
		return;
	}
	const double D0 = Rng.FRandRange(2.4, 3.2), D1 = 0.7;
	K.Quad(W.At(A0, D0, z0), W.At(A1, D0, z0), W.At(B1, D1, z1), W.At(B0, D1, z1), N, H.Wall);
	K.Quad(W.At(A0, 0, z0), W.At(A1, 0, z0), W.At(A1, D0, z0), W.At(A0, D0, z0), FVector(0, 0, -1), H.Wall);
}

/** A boarded or log house's cladding on one wall (FA0..FA1: the whole face), and the corner boards of a boarded one. */
void Cladding(FKit& K, const FWallDef& W, const FHouse& H, double FA0, double FA1, bool bSide, uint32 Seed)
{
	const bool bLogs = IsLogs(H);
	// (The boards' courses are those of their texture: 20 cm.)
	const double Course = bLogs ? LogCm : 20.0, Top = H.WallTop();
	FRandomStream Rng(static_cast<int32>(Seed));
	// (The side walls' logs lie half a log higher than the front's: they cross at the corners.)
	for (double z = bLogs && bSide ? -Course * 0.5 : 0.0; z + 6.0 < Top; z += Course)
	{
		const double z0 = FMath::Max(z, 0.0), z1 = FMath::Min(z + Course, Top);
		for (const FVector2D& R : FreeRuns(W, FA0, FA1, z0 + 1.0, z1 - 1.0, 9.0))
		{
			CladCourse(K, W, H, R.X, R.Y, R.X, R.Y, z0, z1, Rng);
		}
	}
	if (!bLogs)
	{
		const FColor C = ESurf(H.Wall.A / 16) == ESurf::Paint ? WhiteBoards() : Tone(H.Wall, 0.82f);
		// (Ending under the eaves: at the walls' very top they would come through the thatch.)
		WBox(K, W, FA0 - 4.0, FA0 + 11.0, -1.0, 4.0, 0.0, Top - 16.0, C);
		WBox(K, W, FA1 - 11.0, FA1 + 4.0, -1.0, 4.0, 0.0, Top - 16.0, C);
	}
}

/** The same up a gable, from the walls' top at Top to its point at Za (Ha: half its width at its foot). */
void GableCladding(FKit& K, const FWallDef& G, const FHouse& H, double Ha, double Top, double Za, uint32 Seed)
{
	const double Course = IsLogs(H) ? LogCm : 20.0;
	FRandomStream Rng(static_cast<int32>(Seed));
	auto Half = [&](double z) { return FMath::Max(Ha * (1.0 - (z - Top) / FMath::Max(Za - Top, 1.0)) - 8.0, 0.0); };
	for (double z = Top; z + Course < Za - 6.0; z += Course)
	{
		CladCourse(K, G, H, -Half(z), Half(z), -Half(z + Course), Half(z + Course), z, z + Course, Rng);
	}
}

/** A ridge capping along the ridge (rotated 45 degrees, like a row of ridge tiles), or a thatch roll. */
void RidgeCap(FKit& K, int32 Axis, double R0, double R1, double Z, const FColor& Col, double Size)
{
	const double Len = (R1 - R0) * 0.5, Mid = (R0 + R1) * 0.5;
	if (Len <= 1.0)
	{
		return;
	}
	if (Axis == 1)
	{
		K.OBB(FVector(0, Mid, Z), FQuat(FVector(0, 1, 0), FMath::DegreesToRadians(45.0)), FVector(Size, Len, Size), Col);
	}
	else
	{
		K.OBB(FVector(Mid, 0, Z), FQuat(FVector(1, 0, 0), FMath::DegreesToRadians(45.0)), FVector(Len, Size, Size), Col);
	}
}

/** How a house's roof covering is laid, from what it is made of. */
FRoofSkin SkinFor(const FHouse& H)
{
	FRoofSkin S;
	switch (ESurf(H.RoofTop.A / 16))
	{
	case ESurf::Thatch:
		S.bSoft = true;
		S.Round = 0.85;
		S.Bulge = 4.0;
		// (Palm thatch is shaggier, with no block ridge.)
		S.bRidge = true;
		S.bScallops = H.Style != EStyle::Colonial;
		S.Lift = 10.0;
		break;
	case ESurf::Turf:
		S.bSoft = true;
		S.Round = 0.45;
		S.Bulge = 5.0;
		S.Lift = 6.0;
		break;
	case ESurf::Tiles:
		S.Course = 21.0;
		S.Step = 2.4;
		break;
	case ESurf::Shingles:
		// Slates (grey) lie thinner than oak or cedar shingles.
		S.Course = H.RoofTop.B > H.RoofTop.R ? 24.0 : 17.0;
		S.Step = H.RoofTop.B > H.RoofTop.R ? 1.2 : 1.7;
		break;
	default:
		S.Course = 25.0;
		S.Step = 1.0;
		break;
	}
	return S;
}

void BuildHouse(FKit& K, const FHouse& H)
{
	const int32 FirstV = K.S.Positions.Num();
	const double Hx = H.D * 0.5, Hy = H.W * 0.5, T = H.WallT;
	const double Top = H.WallTop();
	const double Tan = FMath::Tan(FMath::DegreesToRadians(H.Pitch));

	// The plinth and the floor.
	{
		const FColor Cols[6] = { H.Plinth, H.Plinth, H.Plinth, H.Plinth, H.Plinth, H.Floor };
		K.Box(FVector(-Hx - 8, -Hy - 8, -300), FVector(Hx + 8, Hy + 8, 0), Cols, 16);
		K.Collide(FVector(-Hx - 8, -Hy - 8, -300), FVector(Hx + 8, Hy + 8, 0));
	}

	// The walls and their openings.
	FWallDef Walls[4];
	Walls[0].Axis = 1; Walls[0].Plane = Hx; Walls[0].Sign = 1; Walls[0].A0 = -Hy; Walls[0].A1 = Hy;
	Walls[1].Axis = 1; Walls[1].Plane = -Hx; Walls[1].Sign = -1; Walls[1].A0 = -Hy; Walls[1].A1 = Hy;
	Walls[2].Axis = 0; Walls[2].Plane = -Hy; Walls[2].Sign = -1; Walls[2].A0 = -Hx + T; Walls[2].A1 = Hx - T;
	Walls[3].Axis = 0; Walls[3].Plane = Hy; Walls[3].Sign = 1; Walls[3].A0 = -Hx + T; Walls[3].A1 = Hx - T;
	{
		FOpening Door;
		Door.A0 = H.DoorY - H.DoorW * 0.5;
		Door.A1 = H.DoorY + H.DoorW * 0.5;
		Door.Z0 = 0.0;
		Door.Z1 = H.DoorH;
		Door.Type = H.DoorType;
		Walls[0].Ops.Add(Door);
	}
	auto AddWindows = [&](int32 Wi, bool bGround)
	{
		FWallDef& Wl = Walls[Wi];
		const double Margin = FMath::Max(H.WinW * 0.5 + 45.0, 90.0);
		for (double c : Slots(Wl.A0 + (Wi >= 2 ? -T : 0.0), Wl.A1 + (Wi >= 2 ? T : 0.0), H.WinSpacing, Margin))
		{
			if (bGround)
			{
				if (Wi == 0 && FMath::Abs(c - H.DoorY) < H.DoorW * 0.5 + H.WinW * 0.5 + 35.0)
				{
					continue;
				}
				if (H.Hearth >= 0 && Wi == 2 + H.Hearth && FMath::Abs(c - H.HearthX) < 75.0 + H.WinW * 0.5 + 40.0)
				{
					continue;
				}
				FOpening O;
				const bool bTall = H.TallWinH > 0.0 && Wi >= 2;
				O.A0 = c - H.WinW * 0.5;
				O.A1 = c + H.WinW * 0.5;
				O.Z0 = bTall ? H.Sill + 60.0 : H.Sill;
				O.Z1 = O.Z0 + (bTall ? H.TallWinH : H.WinH);
				O.Type = FOpening::Window;
				O.bLattice = H.TallWinH > 0.0;
				O.bShutters = H.bShutters && !O.bLattice;
				O.bGrille = H.bGrilles && !O.bLattice;
				if (O.Z1 < Top - 20.0)
				{
					Wl.Ops.Add(O);
				}
			}
			else
			{
				for (int32 s = 1; s < H.Storeys; ++s)
				{
					if (Wi == 0 && H.bBalcony && s == 1 && FMath::Abs(c) < H.W * 0.3)
					{
						// A door out onto the balcony.
						FOpening O;
						O.A0 = c - H.WinW * 0.5;
						O.A1 = c + H.WinW * 0.5;
						O.Z0 = H.GroundH + 4.0;
						O.Z1 = H.GroundH + FMath::Min(H.UpperH - 40.0, 215.0);
						O.Type = FOpening::Glazed;
						O.bShutters = H.bShutters;
						Wl.Ops.Add(O);
						continue;
					}
					FOpening O;
					O.A0 = c - H.WinW * 0.45;
					O.A1 = c + H.WinW * 0.45;
					O.Z0 = H.GroundH + (s - 1) * H.UpperH + H.Sill * 0.85;
					O.Z1 = O.Z0 + H.WinH * 0.95;
					O.Type = FOpening::Glazed;
					O.bShutters = H.bShutters;
					if (O.Z1 < Top - 15.0)
					{
						Wl.Ops.Add(O);
					}
				}
			}
		}
	};
	if (H.bFrontWindows)
	{
		AddWindows(0, true);
	}
	AddWindows(0, false);
	if (H.bBackWindows)
	{
		AddWindows(1, true);
		AddWindows(1, false);
	}
	if (H.bSideWindows || H.TallWinH > 0.0)
	{
		AddWindows(2, true);
		AddWindows(3, true);
		if (H.bSideWindows)
		{
			AddWindows(2, false);
			AddWindows(3, false);
		}
	}

	FWallLook L;
	switch (H.Look)
	{
	case 2: L = { H.Wall, RawBoards(), Wood() }; break;
	case 3: L = { H.Wall, H.WallIn, H.Wall }; break;
	case 4: L = { H.Wall, H.WallIn, H.Wall }; break;
	default: L = { H.Wall, H.WallIn, H.Wall }; break;
	}
	for (int32 i = 0; i < 4; ++i)
	{
		const FWallDef& Wl = Walls[i];
		Wall(K, Wl.Axis, Wl.Plane, Wl.Sign, T, Wl.A0, Wl.A1, 0.0, Top, Wl.Ops, L, true, i < 2);
		WallCollision(K, Wl.Axis, Wl.Plane, Wl.Sign, T, Wl.A0, Wl.A1, 0.0, Top, Wl.Ops);
		for (const FOpening& O : Wl.Ops)
		{
			Dress(K, Wl, O, H);
		}
		if (H.Look == 1)
		{
			TimberFrame(K, Wl, H, i < 2 ? -Hy : -Hx, i < 2 ? Hy : Hx);
		}
		else if (H.Look == 2)
		{
			Cladding(K, Wl, H, i < 2 ? -Hy : -Hx, i < 2 ? Hy : Hx, i >= 2, H.Seed * 31u + uint32(i));
		}
	}
	if (IsLogs(H))
	{
		for (int32 c = 0; c < 4; ++c)
		{
			const double Sx = (c & 1) ? 1.0 : -1.0, Sy = (c & 2) ? 1.0 : -1.0;
			// (The ends stick out: the topmost stay under the slope of the eaves.)
			LogCorner(K, Sx * Hx, Sy * Hy, Sx, Sy, Top - (H.Roof == 3 ? 0.0 : 24.0 * FMath::Tan(FMath::DegreesToRadians(H.Pitch))), LogCol(H));
		}
	}
	if (H.bQuoins)
	{
		for (int32 c = 0; c < 4; ++c)
		{
			const double Sx = (c & 1) ? 1.0 : -1.0, Sy = (c & 2) ? 1.0 : -1.0;
			Quoins(K, Sx * Hx, Sy * Hy, Sx, Sy, Top);
		}
	}
	Dressings(K, Walls, H, H.RidgeAxis());

	// The ceiling (the storeys above are closed off), or tie beams under an open roof.
	if (H.Storeys > 1)
	{
		const double Z = H.GroundH;
		K.Box(FVector(-Hx + T, -Hy + T, Z - 24), FVector(Hx - T, Hy - T, Z), Boards(), 32);
		for (double x = -Hx + T + 40.0; x < Hx - T - 20.0; x += 70.0)
		{
			K.Box(FVector(x - 7, -Hy + T, Z - 44), FVector(x + 7, Hy - T, Z - 24), Wood());
		}
		K.Collide(FVector(-Hx + T, -Hy + T, Z - 24), FVector(Hx - T, Hy - T, Top));
	}
	else if (H.bTieBeams && H.Roof != 3)
	{
		const bool bAlongX = H.RidgeAxis() == 1;
		const double Span = bAlongX ? Hy : Hx;
		for (double c = -Span + 160.0; c < Span - 100.0; c += 260.0)
		{
			if (bAlongX)
			{
				K.Box(FVector(-Hx + T, c - 9, Top - 22), FVector(Hx - T, c + 9, Top), Oak());
			}
			else
			{
				K.Box(FVector(c - 9, -Hy + T, Top - 22), FVector(c + 9, Hy - T, Top), Oak());
			}
		}
	}

	// The roof.
	double Zr = Top;
	const int32 Rax = H.RidgeAxis();
	double RidgeLo = Rax == 1 ? -Hy : -Hx, RidgeHi = -RidgeLo;
	if (H.Roof == 3)
	{
		// Flat, behind a parapet.
		const FColor Par = H.Wall;
		K.Box(FVector(-Hx + T, -Hy + T, Top - 22), FVector(Hx - T, Hy - T, Top), Surf(198, 186, 166, ESurf::Plaster));
		K.Collide(FVector(-Hx, -Hy, Top - 22), FVector(Hx, Hy, Top));
		const FWallLook PL = { Par, Par, Par };
		Wall(K, 1, Hx, 1, T, -Hy, Hy, Top, Top + 90, {}, PL, false, true);
		Wall(K, 1, -Hx, -1, T, -Hy, Hy, Top, Top + 90, {}, PL, false, true);
		Wall(K, 0, -Hy, -1, T, -Hx + T, Hx - T, Top, Top + 90, {}, PL, false, false);
		Wall(K, 0, Hy, 1, T, -Hx + T, Hx - T, Top, Top + 90, {}, PL, false, false);
		K.Box(FVector(-Hx - 4, -Hy - 4, Top + 90), FVector(Hx + 4, -Hy + T + 4, Top + 100), Ashlar());
		K.Box(FVector(-Hx - 4, Hy - T - 4, Top + 90), FVector(Hx + 4, Hy + 4, Top + 100), Ashlar());
		K.Box(FVector(-Hx - 4, -Hy + T + 4, Top + 90), FVector(-Hx + T + 4, Hy - T - 4, Top + 100), Ashlar());
		K.Box(FVector(Hx - T - 4, -Hy + T + 4, Top + 90), FVector(Hx + 4, Hy - T - 4, Top + 100), Ashlar());
		K.Collide(FVector(-Hx, -Hy, Top), FVector(Hx, Hy, Top + 100));
		Zr = Top + 100.0;
	}
	else
	{
		FRoofShape R;
		R.X0 = -Hx;
		R.X1 = Hx;
		R.Y0 = -Hy;
		R.Y1 = Hy;
		R.Ze = Top;
		R.RidgeAxis = Rax;
		R.Pitch = H.Pitch;
		R.Hip = H.Roof == 2 ? 1.0 : 0.0;
		R.Overhang = H.Overhang;
		R.VergeLo = H.Verge;
		R.VergeHi = H.bSteppedGable ? -T * 0.5 : H.Verge;
		R.T = H.RoofT;
		double R0 = 0, R1 = 0;
		const FRoofSkin Skin = SkinFor(H);
		Zr = RoofSkin(K, R, Skin, H.RoofTop, H.RoofUnder, H.RoofEdge, true, &R0, &R1);
		RidgeLo = R0;
		RidgeHi = R1;
		const ESurf RS = ESurf(H.RoofTop.A / 16);
		// (A thatched roof has its ridge from RoofSkin.)
		if (RS == ESurf::Turf)
		{
			RidgeCap(K, Rax, R0, R1, Zr + 2.0 + Skin.Lift, Rafters(), 9.0);
		}
		else if (RS != ESurf::Thatch)
		{
			RidgeCap(K, Rax, R0, R1, Zr + 3.0 + Skin.Step, Tone(H.RoofTop, 0.86f), 11.0);
		}
		if (H.Roof == 2 && !Skin.bSoft)
		{
			// The hips' cappings, from each corner of the eaves up to the ridge's ends.
			const double Ov = H.Overhang, Ze = Top - Ov * Tan;
			for (int32 c = 0; c < 4; ++c)
			{
				const double Sx = (c & 1) ? 1.0 : -1.0, Sy = (c & 2) ? 1.0 : -1.0;
				const FVector Corner(Sx * (Hx + Ov), Sy * (Hy + Ov), Ze + 6.0 + Skin.Step);
				const FVector End = Rax == 1 ? FVector(0, Sy > 0 ? R1 : R0, Zr + 6.0 + Skin.Step) : FVector(Sx > 0 ? R1 : R0, 0, Zr + 6.0 + Skin.Step);
				K.Beam(Corner, End, 16.0, 9.0, Tone(H.RoofTop, 0.86f));
			}
		}
		// The gables.
		const double Down = H.RoofT / FMath::Cos(FMath::DegreesToRadians(H.Pitch));
		if (H.Roof == 0 || H.Roof == 1)
		{
			const double Za = Zr - Down * 0.7;
			const FWallLook GL = L;
			for (int32 e = 0; e < 2; ++e)
			{
				const double S = e == 0 ? -1.0 : 1.0;
				if (H.Roof == 0)
				{
					Gable(K, 0, S * Hy, S, T, -Hx, Hx, Top, Za, GL);
				}
				else if (!(H.bSteppedGable && e == 1))
				{
					Gable(K, 1, S * Hx, S, T, -Hy, Hy, Top, Za, GL);
				}
				if (H.Look == 2)
				{
					FWallDef G;
					G.Axis = H.Roof == 0 ? 0 : 1;
					G.Plane = H.Roof == 0 ? S * Hy : S * Hx;
					G.Sign = S;
					GableCladding(K, G, H, H.Roof == 0 ? Hx : Hy, Top, Za, H.Seed * 53u + uint32(e));
				}
				if (H.Look == 1)
				{
					// A king post and the rafters' line on the gable.
					FWallDef G;
					G.Axis = H.Roof == 0 ? 0 : 1;
					G.Plane = H.Roof == 0 ? S * Hy : S * Hx;
					G.Sign = S;
					const double Ha = H.Roof == 0 ? Hx : Hy;
					WBox(K, G, -8, 8, 0, 3, Top, Za - 12.0, H.Beam);
					K.Beam(G.At(-Ha + 6.0, 1.5, Top + 4.0), G.At(0.0, 1.5, Za - 4.0), 3.0, 16.0, H.Beam);
					K.Beam(G.At(Ha - 6.0, 1.5, Top + 4.0), G.At(0.0, 1.5, Za - 4.0), 3.0, 16.0, H.Beam);
					const double Zc = FMath::Lerp(Top, Za, 0.45);
					const double Ac = Ha * (1.0 - 0.45);
					WBox(K, G, -Ac, Ac, 0, 3, Zc - 8.0, Zc + 8.0, H.Beam);
				}
			}
			if (H.bSteppedGable)
			{
				// A Dutch stepped gable at the front, standing above the roof.
				const int32 N = 5;
				const double Hs = (Zr - Top) / N;
				for (int32 k = 0; k < N; ++k)
				{
					const double Wk = H.W * (1.0 - double(k) / N) * 0.5;
					const double z0 = Top + k * Hs, z1 = Top + (k + 1) * Hs + 18.0;
					const FColor Cols[6] = { H.WallIn, L.Out, L.Out, L.Out, L.Out, L.Out };
					K.Box(FVector(Hx - T, -Wk, z0), FVector(Hx, Wk, z1), Cols, 16);
					K.Box(FVector(Hx - T - 4, -Wk - 4, z1), FVector(Hx + 4, -Wk + 30, z1 + 9), Ashlar());
					K.Box(FVector(Hx - T - 4, Wk - 30, z1), FVector(Hx + 4, Wk + 4, z1 + 9), Ashlar());
				}
				K.Box(FVector(Hx - T, -14, Zr + 18), FVector(Hx, 14, Zr + 70), L.Out);
				K.Collide(FVector(Hx - T, -Hy, Top), FVector(Hx, Hy, Top + Hs));
			}
			if (H.bOculus)
			{
				const double Zo = FMath::Lerp(Top, Za, 0.42);
				const FQuat Q = FQuat::FindBetweenNormals(FVector::UpVector, FVector(1, 0, 0));
				K.Cyl(FVector(Hx - 2, 0, Zo), Q, 46, 46, 6, 16, Ashlar(), true, false);
				K.Cyl(FVector(Hx + 3, 0, Zo), Q, 34, 34, 2, 16, Surf(54, 66, 72, ESurf::Glass), true, false);
			}
		}
	}

	// The hearth, its chimney breast and the stack up through the roof.
	if (H.Hearth >= 0)
	{
		const double S = H.Hearth == 0 ? -1.0 : 1.0;
		// (Its breast goes up to the ceiling; in an open roof, only as high as it fits under the slopes, with the stack above.)
		double Ceiling = H.Storeys > 1 ? H.GroundH : Top;
		if (H.Storeys == 1 && H.Roof != 3 && H.Roof != 2 && Rax == 1)
		{
			Ceiling = FMath::Max(Ceiling, Top + (Hx - FMath::Abs(H.HearthX) - 80.0) * Tan - H.RoofT * 1.6);
		}
		const FFrame HF = H.Hearth == 0 ? FFrame(FVector(H.HearthX, -Hy + T, 0), 90.0) : FFrame(FVector(H.HearthX, Hy - T, 0), -90.0);
		Hearth(K, HF, 150.0, Ceiling, H.Furnish == EFurnish::Cottage);
		// The stack: inside the wall, from the top of the wall up through the roof.
		const double Cy = S * (Hy - T - 26.0);
		double Zroof;
		if (H.Roof == 3)
		{
			Zroof = Top + 100.0;
		}
		else if (Rax == 1)
		{
			// (Ridge along Y: the hearth wall is a gable (or a hip) end; the stack rises by the ridge.)
			Zroof = H.Roof == 2 ? Top + (Hy - FMath::Abs(Cy)) * Tan : Zr;
			Zroof = FMath::Max(Zroof, Top + (Hx - FMath::Abs(H.HearthX)) * Tan);
			Zroof = FMath::Min(Zroof, Zr);
		}
		else
		{
			Zroof = Top + (Hy - FMath::Abs(Cy)) * Tan;
		}
		const double Ztop = Zroof + 90.0;
		const FColor Ch = H.Chimney;
		const double Cx = H.HearthX;
		// The stack, a band of oversailing courses near its top, its cap, and the flue: clay pots on a brick stack.
		K.Box(FVector(Cx - 45, Cy - 28, Top - 30), FVector(Cx + 45, Cy + 28, Ztop - 26), Ch, 16);
		K.Box(FVector(Cx - 50, Cy - 33, Ztop - 26), FVector(Cx + 50, Cy + 33, Ztop - 16), Tone(Ch, 0.92f));
		K.Box(FVector(Cx - 45, Cy - 28, Ztop - 16), FVector(Cx + 45, Cy + 28, Ztop), Ch);
		K.Box(FVector(Cx - 52, Cy - 35, Ztop), FVector(Cx + 52, Cy + 35, Ztop + 10), Tone(Ch, 0.86f));
		if (IsBrick(Ch))
		{
			const FColor Pot = Surf(176, 98, 64, ESurf::Tiles);
			const int32 NP = H.W > 900.0 ? 2 : 1;
			for (int32 p = 0; p < NP; ++p)
			{
				const FVector B(Cx + (NP == 1 ? 0.0 : (p == 0 ? -24.0 : 24.0)), Cy, Ztop + 10.0);
				K.Cyl(B, FQuat::Identity, 13.0, 10.0, 42.0, 10, Pot, false, false);
				K.Cyl(B + FVector(0, 0, 40.0), FQuat::Identity, 12.5, 12.5, 6.0, 10, Pot, false, false);
				K.Cyl(B + FVector(0, 0, 44.0), FQuat::Identity, 9.0, 9.0, 1.0, 10, Surf(26, 24, 22, ESurf::Rubble), true, false);
			}
		}
		else
		{
			K.Box(FVector(Cx - 30, Cy - 14, Ztop + 10), FVector(Cx + 30, Cy + 14, Ztop + 11), Surf(30, 28, 26, ESurf::Rubble));
		}
	}

	// A veranda along the front.
	if (H.bVeranda)
	{
		const double Dv = H.VerandaDepth();
		const FColor Cols[6] = { H.Plinth, H.Plinth, H.Plinth, H.Plinth, H.Plinth, Boards() };
		K.Box(FVector(Hx + 8, -Hy - 8, -300), FVector(Hx + Dv, Hy + 8, 0), Cols, 16);
		K.Collide(FVector(Hx, -Hy - 8, -300), FVector(Hx + Dv, Hy + 8, 0));
		const double Zw = FMath::Min(H.GroundH - 15.0, Top - 15.0), Zl = 245.0;
		for (double y : Slots(-Hy + 10.0, Hy - 10.0, 260.0, 0.0))
		{
			K.Box(FVector(Hx + Dv - 24, y - 8, 0), FVector(Hx + Dv - 8, y + 8, Zl), Wood());
			K.Collide(FVector(Hx + Dv - 24, y - 8, 0), FVector(Hx + Dv - 8, y + 8, Zl));
		}
		const double Len = FMath::Sqrt(FMath::Square(Dv + 20.0) + FMath::Square(Zw - Zl));
		const double Ang = FMath::Atan2(Zw - Zl, Dv + 20.0);
		const FVector Mid(Hx + (Dv + 20.0) * 0.5, 0, (Zw + Zl) * 0.5 + 6.0);
		K.OBB(Mid, FQuat(FVector(0, 1, 0), Ang), FVector(Len * 0.5, Hy + 25.0, 6.0), H.RoofTop);
		K.Box(FVector(Hx + Dv - 26, -Hy - 20, Zl - 6), FVector(Hx + Dv - 6, Hy + 20, Zl + 8), Wood());
	}

	// A balcony on the first floor above the door.
	if (H.bBalcony && H.Storeys > 1)
	{
		const double Bw = H.W * 0.3;
		const double Z = H.GroundH;
		K.Box(FVector(Hx, -Bw, Z - 12), FVector(Hx + 90, Bw, Z), Boards());
		K.Collide(FVector(Hx, -Bw, Z - 12), FVector(Hx + 90, Bw, Z));
		for (double y = -Bw; y <= Bw; y += 14.0)
		{
			K.Rod(FVector(Hx + 86, y, Z), FVector(Hx + 86, y, Z + 95), 1.2, 5, IronCol(), false);
		}
		K.Box(FVector(Hx + 84, -Bw, Z + 92), FVector(Hx + 90, Bw, Z + 98), IronCol());
		K.Box(FVector(Hx, -Bw, Z + 92), FVector(Hx + 90, -Bw + 4, Z + 98), IronCol());
		K.Box(FVector(Hx, Bw - 4, Z + 92), FVector(Hx + 90, Bw, Z + 98), IronCol());
		for (double y : { -Bw + 20.0, Bw - 20.0 })
		{
			K.Beam(FVector(Hx, y, Z - 70), FVector(Hx + 80, y, Z - 12), 6.0, 8.0, Wood());
		}
	}

	// A lantern by the front door, a tavern's sign, a warehouse's hoist.
	const double FrontX = Hx + H.VerandaDepth();
	if (H.bLantern && !H.bVeranda)
	{
		const double Side = H.DoorY + H.DoorW * 0.5 + 40.0 < Hy - 30.0 ? 1.0 : -1.0;
		WallLantern(K, FFrame(FVector(Hx, H.DoorY + Side * (H.DoorW * 0.5 + 38.0), 188.0), 0.0));
	}
	if (H.bSign)
	{
		const double Y = H.DoorY + (H.DoorY > 0 ? -1.0 : 1.0) * (H.DoorW * 0.5 + 120.0);
		const double Z = FMath::Min(H.GroundH + 20.0, Top - 40.0);
		K.Box(FVector(FrontX, Y - 3, Z), FVector(FrontX + 110, Y + 3, Z + 6), IronCol());
		K.Beam(FVector(FrontX, Y, Z - 60), FVector(FrontX + 80, Y, Z), 4.0, 5.0, IronCol());
		K.Box(FVector(FrontX + 30, Y - 3, Z - 74), FVector(FrontX + 104, Y + 3, Z - 2), Painted(EPaint::Awning, true));
		K.Box(FVector(FrontX + 40, Y - 4, Z - 64), FVector(FrontX + 94, Y + 4, Z - 12), Surf(196, 150, 60, ESurf::Iron)); // a gilt picture
	}
	if (H.bHoist)
	{
		const double Z = Top - 30.0 + (H.Roof == 1 ? (Zr - Top) * 0.55 : 0.0);
		K.Box(FVector(Hx - 40, -10, Z), FVector(Hx + 120, 10, Z + 22), Oak());
		K.Cyl(FVector(Hx + 100, -6, Z - 6), FQuat::FindBetweenNormals(FVector::UpVector, FVector(0, 1, 0)), 14, 14, 12, 10, Wood(), true, true);
		K.Box(FVector(Hx + 98, -1, Z - 260), FVector(Hx + 100, 1, Z - 10), Surf(150, 128, 90, ESurf::Cloth));
		Crate(K, FFrame(FVector(Hx + 99, 0, Z - 330), 10.0), 70);
	}

	// What is in the room (kept clear of the hearth, which is in already).
	if (H.Furnish != EFurnish::None)
	{
		FRoom R;
		R.X0 = -Hx + T;
		R.X1 = Hx - T;
		R.Y0 = -Hy + T;
		R.Y1 = Hy - T;
		R.DoorY = H.DoorY;
		R.DoorW = H.DoorW;
		R.HearthSide = H.Hearth;
		R.bBuildHearth = false;
		R.HearthX = H.HearthX;
		R.Ceiling = H.Storeys > 1 ? H.GroundH - 44.0 : Top - 22.0;
		R.Seed = H.Seed;
		R.Style = H.Style;
		Furnish(K, H.Furnish, R);
	}

	// The years: a sagging ridge, a slight lean, lumpy thatch (less of it on dressed stone).
	{
		FRandomStream Rng(int32(H.Seed * 2654435761u + 77u));
		const ESurf RS = ESurf(H.RoofTop.A / 16);
		const double Old = H.Look == 3 ? 0.25 : (H.Look == 4 ? 0.6 : 1.0);
		FAging A;
		A.RidgeAxis = Rax;
		A.Top = Top;
		A.Zr = Zr;
		A.R0 = RidgeLo;
		A.R1 = RidgeHi;
		A.Seed = H.Seed;
		A.Sag = H.Roof == 3 ? 0.0 : Old * (RS == ESurf::Thatch ? Rng.FRandRange(5.0, 13.0) : (RS == ESurf::Turf ? Rng.FRandRange(4.0, 9.0) : Rng.FRandRange(2.0, 7.0)));
		const double LeanCm = (H.Look == 1 || H.Look == 2) ? Rng.FRandRange(0.2, 0.8) : Rng.FRandRange(0.0, 0.25);
		const double Ang = Rng.FRandRange(0.0, 2.0 * PI);
		A.Lean = FVector2D(FMath::Cos(Ang), FMath::Sin(Ang)) * LeanCm;
		A.Lumps = RS == ESurf::Thatch ? 2.5 : (RS == ESurf::Turf ? 4.0 : 0.0);
		Age(K.S, FirstV, A);
	}
}

// ---------------------------------------------------------------------------------------------------------
// The kinds of house
// ---------------------------------------------------------------------------------------------------------

/** The roof a style puts on a building (variant picks among them). */
void StyleRoof(FHouse& H, EStyle Style, int32 Pick)
{
	switch (Style)
	{
	case EStyle::Colonial:
		H.RoofTop = ClayTiles(Pick % 3);
		H.RoofUnder = Rafters();
		H.RoofEdge = Tone(ClayTiles(Pick % 3), 0.85f);
		H.Pitch = 24.0;
		H.Overhang = 50.0;
		H.Verge = 30.0;
		H.RoofT = 14.0;
		break;
	case EStyle::Timber:
		if (Pick == 0)
		{
			H.RoofTop = ThatchCol();
			H.RoofUnder = ThatchUnder();
			H.RoofEdge = Tone(ThatchCol(), 0.8f);
			H.Pitch = 50.0;
			H.Overhang = 50.0;
			H.Verge = 30.0;
			H.RoofT = 36.0;
		}
		else
		{
			H.RoofTop = Pick == 1 ? ClayTiles(1) : SlateCol();
			H.RoofUnder = Rafters();
			H.RoofEdge = Rafters();
			H.Pitch = Pick == 1 ? 45.0 : 40.0;
			H.Overhang = 40.0;
			H.Verge = 30.0;
			H.RoofT = 14.0;
		}
		break;
	default:
		if (Pick == 0)
		{
			H.RoofTop = TurfCol();
			H.RoofUnder = Rafters();
			H.RoofEdge = Surf(196, 186, 168, ESurf::Timber); // birch bark under the turf
			H.Pitch = 28.0;
			H.Overhang = 40.0;
			H.Verge = 30.0;
			H.RoofT = 24.0;
		}
		else
		{
			H.RoofTop = Pick == 1 ? WoodShingles() : SlateCol();
			H.RoofUnder = Rafters();
			H.RoofEdge = Rafters();
			H.Pitch = 48.0;
			H.Overhang = 35.0;
			H.Verge = 25.0;
			H.RoofT = 14.0;
		}
		break;
	}
}

/** A style's walls (variant picks among them). */
void StyleWalls(FHouse& H, EStyle Style, int32 Pick)
{
	H.Style = Style;
	H.WallIn = PlasterIn();
	H.Beam = Oak();
	switch (Style)
	{
	case EStyle::Colonial:
		H.Look = 0;
		H.Wall = Painted(EPaint::ColonialWall, false);
		H.Plinth = Surf(150, 140, 124, ESurf::Rubble);
		H.Chimney = Whitewash();
		H.bShutters = true;
		H.bGrilles = Pick != 2;
		H.Beam = Surf(96, 66, 42, ESurf::Timber);
		H.Floor = Surf(168, 104, 72, ESurf::Ashlar); // terracotta floor tiles
		if (Pick == 2)
		{
			H.Look = 2;
			H.Wall = RawBoards();
			H.bShutters = false;
			H.Floor = Floorboards();
		}
		break;
	case EStyle::Timber:
		H.Look = Pick == 1 ? 4 : 1;
		H.Wall = Pick == 1 ? RubbleCol() : Painted(EPaint::TimberInfill, false);
		H.Plinth = RubbleCol();
		H.Chimney = RedBrick();
		break;
	default:
		H.Look = Pick == 2 ? 4 : 2;
		H.Wall = Pick == 2 ? RubbleCol() : Painted(EPaint::NorthernPlanks, true);
		H.WallIn = RawBoards();
		H.Plinth = GreyAshlar();
		H.Chimney = RubbleCol();
		H.bShutters = Pick == 1;
		break;
	}
}

void LocalVariant(FHouse& H, EKind Kind, EStyle Style, int32 V);

FHouse MakeHouse(EKind Kind, EStyle Style, int32 V)
{
	FHouse H;
	H.Seed = uint32(int32(Kind) * 131 + int32(Style) * 17 + V * 7 + 1);
	switch (Kind)
	{
	case EKind::Cottage:
	{
		StyleWalls(H, Style, V);
		StyleRoof(H, Style, V == 1 && Style != EStyle::Colonial ? 2 : (V == 2 && Style == EStyle::Timber ? 1 : 0));
		H.D = 560 + V * 20;
		H.W = 760 + (V == 1 ? 40 : 0) - (V == 2 && Style == EStyle::Colonial ? 120 : 0);
		H.GroundH = Style == EStyle::Colonial ? 300 : (Style == EStyle::Northern ? 265 : 275);
		H.DoorY = V == 1 ? 0.0 : (V == 0 ? -H.W * 0.16 : H.W * 0.16);
		H.Hearth = V == 1 ? 1 : 0;
		H.Furnish = EFurnish::Cottage;
		H.Roof = (Style == EStyle::Colonial && V == 0) ? 2 : 0;
		if (Style == EStyle::Colonial && V == 2)
		{
			// A hut of boards under palm thatch.
			H.RoofTop = PalmThatch();
			H.RoofUnder = ThatchUnder();
			H.RoofEdge = Tone(PalmThatch(), 0.8f);
			H.Pitch = 42.0;
			H.Overhang = 70.0;
			H.RoofT = 30.0;
			H.Hearth = -1;
			H.WallT = 20.0;
		}
		if (Style == EStyle::Colonial && V == 1)
		{
			H.bVeranda = true;
		}
		if (Style == EStyle::Northern)
		{
			H.WallT = 26.0;
		}
		break;
	}
	case EKind::House:
	{
		StyleWalls(H, Style, V == 1 && Style == EStyle::Timber ? 3 : V);
		StyleRoof(H, Style, V == 0 ? (Style == EStyle::Northern ? 1 : 1) : 2);
		if (Style == EStyle::Timber && V == 1)
		{
			H.Look = 3;
			H.Wall = Ashlar();
			H.bQuoins = false;
		}
		H.Storeys = 2;
		H.D = 720 + V * 40;
		H.W = 960 + V * 60;
		H.GroundH = Style == EStyle::Colonial ? 320 : 300;
		H.UpperH = Style == EStyle::Colonial ? 290 : 270;
		H.DoorY = V == 0 ? 0.0 : -H.W * 0.2;
		H.Hearth = V == 0 ? 0 : 1;
		H.Furnish = EFurnish::Parlour;
		H.Roof = Style == EStyle::Colonial ? (V == 0 ? 2 : 0) : 0;
		H.bBalcony = Style == EStyle::Colonial && V == 0;
		H.bVeranda = Style == EStyle::Colonial && V == 1;
		H.bQuoins = Style == EStyle::Colonial && V == 0;
		if (V == 2)
		{
			// A well-off family's: a broad front of dressed stone (stucco in the warm lands, brick in the north), the door
			// in the middle, corner stones, and a slate or tiled hipped roof.
			H.D = 800;
			H.W = 1120;
			H.DoorY = 0.0;
			H.Hearth = 1;
			H.bQuoins = true;
			H.bVeranda = false;
			H.WinSpacing = 220.0;
			H.WinH = 140.0;
			switch (Style)
			{
			case EStyle::Colonial:
				H.Look = 0;
				H.Wall = Painted(EPaint::ColonialWall, false);
				StyleRoof(H, Style, 2);
				H.Roof = 2;
				H.bBalcony = true;
				H.bGrilles = true;
				break;
			case EStyle::Timber:
				H.Look = 3;
				H.Wall = Ashlar();
				H.Chimney = Ashlar();
				StyleRoof(H, Style, 2);
				H.Roof = 2;
				H.Pitch = 34.0;
				break;
			default:
				H.Look = 3;
				H.Wall = RedBrick();
				H.Chimney = RedBrick();
				H.Plinth = GreyAshlar();
				StyleRoof(H, Style, 2);
				H.Roof = 2;
				H.Pitch = 42.0;
				H.bShutters = false;
				break;
			}
		}
		break;
	}
	case EKind::Hovel:
	{
		// One low room for the poor: a door, a window or two, no chimney (the smoke finds its own way out of the thatch).
		StyleWalls(H, Style, 0);
		H.D = 500;
		H.W = 660;
		H.GroundH = 235;
		H.WallT = 22.0;
		H.DoorY = V == 0 ? -H.W * 0.18 : H.W * 0.18;
		H.DoorW = 110.0;
		H.DoorH = 200.0;
		H.WinW = 60.0;
		H.WinH = 70.0;
		H.Sill = 100.0;
		H.bBackWindows = false;
		H.bShutters = false;
		H.bGrilles = false;
		H.bLantern = false;
		H.Hearth = -1;
		H.Furnish = EFurnish::Cottage;
		H.Roof = 0;
		H.Floor = Surf(112, 92, 66, ESurf::Dirt); // a beaten earth floor
		H.Plinth = RubbleCol();
		switch (Style)
		{
		case EStyle::Colonial:
			if (V == 0)
			{
				// Boards under palm thatch.
				H.Look = 2;
				H.Wall = Tone(RawBoards(), 0.85f);
				H.RoofTop = PalmThatch();
				H.RoofUnder = ThatchUnder();
				H.RoofEdge = Tone(PalmThatch(), 0.8f);
				H.Pitch = 40.0;
				H.Overhang = 60.0;
				H.Verge = 30.0;
				H.RoofT = 28.0;
			}
			else
			{
				// Adobe: mud walls under a low roof of old tiles.
				H.Look = 0;
				H.Wall = Surf(178, 138, 100, ESurf::Plaster);
				H.WallT = 40.0;
				StyleRoof(H, Style, 2);
				H.Pitch = 18.0;
			}
			break;
		case EStyle::Timber:
			H.Look = V == 0 ? 0 : 2;
			H.Wall = V == 0 ? Surf(190, 176, 150, ESurf::Plaster) : Tone(RawBoards(), 0.8f); // wattle and daub, or rough boards
			StyleRoof(H, Style, 0);
			H.RoofTop = Tone(ThatchCol(), 0.82f);
			H.RoofEdge = Tone(ThatchCol(), 0.7f);
			break;
		default:
			// Logs (or field stones) under turf.
			H.Look = V == 0 ? 2 : 4;
			H.Wall = V == 0 ? TarBoards() : RubbleCol();
			H.WallIn = RawBoards();
			StyleRoof(H, Style, 0);
			break;
		}
		// Low, but not so low that its eaves hang over the door: 2.25 m clear under them.
		H.Overhang = FMath::Min(H.Overhang, 32.0);
		H.GroundH = 225.0 + H.Overhang * FMath::Tan(FMath::DegreesToRadians(H.Pitch));
		break;
	}
	case EKind::Mansion:
	{
		// The rich's: two tall storeys, a front five or six windows wide, the door in the middle under a fanlight, corner
		// stones and a hipped roof.
		StyleWalls(H, Style, 0);
		H.Storeys = 2;
		H.D = 1100;
		H.W = 1800;
		H.GroundH = 360;
		H.UpperH = 320;
		H.DoorY = 0.0;
		H.DoorW = 170.0;
		H.DoorH = 270.0;
		H.WinW = 100.0;
		H.WinH = 170.0;
		H.Sill = 85.0;
		H.WinSpacing = 240.0;
		H.Hearth = 0;
		H.HearthX = -150.0;
		H.Furnish = EFurnish::Parlour;
		H.bQuoins = true;
		H.Roof = 2;
		H.Floor = Floorboards();
		switch (Style)
		{
		case EStyle::Colonial:
			H.Look = 0;
			H.Wall = Whitewash();
			StyleRoof(H, Style, 1);
			H.Roof = 2;
			H.bBalcony = true;
			H.bVeranda = true;
			H.bShutters = true;
			H.bGrilles = true;
			H.Floor = Surf(168, 104, 72, ESurf::Ashlar);
			break;
		case EStyle::Timber:
			H.Look = 3;
			H.Wall = Surf(196, 184, 160, ESurf::Ashlar); // pale dressed stone
			H.Chimney = H.Wall;
			H.Plinth = GreyAshlar();
			StyleRoof(H, Style, 2);
			H.Roof = 2;
			H.Pitch = 32.0;
			H.bShutters = false;
			break;
		default:
			H.Look = 3;
			H.Wall = RedBrick();
			H.Chimney = RedBrick();
			H.Plinth = GreyAshlar();
			StyleRoof(H, Style, 2);
			H.Roof = 2;
			H.Pitch = 40.0;
			H.bShutters = false;
			break;
		}
		break;
	}
	case EKind::Townhouse:
	{
		StyleWalls(H, Style, 0);
		H.Storeys = 3;
		H.D = 1000;
		H.W = 620 + V * 30;
		H.GroundH = 320;
		H.UpperH = 270;
		H.Roof = 1;
		H.Pitch = 52.0;
		// (Windows in the side walls too: on a corner, or beside a yard, they show; against the house next door they do not.)
		H.DoorY = V == 0 ? -H.W * 0.18 : H.W * 0.18;
		H.Hearth = V == 0 ? 1 : 0;
		H.HearthX = 120.0;
		H.Furnish = EFurnish::Shop;
		H.WinSpacing = 200.0;
		switch (Style)
		{
		case EStyle::Colonial:
			StyleRoof(H, Style, V);
			H.Roof = V == 0 ? 3 : 2;
			H.bBalcony = true;
			H.bQuoins = V == 1;
			break;
		case EStyle::Timber:
			StyleRoof(H, Style, V == 0 ? 1 : 2);
			H.Pitch = 52.0;
			if (V == 1)
			{
				H.Look = 3;
				H.Wall = RedBrick();
				H.Chimney = RedBrick();
				H.bOculus = true;
			}
			break;
		default:
			StyleRoof(H, Style, V == 0 ? 2 : 1);
			H.Pitch = 55.0;
			if (V == 0)
			{
				H.Look = 3;
				H.Wall = Surf(140, 74, 56, ESurf::Ashlar); // brick, Dutch fashion
				H.bSteppedGable = true;
				H.Verge = 10.0;
			}
			else
			{
				H.bOculus = true;
			}
			break;
		}
		if (V == 2)
		{
			// A merchant's: dressed stone (white stucco in the warm lands), corner stones, and the roof hidden behind a
			// parapet (a stepped gable of grey stone in the north).
			H.W = 760;
			H.bQuoins = true;
			H.bOculus = false;
			H.WinH = 150.0;
			switch (Style)
			{
			case EStyle::Colonial:
				H.Look = 0;
				H.Wall = Whitewash();
				H.Roof = 3;
				H.bBalcony = true;
				break;
			case EStyle::Timber:
				H.Look = 3;
				H.Wall = Surf(196, 184, 160, ESurf::Ashlar);
				H.Chimney = H.Wall;
				StyleRoof(H, Style, 2); // (a low hipped roof of slate: flat ones do not last in the rain)
				H.Roof = 2;
				H.Pitch = 34.0;
				break;
			default:
				H.Look = 3;
				H.Wall = GreyAshlar();
				H.Chimney = GreyAshlar();
				StyleRoof(H, Style, 2);
				H.Roof = 1;
				H.Pitch = 55.0;
				H.bSteppedGable = true;
				H.Verge = 10.0;
				break;
			}
		}
		break;
	}
	case EKind::Tavern:
	{
		StyleWalls(H, Style, 0);
		StyleRoof(H, Style, Style == EStyle::Northern ? 1 : 1);
		H.Storeys = 2;
		H.D = 920;
		H.W = 1320;
		H.GroundH = 340;
		H.UpperH = 280;
		H.DoorY = -H.W * 0.12;
		H.DoorW = 150.0;
		H.Hearth = 0;
		H.HearthX = -100.0;
		H.Furnish = EFurnish::Tavern;
		H.bSign = true;
		H.Roof = Style == EStyle::Colonial ? 2 : 0;
		H.bVeranda = Style == EStyle::Colonial;
		H.Floor = Flags();
		break;
	}
	case EKind::Warehouse:
	{
		StyleWalls(H, Style, 0);
		StyleRoof(H, Style, Style == EStyle::Timber ? 1 : (Style == EStyle::Northern ? 1 : 0));
		switch (Style)
		{
		case EStyle::Colonial: H.Look = 0; H.Wall = Whitewash(); H.Roof = 2; break;
		case EStyle::Timber: H.Look = 4; H.Wall = RubbleCol(); H.Roof = 0; break;
		default: H.Look = 2; H.Wall = TarBoards(); H.Roof = 0; break;
		}
		H.Storeys = 1;
		H.D = 1000;
		H.W = 1600;
		H.GroundH = 620;
		H.DoorType = FOpening::BigDoor;
		H.DoorW = 320.0;
		H.DoorH = 420.0;
		H.Sill = 330.0;
		H.WinW = 70.0;
		H.WinH = 90.0;
		H.WinSpacing = 320.0;
		H.bShutters = false;
		H.bGrilles = true;
		H.bFrontWindows = false;
		H.Furnish = EFurnish::Warehouse;
		H.bHoist = true;
		H.Floor = Floorboards();
		H.Pitch = FMath::Min(H.Pitch, 40.0);
		break;
	}
	case EKind::Barracks:
	{
		H.Style = EStyle::Timber;
		H.Look = 3;
		H.Wall = GreyAshlar();
		H.WallIn = PlasterIn();
		H.Plinth = GreyAshlar();
		H.Chimney = GreyAshlar();
		StyleRoof(H, EStyle::Timber, 2);
		H.D = 800;
		H.W = 1400;
		H.GroundH = 320;
		H.Roof = 0;
		H.DoorY = 0.0;
		H.Hearth = 1;
		H.HearthX = -60.0;
		H.Furnish = EFurnish::Barracks;
		H.bShutters = false;
		H.Floor = Flags();
		break;
	}
	default:
		break;
	}
	LocalVariant(H, Kind, Style, V);
	return H;
}

/**
 * The further variants of the cottage (3-5), the house (3-4) and the hovel (2): built of what is at hand in other places
 * of the same climate. Temperate: cob or rubble under thatch, brick under tiles; rubble under slate, brick (a house).
 * The north: rubble under turf, logs under shingles, Dutch brick under tiles. The warm lands: adobe under a flat roof,
 * coral stone under tiles, boards under palm thatch.
 */
void LocalVariant(FHouse& H, EKind Kind, EStyle Style, int32 V)
{
	const bool bCottage = Kind == EKind::Cottage && V >= 3, bHouse = Kind == EKind::House && V >= 3, bHovel = Kind == EKind::Hovel && V >= 2;
	if (!bCottage && !bHouse && !bHovel)
	{
		return;
	}
	const int32 Pick = bCottage || bHouse ? V - 3 : 0;
	H.bVeranda = false;
	H.bBalcony = false;
	H.bQuoins = false;
	auto Tiles = [&H, Style](int32 i)
	{
		H.RoofTop = ClayTiles(i);
		H.RoofUnder = Rafters();
		H.RoofEdge = Tone(ClayTiles(i), 0.85f);
		H.Pitch = Style == EStyle::Colonial ? 24.0 : 44.0;
		H.Overhang = 40.0;
		H.Verge = 30.0;
		H.RoofT = 14.0;
	};
	auto Slate = [&H]()
	{
		H.RoofTop = SlateCol();
		H.RoofUnder = Rafters();
		H.RoofEdge = Rafters();
		H.Pitch = 38.0;
		H.Overhang = 35.0;
		H.Verge = 25.0;
		H.RoofT = 14.0;
	};
	const FColor Adobe = Surf(186, 146, 104, ESurf::Plaster), Coral = Surf(216, 208, 188, ESurf::Rubble);
	switch (Style)
	{
	case EStyle::Timber:
		if (bHovel || (bCottage && Pick == 1))
		{
			H.Look = 4;
			H.Wall = Tone(RubbleCol(), bHovel ? 0.85f : 1.0f);
			H.Chimney = RubbleCol();
			StyleRoof(H, Style, 0);
		}
		else if (bCottage && Pick == 0)
		{
			// Cob: thick earth walls, limewashed.
			H.Look = 0;
			H.Wall = Surf(222, 208, 178, ESurf::Plaster);
			H.WallT = 50.0;
			StyleRoof(H, Style, 0);
		}
		else if ((bCottage && Pick == 2) || (bHouse && Pick == 1))
		{
			H.Look = 3;
			H.Wall = RedBrick();
			H.Chimney = RedBrick();
			Tiles(bHouse ? 0 : 1);
			H.bQuoins = bHouse;
		}
		else
		{
			H.Look = 4;
			H.Wall = RubbleCol();
			H.Chimney = RubbleCol();
			Slate();
		}
		break;
	case EStyle::Northern:
		if (bHovel || (bCottage && Pick == 0) || (bHouse && Pick == 0))
		{
			H.Look = 4;
			H.Wall = Tone(RubbleCol(), 0.9f);
			H.Chimney = RubbleCol();
			if (bHouse)
			{
				Slate();
			}
			else
			{
				StyleRoof(H, Style, 0);
			}
		}
		else if ((bCottage && Pick == 1) || (bHouse && Pick == 1))
		{
			H.Look = 2;
			H.Wall = TarBoards();
			H.WallIn = RawBoards();
			StyleRoof(H, Style, 1);
		}
		else
		{
			// Brick, Dutch fashion.
			H.Look = 3;
			H.Wall = Surf(140, 74, 56, ESurf::Ashlar);
			H.Chimney = H.Wall;
			Tiles(1);
			H.Pitch = 50.0;
		}
		break;
	default:
		if (bHovel || (bCottage && Pick == 0) || (bHouse && Pick == 0))
		{
			// Adobe: thick mud-brick walls under a flat roof behind a low parapet.
			H.Look = 0;
			H.Wall = Adobe;
			H.WallT = 45.0;
			H.Roof = 3;
			H.bShutters = !bHovel;
		}
		else if ((bCottage && Pick == 1) || (bHouse && Pick == 1))
		{
			// Coral stone, cut from the reef, under a hipped roof of tiles.
			H.Look = 4;
			H.Wall = Coral;
			H.Chimney = Whitewash();
			Tiles(2);
			H.Roof = 2;
			H.bShutters = true;
			H.bBalcony = bHouse;
		}
		else
		{
			// Boards under palm thatch.
			H.Look = 2;
			H.Wall = RawBoards();
			H.RoofTop = PalmThatch();
			H.RoofUnder = ThatchUnder();
			H.RoofEdge = Tone(PalmThatch(), 0.8f);
			H.Pitch = 42.0;
			H.Overhang = 70.0;
			H.RoofT = 30.0;
			H.Hearth = -1;
			H.WallT = 20.0;
		}
		break;
	}
	if (bHovel)
	{
		// (Low, but not so low that its eaves hang over the door.)
		H.Overhang = FMath::Min(H.Overhang, 32.0);
		H.GroundH = 225.0 + (H.Roof == 3 ? 0.0 : H.Overhang * FMath::Tan(FMath::DegreesToRadians(H.Pitch)));
	}
}

/** What a house's walls are made of, from how it is built. */
EStuff StuffOf(const FHouse& H)
{
	switch (H.Look)
	{
	case 1: return EStuff::Frame;
	case 2: return H.Style == EStyle::Colonial ? EStuff::Boards : EStuff::Logs;
	case 3: return IsBrick(H.Wall) ? EStuff::Brick : EStuff::Dressed;
	case 4: return EStuff::Rubble;
	default:
		if (H.Style == EStyle::Colonial)
		{
			return H.WallT >= 40.0 ? EStuff::Adobe : EStuff::Stucco;
		}
		return EStuff::Cob; // (cob, or wattle and daub)
	}
}

/** The nave of a chapel or church: a tall hall with its gable to the street, the door in it, pews and an altar. */
FHouse MakeNave(EStyle Style, bool bChurch)
{
	FHouse H;
	H.Style = Style;
	H.Seed = bChurch ? 911u : 577u;
	H.Roof = 1;
	H.Storeys = 1;
	H.D = bChurch ? 2200 : 1400;
	H.W = bChurch ? 1100 : 780;
	H.GroundH = bChurch ? 850 : 600;
	H.WallT = bChurch ? 60 : 45;
	H.DoorW = bChurch ? 170 : 150;
	H.DoorH = bChurch ? 320 : 270;
	H.bFrontWindows = false;
	H.bBackWindows = false;
	H.bSideWindows = false;
	H.TallWinH = bChurch ? 420 : 280;
	H.WinW = bChurch ? 120 : 90;
	H.Sill = bChurch ? 160 : 120;
	H.WinSpacing = bChurch ? 400 : 320;
	H.Furnish = bChurch ? EFurnish::Church : EFurnish::Chapel;
	H.Floor = Flags();
	H.bLantern = false;
	H.bTieBeams = true;
	switch (Style)
	{
	case EStyle::Colonial:
		H.Look = 0;
		H.Wall = Whitewash();
		H.WallIn = Whitewash();
		H.Plinth = Surf(150, 140, 124, ESurf::Rubble);
		StyleRoof(H, Style, 0);
		H.bQuoins = true;
		break;
	case EStyle::Timber:
		H.Look = bChurch ? 3 : 4;
		H.Wall = bChurch ? GreyAshlar() : RubbleCol();
		H.WallIn = PlasterIn();
		StyleRoof(H, Style, 2);
		H.bQuoins = !bChurch;
		break;
	default:
		H.Look = 2;
		H.Wall = WhiteBoards();
		H.WallIn = RawBoards();
		H.Plinth = GreyAshlar();
		StyleRoof(H, Style, 1);
		H.Pitch = 52.0;
		break;
	}
	return H;
}

/** Moves everything added since the marks (vertices, boxes, hulls) by Offset. */
struct FMark
{
	int32 V = 0, B = 0, Hl = 0;
};
FMark MarkOf(const FKit& K)
{
	return { K.S.Positions.Num(), K.Model.Boxes.Num(), K.Model.ConvexHulls.Num() };
}
void ShiftSince(FKit& K, const FMark& M, const FVector& Offset)
{
	for (int32 i = M.V; i < K.S.Positions.Num(); ++i)
	{
		K.S.Positions[i] += FVector3f(Offset);
	}
	for (int32 i = M.B; i < K.Model.Boxes.Num(); ++i)
	{
		K.Model.Boxes[i] = K.Model.Boxes[i].ShiftBy(Offset);
	}
	for (int32 i = M.Hl; i < K.Model.ConvexHulls.Num(); ++i)
	{
		for (FVector& P : K.Model.ConvexHulls[i])
		{
			P += Offset;
		}
	}
}

constexpr double TowerSize = 560.0;
constexpr double TowerH = 2100.0;

/** The church: the nave with a tower at its front (and a spire), or the chapel with a bell turret on its gable. */
void BuildChurch(FKit& K, EStyle Style, bool bChurch)
{
	const FHouse N = MakeNave(Style, bChurch);
	const FMark M = MarkOf(K);
	BuildHouse(K, N);
	const double Hx = N.D * 0.5, Top = N.WallTop();
	const double Zr = N.RidgeZ();
	if (!bChurch)
	{
		// A bell turret over the front gable: two posts or a pierced wall with the bell in it.
		const double Zb = Zr - 30.0;
		const FColor Fr = Style == EStyle::Colonial ? Whitewash() : (Style == EStyle::Northern ? WhiteBoards() : Ashlar());
		if (Style == EStyle::Colonial)
		{
			// An espadana: the front wall carried up above the roof with an arch for the bell.
			K.Box(FVector(Hx - N.WallT, -110, Zb), FVector(Hx, -40, Zb + 260), Fr);
			K.Box(FVector(Hx - N.WallT, 40, Zb), FVector(Hx, 110, Zb + 260), Fr);
			K.Box(FVector(Hx - N.WallT, -110, Zb + 200), FVector(Hx, 110, Zb + 260), Fr);
			K.Box(FVector(Hx - N.WallT, -40, Zb - 60), FVector(Hx, 40, Zb + 20), Fr);
			K.Tri(FVector(Hx, -110, Zb + 260), FVector(Hx, 110, Zb + 260), FVector(Hx, 0, Zb + 330), FVector(1, 0, 0), Fr);
			K.Tri(FVector(Hx - N.WallT, -110, Zb + 260), FVector(Hx - N.WallT, 110, Zb + 260), FVector(Hx - N.WallT, 0, Zb + 330), FVector(-1, 0, 0), Fr);
			K.Cyl(FVector(Hx - N.WallT * 0.5, 0, Zb + 100), FQuat::Identity, 34, 18, 60, 12, Surf(170, 130, 60, ESurf::Iron), true, true);
		}
		else
		{
			const double X0 = Hx - 140.0, X1 = Hx - 40.0;
			K.Box(FVector(X0, -60, Zb - 40), FVector(X1, 60, Zb + 20), Fr);
			for (int32 c = 0; c < 4; ++c)
			{
				const double X = (c & 1) ? X1 - 12 : X0, Y = (c & 2) ? 48.0 : -60.0;
				K.Box(FVector(X, Y, Zb + 20), FVector(X + 12, Y + 12, Zb + 170), Fr);
			}
			K.Cyl(FVector((X0 + X1) * 0.5, 0, Zb + 60), FQuat::Identity, 28, 15, 50, 12, Surf(170, 130, 60, ESurf::Iron), true, true);
			FHouse Cap = N;
			FRoofShape R;
			R.X0 = X0 - 10;
			R.X1 = X1 + 10;
			R.Y0 = -70;
			R.Y1 = 70;
			R.Ze = Zb + 170;
			R.RidgeAxis = 0;
			R.Pitch = 55;
			R.Hip = 1.0;
			R.Overhang = 20;
			R.T = 8;
			Roof(K, R, N.RoofTop, Rafters(), Rafters(), false);
		}
		return;
	}
	// The church: the nave moves back so the tower stands in front of its door, all of it round the origin.
	ShiftSince(K, M, FVector(-TowerSize * 0.5, 0, 0));
	const double Tx0 = Hx - TowerSize * 0.5, Tx1 = Tx0 + TowerSize; // the tower, against the nave's front
	const double Hy = TowerSize * 0.5, T = 70.0;
	FHouse TS = N;
	TS.WallT = T;
	TS.D = TowerSize;
	TS.W = TowerSize;
	const FWallLook L = N.Look == 2 ? FWallLook{ N.Wall, RawBoards(), Wood() } : FWallLook{ N.Wall, N.WallIn, N.Wall };
	{
		const FColor Cols[6] = { N.Plinth, N.Plinth, N.Plinth, N.Plinth, N.Plinth, N.Floor };
		K.Box(FVector(Tx0, -Hy - 8, -300), FVector(Tx1 + 8, Hy + 8, 0), Cols, 16);
		K.Collide(FVector(Tx0, -Hy - 8, -300), FVector(Tx1 + 8, Hy + 8, 0));
	}
	FWallDef Wf;
	Wf.Axis = 1; Wf.Plane = Tx1; Wf.Sign = 1; Wf.A0 = -Hy; Wf.A1 = Hy;
	FOpening Door;
	Door.A0 = -N.DoorW * 0.5;
	Door.A1 = N.DoorW * 0.5;
	Door.Z1 = N.DoorH;
	Door.Type = FOpening::Door;
	Wf.Ops.Add(Door);
	// Belfry openings near the top, on all four sides.
	const double Zb0 = TowerH - 420.0, Zb1 = TowerH - 160.0;
	FOpening Bel;
	Bel.A0 = -80;
	Bel.A1 = 80;
	Bel.Z0 = Zb0;
	Bel.Z1 = Zb1;
	Bel.Type = FOpening::Arch;
	Wf.Ops.Add(Bel);
	FWallDef Ws[2];
	for (int32 s = 0; s < 2; ++s)
	{
		Ws[s].Axis = 0;
		Ws[s].Plane = s == 0 ? -Hy : Hy;
		Ws[s].Sign = s == 0 ? -1 : 1;
		Ws[s].A0 = Tx0;
		Ws[s].A1 = Tx1 - T;
		FOpening B2 = Bel;
		B2.A0 = (Tx0 + Tx1) * 0.5 - 80 - T * 0.5;
		B2.A1 = B2.A0 + 160;
		Ws[s].Ops.Add(B2);
	}
	Wall(K, 1, Tx1, 1, T, -Hy, Hy, 0, TowerH, Wf.Ops, L, true, true);
	WallCollision(K, 1, Tx1, 1, T, -Hy, Hy, 0, TowerH, Wf.Ops);
	for (const FOpening& O : Wf.Ops)
	{
		Dress(K, Wf, O, TS);
	}
	for (int32 s = 0; s < 2; ++s)
	{
		Wall(K, 0, Ws[s].Plane, Ws[s].Sign, T, Ws[s].A0, Ws[s].A1, 0, TowerH, Ws[s].Ops, L, true, true);
		WallCollision(K, 0, Ws[s].Plane, Ws[s].Sign, T, Ws[s].A0, Ws[s].A1, 0, TowerH, Ws[s].Ops);
		for (const FOpening& O : Ws[s].Ops)
		{
			Dress(K, Ws[s], O, TS);
		}
	}
	// (The tower's back is the nave's front wall, with the nave's door in it. Above the nave's roof it has a wall of its own.)
	{
		FWallDef Wb;
		Wb.Axis = 1; Wb.Plane = Tx0; Wb.Sign = -1; Wb.A0 = -Hy; Wb.A1 = Hy;
		FOpening B3 = Bel;
		Wb.Ops.Add(B3);
		Wall(K, 1, Tx0, -1, T, -Hy, Hy, Zr - 40.0, TowerH, Wb.Ops, L, true, true);
		for (const FOpening& O : Wb.Ops)
		{
			Dress(K, Wb, O, TS);
		}
		K.Collide(FVector(Tx0, -Hy, Zr - 40.0), FVector(Tx0 + T, Hy, TowerH));
	}
	// The tower's ceiling over its porch, the floor of the belfry, and the bell.
	K.Box(FVector(Tx0, -Hy + T, 520), FVector(Tx1 - T, Hy - T, 545), Boards(), 32);
	K.Collide(FVector(Tx0, -Hy + T, 520), FVector(Tx1 - T, Hy - T, Zb0));
	K.Box(FVector(Tx0 + T, -Hy + T, Zb0 - 20), FVector(Tx1 - T, Hy - T, Zb0), Boards());
	K.Box(FVector((Tx0 + Tx1) * 0.5 - 10, -Hy + T, Zb1 - 30), FVector((Tx0 + Tx1) * 0.5 + 10, Hy - T, Zb1 - 10), Oak());
	K.Cyl(FVector((Tx0 + Tx1) * 0.5, 0, Zb0 + 60), FQuat::Identity, 55, 28, 110, 16, Surf(170, 130, 60, ESurf::Iron), true, true);
	// A lantern by the door, and the top: a spire, or a low tiled cap with a lantern on it.
	WallLantern(K, FFrame(FVector(Tx1, N.DoorW * 0.5 + 50.0, 200.0), 0.0));
	if (Style == EStyle::Colonial)
	{
		K.Box(FVector(Tx0 - 10, -Hy - 10, TowerH), FVector(Tx1 + 10, Hy + 10, TowerH + 30), Ashlar());
		FRoofShape R;
		R.X0 = Tx0;
		R.X1 = Tx1;
		R.Y0 = -Hy;
		R.Y1 = Hy;
		R.Ze = TowerH + 30;
		R.RidgeAxis = 0;
		R.Pitch = 30.0;
		R.Hip = 1.0;
		R.Overhang = 30.0;
		R.T = 14.0;
		const double Zc = Roof(K, R, ClayTiles(2), Rafters(), Rafters(), true);
		K.Cyl(FVector((Tx0 + Tx1) * 0.5, 0, Zc - 20), FQuat::Identity, 50, 50, 120, 8, Whitewash(), false, false, 0.0, false);
		K.Cyl(FVector((Tx0 + Tx1) * 0.5, 0, Zc + 100), FQuat::Identity, 62, 4, 110, 8, ClayTiles(2), false, false, 0.0, false);
		Cross(K, FFrame(FVector((Tx0 + Tx1) * 0.5, 0, Zc + 260), 0.0), 70.0);
	}
	else
	{
		if (Style == EStyle::Timber)
		{
			// Battlements round the top, and a slender spire inside them.
			for (int32 e = 0; e < 4; ++e)
			{
				for (int32 m = 0; m < 4; ++m)
				{
					const double a = -Hy + 20.0 + m * (TowerSize - 40.0) / 3.0;
					FVector Mn, Mx;
					switch (e)
					{
					case 0: Mn = FVector(Tx1 - 40, a - 30, TowerH); Mx = FVector(Tx1, a + 30, TowerH + 80); break;
					case 1: Mn = FVector(Tx0, a - 30, TowerH); Mx = FVector(Tx0 + 40, a + 30, TowerH + 80); break;
					case 2: Mn = FVector(Tx0 + 20.0 + m * (TowerSize - 40.0) / 3.0 - 30, -Hy, TowerH); Mx = Mn + FVector(60, 40, 80); break;
					default: Mn = FVector(Tx0 + 20.0 + m * (TowerSize - 40.0) / 3.0 - 30, Hy - 40, TowerH); Mx = Mn + FVector(60, 40, 80); break;
					}
					K.Box(Mn, Mx, N.Wall);
				}
			}
			K.Box(FVector(Tx0, -Hy, TowerH - 20), FVector(Tx1, Hy, TowerH), N.Wall, 16);
		}
		const double Sb = Style == EStyle::Timber ? 360.0 : TowerSize + 40.0;
		const double Mid = (Tx0 + Tx1) * 0.5;
		const double Zs = Style == EStyle::Timber ? TowerH : TowerH - 10.0;
		const FColor Sp = Style == EStyle::Timber ? SlateCol() : WoodShingles();
		K.Cyl(FVector(Mid, 0, Zs), FQuat(FVector::UpVector, PI / 8.0), Sb * 0.62, 3.0, Style == EStyle::Timber ? 1300.0 : 1500.0, 8, Sp, false, true, 0.0, false);
		const double Ztip = Zs + (Style == EStyle::Timber ? 1300.0 : 1500.0);
		K.Box(FVector(Mid - 2, -2, Ztip - 10), FVector(Mid + 2, 2, Ztip + 120), IronCol());
		K.Box(FVector(Mid - 2, -30, Ztip + 60), FVector(Mid + 2, 30, Ztip + 64), IronCol());
		K.Hull({ FVector(Tx0, -Hy, Zs), FVector(Tx1, -Hy, Zs), FVector(Tx0, Hy, Zs), FVector(Tx1, Hy, Zs), FVector(Mid, 0, Ztip) });
	}
	K.Collide(FVector(Tx0, -Hy, Zb1), FVector(Tx1, Hy, TowerH + 30));
}

// ---------------------------------------------------------------------------------------------------------
// The windmill
// ---------------------------------------------------------------------------------------------------------

constexpr double MillR0 = 360.0, MillR1 = 250.0, MillH = 950.0;

/**
 * A tower mill: an eight-sided tapering tower (stone, whitewashed or boarded), a door, the millstones inside, a cap and
 * four sails on the front (+X).
 */
void BuildWindmill(FKit& K, EStyle Style)
{
	const int32 Sides = 8;
	const double T = 50.0;
	const FColor Out = Style == EStyle::Colonial ? Whitewash() : (Style == EStyle::Timber ? Surf(66, 58, 52, ESurf::Rubble) : TarBoards());
	const FColor In = Style == EStyle::Northern ? RawBoards() : PlasterIn();
	// Its floor and plinth.
	K.Cyl(FVector(0, 0, -300), FQuat(FVector::UpVector, PI / Sides), MillR0 / FMath::Cos(PI / Sides) + 10.0, MillR0 / FMath::Cos(PI / Sides) + 10.0, 300.0, Sides,
		Style == EStyle::Northern ? GreyAshlar() : Floorboards(), true, false, 0.0, false);
	K.Hull([&]()
	{
		TArray<FVector> P;
		for (int32 i = 0; i < Sides; ++i)
		{
			const double A = PI / Sides + 2.0 * PI * i / Sides;
			const double R = MillR0 / FMath::Cos(PI / Sides) + 10.0;
			P.Add(FVector(FMath::Cos(A) * R, FMath::Sin(A) * R, -300));
			P.Add(FVector(FMath::Cos(A) * R, FMath::Sin(A) * R, 0));
		}
		return P;
	}());
	// The walls: eight tapering panels, each a slab; the one facing +X has the door.
	const double DoorW = 130.0, DoorH = 230.0;
	for (int32 i = 0; i < Sides; ++i)
	{
		const double A = 2.0 * PI * i / Sides;
		const FVector Nrm(FMath::Cos(A), FMath::Sin(A), 0.0);
		const FVector Side(-Nrm.Y, Nrm.X, 0.0);
		const double Lean = FMath::Atan2(MillR0 - MillR1, MillH);
		auto Pt = [&](double S, double Zf, double Depth)
		{
			// S across the panel (-1..1), Zf up it (0..1), Depth in from its face.
			const double R = FMath::Lerp(MillR0, MillR1, Zf) - Depth;
			const double Half = R * FMath::Tan(PI / Sides);
			return Nrm * R + Side * (S * Half) + FVector(0, 0, Zf * MillH);
		};
		const FVector FaceN = (Nrm + FVector(0, 0, FMath::Tan(Lean))).GetSafeNormal();
		auto Panel = [&](double S0, double S1, double Z0, double Z1, bool bReveals)
		{
			K.Quad(Pt(S0, Z0, 0), Pt(S1, Z0, 0), Pt(S1, Z1, 0), Pt(S0, Z1, 0), FaceN, Out);
			K.Quad(Pt(S0, Z0, T), Pt(S1, Z0, T), Pt(S1, Z1, T), Pt(S0, Z1, T), -FaceN, In);
			if (bReveals)
			{
				K.Quad(Pt(S0, Z0, 0), Pt(S0, Z1, 0), Pt(S0, Z1, T), Pt(S0, Z0, T), Side, Out);
				K.Quad(Pt(S1, Z0, 0), Pt(S1, Z1, 0), Pt(S1, Z1, T), Pt(S1, Z0, T), -Side, Out);
			}
		};
		if (i == 0)
		{
			const double Hw = MillR0 * FMath::Tan(PI / Sides);
			const double Sd = DoorW * 0.5 / Hw, Zd = DoorH / MillH;
			Panel(-1, -Sd, 0, 1, false);
			Panel(Sd, 1, 0, 1, false);
			Panel(-Sd, Sd, Zd, 1, false);
			K.Quad(Pt(-Sd, 0, 0), Pt(-Sd, Zd, 0), Pt(-Sd, Zd, T), Pt(-Sd, 0, T), Side, Out);
			K.Quad(Pt(Sd, 0, 0), Pt(Sd, Zd, 0), Pt(Sd, Zd, T), Pt(Sd, 0, T), -Side, Out);
			K.Quad(Pt(-Sd, Zd, 0), Pt(Sd, Zd, 0), Pt(Sd, Zd, T), Pt(-Sd, Zd, T), FVector(0, 0, -1), Out);
			// The wall either side of the door, for collision.
			K.Hull({ Pt(-1, 0, 0), Pt(-Sd, 0, 0), Pt(-1, 0, T), Pt(-Sd, 0, T), Pt(-1, 1, 0), Pt(-Sd, 1, 0), Pt(-1, 1, T), Pt(-Sd, 1, T) });
			K.Hull({ Pt(Sd, 0, 0), Pt(1, 0, 0), Pt(Sd, 0, T), Pt(1, 0, T), Pt(Sd, 1, 0), Pt(1, 1, 0), Pt(Sd, 1, T), Pt(1, 1, T) });
			K.Hull({ Pt(-Sd, Zd, 0), Pt(Sd, Zd, 0), Pt(-Sd, Zd, T), Pt(Sd, Zd, T), Pt(-Sd, 1, 0), Pt(Sd, 1, 0), Pt(-Sd, 1, T), Pt(Sd, 1, T) });
			// Its door, open inwards, and a frame.
			const FFrame F(Pt(-Sd, 0, T), FMath::RadiansToDegrees(A));
			K.Piece(F, FVector(-(DoorW - 6), 0, 2), FVector(0, 6, DoorH - 3), Style == EStyle::Timber ? As(DarkWood(), ESurf::Planks) : Painted(EPaint::Shutters, true));
		}
		else
		{
			Panel(-1, 1, 0, 1, false);
			K.Hull({ Pt(-1, 0, 0), Pt(1, 0, 0), Pt(-1, 0, T), Pt(1, 0, T), Pt(-1, 1, 0), Pt(1, 1, 0), Pt(-1, 1, T), Pt(1, 1, T) });
			if (i == 2 || i == 5)
			{
				// A small window high up (painted on: dark glass).
				K.Quad(Pt(-0.18, 0.55, -1), Pt(0.18, 0.55, -1), Pt(0.18, 0.68, -1), Pt(-0.18, 0.68, -1), FaceN, Surf(54, 66, 72, ESurf::Glass));
			}
		}
		// The top of the wall.
		K.Quad(Pt(-1, 1, 0), Pt(1, 1, 0), Pt(1, 1, T), Pt(-1, 1, T), FVector::UpVector, Out);
	}
	// A floor above the ground floor (closing off the tower), the cap, the sails.
	const double Ri = MillR1 + (MillR0 - MillR1) * 0.6 - T;
	K.Cyl(FVector(0, 0, 330), FQuat(FVector::UpVector, PI / Sides), Ri, Ri, 20, Sides, Boards(), false, true, 0.0, false);
	K.Collide(FVector(-Ri * 0.7, -Ri * 0.7, 330), FVector(Ri * 0.7, Ri * 0.7, MillH));
	const FColor CapCol = Style == EStyle::Colonial ? ThatchCol() : (Style == EStyle::Timber ? Surf(226, 222, 210, ESurf::Planks) : WoodShingles());
	K.Cyl(FVector(0, 0, MillH - 10), FQuat::Identity, MillR1 + 40, MillR1 * 0.25, Style == EStyle::Colonial ? 330.0 : 270.0, 12, CapCol, true, true, 0.0, Style != EStyle::Timber);
	const double Zh = MillH + 90.0;
	const FVector Hub(MillR1 + 70.0, 0, Zh);
	K.Rod(FVector(MillR1 - 40.0, 0, Zh), Hub, 22, 8, Oak());
	const FColor SailCol = Linen();
	for (int32 s = 0; s < 4; ++s)
	{
		const double A = PI * 0.25 + s * PI * 0.5;
		const FVector Dir(0, FMath::Cos(A), FMath::Sin(A));
		const FVector Across(0, -Dir.Z, Dir.Y);
		const double L = 820.0;
		K.Beam(Hub + Dir * 20.0, Hub + Dir * L, 14.0, 14.0, Oak());
		// A lattice of bars with a sail cloth half drawn over it.
		const FVector Off(16.0, 0, 0);
		for (double t = 0.22; t <= 1.0; t += 0.1)
		{
			K.Beam(Hub + Off + Dir * (L * t), Hub + Off + Dir * (L * t) + Across * 170.0, 6.0, 5.0, Wood());
		}
		K.Beam(Hub + Off + Dir * (L * 0.2) + Across * 170.0, Hub + Off + Dir * L + Across * 170.0, 6.0, 6.0, Wood());
		const FVector P0 = Hub + Off + FVector(4, 0, 0) + Dir * (L * 0.22), P1 = Hub + Off + FVector(4, 0, 0) + Dir * (L * 0.98);
		const FVector Pts[4] = { P0, P1, P1 + Across * 150.0, P0 + Across * 150.0 };
		K.PolyBoth(Pts, FVector(1, 0, 0), SailCol);
	}
	// Inside: the millstones.
	FRoom R;
	R.X0 = -MillR0 * 0.6;
	R.X1 = MillR0 * 0.6;
	R.Y0 = -MillR0 * 0.6;
	R.Y1 = MillR0 * 0.6;
	R.Ceiling = 330.0;
	R.Seed = 33u + uint32(Style);
	Furnish(K, EFurnish::Mill, R);
	WallLantern(K, FFrame(FVector(MillR0 - 12.0, DoorW * 0.5 + 40.0, 190.0), 0.0));
}

// ---------------------------------------------------------------------------------------------------------
// The catalogue
// ---------------------------------------------------------------------------------------------------------

const TCHAR* KindName(EKind K)
{
	static const TCHAR* Names[] = { TEXT("Cottage"), TEXT("House"), TEXT("Townhouse"), TEXT("Tavern"), TEXT("Chapel"), TEXT("Church"), TEXT("Warehouse"),
		TEXT("Windmill"), TEXT("Barracks"), TEXT("FortWall"), TEXT("FortBastion"), TEXT("FortGate"), TEXT("FortStairs"), TEXT("Cannon"), TEXT("Flagpole"),
		TEXT("Pier"), TEXT("PierHead"), TEXT("Quay"), TEXT("Stall"), TEXT("Well"), TEXT("LaneCobble"), TEXT("LaneDirt"), TEXT("Fence"), TEXT("Picket"),
		TEXT("StoneWall"), TEXT("Barrels"), TEXT("Crates"), TEXT("Cart"), TEXT("Haystack"), TEXT("Steps"), TEXT("Plaza"), TEXT("Hovel"), TEXT("Mansion"),
		TEXT("PierRamp"), TEXT("Wattle"), TEXT("Pump"), TEXT("Shed"), TEXT("Woodpile"), TEXT("VegBed") };
	static_assert(UE_ARRAY_COUNT(Names) == int32(EKind::Count), "a name for every kind");
	return Names[int32(K)];
}

/** The far stand-ins and the footprint of a house. */
void HouseInfo(const FHouse& H, FMeshDef& D)
{
	const double Hx = H.D * 0.5, Hy = H.W * 0.5;
	D.Foot = FBox2D(FVector2D(-Hx - 8, -Hy - 8), FVector2D(Hx + 8 + H.VerandaDepth(), Hy + 8));
	D.Height = float(H.RidgeZ() + (H.Hearth >= 0 ? 90.0 : 0.0));
	D.Door = FVector(Hx + H.VerandaDepth() + 30.0, H.DoorY, 0.0);
	D.bDoor = true;
	D.bBuilding = true;
	const double Top = H.WallTop();
	FFarPart Body;
	Body.Shape = 0;
	Body.Local = FTransform(FQuat::Identity, FVector(0, 0, 0), FVector(H.D / 100.0, H.W / 100.0, (Top + (H.Roof == 3 ? 100.0 : 0.0)) / 100.0));
	Body.Color = FarCol(H.Wall);
	Body.Windows = 1.f;
	D.Far.Add(Body);
	if (H.Roof != 3)
	{
		const double Tan = FMath::Tan(FMath::DegreesToRadians(H.Pitch));
		const int32 Rax = H.RidgeAxis();
		const double Ov = H.Overhang;
		const double Along = (Rax == 1 ? H.W : H.D) + (H.Roof == 2 ? 2.0 * Ov : 2.0 * H.Verge);
		const double Across = (Rax == 1 ? H.D : H.W) + 2.0 * Ov;
		FFarPart Roof;
		Roof.Shape = 1;
		Roof.Local = FTransform(FQuat(FVector::UpVector, Rax == 1 ? PI * 0.5 : 0.0), FVector(0, 0, Top - Ov * Tan),
			FVector(Along / 100.0, Across / 100.0, (H.RidgeZ() - Top + Ov * Tan) / 100.0));
		Roof.Color = FarCol(H.RoofTop);
		D.Far.Add(Roof);
	}
}

/** Who lives in a house of that kind, style and variant. */
EWealth WealthOf(EKind Kind, EStyle Style, int32 V)
{
	switch (Kind)
	{
	case EKind::Hovel: return EWealth::Poor;
	case EKind::Cottage: return Style == EStyle::Colonial && (V == 2 || V == 5) ? EWealth::Poor : EWealth::Middling;
	case EKind::House: return V == 0 || V == 3 ? EWealth::Middling : EWealth::WellOff;
	case EKind::Townhouse: return V == 0 ? EWealth::Middling : (V == 1 ? EWealth::WellOff : EWealth::Rich);
	case EKind::Mansion: return EWealth::Rich;
	default: return EWealth::Middling;
	}
}

TArray<FMeshDef> MakeCatalogue()
{
	TArray<FMeshDef> Out;
	static const TCHAR StyleLetter[] = { TEXT('C'), TEXT('T'), TEXT('N') };
	for (int32 k = 0; k < int32(EKind::Count); ++k)
	{
		const EKind Kind = EKind(k);
		const int32 NV = NumVariants(Kind);
		const int32 NS = IsStyled(Kind) ? int32(EStyle::Count) : 1;
		for (int32 s = 0; s < NS; ++s)
		{
			for (int32 v = 0; v < NV; ++v)
			{
				FMeshDef D;
				D.Kind = Kind;
				D.Style = EStyle(IsStyled(Kind) ? s : int32(EStyle::Timber));
				D.Variant = v;
				D.Name = IsStyled(Kind) ? FString::Printf(TEXT("SM_OW_Bld_%s_%c%d"), KindName(Kind), StyleLetter[s], v)
					: (NV > 1 ? FString::Printf(TEXT("SM_OW_Bld_%s%d"), KindName(Kind), v) : FString::Printf(TEXT("SM_OW_Bld_%s"), KindName(Kind)));
				D.Wealth = WealthOf(Kind, D.Style, v);
				switch (Kind)
				{
				case EKind::Cottage:
				case EKind::House:
				case EKind::Townhouse:
				case EKind::Tavern:
				case EKind::Warehouse:
				case EKind::Barracks:
				case EKind::Hovel:
				case EKind::Mansion:
				{
					const FHouse H = MakeHouse(Kind, D.Style, v);
					HouseInfo(H, D);
					D.Stuff = StuffOf(H);
				}
					break;
				case EKind::Chapel:
				case EKind::Church:
				{
					const bool bChurch = Kind == EKind::Church;
					const FHouse N = MakeNave(D.Style, bChurch);
					HouseInfo(N, D);
					if (bChurch)
					{
						for (FFarPart& P : D.Far)
						{
							P.Local.AddToTranslation(FVector(-TowerSize * 0.5, 0, 0));
						}
						const double Tx0 = N.D * 0.5 - TowerSize * 0.5;
						D.Foot = FBox2D(FVector2D(-N.D * 0.5 - TowerSize * 0.5 - 8, -N.W * 0.5 - 8), FVector2D(Tx0 + TowerSize + 8, N.W * 0.5 + 8));
						D.Door = FVector(Tx0 + TowerSize + 30.0, 0, 0);
						FFarPart Tower;
						Tower.Shape = 0;
						Tower.Local = FTransform(FQuat::Identity, FVector(Tx0 + TowerSize * 0.5, 0, 0), FVector(TowerSize / 100.0, TowerSize / 100.0, TowerH / 100.0));
						Tower.Color = FarCol(N.Wall);
						D.Far.Add(Tower);
						FFarPart Spire;
						Spire.Shape = D.Style == EStyle::Colonial ? 2 : 4;
						const double Sh = D.Style == EStyle::Colonial ? 400.0 : 1400.0;
						Spire.Local = FTransform(FQuat::Identity, FVector(Tx0 + TowerSize * 0.5, 0, TowerH), FVector(TowerSize / 100.0, TowerSize / 100.0, Sh / 100.0));
						Spire.Color = FarCol(D.Style == EStyle::Colonial ? ClayTiles(2) : (D.Style == EStyle::Timber ? SlateCol() : WoodShingles()));
						D.Far.Add(Spire);
						D.Height = float(TowerH + Sh + 120.0);
					}
					break;
				}
				case EKind::Windmill:
				{
					D.Foot = FBox2D(FVector2D(-MillR0 - 20, -MillR0 - 20), FVector2D(MillR0 + 20, MillR0 + 20));
					D.Height = float(MillH + 90.0 + 820.0);
					D.Door = FVector(MillR0 + 40.0, 0, 0);
					D.bDoor = true;
					D.bBuilding = true;
					FFarPart Tower;
					Tower.Shape = 3;
					Tower.Local = FTransform(FQuat::Identity, FVector::ZeroVector, FVector(MillR0 * 1.8 / 100.0, MillR0 * 1.8 / 100.0, MillH / 100.0));
					Tower.Color = FarCol(D.Style == EStyle::Colonial ? Whitewash() : (D.Style == EStyle::Timber ? Surf(66, 58, 52, ESurf::Rubble) : TarBoards()));
					Tower.Windows = 0.f;
					D.Far.Add(Tower);
					FFarPart Cap;
					Cap.Shape = 4;
					Cap.Local = FTransform(FQuat::Identity, FVector(0, 0, MillH), FVector((MillR1 + 40) * 2.0 / 100.0, (MillR1 + 40) * 2.0 / 100.0, 3.0));
					Cap.Color = FarCol(D.Style == EStyle::Colonial ? ThatchCol() : (D.Style == EStyle::Timber ? Surf(226, 222, 210, ESurf::Planks) : WoodShingles()));
					D.Far.Add(Cap);
					for (int32 s2 = 0; s2 < 2; ++s2)
					{
						FFarPart Sail;
						Sail.Shape = 0;
						Sail.Local = FTransform(FQuat(FVector(1, 0, 0), PI * 0.25 + s2 * PI * 0.5), FVector(MillR1 + 80.0, 0, MillH + 90.0),
							FVector(0.1, 1.6, 16.4));
						Sail.Local.AddToTranslation(Sail.Local.GetRotation().RotateVector(FVector(0, 0, -820.0)));
						Sail.Color = FLinearColor(0.7f, 0.68f, 0.62f);
						D.Far.Add(Sail);
					}
					break;
				}
				default:
					PartInfo(Kind, v, D);
					break;
				}
				Out.Add(MoveTemp(D));
			}
		}
	}
	return Out;
}
}

// ---------------------------------------------------------------------------------------------------------
// Public
// ---------------------------------------------------------------------------------------------------------

bool IsStyled(EKind Kind)
{
	return int32(Kind) <= int32(EKind::Windmill) || Kind == EKind::Hovel || Kind == EKind::Mansion;
}

int32 NumVariants(EKind Kind)
{
	switch (Kind)
	{
	case EKind::Cottage: return 6;
	case EKind::House: return 5;
	case EKind::Townhouse: return 3;
	case EKind::Stall: return 2;
	case EKind::Plaza: return 2;
	case EKind::LaneCobble: return 3; // (see ELanePiece)
	case EKind::LaneDirt: return 4;
	case EKind::Hovel: return 3;
	case EKind::Pier: return 3;
	case EKind::PierHead: return 2;
	case EKind::Shed: return 2;
	case EKind::VegBed: return 2;
	default: return 1;
	}
}

int32 FindForWealth(EKind Kind, EStyle Style, EWealth Wealth, uint32 Pick)
{
	const TArray<FMeshDef>& C = Catalogue();
	int32 BestGap = MAX_int32;
	TArray<int32, TInlineAllocator<4>> Found;
	for (int32 v = 0; v < NumVariants(Kind); ++v)
	{
		const int32 M = Find(Kind, Style, v);
		if (M == INDEX_NONE)
		{
			continue;
		}
		const int32 Gap = FMath::Abs(int32(C[M].Wealth) - int32(Wealth));
		if (Gap < BestGap)
		{
			BestGap = Gap;
			Found.Reset();
		}
		if (Gap == BestGap)
		{
			Found.Add(M);
		}
	}
	return Found.Num() > 0 ? Found[Pick % uint32(Found.Num())] : INDEX_NONE;
}

float StuffWeight(EStuff Stuff, const FLocalStuff& L)
{
	switch (Stuff)
	{
	case EStuff::Frame: return L.Woods;
	case EStuff::Logs: return L.Woods;
	case EStuff::Boards: return 0.3f + 0.7f * L.Woods;
	case EStuff::Cob: return L.Clay * (1.f - 0.5f * L.Dry);
	case EStuff::Adobe: return FMath::Max(L.Dry, 0.2f * L.Clay);
	case EStuff::Rubble: return L.Stone;
	case EStuff::Dressed: return 0.35f + 0.65f * L.Stone; // (cut stone travels, for those who can pay for it)
	case EStuff::Brick: return 0.08f + 0.47f * L.Clay; // (clay lands: but it takes a kiln, and the fuel to burn it)
	case EStuff::Stucco: return 0.2f + 0.5f * (1.f - L.Dry);
	default: return 0.3f;
	}
}

int32 FindForPlace(EKind Kind, EStyle Style, EWealth Wealth, uint32 Pick, const FLocalStuff& Local, uint32 SkipMask)
{
	const TArray<FMeshDef>& C = Catalogue();
	int32 BestGap = MAX_int32;
	TArray<int32, TInlineAllocator<8>> Found;
	for (int32 v = 0; v < NumVariants(Kind); ++v)
	{
		const int32 M = Find(Kind, Style, v);
		if (M == INDEX_NONE || (SkipMask & (1u << v)))
		{
			continue;
		}
		const int32 Gap = FMath::Abs(int32(C[M].Wealth) - int32(Wealth));
		if (Gap < BestGap)
		{
			BestGap = Gap;
			Found.Reset();
		}
		if (Gap == BestGap)
		{
			Found.Add(M);
		}
	}
	if (Found.Num() == 0)
	{
		return INDEX_NONE;
	}
	// Each by how much of what it is built of the place has at hand (a little of everything, for the odd one out).
	float Sum = 0.f;
	TArray<float, TInlineAllocator<8>> W;
	for (const int32 M : Found)
	{
		W.Add(0.03f + FMath::Pow(FMath::Clamp(StuffWeight(C[M].Stuff, Local), 0.f, 1.f), 1.5f));
		Sum += W.Last();
	}
	float At = float(Pick % 100003u) / 100003.f * Sum;
	for (int32 i = 0; i < Found.Num(); ++i)
	{
		At -= W[i];
		if (At <= 0.f)
		{
			return Found[i];
		}
	}
	return Found.Last();
}

const TArray<FMeshDef>& Catalogue()
{
	static const TArray<FMeshDef> Defs = MakeCatalogue();
	return Defs;
}

int32 Find(EKind Kind, EStyle Style, int32 Variant)
{
	struct FIndex
	{
		TMap<uint32, int32> Map;
		FIndex()
		{
			const TArray<FMeshDef>& C = Catalogue();
			for (int32 i = 0; i < C.Num(); ++i)
			{
				Map.Add(uint32(C[i].Kind) << 16 | uint32(C[i].Style) << 8 | uint32(C[i].Variant), i);
			}
		}
	};
	static const FIndex Index;
	const int32 NV = NumVariants(Kind);
	const int32 V = ((Variant % NV) + NV) % NV;
	const EStyle S = IsStyled(Kind) ? Style : EStyle::Timber;
	const int32* Found = Index.Map.Find(uint32(Kind) << 16 | uint32(S) << 8 | uint32(V));
	return Found ? *Found : INDEX_NONE;
}

FProcModel Build(int32 Index)
{
	FProcModel Model;
	const TArray<FMeshDef>& C = Catalogue();
	if (!C.IsValidIndex(Index))
	{
		return Model;
	}
	const FMeshDef& D = C[Index];
	FKit K(Model);
	switch (D.Kind)
	{
	case EKind::Cottage:
	case EKind::House:
	case EKind::Townhouse:
	case EKind::Tavern:
	case EKind::Warehouse:
	case EKind::Barracks:
	case EKind::Hovel:
	case EKind::Mansion:
		BuildHouse(K, MakeHouse(D.Kind, D.Style, D.Variant));
		break;
	case EKind::Chapel:
		BuildChurch(K, D.Style, false);
		break;
	case EKind::Church:
		BuildChurch(K, D.Style, true);
		break;
	case EKind::Windmill:
		BuildWindmill(K, D.Style);
		break;
	default:
		BuildPart(K, D.Kind, D.Style, D.Variant);
		break;
	}
	return Model;
}

FString FarMeshName(int32 Shape)
{
	static const TCHAR* Names[] = { TEXT("Box"), TEXT("Gable"), TEXT("Pyramid"), TEXT("Cylinder"), TEXT("Cone") };
	return FString::Printf(TEXT("SM_OW_FarBld_%s"), Names[FMath::Clamp(Shape, 0, NumFarShapes - 1)]);
}

FProcModel BuildFar(int32 Shape)
{
	FProcModel Model;
	FKit K(Model);
	const FColor W = FColor::White;
	switch (Shape)
	{
	case 0:
		K.Box(FVector(-50, -50, 0), FVector(50, 50, 100), W, 16);
		break;
	case 1:
	{
		const FVector A(-50, -50, 0), B(50, -50, 0), C(50, 50, 0), D(-50, 50, 0), R0(-50, 0, 100), R1(50, 0, 100);
		K.Quad(A, B, R1, R0, FVector(0, -1, 1).GetSafeNormal(), W);
		K.Quad(D, C, R1, R0, FVector(0, 1, 1).GetSafeNormal(), W);
		K.Tri(A, D, R0, FVector(-1, 0, 0), W);
		K.Tri(B, C, R1, FVector(1, 0, 0), W);
		break;
	}
	case 2:
	{
		const FVector Apex(0, 0, 100);
		const FVector P[4] = { FVector(-50, -50, 0), FVector(50, -50, 0), FVector(50, 50, 0), FVector(-50, 50, 0) };
		for (int32 i = 0; i < 4; ++i)
		{
			const FVector& A = P[i];
			const FVector& B = P[(i + 1) % 4];
			FVector Out = (A + B) * 0.5;
			Out.Z = 0.0;
			K.Tri(A, B, Apex, (Out.GetSafeNormal() + FVector(0, 0, 1)).GetSafeNormal(), W);
		}
		break;
	}
	case 3:
		K.Cyl(FVector::ZeroVector, FQuat::Identity, 50, 50, 100, 8, W, true, false, 0.0, false);
		break;
	default:
		K.Cyl(FVector::ZeroVector, FQuat::Identity, 50, 0.5, 100, 8, W, false, false, 0.0, false);
		break;
	}
	return Model;
}
}
