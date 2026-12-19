#include "OceanTownsfolk.h"

#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

AOceanTownsfolk::AOceanTownsfolk()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = 0.f;
	AutoPossessAI = EAutoPossessAI::Disabled;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	bUseControllerRotationYaw = false;
	GetCapsuleComponent()->InitCapsuleSize(36.f, 92.f);
	UCharacterMovementComponent* Move = GetCharacterMovement();
	// No controller: they steer themselves (AddMovementInput each frame), so the movement runs without one.
	Move->bRunPhysicsWithNoController = true;
	Move->bOrientRotationToMovement = true;
	Move->RotationRate = FRotator(0.f, 300.f, 0.f);
	Move->MaxWalkSpeed = 140.f;
	Move->MaxAcceleration = 600.f;
	Move->BrakingDecelerationWalking = 600.f;
	Move->bUseRVOAvoidance = false;
	Move->SetCanEverAffectNavigation(false);
	GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	GetMesh()->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
}

void AOceanTownsfolk::Setup(USkeletalMesh* BodyMesh, UClass* AnimClass, const FTransform& MeshOffset, const FPirateLook& Look,
	const TArray<TPair<FVector, FVector>>& Lanes, int32 Start, uint32 Seed)
{
	Rand.Initialize(int32(Seed));
	Paths = Lanes;
	Lane = Paths.IsValidIndex(Start) ? Start : 0;
	bForward = Rand.FRand() < 0.5f;
	USkeletalMeshComponent* Body = GetMesh();
	Body->SetRelativeTransform(MeshOffset);
	Body->SetSkeletalMesh(BodyMesh, true);
	// (No cloth for the townsfolk: their coats hang as they were made. Cheaper, and nobody looks that closely.)
	Body->bDisableClothSimulation = true;
	if (AnimClass)
	{
		Body->SetAnimationMode(EAnimationMode::AnimationBlueprint);
		Body->SetAnimInstanceClass(AnimClass);
	}
	Looks = NewObject<UPirateLookComponent>(this, TEXT("PirateLook"), RF_Transient);
	Looks->RegisterComponent();
	Looks->Watch(Body);
	Looks->SetLook(Look, true);
	GetCharacterMovement()->MaxWalkSpeed = Rand.FRandRange(110.f, 165.f);
	Pause = Rand.FRandRange(0.f, 3.f);
	if (Paths.IsValidIndex(Lane))
	{
		Target = bForward ? Paths[Lane].Value : Paths[Lane].Key;
	}
	LastCheck = GetActorLocation();
}

void AOceanTownsfolk::PickNext()
{
	if (Paths.Num() == 0)
	{
		return;
	}
	const FVector End = bForward ? Paths[Lane].Value : Paths[Lane].Key;
	// Another lane from this end, or back the way they came.
	TArray<TPair<int32, bool>> Ways;
	for (int32 i = 0; i < Paths.Num(); ++i)
	{
		if (i == Lane)
		{
			continue;
		}
		// (Lanes cross more often than they share ends: a lane passing within a few metres counts.)
		const FVector A = Paths[i].Key, B = Paths[i].Value;
		const FVector Near = FMath::ClosestPointOnSegment(End, A, B);
		if (FVector::Dist2D(Near, End) < 600.0)
		{
			Ways.Add(TPair<int32, bool>(i, true));
			Ways.Add(TPair<int32, bool>(i, false));
		}
	}
	if (Ways.Num() > 0 && Rand.FRand() < 0.75f)
	{
		const TPair<int32, bool>& W = Ways[Rand.RandRange(0, Ways.Num() - 1)];
		Lane = W.Key;
		bForward = W.Value;
	}
	else
	{
		bForward = !bForward;
	}
	Target = bForward ? Paths[Lane].Value : Paths[Lane].Key;
	// Somewhere along it, not always to its very end.
	const FVector From = bForward ? Paths[Lane].Key : Paths[Lane].Value;
	Target = FMath::Lerp(From, Target, Rand.FRandRange(0.45f, 1.f));
	if (Rand.FRand() < 0.35f)
	{
		Pause = Rand.FRandRange(2.f, 7.f);
	}
}

void AOceanTownsfolk::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (Paths.Num() == 0)
	{
		return;
	}
	if (Pause > 0.f)
	{
		Pause -= DeltaSeconds;
		LastCheck = GetActorLocation();
		StuckTime = 0.f;
		return;
	}
	const FVector Here = GetActorLocation();
	FVector To = Target - Here;
	To.Z = 0.0;
	if (To.SizeSquared() < 90.0 * 90.0)
	{
		PickNext();
		return;
	}
	AddMovementInput(To.GetSafeNormal(), 1.f);
	// Stuck against something (a cart, another walker, a wall): turn round.
	StuckTime += DeltaSeconds;
	if (StuckTime > 2.5f)
	{
		if (FVector::Dist2D(Here, LastCheck) < 40.0)
		{
			bForward = !bForward;
			Target = bForward ? Paths[Lane].Value : Paths[Lane].Key;
		}
		StuckTime = 0.f;
		LastCheck = Here;
	}
}
