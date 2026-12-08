#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "InputCoreTypes.h"
#include "OceanExplorerComponent.generated.h"

/**
 * Added to the player's character by AProceduralOceanWorld. While swimming (or flying) it turns the character's
 * normal walk input into full 3D movement:
 *  - W/S swim toward where the camera looks (look down to dive)
 *  - Space rises, Left Ctrl / C sinks
 *  - F toggles a fast fly mode for crossing the 100 km world
 */
UCLASS(ClassGroup = (OceanWorld), meta = (BlueprintSpawnableComponent))
class INTROUNREALPROJECT_API UOceanExplorerComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UOceanExplorerComponent();

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean Explorer")
	float SwimSpeed = 700.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean Explorer")
	float FlySpeed = 5000.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean Explorer")
	FKey ToggleFlyKey = EKeys::F;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean Explorer")
	FKey RiseKey = EKeys::SpaceBar;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean Explorer")
	FKey SinkKey = EKeys::LeftControl;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ocean Explorer")
	FKey SinkKeyAlt = EKeys::C;

	UFUNCTION(BlueprintCallable, Category = "Ocean Explorer")
	void SetFlying(bool bFly);

	UFUNCTION(BlueprintPure, Category = "Ocean Explorer")
	bool IsFlying() const { return bFlying; }

	virtual void BeginPlay() override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	void HookTickOrder();
	bool bFlying = false;
	bool bHooked = false;
};
