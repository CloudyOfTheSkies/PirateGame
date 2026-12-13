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

	/** One piece of a land mass: a stretched cap on the sphere (long along E1, Aspect times narrower along E2). */
	struct FBlob
	{
		FVector3d Center, E1, E2;
		double Radius = 0.3; // radians
		double Aspect = 1.0;
		double Height = 1.0;
		double CosReach = -1.0; // (past this far from the centre it adds nothing worth counting)
	};

	/** A gulf, bay or inland sea: a dent taken out of the land. */
	struct FBite
	{
		FVector3d Center, E1, E2;
		double Radius = 0.1;
		double Aspect = 1.0;
		double Depth = 1.0;
		double CosReach = -1.0;
	};

	/** Two directions along the sphere at P, square to each other, turned Angle round from any first one. */
	void Tangents(const FVector3d& P, double Angle, FVector3d& OutE1, FVector3d& OutE2)
	{
		const FVector3d Any = FMath::Abs(P.Z) < 0.9 ? FVector3d(0, 0, 1) : FVector3d(1, 0, 0);
		const FVector3d T1 = FVector3d::CrossProduct(P, Any).GetSafeNormal();
		const FVector3d T2 = FVector3d::CrossProduct(P, T1);
		OutE1 = T1 * FMath::Cos(Angle) + T2 * FMath::Sin(Angle);
		OutE2 = FVector3d::CrossProduct(P, OutE1);
	}

	/** Walks Angle (radians) from P along the great circle heading Dir, carrying Dir along with it. */
	void Walk(FVector3d& P, FVector3d& Dir, double Angle)
	{
		const FVector3d NewP = (P * FMath::Cos(Angle) + Dir * FMath::Sin(Angle)).GetSafeNormal();
		Dir = (Dir * FMath::Cos(Angle) - P * FMath::Sin(Angle)).GetSafeNormal();
		P = NewP;
	}

	/** Turns the heading Dir at P by Angle (radians, anticlockwise seen from outside). */
	FVector3d Turn(const FVector3d& P, const FVector3d& Dir, double Angle)
	{
		return (Dir * FMath::Cos(Angle) + FVector3d::CrossProduct(P, Dir) * FMath::Sin(Angle)).GetSafeNormal();
	}

	/** The distance (radians) from a cap's centre, as stretched by its aspect. */
	template <typename T>
	double StretchedAngle(const FVector3d& Q, const T& B, double Cos)
	{
		const double Ang = FMath::Acos(Cos);
		const double U = FVector3d::DotProduct(Q, B.E1), V = FVector3d::DotProduct(Q, B.E2) * B.Aspect;
		const double Flat = FMath::Sqrt(U * U + V * V), Plain = FMath::Sqrt(U * U + FMath::Square(V / B.Aspect));
		return Ang * (Plain > 1e-9 ? Flat / Plain : 1.0);
	}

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

	// The land masses, as the Earth's are: a great one or two (a Eurasia, an America) that wander a long way, bending as
	// they go, with arms branching off them; a few middling ones; several small ones; each a chain of stretched caps
	// along a curving spine, so no two are the same shape. Then peninsulas sticking out from them (an Italy, a Florida,
	// a Kamchatka), gulfs and bays bitten out of them and inland seas inside them, arcs of islands off their coasts (a
	// Japan, an Indonesia, a Caribbean), a few lone big islands (a Greenland, a Madagascar), often an ice continent
	// over the south pole (never the north: an ocean there, as on the Earth), and ragged, fjorded coasts in the far
	// north. All out of the polar circles but the ice continent, and every one from the seed.
	TArray<FBlob> Blobs;
	TArray<FBite> Bites;
	auto AddBlob = [&](const FVector3d& Center, double Radius, double Aspect, double Height, double Facing)
	{
		FBlob B;
		B.Center = Center.GetSafeNormal();
		B.Radius = Radius;
		B.Aspect = Aspect;
		B.Height = Height;
		Tangents(B.Center, Facing, B.E1, B.E2);
		B.CosReach = FMath::Cos(FMath::Min(Radius * 3.2, PI));
		Blobs.Add(B);
	};
	auto AddBite = [&](const FVector3d& Center, double Radius, double Aspect, double Depth, double Facing)
	{
		FBite B;
		B.Center = Center.GetSafeNormal();
		B.Radius = Radius;
		B.Aspect = Aspect;
		B.Depth = Depth;
		Tangents(B.Center, Facing, B.E1, B.E2);
		B.CosReach = FMath::Cos(FMath::Min(Radius * 2.6, PI));
		Bites.Add(B);
	};
	auto RandomHeading = [&](const FVector3d& P)
	{
		FVector3d E1, E2;
		Tangents(P, R.Unit() * 2.0 * PI, E1, E2);
		return E1;
	};
	// Keeps a walk out of the polar circles: turns it back towards the equator.
	auto KeepOffPoles = [](FVector3d& P, FVector3d& Dir)
	{
		if (FMath::Abs(P.Z) > 0.95 && Dir.Z * P.Z > 0.0)
		{
			Dir = (Dir - FVector3d(0, 0, Dir.Z * 1.6)).GetSafeNormal();
			Dir = (Dir - P * FVector3d::DotProduct(Dir, P)).GetSafeNormal();
		}
	};

	// The continents' spines.
	struct FMass
	{
		TArray<int32> Pieces; // its caps in Blobs
		double Size = 0.2;
	};
	TArray<FMass> Masses;
	TArray<FVector3d> Starts;
	auto AddChain = [&](FMass& Mass, FVector3d P, FVector3d Dir, double Size, int32 Steps, double Bend, double Taper)
	{
		double Swing = R.Range(float(-Bend), float(Bend));
		for (int32 s = 0; s < Steps; ++s)
		{
			const double Rad = Size * R.Range(0.5f, 1.f);
			AddBlob(P, Rad, R.Range(1.f, 2.f), R.Range(0.9f, 1.06f), R.Unit() * PI);
			Mass.Pieces.Add(Blobs.Num() - 1);
			Walk(P, Dir, Rad * R.Range(0.85f, 1.25f));
			// (It bends one way for a while, then the other.)
			Swing = FMath::Clamp(Swing + R.Range(-0.5f, 0.5f) * Bend, -Bend, Bend);
			Dir = Turn(P, Dir, Swing);
			KeepOffPoles(P, Dir);
			Size *= R.Range(Taper, 1.04f);
		}
	};
	const int32 Big = R.RangeInt(1, 2), Middle = R.RangeInt(2, 3), Small = R.RangeInt(2, 4);
	for (int32 k = 0; k < Big + Middle + Small; ++k)
	{
		const bool bBig = k < Big, bMiddle = !bBig && k < Big + Middle;
		const double Size = FMath::DegreesToRadians(bBig ? R.Range(13.f, 17.f) : (bMiddle ? R.Range(9.f, 12.f) : R.Range(5.5f, 8.f)));
		const int32 Steps = bBig ? R.RangeInt(7, 10) : (bMiddle ? R.RangeInt(4, 7) : R.RangeInt(2, 4));
		// Its start apart from the others', with oceans between (a few touch, as Africa does Eurasia).
		FVector3d Start = OnSphere(FMath::RadiansToDegrees(FMath::Asin(R.Range(-0.62f, 0.86f))), R.Range(-180.f, 180.f));
		for (int32 Try = 0; Try < 300; ++Try)
		{
			bool bApart = true;
			for (const FVector3d& O : Starts)
			{
				bApart = bApart && FMath::Acos(FMath::Clamp(FVector3d::DotProduct(Start, O), -1.0, 1.0)) > Size * (bBig ? 3.0 : 2.4) + 0.15;
			}
			if (bApart)
			{
				break;
			}
			Start = OnSphere(FMath::RadiansToDegrees(FMath::Asin(R.Range(-0.62f, 0.86f))), R.Range(-180.f, 180.f));
		}
		Starts.Add(Start);
		FMass& Mass = Masses.AddDefaulted_GetRef();
		Mass.Size = Size;
		const FVector3d Dir = RandomHeading(Start);
		AddChain(Mass, Start, Dir, Size, Steps, bBig ? 0.45 : 0.6, 0.86);
		if (bBig)
		{
			// Arms off the great ones, branching from somewhere along the spine (an India, an Arabia, a Scandinavia).
			for (int32 Arm = R.RangeInt(2, 4); Arm > 0; --Arm)
			{
				const FBlob From = Blobs[Mass.Pieces[R.RangeInt(1, Mass.Pieces.Num() - 1)]];
				FVector3d P = From.Center, D = RandomHeading(P);
				Walk(P, D, From.Radius * 0.7);
				AddChain(Mass, P, D, Size * R.Range(0.45f, 0.65f), R.RangeInt(2, 4), 0.55, 0.8);
			}
		}
	}

	// Peninsulas: long narrow caps out from a continent's edge.
	for (FMass& Mass : Masses)
	{
		for (int32 n = R.RangeInt(2, 2 + int32(Mass.Size * 20.0)); n > 0; --n)
		{
			const FBlob From = Blobs[Mass.Pieces[R.RangeInt(0, Mass.Pieces.Num() - 1)]];
			FVector3d P = From.Center, D = RandomHeading(P);
			Walk(P, D, From.Radius * R.Range(0.8f, 1.05f));
			const double Rad = Mass.Size * R.Range(0.28f, 0.5f);
			Walk(P, D, Rad * 0.6);
			// (Long along the way out: its first axis heads along D.)
			FVector3d E1, E2;
			Tangents(P, 0.0, E1, E2);
			const double Facing = FMath::Atan2(FVector3d::DotProduct(D, FVector3d::CrossProduct(P, E1)), FVector3d::DotProduct(D, E1));
			AddBlob(P, Rad, R.Range(2.6f, 4.8f), R.Range(0.98f, 1.08f), Facing);
			Mass.Pieces.Add(Blobs.Num() - 1);
		}
	}

	// Gulfs and bays bitten out of the coasts, and inland seas inside the bigger land masses (a Mediterranean, a Hudson
	// Bay, a Caspian).
	for (const FMass& Mass : Masses)
	{
		for (int32 n = R.RangeInt(2, 2 + int32(Mass.Size * 22.0)); n > 0; --n)
		{
			const FBlob From = Blobs[Mass.Pieces[R.RangeInt(0, Mass.Pieces.Num() - 1)]];
			FVector3d P = From.Center, D = RandomHeading(P);
			const bool bInland = Mass.Size > 0.15 && R.Unit() < 0.35f;
			Walk(P, D, From.Radius * (bInland ? R.Range(0.f, 0.35f) : R.Range(0.75f, 1.1f)));
			AddBite(P, From.Radius * (bInland ? R.Range(0.2f, 0.34f) : R.Range(0.28f, 0.55f)), R.Range(1.f, 2.6f), R.Range(0.9f, 1.3f), R.Unit() * PI);
		}
	}

	// Arcs of islands off the coasts.
	for (int32 n = R.RangeInt(3, 6); n > 0 && Masses.Num() > 0; --n)
	{
		const FMass& Mass = Masses[R.RangeInt(0, Masses.Num() - 1)];
		const FBlob From = Blobs[Mass.Pieces[R.RangeInt(0, Mass.Pieces.Num() - 1)]];
		FVector3d P = From.Center, Out = RandomHeading(P);
		Walk(P, Out, From.Radius + FMath::DegreesToRadians(R.Range(4.f, 9.f)));
		FVector3d D = Turn(P, Out, PI * 0.5 + R.Range(-0.4f, 0.4f)); // (along the coast)
		const double Bend = R.Range(-0.12f, 0.12f);
		for (int32 i = R.RangeInt(8, 15); i > 0; --i)
		{
			AddBlob(P, FMath::DegreesToRadians(R.Range(1.f, 2.6f)), R.Range(1.f, 2.5f), R.Range(1.f, 1.1f), R.Unit() * PI);
			Walk(P, D, FMath::DegreesToRadians(R.Range(2.2f, 3.8f)));
			D = Turn(P, D, Bend + R.Range(-0.08f, 0.08f));
			KeepOffPoles(P, D);
		}
	}

	if (R.Unit() < 0.65f)
	{
		AddBlob(FVector3d(0.0, 0.0, -1.0), FMath::DegreesToRadians(R.Range(13.f, 18.f)), R.Range(1.f, 1.3f), 1.0, 0.0);
	}
	for (int32 k = R.RangeInt(4, 7); k > 0; --k)
	{
		AddBlob(OnSphere(FMath::RadiansToDegrees(FMath::Asin(R.Range(-0.8f, 0.9f))), R.Range(-180.f, 180.f)), FMath::DegreesToRadians(R.Range(3.f, 6.f)),
			R.Range(1.f, 2.2f), R.Range(1.f, 1.06f), R.Unit() * PI);
	}

	// How much each point is land: the pieces, blended into one another, less the bites, the whole warped (ragged coasts,
	// headlands) and roughened at smaller scales (lone islands out at sea, lakes), with fjords cut into the far north.
	TArray<float> F;
	F.SetNumUninitialized(W * H);
	ParallelFor(H, [&](int32 Row)
	{
		const double Lat = -90.0 + (Row + 0.5) * CellDeg;
		const double North = FMath::SmoothStep(52.0, 64.0, FMath::Abs(Lat));
		for (int32 C = 0; C < W; ++C)
		{
			const FVector3d P = OnSphere(Lat, -180.0 + (C + 0.5) * CellDeg);
			const FVector3d Warp1(Noise.Fbm3(P.X * 1.4 + 3.1, P.Y * 1.4 - 2.2, P.Z * 1.4 + 7.5, 3), Noise.Fbm3(P.X * 1.4 - 8.3, P.Y * 1.4 + 1.6, P.Z * 1.4 - 4.4, 3),
				Noise.Fbm3(P.X * 1.4 + 5.9, P.Y * 1.4 + 9.2, P.Z * 1.4 + 2.8, 3));
			const FVector3d Warp2(Noise.Fbm3(P.X * 4.5 - 1.7, P.Y * 4.5 + 6.6, P.Z * 4.5 - 9.1, 3), Noise.Fbm3(P.X * 4.5 + 4.2, P.Y * 4.5 - 3.3, P.Z * 4.5 + 1.1, 3),
				Noise.Fbm3(P.X * 4.5 - 6.4, P.Y * 4.5 - 7.8, P.Z * 4.5 + 5.5, 3));
			const FVector3d Warp3(Noise.Fbm3(P.X * 13.0 + 2.6, P.Y * 13.0 - 5.1, P.Z * 13.0 + 8.8, 2), Noise.Fbm3(P.X * 13.0 - 7.7, P.Y * 13.0 + 3.4, P.Z * 13.0 - 1.9, 2),
				Noise.Fbm3(P.X * 13.0 + 6.2, P.Y * 13.0 + 9.9, P.Z * 13.0 - 4.6, 2));
			const FVector3d Q = (P + Warp1 * 0.36 + Warp2 * 0.17 + Warp3 * 0.04).GetSafeNormal();
			double Sum = 0.0;
			for (const FBlob& B : Blobs)
			{
				const double Cos = FVector3d::DotProduct(Q, B.Center);
				if (Cos < B.CosReach)
				{
					continue;
				}
				Sum += FMath::Exp(8.0 * B.Height * (1.0 - StretchedAngle(Q, B, FMath::Clamp(Cos, -1.0, 1.0)) / B.Radius));
			}
			double L = 0.7 * FMath::Loge(Sum + 1e-9) / 8.0;
			for (const FBite& B : Bites)
			{
				const double Cos = FVector3d::DotProduct(Q, B.Center);
				if (Cos < B.CosReach)
				{
					continue;
				}
				const double D = StretchedAngle(Q, B, FMath::Clamp(Cos, -1.0, 1.0)) / B.Radius;
				L -= 0.62 * B.Depth * FMath::Exp(-1.6 * D * D);
			}
			L += 0.40 * Noise.Fbm3(Q.X * 2.6 + 11.0, Q.Y * 2.6 - 5.0, Q.Z * 2.6 + 2.0, 6);
			L += 0.18 * Noise.Fbm3(Q.X * 9.0 - 3.0, Q.Y * 9.0 + 8.0, Q.Z * 9.0 - 6.0, 4);
			L += 0.07 * Noise.Fbm3(Q.X * 30.0 + 4.0, Q.Y * 30.0 - 2.0, Q.Z * 30.0 + 9.0, 3);
			if (North > 0.0)
			{
				// Fjords: long narrow channels (where a noise crosses zero) cut into the land.
				const double Ch = 1.0 - FMath::Abs(Noise.Fbm3(Q.X * 24.0 - 9.0, Q.Y * 24.0 + 3.0, Q.Z * 24.0 + 5.0, 3)) * 5.0;
				L -= 0.16 * North * FMath::Square(FMath::Max(Ch, 0.0));
			}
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
