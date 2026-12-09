#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR
/** Editor-only steps of the ocean world commandlet (see UOceanWorldCommandlet). */
namespace OceanWorldAssets
{
	/** Creates the generated meshes, textures and materials under /Game/OceanWorld and the /Game/Levels/OceanWorld map. */
	bool BuildAll();

	/** Removes the health, fall damage and sprint features (and their bars) from the third person character. */
	bool RemoveHealthAndSprint();

	/**
	 * Builds the pirate: /Game/OceanWorld/Characters/SKM_OW_Pirate, skinned to the UE5 mannequin skeleton (so the
	 * mannequin animations and physics asset work on it), and its material M_OW_Pirate. With a PreviewDir it also
	 * renders a preview sheet (Pirate.png) there; with bSave false nothing is saved.
	 */
	bool BuildPirate(const FString& PreviewDir, bool bSave);
}
#endif
