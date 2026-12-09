#include "OceanWeather.h"

#include "OceanSkyCycle.h"
#include "OceanWorldHud.h"
#include "ProcWorldGenerator.h"
#include "ProceduralOceanWorld.h"
#include "ProceduralMeshComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "RHIGlobals.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"

namespace OceanWeatherImpl
{
	float SmoothStep(float A, float B, float X)
	{
		const float T = FMath::Clamp((X - A) / (B - A), 0.f, 1.f);
		return T * T * (3.f - 2.f * T);
	}

	/** A slow, smooth wander between about -1 and 1 (a sum of long waves). */
	double Wander(double T, double Seed)
	{
		return FMath::Sin(T * 0.0061 + Seed) * 0.5 + FMath::Sin(T * 0.0143 + Seed * 2.3) * 0.3 + FMath::Sin(T * 0.0337 + Seed * 4.1) * 0.2;
	}

	/** Gusts: mostly 0, now and then a burst up to about 1 that lasts a few seconds. */
	double GustAt(double T)
	{
		const double G = 0.5 * FMath::Sin(T * 0.83) + 0.33 * FMath::Sin(T * 2.07 + 1.3) + 0.22 * FMath::Sin(T * 3.71 + 2.9) + 0.25 * FMath::Sin(T * 0.31 + 0.4);
		const double C = FMath::Clamp(G, 0.0, 1.0);
		return C * C * (3.0 - 2.0 * C);
	}

	// Per biome (Ocean, Beach, Forest, Grassland, Desert, Mountain, DesertIsland, Hills): the mean temperature at sea
	// level, how much warmer the afternoon is than the mean (and the small hours colder), and the humidity.
	const float BiomeTemp[ProcBiomeCount] = { 21.f, 24.f, 16.f, 19.f, 32.f, 15.f, 28.f, 17.f };
	const float BiomeDayRange[ProcBiomeCount] = { 2.f, 4.f, 5.f, 7.f, 11.f, 7.f, 7.f, 6.f };
	const float BiomeHumidity[ProcBiomeCount] = { 82.f, 74.f, 76.f, 62.f, 18.f, 55.f, 45.f, 63.f };

	// The collection's parameters (see MPC_OW_Weather in OceanWorldAssetBuilder.cpp).
	const FName WindDir(TEXT("WindDir")), WindAmp(TEXT("WindAmp")), WindPhase(TEXT("WindPhase")), Gust(TEXT("Gust"));
	const FName Wetness(TEXT("Wetness")), Waves(TEXT("Waves")), Whitecaps(TEXT("Whitecaps"));
	const FName CloudCover(TEXT("CloudCover")), CloudOffset(TEXT("CloudOffset")), CloudDark(TEXT("CloudDark")), CloudStorm(TEXT("CloudStorm"));
	const FName PrecipOrigin(TEXT("PrecipOrigin")), PrecipVel(TEXT("PrecipVel")), PrecipBox(TEXT("PrecipBox")), PrecipAmount(TEXT("PrecipAmount")), PrecipLight(TEXT("PrecipLight"));

	/** Drops round the camera (12,000 of them; how many show depends on how hard it rains). */
	constexpr int32 NumDrops = 12000;
}

UOceanWeather::UOceanWeather()
{
	PrimaryComponentTick.bCanEverTick = false; // the world actor drives it (after it has moved the camera)
}

void UOceanWeather::BeginPlay()
{
	Super::BeginPlay();
	if (SpellLeft <= 0.f)
	{
		StartSpell();
	}
}

void UOceanWeather::SetWorld(int32 Seed, double PrevailingWindAngle)
{
	Rng.Initialize(Seed * 7919 + 17);
	PrevailingAngle = PrevailingWindAngle;
	Clock = Rng.FRandRange(0.f, 20000.f);
	SpellVeer = Rng.FRandRange(-0.5f, 0.5f);
	NextVeer = SpellVeer;
	StartSpell();
}

UOceanWeather::FLook UOceanWeather::LookOf(EOceanWeather Kind)
{
	FLook L;
	switch (Kind)
	{
	case EOceanWeather::Clear:    L.Cover = 0.08f; L.Wind = 3.f; break;
	case EOceanWeather::Fair:     L.Cover = 0.35f; L.Wind = 4.5f; break;
	case EOceanWeather::Cloudy:   L.Cover = 0.6f; L.Wind = 6.5f; L.Fog = 1.3f; L.Dark = 0.2f; L.Storm = 0.1f; break;
	case EOceanWeather::Overcast: L.Cover = 0.93f; L.Wind = 7.5f; L.Fog = 1.8f; L.Dark = 0.5f; L.Storm = 0.1f; break;
	case EOceanWeather::Rain:     L.Cover = 0.97f; L.Precip = 0.65f; L.Wind = 8.5f; L.Fog = 2.8f; L.Dark = 0.65f; L.Storm = 0.3f; break;
	case EOceanWeather::Storm:    L.Cover = 1.f; L.Precip = 1.f; L.Wind = 13.f; L.Fog = 3.6f; L.Dark = 0.85f; L.Storm = 1.f; break;
	case EOceanWeather::Fog:      L.Cover = 0.45f; L.Wind = 1.5f; L.Fog = 14.f; L.Dark = 0.25f; break;
	default: break;
	}
	return L;
}

UOceanWeather::FLook UOceanWeather::CurrentLook() const
{
	const FLook A = LookOf(Current);
	if (!bChanging)
	{
		return A;
	}
	const FLook B = LookOf(Next);
	const float T = OceanWeatherImpl::SmoothStep(0.f, 1.f, Blend);
	FLook L;
	L.Cover = FMath::Lerp(A.Cover, B.Cover, T);
	L.Precip = FMath::Lerp(A.Precip, B.Precip, T);
	L.Wind = FMath::Lerp(A.Wind, B.Wind, T);
	// The fog multiplies: blend it evenly in its logarithm, so it thickens (or clears) steadily.
	L.Fog = FMath::Exp(FMath::Lerp(FMath::Loge(A.Fog), FMath::Loge(B.Fog), T));
	L.Dark = FMath::Lerp(A.Dark, B.Dark, T);
	L.Storm = FMath::Lerp(A.Storm, B.Storm, T);
	return L;
}

EOceanWeather UOceanWeather::PickNext(EOceanWeather From, float Hour)
{
	using E = EOceanWeather;
	// Fog mostly comes in the cool of the night and the early morning.
	const float FogW = (Hour > 2.f && Hour < 10.f) ? 2.5f : 0.5f;
	TArray<TPair<E, float>> Options;
	switch (From)
	{
	case E::Clear:    Options = { { E::Fair, 0.55f }, { E::Cloudy, 0.25f }, { E::Fog, 0.12f * FogW } }; break;
	case E::Fair:     Options = { { E::Clear, 0.35f }, { E::Cloudy, 0.45f }, { E::Rain, 0.1f }, { E::Fog, 0.06f * FogW } }; break;
	case E::Cloudy:   Options = { { E::Fair, 0.35f }, { E::Overcast, 0.35f }, { E::Rain, 0.3f } }; break;
	case E::Overcast: Options = { { E::Cloudy, 0.3f }, { E::Rain, 0.45f }, { E::Storm, 0.15f }, { E::Fog, 0.05f * FogW } }; break;
	case E::Rain:     Options = { { E::Overcast, 0.35f }, { E::Cloudy, 0.3f }, { E::Storm, 0.25f }, { E::Fair, 0.1f } }; break;
	case E::Storm:    Options = { { E::Rain, 0.6f }, { E::Overcast, 0.25f }, { E::Cloudy, 0.15f } }; break;
	default:          Options = { { E::Fair, 0.5f }, { E::Cloudy, 0.35f }, { E::Clear, 0.15f } }; break;
	}
	float Total = 0.f;
	for (const auto& O : Options)
	{
		Total += O.Value;
	}
	float Pick = Rng.FRandRange(0.f, Total);
	for (const auto& O : Options)
	{
		Pick -= O.Value;
		if (Pick <= 0.f)
		{
			return O.Key;
		}
	}
	return Options.Last().Key;
}

void UOceanWeather::StartSpell()
{
	float Minutes = Rng.FRandRange(MinSpellMinutes, FMath::Max(MinSpellMinutes, MaxSpellMinutes));
	if (Current == EOceanWeather::Storm)
	{
		Minutes *= 0.5f; // storms blow over quicker
	}
	else if (Current == EOceanWeather::Fog)
	{
		Minutes *= 0.6f;
	}
	SpellLeft = Minutes * 60.f;
}

void UOceanWeather::SetWeather(EOceanWeather Kind, bool bInstant)
{
	if (Kind >= EOceanWeather::Count)
	{
		return;
	}
	if (bInstant)
	{
		Current = Next = Kind;
		bChanging = false;
		Blend = 0.f;
		SpellVeer = NextVeer;
		const FLook L = LookOf(Kind);
		Wetness = L.Precip > 0.f ? 0.85f : 0.f;
		bSnapNext = true;
	}
	else
	{
		Next = Kind;
		NextVeer = Rng.FRandRange(-0.7f, 0.7f);
		bChanging = true;
		Blend = 0.f;
	}
	StartSpell();
}

void UOceanWeather::AnnounceChange() const
{
	AProceduralOceanWorld* OceanWorld = Cast<AProceduralOceanWorld>(GetOwner());
	if (!OceanWorld)
	{
		return;
	}
	const TCHAR* Text = nullptr;
	switch (Next)
	{
	case EOceanWeather::Clear:    Text = TEXT("The clouds are clearing away."); break;
	case EOceanWeather::Fair:     Text = TEXT("The sun breaks through the clouds."); break;
	case EOceanWeather::Cloudy:   Text = TEXT("Clouds are rolling in."); break;
	case EOceanWeather::Overcast: Text = TEXT("The sky is turning grey."); break;
	case EOceanWeather::Rain:     Text = TEXT("Dark clouds gather. Rain is on the way."); break;
	case EOceanWeather::Storm:    Text = TEXT("A storm is brewing! Batten down the hatches!"); break;
	case EOceanWeather::Fog:      Text = TEXT("A thick fog is rolling in."); break;
	default: break;
	}
	if (Text)
	{
		OceanWorld->ShowMessage(Text, Next == EOceanWeather::Storm ? EOceanMessage::Warning : EOceanMessage::Info, 6.f);
	}
}

void UOceanWeather::FindLevelPieces()
{
	bLevelPiecesFound = true;
	UWorld* W = GetWorld();
	for (TActorIterator<AExponentialHeightFog> It(W); It; ++It)
	{
		if (UExponentialHeightFogComponent* F = It->GetComponent())
		{
			Fog = F;
			BaseFogDensity = F->FogDensity;
			BaseFogStart = F->StartDistance;
			BaseFogColor = F->FogInscatteringLuminance;
			break;
		}
	}
	for (TActorIterator<AVolumetricCloud> It(W); It; ++It)
	{
		if (UVolumetricCloudComponent* C = It->FindComponentByClass<UVolumetricCloudComponent>())
		{
			if (UMaterialInterface* M = CloudMaterial.LoadSynchronous())
			{
				// Our clouds: low enough for the mountains to reach into, the layer tall enough for storm clouds.
				// (Through our own instance: the cloud pass does not read the parameter collection.) The level's cloud
				// component is static, and a static one ignores a new material: make it movable first.
				C->SetMobility(EComponentMobility::Movable);
				CloudMID = UMaterialInstanceDynamic::Create(M, this);
				// -OceanWorldCloudExt=0.05: how thick the clouds are (extinction per metre), for tuning.
				float Ext = 0.f;
				if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldCloudExt="), Ext) && Ext > 0.f)
				{
					CloudMID->SetScalarParameterValue(TEXT("Extinction"), Ext);
				}
				C->SetMaterial(CloudMID);
				C->SetLayerBottomAltitude(1.4f);
				C->SetLayerHeight(6.f);
				Clouds = C;
			}
			break;
		}
	}
	Collection = Parameters.LoadSynchronous();
	if (!Collection)
	{
		UE_LOG(LogTemp, Warning, TEXT("Weather: no %s (run the OceanWorld commandlet with -Weather); the plants and the sea won't feel the wind"),
			*Parameters.ToSoftObjectPath().ToString());
	}
}

void UOceanWeather::CreatePrecipMesh()
{
	using namespace OceanWeatherImpl;
	UMaterialInterface* Mat = PrecipMaterial.LoadSynchronous();
	AActor* Owner = GetOwner();
	if (!Mat || !Owner)
	{
		return;
	}
	// Every drop is a quad squashed to a point at its own spot in a 1 m box (scaled up to the rain box round the
	// camera); the material spreads it into a streak or a flake and moves it as it falls, wrapping round the box.
	TArray<FVector> Verts;
	TArray<int32> Tris;
	TArray<FVector> Normals;
	TArray<FVector2D> UV0, UV1;
	Verts.Reserve(NumDrops * 4);
	Tris.Reserve(NumDrops * 6);
	Normals.Init(FVector::UpVector, NumDrops * 4);
	UV0.Reserve(NumDrops * 4);
	UV1.Reserve(NumDrops * 4);
	FRandomStream R(4271);
	for (int32 i = 0; i < NumDrops; ++i)
	{
		const FVector P(R.FRandRange(-50.f, 50.f), R.FRandRange(-50.f, 50.f), R.FRandRange(-50.f, 50.f));
		// Spread evenly over 0..1: which drops show for a given amount of rain.
		const FVector2D Rand(R.FRand(), (i + R.FRand()) / NumDrops);
		const int32 Base = Verts.Num();
		const FVector2D Corners[4] = { FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1) };
		for (int32 c = 0; c < 4; ++c)
		{
			Verts.Add(P);
			UV0.Add(Corners[c]);
			UV1.Add(Rand);
		}
		Tris.Append({ Base, Base + 1, Base + 2, Base, Base + 2, Base + 3 });
	}
	PrecipMesh = NewObject<UProceduralMeshComponent>(Owner, TEXT("Precipitation"));
	PrecipMesh->SetUsingAbsoluteLocation(true);
	PrecipMesh->SetUsingAbsoluteRotation(true);
	PrecipMesh->SetUsingAbsoluteScale(true);
	PrecipMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	PrecipMesh->SetCastShadow(false);
	PrecipMesh->SetCanEverAffectNavigation(false);
	PrecipMesh->bAffectDistanceFieldLighting = false;
	PrecipMesh->bAffectDynamicIndirectLighting = false;
	PrecipMesh->bVisibleInRayTracing = false;
	PrecipMesh->bVisibleInReflectionCaptures = false;
	PrecipMesh->bVisibleInRealTimeSkyCaptures = false;
	PrecipMesh->SetupAttachment(Owner->GetRootComponent());
	PrecipMesh->RegisterComponent();
	PrecipMesh->CreateMeshSection_LinearColor(0, Verts, Tris, Normals, UV0, UV1, TArray<FVector2D>(), TArray<FVector2D>(), TArray<FLinearColor>(),
		TArray<FProcMeshTangent>(), false);
	PrecipMesh->SetMaterial(0, Mat);
	PrecipMesh->SetVisibility(false);
}

void UOceanWeather::SampleSurroundings(const FVector& Camera, const FProcWorldGenerator* Gen, float Hour)
{
	using namespace OceanWeatherImpl;
	bUnderwater = Camera.Z < -3.0;
	const double Now = Clock;
	if (!Gen || (FVector::DistSquared(Camera, LastSampleAt) < 3000.0 * 3000.0 && Now - LastSampleTime < 0.25 && LastSampleTime >= 0.0))
	{
		return;
	}
	LastSampleAt = Camera;
	LastSampleTime = Now;
	const FProcWorldSample S = Gen->Sample(Camera.X, Camera.Y);
	GroundM = float(S.HeightCm * 0.01);
	AltitudeM = float(FMath::Max(Camera.Z, S.HeightCm) * 0.01);
	bAtSea = S.Landness < 0.f || S.HeightCm < 0.0;
	// Well under the ground and not in the sea: in a cave.
	bInCave = !bUnderwater && Camera.Z < S.HeightCm - 400.0;
	float T = 0.f, Range = 0.f, Hum = 0.f;
	for (int32 b = 0; b < ProcBiomeCount; ++b)
	{
		T += S.W[b] * OceanWeatherImpl::BiomeTemp[b];
		Range += S.W[b] * BiomeDayRange[b];
		Hum += S.W[b] * BiomeHumidity[b];
	}
	BiomeTempC = T;
	DayRange = Range;
	BaseHumidity = Hum;
	DesertShare = FMath::Clamp(S.Weight(EProcBiome::Desert) + 0.7f * S.Weight(EProcBiome::DesertIsland) * (1.f - S.IslandCore), 0.f, 1.f);
	SeaShare = FMath::Clamp(S.Weight(EProcBiome::Ocean) + 0.5f * S.Weight(EProcBiome::Beach), 0.f, 1.f);
	// The trees break the wind for someone standing among them (not for a camera high over the canopy).
	TreeShelter = (Camera.Z - S.HeightCm < 2500.0) ? S.TreeCover : 0.f;
	SnowLineM = 1e6f;
	if (GroundM > 500.f)
	{
		SnowLineM = float(Gen->GetSnowLineM(Camera.X, Camera.Y, Gen->GetNormal(Camera.X, Camera.Y, 300.0)));
	}
	WindFactor = (1.f + 0.25f * SeaShare) * (1.f - 0.5f * TreeShelter) * (1.f + 0.3f * FMath::Clamp(AltitudeM / 1000.f, 0.f, 3.f)) * (1.f + 0.1f * DesertShare);
	const float DepthM = float(FMath::Max(-Camera.Z, 0.0) * 0.01);
	WaterTemperatureC = 25.f - 19.f * (1.f - FMath::Exp(-DepthM / 200.f)) + 2.f * FMath::Cos((Hour - 16.f) / 24.f * 2.f * PI) * FMath::Exp(-DepthM / 10.f);
}

void UOceanWeather::Update(const FVector& CameraLocation, float DeltaSeconds, const FProcWorldGenerator* Generator, UOceanSkyCycle* Sky)
{
	using namespace OceanWeatherImpl;
	UWorld* W = GetWorld();
	if (!W || !W->IsGameWorld())
	{
		return;
	}
	if (!bLevelPiecesFound)
	{
		FindLevelPieces();
	}
	const float Dt = FMath::Clamp(DeltaSeconds, 0.f, 0.25f);
	Clock += Dt;
	if (FirstClock < 0.0)
	{
		FirstClock = Clock;
	}
	const float Hour = Sky ? Sky->GetHour() : 12.f;

	// --- The spells of weather ---
	if (bRunning)
	{
		if (bChanging)
		{
			Blend += Dt / FMath::Max(ChangeSeconds, 1.f);
			if (Blend >= 1.f)
			{
				Current = Next;
				SpellVeer = NextVeer;
				bChanging = false;
				Blend = 0.f;
				StartSpell();
			}
		}
		else
		{
			SpellLeft -= Dt;
			if (SpellLeft <= 0.f)
			{
				Next = PickNext(Current, Hour);
				NextVeer = Rng.FRandRange(-0.7f, 0.7f);
				bChanging = true;
				Blend = 0.f;
				AnnounceChange();
			}
		}
	}
	const FLook L = CurrentLook();
	SampleSurroundings(CameraLocation, Generator, Hour);
	bNight = Sky && Sky->IsNight();
	ApplyLook(L, CameraLocation, Dt, Sky ? Sky->GetDaylight() : 1.f, Hour);
	UpdateLightning(L, Dt);
	if (Sky)
	{
		// Thick grey cloud takes the edge off the sunshine, hides the moon and the stars, and makes the day duller
		// (held darker: the eye adaptation would otherwise brighten a rainy day back to a sunny one).
		Sky->SetWeatherShade(1.f - 0.45f * L.Dark, 1.f - 0.95f * SmoothStep(0.45f, 0.95f, Cover), bUnderwater ? -0.3f * L.Dark : -0.6f * L.Dark);
	}
	// Under a grey sky the land is lit by the sky alone, which is blue: take the colour down and warm it a little so
	// an overcast day looks grey, not blue (not under the sea, which has its own colours).
	if (!Grade && GetOwner())
	{
		Grade = NewObject<UPostProcessComponent>(GetOwner(), TEXT("WeatherGrade"));
		Grade->bUnbound = true;
		Grade->Priority = 2.f;
		Grade->BlendWeight = 1.f;
		Grade->Settings.bOverride_ColorSaturation = true;
		Grade->Settings.bOverride_WhiteTemp = true;
		Grade->SetupAttachment(GetOwner()->GetRootComponent());
		Grade->RegisterComponent();
	}
	if (Grade)
	{
		const float Grey = bUnderwater ? 0.f : FMath::Max(SmoothStep(0.55f, 1.f, Cover) * (0.45f + 0.55f * L.Dark), Fogginess * 0.6f);
		const float Sat = 1.f - 0.42f * Grey;
		Grade->Settings.ColorSaturation = FVector4(Sat, Sat, Sat, 1.f);
		Grade->Settings.WhiteTemp = 6500.f + 1500.f * Grey;
	}
	bSnapNext = false;

	// Once, a few seconds in: what the clouds are really drawn with (a material that failed to compile draws nothing).
	static bool bCloudChecked = false;
	if (!bCloudChecked && Clouds.IsValid() && Clock - FirstClock > 12.0)
	{
		bCloudChecked = true;
		UMaterialInterface* Drawn = Clouds->GetMaterial();
		UMaterial* Base = Drawn ? Drawn->GetMaterial() : nullptr;
		FString Errors;
		if (Base)
		{
			if (const FMaterialResource* Res = Base->GetMaterialResource(GMaxRHIShaderPlatform))
			{
				for (const FString& E : Res->GetCompileErrors())
				{
					Errors += E + TEXT(" | ");
				}
				Errors += FString::Printf(TEXT("compiled %d"), Res->IsGameThreadShaderMapComplete() ? 1 : 0);
			}
		}
		UE_LOG(LogTemp, Display, TEXT("Weather: clouds drawn with %s (base %s, domain %d, cloud usage %d, mobility %d, layer %.1f+%.1f km): %s"), *GetPathNameSafe(Drawn),
			*GetNameSafe(Base), Base ? int32(Base->MaterialDomain) : -1, Base ? int32(Base->bUsedWithVolumetricCloud) : -1, int32(Clouds->Mobility.GetValue()),
			Clouds->LayerBottomAltitude, Clouds->LayerHeight, *Errors);
	}

	static double LastLog = 0.0;
	const double Now = FPlatformTime::Seconds();
	if (Now - LastLog > 10.0)
	{
		LastLog = Now;
		UE_LOG(LogTemp, Log, TEXT("Weather: %s (%s%s, %.0f s) cover %.2f precip %d %.2f wind %.1f m/s to %.0f deg temp %.1f C wet %.2f fog %.2f clouds %s mpc %s"),
			*GetWeatherName(), KindName(Current), bChanging ? *FString::Printf(TEXT(" -> %s %.2f"), KindName(Next), Blend) : TEXT(""), SpellLeft, Cover, int32(PrecipType),
			PrecipAmount, WindNow, WindToYaw, TemperatureC, Wetness, Fogginess, Clouds.IsValid() ? TEXT("ours") : TEXT("level's"), Collection ? TEXT("yes") : TEXT("no"));
	}
}

void UOceanWeather::ApplyLook(const FLook& L, const FVector& Camera, float Dt, float Daylight, float Hour)
{
	using namespace OceanWeatherImpl;
	const bool bSnap = bSnapNext;
	auto Approach = [Dt, bSnap](float From, float To, float Seconds)
	{
		return bSnap ? To : FMath::Lerp(From, To, FMath::Clamp(Dt / FMath::Max(Seconds, 0.01f), 0.f, 1.f));
	};
	Cover = L.Cover;
	Fogginess = SmoothStep(1.5f, 12.f, L.Fog);

	// --- Wind ---
	const double Veer = FMath::Lerp(double(SpellVeer), double(NextVeer), bChanging ? double(SmoothStep(0.f, 1.f, Blend)) : 0.0);
	const double Angle = PrevailingAngle + Veer + 0.45 * Wander(Clock, 1.7);
	const FVector2D Dir(FMath::Cos(Angle), FMath::Sin(Angle));
	WindToYaw = float(FRotator::ClampAxis(FMath::RadiansToDegrees(Angle)));
	const float Base = L.Wind * float(1.0 + 0.25 * Wander(Clock * 1.7, 5.3));
	const float GustAmp = 0.22f + 0.3f * L.Storm;
	const float G = float(GustAt(Clock));
	WindMean = bUnderwater ? 0.f : Base * WindFactor;
	WindNow = WindMean * (0.88f + GustAmp * G);
	WindGustTop = WindMean * (0.88f + GustAmp);
	// Out at sea the wind has a long fetch: the waves follow the open-sea wind, not the sheltered one.
	const float SeaWind = Base * 1.25f;

	// --- Temperature and the air ---
	const float Diurnal = FMath::Cos((Hour - 15.f) / 24.f * 2.f * PI);
	TemperatureC = BiomeTempC - 6.5f * AltitudeM / 1000.f + DayRange * Diurnal * (1.f - 0.55f * L.Cover) - 2.5f * L.Cover - 3.f * L.Precip - 1.5f * Fogginess;

	// --- What falls from the sky here ---
	EOceanPrecip Want = EOceanPrecip::None;
	float WantAmount = 0.f;
	bRainDriesUp = false;
	if (!bUnderwater && !bInCave)
	{
		if (L.Precip > 0.02f)
		{
			if (TemperatureC < 0.5f || AltitudeM > SnowLineM - 150.f)
			{
				Want = EOceanPrecip::Snow;
				WantAmount = L.Precip;
			}
			else
			{
				Want = EOceanPrecip::Rain;
				WantAmount = L.Precip * (1.f - 0.92f * DesertShare);
				bRainDriesUp = DesertShare > 0.5f;
			}
		}
		// A desert gale picks up the sand.
		const float Sand = DesertShare * SmoothStep(9.f, 15.f, WindMean);
		if (Sand > 0.05f && Sand > WantAmount)
		{
			Want = EOceanPrecip::Sand;
			WantAmount = Sand;
		}
	}
	if (Want != PrecipType && !bSnap)
	{
		// Let the old kind die away before the new one starts.
		PrecipAmount = FMath::Max(PrecipAmount - Dt / 1.5f, 0.f);
		if (PrecipAmount <= 0.f)
		{
			PrecipType = Want;
		}
	}
	else
	{
		PrecipType = Want;
		PrecipAmount = Approach(PrecipAmount, WantAmount, 3.f);
	}
	// The ground gets wet in a couple of minutes of rain and dries out over several (faster in the sun and the desert).
	if (PrecipType == EOceanPrecip::Rain && PrecipAmount > 0.f)
	{
		Wetness = FMath::Min(Wetness + Dt * PrecipAmount / 100.f, 1.f);
	}
	else
	{
		const float DrySeconds = 420.f / (1.f + 2.f * Daylight * (1.f - L.Cover) + 3.f * DesertShare);
		Wetness = FMath::Max(Wetness - Dt / DrySeconds, 0.f);
	}
	if (bSnap && PrecipType != EOceanPrecip::Rain)
	{
		Wetness = 0.f;
	}
	Humidity = FMath::Clamp(BaseHumidity + 25.f * L.Precip + 30.f * Fogginess + 10.f * L.Cover - 1.2f * FMath::Max(TemperatureC - 22.f, 0.f), 8.f, 100.f);

	// --- The haze ---
	if (UExponentialHeightFogComponent* F = Fog.Get())
	{
		const float SandFog = PrecipType == EOceanPrecip::Sand ? PrecipAmount : 0.f;
		// Falling snow hides the slopes it lands on if the haze is as thick as in the rain down below.
		const float FogMul = PrecipType == EOceanPrecip::Snow ? FMath::Min(L.Fog, 1.6f) : L.Fog;
		F->SetFogDensity(BaseFogDensity * FogMul * (1.f + 9.f * SandFog));
		F->SetStartDistance(BaseFogStart * (1.f - Fogginess) * (1.f - SandFog));
		if (BaseFogColor.IsAlmostBlack())
		{
			// (The haze takes its blue from the sky. Under a grey sky it greys, and blown sand adds its own colour.)
			const float Day = FMath::Max(Daylight, 0.05f);
			const float GreyAmt = SmoothStep(0.6f, 1.f, L.Cover) * (0.3f + 0.7f * L.Dark) * Day * 0.35f;
			const float Glow = SandFog * Day * 1.8f;
			F->SetFogInscatteringColor(FLinearColor(0.3f * GreyAmt + 0.42f * Glow, 0.31f * GreyAmt + 0.3f * Glow, 0.32f * GreyAmt + 0.15f * Glow));
		}
	}

	// --- Drops round the camera ---
	const float Kind = PrecipType == EOceanPrecip::Snow ? 1.f : (PrecipType == EOceanPrecip::Sand ? 2.f : 0.f);
	FVector Box(3600.0, 3600.0, 2400.0);
	FVector Vel = FVector(Dir.X, Dir.Y, 0.0) * WindNow * 85.0 + FVector(0.0, 0.0, -950.0);
	if (PrecipType == EOceanPrecip::Snow)
	{
		Box = FVector(3000.0, 3000.0, 2200.0);
		Vel = FVector(Dir.X, Dir.Y, 0.0) * WindNow * 60.0 + FVector(0.0, 0.0, -110.0);
	}
	else if (PrecipType == EOceanPrecip::Sand)
	{
		Box = FVector(2800.0, 2800.0, 1200.0);
		Vel = FVector(Dir.X, Dir.Y, 0.0) * FMath::Max(WindNow, 6.f) * 110.0 + FVector(0.0, 0.0, -25.0);
	}
	const bool bShowDrops = PrecipType != EOceanPrecip::None && PrecipAmount > 0.005f && !bUnderwater && !bInCave;
	if (bShowDrops && !PrecipMesh)
	{
		CreatePrecipMesh();
	}
	FVector Origin = FVector::ZeroVector;
	if (PrecipMesh)
	{
		if (PrecipMesh->IsVisible() != bShowDrops)
		{
			PrecipMesh->SetVisibility(bShowDrops);
		}
		if (bShowDrops)
		{
			PrecipMesh->SetWorldLocationAndRotation(Camera, FRotator::ZeroRotator);
			PrecipMesh->SetWorldScale3D(Box / 100.0);
			PrecipFall += Vel * Dt;
			for (int32 a = 0; a < 3; ++a)
			{
				PrecipFall[a] = FMath::Fmod(PrecipFall[a], Box[a]);
				// Where the drops' pattern starts, relative to the camera, in boxes (0..1).
				const double O = (PrecipFall[a] - Camera[a]) / Box[a];
				Origin[a] = O - FMath::FloorToDouble(O);
			}
		}
	}

	// --- Into the materials ---
	WindPhase += Dt * (0.7 + 0.06 * WindNow);
	CloudOffsetKm += Dir * double(Base * 1.6f + 4.f) * Dt / 1000.0;
	if (Collection)
	{
		if (UMaterialParameterCollectionInstance* P = GetCollectionInstance())
		{
			P->SetVectorParameterValue(WindDir, FLinearColor(float(Dir.X), float(Dir.Y), 0.f, 0.f));
			P->SetScalarParameterValue(WindAmp, FMath::Clamp(0.25f + WindNow / 6.f, 0.25f, 2.6f));
			P->SetScalarParameterValue(OceanWeatherImpl::WindPhase, float(FMath::Fmod(WindPhase, 100000.0)));
			P->SetScalarParameterValue(Gust, G);
			P->SetScalarParameterValue(OceanWeatherImpl::Wetness, Wetness);
			P->SetScalarParameterValue(Waves, FMath::Lerp(0.55f, 1.9f, SmoothStep(1.f, 18.f, SeaWind)));
			P->SetScalarParameterValue(Whitecaps, SmoothStep(7.f, 16.f, SeaWind));

			P->SetVectorParameterValue(PrecipOrigin, FLinearColor(float(Origin.X), float(Origin.Y), float(Origin.Z), float(Camera.Z)));
			P->SetVectorParameterValue(PrecipVel, FLinearColor(float(Vel.X), float(Vel.Y), float(Vel.Z), Kind));
			P->SetVectorParameterValue(PrecipBox, FLinearColor(float(Box.X), float(Box.Y), float(Box.Z), 0.f));
			P->SetScalarParameterValue(OceanWeatherImpl::PrecipAmount, bShowDrops ? PrecipAmount : 0.f);
			P->SetScalarParameterValue(PrecipLight, FMath::Lerp(0.04f, 0.55f, Daylight) * (1.f - 0.3f * L.Dark) + 1.2f * LightningFlash);
		}
	}
	if (CloudMID)
	{
		CloudMID->SetScalarParameterValue(CloudCover, L.Cover);
		CloudMID->SetVectorParameterValue(CloudOffset, FLinearColor(float(FMath::Fmod(CloudOffsetKm.X, 1000.0)), float(FMath::Fmod(CloudOffsetKm.Y, 1000.0)), 0.f, 0.f));
		CloudMID->SetScalarParameterValue(CloudDark, L.Dark);
		CloudMID->SetScalarParameterValue(CloudStorm, L.Storm);
	}
}

UMaterialParameterCollectionInstance* UOceanWeather::GetCollectionInstance() const
{
	UWorld* W = GetWorld();
	return (W && Collection) ? W->GetParameterCollectionInstance(Collection) : nullptr;
}

void UOceanWeather::UpdateLightning(const FLook& L, float Dt)
{
	// Now and then in a storm a flash lights the land for a moment (two or three flickers).
	LightningWait -= Dt;
	if (L.Storm > 0.6f && !bUnderwater && LightningWait <= 0.f)
	{
		LightningLeft = Rng.FRandRange(0.2f, 0.45f);
		LightningWait = Rng.FRandRange(5.f, 16.f) / L.Storm;
		if (!Lightning && GetOwner())
		{
			Lightning = NewObject<UDirectionalLightComponent>(GetOwner(), TEXT("Lightning"));
			Lightning->SetMobility(EComponentMobility::Movable);
			Lightning->SetUsingAbsoluteRotation(true);
			Lightning->SetCastShadows(false);
			Lightning->SetLightColor(FLinearColor(0.78f, 0.84f, 1.f));
			Lightning->SetIntensity(0.f);
			Lightning->SetVisibility(false);
			Lightning->SetupAttachment(GetOwner()->GetRootComponent());
			Lightning->RegisterComponent();
		}
		if (Lightning)
		{
			Lightning->SetWorldRotation(FRotator(Rng.FRandRange(-80.f, -50.f), Rng.FRandRange(0.f, 360.f), 0.f));
		}
	}
	if (LightningLeft > 0.f)
	{
		LightningLeft -= Dt;
		// Flickers: on, off, on again, fading.
		const float Phase = FMath::Sin(LightningLeft * 55.f);
		LightningFlash = (Phase > -0.3f ? 1.f : 0.12f) * FMath::Clamp(LightningLeft / 0.2f, 0.2f, 1.f);
	}
	else
	{
		LightningFlash = 0.f;
	}
	if (Lightning)
	{
		const bool bOn = LightningFlash > 0.f;
		if (Lightning->IsVisible() != bOn)
		{
			Lightning->SetVisibility(bOn);
		}
		Lightning->SetIntensity(28.f * LightningFlash);
	}
}

FString UOceanWeather::GetWeatherName() const
{
	if (bUnderwater)
	{
		return TEXT("Under the sea");
	}
	const bool bStormy = LookOf(Current).Storm > 0.6f || (bChanging && Blend > 0.5f && LookOf(Next).Storm > 0.6f);
	if (PrecipType == EOceanPrecip::Rain && PrecipAmount > 0.02f)
	{
		if (bStormy)
		{
			return TEXT("Thunderstorm");
		}
		return PrecipAmount < 0.3f ? TEXT("Light rain") : (PrecipAmount < 0.7f ? TEXT("Rain") : TEXT("Heavy rain"));
	}
	if (PrecipType == EOceanPrecip::Snow && PrecipAmount > 0.02f)
	{
		return bStormy ? TEXT("Blizzard") : (PrecipAmount < 0.3f ? TEXT("Light snow") : TEXT("Snow"));
	}
	if (PrecipType == EOceanPrecip::Sand && PrecipAmount > 0.02f)
	{
		return PrecipAmount < 0.4f ? TEXT("Blowing sand") : TEXT("Sandstorm");
	}
	if (Fogginess > 0.6f)
	{
		return TEXT("Thick fog");
	}
	if (Fogginess > 0.3f)
	{
		return TEXT("Mist");
	}
	if (bRainDriesUp)
	{
		return TEXT("Dry rain clouds");
	}
	if (Cover < 0.15f)
	{
		return bNight ? TEXT("Clear night") : TEXT("Clear skies");
	}
	if (Cover < 0.45f)
	{
		return bNight ? TEXT("A few clouds") : TEXT("Sunny spells");
	}
	return Cover < 0.85f ? TEXT("Cloudy") : TEXT("Overcast");
}

const TCHAR* UOceanWeather::KindName(EOceanWeather Kind)
{
	switch (Kind)
	{
	case EOceanWeather::Clear: return TEXT("clear");
	case EOceanWeather::Fair: return TEXT("fair");
	case EOceanWeather::Cloudy: return TEXT("cloudy");
	case EOceanWeather::Overcast: return TEXT("overcast");
	case EOceanWeather::Rain: return TEXT("rain");
	case EOceanWeather::Storm: return TEXT("storm");
	case EOceanWeather::Fog: return TEXT("fog");
	default: return TEXT("?");
	}
}

int32 UOceanWeather::Beaufort(float Ms)
{
	static const float Limits[12] = { 0.5f, 1.6f, 3.4f, 5.5f, 8.f, 10.8f, 13.9f, 17.2f, 20.8f, 24.5f, 28.5f, 32.7f };
	int32 F = 0;
	while (F < 12 && Ms >= Limits[F])
	{
		++F;
	}
	return F;
}

const TCHAR* UOceanWeather::BeaufortName(int32 Force)
{
	static const TCHAR* Names[13] = { TEXT("Calm"), TEXT("Light air"), TEXT("Light breeze"), TEXT("Gentle breeze"), TEXT("Moderate breeze"), TEXT("Fresh breeze"),
		TEXT("Strong breeze"), TEXT("Near gale"), TEXT("Gale"), TEXT("Strong gale"), TEXT("Storm"), TEXT("Violent storm"), TEXT("Hurricane") };
	return Names[FMath::Clamp(Force, 0, 12)];
}

const TCHAR* UOceanWeather::BeaufortSigns(int32 Force, bool bAtSea)
{
	static const TCHAR* Sea[13] = { TEXT("The sea is like a mirror"), TEXT("Ripples like fish scales"), TEXT("Small wavelets"), TEXT("Wavelets, a few white horses"),
		TEXT("Small waves, many white horses"), TEXT("Moderate waves, some spray"), TEXT("Large waves with white crests"), TEXT("The sea heaps up, foam in streaks"),
		TEXT("Spray blows off the crests"), TEXT("High waves, crests topple over"), TEXT("Huge waves, the sea looks white"), TEXT("Ships vanish behind the waves"),
		TEXT("The air is full of foam and spray") };
	static const TCHAR* Land[13] = { TEXT("Smoke rises straight up"), TEXT("Smoke drifts with the air"), TEXT("Leaves rustle, wind on your face"),
		TEXT("Leaves and twigs never still"), TEXT("Small branches move, dust blows"), TEXT("Small trees sway"), TEXT("Big branches move, hats fly off"),
		TEXT("Whole trees sway, hard to walk"), TEXT("Twigs break off the trees"), TEXT("Branches break"), TEXT("Trees blow down"), TEXT("Damage everywhere"),
		TEXT("Nothing stands") };
	const int32 F = FMath::Clamp(Force, 0, 12);
	return bAtSea ? Sea[F] : Land[F];
}
