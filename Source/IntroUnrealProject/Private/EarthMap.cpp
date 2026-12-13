#include "EarthMap.h"
#include "ProcWorldNoise.h"
#include "Async/ParallelFor.h"

namespace
{
	/**
	 * Squared distances (in cells) along one line to the nearest cell where F is 0 (Felzenszwalb and Huttenlocher's
	 * lower envelope of parabolas). F holds 0 or a big number on the way in, the squared distances on the way out.
	 */
	void Distance1D(TArray<double>& F, TArray<double>& D, TArray<int32>& V, TArray<double>& Z, int32 N)
	{
		constexpr double Inf = 1e30;
		int32 K = 0;
		V[0] = 0;
		Z[0] = -Inf;
		Z[1] = Inf;
		for (int32 Q = 1; Q < N; ++Q)
		{
			double S;
			for (;;)
			{
				const int32 P = V[K];
				S = ((F[Q] + double(Q) * Q) - (F[P] + double(P) * P)) / (2.0 * Q - 2.0 * P);
				if (S <= Z[K] && K > 0)
				{
					--K;
					continue;
				}
				break;
			}
			++K;
			V[K] = Q;
			Z[K] = S;
			Z[K + 1] = Inf;
		}
		K = 0;
		for (int32 Q = 0; Q < N; ++Q)
		{
			while (Z[K + 1] < double(Q))
			{
				++K;
			}
			D[Q] = double(Q - V[K]) * double(Q - V[K]) + F[V[K]];
		}
		for (int32 Q = 0; Q < N; ++Q)
		{
			F[Q] = D[Q];
		}
	}

	/** Squared distance (cells) from each cell to the nearest cell where Seed is set, round the globe east and west. */
	TArray<float> DistanceToSeeds(const TArray<uint8>& Seed, int32 W, int32 H)
	{
		// (The rows are padded with copies from round the other side, so distances cross the map's edge.)
		const int32 Pad = W / 6, WP = W + 2 * Pad;
		constexpr double Big = 1e12;
		TArray<double> G;
		G.SetNumUninitialized(WP * H);
		for (int32 R = 0; R < H; ++R)
		{
			for (int32 C = 0; C < WP; ++C)
			{
				G[R * WP + C] = Seed[R * W + ((C - Pad) % W + W) % W] ? 0.0 : Big;
			}
		}
		ParallelFor(WP, [&](int32 C)
		{
			TArray<double> F, D, Z;
			TArray<int32> V;
			F.SetNumUninitialized(H);
			D.SetNumUninitialized(H);
			V.SetNumUninitialized(H);
			Z.SetNumUninitialized(H + 1);
			for (int32 R = 0; R < H; ++R)
			{
				F[R] = G[R * WP + C];
			}
			Distance1D(F, D, V, Z, H);
			for (int32 R = 0; R < H; ++R)
			{
				G[R * WP + C] = F[R];
			}
		});
		TArray<float> Out;
		Out.SetNumUninitialized(W * H);
		ParallelFor(H, [&](int32 R)
		{
			TArray<double> F, D, Z;
			TArray<int32> V;
			F.SetNumUninitialized(WP);
			D.SetNumUninitialized(WP);
			V.SetNumUninitialized(WP);
			Z.SetNumUninitialized(WP + 1);
			for (int32 C = 0; C < WP; ++C)
			{
				F[C] = G[R * WP + C];
			}
			Distance1D(F, D, V, Z, WP);
			for (int32 C = 0; C < W; ++C)
			{
				Out[R * W + C] = float(FMath::Min(F[C + Pad], 1e12));
			}
		});
		return Out;
	}

	/** One land mass's core: a stretched cap on the sphere. */
	struct FBlob
	{
		FVector3d Center, E1, E2;
		double Radius = 0.3; // radians
		double Aspect = 1.0;
		double Height = 1.0;
	};

	FVector3d OnSphere(double LatDeg, double LonDeg)
	{
		const double La = FMath::DegreesToRadians(LatDeg), Lo = FMath::DegreesToRadians(LonDeg);
		return FVector3d(FMath::Cos(La) * FMath::Cos(Lo), FMath::Cos(La) * FMath::Sin(Lo), FMath::Sin(La));
	}
}

void FEarthLikeMap::Build(int32 Seed)
{
	W = FMath::RoundToInt32(360.0 / CellDeg);
	H = FMath::RoundToInt32(180.0 / CellDeg);
	const FProcNoise Noise(int32(FProcNoise::Hash(uint32(Seed), 0xEA57u) & 0x7FFFFFFF));
	FProcRandom R(FProcNoise::Hash(uint32(Seed), 0xC0471u));

	// The land masses' cores: one great one (a Eurasia), three middling (the Americas, an Africa), several small (an
	// Australia), all at different angles and stretched, out of the polar circles; often an ice continent over the
	// south pole (never the north: an ocean there, as on the Earth); and a few big islands (a Greenland, a Madagascar).
	TArray<FBlob> Blobs;
	const int32 Count = R.RangeInt(8, 11);
	for (int32 k = 0; k < Count; ++k)
	{
		FBlob B;
		const double Deg = k == 0 ? R.Range(28.f, 36.f) : (k < 4 ? R.Range(16.f, 24.f) : R.Range(7.f, 14.f));
		B.Radius = FMath::DegreesToRadians(Deg);
		// Apart from the others, with oceans between (a few touch, as Africa does Eurasia), and clear of the far south.
		for (int32 Try = 0; Try < 300; ++Try)
		{
			B.Center = OnSphere(FMath::RadiansToDegrees(FMath::Asin(R.Range(-0.66f, 0.86f))), R.Range(-180.f, 180.f));
			bool bApart = true;
			for (const FBlob& O : Blobs)
			{
				bApart = bApart && FMath::Acos(FMath::Clamp(FVector3d::DotProduct(B.Center, O.Center), -1.0, 1.0)) > 0.9 * (B.Radius + O.Radius);
			}
			if (bApart)
			{
				break;
			}
		}
		B.Aspect = R.Range(1.f, 2.4f);
		B.Height = R.Range(0.85f, 1.1f);
		const FVector3d Any = FMath::Abs(B.Center.Z) < 0.9 ? FVector3d(0, 0, 1) : FVector3d(1, 0, 0);
		const FVector3d T1 = FVector3d::CrossProduct(B.Center, Any).GetSafeNormal();
		const FVector3d T2 = FVector3d::CrossProduct(B.Center, T1);
		const double A = R.Unit() * PI;
		B.E1 = T1 * FMath::Cos(A) + T2 * FMath::Sin(A);
		B.E2 = FVector3d::CrossProduct(B.Center, B.E1);
		Blobs.Add(B);
	}
	if (R.Unit() < 0.65f)
	{
		FBlob B;
		B.Center = FVector3d(0.0, 0.0, -1.0);
		B.Radius = FMath::DegreesToRadians(R.Range(13.f, 18.f));
		B.Aspect = R.Range(1.f, 1.3f);
		B.E1 = FVector3d(1, 0, 0);
		B.E2 = FVector3d(0, 1, 0);
		Blobs.Add(B);
	}
	for (int32 k = R.RangeInt(4, 7); k > 0; --k)
	{
		FBlob B;
		B.Center = OnSphere(FMath::RadiansToDegrees(FMath::Asin(R.Range(-0.8f, 0.9f))), R.Range(-180.f, 180.f));
		B.Radius = FMath::DegreesToRadians(R.Range(3.f, 6.f));
		B.E1 = FVector3d(1, 0, 0);
		B.E2 = FVector3d(0, 1, 0);
		Blobs.Add(B);
	}

	// How much each point is land: the cores, blended into one another, the whole warped (ragged coasts, peninsulas,
	// gulfs) and roughened at smaller scales (inland seas, island chains, lone islands out at sea).
	TArray<float> F;
	F.SetNumUninitialized(W * H);
	ParallelFor(H, [&](int32 Row)
	{
		const double Lat = -90.0 + (Row + 0.5) * CellDeg;
		for (int32 C = 0; C < W; ++C)
		{
			const FVector3d P = OnSphere(Lat, -180.0 + (C + 0.5) * CellDeg);
			const FVector3d Warp1(Noise.Fbm3(P.X * 1.4 + 3.1, P.Y * 1.4 - 2.2, P.Z * 1.4 + 7.5, 3), Noise.Fbm3(P.X * 1.4 - 8.3, P.Y * 1.4 + 1.6, P.Z * 1.4 - 4.4, 3),
				Noise.Fbm3(P.X * 1.4 + 5.9, P.Y * 1.4 + 9.2, P.Z * 1.4 + 2.8, 3));
			const FVector3d Warp2(Noise.Fbm3(P.X * 4.5 - 1.7, P.Y * 4.5 + 6.6, P.Z * 4.5 - 9.1, 3), Noise.Fbm3(P.X * 4.5 + 4.2, P.Y * 4.5 - 3.3, P.Z * 4.5 + 1.1, 3),
				Noise.Fbm3(P.X * 4.5 - 6.4, P.Y * 4.5 - 7.8, P.Z * 4.5 + 5.5, 3));
			const FVector3d Q = (P + Warp1 * 0.50 + Warp2 * 0.16).GetSafeNormal();
			double Sum = 0.0;
			for (const FBlob& B : Blobs)
			{
				const double Cos = FMath::Clamp(FVector3d::DotProduct(Q, B.Center), -1.0, 1.0);
				const double Ang = FMath::Acos(Cos);
				const double U = FVector3d::DotProduct(Q, B.E1), V = FVector3d::DotProduct(Q, B.E2) * B.Aspect;
				const double Flat = FMath::Sqrt(U * U + V * V), Plain = FMath::Sqrt(U * U + FMath::Square(V / B.Aspect));
				const double Stretch = Plain > 1e-9 ? Flat / Plain : 1.0;
				Sum += FMath::Exp(8.0 * B.Height * (1.0 - Ang * Stretch / B.Radius));
			}
			double L = 0.7 * FMath::Loge(Sum + 1e-9) / 8.0;
			L += 0.45 * Noise.Fbm3(Q.X * 2.6 + 11.0, Q.Y * 2.6 - 5.0, Q.Z * 2.6 + 2.0, 6);
			L += 0.20 * Noise.Fbm3(Q.X * 9.0 - 3.0, Q.Y * 9.0 + 8.0, Q.Z * 9.0 - 6.0, 4);
			F[Row * W + C] = float(L);
		}
	});

	// Sea level where 29% of the surface is dry (each row counted by its true area on the sphere).
	TArray<TPair<float, float>> ByLevel;
	ByLevel.SetNumUninitialized(W * H);
	double TotalArea = 0.0;
	for (int32 Row = 0; Row < H; ++Row)
	{
		const float Area = float(FMath::Cos(FMath::DegreesToRadians(-90.0 + (Row + 0.5) * CellDeg)));
		for (int32 C = 0; C < W; ++C)
		{
			ByLevel[Row * W + C] = TPair<float, float>(F[Row * W + C], Area);
			TotalArea += Area;
		}
	}
	ByLevel.Sort([](const TPair<float, float>& A, const TPair<float, float>& B) { return A.Key > B.Key; });
	double Dry = 0.0;
	float SeaLevel = ByLevel.Last().Key;
	for (const TPair<float, float>& V : ByLevel)
	{
		Dry += V.Value;
		if (Dry >= TotalArea * 0.29)
		{
			SeaLevel = V.Key;
			break;
		}
	}
	TArray<uint8> Land;
	Land.SetNumUninitialized(W * H);
	for (int32 i = 0; i < W * H; ++i)
	{
		Land[i] = F[i] > SeaLevel ? 1 : 0;
	}

	// The pieces of land and of sea (round the globe east and west): the biggest sea is the ocean, any other water an
	// inland sea; land masses of at least 1% of the planet count as continents.
	TArray<int32> Label;
	Label.Init(-1, W * H);
	TArray<double> PieceArea;
	TArray<uint8> PieceLand;
	TArray<int32> Stack;
	for (int32 Start = 0; Start < W * H; ++Start)
	{
		if (Label[Start] >= 0)
		{
			continue;
		}
		const int32 Id = PieceArea.Add(0.0);
		PieceLand.Add(Land[Start]);
		Label[Start] = Id;
		Stack.Reset();
		Stack.Add(Start);
		while (Stack.Num() > 0)
		{
			const int32 I = Stack.Pop(EAllowShrinking::No);
			const int32 Row = I / W, C = I % W;
			PieceArea[Id] += FMath::Cos(FMath::DegreesToRadians(-90.0 + (Row + 0.5) * CellDeg));
			const int32 Next[4] = { Row * W + (C + 1) % W, Row * W + (C + W - 1) % W, Row > 0 ? I - W : -1, Row < H - 1 ? I + W : -1 };
			for (const int32 J : Next)
			{
				if (J >= 0 && Label[J] < 0 && Land[J] == Land[Start])
				{
					Label[J] = Id;
					Stack.Add(J);
				}
			}
		}
	}
	int32 Ocean = -1;
	Continents = 0;
	for (int32 Id = 0; Id < PieceArea.Num(); ++Id)
	{
		if (!PieceLand[Id] && (Ocean < 0 || PieceArea[Id] > PieceArea[Ocean]))
		{
			Ocean = Id;
		}
		Continents += (PieceLand[Id] && PieceArea[Id] > TotalArea * 0.01) ? 1 : 0;
	}
	Inland.SetNumZeroed(W * H);
	for (int32 i = 0; i < W * H; ++i)
	{
		Inland[i] = (!Land[i] && Label[i] != Ocean) ? 1 : 0;
	}

	// The map's edge: the meridian crossing the least land between the polar circles.
	{
		int32 BestC = 0, BestN = MAX_int32;
		for (int32 C = 0; C < W; ++C)
		{
			int32 N = 0;
			for (int32 Row = H / 6; Row < H - H / 6; ++Row)
			{
				for (int32 dC = -4; dC <= 4; ++dC)
				{
					N += Land[Row * W + (C + dC + W) % W];
				}
			}
			if (N < BestN)
			{
				BestN = N;
				BestC = C;
			}
		}
		QuietMeridian = -180.0 + (BestC + 0.5) * CellDeg;
	}

	// How far into the land each land cell is, and out to sea each sea cell.
	TArray<uint8> Sea;
	Sea.SetNumUninitialized(W * H);
	for (int32 i = 0; i < W * H; ++i)
	{
		Sea[i] = Land[i] ? 0 : 1;
	}
	const TArray<float> ToSea = DistanceToSeeds(Sea, W, H);
	const TArray<float> ToLand = DistanceToSeeds(Land, W, H);
	Inside.SetNumUninitialized(W * H);
	for (int32 i = 0; i < W * H; ++i)
	{
		const double Cells = Land[i] ? FMath::Sqrt(double(ToSea[i])) - 0.5 : -(FMath::Sqrt(double(ToLand[i])) - 0.5);
		Inside[i] = float(Cells * CellDeg);
	}
}

double FEarthLikeMap::InsideDeg(double LatDeg, double LonDeg) const
{
	if (W == 0)
	{
		return -90.0;
	}
	const double U = (LonDeg + 180.0) / CellDeg - 0.5;
	const double V = FMath::Clamp((LatDeg + 90.0) / CellDeg - 0.5, 0.0, H - 1.001);
	const int32 C0 = FMath::FloorToInt32(U), R0 = FMath::FloorToInt32(V);
	const double Fx = U - C0, Fy = V - R0;
	auto At = [this](int32 C, int32 Rr) { return double(Inside[Rr * W + ((C % W) + W) % W]); };
	return FMath::Lerp(FMath::Lerp(At(C0, R0), At(C0 + 1, R0), Fx), FMath::Lerp(At(C0, R0 + 1), At(C0 + 1, R0 + 1), Fx), Fy);
}

bool FEarthLikeMap::IsInlandSea(double LatDeg, double LonDeg) const
{
	if (W == 0)
	{
		return false;
	}
	const int32 C = FMath::FloorToInt32((LonDeg + 180.0) / CellDeg);
	const int32 Rr = FMath::Clamp(FMath::FloorToInt32((LatDeg + 90.0) / CellDeg), 0, H - 1);
	return Inland[Rr * W + ((C % W) + W) % W] != 0;
}
