#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"
#include "Tasks/Task.h"
#include "ProcWorldGenerator.h"

class AActor;
class FProcWorldGenerator;
class UActorComponent;
class UInstancedStaticMeshComponent;
class UStaticMesh;
struct FProcModel;

struct FProcFoliageType;

/**
 * The trees past where the trees are drawn. The trees themselves stop at their view distance (1.5 km), the land goes on
 * to the render distance (10 km and more): out there the woods were only the terrain's dark canopy colour and the trees
 * dotted over the grass were gone, so islands and hillsides looked bare and flat from the sea or the air. These are
 * cheap stand-ins, from a little inside where the trees stop out to the render distance: clumps of a few low-poly crowns
 * where the woods are thick, and single trees as far apart as the real ones elsewhere (broadleaf, conifers or palms, in
 * the shares the tree table has them there). Their colours follow the seasons (M_OW_FarTrees).
 */
namespace OceanFarTrees
{
	/**
	 * Kinds: 0 broadleaf clump, 1 conifer clump, 2 broadleaf tree, 3 conifer, 4 palm, 5 and 6 the same as 0 and 2 for
	 * broad-leaved trees that keep their leaves all year (olives, the rainforest's trees).
	 */
	constexpr int32 NumKinds = 7;
	constexpr int32 NumVariants = 4;

	/** /Game/OceanWorld/Meshes/<name>. */
	FString MeshName(int32 Kind, int32 Variant);
	FString MaterialName();

	/**
	 * A clump of crowns about 25 m across, or one tree, standing on its origin (cm). One section: vertex colour = sRGB
	 * colour, alpha 1 on leaves and 0 on trunks; UV0.x = 1 on evergreens (conifers and palms).
	 */
	FProcModel Clump(int32 Kind, int32 Variant);

	/** What the stand-ins need to know of a kind of tree in the tree table: how many there are where. */
	struct FTreeKind
	{
		float PerM2 = 0.f;                  // trees per square metre where everything suits them
		float Biome[ProcBiomeCount] = {};   // times this per biome (all zero: everywhere)
		bool bBiomes = false;
		float MinBiome = 0.f;
		float MinH = 0.f, MaxH = 1e6f;      // metres
		float DryMin = 0.f, DryMax = 1.f;
		int32 Look = 0;                     // 0 broadleaf, 1 conifer, 2 palm, 3 broadleaf that keeps its leaves
		float Size = 1.f;                   // how big its trees are next to the stand-ins (the rainforest's are giants)
		bool bClimate = false;              // only in its own climate (ProcForest::ClimateFit)
		float MinTempC = -100.f, MaxTempC = 100.f;
		int32 Species = INDEX_NONE;         // a canopy tree of the species table (ProcPlantSpecies::All()): grows where it does
	};
	/** The kinds of the tree table that stand-ins are made for (not dead trees, nor what grows round other trees). */
	TArray<FTreeKind> TreeKinds(const TArray<FProcFoliageType>& Foliage, TFunctionRef<bool(const FProcFoliageType&)> IsTree);

	/** The furthest out they are ever drawn (the longest render distance). */
	constexpr double MaxReachCm = 1200000.0;
}

class FOceanFarTrees
{
public:
	/**
	 * Owner: the actor the clumps' components belong to. Keep: an array of the owner's that keeps them alive (a
	 * UPROPERTY). TreeReachCm: how far the real trees are drawn.
	 */
	FOceanFarTrees(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen, double InTreeReachCm,
		TArray<OceanFarTrees::FTreeKind> InKinds, TArray<TObjectPtr<UActorComponent>>& InKeep, float InWoodsSpacingM = 3.5f, float InWoodsFill = 0.92f);

	/** Builds, rebuilds and drops cells round the view (call every frame on the game thread). */
	void Update(const FVector& View, double RenderDistanceCm);

	/** Nothing left to build for the view as it is. */
	bool IsSettled() const;

	/** For this world (a new world needs new clumps). */
	bool Uses(const FProcWorldGenerator* InGen) const { return Gen.Get() == InGen; }

	/** Destroys the components (call before dropping this, on the game thread). */
	void Release();

	/** Clumps drawn now (for the debug screen and the logs). */
	int32 NumInstances() const { return Instances; }

private:
	/** Every clump of a cell (worked out on a worker thread, whatever the view). */
	struct FCellResult
	{
		TArray<TArray<FTransform>> PerMesh; // one per mesh: Kind * NumVariants + Variant
		int32 Count = 0;
	};
	struct FCell
	{
		TSharedPtr<FCellResult> Result;                    // null until built
		TArray<UInstancedStaticMeshComponent*> Components; // one per mesh, null where it has none to show
		TArray<int32> Kept;                                // per mesh, how many are shown (those not too near the view)
		TArray<uint32> Sum;                                // and which (a checksum of their indices)
		FVector CutView = FVector(1e30);                   // the view they were picked for
	};

	/** (WoodsSpacingM, WoodsFill: as the trees' own woods, see ProcForest.h.) */
	static TSharedPtr<FCellResult> BuildCell(const FProcWorldGenerator& Gen, const TArray<OceanFarTrees::FTreeKind>& Kinds, const FIntPoint& Cell,
		float WoodsSpacingM, float WoodsFill);
	UInstancedStaticMeshComponent* Acquire(int32 MeshIndex);
	void Free(FCell& Cell);
	/** Shows those of the cell's clumps that are not too near the view (bForce: even if that is the same ones as before). */
	void Cut(FCell& Cell, const FVector& View, bool bForce);
	/** Where they begin: a little inside where the trees stop. */
	double InnerCm() const;

	TWeakObjectPtr<AActor> Owner;
	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> Gen;
	double TreeReachCm = 150000.0;
	float WoodsSpacingM = 3.5f;
	float WoodsFill = 0.92f;
	TSharedRef<const TArray<OceanFarTrees::FTreeKind>, ESPMode::ThreadSafe> Kinds; // (shared with the cells being built)
	TArray<TObjectPtr<UActorComponent>>& Keep;
	// NumKinds * NumVariants, or empty when they have not been built (-run=OceanWorld -FarTrees). Held strongly: this is no
	// UObject, so a plain pointer would not keep a kind no tree nearby uses yet (palms in the north) from being collected.
	TArray<TStrongObjectPtr<UStaticMesh>> Meshes;

	TMap<FIntPoint, FCell> Cells;
	TMap<FIntPoint, UE::Tasks::TTask<TSharedPtr<FCellResult>>> Pending;
	TArray<FIntPoint> Queue;                             // cells in reach still to be started (nearest last)
	TArray<TArray<UInstancedStaticMeshComponent*>> Pool; // spare components per mesh
	FVector LastView = FVector(1e30);
	double LastReachCm = 0.0;
	int32 Instances = 0;
	bool bReported = true; // the log has had what was built since the view last moved on
};
