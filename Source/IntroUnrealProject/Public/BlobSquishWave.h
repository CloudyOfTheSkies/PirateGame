#pragma once

#include "CoreMinimal.h"
#include "Sound/SoundGenerator.h"
#include "Sound/SoundWaveProcedural.h"
#include "BlobSquishWave.generated.h"

/**
 * The blob's squish: a short, wet "bloop" made in code (no audio asset needed) that plays once.
 *
 * A plain USoundWaveProcedural never tells the audio mixer it has finished, so every squish would
 * keep a voice alive playing silence, and after a few dozen hops new squishes would stop being heard.
 * This one renders through a sound generator that reports when the squish is over, so each voice is freed.
 */
UCLASS(Transient)
class UBlobSquishWave : public USoundWaveProcedural
{
	GENERATED_BODY()

public:
	UBlobSquishWave(const FObjectInitializer& ObjectInitializer);

	static constexpr int32 SquishSampleRate = 22050;

	/** A new one-shot squish. Landings are longer and lower than take-offs; Variant (0-2) picks one of three pitches. */
	static UBlobSquishWave* CreateSquish(UObject* Outer, bool bLanding, int32 Variant);

	/** Length of the alert chirp in seconds. */
	static constexpr float AlertLength = 0.42f;

	/**
	 * The "spotted you!" alert: two quick bubbly blips that both slide upward, the second higher and
	 * wobblier, like a startled gurgle. Variant (0-1) picks one of two pitches.
	 */
	static UBlobSquishWave* CreateAlert(UObject* Outer, int32 Variant);

	/** The mono samples (-1..1) this sound plays. */
	const TArray<float>& GetSamples() const { return *Samples; }

	//~ Begin USoundBase interface
	virtual ISoundGeneratorPtr CreateSoundGenerator(const FSoundGeneratorInitParams& InParams) override;
	//~ End USoundBase interface

private:
	/** Shared and never modified, so every squish of a variant reuses one buffer. */
	TSharedPtr<const TArray<float>, ESPMode::ThreadSafe> Samples;
};
