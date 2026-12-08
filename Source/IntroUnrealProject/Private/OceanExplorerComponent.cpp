#include "OceanExplorerComponent.h"

#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"

UOceanExplorerComponent::UOceanExplorerComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

void UOceanExplorerComponent::BeginPlay()
{
	Super::BeginPlay();
	if (ACharacter* Char = Cast<ACharacter>(GetOwner()))
	{
		if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
		{
			Move->MaxSwimSpeed = SwimSpeed;
			Move->Buoyancy = 0.99f; // nearly neutral: you hang in the water and drift down very slowly
			Move->BrakingDecelerationSwimming = 900.f;
			Move->MaxFlySpeed = FlySpeed;
			Move->BrakingDecelerationFlying = 6000.f;
			Move->GetNavAgentPropertiesRef().bCanSwim = true;
			Move->GetNavAgentPropertiesRef().bCanFly = true;
		}
	}
	HookTickOrder();
}

void UOceanExplorerComponent::HookTickOrder()
{
	// Run after the controller has processed input (which queues the walk input) and before the movement
	// component consumes that input, so it can be redirected in 3D.
	ACharacter* Char = Cast<ACharacter>(GetOwner());
	APlayerController* PC = Char ? Cast<APlayerController>(Char->GetController()) : nullptr;
	if (!PC)
	{
		return;
	}
	PrimaryComponentTick.AddPrerequisite(PC, PC->PrimaryActorTick);
	if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
	{
		Move->PrimaryComponentTick.AddPrerequisite(this, PrimaryComponentTick);
	}
	bHooked = true;
}

void UOceanExplorerComponent::SetFlying(bool bFly)
{
	ACharacter* Char = Cast<ACharacter>(GetOwner());
	UCharacterMovementComponent* Move = Char ? Char->GetCharacterMovement() : nullptr;
	if (!Move)
	{
		return;
	}
	bFlying = bFly;
	if (bFly)
	{
		Move->MaxFlySpeed = FlySpeed;
		Move->SetMovementMode(MOVE_Flying);
	}
	else if (Move->MovementMode == MOVE_Flying)
	{
		Move->SetMovementMode(MOVE_Falling);
	}
}

void UOceanExplorerComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);

	ACharacter* Char = Cast<ACharacter>(GetOwner());
	APlayerController* PC = Char ? Cast<APlayerController>(Char->GetController()) : nullptr;
	UCharacterMovementComponent* Move = Char ? Char->GetCharacterMovement() : nullptr;
	if (!PC || !Move)
	{
		return;
	}
	if (!bHooked)
	{
		HookTickOrder();
	}

	if (PC->WasInputKeyJustPressed(ToggleFlyKey))
	{
		SetFlying(!bFlying);
	}
	if (bFlying && Move->MovementMode != MOVE_Flying)
	{
		bFlying = false; // something else (landing, ragdoll) took over
	}

	const bool bSwimming = Move->MovementMode == MOVE_Swimming;
	if (!bSwimming && !bFlying)
	{
		return;
	}

	// The character's own Move function adds flat (yaw only) input. Tilt the forward part by the camera pitch
	// and add rise/sink from the keys.
	const FVector Input = Char->ConsumeMovementInputVector();
	const FRotator Control = PC->GetControlRotation();
	const FVector Flat = FRotator(0.f, Control.Yaw, 0.f).Vector();
	const double Forward = FVector::DotProduct(Input, Flat);
	const FVector Side = Input - Flat * Forward;
	FVector Desired = Control.Vector() * Forward + Side;

	float Vertical = 0.f;
	Vertical += PC->IsInputKeyDown(RiseKey) || PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Bottom) ? 1.f : 0.f;
	Vertical -= PC->IsInputKeyDown(SinkKey) || PC->IsInputKeyDown(SinkKeyAlt) || PC->IsInputKeyDown(EKeys::Gamepad_FaceButton_Right) ? 1.f : 0.f;
	Desired.Z += Vertical;

	if (!Desired.IsNearlyZero())
	{
		Char->AddMovementInput(Desired.GetClampedToMaxSize(1.0), 1.f, true);
	}
}
