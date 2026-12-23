#pragma once

#include "CoreMinimal.h"

struct FProcModel;

/**
 * The buildings of the settlements (OceanSettlements.h), early 1700s: cottages, houses, narrow townhouses, taverns,
 * chapels and churches, warehouses, windmills, a fort's walls, bastions, gate and cannons, piers and quays, market
 * stalls, wells, fences and the lanes' paving. Each is a model made here from boxes, slabs and prisms (one material,
 * M_OW_Buildings, which draws what each face is made of from its vertex colour: see ESurf), built into a static mesh by
 * the asset builder (-run=OceanWorld -Settlements) and drawn as instances.
 *
 * Every building can be walked into: hollow walls with a doorway (its door stands open), open windows on the ground
 * floor with shutters and glazing above, a floor, and a furnished room (the rooms of the storeys above are closed off by
 * the ceiling). Collision is boxes: the walls round the doorway, the furniture, the ceiling and what is above it, and a
 * hull for the roof.
 *
 * Local space: centimetres, the ground floor's top at Z = 0 (a stone plinth goes on down 3 m to meet the ground), the
 * front (the door) facing +X, the footprint round the origin.
 */
namespace OceanBuildings
{
	/** The look of a place, from its climate. */
	enum class EStyle : uint8
	{
		Colonial, // warm lands: whitewash and colour-washed stucco, terracotta tiles on low roofs, shutters
		Timber,   // temperate: timber frames with whitewashed infill, thatch and tile, stone churches
		Northern, // the cold north: red and tarred plank walls on stone, steep shingle and turf roofs
		Count
	};

	enum class EKind : uint8
	{
		Cottage,     // one storey, one room: a hearth, a bed, a table
		House,       // two storeys: a parlour with its hearth on the ground floor
		Townhouse,   // three storeys, narrow, its gable (or parapet) to the street: a shop below
		Tavern,      // two storeys: the taproom, its bar, barrels, tables and benches
		Chapel,      // a village's small church with a bell turret
		Church,      // a town's church with a tower (and a spire)
		Warehouse,   // a tall store by the water: crates, barrels and sacks
		Windmill,    // a tower mill with its sails: the millstones inside
		Barracks,    // a stone house in the fort: bunks
		FortWall,    // 20 m of a fort's wall: a walk along its top behind a parapet with gun ports
		FortBastion, // a fort's corner: a platform 14 m across with gun ports all round
		FortGate,    // a length of wall with the gateway through it
		FortStairs,  // stone steps up the inside of the wall
		Cannon,      // a gun on its carriage, pointing +X
		Flagpole,
		Pier,        // 6 m of a wooden pier on piles, its deck at Z = 0
		PierHead,    // the end of a pier: bollards and a lantern
		Quay,        // 10 m of a stone quay, its top at Z = 0, its face to the sea at +X
		Stall,       // a market stall with a striped awning
		Well,
		LaneCobble,  // 4 m of a cobbled street, laid along +X (its variants: ELanePiece), the ground at Z = 0
		LaneDirt,    // the same of beaten earth, rutted by carts
		Fence,       // 3 m of post and rail fence along Y
		Picket,      // 3 m of a whitewashed picket fence
		StoneWall,   // 3 m of a dry stone field wall
		Barrels,     // a few barrels
		Crates,      // a stack of crates
		Cart,
		Haystack,
		Steps,       // stone steps up to a doorway: 1 m up (scaled to the height needed), climbing towards -X
		Plaza,       // a square's paving (variant 0 cobbles, 1 earth): a 4 m slab, solid, scaled to the square
		Hovel,       // the poor's one room: wattle and daub, rough boards, adobe or logs under thatch or turf
		Mansion,     // the rich's: two tall storeys of dressed stone, brick or stucco, a hipped roof, a door in the middle
		PierRamp,    // 6 m of planked ramp from a pier's deck (Z = 0 at X = 0) down to the ground (Z = -100 at its foot, +X)
		Wattle,      // 3 m of wattle fence along Y: hazel rods woven through stakes
		Pump,        // a wooden pump over a stone trough at +X
		Shed,        // 0 a hen house, 1 a thatched lean-to over the firewood, open at +X
		Woodpile,    // a stack of logs along Y between stakes
		VegBed,      // a bed of vegetables, its rows along Y: 0 cabbages, leeks and turnips, 1 beans on poles
		Count
	};

	/**
	 * The lanes' variants. The strips are cambered, and their edges wander and dip under the ground: the ground itself
	 * draws the lane's edge. The patch is a round of the same, for bends and ends; the flat is a plain 4 m slab.
	 */
	enum ELanePiece : int32 { LaneStrip, LanePatch, LaneFlat, LaneStripB };

	/** How well off the people living in a building are: what it is built of follows from it. */
	enum class EWealth : uint8 { Poor, Middling, WellOff, Rich };

	/** What a house's walls are built of: what was at hand where it stands, or what its owner could afford to bring in. */
	enum class EStuff : uint8 { Frame, Cob, Rubble, Dressed, Brick, Logs, Boards, Stucco, Adobe, Count };

	/** What a place has at hand to build with, 0..1 each (see FOceanSettlement). */
	struct FLocalStuff
	{
		float Woods = 0.5f; // timber
		float Stone = 0.3f; // rock to quarry: hills and mountains near
		float Clay = 0.3f;  // flat lowland earth: cob, wattle and daub, bricks
		float Dry = 0.f;    // an arid land: adobe
	};
	/** How likely a place builds in Stuff (0..1). */
	INTROUNREALPROJECT_API float StuffWeight(EStuff Stuff, const FLocalStuff& Local);

	/** What a face is made of: the building material draws each one (the code is in the vertex colour's alpha). */
	enum class ESurf : uint8
	{
		Plaster,  // lime plaster (its colour from the vertex colour)
		Ashlar,   // cut stone in courses
		Rubble,   // rough stone
		Planks,   // boards (along U)
		Timber,   // beams and furniture (grain along U)
		Thatch,
		Tiles,    // clay roof tiles in rows down the slope
		Shingles, // wooden shingles or slates
		Glass,    // leaded window panes (some lit at night)
		Iron,
		Cloth,
		Fire,     // a hearth's fire, a candle, a lantern: glows (more at night)
		Cobbles,
		Dirt,
		Paint,    // painted plaster (G < 128) or boards: the colour is one of a palette, picked per building (R: which palette)
		Turf,
		Count
	};

	/** The palettes Paint picks from (R of the vertex colour). */
	enum class EPaint : uint8 { ColonialWall, TimberInfill, NorthernPlanks, Shutters, Awning, Count };

	/**
	 * A far-off stand-in piece (ProcFarTrees-style: drawn past where the buildings are). Shapes (unit meshes, 1 m, their
	 * bottom at Z = 0): 0 box, 1 gable roof (ridge along X), 2 pyramid, 3 eight-sided cylinder, 4 eight-sided cone.
	 */
	struct FFarPart
	{
		int32 Shape = 0;
		FTransform Local;         // in the building's space (cm; the scale is in metres)
		FLinearColor Color = FLinearColor::White; // linear
		float Windows = 0.f;      // 1: lit windows at night
	};

	/** One of the meshes. */
	struct FMeshDef
	{
		FString Name;   // SM_OW_Bld_<Kind>_<Style><Variant>
		EKind Kind = EKind::Cottage;
		EStyle Style = EStyle::Timber;
		int32 Variant = 0;
		/** The footprint (cm, local): X is its depth (the front at Max.X), Y its width. */
		FBox2D Foot = FBox2D(FVector2D(-300.0, -300.0), FVector2D(300.0, 300.0));
		float Height = 600.f;                    // its top (cm above the floor)
		/** Where the door is (local, cm, on the floor just outside it), and whether it has one. */
		FVector Door = FVector::ZeroVector;
		bool bDoor = false;
		/** A building (true), or a piece of the streets, the harbour or the fort. */
		bool bBuilding = false;
		/** For the houses: how well off the people who live in it are (its walls and roof follow from it). */
		EWealth Wealth = EWealth::Middling;
		/** For the houses: what its walls are built of. */
		EStuff Stuff = EStuff::Stucco;
		TArray<FFarPart> Far;
	};

	/** All the meshes (the same list every time). */
	INTROUNREALPROJECT_API const TArray<FMeshDef>& Catalogue();
	/** The mesh of that kind, style and variant (variants wrap round), or INDEX_NONE. Kinds that are not styled ignore Style. */
	INTROUNREALPROJECT_API int32 Find(EKind Kind, EStyle Style, int32 Variant);
	INTROUNREALPROJECT_API int32 NumVariants(EKind Kind);
	INTROUNREALPROJECT_API bool IsStyled(EKind Kind);
	/**
	 * The mesh of that kind and style built for people as well off as Wealth (or the nearest to it), Pick choosing among
	 * the ones that are; INDEX_NONE if the kind has none.
	 */
	INTROUNREALPROJECT_API int32 FindForWealth(EKind Kind, EStyle Style, EWealth Wealth, uint32 Pick);
	/**
	 * The same, choosing among them by what the place has at hand to build with (Local), and never the variants in
	 * SkipMask (a bit per variant).
	 */
	INTROUNREALPROJECT_API int32 FindForPlace(EKind Kind, EStyle Style, EWealth Wealth, uint32 Pick, const FLocalStuff& Local, uint32 SkipMask = 0);

	/** The model of a mesh of the catalogue (slot 0, M_OW_Buildings; collision boxes and hulls). */
	INTROUNREALPROJECT_API FProcModel Build(int32 Index);

	constexpr int32 NumFarShapes = 5;
	INTROUNREALPROJECT_API FString FarMeshName(int32 Shape);
	/** A far stand-in shape: slot 0 (M_OW_FarBuildings, which takes its colour from the instance's custom data). */
	INTROUNREALPROJECT_API FProcModel BuildFar(int32 Shape);

	/** /Game/OceanWorld/Meshes/<name>, /Game/OceanWorld/Materials/<name>. */
	inline const TCHAR* MaterialName() { return TEXT("M_OW_Buildings"); }
	inline const TCHAR* FarMaterialName() { return TEXT("M_OW_FarBuildings"); }

	/** The vertex colour of a face made of S. */
	inline FColor Surf(uint8 R, uint8 G, uint8 B, ESurf S) { return FColor(R, G, B, uint8(int32(S) * 16 + 8)); }

	/**
	 * The surface textures of M_OW_Buildings (OceanBuildingTextures.cpp): one slice of a texture array for each kind of
	 * surface with a pattern, baked so that they tile, and filter and mip properly far off. A slice spans TileMetres() of
	 * the face (of the world, for paving). Its colour is a multiplier of the face's colour (in sRGB, stored halved), its
	 * alpha the relief (0 in the deepest joint, 1 on the tops); the second array holds the matching normal maps.
	 */
	namespace SurfaceTextures
	{
		enum ESlice : int32 { Plaster, Ashlar, Rubble, Planks, Timber, Thatch, Tiles, Shingles, Cobbles, Dirt, Turf, Brick, NumSlices };
		constexpr int32 Size = 1024;
		INTROUNREALPROJECT_API double TileMetres(int32 Slice);
		/** One slice: Size x Size pixels of each, rows from V = 0 (BGRA). */
		INTROUNREALPROJECT_API void Bake(int32 Slice, TArray<FColor>& OutColour, TArray<FColor>& OutNormal);
		/** /Game/OceanWorld/Textures/<name>. */
		inline const TCHAR* ColourName() { return TEXT("TA_OW_Buildings"); }
		inline const TCHAR* NormalName() { return TEXT("TA_OW_Buildings_N"); }
	}
}
