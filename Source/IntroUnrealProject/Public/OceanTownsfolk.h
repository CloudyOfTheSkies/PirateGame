#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "PirateLook.h"
#include "OceanTownsfolk.generated.h"

/**
 * One of a settlement's people: the player's pirate model in clothes of its own, strolling up and down its lanes with
 * the player's walking animation, stopping now and then. AProceduralOceanWorld brings a few out in the settlement the
 * player is in and takes them away again when the player leaves. They cannot be placed in a level.
 */
UCLASS(NotPlaceable, Transient)
class INTROUNREALPROJECT_API AOceanTownsfolk : public ACharacter
{
	GENERATED_BODY()

public:
	AOceanTownsfolk();

	/**
	 * Dresses them (Mesh, the animation blueprint, the clothes) and gives them the lanes to walk (world cm, on the
	 * ground), starting on lane Start.
	 */
	void Setup(USkeletalMesh* BodyMesh, UClass* AnimClass, const FTransform& MeshOffset, const FPirateLook& Look, const TArray<TPair<FVector, FVector>>& Lanes,
		int32 Start, uint32 Seed);

	/** Which settlement they belong to. */
	uint64 SettlementId = 0;

	virtual void Tick(float DeltaSeconds) override;

private:
	void PickNext();

	TArray<TPair<FVector, FVector>> Paths;
	int32 Lane = 0;
	bool bForward = true;
	FVector Target = FVector::ZeroVector;
	float Pause = 0.f;
	float StuckTime = 0.f;
	FVector LastCheck = FVector::ZeroVector;
	FRandomStream Rand;

	UPROPERTY(Transient)
	TObjectPtr<class UPirateLookComponent> Looks;
};
