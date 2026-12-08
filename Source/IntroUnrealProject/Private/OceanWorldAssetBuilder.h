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
}
#endif
