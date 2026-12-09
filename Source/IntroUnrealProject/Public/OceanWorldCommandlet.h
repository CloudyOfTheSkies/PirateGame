#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "OceanWorldCommandlet.generated.h"

/**
 * Editor-only builder for the ocean world. Run it headless:
 *   UnrealEditor-Cmd.exe IntroUnrealProject.uproject -run=OceanWorld -Build
 *
 * Switches:
 *   -Build              create/refresh the materials, plant and tree meshes, and the /Game/Levels/OceanWorld level
 *   -RemoveHealthSprint strip the health, fall damage and sprint features (and their bars) from BP_ThirdPersonCharacter
 *   -Dump=/Game/Path/BP dump a Blueprint's variables and graphs to the log (for inspection)
 *   -Pirate             build just the pirate character (/Game/OceanWorld/Characters/SKM_OW_Pirate); -Build does it too
 *   -PiratePreview=Dir  render a preview sheet of the pirate to Dir/Pirate.png (without -Pirate nothing is saved)
 */
UCLASS()
class INTROUNREALPROJECT_API UOceanWorldCommandlet : public UCommandlet
{
	GENERATED_BODY()

public:
	UOceanWorldCommandlet();
	virtual int32 Main(const FString& Params) override;
};
