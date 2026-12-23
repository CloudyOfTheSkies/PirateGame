// What stands in the yards and gardens (see OceanBuildingKit.h): wattle fences, the pump with its trough, a hen house, a
// thatched lean-to over the firewood, stacks of wood, and beds of vegetables.

#include "OceanBuildingGeo.h"
#include "ProcWorldNoise.h"

namespace OceanBuildings
{
namespace Geo
{
namespace
{
	/** Logs stacked from Y0 to Y1 and Rows high, lying along X (Len long) with their middles at X, on the ground at Z. */
	void YardLogs(FKit& K, double X, double Y0, double Y1, double Z, double Len, int32 Rows, FProcRandom& Rng)
	{
		constexpr double Rm = 6.6;
		constexpr int32 Sides = 9;
		for (int32 r = 0; r < Rows; ++r)
		{
			for (double Y = Y0 + Rm * (1.0 + (r & 1)); Y < Y1 - Rm * 0.6; Y += Rm * 2.0)
			{
				const double R = Rm * Rng.Range(0.82f, 1.04f), Half = Len * 0.5 + Rng.Range(-2.5f, 2.5f);
				const FVector C(X + Rng.Range(-2.f, 2.f), Y, Z + Rm + r * Rm * 1.76);
				const FColor Bark = Tone(Surf(112, 92, 70, ESurf::Timber), Rng.Range(0.75f, 1.1f)), Cut = Tone(Surf(196, 160, 112, ESurf::Timber), Rng.Range(0.8f, 1.08f));
				K.Rod(C - FVector(Half, 0, 0), C + FVector(Half, 0, 0), R, Sides, Bark, false);
				for (const double Side : { -1.0, 1.0 })
				{
					TArray<FVector> End;
					for (int32 i = 0; i < Sides; ++i)
					{
						const double A = 2.0 * PI * i / Sides;
						End.Add(C + FVector(Side * Half, FMath::Cos(A) * R, FMath::Sin(A) * R));
					}
					K.Poly(End, FVector(Side, 0, 0), Cut);
				}
			}
		}
	}

	/** Thatch over a plain slope from (X0, Z0), its high edge, to (X1, Z1), Half wide either way along Y and T thick, its edges rounded. */
	void YardThatch(FKit& K, double X0, double Z0, double X1, double Z1, double Half, double T, uint32 Seed)
	{
		const FColor Straw = Surf(172, 144, 88, ESurf::Thatch), Under = Surf(120, 98, 62, ESurf::Thatch);
		const FVector Along = FVector(X1 - X0, 0, Z1 - Z0), Up = FVector::CrossProduct(Along, FVector(0, 1, 0)).GetSafeNormal() * (X1 > X0 ? 1.0 : -1.0);
		const double Len = Along.Size();
		const FProcNoise Noise(Seed);
		auto Round = [T](double D) { return FMath::Sqrt(FMath::Max(1.0 - FMath::Square(1.0 - FMath::Clamp(D / (T * 1.1), 0.0, 1.0)), 0.0)); };
		constexpr int32 NU = 17, NV = 33;
		TArray<FVector> P;
		for (int32 u = 0; u < NU; ++u)
		{
			// (Closer together by the edges, where it curves.)
			const double A = 0.5 - 0.5 * FMath::Cos(PI * u / (NU - 1));
			for (int32 v = 0; v < NV; ++v)
			{
				const double B = -FMath::Cos(PI * v / (NV - 1)), Y = B * Half;
				const double Lump = 2.4 * Noise.Fbm2(A * Len / 60.0, Y / 60.0 + 3.0, 2);
				const double H = (T + Lump) * FMath::Min(Round(A * Len), 1.0) * Round((1.0 - A) * Len) * Round(Half - FMath::Abs(Y));
				P.Add(FVector(X0, Y, Z0) + Along * A + Up * H);
			}
		}
		K.Sheet(P, NU, NV, Up, [&](int32 u, int32) { return Tone(Straw, 0.9f + 0.1f * float(u) / (NU - 1)); });
		K.Quad(FVector(X0, -Half, Z0), FVector(X1, -Half, Z1), FVector(X1, Half, Z1), FVector(X0, Half, Z0), -Up, Under);
	}

	/** A leaf from Base, its way Yaw (radians) and Pitch up from level at its foot, bending over towards its tip. */
	void YardLeaf(FKit& K, const FVector& Base, double Yaw, double Pitch, double Len, double Wide, double Droop, const FColor& Col)
	{
		const FVector Out(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.0), Side(-Out.Y, Out.X, 0.0);
		FVector At = Base;
		static const double Widths[] = { 0.25, 1.0, 0.85, 0.12 };
		for (int32 i = 0; i < 3; ++i)
		{
			const double A = Pitch - Droop * i / 2.0;
			const FVector Way = Out * FMath::Cos(A) + FVector(0, 0, FMath::Sin(A)), N = FVector(0, 0, 1) * FMath::Cos(A) - Out * FMath::Sin(A);
			const FVector To = At + Way * (Len / 3.0);
			const double W0 = Wide * 0.5 * Widths[i], W1 = Wide * 0.5 * Widths[i + 1];
			const FVector P[4] = { At - Side * W0, At + Side * W0, To + Side * W1, To - Side * W1 };
			K.PolyBoth(P, N, Tone(Col, 0.9f + 0.09f * i));
			At = To;
		}
	}

	/** 3 m of wattle along Y: hazel rods woven in and out of a row of stakes. */
	void YardWattle(FKit& K)
	{
		FProcRandom Rng(311u);
		const FColor Stake = Surf(98, 80, 60, ESurf::Timber), Withy = Surf(138, 116, 86, ESurf::Timber);
		constexpr int32 Num = 6; // (an even number, half a gap from either end: the weave runs on into the next length)
		for (int32 i = 0; i < Num; ++i)
		{
			const double Y = -125.0 + 50.0 * i;
			const FQuat Lean = FQuat(FVector(1, 0, 0), Rng.Range(-0.03f, 0.03f));
			K.Cyl(FVector(0, Y, -45), Lean, 3.8, 3.0, 150.0 + Rng.Range(0.f, 12.f), 7, Tone(Stake, Rng.Range(0.85f, 1.1f)), true, false);
		}
		constexpr int32 Rows = 15;
		for (int32 r = 0; r < Rows; ++r)
		{
			const double Z = 5.0 + r * 6.3, R = Rng.Range(2.7f, 3.5f), Sign = (r & 1) ? 1.0 : -1.0;
			const FColor Col = Tone(Withy, Rng.Range(0.72f, 1.1f));
			FVector Last(0, -150, Z);
			for (int32 i = 0; i <= Num; ++i)
			{
				const FVector Gap(0, -100.0 + 50.0 * i, Z + (i < Num - 1 ? Rng.Range(-0.8f, 0.8f) : 0.f));
				if (i < Num)
				{
					const FVector Bow(Sign * ((i & 1) ? 1.0 : -1.0) * (R + 2.6), -125.0 + 50.0 * i, Z + Rng.Range(-0.8f, 0.8f));
					K.Rod(Last, Bow, R, 6, Col, false);
					K.Rod(Bow, Gap, R, 6, Col, false);
					Last = Gap;
				}
			}
		}
		K.Collide(FVector(-7, -150, 0), FVector(7, 150, 105));
	}

	/** A wooden pump, its spout over a stone trough at +X, a bucket beside it. */
	void YardPump(FKit& K)
	{
		const FColor Oak = Surf(116, 92, 64, ESurf::Timber), Metal = Surf(58, 56, 54, ESurf::Iron), Stone = Surf(152, 147, 137, ESurf::Ashlar);
		K.Cyl(FVector(30, 0, -48), FQuat::Identity, 146, 142, 47, 18, Surf(140, 134, 124, ESurf::Rubble), true, false);
		// The pump: a bored oak post with a cap, iron bands, a lead spout and a long handle at the back.
		K.Box(FVector(-12, -12, -5), FVector(12, 12, 158), Oak, 16);
		K.Box(FVector(-15, -15, 158), FVector(15, 15, 163), Tone(Oak, 0.85f));
		K.Cyl(FVector(0, 0, 163), FQuat::Identity, 19, 2, 13, 4, Tone(Oak, 0.92f), true, false, PI * 0.25, false);
		for (const double Z : { 22.0, 74.0, 134.0 })
		{
			K.Box(FVector(-12.8, -12.8, Z), FVector(12.8, 12.8, Z + 4), Metal);
		}
		K.Rod(FVector(10, 0, 96), FVector(36, 0, 92), 4.2, 10, Metal);
		K.Rod(FVector(35, 0, 93), FVector(43, 0, 82), 4.0, 10, Metal);
		K.Beam(FVector(8, 0, 146), FVector(-34, 0, 138), 3.0, 4.5, Metal);
		K.Beam(FVector(-33, 0, 138.5), FVector(-54, 0, 112), 3.0, 4.2, Metal);
		K.Beam(FVector(-54, 0, 112.5), FVector(-60, 0, 68), 2.8, 3.8, Metal);
		K.Cyl(FVector(-60.5, 0, 60), FQuat::Identity, 2.4, 3.2, 9, 8, Metal, true, true);
		// The trough: thick sides of one stone, worn along the rim, water standing in it.
		const double X0 = 24, X1 = 88, Y0 = -84, Y1 = 84, Rim = 50, Thick = 10;
		K.Box(FVector(X0, Y0, -8), FVector(X0 + Thick, Y1, Rim), Stone, 16);
		K.Box(FVector(X1 - Thick, Y0, -8), FVector(X1, Y1, Rim), Stone, 16);
		K.Box(FVector(X0 + Thick, Y0, -8), FVector(X1 - Thick, Y0 + Thick, Rim - 0.6), Stone, 16);
		K.Box(FVector(X0 + Thick, Y1 - Thick, -8), FVector(X1 - Thick, Y1, Rim - 0.6), Stone, 16);
		K.Quad(FVector(X0 + Thick, Y0 + Thick, 39), FVector(X1 - Thick, Y0 + Thick, 39), FVector(X1 - Thick, Y1 - Thick, 39), FVector(X0 + Thick, Y1 - Thick, 39),
			FVector::UpVector, Surf(34, 48, 50, ESurf::Iron));
		K.Collide(FVector(X0, Y0, 0), FVector(X1, Y1, Rim));
		K.Collide(FVector(-14, -14, 0), FVector(14, 14, 165));
		// The bucket.
		const FVector B(22, 108, -1);
		K.Cyl(B, FQuat::Identity, 12, 15.5, 27, 14, Tone(Oak, 1.12f), false, false);
		K.Cyl(B, FQuat::Identity, 11, 14.5, 27, 14, Tone(Oak, 0.55f), false, false);
		K.Cyl(B + FVector(0, 0, 18), FQuat::Identity, 13.4, 13.4, 0.5, 14, Surf(34, 48, 50, ESurf::Iron), true, false);
		for (const double Z : { 5.0, 20.0 })
		{
			K.Cyl(B + FVector(0, 0, Z), FQuat::Identity, 13.0 + Z * 0.13, 13.3 + Z * 0.13, 2.4, 14, Metal, false, false);
		}
		K.Beam(B + FVector(0, -15, 27), B + FVector(9, -9, 38), 1.4, 1.4, Metal);
		K.Beam(B + FVector(9, -9, 38), B + FVector(9, 9, 38), 1.4, 1.4, Metal);
		K.Beam(B + FVector(9, 9, 38), B + FVector(0, 15, 27), 1.4, 1.4, Metal);
	}

	/** A hen house on legs, boarded, with a ridge roof, a pop hole at +X and a plank with cleats down from it. */
	void YardHens(FKit& K)
	{
		const FColor Board = Surf(136, 108, 74, ESurf::Planks), Post = Surf(104, 82, 58, ESurf::Timber), Roof = Surf(98, 84, 68, ESurf::Shingles);
		const double Hx = 60, Hy = 90, Z0 = 45, Z1 = 118, Top = 168;
		for (const double X : { -Hx, Hx })
		{
			for (const double Y : { -Hy, Hy })
			{
				K.Box(FVector(X - 5, Y - 5, -40), FVector(X + 5, Y + 5, Z1), Post, 16);
			}
		}
		K.Box(FVector(-Hx, -Hy, Z0), FVector(Hx, Hy, Z1), Board, 32);
		for (const double Side : { -1.0, 1.0 })
		{
			K.Tri(FVector(-Hx, Side * Hy, Z1), FVector(Hx, Side * Hy, Z1), FVector(0, Side * Hy, Top), FVector(0, Side, 0), Board);
			// The roof's two slopes.
			const FVector Eave(Side * (Hx + 16), 0, Z1 - 13), Ridge(-Side * 1.5, 0, Top + 2);
			const FVector Way = (Ridge - Eave).GetSafeNormal(), Up = FVector(-Way.Z, 0, Way.X) * (Way.X < 0.0 ? -1.0 : 1.0);
			const FQuat Q(FMatrix(Way, FVector::CrossProduct(Up, Way), Up, FVector::ZeroVector));
			K.OBB((Eave + Ridge) * 0.5 + Up * 2.0, Q, FVector((Ridge - Eave).Size() * 0.5, Hy + 14, 2.0), Roof);
		}
		// The pop hole, its slide drawn up, and the plank.
		K.Box(FVector(Hx, 20, Z0 + 4), FVector(Hx + 0.8, 52, Z0 + 44), Surf(18, 15, 12, ESurf::Timber));
		K.Box(FVector(Hx + 0.8, 18, Z0 + 40), FVector(Hx + 3.5, 54, Z0 + 70), Tone(Board, 0.8f));
		K.Box(FVector(Hx, 14, Z0 + 2), FVector(Hx + 4, 20, Z0 + 72), Post);
		K.Box(FVector(Hx, 52, Z0 + 2), FVector(Hx + 4, 58, Z0 + 72), Post);
		const FVector Hi(Hx + 2, 36, Z0 + 3), Lo(Hx + 112, 36, -8);
		K.Beam(Hi, Lo, 26, 3, Tone(Board, 0.9f));
		for (int32 i = 1; i < 9; ++i)
		{
			const FVector At = FMath::Lerp(Hi, Lo, i / 9.0) + FVector(0.7, 0, 2.2);
			K.Beam(At - FVector(0, 12, 0), At + FVector(0, 12, 0), 2.4, 2.4, Post);
		}
		// The nest box, let out of the side.
		K.Box(FVector(-Hx - 32, -58, Z0 + 14), FVector(-Hx, 30, Z0 + 48), Board);
		K.Beam(FVector(-Hx - 37, -14, Z0 + 47), FVector(-Hx + 1, -14, Z0 + 60), 100, 3, Roof);
		K.Collide(FVector(-Hx - 32, -Hy, 0), FVector(Hx + 6, Hy, Top));
	}

	/** An open lean-to, its low side at +X, under thatch: the winter's firewood, the chopping block. */
	void YardLeanTo(FKit& K)
	{
		FProcRandom Rng(977u);
		const FColor Board = Surf(128, 104, 74, ESurf::Planks), Post = Surf(100, 78, 54, ESurf::Timber);
		const double Hx = 115, Hy = 190, High = 232, Low = 172;
		for (const double Y : { -Hy, 0.0, Hy })
		{
			K.Box(FVector(-Hx - 7, Y - 7, -60), FVector(-Hx + 7, Y + 7, High), Post, 16);
			K.Box(FVector(Hx - 7, Y - 7, -60), FVector(Hx + 7, Y + 7, Low), Post, 16);
			K.Collide(FVector(Hx - 7, Y - 7, 0), FVector(Hx + 7, Y + 7, Low));
			K.Beam(FVector(-Hx, Y, High - 6), FVector(Hx + 12, Y, Low - 9), 9, 11, Post);
			if (Y != 0.0)
			{
				K.Beam(FVector(Hx, Y - FMath::Sign(Y) * 5.0, Low - 52), FVector(Hx, Y - FMath::Sign(Y) * 52.0, Low - 6), 8, 7, Post);
			}
		}
		K.Box(FVector(-Hx - 6, -Hy - 12, High - 12), FVector(-Hx + 6, Hy + 12, High), Post);
		K.Box(FVector(Hx - 6, -Hy - 12, Low - 12), FVector(Hx + 6, Hy + 12, Low), Post);
		// Boarded at the back and halfway up the ends.
		K.Box(FVector(-Hx - 9, -Hy - 6, -50), FVector(-Hx - 6, Hy + 6, High - 4), Board, 16);
		K.Collide(FVector(-Hx - 9, -Hy - 6, 0), FVector(-Hx - 2, Hy + 6, High));
		for (const double Side : { -1.0, 1.0 })
		{
			K.Box(FVector(-Hx - 6, Side * (Hy + 8) - 1.5, -50), FVector(Hx * 0.35, Side * (Hy + 8) + 1.5, 128), Board, 16);
			K.Collide(FVector(-Hx, Side * (Hy + 8) - 4, 0), FVector(Hx * 0.35, Side * (Hy + 8) + 4, 128));
		}
		YardThatch(K, -Hx - 34, High + 13, Hx + 44, Low - 8, Hy + 34, 21, 5521);
		YardLogs(K, -Hx + 36, -Hy + 12, Hy * 0.35, -3, 48, 11, Rng);
		K.Box(FVector(-Hx + 30, Hy * 0.35, -20), FVector(-Hx + 42, Hy * 0.35 + 8, 138), Post, 16);
		K.Collide(FVector(-Hx + 10, -Hy + 12, 0), FVector(-Hx + 62, Hy * 0.35, 128));
		K.Cyl(FVector(10, 105, -20), FQuat::Identity, 24, 22, 62, 12, Surf(118, 96, 72, ESurf::Timber), false, false);
		K.Cyl(FVector(10, 105, 41), FQuat::Identity, 22, 22, 1.0, 12, Surf(190, 156, 110, ESurf::Timber), true, false);
		K.Collide(FVector(-12, 84, 0), FVector(32, 126, 42));
	}

	/** A bed of vegetables 2.2 m by 3.8 m in rows along Y: cabbages, leeks and turnips; or beans climbing hazel poles. */
	void YardBed(FKit& K, int32 Variant)
	{
		FProcRandom Rng(1451u + Variant * 77u);
		const FProcNoise Noise(2281 + Variant);
		constexpr int32 NX = 33, NY = 41;
		auto Soil = [&](double X, double Y)
		{
			const double Edge = FMath::Min(110.0 - FMath::Abs(X), 190.0 - FMath::Abs(Y));
			const double Row = 0.5 + 0.5 * FMath::Cos(2.0 * PI * X / 70.0);
			return FMath::Lerp(-22.0, 2.0 + 9.0 * Row + 2.2 * Noise.Fbm2(X / 16.0, Y / 16.0, 3), FMath::SmoothStep(0.0, 24.0, Edge));
		};
		TArray<FVector> P;
		for (int32 u = 0; u < NX; ++u)
		{
			for (int32 v = 0; v < NY; ++v)
			{
				const double X = -110.0 + 220.0 * u / (NX - 1), Y = -190.0 + 380.0 * v / (NY - 1);
				P.Add(FVector(X, Y, Soil(X, Y)));
			}
		}
		K.Sheet(P, NX, NY, FVector::UpVector, [](int32, int32) { return Surf(88, 68, 48, ESurf::Dirt); });
		auto Leaf = [&](const FVector& At, double Yaw, double PitchDeg, double Len, double Wide, double Droop, const FColor& Col)
		{
			YardLeaf(K, At, Yaw, FMath::DegreesToRadians(PitchDeg + Rng.Range(-7.f, 7.f)), Len * Rng.Range(0.85f, 1.12f), Wide, Droop, Tone(Col, Rng.Range(0.8f, 1.15f)));
		};
		if (Variant == 1)
		{
			for (int32 w = 0; w < 6; ++w)
			{
				const FVector2D C(w & 1 ? 42.0 : -42.0, -125.0 + 125.0 * (w / 2) + Rng.Range(-8.f, 8.f));
				const FVector Tip(C.X, C.Y, 205.0 + Rng.Range(-14.f, 10.f));
				const double Turn0 = Rng.Range(0.f, 6.28f);
				for (int32 p = 0; p < 4; ++p)
				{
					const double A = Turn0 + p * PI * 0.5;
					const FVector Foot(C.X + FMath::Cos(A) * 36.0, C.Y + FMath::Sin(A) * 36.0, -6.0), End = Tip + (Tip - Foot) * 0.07;
					K.Rod(Foot, End, 1.5, 6, Surf(126, 104, 76, ESurf::Timber));
					// The bean winding up it.
					for (int32 l = 0; l < 13; ++l)
					{
						const FVector At = FMath::Lerp(Foot, Tip, 0.07 + 0.07 * l);
						Leaf(At, l * 2.4 + p, 18.0, 15.0, 12.5, 0.7, Surf(86, 124, 62, ESurf::Cloth));
						Leaf(At, l * 2.4 + p + 2.1, 8.0, 13.0, 11.0, 0.7, Surf(96, 134, 66, ESurf::Cloth));
					}
				}
			}
			return;
		}
		for (double Y = -158.0; Y < 165.0; Y += 45.0) // cabbages
		{
			const FVector At(-70.0 + Rng.Range(-4.f, 4.f), Y + Rng.Range(-5.f, 5.f), 8.0);
			const FColor Green = Surf(104, 138, 92, ESurf::Cloth);
			const double Size = Rng.Range(0.8f, 1.12f), Yaw0 = Rng.Range(0.f, 6.28f);
			for (int32 l = 0; l < 7; ++l)
			{
				Leaf(At, Yaw0 + l * 0.898, 30.0, 25.0 * Size, 19.0 * Size, 0.6, Tone(Green, 0.85f));
			}
			for (int32 l = 0; l < 6; ++l)
			{
				Leaf(At + FVector(0, 0, 3), Yaw0 + 0.4 + l * 1.047, 58.0, 19.0 * Size, 17.0 * Size, -0.7, Green);
			}
			for (int32 l = 0; l < 5; ++l)
			{
				Leaf(At + FVector(0, 0, 5), Yaw0 + l * 1.257, 74.0, 17.0 * Size, 14.0 * Size, -1.6, Tone(Green, 1.18f));
			}
		}
		for (double Y = -170.0; Y < 175.0; Y += 17.0) // leeks
		{
			const FVector At(Rng.Range(-3.f, 3.f), Y + Rng.Range(-3.f, 3.f), 7.0);
			K.Cyl(At, FQuat::Identity, 1.7, 1.7, 9, 6, Surf(206, 214, 180, ESurf::Cloth), false, false);
			for (int32 l = 0; l < 5; ++l)
			{
				Leaf(At + FVector(0, 0, 7), l * PI + Rng.Range(-0.35f, 0.35f), 82.0 - l * 8.0, 36.0, 4.2, 1.0, Surf(92, 126, 98, ESurf::Cloth));
			}
		}
		for (double Y = -168.0; Y < 172.0; Y += 25.0) // turnips
		{
			const FVector At(70.0 + Rng.Range(-4.f, 4.f), Y + Rng.Range(-4.f, 4.f), 8.0);
			for (int32 l = 0; l < 8; ++l)
			{
				Leaf(At, l * 0.785 + Rng.Range(-0.3f, 0.3f), 62.0, 25.0, 8.5, 1.1, Surf(98, 142, 58, ESurf::Cloth));
			}
		}
	}
}

bool BuildYardPart(FKit& K, EKind Kind, int32 Variant)
{
	switch (Kind)
	{
	case EKind::Wattle:
		YardWattle(K);
		return true;
	case EKind::Pump:
		YardPump(K);
		return true;
	case EKind::Shed:
		if (Variant == 0)
		{
			YardHens(K);
		}
		else
		{
			YardLeanTo(K);
		}
		return true;
	case EKind::Woodpile:
	{
		FProcRandom Rng(653u);
		const FColor Post = Surf(104, 82, 58, ESurf::Timber);
		YardLogs(K, 0, -92, 92, -14, 46, 9, Rng);
		for (const double Y : { -97.0, 97.0 })
		{
			K.Cyl(FVector(-14, Y, -45), FQuat(FVector(1, 0, 0), Y > 0 ? -0.05 : 0.05), 3.8, 3.2, 150, 7, Post, true, false);
			K.Cyl(FVector(14, Y, -45), FQuat(FVector(1, 0, 0), Y > 0 ? -0.05 : 0.05), 3.8, 3.2, 146, 7, Post, true, false);
		}
		K.Collide(FVector(-24, -96, 0), FVector(24, 96, 92));
		return true;
	}
	case EKind::VegBed:
		YardBed(K, Variant);
		return true;
	default:
		return false;
	}
}

bool YardPartInfo(EKind Kind, int32 Variant, FMeshDef& D)
{
	switch (Kind)
	{
	case EKind::Wattle:
		D.Foot = FBox2D(FVector2D(-35, -150), FVector2D(35, 150));
		D.Height = 115.f;
		return true;
	case EKind::Pump:
		D.Foot = FBox2D(FVector2D(-115, -142), FVector2D(172, 142));
		D.Height = 176.f;
		return true;
	case EKind::Shed:
		D.Foot = Variant == 0 ? FBox2D(FVector2D(-98, -104), FVector2D(172, 104)) : FBox2D(FVector2D(-150, -225), FVector2D(160, 225));
		D.Height = Variant == 0 ? 172.f : 265.f;
		return true;
	case EKind::Woodpile:
		D.Foot = FBox2D(FVector2D(-26, -102), FVector2D(26, 102));
		D.Height = 105.f;
		return true;
	case EKind::VegBed:
		D.Foot = FBox2D(FVector2D(-110, -190), FVector2D(110, 190));
		D.Height = Variant == 0 ? 45.f : 215.f;
		return true;
	default:
		return false;
	}
}
}
}
