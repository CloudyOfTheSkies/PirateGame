#pragma once

#include "CoreMinimal.h"
#include "Async/Future.h"

/**
 * Where it rains: under the middles of the clouds, not everywhere at once.
 *
 * The clouds are drawn on the GPU (M_OW_Clouds) from the cloud map T_OW_CloudCover: two families of clouds, each drifting
 * with its own offset, bent this way and that by the 3D noise VT_OW_CloudNoise, covering a share Cover of the sky. The
 * rain falls from the cores of those same clouds, a smaller share RainShare of the sky (always inside the clouds), and is
 * heaviest in the middle of a core. The materials that draw the rain (M_OW_Precip round the camera, M_OW_RainShafts far
 * off) and that darken the raining clouds (M_OW_Clouds) do these sums on the GPU; this does them on the CPU, from the
 * same maps made again by ProcTextures, so the weather knows how hard it is raining where the player is.
 *
 * The rain is read at one height (BendAltKm, the low clouds' bases): the clouds lean a little with height, the rain not.
 */
class FOceanRainField
{
public:
	~FOceanRainField();

	/** Starts making the maps in the background (well under a second). */
	void Start();
	/** Takes the maps once they are made; true from then on. */
	bool Poll();
	bool IsReady() const { return Cover.Num() > 0; }

	/**
	 * 0..1 how hard it rains at a world point (cm) when the clouds cover Cover of the sky, rain falls from RainShare of it,
	 * and the two families of clouds have drifted OffsetKm and Offset2Km (km, as M_OW_Clouds gets them). 0 if not ready.
	 */
	float RainAt(double Xcm, double Ycm, const FVector2D& OffsetKm, const FVector2D& Offset2Km, float CoverShare, float RainShare) const;

	/** The height (km) the rain reads the clouds' bend at. */
	static constexpr double BendAltKm = 1.75;
	/** The size of the cloud map's mip the clouds' shapes are read from, and of the noise. */
	static constexpr int32 CoverMip = 3;

	/**
	 * The same sums in HLSL, for a material's custom node: from rkm (float2, the world point in km) it makes rain (float,
	 * 0..1). Its inputs: CoverTex and NoiseTex (texture objects of T_OW_CloudCover and VT_OW_CloudNoise), Offset and
	 * Offset2 (the drift, km), and Cell = (cover, rain share, BendAltKm, -).
	 */
	static const TCHAR* HLSL();

private:
	struct FMaps
	{
		TArray<float> Cover;     // the cloud map's red at mip CoverMip, CoverRes^2
		int32 CoverRes = 0;
		TArray<FVector2f> Bend;  // the noise's (blue, green) on the two slices round BendAltKm, NoiseRes^2 each
		int32 NoiseRes = 0;
		float SliceT = 0.f;      // how far from the first slice to the second
	};
	float CoverAt(double U, double V) const;
	FVector2f BendAt(double U, double V) const;

	TArray<float> Cover;
	int32 CoverRes = 0;
	TArray<FVector2f> Bend;
	int32 NoiseRes = 0;
	float SliceT = 0.f;
	TFuture<FMaps> Job;
	bool bRunning = false;
};
