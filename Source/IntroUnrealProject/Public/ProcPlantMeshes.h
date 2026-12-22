#pragma once

#include "CoreMinimal.h"
#include "ProcWorldNoise.h"

/** One material slot's worth of triangles. Vertex alpha carries how much the vertex sways in wind/currents. */
struct INTROUNREALPROJECT_API FProcModelSection
{
	TArray<FVector3f> Positions;
	TArray<FVector3f> Normals;
	TArray<FVector2f> UVs;
	TArray<FColor> Colors;
	TArray<int32> Indices;

	int32 AddVertex(const FVector& P, const FVector& N, const FVector2D& UV, const FColor& C)
	{
		Positions.Add(FVector3f(P));
		Normals.Add(FVector3f(N.GetSafeNormal()));
		UVs.Add(FVector2f(UV));
		Colors.Add(C);
		return Positions.Num() - 1;
	}
	/** Adds a triangle whose front face looks along Dir. */
	void AddTriFacing(int32 A, int32 B, int32 C, const FVector& Dir);

	/**
	 * What the seasons need to know of each part (empty if nothing was tagged; MakeMesh writes them as UV channels 1 and 2):
	 * UV1 = the part's pivot (x, y), UV2 = (its z, tag + a random 0..1 of its own). Tags: 0 none, 1 a leaf (grows in
	 * spring and falls in autumn about its stalk), 2 a blossom, 3 a fruit.
	 */
	TArray<FVector2f> UV1;
	TArray<FVector2f> UV2;
	/** Tags every separate piece among the vertices from First on (each leaf is one) with Tag, each about its first vertex. */
	void TagParts(int32 First, int32 Tag, uint32 Seed);
	/** Tags the vertices First..Num-1 as one part about Pivot. */
	void TagRange(int32 First, const FVector& Pivot, int32 Tag, float Random);
};

/** A named spot on a model (MakeMesh makes it a static mesh socket). */
struct INTROUNREALPROJECT_API FProcModelSocket
{
	FName Name;
	FVector Location = FVector::ZeroVector;
	FRotator Rotation = FRotator::ZeroRotator;
	FVector Scale = FVector::OneVector;
};

/** A generated mesh: sections (one per material slot) and simple collision shapes. Units: centimetres. */
struct INTROUNREALPROJECT_API FProcModel
{
	struct FCapsule { FVector Center; FRotator Rotation; float Radius; float Length; };

	/**
	 * Trees of the species with a foot of their own (OceanNearTrunks): "BoleCut" is where the trunk is cut (its centre, the
	 * trunk's direction there as the rotation, its radius as Scale.X); below it the trunk and the roots are tagged 4 in UV2
	 * (about the cut's centre), so the material can fold them away where a one-off trunk stands in for them.
	 * "BoleColour" carries the bark's linear colour (x100) in its location.
	 */
	TArray<FProcModelSocket> Sockets;

	TArray<FProcModelSection> Sections;
	TArray<FCapsule> Capsules;
	TArray<FBox> Boxes;
	/** Point clouds the physics cooker wraps in convex hulls. */
	TArray<TArray<FVector>> ConvexHulls;

	FProcModelSection& Section(int32 Index)
	{
		if (Sections.Num() <= Index)
		{
			Sections.SetNum(Index + 1);
		}
		return Sections[Index];
	}
	int32 NumTriangles() const
	{
		int32 N = 0;
		for (const FProcModelSection& S : Sections) N += S.Indices.Num() / 3;
		return N;
	}
};

/** Tree species (each makes endless variants from its seed). */
enum class EProcTreeSpecies : uint8
{
	Oak,         // thick gnarled trunk, wide spreading crown
	Maple,       // round crown
	Birch,       // slender white trunk, small light leaves, narrow crown
	Beech,       // tall smooth grey trunk, high dense crown
	Willow,      // weeping curtains of leaves
	Poplar,      // tall narrow column
	Cypress,     // dark green flame
	Acacia,      // flat umbrella crown
	Pine,        // tall bare trunk, puffy needle clumps up top
	Spruce,      // dense dark cone of drooping branches
	SnowySpruce, // spruce with snow on its branches
	CoconutPalm,
	DatePalm,
	DeadTree,    // bare grey branches
	Sapling,     // young broadleaf
	Fir,         // a straight, blue-green cone of branches held out flat
	Cedar,       // a thick trunk and wide flat storeys of needles
	Apple,       // short and wide, gnarled: white-pink blossom in late spring, apples in summer and autumn
	Cherry,      // taller, red-brown bark: pink blossom, then cherries
	Olive,       // short, a thick twisted grey trunk, narrow silvery leaves all year: tiny cream blossom, then olives
	Kapok,       // a rainforest giant over the canopy: buttress roots, a tall bare trunk, a broad flat umbrella crown
	Mahogany,    // a rainforest canopy tree: buttress roots, a tall straight trunk, a dense rounded crown of glossy leaves
	Count
};

enum class EProcStoneType : uint8
{
	Granite,        // rounded speckled boulder
	Slate,          // stacked dark flat slabs
	Sandstone,      // red and cream banded, ledged
	Basalt,         // a cluster of dark hexagonal columns
	MossyLimestone, // pale blocky stone with moss on top
	Count
};

enum class EProcCactusType : uint8
{
	Saguaro,     // tall column with arms
	Barrel,      // squat ribbed ball with flowers
	PricklyPear, // chains of flat pads with fruit
	OrganPipe,   // a clump of columns
	Count
};

/** Weeds that grow among the meadow grass. */
enum class EProcWeedType : uint8
{
	Dandelion, // a flat rosette of jagged leaves, yellow flowers and white seed clocks
	Clover,    // a patch of three-leaved clover with white and pink flower heads
	Plantain,  // broad ribbed leaves and thin stalks with brown seed spikes
	Thistle,   // spiny leaves up a tall stem, purple flower heads
	Dock,      // long leaves and a tall stem of rusty red seed clusters
	Count
};

struct FPlantSpecies;

/**
 * Builders for the plants, trees, corals and rocks the ocean world scatters around. Each is deterministic for
 * its seed. Material slots are documented per function.
 */
namespace ProcPlants
{
	/** Slot 0 bark, slot 1 leaves. */
	INTROUNREALPROJECT_API FProcModel BroadleafTree(uint32 Seed);
	/** Slot 0 bark, slot 1 fronds. */
	INTROUNREALPROJECT_API FProcModel PalmTree(uint32 Seed);
	/** Slot 0 stems, slot 1 leaves. */
	INTROUNREALPROJECT_API FProcModel Bush(uint32 Seed);
	/** Slot 0: a pinecone lying on the ground. */
	INTROUNREALPROJECT_API FProcModel Pinecone(uint32 Seed);
	/** Slot 0: an apple (or a pair of cherries) lying on the ground. */
	INTROUNREALPROJECT_API FProcModel FallenFruit(uint32 Seed, bool bCherry);
	/** Slot 0 blades (two-sided). Style 0 meadow, 1 tall with seed heads, 2 dry straw, 3 short alpine. */
	INTROUNREALPROJECT_API FProcModel GrassClump(uint32 Seed, int32 Style = 0);
	/** Slot 0 stems and petals (two-sided). Palette 0..3. */
	INTROUNREALPROJECT_API FProcModel FlowerClump(uint32 Seed, int32 Palette);
	/**
	 * Slot 0 blades (two-sided): a round patch of dense grass about 1.4 m across, shorter towards its rim, meant to be laid
	 * overlapping into a lawn. Style 0 lush meadow, 1 dry straw, 2 short alpine turf, 3 short grass with clover.
	 */
	INTROUNREALPROJECT_API FProcModel GrassTurf(uint32 Seed, int32 Style);
	/** Slot 0 leaves, stems and flowers (two-sided). */
	INTROUNREALPROJECT_API FProcModel Weed(EProcWeedType Type, uint32 Seed);
	/** Slot 0 stone: a small stone 10-50 cm across (sometimes with a smaller one beside it), base at Z = 0. */
	INTROUNREALPROJECT_API FProcModel FieldStone(uint32 Seed);
	/** Slot 0 (two-sided, sways). */
	INTROUNREALPROJECT_API FProcModel Kelp(uint32 Seed);
	/** Slot 0 (two-sided, sways). */
	INTROUNREALPROJECT_API FProcModel Seagrass(uint32 Seed);
	/** Slot 0 coral. Palette 0..3. */
	INTROUNREALPROJECT_API FProcModel BranchCoral(uint32 Seed, int32 Palette);
	INTROUNREALPROJECT_API FProcModel BrainCoral(uint32 Seed, int32 Palette);
	INTROUNREALPROJECT_API FProcModel TableCoral(uint32 Seed, int32 Palette);
	/** Slot 0 emissive (alpha = glow mask). */
	INTROUNREALPROJECT_API FProcModel GlowPlant(uint32 Seed);
	/** Slot 0 rock. Roughly 2 m across. */
	INTROUNREALPROJECT_API FProcModel Rock(uint32 Seed);

	/** Slot 0 bark, slot 1 leaves / needles / fronds (dead trees have no slot 1 triangles). */
	INTROUNREALPROJECT_API FProcModel Tree(EProcTreeSpecies Species, uint32 Seed);
	/** Slot 0 stone. */
	INTROUNREALPROJECT_API FProcModel Stone(EProcStoneType Type, uint32 Seed);
	/** Slot 0 bark: a fallen branch lying on the ground. */
	INTROUNREALPROJECT_API FProcModel Stick(uint32 Seed);
	/** Slot 0 bark: a mossy fallen tree trunk. */
	INTROUNREALPROJECT_API FProcModel FallenLog(uint32 Seed);
	/** Slot 0 bark: a bleached, twisted log washed up on a beach. */
	INTROUNREALPROJECT_API FProcModel Driftwood(uint32 Seed);
	/** Slot 0 body. */
	INTROUNREALPROJECT_API FProcModel Cactus(EProcCactusType Type, uint32 Seed);
	/** Slot 0: a dry twiggy desert bush. */
	INTROUNREALPROJECT_API FProcModel DesertShrub(uint32 Seed);
	/** Slot 0 wood. Kind 0 sailing ship, 1 small boat, 2 broken-off bow. Keel at Z = 0. */
	INTROUNREALPROJECT_API FProcModel Shipwreck(uint32 Seed, int32 Kind);
	/**
	 * A species' model (see ProcPlantSpecies): trees slot 0 bark, slot 1 leaves, needles or fronds; bushes slot 0 stems,
	 * slot 1 leaves; small plants everything in slot 0 (with the leaf material). Grown to fit its triangle budget (0: the
	 * species' own, SpeciesTriangleBudget). Leaves that come and go are tagged 1, blossom 2, fruit and berries 3.
	 */
	INTROUNREALPROJECT_API FProcModel SpeciesModel(const FPlantSpecies& Species, int32 Variant, int32 TriangleBudget = 0);
	INTROUNREALPROJECT_API int32 SpeciesTriangleBudget(const FPlantSpecies& Species, int32 Variant);
	/** Slot 0: a few of a species' fruit, nuts or berries lying on the ground. */
	INTROUNREALPROJECT_API FProcModel SpeciesFallenFruit(const FPlantSpecies& Species, uint32 Seed);

	/** A tileable wood grain detail texture (grey, grain along U). */
	INTROUNREALPROJECT_API void WoodGrainTexture(int32 Size, TArray<FColor>& OutPixels);
}
