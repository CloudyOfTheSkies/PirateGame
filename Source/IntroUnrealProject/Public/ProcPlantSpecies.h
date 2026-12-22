#pragma once

#include "CoreMinimal.h"

class FProcWorldGenerator;
struct FProcWorldSample;

/**
 * The plants of the world as data: every kind of tree, bush, fern and small plant, with where it grows (its climate,
 * how wet the ground must be, how much shade it stands), how it grows (its real height, how fast it gets there, how
 * long it lives, when it first bears fruit or cones, how thick its stands are) and what it looks like. Real values,
 * turned into the game's units where they are used: a game year is about 100 days (OceanCalendar), a day two hours.
 *
 * Models: SM_OW_Tree_<Key>_00.._03 for trees (00 and 01 grown in the woods, 02 in the open, 03 young) and
 * SM_OW_Plant_<Key>_00.. for the undergrowth (see ProcPlants::SpeciesModel). Foliage rows carry the key (FProcFoliageType::
 * Species).
 */

/** How a plant grows: which builder its models come from. */
enum class EPlantForm : uint8
{
	// Trees
	Broadleaf,   // a broad-leaved tree
	Weeping,     // a broad-leaved tree with curtains of hanging leaves (willows)
	Pine,        // needles in tufts at the ends of the shoots (pines, larches' kin, yews)
	Spire,       // a cone of whorled branches (spruces, firs, hemlocks, larches)
	FlatConifer, // wide flat storeys (cedars)
	Palm,        // a palm (feather fronds)
	FanPalm,     // a palm with fan leaves (palmettos)
	TreeFern,    // a trunk and a crown of fern fronds
	Banana,      // a giant herb: a false stem of leaf sheaths and huge leaves (bananas and plantains, papayas)
	Bamboo,      // a clump of tall jointed canes
	Dead,        // a dead tree
	// Bushes
	Shrub,       // a rounded bush of many stems
	TallShrub,   // a big bush of a few tall stems (hazel, elder)
	Cane,        // arching canes (brambles, raspberries, roses)
	Dwarf,       // a low mat of twiggy stems (bilberry, heather)
	NeedleShrub, // a spreading juniper
	// Small plants
	Fern,        // a rosette of fronds
	Herb,        // a leafy, flowering herb (bluebells, foxgloves, garlic, nettles)
	Grassy,      // reeds, rushes, sedges, cotton grass
	BigLeaf,     // a tropical herb of big paddle leaves (heliconia, ginger, aroids)
	Rosette,     // a rosette of stiff sword leaves (agave, aloe, bromeliad)
	Moss,        // cushions of moss
	Ivy,         // a carpet of ivy
	WaterLily,   // pads and flowers floating on still fresh water
	Litter,      // fallen leaves lying on the ground
	Count
};

/** What happens to the leaves through the year. */
enum class EPlantHabit : uint8
{
	Deciduous,        // broad leaves that fall in autumn
	Evergreen,        // broad leaves all year
	Needles,          // evergreen needles or scales
	DeciduousNeedles, // needles that turn and fall (larches, the bald cypress)
};

/** Where in the woods it stands. */
enum class EPlantLayer : uint8
{
	Canopy,      // a tree of the canopy (its young also come up in the understorey)
	Understorey, // a small tree under the canopy, or at the woods' edge
	Shrub,       // a bush
	Ground,      // ferns, flowers, mosses, fallen leaves
};

/** The look of a tree's crown. */
enum class EPlantCrown : uint8
{
	Round, Oval, Broad, Columnar, Conical, Umbrella, Vase, Irregular,
};

/** Bark, as the bark materials have it (MI_OW_Bark, MI_OW_Bark_<kind>). */
enum class EPlantBark : uint8
{
	Furrowed, Smooth, Plated, Scaly, Fibrous, Birch, Palm, Count
};

/** Leaf outlines (the plant builders' own). */
enum class EPlantLeaf : uint8
{
	Oval, Obovate, Lobed, Palmate, Serrated, Lanceolate, Deltoid, Round, Pinnate, Spiny, Needle, Scale, Strap, Count
};

/** Fruit, nuts and berries: how they hang and how they look. */
enum class EPlantFruit : uint8
{
	None,
	Round,    // apples, oranges, plums, figs
	Pear,     // pears, quinces, avocados, mangoes
	Long,     // bananas, lemons, carob and tamarind pods
	Cluster,  // berries and grapes in bunches
	Nut,      // nuts and acorns
	Burr,     // spiny husks (sweet chestnuts, horse chestnuts)
	Pod,      // cacao pods and jackfruit on the trunk
	Big,      // breadfruit, calabashes
	Cone,     // cones
};

/** The flora of the world's great regions: which of them a species belongs to. */
namespace EPlantRealm
{
	constexpr uint8 West = 1;    // Europe, North Africa and the Near East
	constexpr uint8 America = 2; // the Americas
	constexpr uint8 Asia = 4;    // Asia
	constexpr uint8 Africa = 8;  // Africa south of the Sahara
	constexpr uint8 Oceania = 16;// Australia, New Zealand, the Pacific islands
	constexpr uint8 All = 31;
	constexpr int32 Count = 5;
}

/** The great kinds of woodland and country, by climate (the forest layer of the big chart). */
enum class EPlantZone : uint8
{
	IceAndRock, Tundra, Boreal, ColdMixed, Temperate, TemperateRain, Mediterranean, Subtropical, Savanna, TropicalRain, Desert, Alpine, Count
};

struct INTROUNREALPROJECT_API FPlantSpecies
{
	FString Key;  // model and row name: no spaces
	FString Name; // "English oak"
	EPlantForm Form = EPlantForm::Broadleaf;
	EPlantHabit Habit = EPlantHabit::Deciduous;
	EPlantLayer Layer = EPlantLayer::Canopy;
	uint8 Realms = EPlantRealm::All;
	int8 Hemi = 0;              // 0 both, 1 north only, -1 south only

	// Climate
	float MinTempC = 0.f, MaxTempC = 30.f; // mean yearly temperature at the ground (FProcWorldGenerator::MeanTempC)
	float MinWet = 0.f, MaxWet = 1.f;      // how wet the climate is: 0 desert .. 1 rainforest (1 - FProcWorldSample::Dryness)
	float Soil = 0.5f;                     // the ground it likes: 0 dry and sandy, 0.5 any, 1 waterlogged
	float Shade = 0.5f;                    // 0 needs full light (a pioneer) .. 1 grows up in deep shade
	float Abundance = 1.f;                 // how common it is where it grows (a weight among the others)
	bool bCoast = false;                   // only near the sea (palms, mangroves, sea grapes)

	// Growth (real units)
	float HeightM = 20.f;     // its height when grown (forest grown)
	float HalfYears = 30.f;   // years to half that height
	float LifeYears = 200.f;  // how long it lives
	float FruitYears = 20.f;  // its first fruit, nuts, berries or cones
	float StemsPerHa = 300.f; // stems a hectare in a grown stand of its own

	// Trees' look
	EPlantCrown Crown = EPlantCrown::Round;
	float CrownWidth = 0.6f;  // its crown's width over its height, open grown
	float CrownBase = 0.35f;  // where its crown starts (share of its height), forest grown
	float TrunkRatio = 0.025f;// trunk thickness over height
	EPlantBark Bark = EPlantBark::Furrowed;
	FLinearColor BarkColor = FLinearColor(0.10f, 0.08f, 0.06f);
	float Buttress = 0.f;     // 0..1: buttress roots (rainforest giants), prop roots (mangroves, banyans)

	// Leaves, flowers and fruit
	EPlantLeaf Leaf = EPlantLeaf::Oval;
	float LeafCm = 10.f;
	FLinearColor LeafColor = FLinearColor(0.06f, 0.12f, 0.03f);
	EPlantFruit Fruit = EPlantFruit::None;
	FLinearColor FruitColor = FLinearColor(0.5f, 0.05f, 0.03f);
	float FruitCm = 4.f;
	FLinearColor FlowerColor = FLinearColor::Black; // black: no flowers worth showing
	int32 Bloom = 0;          // small plants: 0 always as they are, 1 spring flowers, 2 summer flowers, 3 die back in winter
	float SizeCm = 50.f;      // bushes and small plants: their height
	float Per100m2 = 0.f;     // small plants: how many to 100 m2 where they grow
	float PatchM = 0.f;       // small plants: patches this big (0 even)
	float PatchCover = 0.5f;
	bool bHidden = false;     // not listed (dead trees)

	bool IsTree() const { return Form <= EPlantForm::Dead; }
	bool IsBush() const { return Form >= EPlantForm::Shrub && Form <= EPlantForm::NeedleShrub; }
	bool IsConifer() const { return Habit == EPlantHabit::Needles || Habit == EPlantHabit::DeciduousNeedles; }
	bool LosesLeaves() const { return Habit == EPlantHabit::Deciduous || Habit == EPlantHabit::DeciduousNeedles; }
	bool HasFruit() const { return Fruit != EPlantFruit::None && Fruit != EPlantFruit::Cone; }

	// (Setters, for the table.)
	FPlantSpecies& F(EPlantForm V, EPlantHabit Hb) { Form = V; Habit = Hb; return *this; }
	FPlantSpecies& Lay(EPlantLayer V) { Layer = V; return *this; }
	FPlantSpecies& In(int32 InRealms, int32 InHemi = 0) { Realms = uint8(InRealms); Hemi = int8(InHemi); return *this; }
	FPlantSpecies& Clim(float Tmin, float Tmax, float Wmin, float Wmax, float InSoil = 0.5f, float InShade = 0.5f)
	{
		MinTempC = Tmin; MaxTempC = Tmax; MinWet = Wmin; MaxWet = Wmax; Soil = InSoil; Shade = InShade; return *this;
	}
	FPlantSpecies& Grow(float Hm, float Half, float Life, float FirstFruit, float Stems)
	{
		HeightM = Hm; HalfYears = Half; LifeYears = Life; FruitYears = FirstFruit; StemsPerHa = Stems; return *this;
	}
	FPlantSpecies& Shape(EPlantCrown V, float Width, float Base, float Trunk) { Crown = V; CrownWidth = Width; CrownBase = Base; TrunkRatio = Trunk; return *this; }
	FPlantSpecies& B(EPlantBark V, const FLinearColor& Col) { Bark = V; BarkColor = Col; return *this; }
	FPlantSpecies& L(EPlantLeaf V, float Cm, const FLinearColor& Col) { Leaf = V; LeafCm = Cm; LeafColor = Col; return *this; }
	FPlantSpecies& Fr(EPlantFruit V, const FLinearColor& Col, float Cm) { Fruit = V; FruitColor = Col; FruitCm = Cm; return *this; }
	FPlantSpecies& Fl(const FLinearColor& Col) { FlowerColor = Col; return *this; }
	FPlantSpecies& Ab(float V) { Abundance = V; return *this; }
	FPlantSpecies& But(float V) { Buttress = V; return *this; }
	FPlantSpecies& Coast() { bCoast = true; return *this; }
	FPlantSpecies& Small(float Cm, float Per, int32 InBloom, float Patch = 0.f, float Cover = 0.5f)
	{
		SizeCm = Cm; Per100m2 = Per; Bloom = InBloom; PatchM = Patch; PatchCover = Cover; return *this;
	}
};

/** The climate of a place, as the plants feel it. */
struct INTROUNREALPROJECT_API FPlantClimate
{
	float TempC = 10.f;  // mean yearly temperature at the ground
	float Wet = 0.6f;    // 0 desert .. 1 rainforest
	float Soil = 0.5f;   // 0 dry .. 1 waterlogged
	float Realm[EPlantRealm::Count] = { 1.f, 0.f, 0.f, 0.f, 0.f }; // how much each region's flora grows here (sums to 1)
	bool bSouth = false;
	bool bCoast = false; // by the sea (low ground near the shore)
	float HeightM = 0.f;
};

namespace ProcPlantSpecies
{
	INTROUNREALPROJECT_API const TArray<FPlantSpecies>& All();
	INTROUNREALPROJECT_API const FPlantSpecies* Find(const FString& Key);
	INTROUNREALPROJECT_API int32 IndexOf(const FString& Key);

	/** How tall it is (m) at an age (years): it reaches half its height at HalfYears, nine tenths by about three times that. */
	INTROUNREALPROJECT_API float HeightAt(const FPlantSpecies& S, float AgeYears);
	/** The age (years) at which it reaches a height (m). */
	INTROUNREALPROJECT_API float AgeAtHeight(const FPlantSpecies& S, float HeightM);

	/** The climate at a place (from a full sample, so it costs one). */
	INTROUNREALPROJECT_API FPlantClimate ClimateAt(const FProcWorldGenerator& Gen, const FProcWorldSample& Smp);
	/** The same from the temperature and wetness alone, for charts of whole oceans (no soil, no coast). */
	INTROUNREALPROJECT_API FPlantClimate RoughClimateAt(const FProcWorldGenerator& Gen, double Xcm, double Ycm, float HeightM, float Dryness);
	/** Which regions' floras grow at a place (weights summing to 1). */
	INTROUNREALPROJECT_API void RealmsAt(const FProcWorldGenerator& Gen, double Xcm, double Ycm, float Out[EPlantRealm::Count]);
	/** 0..1: how well a species grows in a climate (its temperature, wetness, soil and region, with soft edges). */
	INTROUNREALPROJECT_API float Fit(const FPlantSpecies& S, const FPlantClimate& C);

	/** The kind of country a climate makes. */
	INTROUNREALPROJECT_API EPlantZone ZoneOf(const FPlantClimate& C);
	INTROUNREALPROJECT_API const TCHAR* ZoneName(EPlantZone Z);
	INTROUNREALPROJECT_API FColor ZoneColor(EPlantZone Z);
	/** Yearly rain (mm) for a wetness, for the chart's notes. */
	INTROUNREALPROJECT_API int32 RainMm(float Wet, float TempC);

	/** The species that grow at a place, best suited first (of a layer, or all), with how well (0..1). */
	INTROUNREALPROJECT_API void SpeciesAt(const FPlantClimate& C, TArray<TPair<int32, float>>& Out, float MinFit = 0.25f);

	/** For the foliage rows: the material slots' instances (bark, then leaves or fronds) a species' models use. */
	INTROUNREALPROJECT_API FString BarkMaterial(const FPlantSpecies& S);
	INTROUNREALPROJECT_API FString LeafMaterial(const FPlantSpecies& S);
	/** How many models a species has (trees four: two forest grown, one open grown, one young). */
	INTROUNREALPROJECT_API int32 NumModels(const FPlantSpecies& S);
	INTROUNREALPROJECT_API FString ModelName(const FPlantSpecies& S, int32 Variant);
	/** The model height (cm) a variant is built at (for scaling it to a tree's age). */
	INTROUNREALPROJECT_API float ModelHeightCm(const FPlantSpecies& S, int32 Variant);
	/** Young trees use the young model until they are this tall (m). */
	constexpr float YoungModelMaxM = 7.5f;
	constexpr float YoungModelM = 6.f;
}
