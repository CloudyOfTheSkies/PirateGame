// Roofs with depth for the building kit (OceanBuildingKit.cpp): tiles, slates and shingles laid in stepped courses, thick
// thatch and turf with rolled eaves and verges, and the slow sagging and leaning of old buildings.

#include "OceanBuildingGeo.h"

namespace OceanBuildings
{
namespace Geo
{
namespace
{
	double Hash3(int32 X, int32 Y, int32 Z, uint32 Seed)
	{
		uint32 H = Seed * 0x9E3779B1u ^ uint32(X) * 0x85EBCA77u ^ uint32(Y) * 0xC2B2AE3Du ^ uint32(Z) * 0x27D4EB2Fu;
		H ^= H >> 15;
		H *= 0x2C1B3C6Du;
		H ^= H >> 12;
		H *= 0x297A2D39u;
		H ^= H >> 15;
		return double(H & 0xFFFFFFu) / double(0xFFFFFFu) * 2.0 - 1.0;
	}

	/** Smooth value noise, -1..1. */
	double Noise3(const FVector& P, uint32 Seed)
	{
		const int32 X = FMath::FloorToInt32(P.X), Y = FMath::FloorToInt32(P.Y), Z = FMath::FloorToInt32(P.Z);
		auto Ease = [](double T) { return T * T * (3.0 - 2.0 * T); };
		const double Fx = Ease(P.X - X), Fy = Ease(P.Y - Y), Fz = Ease(P.Z - Z);
		double Plane[2];
		for (int32 k = 0; k < 2; ++k)
		{
			const double A = FMath::Lerp(Hash3(X, Y, Z + k, Seed), Hash3(X + 1, Y, Z + k, Seed), Fx);
			const double B = FMath::Lerp(Hash3(X, Y + 1, Z + k, Seed), Hash3(X + 1, Y + 1, Z + k, Seed), Fx);
			Plane[k] = FMath::Lerp(A, B, Fy);
		}
		return FMath::Lerp(Plane[0], Plane[1], Fz);
	}

	/**
	 * One slope of a roof, on its plane (the covering's top): W runs along its eave, U horizontally in from the eave towards
	 * the ridge (or the top of a hip). Its ends come in as it rises where they meet hips; at a gable they are verges.
	 */
	struct FSlope
	{
		FVector Eave0 = FVector::ZeroVector; // the eave line's point at W = 0
		FVector DirW = FVector(1, 0, 0), DirU = FVector(0, 1, 0);
		double Tan = 1.0;
		double ULen = 0.0;
		double W0 = 0.0, W1 = 0.0;
		double Shrink0 = 0.0, Shrink1 = 0.0;
		bool bVerges = false;

		FVector At(double W, double U, double Dz = 0.0) const { return Eave0 + DirW * W + DirU * U + FVector(0.0, 0.0, U * Tan + Dz); }
		FVector2D Span(double U) const { return FVector2D(W0 + Shrink0 * U, W1 - Shrink1 * U); }
		FVector Normal() const
		{
			const FVector N = FVector::CrossProduct(DirW, DirU + FVector(0.0, 0.0, Tan)).GetSafeNormal();
			return N.Z < 0.0 ? -N : N;
		}
	};

	/** The underside straight below the plane (Down cm), and the eave's edge between the two. */
	void Underside(FKit& K, const FSlope& S, double Down, const FColor& Under)
	{
		const FVector2D A = S.Span(0.0), B = S.Span(S.ULen);
		TArray<FVector> P = { S.At(A.X, 0.0, -Down), S.At(A.Y, 0.0, -Down), S.At(B.Y, S.ULen, -Down) };
		if (B.Y - B.X > 0.5)
		{
			P.Add(S.At(B.X, S.ULen, -Down));
		}
		K.Poly(P, -S.Normal(), Under);
	}

	/** Tiles, slates or shingles: a row of courses up the slope, each one's lower edge standing proud of the course below. */
	void HardSlope(FKit& K, const FSlope& S, const FRoofSkin& Skin, const FColor& Top, const FColor& Under, const FColor& Edge, double Down)
	{
		const FVector N = S.Normal();
		const double CosP = 1.0 / FMath::Sqrt(1.0 + S.Tan * S.Tan);
		const double CourseU = FMath::Max(Skin.Course * CosP, 5.0);
		const int32 NC = FMath::Max(1, FMath::CeilToInt32(S.ULen / CourseU - 0.05));
		const FColor StepCol = Tone(Top, 0.72f);
		const FVector StepN = (N * 0.35 - S.DirU).GetSafeNormal();
		for (int32 k = 0; k < NC; ++k)
		{
			const double U0 = k * CourseU, U1 = FMath::Min((k + 1) * CourseU, S.ULen);
			const FVector2D Sp0 = S.Span(U0), Sp1 = S.Span(U1);
			if (Sp0.Y - Sp0.X < 1.0 || U1 - U0 < 0.5)
			{
				break;
			}
			const int32 NSeg = FMath::Max(1, FMath::RoundToInt32((Sp0.Y - Sp0.X) / 70.0));
			for (int32 j = 0; j < NSeg; ++j)
			{
				const double F0 = double(j) / NSeg, F1 = double(j + 1) / NSeg;
				const double Wa = FMath::Lerp(Sp0.X, Sp0.Y, F0), Wb = FMath::Lerp(Sp0.X, Sp0.Y, F1);
				const FVector A = S.At(Wa, U0, Skin.Step), B = S.At(Wb, U0, Skin.Step);
				const FVector C = S.At(FMath::Lerp(Sp1.X, Sp1.Y, F1), U1), D = S.At(FMath::Lerp(Sp1.X, Sp1.Y, F0), U1);
				FVector Nc = FVector::CrossProduct(B - A, D - A).GetSafeNormal();
				Nc = FVector::DotProduct(Nc, N) < 0.0 ? -Nc : Nc;
				K.Quad(A, B, C, D, Nc, Top);
				if (k > 0)
				{
					K.Quad(S.At(Wa, U0), S.At(Wb, U0), B, A, StepN, StepCol);
				}
			}
		}
		Underside(K, S, Down, Under);
		const FVector2D E = S.Span(0.0);
		K.Quad(S.At(E.X, 0.0, Skin.Step), S.At(E.Y, 0.0, Skin.Step), S.At(E.Y, 0.0, -Down), S.At(E.X, 0.0, -Down), -S.DirU, Edge);
		if (S.bVerges)
		{
			for (int32 End = 0; End < 2; ++End)
			{
				const double W = End == 0 ? S.W0 : S.W1;
				K.Quad(S.At(W, 0.0, Skin.Step), S.At(W, S.ULen, Skin.Step), S.At(W, S.ULen, -Down), S.At(W, 0.0, -Down), End == 0 ? -S.DirW : S.DirW, Edge);
			}
		}
	}

	/** How far a rolled edge has come down, D in from the edge (a quarter round of radius R). */
	double Roll(double D, double R)
	{
		if (R <= 0.0 || D >= R)
		{
			return 0.0;
		}
		const double T = 1.0 - FMath::Max(D, 0.0) / R;
		return R * (1.0 - FMath::Sqrt(FMath::Max(0.0, 1.0 - T * T)));
	}

	/** Thatch or turf: one thick smooth layer, swelling a little, its eaves (and verges) rolled over. */
	void SoftSlope(FKit& K, const FSlope& S, const FRoofSkin& Skin, const FColor& Top, const FColor& Under, const FColor& Edge, double Down)
	{
		const double R = FMath::Min(Down * Skin.Round, S.ULen * 0.3);
		TArray<double> Us;
		if (R > 1.0)
		{
			for (int32 i = 0; i < 5; ++i)
			{
				Us.Add(R * FMath::Square(i / 5.0));
			}
		}
		for (double U = R; U < S.ULen - 8.0; U += 30.0)
		{
			Us.Add(U);
		}
		Us.Add(S.ULen);
		const FVector2D Sp0 = S.Span(0.0);
		const double Wide = FMath::Max(Sp0.Y - Sp0.X, 1.0);
		// Columns as shares of the width: closer at the ends, where a verge is rolled.
		TArray<double> Fs;
		const double Rf = R / Wide;
		if (S.bVerges && R > 1.0)
		{
			for (int32 i = 0; i < 4; ++i)
			{
				Fs.Add(Rf * FMath::Square(i / 4.0));
			}
		}
		const double Fa = S.bVerges ? Rf : 0.0;
		const int32 NW = FMath::Max(2, FMath::RoundToInt32(Wide * (1.0 - 2.0 * Fa) / 40.0));
		for (int32 i = 0; i <= NW; ++i)
		{
			Fs.Add(FMath::Lerp(Fa, 1.0 - Fa, double(i) / NW));
		}
		if (S.bVerges && R > 1.0)
		{
			for (int32 i = 3; i >= 0; --i)
			{
				Fs.Add(1.0 - Rf * FMath::Square(i / 4.0));
			}
		}
		const int32 NU = Us.Num(), NF = Fs.Num();
		TArray<FVector> P;
		P.SetNum(NU * NF);
		for (int32 i = 0; i < NU; ++i)
		{
			const double U = Us[i];
			const FVector2D Sp = S.Span(U);
			const double Rise = Skin.Bulge * FMath::Sin(PI * FMath::Clamp(U / FMath::Max(S.ULen, 1.0), 0.0, 1.0));
			for (int32 j = 0; j < NF; ++j)
			{
				const double W = FMath::Lerp(Sp.X, Sp.Y, Fs[j]);
				double Dz = Skin.Lift + Rise - Roll(U, R);
				if (S.bVerges)
				{
					Dz -= Roll(FMath::Min(W - Sp.X, Sp.Y - W), R);
				}
				P[i * NF + j] = S.At(W, U, Dz);
			}
		}
		const FVector Up = S.Normal();
		TArray<int32> Ids;
		Ids.SetNum(P.Num());
		for (int32 i = 0; i < NU; ++i)
		{
			for (int32 j = 0; j < NF; ++j)
			{
				const FVector Dw = P[i * NF + FMath::Min(j + 1, NF - 1)] - P[i * NF + FMath::Max(j - 1, 0)];
				const FVector Du = P[FMath::Min(i + 1, NU - 1) * NF + j] - P[FMath::Max(i - 1, 0) * NF + j];
				FVector N = FVector::CrossProduct(Dw, Du).GetSafeNormal();
				N = N.IsNearlyZero() ? Up : (FVector::DotProduct(N, Up) < 0.0 ? -N : N);
				Ids[i * NF + j] = K.S.AddVertex(P[i * NF + j], N, K.UVAt(P[i * NF + j], Up), Top);
			}
		}
		for (int32 i = 0; i + 1 < NU; ++i)
		{
			for (int32 j = 0; j + 1 < NF; ++j)
			{
				const int32 A = Ids[i * NF + j], B = Ids[i * NF + j + 1], C = Ids[(i + 1) * NF + j + 1], D = Ids[(i + 1) * NF + j];
				K.S.AddTriFacing(A, B, C, Up);
				K.S.AddTriFacing(A, C, D, Up);
			}
		}
		// What is left of the edges under the rolls, down to the underside.
		for (int32 j = 0; j + 1 < NF; ++j)
		{
			const double Wa = FMath::Lerp(Sp0.X, Sp0.Y, Fs[j]), Wb = FMath::Lerp(Sp0.X, Sp0.Y, Fs[j + 1]);
			K.Quad(P[j], P[j + 1], S.At(Wb, 0.0, -Down), S.At(Wa, 0.0, -Down), -S.DirU, Edge);
		}
		if (S.bVerges)
		{
			for (int32 End = 0; End < 2; ++End)
			{
				const int32 j = End == 0 ? 0 : NF - 1;
				for (int32 i = 0; i + 1 < NU; ++i)
				{
					const FVector2D Sa = S.Span(Us[i]), Sb = S.Span(Us[i + 1]);
					const double Wa = End == 0 ? Sa.X : Sa.Y, Wb = End == 0 ? Sb.X : Sb.Y;
					K.Quad(P[i * NF + j], P[(i + 1) * NF + j], S.At(Wb, Us[i + 1], -Down), S.At(Wa, Us[i], -Down), End == 0 ? -S.DirW : S.DirW, Edge);
				}
			}
		}
		Underside(K, S, Down, Under);
	}

	/**
	 * One side of a thatched roof's ridge: a thick saddle laid over it, rounded at the top, following the thatch round the
	 * verges. English thatch has its foot cut in scallops and is pegged down with hazel rods, two along it and others
	 * crossed between them; palm thatch is just a shaggy layer.
	 */
	void BlockRidge(FKit& K, const FSlope& S, const FRoofSkin& Skin, double Down, const FColor& Col)
	{
		const FVector2D Ridge = S.Span(S.ULen);
		const double Len = Ridge.Y - Ridge.X;
		if (Len < 40.0)
		{
			return;
		}
		const double Thick = Skin.bScallops ? 9.0 : 6.5, Soft = Skin.bScallops ? 6.0 : 4.0;
		const double Band = FMath::Min(Skin.bScallops ? 80.0 : 60.0, S.ULen * 0.42);
		const double R = FMath::Min(Down * Skin.Round, S.ULen * 0.3);
		const double In = S.bVerges ? R * 0.06 : 0.0;
		const int32 Lobes = FMath::Max(2, FMath::RoundToInt32(Len / 48.0));
		constexpr int32 PerLobe = 8;
		const int32 NF = Lobes * PerLobe + 1;
		// The saddle's top at a share F along the ridge, B cm down from it (horizontally), Dz above it.
		auto Top = [&](double F, double B, double Dz)
		{
			const double U = S.ULen - B;
			const FVector2D Sp = S.Span(U) + FVector2D(In, -In);
			const double W = FMath::Lerp(Sp.X, Sp.Y, F);
			double Z = Skin.Lift + Skin.Bulge * FMath::Sin(PI * FMath::Clamp(U / FMath::Max(S.ULen, 1.0), 0.0, 1.0)) - Roll(U, R) + Thick + Dz;
			Z -= S.Tan * (FMath::Sqrt(B * B + Soft * Soft) - B);
			if (S.bVerges)
			{
				Z -= Roll(FMath::Min(W - Sp.X, Sp.Y - W) + In, R);
			}
			return S.At(W, U, Z);
		};
		auto Foot = [&](int32 j)
		{
			if (Skin.bScallops)
			{
				return Band * (0.66 + 0.34 * FMath::Abs(FMath::Sin(PI * double(j) / PerLobe)));
			}
			return Band * (0.85 + 0.15 * Noise3(FVector(j * 0.37, S.DirU.X * 5.0, S.DirU.Y * 5.0), 41u));
		};
		static const double Rows[] = { 1.0, 0.8, 0.6, 0.42, 0.26, 0.14, 0.06, 0.0 };
		constexpr int32 NR = UE_ARRAY_COUNT(Rows);
		TArray<FVector> P;
		P.SetNum(NR * NF);
		for (int32 i = 0; i < NR; ++i)
		{
			for (int32 j = 0; j < NF; ++j)
			{
				P[i * NF + j] = Top(double(j) / (NF - 1), Foot(j) * Rows[i], 0.0);
			}
		}
		const FVector Up = S.Normal();
		K.Sheet(P, NR, NF, Up, [&Col](int32, int32) { return Col; });
		// Its cut foot, and its ends.
		const FVector Deep = Up * (Thick + 2.0);
		const FColor Cut = Tone(Col, 0.62f);
		for (int32 j = 0; j + 1 < NF; ++j)
		{
			K.Quad(P[j], P[j + 1], P[j + 1] - Deep, P[j] - Deep, -S.DirU, Cut);
		}
		for (int32 End = 0; End < 2; ++End)
		{
			const int32 j = End == 0 ? 0 : NF - 1;
			for (int32 i = 0; i + 1 < NR; ++i)
			{
				K.Quad(P[i * NF + j], P[(i + 1) * NF + j], P[(i + 1) * NF + j] - Deep, P[i * NF + j] - Deep, End == 0 ? -S.DirW : S.DirW, Cut);
			}
		}
		if (Skin.bScallops)
		{
			const FColor Hazel = Surf(104, 78, 50, ESurf::Timber);
			const double Lo = Band * 0.56, Hi = Band * 0.2;
			const int32 N = Lobes * 2;
			const double F0 = S.bVerges ? FMath::Min(R * 0.6 / Len, 0.2) : 0.0;
			for (int32 k = 0; k < N; ++k)
			{
				const double Fa = FMath::Lerp(F0, 1.0 - F0, double(k) / N), Fb = FMath::Lerp(F0, 1.0 - F0, double(k + 1) / N);
				K.Rod(Top(Fa, Lo, 0.4), Top(Fb, Lo, 0.4), 1.0, 5, Hazel, false);
				K.Rod(Top(Fa, Hi, 0.4), Top(Fb, Hi, 0.4), 1.0, 5, Hazel, false);
				K.Rod(Top(Fa, (k & 1) ? Hi : Lo, 0.8), Top(Fb, (k & 1) ? Lo : Hi, 0.8), 0.9, 5, Hazel, false);
			}
		}
	}
}

double RoofSkin(FKit& K, const FRoofShape& R, const FRoofSkin& Skin, const FColor& Top, const FColor& Under, const FColor& Edge, bool bCollide,
	double* OutRidge0, double* OutRidge1)
{
	const bool bX = R.RidgeAxis == 0;
	const double a0 = bX ? R.X0 : R.Y0, a1 = bX ? R.X1 : R.Y1;
	const double b0 = bX ? R.Y0 : R.X0, b1 = bX ? R.Y1 : R.X1;
	auto P = [bX](double A, double B, double Z) { return bX ? FVector(A, B, Z) : FVector(B, A, Z); };
	const FVector DirA = bX ? FVector(1, 0, 0) : FVector(0, 1, 0), DirB = bX ? FVector(0, 1, 0) : FVector(1, 0, 0);
	const double Tan = FMath::Tan(FMath::DegreesToRadians(R.Pitch));
	const double Hb = (b1 - b0) * 0.5, Bm = (b0 + b1) * 0.5;
	const double Zr = R.Ze + Hb * Tan;
	const double Ov = R.Overhang;
	const double Zeave = R.Ze - Ov * Tan;
	const double Down = R.T / FMath::Cos(FMath::DegreesToRadians(R.Pitch));
	const bool bHip = R.Hip > 0.0;
	const double HipLen = FMath::Min(R.Hip * Hb, (a1 - a0) * 0.5);
	const double ea0 = bHip ? a0 - Ov : a0 - R.VergeLo, ea1 = bHip ? a1 + Ov : a1 + R.VergeHi;
	const double ra0 = bHip ? a0 + HipLen : ea0, ra1 = bHip ? a1 - HipLen : ea1;
	const double eb0 = b0 - Ov, eb1 = b1 + Ov;
	if (OutRidge0)
	{
		*OutRidge0 = ra0;
	}
	if (OutRidge1)
	{
		*OutRidge1 = ra1;
	}
	const double Run = Bm - eb0;
	TArray<FSlope, TInlineAllocator<4>> Slopes;
	for (int32 Side = 0; Side < 2; ++Side)
	{
		FSlope S;
		S.Eave0 = P(0.0, Side == 0 ? eb0 : eb1, Zeave);
		S.DirW = DirA;
		S.DirU = Side == 0 ? DirB : -DirB;
		S.Tan = Tan;
		S.ULen = Run;
		S.W0 = ea0;
		S.W1 = ea1;
		S.Shrink0 = bHip ? (ra0 - ea0) / Run : 0.0;
		S.Shrink1 = bHip ? (ea1 - ra1) / Run : 0.0;
		S.bVerges = !bHip;
		Slopes.Add(S);
	}
	if (bHip)
	{
		for (int32 End = 0; End < 2; ++End)
		{
			FSlope S;
			const double HipRun = End == 0 ? ra0 - ea0 : ea1 - ra1;
			S.Eave0 = P(End == 0 ? ea0 : ea1, 0.0, Zeave);
			S.DirW = DirB;
			S.DirU = End == 0 ? DirA : -DirA;
			S.Tan = (Zr - Zeave) / FMath::Max(HipRun, 1.0);
			S.ULen = HipRun;
			S.W0 = eb0;
			S.W1 = eb1;
			S.Shrink0 = (Bm - eb0) / FMath::Max(HipRun, 1.0);
			S.Shrink1 = (eb1 - Bm) / FMath::Max(HipRun, 1.0);
			Slopes.Add(S);
		}
	}
	for (int32 i = 0; i < Slopes.Num(); ++i)
	{
		const FSlope& S = Slopes[i];
		// (The ends of a hip slope are hips: square to its own eave, so its "down" is the same thickness.)
		const double DownS = R.T * FMath::Sqrt(1.0 + S.Tan * S.Tan);
		if (Skin.bSoft)
		{
			SoftSlope(K, S, Skin, Top, Under, Edge, DownS);
			if (Skin.bRidge && i < 2)
			{
				BlockRidge(K, S, Skin, DownS, Tone(Top, 0.92f));
			}
		}
		else
		{
			HardSlope(K, S, Skin, Top, Under, Edge, DownS);
		}
	}
	if (bHip && Skin.bSoft)
	{
		// Thatch rolled over the hips.
		for (int32 c = 0; c < 4; ++c)
		{
			const bool bHi = (c & 1) != 0, bSideB = (c & 2) != 0;
			const FVector Corner = P(bHi ? ea1 : ea0, bSideB ? eb1 : eb0, Zeave + 2.0 + Skin.Lift);
			const FVector End = P(bHi ? ra1 : ra0, Bm, Zr + 2.0 + Skin.Lift);
			K.Rod(Corner, End, 13.0, 8, Tone(Top, 0.94f), true);
		}
	}
	if (bCollide)
	{
		K.Hull({ P(ea0, eb0, Zeave), P(ea1, eb0, Zeave), P(ea0, eb1, Zeave), P(ea1, eb1, Zeave), P(ra0, Bm, Zr), P(ra1, Bm, Zr),
			P(a0, b0, R.Ze - 5.0), P(a1, b0, R.Ze - 5.0), P(a0, b1, R.Ze - 5.0), P(a1, b1, R.Ze - 5.0) });
	}
	return Zr;
}

void Age(FProcModelSection& S, int32 FirstVertex, const FAging& A)
{
	const int32 Num = S.Positions.Num();
	if (FirstVertex >= Num)
	{
		return;
	}
	const double Mid = (A.R0 + A.R1) * 0.5, Half = FMath::Max((A.R1 - A.R0) * 0.5 + 60.0, 100.0);
	const double Rise = FMath::Max(A.Zr - A.Top, 1.0);
	for (int32 v = FirstVertex; v < Num; ++v)
	{
		FVector P(S.Positions[v]);
		const double Z = P.Z;
		// (Only what is above the walls' tops: the walls stand where they were built, and the roof settles on them.)
		if (Z > A.Top + 2.0)
		{
			const double High = FMath::Clamp((Z - (A.Top + 2.0)) / Rise, 0.0, 1.0);
			const double Along = A.RidgeAxis == 1 ? P.Y : P.X;
			const double Q = (Along - Mid) / Half;
			P.Z -= A.Sag * FMath::Max(0.0, 1.0 - Q * Q) * High;
			const int32 Surf = S.Colors[v].A / 16;
			if (A.Lumps > 0.0 && (Surf == int32(ESurf::Thatch) || Surf == int32(ESurf::Turf)))
			{
				P.Z += A.Lumps * (Noise3(P / 120.0, A.Seed) + 0.4 * Noise3(P / 45.0, A.Seed + 7u));
			}
		}
		if (Z > 0.0)
		{
			P.X += A.Lean.X * Z * 0.01;
			P.Y += A.Lean.Y * Z * 0.01;
		}
		S.Positions[v] = FVector3f(P);
	}
	// The normals again, from the faces round each point (keeping the side each one faced).
	TArray<FVector3f> Sum;
	Sum.Init(FVector3f::ZeroVector, Num - FirstVertex);
	for (int32 t = 0; t + 2 < S.Indices.Num(); t += 3)
	{
		const int32 I0 = S.Indices[t], I1 = S.Indices[t + 1], I2 = S.Indices[t + 2];
		if (I0 < FirstVertex || I1 < FirstVertex || I2 < FirstVertex)
		{
			continue;
		}
		const FVector3f F = FVector3f::CrossProduct(S.Positions[I2] - S.Positions[I0], S.Positions[I1] - S.Positions[I0]);
		Sum[I0 - FirstVertex] += F;
		Sum[I1 - FirstVertex] += F;
		Sum[I2 - FirstVertex] += F;
	}
	for (int32 v = FirstVertex; v < Num; ++v)
	{
		FVector3f N = Sum[v - FirstVertex].GetSafeNormal();
		if (N.IsNearlyZero())
		{
			continue;
		}
		if (FVector3f::DotProduct(N, S.Normals[v]) < 0.f)
		{
			N = -N;
		}
		S.Normals[v] = N;
	}
}
}
}
