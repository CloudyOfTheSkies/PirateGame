#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PirateCreaseComponent.generated.h"

class USkeletalMeshComponent;

/**
 * Creases the pirate's clothes as he moves. Every frame it reads how far each joint of a mannequin-skeleton mesh is
 * bent (elbows, shoulders, hips, knees, waist) and how lively he is, and hands them to his material (M_OW_PirateBlender)
 * as custom primitive data; the material draws the creases. They deepen where a joint bends, and every movement also
 * shifts the pattern a little, so it never settles the same way twice. Standing still, it holds still. It also swings
 * the hairs of his beard (M_OW_PirateBeard) behind the movements of his head, and lets the wind at them.
 */
UCLASS(ClassGroup = (OceanWorld))
class INTROUNREALPROJECT_API UPirateCreaseComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UPirateCreaseComponent();

	/** Creases the clothes on this mesh from now on. */
	void Watch(USkeletalMeshComponent* Mesh);

	/** How deep moving creases the clothes (0: only the resting creases). */
	UPROPERTY(EditAnywhere, Category = "Creases", meta = (ClampMin = "0", ClampMax = "2"))
	float Strength = 1.f;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	enum EZone { ElbowL, ElbowR, ShoulderL, ShoulderR, HipL, HipR, KneeL, KneeR, Twist, Bend, NumZones };

	struct FWatched
	{
		TWeakObjectPtr<USkeletalMeshComponent> Mesh;
		float Amount[NumZones] = {}; // how bent, smoothed
		float Phase[NumZones] = {};  // where the crease pattern is; only movement changes it
		float Energy = 0.f;          // 0 standing still .. 1 running
		float BodyPhase = 0.f;
		FVector Head = FVector::ZeroVector, HeadVelocity = FVector::ZeroVector; // where his head was, and how fast it moved
		FVector Sway = FVector::ZeroVector, SwayVelocity = FVector::ZeroVector; // how far the tips of the beard hang back (cm)
		bool bStarted = false;
	};
	void Update(FWatched& W, USkeletalMeshComponent* Mesh, float DeltaTime) const;
	void SwingBeard(FWatched& W, USkeletalMeshComponent* Mesh, float DeltaTime) const;

	TArray<FWatched> Watched;
};
