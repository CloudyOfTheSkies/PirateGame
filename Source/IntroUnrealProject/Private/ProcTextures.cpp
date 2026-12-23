#include "ProcTextures.h"

#include "ProcWorldNoise.h"
#include "Async/ParallelFor.h"

namespace
{
/** A linear-colour canvas that wraps at its edges, so everything painted on it tiles. */
struct FPaintCanvas
{
	int32 Size = 0;
	TArray<FLinearColor> P;

	explicit FPaintCanvas(int32 InSize, const FLinearColor& Fill) : Size(InSize) { P.Init(Fill, Size * Size); }

	FLinearColor& At(int32 X, int32 Y)
	{
		X = ((X % Size) + Size) % Size;
		Y = ((Y % Size) + Size) % Size;
		return P[Y * Size + X];
	}

	/** Soft-edged disc. */
	void Disc(float Cx, float Cy, float R, const FLinearColor& C, float Alpha = 1.f)
	{
		const int32 R0 = FMath::CeilToInt32(R + 1.f);
		for (int32 Dy = -R0; Dy <= R0; ++Dy)
		{
			for (int32 Dx = -R0; Dx <= R0; ++Dx)
			{
				const float D = FMath::Sqrt(float(Dx * Dx + Dy * Dy));
				const float A = FMath::Clamp(R + 0.5f - D, 0.f, 1.f) * Alpha;
				if (A > 0.f)
				{
					FLinearColor& Px = At(FMath::FloorToInt32(Cx) + Dx, FMath::FloorToInt32(Cy) + Dy);
					Px = Px + (C - Px) * A;
				}
			}
		}
	}

	/** Shaded pebble: lit from the top left, with a soft shadow on the other side. */
	void Pebble(float Cx, float Cy, float Rx, float Ry, float Angle, const FLinearColor& C)
	{
		const int32 R0 = FMath::CeilToInt32(FMath::Max(Rx, Ry) + 3.f);
		const float Ca = FMath::Cos(Angle), Sa = FMath::Sin(Angle);
		for (int32 Dy = -R0; Dy <= R0; ++Dy)
		{
			for (int32 Dx = -R0; Dx <= R0; ++Dx)
			{
				const float U = (Dx * Ca + Dy * Sa) / Rx;
				const float V = (-Dx * Sa + Dy * Ca) / Ry;
				const float D = FMath::Sqrt(U * U + V * V);
				FLinearColor& Px = At(FMath::FloorToInt32(Cx) + Dx, FMath::FloorToInt32(Cy) + Dy);
				if (D < 1.f)
				{
					const float Light = 0.75f + 0.45f * FMath::Clamp(-(Dx + Dy) / (FMath::Max(Rx, Ry) * 1.4f), -1.f, 1.f) * FMath::Sqrt(1.f - D * D);
					const float Edge = FMath::Clamp((1.f - D) * FMath::Max(Rx, Ry), 0.f, 1.f);
					Px = Px + (C * Light - Px) * Edge;
				}
				else
				{
					// Contact shadow, offset down and to the right.
					const float Us = ((Dx - 1.5f) * Ca + (Dy - 1.5f) * Sa) / Rx;
					const float Vs = (-(Dx - 1.5f) * Sa + (Dy - 1.5f) * Ca) / Ry;
					const float Ds = FMath::Sqrt(Us * Us + Vs * Vs);
					if (Ds < 1.25f)
					{
						Px *= FMath::Lerp(0.6f, 1.f, FMath::Clamp((Ds - 0.85f) / 0.4f, 0.f, 1.f));
					}
				}
			}
		}
	}

	/** A tapered stroke (grass blade, twig) from Base along Dir, colour fading from C0 to C1. */
	void Blade(float X, float Y, float Dx, float Dy, float Length, float Width, const FLinearColor& C0, const FLinearColor& C1)
	{
		const int32 Steps = FMath::Max(2, FMath::CeilToInt32(Length));
		for (int32 s = 0; s <= Steps; ++s)
		{
			const float t = float(s) / Steps;
			const float W = Width * (1.f - 0.85f * t);
			const FLinearColor C = C0 + (C1 - C0) * t;
			const float Px = X + Dx * Length * t, Py = Y + Dy * Length * t;
			if (W <= 1.2f)
			{
				FLinearColor& P0 = At(FMath::RoundToInt32(Px), FMath::RoundToInt32(Py));
				P0 = P0 + (C - P0) * FMath::Clamp(W, 0.3f, 1.f);
			}
			else
			{
				Disc(Px, Py, W * 0.5f, C);
			}
		}
	}

	/** A pointed leaf shape (fallen leaves, clover leaflets). */
	void Leaf(float Cx, float Cy, float Length, float Width, float Angle, const FLinearColor& C, bool bRound = false)
	{
		const int32 R0 = FMath::CeilToInt32(Length + 2.f);
		const float Ca = FMath::Cos(Angle), Sa = FMath::Sin(Angle);
		for (int32 Dy = -R0; Dy <= R0; ++Dy)
		{
			for (int32 Dx = -R0; Dx <= R0; ++Dx)
			{
				const float U = (Dx * Ca + Dy * Sa) / Length;  // -1..1 along
				const float V = (-Dx * Sa + Dy * Ca) / Width;
				const float Half = bRound ? FMath::Sqrt(FMath::Max(1.f - U * U, 0.f)) : FMath::Max(1.f - U * U, 0.f) * (1.f - 0.3f * U);
				if (FMath::Abs(U) < 1.f && FMath::Abs(V) < Half)
				{
					const float Vein = FMath::Abs(V) < 0.08f ? 0.8f : 1.f;
					const float Light = 0.85f + 0.25f * (-U * 0.5f - V * 0.3f);
					FLinearColor& Px = At(FMath::FloorToInt32(Cx) + Dx, FMath::FloorToInt32(Cy) + Dy);
					Px = C * Light * Vein;
				}
			}
		}
	}

	void Multiply(TFunctionRef<float(float U, float V)> F)
	{
		ParallelFor(Size, [&](int32 Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				P[Y * Size + X] *= F(float(X) / Size, float(Y) / Size);
			}
		});
	}

	void ToSRGB(TArray<FColor>& Out) const
	{
		Out.SetNumUninitialized(Size * Size);
		for (int32 i = 0; i < Size * Size; ++i)
		{
			Out[i] = P[i].GetClamped().ToFColor(true);
		}
	}
};

/** Value noise on a lattice that repeats every Period cells: tiles with the canvas. */
float TileNoise(float U, float V, int32 Period, uint32 Seed)
{
	const float X = U * Period, Y = V * Period;
	const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
	const float Fx = X - X0, Fy = Y - Y0;
	auto H = [&](int32 Ix, int32 Iy)
	{
		Ix = ((Ix % Period) + Period) % Period;
		Iy = ((Iy % Period) + Period) % Period;
		return FProcNoise::HashToUnit(FProcNoise::Hash(uint32(Ix), uint32(Iy), Seed)) * 2.f - 1.f;
	};
	const float Sx = Fx * Fx * Fx * (Fx * (Fx * 6.f - 15.f) + 10.f);
	const float Sy = Fy * Fy * Fy * (Fy * (Fy * 6.f - 15.f) + 10.f);
	return FMath::Lerp(FMath::Lerp(H(X0, Y0), H(X0 + 1, Y0), Sx), FMath::Lerp(H(X0, Y0 + 1), H(X0 + 1, Y0 + 1), Sx), Sy);
}

float TileFbm(float U, float V, int32 BasePeriod, int32 Octaves, uint32 Seed)
{
	float Sum = 0.f, Amp = 1.f, Norm = 0.f;
	int32 Period = BasePeriod;
	for (int32 o = 0; o < Octaves; ++o)
	{
		Sum += TileNoise(U, V, Period, Seed + o * 101u) * Amp;
		Norm += Amp;
		Amp *= 0.5f;
		Period *= 2;
	}
	return Sum / Norm;
}

/** Sand grain: per pixel speckle, dark mineral and bright quartz grains, broad colour drift. */
void GrainyBase(FPaintCanvas& C, const FLinearColor& Base, float Speckle, float Minerals, uint32 Seed)
{
	ParallelFor(C.Size, [&](int32 Y)
	{
		FProcRandom Rng(FProcNoise::Hash(Seed, uint32(Y), 77u));
		for (int32 X = 0; X < C.Size; ++X)
		{
			const float U = float(X) / C.Size, V = float(Y) / C.Size;
			const float Broad = TileFbm(U, V, 4, 4, Seed) * 0.08f;
			const float Mid = TileFbm(U, V, 32, 3, Seed + 9u) * 0.06f;
			float B = 1.f + Broad + Mid + Rng.Range(-Speckle, Speckle);
			FLinearColor Col = Base;
			const float R = Rng.Unit();
			if (R < Minerals)
			{
				Col = Base * FLinearColor(0.35f, 0.33f, 0.32f);
			}
			else if (R > 1.f - Minerals)
			{
				B *= 1.3f;
			}
			C.P[Y * C.Size + X] = Col * B;
		}
	});
}

void Scatter(FPaintCanvas& C, FProcRandom& Rng, int32 Count, TFunctionRef<void(float X, float Y)> Paint)
{
	for (int32 i = 0; i < Count; ++i)
	{
		Paint(Rng.Range(0.f, float(C.Size)), Rng.Range(0.f, float(C.Size)));
	}
}

FLinearColor Mix(const FLinearColor& A, const FLinearColor& B, float T) { return A + (B - A) * T; }

/** A meadow of blades over soil. */
void PaintBlades(FPaintCanvas& C, FProcRandom& Rng, int32 Count, float LenMin, float LenMax, float Width, const FLinearColor& Dark, const FLinearColor& Light,
	float DryShare = 0.f, const FLinearColor& DryColor = FLinearColor::Black)
{
	const float Scale = C.Size / 1024.f;
	for (int32 i = 0; i < Count; ++i)
	{
		const float X = Rng.Range(0.f, float(C.Size)), Y = Rng.Range(0.f, float(C.Size));
		const float A = Rng.Range(0.f, 2.f * PI);
		const float Dx = FMath::Cos(A), Dy = FMath::Sin(A);
		const float Len = Rng.Range(LenMin, LenMax) * Scale;
		FLinearColor Tip = Mix(Dark, Light, Rng.Unit());
		if (DryShare > 0.f && Rng.Unit() < DryShare)
		{
			Tip = DryColor * Rng.Range(0.75f, 1.2f);
		}
		// Blades turned towards the light (top left) catch more of it.
		const float Lit = 0.85f + 0.3f * FMath::Max(0.f, -(Dx + Dy) * 0.707f);
		C.Blade(X, Y, Dx, Dy, Len, Width * Scale * Rng.Range(0.7f, 1.2f), Tip * 0.45f, Tip * Lit);
	}
}
} // namespace

const TCHAR* ProcTextures::SandName(int32 Style)
{
	static const TCHAR* Names[] = { TEXT("Beach"), TEXT("Desert"), TEXT("Wet"), TEXT("Coral"), TEXT("Pebbles") };
	return Names[FMath::Clamp(Style, 0, NumSand - 1)];
}

const TCHAR* ProcTextures::GrassName(int32 Style)
{
	static const TCHAR* Names[] = { TEXT("Meadow"), TEXT("Dry"), TEXT("ForestFloor"), TEXT("Alpine"), TEXT("Clover") };
	return Names[FMath::Clamp(Style, 0, NumGrass - 1)];
}

void ProcTextures::Sand(int32 Style, int32 Size, TArray<FColor>& Out)
{
	const uint32 Seed = 9100u + uint32(Style) * 31u;
	FProcRandom Rng(Seed);
	const float Scale = Size / 1024.f;
	FPaintCanvas C(Size, FLinearColor::Black);
	switch (Style)
	{
	case 0: // Beach: pale grains, broken shells, a few bits of dark weed.
	{
		GrainyBase(C, FLinearColor(0.50f, 0.43f, 0.30f), 0.12f, 0.05f, Seed);
		Scatter(C, Rng, 260, [&](float X, float Y)
		{
			const FLinearColor Shell = Mix(FLinearColor(0.80f, 0.76f, 0.68f), FLinearColor(0.70f, 0.50f, 0.45f), Rng.Unit() * 0.6f);
			C.Leaf(X, Y, Rng.Range(3.f, 7.f) * Scale, Rng.Range(2.f, 4.f) * Scale, Rng.Range(0.f, 2.f * PI), Shell, true);
		});
		Scatter(C, Rng, 40, [&](float X, float Y)
		{
			C.Blade(X, Y, FMath::Cos(Rng.Range(0.f, 6.28f)), FMath::Sin(Rng.Range(0.f, 6.28f)), Rng.Range(10.f, 30.f) * Scale, 2.f * Scale,
				FLinearColor(0.05f, 0.05f, 0.03f), FLinearColor(0.08f, 0.07f, 0.04f));
		});
		break;
	}
	case 1: // Desert: warm orange grains in wind ripples (crest every 80 cm, steep on the lee side).
	{
		GrainyBase(C, FLinearColor(0.56f, 0.37f, 0.20f), 0.08f, 0.03f, Seed);
		C.Multiply([&](float U, float V)
		{
			const float Phase = V * 5.f + TileFbm(U, V, 3, 3, Seed + 5u) * 0.6f + TileFbm(U, V, 12, 2, Seed + 7u) * 0.08f;
			const float F = Phase - FMath::FloorToFloat(Phase);
			const float Profile = F < 0.75f ? F / 0.75f : (1.f - F) / 0.25f; // gentle windward, steep lee
			const float Lee = F > 0.75f ? 0.9f : 1.f;
			return (0.9f + 0.16f * Profile) * Lee;
		});
		break;
	}
	case 2: // Wet sand at the waterline: dark and smooth, with drying patches and worm casts.
	{
		GrainyBase(C, FLinearColor(0.30f, 0.26f, 0.19f), 0.05f, 0.02f, Seed);
		C.Multiply([&](float U, float V) { return 1.f + 0.18f * FMath::Max(TileFbm(U, V, 6, 4, Seed + 3u), 0.f); });
		Scatter(C, Rng, 120, [&](float X, float Y) { C.Disc(X, Y, Rng.Range(1.5f, 3.f) * Scale, FLinearColor(0.20f, 0.17f, 0.12f)); });
		break;
	}
	case 3: // White coral sand with pink and white coral fragments.
	{
		GrainyBase(C, FLinearColor(0.56f, 0.52f, 0.43f), 0.1f, 0.03f, Seed);
		Scatter(C, Rng, 420, [&](float X, float Y)
		{
			const FLinearColor Frag = Rng.Unit() < 0.3f ? FLinearColor(0.62f, 0.40f, 0.37f) : FLinearColor(0.72f, 0.70f, 0.64f);
			C.Pebble(X, Y, Rng.Range(2.f, 6.f) * Scale, Rng.Range(1.5f, 3.5f) * Scale, Rng.Range(0.f, PI), Frag);
		});
		break;
	}
	default: // Pebbly grey sand of the sea floor.
	{
		GrainyBase(C, FLinearColor(0.30f, 0.29f, 0.27f), 0.14f, 0.08f, Seed);
		Scatter(C, Rng, 700, [&](float X, float Y)
		{
			const float G = Rng.Range(0.12f, 0.45f);
			const FLinearColor Stone(G * Rng.Range(0.95f, 1.1f), G, G * Rng.Range(0.85f, 1.f));
			const float R = Rng.Range(3.f, 12.f) * Scale;
			C.Pebble(X, Y, R, R * Rng.Range(0.6f, 0.95f), Rng.Range(0.f, PI), Stone);
		});
		break;
	}
	}
	C.ToSRGB(Out);
}

void ProcTextures::Grass(int32 Style, int32 Size, TArray<FColor>& Out)
{
	const uint32 Seed = 9500u + uint32(Style) * 37u;
	FProcRandom Rng(Seed);
	const float Scale = Size / 1024.f;
	const float Area = Scale * Scale;
	FPaintCanvas C(Size, FLinearColor::Black);
	// Soil underneath, darker in hollows.
	const FLinearColor Soil = Style == 1 ? FLinearColor(0.12f, 0.09f, 0.05f) : (Style == 2 ? FLinearColor(0.034f, 0.046f, 0.018f) : FLinearColor(0.055f, 0.04f, 0.025f));
	GrainyBase(C, Soil, 0.2f, 0.05f, Seed);
	switch (Style)
	{
	case 0: // Lush meadow.
		PaintBlades(C, Rng, int32(36000 * Area), 18.f, 55.f, 3.2f, FLinearColor(0.035f, 0.08f, 0.015f), FLinearColor(0.11f, 0.21f, 0.04f), 0.04f, FLinearColor(0.22f, 0.19f, 0.08f));
		break;
	case 1: // Dry golden grass, a little green left at the base.
		PaintBlades(C, Rng, int32(9000 * Area), 12.f, 30.f, 2.6f, FLinearColor(0.05f, 0.07f, 0.02f), FLinearColor(0.10f, 0.12f, 0.04f));
		PaintBlades(C, Rng, int32(24000 * Area), 22.f, 60.f, 2.8f, FLinearColor(0.20f, 0.15f, 0.06f), FLinearColor(0.42f, 0.33f, 0.15f));
		break;
	case 2: // Forest floor: green with moss and thin grass, with fallen leaves and twigs lying on it.
	{
		C.Multiply([&](float U, float V)
		{
			return 1.f + 0.6f * FMath::Clamp(TileFbm(U, V, 8, 4, Seed + 1u) * 2.f, 0.f, 1.f);
		});
		Scatter(C, Rng, int32(30000 * Area), [&](float X, float Y)
		{
			// Moss tufts.
			const float M = TileFbm(X / C.Size, Y / C.Size, 8, 4, Seed + 1u);
			if (M > -0.25f)
			{
				C.Disc(X, Y, Rng.Range(1.f, 2.5f) * Scale, Mix(FLinearColor(0.03f, 0.065f, 0.015f), FLinearColor(0.07f, 0.13f, 0.025f), Rng.Unit()));
			}
		});
		PaintBlades(C, Rng, int32(20000 * Area), 15.f, 42.f, 2.8f, FLinearColor(0.03f, 0.07f, 0.015f), FLinearColor(0.085f, 0.165f, 0.032f));
		Scatter(C, Rng, int32(650 * Area), [&](float X, float Y)
		{
			const FLinearColor LeafC = Mix(FLinearColor(0.07f, 0.035f, 0.015f), FLinearColor(0.16f, 0.10f, 0.035f), Rng.Unit()) * Rng.Range(0.7f, 1.1f);
			C.Leaf(X, Y, Rng.Range(6.f, 14.f) * Scale, Rng.Range(3.f, 6.f) * Scale, Rng.Range(0.f, 2.f * PI), LeafC);
		});
		Scatter(C, Rng, int32(70 * Area), [&](float X, float Y)
		{
			const float A = Rng.Range(0.f, 2.f * PI);
			C.Blade(X, Y, FMath::Cos(A), FMath::Sin(A), Rng.Range(40.f, 130.f) * Scale, Rng.Range(3.f, 6.f) * Scale, FLinearColor(0.10f, 0.07f, 0.045f),
				FLinearColor(0.16f, 0.11f, 0.07f));
		});
		PaintBlades(C, Rng, int32(5000 * Area), 15.f, 40.f, 2.6f, FLinearColor(0.03f, 0.065f, 0.015f), FLinearColor(0.08f, 0.15f, 0.03f));
		break;
	}
	case 3: // Alpine turf: short, dense and olive-brown, with little stones.
		PaintBlades(C, Rng, int32(46000 * Area), 8.f, 20.f, 2.4f, FLinearColor(0.05f, 0.07f, 0.025f), FLinearColor(0.15f, 0.16f, 0.07f), 0.15f, FLinearColor(0.20f, 0.16f, 0.09f));
		Scatter(C, Rng, int32(160 * Area), [&](float X, float Y)
		{
			const float G = Rng.Range(0.18f, 0.38f);
			const float R = Rng.Range(3.f, 9.f) * Scale;
			C.Pebble(X, Y, R, R * Rng.Range(0.6f, 0.95f), Rng.Range(0.f, PI), FLinearColor(G, G * 0.97f, G * 0.92f));
		});
		break;
	default: // Clover and wildflowers among the grass.
	{
		PaintBlades(C, Rng, int32(22000 * Area), 16.f, 45.f, 3.f, FLinearColor(0.035f, 0.08f, 0.015f), FLinearColor(0.10f, 0.19f, 0.04f));
		Scatter(C, Rng, int32(900 * Area), [&](float X, float Y)
		{
			const FLinearColor Cl = Mix(FLinearColor(0.035f, 0.09f, 0.02f), FLinearColor(0.07f, 0.15f, 0.035f), Rng.Unit());
			const float R = Rng.Range(4.f, 6.5f) * Scale;
			const float A0 = Rng.Range(0.f, 2.f * PI);
			for (int32 k = 0; k < 3; ++k)
			{
				const float A = A0 + k * 2.094f;
				C.Leaf(X + FMath::Cos(A) * R, Y + FMath::Sin(A) * R, R, R * 0.9f, A, Cl, true);
			}
		});
		Scatter(C, Rng, int32(260 * Area), [&](float X, float Y)
		{
			const float R = Rng.Unit();
			const FLinearColor F = R < 0.5f ? FLinearColor(0.85f, 0.85f, 0.80f) : (R < 0.8f ? FLinearColor(0.85f, 0.65f, 0.05f) : FLinearColor(0.45f, 0.2f, 0.6f));
			C.Disc(X, Y, Rng.Range(2.f, 3.5f) * Scale, F);
			C.Disc(X, Y, 1.f * Scale, FLinearColor(0.8f, 0.6f, 0.05f));
		});
		break;
	}
	}
	// Broad patches of lighter and darker growth so the tile doesn't look flat.
	C.Multiply([&](float U, float V) { return 0.9f + 0.2f * (TileFbm(U, V, 2, 3, Seed + 11u) * 0.5f + 0.5f); });
	C.ToSRGB(Out);
}

// ---------------------------------------------------------------------------------------------------------
// Bark and leaf veins
// ---------------------------------------------------------------------------------------------------------

namespace
{
/** Value noise that repeats every PeriodX cells across and PeriodY cells along (stretched patterns that still tile). */
float TileNoise2(float U, float V, int32 PeriodX, int32 PeriodY, uint32 Seed)
{
	const float X = U * PeriodX, Y = V * PeriodY;
	const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
	const float Fx = X - X0, Fy = Y - Y0;
	auto H = [&](int32 Ix, int32 Iy)
	{
		Ix = ((Ix % PeriodX) + PeriodX) % PeriodX;
		Iy = ((Iy % PeriodY) + PeriodY) % PeriodY;
		return FProcNoise::HashToUnit(FProcNoise::Hash(uint32(Ix), uint32(Iy), Seed)) * 2.f - 1.f;
	};
	const float Sx = Fx * Fx * (3.f - 2.f * Fx);
	const float Sy = Fy * Fy * (3.f - 2.f * Fy);
	return FMath::Lerp(FMath::Lerp(H(X0, Y0), H(X0 + 1, Y0), Sx), FMath::Lerp(H(X0, Y0 + 1), H(X0 + 1, Y0 + 1), Sx), Sy);
}

/** Tiling Voronoi cells (PeriodX across, PeriodY along): distance to the nearest and second nearest cell point. */
void TileVoronoi(float U, float V, int32 PeriodX, int32 PeriodY, uint32 Seed, float& OutF1, float& OutF2, uint32& OutId)
{
	const float X = U * PeriodX, Y = V * PeriodY;
	const int32 X0 = FMath::FloorToInt32(X), Y0 = FMath::FloorToInt32(Y);
	OutF1 = OutF2 = 1e9f;
	OutId = 0;
	for (int32 Dy = -2; Dy <= 2; ++Dy)
	{
		for (int32 Dx = -2; Dx <= 2; ++Dx)
		{
			const int32 Cx = X0 + Dx, Cy = Y0 + Dy;
			const int32 Ix = ((Cx % PeriodX) + PeriodX) % PeriodX, Iy = ((Cy % PeriodY) + PeriodY) % PeriodY;
			const uint32 H = FProcNoise::Hash(uint32(Ix), uint32(Iy), Seed);
			const float Px = Cx + 0.15f + 0.7f * FProcNoise::HashToUnit(H);
			const float Py = Cy + 0.15f + 0.7f * FProcNoise::HashToUnit(H * 2654435761u + 7u);
			const float D = FMath::Sqrt(FMath::Square(X - Px) + FMath::Square(Y - Py));
			if (D < OutF1)
			{
				OutF2 = OutF1;
				OutF1 = D;
				OutId = H;
			}
			else if (D < OutF2)
			{
				OutF2 = D;
			}
		}
	}
}

/** Detail (linear grey) and tangent-space normal maps from a height and detail function over the tile. */
void BakeDetailMaps(int32 Size, bool bWrap, float NormalStrength, TFunctionRef<void(float U, float V, float& Height, float& Detail)> F,
	TArray<FColor>& OutDetail, TArray<FColor>& OutNormal)
{
	TArray<float> H, D;
	H.SetNumUninitialized(Size * Size);
	D.SetNumUninitialized(Size * Size);
	ParallelFor(Size, [&](int32 Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			float Ht = 0.f, Dt = 0.5f;
			F((X + 0.5f) / Size, (Y + 0.5f) / Size, Ht, Dt);
			H[Y * Size + X] = Ht;
			D[Y * Size + X] = Dt;
		}
	});
	OutDetail.SetNumUninitialized(Size * Size);
	OutNormal.SetNumUninitialized(Size * Size);
	auto At = [&](int32 X, int32 Y)
	{
		if (bWrap)
		{
			X = ((X % Size) + Size) % Size;
			Y = ((Y % Size) + Size) % Size;
		}
		else
		{
			X = FMath::Clamp(X, 0, Size - 1);
			Y = FMath::Clamp(Y, 0, Size - 1);
		}
		return H[Y * Size + X];
	};
	for (int32 Y = 0; Y < Size; ++Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			const uint8 G = uint8(FMath::Clamp(D[Y * Size + X], 0.f, 1.f) * 255.f + 0.5f);
			OutDetail[Y * Size + X] = FColor(G, G, G, 255);
			const float Dx = (At(X + 1, Y) - At(X - 1, Y)) * 0.5f * NormalStrength;
			const float Dy = (At(X, Y + 1) - At(X, Y - 1)) * 0.5f * NormalStrength;
			const FVector3f N = FVector3f(-Dx, -Dy, 1.f).GetSafeNormal();
			OutNormal[Y * Size + X] = FColor(uint8((N.X * 0.5f + 0.5f) * 255.f), uint8((N.Y * 0.5f + 0.5f) * 255.f), uint8((N.Z * 0.5f + 0.5f) * 255.f), 255);
		}
	}
}

float SmoothStepF(float A, float B, float X)
{
	const float T = FMath::Clamp((X - A) / (B - A), 0.f, 1.f);
	return T * T * (3.f - 2.f * T);
}
} // namespace

const TCHAR* ProcTextures::BarkName(EBark Type)
{
	static const TCHAR* Names[] = { TEXT("Furrowed"), TEXT("Birch"), TEXT("Smooth"), TEXT("Plated"), TEXT("Scaly"), TEXT("Palm"), TEXT("Fibrous") };
	return Names[FMath::Clamp(int32(Type), 0, int32(EBark::Count) - 1)];
}

const TCHAR* ProcTextures::VeinsName(EVeins Type)
{
	static const TCHAR* Names[] = { TEXT("Pinnate"), TEXT("Palmate"), TEXT("Narrow"), TEXT("Needle") };
	return Names[FMath::Clamp(int32(Type), 0, int32(EVeins::Count) - 1)];
}

void ProcTextures::Bark(EBark Type, int32 Size, TArray<FColor>& OutDetail, TArray<FColor>& OutNormal)
{
	const uint32 Seed = 4400u + uint32(Type) * 97u;
	switch (Type)
	{
	case EBark::Furrowed:
		BakeDetailMaps(Size, true, 18.f, [&](float U, float V, float& H, float& D)
		{
			// Corky ridges running up the trunk, wandering and splitting, cut across by cracks.
			const float Wander = TileFbm(U, V, 3, 3, Seed) * 0.9f + TileNoise2(U, V, 9, 3, Seed + 5u) * 0.35f;
			const float Ridge = FMath::Pow(0.5f + 0.5f * FMath::Cos(2.f * PI * (U * 9.f + Wander)), 0.55f);
			const float CrackN = TileNoise2(U, V, 18, 6, Seed + 9u) + TileNoise2(U, V, 36, 12, Seed + 13u) * 0.4f;
			const float Crack = SmoothStepF(0.09f, 0.f, FMath::Abs(CrackN)) * Ridge;
			const float Fine = TileFbm(U, V, 48, 2, Seed + 3u);
			H = Ridge * (1.f - 0.75f * Crack) + Fine * 0.08f;
			D = 0.28f + 0.3f * Ridge - 0.12f * Crack + Fine * 0.05f + TileFbm(U, V, 4, 2, Seed + 21u) * 0.05f;
		}, OutDetail, OutNormal);
		break;
	case EBark::Birch:
		BakeDetailMaps(Size, true, 6.f, [&](float U, float V, float& H, float& D)
		{
			// Chalky white with short dark horizontal dashes (lenticels) and the odd dark scar.
			const int32 Rows = 36;
			const int32 Row = FMath::FloorToInt32(V * Rows);
			const float Dv = V * Rows - Row - 0.5f;
			const float Uc = U * 7.f + FProcNoise::HashToUnit(FProcNoise::Hash(uint32(Row % Rows), Seed));
			const int32 Cell = FMath::FloorToInt32(Uc);
			const uint32 Hc = FProcNoise::Hash(uint32(((Cell % 7) + 7) % 7), uint32(Row % Rows), Seed + 1u);
			const float Du = Uc - Cell - 0.5f;
			const float Len = 0.12f + 0.3f * FProcNoise::HashToUnit(Hc * 31u);
			const float Dash = FProcNoise::HashToUnit(Hc) < 0.6f ? SmoothStepF(Len, Len * 0.7f, FMath::Abs(Du)) * SmoothStepF(0.16f, 0.06f, FMath::Abs(Dv)) : 0.f;
			const float Scar = SmoothStepF(0.38f, 0.5f, TileFbm(U, V, 3, 4, Seed + 7u));
			const float Mottle = TileFbm(U, V, 8, 3, Seed + 11u);
			H = -Dash * 0.6f - Scar * 0.3f + Mottle * 0.05f;
			D = FMath::Lerp(FMath::Lerp(0.56f + Mottle * 0.03f, 0.1f, Dash), 0.12f, Scar * 0.85f);
		}, OutDetail, OutNormal);
		break;
	case EBark::Smooth:
		BakeDetailMaps(Size, true, 6.f, [&](float U, float V, float& H, float& D)
		{
			// Smooth grey skin: blotched with paler and darker patches (lichen, old wounds), short breathing slits across
			// it, faint rings and a few wrinkles.
			const float M1 = TileFbm(U, V, 4, 3, Seed);
			const float M2 = TileFbm(U, V, 24, 2, Seed + 3u);
			const float Patch = SmoothStepF(0.08f, 0.3f, TileFbm(U, V, 5, 4, Seed + 7u));
			const float Shade = SmoothStepF(0.1f, 0.35f, TileFbm(U, V, 3, 4, Seed + 11u));
			const float Slit = SmoothStepF(0.22f, 0.42f, TileNoise2(U, V, 10, 44, Seed + 13u));
			const float Wrinkle = SmoothStepF(0.1f, 0.f, FMath::Abs(TileNoise2(U + M1 * 0.05f, V, 5, 16, Seed + 17u))) * Shade;
			const float Rings = 0.5f + 0.5f * FMath::Cos(2.f * PI * (V * 14.f + M1 * 0.4f));
			H = M2 * 0.35f + Rings * 0.1f - Slit * 0.45f - Wrinkle * 0.3f + Patch * 0.08f;
			D = 0.47f + M1 * 0.1f + M2 * 0.07f + Patch * 0.13f - Shade * 0.08f - Slit * 0.14f - Wrinkle * 0.08f - Rings * 0.02f;
		}, OutDetail, OutNormal);
		break;
	case EBark::Plated:
		BakeDetailMaps(Size, true, 7.f, [&](float U, float V, float& H, float& D)
		{
			// Long ragged plates running up the trunk, between meandering furrows, broken here and there across, each
			// peeling in thin layers.
			constexpr int32 Columns = 7, Rows = 2;
			const float Wu = U + TileFbm(U, V, 3, 3, Seed + 3u) * 0.09f + TileNoise2(U, V, 17, 9, Seed + 5u) * 0.012f;
			const float X = Wu * Columns;
			const int32 Col = FMath::FloorToInt32(X);
			const float Fx = X - Col;
			const uint32 ColHash = FProcNoise::Hash(uint32(((Col % Columns) + Columns) % Columns), Seed + 1u);
			const float Y = V * Rows + FProcNoise::HashToUnit(ColHash) + TileNoise2(U, V, 12, 6, Seed + 7u) * 0.12f;
			const int32 Row = FMath::FloorToInt32(Y);
			const float Fy = Y - Row;
			const uint32 Id = FProcNoise::Hash(ColHash, uint32(((Row % Rows) + Rows) % Rows), Seed + 2u);
			const float Ragged = TileFbm(U, V, 14, 3, Seed + 9u);
			const float Furrow = SmoothStepF(0.2f, 0.02f, FMath::Min(Fx, 1.f - Fx) + Ragged * 0.12f);
			const float Break = SmoothStepF(0.045f, 0.005f, FMath::Min(Fy, 1.f - Fy) + Ragged * 0.03f);
			const float Dark = FMath::Max(Furrow, Break * 0.7f);
			const float Layer = TileNoise2(U + Ragged * 0.03f, V, 26, 9, Seed + 11u) * 0.7f + TileNoise2(U, V, 52, 18, Seed + 13u) * 0.3f;
			const float Step = FMath::FloorToFloat((Layer + 1.f) * 3.f) / 6.f; // (the layers' edges)
			const float Fine = TileFbm(U, V, 56, 2, Seed + 15u);
			H = (1.f - Dark) * (0.65f + Step * 0.45f) + Fine * 0.06f;
			D = (0.43f + 0.08f * FProcNoise::HashToUnit(Id) + Step * 0.1f + Fine * 0.05f) * (1.f - 0.36f * Dark);
		}, OutDetail, OutNormal);
		break;
	case EBark::Scaly:
		BakeDetailMaps(Size, true, 4.f, [&](float U, float V, float& H, float& D)
		{
			// Thin flaking scales of uneven size, each lifting a little at its lower edge.
			float F1, F2;
			uint32 Id;
			const float Warp = TileFbm(U, V, 6, 3, Seed + 3u);
			const float Wu = U + Warp * 0.08f, Wv = V + TileFbm(U, V, 7, 3, Seed + 5u) * 0.07f;
			TileVoronoi(Wu, Wv, 16, 11, Seed, F1, F2, Id);
			const float Edge = F2 - F1;
			const float Tone = FProcNoise::HashToUnit(Id);
			const float Lip = SmoothStepF(0.01f, 0.2f, Edge + TileNoise2(U, V, 40, 40, Seed + 7u) * 0.08f);
			const float Fine = TileFbm(U, V, 40, 2, Seed + 9u);
			H = Lip * (0.4f + 0.6f * Tone) + Fine * 0.2f;
			D = (0.4f + 0.16f * Tone + Fine * 0.08f + Warp * 0.04f) * (0.84f + 0.16f * Lip);
		}, OutDetail, OutNormal);
		break;
	case EBark::Palm:
		BakeDetailMaps(Size, true, 12.f, [&](float U, float V, float& H, float& D)
		{
			// Rings of old leaf scars, with fibres running up between them.
			const float Wobble = TileFbm(U, V, 3, 2, Seed) * 0.08f;
			const float Ring = FMath::Frac(V * 5.f + Wobble);
			const float Scar = SmoothStepF(0.12f, 0.f, Ring) + SmoothStepF(0.92f, 1.f, Ring) * 0.5f;
			const float Fibre = TileNoise2(U, V, 64, 5, Seed + 3u) * 0.6f + TileNoise2(U, V, 128, 10, Seed + 5u) * 0.4f;
			H = -Scar * 0.8f + Fibre * 0.15f + SmoothStepF(0.f, 0.5f, Ring) * 0.2f;
			D = 0.5f - Scar * 0.22f + Fibre * 0.06f;
		}, OutDetail, OutNormal);
		break;
	default: // Fibrous
		BakeDetailMaps(Size, true, 8.f, [&](float U, float V, float& H, float& D)
		{
			// Long stringy fibres and shallow grooves running up the trunk.
			const float F1 = TileNoise2(U, V, 48, 3, Seed);
			const float F2 = TileNoise2(U, V, 96, 6, Seed + 3u);
			const float Groove = SmoothStepF(0.25f, 0.f, FMath::Abs(TileNoise2(U, V, 16, 2, Seed + 7u)));
			H = F1 * 0.4f + F2 * 0.2f - Groove * 0.5f;
			D = 0.5f + F1 * 0.08f + F2 * 0.05f - Groove * 0.1f;
		}, OutDetail, OutNormal);
		break;
	}
}

void ProcTextures::LeafVeins(EVeins Type, int32 Size, TArray<FColor>& OutDetail, TArray<FColor>& OutNormal)
{
	const uint32 Seed = 5100u + uint32(Type) * 53u;
	BakeDetailMaps(Size, false, 10.f, [&](float U, float V, float& H, float& D)
	{
		const float X = U - 0.5f;
		const float Ax = FMath::Abs(X);
		const float Fine = TileFbm(U, V, 32, 2, Seed) * 0.5f + TileFbm(U, V, 8, 2, Seed + 3u) * 0.5f;
		float Veins = 0.f;
		switch (Type)
		{
		case EVeins::Pinnate:
		{
			// A midrib with side veins curving out towards the tip.
			const float Mid = SmoothStepF(0.02f + 0.012f * (1.f - V), 0.f, Ax);
			const float S = FMath::Frac((V - Ax * 1.15f - Ax * Ax * 0.6f) * 7.f);
			const float Side = SmoothStepF(0.09f, 0.f, FMath::Abs(S - 0.5f) - 0.4f) * SmoothStepF(0.01f, 0.05f, Ax) * (1.f - SmoothStepF(0.32f, 0.48f, Ax));
			Veins = FMath::Max(Mid, Side * 0.7f);
			break;
		}
		case EVeins::Palmate:
		{
			// Five veins fanning from the stalk, each with little side veins.
			const float Dy = V + 0.03f;
			const float Ang = FMath::Atan2(X, Dy);
			const float R = FMath::Sqrt(X * X + Dy * Dy);
			float Best = 1e9f;
			for (const float A : { 0.f, 0.6f, -0.6f, 1.2f, -1.2f })
			{
				Best = FMath::Min(Best, FMath::Abs(Ang - A) * R);
			}
			const float Main = SmoothStepF(0.016f, 0.f, Best);
			const float S = FMath::Frac(R * 14.f - Best * 6.f);
			const float Side = SmoothStepF(0.1f, 0.f, FMath::Abs(S - 0.5f) - 0.38f) * SmoothStepF(0.012f, 0.03f, Best) * SmoothStepF(0.12f, 0.03f, Best);
			Veins = FMath::Max(Main, Side * 0.6f);
			break;
		}
		case EVeins::Narrow:
		{
			// Parallel veins along the blade.
			const float L = FMath::Abs(FMath::Frac(X * 8.f + 0.5f) - 0.5f);
			Veins = FMath::Max(SmoothStepF(0.018f, 0.f, Ax), SmoothStepF(0.06f, 0.f, L) * 0.5f);
			break;
		}
		default: // Needle
		{
			// Rows of fine needles pointing out and forwards from the twig down the middle.
			const float T = V * 26.f - Ax * 13.f;
			const float Needle = FMath::Pow(0.5f + 0.5f * FMath::Cos(2.f * PI * T), 3.f);
			const float Twig = SmoothStepF(0.035f, 0.f, Ax);
			H = Needle * 0.8f - Twig * 0.2f;
			D = 0.26f + 0.36f * Needle - 0.12f * Twig + Fine * 0.04f + 0.05f * V;
			return;
		}
		}
		// Veins are a little lighter and sunk into the blade; the edges are a touch darker.
		H = -Veins * 0.6f + Fine * 0.08f;
		D = 0.47f + 0.1f * Veins + Fine * 0.035f + 0.04f * V - 0.05f * SmoothStepF(0.36f, 0.5f, Ax);
	}, OutDetail, OutNormal);
}
// ---------------------------------------------------------------------------------------------------------
// Soil under the lawn
// ---------------------------------------------------------------------------------------------------------

const TCHAR* ProcTextures::SoilName(int32 Style)
{
	static const TCHAR* Names[] = { TEXT("Mud"), TEXT("Earth") };
	return Names[FMath::Clamp(Style, 0, NumSoil - 1)];
}

void ProcTextures::Soil(int32 Style, int32 Size, TArray<FColor>& Out)
{
	const uint32 Seed = 9900u + uint32(Style) * 41u;
	FProcRandom Rng(Seed);
	const float Scale = Size / 1024.f;
	const float Area = Scale * Scale;
	FPaintCanvas C(Size, FLinearColor::Black);
	if (Style == 0)
	{
		// Wet mud: dark brown, darker and smoother where it is wettest, with trodden lumps, small stones, old roots
		// and bits of dead grass pressed into it.
		GrainyBase(C, FLinearColor(0.038f, 0.03f, 0.021f), 0.16f, 0.05f, Seed);
		C.Multiply([&](float U, float V)
		{
			const float Wet = FMath::Clamp(TileFbm(U, V, 3, 4, Seed + 3u) * 1.6f, -1.f, 1.f);
			return 1.f + 0.22f * Wet - 0.1f * FMath::Max(TileFbm(U, V, 12, 3, Seed + 5u), 0.f);
		});
		Scatter(C, Rng, int32(700 * Area), [&](float X, float Y)
		{
			const float R = Rng.Range(3.f, 9.f) * Scale;
			C.Pebble(X, Y, R, R * Rng.Range(0.55f, 0.9f), Rng.Range(0.f, PI), FLinearColor(0.048f, 0.037f, 0.026f) * Rng.Range(0.85f, 1.3f));
		});
		Scatter(C, Rng, int32(220 * Area), [&](float X, float Y)
		{
			const float G = Rng.Range(0.13f, 0.3f);
			const float R = Rng.Range(2.5f, 7.f) * Scale;
			C.Pebble(X, Y, R, R * Rng.Range(0.6f, 0.95f), Rng.Range(0.f, PI), FLinearColor(G, G * 0.93f, G * 0.85f));
		});
		Scatter(C, Rng, int32(260 * Area), [&](float X, float Y)
		{
			const float A = Rng.Range(0.f, 2.f * PI);
			const bool bRoot = Rng.Unit() < 0.4f;
			const FLinearColor C0 = bRoot ? FLinearColor(0.05f, 0.035f, 0.02f) : FLinearColor(0.1f, 0.08f, 0.035f);
			const FLinearColor C1 = bRoot ? FLinearColor(0.09f, 0.06f, 0.035f) : FLinearColor(0.2f, 0.16f, 0.07f);
			C.Blade(X, Y, FMath::Cos(A), FMath::Sin(A), Rng.Range(18.f, 60.f) * Scale, (bRoot ? Rng.Range(2.f, 4.f) : Rng.Range(1.5f, 2.6f)) * Scale, C0, C1);
		});
		// Little puddles: darker and smooth.
		C.Multiply([&](float U, float V) { return TileFbm(U, V, 5, 3, Seed + 9u) > 0.42f ? 0.72f : 1.f; });
	}
	else
	{
		// Dry earth: dusty brown, cracked into plates, with pebbles and straw.
		GrainyBase(C, FLinearColor(0.095f, 0.072f, 0.048f), 0.14f, 0.06f, Seed);
		C.Multiply([&](float U, float V)
		{
			float F1, F2;
			uint32 Id;
			TileVoronoi(U, V, 14, 14, Seed + 1u, F1, F2, Id);
			const float Crack = FMath::Clamp((F2 - F1) / 0.06f, 0.f, 1.f); // 0 along a crack
			const float Plate = 0.92f + 0.12f * FProcNoise::HashToUnit(Id);
			return Plate * FMath::Lerp(0.45f, 1.f, Crack) * (1.f + 0.12f * TileFbm(U, V, 4, 3, Seed + 3u));
		});
		Scatter(C, Rng, int32(380 * Area), [&](float X, float Y)
		{
			const float G = Rng.Range(0.16f, 0.36f);
			const float R = Rng.Range(2.5f, 8.f) * Scale;
			C.Pebble(X, Y, R, R * Rng.Range(0.6f, 0.95f), Rng.Range(0.f, PI), FLinearColor(G, G * 0.9f, G * 0.78f));
		});
		Scatter(C, Rng, int32(420 * Area), [&](float X, float Y)
		{
			const float A = Rng.Range(0.f, 2.f * PI);
			C.Blade(X, Y, FMath::Cos(A), FMath::Sin(A), Rng.Range(15.f, 50.f) * Scale, Rng.Range(1.5f, 2.6f) * Scale, FLinearColor(0.16f, 0.12f, 0.06f),
				FLinearColor(0.34f, 0.27f, 0.13f));
		});
	}
	// Broad patches so the tile doesn't look flat.
	C.Multiply([&](float U, float V) { return 0.9f + 0.2f * (TileFbm(U, V, 2, 3, Seed + 11u) * 0.5f + 0.5f); });
	C.ToSRGB(Out);
}
// ---------------------------------------------------------------------------------------------------------
// Clouds
// ---------------------------------------------------------------------------------------------------------

namespace
{
uint32 CloudHash(int32 X, int32 Y, int32 Z, uint32 Seed)
{
	uint32 H = uint32(X) * 0x8da6b343u ^ uint32(Y) * 0xd8163841u ^ uint32(Z) * 0xcb1ab31fu ^ (Seed + 1u) * 0x165667b1u;
	H ^= H >> 13;
	H *= 0x5bd1e995u;
	H ^= H >> 15;
	H *= 0x27d4eb2du;
	H ^= H >> 16;
	return H;
}

float CloudRand(uint32 H) { return float(H & 0xffffffu) / float(0x1000000); }

int32 WrapCell(int32 V, int32 P) { return ((V % P) + P) % P; }

float Quintic(float T) { return T * T * T * (T * (T * 6.f - 15.f) + 10.f); }

/** Gradient noise on a lattice that repeats every P cells along each axis (Q in cells), about -1..1. */
float TilePerlin3(const FVector3f& Q, int32 P, uint32 Seed)
{
	static const FVector3f Grad[12] = { FVector3f(1, 1, 0), FVector3f(-1, 1, 0), FVector3f(1, -1, 0), FVector3f(-1, -1, 0), FVector3f(1, 0, 1), FVector3f(-1, 0, 1),
		FVector3f(1, 0, -1), FVector3f(-1, 0, -1), FVector3f(0, 1, 1), FVector3f(0, -1, 1), FVector3f(0, 1, -1), FVector3f(0, -1, -1) };
	const int32 X0 = FMath::FloorToInt32(Q.X), Y0 = FMath::FloorToInt32(Q.Y), Z0 = FMath::FloorToInt32(Q.Z);
	const FVector3f F(Q.X - X0, Q.Y - Y0, Q.Z - Z0);
	auto Corner = [&](int32 Dx, int32 Dy, int32 Dz)
	{
		const uint32 H = CloudHash(WrapCell(X0 + Dx, P), WrapCell(Y0 + Dy, P), WrapCell(Z0 + Dz, P), Seed);
		return FVector3f::DotProduct(Grad[H % 12u], F - FVector3f(float(Dx), float(Dy), float(Dz)));
	};
	const float Sx = Quintic(F.X), Sy = Quintic(F.Y), Sz = Quintic(F.Z);
	const float A = FMath::Lerp(FMath::Lerp(Corner(0, 0, 0), Corner(1, 0, 0), Sx), FMath::Lerp(Corner(0, 1, 0), Corner(1, 1, 0), Sx), Sy);
	const float B = FMath::Lerp(FMath::Lerp(Corner(0, 0, 1), Corner(1, 0, 1), Sx), FMath::Lerp(Corner(0, 1, 1), Corner(1, 1, 1), Sx), Sy);
	return FMath::Lerp(A, B, Sz);
}

/** Cellular noise repeating every P cells: 1 at the feature points, falling to 0 a cell away. */
float TileWorley3(const FVector3f& Q, int32 P, uint32 Seed)
{
	const int32 X0 = FMath::FloorToInt32(Q.X), Y0 = FMath::FloorToInt32(Q.Y), Z0 = FMath::FloorToInt32(Q.Z);
	float Best = 9.f;
	for (int32 Dz = -1; Dz <= 1; ++Dz)
	{
		for (int32 Dy = -1; Dy <= 1; ++Dy)
		{
			for (int32 Dx = -1; Dx <= 1; ++Dx)
			{
				const int32 Cx = X0 + Dx, Cy = Y0 + Dy, Cz = Z0 + Dz;
				const uint32 H = CloudHash(WrapCell(Cx, P), WrapCell(Cy, P), WrapCell(Cz, P), Seed);
				const FVector3f Feature(Cx + CloudRand(H), Cy + CloudRand(H * 747796405u + 1u), Cz + CloudRand(H * 2891336453u + 7u));
				Best = FMath::Min(Best, (Q - Feature).SizeSquared());
			}
		}
	}
	return 1.f - FMath::Clamp(FMath::Sqrt(Best), 0.f, 1.f);
}

/** Replaces each value by its rank (0..1), so the values are spread evenly. */
void Equalize(TArray<float>& V)
{
	TArray<int32> Order;
	Order.SetNumUninitialized(V.Num());
	for (int32 i = 0; i < V.Num(); ++i)
	{
		Order[i] = i;
	}
	Order.Sort([&V](int32 A, int32 B) { return V[A] < V[B]; });
	const float Den = float(FMath::Max(V.Num() - 1, 1));
	for (int32 r = 0; r < Order.Num(); ++r)
	{
		V[Order[r]] = float(r) / Den;
	}
}
} // namespace

void ProcTextures::CloudCover(int32 Size, TArray<FColor>& Out)
{
	TArray<float> R, G, B;
	R.SetNumUninitialized(Size * Size);
	G.SetNumUninitialized(Size * Size);
	B.SetNumUninitialized(Size * Size);
	ParallelFor(Size, [&](int32 Y)
	{
		for (int32 X = 0; X < Size; ++X)
		{
			const float U = (X + 0.5f) / Size, V = (Y + 0.5f) / Size;
			// Lumpy fields: fractal noise with round cells mixed in, so the clouds come in heaps rather than streaks.
			const FVector3f Q(U, V, 0.37f);
			const float Big = TileFbm(U, V, 3, 5, 71u) + 0.45f * TileWorley3(Q * 6.f, 6, 73u) + 0.2f * TileWorley3(Q * 12.f, 12, 79u);
			const float Small = TileFbm(U, V, 6, 5, 83u) + 0.5f * TileWorley3(Q * 10.f, 10, 89u) + 0.25f * TileWorley3(Q * 20.f, 20, 97u);
			R[Y * Size + X] = Big;
			G[Y * Size + X] = Small;
			// Smooth and broad: how high each cloud's base sits.
			B[Y * Size + X] = TileFbm(U, V, 2, 3, 101u);
		}
	});
	Equalize(R);
	Equalize(G);
	Equalize(B);
	Out.SetNumUninitialized(Size * Size);
	for (int32 i = 0; i < Size * Size; ++i)
	{
		Out[i] = FColor(uint8(FMath::RoundToInt32(R[i] * 255.f)), uint8(FMath::RoundToInt32(G[i] * 255.f)), uint8(FMath::RoundToInt32(B[i] * 255.f)), 255);
	}
}

void ProcTextures::CloudNoise(int32 Size, TArray<FColor>& Out)
{
	CloudNoiseSlices(Size, 0, Size, Out);
}

void ProcTextures::CloudNoiseSlices(int32 Size, int32 FirstZ, int32 NumZ, TArray<FColor>& Out)
{
	Out.SetNumUninitialized(Size * Size * NumZ);
	ParallelFor(NumZ, [&](int32 Slice)
	{
		const int32 Z = ((FirstZ + Slice) % Size + Size) % Size;
		for (int32 Y = 0; Y < Size; ++Y)
		{
			for (int32 X = 0; X < Size; ++X)
			{
				const FVector3f Q((X + 0.5f) / Size, (Y + 0.5f) / Size, (Z + 0.5f) / Size);
				// Billows: fractal gradient noise pushed up where the round Worley cells are (Perlin-Worley).
				float Perlin = 0.f, Amp = 1.f, Norm = 0.f;
				for (int32 o = 0, P = 4; o < 4; ++o, P *= 2)
				{
					Perlin += TilePerlin3(Q * float(P), P, 11u + o) * Amp;
					Norm += Amp;
					Amp *= 0.5f;
				}
				Perlin = FMath::Clamp(0.5f + 0.75f * Perlin / Norm, 0.f, 1.f);
				const float W4 = TileWorley3(Q * 4.f, 4, 21u), W8 = TileWorley3(Q * 8.f, 8, 22u), W16 = TileWorley3(Q * 16.f, 16, 23u), W32 = TileWorley3(Q * 32.f, 32, 24u);
				const float WorleyLow = W4 * 0.625f + W8 * 0.25f + W16 * 0.125f;
				const float Lo = WorleyLow - 1.f;
				const float PerlinWorley = FMath::Clamp((Perlin - Lo) / (1.f - Lo), 0.f, 1.f);
				const float WorleyHigh = W8 * 0.625f + W16 * 0.25f + W32 * 0.125f;
				Out[(Slice * Size + Y) * Size + X] = FColor(uint8(FMath::RoundToInt32(PerlinWorley * 255.f)), uint8(FMath::RoundToInt32(WorleyHigh * 255.f)),
					uint8(FMath::RoundToInt32(Perlin * 255.f)), 255);
			}
		}
	});
}
