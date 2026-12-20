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
	for (int32 Dy = -1; Dy <= 1; ++Dy)
	{
		for (int32 Dx = -1; Dx <= 1; ++Dx)
		{
			TSharedPtr<FProcLandTile, ESPMode::ThreadSafe> Nb = (Dx == 0 && Dy == 0) ? nullptr : GetTile(T.Key + FIntPoint(Dx, Dy), 2);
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
				const float Slope = (F[C] - (Land[Ni] ? F[Ni] : 0.f)) / DL[k];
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
	Flood(true);
	Route();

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

	// The rivers, from the tops down: each node's line to the node it runs into (a smooth curve through the nodes) and the
	// water's surface along it, never higher than the ground beside it less the bank, and never higher than upstream (so it
	// only runs downhill). A lake's water is level, at its spill.
	TArray<float> WMin;
	WMin.Init(1e9f, Num);
	TArray<int32> MainDonor;
	MainDonor.Init(-1, Num);
	const float RiverArea = float(RiverStartKm2);
	for (int32 C : Order)
	{
		const int32 R = Land[C] && Area[C] >= RiverArea ? Rcv[C] : -1;
		if (R >= 0 && (MainDonor[R] < 0 || Area[C] > Area[MainDonor[R]]))
		{
			MainDonor[R] = C;
		}
	}
	const uint32 Seed = uint32(Gen.Settings.Seed);
	const FIntPoint G0(T.Key.X * N - N, T.Key.Y * N - N); // the window's first node, counted over the whole world
	auto NodePos = [&](int32 i) -> FVector2D
	{
		const int32 X = i % W, Y = i / W;
		const uint32 Hh = FProcNoise::Hash(Seed, uint32(G0.X + X), uint32(G0.Y + Y), 0x51E7u);
		const double Jx = (FProcNoise::HashToUnit(Hh) - 0.5) * 0.6 * NodeM;
		const double Jy = (FProcNoise::HashToUnit(Hh * 2654435761u + 7u) - 0.5) * 0.6 * NodeM;
		return FVector2D((X - N + 0.5) * NodeM + Jx, (Y - N + 0.5) * NodeM + Jy);
	};
	// The ground (m) at a point (m from the tile's corner): the worn land between the nodes.
	auto GroundAt = [&](const FVector2f& P)
	{
		const double Gx = FMath::Clamp(P.X / NodeM - 0.5 + N, 0.0, W - 1.001), Gy = FMath::Clamp(P.Y / NodeM - 0.5 + N, 0.0, W - 1.001);
		const int32 X = int32(Gx), Y = int32(Gy);
		const double Fx = Gx - X, Fy = Gy - Y;
		const int32 i = Y * W + X;
		return FMath::Lerp(FMath::Lerp(double(Hs[i]), double(Hs[i + 1]), Fx), FMath::Lerp(double(Hs[i + W]), double(Hs[i + W + 1]), Fx), Fy);
	};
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
			if (R >= 0)
			{
				WMin[R] = FMath::Min(WMin[R], LakeLevels[LakeId[C]]);
			}
			continue;
		}
		if (Area[C] < RiverArea || R < 0)
		{
			continue;
		}
		FProcRiverSeg S;
		S.Width = RiverWidth(Area[C]);
		S.Depth = RiverDepth(Area[C]);
		S.AreaKm2 = Area[C];
		const FVector2D P1 = NodePos(C), P2 = NodePos(R);
		const FVector2D P0 = MainDonor[C] >= 0 ? NodePos(MainDonor[C]) : P1 * 2.0 - P2;
		const FVector2D P3 = (Land[R] && Rcv[R] >= 0 && LakeId[R] < 0) ? NodePos(Rcv[R]) : P2 * 2.0 - P1;
		for (int32 p = 0; p < 5; ++p)
		{
			// Catmull-Rom through the nodes.
			const double t = p * 0.25, t2 = t * t, t3 = t2 * t;
			S.P[p] = FVector2f(0.5 * (2.0 * P1 + (P2 - P0) * t + (2.0 * P0 - 5.0 * P1 + 4.0 * P2 - P3) * t2 + (3.0 * P1 - P0 - 3.0 * P2 + P3) * t3));
		}
		S.Wl[0] = FMath::Min(Hs[C] - S.BankH(), WMin[C]);
		for (int32 p = 1; p < 5; ++p)
		{
			S.Wl[p] = FMath::Min(S.Wl[p - 1], float(GroundAt(S.P[p])) - S.BankH());
		}
		if (!Land[R])
		{
			S.Wl[4] = FMath::Min(S.Wl[4], -1.0f); // (under the sea at low tide)
			S.Flags |= FProcRiverSeg::FlagIntoSea;
		}
		else if (LakeId[R] >= 0)
		{
			S.Flags |= FProcRiverSeg::FlagIntoLake;
		}
		WMin[R] = FMath::Min(WMin[R], S.Wl[4]);
		const int32 X = C % W, Y = C / W;
		if (X < N - SegPad || Y < N - SegPad || X >= 2 * N + SegPad || Y >= 2 * N + SegPad)
		{
			continue;
		}
		S.Reach = S.Half() + S.BankW() + S.ValleyReach() + S.MeanderAmp() + 2.f;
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
	/** The nearest point of a stretch's line: distance along its left side (signed), where along it (0..1), the point and the way. */
	FORCEINLINE double NearestOnSeg(const FProcRiverSeg& S, double Px, double Py, double& OutSide, int32& OutPiece, double& OutFrac, FVector2D& OutQ, FVector2D& OutDir)
	{
		double Best = 1e30;
		for (int32 p = 0; p < 4; ++p)
		{
			const double Ax = S.P[p].X, Ay = S.P[p].Y;
			const double Bx = S.P[p + 1].X - Ax, By = S.P[p + 1].Y - Ay;
			const double L2 = FMath::Max(Bx * Bx + By * By, 1e-6);
			const double t = FMath::Clamp(((Px - Ax) * Bx + (Py - Ay) * By) / L2, 0.0, 1.0);
			const double Qx = Ax + Bx * t, Qy = Ay + By * t;
			const double D2 = (Px - Qx) * (Px - Qx) + (Py - Qy) * (Py - Qy);
			if (D2 < Best)
			{
				Best = D2;
				const double Inv = 1.0 / FMath::Sqrt(L2);
				OutDir = FVector2D(Bx * Inv, By * Inv);
				OutQ = FVector2D(Qx, Qy);
				OutPiece = p;
				OutFrac = t;
				// (Left of the way it flows is positive.)
				OutSide = (Px - Qx) * -OutDir.Y + (Py - Qy) * OutDir.X;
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
	// Rivers.
	const int32 Ci = FMath::FloorToInt32(Lx / NodeM), Cj = FMath::FloorToInt32(Ly / NodeM);
	if (Ci < 0 || Cj < 0 || Ci >= TileNodes || Cj >= TileNodes || T.CellStart.Num() == 0)
	{
		return;
	}
	const int32 Cell = Cj * TileNodes + Ci;
	const double MinFeature = FProcDetailScope::Current();
	const FProcNoise& Noise = Gen.GetNoise();
	for (int32 n = T.CellStart[Cell]; n < T.CellStart[Cell + 1]; ++n)
	{
		const FProcRiverSeg& S = T.Segs[T.CellSegs[n]];
		if (Lx < S.BoxMin[0] || Ly < S.BoxMin[1] || Lx > S.BoxMax[0] || Ly > S.BoxMax[1])
		{
			continue;
		}
		const double Half = S.Half(), BankW = S.BankW(), BankH = S.BankH(), Valley = S.ValleyReach();
		// (A river narrower than the ground's detail here is left to the valley it runs in.)
		if (2.0 * (Half + BankW + Valley) < 2.0 * MinFeature)
		{
			continue;
		}
		double Side, Frac;
		int32 Piece;
		FVector2D Q, Dir;
		const double Dist = NearestOnSeg(S, Lx, Ly, Side, Piece, Frac, Q, Dir);
		if (Dist > S.Reach)
		{
			continue;
		}
		// It winds: the bed swings from side to side of the line.
		const double Wind = S.MeanderAmp() * Noise.Noise2((Q.X + T.X0) / S.MeanderLen() + 91.7, (Q.Y + T.Y0) / S.MeanderLen() - 13.3);
		const double U = FMath::Abs(Side - Wind);
		const double Wl = S.WaterAt(Piece, Frac);
		const double Top = Wl + BankH;
		// The bed (a rounded channel), the banks, then the valley's sides.
		double Cut;
		if (U < Half)
		{
			Cut = Wl - S.Depth * (1.0 - FMath::Square(U / Half));
		}
		else if (U < Half + BankW)
		{
			Cut = Wl + BankH * SmoothStep(Half, Half + BankW, U);
		}
		else
		{
			const double V = U - Half - BankW;
			constexpr double TanWall = 0.6;
			Cut = Top + (V <= Valley ? TanWall * V * V / (2.0 * Valley) : TanWall * (V - 0.5 * Valley));
		}
		// Where the ground beside it is a little lower than its banks, it gets banks (a low levee, never more than 0.8 m)
		// sloping away.
		const double Bank = FMath::Min(Top - 0.5 * FMath::Max(U - Half - BankW, 0.0), H + 0.8);
		const double Shaped = FMath::Min(FMath::Max(H, Bank), Cut);
		const double Fade = 1.0 - SmoothStep(0.75 * S.Reach, S.Reach, U);
		H = FMath::Lerp(H, Shaped, Fade);
		if (U < Half)
		{
			Out.Water = 1.f;
			Out.WaterZ = FMath::Max(Out.WaterZ, Wl);
		}
		Out.Bed = FMath::Max(Out.Bed, float(1.0 - SmoothStep(Half, Half + BankW, U)));
	}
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
	const FProcNoise& Noise = Gen.GetNoise();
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

	// Rivers (the small streams only near, the bigger rivers from afar).
	for (int32 Si : T.OwnSegs)
	{
		const FProcRiverSeg& S = T.Segs[Si];
		const double Sx = T.X0 + S.P[0].X, Sy = T.Y0 + S.P[0].Y;
		if (Sx < Cx0 || Sy < Cy0 || Sx >= Cx0 + WaterCellM || Sy >= Cy0 + WaterCellM || ((S.Width < 5.f) != bNear))
		{
			continue;
		}
		const double Half = S.Half() + 0.5 * S.BankW();
		const double Step = FMath::Clamp(S.MeanderLen() * 0.25, 2.0, 20.0);
		double Along = 0.0;
		double Length = 0.0;
		for (int32 p = 0; p < 4; ++p)
		{
			Length += FVector2f::Distance(S.P[p], S.P[p + 1]);
		}
		const double Fall = FMath::Max(double(S.Wl[0] - S.Wl[4]), 0.0) / FMath::Max(Length, 1.0);
		const float Speed = float(FMath::Clamp(0.4 + 9.0 * Fall, 0.3, 3.5));
		// (White water only where it tumbles: a mountain torrent, not a brook on a gentle slope.)
		const FColor Col(uint8(190.0 * SmoothStep(0.1, 0.5, Fall)), 0, 0, 255);
		int32 PrevL = -1, PrevR = -1;
		for (int32 p = 0; p < 4; ++p)
		{
			const FVector2D A(S.P[p]), B(S.P[p + 1]);
			const double Len = FVector2D::Distance(A, B);
			const FVector2D Dir = Len > 1e-3 ? (B - A) / Len : FVector2D(1.0, 0.0);
			const FVector2D Left(-Dir.Y, Dir.X);
			Flow = FVector3f(float(Dir.X), float(Dir.Y), 0.f);
			const int32 Steps = FMath::Max(1, FMath::CeilToInt32(Len / Step));
			for (int32 s = (p == 0 ? 0 : 1); s <= Steps; ++s)
			{
				const double f = double(s) / Steps;
				const FVector2D Q = A + (B - A) * f;
				const double Wind = S.MeanderAmp() * Noise.Noise2((Q.X + T.X0) / S.MeanderLen() + 91.7, (Q.Y + T.Y0) / S.MeanderLen() - 13.3);
				const FVector2D C = Q + Left * Wind;
				const double Z = S.WaterAt(p, f) + 0.02;
				const double Run = (Along + Len * f) / 10.0;
				const int32 L = AddVert(T.X0 + C.X + Left.X * Half, T.Y0 + C.Y + Left.Y * Half, Z, FVector2D(Run, 0.0), FVector2D(Speed, S.Width), Col);
				const int32 R = AddVert(T.X0 + C.X - Left.X * Half, T.Y0 + C.Y - Left.Y * Half, Z, FVector2D(Run, 1.0), FVector2D(Speed, S.Width), Col);
				if (PrevL >= 0)
				{
					// Facing up (the same turn as the terrain's grid: along the flow, then to its left).
					Out.Triangles.Append({ PrevR, PrevL, L, PrevR, L, R });
				}
				PrevL = L;
				PrevR = R;
			}
			Along += Len;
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
