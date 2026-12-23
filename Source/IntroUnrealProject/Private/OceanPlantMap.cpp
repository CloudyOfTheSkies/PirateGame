#include "OceanPlantMap.h"

#include "ProcPlantSpecies.h"
#include "ProcWorldGenerator.h"

namespace
{
	const TPair<float, FColor> TempStops[] = {
		{ -30.f, FColor(44, 46, 132) }, { -15.f, FColor(52, 92, 196) }, { -4.f, FColor(92, 166, 224) }, { 4.f, FColor(164, 214, 226) },
		{ 10.f, FColor(176, 214, 148) }, { 16.f, FColor(240, 226, 122) }, { 22.f, FColor(240, 154, 60) }, { 27.f, FColor(212, 70, 40) },
		{ 34.f, FColor(140, 16, 28) } };

	FColor Scale(const FColor& C, float F)
	{
		return FColor(uint8(FMath::Clamp(C.R * F, 0.f, 255.f)), uint8(FMath::Clamp(C.G * F, 0.f, 255.f)), uint8(FMath::Clamp(C.B * F, 0.f, 255.f)), 255);
	}

	FColor MixColor(const FColor& A, const FColor& B, float T)
	{
		return FColor(uint8(FMath::Lerp(float(A.R), float(B.R), T)), uint8(FMath::Lerp(float(A.G), float(B.G), T)), uint8(FMath::Lerp(float(A.B), float(B.B), T)), 255);
	}

	/** Up to Most names of the kinds in the list, best suited first. */
	FString Names(const TArray<TPair<int32, float>>& Found, TFunctionRef<bool(const FPlantSpecies&)> Which, int32 Most)
	{
		const TArray<FPlantSpecies>& All = ProcPlantSpecies::All();
		FString Out;
		int32 Shown = 0, More = 0;
		for (const TPair<int32, float>& F : Found)
		{
			const FPlantSpecies& Sp = All[F.Key];
			if (!Which(Sp))
			{
				continue;
			}
			if (Shown < Most)
			{
				Out += (Shown > 0 ? TEXT(", ") : TEXT("")) + Sp.Name.ToLower();
				++Shown;
			}
			else
			{
				++More;
			}
		}
		if (More > 0)
		{
			Out += FString::Printf(TEXT(" and %d more"), More);
		}
		return Out;
	}
}

const TCHAR* OceanPlantMap::LayerName(EOceanMapLayer Layer)
{
	switch (Layer)
	{
	case EOceanMapLayer::Temperature: return TEXT("Temperature");
	case EOceanMapLayer::Forests: return TEXT("Forests");
	default: return TEXT("Chart");
	}
}

FColor OceanPlantMap::TemperatureColor(float TempC)
{
	const int32 Last = UE_ARRAY_COUNT(TempStops) - 1;
	if (TempC <= TempStops[0].Key)
	{
		return TempStops[0].Value;
	}
	for (int32 i = 1; i <= Last; ++i)
	{
		if (TempC <= TempStops[i].Key)
		{
			return MixColor(TempStops[i - 1].Value, TempStops[i].Value, (TempC - TempStops[i - 1].Key) / (TempStops[i].Key - TempStops[i - 1].Key));
		}
	}
	return TempStops[Last].Value;
}

FColor OceanPlantMap::PixelColor(EOceanMapLayer Layer, const FProcWorldGenerator& Gen, double Xcm, double Ycm, float HeightM, bool bDetailed, double CmPerPx)
{
	// The land without its tiles: climates are hundreds of km across, and a chart of the planet must not work out every tile.
	const FProcBroadScope Broad;
	FProcWorldSample Smp;
	if (HeightM >= 0.f)
	{
		Smp = Gen.Sample(Xcm, Ycm);
		if (!bDetailed)
		{
			// Far out one pixel covers many patches of wet and dry, hill and plain, so a single look would be noise: the
			// land's height and wetness averaged over the pixel. (The chart's own heights there are only the coasts' outlines.)
			constexpr int32 Looks = 4;
			double Height = 0.0, Dryness = 0.0, Sand = 0.0;
			int32 Land = 0;
			for (int32 j = 0; j < Looks; ++j)
			{
				for (int32 i = 0; i < Looks; ++i)
				{
					const FProcWorldSample At = Gen.Sample(Xcm + ((i + 0.5) / Looks - 0.5) * CmPerPx, Ycm + ((j + 0.5) / Looks - 0.5) * CmPerPx);
					if (At.HeightCm >= 0.0)
					{
						Height += At.HeightCm;
						Dryness += At.Dryness;
						Sand += At.Sand;
						++Land;
					}
				}
			}
			if (Land > 0)
			{
				Smp.HeightCm = Height / Land;
				Smp.Dryness = float(Dryness / Land);
				Smp.Sand = float(Sand / Land);
			}
			HeightM = FMath::Max(float(Smp.HeightCm * 0.01), 0.f);
		}
		Smp.HeightCm = HeightM * 100.0;
	}
	if (Layer == EOceanMapLayer::Temperature)
	{
		const FColor C = TemperatureColor(Gen.MeanTempC(Xcm, FMath::Max(HeightM, 0.f)));
		return HeightM < 0.f ? Scale(C, 0.72f) : C; // (the sea darker, so the land stands out)
	}
	if (HeightM < 0.f)
	{
		return MixColor(FColor(56, 82, 114), FColor(34, 54, 84), FMath::Clamp(-HeightM / 600.f, 0.f, 1.f));
	}
	return ProcPlantSpecies::ZoneColor(ProcPlantSpecies::ZoneOf(ProcPlantSpecies::ClimateAt(Gen, Smp)));
}

void OceanPlantMap::Legend(EOceanMapLayer Layer, TArray<TPair<FColor, FString>>& Out)
{
	Out.Reset();
	if (Layer == EOceanMapLayer::Temperature)
	{
		for (int32 T = 30; T >= -30; T -= 10)
		{
			Out.Add({ TemperatureColor(float(T)), FString::Printf(TEXT("%d °C"), T) });
		}
	}
	else if (Layer == EOceanMapLayer::Forests)
	{
		for (int32 Z = 0; Z < int32(EPlantZone::Count); ++Z)
		{
			Out.Add({ ProcPlantSpecies::ZoneColor(EPlantZone(Z)), ProcPlantSpecies::ZoneName(EPlantZone(Z)) });
		}
	}
}

FString OceanPlantMap::Describe(const FProcWorldGenerator& Gen, double Xcm, double Ycm)
{
	const FProcWorldSample Smp = Gen.Sample(Xcm, Ycm);
	const float Hm = float(Smp.HeightCm * 0.01);
	const float TempC = Gen.MeanTempC(Xcm, FMath::Max(Hm, 0.f));
	if (Hm < 0.f)
	{
		return FString::Printf(TEXT("Open sea, %.0f m deep   %.0f °C over the year"), -Hm, TempC);
	}
	const FPlantClimate Climate = ProcPlantSpecies::ClimateAt(Gen, Smp);
	FString Out = FString::Printf(TEXT("%s   %.0f °C over the year, %d mm of rain   %.0f m up"), ProcPlantSpecies::ZoneName(ProcPlantSpecies::ZoneOf(Climate)),
		TempC, ProcPlantSpecies::RainMm(Climate.Wet, TempC), Hm);
	TArray<TPair<int32, float>> Found;
	ProcPlantSpecies::SpeciesAt(Climate, Found);
	const FString Trees = Names(Found, [](const FPlantSpecies& S) { return S.IsTree(); }, 8);
	const FString Shrubs = Names(Found, [](const FPlantSpecies& S) { return S.IsBush(); }, 6);
	const FString Ground = Names(Found, [](const FPlantSpecies& S) { return S.Layer == EPlantLayer::Ground; }, 7);
	Out += TEXT("\nTrees: ") + (Trees.IsEmpty() ? FString(TEXT("none")) : Trees);
	if (!Shrubs.IsEmpty())
	{
		Out += TEXT("\nShrubs: ") + Shrubs;
	}
	if (!Ground.IsEmpty())
	{
		Out += TEXT("\nOn the ground: ") + Ground;
	}
	return Out;
}
