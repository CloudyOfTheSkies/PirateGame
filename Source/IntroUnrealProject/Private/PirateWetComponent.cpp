#include "PirateWetComponent.h"

#include "OceanSandKickComponent.h"
#include "OceanSkyCycle.h"
#include "OceanWeather.h"
#include "ProcWorldGenerator.h"
#include "ProceduralOceanWorld.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "UnrealClient.h"

UPirateWetComponent::UPirateWetComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork; // (after the animation: it reads where his bones are)
}

void UPirateWetComponent::Watch(USkeletalMeshComponent* InMesh)
{
	Mesh = InMesh;
	Chain.Reset();
	if (!InMesh || !InMesh->GetSkeletalMeshAsset())
	{
		return;
	}
	AddTickPrerequisiteComponent(InMesh);
	// The bones up his body and their heights on him as he was made (the material reads the same heights).
	const FReferenceSkeleton& Ref = InMesh->GetSkeletalMeshAsset()->GetRefSkeleton();
	for (const TCHAR* Bone : { TEXT("foot_l"), TEXT("calf_l"), TEXT("thigh_l"), TEXT("pelvis"), TEXT("spine_03"), TEXT("spine_05"), TEXT("neck_01"), TEXT("head") })
	{
		int32 i = Ref.FindBoneIndex(FName(Bone));
		if (i == INDEX_NONE)
		{
			continue;
		}
		FTransform T = FTransform::Identity;
		for (; i != INDEX_NONE; i = Ref.GetParentIndex(i))
		{
			T = T * Ref.GetRefBonePose()[i];
		}
		Chain.Emplace(FName(Bone), float(T.GetLocation().Z));
	}
	Chain.Sort([](const TPair<FName, float>& A, const TPair<FName, float>& B) { return A.Value < B.Value; });
}

float UPirateWetComponent::GetWetness() const
{
	float Sea = 0.f;
	for (float B : Bands)
	{
		Sea += B / NumBands;
	}
	return FMath::Clamp(FMath::Max(Sea, RainSoak / 1.2f), 0.f, 1.f);
}

float UPirateWetComponent::GetSeaLineCm() const
{
	for (int32 i = NumBands - 1; i >= 0; --i)
	{
		if (Bands[i] > 0.05f)
		{
			return (i + Bands[i]) * BandCm;
		}
	}
	return 0.f;
}

void UPirateWetComponent::SetWet(float Rain, float LineCm)
{
	RainSoak = FMath::Clamp(Rain, 0.f, 1.35f);
	for (int32 i = 0; i < NumBands; ++i)
	{
		Bands[i] = LineCm > 0.f ? FMath::Clamp((LineCm + 6.f - i * BandCm) / BandCm, 0.f, 1.f) : 0.f;
	}
}

float UPirateWetComponent::WaterLineNow(const AProceduralOceanWorld* OceanWorld, USkeletalMeshComponent* M) const
{
	const UOceanWeather* W = OceanWorld ? OceanWorld->GetWeather() : nullptr;
	const FProcWorldGenerator* Gen = OceanWorld ? OceanWorld->GetGenerator() : nullptr;
	const ACharacter* Char = Cast<ACharacter>(GetOwner());
	if (!W || !Gen || !Char || Chain.Num() < 2)
	{
		return -1.f;
	}
	const FVector Loc = Char->GetActorLocation();
	const double Surface = W->GetSurfaceAt(Loc.X, Loc.Y);
	// Only in the sea: open water over the sea floor (not a cave under the sea's level, nor a ship's hold or a pier).
	if (Gen->GetHeight(Loc.X, Loc.Y) > Surface - 5.0)
	{
		return -1.f;
	}
	if (const UCharacterMovementComponent* Move = Char->GetCharacterMovement())
	{
		if (Move->MovementMode == MOVE_Walking && Move->CurrentFloor.HitResult.GetActor() && Move->CurrentFloor.HitResult.GetActor() != OceanWorld)
		{
			return -1.f;
		}
	}
	const float Scale = float(M->GetComponentScale().Z);
	// From the feet up: the first bone above the water, and the line between it and the one below (as he was made).
	auto WorldZ = [M](FName Bone)
	{
		double Z = M->GetBoneLocation(Bone).Z;
		const FString S = Bone.ToString();
		if (S.EndsWith(TEXT("_l")))
		{
			// (the lower of his two sides)
			Z = FMath::Min(Z, M->GetBoneLocation(FName(*(S.LeftChop(2) + TEXT("_r")))).Z);
		}
		return Z;
	};
	// The soles of his feet: below the ankle by as much as it is above them as he was made.
	double PrevZ = WorldZ(Chain[0].Key) - Chain[0].Value * Scale;
	float PrevRef = 0.f;
	if (PrevZ >= Surface)
	{
		return -1.f;
	}
	for (const TPair<FName, float>& Link : Chain)
	{
		const double Z = WorldZ(Link.Key);
		if (Z >= Surface)
		{
			const double T = FMath::Clamp((Surface - PrevZ) / FMath::Max(Z - PrevZ, 1.0), 0.0, 1.0);
			return FMath::Lerp(PrevRef, Link.Value, float(T));
		}
		PrevZ = Z;
		PrevRef = Link.Value;
	}
	// The head too: above it, only the hat's crown (a swimmer's head is half in).
	return Surface > PrevZ + 15.0 * Scale ? 200.f : PrevRef + 12.f;
}

void UPirateWetComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	USkeletalMeshComponent* M = Mesh.Get();
	if (!M || DeltaTime <= 0.f)
	{
		return;
	}
	if (Chain.Num() == 0 && M->GetSkeletalMeshAsset())
	{
		Watch(M);
	}
	AProceduralOceanWorld* OceanWorld = OceanWorldRef.Get();
	if (!OceanWorld)
	{
		for (TActorIterator<AProceduralOceanWorld> It(GetWorld()); It; ++It)
		{
			OceanWorld = *It;
			OceanWorldRef = OceanWorld;
			break;
		}
	}
	const UOceanWeather* W = OceanWorld ? OceanWorld->GetWeather() : nullptr;
	if (!W)
	{
		return;
	}
	const float Dt = FMath::Min(DeltaTime, 0.25f);
	TickTest(OceanWorld, Dt);

	// --- The sea, up to where it reaches on him ---
	const float Line = WaterLineNow(OceanWorld, M);
	if (Line >= 0.f)
	{
		for (int32 i = 0; i < NumBands; ++i)
		{
			// (Wet cloth draws the water up a few centimetres past the line.)
			Bands[i] = FMath::Max(Bands[i], FMath::Clamp((Line + 6.f - i * BandCm) / BandCm, 0.f, 1.f));
		}
	}

	// --- The rain (none under a roof or a deck) ---
	ShelterCheck -= Dt;
	if (ShelterCheck <= 0.f)
	{
		ShelterCheck = 0.5f;
		Shelter = 0.f;
		if (W->GetPrecipAmount() > 0.01f)
		{
			const FVector Head = M->GetBoneLocation(TEXT("head")) + FVector(0.0, 0.0, 30.0);
			FCollisionQueryParams Params(SCENE_QUERY_STAT(PirateWetShelter), false, GetOwner());
			FHitResult Hit;
			if (GetWorld()->LineTraceSingleByChannel(Hit, Head, Head + FVector(0.0, 0.0, 3000.0), ECC_Visibility, Params))
			{
				Shelter = 0.95f;
			}
		}
	}
	float RainIn = 0.f;
	if (W->GetPrecipType() == EOceanPrecip::Rain)
	{
		RainIn = W->GetPrecipAmount();
	}
	else if (W->GetPrecipType() == EOceanPrecip::Snow)
	{
		RainIn = 0.2f * W->GetPrecipAmount(); // (the flakes melt on him)
	}
	RainIn *= 1.f - Shelter;
	if (RainIn > 0.f)
	{
		RainSoak = FMath::Min(RainSoak + Dt * RainIn / SoakSeconds, 1.35f);
	}

	// --- Drying: much faster in sunshine, wind and warmth, slower when the air is damp; not while it rains on him ---
	const UOceanSkyCycle* Sky = OceanWorld->GetSkyCycle();
	const float Sun = (Sky ? Sky->GetDaylight() : 0.5f) * (1.f - 0.85f * W->GetCloudCover());
	const float Temp = W->GetTemperatureC();
	float Speed = (1.f + 3.5f * Sun) * (1.f + 0.1f * W->GetWindSpeed()) * (1.f + 0.03f * FMath::Max(Temp - 10.f, 0.f)) * FMath::Lerp(1.4f, 0.6f, W->GetHumidity() / 100.f);
	if (Temp < 0.f)
	{
		Speed *= 0.4f;
	}
	LastDrySeconds = DrySeconds / FMath::Max(Speed, 0.1f);
	if (RainIn < 0.02f)
	{
		const float Rate = Dt / LastDrySeconds;
		RainSoak = FMath::Max(RainSoak - Rate * 1.35f, 0.f);
		for (int32 i = 0; i < NumBands; ++i)
		{
			// (Not below the water he is standing in; the top of him, out in the air and the sun, a little sooner.)
			if (Line < 0.f || i * BandCm > Line + 6.f)
			{
				Bands[i] = FMath::Max(Bands[i] - Rate * (0.85f + 0.3f * i / (NumBands - 1)), 0.f);
			}
		}
	}

	// --- Into his material ---
	const float Data[8] = { Bands[0], Bands[1], Bands[2], Bands[3], Bands[4], Bands[5], Bands[6], RainSoak };
	M->SetCustomPrimitiveDataFloatArray(28, MakeConstArrayView(Data, 8));

	LogClock += Dt;
	if (LogClock > 5.f && (GetWetness() > 0.01f || RainIn > 0.f || Line >= 0.f))
	{
		LogClock = 0.f;
		UE_LOG(LogTemp, Log, TEXT("Wet: %.0f%% (rain soak %.2f, %.2f falling on him, shelter %.2f; sea to %.0f cm now, soaked to %.0f cm; bands %.2f %.2f %.2f %.2f %.2f %.2f %.2f; dries in %.0f s)"),
			GetWetness() * 100.f, RainSoak, RainIn, Shelter, Line, GetSeaLineCm(), Bands[0], Bands[1], Bands[2], Bands[3], Bands[4], Bands[5], Bands[6], LastDrySeconds);
	}
}

// ----------------------------------------------------------------------------------------------------
// The test run (-OceanWorldRainWetTest): sand under running feet, standing under a rain cell, looking at the rain
// shafts from a dry spot, a swim, and drying out again. It logs what it finds and takes a few pictures, then quits.
// ----------------------------------------------------------------------------------------------------

namespace PirateWetTest
{
	/** Points spiralling out from Center, Step cm apart on average; the first one Pred likes. */
	template <typename TPred>
	bool Find(const FVector& Center, double Step, int32 Tries, TPred Pred, FVector& Out)
	{
		for (int32 i = 1; i < Tries; ++i)
		{
			const double A = i * 2.399963, R = Step * FMath::Sqrt(double(i));
			const FVector P(Center.X + FMath::Cos(A) * R, Center.Y + FMath::Sin(A) * R, 0.0);
			if (Pred(P))
			{
				Out = P;
				return true;
			}
		}
		return false;
	}

	void Shot(const TCHAR* Name)
	{
		FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / FString::Printf(TEXT("Screenshots/RainWet/%s.png"), Name), false, false);
		UE_LOG(LogTemp, Display, TEXT("RainWetTest: picture %s"), Name);
	}
}

void UPirateWetComponent::TickTest(AProceduralOceanWorld* OceanWorld, float Dt)
{
	using namespace PirateWetTest;
	static const bool bTest = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldRainWetTest"));
	ACharacter* Char = Cast<ACharacter>(GetOwner());
	APlayerController* PC = Char ? Cast<APlayerController>(Char->GetController()) : nullptr;
	const FProcWorldGenerator* Gen = OceanWorld->GetGenerator();
	const UOceanWeather* W = OceanWorld->GetWeather();
	if (!bTest || !PC || !Gen || !W)
	{
		return;
	}
	TestClock += Dt;
	static FVector SandSpot = FVector::ZeroVector;
	static float Yaw = 0.f;
	static float NextLog = 0.f;
	const FVector Here = Char->GetActorLocation();
	auto Teleport = [&](const FVector& At, float FaceYaw, double /*AboveCm*/)
	{
		// (On the ground, held until its collision is in; or afloat on the sea.)
		OceanWorld->TeleportPlayer(FVector(At.X, At.Y, 0.0), true);
		Char->SetActorRotation(FRotator(0.f, FaceYaw, 0.f));
		PC->SetControlRotation(FRotator(-12.f, FaceYaw, 0.f));
		Yaw = FaceYaw;
	};
	const UOceanSandKickComponent* Sand = Char->FindComponentByClass<UOceanSandKickComponent>();
	if (TestPhase < 0 && TestClock > 5.f)
	{
		// 1. Onto a flat stretch of sand above the waves, and run round in circles on it.
		TestPhase = 1;
		const bool bFound = Find(Here, 2500.0, 6000, [Gen](const FVector& P)
		{
			const FProcWorldSample S = Gen->Sample(P.X, P.Y);
			return S.Sand > 0.85f && S.HeightCm > 120.0 && S.HeightCm < 800.0 && Gen->GetNormal(P.X, P.Y, 200.0).Z > 0.985;
		}, SandSpot);
		UE_LOG(LogTemp, Display, TEXT("RainWetTest: sand %s at %s"), bFound ? TEXT("found") : TEXT("NOT found"), *SandSpot.ToString());
		if (bFound)
		{
			Teleport(SandSpot, 0.f, 120.0);
		}
	}
	if (TestPhase == 1)
	{
		Yaw += 20.f * Dt;
		PC->SetControlRotation(FRotator(-22.f, Yaw, 0.f));
		Char->AddMovementInput(FRotator(0.f, Yaw, 0.f).Vector(), 1.f);
		if (TestClock > 15.f && TestClock - Dt <= 15.f)
		{
			Shot(TEXT("S0_Sand"));
		}
		if (TestClock > 22.f && TestClock - Dt <= 22.f && W->GetKind() != EOceanWeather::Rain)
		{
			// (Started dry, for dry sand: now the rain, for the rest. Test only: the world actor's weather is its own.)
			const_cast<UOceanWeather*>(W)->SetWeather(EOceanWeather::Rain, true);
			UE_LOG(LogTemp, Display, TEXT("RainWetTest: rain from now on"));
		}
		if (TestClock > 25.f)
		{
			UE_LOG(LogTemp, Display, TEXT("RainWetTest: ran on sand for 20 s: %d kicks, %d grains thrown, sand here %.2f"), Sand ? Sand->GetKicks() : -1,
				Sand ? Sand->GetGrainsThrown() : -1, Sand ? Sand->GetSandHere() : -1.f);
			// 2. Under a raining cloud, on land, standing still. How much of the sky round about is raining?
			TestPhase = 2;
			int32 Raining = 0, Total = 0;
			for (int32 y = -20; y <= 20; ++y)
			{
				for (int32 x = -20; x <= 20; ++x)
				{
					Raining += W->GetRainAt(Here.X + x * 100000.0, Here.Y + y * 100000.0) > 0.05f ? 1 : 0;
					++Total;
				}
			}
			UE_LOG(LogTemp, Display, TEXT("RainWetTest: %.0f%% of 40 x 40 km round about is under rain (share asked %.2f)"), 100.f * Raining / FMath::Max(Total, 1), W->GetRainShare());
			FVector Wet;
			const bool bFound = Find(Here, 30000.0, 6000, [Gen, W](const FVector& P) { return W->GetRainAt(P.X, P.Y) > 0.6f && Gen->GetHeight(P.X, P.Y) > 200.0; }, Wet);
			UE_LOG(LogTemp, Display, TEXT("RainWetTest: raining land %s at %s (rain there %.2f)"), bFound ? TEXT("found") : TEXT("NOT found"), *Wet.ToString(),
				bFound ? W->GetRainAt(Wet.X, Wet.Y) : 0.f);
			if (bFound)
			{
				Teleport(Wet, Yaw, 120.0);
			}
		}
	}
	if (TestPhase == 2)
	{
		if (TestClock > 40.f && TestClock - Dt <= 40.f)
		{
			Shot(TEXT("S1_InTheRain"));
		}
		if (TestClock > 44.f)
		{
			// 3. A dry spot with rain a few kilometres off: look at the shafts.
			TestPhase = 3;
			FVector Dry;
			FVector Rainy = FVector::ZeroVector;
			const bool bFound = Find(Here, 40000.0, 4000, [Gen, W, &Rainy](const FVector& P)
			{
				if (W->GetRainAt(P.X, P.Y) > 0.f || Gen->GetHeight(P.X, P.Y) < 100.0)
				{
					return false;
				}
				for (int32 k = 0; k < 16; ++k)
				{
					const double A = k * PI / 8.0;
					const FVector Q = P + FVector(FMath::Cos(A), FMath::Sin(A), 0.0) * 450000.0;
					if (W->GetRainAt(Q.X, Q.Y) > 0.6f)
					{
						Rainy = Q;
						return true;
					}
				}
				return false;
			}, Dry);
			UE_LOG(LogTemp, Display, TEXT("RainWetTest: dry spot looking at rain %s (%s -> %s)"), bFound ? TEXT("found") : TEXT("NOT found"), *Dry.ToString(), *Rainy.ToString());
			if (bFound)
			{
				const FVector To = Rainy - Dry;
				Teleport(Dry, float(FMath::RadiansToDegrees(FMath::Atan2(To.Y, To.X))), 120.0);
				PC->SetControlRotation(FRotator(8.f, Yaw, 0.f));
			}
		}
	}
	if (TestPhase == 3)
	{
		if (TestClock > 52.f && TestClock - Dt <= 52.f)
		{
			Shot(TEXT("S2_Shafts"));
		}
		if (TestClock > 54.f)
		{
			// 4. A swim.
			TestPhase = 4;
			FVector Sea;
			const FVector From = SandSpot.IsZero() ? Here : SandSpot;
			const bool bFound = Find(From, 1500.0, 6000, [Gen](const FVector& P) { return Gen->GetHeight(P.X, P.Y) < -600.0; }, Sea);
			UE_LOG(LogTemp, Display, TEXT("RainWetTest: sea %s at %s"), bFound ? TEXT("found") : TEXT("NOT found"), *Sea.ToString());
			if (bFound)
			{
				Teleport(Sea, Yaw, 60.0);
			}
		}
	}
	if (TestPhase == 4 && TestClock > 66.f)
	{
		// 5. Out again onto the sand, to see him wet and drying.
		TestPhase = 5;
		UE_LOG(LogTemp, Display, TEXT("RainWetTest: out of the sea: wet %.0f%%, soaked to %.0f cm"), GetWetness() * 100.f, GetSeaLineCm());
		if (!SandSpot.IsZero())
		{
			Teleport(SandSpot, Yaw + 180.f, 120.0);
			PC->SetControlRotation(FRotator(-10.f, Yaw + 180.f, 0.f)); // (the camera in front of him)
		}
	}
	if (TestPhase == 5)
	{
		if (TestClock > 70.f && TestClock - Dt <= 70.f)
		{
			Shot(TEXT("S3_WetClothes"));
		}
		if (TestClock > 78.f)
		{
			UE_LOG(LogTemp, Display, TEXT("RainWetTest: done: wet %.0f%% (dries in %.0f s), %d sand kicks in all"), GetWetness() * 100.f, LastDrySeconds,
				Sand ? Sand->GetKicks() : -1);
			TestPhase = 6;
			PC->ConsoleCommand(TEXT("quit"));
		}
	}
	if (TestClock > NextLog)
	{
		NextLog = TestClock + 2.f;
		UE_LOG(LogTemp, Display, TEXT("RainWetTest t=%.0f phase %d: at %.1f, %.1f km, z %.0f; rain here %.2f (amount %.2f, %s); wet %.0f%% (rain soak %.2f, sea to %.0f cm); sand kicks %d"),
			TestClock, TestPhase, Here.X * 1e-5, Here.Y * 1e-5, Here.Z, W->GetRainHere(), W->GetPrecipAmount(), *W->GetWeatherName(), GetWetness() * 100.f, RainSoak,
			GetSeaLineCm(), Sand ? Sand->GetKicks() : -1);
	}
}
