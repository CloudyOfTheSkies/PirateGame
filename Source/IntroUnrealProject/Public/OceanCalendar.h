#pragma once

#include "CoreMinimal.h"

/** The twelve parts of the year, in order: the year begins with early spring. */
enum class EOceanSeason : uint8
{
	EarlySpring,
	MidSpring,
	LateSpring,
	EarlySummer,
	MidSummer,
	LateSummer,
	EarlyAutumn,
	MidAutumn,
	LateAutumn,
	EarlyWinter,
	MidWinter,
	LateWinter,
	Count
};

/** A moment in a world's calendar. Days are game days (one turn of the sky, two hours of play by default). */
struct INTROUNREALPROJECT_API FOceanDate
{
	/** Days since the world's first year began (the fraction is the time of day). */
	double WorldDay = 0.0;
	/** 1 = the first year. */
	int32 Year = 1;
	/** Days into this year (0 .. YearDays). */
	double DayOfYear = 0.0;
	int32 YearDays = 100;
	EOceanSeason Season = EOceanSeason::EarlySpring;
	/** 1-based day of the season, and how many days it has this year. */
	int32 SeasonDay = 1;
	int32 SeasonDays = 7;
	/** 0..1 through the season and through the year. */
	double SeasonT = 0.0;
	double YearT = 0.0;
	/** Where in the year this is on an even scale: the season's number plus how far through it (0 .. 12). */
	double SeasonX = 0.0;
};

/** What the plants, the ground and the sky are doing at a moment of the year (0..1 unless said otherwise). */
struct INTROUNREALPROJECT_API FOceanNature
{
	float LeafOut = 1.f;       // leaves on the trees and shrubs that lose them (0 bare .. 1 in full leaf)
	float LeafTurn = 0.f;      // how far those leaves have turned red, yellow, orange and brown
	float Litter = 0.f;        // fallen leaves lying under the trees
	float EarlyFlowers = 0.f;  // the spring flowers
	float LateFlowers = 0.f;   // the flowers of late spring and summer
	float Blossom = 0.f;       // blossom on the fruit trees
	float FruitGrow = 0.f;     // the fruit: 0 just set, small and green .. 1 ripe
	float FruitOnTree = 0.f;   // how much of the crop is still on the trees
	float FruitOnGround = 0.f; // how much lies under them (before it rots away)
	float Cones = 0.35f;       // pinecones on the ground (1 = after the autumn drop)
	float GrassDead = 0.f;     // grass gone straw-brown
	float Frost = 0.f;         // white frost on the ground and the plants
	float Ice = 0.f;           // puddles and wet ground frozen
	float Daylight = 0.5f;     // 0 the shortest day of the year .. 1 the longest
	float TempOffsetC = 0.f;   // warmer in summer, colder in winter (added to the weather's temperature)
};

/**
 * The calendar of an ocean world: twelve seasons of a week or so each (how long each one lasts this year is drawn from
 * its range with the world's seed), the length of the day through the year, and what nature does in each season:
 * leaves come out in spring and fall in autumn, flowers, blossom and fruit, grass dying back, frost and ice in winter.
 * Everything here is worked out from the world's seed and its day count, so the same day always looks the same.
 */
namespace OceanCalendar
{
	constexpr int32 NumSeasons = int32(EOceanSeason::Count);

	/** "Early spring" ... "Late winter". */
	INTROUNREALPROJECT_API const TCHAR* SeasonName(EOceanSeason Season);
	/** Reads a season's name ("early spring", "earlyspring", "mid winter", "summer" = mid summer...). */
	INTROUNREALPROJECT_API bool ParseSeason(const FString& Text, EOceanSeason& Out);
	/** The shortest and longest a season lasts (days). */
	INTROUNREALPROJECT_API void SeasonRange(EOceanSeason Season, int32& OutMin, int32& OutMax);
	/** How many days the season lasts in that year of that world. */
	INTROUNREALPROJECT_API int32 SeasonDays(int32 Seed, int32 Year, EOceanSeason Season);
	INTROUNREALPROJECT_API int32 YearDays(int32 Seed, int32 Year);
	/** The date WorldDay days after the first year began. */
	INTROUNREALPROJECT_API FOceanDate DateAt(int32 Seed, double WorldDay);
	/** The world day on which a season begins (plus SeasonT of the way through it) in that year. */
	INTROUNREALPROJECT_API double WorldDayAt(int32 Seed, int32 Year, EOceanSeason Season, double SeasonT = 0.0);
	/** What nature is doing then. */
	INTROUNREALPROJECT_API FOceanNature Nature(const FOceanDate& Date);
	/** The sun's declination (radians): highest in the middle of mid summer, lowest in the middle of mid winter. */
	INTROUNREALPROJECT_API double SunDeclination(const FOceanDate& Date);

	// --- Trees ---

	/** Days to a year on average (for counting trees' years: a little out either way is neither here nor there). */
	constexpr double AverageYearDays = 100.0;
	/**
	 * A tree that was already standing when the world began: how old it was then and how long it lives (years). Hash is
	 * the tree's own random number.
	 */
	INTROUNREALPROJECT_API void TreeLife(uint32 Hash, float& OutAgeAtStart, float& OutLifespan);
	/** How much taller a grown tree has got since the world began (cm): one to two centimetres a year. */
	INTROUNREALPROJECT_API float GrownSinceStartCm(uint32 Hash, double Years);
	/** The age (years) a conifer first bears cones (10 to 12), and how many cones it drops in a year at that age. */
	INTROUNREALPROJECT_API float ConeAge(uint32 Hash);
	INTROUNREALPROJECT_API int32 ConesInYear(uint32 Hash, float Age);
	/**
	 * How tall (cm) a seedling is, Years after it sprouted: player height (180 cm) after four to seven years, then on
	 * up to FullHeightCm over the next twenty-odd years, and a centimetre or two a year after that.
	 */
	INTROUNREALPROJECT_API float SaplingHeightCm(uint32 Hash, double Years, float FullHeightCm);
}
