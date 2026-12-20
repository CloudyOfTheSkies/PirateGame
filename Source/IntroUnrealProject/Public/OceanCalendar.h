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
 * The moon and the tide at a moment. Every world has its own lunar cycle (17 to 22 days, from its seed): it starts at
 * new moon, the moon is full on the middle day of it, and on that day the sea runs highest (the biggest waves, the
 * biggest tides). The tide comes in and goes out once every 5 to 12 hours of game time (also from the seed).
 */
struct INTROUNREALPROJECT_API FOceanMoon
{
	/** How many days the lunar cycle lasts in this world, which day of it this is (1-based) and its middle day. */
	int32 CycleDays = 19;
	int32 CycleDay = 1;
	int32 CentreDay = 10;
	/** Days since this cycle began (0 .. CycleDays). */
	double CycleT = 0.0;
	/** 0 new moon .. 0.5 full moon .. 1 new again. */
	double Phase = 0.0;
	/** How much of the moon's disc is lit (0 .. 1). */
	float Lit = 0.f;
	/** The waves are this many times higher than the wind alone makes them (1, up to 1.8 on the middle day). */
	float WaveBoost = 1.f;
	/** Game hours from one high water to the next, and the difference between high and low water today (m). */
	double TideHours = 8.0;
	float TideRangeM = 1.f;
	/** The sea's height now above its mean level (m; negative below it). */
	float TideM = 0.f;
	/** 0 at low water .. 1 at high water. */
	float TideLevel = 0.5f;
	bool bRising = true;
	/** Game hours to the next high water (when rising) or low water (when falling). */
	double HoursToTurn = 0.0;

	/** "New moon", "Waxing crescent", ..., "Full moon", ... */
	const TCHAR* PhaseName() const;
	bool IsCentreDay() const { return CycleDay == CentreDay; }
};

namespace OceanMoon
{
	/** The world's lunar cycle in days (17 .. 22). */
	INTROUNREALPROJECT_API int32 CycleDays(int32 Seed);
	/** Game hours from one high water to the next (5 .. 12). */
	INTROUNREALPROJECT_API double TideHours(int32 Seed);
	/** High water minus low water at full moon (m); about half of it at new moon. */
	INTROUNREALPROJECT_API float SpringRangeM(int32 Seed);
	/** The moon and the tide WorldDay days after the world began. */
	INTROUNREALPROJECT_API FOceanMoon At(int32 Seed, double WorldDay);
	/** The world day on which day CycleDay (1-based) of the cycle WorldDay is in begins. */
	INTROUNREALPROJECT_API double CycleDayStart(int32 Seed, double WorldDay, int32 CycleDay);
	/** The first high water (or low water) after WorldDay, as a world day. */
	INTROUNREALPROJECT_API double NextTide(int32 Seed, double WorldDay, bool bHigh);
	/** "high water in 2 h 10 min" style text for the tide (falling or rising, and when it turns). */
	INTROUNREALPROJECT_API FString TideText(const FOceanMoon& Moon);
}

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
