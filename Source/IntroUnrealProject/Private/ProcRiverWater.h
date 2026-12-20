#pragma once

#include "CoreMinimal.h"
#include "Tasks/Task.h"
#include "UObject/StrongObjectPtr.h"

class AActor;
class UActorComponent;
class UMaterialInterface;
class UProceduralMeshComponent;
class FProcWorldGenerator;
struct FProcWaterMesh;

/**
 * The water of the rivers and lakes (FProcLandTiles works out where they run): one mesh of their surfaces per 2.5 km
 * square round the view, built off the game thread. The lakes and the rivers 5 m wide and more show out to the render
 * distance; the small streams only within StreamReachCm, where the ground is drawn finely enough to show their beds.
 * Drawn with M_OW_River (the asset step -Rivers builds it); without it, with the sea's own material.
 */
class FProcRiverWater
{
public:
	/** Keep: an array of the owner's that keeps the components alive (a UPROPERTY). Fallback: used if M_OW_River is missing. */
	FProcRiverWater(AActor& InOwner, TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> InGen, TArray<TObjectPtr<UActorComponent>>& InKeep, UMaterialInterface* Fallback);

	/** Builds, shows and drops the squares round the view (game thread, every frame). */
	void Update(const FVector& View, double RenderDistanceCm);

	/** For this world (a new world needs new water). */
	bool Uses(const FProcWorldGenerator* InGen) const { return Gen.Get() == InGen; }

	/** Destroys the components (call before dropping this, on the game thread). */
	void Release();

	/** Squares with water drawn now, and those still being built. */
	int32 NumShown() const;
	int32 NumPending() const { return Pending.Num(); }

	/** How far the small streams are drawn. */
	static constexpr double StreamReachCm = 160000.0;

private:
	struct FCell
	{
		UProceduralMeshComponent* Comp = nullptr; // null where the square has no water of this kind
	};
	/** (X, Y: the square; Z: 1 for the small streams, 0 for the rest.) */
	void Apply(const FIntVector& Key, const FProcWaterMesh& Mesh);
	void Free(FCell& Cell);

	TWeakObjectPtr<AActor> Owner;
	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> Gen;
	TArray<TObjectPtr<UActorComponent>>& Keep;
	TStrongObjectPtr<UMaterialInterface> Material;
	TMap<FIntVector, FCell> Cells;
	TMap<FIntVector, UE::Tasks::TTask<TSharedPtr<FProcWaterMesh>>> Pending;
	TArray<FIntVector> Queue; // wanted, not yet started (nearest last)
	TArray<UProceduralMeshComponent*> Pool;
	FVector LastView = FVector(1e30);
	double LastReachCm = 0.0;
};
