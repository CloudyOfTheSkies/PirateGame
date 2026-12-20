#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "OceanMainMenu.generated.h"

/**
 * The main menu level's game mode (/Game/Levels/MainMenu): no pawn and no player start. The level's ocean world actor
 * (bMainMenu) puts a camera over the open sea with a ship or two sailing by, and the menu over it (OceanMainMenu.cpp).
 */
UCLASS()
class INTROUNREALPROJECT_API AOceanMenuGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AOceanMenuGameMode();

	/** Nobody to spawn: the player only looks on. */
	virtual void RestartPlayer(AController* NewPlayer) override {}
};
