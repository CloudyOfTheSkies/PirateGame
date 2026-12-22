#include "ProcLandTiles.h"
#include "Async/ParallelFor.h"

DEFINE_LOG_CATEGORY_STATIC(LogProcLand, Log, All);

namespace ProcLand
{
	FORCEINLINE double SmoothStep(double A, double B, double X)
	{
		const double T = FMath::Clamp((X - A) / (B - A), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	}

	/** Uniform cubic B-spline weights (smooth, never overshoots). */
	FORCEINLINE void BSpline(double T, double W[4])
	{
		const double T2 = T * T, T3 = T2 * T, U = 1.0 - T;
		W[0] = U * U * U / 6.0;
		W[1] = (3.0 * T3 - 6.0 * T2 + 4.0) / 6.0;
		W[2] = (-3.0 * T3 + 3.0 * T2 + 3.0 * T + 1.0) / 6.0;
		W[3] = T3 / 6.0;
	}

	/** The 4 x 4 taps and weights for a point on a lattice (Origin: where node 0's middle is, in lattice units). */
	struct FTaps
	{
		int32 I0, J0;
		double Wx[4], Wy[4];
		FTaps(double Gx, double Gy)
		{
			const double Fx = FMath::FloorToDouble(Gx), Fy = FMath::FloorToDouble(Gy);
			I0 = int32(Fx) - 1;
			J0 = int32(Fy) - 1;
			BSpline(Gx - Fx, Wx);
			BSpline(Gy - Fy, Wy);
		}
		/** The blend of a raster (N a side), clamped to its edge. */
		template <typename T>
		double Eval(const TArray<T>& R, int32 N) const
		{
			double Sum = 0.0;
			for (int32 j = 0; j < 4; ++j)
			{
				const int32 Y = FMath::Clamp(J0 + j, 0, N - 1);
				const T* Row = R.GetData() + Y * N;
				double RowSum = 0.0;
				for (int32 i = 0; i < 4; ++i)
				{
					RowSum += Wx[i] * double(float(Row[FMath::Clamp(I0 + i, 0, N - 1)]));
				}
				Sum += Wy[j] * RowSum;
			}
			return Sum;
		}
	};

	/** How high a valley's side stands over its floor (m), a way out from the floor's edge: hollow at the foot, then an even slope. */
	FORCEINLINE double ValleySide(double Out, double Reach)
	{
		constexpr double TanWall = 0.6;
		return Out <= Reach ? TanWall * Out * Out / (2.0 * Reach) : TanWall * (Out - 0.5 * Reach);
	}

	std::atomic<uint32> GNextInstance{ 1 };

	/** Each thread keeps the last few tiles it used (no lock to find them again). */
	struct FThreadCache
	{
		uint32 Owner = 0;
		FIntPoint Key[4];
		TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> Tile[4];
		int32 Next = 0;
	};
	thread_local FThreadCache GCache;

	static const int32 DX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static const int32 DY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	static const float DL[8] = { 1.f, 1.f, 1.f, 1.f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f };

	/** River width and depth (m) from the land (km2) draining into it: 1.5 m wide where it starts, ~15 m at 50 km2. */
	FORCEINLINE float RiverWidth(double AreaKm2) { return float(FMath::Clamp(2.12 * FMath::Sqrt(AreaKm2), 1.2, 60.0)); }
	FORCEINLINE float RiverDepth(double AreaKm2) { return float(FMath::Clamp(0.35 * FMath::Pow(AreaKm2 / FProcLandTiles::RiverStartKm2, 0.3), 0.25, 3.0)); }

	/** The widest a meander turns from the valley's line (radians): its widest loops hang back over themselves a little. */
	constexpr double OmegaMax = 1.8;
	/** The meanders' length along the valley, in river widths (each loop up to a sixth longer or shorter). */
	constexpr double MeanderWidths = 12.5;
	/** A river's swing is counted in loops from its source, round and round this many (each loop of them different). */
	constexpr double SwingLoops = 64.0;

	/**
	 * The meander's shape (Langbein and Leopold's sine-generated curve: the channel turns from the valley's line by
	 * Omega sin(2 pi s), s along the channel), as where it lies at each point of a loop (evenly along the channel): ahead of
	 * the valley's own pace and to its left, in wavelengths. No two loops are alike: how long and how wide they are wanders
	 * from loop to loop (a sum of waves that repeats after SwingLoops). The bends stay as round as the regular curve's:
	 * a shorter loop is a smaller one.
	 */
	struct FMeanderTable
	{
		static constexpr int32 NW = 19;   // turns from 0 to OmegaMax
		static constexpr int32 NU = 256;  // points along a loop
		static constexpr int32 NP = 2048; // points along SwingLoops
		float X[NW][NU + 1], Y[NW][NU + 1];
		float Amp[NW];   // how far it swings to either side (wavelengths)
		float Ahead[NW]; // how far it runs ahead of the valley's pace or hangs back (wavelengths)
		float Shift[NP + 1], Size[NP + 1], Turn[NP + 1]; // each loop's place (loops), size (1 as the regular ones) and share of Omega
		float MostGain = 1.f; // how much further than Amp the widest loop swings
		FMeanderTable()
		{
			constexpr int32 Steps = 4096;
			TArray<double> Xs, Ys;
			Xs.SetNumUninitialized(Steps + 1);
			Ys.SetNumUninitialized(Steps + 1);
			for (int32 k = 0; k < NW; ++k)
			{
				const double Om = OmegaMax * k / (NW - 1);
				Xs[0] = Ys[0] = 0.0;
				for (int32 i = 0; i < Steps; ++i)
				{
					const double Th = Om * FMath::Sin(2.0 * PI * (i + 0.5) / Steps);
					Xs[i + 1] = Xs[i] + FMath::Cos(Th) / Steps;
					Ys[i + 1] = Ys[i] + FMath::Sin(Th) / Steps;
				}
				const double Lambda = Xs[Steps], YMax = Ys[Steps / 2];
				Amp[k] = float(0.5 * YMax / Lambda);
				Ahead[k] = 0.f;
				for (int32 j = 0; j <= NU; ++j)
				{
					const int32 i = j * (Steps / NU);
					X[k][j] = float(Xs[i] / Lambda - double(j) / NU);
					Y[k][j] = float((Ys[i] - 0.5 * YMax) / Lambda);
					Ahead[k] = FMath::Max(Ahead[k], FMath::Abs(X[k][j]));
				}
			}
			// (Waves along the river: how often in SwingLoops, how strong, where they start.)
			static const double Long[3][3] = { { 17, 0.075, 0.3 }, { 29, 0.06, 1.9 }, { 43, 0.035, 4.1 } };
			static const double Wide[4][3] = { { 5, 0.18, 1.1 }, { 13, 0.26, 2.2 }, { 23, 0.32, 0.4 }, { 37, 0.24, 5.0 } };
			for (int32 j = 0; j <= NP; ++j)
			{
				const double A = 2.0 * PI * j / NP;
				double Move = 0.0, Pace = 1.0, Sum = 0.0;
				for (const double* L : Long)
				{
					Move += L[1] * SwingLoops / (2.0 * PI * L[0]) * FMath::Sin(L[0] * A + L[2]);
					Pace += L[1] * FMath::Cos(L[0] * A + L[2]);
				}
				for (const double* L : Wide)
				{
					Sum += L[1] * FMath::Sin(L[0] * A + L[2]);
				}
				Shift[j] = float(Move);
				Size[j] = float(1.0 / Pace);
				Turn[j] = float(1.0 - 0.275 * (1.0 - FMath::Clamp(1.6 * Sum, -1.0, 1.0)));
				MostGain = FMath::Max(MostGain, Size[j] * Turn[j]);
			}
		}
		/** Where the channel lies at a point of its swing (loops): ahead of the valley's own pace, and to its left (wavelengths). */
		FORCEINLINE void Offset(double Phase, double Omega, double& OutAhead, double& OutLeft) const
		{
			const double Fp = (Phase / SwingLoops - FMath::FloorToDouble(Phase / SwingLoops)) * NP;
			const int32 P = FMath::Min(int32(Fp), NP - 1);
			const double Tp = Fp - P;
			const double S = FMath::Lerp(double(Size[P]), double(Size[P + 1]), Tp);
			const double Fk = FMath::Clamp(Omega * FMath::Lerp(double(Turn[P]), double(Turn[P + 1]), Tp) / OmegaMax, 0.0, 1.0) * (NW - 1);
			const int32 K = FMath::Min(int32(Fk), NW - 2);
			const double Tk = Fk - K;
			const double At = Phase + FMath::Lerp(double(Shift[P]), double(Shift[P + 1]), Tp);
			const double Fu = (At - FMath::FloorToDouble(At)) * NU;
			const int32 J = FMath::Min(int32(Fu), NU - 1);
			const double Tu = Fu - J;
			OutAhead = S * FMath::Lerp(FMath::Lerp(double(X[K][J]), double(X[K][J + 1]), Tu), FMath::Lerp(double(X[K + 1][J]), double(X[K + 1][J + 1]), Tu), Tk);
			OutLeft = S * FMath::Lerp(FMath::Lerp(double(Y[K][J]), double(Y[K][J + 1]), Tu), FMath::Lerp(double(Y[K + 1][J]), double(Y[K + 1][J + 1]), Tu), Tk);
		}
		/** The most it swings to either side, and runs ahead or hangs back (wavelengths). */
		FORCEINLINE double SwingOf(double Omega) const { return MostGain * Of(Amp, Omega); }
		FORCEINLINE double AheadOf(double Omega) const { return 1.2 * Of(Ahead, Omega); }
		/** The widest turn whose swing stays within a limit (wavelengths). */
		double OmegaForSwing(double Most) const
		{
			if (Most <= 0.0)
			{
				return 0.0;
			}
			for (int32 k = 1; k < NW; ++k)
			{
				if (MostGain * Amp[k] > Most)
				{
					return OmegaMax * (k - 1 + (Most / MostGain - Amp[k - 1]) / FMath::Max(double(Amp[k] - Amp[k - 1]), 1e-9)) / (NW - 1);
				}
			}
			return OmegaMax;
		}
	private:
		static double Of(const float* V, double Omega)
		{
			const double Fk = FMath::Clamp(Omega / OmegaMax, 0.0, 1.0) * (NW - 1);
			const int32 K = FMath::Min(int32(Fk), NW - 2);
			return FMath::Lerp(double(V[K]), double(V[K + 1]), Fk - K);
		}
	};
	static const FMeanderTable& Meander()
	{
		static const FMeanderTable Table;
		return Table;
	}

	/**
	 * The channel at a way (m) along a stretch's valley line (its loops run a little ahead of it and hang back): where its middle is (m from the tile's corner) and the water
	 * surface there. InOutPiece: the piece of the line it is on (a guess in, the piece out).
	 */
	static FVector2D ChannelAt(const FProcRiverSeg& S, double Along, int32& InOutPiece, double& OutWl)
	{
		const double Total = S.Cum[4];
		Along = FMath::Clamp(Along, 0.0, double(Total));
		int32 p = FMath::Clamp(InOutPiece, 0, 3);
		while (p > 0 && Along < S.Cum[p])
		{
			--p;
		}
		while (p < 3 && Along > S.Cum[p + 1])
		{
			++p;
		}
		InOutPiece = p;
		const double Len = S.Cum[p + 1] - S.Cum[p];
		const double F = Len > 1e-6 ? (Along - S.Cum[p]) / Len : 0.0;
		OutWl = S.WaterAt(p, F);
		// (The line's own points joined by a smooth curve, the way it runs at each of them known: no corners.)
		const FVector2D N0(S.Nrm[p]), N1(S.Nrm[p + 1]);
		const double G = 1.0 - F;
		const FVector2D A = FVector2D(S.P[p]) * (G * G * (1.0 + 2.0 * F)) + FVector2D(S.P[p + 1]) * (F * F * (3.0 - 2.0 * F)) + (FVector2D(N0.Y, -N0.X) * (F * G * G) - FVector2D(N1.Y, -N1.X) * (F * F * G)) * Len;
		if (!S.Winds())
		{
			return A;
		}
		const double U = Total > 1e-6 ? Along / Total : 0.0;
		const FVector2D Nrm = FMath::Lerp(N0, N1, F).GetSafeNormal();
		const double Om = FMath::Lerp(double(S.Omega[0]), double(S.Omega[1]), U);
		double Ahead = 0.0, Left = 0.0;
		if (Om > 0.0)
		{
			Meander().Offset(FMath::Lerp(double(S.Phase[0]), double(S.Phase[1]), U), Om, Ahead, Left);
		}
		const double B = S.JoinFrom < 1.f ? SmoothStep(S.JoinFrom, 1.0, U) : 0.0;
		return A + (FVector2D(Nrm.Y, -Nrm.X) * Ahead + Nrm * Left) * (FMath::Lerp(double(S.Lambda[0]), double(S.Lambda[1]), U) * (1.0 - B)) + FVector2D(S.Join) * B;
	}

	/** How finely (m) to follow a stretch's channel: a meander's bends, or 6 m along one that only follows its valley. */
	FORCEINLINE double ChannelStep(const FProcRiverSeg& S)
	{
		return S.Winds() ? FMath::Clamp(FMath::Min(S.Lambda[0], S.Lambda[1]) / 28.0, 0.4, 20.0) : 6.0;
	}
}

FProcLandTiles::FProcLandTiles(const FProcWorldGenerator& InGen) : Gen(InGen)
{
	InstanceId = ProcLand::GNextInstance.fetch_add(1);
}

int32 FProcLandTiles::NumTiles() const
{
	FScopeLock Lock(&TilesLock);
	return Tiles.Num();
}

TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> FProcLandTiles::Find(double Xm, double Ym) const
{
	using namespace ProcLand;
	const FIntPoint Key = TileOf(Xm, Ym);
	FThreadCache& C = GCache;
	if (C.Owner != InstanceId)
	{
		for (int32 k = 0; k < 4; ++k)
		{
			C.Tile[k].Reset();
		}
		C.Owner = InstanceId;
	}
	for (int32 k = 0; k < 4; ++k)
	{
		if (C.Tile[k].IsValid() && C.Key[k] == Key)
		{
			C.Tile[k]->LastUse.store(FPlatformTime::Cycles64(), std::memory_order_relaxed);
			return C.Tile[k];
		}
	}
	TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> T = GetTile(Key, 3);
	C.Key[C.Next] = Key;
	C.Tile[C.Next] = T;
	C.Next = (C.Next + 1) & 3;
	return T;
}

TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> FProcLandTiles::GetTile(const FIntPoint& Key, int32 Stage) const
{
	// (The game thread should hardly ever have to wait for a tile: say so when it does.)
	struct FGameThreadWait
	{
		const FIntPoint Key;
		const int32 Stage;
		const double T0 = FPlatformTime::Seconds();
		const bool bGame = IsInGameThread();
		~FGameThreadWait()
		{
			const double Ms = (FPlatformTime::Seconds() - T0) * 1000.0;
			if (bGame && Ms > 30.0)
			{
				UE_LOG(LogProcLand, Display, TEXT("The game thread waited %.0f ms for land tile %d,%d (stage %d)"), Ms, Key.X, Key.Y, Stage);
			}
		}
	} Wait{ Key, Stage };
	TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> T;
	{
		FScopeLock Lock(&TilesLock);
		if (TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>* Found = Tiles.Find(Key))
		{
			T = *Found;
		}
		else
		{
			// Forget the tiles not used for longest (any thread still using one keeps it till it is done).
			if (Tiles.Num() >= MaxTiles)
			{
				TArray<TPair<uint64, FIntPoint>> Ages;
				for (const TPair<FIntPoint, TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>>& P : Tiles)
				{
					Ages.Add({ P.Value->LastUse.load(std::memory_order_relaxed), P.Key });
				}
				Ages.Sort([](const TPair<uint64, FIntPoint>& A, const TPair<uint64, FIntPoint>& B) { return A.Key < B.Key; });
				for (int32 i = 0; i < Ages.Num() / 4; ++i)
				{
					Tiles.Remove(Ages[i].Value);
				}
			}
			T = MakeShared<FProcLandTile, ESPMode::ThreadSafe>();
			T->Key = Key;
			T->X0 = Key.X * TileM;
			T->Y0 = Key.Y * TileM;
			Tiles.Add(Key, T);
		}
	}
	T->LastUse.store(FPlatformTime::Cycles64(), std::memory_order_relaxed);
	if (T->Stage.load(std::memory_order_acquire) >= Stage)
	{
		return T;
	}
	// For the water: the land of this tile and the eight round it first, all at once (before any lock is held: a thread
	// waiting for the others may run other tasks, and those may want these same tiles).
	TArray<TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>, TInlineAllocator<9>> Round;
	if (Stage >= 3)
	{
		TArray<FIntPoint, TInlineAllocator<9>> Keys;
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dx = -1; Dx <= 1; ++Dx)
			{
				Keys.Add(Key + FIntPoint(Dx, Dy));
			}
		}
		Round.SetNum(Keys.Num());
		// (Off the game thread at background priority: far land wanted by the towns and the water must not crowd out the
		// engine's own work.)
		ParallelFor(Keys.Num(), [&](int32 i) { Round[i] = GetTile(Keys[i], 2); }, IsInGameThread() ? EParallelForFlags::None : EParallelForFlags::BackgroundPriority);
	}
	// (No waiting on other tasks inside these locks: a thread that waits may run another task that wants the same tile.)
	if (Stage >= 1)
	{
		FScopeLock Lock(&T->Lock1);
		if (T->Stage.load(std::memory_order_acquire) < 1)
		{
			const double T0 = FPlatformTime::Seconds();
			BuildStage1(*T);
			T->BuildMs[0] = float((FPlatformTime::Seconds() - T0) * 1000.0);
			T->Stage.store(1, std::memory_order_release);
		}
	}
	if (Stage >= 2)
	{
		FScopeLock Lock(&T->Lock2);
		if (T->Stage.load(std::memory_order_acquire) < 2)
		{
			const double T0 = FPlatformTime::Seconds();
			BuildStage2(*T);
			T->BuildMs[1] = float((FPlatformTime::Seconds() - T0) * 1000.0);
			T->Stage.store(2, std::memory_order_release);
		}
	}
	if (Stage >= 3)
	{
		FScopeLock Lock(&T->Lock3);
		if (T->Stage.load(std::memory_order_acquire) < 3)
		{
			const double T0 = FPlatformTime::Seconds();
			BuildStage3(*T);
			T->BuildMs[2] = float((FPlatformTime::Seconds() - T0) * 1000.0);
			T->Stage.store(3, std::memory_order_release);
			UE_LOG(LogProcLand, Verbose, TEXT("Land tile %d,%d: climate %.0f ms, land %.0f ms, water %.0f ms; %d river stretches, %d lakes, %d mouths"),
				Key.X, Key.Y, T->BuildMs[0], T->BuildMs[1], T->BuildMs[2], T->Segs.Num(), T->NumLakes, T->NumMouths);
		}
	}
	return T;
}

void FProcLandTiles::Prewarm(double Xm, double Ym, double RadiusM) const
{
	// The tiles that need their water worked out, and the ring round them that only needs the land.
	TArray<FIntPoint> Need3, Need2;
	const FIntPoint A = TileOf(Xm - RadiusM, Ym - RadiusM), B = TileOf(Xm + RadiusM, Ym + RadiusM);
	for (int32 Y = A.Y; Y <= B.Y; ++Y)
	{
		for (int32 X = A.X; X <= B.X; ++X)
		{
			Need3.Add(FIntPoint(X, Y));
		}
	}
	for (int32 Y = A.Y - 1; Y <= B.Y + 1; ++Y)
	{
		for (int32 X = A.X - 1; X <= B.X + 1; ++X)
		{
			Need2.Add(FIntPoint(X, Y));
		}
	}
	ParallelFor(Need2.Num(), [&](int32 i) { GetTile(Need2[i], 2); });
	ParallelFor(Need3.Num(), [&](int32 i) { GetTile(Need3[i], 3); });
}

// ------------------------------------------------------------------------------------------------
// 1. Climate
// ------------------------------------------------------------------------------------------------

void FProcLandTiles::BuildStage1(FProcLandTile& T) const
{
	const int32 N = ClimN * ClimN;
	for (TArray<FFloat16>* A : { &T.Arid, &T.Moist, &T.Hill, &T.R0, &T.R0x, &T.R0y, &T.LGrad })
	{
		A->SetNumUninitialized(N);
	}
	// The land field on the same lattice with two more nodes round it: how fast it rises from the coast is its slope over
	// 400 m either way (see the mountains' shore limit), from the nodes two apart.
	constexpr int32 LN = ClimN + 4;
	TArray<float> L;
	L.SetNumUninitialized(LN * LN);
	for (int32 j = 0; j < LN; ++j)
	{
		for (int32 i = 0; i < LN; ++i)
		{
			L[j * LN + i] = Gen.RawLandness(T.X0 + (i - 2 - ClimPad + 0.5) * ClimM, T.Y0 + (j - 2 - ClimPad + 0.5) * ClimM);
		}
	}
	for (int32 j = 0; j < ClimN; ++j)
	{
		for (int32 i = 0; i < ClimN; ++i)
		{
			const double Xm = T.X0 + (i - ClimPad + 0.5) * ClimM;
			const double Ym = T.Y0 + (j - ClimPad + 0.5) * ClimM;
			double Arid, Moist, Hill, R0, Gx, Gy;
			Gen.ClimateFields(Xm, Ym, Arid, Moist, Hill, R0, Gx, Gy);
			const int32 k = j * ClimN + i;
			T.Arid[k] = FFloat16(float(Arid));
			T.Moist[k] = FFloat16(float(Moist));
			T.Hill[k] = FFloat16(float(Hill));
			T.R0[k] = FFloat16(float(R0));
			T.R0x[k] = FFloat16(float(Gx));
			T.R0y[k] = FFloat16(float(Gy));
			const int32 c = (j + 2) * LN + (i + 2);
			const double Lx = (double(L[c + 2]) - double(L[c - 2])) / (4.0 * ClimM);
			const double Ly = (double(L[c + 2 * LN]) - double(L[c - 2 * LN])) / (4.0 * ClimM);
			T.LGrad[k] = FFloat16(float(FMath::Sqrt(Lx * Lx + Ly * Ly)));
		}
	}
	// The lone peaks of every cell a point of the tile (and its border) looks at.
	const double Cell = Gen.PeakCellM, Half = Gen.HalfSizeM;
	const double Lo = -MacPad * NodeM - 10.0, Hi = TileM + MacPad * NodeM + 10.0;
	T.PeakCx0 = FMath::FloorToInt32((T.X0 + Lo + Half) / Cell) - 1;
	T.PeakCy0 = FMath::FloorToInt32((T.Y0 + Lo + Half) / Cell) - 1;
	T.PeakNx = FMath::FloorToInt32((T.X0 + Hi + Half) / Cell) + 1 - T.PeakCx0 + 1;
	T.PeakNy = FMath::FloorToInt32((T.Y0 + Hi + Half) / Cell) + 1 - T.PeakCy0 + 1;
	T.Peaks.SetNum(T.PeakNx * T.PeakNy);
	T.HasPeak.SetNumZeroed(T.PeakNx * T.PeakNy);
	for (int32 j = 0; j < T.PeakNy; ++j)
	{
		for (int32 i = 0; i < T.PeakNx; ++i)
		{
			T.HasPeak[j * T.PeakNx + i] = Gen.FindLonePeak(T.PeakCx0 + i, T.PeakCy0 + j, T.Peaks[j * T.PeakNx + i]) ? 1 : 0;
		}
	}
}

void FProcLandTiles::Climate(const FProcLandTile& T, double Xm, double Ym, double& Arid, double& Moist, double& Hill, double& R0, double& R0x, double& R0y, double& LGrad) const
{
	const ProcLand::FTaps Tp((Xm - T.X0) / ClimM - 0.5 + ClimPad, (Ym - T.Y0) / ClimM - 0.5 + ClimPad);
	Arid = Tp.Eval(T.Arid, ClimN);
	Moist = Tp.Eval(T.Moist, ClimN);
	Hill = Tp.Eval(T.Hill, ClimN);
	R0 = Tp.Eval(T.R0, ClimN);
	R0x = Tp.Eval(T.R0x, ClimN);
	R0y = Tp.Eval(T.R0y, ClimN);
	LGrad = Tp.Eval(T.LGrad, ClimN);
}

bool FProcLandTiles::Peak(const FProcLandTile& T, int32 Cx, int32 Cy, FProcPeak& Out, bool& bKnown) const
{
	const int32 i = Cx - T.PeakCx0, j = Cy - T.PeakCy0;
	bKnown = i >= 0 && j >= 0 && i < T.PeakNx && j < T.PeakNy;
	if (!bKnown || !T.HasPeak[j * T.PeakNx + i])
	{
		return false;
	}
	Out = T.Peaks[j * T.PeakNx + i];
	return true;
}

// ------------------------------------------------------------------------------------------------
// 2. The land's broad shape
// ------------------------------------------------------------------------------------------------

void FProcLandTiles::BuildStage2(FProcLandTile& T) const
{
	using namespace ProcLand;
	const int32 N = MacN * MacN;
	T.Macro.SetNumZeroed(N);
	T.Rain.SetNumZeroed(N);
	T.Erode.SetNumZeroed(N);
	T.Land.SetNumZeroed(N);
	T.Uplift.SetNumZeroed(N);
	// Features under twice the lattice spacing would fall between the nodes: left out.
	const FProcDetailScope Detail(NodeM);
	for (int32 j = 0; j < MacN; ++j)
	{
		for (int32 i = 0; i < MacN; ++i)
		{
			const double Xm = T.X0 + (i - MacPad + 0.5) * NodeM;
			const double Ym = T.Y0 + (j - MacPad + 0.5) * NodeM;
			const double D = double(Gen.RawLandness(Xm, Ym)) - Gen.Threshold;
			if (D < 0.0)
			{
				continue;
			}
			FProcWorldGenerator::FLandEval E;
			Gen.EvalLand(Xm, Ym, D / Gen.LandScale, E, &T);
			const int32 k = j * MacN + i;
			T.Macro[k] = float(E.MacroM);
			T.Land[k] = 1;
			// Deserts get little rain (rivers cross them, but few start there); the coast itself is not worn away.
			T.Rain[k] = uint8(FMath::Clamp(0.12 + 0.88 * (1.0 - E.Desert), 0.0, 1.0) * 255.0 + 0.5);
			T.Erode[k] = uint8(FMath::Clamp((1.0 - 0.8 * E.Desert) * SmoothStep(0.02, 0.12, E.S), 0.0, 1.0) * 255.0 + 0.5);
			T.Uplift[k] = uint8(FMath::Clamp(E.Uplift, 0.0, 2.5) * 100.0 + 0.5);
		}
	}
}

double FProcLandTiles::ErosionM(const FProcLandTile& T, double Xm, double Ym) const
{
	const ProcLand::FTaps Tp((Xm - T.X0) / NodeM - 0.5 + MacPad, (Ym - T.Y0) / NodeM - 0.5 + MacPad);
	return Tp.Eval(T.Erosion, MacN);
}

double FProcLandTiles::CragsM(const FProcLandTile& T, double Xm, double Ym) const
{
	using namespace ProcLand;
	const FTaps Tp((Xm - T.X0) / NodeM - 0.5 + MacPad, (Ym - T.Y0) / NodeM - 0.5 + MacPad);
	const double Where = Tp.Eval(T.Crag, MacN) / 255.0;
	if (Where <= 0.004)
	{
		return 0.0;
	}
	// The slope of the worn land here, from the lattice.
	const FTaps Px((Xm + 30.0 - T.X0) / NodeM - 0.5 + MacPad, (Ym - T.Y0) / NodeM - 0.5 + MacPad), Nx((Xm - 30.0 - T.X0) / NodeM - 0.5 + MacPad, (Ym - T.Y0) / NodeM - 0.5 + MacPad);
	const FTaps Py((Xm - T.X0) / NodeM - 0.5 + MacPad, (Ym + 30.0 - T.Y0) / NodeM - 0.5 + MacPad), Ny((Xm - T.X0) / NodeM - 0.5 + MacPad, (Ym - 30.0 - T.Y0) / NodeM - 0.5 + MacPad);
	auto Ht = [&](const FTaps& Q) { return Q.Eval(T.Macro, MacN) + Q.Eval(T.Erosion, MacN); };
	FVector2D Grad((Ht(Px) - Ht(Nx)) / 60.0, (Ht(Py) - Ht(Ny)) / 60.0);
	const double Slope = Grad.Size();
	// (How sharply the ground falls away on both sides: the crests.)
	const double Crest = SmoothStep(0.0, 0.02, (4.0 * Ht(Tp) - Ht(Px) - Ht(Nx) - Ht(Py) - Ht(Ny)) / 900.0);
	const double Steep = SmoothStep(0.2, 0.75, Slope) * Where;
	double H = 0.0;
	const double MinM = FProcDetailScope::Current();
	// Gullies down the slope, with sharp ribs between them, each finer set following the slope the coarser one made.
	// (They turn no further from the slope itself than about 25 degrees: where the coarser ones all but cancelled it, the
	// way down swung round within metres and the finer ones came out as walls.)
	const FVector2D Main = Grad;
	FVector2D Turned(0.0, 0.0);
	double Lambda = 330.0;
	static const double Amps[4] = { 0.12, 0.11, 0.1, 0.09 };
	for (int32 k = 0; k < 4 && Steep > 0.01 && Lambda >= 2.0 * MinM; ++k)
	{
		const FVector2D Down = Grad.SizeSquared() > 1e-8 ? FVector2D(-Grad).GetSafeNormal() : FVector2D(1.0, 0.0);
		FVector2D Gv;
		const double V = Gen.Gully(Xm / Lambda + k * 7.31, Ym / Lambda - k * 3.17, Down, uint32(k) + 0x6011u, Gv);
		const double Vc = FMath::Tanh(V * 1.7) / FMath::Tanh(1.7);
		const double Amp = Amps[k] * Lambda * FMath::Min(Grad.Size(), 1.3) * Steep;
		H += Amp * (0.5 - FMath::Pow(FMath::Max(1.0 - Vc, 0.0) * 0.5, 0.95));
		Turned = (Turned + Gv * (Amp * 0.5 / Lambda)).GetClampedToMaxSize(0.42 * Slope);
		Grad = Main + Turned;
		Lambda *= 0.48;
	}
	// Crags: broken rock on the steepest ground and along the crests.
	if (MinM < 60.0)
	{
		const double Rough = FMath::Max(SmoothStep(0.25, 0.9, Slope), Crest);
		H += Gen.DetailNoise.Fbm2(Xm / 130.0 + 1.3, Ym / 130.0 - 4.4, 4) * 14.0 * Where * Rough;
	}
	// Teeth and notches along the crests (the lattice leaves them rounded).
	if (Crest > 0.0 && MinM < 120.0)
	{
		// (Coming in gently: at once, they stood round every spur like a wall.)
		H += Where * Crest * (12.0 + 60.0 * Gen.Noise.Noise2(Xm / 720.0 + 5.2, Ym / 720.0 - 8.8) + 34.0 * Gen.DetailNoise.Fbm2(Xm / 260.0 - 2.7, Ym / 260.0 + 6.1, 4));
	}
	return H;
}

double FProcLandTiles::SmoothHeightM(const FProcLandTile& T, double Xm, double Ym) const
{
	const ProcLand::FTaps Tp((Xm - T.X0) / NodeM - 0.5 + MacPad, (Ym - T.Y0) / NodeM - 0.5 + MacPad);
	return Tp.Eval(T.Macro, MacN) + Tp.Eval(T.Erosion, MacN);
}

// ------------------------------------------------------------------------------------------------
// 3. The mountains, then the drainage: valleys, lakes and rivers
// ------------------------------------------------------------------------------------------------

void FProcLandTiles::GrowMountains(const FIntPoint& Window0, int32 W, const TArray<float>& H0, const TArray<uint8>& Land, const TArray<uint8>& Uplift, TArray<float>& H, TArray<float>& Streams) const
{
	using namespace ProcLand;
	H = H0;
	Streams.Init(0.f, H0.Num());
	// Only the mountains within 12 km of the tile (what is further off does not change it), each node a place in a list.
	constexpr int32 Pad = 120;
	const int32 Lo = FMath::Max(1, TileNodes - Pad), Hi = FMath::Min(W - 1, 2 * TileNodes + Pad);
	TArray<int32> Cells, Slot;
	Slot.Init(-1, H0.Num());
	for (int32 Y = Lo; Y < Hi; ++Y)
	{
		for (int32 X = Lo; X < Hi; ++X)
		{
			const int32 i = Y * W + X;
			if (Land[i] && Uplift[i] >= 2)
			{
				Slot[i] = Cells.Add(i);
			}
		}
	}
	const int32 Num = Cells.Num();
	if (Num == 0)
	{
		return;
	}
	// What does not change while it runs: the neighbours (a slot, or -2 - the node outside the mountains), how far each is
	// (uneven, so the valleys do not run along the lattice), the push, and how steep the rock stands.
	TArray<int32> Next;
	Next.SetNumUninitialized(Num * 8);
	TArray<float> Far, Push, Stand, Z, Fill, Area;
	Far.SetNumUninitialized(Num * 8);
	Push.SetNumUninitialized(Num);
	Stand.SetNumUninitialized(Num);
	Z.SetNumUninitialized(Num);
	Fill.SetNumUninitialized(Num);
	Area.SetNumUninitialized(Num);
	constexpr float Ks = 1.f; // the slope of a stream draining 1 km2 in a range pushed up as hard as they come
	for (int32 s = 0; s < Num; ++s)
	{
		const int32 i = Cells[s], X = i % W, Y = i / W;
		const int32 Gx = Window0.X + X, Gy = Window0.Y + Y;
		const double Xm = (Gx + 0.5) * NodeM, Ym = (Gy + 0.5) * NodeM;
		const uint32 Mine = FProcNoise::Hash(uint32(Gx), uint32(Gy), 0x3A7Fu, uint32(Gen.Settings.Seed));
		for (int32 k = 0; k < 8; ++k)
		{
			const int32 n = (Y + DY[k]) * W + X + DX[k];
			Next[s * 8 + k] = Slot[n] >= 0 ? Slot[n] : -2 - n;
			Far[s * 8 + k] = DL[k] * float(NodeM) * (0.65f + 0.7f * FProcNoise::HashToUnit(Mine * (2654435761u + uint32(k) * 2u) + uint32(k) * 0x9E37u));
		}
		const float U = Uplift[i] * 0.01f;
		// (The rock differs: some of it wears slowly and stands in cliffs, some crumbles to gentler slopes.)
		const float Rock = Gen.Noise.Fbm2(Xm / 2600.0 + 15.1, Ym / 2600.0 - 3.7, 3);
		// (Pushed up unevenly, so there is more than one summit; and less round the foot, where the slopes are gentler, or
		// the streams would not cut valleys there.)
		const float High = float(SmoothStep(0.05, 0.6, U));
		Push[s] = Ks * U * FMath::Lerp(0.45f, 1.1f, High) * FMath::Max(1.f + 0.45f * Rock + 1.1f * Gen.Noise.Fbm2(Xm / 1900.0 + 6.3, Ym / 1900.0 - 1.1, 3), 0.25f);
		// (Wooded slopes a man can climb round its foot, cliffs only higher up.)
		Stand[s] = FMath::Clamp((1.55f + 0.8f * Rock + 0.4f * Gen.Noise.Fbm2(Xm / 700.0 - 8.2, Ym / 700.0 + 1.9, 2)) * FMath::Lerp(0.6f, 1.1f, High), 0.5f, 2.6f);
		Z[s] = FMath::Max(H0[i] * 0.5f + U * 130.f * (Gen.Noise.Fbm2(Xm / 1500.0 + 2.2, Ym / 1500.0 + 9.4, 4) + 0.6f), 1.f);
	}
	auto Around = [&](int32 n) { return n >= 0 ? Z[n] : (Land[-2 - n] ? H0[-2 - n] : 0.f); };
	TArray<int32> Down, Order;
	Down.SetNumUninitialized(Num);
	TArray<uint8> Done;
	TArray<float> Run;
	Run.SetNumUninitialized(Num);
	Order.Reserve(Num);
	struct FItem
	{
		float H;
		int32 I;
		bool operator<(const FItem& O) const { return H < O.H; }
	};
	TArray<FItem> Heap;
	Heap.Reserve(Num / 2);
	constexpr float CellKm2 = float(NodeM * NodeM * 1e-6);
	constexpr int32 Steps = 24;
	for (int32 Step = 0; Step < Steps; ++Step)
	{
		// Every node a way down and out (hollows filled to their spill), lowest first.
		Done.Init(0, Num);
		Order.Reset();
		Heap.Reset();
		for (int32 s = 0; s < Num; ++s)
		{
			float Out = 1e9f;
			for (int32 k = 0; k < 8; ++k)
			{
				const int32 n = Next[s * 8 + k];
				if (n < 0)
				{
					Out = FMath::Min(Out, Around(n));
				}
			}
			if (Out < 1e8f)
			{
				Fill[s] = FMath::Max(Z[s], Out + 0.01f);
				Done[s] = 1;
				Heap.HeapPush({ Fill[s], s });
			}
		}
		while (Heap.Num() > 0)
		{
			FItem Top;
			Heap.HeapPop(Top, EAllowShrinking::No);
			Order.Add(Top.I);
			for (int32 k = 0; k < 8; ++k)
			{
				const int32 n = Next[Top.I * 8 + k];
				if (n >= 0 && !Done[n])
				{
					Done[n] = 1;
					Fill[n] = FMath::Max(Z[n], Fill[Top.I] + 0.01f);
					Heap.HeapPush({ Fill[n], n });
				}
			}
		}
		// Steepest way down, and what drains through each.
		for (int32 s : Order)
		{
			float Best = -1e9f;
			for (int32 k = 0; k < 8; ++k)
			{
				const int32 n = Next[s * 8 + k];
				const float S = (Fill[s] - (n >= 0 ? Fill[n] : Around(n))) / Far[s * 8 + k];
				if (S > Best)
				{
					Best = S;
					Down[s] = n;
					Run[s] = Far[s * 8 + k];
				}
			}
			Area[s] = CellKm2;
		}
		for (int32 q = Order.Num() - 1; q >= 0; --q)
		{
			const int32 s = Order[q];
			if (Down[s] >= 0)
			{
				Area[Down[s]] += Area[s];
			}
		}
		// Pushed up, cut down (implicitly, from the outlets up: stable however long the step), and slipping where it stands
		// too steep.
		const float Dt = Step < Steps - 6 ? 520.f : 200.f;
		for (int32 s : Order)
		{
			const float Below = Around(Down[s]);
			const float Fk = Dt * FMath::Pow(Area[s], 0.45f) / Run[s];
			const float Hn = (Z[s] + Dt * Push[s] + Fk * Below) / (1.f + Fk);
			Z[s] = FMath::Clamp(Hn, Below + 0.02f, Below + Stand[s] * Run[s]);
		}
	}
	for (int32 s : Order)
	{
		H[Cells[s]] = Z[s];
		Streams[Cells[s]] = Area[s];
	}
}

void FProcLandTiles::BuildStage3(FProcLandTile& T) const
{
	using namespace ProcLand;
	constexpr int32 N = TileNodes;
	constexpr int32 W = 3 * N;
	constexpr int32 Num = W * W;
	constexpr double CellKm2 = NodeM * NodeM * 1e-6;

	// The window: this tile and the eight round it.
	TArray<float> H0, Rain, K;
	TArray<uint8> Land, Uplift;
	H0.SetNumUninitialized(Num);
	Uplift.SetNumUninitialized(Num);
	Rain.SetNumUninitialized(Num);
	K.SetNumUninitialized(Num);
	Land.SetNumUninitialized(Num);
	TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> Around[9];
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			TSharedPtr<FProcLandTile, ESPMode::ThreadSafe>& Nb = Around[(Dy + 1) * 3 + Dx + 1];
			Nb = (Dx == 0 && Dy == 0) ? nullptr : GetTile(T.Key + FIntPoint(Dx, Dy), 2);
			const FProcLandTile& S = Nb.IsValid() ? *Nb : T;
			for (int32 j = 0; j < N; ++j)
			{
				const int32 Src = (j + MacPad) * MacN + MacPad;
				const int32 Dst = ((Dy + 1) * N + j) * W + (Dx + 1) * N;
				FMemory::Memcpy(&H0[Dst], &S.Macro[Src], N * sizeof(float));
				for (int32 i = 0; i < N; ++i)
				{
					Rain[Dst + i] = S.Rain[Src + i] / 255.f;
					K[Dst + i] = S.Erode[Src + i] / 255.f;
				}
				FMemory::Memcpy(&Land[Dst], &S.Land[Src], N * sizeof(uint8));
				FMemory::Memcpy(&Uplift[Dst], &S.Uplift[Src], N * sizeof(uint8));
			}
		}
	}

	int32 NumLand = 0;
	for (uint8 L : Land)
	{
		NumLand += L;
	}
	// (Open sea all round: nothing to do but empty rasters.)
	T.Erosion.SetNumZeroed(MacN * MacN);
	T.LakeMask.SetNumZeroed(MacN * MacN);
	T.LakeLevel.SetNumZeroed(MacN * MacN);
	T.Crag.SetNumZeroed(MacN * MacN);
	T.Segs.Reset();
	T.CellStart.Reset();
	T.CellSegs.Reset();
	T.OwnSegs.Reset();
	T.NumLakes = 0;
	T.NumMouths = 0;
	{
		bool bAnyHere = false;
		for (int32 j = 0; j < N && !bAnyHere; ++j)
		{
			for (int32 i = 0; i < N && !bAnyHere; ++i)
			{
				bAnyHere = Land[(N + j) * W + N + i] != 0;
			}
		}
		if (!bAnyHere)
		{
			Index(T);
			return;
		}
	}

	// Outlets: the sea next to the land (at sea level) and land on the window's edge (where its water leaves the window).
	TArray<int32> Outlets;
	for (int32 i = 0; i < Num; ++i)
	{
		const int32 X = i % W, Y = i / W;
		if (Land[i])
		{
			if (X == 0 || Y == 0 || X == W - 1 || Y == W - 1)
			{
				Outlets.Add(i);
			}
			continue;
		}
		for (int32 k = 0; k < 8; ++k)
		{
			const int32 Nx = X + DX[k], Ny = Y + DY[k];
			if (Nx >= 0 && Ny >= 0 && Nx < W && Ny < W && Land[Ny * W + Nx])
			{
				Outlets.Add(i);
				break;
			}
		}
	}

	// The mountains first (their streams run out onto the land round them), then the rest of the land's wear.
	TArray<float> H, Streams;
	GrowMountains(FIntPoint(T.Key.X * N - N, T.Key.Y * N - N), W, H0, Land, Uplift, H, Streams);
	const TArray<float> Grown = H;
	TArray<float> F;
	F.SetNumUninitialized(Num);
	TArray<int32> Rcv;
	Rcv.SetNumUninitialized(Num);
	TArray<float> RcvDist;
	RcvDist.SetNumUninitialized(Num);
	TArray<float> Area;
	Area.SetNumUninitialized(Num);
	TArray<uint8> Done;
	TArray<int32> Order;
	Order.Reserve(NumLand + Outlets.Num());
	struct FItem
	{
		float H;
		int32 I;
		bool operator<(const FItem& O) const { return H < O.H; }
	};
	TArray<FItem> Heap;
	Heap.Reserve(NumLand / 4 + Outlets.Num());

	// The eight ways down from a node are the lattice's, not the land's: on an even slope the water would run dead straight
	// along one of them for kilometres. So it leans to one side or the other, as small unevenness in the ground would have
	// it, the way it leans wandering over about a kilometre: it still only ever runs downhill, and where there is a valley
	// that is far the steepest way.
	const uint32 Seed = uint32(Gen.Settings.Seed);
	const FIntPoint G0(T.Key.X * N - N, T.Key.Y * N - N); // the window's first node, counted over the whole world
	const FProcNoise& Noise = Gen.GetNoise();
	TArray<float> LeanX, LeanY;
	LeanX.SetNumUninitialized(Num);
	LeanY.SetNumUninitialized(Num);
	{
		// (Every fourth node, counted over the world, and straight between them.)
		constexpr int32 LeanStep = 4;
		const int32 Nl = W / LeanStep + 1;
		TArray<FVector2f> At;
		At.SetNumUninitialized(Nl * Nl);
		for (int32 j = 0; j < Nl; ++j)
		{
			for (int32 i = 0; i < Nl; ++i)
			{
				const double Wx = (G0.X + i * LeanStep) * NodeM, Wy = (G0.Y + j * LeanStep) * NodeM;
				At[j * Nl + i] = FVector2f(float(Noise.Noise2(Wx / 1050.0 + 13.1, Wy / 1050.0 - 71.3)), float(Noise.Noise2(Wx / 1050.0 - 44.9, Wy / 1050.0 + 27.7))) * 1.3f;
			}
		}
		for (int32 Y = 0; Y < W; ++Y)
		{
			const int32 j = Y / LeanStep;
			const float Ty = float(Y % LeanStep) / LeanStep;
			for (int32 X = 0; X < W; ++X)
			{
				const int32 i = X / LeanStep;
				const float Tx = float(X % LeanStep) / LeanStep;
				const FVector2f V = FMath::Lerp(FMath::Lerp(At[j * Nl + i], At[j * Nl + i + 1], Tx), FMath::Lerp(At[(j + 1) * Nl + i], At[(j + 1) * Nl + i + 1], Tx), Ty);
				LeanX[Y * W + X] = V.X;
				LeanY[Y * W + X] = V.Y;
			}
		}
	}
	// How steep a way down counts, the lean in it.
	auto Leaning = [&](int32 C, int32 k, float Drop)
	{
		return Drop / DL[k] * FMath::Max(1.f + (LeanX[C] * DX[k] + LeanY[C] * DY[k]) / DL[k], 0.25f);
	};

	// Priority flood from the outlets: every land node gets a way out, the hollows filled (bEps: with a tiny slope across
	// the filled flats, so the water has a way across them).
	auto Flood = [&](bool bEps)
	{
		Done.Init(0, Num);
		Order.Reset();
		Heap.Reset();
		for (int32 i : Outlets)
		{
			Done[i] = 1;
			F[i] = Land[i] ? H[i] : 0.f;
			Rcv[i] = -1;
			Heap.HeapPush({ F[i], i });
		}
		while (Heap.Num() > 0)
		{
			FItem Top;
			Heap.HeapPop(Top, EAllowShrinking::No);
			const int32 C = Top.I;
			Order.Add(C);
			const int32 X = C % W, Y = C / W;
			for (int32 k = 0; k < 8; ++k)
			{
				const int32 Nx = X + DX[k], Ny = Y + DY[k];
				if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
				{
					continue;
				}
				const int32 Ni = Ny * W + Nx;
				if (Done[Ni] || !Land[Ni])
				{
					continue;
				}
				Done[Ni] = 1;
				F[Ni] = FMath::Max(H[Ni], bEps ? F[C] + 1e-3f : F[C]);
				Rcv[Ni] = C;
				RcvDist[Ni] = DL[k];
				Heap.HeapPush({ F[Ni], Ni });
			}
		}
	};
	// Steepest way down on the filled surface (always to a node popped earlier, so the order stays good), then how much
	// land drains through each node (rain weighted, km2).
	auto Route = [&]()
	{
		for (int32 C : Order)
		{
			if (!Land[C] || Rcv[C] < 0)
			{
				continue;
			}
			const int32 X = C % W, Y = C / W;
			float BestSlope = 0.f;
			for (int32 k = 0; k < 8; ++k)
			{
				const int32 Nx = X + DX[k], Ny = Y + DY[k];
				if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
				{
					continue;
				}
				const int32 Ni = Ny * W + Nx;
				if (!Done[Ni])
				{
					continue;
				}
				const float Slope = Leaning(C, k, F[C] - (Land[Ni] ? F[Ni] : 0.f));
				if (Slope > BestSlope)
				{
					BestSlope = Slope;
					Rcv[C] = Ni;
					RcvDist[C] = DL[k];
				}
			}
		}
		for (int32 i = 0; i < Num; ++i)
		{
			Area[i] = Land[i] ? Rain[i] * float(CellKm2) : 0.f;
		}
		for (int32 k = Order.Num() - 1; k >= 0; --k)
		{
			const int32 C = Order[k];
			if (Land[C] && Rcv[C] >= 0)
			{
				Area[Rcv[C]] += Area[C];
			}
		}
	};

	// A few rounds of erosion: streams cut down (implicit stream power, Braun & Willett 2013), what they carry is laid down
	// where the slope eases off (fans at the foot of the hills, flat valley floors, hollows filled), and the slopes creep.
	const float KBase = 0.05f * Gen.Settings.ErosionStrength;
	constexpr float M = 0.45f;
	constexpr float KCarry = 900.f;   // how much a stream can carry, per unit of slope
	constexpr int32 Iterations = 7;
	TArray<float> Eroded, Qs, Prev;
	Eroded.SetNumUninitialized(Num);
	Qs.SetNumUninitialized(Num);
	if (KBase > 0.f)
	{
		for (int32 Iter = 0; Iter < Iterations; ++Iter)
		{
			Flood(true);
			Route();
			// Cutting down, outlets first.
			FMemory::Memzero(Eroded.GetData(), Num * sizeof(float));
			for (int32 C : Order)
			{
				if (!Land[C] || Rcv[C] < 0 || K[C] <= 0.f)
				{
					continue;
				}
				const int32 R = Rcv[C];
				const float Hr = Land[R] ? H[R] : 0.f;
				// (The mountains are worn already.)
				const float Fk = KBase * K[C] * (Streams[C] > 0.f ? 0.15f : 1.f) * FMath::Pow(FMath::Max(Area[C], 1e-4f), M) / RcvDist[C];
				const float Hn = (H[C] + Fk * Hr) / (1.f + Fk);
				Eroded[C] = FMath::Max(H[C] - Hn, 0.f);
				H[C] = Hn;
			}
			// Laying down, from the tops down.
			FMemory::Memzero(Qs.GetData(), Num * sizeof(float));
			for (int32 k = Order.Num() - 1; k >= 0; --k)
			{
				const int32 C = Order[k];
				if (!Land[C])
				{
					continue;
				}
				float Q = Qs[C] + Eroded[C];
				const int32 R = Rcv[C];
				if (R < 0)
				{
					continue;
				}
				const float Hr = Land[R] ? H[R] : 0.f;
				const float Slope = FMath::Max(H[C] - Hr, 0.f) / (RcvDist[C] * float(NodeM));
				const float Capacity = KCarry * FMath::Pow(FMath::Max(Area[C], 1e-4f), M) * Slope;
				if (Q > Capacity && K[C] > 0.f)
				{
					const float Dep = FMath::Min((Q - Capacity) * 0.5f, 2.5f) * K[C];
					H[C] += Dep;
					Q -= Dep;
				}
				Qs[R] += Q;
			}
			// Creep.
			Prev = H;
			ParallelFor(W, [&](int32 Y)
			{
				for (int32 X = 0; X < W; ++X)
				{
					const int32 i = Y * W + X;
					if (!Land[i] || K[i] <= 0.f)
					{
						continue;
					}
					float Sum = 0.f;
					int32 Count = 0;
					for (int32 k = 0; k < 4; ++k)
					{
						const int32 Nx = X + DX[k], Ny = Y + DY[k];
						if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
						{
							continue;
						}
						const int32 Ni = Ny * W + Nx;
						Sum += Land[Ni] ? Prev[Ni] : 0.f;
						++Count;
					}
					if (Count > 0)
					{
						H[i] = FMath::Lerp(Prev[i], Sum / Count, Streams[i] > 0.f ? 0.f : 0.15f * K[i]);
					}
				}
			}, EParallelForFlags::ForceSingleThread);
		}
	}
	// Keep the change, within limits (the ridges and peaks stay, the lowlands are not buried).
	for (int32 i = 0; i < Num; ++i)
	{
		if (Land[i])
		{
			const float Base = FMath::Max(Grown[i], 0.f);
			H[i] = Grown[i] + FMath::Clamp(H[i] - Grown[i], -0.6f * Base, 0.6f * Base + 2.f);
		}
	}

	// The hollows filled level, to where they spill (the lakes' levels), then the final drainage, on the worn land.
	Flood(false);
	TArray<float> Flat = F;
	// Those too shallow or too dry for a lake have silted up level (a river through one would have to cut a slot in its
	// rim: its water only ever falls).
	{
		TArray<uint8> Seen;
		Seen.SetNumZeroed(Num);
		TArray<int32> Stack, Members;
		for (int32 s = 0; s < Num; ++s)
		{
			if (!Land[s] || Seen[s] || Flat[s] - H[s] < 0.05f)
			{
				continue;
			}
			Members.Reset();
			Stack.Reset();
			Stack.Add(s);
			Seen[s] = 1;
			float MaxDepth = 0.f;
			double RainSum = 0.0;
			while (Stack.Num() > 0)
			{
				const int32 C = Stack.Pop(EAllowShrinking::No);
				Members.Add(C);
				MaxDepth = FMath::Max(MaxDepth, Flat[C] - H[C]);
				RainSum += Rain[C];
				const int32 X = C % W, Y = C / W;
				for (int32 k = 0; k < 8; ++k)
				{
					const int32 Nx = X + DX[k], Ny = Y + DY[k];
					if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
					{
						continue;
					}
					const int32 Ni = Ny * W + Nx;
					if (Land[Ni] && !Seen[Ni] && Flat[Ni] - H[Ni] >= 0.05f)
					{
						Seen[Ni] = 1;
						Stack.Add(Ni);
					}
				}
			}
			if (MaxDepth < 1.f || RainSum / Members.Num() < 0.35)
			{
				for (int32 C : Members)
				{
					H[C] = Flat[C];
				}
			}
		}
	}
	// The final drainage, on the worn land. Downhill, the steepest way down. Across the flats (hollows filled to where they
	// spill, silted ones, low plains), towards the lower ground and away from the higher, wandering a little (Garbrecht and
	// Martz 1997; Barnes et al. 2014): a river crosses a flat down its middle, not straight along the lattice in the order
	// the flood happened to reach it.
	Flood(false);
	{
		auto FAt = [&](int32 i) { return Land[i] ? F[i] : 0.f; };
		TArray<uint8> IsFlat;
		IsFlat.SetNumZeroed(Num);
		int32 NumFlat = 0;
		for (const int32 C : Order)
		{
			if (!Land[C] || Rcv[C] < 0)
			{
				continue;
			}
			const int32 X = C % W, Y = C / W;
			float BestSlope = 0.f;
			int32 Best = -1;
			for (int32 k = 0; k < 8; ++k)
			{
				const int32 Nx = X + DX[k], Ny = Y + DY[k];
				if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
				{
					continue;
				}
				const int32 Ni = Ny * W + Nx;
				const float Slope = Done[Ni] ? Leaning(C, k, F[C] - FAt(Ni)) : 0.f;
				if (Slope > BestSlope)
				{
					BestSlope = Slope;
					Best = Ni;
				}
			}
			if (Best >= 0)
			{
				Rcv[C] = Best;
			}
			else
			{
				// (Its way out stays the flood's, should the flat's own not reach it.)
				IsFlat[C] = 1;
				++NumFlat;
			}
		}
		if (NumFlat > 0)
		{
			// How far (nodes) across its flat each node is from where the flat drains (ground at its level that runs on down)
			// and from the higher ground round it.
			TArray<float> DLow, DHigh;
			DLow.Init(1e9f, Num);
			DHigh.Init(1e9f, Num);
			struct FDist
			{
				float D;
				int32 I;
				bool operator<(const FDist& O) const { return D < O.D; }
			};
			TArray<FDist> Q;
			auto Spread = [&](TArray<float>& Dist)
			{
				while (Q.Num() > 0)
				{
					FDist Top;
					Q.HeapPop(Top, EAllowShrinking::No);
					if (Top.D > Dist[Top.I])
					{
						continue;
					}
					const int32 X = Top.I % W, Y = Top.I / W;
					for (int32 k = 0; k < 8; ++k)
					{
						const int32 Nx = X + DX[k], Ny = Y + DY[k];
						if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
						{
							continue;
						}
						const int32 Ni = Ny * W + Nx;
						const float D = Top.D + DL[k];
						if (IsFlat[Ni] && F[Ni] == F[Top.I] && D < Dist[Ni])
						{
							Dist[Ni] = D;
							Q.HeapPush({ D, Ni });
						}
					}
				}
			};
			TArray<int32> ExitOf;
			ExitOf.Init(-1, Num);
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				TArray<float>& Dist = Pass == 0 ? DLow : DHigh;
				Q.Reset();
				for (int32 C = 0; C < Num; ++C)
				{
					if (!IsFlat[C])
					{
						continue;
					}
					const int32 X = C % W, Y = C / W;
					float Best = 1e9f;
					for (int32 k = 0; k < 8; ++k)
					{
						const int32 Nx = X + DX[k], Ny = Y + DY[k];
						if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
						{
							continue;
						}
						const int32 Ni = Ny * W + Nx;
						if (!Done[Ni] || (IsFlat[Ni] && F[Ni] == F[C]))
						{
							continue;
						}
						const bool bWant = Pass == 0 ? FAt(Ni) == F[C] : FAt(Ni) > F[C];
						if (bWant && DL[k] < Best)
						{
							Best = DL[k];
							if (Pass == 0)
							{
								ExitOf[C] = Ni;
							}
						}
					}
					if (Best < 1e9f)
					{
						Dist[C] = Best;
						Q.HeapPush({ Best, C });
					}
				}
				Spread(Dist);
			}
			// Each flat drained by a priority flood from its way out, up a key that falls towards it, rises towards the higher
			// ground and wanders: every node drains into the one it was reached from (no loops, whatever the key).
			TArray<float> Key;
			Key.SetNumUninitialized(Num);
			TArray<uint8> Got;
			Got.SetNumZeroed(Num);
			Q.Reset();
			for (int32 C = 0; C < Num; ++C)
			{
				if (!IsFlat[C])
				{
					continue;
				}
				const double Wx = (G0.X + C % W + 0.5) * NodeM, Wy = (G0.Y + C / W + 0.5) * NodeM;
				Key[C] = 2.f * DLow[C] - FMath::Min(DHigh[C], 40.f) + 5.f * Noise.Noise2(Wx / 1100.0 + 57.3, Wy / 1100.0 - 21.9);
				if (ExitOf[C] >= 0)
				{
					Rcv[C] = ExitOf[C];
					Got[C] = 1;
					Q.HeapPush({ Key[C], C });
				}
			}
			while (Q.Num() > 0)
			{
				FDist Top;
				Q.HeapPop(Top, EAllowShrinking::No);
				const int32 X = Top.I % W, Y = Top.I / W;
				for (int32 k = 0; k < 8; ++k)
				{
					const int32 Nx = X + DX[k], Ny = Y + DY[k];
					if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
					{
						continue;
					}
					const int32 Ni = Ny * W + Nx;
					if (IsFlat[Ni] && !Got[Ni] && F[Ni] == F[Top.I])
					{
						Got[Ni] = 1;
						Rcv[Ni] = Top.I;
						Key[Ni] = FMath::Max(Key[Ni], Top.D + 1e-3f);
						Q.HeapPush({ Key[Ni], Ni });
					}
				}
			}
		}
		// An order with every node after the one it drains into (from the outlets up), then how much land drains through
		// each (rain weighted, km2).
		TArray<int32> First, Donors, Next;
		First.Init(0, Num + 1);
		for (int32 C = 0; C < Num; ++C)
		{
			if (Done[C] && Land[C] && Rcv[C] >= 0)
			{
				First[Rcv[C] + 1]++;
			}
		}
		for (int32 i = 0; i < Num; ++i)
		{
			First[i + 1] += First[i];
		}
		Donors.SetNumUninitialized(First[Num]);
		Next = First;
		for (int32 C = 0; C < Num; ++C)
		{
			if (Done[C] && Land[C] && Rcv[C] >= 0)
			{
				Donors[Next[Rcv[C]]++] = C;
			}
		}
		const int32 Expect = Order.Num();
		Order.Reset();
		for (const int32 i : Outlets)
		{
			Order.Add(i);
		}
		for (int32 q = 0; q < Order.Num(); ++q)
		{
			const int32 C = Order[q];
			for (int32 d = First[C]; d < First[C + 1]; ++d)
			{
				Order.Add(Donors[d]);
			}
		}
		if (Order.Num() == Expect)
		{
			for (int32 i = 0; i < Num; ++i)
			{
				Area[i] = Land[i] ? Rain[i] * float(CellKm2) : 0.f;
			}
			for (int32 k = Order.Num() - 1; k >= 0; --k)
			{
				const int32 C = Order[k];
				if (Land[C] && Rcv[C] >= 0)
				{
					Area[Rcv[C]] += Area[C];
				}
			}
		}
		else
		{
			// (A loop: never expected. The flood's own way across the flats instead.)
			UE_LOG(LogProcLand, Warning, TEXT("Tile %d,%d: drainage across the flats reached %d of %d nodes; using the flood's order"), T.Key.X, T.Key.Y, Order.Num(), Expect);
			Flood(true);
			Route();
		}
	}

	// The height change, as the ground will have it between the nodes (the smooth blend of it, at each node).
	TArray<float> Dl;
	Dl.SetNumUninitialized(Num);
	for (int32 i = 0; i < Num; ++i)
	{
		Dl[i] = Land[i] ? H[i] - H0[i] : 0.f;
	}
	// (That blend rounds things off: in the mountains, sharpened first by as much, so the ridges stay crests.)
	{
		TArray<float> Sharp = Dl;
		for (int32 Y = 1; Y < W - 1; ++Y)
		{
			for (int32 X = 1; X < W - 1; ++X)
			{
				const int32 i = Y * W + X;
				if (Streams[i] > 0.f)
				{
					const float Blend = (16.f * Dl[i] + 4.f * (Dl[i - 1] + Dl[i + 1] + Dl[i - W] + Dl[i + W]) + Dl[i - W - 1] + Dl[i - W + 1] + Dl[i + W - 1] + Dl[i + W + 1]) / 36.f;
					Sharp[i] = Dl[i] + 0.85f * (Dl[i] - Blend);
				}
			}
		}
		Dl = MoveTemp(Sharp);
	}
	TArray<float> Tmp;
	Tmp.SetNumUninitialized(Num);
	for (int32 Y = 0; Y < W; ++Y)
	{
		for (int32 X = 0; X < W; ++X)
		{
			const int32 i = Y * W + X;
			Tmp[i] = (Dl[Y * W + FMath::Max(X - 1, 0)] + 4.f * Dl[i] + Dl[Y * W + FMath::Min(X + 1, W - 1)]) / 6.f;
		}
	}
	TArray<float> Hs;
	Hs.SetNumUninitialized(Num);
	for (int32 Y = 0; Y < W; ++Y)
	{
		for (int32 X = 0; X < W; ++X)
		{
			const int32 i = Y * W + X;
			Hs[i] = H0[i] + (Tmp[FMath::Max(Y - 1, 0) * W + X] + 4.f * Tmp[i] + Tmp[FMath::Min(Y + 1, W - 1) * W + X]) / 6.f;
		}
	}

	// Lakes: hollows over a metre deep where it rains enough, that don't run off the window's edge.
	TArray<int32> LakeId;
	LakeId.Init(-1, Num);
	TArray<float> LakeLevels;
	{
		TArray<int32> Stack, Members;
		for (int32 s = 0; s < Num; ++s)
		{
			if (!Land[s] || LakeId[s] != -1 || Flat[s] - H[s] < 0.25f)
			{
				continue;
			}
			// One hollow (4-connected nodes under its spill level).
			Members.Reset();
			Stack.Reset();
			Stack.Add(s);
			LakeId[s] = -2;
			float MaxDepth = 0.f;
			double RainSum = 0.0;
			bool bEdge = false;
			while (Stack.Num() > 0)
			{
				const int32 C = Stack.Pop(EAllowShrinking::No);
				Members.Add(C);
				MaxDepth = FMath::Max(MaxDepth, Flat[C] - H[C]);
				RainSum += Rain[C];
				const int32 X = C % W, Y = C / W;
				bEdge |= X == 0 || Y == 0 || X == W - 1 || Y == W - 1;
				for (int32 k = 0; k < 4; ++k)
				{
					const int32 Nx = X + DX[k], Ny = Y + DY[k];
					if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
					{
						continue;
					}
					const int32 Ni = Ny * W + Nx;
					if (Land[Ni] && LakeId[Ni] == -1 && Flat[Ni] - H[Ni] >= 0.25f)
					{
						LakeId[Ni] = -2;
						Stack.Add(Ni);
					}
				}
			}
			const bool bLake = MaxDepth >= 1.f && !bEdge && RainSum / Members.Num() >= 0.35;
			const int32 Id = bLake ? LakeLevels.Add(Flat[s]) : -3;
			for (int32 C : Members)
			{
				LakeId[C] = Id;
			}
		}
	}

	// The rivers. Every node enough land drains through (and not in a lake) starts a stretch to the node it runs into. Their
	// lines are found in turn: each node moved across the flow to the lowest ground near it, the lattice's zigzag smoothed
	// out along the river; a smooth curve through the nodes, its points again moved to the lowest ground across it; the
	// water's surface along it, never higher than the ground beside it less the bank and never higher than upstream (so it
	// only runs downhill; a lake's water is level, at its spill); then the meanders on the gentle ground, their swing
	// carried on down each river from its source. (All of it from the window's drainage and worn land and from world
	// positions: the same in every tile that sees a river, so it runs on unbroken from tile to tile.)
	const float RiverArea = float(RiverStartKm2);
	TArray<int32> MainDonor;
	MainDonor.Init(-1, Num);
	for (const int32 C : Order)
	{
		const int32 R = Land[C] && Area[C] >= RiverArea ? Rcv[C] : -1;
		if (R >= 0 && (MainDonor[R] < 0 || Area[C] > Area[MainDonor[R]]))
		{
			MainDonor[R] = C;
		}
	}
	// (Slots from the tops down: a river's stretch after every stretch above it.)
	// (Where a lake runs over, its last node starts a stretch too: the river comes out of the lake itself.)
	TArray<int32> SlotOf, SlotNode;
	SlotOf.Init(-1, Num);
	for (int32 k = Order.Num() - 1; k >= 0; --k)
	{
		const int32 C = Order[k];
		if (Land[C] && Rcv[C] >= 0 && Area[C] >= RiverArea && (LakeId[C] < 0 || LakeId[Rcv[C]] != LakeId[C]))
		{
			SlotOf[C] = SlotNode.Add(C);
		}
	}
	const int32 NumSlots = SlotNode.Num();
	auto NodePos = [&](int32 i) -> FVector2D
	{
		const int32 X = i % W, Y = i / W;
		const uint32 Hh = FProcNoise::Hash(Seed, uint32(G0.X + X), uint32(G0.Y + Y), 0x51E7u);
		const double Jx = (FProcNoise::HashToUnit(Hh) - 0.5) * 0.4 * NodeM;
		const double Jy = (FProcNoise::HashToUnit(Hh * 2654435761u + 7u) - 0.5) * 0.4 * NodeM;
		return FVector2D((X - N + 0.5) * NodeM + Jx, (Y - N + 0.5) * NodeM + Jy);
	};
	auto WorldOf = [&](int32 i) { return FVector2D((G0.X + i % W + 0.5) * NodeM, (G0.Y + i / W + 0.5) * NodeM); };
	// The ground (m) at a point (m from the tile's corner): the worn land, as the tile's smooth blend will give it.
	TArray<float> HB;
	HB.SetNumUninitialized(Num);
	for (int32 i = 0; i < Num; ++i)
	{
		HB[i] = H0[i] + Dl[i];
	}
	auto Ground = [&](const FVector2D& P) { return FTaps(P.X / NodeM - 0.5 + N, P.Y / NodeM - 0.5 + N).Eval(HB, W); };
	// The ground the river really runs over there. In the mountains (C: the node it is by) the land between the nodes lies
	// well off their smooth blend, tens of metres under it in the sharpest valleys, and water at the blend's level would hang
	// in the air: the land itself is asked there. (Elsewhere the two are within a metre or two, and the blend far cheaper.)
	auto RealGround = [&](const FVector2D& P, int32 C) -> double
	{
		const int32 Tx = FMath::FloorToInt32(P.X / TileM), Ty = FMath::FloorToInt32(P.Y / TileM);
		if (Streams[C] <= 0.f || FMath::Abs(Tx) > 1 || FMath::Abs(Ty) > 1)
		{
			return FMath::Max(Ground(P), 0.05);
		}
		const double Xm = T.X0 + P.X, Ym = T.Y0 + P.Y;
		const double Over = double(Gen.RawLandness(Xm, Ym)) - Gen.Threshold;
		if (Over <= 0.0)
		{
			return FMath::Max(Ground(P), 0.05);
		}
		const FProcDetailScope Fine(0.0); // (whoever asked for the tile, and however coarsely)
		FProcWorldGenerator::FLandEval E;
		const FProcLandTile* At = Around[(Ty + 1) * 3 + Tx + 1].Get();
		Gen.EvalLand(Xm, Ym, Over / Gen.LandScale, E, At ? At : &T);
		// (The valleys fade out over the beach, and dry land is never under the sea: as FProcWorldGenerator::LandHeightM has it.)
		return FMath::Max(E.MacroM + FTaps(P.X / NodeM - 0.5 + N, P.Y / NodeM - 0.5 + N).Eval(Dl, W) * SmoothStep(0.0, 0.03, E.S), 0.05);
	};
	// Where the ground is lowest across a line through P (m to the side, Count points over +-Range): chosen softly (a small
	// change in the ground moves it only a little) and drawn a little to the middle.
	auto LowestAcross = [&](const FVector2D& P, const FVector2D& Across, double Range, int32 Count)
	{
		double G[16], O[16];
		double Low = 1e30;
		for (int32 j = 0; j < Count; ++j)
		{
			O[j] = Range * (2.0 * j / (Count - 1) - 1.0);
			G[j] = Ground(P + Across * O[j]) + 7e-4 * O[j] * O[j];
			Low = FMath::Min(Low, G[j]);
		}
		double Sw = 0.0, So = 0.0;
		for (int32 j = 0; j < Count; ++j)
		{
			const double Wt = FMath::Exp((Low - G[j]) / 0.12);
			Sw += Wt;
			So += Wt * O[j];
		}
		return So / Sw;
	};
	auto LeftOf = [](const FVector2D& V)
	{
		const FVector2D U = V.GetSafeNormal();
		return FVector2D(-U.Y, U.X);
	};

	// The nodes, the lattice's zigzag smoothed out along each river (LP: the same whatever the ground), then moved to the
	// lowest ground across the flow (up to 30 m; as smoothly) - but never so far that a river's nodes pass each other along
	// it and its line doubles back.
	TArray<FVector2D> LP, RP, Moved, Before;
	LP.SetNumUninitialized(NumSlots);
	Moved.SetNumUninitialized(NumSlots);
	for (int32 s = 0; s < NumSlots; ++s)
	{
		const int32 C = SlotNode[s];
		LP[s] = NodePos(C);
		const FVector2D Across = LeftOf(NodePos(Rcv[C]) - NodePos(MainDonor[C] >= 0 ? MainDonor[C] : C));
		Moved[s] = LakeId[C] >= 0 ? FVector2D::ZeroVector : Across * LowestAcross(LP[s], Across, 30.0, 9);
	}
	for (TArray<FVector2D>* Which : { &LP, &Moved })
	{
		TArray<FVector2D>& V = *Which;
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			Before = V;
			for (int32 s = 0; s < NumSlots; ++s)
			{
				const int32 C = SlotNode[s], D = MainDonor[C], R = Rcv[C];
				if (LakeId[C] < 0 && D >= 0 && SlotOf[D] >= 0 && SlotOf[R] >= 0 && MainDonor[R] == C)
				{
					V[s] = Before[SlotOf[D]] * 0.25 + Before[s] * 0.5 + Before[SlotOf[R]] * 0.25;
				}
			}
		}
	}
	TArray<uint8> Passing;
	for (int32 Pass = 0; Pass < 5; ++Pass)
	{
		Passing.Init(0, NumSlots);
		for (int32 s = 0; s < NumSlots; ++s)
		{
			const int32 Rs = SlotOf[Rcv[SlotNode[s]]];
			const FVector2D On = (Rs >= 0 ? LP[Rs] : NodePos(Rcv[SlotNode[s]])) - LP[s];
			const FVector2D Shifted = On + (Rs >= 0 ? Moved[Rs] : FVector2D::ZeroVector) - Moved[s];
			if ((Shifted | On) < 0.55 * On.SizeSquared())
			{
				Passing[s] = 1;
				if (Rs >= 0)
				{
					Passing[Rs] = 1;
				}
			}
		}
		for (int32 s = 0; s < NumSlots; ++s)
		{
			if (Passing[s])
			{
				Moved[s] *= 0.5;
			}
		}
	}
	RP = LP;
	for (int32 s = 0; s < NumSlots; ++s)
	{
		RP[s] += Moved[s];
	}
	auto RPos = [&](int32 i) { return SlotOf[i] >= 0 ? RP[SlotOf[i]] : NodePos(i); };

	// Each stretch's line: a smooth curve through the nodes (Catmull-Rom), its three inner points moved to the lowest ground
	// across it (up to a tenth of its length, smoothed: no sharp corners).
	struct FAxis
	{
		FVector2D P[5];
		FVector2D T0, T4;   // the way it runs at its ends
		double LenU = 0.0;  // node to node (m), before they were moved (the same in every tile, whatever the ground)
		double Rbend = 1e9; // the radius of its tightest bend (m)
		float Wl[5] = { 0, 0, 0, 0, 0 };
	};
	auto Turn = [](const FVector2D& A, const FVector2D& B) { return FMath::Acos(FMath::Clamp(A.GetSafeNormal() | B.GetSafeNormal(), -1.0, 1.0)); };
	TArray<FAxis> Ax;
	Ax.SetNum(NumSlots);
	for (int32 s = 0; s < NumSlots; ++s)
	{
		const int32 C = SlotNode[s], R = Rcv[C];
		FAxis& A = Ax[s];
		const FVector2D P1 = RP[s], P2 = RPos(R);
		const FVector2D P0 = MainDonor[C] >= 0 ? RPos(MainDonor[C]) : P1 * 2.0 - P2;
		const FVector2D P3 = SlotOf[R] >= 0 ? RPos(Rcv[R]) : P2 * 2.0 - P1;
		A.LenU = FVector2D::Distance(LP[s], SlotOf[R] >= 0 ? LP[SlotOf[R]] : NodePos(R));
		A.T0 = P2 - P0;
		A.T4 = P3 - P1;
		const FVector2D K1 = P2 - P0, K2 = P0 * 2.0 - P1 * 5.0 + P2 * 4.0 - P3, K3 = P1 * 3.0 - P0 - P2 * 3.0 + P3;
		FVector2D Across[5];
		double Off[5] = { 0.0, 0.0, 0.0, 0.0, 0.0 };
		for (int32 p = 0; p < 5; ++p)
		{
			const double t = p * 0.25;
			A.P[p] = (P1 * 2.0 + K1 * t + K2 * (t * t) + K3 * (t * t * t)) * 0.5;
			Across[p] = LeftOf(K1 + K2 * (2.0 * t) + K3 * (3.0 * t * t));
			if (p > 0 && p < 4 && LakeId[C] < 0)
			{
				const double Most = (p == 2 ? 0.12 : 0.08) * FVector2D::Distance(P1, P2);
				Off[p] = FMath::Clamp(LowestAcross(A.P[p], Across[p], 15.0, 7), -Most, Most);
			}
		}
		for (int32 p = 1; p < 4; ++p)
		{
			A.P[p] += Across[p] * (0.15 * Off[p - 1] + 0.7 * Off[p] + 0.15 * Off[p + 1]);
		}
		// Its tightest bend, from the turn at each inner point (and at its ends, half the turn into the next stretch).
		double Len[4];
		for (int32 p = 0; p < 4; ++p)
		{
			Len[p] = FMath::Max(FVector2D::Distance(A.P[p], A.P[p + 1]), 0.1);
		}
		A.Rbend = FMath::Min(Len[0] / FMath::Max(2.0 * Turn(A.T0, A.P[1] - A.P[0]), 1e-4), Len[3] / FMath::Max(2.0 * Turn(A.P[4] - A.P[3], A.T4), 1e-4));
		for (int32 p = 1; p < 4; ++p)
		{
			A.Rbend = FMath::Min(A.Rbend, 0.5 * (Len[p - 1] + Len[p]) / FMath::Max(Turn(A.P[p] - A.P[p - 1], A.P[p + 1] - A.P[p]), 1e-4));
		}
	}

	// The water's surface, from the tops down.
	TArray<float> WMin;
	WMin.Init(1e9f, Num);
	for (int32 k = Order.Num() - 1; k >= 0; --k)
	{
		const int32 C = Order[k];
		if (!Land[C])
		{
			continue;
		}
		const int32 R = Rcv[C];
		if (LakeId[C] >= 0)
		{
			if (SlotOf[C] >= 0)
			{
				// (Out of the lake: from its level, evenly down to where the river goes on.)
				FAxis& A = Ax[SlotOf[C]];
				const float Level = LakeLevels[LakeId[C]];
				FProcRiverSeg Sz;
				Sz.Width = RiverWidth(Area[C]);
				const float End = !Land[R] ? -1.f : LakeId[R] >= 0 ? LakeLevels[LakeId[R]] : float(Ground(A.P[4])) - Sz.BankH();
				for (int32 p = 0; p < 5; ++p)
				{
					A.Wl[p] = FMath::Lerp(Level, FMath::Min(End, Level), p * 0.25f);
				}
				WMin[R] = FMath::Min(WMin[R], A.Wl[4]);
			}
			else if (R >= 0)
			{
				WMin[R] = FMath::Min(WMin[R], LakeLevels[LakeId[C]]);
			}
			continue;
		}
		if (SlotOf[C] < 0)
		{
			continue;
		}
		FAxis& A = Ax[SlotOf[C]];
		FProcRiverSeg Sz;
		Sz.Width = RiverWidth(Area[C]);
		const float BankH = Sz.BankH();
		A.Wl[0] = FMath::Min(float(RealGround(A.P[0], C)) - BankH, WMin[C]);
		for (int32 p = 1; p < 5; ++p)
		{
			A.Wl[p] = FMath::Min(A.Wl[p - 1], float(p < 4 ? RealGround(A.P[p], C) : RealGround(A.P[p], R)) - BankH);
		}
		if (!Land[R])
		{
			A.Wl[4] = FMath::Min(A.Wl[4], -1.0f); // (under the sea at low tide)
		}
		WMin[R] = FMath::Min(WMin[R], A.Wl[4]);
	}

	// The meanders: a wavelength of about 12 widths, swinging about 3 widths to either side where the water falls least (a
	// few loops twice that), less as it steepens and none from a 2% fall; no bend tighter than about twice the width (the
	// wavelength sees to that), the swing kept within the valley's own bends and clear of the rivers beside it.
	const FMeanderTable& Mt = Meander();
	TArray<float> Lam, Om;
	Lam.SetNumUninitialized(NumSlots);
	Om.SetNumUninitialized(NumSlots);
	for (int32 s = 0; s < NumSlots; ++s)
	{
		const int32 C = SlotNode[s], R = Rcv[C];
		const double Wd = RiverWidth(Area[C]);
		const FVector2D Wp = WorldOf(C);
		Lam[s] = float(MeanderWidths * Wd * (1.0 + 0.06 * Noise.Noise2(Wp.X / 1700.0 + 31.7, Wp.Y / 1700.0 - 8.9)));
		// (The water's fall from the stretch above to the end of this one.)
		const int32 Ds = MainDonor[C] >= 0 ? SlotOf[MainDonor[C]] : -1;
		const double Top = Ds >= 0 ? Ax[Ds].Wl[0] : Ax[s].Wl[0];
		const double Run = FVector2D::Distance(Ds >= 0 ? Ax[Ds].P[0] : Ax[s].P[0], RPos(R));
		const double Fall = FMath::Max(Top - double(Ax[s].Wl[4]), 0.0) / FMath::Max(Run, 1.0);
		const double Wander = 0.8 + 0.1 * (1.0 + FMath::Clamp(double(Noise.Noise2(Wp.X / 2300.0 - 17.1, Wp.Y / 2300.0 + 4.4)), -1.0, 1.0));
		// (Out of a lake it starts straight.)
		Om[s] = LakeId[C] >= 0 ? 0.f : float(OmegaMax * (1.0 - SmoothStep(0.002, 0.02, Fall)) * Wander);
	}
	for (int32 s = 0; s < NumSlots; ++s)
	{
		const int32 C = SlotNode[s], R = Rcv[C], D = MainDonor[C];
		const int32 Ds = D >= 0 ? SlotOf[D] : -1;
		double Most = FMath::Min(0.3 * Ax[s].Rbend, 260.0); // (no further than the tiles beside it look: SegPad)
		if (Ds >= 0)
		{
			Most = FMath::Min(Most, 0.3 * Ax[Ds].Rbend);
		}
		const double Ws = RiverWidth(Area[C]);
		const double NearS = 0.5 * Ws + FMath::Max(1.0, 0.4 * Ws);
		const double Natural = Lam[s] * Mt.SwingOf(Om[s]);
		if (Natural > 8.0)
		{
			// Clear of the other rivers near it (not those it runs on from or into, nor the streams joining it here: they bend
			// into its channel), sharing the room between them by their widths.
			const int32 DD = D >= 0 ? MainDonor[D] : -1, RR = SlotOf[R] >= 0 ? Rcv[R] : -1;
			const int32 Cx = C % W, Cy = C / W;
			const int32 Rn = FMath::Clamp(FMath::CeilToInt32((2.0 * Natural + 2.0 * NearS + 20.0) / NodeM), 1, 3);
			for (int32 Dy = -Rn; Dy <= Rn; ++Dy)
			{
				for (int32 Dx = -Rn; Dx <= Rn; ++Dx)
				{
					const int32 Nx = Cx + Dx, Ny = Cy + Dy;
					if (Nx < 0 || Ny < 0 || Nx >= W || Ny >= W)
					{
						continue;
					}
					const int32 Ni = Ny * W + Nx;
					const int32 t = SlotOf[Ni];
					if (t < 0 || Ni == C || Ni == D || Ni == DD || Ni == R || Ni == RR || Rcv[Ni] == C || Rcv[Ni] == R)
					{
						continue;
					}
					double Dmin = 1e30;
					for (int32 i = 0; i < 5; ++i)
					{
						for (int32 j = 0; j < 5; ++j)
						{
							Dmin = FMath::Min(Dmin, FVector2D::DistSquared(Ax[s].P[i], Ax[t].P[j]));
						}
					}
					const double Wt = RiverWidth(Area[Ni]);
					const double NearT = 0.5 * Wt + FMath::Max(1.0, 0.4 * Wt);
					Most = FMath::Min(Most, FMath::Max(FMath::Sqrt(Dmin) - NearS - NearT - 5.0, 0.0) * Ws / (Ws + Wt));
				}
			}
		}
		Om[s] = float(FMath::Min(double(Om[s]), Mt.OmegaForSwing(Most / Lam[s])));
	}
	// The water's surface again, from the outlets up: a stream meets its river at the river's own level, and a side stream
	// comes down to it under the ground the bigger river's floodplain and valley sides leave there (or it would hang in the
	// air over them).
	for (const int32 C : Order)
	{
		const int32 s = SlotOf[C];
		const int32 Rs = s >= 0 ? SlotOf[Rcv[C]] : -1;
		if (Rs < 0)
		{
			continue;
		}
		FAxis& A = Ax[s];
		const float Meets = Ax[Rs].Wl[0];
		if (LakeId[C] >= 0)
		{
			const float Level = A.Wl[0];
			for (int32 p = 1; p < 5; ++p)
			{
				A.Wl[p] = FMath::Lerp(Level, FMath::Min(A.Wl[4], FMath::Min(Meets, Level)), p * 0.25f);
			}
			continue;
		}
		FProcRiverSeg Own;
		Own.Width = RiverWidth(Area[C]);
		const int32 R = Rcv[C], D = MainDonor[R];
		for (const int32 t : { Rs, SlotOf[R] >= 0 && Rcv[R] >= 0 ? SlotOf[Rcv[R]] : -1, D >= 0 && D != C ? SlotOf[D] : -1 })
		{
			if (D == C || t < 0 || LakeId[SlotNode[t]] >= 0)
			{
				continue; // (the main river itself runs on as steeply as the ground does)
			}
			const FAxis& B = Ax[t];
			FProcRiverSeg Big;
			Big.Width = RiverWidth(Area[SlotNode[t]]);
			if (Big.Width < Own.Width)
			{
				continue;
			}
			const double Belt = Lam[t] * Mt.SwingOf(Om[t]) + Big.Half() + Big.BankW(), Valley = Big.ValleyReach();
			for (int32 p = 0; p < 5; ++p)
			{
				double Best = 1e30, Water = 0.0;
				for (int32 q = 0; q < 4; ++q)
				{
					const FVector2D Chord = B.P[q + 1] - B.P[q];
					const double At = FMath::Clamp(((A.P[p] - B.P[q]) | Chord) / FMath::Max(Chord.SizeSquared(), 1e-6), 0.0, 1.0);
					const double D2 = FVector2D::DistSquared(A.P[p], B.P[q] + Chord * At);
					if (D2 < Best)
					{
						Best = D2;
						Water = FMath::Lerp(double(B.Wl[q]), double(B.Wl[q + 1]), At);
					}
				}
				const double Under = Water + Big.BankH() + ValleySide(FMath::Max(FMath::Sqrt(Best) - Belt, 0.0), Valley) - Own.BankH();
				A.Wl[p] = FMath::Min(A.Wl[p], FMath::Max(float(Under), Meets));
			}
		}
		A.Wl[4] = FMath::Min(A.Wl[4], Meets);
		for (int32 p = 1; p < 5; ++p)
		{
			A.Wl[p] = FMath::Min(A.Wl[p], A.Wl[p - 1]);
		}
	}

	// Where each stretch is in its swing (loops): carried on from the stretch above along the main branch, from a hashed
	// start at a source.
	TArray<double> Ph, PhEnd;
	Ph.SetNumUninitialized(NumSlots);
	PhEnd.SetNumUninitialized(NumSlots);
	for (int32 s = 0; s < NumSlots; ++s)
	{
		const int32 C = SlotNode[s], R = Rcv[C], D = MainDonor[C];
		if (D >= 0 && SlotOf[D] >= 0)
		{
			const double From = PhEnd[SlotOf[D]] / SwingLoops;
			Ph[s] = (From - FMath::FloorToDouble(From)) * SwingLoops;
		}
		else
		{
			Ph[s] = SwingLoops * FProcNoise::HashToUnit(FProcNoise::Hash(Seed, uint32(G0.X + C % W), uint32(G0.Y + C / W), 0x9B3Du));
		}
		const double LamR = SlotOf[R] >= 0 && MainDonor[R] == C ? Lam[SlotOf[R]] : Lam[s];
		PhEnd[s] = Ph[s] + Ax[s].LenU * 0.5 * (1.0 / Lam[s] + 1.0 / LamR);
	}

	// The stretches the tile keeps: those that start in it or near enough to reach into it.
	for (int32 s = 0; s < NumSlots; ++s)
	{
		const int32 C = SlotNode[s], R = Rcv[C];
		const int32 X = C % W, Y = C / W;
		if (X < N - SegPad || Y < N - SegPad || X >= 2 * N + SegPad || Y >= 2 * N + SegPad)
		{
			continue;
		}
		const FAxis& A = Ax[s];
		FProcRiverSeg S;
		S.Width = RiverWidth(Area[C]);
		S.Depth = RiverDepth(Area[C]);
		S.AreaKm2 = Area[C];
		S.NodeX = G0.X + X;
		S.NodeY = G0.Y + Y;
		S.ToX = G0.X + R % W;
		S.ToY = G0.Y + R / W;
		for (int32 p = 0; p < 5; ++p)
		{
			S.P[p] = FVector2f(A.P[p]);
			S.Wl[p] = A.Wl[p];
			S.Cum[p] = p == 0 ? 0.f : S.Cum[p - 1] + FVector2f::Distance(S.P[p - 1], S.P[p]);
		}
		S.Nrm[0] = FVector2f(LeftOf(A.T0));
		S.Nrm[4] = FVector2f(LeftOf(A.T4));
		for (int32 p = 1; p < 4; ++p)
		{
			S.Nrm[p] = FVector2f(LeftOf(A.P[p + 1] - A.P[p - 1]));
		}
		if (!Land[R])
		{
			S.Flags |= FProcRiverSeg::FlagIntoSea;
		}
		else if (LakeId[R] >= 0)
		{
			S.Flags |= FProcRiverSeg::FlagIntoLake;
		}
		if (LakeId[C] >= 0)
		{
			S.Flags |= FProcRiverSeg::FlagOutOfLake;
		}
		if (MainDonor[C] >= 0 && SlotOf[MainDonor[C]] >= 0)
		{
			S.Flags |= FProcRiverSeg::FlagRunsOn;
		}
		// Its meanders: at its end, those of the stretch it runs on into.
		const int32 Rs = SlotOf[R];
		const bool bMain = Rs >= 0 && MainDonor[R] == C;
		S.Phase[0] = float(Ph[s]);
		S.Phase[1] = float(PhEnd[s]);
		S.Lambda[0] = Lam[s];
		S.Omega[0] = Om[s];
		S.Lambda[1] = bMain ? Lam[Rs] : Lam[s];
		S.Omega[1] = bMain ? Om[Rs] : Om[s];
		double Swing = FMath::Max(S.Lambda[0] * Mt.SwingOf(S.Omega[0]), S.Lambda[1] * Mt.SwingOf(S.Omega[1]));
		if (Rs >= 0 && !bMain)
		{
			// A side stream: it bends into the main river's channel where it meets it.
			double Xr = 0.0, Yr = 0.0;
			if (Om[Rs] > 0.f)
			{
				Mt.Offset(Ph[Rs], Om[Rs], Xr, Yr);
				Xr *= Lam[Rs];
				Yr *= Lam[Rs];
			}
			if (Om[s] > 0.f || FMath::Abs(Xr) + FMath::Abs(Yr) > 0.05)
			{
				const FVector2D Left = LeftOf(Ax[Rs].T0);
				S.Join = FVector2f(FVector2D(Left.Y, -Left.X) * Xr + Left * Yr);
				const double Bend = FMath::Max(0.6 * Lam[s], 1.5 * FMath::Abs(Yr));
				S.JoinFrom = float(FMath::Clamp(1.0 - Bend / FMath::Max(double(S.Cum[4]), 1.0), 0.0, 0.95));
				Swing = FMath::Max(Swing, double(S.Join.Size()));
			}
		}
		S.Belt = float(Swing) + S.Half() + S.BankW();
		S.Reach = S.ChannelReach();

		// Now and then an oxbow lake beside a river in wide loops: an old loop it has cut off, just outside a bend.
		if (S.Omega[0] >= 0.75 * OmegaMax && S.Omega[1] >= 0.75 * OmegaMax && S.Width >= 4.f && S.Width <= 30.f && S.JoinFrom >= 1.f
			&& FProcNoise::HashToUnit(FProcNoise::Hash(Seed, uint32(S.NodeX), uint32(S.NodeY), 0x0B0Bu)) < 0.2)
		{
			// The bend: where the channel swings furthest in the middle of the stretch.
			double BestY = 0.0, BestU = 0.5;
			int32 BestJ = 0;
			for (int32 j = 0; j <= 24; ++j)
			{
				const double U = 0.15 + 0.7 * j / 24.0;
				double Xc = 0.0, Yc = 0.0;
				Mt.Offset(FMath::Lerp(double(S.Phase[0]), double(S.Phase[1]), U), FMath::Lerp(double(S.Omega[0]), double(S.Omega[1]), U), Xc, Yc);
				Yc *= FMath::Lerp(double(S.Lambda[0]), double(S.Lambda[1]), U);
				if (FMath::Abs(Yc) > FMath::Abs(BestY))
				{
					BestY = Yc;
					BestU = U;
					BestJ = j;
				}
			}
			const double Along = BestU * S.Cum[4];
			int32 p = 0;
			while (p < 3 && Along > S.Cum[p + 1])
			{
				++p;
			}
			const double Fp = (Along - S.Cum[p]) / FMath::Max(double(S.Cum[p + 1] - S.Cum[p]), 1e-6);
			const FVector2D Ap = FMath::Lerp(FVector2D(S.P[p]), FVector2D(S.P[p + 1]), Fp);
			const FVector2D Np = FMath::Lerp(FVector2D(S.Nrm[p]), FVector2D(S.Nrm[p + 1]), Fp).GetSafeNormal() * (BestY >= 0.0 ? 1.0 : -1.0);
			const double WlB = S.WaterAt(p, Fp);
			const double OxR = 2.3 * S.Width, HalfO = 0.45 * S.Width;
			const double Dc = 1.05 * FMath::Abs(BestY) + S.Half() + S.BankW() + 0.5 * S.Width + HalfO + OxR * FMath::Cos(double(FProcRiverSeg::OxGap));
			const FVector2D Oc = Ap + Np * Dc;
			// Only on open, level ground: no other river, lake or sea round it, the ground no more than a little over the banks.
			// (And only where the bend turns back in this stretch: further on it may swing out wider still, over the lake.)
			bool bClear = BestJ > 0 && BestJ < 24;
			const double Top = WlB + S.BankH() + 1.5;
			const double Rad = OxR + HalfO + 40.0;
			const int32 I0 = FMath::FloorToInt32((Oc.X - Rad) / NodeM) + N, I1 = FMath::FloorToInt32((Oc.X + Rad) / NodeM) + N;
			const int32 J0 = FMath::FloorToInt32((Oc.Y - Rad) / NodeM) + N, J1 = FMath::FloorToInt32((Oc.Y + Rad) / NodeM) + N;
			const int32 D = MainDonor[C], RR = Rs >= 0 ? Rcv[R] : -1;
			for (int32 j = J0; j <= J1 && bClear; ++j)
			{
				for (int32 i = I0; i <= I1 && bClear; ++i)
				{
					if (i < 0 || j < 0 || i >= W || j >= W)
					{
						bClear = false;
						continue;
					}
					const int32 Ni = j * W + i;
					bClear = Land[Ni] && LakeId[Ni] < 0 && (SlotOf[Ni] < 0 || Ni == C || Ni == R || Ni == D || Ni == RR);
				}
			}
			bClear = bClear && Ground(Oc) < Top;
			for (int32 k = 0; k < 8 && bClear; ++k)
			{
				const double An = k * PI / 4.0;
				bClear = Ground(Oc + FVector2D(FMath::Cos(An), FMath::Sin(An)) * OxR) < Top;
			}
			if (bClear)
			{
				S.OxC = FVector2f(Oc);
				S.OxR = float(OxR);
				S.OxHalfW = float(HalfO);
				S.OxOpen = float(FMath::Atan2(-Np.Y, -Np.X));
				S.OxLevel = float(WlB - 0.3);
				S.Reach = FMath::Max(S.Reach, float(Dc) + S.OxReach());
			}
		}

		S.BoxMin[0] = S.BoxMin[1] = 1e9f;
		S.BoxMax[0] = S.BoxMax[1] = -1e9f;
		for (const FVector2f& P : S.P)
		{
			S.BoxMin[0] = FMath::Min(S.BoxMin[0], P.X - S.Reach);
			S.BoxMin[1] = FMath::Min(S.BoxMin[1], P.Y - S.Reach);
			S.BoxMax[0] = FMath::Max(S.BoxMax[0], P.X + S.Reach);
			S.BoxMax[1] = FMath::Max(S.BoxMax[1], P.Y + S.Reach);
		}
		const int32 Index = T.Segs.Add(S);
		if (X >= N && X < 2 * N && Y >= N && Y < 2 * N)
		{
			T.OwnSegs.Add(Index);
			T.NumMouths += (S.Flags & FProcRiverSeg::FlagIntoSea) ? 1 : 0;
		}
	}

	// The tile's rasters (with their border).
	TSet<int32> LakesHere;
	for (int32 j = 0; j < MacN; ++j)
	{
		for (int32 i = 0; i < MacN; ++i)
		{
			const int32 Wi = (j - MacPad + N) * W + (i - MacPad + N);
			const int32 k = j * MacN + i;
			T.Erosion[k] = Dl[Wi];
			if (Streams[Wi] > 0.f)
			{
				// (Not along the streams: the ground there is the river's to shape.)
				float Most = 0.f;
				for (int32 q = -1; q <= 1; ++q)
				{
					for (int32 r = -1; r <= 1; ++r)
					{
						Most = FMath::Max(Most, Streams[Wi + q * W + r]);
					}
				}
				T.Crag[k] = uint8(FMath::Clamp(SmoothStep(0.0, 0.3, Uplift[Wi] * 0.01) * (1.0 - SmoothStep(0.1, 0.4, Most)), 0.0, 1.0) * 255.0 + 0.5);
			}
			if (LakeId[Wi] >= 0)
			{
				T.LakeMask[k] = 1;
				T.LakeLevel[k] = LakeLevels[LakeId[Wi]];
				if (i >= MacPad && j >= MacPad && i < MacPad + N && j < MacPad + N)
				{
					LakesHere.Add(LakeId[Wi]);
				}
			}
		}
	}
	T.NumLakes = LakesHere.Num();
	Index(T);
}

void FProcLandTiles::Index(FProcLandTile& T) const
{
	// For each 100 m cell of the tile, the river stretches that reach into it.
	constexpr int32 N = TileNodes;
	T.CellStart.Init(0, N * N + 1);
	auto Cells = [&](const FProcRiverSeg& S, TFunctionRef<void(int32)> Visit)
	{
		const int32 I0 = FMath::Clamp(FMath::FloorToInt32(S.BoxMin[0] / NodeM), 0, N - 1), I1 = FMath::Clamp(FMath::FloorToInt32(S.BoxMax[0] / NodeM), 0, N - 1);
		const int32 J0 = FMath::Clamp(FMath::FloorToInt32(S.BoxMin[1] / NodeM), 0, N - 1), J1 = FMath::Clamp(FMath::FloorToInt32(S.BoxMax[1] / NodeM), 0, N - 1);
		if (S.BoxMax[0] < 0.f || S.BoxMax[1] < 0.f || S.BoxMin[0] >= TileM || S.BoxMin[1] >= TileM)
		{
			return;
		}
		for (int32 j = J0; j <= J1; ++j)
		{
			for (int32 i = I0; i <= I1; ++i)
			{
				Visit(j * N + i);
			}
		}
	};
	for (const FProcRiverSeg& S : T.Segs)
	{
		Cells(S, [&](int32 c) { T.CellStart[c + 1]++; });
	}
	for (int32 c = 0; c < N * N; ++c)
	{
		T.CellStart[c + 1] += T.CellStart[c];
	}
	T.CellSegs.SetNumUninitialized(T.CellStart[N * N]);
	TArray<int32> Fill;
	Fill.SetNumZeroed(N * N);
	for (int32 s = 0; s < T.Segs.Num(); ++s)
	{
		Cells(T.Segs[s], [&](int32 c) { T.CellSegs[T.CellStart[c] + Fill[c]++] = s; });
	}
}

// ------------------------------------------------------------------------------------------------
// The water at a point
// ------------------------------------------------------------------------------------------------

namespace ProcLand
{
	/** The nearest point of a stretch's line: how far it is (m), the piece it is on, where along that (0..1; under 0: before its start). */
	FORCEINLINE double NearestOnSeg(const FProcRiverSeg& S, double Px, double Py, int32& OutPiece, double& OutFrac)
	{
		double Best = 1e30;
		for (int32 p = 0; p < 4; ++p)
		{
			const double Ax = S.P[p].X, Ay = S.P[p].Y;
			const double Bx = S.P[p + 1].X - Ax, By = S.P[p + 1].Y - Ay;
			const double L2 = FMath::Max(Bx * Bx + By * By, 1e-6);
			const double Raw = ((Px - Ax) * Bx + (Py - Ay) * By) / L2;
			const double t = FMath::Clamp(Raw, 0.0, 1.0);
			const double Qx = Ax + Bx * t, Qy = Ay + By * t;
			const double D2 = (Px - Qx) * (Px - Qx) + (Py - Qy) * (Py - Qy);
			if (D2 < Best)
			{
				Best = D2;
				OutPiece = p;
				OutFrac = p == 0 ? FMath::Min(Raw, 1.0) : t;
			}
		}
		return FMath::Sqrt(Best);
	}
}

void FProcLandTiles::ApplyWater(const FProcLandTile& T, double Xm, double Ym, double& H, FProcWaterAt& Out) const
{
	using namespace ProcLand;
	const double Lx = Xm - T.X0, Ly = Ym - T.Y0;
	// Lakes: below the level inside the outline, the shore raised a little above it just outside (so the water never shows
	// over low ground at its edge), smoothly.
	double OutOfLake = 1.0; // (a river running into or out of a lake has no banks in it)
	{
		const FTaps Tp(Lx / NodeM - 0.5 + MacPad, Ly / NodeM - 0.5 + MacPad);
		double Mask = 0.0, BestW = 0.0, Level = 0.0;
		for (int32 j = 0; j < 4; ++j)
		{
			const int32 Y = FMath::Clamp(Tp.J0 + j, 0, MacN - 1);
			for (int32 i = 0; i < 4; ++i)
			{
				const int32 X = FMath::Clamp(Tp.I0 + i, 0, MacN - 1);
				const float V = T.LakeMask[Y * MacN + X];
				if (V > 0.f)
				{
					const double Wt = Tp.Wx[i] * Tp.Wy[j];
					Mask += Wt * V;
					if (Wt > BestW)
					{
						BestW = Wt;
						Level = T.LakeLevel[Y * MacN + X];
					}
				}
			}
		}
		if (Mask > 0.0)
		{
			OutOfLake = 1.0 - SmoothStep(0.4, 0.55, Mask);
			const double Shore = Level + 6.0 * (0.5 - Mask);
			if (Mask >= 0.5)
			{
				H = FMath::Min(H, Shore);
				Out.Water = 1.f;
				Out.Lake = 1.f;
				Out.WaterZ = Level;
				Out.Bed = 1.f;
			}
			else
			{
				H = FMath::Lerp(H, FMath::Max(H, Shore), SmoothStep(0.0, 0.15, Mask));
				Out.Bed = FMath::Max(Out.Bed, float(SmoothStep(0.15, 0.5, Mask)));
				Out.Lake = FMath::Max(Out.Lake, float(SmoothStep(0.15, 0.5, Mask)) * 0.5f);
			}
		}
	}
	// Rivers. Each stretch near the point carves its bed and banks and levels its floodplain (cut down to just over its
	// water, filled up a little where the ground is lower), with the valley's sides beyond; its oxbow lake, if it has one,
	// likewise. What any of them fills never rises over what any other carves, so one river's floodplain never buries
	// another's bed, whichever comes first.
	const int32 Ci = FMath::FloorToInt32(Lx / NodeM), Cj = FMath::FloorToInt32(Ly / NodeM);
	if (Ci < 0 || Cj < 0 || Ci >= TileNodes || Cj >= TileNodes || T.CellStart.Num() == 0)
	{
		return;
	}
	const int32 Cell = Cj * TileNodes + Ci;
	const double MinFeature = FProcDetailScope::Current();
	constexpr int32 MaxCuts = 48;
	double Lift = H;
	double CutAt[MaxCuts], CutFade[MaxCuts];
	int32 NumCuts = 0;
	auto Shape = [&](double Fill, double Cut, double Fade)
	{
		Lift = FMath::Max(Lift, FMath::Lerp(H, FMath::Max(H, FMath::Min(Fill, Cut)), Fade));
		if (NumCuts < MaxCuts && Fade > 0.0)
		{
			CutAt[NumCuts] = Cut;
			CutFade[NumCuts] = Fade;
			++NumCuts;
		}
	};
	const FVector2D Pt(Lx, Ly);
	for (int32 n = T.CellStart[Cell]; n < T.CellStart[Cell + 1]; ++n)
	{
		const FProcRiverSeg& S = T.Segs[T.CellSegs[n]];
		if (Lx < S.BoxMin[0] || Ly < S.BoxMin[1] || Lx > S.BoxMax[0] || Ly > S.BoxMax[1])
		{
			continue;
		}
		const double Half = S.Half(), BankW = S.BankW(), BankH = S.BankH(), Valley = S.ValleyReach(), Near = Half + BankW;
		// (A river narrower than the ground's detail here is left to the valley it runs in.)
		if (S.Belt + Valley < MinFeature)
		{
			continue;
		}
		// (The true distance, round the ends too: the next stretch takes over there, and may turn off another way.)
		double Frac = 0.0;
		int32 Piece = 0;
		const double Dist = NearestOnSeg(S, Lx, Ly, Piece, Frac);
		if (Dist > S.Reach)
		{
			continue;
		}
		// (Before the start of a stretch that runs on from another, the ground is that one's to shape: this one's valley sides
		// would cut in under its water where it comes down steeply. A meander's loops may hang back over the start.)
		const bool bBefore = Frac < 0.0 && (S.Flags & FProcRiverSeg::FlagRunsOn) && !S.Winds();
		Frac = FMath::Max(Frac, 0.0);
		const double ChanReach = S.ChannelReach();
		if (Dist <= ChanReach && !bBefore)
		{
			const double WlAxis = S.WaterAt(Piece, Frac);
			// (Out to here from the channel its banks are filled up more, then the floodplain's own.)
			const double FillReach = Near + 3.0 + 0.5 * S.Width;
			double U = Dist, Wl = WlAxis;
			if (Dist < S.Belt - Near + FillReach + 1.0)
			{
				// The nearest point of the channel, from points along it round here.
				const double Along = S.Cum[Piece] + Frac * (S.Cum[Piece + 1] - S.Cum[Piece]);
				double Span = 1.2 * FillReach + 1.0 + FMath::Max(S.Lambda[0] * Meander().AheadOf(S.Omega[0]), S.Lambda[1] * Meander().AheadOf(S.Omega[1]));
				if (S.JoinFrom < 1.f && Along + Span + S.Join.Size() > S.JoinFrom * S.Cum[4])
				{
					Span += S.Join.Size(); // (where it bends into the main river, its channel may lie that far along its line)
				}
				const double A0 = FMath::Max(Along - Span, 0.0), A1 = FMath::Min(Along + Span, double(S.Cum[4]));
				const int32 Count = FMath::Clamp(FMath::CeilToInt32((A1 - A0) / ChannelStep(S)), 1, 96);
				int32 Pc = Piece;
				double WPrev = WlAxis;
				FVector2D Prev = ChannelAt(S, A0, Pc, WPrev);
				double Best = 1e30;
				for (int32 j = 1; j <= Count; ++j)
				{
					double WNext = WPrev;
					const FVector2D Cur = ChannelAt(S, FMath::Lerp(A0, A1, double(j) / Count), Pc, WNext);
					const FVector2D Chord = Cur - Prev;
					const double L2 = Chord.SizeSquared();
					const double t = L2 > 1e-12 ? FMath::Clamp(((Pt - Prev) | Chord) / L2, 0.0, 1.0) : 0.0;
					const double D2 = FVector2D::DistSquared(Pt, Prev + Chord * t);
					if (D2 < Best)
					{
						Best = D2;
						Wl = FMath::Lerp(WPrev, WNext, t);
					}
					Prev = Cur;
					WPrev = WNext;
				}
				U = FMath::Sqrt(Best);
			}
			else
			{
				U = FMath::Max(Dist - (S.Belt - Near), FillReach);
			}
			// The floodplain's level: just over the channel's own water near it, the valley line's further off.
			const double Out01 = SmoothStep(Near, FillReach, U);
			const double Top = FMath::Lerp(Wl, WlAxis, Out01) + BankH;
			const double V = FMath::Max(Dist - S.Belt, 0.0); // (out beyond the floodplain)
			// The bed (a rounded channel), the banks, the floodplain, then the valley's sides.
			double Cut;
			if (U < Half)
			{
				Cut = Wl - S.Depth * (1.0 - FMath::Square(U / Half));
			}
			else if (U < Near)
			{
				Cut = Wl + (Top - Wl) * SmoothStep(Half, Near, U);
			}
			else
			{
				Cut = Top;
			}
			Cut += ValleySide(V, Valley);
			// Where the ground beside it is lower than its banks it is filled up (most at the banks, so the water never
			// shows over low ground at its edge), sloping away beyond the floodplain.
			const double FillMost = FMath::Lerp(2.5 + 0.05 * S.Width, S.Winds() ? 1.5 + 0.05 * S.Width : 0.8, Out01);
			Shape(FMath::Min(Top - 0.5 * V, H + FillMost * OutOfLake), Cut, 1.0 - SmoothStep(0.75 * ChanReach, ChanReach, Dist));
			if (U < Half)
			{
				Out.Water = 1.f;
				Out.WaterZ = FMath::Max(Out.WaterZ, Wl);
			}
			Out.Bed = FMath::Max(Out.Bed, float(1.0 - SmoothStep(Half, Near, U)));
		}
		// Its oxbow lake: a ring of still water round OxC, open towards the river, on a level floor of its own.
		if (S.OxR > 0.f)
		{
			const FVector2D Do = Pt - FVector2D(S.OxC);
			const double Rr = Do.Size();
			if (Rr < S.OxReach())
			{
				double Ang = FMath::Atan2(Do.Y, Do.X) - S.OxOpen;
				Ang -= 2.0 * PI * FMath::RoundToDouble(Ang / (2.0 * PI));
				double Uo;
				if (FMath::Abs(Ang) > FProcRiverSeg::OxGap)
				{
					Uo = FMath::Abs(Rr - S.OxR);
				}
				else
				{
					// (Its ends: rounded.)
					const double E = S.OxOpen + (Ang >= 0.0 ? 1.0 : -1.0) * FProcRiverSeg::OxGap;
					Uo = FVector2D::Distance(Pt, FVector2D(S.OxC) + FVector2D(FMath::Cos(E), FMath::Sin(E)) * S.OxR);
				}
				const double HalfO = S.OxHalfW, NearO = S.OxNear(), ValleyO = S.OxValley();
				const double TopO = S.OxLevel + 0.3 + BankH;
				double Cut;
				if (Uo < HalfO)
				{
					Cut = S.OxLevel - 0.6 * S.Depth * (1.0 - FMath::Square(Uo / HalfO));
				}
				else if (Uo < NearO)
				{
					Cut = S.OxLevel + (TopO - S.OxLevel) * SmoothStep(HalfO, NearO, Uo);
				}
				else
				{
					Cut = TopO;
				}
				const double Vo = FMath::Max(Rr - S.OxFlat(), 0.0);
				Cut += ValleySide(Vo, ValleyO);
				Shape(FMath::Min(TopO - 0.5 * Vo, H + 1.5 + 0.05 * S.Width), Cut, 1.0 - SmoothStep(S.OxFlat() + 0.75 * ValleyO, S.OxReach(), Rr));
				if (Uo < HalfO)
				{
					Out.Water = 1.f;
					Out.Lake = 1.f;
					Out.WaterZ = FMath::Max(Out.WaterZ, double(S.OxLevel));
				}
				Out.Bed = FMath::Max(Out.Bed, float(1.0 - SmoothStep(HalfO, NearO, Uo)));
			}
		}
	}
	if (NumCuts > 0 || Lift != H)
	{
		double Shaped = Lift;
		for (int32 i = 0; i < NumCuts; ++i)
		{
			Shaped = FMath::Min(Shaped, FMath::Lerp(Lift, CutAt[i], CutFade[i]));
		}
		H = Shaped;
	}
}

void FProcLandTiles::ChannelLine(const FProcLandTile& T, const FProcRiverSeg& S, double MaxStepM, TArray<FVector3f>& Out) const
{
	using namespace ProcLand;
	(void)T;
	const double Step = FMath::Min(ChannelStep(S), MaxStepM);
	int32 Piece = 0;
	for (int32 p = 0; p < 4; ++p)
	{
		const double A = S.Cum[p], B = S.Cum[p + 1];
		const int32 Steps = FMath::Max(1, FMath::CeilToInt32((B - A) / Step));
		for (int32 s = (p == 0 ? 0 : 1); s <= Steps; ++s)
		{
			double Wl = 0.0;
			const FVector2D C = ChannelAt(S, FMath::Lerp(A, B, double(s) / Steps), Piece, Wl);
			Out.Add(FVector3f(float(C.X), float(C.Y), float(Wl)));
		}
	}
}

double FProcLandTiles::TimeWaterStage(const FIntPoint& Key) const
{
	// (Its neighbours' land first, so only the water is timed.)
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			GetTile(Key + FIntPoint(Dx, Dy), 2);
		}
	}
	FProcLandTile Scratch;
	Scratch.Key = Key;
	Scratch.X0 = Key.X * TileM;
	Scratch.Y0 = Key.Y * TileM;
	BuildStage1(Scratch);
	BuildStage2(Scratch);
	const double T0 = FPlatformTime::Seconds();
	BuildStage3(Scratch);
	return (FPlatformTime::Seconds() - T0) * 1000.0;
}

double FProcLandTiles::DryLandM(const FProcLandTile& T, double Xm, double Ym) const
{
	const double Over = double(Gen.RawLandness(Xm, Ym)) - Gen.Threshold;
	if (Over <= 0.0)
	{
		return SmoothHeightM(T, Xm, Ym);
	}
	const FProcDetailScope Fine(0.0);
	FProcWorldGenerator::FLandEval E;
	Gen.EvalLand(Xm, Ym, Over / Gen.LandScale, E, &T);
	return FMath::Max(E.MacroM + ErosionM(T, Xm, Ym) * ProcLand::SmoothStep(0.0, 0.03, E.S) + (E.Mountain > 0.0 ? CragsM(T, Xm, Ym) : 0.0), 0.05);
}

FString FProcLandTiles::ProfileGround(const FIntPoint& Key, int32 Count) const
{
	using namespace ProcLand;
	TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> Tp = GetTile(Key, 3);
	const FProcLandTile& T = *Tp;
	// Land points in the tile.
	TArray<FVector2D> Pts;
	TArray<double> Ds;
	for (uint32 i = 0; Pts.Num() < Count && i < uint32(Count) * 20u; ++i)
	{
		const uint32 H = FProcNoise::Hash(i, 0x9A1Du, uint32(Key.X), uint32(Key.Y));
		const FVector2D P(T.X0 + FProcNoise::HashToUnit(H) * TileM, T.Y0 + FProcNoise::HashToUnit(H * 2654435761u + 1u) * TileM);
		const double D = double(Gen.RawLandness(P.X, P.Y)) - Gen.Threshold;
		if (D > 0.0)
		{
			Pts.Add(P);
			Ds.Add(D);
		}
	}
	const int32 N = Pts.Num();
	if (N == 0)
	{
		return TEXT("no land");
	}
	double Sink = 0.0;
	double T0 = FPlatformTime::Seconds();
	for (int32 i = 0; i < N; ++i)
	{
		Sink += Gen.RawLandness(Pts[i].X, Pts[i].Y);
	}
	const double UsRaw = (FPlatformTime::Seconds() - T0) * 1e6 / N;
	TArray<double> Full, Lat;
	Full.SetNumUninitialized(N);
	Lat.SetNumUninitialized(N);
	T0 = FPlatformTime::Seconds();
	for (int32 i = 0; i < N; ++i)
	{
		FProcWorldGenerator::FLandEval E;
		Gen.EvalLand(Pts[i].X, Pts[i].Y, Ds[i] / Gen.LandScale, E, &T);
		Full[i] = E.MacroM;
	}
	const double UsFull = (FPlatformTime::Seconds() - T0) * 1e6 / N;
	T0 = FPlatformTime::Seconds();
	{
		const FProcDetailScope Detail(NodeM);
		for (int32 i = 0; i < N; ++i)
		{
			FProcWorldGenerator::FLandEval E;
			Gen.EvalLand(Pts[i].X, Pts[i].Y, Ds[i] / Gen.LandScale, E, &T);
			Sink += E.MacroM;
		}
	}
	const double UsLattice = (FPlatformTime::Seconds() - T0) * 1e6 / N;
	T0 = FPlatformTime::Seconds();
	for (int32 i = 0; i < N; ++i)
	{
		const FTaps Q((Pts[i].X - T.X0) / NodeM - 0.5 + MacPad, (Pts[i].Y - T.Y0) / NodeM - 0.5 + MacPad);
		Lat[i] = Q.Eval(T.Macro, MacN);
	}
	const double UsSpline = (FPlatformTime::Seconds() - T0) * 1e6 / N;
	T0 = FPlatformTime::Seconds();
	for (int32 i = 0; i < N; ++i)
	{
		Sink += Gen.GetHeight(Pts[i].X * 100.0, Pts[i].Y * 100.0);
	}
	const double UsHeight = (FPlatformTime::Seconds() - T0) * 1e6 / N;
	// How far the full-detail land is from the lattice's smooth blend.
	TArray<double> Res;
	double Sq = 0.0;
	for (int32 i = 0; i < N; ++i)
	{
		Res.Add(FMath::Abs(Full[i] - Lat[i]));
		Sq += FMath::Square(Full[i] - Lat[i]);
	}
	Res.Sort();
	return FString::Printf(TEXT("%d land points: RawLandness %.2f us, EvalLand full %.2f us, at 100 m %.2f us, lattice blend %.3f us, GetHeight %.2f us; full detail off the lattice: rms %.2f m, 90%% under %.2f m, 99%% under %.2f m%s"),
		N, UsRaw, UsFull, UsLattice, UsSpline, UsHeight, FMath::Sqrt(Sq / N), Res[N * 9 / 10], Res[N * 99 / 100], Sink == 12345.678 ? TEXT("!") : TEXT(""));
}

// ------------------------------------------------------------------------------------------------
// Water meshes
// ------------------------------------------------------------------------------------------------

void FProcLandTiles::BuildWaterMesh(const FIntPoint& Cell, bool bNear, FProcWaterMesh& Out) const
{
	using namespace ProcLand;
	const double Cx0 = Cell.X * WaterCellM, Cy0 = Cell.Y * WaterCellM;
	Out.Origin = FVector(Cx0 * 100.0, Cy0 * 100.0, 0.0);
	TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> Tp = GetTile(TileOf(Cx0 + 1.0, Cy0 + 1.0), 3);
	const FProcLandTile& T = *Tp;
	FVector3f Flow(1.f, 0.f, 0.f);
	auto AddVert = [&](double Xm, double Ym, double Zm, const FVector2D& Uv0, const FVector2D& Uv1, const FColor& Col)
	{
		Out.Vertices.Add(FVector((Xm - Cx0) * 100.0, (Ym - Cy0) * 100.0, Zm * 100.0));
		Out.UV0.Add(Uv0);
		Out.UV1.Add(Uv1);
		Out.Colors.Add(Col);
		Out.TangentX.Add(Flow);
		return Out.Vertices.Num() - 1;
	};

	// Rivers (the small streams only near, the bigger rivers from afar), along their channels; and their oxbow lakes.
	TArray<FVector3f> Line;
	for (int32 Si : T.OwnSegs)
	{
		const FProcRiverSeg& S = T.Segs[Si];
		const double Sx = T.X0 + S.P[0].X, Sy = T.Y0 + S.P[0].Y;
		if (Sx < Cx0 || Sy < Cy0 || Sx >= Cx0 + WaterCellM || Sy >= Cy0 + WaterCellM || ((S.Width < 5.f) != bNear))
		{
			continue;
		}
		const double Half = S.Half() + 0.5 * S.BankW();
		Line.Reset();
		ChannelLine(T, S, 20.0, Line);
		const int32 Np = Line.Num();
		double Length = 0.0;
		for (int32 i = 1; i < Np; ++i)
		{
			Length += FVector2f::Distance(FVector2f(Line[i - 1]), FVector2f(Line[i]));
		}
		const double Fall = FMath::Max(double(S.Wl[0] - S.Wl[4]), 0.0) / FMath::Max(Length, 1.0);
		const float Speed = float(FMath::Clamp(0.4 + 9.0 * Fall, 0.3, 3.5));
		// (White water only where it tumbles: a mountain torrent, not a brook on a gentle slope.)
		const FColor Col(uint8(190.0 * SmoothStep(0.1, 0.5, Fall)), 0, 0, 255);
		int32 PrevL = -1, PrevR = -1;
		double Run = 0.0;
		for (int32 i = 0; i < Np; ++i)
		{
			const FVector3f& A = Line[FMath::Max(i - 1, 0)];
			const FVector3f& B = Line[FMath::Min(i + 1, Np - 1)];
			const FVector2D Way = FVector2D(B.X - A.X, B.Y - A.Y).GetSafeNormal();
			const FVector2D Left(-Way.Y, Way.X);
			Flow = FVector3f(float(Way.X), float(Way.Y), 0.f);
			if (i > 0)
			{
				Run += FVector2f::Distance(FVector2f(Line[i - 1]), FVector2f(Line[i]));
			}
			const double Cx = T.X0 + Line[i].X, Cy = T.Y0 + Line[i].Y, Z = Line[i].Z + 0.02;
			const int32 L = AddVert(Cx + Left.X * Half, Cy + Left.Y * Half, Z, FVector2D(Run / 10.0, 0.0), FVector2D(Speed, S.Width), Col);
			const int32 R = AddVert(Cx - Left.X * Half, Cy - Left.Y * Half, Z, FVector2D(Run / 10.0, 1.0), FVector2D(Speed, S.Width), Col);
			if (PrevL >= 0)
			{
				// Facing up (the same turn as the terrain's grid: along the flow, then to its left).
				Out.Triangles.Append({ PrevR, PrevL, L, PrevR, L, R });
			}
			PrevL = L;
			PrevR = R;
		}
		if (S.OxR > 0.f)
		{
			// Still water round the ring (a little past its ends, under the banks there), the inside to the left.
			Flow = FVector3f(1.f, 0.f, 0.f);
			const FColor LakeCol(0, 255, 0, 255);
			const double HalfO = 0.5 * (S.OxHalfW + S.OxNear()), Zo = S.OxLevel + 0.02;
			const double Over = S.OxHalfW / FMath::Max(double(S.OxR), 1.0);
			const double A0 = S.OxOpen + FProcRiverSeg::OxGap - Over, A1 = S.OxOpen + 2.0 * PI - FProcRiverSeg::OxGap + Over;
			const int32 Count = FMath::Max(8, FMath::CeilToInt32((A1 - A0) / FMath::DegreesToRadians(8.0)));
			int32 PrevIn = -1, PrevOut = -1;
			for (int32 j = 0; j <= Count; ++j)
			{
				const double An = FMath::Lerp(A0, A1, double(j) / Count);
				const FVector2D Rad(FMath::Cos(An), FMath::Sin(An));
				const FVector2D In = FVector2D(T.X0 + S.OxC.X, T.Y0 + S.OxC.Y) + Rad * (S.OxR - HalfO);
				const FVector2D Outer = FVector2D(T.X0 + S.OxC.X, T.Y0 + S.OxC.Y) + Rad * (S.OxR + HalfO);
				const int32 I = AddVert(In.X, In.Y, Zo, In / 10.0, FVector2D(0.0, 0.0), LakeCol);
				const int32 O = AddVert(Outer.X, Outer.Y, Zo, Outer / 10.0, FVector2D(0.0, 0.0), LakeCol);
				if (PrevIn >= 0)
				{
					Out.Triangles.Append({ PrevOut, PrevIn, I, PrevOut, I, O });
				}
				PrevIn = I;
				PrevOut = O;
			}
		}
	}

	// Lakes (with the far meshes): level water wherever the outline's blend reaches 0.4, on a 25 m grid.
	if (!bNear && T.NumLakes > 0)
	{
		constexpr int32 Sub = 4;
		const double Q = NodeM / Sub;
		Flow = FVector3f(1.f, 0.f, 0.f);
		const int32 I0 = FMath::FloorToInt32((Cx0 - T.X0) / NodeM), J0 = FMath::FloorToInt32((Cy0 - T.Y0) / NodeM);
		const int32 Count = FMath::RoundToInt32(WaterCellM / NodeM);
		auto MaskAt = [&](double Xm, double Ym, double& OutLevel)
		{
			const FTaps Tp2((Xm - T.X0) / NodeM - 0.5 + MacPad, (Ym - T.Y0) / NodeM - 0.5 + MacPad);
			double Mask = 0.0, BestW = 0.0;
			for (int32 j = 0; j < 4; ++j)
			{
				const int32 Y = FMath::Clamp(Tp2.J0 + j, 0, MacN - 1);
				for (int32 i = 0; i < 4; ++i)
				{
					const int32 X = FMath::Clamp(Tp2.I0 + i, 0, MacN - 1);
					const float V = T.LakeMask[Y * MacN + X];
					if (V > 0.f)
					{
						const double Wt = Tp2.Wx[i] * Tp2.Wy[j];
						Mask += Wt * V;
						if (Wt > BestW)
						{
							BestW = Wt;
							OutLevel = T.LakeLevel[Y * MacN + X];
						}
					}
				}
			}
			return Mask;
		};
		for (int32 j = J0; j < J0 + Count; ++j)
		{
			for (int32 i = I0; i < I0 + Count; ++i)
			{
				// Only round the lake nodes.
				bool bNearLake = false;
				for (int32 dj = -1; dj <= 1 && !bNearLake; ++dj)
				{
					for (int32 di = -1; di <= 1 && !bNearLake; ++di)
					{
						const int32 X = FMath::Clamp(i + di + MacPad, 0, MacN - 1), Y = FMath::Clamp(j + dj + MacPad, 0, MacN - 1);
						bNearLake = T.LakeMask[Y * MacN + X] > 0;
					}
				}
				if (!bNearLake)
				{
					continue;
				}
				for (int32 sj = 0; sj < Sub; ++sj)
				{
					for (int32 si = 0; si < Sub; ++si)
					{
						const double X0 = T.X0 + i * NodeM + si * Q, Y0 = T.Y0 + j * NodeM + sj * Q;
						double L0 = 0.0, L1 = 0.0, L2 = 0.0, L3 = 0.0;
						const double M0 = MaskAt(X0, Y0, L0), M1 = MaskAt(X0 + Q, Y0, L1), M2 = MaskAt(X0, Y0 + Q, L2), M3 = MaskAt(X0 + Q, Y0 + Q, L3);
						const double MaxM = FMath::Max(FMath::Max(M0, M1), FMath::Max(M2, M3));
						if (MaxM < 0.4)
						{
							continue;
						}
						const double Level = (M0 >= MaxM ? L0 : (M1 >= MaxM ? L1 : (M2 >= MaxM ? L2 : L3))) + 0.02;
						const FColor Col(0, 255, 0, 255);
						const int32 A = AddVert(X0, Y0, Level, FVector2D(X0, Y0) / 10.0, FVector2D(0.0, 0.0), Col);
						const int32 B = AddVert(X0 + Q, Y0, Level, FVector2D(X0 + Q, Y0) / 10.0, FVector2D(0.0, 0.0), Col);
						const int32 C = AddVert(X0, Y0 + Q, Level, FVector2D(X0, Y0 + Q) / 10.0, FVector2D(0.0, 0.0), Col);
						const int32 D = AddVert(X0 + Q, Y0 + Q, Level, FVector2D(X0 + Q, Y0 + Q) / 10.0, FVector2D(0.0, 0.0), Col);
						Out.Triangles.Append({ A, C, D, A, D, B });
					}
				}
			}
		}
	}
}
