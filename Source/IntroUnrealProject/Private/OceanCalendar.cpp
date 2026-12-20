#include "OceanCalendar.h"

#include "ProcWorldNoise.h"

namespace
{
	struct FKey
	{
		float X;
		float V;
	};

	/** A curve through the year: straight lines between the keys (X from 0, the start of early spring, to 12). */
	float Curve(std::initializer_list<FKey> Keys, double X)
	{
		const FKey* Prev = nullptr;
		for (const FKey& K : Keys)
		{
			if (X <= K.X)
			{
				if (!Prev)
				{
					return K.V;
				}
				const float T = float((X - Prev->X) / FMath::Max(K.X - Prev->X, 1e-4f));
				return FMath::Lerp(Prev->V, K.V, T);
			}
			Prev = &K;
		}
		return Prev ? Prev->V : 0.f;
	}

	float Unit(uint32 Hash, uint32 Salt)
	{
		return float(FProcNoise::Hash(Hash, Salt, 0x51A5u) & 0xFFFFFFu) / float(0x1000000);
	}
}

const TCHAR* OceanCalendar::SeasonName(EOceanSeason Season)
{
	static const TCHAR* Names[NumSeasons] = { TEXT("Early spring"), TEXT("Mid spring"), TEXT("Late spring"), TEXT("Early summer"), TEXT("Mid summer"),
		TEXT("Late summer"), TEXT("Early autumn"), TEXT("Mid autumn"), TEXT("Late autumn"), TEXT("Early winter"), TEXT("Mid winter"), TEXT("Late winter") };
	return Names[FMath::Clamp(int32(Season), 0, NumSeasons - 1)];
}

bool OceanCalendar::ParseSeason(const FString& Text, EOceanSeason& Out)
{
	FString T = Text.ToLower().Replace(TEXT(" "), TEXT("")).Replace(TEXT("-"), TEXT("")).Replace(TEXT("_"), TEXT(""));
	T.ReplaceInline(TEXT("fall"), TEXT("autumn"));
	for (int32 s = 0; s < NumSeasons; ++s)
	{
		if (T == FString(SeasonName(EOceanSeason(s))).ToLower().Replace(TEXT(" "), TEXT("")))
		{
			Out = EOceanSeason(s);
			return true;
		}
	}
	// A plain season means the middle of it.
	static const TPair<const TCHAR*, EOceanSeason> Plain[] = { { TEXT("spring"), EOceanSeason::MidSpring }, { TEXT("summer"), EOceanSeason::MidSummer },
		{ TEXT("autumn"), EOceanSeason::MidAutumn }, { TEXT("winter"), EOceanSeason::MidWinter } };
	for (const auto& P : Plain)
	{
		if (T == P.Key)
		{
			Out = P.Value;
			return true;
		}
	}
	return false;
}

void OceanCalendar::SeasonRange(EOceanSeason Season, int32& OutMin, int32& OutMax)
{
	// (Mid summer, early winter and mid winter weren't given a length: about as long as their neighbours.)
	static const int32 Range[NumSeasons][2] = { { 7, 8 }, { 7, 9 }, { 8, 10 }, { 7, 8 }, { 8, 9 }, { 6, 7 }, { 7, 8 }, { 8, 9 }, { 8, 9 }, { 8, 9 }, { 9, 10 }, { 9, 11 } };
	const int32 i = FMath::Clamp(int32(Season), 0, NumSeasons - 1);
	OutMin = Range[i][0];
	OutMax = Range[i][1];
}

int32 OceanCalendar::SeasonDays(int32 Seed, int32 Year, EOceanSeason Season)
{
	int32 Min, Max;
	SeasonRange(Season, Min, Max);
	const uint32 H = FProcNoise::Hash(uint32(Seed), uint32(Year + 100000), uint32(Season), 0x5EA5u);
	return Min + int32(H % uint32(Max - Min + 1));
}

int32 OceanCalendar::YearDays(int32 Seed, int32 Year)
{
	int32 Days = 0;
	for (int32 s = 0; s < NumSeasons; ++s)
	{
		Days += SeasonDays(Seed, Year, EOceanSeason(s));
	}
	return Days;
}

FOceanDate OceanCalendar::DateAt(int32 Seed, double WorldDay)
{
	FOceanDate D;
	D.WorldDay = WorldDay;
	int32 Year = 1;
	double Day = WorldDay;
	while (Day < 0.0)
	{
		--Year;
		Day += YearDays(Seed, Year);
	}
	for (int32 Guard = 0; Guard < 100000; ++Guard)
	{
		const int32 Len = YearDays(Seed, Year);
		if (Day < Len)
		{
			break;
		}
		Day -= Len;
		++Year;
	}
	D.Year = Year;
	D.DayOfYear = Day;
	D.YearDays = YearDays(Seed, Year);
	D.YearT = Day / D.YearDays;
	double Into = Day;
	for (int32 s = 0; s < NumSeasons; ++s)
	{
		const int32 Len = SeasonDays(Seed, Year, EOceanSeason(s));
		if (Into < Len || s == NumSeasons - 1)
		{
			D.Season = EOceanSeason(s);
			D.SeasonDays = Len;
			D.SeasonT = FMath::Clamp(Into / Len, 0.0, 1.0);
			D.SeasonDay = FMath::Clamp(int32(Into) + 1, 1, Len);
			D.SeasonX = s + D.SeasonT;
			break;
		}
		Into -= Len;
	}
	return D;
}

double OceanCalendar::WorldDayAt(int32 Seed, int32 Year, EOceanSeason Season, double SeasonT)
{
	double Day = 0.0;
	if (Year >= 1)
	{
		for (int32 y = 1; y < Year; ++y)
		{
			Day += YearDays(Seed, y);
		}
	}
	else
	{
		for (int32 y = Year; y < 1; ++y)
		{
			Day -= YearDays(Seed, y);
		}
	}
	for (int32 s = 0; s < int32(Season); ++s)
	{
		Day += SeasonDays(Seed, Year, EOceanSeason(s));
	}
	return Day + FMath::Clamp(SeasonT, 0.0, 1.0) * SeasonDays(Seed, Year, Season);
}

FOceanNature OceanCalendar::Nature(const FOceanDate& Date)
{
	const double X = Date.SeasonX;
	FOceanNature N;
	// Early spring: the trees and shrubs that lost their leaves start growing new ones; by the end of mid spring they are
	// in full leaf. They turn in early autumn, fall through mid autumn and are all down by early winter.
	N.LeafOut = Curve({ { 0.f, 0.f }, { 1.f, 0.35f }, { 2.f, 1.f }, { 7.f, 1.f }, { 7.5f, 0.6f }, { 8.f, 0.25f }, { 8.7f, 0.05f }, { 9.f, 0.f }, { 12.f, 0.f } }, X);
	N.LeafTurn = Curve({ { 0.f, 0.f }, { 6.f, 0.f }, { 6.7f, 0.6f }, { 7.4f, 1.f }, { 12.f, 1.f } }, X);
	// The fallen leaves lie through the winter and rot away in spring.
	N.Litter = Curve({ { 0.f, 0.55f }, { 1.f, 0.3f }, { 2.5f, 0.f }, { 7.f, 0.f }, { 7.5f, 0.3f }, { 8.f, 0.6f }, { 9.f, 1.f }, { 11.f, 0.85f }, { 12.f, 0.55f } }, X);
	// Flowers come up in mid spring; the early ones die in late spring and are gone by early summer, while more come out
	// and last the summer.
	N.EarlyFlowers = Curve({ { 0.f, 0.f }, { 0.7f, 0.f }, { 1.2f, 0.6f }, { 1.6f, 1.f }, { 2.2f, 1.f }, { 2.7f, 0.4f }, { 2.95f, 0.1f }, { 3.f, 0.f }, { 12.f, 0.f } }, X);
	N.LateFlowers = Curve({ { 0.f, 0.f }, { 1.3f, 0.f }, { 1.8f, 0.5f }, { 2.5f, 1.f }, { 5.5f, 1.f }, { 6.f, 0.6f }, { 6.6f, 0.2f }, { 7.f, 0.f }, { 12.f, 0.f } }, X);
	// The fruit trees blossom in late spring; through the summer the blossom turns to fruit, which ripens and falls from
	// late summer on (most of it in early and mid autumn, the last of it into early winter) and rots where it lies.
	N.Blossom = Curve({ { 0.f, 0.f }, { 2.f, 0.f }, { 2.3f, 0.7f }, { 2.6f, 1.f }, { 2.95f, 1.f }, { 3.5f, 0.6f }, { 4.2f, 0.2f }, { 4.8f, 0.05f }, { 5.f, 0.f }, { 12.f, 0.f } }, X);
	N.FruitGrow = Curve({ { 0.f, 0.f }, { 3.f, 0.f }, { 4.f, 0.3f }, { 5.f, 0.6f }, { 6.f, 0.9f }, { 6.5f, 1.f }, { 12.f, 1.f } }, X);
	N.FruitOnTree = Curve({ { 0.f, 0.f }, { 3.f, 0.f }, { 3.4f, 1.f }, { 5.f, 1.f }, { 6.f, 0.9f }, { 7.f, 0.55f }, { 8.f, 0.08f }, { 9.f, 0.02f }, { 9.5f, 0.f }, { 12.f, 0.f } }, X);
	if (X >= 5.0 && X < 10.5)
	{
		const float Rot = Curve({ { 5.f, 1.f }, { 8.5f, 1.f }, { 9.5f, 0.5f }, { 10.5f, 0.f } }, X);
		N.FruitOnGround = (1.f - N.FruitOnTree) * Rot;
	}
	// Pinecones drop in autumn and lie through the winter; in spring some sprout and the rest rot away.
	N.Cones = Curve({ { 0.f, 1.f }, { 1.f, 0.85f }, { 2.f, 0.6f }, { 3.f, 0.4f }, { 6.f, 0.35f }, { 7.f, 0.6f }, { 8.5f, 1.f }, { 12.f, 1.f } }, X);
	// The grass starts to die back in late autumn and greens again in early spring.
	N.GrassDead = Curve({ { 0.f, 0.55f }, { 0.6f, 0.35f }, { 1.5f, 0.f }, { 7.5f, 0.f }, { 8.5f, 0.4f }, { 9.5f, 0.7f }, { 10.5f, 0.8f }, { 11.2f, 0.75f }, { 12.f, 0.55f } }, X);
	// Frost and ice creep in through late autumn, are everywhere in mid winter and slowly leave in late winter.
	N.Frost = Curve({ { 0.f, 0.15f }, { 0.6f, 0.f }, { 8.f, 0.f }, { 8.8f, 0.25f }, { 9.5f, 0.55f }, { 10.f, 1.f }, { 10.9f, 1.f }, { 11.5f, 0.6f }, { 12.f, 0.15f } }, X);
	N.Ice = Curve({ { 0.f, 0.f }, { 8.6f, 0.f }, { 9.8f, 0.6f }, { 10.2f, 1.f }, { 10.9f, 1.f }, { 11.7f, 0.3f }, { 12.f, 0.f } }, X);
	// The longest days in mid summer, the shortest in mid winter; the warmth lags a little behind the sun.
	const double Phase = 2.0 * PI * (X - 4.5) / 12.0;
	N.Daylight = float(0.5 + 0.5 * FMath::Cos(Phase));
	N.TempOffsetC = float(11.0 * FMath::Cos(2.0 * PI * (X - 5.0) / 12.0) - 5.0);
	return N;
}

double OceanCalendar::SunDeclination(const FOceanDate& Date)
{
	return FMath::DegreesToRadians(23.44) * FMath::Cos(2.0 * PI * (Date.SeasonX - 4.5) / 12.0);
}

void OceanCalendar::TreeLife(uint32 Hash, float& OutAgeAtStart, float& OutLifespan)
{
	// A hundred to three hundred years.
	OutLifespan = 100.f + 200.f * Unit(Hash, 1u);
	OutAgeAtStart = 20.f + (OutLifespan - 25.f) * Unit(Hash, 2u);
}

float OceanCalendar::GrownSinceStartCm(uint32 Hash, double Years)
{
	return float(FMath::Max(Years, 0.0) * (1.0 + Unit(Hash, 3u)));
}

float OceanCalendar::ConeAge(uint32 Hash)
{
	return 10.f + 2.f * Unit(Hash, 4u);
}

int32 OceanCalendar::ConesInYear(uint32 Hash, float Age)
{
	const float First = ConeAge(Hash);
	if (Age < First)
	{
		return 0;
	}
	// Only a few at first, a few more every year.
	return FMath::Min(2 + FMath::FloorToInt32((Age - First) * 1.6f), 60);
}

// ------------------------------------------------------------------------------------------------
// The moon and the tides
// ------------------------------------------------------------------------------------------------

namespace
{
	uint32 MoonHash(int32 Seed, uint32 Salt)
	{
		return FProcNoise::Hash(uint32(Seed), Salt, 0x300Bu);
	}

	/** Where in the world's chain of lunar cycles a day falls: the cycle's number and the days into it. */
	void CycleOf(int32 Seed, double WorldDay, int64& OutIndex, double& OutT)
	{
		const int32 Len = OceanMoon::CycleDays(Seed);
		// (A new world does not always begin at new moon.)
		const double Shifted = WorldDay + double(MoonHash(Seed, 2u) % uint32(Len));
		OutIndex = int64(FMath::FloorToDouble(Shifted / Len));
		OutT = Shifted - double(OutIndex) * Len;
	}

	/** Hours after the world began that the tides count from (a high water). */
	double TideOrigin(int32 Seed)
	{
		return Unit(MoonHash(Seed, 3u), 7u) * OceanMoon::TideHours(Seed);
	}
}

const TCHAR* FOceanMoon::PhaseName() const
{
	if (CycleDay == CentreDay)
	{
		return TEXT("Full moon");
	}
	if (CycleDay == 1 || CycleDay == CycleDays)
	{
		return TEXT("New moon");
	}
	if (Phase < 0.22) return TEXT("Waxing crescent");
	if (Phase < 0.28) return TEXT("First quarter");
	if (Phase < 0.5) return TEXT("Waxing gibbous");
	if (Phase < 0.72) return TEXT("Waning gibbous");
	if (Phase < 0.78) return TEXT("Last quarter");
	return TEXT("Waning crescent");
}

int32 OceanMoon::CycleDays(int32 Seed)
{
	return 17 + int32(MoonHash(Seed, 1u) % 6u);
}

double OceanMoon::TideHours(int32 Seed)
{
	// (To a tenth of an hour, so the captain's log can say it plainly.)
	return FMath::RoundToDouble(50.0 + 70.0 * Unit(MoonHash(Seed, 4u), 8u)) / 10.0;
}

float OceanMoon::SpringRangeM(int32 Seed)
{
	return 1.2f + 0.6f * Unit(MoonHash(Seed, 5u), 9u);
}

FOceanMoon OceanMoon::At(int32 Seed, double WorldDay)
{
	FOceanMoon M;
	M.CycleDays = CycleDays(Seed);
	M.CentreDay = (M.CycleDays + 1) / 2;
	int64 Index = 0;
	CycleOf(Seed, WorldDay, Index, M.CycleT);
	M.CycleDay = FMath::Clamp(int32(M.CycleT) + 1, 1, M.CycleDays);
	// Full exactly at the middle of the middle day.
	const double Full = M.CentreDay - 0.5;
	M.Phase = FMath::Frac(0.5 + (M.CycleT - Full) / M.CycleDays);
	M.Lit = float(0.5 - 0.5 * FMath::Cos(2.0 * PI * M.Phase));
	// The waves: at their biggest all through the middle day, building over the last few hours before it and dying away
	// over the first few after; a little bigger for a couple of days either side.
	const double FromFull = FMath::Abs(M.CycleT - Full);
	auto Smooth = [](double A, double B, double X) { const double T = FMath::Clamp((X - A) / (B - A), 0.0, 1.0); return T * T * (3.0 - 2.0 * T); };
	M.WaveBoost = float(1.0 + 0.65 * (1.0 - Smooth(0.5, 0.75, FromFull)) + 0.15 * (1.0 - Smooth(0.5, 2.5, FromFull)));
	// The tide: biggest at full moon, about half that at new moon.
	M.TideHours = TideHours(Seed);
	M.TideRangeM = SpringRangeM(Seed) * (0.45f + 0.55f * M.Lit);
	const double A = FMath::Frac((WorldDay * 24.0 - TideOrigin(Seed)) / M.TideHours); // 0 high water, 0.5 low water
	M.TideM = float(0.5 * M.TideRangeM * FMath::Cos(2.0 * PI * A));
	M.TideLevel = float(0.5 + 0.5 * FMath::Cos(2.0 * PI * A));
	M.bRising = A >= 0.5;
	M.HoursToTurn = (M.bRising ? 1.0 - A : 0.5 - A) * M.TideHours;
	return M;
}

double OceanMoon::CycleDayStart(int32 Seed, double WorldDay, int32 CycleDay)
{
	int64 Index = 0;
	double T = 0.0;
	CycleOf(Seed, WorldDay, Index, T);
	return WorldDay - T + FMath::Clamp(CycleDay, 1, CycleDays(Seed)) - 1;
}

double OceanMoon::NextTide(int32 Seed, double WorldDay, bool bHigh)
{
	const double Hours = TideHours(Seed);
	const double A = (WorldDay * 24.0 - TideOrigin(Seed)) / Hours + (bHigh ? 0.0 : 0.5);
	const double Next = FMath::FloorToDouble(A) + 1.0; // the next whole turn after now
	return ((Next - (bHigh ? 0.0 : 0.5)) * Hours + TideOrigin(Seed)) / 24.0;
}

FString OceanMoon::TideText(const FOceanMoon& Moon)
{
	const int32 Minutes = FMath::RoundToInt32(Moon.HoursToTurn * 60.0);
	const FString When = Minutes >= 60 ? FString::Printf(TEXT("%d h %02d min"), Minutes / 60, Minutes % 60) : FString::Printf(TEXT("%d min"), Minutes);
	if (Moon.HoursToTurn < 0.25 || Moon.HoursToTurn > Moon.TideHours * 0.5 - 0.25)
	{
		// (Within a quarter of an hour of the turn: the water is slack.)
		const bool bHighNow = Moon.TideLevel > 0.5f;
		return FString::Printf(TEXT("%s water (%+.1f m), turning"), bHighNow ? TEXT("High") : TEXT("Low"), Moon.TideM);
	}
	return FString::Printf(TEXT("%s, %+.1f m: %s water in %s"), Moon.bRising ? TEXT("Coming in") : TEXT("Going out"), Moon.TideM,
		Moon.bRising ? TEXT("high") : TEXT("low"), *When);
}

float OceanCalendar::SaplingHeightCm(uint32 Hash, double Years, float FullHeightCm)
{
	if (Years <= 0.0)
	{
		return 0.f;
	}
	const double ToPlayer = 4.0 + 3.0 * Unit(Hash, 5u); // four to seven years to reach 180 cm
	if (Years < ToPlayer)
	{
		return float(FMath::Max(180.0 * FMath::Pow(Years / ToPlayer, 1.25), 3.0));
	}
	const double Up = (Years - ToPlayer) / 24.0;
	const double T = FMath::Clamp(Up, 0.0, 1.0);
	return float(180.0 + (FMath::Max(FullHeightCm, 180.f) - 180.0) * T * T * (3.0 - 2.0 * T) + FMath::Max(Years - ToPlayer - 24.0, 0.0) * (1.0 + Unit(Hash, 6u)));
}
