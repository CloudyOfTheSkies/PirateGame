#pragma once

#include "CoreMinimal.h"

/**
 * The Earth's land and sea, for a planet's continents: the real coasts (much simplified, see EarthMapData.inl) on a
 * grid of latitude and longitude, and how far each point is from the nearest coast. Worked out once, the first time it
 * is asked for, and kept (read only after that, so any thread may use it).
 */
namespace EarthMap
{
	/** Degrees (of latitude, or of longitude at the equator) from the nearest coast: positive on land, negative at sea. */
	INTROUNREALPROJECT_API double InsideDeg(double LatDeg, double LonDeg);
	/** The point is in an inland sea (the Black Sea or the Caspian), not the open ocean. */
	INTROUNREALPROJECT_API bool IsInlandSea(double LatDeg, double LonDeg);
	/** Grid size (degrees per cell). */
	constexpr double CellDeg = 0.125;
}
