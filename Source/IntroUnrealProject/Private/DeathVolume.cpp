#include "DeathVolume.h"
#include "Components/BoxComponent.h"
#include "GameFramework/Pawn.h"

ADeathVolume::ADeathVolume()
{
	PrimaryActorTick.bCanEverTick = false;

	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Box"));
	RootComponent = Box;
	Box->SetBoxExtent(FVector(200.f, 200.f, 100.f));
	Box->SetCollisionProfileName(TEXT("Trigger")); // overlaps pawns, blocks nothing
	Box->SetGenerateOverlapEvents(true);
	Box->ShapeColor = FColor::Red;
	Box->SetHiddenInGame(true);
}

void ADeathVolume::BeginPlay()
{
	Super::BeginPlay();
	Box->OnComponentBeginOverlap.AddDynamic(this, &ADeathVolume::OnBoxBeginOverlap);
}

void ADeathVolume::OnBoxBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	APawn* Pawn = Cast<APawn>(OtherActor);
	if (!Pawn || !Pawn->IsPlayerControlled())
	{
		return;
	}

	UFunction* DeathFunc = Pawn->FindFunction(DeathFunctionName);
	if (!DeathFunc)
	{
		UE_LOG(LogTemp, Warning, TEXT("DeathVolume: %s has no function named %s"), *Pawn->GetName(), *DeathFunctionName.ToString());
		return;
	}

	// Zeroed parameter buffer so this works even if the function has inputs.
	TArray<uint8> Params;
	Params.SetNumZeroed(DeathFunc->ParmsSize);
	Pawn->ProcessEvent(DeathFunc, Params.Num() > 0 ? Params.GetData() : nullptr);
}
