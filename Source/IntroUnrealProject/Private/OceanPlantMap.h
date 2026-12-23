#pragma once

#include "CoreMinimal.h"

class FProcWorldGenerator;

/** The big chart's layers (M, then L). */
enum class EOceanMapLayer : uint8
{
	Chart,
	Temperature, // the mean yearly temperature, blue (cold) to red (hot)
	Forests,     // the kind of country the climate makes, by the trees it grows
	Count
};

namespace OceanPlantMap
{
	const TCHAR* LayerName(EOceanMapLayer Layer);
	FColor TemperatureColor(float TempC);
	/** A pixel of the temperature or forest layer: its place (cm) and its height (m; below 0 is sea). */
	FColor PixelColor(EOceanMapLayer Layer, const FProcWorldGenerator& Gen, double Xcm, double Ycm, float HeightM, bool bDetailed, double CmPerPx);
	/** What the layer's colours mean, in order. */
	void Legend(EOceanMapLayer Layer, TArray<TPair<FColor, FString>>& Out);
	/** What grows at a place: the kind of country, its climate, and the trees and plants there (a few lines). */
	FString Describe(const FProcWorldGenerator& Gen, double Xcm, double Ycm);
}
