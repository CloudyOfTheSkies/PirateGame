#pragma once

#include "CoreMinimal.h"

struct FProcFoliageType;
struct FProcFoliageCell;
struct FPlantSpecies;
class FProcWorldGenerator;

/**
 * The plants of the species table (ProcPlantSpecies.h) in the world: each species' row of the foliage table names its
 * species, and its trees, bushes and small plants stand where and as that species grows.
 *
 * - Trees and bushes stand on the woods' shared spots in their layers (ProcForest.h): canopy, understorey (with the
 *   canopy's own young), shrubs.
 * - They grow as the real ones do, in game years (OceanCalendar: a year of a hundred days): each spot's tree has its own
 *   age, grows on its species' curve (ProcPlantSpecies::HeightAt), and dies at the end of its own lifespan; a new one
 *   comes up on its spot a few years later and grows from a seedling. Young trees use their species' young model, those
 *   grown in the woods the tall narrow ones with clean trunks, those in the open the short wide one.
 * - Ferns, flowers, mosses, ivy, fallen leaves, reeds and water lilies are scattered by their own rules: their climate,
 *   the shade they like (the woods' floor or the open), patches, and for some the water's edge or a lake's surface.
 * - What lies round the trees: each fruit tree's fallen fruit (the material shows it in its season) and every
 *   conifer's cones.
 */
namespace ProcPlantPlacement
{
	/** A row of the species table (its plants' rules come from there). */
	bool IsSpeciesRow(const FProcFoliageType& Type);

	/** The row's plants in one cell (Out.Forest set for trees and bushes). */
	void BuildCell(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 TypeIndex, int32 NumVariants, const FIntPoint& Cell,
		float DensityScale, FProcFoliageCell& Out);

	/**
	 * What lies round the trees in one cell: ParentIndex's fallen fruit, or (ParentIndex none) every conifer's cones.
	 * Out.Forest must be set.
	 */
	void BuildChildCell(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 NumVariants, const FIntPoint& Cell, FProcFoliageCell& Out,
		int32 ParentIndex);

	/** A plant on a spot as it is now. */
	struct FGrown
	{
		bool bAlive = false;
		float HeightM = 0.f;
		float AgeYears = 0.f;
		int32 Variant = 0;
		float Scale = 1.f; // of its model
	};

	/**
	 * The plant of a species on a spot with that random number, Years after the world began: its age, its height, and
	 * the model and scale that show it. bYoung: a canopy tree's young in the understorey. Closed: how closed the woods
	 * are there (ProcForest::Closed).
	 */
	FGrown Grow(const FPlantSpecies& Sp, uint32 Hash, double Years, bool bYoung, float Closed, int32 NumVariants);

	/** A tree's own random number for its material (custom data 3, never 0), from where it stands. */
	float TreeRandom(int32 Seed, double Xcm, double Ycm);
}
