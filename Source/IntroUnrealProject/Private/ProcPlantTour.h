#pragma once

#include "CoreMinimal.h"

class FProcForest;
class FProcWorldGenerator;

/** Places for the tour's plant stops (-OceanWorldTourOnly=V): woods in climates far from the start. */
namespace ProcPlantTour
{
	struct FSpot
	{
		const TCHAR* Name;
		FVector Ground; // on the ground, in the thick of the plants
	};

	/** The nearest spot of each kind of country to From, anywhere on the planet; a kind not found is left out. */
	void FindWoods(const FProcWorldGenerator& Gen, const FVector& From, TArray<FSpot>& Out);

	/** A place near Around with no tree or bush at the camera, or close in front of it (looking along YawDeg). */
	FVector ClearView(const FProcForest& Forest, const FProcWorldGenerator& Gen, const FVector& Around, float YawDeg);
}
