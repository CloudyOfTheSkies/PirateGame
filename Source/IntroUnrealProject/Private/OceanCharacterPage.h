#pragma once

#include "CoreMinimal.h"

class AProceduralOceanWorld;
class SWidget;

/**
 * The menu's Pirate page: the pirate stands in the left of the screen (AProceduralOceanWorld::BeginCharacterView)
 * and a board on the right, in four tabs, changes how they look and what they wear. Body: man or woman, height, build,
 * muscles, skin, hair, beard. Head: hat, eye patch, earrings, what is at the neck. Coat: its cut and colour, epaulettes,
 * a waistcoat. Gear: shirt, trousers, sash, gloves, boots, a hook. Each tab brings the camera to what it dresses
 * (AProceduralOceanWorld::FocusCharacterView). A random pirate, and back to the first, at the foot of the board.
 * Dragging across the left of the screen walks the camera round them. Changes show at once (UPirateLookComponent eases
 * them in); the menu saves them when the page closes.
 */
namespace OceanCharacterPage
{
	TSharedRef<SWidget> Make(TWeakObjectPtr<AProceduralOceanWorld> World);
}
