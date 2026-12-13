#pragma once

#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "ProcWorldGenerator.h"

struct FProcFoliageType;
class FProcForest;

/** Mesh arrays in the layout UProceduralMeshComponent wants. */
struct FProcMeshBuffers
{
	TArray<FVector> Vertices;
	TArray<int32> Triangles;
	TArray<FVector> Normals;
	TArray<FVector2D> UVs;
	TArray<FVector2D> UV1s;
	TArray<FVector2D> UV2s;
	TArray<FColor> Colors;
	TArray<FProcMeshTangent> Tangents;

	void Reset()
	{
		Vertices.Reset();
		Triangles.Reset();
		Normals.Reset();
		UVs.Reset();
		UV1s.Reset();
		UV2s.Reset();
		Colors.Reset();
		Tangents.Reset();
	}
};

struct FProcNaniteChunk;

/** A finished terrain chunk: the surface (section 0) and its skirt (section 1), local to Origin. */
struct FProcTerrainChunkData
{
	uint64 Key = 0;
	uint32 GenerationId = 0;
	FVector Origin = FVector::ZeroVector;
	FProcMeshBuffers Surface;
	FProcMeshBuffers Skirt;
	bool bWantsCollision = false;
	/** How the edges were matched to coarser neighbours (see BuildTerrainChunk). */
	uint64 EdgeSignature = 0;
	/** The same surface built as Nanite geometry (editor builds), or null to draw the procedural mesh. */
	TSharedPtr<FProcNaniteChunk> Nanite;
};

/** A finished cave: rock mesh local to Origin plus glowing plant transforms (world space). */
struct FProcCaveBuildResult
{
	FIntPoint Cell;
	uint32 GenerationId = 0;
	FVector Origin = FVector::ZeroVector;
	FProcMeshBuffers Mesh;
	TArray<FTransform> GlowPlants;
	bool bValid = false;
};

/** The plants of one foliage type in one cell. */
struct FProcFoliageCell
{
	/** Set this first to have the slopes too. */
	bool bWantSlopes = false;
	/** World-space transforms per mesh variant. */
	TArray<TArray<FTransform>> Instances;
	/** How the ground slopes under each of them: its rise along world X and Y. */
	TArray<TArray<FVector2f>> Slopes;
	/**
	 * The calendar (set these first, with bSeasons): the day it is and the day the world began. Trees then have ages
	 * (older ones die), grow a little year by year, drop cones, and seedlings come up from those.
	 */
	bool bSeasons = false;
	double WorldDay = 0.0;
	double StartDay = 0.0;
	/** Which refresh of the seasonal plants it was built for (see AProceduralOceanWorld::RefreshSeasonalFoliage). */
	int32 Epoch = 0;
	/**
	 * The woods' shared spots (set this first): the trees of every tree row stand on them, no two too close together
	 * and more of them evergreens the higher the ground (see ProcForest.h). Without it each row scatters its own.
	 */
	TSharedPtr<const FProcForest, ESPMode::ThreadSafe> Forest;
};

namespace ProcWorldBuild
{
	/** Quadtree node key helpers. Level 0 is the whole world. */
	FORCEINLINE uint64 MakeKey(int32 Level, int32 X, int32 Y) { return (uint64(Level) << 56) | (uint64(uint32(X)) << 28) | uint64(uint32(Y)); }
	FORCEINLINE int32 KeyLevel(uint64 Key) { return int32(Key >> 56); }
	FORCEINLINE int32 KeyX(uint64 Key) { return int32((Key >> 28) & 0x0FFFFFFF); }
	FORCEINLINE int32 KeyY(uint64 Key) { return int32(Key & 0x0FFFFFFF); }
	FORCEINLINE uint64 ParentKey(uint64 Key)
	{
		const int32 L = KeyLevel(Key);
		return L == 0 ? Key : MakeKey(L - 1, KeyX(Key) >> 1, KeyY(Key) >> 1);
	}

	/**
	 * Builds the grid mesh for one quadtree node. EdgeSignature matches its edges to coarser neighbours: one byte per
	 * side (-X, +X, -Y, +Y), then one per corner (-X-Y, +X-Y, -X+Y, +X+Y) for the diagonal neighbour, each the
	 * neighbour's vertex spacing in this chunk's vertices (0 or 1: not coarser). Every vertex on the border is sampled
	 * with the detail of the coarsest chunk that shares it, so all of them agree on its height, and edge vertices
	 * between a coarser neighbour's are put on the straight line between them, so the two meet without a gap.
	 */
	void BuildTerrainChunk(const FProcWorldGenerator& Gen, uint64 Key, int32 Resolution, bool bWantsCollision, FProcTerrainChunkData& Out, uint64 EdgeSignature = 0);

	/** Builds the rock formation with tunnels for one cave site. */
	void BuildCave(const FProcWorldGenerator& Gen, const FProcCaveSite& Site, FProcCaveBuildResult& Out);

	/** Scatters one foliage type over one cell. */
	/** For a child type (cones, seedlings, fallen fruit) Parent is the type of tree it is placed round. */
	void BuildFoliageCell(const FProcWorldGenerator& Gen, const FProcFoliageType& Type, int32 TypeIndex, int32 NumVariants, const FIntPoint& Cell,
		float DensityScale, FProcFoliageCell& Out, const FProcFoliageType* Parent = nullptr, int32 ParentIndex = INDEX_NONE, int32 ParentVariants = 0);
}
