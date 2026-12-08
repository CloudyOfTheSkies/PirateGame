#pragma once

#include "CoreMinimal.h"

struct FProcMeshBuffers;
class UStaticMesh;
class UMaterialInterface;

/** One terrain chunk built into Nanite geometry on a worker thread, waiting to become a mesh on the game thread. */
struct FProcNaniteChunk;

/**
 * Nanite for the generated terrain. The terrain is made while the game runs (every seed is a new world), and Unreal
 * normally only builds Nanite meshes in the editor before the game starts, so each terrain chunk goes through the
 * engine's Nanite builder directly as it streams in. That builder ships with the editor, so this works when playing
 * from the editor (Play In Editor, Standalone Game) and in the editor viewport; a packaged game would fall back to
 * the ordinary procedural meshes.
 */
namespace ProcNaniteTerrain
{
	/** Loads the Nanite builder (game thread). False where Nanite chunks can't be built or drawn here. */
	bool Initialize(bool bEvenWithoutNaniteRendering = false);
	bool IsAvailable();

	/** Worker thread: builds the chunk's surface and skirt as Nanite. Null if that failed. */
	TSharedPtr<FProcNaniteChunk> Build(const FProcMeshBuffers& Surface, const FProcMeshBuffers& Skirt);

	/** Game thread: a transient static mesh that draws the chunk (its Nanite data moves into the mesh). */
	UStaticMesh* CreateMesh(UObject* Outer, FProcNaniteChunk& Chunk, UMaterialInterface* Material);
}
