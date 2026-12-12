#pragma once

#include "CoreMinimal.h"

class AProceduralOceanWorld;
class SWidget;

/**
 * The menu's Character page: the pirate stands in the left of the screen (AProceduralOceanWorld::BeginCharacterView)
 * and a board on the right changes how he looks: man or woman, height, build, muscles, beard, skin, hair and coat
 * colours, a random pirate and back to the first. Dragging across the left of the screen walks the camera round him.
 * Changes show at once (UPirateLookComponent eases them in); the menu saves them when the page closes.
 */
namespace OceanCharacterPage
{
	TSharedRef<SWidget> Make(TWeakObjectPtr<AProceduralOceanWorld> World);
}
