#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "WinVolume.generated.h"

class UBoxComponent;
class UUserWidget;

/**
 * Box trigger placed over the finish. When the player enters it, the win screen
 * widget is shown (once), the mouse cursor appears and input switches to the UI.
 */
UCLASS(Blueprintable)
class INTROUNREALPROJECT_API AWinVolume : public AActor
{
	GENERATED_BODY()

public:
	AWinVolume();

protected:
	virtual void BeginPlay() override;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Win Volume")
	TObjectPtr<UBoxComponent> Box;

	/** Widget shown when the player reaches the finish. Defaults to /Game/UI/WBP_WinScreen. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Win Volume")
	TSubclassOf<UUserWidget> WinWidgetClass;

	/** The win screen once it has been shown. */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "Win Volume")
	TObjectPtr<UUserWidget> WinWidget;

	UFUNCTION()
	void OnBoxBeginOverlap(UPrimitiveComponent* OverlappedComponent, AActor* OtherActor,
		UPrimitiveComponent* OtherComp, int32 OtherBodyIndex, bool bFromSweep, const FHitResult& SweepResult);

	/** Shows the win screen if Actor is the player's pawn (only once). */
	void TryWin(AActor* Actor);

	/** Catches a player who starts play already standing inside the volume. */
	void CheckPlayerAlreadyInside();
};
