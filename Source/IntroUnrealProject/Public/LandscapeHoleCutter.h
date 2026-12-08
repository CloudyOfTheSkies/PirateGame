#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "LandscapeHoleCutter.generated.h"

class UBoxComponent;

/**
 * Editor-only tool: place it (scale it so its box covers the area) and it deletes every landscape
 * section under its footprint, the same way the Landscape editor's Manage > Delete tool does, then
 * removes itself. Undo (Ctrl+Z) brings the sections back. Never ends up in the game.
 */
UCLASS(NotBlueprintable)
class INTROUNREALPROJECT_API ALandscapeHoleCutter : public AActor
{
	GENERATED_BODY()

public:
	ALandscapeHoleCutter();

	/** The area to cut, as seen from above (the box's X/Y footprint). */
	UPROPERTY(VisibleAnywhere, Category = "Landscape Hole")
	TObjectPtr<UBoxComponent> Area;

#if WITH_EDITOR
	virtual void PostActorCreated() override;

private:
	void CutNow();
	bool bCutScheduled = false;
#endif
};
