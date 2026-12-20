#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR
/**
 * -run=OceanWorld -TerrainStats [-Seed=N]: what the terrain costs and looks like in numbers: where a height sample's time
 * goes, how much of the land is flat, rolling, hilly or mountainous, the rivers, and trees per hectare in each biome.
 */
namespace ProcTerrainStats
{
	void Run(const FString& Params);
}
#endif
