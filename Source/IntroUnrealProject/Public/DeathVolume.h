#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "DeathVolume.generated.h"

class UBoxComponent;

/**
 * Invisible box volume. When the player's pawn overlaps it, the pawn's
 * Blueprint function named DeathFunctionName (default "Death") is called.
 */
UCLASS(Blueprintable)
class INTROUNREALPROJECT_API ADeathVolume : public AActor
{
	GENERATED_BODY()

public:
	ADeathVolume();

protected:
	virtual void BeginPlay() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Death Volume")
	TObjectPtr<UBoxComponent> Box;

	/** Name of the function to call on the player (e.g. the Death function in BP_ThirdPersonCharacter). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Death Volume")
	FName DeathFunctionName = TEXT("Death");

	UFUNCTION()
	void OnBoxBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);
};
