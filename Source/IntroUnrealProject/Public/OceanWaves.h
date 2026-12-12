#pragma once

#include "CoreMinimal.h"

/**
 * The sea's waves: a sum of a few long Gerstner waves running roughly with the wind, the same sum the water
 * materials draw (M_OW_Water, M_OW_WaterUnderside in OceanWorldAssetBuilder.cpp). Their height comes from the sea
 * state (the significant wave height, which grows with the wind over the open sea), and near land they are scaled
 * down by a map of the distance from the shore, so the open sea rolls while the bays stay calm.
 *
 * Positions are relative to the waves' origin, a point near the camera (on a 16384 cm grid, exact in a float): each
 * wave keeps its phase there, so the waves stay sharp however far from the middle of the world the player sails,
 * and when the wind turns they swing round near the player rather than round the far-off middle of the world.
 */
namespace OceanWaves
{
	constexpr int32 Num = 6;

	/** Wavelengths (cm), shortest first; how far off the wind each one runs (radians); where each starts. */
	inline constexpr double Lengths[Num] = { 700.0, 1200.0, 1900.0, 3100.0, 5000.0, 8000.0 };
	inline constexpr double Spread[Num] = { -1.05, 0.85, -0.6, 0.42, -0.22, 0.05 };
	inline constexpr double StartPhase[Num] = { 0.3, 2.1, 4.4, 1.2, 5.3, 3.6 };

	/** The smallest share of the waves that reaches the shore (in a bay right by the beach). */
	constexpr double ShoreMin = 0.12;
	/** The shore map's values run from 0 at the shore to 1 this far out (cm). */
	constexpr double ShoreRampCm = 250000.0;
	/** The waves' origin snaps to this grid (cm). */
	constexpr double OriginGrid = 16384.0;

	struct FWave
	{
		FVector2D Dir = FVector2D(1.0, 0.0);
		double K = 0.0;      // wave number, radians per cm
		double Omega = 0.0;  // radians per second (deep water: sqrt(g k))
		double Amp = 0.0;    // cm
		double Q = 0.0;      // 0..1 how sharp the crests are
		double Phase = 0.0;  // radians at the origin, now
	};

	/** The waves of a sea whose significant height is HsCm, running towards WaveAngle (radians). Keeps each Phase. */
	INTROUNREALPROJECT_API void Make(double HsCm, double WaveAngle, FWave Out[Num]);

	/** Phase of a wave at a point (cm from the origin). */
	inline double PhaseAt(const FWave& W, double RelX, double RelY)
	{
		return W.K * (W.Dir.X * RelX + W.Dir.Y * RelY) + W.Phase;
	}

	/** 0 at the shore .. 1 out at sea, from the shore map's value (0..1). The materials use the same curve. */
	inline double ShoreCurve(double MapValue)
	{
		const double T = FMath::Clamp(MapValue, 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	}

	/** Height of the sea surface (cm, sea level 0) at a point (cm from the origin); Shore 0 at the beach .. 1 at sea. */
	INTROUNREALPROJECT_API double HeightAt(const FWave Waves[Num], double RelX, double RelY, double Shore);

	/** How far from the camera (cm) the sea mesh is fine enough to move with wave i (its normals reach further). */
	inline double MeshReach(int32 i) { return Lengths[i] * 7.5; }
}
