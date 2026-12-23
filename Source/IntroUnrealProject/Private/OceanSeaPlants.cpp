#include "OceanSeaPlants.h"

#include "ProcWorldGenerator.h"
#include "ProcPlantMeshes.h"
#include "OceanSettlements.h"
#include "OceanCalendar.h"
#include "OceanTreasure.h"
#include "OceanWeather.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Engine/CollisionProfile.h"
#include "HAL/PlatformTime.h"
#include "Engine/Texture2D.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanSeaPlants, Log, All);

namespace OceanSeaPlants
{
namespace
{
using EK = EKind;
using EL = ELayer;
using ES = ESkin;

// ---------------------------------------------------------------------------------------------------------
// The kinds
// ---------------------------------------------------------------------------------------------------------

const TArray<FKindDef>& Defs()
{
	static const TArray<FKindDef> Table = {
		// Kind              Name             Var Layer         Slots                                   Dens  Radius Scale        Align Sink   Shadow Coll   Moves  MotionM
		{ EK::Eelgrass,      TEXT("Eelgrass"),      3, EL::Meadow,    { ES::Grass },                          40.f, 0.f,   0.7f, 1.3f,  0.6f, 0.04f, false, false, true,  45.f },
		{ EK::TurtleGrass,   TEXT("TurtleGrass"),   2, EL::Meadow,    { ES::Grass },                          45.f, 0.f,   0.7f, 1.25f, 0.6f, 0.03f, false, false, true,  45.f },
		{ EK::GiantKelp,     TEXT("GiantKelp"),     4, EL::Kelp,      { ES::Kelp, ES::Rock },                 1.6f, 0.8f,  0.85f, 1.15f, 0.2f, 0.15f, true,  false, true,  140.f },
		{ EK::Oarweed,       TEXT("Oarweed"),       2, EL::Kelp,      { ES::Kelp, ES::Rock },                 9.f,  0.4f,  0.7f, 1.3f,  0.5f, 0.06f, false, false, true,  70.f },
		{ EK::Wrack,         TEXT("Wrack"),         3, EL::Shore,     { ES::Wrack },                          30.f, 0.f,   0.6f, 1.3f,  0.8f, 0.04f, false, false, true,  60.f },
		{ EK::WrackRock,     TEXT("WrackRock"),     2, EL::Shore,     { ES::Rock, ES::Wrack },                1.5f, 1.0f,  0.7f, 1.5f,  0.3f, 0.25f, true,  true,  true,  60.f },
		{ EK::SeaLettuce,    TEXT("SeaLettuce"),    2, EL::Shore,     { ES::Lettuce },                        14.f, 0.f,   0.7f, 1.4f,  0.9f, 0.02f, false, false, true,  50.f },
		{ EK::Mangrove,      TEXT("Mangrove"),      3, EL::Mangrove,  { ES::MangroveBark, ES::MangroveLeaves }, 4.5f, 2.2f,  0.8f, 1.25f, 0.f,  0.1f,  true,  true,  true,  150.f },
		{ EK::MangroveYoung, TEXT("MangroveYoung"), 2, EL::Mangrove,  { ES::MangroveBark, ES::MangroveLeaves }, 3.f,  0.8f,  0.7f, 1.3f,  0.f,  0.05f, true,  false, true,  100.f },
		{ EK::MangrovePegs,  TEXT("MangrovePegs"),  2, EL::Shore,     { ES::MangroveBark },                   10.f, 0.f,   0.8f, 1.3f,  0.9f, 0.05f, false, false, false, 0.f },
		{ EK::Sargassum,     TEXT("Sargassum"),     3, EL::Sargassum, { ES::Sargassum },                      5.f,  1.6f,  1.0f, 2.0f,  0.f,  0.f,   false, false, true,  650.f },
		{ EK::ReefRock,      TEXT("ReefRock"),      3, EL::Reef,      { ES::Rock, ES::Coral },                7.f,  1.3f,  0.7f, 1.6f,  0.7f, 0.3f,  true,  false, false, 0.f },
		{ EK::ReefBed,       TEXT("ReefBed"),       3, EL::ReefSmall, { ES::Coral },                          11.f, 0.f,   0.7f, 1.3f,  0.9f, 0.1f,  false, false, false, 0.f },
		{ EK::TableCoral,    TEXT("TableCoral"),    2, EL::Reef,      { ES::Coral },                          4.f,  1.0f,  0.7f, 1.4f,  0.3f, 0.1f,  true,  false, false, 0.f },
		{ EK::Elkhorn,       TEXT("Elkhorn"),       2, EL::Reef,      { ES::Coral },                          9.f,  0.9f,  0.7f, 1.4f,  0.3f, 0.12f, true,  false, false, 0.f },
		{ EK::BrainCoral,    TEXT("BrainCoral"),    3, EL::Reef,      { ES::Coral },                          13.f, 0.6f,  0.6f, 1.6f,  0.7f, 0.12f, true,  false, false, 0.f },
		{ EK::MoundCoral,    TEXT("MoundCoral"),    2, EL::Reef,      { ES::Coral },                          9.f,  0.8f,  0.6f, 1.7f,  0.7f, 0.15f, true,  false, false, 0.f },
		{ EK::Staghorn,      TEXT("Staghorn"),      3, EL::Reef,      { ES::Coral },                          20.f, 0.6f,  0.7f, 1.4f,  0.4f, 0.08f, true,  false, false, 0.f },
		{ EK::SeaFan,        TEXT("SeaFan"),        2, EL::ReefSmall, { ES::SoftCoral },                      16.f, 0.3f,  0.6f, 1.4f,  0.2f, 0.05f, false, false, true,  50.f },
		{ EK::SoftCoral,     TEXT("SoftCoral"),     3, EL::ReefSmall, { ES::SoftCoral },                      30.f, 0.3f,  0.6f, 1.5f,  0.6f, 0.05f, false, false, true,  50.f },
	};
	return Table;
}

const FLayerDef LayerDefs[NumLayers] = {
	// CellM  ReachM  MinHeightM  MaxHeightM
	{ 32.f,  110.f,  -12.f,      0.6f },  // Meadow
	{ 64.f,  220.f,  -28.f,      -0.5f }, // Kelp
	{ 32.f,  160.f,  -4.f,       2.5f },  // Shore
	{ 64.f,  650.f,  -2.5f,      2.5f },  // Mangrove
	{ 64.f,  220.f,  -32.f,      0.f },   // Reef
	{ 32.f,  110.f,  -32.f,      -1.f },  // ReefSmall
	{ 128.f, 650.f,  -100000.f,  -25.f }, // Sargassum
};

const TCHAR* SkinNames[NumSkins] = {
	TEXT("Grass"), TEXT("Kelp"), TEXT("Wrack"), TEXT("Lettuce"), TEXT("Rock"), TEXT("Sargassum"), TEXT("Coral"), TEXT("SoftCoral"),
	TEXT("MangroveBark"), TEXT("MangroveLeaves") };

/** Giant kelp models' heights (m), one per variant, shortest first (OceanSeaPlantModels.cpp builds them this tall). */
constexpr float KelpHeightsM[4] = { 6.f, 10.f, 15.f, 21.f };

// ---------------------------------------------------------------------------------------------------------
// Shapes of the rules
// ---------------------------------------------------------------------------------------------------------

/** 0 outside [A0, B0], 1 inside [A1, B1], smooth between. */
float Win(float V, float A0, float A1, float B1, float B0)
{
	if (V <= A0 || V >= B0)
	{
		return 0.f;
	}
	const float Up = A1 > A0 ? FMath::SmoothStep(A0, A1, V) : 1.f;
	const float Down = B0 > B1 ? 1.f - FMath::SmoothStep(B1, B0, V) : 1.f;
	return Up * Down;
}

/** Patches covering about Cover of the area, about SizeM across. */
float Patch(const FSeaWorld& W, double Xcm, double Ycm, double SizeM, float Cover, int32 Salt)
{
	const double S = 100.0 * SizeM;
	const float N = W.Noise.Fbm2(Xcm / S + Salt * 37.13, Ycm / S - Salt * 19.71, 3);
	const float T = (0.5f - Cover) * 0.8f;
	return FMath::SmoothStep(T - 0.07f, T + 0.07f, N);
}

/** The climate part of a kind's rule: how well the water's warmth suits it. */
float ClimateFit(EKind K, float T)
{
	switch (K)
	{
	case EK::Eelgrass: return Win(T, 1.f, 4.f, 19.f, 23.f);
	case EK::TurtleGrass: return Win(T, 19.f, 22.f, 60.f, 61.f);
	case EK::GiantKelp: return Win(T, 3.f, 6.f, 15.f, 18.5f);
	case EK::Oarweed: return Win(T, -1.f, 2.f, 14.f, 17.f);
	case EK::Wrack:
	case EK::WrackRock: return Win(T, -3.f, 0.f, 15.f, 18.f);
	case EK::SeaLettuce: return Win(T, 2.f, 5.f, 25.f, 28.f);
	case EK::Mangrove:
	case EK::MangroveYoung:
	case EK::MangrovePegs: return Win(T, 20.5f, 22.5f, 60.f, 61.f);
	case EK::Sargassum: return Win(T, 19.5f, 22.5f, 60.f, 61.f);
	default: return Win(T, 22.f, 23.5f, 60.f, 61.f); // the corals
	}
}

/** The reef's zones at a spot (tropical seas only). */
struct FReef
{
	float OK = 0.f;     // a reef grows along this stretch of coast
	float Lagoon = 0.f; // the sandy shallows by the beach
	float Crest = 0.f;  // the reef flat and crest
	float Fore = 0.f;   // the fore reef sloping away
	float Spur = 1.f;   // on a spur (1) or in a sandy groove between them (0)
};

FReef ReefAt(const FSeaWorld& W, const FSpot& S)
{
	FReef R;
	R.OK = ClimateFit(EK::BrainCoral, S.TempC);
	if (R.OK <= 0.f)
	{
		return R;
	}
	R.OK *= Patch(W, S.Xcm, S.Ycm, 380.0, 0.75f, 7);
	const float D = -S.HeightM;
	R.Lagoon = Win(D, 0.25f, 0.5f, 1.2f, 1.8f);
	R.Crest = Win(D, 1.f, 1.8f, 4.f, 6.f);
	R.Fore = Win(D, 3.5f, 6.f, 20.f, 32.f);
	// Spurs of coral run out to sea, with sandy grooves between them, from about 4 to 16 m down.
	const FVector2D Along(-S.Seaward.Y, S.Seaward.X);
	const double A = (S.Xcm * Along.X + S.Ycm * Along.Y) / 100.0;
	const float Wiggle = 2.f * W.Noise.Fbm2(S.Xcm / 4500.0 + 11.3, S.Ycm / 4500.0 - 5.1, 2);
	const float Spur = FMath::SmoothStep(-0.35f, 0.05f, FMath::Sin(float(FMath::Fmod(A / 16.0, 1000.0) * 2.0 * PI) + Wiggle));
	R.Spur = FMath::Lerp(1.f, Spur, Win(D, 3.f, 5.f, 14.f, 18.f));
	return R;
}

float MangroveZone(const FSeaWorld& W, const FSpot& S)
{
	const float C = ClimateFit(EK::Mangrove, S.TempC);
	if (C <= 0.f)
	{
		return 0.f;
	}
	return C * (1.f - FMath::SmoothStep(0.03f, 0.07f, S.Slope)) * Patch(W, S.Xcm, S.Ycm, 220.0, 0.55f, 9);
}

float SargassumRows(const FSeaWorld& W, const FSpot& S)
{
	const FVector2D Across(-W.RowDir.Y, W.RowDir.X);
	const double A = (S.Xcm * Across.X + S.Ycm * Across.Y) / 100.0;
	const float Bend = 2.5f * W.Noise.Fbm2(S.Xcm / 50000.0 + 3.7, S.Ycm / 50000.0 + 8.9, 2);
	const float Wave = 0.5f + 0.5f * FMath::Sin(float(FMath::Fmod(A / 55.0, 1000.0) * 2.0 * PI) + Bend);
	const float Row = FMath::SmoothStep(0.86f, 0.97f, Wave) * FMath::SmoothStep(-0.25f, 0.25f, W.Noise.Fbm2(S.Xcm / 70000.0 + 3.1, S.Ycm / 70000.0 - 1.7, 2));
	// And loose clumps between the rows.
	const float Loose = 0.25f * Patch(W, S.Xcm, S.Ycm, 90.0, 0.05f, 21);
	return FMath::Max(Row, Loose);
}

const FKindDef& DefOf(EKind K)
{
	return Defs()[int32(K)];
}
} // namespace

// ---------------------------------------------------------------------------------------------------------
// Public tables
// ---------------------------------------------------------------------------------------------------------

const FKindDef& Kind(EKind K)
{
	return DefOf(K);
}

FString MeshName(EKind K, int32 Variant)
{
	return FString::Printf(TEXT("SM_OW_Sea_%s_%d"), DefOf(K).Name, Variant);
}

const TCHAR* SkinName(ESkin S)
{
	return SkinNames[int32(S)];
}

const FLayerDef& Layer(ELayer L)
{
	return LayerDefs[int32(L)];
}

FSeaWorld::FSeaWorld(int32 InSeed)
	: Seed(InSeed)
	, Noise(InSeed ^ 0x5EA91A47)
{
	TideHalfM = 0.5f * OceanMoon::SpringRangeM(InSeed);
	const float A = FProcNoise::HashToUnit(FProcNoise::Hash(uint32(InSeed), 0x5A26u)) * 2.f * PI;
	RowDir = FVector2D(FMath::Cos(A), FMath::Sin(A));
}

int32 FCellPlants::Num() const
{
	int32 N = 0;
	for (const TArray<TArray<FTransform>>& K : Instances)
	{
		for (const TArray<FTransform>& V : K)
		{
			N += V.Num();
		}
	}
	return N;
}

bool ReplacesFoliageRow(const FString& RowName)
{
	static const TCHAR* Rows[] = { TEXT("Kelp"), TEXT("Sea grass"), TEXT("Branch coral"), TEXT("Brain coral"), TEXT("Table coral") };
	for (const TCHAR* R : Rows)
	{
		if (RowName == R)
		{
			return true;
		}
	}
	return false;
}

// ---------------------------------------------------------------------------------------------------------
// Where they grow
// ---------------------------------------------------------------------------------------------------------

float Rockiness(const FSeaWorld& W, const FSpot& S)
{
	const float Steep = FMath::SmoothStep(0.05f, 0.2f, S.Slope);
	const float Ledges = 0.85f * Patch(W, S.Xcm, S.Ycm, 140.0, 0.45f, 1);
	return FMath::Max(Steep, Ledges);
}

float Fit(const FSeaWorld& W, EKind K, const FSpot& S)
{
	const float C = ClimateFit(K, S.TempC);
	if (C <= 0.f)
	{
		return 0.f;
	}
	const float H = S.HeightM;
	const float D = -H;
	const float Th = W.TideHalfM;
	const float Flat = 1.f - FMath::SmoothStep(0.06f, 0.14f, S.Slope);
	switch (K)
	{
	case EK::Eelgrass:
	{
		const float F = Win(D, 0.3f, 1.f, 6.f, 11.f) * Flat;
		if (F <= 0.f) return 0.f;
		const FReef R = ReefAt(W, S);
		return C * F * (1.f - Rockiness(W, S)) * Patch(W, S.Xcm, S.Ycm, 40.0, 0.55f, 2) * (1.f - 0.85f * R.OK * R.Crest);
	}
	case EK::TurtleGrass:
	{
		const float F = Win(D, 0.2f, 0.6f, 5.f, 10.f) * Flat;
		if (F <= 0.f) return 0.f;
		const FReef R = ReefAt(W, S);
		const float Dense = R.OK * FMath::Max(R.Crest, R.Fore * R.Spur);
		return C * F * (1.f - 0.7f * Rockiness(W, S)) * Patch(W, S.Xcm, S.Ycm, 30.0, 0.6f, 3) * (1.f - 0.9f * Dense);
	}
	case EK::GiantKelp:
	{
		const float F = Win(D, 4.f, 7.f, 20.f, 27.f);
		if (F <= 0.f) return 0.f;
		return C * F * FMath::SmoothStep(0.25f, 0.55f, Rockiness(W, S)) * Patch(W, S.Xcm, S.Ycm, 70.0, 0.65f, 4);
	}
	case EK::Oarweed:
	{
		const float F = Win(D, 0.8f, 1.5f, 8.f, 12.f);
		if (F <= 0.f) return 0.f;
		return C * F * FMath::SmoothStep(0.25f, 0.55f, Rockiness(W, S)) * Patch(W, S.Xcm, S.Ycm, 25.0, 0.6f, 5);
	}
	case EK::Wrack:
	{
		const float F = Win(H, -Th - 0.45f, -Th - 0.05f, Th * 0.55f, Th + 0.15f);
		if (F <= 0.f) return 0.f;
		return C * F * FMath::SmoothStep(0.3f, 0.6f, Rockiness(W, S)) * Patch(W, S.Xcm, S.Ycm, 12.0, 0.75f, 6);
	}
	case EK::WrackRock:
	{
		const float F = Win(H, -Th - 0.6f, -Th - 0.1f, Th * 0.4f, Th + 0.1f) * (1.f - FMath::SmoothStep(0.1f, 0.25f, S.Slope));
		if (F <= 0.f) return 0.f;
		return C * F * (1.f - FMath::SmoothStep(0.3f, 0.6f, Rockiness(W, S))) * Patch(W, S.Xcm, S.Ycm, 35.0, 0.35f, 8);
	}
	case EK::SeaLettuce:
	{
		const float F = Win(H, -Th - 2.2f, -Th - 0.9f, -Th * 0.3f, Th * 0.2f);
		if (F <= 0.f) return 0.f;
		return C * F * FMath::Max(FMath::SmoothStep(0.2f, 0.5f, Rockiness(W, S)), 0.3f) * Patch(W, S.Xcm, S.Ycm, 15.0, 0.4f, 10);
	}
	case EK::Mangrove:
	{
		const float F = Win(H, -Th - 0.35f, -Th * 0.3f, Th + 0.2f, Th + 0.9f);
		return F > 0.f ? F * MangroveZone(W, S) : 0.f;
	}
	case EK::MangroveYoung:
	{
		const float F = Win(H, -Th - 0.7f, -Th - 0.25f, 0.f, Th * 0.6f);
		return F > 0.f ? F * MangroveZone(W, S) : 0.f;
	}
	case EK::MangrovePegs:
	{
		const float F = Win(H, -Th, -Th * 0.5f, Th + 0.3f, Th + 0.9f);
		return F > 0.f ? F * MangroveZone(W, S) : 0.f;
	}
	case EK::Sargassum:
	{
		const float F = Win(D, 25.f, 60.f, 1e7f, 1e7f + 1.f);
		return F > 0.f ? C * F * SargassumRows(W, S) : 0.f;
	}
	default:
		break;
	}
	// The corals.
	const FReef R = ReefAt(W, S);
	if (R.OK <= 0.f)
	{
		return 0.f;
	}
	switch (K)
	{
	case EK::ReefRock: return R.OK * (R.Crest * 0.8f + R.Fore * 0.6f * R.Spur) * Patch(W, S.Xcm, S.Ycm, 10.0, 0.7f, 11);
	// The reef's own floor (rubble, crusts, turf and small colonies) over the crest and the spurs, so they are not bare sand.
	case EK::ReefBed: return R.OK * FMath::Max(R.Lagoon * 0.15f, FMath::Max(R.Crest * 0.95f, R.Fore * R.Spur * Win(D, 3.f, 4.f, 18.f, 26.f) * 0.9f))
		* Patch(W, S.Xcm, S.Ycm, 9.0, 0.85f, 16);
	case EK::TableCoral: return R.OK * (R.Crest * 0.25f + R.Fore * 0.6f * R.Spur);
	case EK::Elkhorn: return R.OK * (R.Crest + R.Fore * 0.12f * R.Spur) * Patch(W, S.Xcm, S.Ycm, 16.0, 0.7f, 12);
	case EK::BrainCoral: return R.OK * (R.Lagoon * 0.2f + R.Crest * 0.3f + R.Fore * 0.65f * R.Spur);
	case EK::MoundCoral: return R.OK * (R.Lagoon * 0.25f + R.Crest * 0.25f + R.Fore * 0.55f * R.Spur);
	case EK::Staghorn: return R.OK * (R.Crest * 0.45f + Win(D, 2.f, 4.f, 12.f, 18.f) * 0.9f * R.Spur) * Patch(W, S.Xcm, S.Ycm, 14.0, 0.55f, 13);
	case EK::SeaFan: return R.OK * Win(D, 2.5f, 5.f, 25.f, 32.f) * R.Spur * Patch(W, S.Xcm, S.Ycm, 20.0, 0.6f, 14);
	case EK::SoftCoral: return R.OK * Win(D, 1.5f, 3.f, 22.f, 30.f) * R.Spur * Patch(W, S.Xcm, S.Ycm, 18.0, 0.65f, 15);
	default: return 0.f;
	}
}

FSpot SpotAt(const FProcWorldGenerator& Gen, double Xcm, double Ycm, double StepCm)
{
	FSpot S;
	S.Xcm = Xcm;
	S.Ycm = Ycm;
	const double H = Gen.GetHeight(Xcm, Ycm);
	const double Hx = Gen.GetHeight(Xcm + StepCm, Ycm) - Gen.GetHeight(Xcm - StepCm, Ycm);
	const double Hy = Gen.GetHeight(Xcm, Ycm + StepCm) - Gen.GetHeight(Xcm, Ycm - StepCm);
	S.HeightM = float(H / 100.0);
	const FVector N = FVector(-Hx, -Hy, 2.0 * StepCm).GetSafeNormal();
	S.Slope = float(1.0 - N.Z);
	const FVector2D Down(-Hx, -Hy);
	S.Seaward = Down.SizeSquared() > 1e-6 ? Down.GetSafeNormal() : FVector2D(1.0, 0.0);
	S.TempC = Gen.MeanTempC(Xcm, 0.0);
	return S;
}

void PlaceCell(const FProcWorldGenerator& Gen, const FSeaWorld& W, ELayer L, const FIntPoint& Cell, FCellPlants& Out)
{
	const FLayerDef& LD = Layer(L);
	const double Cs = LD.CellM * 100.0;
	const double X0 = Cell.X * Cs, Y0 = Cell.Y * Cs;

	// The kinds of this layer whose climate this is, the biggest first (the small ones fill in round them).
	const float TempC = Gen.MeanTempC(X0 + Cs * 0.5, 0.0);
	TArray<EKind> Kinds;
	for (const FKindDef& D : Defs())
	{
		if (D.Layer == L && ClimateFit(D.Kind, TempC) > 0.f)
		{
			Kinds.Add(D.Kind);
		}
	}
	if (Kinds.Num() == 0)
	{
		return;
	}
	Kinds.StableSort([](EKind A, EKind B) { return DefOf(A).RadiusM > DefOf(B).RadiusM; });

	// The ground on a coarse grid; most cells are all too deep or all dry land, which a few points tell.
	constexpr int32 N = 9;
	const double Step = Cs / (N - 1);
	double Hg[N][N];
	const double Margin = FMath::Max(3.0, LD.CellM * 0.15) * 100.0;
	{
		double Lo = 1e30, Hi = -1e30;
		for (int32 j = 0; j < N; j += 4)
		{
			for (int32 i = 0; i < N; i += 4)
			{
				Hg[i][j] = Gen.GetHeight(X0 + i * Step, Y0 + j * Step);
				Lo = FMath::Min(Lo, Hg[i][j]);
				Hi = FMath::Max(Hi, Hg[i][j]);
			}
		}
		if (Lo > LD.MaxHeightM * 100.0 + Margin || Hi < LD.MinHeightM * 100.0 - Margin)
		{
			return;
		}
	}
	for (int32 j = 0; j < N; ++j)
	{
		for (int32 i = 0; i < N; ++i)
		{
			if (i % 4 != 0 || j % 4 != 0)
			{
				Hg[i][j] = Gen.GetHeight(X0 + i * Step, Y0 + j * Step);
			}
		}
	}
	// A spot from the grid (bilinear height; the slope of the square it is in).
	auto GridSpot = [&](double X, double Y, FVector& OutNormal)
	{
		const double U = FMath::Clamp((X - X0) / Step, 0.0, N - 1.0001), V = FMath::Clamp((Y - Y0) / Step, 0.0, N - 1.0001);
		const int32 i = FMath::FloorToInt32(U), j = FMath::FloorToInt32(V);
		const double Fu = U - i, Fv = V - j;
		const double H00 = Hg[i][j], H10 = Hg[i + 1][j], H01 = Hg[i][j + 1], H11 = Hg[i + 1][j + 1];
		FSpot S;
		S.Xcm = X;
		S.Ycm = Y;
		S.HeightM = float(FMath::Lerp(FMath::Lerp(H00, H10, Fu), FMath::Lerp(H01, H11, Fu), Fv) / 100.0);
		const double Dx = (FMath::Lerp(H10 - H00, H11 - H01, Fv)) / Step;
		const double Dy = (FMath::Lerp(H01 - H00, H11 - H10, Fu)) / Step;
		OutNormal = FVector(-Dx, -Dy, 1.0).GetSafeNormal();
		S.Slope = float(1.0 - OutNormal.Z);
		const FVector2D Down(-Dx, -Dy);
		S.Seaward = Down.SizeSquared() > 1e-10 ? Down.GetSafeNormal() : FVector2D(1.0, 0.0);
		S.TempC = TempC;
		return S;
	};

	// The settlements here keep their shores clear (their piers, boats and beaches).
	TArray<FOceanSettlement> Towns;
	if (L != EL::Sargassum)
	{
		if (const FOceanSettlementMap* Map = Gen.GetSettlements())
		{
			const double Pad = 15000.0;
			Map->SitesTouching(FBox2D(FVector2D(X0 - Pad, Y0 - Pad), FVector2D(X0 + Cs + Pad, Y0 + Cs + Pad)), Towns);
		}
	}
	auto NearTown = [&](double X, double Y)
	{
		for (const FOceanSettlement& T : Towns)
		{
			if (FVector2D::Distance(FVector2D(T.Center), FVector2D(X, Y)) < T.RadiusCm * 1.05 + 1500.0)
			{
				return true;
			}
			if (T.bCoastal && FVector2D::Distance(T.Shore, FVector2D(X, Y)) < 9000.0)
			{
				return true;
			}
		}
		return false;
	};

	// Footprints, so the big corals, boulders and trees don't grow into one another (half-metre squares).
	const int32 Occ = FMath::Max(1, int32(LD.CellM * 2.f));
	TBitArray<> Taken(false, Occ * Occ);
	auto Free = [&](double X, double Y, double Rm)
	{
		const int32 Ci = int32((X - X0) / 50.0), Cj = int32((Y - Y0) / 50.0), R = FMath::CeilToInt32(Rm * 2.0);
		for (int32 j = FMath::Max(0, Cj - R); j <= FMath::Min(Occ - 1, Cj + R); ++j)
		{
			for (int32 i = FMath::Max(0, Ci - R); i <= FMath::Min(Occ - 1, Ci + R); ++i)
			{
				if (FMath::Square(i - Ci) + FMath::Square(j - Cj) <= R * R && Taken[j * Occ + i])
				{
					return false;
				}
			}
		}
		return true;
	};
	auto Take = [&](double X, double Y, double Rm)
	{
		const int32 Ci = int32((X - X0) / 50.0), Cj = int32((Y - Y0) / 50.0), R = FMath::CeilToInt32(Rm * 2.0);
		for (int32 j = FMath::Max(0, Cj - R); j <= FMath::Min(Occ - 1, Cj + R); ++j)
		{
			for (int32 i = FMath::Max(0, Ci - R); i <= FMath::Min(Occ - 1, Ci + R); ++i)
			{
				if (FMath::Square(i - Ci) + FMath::Square(j - Cj) <= R * R)
				{
					Taken[j * Occ + i] = true;
				}
			}
		}
	};

	const double AreaM2 = double(LD.CellM) * LD.CellM;
	for (const EKind K : Kinds)
	{
		const FKindDef& D = DefOf(K);
		TArray<TArray<FTransform>>& Bins = Out.Instances[int32(K)];
		Bins.SetNum(D.Variants);
		FProcRandom Rng(FProcNoise::Hash(uint32(Cell.X), uint32(Cell.Y), uint32(W.Seed), 0x5EA0u + uint32(K) * 977u));
		// Two of the variants in any one cell (stands of like plants), the giant kelp's by the depth.
		const int32 VarA = Rng.RangeInt(0, D.Variants - 1);
		const int32 VarB = (VarA + 1) % D.Variants;
		// Stratified candidates: one per small square, kept with the chance its density there asks for.
		const double Want = D.DensityPer100m2 * AreaM2 / 100.0;
		const int32 G = FMath::Max(1, FMath::CeilToInt32(FMath::Sqrt(Want)));
		const double Sub = Cs / G;
		const float Chance = float(Want / (G * G));
		for (int32 gj = 0; gj < G; ++gj)
		{
			for (int32 gi = 0; gi < G; ++gi)
			{
				const double X = X0 + (gi + Rng.Unit()) * Sub;
				const double Y = Y0 + (gj + Rng.Unit()) * Sub;
				const float Roll = Rng.Unit();
				const float ScaleRoll = Rng.Unit();
				const float YawRoll = Rng.Unit();
				const float VarRoll = Rng.Unit();
				const float TiltA = Rng.Unit(), TiltB = Rng.Unit();
				FVector GroundN;
				FSpot S = GridSpot(X, Y, GroundN);
				if (S.HeightM < LD.MinHeightM - 1.f || S.HeightM > LD.MaxHeightM + 1.f)
				{
					continue;
				}
				float F = Fit(W, K, S) * Chance;
				if (F <= 0.f || Roll >= F)
				{
					continue;
				}
				const float Scale = FMath::Lerp(D.ScaleMin, D.ScaleMax, FMath::Pow(ScaleRoll, 1.5f));
				const double Rm = D.RadiusM * Scale;
				// (Corals crowd one another on a reef.)
				if (Rm > 0.0 && !Free(X, Y, Rm * (L == EL::Reef ? 0.6 : 0.8)))
				{
					continue;
				}
				if (Towns.Num() > 0 && NearTown(X, Y))
				{
					continue;
				}
				// The ground itself, and the rule again there (the tide's bands are narrow).
				const double Ground = Gen.GetHeight(X, Y);
				S.HeightM = float(Ground / 100.0);
				if (K != EK::Sargassum && Fit(W, K, S) * Chance <= Roll * 0.85f)
				{
					continue;
				}
				if (Rm > 0.0)
				{
					Take(X, Y, Rm);
				}

				// Which way it stands and faces.
				double Yaw = YawRoll * 360.0;
				if (K == EK::Elkhorn)
				{
					// Elkhorn spreads its flat branches to meet the waves.
					Yaw = FMath::RadiansToDegrees(FMath::Atan2(S.Seaward.Y, S.Seaward.X)) + (YawRoll - 0.5) * 70.0;
				}
				else if (K == EK::Sargassum)
				{
					Yaw = FMath::RadiansToDegrees(FMath::Atan2(W.RowDir.Y, W.RowDir.X)) + (YawRoll - 0.5) * 50.0;
				}
				FVector UpDir = FMath::Lerp(FVector::UpVector, GroundN, double(D.AlignToSlope)).GetSafeNormal();
				const float TiltDeg = K == EK::Sargassum ? 0.f : (K == EK::Mangrove || K == EK::MangroveYoung ? 3.f : 7.f);
				UpDir = FRotator(TiltA * TiltDeg * 2.f - TiltDeg, 0.f, TiltB * TiltDeg * 2.f - TiltDeg).RotateVector(UpDir).GetSafeNormal();
				const FVector Fwd = FRotator(0.f, Yaw, 0.f).Vector();
				const FQuat Rot = FRotationMatrix::MakeFromZX(UpDir, Fwd).ToQuat();

				int32 Var = VarRoll < 0.5f ? VarA : VarB;
				FVector Scale3(Scale);
				double Z = Ground - D.SinkM * 100.0 * Scale;
				if (K == EK::GiantKelp)
				{
					// Tall enough to reach the surface (its canopy spreads there): the variant nearest the depth, stretched.
					const float Depth = FMath::Max(-S.HeightM, 1.f);
					Var = 0;
					for (int32 v = 0; v < D.Variants && v < UE_ARRAY_COUNT(KelpHeightsM); ++v)
					{
						if (KelpHeightsM[v] <= Depth * 1.05f)
						{
							Var = v;
						}
					}
					Scale3.Z = FMath::Clamp(Depth * 0.97f / KelpHeightsM[Var], 0.6f, 1.3f);
				}
				else if (K == EK::Sargassum)
				{
					Z = 6.0; // just over the still water: the material lifts it on the tide and the waves
				}
				Bins[Var].Add(FTransform(Rot, FVector(X, Y, Z), Scale3));
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------------------
// Tour stops
// ---------------------------------------------------------------------------------------------------------

namespace
{
/** The best spot (score over MinScore) within Radius of Center on a Step grid, nearest rings first. */
bool FindSpot(const FProcWorldGenerator& Gen, const FVector2D& Center, double RadiusCm, double StepCm, float MinScore,
	TFunctionRef<float(const FSpot&)> Score, FSpot& Out)
{
	const int32 Rings = int32(RadiusCm / StepCm);
	float Best = MinScore;
	bool bFound = false;
	for (int32 r = 0; r <= Rings; ++r)
	{
		for (int32 j = -r; j <= r; ++j)
		{
			for (int32 i = -r; i <= r; ++i)
			{
				if (FMath::Max(FMath::Abs(i), FMath::Abs(j)) != r)
				{
					continue;
				}
				const double X = Center.X + i * StepCm, Y = Center.Y + j * StepCm;
				// Cheaply first: only the sea near a coast (the far land's tiles are slow to work out).
				const float MapH = Gen.MapHeightM(X, Y);
				if (MapH > 8.f || MapH < -120.f)
				{
					continue;
				}
				const double H = Gen.GetHeight(X, Y);
				if (H > 400.0 || H < -4000.0)
				{
					continue;
				}
				const FSpot S = SpotAt(Gen, X, Y, 300.0);
				const float Sc = Score(S);
				if (Sc > Best)
				{
					Best = Sc;
					Out = S;
					bFound = true;
				}
			}
		}
		// Once something good turns up, the rest of this ring and one more are enough.
		if (bFound && Best > MinScore + 0.25f)
		{
			break;
		}
	}
	return bFound;
}

/** How well a kind grows round a spot (the mean of its fit at the spot and eight points SpreadCm round it). */
float Around(const FProcWorldGenerator& Gen, const FSeaWorld& W, EKind K, const FSpot& S, double SpreadCm)
{
	float Sum = Fit(W, K, S);
	for (int32 a = 0; a < 8; ++a)
	{
		const double A = a * PI / 4.0;
		FSpot Q = S;
		Q.Xcm = S.Xcm + FMath::Cos(A) * SpreadCm;
		Q.Ycm = S.Ycm + FMath::Sin(A) * SpreadCm;
		Q.HeightM = float(Gen.GetHeight(Q.Xcm, Q.Ycm) / 100.0);
		Sum += Fit(W, K, Q);
	}
	return Sum / 9.f;
}

/** The first low (or high) water from From on that comes in the middle of the day. */
double TideInDaylight(int32 Seed, double From, bool bHigh)
{
	double T = OceanMoon::NextTide(Seed, From, bHigh);
	for (int32 i = 0; i < 60; ++i)
	{
		const double H = FMath::Frac(T) * 24.0;
		if (H > 9.0 && H < 16.0)
		{
			break;
		}
		T = OceanMoon::NextTide(Seed, T + 0.01, bHigh);
	}
	return T;
}
} // namespace

TArray<FTourStop> TourStops(const FProcWorldGenerator& Gen, const FVector& Spawn)
{
	TArray<FTourStop> Stops;
	const int32 Seed = Gen.GetSettings().Seed;
	const FSeaWorld W(Seed);
	const double T0 = FPlatformTime::Seconds();
	auto Yaw = [](const FVector2D& Dir) { return float(FMath::RadiansToDegrees(FMath::Atan2(Dir.Y, Dir.X))); };
	auto LookAt = [](const FVector& From, const FVector& To) { return (To - From).Rotation(); };
	// Spring tides a few weeks in (the widest range), and a summer's day.
	const int32 Len = OceanMoon::CycleDays(Seed);
	const double FullDay = OceanMoon::CycleDayStart(Seed, 40.0, (Len + 1) / 2);
	const double LowDay = TideInDaylight(Seed, FullDay - 1.5, false);
	const double HighDay = TideInDaylight(Seed, LowDay, true);
	const double MidDay = FMath::FloorToDouble(FullDay) + 11.0 / 24.0;

	// Near the start where its climate suits, else further north or south along its meridian.
	auto Centres = [&](float LoC, float HiC)
	{
		TArray<FVector2D> Out;
		const float T = Gen.MeanTempC(Spawn.X, 0.0);
		if (T >= LoC && T <= HiC)
		{
			Out.Add(FVector2D(Spawn));
		}
		for (double Lat = 70.0; Lat >= -70.0; Lat -= 2.5)
		{
			const double X = Gen.GetXAtLatitudeCm(Lat);
			const float Tl = Gen.MeanTempC(X, 0.0);
			if (Tl >= LoC + 1.f && Tl <= HiC - 1.f && FMath::Abs(X - Spawn.X) < 2.5e8)
			{
				Out.Add(FVector2D(X, Spawn.Y));
			}
		}
		Out.Sort([&](const FVector2D& A, const FVector2D& B) { return FMath::Abs(A.X - Spawn.X) < FMath::Abs(B.X - Spawn.X); });
		if (Out.Num() > 3)
		{
			Out.SetNum(3);
		}
		return Out;
	};
	auto FindNear = [&](const TArray<FVector2D>& From, double RadiusCm, double StepCm, float MinScore, TFunctionRef<float(const FSpot&)> Score, FSpot& Out)
	{
		for (const FVector2D& C : From)
		{
			if (FindSpot(Gen, C, RadiusCm, StepCm, MinScore, Score, Out))
			{
				return true;
			}
		}
		return false;
	};

	// --- Cool and temperate seas, near the start ---
	const TArray<FVector2D> Cool = Centres(5.f, 17.f);
	FSpot S;
	if (FindNear(Cool, 1500000.0, 2500.0, 0.45f, [&](const FSpot& P)
		{
			const float D = -P.HeightM;
			return D > 2.5f && D < 5.f ? Around(Gen, W, EK::Eelgrass, P, 600.0) : 0.f;
		}, S))
	{
		const FVector2D Along(-S.Seaward.Y, S.Seaward.X);
		const FVector Cam(S.Xcm - Along.X * 600.0, S.Ycm - Along.Y * 600.0, S.HeightM * 100.0 + 110.0);
		Stops.Add({ TEXT("A0_SeagrassUnder"), Cam, FRotator(-8.f, Yaw(Along), 0.f), MidDay });
	}
	// (No shot of the meadow from above: the sea's surface doesn't show the bottom through it.)
	if (FindNear(Cool, 1500000.0, 2500.0, 0.4f, [&](const FSpot& P)
		{
			const float D = -P.HeightM;
			return D > 9.f && D < 16.f ? Around(Gen, W, EK::GiantKelp, P, 900.0) : 0.f;
		}, S))
	{
		const FVector2D Along(-S.Seaward.Y, S.Seaward.X);
		const FVector Cam(S.Xcm - Along.X * 1200.0, S.Ycm - Along.Y * 1200.0, S.HeightM * 100.0 * 0.6);
		Stops.Add({ TEXT("A2_KelpForest"), Cam, FRotator(12.f, Yaw(Along), 0.f), MidDay });
		const FVector Cam2(S.Xcm - S.Seaward.X * 1500.0, S.Ycm - S.Seaward.Y * 1500.0, S.HeightM * 100.0 + 250.0);
		Stops.Add({ TEXT("A2b_KelpHoldfasts"), Cam2, LookAt(Cam2, FVector(S.Xcm, S.Ycm, S.HeightM * 100.0 + 300.0)), MidDay });
	}
	if (FindNear(Cool, 1500000.0, 1500.0, 0.4f, [&](const FSpot& P)
		{
			return P.HeightM > -W.TideHalfM && P.HeightM < W.TideHalfM * 0.3f
				? FMath::Max(Around(Gen, W, EK::Wrack, P, 250.0), Around(Gen, W, EK::WrackRock, P, 400.0) * 1.2f) : 0.f;
		}, S))
	{
		// Standing a few steps up the shore, looking down at the weed (and the same spot when the tide is in).
		const FVector2D Along(-S.Seaward.Y, S.Seaward.X);
		const FVector2D Stand = FVector2D(S.Xcm, S.Ycm) - S.Seaward * 450.0 + Along * 150.0;
		const FVector Cam(Stand.X, Stand.Y, FMath::Max(Gen.GetHeight(Stand.X, Stand.Y), W.TideHalfM * 100.0) + 170.0);
		const FRotator Look = LookAt(Cam, FVector(S.Xcm + S.Seaward.X * 150.0, S.Ycm + S.Seaward.Y * 150.0, S.HeightM * 100.0));
		Stops.Add({ TEXT("A3_WrackLowTide"), Cam, Look, LowDay });
		Stops.Add({ TEXT("A3b_WrackHighTide"), Cam, Look, HighDay });
	}

	// --- The tropics: round the nearest treasure island ---
	FOceanTreasureSite Site;
	TArray<FVector2D> Warm;
	if (OceanTreasure::FindNearest(Gen, Spawn, Site))
	{
		Warm.Add(FVector2D(Site.Location));
	}
	Warm.Append(Centres(24.f, 40.f));
	if (FindNear(Warm, 800000.0, 2000.0, 0.35f, [&](const FSpot& P)
		{
			return P.HeightM > -W.TideHalfM && P.HeightM < W.TideHalfM ? Around(Gen, W, EK::Mangrove, P, 1200.0) : 0.f;
		}, S))
	{
		const FVector Cam(S.Xcm + S.Seaward.X * 7000.0, S.Ycm + S.Seaward.Y * 7000.0, 220.0);
		Stops.Add({ TEXT("A4_Mangroves"), Cam, LookAt(Cam, FVector(S.Xcm, S.Ycm, 250.0)), LowDay });
	}
	auto ReefScore = [&](const FSpot& P, float DMin, float DMax)
	{
		const float D = -P.HeightM;
		return D > DMin && D < DMax ? (Around(Gen, W, EK::BrainCoral, P, 800.0) + Around(Gen, W, EK::Staghorn, P, 800.0) + Around(Gen, W, EK::Elkhorn, P, 800.0)) : 0.f;
	};
	if (FindNear(Warm, 800000.0, 2000.0, 0.45f, [&](const FSpot& P) { return ReefScore(P, 6.f, 10.f); }, S))
	{
		// From under water on the fore reef, looking along it.
		const FVector2D Along(-S.Seaward.Y, S.Seaward.X);
		const FVector Cam(S.Xcm - Along.X * 900.0 + S.Seaward.X * 300.0, S.Ycm - Along.Y * 900.0 + S.Seaward.Y * 300.0, S.HeightM * 100.0 + 260.0);
		Stops.Add({ TEXT("A5_ReefUnder"), Cam, FRotator(-6.f, Yaw(Along) - 15.f, 0.f), MidDay });
		const FVector Cam2(S.Xcm + S.Seaward.X * 800.0, S.Ycm + S.Seaward.Y * 800.0, S.HeightM * 100.0 + 400.0);
		Stops.Add({ TEXT("A5b_ReefUpSlope"), Cam2, FRotator(4.f, Yaw(-S.Seaward), 0.f), MidDay });
	}
	if (FindNear(Warm, 800000.0, 2000.0, 0.45f, [&](const FSpot& P) { return ReefScore(P, 1.5f, 3.f); }, S))
	{
		// The reef crest just under the surface (elkhorn facing the waves), looking out to sea along the bottom.
		const FVector2D Along(-S.Seaward.Y, S.Seaward.X);
		const FVector Cam(S.Xcm - S.Seaward.X * 500.0 + Along.X * 200.0, S.Ycm - S.Seaward.Y * 500.0 + Along.Y * 200.0,
			FMath::Min(S.HeightM * 100.0 + 120.0, -70.0));
		Stops.Add({ TEXT("A6_ReefCrest"), Cam, FRotator(-10.f, Yaw(S.Seaward) - 10.f, 0.f), MidDay });
	}
	if (FindNear(Warm, 800000.0, 2000.0, 0.3f, [&](const FSpot& P)
		{
			const float D = -P.HeightM;
			return D > 8.f && D < 14.f ? Around(Gen, W, EK::SeaFan, P, 300.0) + Around(Gen, W, EK::SoftCoral, P, 300.0) : 0.f;
		}, S))
	{
		const FVector Cam(S.Xcm - S.Seaward.X * 350.0, S.Ycm - S.Seaward.Y * 350.0, S.HeightM * 100.0 + 140.0);
		Stops.Add({ TEXT("A7_SoftCorals"), Cam, LookAt(Cam, FVector(S.Xcm, S.Ycm, S.HeightM * 100.0 + 60.0)), MidDay });
	}
	if (Warm.Num() > 0)
	{
		// Sargassum out in the warm sea, from a boat's gunwale beside a windrow, looking along it: in the coastal sea, and
		// out over the deep.
		auto AddSargassum = [&](const TCHAR* Name, float MaxHeightM, double RingCm)
		{
			FSpot Best;
			float BestF = 0.2f;
			for (int32 r = 1; r < 60 && BestF < 0.6f; ++r)
			{
				for (int32 a = 0; a < 16; ++a)
				{
					const double A = a * PI / 8.0;
					const FVector2D P = Warm[0] + FVector2D(FMath::Cos(A), FMath::Sin(A)) * (r * RingCm);
					if (Gen.MapHeightM(P.X, P.Y) > MaxHeightM)
					{
						continue;
					}
					FSpot Q;
					Q.Xcm = P.X;
					Q.Ycm = P.Y;
					Q.HeightM = float(Gen.GetHeight(P.X, P.Y) / 100.0);
					Q.TempC = Gen.MeanTempC(P.X, 0.0);
					const float F = Q.HeightM < MaxHeightM ? Fit(W, EK::Sargassum, Q) : 0.f;
					if (F > BestF)
					{
						BestF = F;
						Best = Q;
					}
				}
			}
			if (BestF > 0.2f)
			{
				const FVector2D Across(-W.RowDir.Y, W.RowDir.X);
				const FVector Cam(Best.Xcm - W.RowDir.X * 1200.0 + Across.X * 400.0, Best.Ycm - W.RowDir.Y * 1200.0 + Across.Y * 400.0, 350.0);
				Stops.Add({ Name, Cam, LookAt(Cam, FVector(Best.Xcm, Best.Ycm, 0.0)), MidDay });
			}
		};
		AddSargassum(TEXT("A8_Sargassum"), -40.f, 20000.0);
		AddSargassum(TEXT("A8b_SargassumDeep"), -640.f, 1000000.0); // (the open ocean's floor: FProcWorldSettings::AbyssDepthM)
	}
	UE_LOG(LogOceanSeaPlants, Display, TEXT("Sea plant tour: %d stops found in %.1f s"), Stops.Num(), FPlatformTime::Seconds() - T0);
	for (const FTourStop& St : Stops)
	{
		UE_LOG(LogOceanSeaPlants, Display, TEXT("  %s at %s (%s), ground %.1f m"), *St.Name, *St.Location.ToString(), *Gen.FormatLatLong(St.Location.X, St.Location.Y),
			Gen.GetHeight(St.Location.X, St.Location.Y) / 100.0);
	}
	return Stops;
}

// ---------------------------------------------------------------------------------------------------------
// Statistics (the commandlet)
// ---------------------------------------------------------------------------------------------------------

void PrintStats(const FProcWorldGenerator& Gen)
{
	const FSeaWorld W(Gen.GetSettings().Seed);
	UE_LOG(LogOceanSeaPlants, Display, TEXT("Sea plants, seed %d: spring tides %.2f m (the plants' tide band +-%.2f m), sargassum rows run %.0f deg"),
		W.Seed, W.TideHalfM * 2.f, W.TideHalfM, FMath::RadiansToDegrees(FMath::Atan2(W.RowDir.Y, W.RowDir.X)));
	float SpawnYaw = 0.f;
	const FVector Spawn = Gen.FindSpawnPoint(SpawnYaw);
	const double Lats[] = { 60.0, 50.0, 42.0, 35.0, 28.0, 20.0, 12.0, 5.0 };
	for (const double Lat : Lats)
	{
		const double X = Gen.GetXAtLatitudeCm(Lat);
		const float T = Gen.MeanTempC(X, 0.0);
		// Coasts near here: points along the parallel where the ground crosses sea level.
		TArray<FVector2D> Coasts;
		double PrevH = Gen.MapHeightM(X, Spawn.Y);
		for (int32 i = 1; i < 4000 && Coasts.Num() < 6; ++i)
		{
			const double Y = Spawn.Y + i * 5000.0;
			const double Hm = Gen.MapHeightM(X, Y);
			if ((Hm > 0.0) != (PrevH > 0.0))
			{
				// Refine on the real ground.
				double A = Y - 5000.0, B = Y;
				const bool bLandAtB = Hm > 0.0;
				for (int32 k = 0; k < 12; ++k)
				{
					const double M = 0.5 * (A + B);
					if ((Gen.GetHeight(X, M) > 0.0) == bLandAtB) B = M; else A = M;
				}
				Coasts.Add(FVector2D(X, 0.5 * (A + B)));
				i += 40; // the next coast at least 2 km on
				PrevH = Gen.MapHeightM(X, Spawn.Y + i * 5000.0);
				continue;
			}
			PrevH = Hm;
		}
		int32 Counts[NumKinds] = {};
		int32 Cells = 0, NonEmpty = 0;
		double Seconds = 0.0;
		for (const FVector2D& C : Coasts)
		{
			for (int32 l = 0; l < NumLayers; ++l)
			{
				const ELayer L = ELayer(l);
				const double Cs = Layer(L).CellM * 100.0;
				const FIntPoint C0(FMath::FloorToInt32(C.X / Cs), FMath::FloorToInt32(C.Y / Cs));
				const int32 R = L == EL::Sargassum ? 6 : (Layer(L).CellM < 50.f ? 4 : 2);
				for (int32 j = -R; j <= R; ++j)
				{
					for (int32 i = -R; i <= R; ++i)
					{
						FCellPlants P;
						const double S0 = FPlatformTime::Seconds();
						PlaceCell(Gen, W, L, C0 + FIntPoint(i, j), P);
						Seconds += FPlatformTime::Seconds() - S0;
						++Cells;
						NonEmpty += P.Num() > 0 ? 1 : 0;
						for (int32 k = 0; k < NumKinds; ++k)
						{
							for (const TArray<FTransform>& V : P.Instances[k])
							{
								Counts[k] += V.Num();
							}
						}
					}
				}
			}
		}
		FString Line;
		for (int32 k = 0; k < NumKinds; ++k)
		{
			if (Counts[k] > 0)
			{
				Line += FString::Printf(TEXT(" %s %d"), DefOf(EKind(k)).Name, Counts[k]);
			}
		}
		UE_LOG(LogOceanSeaPlants, Display, TEXT("Lat %5.1f (%.1f C, %s): %d coasts, %d cells (%d with plants), %.2f ms a cell:%s"), Lat, T,
			FProcWorldGenerator::ClimateName(T), Coasts.Num(), Cells, NonEmpty, Cells > 0 ? Seconds * 1000.0 / Cells : 0.0, Line.IsEmpty() ? TEXT(" nothing") : *Line);
	}
	const TArray<FTourStop> Stops = TourStops(Gen, Spawn);
	UE_LOG(LogOceanSeaPlants, Display, TEXT("Tour stops: %d"), Stops.Num());
}
} // namespace OceanSeaPlants

// ---------------------------------------------------------------------------------------------------------
// The streamer
// ---------------------------------------------------------------------------------------------------------

using namespace OceanSeaPlants;

FOceanSeaPlants::FOceanSeaPlants(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen, TArray<TObjectPtr<UActorComponent>>& InKeep)
	: Owner(&InOwner)
	, Gen(InGen)
	, Keep(InKeep)
{
	World = MakeShared<FSeaWorld, ESPMode::ThreadSafe>(Gen.IsValid() ? Gen->GetSettings().Seed : 0);
	Meshes.SetNum(NumKinds);
	// (-NoSeaPlants: the level's old sea foliage rows instead, to compare the cost.)
	if (FParse::Param(FCommandLine::Get(), TEXT("NoSeaPlants")))
	{
		UE_LOG(LogOceanSeaPlants, Display, TEXT("Sea plants: off (-NoSeaPlants)"));
		return;
	}
	bHasMeshes = true;
	int32 Loaded = 0;
	for (int32 k = 0; k < NumKinds; ++k)
	{
		const FKindDef& D = Kind(EKind(k));
		Meshes[k].SetNumZeroed(D.Variants);
		for (int32 v = 0; v < D.Variants; ++v)
		{
			const FString Name = MeshName(EKind(k), v);
			Meshes[k][v] = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/OceanWorld/Meshes/%s.%s"), *Name, *Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (Meshes[k][v])
			{
				Hold.Emplace(Meshes[k][v]);
				++Loaded;
			}
		}
		// A kind with a missing variant uses another one.
		for (int32 v = 0; v < D.Variants; ++v)
		{
			if (!Meshes[k][v])
			{
				for (UStaticMesh* M : Meshes[k])
				{
					if (M)
					{
						Meshes[k][v] = M;
						break;
					}
				}
			}
		}
		if (!Meshes[k].IsValidIndex(0) || !Meshes[k][0])
		{
			bHasMeshes = false;
		}
		// The swaying ones get their own copies of their materials, to be given the sea's shore map.
		if (D.bMoves)
		{
			for (UStaticMesh* M : Meshes[k])
			{
				if (!M)
				{
					continue;
				}
				for (const FStaticMaterial& SM : M->GetStaticMaterials())
				{
					if (SM.MaterialInterface && !Moving.Contains(SM.MaterialInterface))
					{
						UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(SM.MaterialInterface, &InOwner);
						Hold.Emplace(MID);
						Moving.Add(SM.MaterialInterface, MID);
					}
				}
			}
		}
	}
	UE_LOG(LogOceanSeaPlants, Display, TEXT("Sea plants: %d models loaded%s"), Loaded, bHasMeshes ? TEXT("") : TEXT(" (some kinds are missing: run -run=OceanWorld -SeaPlants; none drawn)"));
}

int32 FOceanSeaPlants::NumComponents() const
{
	int32 N = 0;
	for (const auto& S : Shown)
	{
		N += S.Value.Comps.Num();
	}
	return N;
}

bool FOceanSeaPlants::IsSettled() const
{
	return !bHasMeshes || (Pending.Num() == 0 && Queue.Num() == 0 && LastView.X < 1e29);
}

UInstancedStaticMeshComponent* FOceanSeaPlants::Acquire(int32 K, int32 Variant)
{
	TArray<UInstancedStaticMeshComponent*>& P = Pool.FindOrAdd((uint32(K) << 8) | uint32(Variant));
	while (P.Num() > 0)
	{
		UInstancedStaticMeshComponent* C = P.Pop(EAllowShrinking::No);
		if (IsValid(C))
		{
			C->SetVisibility(true);
			return C;
		}
	}
	AActor* A = Owner.Get();
	if (!A)
	{
		return nullptr;
	}
	const FKindDef& D = Kind(EKind(K));
	const FLayerDef& L = Layer(D.Layer);
	UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(A, NAME_None, RF_Transient);
	C->SetStaticMesh(Meshes[K][Variant]);
	C->SetMobility(EComponentMobility::Movable);
	C->SetUsingAbsoluteLocation(true);
	C->SetUsingAbsoluteRotation(true);
	C->SetUsingAbsoluteScale(true);
	C->SetCanEverAffectNavigation(false);
	C->SetCastShadow(D.bShadow);
	C->bAffectDistanceFieldLighting = false;
	if (D.bCollision)
	{
		C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		C->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	}
	else
	{
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	const float Reach = L.ReachM * 100.f * float(LastScale);
	C->SetCullDistances(int32(Reach * 0.85f), int32(Reach * 1.05f));
	if (D.bMoves)
	{
		C->SetWorldPositionOffsetDisableDistance(int32(D.MotionM * 100.f));
		// The shadows of swaying kelp and mangroves keep still (redrawing them every frame costs more than it shows).
		C->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
		const TArray<FStaticMaterial>& Mats = Meshes[K][Variant]->GetStaticMaterials();
		for (int32 s = 0; s < Mats.Num(); ++s)
		{
			if (UMaterialInstanceDynamic* const* MID = Moving.Find(Mats[s].MaterialInterface))
			{
				C->SetMaterial(s, *MID);
			}
		}
	}
	else
	{
		C->SetEvaluateWorldPositionOffset(false);
	}
	C->SetupAttachment(A->GetRootComponent());
	C->RegisterComponent();
	Keep.Add(C);
	return C;
}

void FOceanSeaPlants::Free(FShown& S)
{
	for (UInstancedStaticMeshComponent* C : S.Comps)
	{
		if (IsValid(C))
		{
			const UStaticMesh* M = C->GetStaticMesh();
			int32 K = INDEX_NONE, V = INDEX_NONE;
			for (int32 k = 0; k < Meshes.Num() && K == INDEX_NONE; ++k)
			{
				const int32 Found = Meshes[k].IndexOfByKey(M);
				if (Found != INDEX_NONE)
				{
					K = k;
					V = Found;
				}
			}
			C->ClearInstances();
			C->SetVisibility(false);
			if (K != INDEX_NONE)
			{
				Pool.FindOrAdd((uint32(K) << 8) | uint32(V)).Add(C);
			}
		}
	}
	Instances -= S.Count;
	S.Comps.Reset();
	S.Count = 0;
}

void FOceanSeaPlants::Apply(const FKey& Key, const FCellPlants& Plants)
{
	FShown& S = Shown.FindOrAdd(Key);
	Free(S);
	const double Cs = Layer(ELayer(Key.Layer)).CellM * 100.0;
	const FVector Center((Key.Cell.X + 0.5) * Cs, (Key.Cell.Y + 0.5) * Cs, 0.0);
	for (int32 k = 0; k < NumKinds; ++k)
	{
		for (int32 v = 0; v < Plants.Instances[k].Num(); ++v)
		{
			const TArray<FTransform>& T = Plants.Instances[k][v];
			if (T.Num() == 0 || !Meshes[k].IsValidIndex(v) || !Meshes[k][v])
			{
				continue;
			}
			// (A kind's missing variant is drawn with another one: the same mesh may come up twice.)
			UInstancedStaticMeshComponent* C = nullptr;
			for (UInstancedStaticMeshComponent* Have : S.Comps)
			{
				if (Have->GetStaticMesh() == Meshes[k][v])
				{
					C = Have;
				}
			}
			if (!C)
			{
				C = Acquire(k, v);
				if (!C)
				{
					continue;
				}
				C->SetWorldLocation(Center);
				S.Comps.Add(C);
			}
			C->AddInstances(T, false, true, false);
			S.Count += T.Num();
		}
	}
	Instances += S.Count;
}

void FOceanSeaPlants::Update(const FVector& View, const UOceanWeather* Weather, double DistanceScale)
{
	if (!bHasMeshes || !Gen.IsValid() || !Owner.IsValid())
	{
		return;
	}
	// The sea's map of the shore (its waves are smaller near it): the plants sway and the sargassum rides with them.
	if (Weather)
	{
		UTexture* Tex = Weather->GetShoreTexture();
		if (Tex && Tex != ShoreTexSet.Get())
		{
			for (const auto& M : Moving)
			{
				if (M.Value)
				{
					M.Value->SetTextureParameterValue(TEXT("ShoreTex"), Tex);
				}
			}
			ShoreTexSet = Tex;
		}
	}

	// Finished cells go on screen while this frame has time for them.
	const double Start = FPlatformTime::Seconds();
	int32 Applied = 0;
	for (auto It = Pending.CreateIterator(); It; ++It)
	{
		if (!It->Value.IsCompleted())
		{
			continue;
		}
		const FKey Key = It->Key;
		TSharedPtr<FCellPlants> P = It->Value.GetResult();
		It.RemoveCurrent();
		if (P.IsValid() && Shown.Contains(Key))
		{
			Apply(Key, *P);
		}
		if (++Applied >= 8 || FPlatformTime::Seconds() - Start > 0.002)
		{
			break;
		}
	}

	// Which cells are wanted (looked at again once the view has moved on a little).
	if (FVector::DistSquared(View, LastView) > FMath::Square(1000.0) || DistanceScale != LastScale)
	{
		LastView = View;
		LastScale = DistanceScale;
		const double Ground = Gen->GetHeight(View.X, View.Y);
		const double Above = FMath::Max(0.0, View.Z - FMath::Max(Ground, -100000.0));
		TSet<FKey> Want, Kept;
		for (int32 l = 0; l < NumLayers; ++l)
		{
			const FLayerDef& L = Layer(ELayer(l));
			const double R = L.ReachM * 100.0 * DistanceScale;
			const double Cs = L.CellM * 100.0;
			// (Sargassum floats: how far off it is counts from the surface, however deep the sea is there.)
			const double Off = ELayer(l) == ELayer::Sargassum ? FMath::Abs(View.Z) : Above;
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				// Wanted within the reach; kept up (once shown) a little further.
				const double Rr = Pass == 0 ? R : R * 1.15 + Cs * 0.5;
				if (Off >= Rr)
				{
					continue;
				}
				const double Hz = FMath::Sqrt(Rr * Rr - Off * Off);
				TSet<FKey>& Set = Pass == 0 ? Want : Kept;
				const int32 X0 = FMath::FloorToInt32((View.X - Hz) / Cs), X1 = FMath::FloorToInt32((View.X + Hz) / Cs);
				const int32 Y0 = FMath::FloorToInt32((View.Y - Hz) / Cs), Y1 = FMath::FloorToInt32((View.Y + Hz) / Cs);
				for (int32 Y = Y0; Y <= Y1; ++Y)
				{
					for (int32 X = X0; X <= X1; ++X)
					{
						const double Dx = FMath::Max3(X * Cs - View.X, 0.0, View.X - (X + 1) * Cs);
						const double Dy = FMath::Max3(Y * Cs - View.Y, 0.0, View.Y - (Y + 1) * Cs);
						if (Dx * Dx + Dy * Dy <= Hz * Hz)
						{
							Set.Add(FKey{ uint8(l), FIntPoint(X, Y) });
						}
					}
				}
			}
		}
		for (auto It = Shown.CreateIterator(); It; ++It)
		{
			if (!Kept.Contains(It->Key))
			{
				Free(It->Value);
				Pending.Remove(It->Key);
				It.RemoveCurrent();
			}
		}
		Queue.Reset();
		for (const FKey& K : Want)
		{
			if (!Shown.Contains(K))
			{
				Queue.Add(K);
			}
		}
		auto Dist = [&](const FKey& K)
		{
			const double Cs = Layer(ELayer(K.Layer)).CellM * 100.0;
			return FVector2D::Distance(FVector2D((K.Cell.X + 0.5) * Cs, (K.Cell.Y + 0.5) * Cs), FVector2D(View));
		};
		Queue.Sort([&](const FKey& A, const FKey& B) { return Dist(A) > Dist(B); });
	}
	// Start a few builds at a time (they share the workers with the terrain and the land's plants).
	while (Queue.Num() > 0 && Pending.Num() < 6)
	{
		const FKey Key = Queue.Pop(EAllowShrinking::No);
		Shown.FindOrAdd(Key);
		TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> G = Gen;
		TSharedPtr<FSeaWorld, ESPMode::ThreadSafe> Wd = World;
		Pending.Add(Key, UE::Tasks::Launch(UE_SOURCE_LOCATION, [G, Wd, Key]()
		{
			TSharedPtr<FCellPlants> P = MakeShared<FCellPlants>();
			PlaceCell(*G, *Wd, ELayer(Key.Layer), Key.Cell, *P);
			return P;
		}, UE::Tasks::ETaskPriority::BackgroundNormal));
	}
}

void FOceanSeaPlants::Release()
{
	for (UActorComponent* C : Keep)
	{
		if (IsValid(C))
		{
			C->DestroyComponent();
		}
	}
	Keep.Reset();
	Shown.Reset();
	Pending.Reset();
	Queue.Reset();
	Pool.Reset();
	Instances = 0;
	Moving.Reset();
	Hold.Reset();
	bHasMeshes = false;
}
