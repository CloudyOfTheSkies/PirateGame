#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"

class AActor;
class UActorComponent;
class UInstancedStaticMeshComponent;
class UProceduralMeshComponent;
class UMaterialInterface;
class UMaterialParameterCollection;
class UStaticMesh;
class FProcWorldGenerator;

/**
 * Every tree near the player has a trunk of its own. A tree's model (ProcSpeciesModels.inl) is cut through its trunk a
 * little below the crown (its BoleCut socket): the bole and roots below the cut are its "foot" (tag 4). Within about
 * 95 m of the view each such tree gets a trunk made for it alone, from its own random number: the bole from the ground
 * up to the cut, leaning, sweeping and twisting its own way, fluted and lobed, with burls, a root flare and roots that
 * spread over the ground and follow it. They are built on worker threads, merged per 32 m square into one mesh per
 * kind of bark (MI_OW_UniqueBark_*), and the model's foot is drawn in out of sight for exactly the trees whose own
 * trunks are up: both go by the tree's base's distance from the camera against MPC_OW_Plants' TrunkReady, which says
 * how far round the camera every trunk has been built (M_OW_Vegetation). Further off the model is whole again, bent by
 * the same per-tree twist and warp as before, so the hand-over at 80 m hardly shows.
 */
class FOceanNearTrunks
{
public:
	FOceanNearTrunks(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen, TArray<TObjectPtr<UActorComponent>>& InKeep);

	/**
	 * Call every frame on the game thread. GetTrees gives the components of tree models near the view (any; those
	 * without a cut are passed over), and is called only when they are looked at; bTreesChanged: some of them changed
	 * since the last call.
	 */
	void Update(const FVector& View, TFunctionRef<void(TArray<UInstancedStaticMeshComponent*>&)> GetTrees, bool bTreesChanged);

	/** Destroys the components (call before dropping this, on the game thread). */
	void Release();

	bool Uses(const FProcWorldGenerator* InGen) const { return Gen.Get() == InGen; }

	/** Trunks up now, and how far round the camera all of them are (cm). */
	int32 NumTrunks() const { return Trunks; }
	float GetReadyCm() const { return ReadyCm; }

	/** Where a model's own trunk is cut off (model cm along its height; 0: it has none), from its BoleCut socket. */
	static float CutOf(const UStaticMesh* Mesh);

	/** Trees whose bases are nearer the camera than this have their own trunks (when they are built). */
	static constexpr float SwapCm = 8000.f;
	/** They are built this far round the view. */
	static constexpr double BuildCm = 9800.0;
	/** Trunks thinner than this (cm, at the cut) keep their model's. */
	static constexpr float MinRadiusCm = 7.f;

	/** What a tree's model says of its trunk (its sockets and bark). */
	struct FModelTrunk
	{
		float CutZ = 0.f;           // 0: none
		FVector Centre = FVector::ZeroVector; // the cut's middle, model cm
		FVector Dir = FVector::UpVector;      // the trunk's way up there
		float Radius = 0.f;
		float RootTop = 0.f;
		float Buttress = 0.f;
		FLinearColor Bark = FLinearColor(0.1f, 0.08f, 0.06f);
		int32 Material = 0;         // index into the unique bark materials
	};

	/** One tree to make a trunk for. */
	struct FTree
	{
		FTransform T;
		FModelTrunk M;
		float Random = 0.5f;
		uint32 Key = 0;             // of where it stands (also what its shape comes from)
	};

private:
	struct FMeshData
	{
		TArray<FVector> V;
		TArray<int32> I;
		TArray<FVector> N;
		TArray<FVector2D> UV0, UV1, UV2, UV3;
		TArray<FColor> C;
		TArray<struct FProcMeshTangent> Tan;
	};
	struct FCellMesh
	{
		FVector Origin = FVector::ZeroVector;
		TArray<FMeshData> Sections; // one per unique bark material
		TSet<uint32> Keys;            // the trees they are for
		int32 Trunks = 0;
	};
	struct FCell
	{
		uint32 Signature = 0;      // of the trees it was built for (and its detail)
		uint32 Wanted = 0;         // of the trees it has now
		bool bReady = false;       // every tree it has now has its trunk up
		int32 Detail = -1;
		UProceduralMeshComponent* Mesh = nullptr;
		TOptional<UE::Tasks::TTask<TSharedPtr<FCellMesh>>> Task;
		uint32 TaskSignature = 0;
		TSet<uint32> Built;
		int32 Trunks = 0;
	};

	static TSharedPtr<FCellMesh> BuildCell(const FProcWorldGenerator& InGen, const FIntPoint& Cell, const TArray<FTree>& Trees, int32 Detail, int32 NumMaterials);
	static void AddTrunk(const FProcWorldGenerator& InGen, const FTree& Tree, const FVector& Origin, int32 Detail, FMeshData& Out);
	FModelTrunk ModelOf(UStaticMesh* Mesh);
	int32 UniqueMaterial(const FString& BarkName);
	void Gather(const FVector& View, const TArray<UInstancedStaticMeshComponent*>& Trees);
	void Show(FCell& Cell, const FCellMesh& Built);
	void SetReady(float Cm);

	TWeakObjectPtr<AActor> Owner;
	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> Gen;
	TArray<TObjectPtr<UActorComponent>>& Keep;
	TArray<TStrongObjectPtr<UMaterialInterface>> Materials; // the unique barks met so far
	TArray<FString> MaterialNames;
	TStrongObjectPtr<UMaterialParameterCollection> Collection;
	TMap<FName, FModelTrunk> Models;
	TMap<FIntPoint, FCell> Cells;
	TMap<FIntPoint, TArray<FTree>> CellTrees;
	FVector LastView = FVector(1e30);
	double LastGather = -1e9;
	bool bDirty = true;
	float ReadyCm = 0.f;
	float SetCm = -1.f;
	int32 Trunks = 0;
};
