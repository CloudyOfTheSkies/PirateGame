#pragma once

#include "CoreMinimal.h"

/**
 * Seeded gradient (Perlin-style) noise in 2D and 3D plus fractal sums.
 * Pure functions of the seed and the coordinates, so every machine and every run builds the same world.
 * Thread safe once Init has run (all reads).
 */
class INTROUNREALPROJECT_API FProcNoise
{
public:
	FProcNoise() { Init(0); }
	explicit FProcNoise(int32 Seed) { Init(Seed); }

	void Init(int32 Seed);

	/** Gradient noise, roughly -1..1. */
	float Noise2(double X, double Y) const;
	float Noise3(double X, double Y, double Z) const;

	/** Fractal sum, normalized to roughly -1..1. Each octave is offset so octaves never line up. */
	float Fbm2(double X, double Y, int32 Octaves, float Lacunarity = 2.f, float Gain = 0.5f) const;
	float Fbm3(double X, double Y, double Z, int32 Octaves, float Lacunarity = 2.f, float Gain = 0.5f) const;

	/** Ridged multifractal (sharp crests, like mountain ridges), 0..1. */
	float Ridged2(double X, double Y, int32 Octaves, float Lacunarity = 2.1f, float Gain = 0.5f) const;

	/** Noise2 with its slope (per unit of X and Y). */
	float Noise2D(double X, double Y, double& OutDx, double& OutDy) const;

	/**
	 * Worn-down fractal noise, roughly -1..1: each finer octave is damped where the coarser ones are steep, so slopes come
	 * out smooth and the detail gathers on the tops and in the hollows, like eroded ground. Erosion 0 is plain fBm; 1 to 3
	 * is typical. Optionally its slope (per unit of X and Y, roughly).
	 */
	float ErodedFbm2(double X, double Y, int32 Octaves, double Erosion, double* OutDx = nullptr, double* OutDy = nullptr) const;

	/** Integer hash helpers for deterministic random placement. */
	static uint32 Hash(uint32 A, uint32 B = 0, uint32 C = 0, uint32 D = 0);
	static float HashToUnit(uint32 H) { return (H & 0x00FFFFFF) / float(0x01000000); }

private:
	uint8 Perm[512];
};

/** A small deterministic random stream for placement code (cheap and seedable per cell). */
struct FProcRandom
{
	uint32 State;
	explicit FProcRandom(uint32 Seed) : State(Seed ? Seed : 0x9E3779B9u) {}
	uint32 NextUInt()
	{
		// xorshift32
		State ^= State << 13;
		State ^= State >> 17;
		State ^= State << 5;
		return State;
	}
	float Unit() { return (NextUInt() & 0x00FFFFFF) / float(0x01000000); }
	float Range(float Min, float Max) { return Min + (Max - Min) * Unit(); }
	int32 RangeInt(int32 Min, int32 MaxInclusive) { return Min + int32(NextUInt() % uint32(MaxInclusive - Min + 1)); }
};
