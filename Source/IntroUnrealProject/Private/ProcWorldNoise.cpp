#include "ProcWorldNoise.h"

namespace ProcNoiseImpl
{
	FORCEINLINE double Fade(double T) { return T * T * T * (T * (T * 6.0 - 15.0) + 10.0); }

	FORCEINLINE double Grad2(int32 H, double X, double Y)
	{
		switch (H & 7)
		{
		case 0: return X + Y;
		case 1: return -X + Y;
		case 2: return X - Y;
		case 3: return -X - Y;
		case 4: return X * 1.41421356;
		case 5: return -X * 1.41421356;
		case 6: return Y * 1.41421356;
		default: return -Y * 1.41421356;
		}
	}

	FORCEINLINE double Grad3(int32 H, double X, double Y, double Z)
	{
		const int32 Hh = H & 15;
		const double U = Hh < 8 ? X : Y;
		const double V = Hh < 4 ? Y : (Hh == 12 || Hh == 14 ? X : Z);
		return ((Hh & 1) == 0 ? U : -U) + ((Hh & 2) == 0 ? V : -V);
	}

	FORCEINLINE double Lerp(double A, double B, double T) { return A + (B - A) * T; }
}

void FProcNoise::Init(int32 Seed)
{
	uint8 Base[256];
	for (int32 i = 0; i < 256; ++i)
	{
		Base[i] = uint8(i);
	}
	// Fisher-Yates shuffle driven by the seed.
	FProcRandom Rng(Hash(uint32(Seed), 0xA511E9B3u));
	for (int32 i = 255; i > 0; --i)
	{
		const int32 j = int32(Rng.NextUInt() % uint32(i + 1));
		Swap(Base[i], Base[j]);
	}
	for (int32 i = 0; i < 512; ++i)
	{
		Perm[i] = Base[i & 255];
	}
}

uint32 FProcNoise::Hash(uint32 A, uint32 B, uint32 C, uint32 D)
{
	uint32 H = 0x811C9DC5u;
	auto Mix = [&H](uint32 V)
	{
		V *= 0xCC9E2D51u;
		V = (V << 15) | (V >> 17);
		V *= 0x1B873593u;
		H ^= V;
		H = (H << 13) | (H >> 19);
		H = H * 5u + 0xE6546B64u;
	};
	Mix(A);
	Mix(B);
	Mix(C);
	Mix(D);
	H ^= H >> 16;
	H *= 0x85EBCA6Bu;
	H ^= H >> 13;
	H *= 0xC2B2AE35u;
	H ^= H >> 16;
	return H;
}

float FProcNoise::Noise2(double X, double Y) const
{
	using namespace ProcNoiseImpl;
	const double Fx = FMath::FloorToDouble(X);
	const double Fy = FMath::FloorToDouble(Y);
	const int32 Xi = int32(int64(Fx) & 255);
	const int32 Yi = int32(int64(Fy) & 255);
	const double Xf = X - Fx;
	const double Yf = Y - Fy;
	const double U = Fade(Xf);
	const double V = Fade(Yf);

	const int32 A = Perm[Xi] + Yi;
	const int32 B = Perm[Xi + 1] + Yi;
	const double X1 = Lerp(Grad2(Perm[A], Xf, Yf), Grad2(Perm[B], Xf - 1.0, Yf), U);
	const double X2 = Lerp(Grad2(Perm[A + 1], Xf, Yf - 1.0), Grad2(Perm[B + 1], Xf - 1.0, Yf - 1.0), U);
	return float(Lerp(X1, X2, V) * 0.7071);
}

float FProcNoise::Noise3(double X, double Y, double Z) const
{
	using namespace ProcNoiseImpl;
	const double Fx = FMath::FloorToDouble(X);
	const double Fy = FMath::FloorToDouble(Y);
	const double Fz = FMath::FloorToDouble(Z);
	const int32 Xi = int32(int64(Fx) & 255);
	const int32 Yi = int32(int64(Fy) & 255);
	const int32 Zi = int32(int64(Fz) & 255);
	const double Xf = X - Fx;
	const double Yf = Y - Fy;
	const double Zf = Z - Fz;
	const double U = Fade(Xf);
	const double V = Fade(Yf);
	const double W = Fade(Zf);

	const int32 A = Perm[Xi] + Yi;
	const int32 AA = Perm[A] + Zi;
	const int32 AB = Perm[A + 1] + Zi;
	const int32 B = Perm[Xi + 1] + Yi;
	const int32 BA = Perm[B] + Zi;
	const int32 BB = Perm[B + 1] + Zi;

	const double R = Lerp(
		Lerp(Lerp(Grad3(Perm[AA], Xf, Yf, Zf), Grad3(Perm[BA], Xf - 1, Yf, Zf), U),
			Lerp(Grad3(Perm[AB], Xf, Yf - 1, Zf), Grad3(Perm[BB], Xf - 1, Yf - 1, Zf), U), V),
		Lerp(Lerp(Grad3(Perm[AA + 1], Xf, Yf, Zf - 1), Grad3(Perm[BA + 1], Xf - 1, Yf, Zf - 1), U),
			Lerp(Grad3(Perm[AB + 1], Xf, Yf - 1, Zf - 1), Grad3(Perm[BB + 1], Xf - 1, Yf - 1, Zf - 1), U), V),
		W);
	return float(R * 0.9);
}

float FProcNoise::Fbm2(double X, double Y, int32 Octaves, float Lacunarity, float Gain) const
{
	double Sum = 0.0;
	double Amp = 1.0;
	double Norm = 0.0;
	for (int32 o = 0; o < Octaves; ++o)
	{
		// Rotate a little per octave and offset, so the lattice of each octave never aligns.
		const double Ox = X * 0.8 - Y * 0.6 + o * 17.137;
		const double Oy = X * 0.6 + Y * 0.8 - o * 31.519;
		Sum += Amp * Noise2(Ox, Oy);
		Norm += Amp;
		Amp *= Gain;
		X *= Lacunarity;
		Y *= Lacunarity;
	}
	return float(Sum / Norm);
}

float FProcNoise::Fbm3(double X, double Y, double Z, int32 Octaves, float Lacunarity, float Gain) const
{
	double Sum = 0.0;
	double Amp = 1.0;
	double Norm = 0.0;
	for (int32 o = 0; o < Octaves; ++o)
	{
		Sum += Amp * Noise3(X + o * 19.31, Y - o * 7.77, Z + o * 13.13);
		Norm += Amp;
		Amp *= Gain;
		X *= Lacunarity;
		Y *= Lacunarity;
		Z *= Lacunarity;
	}
	return float(Sum / Norm);
}

float FProcNoise::Ridged2(double X, double Y, int32 Octaves, float Lacunarity, float Gain) const
{
	double Sum = 0.0;
	double Amp = 0.5;
	double Weight = 1.0;
	double Norm = 0.0;
	for (int32 o = 0; o < Octaves; ++o)
	{
		const double Ox = X * 0.8 - Y * 0.6 + o * 23.71;
		const double Oy = X * 0.6 + Y * 0.8 + o * 11.37;
		double Signal = 1.0 - FMath::Abs(double(Noise2(Ox, Oy)) * 1.25);
		Signal = FMath::Clamp(Signal, 0.0, 1.0);
		Signal *= Signal;
		Signal *= Weight;
		Weight = FMath::Clamp(Signal * 2.0, 0.0, 1.0);
		Sum += Signal * Amp;
		Norm += Amp;
		Amp *= Gain;
		X *= Lacunarity;
		Y *= Lacunarity;
	}
	return float(FMath::Clamp(Sum / Norm, 0.0, 1.0));
}
