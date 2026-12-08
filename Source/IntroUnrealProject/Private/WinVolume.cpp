#include "WinVolume.h"
#include "Blueprint/UserWidget.h"
#include "Components/BoxComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "TimerManager.h"
#include "GameFramework/PlayerController.h"
#include "UObject/ConstructorHelpers.h"

AWinVolume::AWinVolume()
{
	PrimaryActorTick.bCanEverTick = false;

	Box = CreateDefaultSubobject<UBoxComponent>(TEXT("Box"));
	RootComponent = Box;
	Box->SetBoxExtent(FVector(500.f, 600.f, 150.f));
	Box->SetCollisionProfileName(TEXT("Trigger")); // overlaps pawns, blocks nothing
	Box->SetGenerateOverlapEvents(true);
	Box->ShapeColor = FColor::Green;
	Box->SetHiddenInGame(true);

	static ConstructorHelpers::FClassFinder<UUserWidget> DefaultWidget(TEXT("/Game/UI/WBP_WinScreen"));
	if (DefaultWidget.Succeeded())
	{
		WinWidgetClass = DefaultWidget.Class;
	}
}

void AWinVolume::BeginPlay()
{
	Super::BeginPlay();
	Box->OnComponentBeginOverlap.AddDynamic(this, &AWinVolume::OnBoxBeginOverlap);

	// The player is spawned before level actors start play, so someone starting inside the volume
	// (e.g. "Play from here" on the finish) never sends a begin-overlap we could hear, and overlap
	// lists aren't filled in yet either. One frame later, check by position instead.
	GetWorldTimerManager().SetTimerForNextTick(this, &AWinVolume::CheckPlayerAlreadyInside);
}

void AWinVolume::CheckPlayerAlreadyInside()
{
	const APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn)
	{
		return;
	}
	const FVector Local = Box->GetComponentTransform().InverseTransformPosition(Pawn->GetActorLocation());
	const FVector Extent = Box->GetUnscaledBoxExtent();
	if (FMath::Abs(Local.X) <= Extent.X && FMath::Abs(Local.Y) <= Extent.Y && FMath::Abs(Local.Z) <= Extent.Z)
	{
		TryWin(Pawn);
	}
}

void AWinVolume::OnBoxBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
	UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult)
{
	TryWin(OtherActor);
}

void AWinVolume::TryWin(AActor* Actor)
{
	APawn* Pawn = Cast<APawn>(Actor);
	APlayerController* PC = Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr;
	if (!PC || WinWidget || !WinWidgetClass)
	{
		return; // not the player, already won, or no widget set
	}

	WinWidget = CreateWidget<UUserWidget>(PC, WinWidgetClass);
	if (!WinWidget)
	{
		return;
	}
	WinWidget->AddToViewport(10);

	// Stop the character and hand control to the menu.
	Pawn->DisableInput(PC);
	PC->SetShowMouseCursor(true);
	FInputModeUIOnly InputMode;
	InputMode.SetWidgetToFocus(WinWidget->TakeWidget());
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PC->SetInputMode(InputMode);
}
