#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "QuicksandComponent.generated.h"

class AProceduralOceanWorld;

/**
 * Added to the player's character by AProceduralOceanWorld. Step into a desert quicksand pit and you start to
 * sink: slowly while you keep still, faster while you thrash about. While the sand is below your waist you can
 * wade out at the edge, and tapping Space pulls you up a little. Once your head goes under you have a few
 * seconds of breath, then you suffocate (the character's Death event) and the level restarts.
 */
UCLASS(ClassGroup = (OceanWorld), meta = (BlueprintSpawnableComponent))
class INTROUNREALPROJECT_API UQuicksandComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UQuicksandComponent();

	/** The world that knows where the quicksand is. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quicksand")
	TObjectPtr<AProceduralOceanWorld> OceanWorld;

	/** How fast you sink while keeping still (cm/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quicksand")
	float SinkSpeed = 12.f;

	/** How fast you sink while moving about (cm/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quicksand")
	float StruggleSinkSpeed = 22.f;

	/** Top walking speed through the sand (cm/s). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quicksand")
	float WadeSpeed = 70.f;

	/** How far one press of jump pulls you up (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quicksand")
	float JumpLift = 8.f;

	/** Deeper than this (cm) you can no longer wade out at the edge. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quicksand")
	float EscapeDepth = 95.f;

	/** Seconds you can hold your breath once your head is under. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quicksand")
	float BreathSeconds = 3.f;

	/** Seconds after suffocating before the level restarts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Quicksand")
	float RestartDelay = 5.f;

	/** True while stuck in quicksand (or dead in it). */
	UFUNCTION(BlueprintPure, Category = "Quicksand")
	bool IsInQuicksand() const { return bIn || bDead; }

	/** How far the feet are below the sand (cm). */
	UFUNCTION(BlueprintPure, Category = "Quicksand")
	float GetDepth() const { return Depth; }

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	void Enter();
	void Leave(bool bClimbOut);
	void Suffocate();

	bool bIn = false;
	bool bDead = false;
	int32 TestShot = 0;
	float Depth = 0.f;
	float Breath = 0.f;
	double DeathTime = 0.0;
	float SavedMaxFlySpeed = 0.f;
	float SavedBrakingFlying = 0.f;
	bool bSavedArmCollision = true;
	TEnumAsByte<ECollisionResponse> SavedWorldStatic = ECR_Block;
	TEnumAsByte<ECollisionResponse> SavedWorldDynamic = ECR_Block;
};
