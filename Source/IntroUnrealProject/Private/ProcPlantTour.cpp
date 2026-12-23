#include "ProcPlantTour.h"

#include "ProcForest.h"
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
	// The land on a 40 km grid (told from the sea by the continents' outlines, which costs next to nothing), nearest first.
	const double Step = 4000000.0;
	TArray<FVector2D> Land;
	for (double X = Min.X + Step * 0.5; X < Max.X; X += Step)
	{
		for (double Y = Min.Y + Step * 0.5; Y < Max.Y; Y += Step)
		{
			if (Gen.MapHeightM(X, Y) > 0.f)
			{
				Land.Emplace(X, Y);
			}
		}
	}
	const FVector2D Here(From);
	Land.Sort([&Here](const FVector2D& A, const FVector2D& B) { return FVector2D::DistSquared(A, Here) < FVector2D::DistSquared(B, Here); });
	for (const FWanted& Want : Wanted)
	{
		auto Fits = [&](double Px, double Py)
		{
			const FProcWorldSample Smp = Gen.Sample(Px, Py);
			return Smp.HeightCm > 500.0 && Smp.HeightCm < 60000.0 && Smp.TreeCover >= Want.Cover && Smp.Water <= 0.f &&
				ProcPlantSpecies::ZoneOf(ProcPlantSpecies::ClimateAt(Gen, Smp)) == Want.Zone;
		};
		// The land without its tiles first (a tile takes a second or two to work out), then the few that pass in full.
		int32 Tries = 0;
		for (const FVector2D& P : Land)
		{
			{
				const FProcBroadScope Broad;
				if (!Fits(P.X, P.Y))
				{
					continue;
				}
			}
			// (The same country 300 m to every side, so the view is all of it.)
			if (Fits(P.X, P.Y) && Fits(P.X + 30000.0, P.Y) && Fits(P.X - 30000.0, P.Y) && Fits(P.X, P.Y + 30000.0) && Fits(P.X, P.Y - 30000.0) &&
				Gen.GetNormal(P.X, P.Y, 300.0).Z > 0.93)
			{
				Out.Add({ Want.Name, FVector(P.X, P.Y, Gen.GetHeight(P.X, P.Y)) });
				break;
			}
			if (++Tries >= 60)
			{
				break;
			}
		}
	}
}

FVector ProcPlantTour::ClearView(const FProcForest& Forest, const FProcWorldGenerator& Gen, const FVector& Around, float YawDeg)
{
	constexpr double Reach = 2000.0, Step = 100.0, Margin = 1000.0;
	TArray<FProcForest::FSite> Sites;
	Forest.GetSites(Gen, FVector2D(Around) - FVector2D(Reach + Margin), FVector2D(Around) + FVector2D(Reach + Margin), Sites, 7u);
	const FVector2D Ahead(FMath::Cos(FMath::DegreesToRadians(YawDeg)), FMath::Sin(FMath::DegreesToRadians(YawDeg)));
	FVector Best = Around;
	double BestClear = -1.0;
	for (double Dx = -Reach; Dx <= Reach; Dx += Step)
	{
		for (double Dy = -Reach; Dy <= Reach; Dy += Step)
		{
			const FVector2D P(Around.X + Dx, Around.Y + Dy);
			double Clear = Margin;
			for (const FProcForest::FSite& Site : Sites)
			{
				if (Site.TypeIndex == INDEX_NONE)
				{
					continue;
				}
				const FVector2D To(Site.X - P.X, Site.Y - P.Y);
				const double D = To.Size();
				// (What stands in front of the camera counts as nearer than what stands beside or behind it.)
				Clear = FMath::Min(Clear, FVector2D::DotProduct(To, Ahead) > 0.7 * D ? D * 0.6 : D);
			}
			if (Clear <= BestClear)
			{
				continue;
			}
			// (And on dry ground: there is nothing growing over a river either.)
			const FProcWorldSample Smp = Gen.Sample(P.X, P.Y);
			if (Smp.Water <= 0.f && Smp.HeightCm > 100.0)
			{
				BestClear = Clear;
				Best = FVector(P.X, P.Y, Gen.GetHeight(P.X, P.Y));
			}
		}
	}
	return Best;
}
