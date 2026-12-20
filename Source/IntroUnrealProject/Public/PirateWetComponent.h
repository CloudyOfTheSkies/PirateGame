#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "PirateWetComponent.generated.h"

class USkeletalMeshComponent;
class AProceduralOceanWorld;

/**
 * Wet clothes. The rain soaks into the pirate's clothes (wettest first where it hits: the hat, the shoulders, whatever
 * faces the sky; then the rest, in blotches), and the sea soaks them up to the line it reached on him (a wade wets the
 * boots and the knees, a swim all but the hat). They dry again over a quarter of an hour or so, much faster in sunshine,
 * wind and warmth, slower on a grey, damp day; a roof or a deck overhead keeps the rain off.
 *
 * What it works out goes to his material (M_OW_PirateBlender, and the beard's) as custom primitive data 28..35: seven
 * bands up his body, 28 cm each by the height on him as he was made, of how soaked the sea left them, and how much rain
 * has soaked in. The material darkens the cloth (and makes it, the leather and the skin a little glossy) by those.
 */
UCLASS(ClassGroup = (OceanWorld))
class INTROUNREALPROJECT_API UPirateWetComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UPirateWetComponent();

	/** Wets the clothes on this mesh from now on (the player's: it reads the ocean world's weather and sea). */
	void Watch(USkeletalMeshComponent* InMesh);

	/** Seconds of heavy rain it takes to soak through. */
	UPROPERTY(EditAnywhere, Category = "Wet", meta = (ClampMin = "5"))
	float SoakSeconds = 70.f;

	/** Seconds soaked clothes take to dry on a still, grey, cool day (sun, wind and warmth make it much quicker). */
	UPROPERTY(EditAnywhere, Category = "Wet", meta = (ClampMin = "10"))
	float DrySeconds = 1500.f;

	/** 0..1 how wet his clothes are, all told (for the captain's log). */
	float GetWetness() const;
	/** How much rain has soaked in (0..1.35), and the highest line (cm up his body) the sea soaked him to. */
	float GetRainSoak() const { return RainSoak; }
	float GetSeaLineCm() const;
	/** Seconds to dry from soaked, as it is now (sun, wind, warmth). */
	float GetDryingSeconds() const { return LastDrySeconds; }

	/** Soaks him at once: Rain (0..1.35) and the sea up to LineCm on his body (0: not). */
	void SetWet(float Rain, float LineCm);

	static constexpr int32 NumBands = 7;
	static constexpr float BandCm = 28.f;

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	/** How far up his body (cm, as he was made) the sea reaches now: -1 not in it, up to 200 all of him. */
	float WaterLineNow(const AProceduralOceanWorld* OceanWorld, USkeletalMeshComponent* M) const;
	/** The test run (-OceanWorldRainWetTest): walk on sand, stand in the rain, swim, dry; logged. */
	void TickTest(AProceduralOceanWorld* OceanWorld, float DeltaTime);

	TWeakObjectPtr<USkeletalMeshComponent> Mesh;
	TWeakObjectPtr<AProceduralOceanWorld> OceanWorldRef;
	float Bands[NumBands] = {};
	float RainSoak = 0.f;
	/** 0..1 how much a roof, a deck or a canopy overhead keeps the rain off (looked for now and then). */
	float Shelter = 0.f;
	float ShelterCheck = 0.f;
	float LastDrySeconds = 0.f;
	float LogClock = 0.f;
	/** The bones up his body, from the feet, with their heights on him as he was made (cm). */
	TArray<TPair<FName, float>> Chain;

	// The test run's state.
	float TestClock = 0.f;
	int32 TestPhase = -1;
};
