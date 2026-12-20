#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"
#include "OceanSettlements.h"

class AActor;
class UActorComponent;
class UInstancedStaticMeshComponent;
class UMaterialInstanceDynamic;
class UStaticMesh;
class FProcWorldGenerator;

/**
 * Brings the settlements round the view in and out, as the terrain and the trees are (see OceanSettlements.h). Those
 * within about 3 km of their edge are their own buildings (instanced Nanite meshes of the building kit, a few meshes a
 * frame, with collision once the view is within 400 m); further out, to the render distance, every building is a
 * coloured block and a roof (five shared instanced meshes for all of them, with lit windows at night). Their layouts are
 * worked out on worker threads.
 */
class FOceanSettlementStream
{
public:
	FOceanSettlementStream(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen, TArray<TObjectPtr<UActorComponent>>& InKeep, bool bInCollision);

	/** Call every frame on the game thread. Night: 0 by day .. 1 at night (lights the windows). */
	void Update(const FVector& View, double RenderDistanceCm, float Night);
	/** Destroys the components (before dropping this, on the game thread). */
	void Release();
	bool Uses(const FProcWorldGenerator* InGen) const { return Gen.Get() == InGen; }
	/** Nothing left to build for the view as it is. */
	bool IsSettled() const;
	/** The building kit's meshes are there (built with -run=OceanWorld -Settlements). */
	bool HasMeshes() const { return Meshes.Num() > 0; }

	/** The settlement in reach nearest a place (its middle nearest), and how far its middle is (cm). */
	bool GetNearest(const FVector& At, FOceanSettlement& Out, double& OutDistCm) const;
	/** A settlement's layout, if it is in reach and worked out. */
	TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> GetLayout(uint64 Id) const;
	/** Whether a settlement's own buildings are up (with collision, if Collision). */
	bool IsBuilt(uint64 Id, bool bWithCollision) const;
	/** Each settlement in reach whose layout is worked out, with how far the view is from its edge (cm). */
	void ForEachLaidOut(TFunctionRef<void(const FOceanSettlement&, const FOceanSettlementLayout&, double)> Fn) const;

	struct FStats
	{
		int32 InReach = 0, Near = 0, Far = 0, NearInstances = 0, FarInstances = 0, Components = 0;
	};
	FStats GetStats() const;

private:
	struct FTown
	{
		FOceanSettlement Site;
		TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> Layout;
		bool bPending = false;
		bool bNear = false;      // its own buildings are (being) put up
		bool bNearDone = false;  // and all of them are up
		bool bInFar = false;     // its blocks are among the far ones
		bool bCollision = false;
		double DistCm = 0.0;     // from the view to its edge
		/** Its pieces by mesh (worked out when it first comes near). */
		TArray<TPair<int32, TArray<FTransform>>> ByMesh;
		TArray<UInstancedStaticMeshComponent*> Comps;
	};

	bool LoadMeshes();
	UInstancedStaticMeshComponent* NewComponent(UStaticMesh* Mesh, bool bFar);
	void FreeNear(FTown& T);
	void BuildNear(FTown& T, int32 Budget);
	void SetCollision(FTown& T, bool bOn);
	void RebuildFar();

	TWeakObjectPtr<AActor> Owner;
	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> Gen;
	TArray<TObjectPtr<UActorComponent>>& Keep;
	bool bAllowCollision = true;

	bool bTriedMeshes = false;
	TArray<TStrongObjectPtr<UStaticMesh>> Meshes;    // the catalogue's, in order (null where one is missing)
	TArray<TStrongObjectPtr<UStaticMesh>> FarMeshes; // the far shapes
	TStrongObjectPtr<UMaterialInstanceDynamic> NearMID, FarMID;
	float AppliedNight = -1.f;

	TMap<uint64, FTown> Towns;
	TMap<uint64, UE::Tasks::TTask<TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe>>> LayoutTasks;
	UE::Tasks::TTask<TArray<FOceanSettlement>> ListTask;
	bool bListing = false;
	FVector LastListView = FVector(1e30);
	double LastReachCm = 0.0;
	FVector LastView = FVector(1e30);

	TArray<UInstancedStaticMeshComponent*> FarComps; // one per far shape
	bool bFarDirty = false;
	int32 FarInstances = 0;
	TMap<int32, TArray<UInstancedStaticMeshComponent*>> Pool; // spare near components by mesh
};
