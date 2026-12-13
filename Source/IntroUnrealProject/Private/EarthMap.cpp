#include "EarthMap.h"
#include "Async/ParallelFor.h"

namespace
{
	const double EarthData[] = {
#include "EarthMapData.inl"
	};

	struct FEarthField
	{
		int32 W = 0, H = 0;
		TArray<float> InsideDeg; // per cell, row by row from the south pole; columns from 180 W
		TArray<uint8> Inland;    // per cell: 1 in an inland sea
	};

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
		// (The rows are padded with copies from round the other side, so distances cross the 180th meridian.)
		const int32 Pad = W / 6, WP = W + 2 * Pad;
		constexpr double Big = 1e12;
		TArray<double> G;
		G.SetNumUninitialized(WP * H);
		for (int32 R = 0; R < H; ++R)
		{
			for (int32 C = 0; C < WP; ++C)
			{
				const int32 Src = ((C - Pad) % W + W) % W;
				G[R * WP + C] = Seed[R * W + Src] ? 0.0 : Big;
			}
		}
		// Down the columns, then along the rows.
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

	FEarthField BuildField()
	{
		FEarthField E;
		E.W = FMath::RoundToInt32(360.0 / EarthMap::CellDeg);
		E.H = FMath::RoundToInt32(180.0 / EarthMap::CellDeg);
		const int32 W = E.W, H = E.H;
		TArray<uint8> Land, Inland;
		Land.SetNumZeroed(W * H);
		Inland.SetNumZeroed(W * H);

		// Each outline filled in row by row (even-odd), land first, then the inland seas cut out of it.
		struct FPoly { int32 Start = 0, Num = 0; bool bLake = false; };
		TArray<FPoly> Polys;
		const int32 Count = UE_ARRAY_COUNT(EarthData);
		for (int32 i = 0; i + 1 < Count;)
		{
			if (EarthData[i] >= 1999.0)
			{
				break;
			}
			if (EarthData[i] >= 999.0)
			{
				FPoly& P = Polys.AddDefaulted_GetRef();
				P.bLake = EarthData[i + 1] > 1.5;
				P.Start = i + 2;
				i += 2;
				continue;
			}
			Polys.Last().Num++;
			i += 2;
		}
		for (const FPoly& P : Polys)
		{
			TArray<uint8>& Mask = P.bLake ? Inland : Land;
			ParallelFor(H, [&](int32 R)
			{
				const double Lat = -90.0 + (R + 0.5) * EarthMap::CellDeg;
				TArray<double, TInlineAllocator<64>> Xs;
				for (int32 k = 0; k < P.Num; ++k)
				{
					const int32 a = P.Start + 2 * k, b = P.Start + 2 * ((k + 1) % P.Num);
					const double X1 = EarthData[a], Y1 = EarthData[a + 1], X2 = EarthData[b], Y2 = EarthData[b + 1];
					if ((Y1 <= Lat && Lat < Y2) || (Y2 <= Lat && Lat < Y1))
					{
						Xs.Add(X1 + (Lat - Y1) * (X2 - X1) / (Y2 - Y1));
					}
				}
				Xs.Sort();
				for (int32 k = 0; k + 1 < Xs.Num(); k += 2)
				{
					const int32 C0 = FMath::CeilToInt32((Xs[k] + 180.0) / EarthMap::CellDeg - 0.5);
					const int32 C1 = FMath::CeilToInt32((Xs[k + 1] + 180.0) / EarthMap::CellDeg - 0.5) - 1;
					for (int32 C = C0; C <= C1; ++C)
					{
						Mask[R * W + ((C % W) + W) % W] = 1;
					}
				}
			});
		}
		for (int32 i = 0; i < W * H; ++i)
		{
			if (Inland[i])
			{
				Land[i] = 0;
			}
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
		E.InsideDeg.SetNumUninitialized(W * H);
		for (int32 i = 0; i < W * H; ++i)
		{
			const double Cells = Land[i] ? FMath::Sqrt(double(ToSea[i])) - 0.5 : -(FMath::Sqrt(double(ToLand[i])) - 0.5);
			E.InsideDeg[i] = float(Cells * EarthMap::CellDeg);
		}
		E.Inland = MoveTemp(Inland);
		return E;
	}

	const FEarthField& Field()
	{
		static const FEarthField F = BuildField();
		return F;
	}
}

double EarthMap::InsideDeg(double LatDeg, double LonDeg)
{
	const FEarthField& E = Field();
	const double U = (LonDeg + 180.0) / CellDeg - 0.5;
	const double V = FMath::Clamp((LatDeg + 90.0) / CellDeg - 0.5, 0.0, E.H - 1.001);
	const int32 C0 = FMath::FloorToInt32(U), R0 = FMath::FloorToInt32(V);
	const double Fx = U - C0, Fy = V - R0;
	auto At = [&E](int32 C, int32 R) { return double(E.InsideDeg[R * E.W + ((C % E.W) + E.W) % E.W]); };
	return FMath::Lerp(FMath::Lerp(At(C0, R0), At(C0 + 1, R0), Fx), FMath::Lerp(At(C0, R0 + 1), At(C0 + 1, R0 + 1), Fx), Fy);
}

bool EarthMap::IsInlandSea(double LatDeg, double LonDeg)
{
	const FEarthField& E = Field();
	const int32 C = FMath::FloorToInt32((LonDeg + 180.0) / CellDeg);
	const int32 R = FMath::Clamp(FMath::FloorToInt32((LatDeg + 90.0) / CellDeg), 0, E.H - 1);
	return E.Inland[R * E.W + ((C % E.W) + E.W) % E.W] != 0;
}
