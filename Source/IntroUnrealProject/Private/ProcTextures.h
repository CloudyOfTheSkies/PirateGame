#pragma once

#include "CoreMinimal.h"

/**
 * Painted, seamlessly tiling ground textures for the ocean world's terrain (one tile = 4 m of ground).
 * Pixels come back as sRGB colours, row by row.
 */
namespace ProcTextures
{
	constexpr int32 NumSand = 5;
	constexpr int32 NumGrass = 5;

	/** 0 beach, 1 desert dunes, 2 wet shoreline, 3 white coral sand, 4 pebbly grey seabed. */
	void Sand(int32 Style, int32 Size, TArray<FColor>& Out);
	const TCHAR* SandName(int32 Style);

	/** 0 lush meadow, 1 dry golden, 2 forest floor, 3 alpine turf, 4 clover and wildflowers. */
	void Grass(int32 Style, int32 Size, TArray<FColor>& Out);
	const TCHAR* GrassName(int32 Style);

	/** The ground under the 3D lawn: 0 wet mud (under green grass), 1 dry, cracked earth (under dry grass). */
	constexpr int32 NumSoil = 2;
	void Soil(int32 Style, int32 Size, TArray<FColor>& Out);
	const TCHAR* SoilName(int32 Style);

	/**
	 * Bark detail for tree trunks and branches: U goes round the trunk, V up it (one tile = 1 m of bark). Detail is
	 * linear grey with 0.5 meaning "keep the tree's own colour" (the material multiplies it by two), plus a matching
	 * tangent-space normal map.
	 */
	enum class EBark : uint8
	{
		Furrowed, // oak, maple, acacia, willow: deep vertical furrows broken by cracks
		Birch,    // smooth white with dark horizontal lenticels and scars
		Smooth,   // beech: smooth grey, faintly mottled
		Plated,   // pine: reddish plates between dark fissures
		Scaly,    // spruce: small flaking scales
		Palm,     // palm trunks: rings of old leaf scars with fibres
		Fibrous,  // cypress, poplar, driftwood: long stringy fibres
		Count
	};
	void Bark(EBark Type, int32 Size, TArray<FColor>& OutDetail, TArray<FColor>& OutNormal);
	const TCHAR* BarkName(EBark Type);

	/** Leaf veins in leaf space (U across the blade, 0.5 the midrib; V from the stalk to the tip), same encoding. */
	enum class EVeins : uint8
	{
		Pinnate, // a midrib with side veins running out towards the tip (most broad leaves)
		Palmate, // veins fanning out from the stalk (maple)
		Narrow,  // parallel veins (willow, palm leaflets, shrubs)
		Needle,  // fine needles fanning out from the twig (pine and spruce sprays)
		Count
	};
	void LeafVeins(EVeins Type, int32 Size, TArray<FColor>& OutDetail, TArray<FColor>& OutNormal);
	const TCHAR* VeinsName(EVeins Type);

	/**
	 * Where the clouds are, seen from above (linear, tiles): R big cloud fields, G smaller ones. Each channel's values
	 * are spread evenly over 0..1, so the clouds cover a share c of the sky wherever a channel is over 1 - c.
	 */
	void CloudCover(int32 Size, TArray<FColor>& Out);

	/**
	 * A tiling 3D noise for cloud shapes (linear), Size^3 voxels with X fastest, then Y, then Z: R Perlin-Worley
	 * (round billows), G finer Worley (eats into the edges), B plain fractal noise.
	 */
	void CloudNoise(int32 Size, TArray<FColor>& Out);
	/** Only NumZ slices of CloudNoise from FirstZ on (wrapping round), Size^2 voxels each in the same order. */
	void CloudNoiseSlices(int32 Size, int32 FirstZ, int32 NumZ, TArray<FColor>& Out);
}
