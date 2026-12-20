#pragma once

#include "CoreMinimal.h"

class FProcWorldGenerator;

/**
 * Screenshot stops for the land (-OceanWorldTour -OceanWorldTourOnly=R): a river's mouth, a stream, a lake, a valley from
 * the air, the hills and a mountain, the nearest good ones round the start.
 */
namespace ProcTerrainTour
{
	struct FStop
	{
		FString Name;
		FVector Location;
		FRotator Rotation;
	};
	TArray<FStop> Stops(const FProcWorldGenerator& Gen, const FVector& Spawn);
}
