#pragma once

#include "CoreMinimal.h"

/**
 * The sea's waves: a sum of a few Gerstner waves, the same sum the water materials draw (M_OW_Water,
 * M_OW_WaterUnderside in OceanWorldAssetBuilder.cpp). Six of them are the wind's sea, running roughly with the wind,
 * as high as the sea state (the significant wave height, which grows with the wind over the open sea); two are a long
 * swell from far-off weather, which rolls on whatever the wind does here (bigger in winter and on the middle day of the
 * lunar cycle).
 *
 * Near land the waves are scaled down twice over: the wind's sea by a map of the distance from the shore (a bay is
 * sheltered; the swell wraps into it more), and all of them by the depth of the water under them, from a map of the
 * sea floor round the camera: a wave can be no higher than the water is deep, so the waves shrink as they run up the
 * beach and the sea meets the sand smoothly. Where they shrink they are breaking: the materials draw the surf there.
 *
 * Positions are relative to the waves' origin, a point near the camera (on a 16384 cm grid, exact in a float): each
 * wave keeps its phase there, so the waves stay sharp however far from the middle of the world the player sails,
 * and when the wind turns they swing round near the player rather than round the far-off middle of the world.
 */
namespace OceanWaves
{
	/** The wind's waves, then the swell's. */
	constexpr int32 NumWind = 6;
	constexpr int32 NumSwell = 2;
	constexpr int32 Num = NumWind + NumSwell;

	/** Wavelengths (cm), shortest first; how far off the wind (or the swell) each one runs (radians); where each starts. */
	inline constexpr double Lengths[Num] = { 700.0, 1200.0, 1900.0, 3100.0, 5000.0, 8000.0, 11000.0, 16000.0 };
	inline constexpr double Spread[Num] = { -1.05, 0.85, -0.6, 0.42, -0.22, 0.05, 0.12, -0.09 };
	inline constexpr double StartPhase[Num] = { 0.3, 2.1, 4.4, 1.2, 5.3, 3.6, 0.8, 2.7 };

	/** The smallest share of the wind's waves, and of the swell, that reaches the shore (in a bay right by the beach). */
	constexpr double ShoreMin = 0.4;
	constexpr double ShoreMinSwell = 0.75;
	/** The shore map's values run from 0 at the shore to 1 this far out (cm). */
	constexpr double ShoreRampCm = 250000.0;
	/** The waves' origin snaps to this grid (cm). */
	constexpr double OriginGrid = 16384.0;
	/** The highest the crests of all the waves together can stand above the still water, as a share of its depth. */
	constexpr double BreakRatio = 0.42;

	struct FWave
	{
		FVector2D Dir = FVector2D(1.0, 0.0);
		double K = 0.0;      // wave number, radians per cm
		double Omega = 0.0;  // radians per second (deep water: sqrt(g k))
		double Amp = 0.0;    // cm
		double Q = 0.0;      // 0..1 how sharp the crests are
		double Phase = 0.0;  // radians at the origin, now
	};

	/**
	 * The waves of a sea whose wind waves have the significant height WindHsCm, running towards WaveAngle (radians), on
	 * a swell SwellHsCm high running towards SwellAngle. Keeps each Phase.
	 */
	INTROUNREALPROJECT_API void Make(double WindHsCm, double SwellHsCm, double WaveAngle, double SwellAngle, FWave Out[Num]);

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

	/** How much of wave i is left near the shore (Shore 0 at the beach .. 1 at sea), before the depth is counted. */
	inline double ShoreScale(int32 i, double Shore)
	{
		return FMath::Lerp(i < NumWind ? ShoreMin : ShoreMinSwell, 1.0, FMath::Clamp(Shore, 0.0, 1.0));
	}

	/** The waves' crests all together (cm) here, before the depth is counted. */
	INTROUNREALPROJECT_API double CrestSum(const FWave Waves[Num], double Shore);

	/** How much of the waves the depth (cm of still water) leaves (0..1), for crests CrestSumCm high. */
	inline double DepthScale(double DepthCm, double CrestSumCm)
	{
		return FMath::Clamp(BreakRatio * FMath::Max(DepthCm, 0.0) / FMath::Max(CrestSumCm, 1.0), 0.0, 1.0);
	}

	/**
	 * Height of the sea surface (cm, the still water 0) at a point (cm from the origin); Shore 0 at the beach .. 1 at sea;
	 * DepthCm the still water's depth there (very big out at sea).
	 */
	INTROUNREALPROJECT_API double HeightAt(const FWave Waves[Num], double RelX, double RelY, double Shore, double DepthCm);

	/**
	 * The sea floor map round the camera stores heights in a byte each, finely near the sea's level and coarsely in the
	 * deep (where only "deep" matters): v = 0.5 + 0.5 tanh(h / SeabedScaleM). The materials decode it the same way.
	 */
	constexpr double SeabedScaleM = 5.0;
	inline uint8 EncodeSeabed(double HeightM)
	{
		return uint8(FMath::Clamp(FMath::RoundToInt32((0.5 + 0.5 * FMath::Tanh(HeightM / SeabedScaleM)) * 255.0), 1, 254));
	}
	/** Height (m) from a value 0..1 (a byte over 255, or a filtered mix of them). */
	inline double DecodeSeabed(double V)
	{
		const double X = FMath::Clamp(V * 2.0 - 1.0, -0.9999, 0.9999);
		return SeabedScaleM * 0.5 * FMath::Loge((1.0 + X) / (1.0 - X));
	}

	/** How far from the camera (cm) the sea mesh is fine enough to move with wave i (its normals reach further). */
	inline double MeshReach(int32 i) { return Lengths[i] * 7.5; }
}
