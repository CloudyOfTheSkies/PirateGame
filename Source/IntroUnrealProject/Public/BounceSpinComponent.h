#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "BounceSpinComponent.generated.h"

class UStaticMeshComponent;

/**
 * Spins its owner around a world axis (X by default). When the owner's bar mesh
 * would hit world geometry (e.g. a platform), the spin reverses so it bounces back.
 * Add it to a BP_obstacle instance and set that obstacle's own Speed to 0.
 */
UCLASS(ClassGroup = (Custom), meta = (BlueprintSpawnableComponent))
class INTROUNREALPROJECT_API UBounceSpinComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBounceSpinComponent();

	/** Spin speed in degrees per second. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounce Spin")
	float DegreesPerSecond = 90.f;

	/** World-space axis to spin around. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounce Spin")
	FVector RotationAxis = FVector(1.f, 0.f, 0.f);

	/** Start spinning in the reverse direction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounce Spin")
	bool bStartReversed = false;

	/** Shift the bar mesh so one end sits on the actor's pivot, making it swing from that end. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Bounce Spin")
	bool bPivotAtEnd = false;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual void OnRegister() override;
	virtual void BeginPlay() override;

private:
	/** Finds the bar mesh and caches its long axis, half length and radius. Returns false if none. */
	bool CacheBar();
	void ApplyPivot();
	bool WouldHitWorld(const FQuat& NewActorRotation) const;

	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> Bar;

	FVector LocalLongAxis = FVector::UpVector; // bar's long axis in actor space
	float HalfLength = 0.f;
	float Radius = 0.f;
	float Direction = 1.f;

	/** Degrees the bar must swing away after a bounce before collision is checked again. */
	static constexpr float BounceClearDegrees = 8.f;
	float DegreesSinceBounce = BounceClearDegrees;
};
