#include "QuicksandComponent.h"

#include "ProceduralOceanWorld.h"
#include "OceanExplorerComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

UQuicksandComponent::UQuicksandComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostPhysics;
}

void UQuicksandComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	if (bIn)
	{
		Leave(false);
	}
	Super::EndPlay(Reason);
}

void UQuicksandComponent::Enter()
{
	ACharacter* Char = Cast<ACharacter>(GetOwner());
	UCharacterMovementComponent* Move = Char->GetCharacterMovement();
	bIn = true;
	Depth = 0.f;
	Breath = BreathSeconds;
	// Flying = no gravity and no floor checks: the sand holds you and this component decides your height.
	SavedMaxFlySpeed = Move->MaxFlySpeed;
	SavedBrakingFlying = Move->BrakingDecelerationFlying;
	Move->MaxFlySpeed = WadeSpeed;
	Move->BrakingDecelerationFlying = 2000.f;
	Move->Velocity = FVector::ZeroVector;
	Move->SetMovementMode(MOVE_Flying);
	// Let the capsule sink into the ground (the terrain, rocks and plants are all world static).
	if (UCapsuleComponent* Capsule = Char->GetCapsuleComponent())
	{
		SavedWorldStatic = Capsule->GetCollisionResponseToChannel(ECC_WorldStatic);
		SavedWorldDynamic = Capsule->GetCollisionResponseToChannel(ECC_WorldDynamic);
		Capsule->SetCollisionResponseToChannel(ECC_WorldStatic, ECR_Ignore);
		Capsule->SetCollisionResponseToChannel(ECC_WorldDynamic, ECR_Ignore);
	}
	// The camera arm would otherwise pull the camera into the sand with you.
	if (USpringArmComponent* Arm = Char->FindComponentByClass<USpringArmComponent>())
	{
		bSavedArmCollision = Arm->bDoCollisionTest;
		Arm->bDoCollisionTest = false;
	}
	UE_LOG(LogTemp, Display, TEXT("Quicksand: %s stepped into quicksand at %s"), *Char->GetName(), *Char->GetActorLocation().ToString());
}

void UQuicksandComponent::Leave(bool bClimbOut)
{
	bIn = false;
	ACharacter* Char = Cast<ACharacter>(GetOwner());
	if (!Char)
	{
		return;
	}
	UCharacterMovementComponent* Move = Char->GetCharacterMovement();
	if (UCapsuleComponent* Capsule = Char->GetCapsuleComponent())
	{
		Capsule->SetCollisionResponseToChannel(ECC_WorldStatic, SavedWorldStatic);
		Capsule->SetCollisionResponseToChannel(ECC_WorldDynamic, SavedWorldDynamic);
	}
	if (USpringArmComponent* Arm = Char->FindComponentByClass<USpringArmComponent>())
	{
		Arm->bDoCollisionTest = bSavedArmCollision;
	}
	if (Move)
	{
		Move->MaxFlySpeed = SavedMaxFlySpeed;
		Move->BrakingDecelerationFlying = SavedBrakingFlying;
		if (bClimbOut && Move->MovementMode == MOVE_Flying)
		{
			Move->SetMovementMode(MOVE_Falling);
		}
	}
	if (bClimbOut && OceanWorld && OceanWorld->GetGenerator())
	{
		const FVector Loc = Char->GetActorLocation();
		const float HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
		const double Ground = OceanWorld->GetGenerator()->GetHeight(Loc.X, Loc.Y);
		Char->SetActorLocation(FVector(Loc.X, Loc.Y, Ground + HalfHeight + 5.0), false, nullptr, ETeleportType::TeleportPhysics);
		UE_LOG(LogTemp, Display, TEXT("Quicksand: climbed out at %s"), *Loc.ToString());
	}
	Depth = 0.f;
}

void UQuicksandComponent::Suffocate()
{
	ACharacter* Char = Cast<ACharacter>(GetOwner());
	bDead = true;
	DeathTime = FPlatformTime::Seconds();
	UE_LOG(LogTemp, Display, TEXT("Quicksand: %s suffocated"), *Char->GetName());
	if (APlayerController* PC = Cast<APlayerController>(Char->GetController()))
	{
		Char->DisableInput(PC);
	}
	// The character's own death (it goes limp); the body stays held in the sand.
	if (UFunction* DeathFunc = Char->FindFunction(TEXT("Death")))
	{
		TArray<uint8> Params;
		Params.SetNumZeroed(DeathFunc->ParmsSize);
		Char->ProcessEvent(DeathFunc, Params.Num() > 0 ? Params.GetData() : nullptr);
	}
	if (USkeletalMeshComponent* Mesh = Char->GetMesh())
	{
		Mesh->SetEnableGravity(false);
		Mesh->SetPhysicsLinearVelocity(FVector::ZeroVector, false, NAME_None);
		Mesh->SetLinearDamping(20.f);
	}
}

void UQuicksandComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	ACharacter* Char = Cast<ACharacter>(GetOwner());
	UCharacterMovementComponent* Move = Char ? Char->GetCharacterMovement() : nullptr;
	const FProcWorldGenerator* Gen = OceanWorld ? OceanWorld->GetGenerator() : nullptr;
	if (!Move || !Gen)
	{
		return;
	}

	if (bDead)
	{
		if (OceanWorld)
		{
			OceanWorld->ShowMessage(TEXT("You suffocated in the quicksand."), EOceanMessage::Danger, 0.f, int32(0x5A4D0001));
		}
		else if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(int32(0x5A4D0001), 0.f, FColor::Red, TEXT("You suffocated in the quicksand."), true, FVector2D(2.f, 2.f));
		}
		if (FPlatformTime::Seconds() - DeathTime > RestartDelay)
		{
			bDead = false;
			if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldQuicksandTest")))
			{
				UE_LOG(LogTemp, Display, TEXT("Quicksand test finished"));
				UKismetSystemLibrary::QuitGame(this, nullptr, EQuitPreference::Quit, false);
				return;
			}
			if (OceanWorld)
			{
				OceanWorld->RestartWorld(OceanWorld->World.Seed); // same world, back on the beach
			}
			else
			{
				UGameplayStatics::OpenLevel(this, FName(*UGameplayStatics::GetCurrentLevelName(this)));
			}
		}
		return;
	}

	const FVector Loc = Char->GetActorLocation();
	const float HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
	const UOceanExplorerComponent* Explorer = Char->FindComponentByClass<UOceanExplorerComponent>();
	const bool bExplorerFlying = Explorer && Explorer->IsFlying();
	const float Q = Gen->GetQuicksand(Loc.X, Loc.Y);
	const double Surface = Gen->GetHeight(Loc.X, Loc.Y);

	if (!bIn)
	{
		if (Q > 0.5f && !bExplorerFlying && Move->IsMovingOnGround() && Loc.Z - HalfHeight < Surface + 40.0)
		{
			Enter();
		}
		return;
	}
	if (bExplorerFlying)
	{
		Leave(false); // the fly toggle lifts you straight out
		return;
	}

	APlayerController* PC = Cast<APlayerController>(Char->GetController());
	const bool bMoving = Move->Velocity.SizeSquared2D() > 100.f;
	Depth += (bMoving ? StruggleSinkSpeed : SinkSpeed) * DeltaTime;
	if (PC && (PC->WasInputKeyJustPressed(EKeys::SpaceBar) || PC->WasInputKeyJustPressed(EKeys::Gamepad_FaceButton_Bottom)))
	{
		Depth = FMath::Max(Depth - JumpLift, 0.f);
	}
	// Wading out over the edge works only while the sand is still below your waist.
	FVector NewLoc = Loc;
	if (Q < 0.3f)
	{
		if (Depth < EscapeDepth)
		{
			Leave(true);
			return;
		}
		// Too deep: the sand holds you in place.
		NewLoc = Loc - Move->Velocity * DeltaTime;
		Move->Velocity = FVector::ZeroVector;
	}
	const float Full = HalfHeight * 2.f;
	Depth = FMath::Min(Depth, Full + 60.f);
	NewLoc.Z = Gen->GetHeight(NewLoc.X, NewLoc.Y) - Depth + HalfHeight;
	Char->SetActorLocation(NewLoc, false, nullptr, ETeleportType::TeleportPhysics);
	Move->Velocity.Z = 0.f;
	// Slower the deeper you are.
	Move->MaxFlySpeed = WadeSpeed * FMath::Clamp(1.f - Depth / Full, 0.15f, 1.f);

	const bool bHeadUnder = Depth > Full - 12.f;
	// Test runs (-OceanWorldQuicksandTest) photograph the sinking.
	if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldQuicksandTest")))
	{
		static const float ShotDepths[] = { 40.f, 110.f, 175.f };
		for (int32 i = 0; i < 3; ++i)
		{
			if (TestShot == i && Depth >= ShotDepths[i])
			{
				FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / FString::Printf(TEXT("Screenshots/OceanTour/Q%d_Sinking_%dcm.png"), i, int32(Depth)), true, false);
				UE_LOG(LogTemp, Display, TEXT("Quicksand: sunk %.0f cm, breath %.1f s"), Depth, Breath);
				++TestShot;
			}
		}
	}
	Breath = bHeadUnder ? Breath - DeltaTime : FMath::Min(BreathSeconds, Breath + DeltaTime);
	{
		const FString Msg = bHeadUnder
			? FString::Printf(TEXT("Can't breathe! %.1f s"), FMath::Max(Breath, 0.f))
			: FString::Printf(TEXT("Quicksand! Sunk %d cm. Walk out slowly before it reaches your waist;\ntap SPACE to pull yourself up."), int32(Depth));
		if (OceanWorld)
		{
			OceanWorld->ShowMessage(Msg, bHeadUnder ? EOceanMessage::Danger : EOceanMessage::Warning, 0.f, int32(0x5A4D0001));
		}
		else if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(int32(0x5A4D0001), 0.f, bHeadUnder ? FColor::Red : FColor::Orange, Msg, true, FVector2D(1.4f, 1.4f));
		}
	}
	if (Breath <= 0.f)
	{
		Suffocate();
	}
}
