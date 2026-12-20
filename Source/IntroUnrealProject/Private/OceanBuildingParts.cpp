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

	void PierBody(FKit& K, bool bHead)
	{
		const double Hx = 300.0, Hy = 200.0;
		const FColor Deck = Surf(132, 100, 66, ESurf::Planks), Pile = Surf(84, 64, 46, ESurf::Timber);
		const FColor Cols[6] = { Deck, Deck, Deck, Deck, Deck, Deck };
		// The deck's boards run across the pier (the UVs run along X: turn them by drawing it as a box whose top
		// pattern is along Y, i.e. the boards are lines of constant X).
		K.Box(FVector(-Hx, -Hy, -12), FVector(Hx, Hy, 0), Cols, 0);
		K.Collide(FVector(-Hx, -Hy, -12), FVector(Hx, Hy, 0));
		for (double Y : { -Hy + 20.0, 0.0, Hy - 20.0 })
		{
			K.Box(FVector(-Hx, Y - 10, -42), FVector(Hx, Y + 10, -12), Pile);
		}
		for (double X : { -Hx + 30.0, Hx - 30.0 })
		{
			for (double Y : { -Hy + 15.0, Hy - 15.0 })
			{
				// (Long enough to reach the floor where the big ships lie alongside: in the shallows they go on into the sand.)
				K.Cyl(FVector(X, Y, -1500), FQuat::Identity, 15, 15, bHead && X > 0 ? 1580.0 : 1500.0, 10, Pile, true, false);
			}
			K.Box(FVector(X - 10, -Hy, -60), FVector(X + 10, Hy, -40), Pile);
		}
		// Cross braces under the deck.
		K.Beam(FVector(-Hx + 30, -Hy + 15, -300), FVector(Hx - 30, -Hy + 15, -50), 8, 14, Pile);
		K.Beam(FVector(-Hx + 30, Hy - 15, -300), FVector(Hx - 30, Hy - 15, -50), 8, 14, Pile);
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
		}
	}

	void Wheel(FKit& K, const FVector& C, double R, const FColor& Col)
	{
		const FQuat Q = FQuat::FindBetweenNormals(FVector::UpVector, FVector(0, 1, 0));
		K.Cyl(C - FVector(0, 4, 0), Q, R, R, 8, 16, Col, false, false);
		K.Cyl(C - FVector(0, 7, 0), Q, R - 6, R - 6, 14, 16, Col, false, false);
		K.Cyl(C - FVector(0, 10, 0), Q, 9, 9, 20, 8, Col, true, true);
		for (int32 s = 0; s < 6; ++s)
		{
			const double A = s * PI / 3.0;
			K.Beam(C, C + FVector(FMath::Cos(A) * (R - 4), 0, FMath::Sin(A) * (R - 4)), 4, 5, Col);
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
		PierBody(K, false);
		break;
	case EKind::PierHead:
		PierBody(K, true);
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
		static const FColor Fruit[] = { FColor(196, 52, 36), FColor(230, 160, 40), FColor(110, 150, 50), FColor(150, 40, 90), FColor(220, 200, 80) };
		for (double Y = -Hy + 30.0; Y < Hy - 30.0; Y += 52.0)
		{
			const FVector B(Hx - 40, Y, 94);
			if (Variant == 0)
			{
				K.Box(B + FVector(-22, -22, 0), B + FVector(22, 22, 14), Surf(170, 130, 80, ESurf::Timber));
				K.Box(B + FVector(-19, -19, 14), B + FVector(19, 19, 22), As(Fruit[Rng.RangeInt(0, 4)], ESurf::Cloth));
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
				K.Rod(B + FVector(0, -20, 12), B + FVector(0, 20, 12), 11, 8, As(Fruit[Rng.RangeInt(0, 4)], ESurf::Cloth));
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
	case EKind::Plaza:
	{
		const bool bCobble = Kind == EKind::LaneCobble || (Kind == EKind::Plaza && Variant == 0);
		if (Kind == EKind::Plaza)
		{
			K.Collide(FVector(-200, -200, -45), FVector(200, 200, 0));
		}
		const FColor Top = bCobble ? Surf(124, 120, 112, ESurf::Cobbles) : Surf(104, 84, 60, ESurf::Dirt);
		const FColor Cols[6] = { Top, Top, Top, Top, Top, Top };
		K.Box(FVector(-200, -200, -45), FVector(200, 200, 0), Cols, 16);
		break;
	}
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
			K.Beam(FVector(120, S * 40, 64), FVector(330, S * 34, 25), 6, 6, Wood());
		}
		Sack(K, FFrame(FVector(-50, 0, 70), 15.0));
		Sack(K, FFrame(FVector(30, 10, 70), -20.0));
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
		break;
	}
}
}
}
