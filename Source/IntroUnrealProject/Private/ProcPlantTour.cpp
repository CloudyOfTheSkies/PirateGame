#include "ProcPlantTour.h"

#include "ProcPlantSpecies.h"
#include "ProcWorldGenerator.h"

void ProcPlantTour::FindWoods(const FProcWorldGenerator& Gen, const FVector& From, TArray<FSpot>& Out)
{
	struct FWanted
	{
		const TCHAR* Name;
		EPlantZone Zone;
		float Cover; // at least this much tree cover
	};
	const FWanted Wanted[] = {
		{ TEXT("V0_Boreal"), EPlantZone::Boreal, 0.6f },
		{ TEXT("V1_TemperateRain"), EPlantZone::TemperateRain, 0.6f },
		{ TEXT("V2_Mediterranean"), EPlantZone::Mediterranean, 0.25f },
		{ TEXT("V3_Savanna"), EPlantZone::Savanna, 0.1f },
		{ TEXT("V4_Rainforest"), EPlantZone::TropicalRain, 0.6f },
	};
	Out.Reset();
	FVector2D Min, Max;
	if (!Gen.GetWorldBoundsCm(Min, Max))
	{
		Min = FVector2D(From) - FVector2D(5e8, 5e8);
		Max = FVector2D(From) + FVector2D(5e8, 5e8);
	}
	const double Step = 4000000.0; // 40 km
	for (const FWanted& Want : Wanted)
	{
		double Best = TNumericLimits<double>::Max();
		FVector Found = FVector::ZeroVector;
		for (double X = Min.X + Step * 0.5; X < Max.X; X += Step)
		{
			for (double Y = Min.Y + Step * 0.5; Y < Max.Y; Y += Step)
			{
				const double D = FVector2D::DistSquared(FVector2D(X, Y), FVector2D(From));
				if (D >= Best)
				{
					continue;
				}
				auto Fits = [&](double Px, double Py)
				{
					const FProcWorldSample Smp = Gen.Sample(Px, Py);
					return Smp.HeightCm > 500.0 && Smp.HeightCm < 60000.0 && Smp.TreeCover >= Want.Cover && Smp.Water <= 0.f &&
						ProcPlantSpecies::ZoneOf(ProcPlantSpecies::ClimateAt(Gen, Smp)) == Want.Zone;
				};
				// (The same country 300 m to every side, so the view is all of it.)
				if (Fits(X, Y) && Fits(X + 30000.0, Y) && Fits(X - 30000.0, Y) && Fits(X, Y + 30000.0) && Fits(X, Y - 30000.0) &&
					Gen.GetNormal(X, Y, 300.0).Z > 0.93)
				{
					Best = D;
					Found = FVector(X, Y, Gen.GetHeight(X, Y));
				}
			}
		}
		if (Best < TNumericLimits<double>::Max())
		{
			Out.Add({ Want.Name, Found });
		}
	}
}
