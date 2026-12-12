#include "OceanWaves.h"

void OceanWaves::Make(double HsCm, double WaveAngle, FWave Out[Num])
{
	// The waves' energy sits round a peak length that grows with the sea: short, choppy waves in a breeze, long
	// rolling ones in a gale.
	const double Peak = 900.0 + 9.0 * HsCm;
	double Weight[Num];
	double Sum = 0.0;
	for (int32 i = 0; i < Num; ++i)
	{
		const double L = FMath::Loge(Lengths[i] / Peak) / 0.65;
		Weight[i] = FMath::Exp(-L * L);
		Sum += Weight[i];
	}
	for (int32 i = 0; i < Num; ++i)
	{
		FWave& W = Out[i];
		const double A = WaveAngle + Spread[i];
		W.Dir = FVector2D(FMath::Cos(A), FMath::Sin(A));
		W.K = 2.0 * PI / Lengths[i];
		W.Omega = FMath::Sqrt(981.0 * W.K);
		// The crests add up to about half the significant height.
		W.Amp = 0.55 * HsCm * Weight[i] / FMath::Max(Sum, 1e-6);
		// Sharp crests and wide troughs, but never so sharp that the surface folds over.
		W.Q = FMath::Clamp(0.75 / FMath::Max(W.K * W.Amp * Num, 1e-4), 0.0, 1.0);
	}
}

double OceanWaves::HeightAt(const FWave Waves[Num], double RelX, double RelY, double Shore)
{
	const double Scale = FMath::Lerp(ShoreMin, 1.0, FMath::Clamp(Shore, 0.0, 1.0));
	double Z = 0.0;
	for (int32 i = 0; i < Num; ++i)
	{
		Z += Waves[i].Amp * Scale * FMath::Sin(PhaseAt(Waves[i], RelX, RelY));
	}
	return Z;
}
