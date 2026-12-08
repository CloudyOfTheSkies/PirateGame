#include "BounceSpinComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

UBounceSpinComponent::UBounceSpinComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UBounceSpinComponent::OnRegister()
{
	Super::OnRegister();
	// Runs in the editor too, so the moved pivot is visible while placing the obstacle.
	if (CacheBar())
	{
		ApplyPivot();
	}
}

void UBounceSpinComponent::BeginPlay()
{
	Super::BeginPlay();
	Direction = bStartReversed ? -1.f : 1.f;

	if (!CacheBar())
	{
		UE_LOG(LogTemp, Warning, TEXT("BounceSpin: %s has no static mesh to collide with"), *GetNameSafe(GetOwner()));
		return;
	}
	ApplyPivot();
}

void UBounceSpinComponent::ApplyPivot()
{
	if (bPivotAtEnd && Bar)
	{
		// Move the mesh (and anything attached to it, like the kill capsule) so its end is at the pivot.
		Bar->SetRelativeLocation(LocalLongAxis * HalfLength);
	}
}

bool UBounceSpinComponent::CacheBar()
{
	AActor* Owner = GetOwner();
	Bar = Owner ? Owner->FindComponentByClass<UStaticMeshComponent>() : nullptr;
	if (!Bar || !Bar->GetStaticMesh())
	{
		Bar = nullptr;
		return false;
	}

	// Work out the bar's long axis, half length and radius in actor space.
	const FVector Extent = Bar->GetStaticMesh()->GetBoundingBox().GetExtent() * Bar->GetRelativeScale3D().GetAbs();
	int32 LongIdx = 0;
	for (int32 i = 1; i < 3; ++i)
	{
		if (Extent[i] > Extent[LongIdx]) { LongIdx = i; }
	}
	FVector MeshAxis = FVector::ZeroVector;
	MeshAxis[LongIdx] = 1.f;
	LocalLongAxis = Bar->GetRelativeRotation().RotateVector(MeshAxis);
	HalfLength = Extent[LongIdx];
	Radius = FMath::Max(Extent[(LongIdx + 1) % 3], Extent[(LongIdx + 2) % 3]);
	return true;
}

bool UBounceSpinComponent::WouldHitWorld(const FQuat& NewActorRotation) const
{
	AActor* Owner = GetOwner();
	// Where the bar's middle will be after this step (the mesh may be offset from the pivot).
	const FVector Center = Owner->GetActorLocation() + NewActorRotation.RotateVector(Bar->GetRelativeLocation());
	const FVector Axis = NewActorRotation.RotateVector(LocalLongAxis);
	const float Reach = FMath::Max(HalfLength - Radius, 0.f);

	FCollisionQueryParams Params(SCENE_QUERY_STAT(BounceSpin), false, Owner);
	const FCollisionObjectQueryParams Objects(ECC_WorldStatic);
	const FCollisionShape Sphere = FCollisionShape::MakeSphere(Radius);

	// Sweep a sphere from the middle out to each end of the bar (approximates the cylinder).
	for (const float Side : { 1.f, -1.f })
	{
		FHitResult Hit;
		if (GetWorld()->SweepSingleByObjectType(Hit, Center, Center + Axis * Reach * Side, FQuat::Identity, Objects, Sphere, Params))
		{
			UE_LOG(LogTemp, Verbose, TEXT("BounceSpin: %s bounced off %s"), *GetNameSafe(Owner), *GetNameSafe(Hit.GetActor()));
			return true;
		}
	}
	return false;
}

void UBounceSpinComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	AActor* Owner = GetOwner();
	if (!Owner || !Bar || RotationAxis.IsNearlyZero())
	{
		return;
	}

	const float StepDegrees = DegreesPerSecond * DeltaTime;
	const FQuat Step(RotationAxis.GetSafeNormal(), FMath::DegreesToRadians(StepDegrees * Direction));
	const FQuat NewRotation = Step * Owner->GetActorQuat();

	// Right after a bounce the bar is still touching what it hit, so let it swing
	// clear for a few degrees before checking again (otherwise it sticks).
	if (DegreesSinceBounce < BounceClearDegrees)
	{
		DegreesSinceBounce += StepDegrees;
	}
	else if (WouldHitWorld(NewRotation))
	{
		Direction = -Direction; // bounce off the platform
		DegreesSinceBounce = 0.f;
		return;
	}
	Owner->SetActorRotation(NewRotation);
}
