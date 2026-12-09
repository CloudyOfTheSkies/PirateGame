#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR
struct FReferenceSkeleton;

/**
 * The pirate: a character modelled from signed distance shapes laid along the bones of the UE5 mannequin's
 * reference pose, so every mannequin animation plays on it. Each part (body, head, coat, hat, hair and beard,
 * hands, sword, buckle, buttons...) is meshed on its own grid with surface nets, painted with vertex colours,
 * and skinned to the bones whose shapes lie nearest. Surfaces buried inside another part are dropped.
 */
namespace ProcPirate
{
	struct FMesh
	{
		static constexpr int32 MaxInfluences = 4;

		TArray<FVector3f> Positions;
		TArray<FVector3f> Normals;
		/** sRGB colour. Alpha is the material code: below 128 roughness = A / 127; from 128 metal, roughness = (A - 128) / 127. */
		TArray<FColor> Colors;
		TArray<uint32> Indices;
		/** MaxInfluences bone indices per vertex (INDEX_NONE when unused) and their weights, which sum to 1. */
		TArray<int32> Bones;
		TArray<float> Weights;
		/** What each vertex's surface is made of, for the material's fine detail (cloth weave, leather grain, skin...). */
		TArray<uint8> Surface;

		int32 NumVertices() const { return Positions.Num(); }
		int32 NumTriangles() const { return Indices.Num() / 3; }
	};

	/** Builds the pirate around the reference pose of the given skeleton (the UE5 mannequin's): LOD0 and two simpler LODs. */
	bool Generate(const FReferenceSkeleton& Ref, TArray<FMesh>& OutLODs);

	/** A pose for the preview: the component-space transform of every bone of the reference skeleton. */
	struct FPreviewPose
	{
		FString Name;
		TArray<FTransform> Bones;
	};

	/**
	 * Software-renders the pirate into one PNG sheet: front, three-quarter, side (with the bones drawn over it)
	 * and back in the reference pose, the reference mesh (if given) for comparison, the pirate in each pose,
	 * and close-ups of the head and a hand. Back faces show magenta, so holes and flipped triangles stand out.
	 */
	void RenderPreview(const FMesh& Mesh, const FReferenceSkeleton& Ref, const TArray<FPreviewPose>& Poses, const FMesh* Reference, const FString& File);
}
#endif
