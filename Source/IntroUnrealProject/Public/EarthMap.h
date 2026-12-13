#pragma once

#include "CoreMinimal.h"

/**
 * A planet's continents, made up from the seed to look like the Earth's: a few great land masses of very different
 * sizes and shapes, each a chain of pieces along a curving spine with arms branching off it, peninsulas sticking out,
 * gulfs, bays and inland seas bitten out, arcs of islands off the coasts and fjords in the far north; about 29% of the
 * surface, and sometimes an ice continent over a pole. Worked out on the sphere (so nothing is cut at the map's edge and the
 * shapes stretch towards the poles as on a world map), then kept on a grid of latitude and longitude with how far each
 * point is from the nearest coast. Read only once built, so any thread may use it.
 */
class INTROUNREALPROJECT_API FEarthLikeMap
{
public:
	void Build(int32 Seed);

	/** Degrees (of latitude, or of longitude at the equator) from the nearest coast: positive on land, negative at sea. */
	double InsideDeg(double LatDeg, double LonDeg) const;
	/** The point is in an inland sea (water cut off from the ocean), not the open ocean. */
	bool IsInlandSea(double LatDeg, double LonDeg) const;
	/** Land masses of any size (at least 1% of the planet). */
	int32 GetContinentCount() const { return Continents; }
	/** The longitude (degrees) where a north-south line crosses the least land: where to put the map's edge. */
	double GetQuietestMeridian() const { return QuietMeridian; }

	/** Grid size (degrees per cell). */
	static constexpr double CellDeg = 0.25;

private:
	int32 W = 0, H = 0;
	TArray<float> Inside; // per cell, row by row from the south pole; columns from 180 W
	TArray<uint8> Inland; // per cell: 1 in an inland sea
	int32 Continents = 0;
	double QuietMeridian = -150.0;
};
