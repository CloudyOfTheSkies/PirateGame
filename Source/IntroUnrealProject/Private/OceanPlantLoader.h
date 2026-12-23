#pragma once

#include "CoreMinimal.h"
#include "Engine/StreamableManager.h"

struct FProcFoliageType;
class FProcWorldGenerator;

/**
 * Loads the species' models only where they grow: the foliage table names every species' models softly
 * (FProcFoliageType::SoftMeshes), and only the rows whose species could grow within a couple of kilometres of the
 * player (their climate, region and hemisphere: ProcPlantSpecies.h) are loaded, in the background, into the rows'
 * Meshes. Rows that no longer grow near the player are let go of a while after they leave (their cells go first).
 */
class FOceanPlantLoader
{
public:
	/**
	 * Call on the game thread every frame. True when some rows' models came in (the foliage should look again, as the
	 * view had moved).
	 */
	bool Update(TArray<FProcFoliageType>& Foliage, const FProcWorldGenerator& Gen, const FVector& View, double NowSeconds);

	/** Rows of the species table that grow nowhere near the view are not built (every other row is). */
	bool IsWanted(int32 TypeIndex) const { return !Wanted.IsValidIndex(TypeIndex) || Wanted[TypeIndex] != 0; }

	/** Rows whose models can be let go of now (not wanted for a while). The caller drops their components, then calls Forgot. */
	void RowsToForget(const TArray<FProcFoliageType>& Foliage, TArray<int32>& Out, double NowSeconds) const;
	void Forgot(int32 TypeIndex);

	/** Everything forgotten (a new table or a new world): rows are looked at again. */
	void Reset();

	/** Species rows with their models in now, and rows still loading (for the debug screen and the logs). */
	int32 NumLoaded(const TArray<FProcFoliageType>& Foliage) const;
	int32 NumLoading() const { return Loading.Num(); }

	/** The species rows that grow near a place, for a commandlet or a test (no loading). */
	static void WantedNear(const TArray<FProcFoliageType>& Foliage, const FProcWorldGenerator& Gen, const FVector& View, TArray<uint8>& Out);

private:
	FStreamableManager Streamable;
	TArray<uint8> Wanted;
	TArray<double> UnwantedSince;
	TMap<int32, TSharedPtr<FStreamableHandle>> Loading;
	TSet<int32> Failed; // rows none of whose models could be loaded: not asked for again
	FVector LastView = FVector(1e30);
	const FProcWorldGenerator* LastGen = nullptr;
	int32 LastRows = -1;
};
