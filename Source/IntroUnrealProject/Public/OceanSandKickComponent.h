#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OceanSandKickComponent.generated.h"

class USkeletalMeshComponent;
class UProceduralMeshComponent;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class AProceduralOceanWorld;

/**
 * Sand kicked up by the player's feet. Walking or running on sand, each foot flicks a spray of grains back as it pushes
 * off and splashes a few out sideways as it lands (a jump's landing throws a ring of them); they fly, fall, bounce once
 * off the ground, skid to a stop, lie a moment and settle back into the sand. Wet sand (at the water's edge, after rain)
 * throws fewer, slower grains, more of them in clumps, and they don't bounce.
 *
 * It is an approximation: real sand is millions of grains, each half a millimetre, knocking into one another and into
 * the uneven ground, and simulating that grain by grain is far beyond a game's budget. Here every grain is worked out on
 * its own, on the graphics card (M_OW_SandGrains), from where and when its kick was: a throw, gravity, one bounce off a
 * flat plane through the footprint (the ground there), friction, rest. That costs next to nothing; what it leaves out
 * is grains hitting each other, the player's legs, or bumps in the ground, and the grains are drawn about 3 mm across
 * (several times real sand) so that a few thousand of them read as a spray from the camera.
 *
 * The CPU's part: watching his feet (the balls of the feet coming up off the ground and coming down again), what is
 * underfoot (the world generator's sand cover, not on a pier or in the sea), and handing each kick to one of NumKicks
 * mesh sections, each a few hundred grains with its own material instance.
 */
UCLASS(ClassGroup = (OceanWorld))
class INTROUNREALPROJECT_API UOceanSandKickComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UOceanSandKickComponent();

	/** Watches the feet of this mesh (a mannequin-skeleton character's) from now on. */
	void Watch(USkeletalMeshComponent* InMesh);

	UPROPERTY(EditAnywhere, Category = "Sand")
	TSoftObjectPtr<UMaterialInterface> GrainMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/OceanWorld/Materials/M_OW_SandGrains.M_OW_SandGrains")));

	/** The most grains one kick throws (a running foot pushing off in dry sand). */
	UPROPERTY(EditAnywhere, Category = "Sand", meta = (ClampMin = "16", ClampMax = "2048"))
	int32 GrainsPerKick = 320;

	/** How big the grains are drawn (cm). */
	UPROPERTY(EditAnywhere, Category = "Sand", meta = (ClampMin = "0.05", ClampMax = "2"))
	float GrainSizeCm = 0.35f;

	/** Kicks so far, grains thrown so far, and 0..1 how sandy the ground underfoot is. */
	int32 GetKicks() const { return Kicks; }
	int32 GetGrainsThrown() const { return GrainsThrown; }
	float GetSandHere() const { return SandHere; }

	/** How many kicks can be in the air (or settling) at once. */
	static constexpr int32 NumKicks = 16;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	struct FFoot
	{
		FName Ball;
		bool bDown = true;
	};
	/** What is underfoot: sand, its colour, the ground's height and slope, how wet it is. */
	void SampleGround(const AProceduralOceanWorld* OceanWorld, const FVector& At);
	/** Throws a kick of grains: from At (on the ground), along Velocity (cm/s), off ground of that Normal; Share of
	 *  GrainsPerKick, Spread how widely they scatter round Velocity (0..1). */
	void Kick(const FVector& At, const FVector& Velocity, const FVector& Normal, float Share, float Spread);
	void CreateMesh();
	/** Puts kick Slot's values on its section's material instance (where it was, from the mesh's anchor). */
	void SendKick(int32 Slot);

	TWeakObjectPtr<USkeletalMeshComponent> Mesh;
	TWeakObjectPtr<AProceduralOceanWorld> OceanWorldRef;
	FFoot Feet[2];
	double Clock = 0.0;
	FVector Anchor = FVector::ZeroVector;

	// Underfoot
	float SandHere = 0.f, WetHere = 0.f;
	FLinearColor SandColour = FLinearColor(0.67f, 0.51f, 0.26f);
	double GroundZ = 0.0, WaterZ = -1e9;
	FVector LastSampleAt = FVector(1e30);
	float SampleWait = 0.f;
	bool bWasFalling = false;
	float FallSpeed = 0.f;

	// The kicks
	struct FKick
	{
		FVector At = FVector::ZeroVector;
		FVector Velocity = FVector::ZeroVector;
		FVector Normal = FVector::UpVector;
		float Born = -100.f;
		float Share = 0.f;
		float Spread = 0.f;
		float Wet = 0.f;
	};
	FKick Slots[NumKicks];
	int32 NextSlot = 0;
	int32 Kicks = 0;
	int32 GrainsThrown = 0;
	bool bMeshFailed = false;

	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Grains;
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMaterialInstanceDynamic>> MIDs;
};
