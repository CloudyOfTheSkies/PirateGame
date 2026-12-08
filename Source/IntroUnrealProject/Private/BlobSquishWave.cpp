#include "BlobSquishWave.h"

namespace BlobSquish
{
	using FSharedSamples = TSharedPtr<const TArray<float>, ESPMode::ThreadSafe>;

	/** A short wet "bloop": a falling, wobbling tone plus a burst of soft filtered noise. Mono, -1..1. */
	static TArray<float> Synthesize(float Pitch, float Length, int32 Seed)
	{
		constexpr int32 Rate = UBlobSquishWave::SquishSampleRate;
		const int32 NumSamples = FMath::CeilToInt(Length * Rate);
		TArray<float> Out;
		Out.SetNumUninitialized(NumSamples);

		FRandomStream Noise(Seed);
		float Phase = 0.f;
		float LowPass = 0.f;
		for (int32 i = 0; i < NumSamples; ++i)
		{
			const float T = static_cast<float>(i) / Rate;
			float Freq = Pitch * (110.f + 330.f * FMath::Exp(-T * 22.f));
			Freq *= 1.f + 0.08f * FMath::Sin(2.f * PI * 28.f * T); // jelly wobble
			Phase += 2.f * PI * Freq / Rate;

			const float ToneEnv = (1.f - FMath::Exp(-T * 400.f)) * FMath::Exp(-T * 14.f);
			const float Tone = FMath::Sin(Phase) + 0.35f * FMath::Sin(2.f * Phase + 0.5f);

			LowPass += 0.18f * (Noise.FRandRange(-1.f, 1.f) - LowPass);
			const float NoiseEnv = FMath::Exp(-T * 45.f);

			float Sample = 1.5f * (0.6f * Tone * ToneEnv + 0.9f * LowPass * NoiseEnv);
			Sample = 0.8f * Sample / (1.f + FMath::Abs(Sample)); // soft clip
			Out[i] = Sample;
		}

		// 10 ms fade-out so it never ends on a click.
		const int32 Fade = FMath::Min(NumSamples, Rate / 100);
		for (int32 i = 0; i < Fade; ++i)
		{
			Out[NumSamples - 1 - i] *= static_cast<float>(i) / Fade;
		}
		return Out;
	}

	/** One upward-sliding blip inside the alert. */
	struct FBlip
	{
		float Start;      // seconds
		float Duration;   // seconds
		float FromHz;
		float ToHz;
		float Amp;
		float Wobble;     // vibrato depth (fraction of frequency)
	};

	/** "Blup-BLIP!": two rising, bubbly blips. Mono, -1..1. */
	static TArray<float> SynthesizeAlert(float Pitch, int32 Seed)
	{
		constexpr int32 Rate = UBlobSquishWave::SquishSampleRate;
		const int32 NumSamples = FMath::CeilToInt(UBlobSquishWave::AlertLength * Rate);
		const FBlip Blips[2] = {
			{ 0.00f, 0.13f, 260.f, 560.f, 0.75f, 0.03f },
			{ 0.15f, 0.27f, 360.f, 980.f, 1.00f, 0.07f },
		};
		float Phases[2] = { 0.f, 0.f };

		TArray<float> Out;
		Out.SetNumUninitialized(NumSamples);
		FRandomStream Noise(Seed);
		float LowPass = 0.f;
		for (int32 i = 0; i < NumSamples; ++i)
		{
			const float T = static_cast<float>(i) / Rate;
			float Sample = 0.f;
			for (int32 b = 0; b < 2; ++b)
			{
				const FBlip& Blip = Blips[b];
				const float Local = T - Blip.Start;
				if (Local < 0.f || Local > Blip.Duration)
				{
					continue;
				}
				const float Progress = Local / Blip.Duration;
				// Slides up quickly at first, then eases off (sounds like a question / surprise).
				float Freq = Pitch * FMath::Lerp(Blip.FromHz, Blip.ToHz, FMath::Sqrt(Progress));
				Freq *= 1.f + Blip.Wobble * FMath::Sin(2.f * PI * 24.f * Local);
				Phases[b] += 2.f * PI * Freq / Rate;

				const float Attack = 1.f - FMath::Exp(-Local * 350.f);
				const float Release = FMath::Pow(1.f - Progress, 1.6f);
				const float Bubble = 0.75f + 0.25f * FMath::Sin(2.f * PI * 46.f * Local); // gurgly flutter
				const float Tone = FMath::Sin(Phases[b]) + 0.3f * FMath::Sin(2.f * Phases[b] + 0.7f) + 0.12f * FMath::Sin(3.f * Phases[b]);
				Sample += Blip.Amp * Attack * Release * Bubble * Tone;

				// A tiny wet pop at the start of each blip.
				LowPass += 0.25f * (Noise.FRandRange(-1.f, 1.f) - LowPass);
				Sample += 0.6f * LowPass * FMath::Exp(-Local * 90.f);
			}
			Sample *= 1.3f;
			Out[i] = 0.8f * Sample / (1.f + FMath::Abs(Sample)); // soft clip
		}

		const int32 Fade = FMath::Min(NumSamples, Rate / 100);
		for (int32 i = 0; i < Fade; ++i)
		{
			Out[NumSamples - 1 - i] *= static_cast<float>(i) / Fade;
		}
		return Out;
	}

	static FSharedSamples GetAlertVariant(int32 Variant)
	{
		static TArray<FSharedSamples> Alerts;
		if (Alerts.IsEmpty())
		{
			Alerts.Add(MakeShared<TArray<float>, ESPMode::ThreadSafe>(SynthesizeAlert(1.f, 73)));
			Alerts.Add(MakeShared<TArray<float>, ESPMode::ThreadSafe>(SynthesizeAlert(1.12f, 89)));
		}
		return Alerts[((Variant % 2) + 2) % 2];
	}

	/** Three landing and three take-off variants, made once and shared by every squish. */
	static FSharedSamples GetVariant(bool bLanding, int32 Variant)
	{
		static TArray<FSharedSamples> Landing;
		static TArray<FSharedSamples> TakeOff;
		if (Landing.IsEmpty())
		{
			const float Pitches[3] = { 0.85f, 1.f, 1.18f };
			for (int32 i = 0; i < 3; ++i)
			{
				Landing.Add(MakeShared<TArray<float>, ESPMode::ThreadSafe>(Synthesize(Pitches[i], 0.28f, 17 + i)));
				TakeOff.Add(MakeShared<TArray<float>, ESPMode::ThreadSafe>(Synthesize(Pitches[i] * 1.4f, 0.18f, 41 + i)));
			}
		}
		const int32 Index = ((Variant % 3) + 3) % 3;
		return bLanding ? Landing[Index] : TakeOff[Index];
	}

	/** Runs on the audio render thread: plays the samples once, then reports finished so the mixer frees the voice. */
	class FOneShotGenerator final : public ISoundGenerator
	{
	public:
		explicit FOneShotGenerator(FSharedSamples InSamples)
			: Samples(MoveTemp(InSamples))
		{
		}

		virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override
		{
			const int32 Count = FMath::Clamp(Samples->Num() - Position, 0, NumSamples);
			if (Count > 0)
			{
				FMemory::Memcpy(OutAudio, Samples->GetData() + Position, Count * sizeof(float));
				Position += Count;
			}
			if (Count < NumSamples)
			{
				FMemory::Memzero(OutAudio + Count, (NumSamples - Count) * sizeof(float));
			}
			return NumSamples;
		}

		virtual bool IsFinished() const override
		{
			return Position >= Samples->Num();
		}

	private:
		FSharedSamples Samples;
		int32 Position = 0;
	};
}

UBlobSquishWave::UBlobSquishWave(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, Samples(MakeShared<TArray<float>, ESPMode::ThreadSafe>())
{
	NumChannels = 1;
	bLooping = false;
	bCanProcessAsync = true;
	// A squish too far away to hear is simply skipped rather than kept around silently.
	VirtualizationMode = EVirtualizationMode::Disabled;
}

UBlobSquishWave* UBlobSquishWave::CreateSquish(UObject* Outer, bool bLanding, int32 Variant)
{
	UBlobSquishWave* Wave = NewObject<UBlobSquishWave>(Outer ? Outer : GetTransientPackage());
	Wave->Samples = BlobSquish::GetVariant(bLanding, Variant);
	Wave->SetSampleRate(SquishSampleRate);
	Wave->Duration = static_cast<float>(Wave->Samples->Num()) / SquishSampleRate;
	return Wave;
}

UBlobSquishWave* UBlobSquishWave::CreateAlert(UObject* Outer, int32 Variant)
{
	UBlobSquishWave* Wave = NewObject<UBlobSquishWave>(Outer ? Outer : GetTransientPackage());
	Wave->Samples = BlobSquish::GetAlertVariant(Variant);
	Wave->SetSampleRate(SquishSampleRate);
	Wave->Duration = static_cast<float>(Wave->Samples->Num()) / SquishSampleRate;
	return Wave;
}

ISoundGeneratorPtr UBlobSquishWave::CreateSoundGenerator(const FSoundGeneratorInitParams& InParams)
{
	return MakeShared<BlobSquish::FOneShotGenerator, ESPMode::ThreadSafe>(Samples);
}
