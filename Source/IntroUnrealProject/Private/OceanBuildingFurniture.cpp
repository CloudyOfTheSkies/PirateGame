// The furniture of the settlements' buildings (see OceanBuildingKit.h): what stands in each kind of room.

#include "OceanBuildingGeo.h"
#include "ProcWorldNoise.h"

namespace OceanBuildings
{
namespace Geo
{
namespace
{
	FColor Blanket(uint32 Seed)
	{
		static const FColor Cols[] = { FColor(150, 48, 40), FColor(54, 72, 122), FColor(72, 102, 60), FColor(124, 92, 60), FColor(140, 120, 70) };
		return As(Cols[Seed % UE_ARRAY_COUNT(Cols)], ESurf::Cloth);
	}

	/** A bed: its head against the wall behind the frame (the frame's X runs from the head to the foot). */
	void Bed(FKit& K, const FFrame& F, uint32 Seed)
	{
		const double L = 200.0, W = 110.0;
		K.Piece(F, FVector(0, -W * 0.5, 0), FVector(L, W * 0.5, 38), Wood(), true);
		K.Piece(F, FVector(0, -W * 0.5, 38), FVector(8, W * 0.5, 100), DarkWood());       // headboard
		K.Piece(F, FVector(L - 8, -W * 0.5, 38), FVector(L, W * 0.5, 62), DarkWood());    // footboard
		K.Piece(F, FVector(8, -W * 0.5 + 6, 38), FVector(L - 8, W * 0.5 - 6, 54), Linen());
		K.Piece(F, FVector(70, -W * 0.5 + 4, 52), FVector(L - 10, W * 0.5 - 4, 60), Blanket(Seed));
		K.Piece(F, FVector(14, -W * 0.5 + 16, 54), FVector(50, W * 0.5 - 16, 66), Linen());  // pillow
	}

	void Chest(FKit& K, const FFrame& F)
	{
		K.Piece(F, FVector(-25, -45, 0), FVector(25, 45, 50), Wood(), true);
		K.Piece(F, FVector(-27, -47, 50), FVector(27, 47, 56), DarkWood());
		for (double Y : { -30.0, 30.0 })
		{
			K.Piece(F, FVector(-26, Y - 3, 0), FVector(26, Y + 3, 57), IronCol());
		}
	}

	/** A dresser against a wall (the frame on the wall, X into the room): a cupboard and shelves of plates. */
	void Dresser(FKit& K, const FFrame& F, double W)
	{
		K.Piece(F, FVector(0, -W * 0.5, 0), FVector(48, W * 0.5, 90), Wood(), true);
		K.Piece(F, FVector(0, -W * 0.5 - 2, 90), FVector(52, W * 0.5 + 2, 95), DarkWood());
		K.Piece(F, FVector(0, -W * 0.5, 95), FVector(4, W * 0.5, 200), DarkWood());
		for (double Y : { -W * 0.5, W * 0.5 - 4 })
		{
			K.Piece(F, FVector(0, Y, 95), FVector(26, Y + 4, 200), Wood());
		}
		const int32 Plates = FMath::Max(2, int32(W / 32.0));
		for (int32 s = 0; s < 3; ++s)
		{
			const double Z = 125.0 + s * 26.0;
			K.Piece(F, FVector(0, -W * 0.5, Z - 3), FVector(26, W * 0.5, Z), Wood());
			for (int32 p = 0; p < Plates; ++p)
			{
				const double Y = -W * 0.5 + (p + 0.5) * W / Plates;
				const FVector C = F.P(8, Y, Z + 12);
				K.Cyl(C - F.Dir(FVector(2, 0, 0)), FQuat::FindBetweenNormals(FVector::UpVector, F.Dir(FVector(1, 0, 0.18)).GetSafeNormal()), 11, 11, 2.0, 10,
					(s + p) % 3 == 0 ? Surf(150, 150, 146, ESurf::Iron) : Surf(232, 226, 212, ESurf::Plaster), true, true);
			}
		}
	}

	/** Shelves on a wall with goods on them: jars, bottles, bolts of cloth, small boxes. */
	void Shelves(FKit& K, const FFrame& F, double W, double H, uint32 Seed)
	{
		FProcRandom Rng(Seed);
		for (double Y : { -W * 0.5, W * 0.5 - 5 })
		{
			K.Piece(F, FVector(0, Y, 0), FVector(36, Y + 5, H), Wood());
		}
		K.CollideFramed(F, FVector(0, -W * 0.5, 0), FVector(36, W * 0.5, H));
		static const FColor Goods[] = { FColor(150, 40, 36), FColor(40, 70, 120), FColor(190, 160, 90), FColor(60, 100, 60), FColor(210, 200, 180), FColor(110, 70, 40) };
		for (double Z = 20.0; Z < H - 20.0; Z += 45.0)
		{
			K.Piece(F, FVector(0, -W * 0.5, Z - 3), FVector(36, W * 0.5, Z), Wood());
			double Y = -W * 0.5 + 8.0;
			while (Y < W * 0.5 - 20.0)
			{
				const int32 What = Rng.RangeInt(0, 3);
				const double Wd = Rng.Range(10.f, 22.f);
				if (What == 0)
				{
					K.Cyl(F.P(16, Y + Wd * 0.5, Z), F.Q(), 5.0, 4.0, 22.0, 8, Surf(40, 80, 52, ESurf::Glass)); // a bottle
				}
				else if (What == 1)
				{
					K.Cyl(F.P(16, Y + Wd * 0.5, Z), F.Q(), Wd * 0.45, Wd * 0.4, Rng.Range(14.f, 24.f), 8, Surf(170, 110, 70, ESurf::Plaster)); // a jar
				}
				else
				{
					K.Piece(F, FVector(4, Y, Z), FVector(32, Y + Wd, Z + Rng.Range(8.f, 26.f)), As(Goods[Rng.RangeInt(0, 5)], What == 2 ? ESurf::Cloth : ESurf::Planks));
				}
				Y += Wd + Rng.Range(3.f, 10.f);
			}
		}
	}

	void Counter(FKit& K, const FFrame& F, double L)
	{
		K.Piece(F, FVector(-30, -L * 0.5, 0), FVector(30, L * 0.5, 100), Boards(), true);
		K.Piece(F, FVector(-36, -L * 0.5 - 4, 100), FVector(36, L * 0.5 + 4, 106), Wood());
	}

	/** A pew facing the frame's X. */
	void Pew(FKit& K, const FFrame& F, double L)
	{
		K.Piece(F, FVector(-20, -L * 0.5, 40), FVector(20, L * 0.5, 45), Wood(), true);
		K.Piece(F, FVector(-24, -L * 0.5, 45), FVector(-19, L * 0.5, 95), Wood());
		for (double Y : { -L * 0.5, L * 0.5 - 5 })
		{
			K.Piece(F, FVector(-24, Y, 0), FVector(22, Y + 5, 95), DarkWood());
		}
	}

	void Bunk(FKit& K, const FFrame& F, uint32 Seed)
	{
		const double L = 200.0, W = 90.0;
		for (double Y : { -W * 0.5, W * 0.5 - 7 })
		{
			for (double X : { 0.0, L - 7 })
			{
				K.Piece(F, FVector(X, Y, 0), FVector(X + 7, Y + 7, 170), DarkWood());
			}
		}
		for (double Z : { 30.0, 120.0 })
		{
			K.Piece(F, FVector(0, -W * 0.5, Z), FVector(L, W * 0.5, Z + 8), Wood());
			K.Piece(F, FVector(4, -W * 0.5 + 5, Z + 8), FVector(L - 4, W * 0.5 - 5, Z + 20), Blanket(Seed + uint32(Z)));
		}
		K.CollideFramed(F, FVector(0, -W * 0.5, 0), FVector(L, W * 0.5, 170));
	}

	void Altar(FKit& K, const FFrame& F, uint32 Seed)
	{
		K.Piece(F, FVector(-45, -90, 0), FVector(45, 90, 100), StoneCol(), true);
		K.Piece(F, FVector(-48, -95, 100), FVector(48, 95, 103), Linen());
		K.Piece(F, FVector(-49, -30, 40), FVector(49, 30, 103), Seed & 1 ? Surf(140, 30, 34, ESurf::Cloth) : Surf(60, 40, 110, ESurf::Cloth));
		Candle(K, F.P(0, -70, 103));
		Candle(K, F.P(0, 70, 103));
	}

	void Millstones(FKit& K, const FVector& C)
	{
		K.Cyl(C, FQuat::Identity, 95, 95, 40, 20, StoneCol(), true, false);
		K.Cyl(C + FVector(0, 0, 44), FQuat::Identity, 90, 90, 34, 20, Surf(150, 146, 136, ESurf::Ashlar), true, false);
		K.Box(C + FVector(-40, -40, 110), C + FVector(40, 40, 160), Boards()); // the hopper
		K.Box(C + FVector(-6, -6, 78), C + FVector(6, 6, 110), Wood());
		K.Collide(C + FVector(-95, -95, 0), C + FVector(95, 95, 160));
	}

	/** A rack of barrels lying on their sides along a wall (the frame on the wall, X into the room). */
	void BarrelRack(FKit& K, const FFrame& F, double L)
	{
		K.Piece(F, FVector(0, -L * 0.5, 0), FVector(70, L * 0.5, 20), DarkWood());
		const int32 N = FMath::Max(1, int32(L / 70.0));
		for (int32 i = 0; i < N; ++i)
		{
			const double Y = -L * 0.5 + (i + 0.5) * L / N;
			Barrel(K, F.P(35, Y, 20), 0.7, true, F.Yaw);
			if (i + 1 < N)
			{
				Barrel(K, F.P(35, Y + L / N * 0.5, 72), 0.62, true, F.Yaw);
			}
		}
		K.CollideFramed(F, FVector(0, -L * 0.5, 0), FVector(72, L * 0.5, 115));
	}

	/** A hanging lantern from the ceiling at height Z (its foot). */
	void HangingLantern(FKit& K, const FVector& At, double Ceiling)
	{
		K.Box(At + FVector(-1, -1, 30), FVector(At.X + 1, At.Y + 1, Ceiling), IronCol());
		K.Box(At + FVector(-10, -10, 0), At + FVector(10, 10, 4), IronCol());
		K.Box(At + FVector(-10, -10, 26), At + FVector(10, 10, 30), IronCol());
		for (int32 c = 0; c < 4; ++c)
		{
			const double X = (c & 1) ? 8.0 : -10.0, Y = (c & 2) ? 8.0 : -10.0;
			K.Box(At + FVector(X, Y, 4), At + FVector(X + 2, Y + 2, 26), IronCol());
		}
		K.Box(At + FVector(-5, -5, 4), At + FVector(5, 5, 20), Flame());
	}

	/** Some sacks, crates and barrels round a spot. */
	void Goods(FKit& K, const FVector& C, uint32 Seed, double Spread)
	{
		FProcRandom Rng(Seed);
		const int32 N = Rng.RangeInt(3, 6);
		for (int32 i = 0; i < N; ++i)
		{
			const double A = Rng.Range(0.f, 2.f * PI), R = Rng.Range(0.f, 1.f) * Spread;
			const FVector P = C + FVector(FMath::Cos(A) * R, FMath::Sin(A) * R, 0.0);
			const double Yaw = Rng.Range(0.f, 360.f);
			switch (Rng.RangeInt(0, 2))
			{
			case 0: Barrel(K, P, Rng.Range(0.85f, 1.05f), false); break;
			case 1: Crate(K, FFrame(P, Yaw), Rng.Range(55.f, 80.f)); break;
			default: Sack(K, FFrame(P, Yaw)); break;
			}
		}
	}
}

void Cross(FKit& K, const FFrame& F, double H)
{
	const FColor Gold = Surf(196, 150, 60, ESurf::Iron);
	K.Piece(F, FVector(0, -5, -H * 0.5), FVector(6, 5, H * 0.5), Gold);
	K.Piece(F, FVector(0, -H * 0.3, H * 0.15), FVector(6, H * 0.3, H * 0.25), Gold);
}

void Table(FKit& K, const FFrame& F, double L, double W, bool bCandle)
{
	K.Piece(F, FVector(-W * 0.5, -L * 0.5, 72), FVector(W * 0.5, L * 0.5, 78), Wood());
	for (int32 c = 0; c < 4; ++c)
	{
		const double X = (c & 1) ? W * 0.5 - 12 : -W * 0.5 + 5, Y = (c & 2) ? L * 0.5 - 12 : -L * 0.5 + 5;
		K.Piece(F, FVector(X, Y, 0), FVector(X + 7, Y + 7, 72), DarkWood());
	}
	K.CollideFramed(F, FVector(-W * 0.5, -L * 0.5, 0), FVector(W * 0.5, L * 0.5, 78));
	if (bCandle)
	{
		Candle(K, F.P(0, 0, 78));
	}
}

void Stool(FKit& K, const FFrame& F)
{
	K.Piece(F, FVector(-17, -17, 42), FVector(17, 17, 46), Wood());
	for (int32 c = 0; c < 4; ++c)
	{
		const double X = (c & 1) ? 9.0 : -14.0, Y = (c & 2) ? 9.0 : -14.0;
		K.Piece(F, FVector(X, Y, 0), FVector(X + 5, Y + 5, 42), DarkWood());
	}
	K.CollideFramed(F, FVector(-17, -17, 0), FVector(17, 17, 46));
}

void Chair(FKit& K, const FFrame& F)
{
	Stool(K, F);
	K.Piece(F, FVector(-19, -17, 46), FVector(-15, 17, 100), DarkWood());
}

void Bench(FKit& K, const FFrame& F, double L)
{
	K.Piece(F, FVector(-16, -L * 0.5, 42), FVector(16, L * 0.5, 47), Wood(), true);
	for (double Y : { -L * 0.5 + 10.0, L * 0.5 - 16.0 })
	{
		K.Piece(F, FVector(-14, Y, 0), FVector(14, Y + 6, 42), DarkWood());
	}
}

void Barrel(FKit& K, const FVector& Base, double Scale, bool bLying, double Yaw)
{
	const double R = 30.0 * Scale, Rb = 35.0 * Scale, H = 90.0 * Scale;
	FQuat Q = FQuat::Identity;
	FVector B = Base;
	if (bLying)
	{
		// On its side along the frame's Y, its middle at Base + R up.
		Q = FQuat(FVector::UpVector, FMath::DegreesToRadians(Yaw)) * FQuat(FVector::ForwardVector, FMath::DegreesToRadians(90.0));
		B = Base + FVector(0, 0, Rb) - Q.GetAxisZ() * H * 0.5;
	}
	const FVector Up = Q.GetAxisZ();
	const FColor Staves = Surf(132, 92, 54, ESurf::Planks);
	K.Cyl(B, Q, R, Rb, H * 0.5, 12, Staves, false, true);
	K.Cyl(B + Up * H * 0.5, Q, Rb, R, H * 0.5, 12, Staves, true, false);
	for (double T : { 0.12, 0.88 })
	{
		const double Rh = FMath::Lerp(R, Rb, FMath::Min(T, 1.0 - T) * 2.0) + 0.8;
		K.Cyl(B + Up * (H * T - 3.0), Q, Rh, Rh, 6.0, 12, IronCol(), false, false);
	}
	if (!bLying)
	{
		K.Collide(Base - FVector(Rb, Rb, 0), Base + FVector(Rb, Rb, H));
	}
}

void Crate(FKit& K, const FFrame& F, double Size)
{
	const double H = Size * 0.5;
	const FColor Slat = Surf(150, 112, 68, ESurf::Planks);
	K.Piece(F, FVector(-H, -H, 0), FVector(H, H, Size), Slat, true);
	// Its edges: darker battens a little proud of the sides.
	for (int32 c = 0; c < 4; ++c)
	{
		const double X = (c & 1) ? H - 5 : -H - 1, Y = (c & 2) ? H - 5 : -H - 1;
		K.Piece(F, FVector(X, Y, 0), FVector(X + 6, Y + 6, Size), Surf(112, 80, 48, ESurf::Planks));
	}
}

void Sack(FKit& K, const FFrame& F)
{
	// A full sack lying on its side: sewn flat at one end, tied at the other, sagging where it lies.
	struct FRing { double Y, W, H, Z; };
	static const FRing Rings[] = { { -37, 18, 1.4, 5 }, { -32, 22, 7.5, 7.5 }, { -21, 24.5, 12.5, 11 }, { -5, 25.5, 14, 12.5 }, { 10, 24.5, 13.5, 12 },
		{ 21, 19.5, 11, 10.5 }, { 28, 10.5, 7, 9.5 }, { 31.5, 4.6, 4.2, 9.5 }, { 35, 7, 5, 9.5 }, { 39, 10, 5.5, 9 } };
	constexpr int32 NumRings = UE_ARRAY_COUNT(Rings), Sides = 16;
	const double Seed = F.O.X * 0.13 + F.O.Y * 0.07 + F.Yaw * 0.11; // (no two lie quite alike)
	auto At = [&](int32 r, int32 i)
	{
		const FRing& G = Rings[r];
		const double A = 2.0 * PI * i / Sides, C = FMath::Cos(A), Sn = FMath::Sin(A);
		const double Neck = FMath::SmoothStep(16.0, 30.0, G.Y);
		const double Lump = 1.0 + (1.0 - Neck) * (0.05 * FMath::Sin(2.0 * A + G.Y * 0.11 + Seed) + 0.03 * FMath::Sin(3.0 * A - G.Y * 0.19 + Seed * 1.7)) + Neck * ((i & 1) ? 0.10 : -0.10);
		return FVector(FMath::Sign(C) * FMath::Pow(FMath::Abs(C), 0.85) * G.W * Lump, G.Y, FMath::Max(0.3, G.Z + Sn * G.H * Lump));
	};
	int32 V[NumRings][Sides + 1];
	for (int32 r = 0; r < NumRings; ++r)
	{
		for (int32 i = 0; i <= Sides; ++i)
		{
			const FVector P = At(r, i % Sides);
			const FVector Round = At(r, (i + 1) % Sides) - At(r, (i + Sides - 1) % Sides);
			const FVector Along = At(FMath::Min(r + 1, NumRings - 1), i % Sides) - At(FMath::Max(r - 1, 0), i % Sides);
			FVector N = FVector::CrossProduct(Round, Along).GetSafeNormal();
			const FVector Out = P - FVector(0.0, Rings[r].Y, Rings[r].Z);
			N = FVector::DotProduct(N, Out) < 0.0 ? -N : N;
			V[r][i] = K.S.AddVertex(F.P(P.X, P.Y, P.Z), F.Dir(N), FVector2D(2.0 * PI * i / Sides * 0.22, P.Y * 0.01), Sacking());
		}
	}
	for (int32 r = 0; r + 1 < NumRings; ++r)
	{
		for (int32 i = 0; i < Sides; ++i)
		{
			const double A = 2.0 * PI * (i + 0.5) / Sides;
			const FVector Out = F.Dir(FVector(FMath::Cos(A), 0.0, FMath::Sin(A)));
			K.S.AddTriFacing(V[r][i], V[r][i + 1], V[r + 1][i + 1], Out);
			K.S.AddTriFacing(V[r][i], V[r + 1][i + 1], V[r + 1][i], Out);
		}
	}
	for (const int32 r : { 0, NumRings - 1 })
	{
		TArray<FVector> End;
		for (int32 i = 0; i < Sides; ++i)
		{
			const FVector P = At(r, i);
			End.Add(F.P(P.X, P.Y, P.Z));
		}
		K.Poly(End, F.Dir(FVector(0.0, r == 0 ? -1.0 : 1.0, 0.0)), Sacking());
	}
	// (The cord round its neck.)
	K.Cyl(F.P(0.0, 30.2, 9.5), FQuat::FindBetweenNormals(FVector::UpVector, F.Dir(FVector(0.0, 1.0, 0.0))), 5.4, 5.4, 2.4, 10, Surf(96, 74, 48, ESurf::Cloth), true, true);
	K.CollideFramed(F, FVector(-24, -36, 0), FVector(24, 32, 25));
}

void Candle(FKit& K, const FVector& At)
{
	K.Cyl(At, FQuat::Identity, 4.0, 4.0, 2.0, 8, IronCol(), true, false);
	K.Cyl(At + FVector(0, 0, 2), FQuat::Identity, 1.6, 1.6, 12.0, 6, Surf(236, 230, 208, ESurf::Plaster), true, false);
	K.Box(At + FVector(-0.8, -0.8, 14), At + FVector(0.8, 0.8, 17.5), Flame());
}

void Hearth(FKit& K, const FFrame& F, double Width, double ChimneyTop, bool bPot)
{
	const FColor Stone = StoneCol(), Soot = Surf(54, 50, 46, ESurf::Rubble);
	const double Hw = Width * 0.5;
	// The breast and its jambs; the fire burns in the opening between them.
	K.Piece(F, FVector(0, -Hw, 0), FVector(60, -Hw + 32, 130), Stone);
	K.Piece(F, FVector(0, Hw - 32, 0), FVector(60, Hw, 130), Stone);
	K.Piece(F, FVector(0, -Hw + 32, 0), FVector(8, Hw - 32, 130), Soot); // the back
	K.Piece(F, FVector(-4, -Hw - 8, 122), FVector(68, Hw + 8, 140), DarkWood()); // the mantel beam
	K.Piece(F, FVector(0, -Hw - 4, 140), FVector(56, Hw + 4, ChimneyTop), Stone);
	K.Piece(F, FVector(0, -Hw - 10, 0), FVector(90, Hw + 10, 6), Surf(120, 116, 108, ESurf::Ashlar)); // the hearthstone
	K.CollideFramed(F, FVector(0, -Hw, 0), FVector(60, Hw, ChimneyTop));
	// The fire: logs and their glow.
	K.Rod(F.P(30, -Hw + 40, 12), F.P(28, Hw - 40, 14), 6.0, 6, Wood());
	K.Rod(F.P(40, -Hw + 46, 10), F.P(18, Hw - 46, 18), 5.5, 6, DarkWood());
	K.Piece(F, FVector(14, -Hw + 44, 6), FVector(48, Hw - 44, 30), Flame());
	if (bPot)
	{
		K.Box(F.P(28, -1, 60) - FVector(1, 1, 0), F.P(28, 1, 122) + FVector(1, 1, 0), IronCol());
		K.Cyl(F.P(28, 0, 34), F.Q(), 16, 20, 26, 12, IronCol(), true, true);
	}
}

void WallLantern(FKit& K, const FFrame& F)
{
	K.Piece(F, FVector(0, -2, 26), FVector(30, 2, 30), IronCol());
	K.Piece(F, FVector(14, -9, 0), FVector(30, 9, 4), IronCol());
	K.Piece(F, FVector(14, -9, 22), FVector(30, 9, 26), IronCol());
	for (int32 c = 0; c < 4; ++c)
	{
		const double X = (c & 1) ? 28.0 : 14.0, Y = (c & 2) ? 7.0 : -9.0;
		K.Piece(F, FVector(X, Y, 4), FVector(X + 2, Y + 2, 22), IronCol());
	}
	K.Piece(F, FVector(17, -5, 4), FVector(27, 5, 20), Flame());
}

void Furnish(FKit& K, EFurnish What, const FRoom& R)
{
	FProcRandom Rng(R.Seed * 2654435761u + 77u);
	const double Cx = (R.X0 + R.X1) * 0.5, Cy = (R.Y0 + R.Y1) * 0.5;
	const double Dx = R.X1 - R.X0, Dy = R.Y1 - R.Y0;
	// The hearth's spot (the frames look into the room from their walls).
	const bool bHearth = R.HearthSide >= 0;
	const double HearthW = 150.0;
	if (bHearth && R.bBuildHearth)
	{
		const FFrame HF = R.HearthSide == 0 ? FFrame(FVector(R.HearthX, R.Y0, 0), 90.0) : FFrame(FVector(R.HearthX, R.Y1, 0), -90.0);
		Hearth(K, HF, HearthW, R.Ceiling, What == EFurnish::Cottage);
	}
	// Which side wall is free of the hearth.
	const double FreeY = R.HearthSide == 0 ? R.Y1 : R.Y0;
	const double HearthY = R.HearthSide == 0 ? R.Y0 : R.Y1;
	auto NearDoor = [&](double X, double Y, double Margin) { return X > R.X1 - 150.0 - Margin && FMath::Abs(Y - R.DoorY) < R.DoorW * 0.5 + 60.0 + Margin; };

	switch (What)
	{
	case EFurnish::Cottage:
	{
		// The bed in the back corner on the free side, a chest at its foot, the table in the middle, a dresser at the back.
		const double By = FreeY + (R.HearthSide == 0 ? -60.0 : 60.0);
		Bed(K, FFrame(FVector(R.X0, By, 0), 0.0), R.Seed);
		Chest(K, FFrame(FVector(R.X0 + 235, By, 0), 0.0));
		const double Ty = Cy + (R.HearthSide == 0 ? 20.0 : -20.0);
		const double Tx = Cx + Dx * 0.08;
		Table(K, FFrame(FVector(Tx, Ty, 0), 0.0), 130, 76, true);
		Stool(K, FFrame(FVector(Tx, Ty - 95, 0), 0.0));
		Stool(K, FFrame(FVector(Tx, Ty + 95, 0), 0.0));
		Dresser(K, FFrame(FVector(R.X0, HearthY + (R.HearthSide == 0 ? 110.0 : -110.0), 0), 0.0), 120);
		Barrel(K, FVector(R.X1 - 45, R.DoorY + (R.DoorY > Cy ? -R.DoorW * 0.5 - 60 : R.DoorW * 0.5 + 60), 0), 0.8, false);
		break;
	}
	case EFurnish::Parlour:
	{
		const double Tx = Cx - Dx * 0.05, Ty = Cy + (R.HearthSide == 0 ? 40.0 : -40.0);
		Table(K, FFrame(FVector(Tx, Ty, 0), 0.0), 170, 90, true);
		for (double Oy : { -50.0, 50.0 })
		{
			Chair(K, FFrame(FVector(Tx - 80, Ty + Oy, 0), 0.0));
			Chair(K, FFrame(FVector(Tx + 80, Ty + Oy, 0), 180.0));
		}
		Dresser(K, FFrame(FVector(R.X0, Cy, 0), 0.0), FMath::Min(180.0, Dy * 0.35));
		Bench(K, FFrame(FVector(Cx - Dx * 0.1, FreeY + (R.HearthSide == 0 ? -25.0 : 25.0), 0), 90.0), FMath::Min(220.0, Dx * 0.5));
		Chest(K, FFrame(FVector(R.X0 + 40, FreeY + (R.HearthSide == 0 ? -60.0 : 60.0), 0), 90.0));
		break;
	}
	case EFurnish::Shop:
	{
		// A counter across the room, shelves of goods behind it, wares in front.
		const double Cxs = R.X0 + Dx * 0.42;
		const double Len = Dy - 110.0;
		Counter(K, FFrame(FVector(Cxs, R.Y0 + Len * 0.5, 0), 0.0), Len);
		Shelves(K, FFrame(FVector(R.X0, Cy, 0), 0.0), Dy - 20.0, 230.0, R.Seed);
		Barrel(K, FVector(R.X0 + 70, R.Y1 - 50, 0), 0.9, false);
		Goods(K, FVector(R.X1 - 120, R.Y0 + 70, 0), R.Seed + 3u, 40.0);
		Goods(K, FVector(Cxs + 110, R.Y1 - 70, 0), R.Seed + 5u, 30.0);
		break;
	}
	case EFurnish::Tavern:
	{
		// The bar along the back, barrels racked behind it; tables with benches; lanterns.
		const double Bx = R.X0 + 160.0;
		const double Len = Dy * 0.62;
		const double BarY = R.HearthSide == 0 ? R.Y1 - Len * 0.5 - 10.0 : R.Y0 + Len * 0.5 + 10.0;
		Counter(K, FFrame(FVector(Bx, BarY, 0), 0.0), Len);
		BarrelRack(K, FFrame(FVector(R.X0, BarY, 0), 0.0), Len - 40.0);
		for (double Oy : { -Len * 0.3, Len * 0.3 })
		{
			Stool(K, FFrame(FVector(Bx + 60, BarY + Oy, 0), 0.0));
		}
		const int32 Cols = Dy > 1000.0 ? 3 : 2;
		for (int32 i = 0; i < Cols; ++i)
		{
			const double Ty = R.Y0 + Dy * (i + 0.5) / Cols;
			const double Tx = R.X0 + Dx * 0.66;
			if (NearDoor(Tx, Ty, 60.0) || (bHearth && FMath::Abs(Ty - HearthY) < 180.0 && FMath::Abs(Tx - R.HearthX) < 160.0))
			{
				continue;
			}
			Table(K, FFrame(FVector(Tx, Ty, 0), 90.0), 160, 80, true);
			Bench(K, FFrame(FVector(Tx, Ty - 70, 0), 90.0), 150);
			Bench(K, FFrame(FVector(Tx, Ty + 70, 0), 90.0), 150);
		}
		for (int32 i = 0; i < 3; ++i)
		{
			HangingLantern(K, FVector(R.X0 + Dx * (0.3 + 0.25 * i), Cy + (i - 1) * Dy * 0.2, R.Ceiling - 70.0), R.Ceiling);
		}
		Barrel(K, FVector(R.X1 - 45, R.Y0 + 45, 0), 0.9, false);
		Barrel(K, FVector(R.X1 - 45, R.Y1 - 45, 0), 0.9, false);
		break;
	}
	case EFurnish::Chapel:
	case EFurnish::Church:
	{
		// The altar at the back on a step, pews either side of the aisle from the door.
		const double Step = What == EFurnish::Church ? 300.0 : 220.0;
		K.Box(FVector(R.X0, R.Y0, 0), FVector(R.X0 + Step, R.Y1, 18), Surf(150, 146, 136, ESurf::Ashlar));
		K.Collide(FVector(R.X0, R.Y0, 0), FVector(R.X0 + Step, R.Y1, 18));
		FFrame AltarF(FVector(R.X0 + 80, 0.0, 18), 0.0);
		Altar(K, AltarF, R.Seed);
		Cross(K, FFrame(FVector(R.X0 + 2, 0.0, 18 + 260), 0.0), What == EFurnish::Church ? 200.0 : 130.0);
		const double Aisle = 80.0;
		const double PewL = (Dy * 0.5 - Aisle - 30.0);
		for (double X = R.X0 + Step + 110.0; X < R.X1 - 200.0; X += 100.0)
		{
			for (double Side : { -1.0, 1.0 })
			{
				Pew(K, FFrame(FVector(X, Side * (Aisle + PewL * 0.5), 0), 180.0), PewL);
			}
		}
		// The pulpit, by the step.
		const double Py = (R.Y1 - 70.0);
		K.Box(FVector(R.X0 + Step + 10, Py - 45, 0), FVector(R.X0 + Step + 100, Py + 45, 130), Wood());
		K.Collide(FVector(R.X0 + Step + 10, Py - 45, 0), FVector(R.X0 + Step + 100, Py + 45, 130));
		Candle(K, FVector(R.X0 + Step + 55, Py, 130));
		break;
	}
	case EFurnish::Warehouse:
	{
		// Stacks along both sides and at the back; the way in from the doors is kept clear.
		for (double X = R.X0 + 60.0; X < R.X1 - 140.0; X += 120.0)
		{
			for (double Side : { 0.0, 1.0 })
			{
				const double Y = Side > 0.5 ? R.Y1 - 70.0 : R.Y0 + 70.0;
				const int32 Pick = Rng.RangeInt(0, 3);
				if (Pick == 0)
				{
					Crate(K, FFrame(FVector(X, Y, 0), 0.0), 90);
					Crate(K, FFrame(FVector(X, Y, 90), 6.0), 80);
					if (Rng.Unit() < 0.5f)
					{
						Crate(K, FFrame(FVector(X, Y, 170), -4.0), 70);
					}
				}
				else if (Pick == 1)
				{
					Barrel(K, FVector(X - 30, Y - 30, 0), 1.0, false);
					Barrel(K, FVector(X + 30, Y + 30, 0), 1.0, false);
					Barrel(K, FVector(X - 30, Y + 30, 0), 1.0, false);
				}
				else
				{
					for (int32 s = 0; s < 3; ++s)
					{
						Sack(K, FFrame(FVector(X + (s - 1) * 25.0, Y, s * 18.0), s * 30.0));
					}
				}
			}
		}
		for (double Y = R.Y0 + 150.0; Y < R.Y1 - 150.0; Y += 140.0)
		{
			if (FMath::Abs(Y - Cy) > 120.0)
			{
				Crate(K, FFrame(FVector(R.X0 + 60, Y, 0), 0.0), 100);
			}
		}
		HangingLantern(K, FVector(Cx, Cy, R.Ceiling - 90.0), R.Ceiling);
		break;
	}
	case EFurnish::Barracks:
	{
		int32 n = 0;
		for (double X = R.X0 + 20.0; X + 200.0 < R.X1 - 140.0; X += 120.0)
		{
			Bunk(K, FFrame(FVector(X + 45, R.Y0, 0), 90.0), R.Seed + n++);
			if (!NearDoor(X, R.Y1, 0.0))
			{
				Bunk(K, FFrame(FVector(X + 45, R.Y1, 0), -90.0), R.Seed + n++);
			}
		}
		Table(K, FFrame(FVector(Cx, Cy, 0), 0.0), 220, 90, true);
		Bench(K, FFrame(FVector(Cx - 70, Cy, 0), 0.0), 200);
		Bench(K, FFrame(FVector(Cx + 70, Cy, 0), 0.0), 200);
		// A rack of muskets at the back.
		K.Box(FVector(R.X0, Cy - 100, 0), FVector(R.X0 + 30, Cy + 100, 20), Wood());
		K.Box(FVector(R.X0, Cy - 100, 120), FVector(R.X0 + 30, Cy + 100, 130), Wood());
		for (int32 m = 0; m < 6; ++m)
		{
			const double Y = Cy - 85.0 + m * 34.0;
			K.Rod(FVector(R.X0 + 15, Y, 18), FVector(R.X0 + 8, Y, 150), 2.2, 6, IronCol());
			K.Box(FVector(R.X0 + 10, Y - 3, 18), FVector(R.X0 + 22, Y + 3, 60), Wood());
		}
		K.Collide(FVector(R.X0, Cy - 100, 0), FVector(R.X0 + 30, Cy + 100, 150));
		Chest(K, FFrame(FVector(R.X1 - 60, R.Y0 + 70, 0), 90.0));
		break;
	}
	case EFurnish::Mill:
	{
		Millstones(K, FVector(Cx - 20, Cy, 0));
		for (int32 s = 0; s < 4; ++s)
		{
			Sack(K, FFrame(FVector(Cx + 90 + (s % 2) * 50, Cy - 120 + (s / 2) * 70, 0), s * 25.0));
		}
		break;
	}
	default:
		break;
	}
}
}
}
