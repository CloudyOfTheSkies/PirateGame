#include "OceanWaves.h"

void OceanWaves::Make(double WindHsCm, double SwellHsCm, double WaveAngle, double SwellAngle, FWave Out[Num])
{
	// The wind's energy sits round a peak length that grows with the sea: short, choppy waves in a breeze, long
	// rolling ones in a gale.
	const double Peak = 900.0 + 9.0 * WindHsCm;
	double Weight[NumWind];
	double Sum = 0.0;
	for (int32 i = 0; i < NumWind; ++i)
	{
		const double L = FMath::Loge(Lengths[i] / Peak) / 0.65;
		Weight[i] = FMath::Exp(-L * L);
		Sum += Weight[i];
	}
	for (int32 i = 0; i < Num; ++i)
	{
		FWave& W = Out[i];
		const bool bSwell = i >= NumWind;
		const double A = (bSwell ? SwellAngle : WaveAngle) + Spread[i];
		W.Dir = FVector2D(FMath::Cos(A), FMath::Sin(A));
		W.K = 2.0 * PI / Lengths[i];
		W.Omega = FMath::Sqrt(981.0 * W.K);
		// The wind's crests add up to about half the significant height; the swell is two long, low, regular waves.
		W.Amp = bSwell ? (i == NumWind ? 0.3 : 0.22) * SwellHsCm : 0.55 * WindHsCm * Weight[i] / FMath::Max(Sum, 1e-6);
		// Sharp crests and wide troughs, but never so sharp that the surface folds over.
		W.Q = FMath::Clamp(0.75 / FMath::Max(W.K * W.Amp * Num, 1e-4), 0.0, 1.0);
	}
}

double OceanWaves::CrestSum(const FWave Waves[Num], double Shore)
{
	double Sum = 0.0;
	for (int32 i = 0; i < Num; ++i)
	{
		Sum += Waves[i].Amp * ShoreScale(i, Shore);
	}
	return Sum;
}

double OceanWaves::HeightAt(const FWave Waves[Num], double RelX, double RelY, double Shore, double DepthCm)
{
	const double Deep = DepthScale(DepthCm, CrestSum(Waves, Shore));
	double Z = 0.0;
	for (int32 i = 0; i < Num; ++i)
	{
		Z += Waves[i].Amp * ShoreScale(i, Shore) * Deep * FMath::Sin(PhaseAt(Waves[i], RelX, RelY));
	}
	return Z;
}
