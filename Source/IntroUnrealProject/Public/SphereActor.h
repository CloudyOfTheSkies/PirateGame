#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "SphereActor.generated.h"

class UStaticMeshComponent;

/** Simple test actor: a single static mesh component showing the engine's basic sphere. */
UCLASS(Blueprintable)
class INTROUNREALPROJECT_API ASphereActor : public AActor
{
	GENERATED_BODY()

public:
	ASphereActor();

protected:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "Sphere")
	TObjectPtr<UStaticMeshComponent> SphereMesh;
};
