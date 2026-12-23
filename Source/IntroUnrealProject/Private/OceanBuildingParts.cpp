// The settlements' other pieces (see OceanBuildingKit.h): a fort's walls, bastions, gate, stairs and cannons, the
// harbour's piers and quays, market stalls, wells, the streets' paving, fences and walls, and a few things lying about.

#include "OceanBuildingGeo.h"
#include "ProcWorldNoise.h"

namespace OceanBuildings
{
namespace Geo
{
namespace
{
	FColor FortStone() { return Surf(152, 148, 138, ESurf::Ashlar); }
	FColor FortTop() { return Surf(136, 132, 124, ESurf::Ashlar); }
	FColor Paving() { return Surf(140, 136, 128, ESurf::Ashlar); }

	constexpr double FortH = 600.0;   // the walk along the top of the walls
	constexpr double ParapetH = 130.0;
	constexpr double WallLen = 2000.0, WallThick = 500.0;

	/** A parapet along Y from Y0 to Y1 at X0..X1 on top of the walls, with gun ports every Spacing. */
	void Parapet(FKit& K, double X0, double X1, double Y0, double Y1, double Spacing, bool bAlongX = false)
	{
		const double Port = 90.0;
		const double Len = bAlongX ? (X1 - X0) : (Y1 - Y0);
		const int32 N = FMath::Max(1, int32(Len / Spacing));
		double At = bAlongX ? X0 : Y0;
		for (int32 i = 0; i < N; ++i)
		{
			const double Mid = (bAlongX ? X0 : Y0) + (i + 0.5) * Len / N;
			const double M0 = At, M1 = Mid - Port * 0.5;
			if (M1 > M0 + 1.0)
			{
				const FVector A = bAlongX ? FVector(M0, Y0, FortH) : FVector(X0, M0, FortH);
				const FVector B = bAlongX ? FVector(M1, Y1, FortH + ParapetH) : FVector(X1, M1, FortH + ParapetH);
				K.Box(A, B, FortStone(), 16);
				K.Collide(A, B);
			}
			// The port's sill.
			const FVector S0 = bAlongX ? FVector(Mid - Port * 0.5, Y0, FortH) : FVector(X0, Mid - Port * 0.5, FortH);
			const FVector S1 = bAlongX ? FVector(Mid + Port * 0.5, Y1, FortH + 50.0) : FVector(X1, Mid + Port * 0.5, FortH + 50.0);
			K.Box(S0, S1, FortStone(), 16);
			K.Collide(S0, S1);
			At = Mid + Port * 0.5;
		}
		const double End = bAlongX ? X1 : Y1;
		if (End > At + 1.0)
		{
			const FVector A = bAlongX ? FVector(At, Y0, FortH) : FVector(X0, At, FortH);
			const FVector B = bAlongX ? FVector(End, Y1, FortH + ParapetH) : FVector(X1, End, FortH + ParapetH);
			K.Box(A, B, FortStone(), 16);
			K.Collide(A, B);
		}
	}

	/** The body of a fort's wall: X0..X1 thick (the outside at X1, battered), Y0..Y1 long, from far down up to its walk. */
	void WallBody(FKit& K, double X0, double X1, double Y0, double Y1, uint8 SkipEnds)
	{
		const FColor Cols[6] = { FortStone(), FortStone(), FortStone(), FortStone(), FortStone(), FortTop() };
		K.Box(FVector(X0, Y0, -400), FVector(X1, Y1, FortH), Cols, uint8(16 | SkipEnds));
		// The batter at the foot of the outer face, and a string course under the parapet.
		K.Box(FVector(X1, Y0, -400), FVector(X1 + 60, Y1, 60), FortStone(), uint8(16 | SkipEnds));
		K.Box(FVector(X1, Y0, FortH - 40), FVector(X1 + 12, Y1, FortH - 20), FortTop(), SkipEnds);
		K.Collide(FVector(X0, Y0, -400), FVector(X1 + 60, Y1, FortH));
	}

	void Bollard(FKit& K, const FVector& At)
	{
		K.Cyl(At, FQuat::Identity, 14, 12, 50, 10, IronCol(), false, false);
		K.Cyl(At + FVector(0, 0, 50), FQuat::Identity, 17, 17, 8, 10, IronCol(), true, false);
		K.Collide(At - FVector(17, 17, 0), At + FVector(17, 17, 58));
	}

	void LanternPost(FKit& K, const FVector& At)
	{
		K.Box(At + FVector(-8, -8, 0), At + FVector(8, 8, 300), Wood());
		K.Collide(At + FVector(-8, -8, 0), At + FVector(8, 8, 300));
		WallLantern(K, FFrame(At + FVector(8, 0, 250), 0.0));
	}

	/**
	 * 6 m of a wooden pier on piles, its deck at Z = 0: boards across it a finger apart, none quite like the next (width,
	 * height, length and wear), three stringers under them, two bents of round piles (no two the same size, none quite
	 * upright) under cap beams, and cross braces. A pier's end has bollards, a lantern, a ladder and rope fenders.
	 */
	void PierBody(FKit& K, bool bHead, int32 Variant)
	{
		const double Hx = 300.0, Hy = 200.0;
		FRandomStream Rng(9173 + Variant * 101 + (bHead ? 7 : 0));
		const FColor Pile = Surf(84, 64, 46, ESurf::Timber), Beam = Surf(96, 72, 50, ESurf::Timber), Board = Surf(132, 100, 66, ESurf::Planks);
		double X = -Hx;
		while (X < Hx - 1.0)
		{
			const double Wd = FMath::Min(Rng.FRandRange(19.0, 27.0), Hx - X);
			const double Gap = FMath::Min(Rng.FRandRange(0.8, 1.8), Wd * 0.2);
			const double Z = Rng.FRandRange(-0.7, 0.3);
			const double Y0 = -Hy + Rng.FRandRange(-7.0, 3.0), Y1 = Hy + Rng.FRandRange(-3.0, 7.0);
			K.Box(FVector(X, Y0, -7.0 + Z), FVector(X + Wd - Gap, Y1, Z), Tone(Board, Rng.FRandRange(0.74f, 1.12f)));
			X += Wd;
		}
		K.Collide(FVector(-Hx, -Hy, -12), FVector(Hx, Hy, 0));
		for (double Y : { -Hy + 24.0, 0.0, Hy - 24.0 })
		{
			K.Box(FVector(-Hx, Y - 9, -32), FVector(Hx, Y + 9, -7), Beam);
		}
		for (double Xb : { -Hx + 30.0, Hx - 30.0 })
		{
			K.Box(FVector(Xb - 11, -Hy - 8, -54), FVector(Xb + 11, Hy + 8, -32), Beam);
			for (double Y : { -Hy + 12.0, Hy - 12.0 })
			{
				// (Long enough to reach the floor where the big ships lie alongside: in the shallows they go on into the sand.)
				const double R = Rng.FRandRange(13.0, 18.0);
				const FVector Top(Xb + Rng.FRandRange(-4.0, 4.0), Y + Rng.FRandRange(-3.0, 3.0), -30.0);
				const FVector Down = FVector(Rng.FRandRange(-0.035, 0.035), Rng.FRandRange(-0.035, 0.035), -1.0).GetSafeNormal();
				K.Rod(Top + Down * (bHead && Xb > 0 ? 1600.0 : 1520.0), Top, R, 10, Tone(Pile, Rng.FRandRange(0.78f, 1.06f)), true);
			}
		}
		// Braces between the bents, crossed, down each side.
		for (double Y : { -Hy + 12.0, Hy - 12.0 })
		{
			K.Beam(FVector(-Hx + 30, Y, -330), FVector(Hx - 30, Y, -60), 8, 14, Pile);
			K.Beam(FVector(-Hx + 30, Y, -60), FVector(Hx - 30, Y, -330), 8, 14, Pile);
		}
		if (bHead)
		{
			Bollard(K, FVector(Hx - 50, -Hy + 40, 0));
			Bollard(K, FVector(Hx - 50, Hy - 40, 0));
			LanternPost(K, FVector(Hx - 20, 0, 0));
			// A ladder down to the water.
			for (double Z = -20.0; Z > -400.0; Z -= 30.0)
			{
				K.Box(FVector(Hx + 6, -30, Z - 3), FVector(Hx + 12, 30, Z), Pile);
			}
			for (double Y : { -32.0, 30.0 })
			{
				K.Box(FVector(Hx + 4, Y - 2, -420), FVector(Hx + 12, Y + 2, 40), Pile);
			}
			// Rope fenders hung over the sides.
			const FColor Rope = Surf(150, 128, 90, ESurf::Cloth);
			for (double Xf : { -Hx + 80.0, 0.0, Hx - 110.0 })
			{
				for (double Sy : { -1.0, 1.0 })
				{
					K.Cyl(FVector(Xf, Sy * (Hy + 9.0), -95.0), FQuat::Identity, 11.0, 11.0, 70.0, 8, Rope, true, true);
					K.Rod(FVector(Xf, Sy * (Hy + 6.0), -25.0), FVector(Xf, Sy * (Hy - 10.0), 2.0), 1.5, 4, Rope, false);
				}
			}
		}
	}

	/** 6 m of ramp from a pier's deck down to the ground: planks across it on two stringers, its foot on a bed of stones. */
	void PierRampBody(FKit& K)
	{
		const double Len = 600.0, Fall = 100.0, Hy = 200.0;
		const FColor Beam = Surf(96, 72, 50, ESurf::Timber), Board = Surf(132, 100, 66, ESurf::Planks), Stone = Surf(132, 126, 114, ESurf::Rubble);
		FRandomStream Rng(5521);
		const FQuat Tilt(FVector(0, 1, 0), FMath::Atan2(Fall, Len));
		double X = 0.0;
		while (X < Len - 1.0)
		{
			const double Wd = FMath::Min(Rng.FRandRange(19.0, 27.0), Len - X);
			const double Mid = X + Wd * 0.5;
			const double Y0 = -Hy + Rng.FRandRange(-7.0, 3.0), Y1 = Hy + Rng.FRandRange(-3.0, 7.0);
			K.OBB(FVector(Mid, (Y0 + Y1) * 0.5, -Fall * Mid / Len - 3.5 + Rng.FRandRange(-0.6, 0.4)), Tilt, FVector((Wd - 1.2) * 0.5, (Y1 - Y0) * 0.5, 3.5),
				Tone(Board, Rng.FRandRange(0.74f, 1.12f)));
			X += Wd;
		}
		for (double Y : { -Hy + 24.0, 0.0, Hy - 24.0 })
		{
			K.Beam(FVector(0, Y, -20.0), FVector(Len, Y, -20.0 - Fall), 18.0, 25.0, Beam);
		}
		// The stones its lower half rests on, down into the ground, and the sill at its foot.
		const double Xs = 260.0;
		auto Zt = [&](double Xx) { return -Fall * Xx / Len - 14.0; };
		for (double S : { -1.0, 1.0 })
		{
			const double Y = S * (Hy - 10.0);
			K.Quad(FVector(Xs, Y, Zt(Xs)), FVector(Len + 30.0, Y, Zt(Len + 30.0)), FVector(Len + 30.0, Y, -420.0), FVector(Xs, Y, -420.0), FVector(0, S, 0), Stone);
		}
		K.Quad(FVector(Xs, -Hy + 10, Zt(Xs)), FVector(Xs, Hy - 10, Zt(Xs)), FVector(Xs, Hy - 10, -420.0), FVector(Xs, -Hy + 10, -420.0), FVector(-1, 0, 0), Stone);
		K.Box(FVector(Len - 6.0, -Hy - 12.0, -Fall - 120.0), FVector(Len + 34.0, Hy + 12.0, -Fall + 1.0), Surf(150, 144, 132, ESurf::Ashlar), 16);
		for (double Y : { -Hy + 14.0, Hy - 14.0 })
		{
			K.Rod(FVector(120.0, Y, -500.0), FVector(120.0, Y, -30.0), 13.0, 10, Tone(Beam, 0.85f), false);
		}
		K.Hull({ FVector(0, -Hy, 0), FVector(0, Hy, 0), FVector(Len, -Hy, -Fall), FVector(Len, Hy, -Fall), FVector(0, -Hy, -40), FVector(0, Hy, -40),
			FVector(Len, -Hy, -Fall - 200.0), FVector(Len, Hy, -Fall - 200.0) });
	}

	/**
	 * How high a lane's surface stands, A of the way from its middle (0) to its edge (1): a low crown, level with the
	 * ground at Level, then dipping under it.
	 */
	double LaneRise(double A, double Crown, double Level, double Power, double Sink)
	{
		const double Z = Crown * (1.0 - FMath::Pow(FMath::Max(A, 0.0) / Level, Power));
		return A > Level ? Z - Sink * FMath::Square((A - Level) / (1.0 - Level)) : Z;
	}

	/** One of a lane's pieces (see ELanePiece). */
	void LaneBody(FKit& K, bool bCobble, int32 Piece)
	{
		const FColor Col = bCobble ? Surf(124, 120, 112, ESurf::Cobbles) : Surf(104, 84, 60, ESurf::Dirt);
		if (Piece == LaneFlat)
		{
			K.Box(FVector(-200, -200, -45), FVector(200, 200, 0), Col, 16);
			return;
		}
		const FProcNoise Noise(4177 + Piece * 31 + (bCobble ? 7 : 0));
		const double Crown = bCobble ? 6.0 : 7.0, Level = bCobble ? 0.88 : 0.78, Power = bCobble ? 3.0 : 2.5, Sink = bCobble ? 18.0 : 16.0;
		const double Wander = bCobble ? 0.07 : 0.24;
		auto Height = [&](double X, double Y, double A, double Fade)
		{
			double Z = LaneRise(A, Crown, Level, Power, Sink);
			Z += Fade * (bCobble ? 0.8 : 1.6) * Noise.Fbm2(X / 70.0 + 9.1, Y / 70.0, 3);
			return Z;
		};
		// (Darker, and going to grass, towards the edges of an earth lane; the gutters of a street damp.)
		auto Shade = [&](double A, double Rut)
		{
			FColor C = Tone(Col, float(1.0 - 0.2 * Rut));
			const double Edge = FMath::SmoothStep(Level * 0.72, 1.0, A);
			const FColor To = bCobble ? Tone(Col, 0.7f) : As(FColor(92, 92, 52), ESurf::Dirt);
			return FColor(uint8(FMath::Lerp(double(C.R), double(To.R), Edge)), uint8(FMath::Lerp(double(C.G), double(To.G), Edge)), uint8(FMath::Lerp(double(C.B), double(To.B), Edge)), C.A);
		};
		TArray<FVector> P;
		TArray<FColor> Cs;
		if (Piece == LanePatch)
		{
			constexpr int32 Rings = 11, Round = 40;
			for (int32 r = 0; r < Rings; ++r)
			{
				const double Ar = FMath::Pow(double(r) / (Rings - 1), 0.75);
				for (int32 a = 0; a <= Round; ++a)
				{
					const double An = 2.0 * PI * (a % Round) / Round;
					const FVector2D Dir(FMath::Cos(An), FMath::Sin(An));
					const double A = Ar * (1.0 + Wander * Noise.Fbm2(Dir.X * 1.6 + 5.0, Dir.Y * 1.6 + 5.0, 3));
					P.Add(FVector(Dir * (Ar * 200.0), Height(Dir.X * Ar * 200.0, Dir.Y * Ar * 200.0, A, 1.0)));
					Cs.Add(Shade(A, 0.0));
				}
			}
			K.Sheet(P, Rings, Round + 1, FVector::UpVector, [&](int32 u, int32 v) { return Cs[u * (Round + 1) + v]; });
			return;
		}
		constexpr int32 NX = 21, NY = 33;
		for (int32 i = 0; i < NX; ++i)
		{
			const double X = -200.0 + 400.0 * i / (NX - 1);
			// (Every piece's ends the same, so one runs on into the next.)
			const double Fade = FMath::SmoothStep(0.0, 70.0, 200.0 - FMath::Abs(X));
			for (int32 j = 0; j < NY; ++j)
			{
				const double T = -1.0 + 2.0 * j / (NY - 1);
				const double Side = T < 0.0 ? -1.0 : 1.0;
				const double A = FMath::Abs(T) * (1.0 + Wander * Fade * Noise.Fbm2(X / 110.0 + Side * 7.3, Side * 3.1 + Piece * 5.7, 3));
				const double Rut = bCobble ? 0.0 : FMath::Exp(-FMath::Square((FMath::Abs(T) - 0.38) / 0.075));
				P.Add(FVector(X, T * 200.0, Height(X, T * 200.0, A, Fade) - 4.0 * Rut));
				Cs.Add(Shade(A, Rut));
			}
		}
		K.Sheet(P, NX, NY, FVector::UpVector, [&](int32 u, int32 v) { return Cs[u * NY + v]; });
	}

	/** A round fruit or root, R cm across half: a few facets, shaded round. */
	void Fruit(FKit& K, const FVector& C, double R, const FColor& Col)
	{
		constexpr int32 Rings = 6, Round = 9;
		TArray<FVector> P;
		for (int32 r = 0; r < Rings; ++r)
		{
			const double La = PI * (double(r) / (Rings - 1) - 0.5);
			for (int32 a = 0; a <= Round; ++a)
			{
				const double An = 2.0 * PI * (a % Round) / Round;
				P.Add(C + FVector(FMath::Cos(An) * FMath::Cos(La), FMath::Sin(An) * FMath::Cos(La), FMath::Sin(La) * 0.92) * R);
			}
		}
		// (Facing out of its middle: triangle by triangle.)
		TArray<int32> Ids;
		for (const FVector& V : P)
		{
			const FVector N = (V - C).GetSafeNormal();
			Ids.Add(K.S.AddVertex(V, N, FVector2D(V.X + V.Y, V.Z) * 0.01, Col));
		}
		for (int32 r = 0; r + 1 < Rings; ++r)
		{
			for (int32 a = 0; a < Round; ++a)
			{
				const int32 I0 = r * (Round + 1) + a, I1 = I0 + 1, I2 = I1 + Round + 1, I3 = I0 + Round + 1;
				const FVector Out = ((P[I0] + P[I1] + P[I2] + P[I3]) * 0.25 - C).GetSafeNormal();
				if (r > 0)
				{
					K.S.AddTriFacing(Ids[I0], Ids[I1], Ids[I2], Out);
				}
				if (r + 2 < Rings)
				{
					K.S.AddTriFacing(Ids[I0], Ids[I2], Ids[I3], Out);
				}
			}
		}
	}

	void Wheel(FKit& K, const FVector& C, double R, const FColor& Col)
	{
		const FQuat Q = FQuat::FindBetweenNormals(FVector::UpVector, FVector(0, 1, 0));
		const FColor Tyre = Surf(62, 58, 54, ESurf::Iron);
		if (R < 40.0)
		{
			// A gun carriage's truck: a solid disc of wood on its axle.
			K.Cyl(C - FVector(0, 5, 0), Q, R, R, 10, 20, Col, true, true);
			K.Cyl(C - FVector(0, 9, 0), Q, 6, 6, 18, 10, Tyre, true, true);
			return;
		}
		// The rim in lengths of ash, an iron tyre round it, spokes into a turned hub.
		constexpr int32 Num = 20;
		for (int32 s = 0; s < Num; ++s)
		{
			const double A0 = 2.0 * PI * s / Num, A1 = 2.0 * PI * (s + 1.06) / Num;
			K.Beam(C + FVector(FMath::Cos(A0), 0, FMath::Sin(A0)) * (R - 5.5), C + FVector(FMath::Cos(A1), 0, FMath::Sin(A1)) * (R - 5.5), 7, 8, Col);
			const FVector T0 = C + FVector(FMath::Cos(A0), 0, FMath::Sin(A0)) * (R - 0.9), T1 = C + FVector(FMath::Cos(A1), 0, FMath::Sin(A1)) * (R - 0.9);
			K.Beam(T0, T1, 6, 1.6, Tyre);
		}
		K.Cyl(C - FVector(0, 11, 0), Q, 8, 10, 11, 12, Col, true, true);
		K.Cyl(C, Q, 10, 7, 13, 12, Col, true, true);
		K.Cyl(C - FVector(0, 13, 0), Q, 3.5, 3.5, 28, 8, Tyre, true, true);
		for (int32 s = 0; s < 10; ++s)
		{
			const double A = s * PI / 5.0;
			K.Beam(C, C + FVector(FMath::Cos(A) * (R - 7), 0, FMath::Sin(A) * (R - 7)), 3.6, 4.6, Col);
		}
	}
}

void BuildPart(FKit& K, EKind Kind, EStyle Style, int32 Variant)
{
	switch (Kind)
	{
	case EKind::FortWall:
	{
		// 20 m of wall: the walk on top (inside half), a parapet with gun ports on the outside.
		WallBody(K, -WallThick * 0.5, WallThick * 0.5, -WallLen * 0.5, WallLen * 0.5, 4 | 8);
		Parapet(K, WallThick * 0.5 - 90.0, WallThick * 0.5, -WallLen * 0.5, WallLen * 0.5, 400.0);
		break;
	}
	case EKind::FortGate:
	{
		const double Gw = 220.0, Gh = 460.0;
		WallBody(K, -WallThick * 0.5, WallThick * 0.5, -WallLen * 0.5, -Gw, 4);
		WallBody(K, -WallThick * 0.5, WallThick * 0.5, Gw, WallLen * 0.5, 8);
		// Over the gateway.
		const FColor Cols[6] = { FortStone(), FortStone(), FortStone(), FortStone(), FortStone(), FortTop() };
		K.Box(FVector(-WallThick * 0.5, -Gw, Gh), FVector(WallThick * 0.5 + 60, Gw, FortH), Cols, 0);
		K.Collide(FVector(-WallThick * 0.5, -Gw, Gh), FVector(WallThick * 0.5 + 60, Gw, FortH));
		// The arch's stones, a keystone and a carved panel over it.
		for (double S : { -1.0, 1.0 })
		{
			K.Box(FVector(WallThick * 0.5 + 60, S * Gw - 30, 0), FVector(WallThick * 0.5 + 80, S * Gw + 30, Gh + 40), Surf(176, 168, 152, ESurf::Ashlar));
		}
		K.Box(FVector(WallThick * 0.5 + 60, -Gw - 30, Gh), FVector(WallThick * 0.5 + 80, Gw + 30, Gh + 60), Surf(176, 168, 152, ESurf::Ashlar));
		K.Box(FVector(WallThick * 0.5 + 62, -110, Gh + 90), FVector(WallThick * 0.5 + 84, 110, Gh + 230), Surf(190, 182, 166, ESurf::Ashlar));
		// The gates, open against the passage's walls; the road through it.
		for (double S : { -1.0, 1.0 })
		{
			K.Box(FVector(WallThick * 0.5 - 220, S * (Gw - 8) - 4, 0), FVector(WallThick * 0.5 - 10, S * (Gw - 8) + 4, Gh - 10), As(DarkWood(), ESurf::Planks));
		}
		K.Box(FVector(-WallThick * 0.5 - 100, -Gw, -40), FVector(WallThick * 0.5 + 200, Gw, 2), Surf(132, 128, 120, ESurf::Cobbles));
		Parapet(K, WallThick * 0.5 - 90.0, WallThick * 0.5, -WallLen * 0.5, WallLen * 0.5, 400.0);
		WallLantern(K, FFrame(FVector(WallThick * 0.5 + 80, -Gw - 80, 300), 0.0));
		WallLantern(K, FFrame(FVector(WallThick * 0.5 + 80, Gw + 80, 300), 0.0));
		break;
	}
	case EKind::FortBastion:
	{
		// A platform 14 m square: its outer sides +X and +Y carry the parapet; the walls join it on -X and -Y.
		const double H = 700.0;
		const FColor Cols[6] = { FortStone(), FortStone(), FortStone(), FortStone(), FortStone(), FortTop() };
		K.Box(FVector(-H, -H, -400), FVector(H, H, FortH), Cols, 16);
		K.Box(FVector(H, -H, -400), FVector(H + 60, H + 60, 60), FortStone(), 16);
		K.Box(FVector(-H, H, -400), FVector(H, H + 60, 60), FortStone(), 16);
		K.Collide(FVector(-H, -H, -400), FVector(H + 60, H + 60, FortH));
		Parapet(K, H - 90.0, H, -H, H - 90.0, 400.0);
		Parapet(K, -H, H, H - 90.0, H, 400.0, true);
		// A sentry box on the outer corner.
		const FVector C(H - 50.0, H - 50.0, FortH);
		K.Cyl(C, FQuat::Identity, 75, 75, 260, 10, FortStone(), false, false);
		K.Cyl(C + FVector(0, 0, 260), FQuat::Identity, 95, 4, 170, 10, Surf(78, 82, 90, ESurf::Shingles), false, true);
		K.Collide(C - FVector(75, 75, 0), C + FVector(75, 75, 260));
		break;
	}
	case EKind::FortStairs:
	{
		// Up along +Y from the ground at Y = -500 to the walk at 6 m; 2.5 m wide; one side against the wall (+X).
		const int32 Steps = 20;
		const double Run = 1000.0 / Steps, Rise = FortH / Steps;
		for (int32 i = 0; i < Steps; ++i)
		{
			const double Y0 = -500.0 + i * Run;
			const FVector Mn(-125, Y0, -100), Mx(125, Y0 + Run, (i + 1) * Rise);
			const FColor Cols[6] = { FortStone(), FortStone(), FortStone(), FortStone(), FortStone(), FortTop() };
			K.Box(Mn, Mx, Cols, 16);
			K.Collide(Mn, Mx);
		}
		break;
	}
	case EKind::Cannon:
	{
		// The barrel along +X on a wooden carriage with four small wheels.
		const FColor Iron = Surf(40, 40, 42, ESurf::Iron);
		const FColor Car = Surf(110, 74, 44, ESurf::Timber);
		const double Zb = 80.0;
		const FQuat Q = FQuat::FindBetweenNormals(FVector::UpVector, FVector(1, 0, 0));
		K.Cyl(FVector(-90, 0, Zb), Q, 20, 14, 280, 12, Iron, true, true);
		K.Cyl(FVector(-104, 0, Zb), Q, 12, 20, 14, 12, Iron, false, true);
		K.Cyl(FVector(184, 0, Zb), Q, 16, 16, 10, 12, Iron, true, false);
		K.Rod(FVector(0, -28, Zb), FVector(0, 28, Zb), 6, 8, Iron);
		for (double S : { -1.0, 1.0 })
		{
			K.Box(FVector(-120, S * 24 - 6, 25), FVector(60, S * 24 + 6, Zb + 5), Car);
			Wheel(K, FVector(-90, S * 34, 26), 26, Car);
			Wheel(K, FVector(40, S * 34, 30), 30, Car);
		}
		K.Box(FVector(-120, -24, 25), FVector(-90, 24, 45), Car);
		K.Hull({ FVector(-130, -50, 0), FVector(70, -50, 0), FVector(-130, 50, 0), FVector(70, 50, 0), FVector(-130, -30, Zb + 20), FVector(190, -20, Zb + 20),
			FVector(-130, 30, Zb + 20), FVector(190, 20, Zb + 20) });
		// A few round shot in a pile beside it.
		for (int32 b = 0; b < 4; ++b)
		{
			K.Cyl(FVector(-60 + (b % 2) * 18, -80 + (b / 2) * 18, 0), FQuat::Identity, 8, 8, 15, 8, Iron, true, false);
		}
		break;
	}
	case EKind::Flagpole:
	{
		K.Cyl(FVector::ZeroVector, FQuat::Identity, 12, 6, 1300, 8, Surf(230, 226, 214, ESurf::Timber), true, false);
		K.Collide(FVector(-12, -12, 0), FVector(12, 12, 1300));
		K.Cyl(FVector(0, 0, -60), FQuat::Identity, 50, 50, 60, 8, FortStone(), true, false);
		// A swallow-tailed flag: two colours, both sides.
		const FColor Red = Surf(160, 38, 34, ESurf::Cloth), White = Surf(230, 224, 210, ESurf::Cloth);
		const FVector A(6, 0, 1270), B(6, 0, 1150), C(186, 0, 1150), D(186, 0, 1270), M(150, 0, 1210);
		const FVector Top[4] = { A, FVector(6, 0, 1210), FVector(186, 0, 1210), D };
		const FVector Bot[4] = { FVector(6, 0, 1210), B, C, FVector(186, 0, 1210) };
		K.PolyBoth(Top, FVector(0, 1, 0), Red);
		K.PolyBoth(Bot, FVector(0, 1, 0), White);
		break;
	}
	case EKind::Pier:
		PierBody(K, false, Variant);
		break;
	case EKind::PierHead:
		PierBody(K, true, Variant);
		break;
	case EKind::Quay:
	{
		// A stone quay: its top paved at Z = 0, its face to the sea at +X, 10 m along Y.
		const FColor Cols[6] = { FortStone(), FortStone(), FortStone(), FortStone(), FortStone(), Paving() };
		K.Box(FVector(-200, -500, -800), FVector(200, 500, 0), Cols, 16 | 4 | 8);
		K.Box(FVector(200, -500, -800), FVector(230, 500, -300), FortStone(), 16 | 4 | 8);
		K.Box(FVector(185, -500, -10), FVector(215, 500, 8), Surf(176, 168, 152, ESurf::Ashlar), 4 | 8);
		K.Collide(FVector(-200, -500, -800), FVector(215, 500, 0));
		Bollard(K, FVector(150, -250, 0));
		Bollard(K, FVector(150, 250, 0));
		break;
	}
	case EKind::Stall:
	{
		const double Hx = 110.0, Hy = 150.0;
		for (int32 c = 0; c < 4; ++c)
		{
			const double X = (c & 1) ? Hx - 8 : -Hx, Y = (c & 2) ? Hy - 8 : -Hy;
			K.Box(FVector(X, Y, 0), FVector(X + 8, Y + 8, (c & 1) ? 230 : 260), Wood());
			K.Collide(FVector(X, Y, 0), FVector(X + 8, Y + 8, 230));
		}
		// The counter at the front, a shelf behind.
		K.Box(FVector(Hx - 70, -Hy + 8, 0), FVector(Hx - 8, Hy - 8, 88), Boards());
		K.Box(FVector(Hx - 74, -Hy + 4, 88), FVector(Hx - 4, Hy - 4, 94), Wood());
		K.Collide(FVector(Hx - 74, -Hy + 4, 0), FVector(Hx - 4, Hy - 4, 94));
		// The awning: stripes of the stall's colour and white, sloping down to the front, both sides drawn.
		const int32 Stripes = 6;
		for (int32 s = 0; s < Stripes; ++s)
		{
			const double Y0 = -Hy - 10 + (2 * Hy + 20) * s / Stripes, Y1 = -Hy - 10 + (2 * Hy + 20) * (s + 1) / Stripes;
			const FColor Col = (s & 1) ? Surf(232, 226, 210, ESurf::Cloth) : Painted(EPaint::Awning, false);
			const FVector P[4] = { FVector(-Hx - 10, Y0, 262), FVector(Hx + 30, Y0, 222), FVector(Hx + 30, Y1, 222), FVector(-Hx - 10, Y1, 262) };
			K.PolyBoth(P, FVector(0.25, 0, 1).GetSafeNormal(), Col);
			// A scalloped edge hanging from the front.
			const FVector E[4] = { FVector(Hx + 30, Y0, 222), FVector(Hx + 30, Y1, 222), FVector(Hx + 30, Y1, 200), FVector(Hx + 30, Y0, 200) };
			K.PolyBoth(E, FVector(1, 0, 0), Col);
		}
		// Wares on the counter: fruit and vegetables in baskets, or fish and bolts of cloth.
		FProcRandom Rng(91u + Variant);
		static const FColor FruitCols[] = { FColor(196, 52, 36), FColor(230, 160, 40), FColor(110, 150, 50), FColor(150, 40, 90), FColor(220, 200, 80) };
		for (double Y = -Hy + 30.0; Y < Hy - 30.0; Y += 52.0)
		{
			const FVector B(Hx - 40, Y, 94);
			if (Variant == 0)
			{
				// A round basket of fruit or roots heaped up in it, each a little different.
				const FColor Wicker = Surf(158, 122, 74, ESurf::Timber);
				K.Cyl(B, FQuat::Identity, 17, 22, 13, 14, Wicker, false, true);
				K.Cyl(B + FVector(0, 0, 12), FQuat::Identity, 23, 23, 3, 14, Tone(Wicker, 0.85f), false, false);
				K.Cyl(B + FVector(0, 0, 9), FQuat::Identity, 21, 21, 1, 14, Tone(Wicker, 0.4f), true, false);
				const FColor Kind0 = FruitCols[Rng.RangeInt(0, 4)];
				const double Rf = Rng.Range(4.4f, 6.2f);
				for (int32 Tier = 0; Tier < 3; ++Tier)
				{
					const double Ring = 16.0 - Tier * 7.0;
					const int32 Num = FMath::Max(1, int32(2.0 * PI * Ring / (Rf * 2.05)));
					for (int32 f = 0; f < Num; ++f)
					{
						const double An = 2.0 * PI * (f + 0.5 * Tier) / Num + Rng.Range(-0.12f, 0.12f);
						Fruit(K, B + FVector(FMath::Cos(An) * Ring, FMath::Sin(An) * Ring, 12.0 + Tier * Rf * 1.25 + Rng.Range(-1.f, 1.f)), Rf * Rng.Range(0.88f, 1.08f),
							As(Tone(As(Kind0, ESurf::Cloth), Rng.Range(0.78f, 1.12f)), ESurf::Cloth));
					}
				}
			}
			else if (Rng.Unit() < 0.5f)
			{
				K.Box(B + FVector(-24, -20, 0), B + FVector(24, 20, 6), Surf(150, 150, 146, ESurf::Iron));
				for (int32 f = 0; f < 3; ++f)
				{
					K.OBB(B + FVector(0, -12 + f * 12, 9), FQuat(FVector::UpVector, 0.3 * f), FVector(18, 4, 3), Surf(150, 160, 170, ESurf::Iron));
				}
			}
			else
			{
				K.Rod(B + FVector(0, -20, 12), B + FVector(0, 20, 12), 11, 8, As(FruitCols[Rng.RangeInt(0, 4)], ESurf::Cloth));
			}
		}
		Barrel(K, FVector(-Hx + 40, -Hy + 45, 0), 0.8, false);
		Crate(K, FFrame(FVector(-Hx + 40, Hy - 45, 0), 12.0), 60);
		break;
	}
	case EKind::Well:
	{
		const FColor St = Surf(150, 146, 136, ESurf::Rubble);
		K.Cyl(FVector(0, 0, -100), FQuat::Identity, 85, 85, 185, 16, St, false, false);
		K.Cyl(FVector(0, 0, 70), FQuat::Identity, 90, 90, 15, 16, Surf(170, 164, 152, ESurf::Ashlar), true, false);
		// Its inside, dark, and the water down in it.
		K.Cyl(FVector(0, 0, 85), FQuat(FVector(1, 0, 0), PI), 62, 62, 160, 16, Surf(40, 38, 36, ESurf::Rubble), false, false);
		K.Cyl(FVector(0, 0, -60), FQuat::Identity, 62, 62, 1, 16, Surf(30, 44, 50, ESurf::Glass), true, false);
		K.Hull([]()
		{
			TArray<FVector> P;
			for (int32 i = 0; i < 12; ++i)
			{
				const double A = 2.0 * PI * i / 12;
				P.Add(FVector(FMath::Cos(A) * 90, FMath::Sin(A) * 90, 0));
				P.Add(FVector(FMath::Cos(A) * 90, FMath::Sin(A) * 90, 85));
			}
			return P;
		}());
		// Posts, a little roof, the windlass and its bucket.
		for (double Y : { -95.0, 87.0 })
		{
			K.Box(FVector(-6, Y, 85), FVector(6, Y + 8, 250), Wood());
		}
		K.Rod(FVector(0, -90, 170), FVector(0, 90, 170), 7, 8, Wood());
		K.Box(FVector(-1, -1, 90), FVector(1, 1, 168), Surf(150, 128, 90, ESurf::Cloth));
		K.Cyl(FVector(0, 0, 60), FQuat::Identity, 14, 16, 26, 10, Surf(132, 92, 54, ESurf::Planks), true, true);
		FRoofShape R;
		R.X0 = -70;
		R.X1 = 70;
		R.Y0 = -110;
		R.Y1 = 110;
		R.Ze = 250;
		R.RidgeAxis = 1;
		R.Pitch = 40;
		R.Overhang = 15;
		R.VergeLo = R.VergeHi = 15;
		R.T = 8;
		Roof(K, R, Style == EStyle::Colonial ? Surf(178, 92, 58, ESurf::Tiles) : Surf(92, 72, 54, ESurf::Shingles), Surf(100, 74, 50, ESurf::Planks),
			Surf(100, 74, 50, ESurf::Planks), false);
		break;
	}
	case EKind::LaneCobble:
	case EKind::LaneDirt:
		LaneBody(K, Kind == EKind::LaneCobble, Variant);
		break;
	case EKind::Plaza:
		K.Collide(FVector(-200, -200, -45), FVector(200, 200, 0));
		LaneBody(K, Variant == 0, LaneFlat);
		break;
	case EKind::PierRamp:
		PierRampBody(K);
		break;
	case EKind::Fence:
	{
		const FColor W = Surf(118, 94, 66, ESurf::Timber);
		K.Box(FVector(-6, -150, 0), FVector(6, -138, 115), W);
		K.Box(FVector(-6, -150, -40), FVector(6, -138, 0), W, 16);
		for (double Z : { 48.0, 92.0 })
		{
			K.Box(FVector(-4, -150, Z), FVector(4, 150, Z + 10), W);
		}
		K.Collide(FVector(-6, -150, 0), FVector(6, 150, 110));
		break;
	}
	case EKind::Picket:
	{
		const FColor W = Surf(226, 224, 216, ESurf::Planks);
		for (double Z : { 30.0, 75.0 })
		{
			K.Box(FVector(-6, -150, Z), FVector(-2, 150, Z + 8), W);
		}
		for (double Y = -144.0; Y < 150.0; Y += 13.0)
		{
			K.Box(FVector(-2, Y, -20), FVector(1, Y + 8, 96), W);
			K.Tri(FVector(1, Y, 96), FVector(1, Y + 8, 96), FVector(1, Y + 4, 104), FVector(1, 0, 0), W);
			K.Tri(FVector(-2, Y, 96), FVector(-2, Y + 8, 96), FVector(-2, Y + 4, 104), FVector(-1, 0, 0), W);
		}
		K.Box(FVector(-8, -150, -30), FVector(4, -140, 100), W);
		K.Collide(FVector(-8, -150, 0), FVector(4, 150, 100));
		break;
	}
	case EKind::StoneWall:
	{
		const FColor St = Surf(140, 134, 122, ESurf::Rubble);
		K.Box(FVector(-35, -150, -40), FVector(35, 150, 80), St, 16);
		K.Box(FVector(-28, -150, 80), FVector(28, 150, 100), Surf(128, 122, 112, ESurf::Rubble));
		K.Collide(FVector(-35, -150, 0), FVector(35, 150, 100));
		break;
	}
	case EKind::Barrels:
		Barrel(K, FVector(-30, -35, 0), 1.0, false);
		Barrel(K, FVector(35, -20, 0), 0.95, false);
		Barrel(K, FVector(0, 55, 0), 0.9, true, 20.0);
		K.Collide(FVector(-40, 25, 0), FVector(40, 85, 60));
		break;
	case EKind::Crates:
		Crate(K, FFrame(FVector(0, 0, 0), 0.0), 90);
		Crate(K, FFrame(FVector(5, 0, 90), 7.0), 75);
		Crate(K, FFrame(FVector(0, 95, 0), -5.0), 80);
		Sack(K, FFrame(FVector(-90, 30, 0), 20.0));
		Sack(K, FFrame(FVector(-88, 24, 23), -42.0));
		break;
	case EKind::Cart:
	{
		const FColor Bed = Surf(124, 92, 58, ESurf::Planks);
		K.Box(FVector(-120, -60, 60), FVector(120, 60, 70), Bed);
		for (double S : { -1.0, 1.0 })
		{
			K.Box(FVector(-120, S * 60 - 4, 70), FVector(120, S * 60 + 4, 110), Bed);
			Wheel(K, FVector(0, S * 72, 60), 60, Wood());
		}
		K.Box(FVector(-124, -60, 70), FVector(-116, 60, 110), Bed);
		K.Box(FVector(116, -60, 70), FVector(124, 60, 110), Bed);
		for (double S : { -1.0, 1.0 })
		{
			K.Beam(FVector(-20, S * 42, 56.5), FVector(330, S * 34, 56.5), 6, 7, Wood());
		}
		// (An axle under the bed, and sacks of meal heaped in the back of it.)
		K.Beam(FVector(0, -64, 56), FVector(0, 64, 56), 8, 8, Wood());
		for (const FVector4& Sk : { FVector4(-88, -20, 70, 4), FVector4(-86, 30, 70, 96), FVector4(-30, 12, 70, -8), FVector4(-62, -24, 93, 78), FVector4(-60, 22, 92, 104), FVector4(62, -14, 70, -36) })
		{
			Sack(K, FFrame(FVector(Sk.X, Sk.Y, Sk.Z), Sk.W));
		}
		K.Hull({ FVector(-125, -80, 0), FVector(125, -80, 0), FVector(-125, 80, 0), FVector(125, 80, 0), FVector(-125, -80, 115), FVector(125, -80, 115),
			FVector(-125, 80, 115), FVector(125, 80, 115) });
		break;
	}
	case EKind::Haystack:
	{
		const FColor Hay = Surf(188, 160, 92, ESurf::Thatch);
		K.Cyl(FVector(0, 0, -10), FQuat::Identity, 170, 190, 120, 14, Hay, false, false);
		K.Cyl(FVector(0, 0, 110), FQuat::Identity, 190, 30, 200, 14, Hay, true, false);
		K.Hull([]()
		{
			TArray<FVector> P;
			for (int32 i = 0; i < 10; ++i)
			{
				const double A = 2.0 * PI * i / 10;
				P.Add(FVector(FMath::Cos(A) * 180, FMath::Sin(A) * 180, 0));
				P.Add(FVector(FMath::Cos(A) * 185, FMath::Sin(A) * 185, 110));
			}
			P.Add(FVector(0, 0, 300));
			return P;
		}());
		break;
	}
	case EKind::Steps:
	{
		// Five steps up to Z = 100 at X = 0, the foot at X = 125.
		const FColor St = Surf(150, 146, 138, ESurf::Ashlar);
		for (int32 i = 0; i < 5; ++i)
		{
			const FVector Mn(25.0 * i, -80, -60), Mx(25.0 * (i + 1), 80, 100.0 - 20.0 * i);
			K.Box(Mn, Mx, St, 16);
			K.Collide(Mn, Mx);
		}
		break;
	}
	default:
		BuildYardPart(K, Kind, Variant);
		break;
	}
}

void PartInfo(EKind Kind, int32 Variant, FMeshDef& D)
{
	D.bBuilding = false;
	D.bDoor = false;
	auto Far = [&D](int32 Shape, const FVector& Center, const FVector& SizeCm, const FLinearColor& Col)
	{
		FFarPart P;
		P.Shape = Shape;
		P.Local = FTransform(FQuat::Identity, Center, SizeCm / 100.0);
		P.Color = Col;
		D.Far.Add(P);
	};
	const FLinearColor Stone = FLinearColor::FromSRGBColor(FColor(152, 148, 138));
	switch (Kind)
	{
	case EKind::FortWall:
	case EKind::FortGate:
		D.Foot = FBox2D(FVector2D(-WallThick * 0.5, -WallLen * 0.5), FVector2D(WallThick * 0.5 + 60.0, WallLen * 0.5));
		D.Height = FortH + ParapetH;
		Far(0, FVector(0, 0, -100), FVector(WallThick, WallLen, FortH + 100.0), Stone);
		if (Kind == EKind::FortGate)
		{
			D.Door = FVector(WallThick * 0.5 + 200.0, 0, 0);
			D.bDoor = true;
		}
		break;
	case EKind::FortBastion:
		D.Foot = FBox2D(FVector2D(-700, -700), FVector2D(760, 760));
		D.Height = FortH + 430.0;
		Far(0, FVector(0, 0, -100), FVector(1400, 1400, FortH + 100.0), Stone);
		break;
	case EKind::FortStairs:
		D.Foot = FBox2D(FVector2D(-125, -500), FVector2D(125, 500));
		D.Height = FortH;
		break;
	case EKind::Cannon:
		D.Foot = FBox2D(FVector2D(-130, -60), FVector2D(200, 60));
		D.Height = 110.f;
		break;
	case EKind::Flagpole:
		D.Foot = FBox2D(FVector2D(-50, -50), FVector2D(50, 50));
		D.Height = 1300.f;
		break;
	case EKind::Pier:
	case EKind::PierHead:
		D.Foot = FBox2D(FVector2D(-300, -200), FVector2D(300, 200));
		D.Height = Kind == EKind::PierHead ? 300.f : 10.f;
		Far(0, FVector(0, 0, -60), FVector(600, 400, 60), FLinearColor::FromSRGBColor(FColor(120, 92, 62)));
		break;
	case EKind::PierRamp:
		D.Foot = FBox2D(FVector2D(0, -200), FVector2D(630, 200));
		D.Height = 10.f;
		break;
	case EKind::Quay:
		D.Foot = FBox2D(FVector2D(-200, -500), FVector2D(230, 500));
		D.Height = 60.f;
		Far(0, FVector(0, 0, -300), FVector(400, 1000, 300), Stone);
		break;
	case EKind::Stall:
		D.Foot = FBox2D(FVector2D(-120, -160), FVector2D(140, 160));
		D.Height = 265.f;
		break;
	case EKind::Well:
		D.Foot = FBox2D(FVector2D(-110, -120), FVector2D(110, 120));
		D.Height = 320.f;
		break;
	case EKind::LaneCobble:
	case EKind::LaneDirt:
	case EKind::Plaza:
		D.Foot = FBox2D(FVector2D(-200, -200), FVector2D(200, 200));
		D.Height = 0.f;
		break;
	case EKind::Fence:
	case EKind::Picket:
	case EKind::StoneWall:
		D.Foot = FBox2D(FVector2D(-35, -150), FVector2D(35, 150));
		D.Height = 115.f;
		break;
	case EKind::Barrels:
	case EKind::Crates:
		D.Foot = FBox2D(FVector2D(-120, -80), FVector2D(80, 150));
		D.Height = 170.f;
		break;
	case EKind::Cart:
		D.Foot = FBox2D(FVector2D(-125, -80), FVector2D(330, 80));
		D.Height = 120.f;
		break;
	case EKind::Haystack:
		D.Foot = FBox2D(FVector2D(-190, -190), FVector2D(190, 190));
		D.Height = 310.f;
		break;
	case EKind::Steps:
		D.Foot = FBox2D(FVector2D(0, -80), FVector2D(125, 80));
		D.Height = 100.f;
		break;
	default:
		YardPartInfo(Kind, Variant, D);
		break;
	}
}
}
}
