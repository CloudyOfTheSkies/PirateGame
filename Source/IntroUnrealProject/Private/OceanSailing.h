#pragma once

#include "CoreMinimal.h"

struct FOceanShipSpec;
struct FGeometry;
class FSlateWindowElementList;
class UOceanWeather;
class AProceduralOceanWorld;

/**
 * Sailing (OceanSailing.cpp): how fast a ship goes with the wind where it is, a ship riding the waves and sailing herself
 * (AOceanShip's Tick, Drive, StartSailing), and the player at her helm (AProceduralOceanWorld::UpdateHelm and
 * UpdatePlayerShip):
 *  - E by the wheel (or a boat's tiller) takes the helm, E again leaves it;
 *  - A and D put the helm over (she answers slowly, slower still when she has little way on and the bigger she is);
 *  - W and S set more or less sail (furled, the topsails or a reefed mainsail, everything; a boat's oars);
 *  - Q lets go the anchor (she stops and swings head to wind) or weighs it;
 *  - R brings her alongside a pier or a ship at anchor near by, or casts off.
 * The wind does the rest: she is fastest with it on her quarter, slower as it comes forward, and stops head to wind.
 */
namespace OceanSailing
{
	/**
	 * How much of her best speed (FOceanShipSpec::TopSpeedKnots) a ship makes with all sail set, the wind OffWindDeg off
	 * her bow (0 head to wind .. 180 dead astern) blowing WindMS (m/s).
	 */
	double SpeedShare(const FOceanShipSpec& S, double OffWindDeg, double WindMS);
	/** The same for one of the world's ships cruising on this heading (never below a third: she would be beating up to windward). */
	double CruiseShare(const FOceanShipSpec& S, const UOceanWeather* Weather, double Yaw);
	/** The player's ship on a chart (the corner map, the big chart): a little hull pointing her way, at ToLocal of where she is. */
	void PaintChartShip(const AProceduralOceanWorld* World, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer,
		TFunctionRef<FVector2f(double X, double Y)> ToLocal, float Scale);
}
