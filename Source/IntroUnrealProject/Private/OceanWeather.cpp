#include "OceanWeather.h"

#include "OceanRainField.h"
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
#include "Async/Async.h"
#include "Async/ParallelFor.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "Kismet/GameplayStatics.h"
#include "Camera/PlayerCameraManager.h"
#include "GameFramework/PlayerController.h"
#include "Sound/SoundWaveProcedural.h"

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
	const FName Puddles(TEXT("Puddles")), RainRipples(TEXT("RainRipples")), SandDrift(TEXT("SandDrift")), SandBlow(TEXT("SandBlow"));
	const FName WaveOrigin(TEXT("WaveOrigin")), ShoreOrigin(TEXT("ShoreOrigin")), SeabedOrigin(TEXT("SeabedOrigin")), Tide(TEXT("Tide"));
	const FName CloudOffset2(TEXT("CloudOffset2")), CloudFlash(TEXT("Flash"));
	/** The waves' parameters: Wave0..7 = (direction x, y, wave number, height), WaveP0..7 = (phase, sharpness, reach, 0). */
	const FName& WaveName(int32 i, bool bPhase)
	{
		static const FName Names[2][OceanWaves::Num] = {
			{ TEXT("Wave0"), TEXT("Wave1"), TEXT("Wave2"), TEXT("Wave3"), TEXT("Wave4"), TEXT("Wave5"), TEXT("Wave6"), TEXT("Wave7") },
			{ TEXT("WaveP0"), TEXT("WaveP1"), TEXT("WaveP2"), TEXT("WaveP3"), TEXT("WaveP4"), TEXT("WaveP5"), TEXT("WaveP6"), TEXT("WaveP7") } };
		return Names[bPhase ? 1 : 0][i];
	}

	/** The sand streaks' pattern repeats every 44 m and 22 m: the drift wraps round at a whole number of both. */
	constexpr double SandWrap = 44000.0;

	/** The shore map: this many texels across this many cm, rebuilt when the camera is this far from its middle. */
	constexpr int32 ShoreRes = 384;
	constexpr double ShoreSizeCm = 2400000.0;
	constexpr double ShoreRebuildCm = 400000.0;

	/** The sea floor map round the camera: this many texels across this many cm (16 m each), rebuilt a kilometre on. */
	constexpr int32 SeabedRes = 256;
	constexpr double SeabedSizeCm = 409600.0;
	constexpr double SeabedRebuildCm = 100000.0;

	/**
	 * A square map of bytes as a texture the materials can read (linear, bilinear, clamped at its edges). Every map gets a
	 * name of its own: a new one made with the old one's name took the old object's place, its GPU copy was released
	 * under the materials still reading it, and they read nothing but zeros (the waves lost the shore map that way after
	 * the first few kilometres).
	 */
	UTexture2D* MakeByteTexture(int32 Res, const TArray<uint8>& Values, const TCHAR* Name)
	{
		UTexture2D* Tex = UTexture2D::CreateTransient(Res, Res, PF_G8, MakeUniqueObjectName(GetTransientPackage(), UTexture2D::StaticClass(), FName(Name)));
		if (!Tex)
		{
			return nullptr;
		}
		Tex->SRGB = false;
		Tex->Filter = TF_Bilinear;
		Tex->AddressX = TA_Clamp;
		Tex->AddressY = TA_Clamp;
		Tex->NeverStream = true;
		FTexture2DMipMap& Mip = Tex->GetPlatformData()->Mips[0];
		void* Data = Mip.BulkData.Lock(LOCK_READ_WRITE);
		FMemory::Memcpy(Data, Values.GetData(), Values.Num());
		Mip.BulkData.Unlock();
		Tex->UpdateResource();
		uint8* Copy = static_cast<uint8*>(FMemory::Malloc(Values.Num()));
		FMemory::Memcpy(Copy, Values.GetData(), Values.Num());
		FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, uint32(Res), uint32(Res));
		Tex->UpdateTextureRegions(0, 1, Region, uint32(Res), 1, Copy, [](uint8* SrcData, const FUpdateTextureRegion2D* Regions)
		{
			FMemory::Free(SrcData);
			delete Regions;
		});
		return Tex;
	}

	/** Drops round the camera (12,000 of them; how many show depends on how hard it rains). */
	constexpr int32 NumDrops = 12000;

	/**
	 * The rain shafts: a grid of ShaftGrid x ShaftGrid upright quads ShaftSpacingCm apart round the camera (54 km across),
	 * each ShaftWidthCm wide and reaching up to ShaftTopCm, under the clouds' bases.
	 */
	constexpr int32 ShaftGrid = 37; // (odd: the middle quad stands on the camera's own cell)
	constexpr double ShaftSpacingCm = 150000.0;
	constexpr double ShaftWidthCm = 290000.0;
	constexpr double ShaftTopCm = 190000.0;

	// The rain cells' parameters on the drops', the shafts' and the clouds' own instances.
	const FName RainCell(TEXT("RainCell")), RainShare(TEXT("RainShare")), ShaftLook(TEXT("ShaftLook")), ShaftLight(TEXT("ShaftLight")), ShaftSlant(TEXT("ShaftSlant"));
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
	// Every world's ocean has its own swell, from storms far away (the same world always has the same one).
	{
		FRandomStream SwellRng(Seed * 31 + 5);
		SwellBaseM = SwellRng.FRandRange(0.4f, 0.8f);
	}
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
	// (RainShare: the rain falls from the cores of the clouds, this share of the sky; showers between dry spells.)
	case EOceanWeather::Rain:     L.Cover = 0.97f; L.Precip = 0.65f; L.Wind = 8.5f; L.Fog = 2.8f; L.Dark = 0.65f; L.Storm = 0.3f; L.RainShare = 0.35f; break;
	// A gale: low racing cloud, driving rain and a huge sea, the odd flash of lightning.
	case EOceanWeather::Storm:    L.Cover = 1.f; L.Precip = 0.85f; L.Wind = 15.f; L.Fog = 3.2f; L.Dark = 0.8f; L.Storm = 0.75f; L.Lightning = 0.25f; L.RainShare = 0.55f; break;
	case EOceanWeather::Fog:      L.Cover = 0.45f; L.Wind = 1.5f; L.Fog = 14.f; L.Dark = 0.25f; break;
	// Towering black thunderheads, a downpour, lightning every few seconds; squally winds but less than a gale. The
	// downpours come from separate storm cells.
	case EOceanWeather::Thunderstorm: L.Cover = 1.f; L.Precip = 1.f; L.Wind = 10.5f; L.Fog = 3.4f; L.Dark = 0.95f; L.Storm = 1.f; L.Lightning = 1.f; L.RainShare = 0.3f; break;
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
	L.Lightning = FMath::Lerp(A.Lightning, B.Lightning, T);
	L.RainShare = FMath::Lerp(A.RainShare, B.RainShare, T);
	return L;
}

EOceanWeather UOceanWeather::PickNext(EOceanWeather From, float Hour)
{
	using E = EOceanWeather;
	// Fog mostly comes in the cool of the night and the early morning.
	const float FogW = (Hour > 2.f && Hour < 10.f) ? 2.5f : 0.5f;
	// Thunderstorms mostly build up in the heat of the afternoon.
	const float ThunderW = (Hour > 12.f && Hour < 21.f) ? 2.f : 0.6f;
	TArray<TPair<E, float>> Options;
	switch (From)
	{
	case E::Clear:    Options = { { E::Fair, 0.55f }, { E::Cloudy, 0.25f }, { E::Fog, 0.12f * FogW } }; break;
	case E::Fair:     Options = { { E::Clear, 0.35f }, { E::Cloudy, 0.45f }, { E::Rain, 0.1f }, { E::Fog, 0.06f * FogW } }; break;
	case E::Cloudy:   Options = { { E::Fair, 0.35f }, { E::Overcast, 0.35f }, { E::Rain, 0.3f }, { E::Thunderstorm, 0.08f * ThunderW } }; break;
	case E::Overcast: Options = { { E::Cloudy, 0.3f }, { E::Rain, 0.45f }, { E::Storm, 0.15f }, { E::Thunderstorm, 0.08f * ThunderW }, { E::Fog, 0.05f * FogW } }; break;
	case E::Rain:     Options = { { E::Overcast, 0.35f }, { E::Cloudy, 0.3f }, { E::Storm, 0.2f }, { E::Thunderstorm, 0.1f * ThunderW }, { E::Fair, 0.1f } }; break;
	case E::Storm:    Options = { { E::Rain, 0.55f }, { E::Overcast, 0.2f }, { E::Cloudy, 0.1f }, { E::Thunderstorm, 0.15f } }; break;
	case E::Thunderstorm: Options = { { E::Rain, 0.45f }, { E::Cloudy, 0.25f }, { E::Overcast, 0.2f }, { E::Fair, 0.1f } }; break;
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
	if (Current == EOceanWeather::Storm || Current == EOceanWeather::Thunderstorm)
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
		Puddles = L.Precip > 0.f ? 0.8f : 0.f;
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
	case EOceanWeather::Thunderstorm: Text = TEXT("Thunder rumbles in the distance. A thunderstorm is coming!"); break;
	default: break;
	}
	if (Text)
	{
		const bool bWarn = Next == EOceanWeather::Storm || Next == EOceanWeather::Thunderstorm;
		OceanWorld->ShowMessage(Text, bWarn ? EOceanMessage::Warning : EOceanMessage::Info, 6.f);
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
				C->SetViewSampleCountScale(1.2f); // smooth enough near the mountain tops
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
	// (Its own instance: it is told where the raining clouds are, which the parameter collection doesn't carry.)
	PrecipMID = UMaterialInstanceDynamic::Create(Mat, this);
	PrecipMesh->SetMaterial(0, PrecipMID);
	PrecipMesh->SetVisibility(false);
}

void UOceanWeather::SampleSurroundings(const FVector& Camera, const FProcWorldGenerator* Gen, float Hour)
{
	using namespace OceanWeatherImpl;
	bUnderwater = Camera.Z < double(SurfaceZ) - 3.0;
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

void UOceanWeather::Update(const FVector& CameraLocation, float DeltaSeconds, const TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe>& Generator, UOceanSkyCycle* Sky)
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
	if (!RainField)
	{
		// Where the rain falls: the cores of the clouds, worked out from the clouds' own maps (made in the background).
		RainField = MakeShared<FOceanRainField>();
		RainField->Start();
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
	SampleSurroundings(CameraLocation, Generator.Get(), Hour);
	bNight = Sky && Sky->IsNight();
	Season = Sky ? Sky->GetNature() : FOceanNature();
	ApplyLook(L, CameraLocation, Dt, Sky ? Sky->GetDaylight() : 1.f, Hour);
	UpdateLightning(L, CameraLocation, Dt, Generator.Get());
	// The sea after the wind (it reads the wind's direction and strength).
	{
		const double Veer = FMath::Lerp(double(SpellVeer), double(NextVeer), bChanging ? double(SmoothStep(0.f, 1.f, Blend)) : 0.0);
		const double Angle = PrevailingAngle + Veer + 0.45 * Wander(Clock, 1.7);
		const float Base = L.Wind * float(1.0 + 0.25 * Wander(Clock * 1.7, 5.3));
		// The moon: the waves are biggest on the middle day of its cycle, and the tide comes in and goes out.
		if (Sky)
		{
			const FOceanMoon& Moon = Sky->GetMoon();
			MoonBoost = Moon.WaveBoost;
			TideCm = Moon.TideM * 100.f;
		}
		UpdateSea(CameraLocation, Dt, Base * 1.25f, L.Storm, Angle, Generator, Collection ? GetCollectionInstance() : nullptr);
	}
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
		Grade->Settings.WhiteTemp = 6500.f + 1000.f * Grey;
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
			*GetNameSafe(Base), Base ? int32(Base->MaterialDomain) : -1, Base ? int32(Base->GetUsageByFlag(MATUSAGE_VolumetricCloud)) : -1, int32(Clouds->Mobility.GetValue()),
			Clouds->LayerBottomAltitude, Clouds->LayerHeight, *Errors);
	}

	static double LastLog = 0.0;
	const double Now = FPlatformTime::Seconds();
	if (Now - LastLog > 10.0)
	{
		LastLog = Now;
		UE_LOG(LogTemp, Log, TEXT("Weather: %s (%s%s, %.0f s) cover %.2f precip %d %.2f (under a cloud %.2f, here %.2f of it, %.2f of the sky raining, shafts %s) wind %.1f m/s to %.0f deg temp %.1f C wet %.2f puddles %.2f fog %.2f sand %.2f sea %.2f m swell %.2f m moon x%.2f (here %.2f m, shore %.0f m, depth %.0f cm, surface %.0f cm, tide %.0f cm) strikes %d clouds %s mpc %s"),
			*GetWeatherName(), KindName(Current), bChanging ? *FString::Printf(TEXT(" -> %s %.2f"), KindName(Next), Blend) : TEXT(""), SpellLeft, Cover, int32(PrecipType),
			PrecipAmount, PrecipStrength, RainHere, RainShareNow, (ShaftMesh && ShaftMesh->IsVisible()) ? TEXT("on") : TEXT("off"), WindNow, WindToYaw, TemperatureC, Wetness, Puddles, Fogginess, SandBlow, SeaHsM, SwellHsM, MoonBoost, GetLocalWaveHeightM(), ShoreDistM,
			DepthAt(CameraLocation.X, CameraLocation.Y), SurfaceZ, TideCm, Strikes, Clouds.IsValid() ? TEXT("ours") : TEXT("level's"), Collection ? TEXT("yes") : TEXT("no"));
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
	TemperatureC = BiomeTempC - 6.5f * AltitudeM / 1000.f + DayRange * Diurnal * (1.f - 0.55f * L.Cover) - 2.5f * L.Cover - 3.f * L.Precip - 1.5f * Fogginess
		+ Season.TempOffsetC; // (summer warmer, winter colder: a winter storm can bring snow down to the coast)

	// --- Where the rain falls ---
	// Only under the raining clouds: the cores of the clouds, a share of the sky that grows with the weather (always
	// inside the clouds). RainHere is how much of their rain comes down where the player is (0 in a dry patch between
	// showers); RainNear the most round the drops' box, so rain at its edge shows before it reaches the camera.
	RainShareNow = FMath::Min(L.RainShare, L.Cover * 0.9f);
	const bool bCells = RainField.IsValid() && RainField->Poll();
	if (bCells)
	{
		const FVector2D Off(FMath::Fmod(CloudOffsetKm.X, 1000.0), FMath::Fmod(CloudOffsetKm.Y, 1000.0));
		const FVector2D Off2(FMath::Fmod(CloudOffset2Km.X, 1000.0), FMath::Fmod(CloudOffset2Km.Y, 1000.0));
		RainHere = RainField->RainAt(Camera.X, Camera.Y, Off, Off2, L.Cover, RainShareNow);
		RainNear = RainHere;
		for (int32 k = 0; k < 4; ++k)
		{
			const double A = k * UE_HALF_PI + 0.4;
			RainNear = FMath::Max(RainNear, RainField->RainAt(Camera.X + 1800.0 * FMath::Cos(A), Camera.Y + 1800.0 * FMath::Sin(A), Off, Off2, L.Cover, RainShareNow));
		}
	}
	else
	{
		// (The first moment, before the clouds' maps are made: as it was, everywhere.)
		RainHere = RainNear = 1.f;
	}

	// --- What falls from the sky here ---
	// WantStrength is how hard it falls under a raining cloud; rain and snow come down here RainHere of that.
	EOceanPrecip Want = EOceanPrecip::None;
	float WantStrength = 0.f;
	bRainDriesUp = false;
	if (!bUnderwater && !bInCave)
	{
		if (L.Precip > 0.02f)
		{
			if (TemperatureC < 0.5f || AltitudeM > SnowLineM - 150.f)
			{
				Want = EOceanPrecip::Snow;
				WantStrength = L.Precip;
			}
			else
			{
				Want = EOceanPrecip::Rain;
				WantStrength = L.Precip * (1.f - 0.92f * DesertShare);
				bRainDriesUp = DesertShare > 0.5f;
			}
		}
		// A desert gale picks up the sand (it needs no cloud).
		const float Sand = DesertShare * SmoothStep(9.f, 15.f, WindMean);
		if (Sand > 0.05f && Sand > WantStrength * RainHere)
		{
			Want = EOceanPrecip::Sand;
			WantStrength = Sand;
		}
	}
	if (Want != PrecipType && !bSnap)
	{
		// Let the old kind die away before the new one starts.
		PrecipStrength = FMath::Max(PrecipStrength - Dt / 1.5f, 0.f);
		if (PrecipStrength <= 0.f)
		{
			PrecipType = Want;
		}
	}
	else
	{
		PrecipType = Want;
		PrecipStrength = Approach(PrecipStrength, WantStrength, 3.f);
	}
	const bool bFromClouds = PrecipType == EOceanPrecip::Rain || PrecipType == EOceanPrecip::Snow;
	PrecipAmount = PrecipStrength * (bFromClouds ? RainHere : 1.f);
	// The ground gets wet in a couple of minutes of rain and dries out over several (faster in the sun and the desert).
	if (PrecipType == EOceanPrecip::Rain && PrecipAmount > 0.02f) // (not at the very edge of a shower)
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
	// Puddles fill after a few minutes of steady rain and take a long while to dry up again.
	if (PrecipType == EOceanPrecip::Rain && PrecipAmount > 0.02f) // (not at the very edge of a shower)
	{
		Puddles = FMath::Min(Puddles + Dt * PrecipAmount / 200.f, 1.f);
	}
	else
	{
		const float DrySeconds = 1100.f / (1.f + 1.5f * Daylight * (1.f - L.Cover) + 3.f * DesertShare);
		Puddles = FMath::Max(Puddles - Dt / DrySeconds, 0.f);
	}
	if (bSnap)
	{
		Puddles = (PrecipType == EOceanPrecip::Rain) ? 0.8f : 0.f;
	}
	// A strong wind sets the dunes' sand streaming downwind (everywhere there is loose sand, seen from afar too).
	SandBlow = Approach(SandBlow, bUnderwater ? 0.f : SmoothStep(7.5f, 14.f, Base * 1.1f), 4.f);
	{
		const double Speed = 120.0 + 70.0 * WindNow; // cm/s
		SandDriftCm = FMath::Fmod(SandDriftCm + Speed * Dt, SandWrap);
	}
	Humidity = FMath::Clamp(BaseHumidity + 25.f * L.Precip + 30.f * Fogginess + 10.f * L.Cover - 1.2f * FMath::Max(TemperatureC - 22.f, 0.f), 8.f, 100.f);

	// --- The haze ---
	if (UExponentialHeightFogComponent* F = Fog.Get())
	{
		const float SandFog = PrecipType == EOceanPrecip::Sand ? PrecipAmount : 0.f;
		// Falling snow hides the slopes it lands on if the haze is as thick as in the rain down below.
		float FogMul = PrecipType == EOceanPrecip::Snow ? FMath::Min(L.Fog, 1.6f) : L.Fog;
		// Out from under the rain the air clears to an overcast day's (and the rain shafts stand out in it).
		if (L.Precip > 0.02f && bCells)
		{
			FogMul = FMath::Lerp(FMath::Min(FogMul, 1.8f), FogMul, FMath::Clamp(RainHere * 1.5f, 0.f, 1.f));
		}
		// A short render distance: haze thick enough that the land has faded out by then (about 5% of it left).
		// It starts part of the way out, so close by it is clear.
		const float WeatherFog = BaseFogDensity * FogMul * (1.f + 9.f * SandFog);
		const float ClearCm = RenderDistanceM * 100.f * 0.4f;
		const float DistanceFog = RenderDistanceM < 9500.f ? 4300.f / (RenderDistanceM * 100.f - ClearCm) : 0.f;
		const bool bDistanceHaze = DistanceFog > WeatherFog;
		F->SetFogDensity(FMath::Max(WeatherFog, DistanceFog));
		F->SetStartDistance(bDistanceHaze ? ClearCm : BaseFogStart * (1.f - Fogginess) * (1.f - SandFog));
		if (BaseFogColor.IsAlmostBlack())
		{
			// (The haze takes its blue from the sky. Under a grey sky it greys, and blown sand adds its own colour.)
			const float Day = FMath::Max(Daylight, 0.05f);
			const float GreyAmt = SmoothStep(0.6f, 1.f, L.Cover) * (0.3f + 0.7f * L.Dark) * Day * 0.35f;
			const float Glow = SandFog * Day * 1.8f;
			// (The haze that closes in a short render distance is the white of the horizon.)
			const float White = bDistanceHaze ? Day * 0.3f : 0.f;
			F->SetFogInscatteringColor(FLinearColor(0.3f * GreyAmt + 0.42f * Glow + 0.62f * White, 0.31f * GreyAmt + 0.3f * Glow + 0.78f * White, 0.32f * GreyAmt + 0.15f * Glow + 0.95f * White));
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
	// (The drops' material leaves out those outside the raining clouds, drop by drop.)
	const bool bShowDrops = PrecipType != EOceanPrecip::None && PrecipStrength > 0.005f && (!bFromClouds || RainNear > 0.002f) && !bUnderwater && !bInCave;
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
	// The higher clouds go faster and a little off the low ones' track, so clouds drift into each other and merge.
	{
		const double A2 = FMath::DegreesToRadians(35.0);
		const FVector2D Dir2(Dir.X * FMath::Cos(A2) - Dir.Y * FMath::Sin(A2), Dir.X * FMath::Sin(A2) + Dir.Y * FMath::Cos(A2));
		CloudOffset2Km += Dir2 * double(Base * 1.6f + 4.f) * 1.6 * Dt / 1000.0;
	}
	if (Collection)
	{
		if (UMaterialParameterCollectionInstance* P = GetCollectionInstance())
		{
			P->SetVectorParameterValue(WindDir, FLinearColor(float(Dir.X), float(Dir.Y), 0.f, 0.f));
			P->SetScalarParameterValue(WindAmp, FMath::Clamp(0.25f + WindNow / 6.f, 0.25f, 2.6f));
			P->SetScalarParameterValue(OceanWeatherImpl::WindPhase, float(FMath::Fmod(WindPhase, 100000.0)));
			P->SetScalarParameterValue(Gust, G);
			P->SetScalarParameterValue(OceanWeatherImpl::Wetness, Wetness);
			// (Never glassy: even on a still day the swell and a breath of air ruffle the surface.)
			P->SetScalarParameterValue(Waves, FMath::Lerp(0.8f, 1.3f, SmoothStep(1.f, 18.f, SeaWind)));
			// A few white horses from a moderate breeze on, many in a gale, more round the full moon.
			P->SetScalarParameterValue(Whitecaps, FMath::Min(SmoothStep(4.5f, 15.f, SeaWind) * MoonBoost, 1.f));

			P->SetVectorParameterValue(PrecipOrigin, FLinearColor(float(Origin.X), float(Origin.Y), float(Origin.Z), float(Camera.Z)));
			P->SetVectorParameterValue(PrecipVel, FLinearColor(float(Vel.X), float(Vel.Y), float(Vel.Z), Kind));
			P->SetVectorParameterValue(PrecipBox, FLinearColor(float(Box.X), float(Box.Y), float(Box.Z), 0.f));
			// (Under a raining cloud: the drops' material thins them out by where they are.)
			P->SetScalarParameterValue(OceanWeatherImpl::PrecipAmount, bShowDrops ? PrecipStrength : 0.f);
			P->SetScalarParameterValue(PrecipLight, FMath::Lerp(0.04f, 0.55f, Daylight) * (1.f - 0.3f * L.Dark) + 0.4f * LightningFlash);
			P->SetScalarParameterValue(OceanWeatherImpl::Puddles, Puddles);
			P->SetScalarParameterValue(RainRipples, PrecipType == EOceanPrecip::Rain ? PrecipAmount : 0.f);
			P->SetVectorParameterValue(SandDrift, FLinearColor(float(SandDriftCm), 0.f, 0.f, 0.f));
			P->SetScalarParameterValue(OceanWeatherImpl::SandBlow, SandBlow);
			// The season: leaves, flowers, blossom and fruit, pinecones, dying grass, frost and ice.
			static const FName LeafOut(TEXT("LeafOut")), LeafTurn(TEXT("LeafTurn")), Litter(TEXT("Litter")), FlowersEarly(TEXT("FlowersEarly")),
				FlowersLate(TEXT("FlowersLate")), Blossom(TEXT("Blossom")), FruitGrow(TEXT("FruitGrow")), FruitOnTree(TEXT("FruitOnTree")),
				FruitOnGround(TEXT("FruitOnGround")), Cones(TEXT("Cones")), GrassDead(TEXT("GrassDead")), Frost(TEXT("Frost")), Ice(TEXT("Ice"));
			P->SetScalarParameterValue(LeafOut, Season.LeafOut);
			P->SetScalarParameterValue(LeafTurn, Season.LeafTurn);
			P->SetScalarParameterValue(Litter, Season.Litter);
			P->SetScalarParameterValue(FlowersEarly, Season.EarlyFlowers);
			P->SetScalarParameterValue(FlowersLate, Season.LateFlowers);
			P->SetScalarParameterValue(Blossom, Season.Blossom);
			P->SetScalarParameterValue(FruitGrow, Season.FruitGrow);
			P->SetScalarParameterValue(FruitOnTree, Season.FruitOnTree);
			P->SetScalarParameterValue(FruitOnGround, Season.FruitOnGround);
			P->SetScalarParameterValue(Cones, Season.Cones);
			// (No frost, ice or winter-dead grass where the winters are warm: the deserts, the desert islands, the beaches.)
			const float Cold = FMath::Clamp((26.f - BiomeTempC) / 6.f, 0.f, 1.f);
			P->SetScalarParameterValue(GrassDead, Season.GrassDead * Cold);
			P->SetScalarParameterValue(Frost, Season.Frost * Cold);
			P->SetScalarParameterValue(Ice, Season.Ice * Cold);
		}
	}
	if (CloudMID)
	{
		CloudMID->SetScalarParameterValue(CloudCover, L.Cover);
		CloudMID->SetVectorParameterValue(CloudOffset, FLinearColor(float(FMath::Fmod(CloudOffsetKm.X, 1000.0)), float(FMath::Fmod(CloudOffsetKm.Y, 1000.0)), 0.f, 0.f));
		CloudMID->SetScalarParameterValue(CloudDark, L.Dark);
		CloudMID->SetScalarParameterValue(CloudStorm, L.Storm);
		CloudMID->SetVectorParameterValue(CloudOffset2, FLinearColor(float(FMath::Fmod(CloudOffset2Km.X, 1000.0)), float(FMath::Fmod(CloudOffset2Km.Y, 1000.0)), 0.f, 0.f));
		// The lightning lights up the clouds round the bolt from inside.
		CloudMID->SetVectorParameterValue(CloudFlash, FLinearColor(float(BoltAt.X * 1e-5), float(BoltAt.Y * 1e-5), 3.5f, 0.f));
		CloudMID->SetScalarParameterValue(FName(TEXT("FlashGlow")), CloudGlow * 6.f);
	}
	ApplyRainCells(L, Camera, FVector(Dir.X, Dir.Y, 0.0) * WindNow * 100.0, Daylight);
}

void UOceanWeather::ApplyRainCells(const FLook& L, const FVector& Camera, const FVector& WindCm, float Daylight)
{
	using namespace OceanWeatherImpl;
	// The drift of the two families of clouds, as the clouds' instance has it (the rain falls from the same clouds).
	const FLinearColor Off(float(FMath::Fmod(CloudOffsetKm.X, 1000.0)), float(FMath::Fmod(CloudOffsetKm.Y, 1000.0)), 0.f, 0.f);
	const FLinearColor Off2(float(FMath::Fmod(CloudOffset2Km.X, 1000.0)), float(FMath::Fmod(CloudOffset2Km.Y, 1000.0)), 0.f, 0.f);
	const bool bFromClouds = PrecipType == EOceanPrecip::Rain || PrecipType == EOceanPrecip::Snow;
	// (cover, share of the sky raining, the height the clouds' bend is read at, whether the drops keep to the clouds)
	const FLinearColor Cell(L.Cover, RainShareNow, float(FOceanRainField::BendAltKm), bFromClouds ? 1.f : 0.f);
	if (CloudMID)
	{
		// The raining clouds are darker, denser and lower.
		CloudMID->SetScalarParameterValue(RainShare, RainShareNow);
	}
	if (PrecipMID)
	{
		PrecipMID->SetVectorParameterValue(CloudOffset, Off);
		PrecipMID->SetVectorParameterValue(CloudOffset2, Off2);
		PrecipMID->SetVectorParameterValue(RainCell, Cell);
	}

	// --- The rain shafts, under the raining clouds round about (none where the rain is snow up a mountain: they would
	// stand grey on the white slopes; none under the sea or in a cave) ---
	const bool bShafts = L.Precip > 0.02f && RainShareNow > 0.01f && PrecipType != EOceanPrecip::Snow && !bUnderwater && !bInCave
		&& RainField.IsValid() && RainField->IsReady();
	if (bShafts && !ShaftMesh)
	{
		CreateShaftMesh();
	}
	if (!ShaftMesh)
	{
		return;
	}
	if (ShaftMesh->IsVisible() != bShafts)
	{
		ShaftMesh->SetVisibility(bShafts);
	}
	if (!bShafts || !ShaftMID)
	{
		return;
	}
	// The grid keeps to whole cells of the world (the material jitters each by its cell), so nothing jumps as it follows.
	ShaftMesh->SetWorldLocation(FVector(FMath::RoundToDouble(Camera.X / ShaftSpacingCm) * ShaftSpacingCm, FMath::RoundToDouble(Camera.Y / ShaftSpacingCm) * ShaftSpacingCm, 0.0));
	ShaftMID->SetVectorParameterValue(CloudOffset, Off);
	ShaftMID->SetVectorParameterValue(CloudOffset2, Off2);
	ShaftMID->SetVectorParameterValue(RainCell, FLinearColor(Cell.R, Cell.G, Cell.B, 1.f));
	// How thick (heavier rain, thicker curtains), how much of the bottom has dried up before it lands (over a desert the
	// rain hangs from the clouds and never reaches the ground), the grid's spacing and how far it reaches.
	const float Virga = 0.55f * FMath::Clamp((DesertShare - 0.2f) / 0.6f, 0.f, 1.f);
	ShaftMID->SetVectorParameterValue(ShaftLook, FLinearColor(0.25f + 0.3f * L.Precip, Virga, float(ShaftSpacingCm), float(ShaftSpacingCm * (ShaftGrid - 1) * 0.5)));
	// Grey-blue, as bright on screen whatever the eye has got used to (dim at night, lit by the lightning).
	const float Light = (FMath::Lerp(0.03f, 0.5f, Daylight) * (1.f - 0.3f * L.Dark) + 0.35f * LightningFlash);
	ShaftMID->SetVectorParameterValue(ShaftLight, FLinearColor(0.66f * Light, 0.7f * Light, 0.78f * Light, 0.f));
	// The rain falls at about 9.5 m/s and the wind carries it: the shafts lean downwind (half of it: they start where the
	// rain leaves the cloud, which drifts too).
	ShaftMID->SetVectorParameterValue(ShaftSlant, FLinearColor(float(WindCm.X / 950.0 * 0.5), float(WindCm.Y / 950.0 * 0.5), float(ShaftWidthCm), float(ShaftTopCm)));
}

void UOceanWeather::CreateShaftMesh()
{
	using namespace OceanWeatherImpl;
	UMaterialInterface* Mat = ShaftMaterial.LoadSynchronous();
	AActor* Owner = GetOwner();
	if (!Mat || !Owner)
	{
		static bool bWarned = false;
		if (!Mat && !bWarned)
		{
			bWarned = true;
			UE_LOG(LogTemp, Warning, TEXT("Weather: no %s (run the OceanWorld commandlet with -RainWet); no rain shafts"), *ShaftMaterial.ToSoftObjectPath().ToString());
		}
		return;
	}
	// Every shaft is a quad whose corners all sit at its cell's foot (the top two raised to the cloud base, so the bounds
	// reach up there); the material opens it out to face the camera. UV0 is the corner.
	TArray<FVector> Verts;
	TArray<int32> Tris;
	TArray<FVector> Normals;
	TArray<FVector2D> UV0;
	const int32 N = ShaftGrid;
	Verts.Reserve(N * N * 4);
	Tris.Reserve(N * N * 6);
	Normals.Init(FVector::UpVector, N * N * 4);
	UV0.Reserve(N * N * 4);
	for (int32 j = 0; j < N; ++j)
	{
		for (int32 i = 0; i < N; ++i)
		{
			const FVector Foot((i - (N - 1) * 0.5) * ShaftSpacingCm, (j - (N - 1) * 0.5) * ShaftSpacingCm, 0.0);
			const int32 Base = Verts.Num();
			const FVector2D Corners[4] = { FVector2D(0, 0), FVector2D(1, 0), FVector2D(1, 1), FVector2D(0, 1) };
			for (int32 c = 0; c < 4; ++c)
			{
				Verts.Add(Foot + FVector(0.0, 0.0, Corners[c].Y * ShaftTopCm));
				UV0.Add(Corners[c]);
			}
			Tris.Append({ Base, Base + 1, Base + 2, Base, Base + 2, Base + 3 });
		}
	}
	ShaftMesh = NewObject<UProceduralMeshComponent>(Owner, TEXT("RainShafts"));
	ShaftMesh->SetUsingAbsoluteLocation(true);
	ShaftMesh->SetUsingAbsoluteRotation(true);
	ShaftMesh->SetUsingAbsoluteScale(true);
	ShaftMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	ShaftMesh->SetCastShadow(false);
	ShaftMesh->SetCanEverAffectNavigation(false);
	ShaftMesh->bAffectDistanceFieldLighting = false;
	ShaftMesh->bAffectDynamicIndirectLighting = false;
	ShaftMesh->bVisibleInRayTracing = false;
	ShaftMesh->bVisibleInReflectionCaptures = false;
	ShaftMesh->bVisibleInRealTimeSkyCaptures = false;
	ShaftMesh->SetTranslucentSortPriority(-1); // (behind the drops round the camera)
	ShaftMesh->SetupAttachment(Owner->GetRootComponent());
	ShaftMesh->RegisterComponent();
	ShaftMesh->CreateMeshSection_LinearColor(0, Verts, Tris, Normals, UV0, TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false);
	// (The quads are opened out sideways by up to half a shaft's width past the grid.)
	ShaftMesh->SetBoundsScale(1.1f);
	ShaftMID = UMaterialInstanceDynamic::Create(Mat, this);
	ShaftMesh->SetMaterial(0, ShaftMID);
	ShaftMesh->SetVisibility(false);
}

float UOceanWeather::GetRainAt(double Xcm, double Ycm) const
{
	if (!RainField.IsValid() || !RainField->IsReady() || RainShareNow <= 0.001f)
	{
		return 0.f;
	}
	const FVector2D Off(FMath::Fmod(CloudOffsetKm.X, 1000.0), FMath::Fmod(CloudOffsetKm.Y, 1000.0));
	const FVector2D Off2(FMath::Fmod(CloudOffset2Km.X, 1000.0), FMath::Fmod(CloudOffset2Km.Y, 1000.0));
	return RainField->RainAt(Xcm, Ycm, Off, Off2, Cover, RainShareNow);
}

UMaterialParameterCollectionInstance* UOceanWeather::GetCollectionInstance() const
{
	UWorld* W = GetWorld();
	return (W && Collection) ? W->GetParameterCollectionInstance(Collection) : nullptr;
}

void UOceanWeather::UpdateLightning(const FLook& L, const FVector& Camera, float Dt, const FProcWorldGenerator* Gen)
{
	using namespace OceanWeatherImpl;
	// -OceanWorldLightningNow: a strike every couple of seconds (for the screenshot tour).
	static const bool bTestStrikes = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldLightningNow"));
	LightningWait -= Dt;
	if (L.Lightning > 0.05f && !bUnderwater && !bInCave && LightningWait <= 0.f)
	{
		LightningLeft = Rng.FRandRange(0.3f, 0.55f);
		LightningWait = bTestStrikes ? 4.f : Rng.FRandRange(4.f, 14.f) / L.Lightning;
		// Somewhere round the player, mostly a few kilometres off, now and then close by.
		float Yaw = Rng.FRandRange(0.f, 2.f * PI);
		if (bTestStrikes)
		{
			// In front of the camera, held long enough for the screenshot.
			const APlayerController* PC = GetWorld()->GetFirstPlayerController();
			Yaw = (PC && PC->PlayerCameraManager) ? FMath::DegreesToRadians(PC->PlayerCameraManager->GetCameraRotation().Yaw) + Rng.FRandRange(-0.3f, 0.3f) : Yaw;
			LightningLeft = 3.f;
		}
		const float DistM = bTestStrikes ? Rng.FRandRange(1800.f, 3500.f) : FMath::Lerp(700.f, 9000.f, FMath::Sqrt(Rng.FRand()));
		FVector Strike = Camera + FVector(FMath::Cos(Yaw), FMath::Sin(Yaw), 0.f) * DistM * 100.f;
		Strike.Z = Gen ? FMath::Max(Gen->GetHeight(Strike.X, Strike.Y), 0.0) : 0.0;
		BoltAt = Strike;
		++Strikes;
		// Some flashes stay inside the clouds; most come down as a bolt.
		const bool bBolt = bTestStrikes || Rng.FRand() < 0.7f;
		LightningPeak = bBolt ? 1.f : 0.55f;
		if (bBolt)
		{
			MakeBolt(Strike, FMath::Max(Strike.Z + 40000.0, 175000.0), Camera);
		}
		// The thunder comes later, at the speed of sound.
		const float HeardM = float(FVector::Dist(Camera, Strike) * 0.01);
		Thunders.Add({ HeardM / 343.f, HeardM });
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
			// Lit from the bolt's side, from high up.
			const FVector ToCamera = (Camera - Strike).GetSafeNormal2D();
			Lightning->SetWorldRotation(FRotator(Rng.FRandRange(-75.f, -45.f), FMath::RadiansToDegrees(FMath::Atan2(ToCamera.Y, ToCamera.X)), 0.f));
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
	// The clouds' glow swells and dies smoothly (they are drawn over several frames: flickering breaks them into dots).
	{
		const float Want = LightningLeft > 0.f ? LightningPeak * FMath::Clamp(LightningLeft / 0.3f, 0.f, 1.f) : 0.f;
		CloudGlow = FMath::Lerp(CloudGlow, Want, FMath::Clamp(Dt / (Want > CloudGlow ? 0.04f : 0.15f), 0.f, 1.f));
	}
	// Far strikes light the land less.
	const float Near = 1.f - 0.6f * SmoothStep(1000.f, 9000.f, float(FVector::Dist2D(Camera, BoltAt) * 0.01));
	if (Lightning)
	{
		const bool bOn = LightningFlash > 0.f;
		if (Lightning->IsVisible() != bOn)
		{
			Lightning->SetVisibility(bOn);
		}
		// (Held for the screenshots, it is dimmer: the eye would get used to it and everything else go black.)
		Lightning->SetIntensity((bTestStrikes ? 3.f : 28.f) * LightningFlash * LightningPeak * Near);
	}
	if (BoltMesh)
	{
		const bool bOn = LightningFlash > 0.f && LightningPeak > 0.9f;
		if (BoltMesh->IsVisible() != bOn)
		{
			BoltMesh->SetVisibility(bOn);
		}
		if (BoltMID)
		{
			BoltMID->SetScalarParameterValue(TEXT("Glow"), LightningFlash);
		}
	}
	// Thunder on its way.
	for (int32 i = Thunders.Num() - 1; i >= 0; --i)
	{
		Thunders[i].Delay -= Dt;
		if (Thunders[i].Delay <= 0.f)
		{
			PlayThunder(Thunders[i].DistanceM);
			Thunders.RemoveAtSwap(i);
		}
	}
}

void UOceanWeather::MakeBolt(const FVector& Strike, double CloudBaseZ, const FVector& Camera)
{
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}
	if (!BoltMesh)
	{
		UMaterialInterface* Mat = LightningMaterial.LoadSynchronous();
		if (!Mat)
		{
			return;
		}
		BoltMesh = NewObject<UProceduralMeshComponent>(Owner, TEXT("LightningBolt"));
		BoltMesh->SetUsingAbsoluteLocation(true);
		BoltMesh->SetUsingAbsoluteRotation(true);
		BoltMesh->SetUsingAbsoluteScale(true);
		BoltMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		BoltMesh->SetCastShadow(false);
		BoltMesh->SetCanEverAffectNavigation(false);
		BoltMesh->bAffectDistanceFieldLighting = false;
		BoltMesh->bAffectDynamicIndirectLighting = false;
		BoltMesh->bVisibleInRayTracing = false;
		BoltMesh->bVisibleInReflectionCaptures = false;
		BoltMesh->bVisibleInRealTimeSkyCaptures = false;
		BoltMesh->SetupAttachment(Owner->GetRootComponent());
		BoltMesh->RegisterComponent();
		BoltMID = UMaterialInstanceDynamic::Create(Mat, this);
		BoltMesh->SetVisibility(false);
	}
	// The main channel: the line from the cloud to the ground, broken up again and again (midpoint displacement)
	// into a jagged path; a few branches fork off it and die away.
	auto Jag = [this](const FVector& A, const FVector& B, int32 Levels, float Rough)
	{
		TArray<FVector> Pts = { A, B };
		for (int32 l = 0; l < Levels; ++l)
		{
			TArray<FVector> Finer;
			Finer.Reserve(Pts.Num() * 2);
			for (int32 i = 0; i + 1 < Pts.Num(); ++i)
			{
				const FVector Mid = (Pts[i] + Pts[i + 1]) * 0.5;
				const double Len = FVector::Dist(Pts[i], Pts[i + 1]);
				const FVector Off(Rng.FRandRange(-1.f, 1.f), Rng.FRandRange(-1.f, 1.f), Rng.FRandRange(-0.3f, 0.3f));
				Finer.Add(Pts[i]);
				Finer.Add(Mid + Off * Len * Rough);
			}
			Finer.Add(Pts.Last());
			Pts = MoveTemp(Finer);
		}
		return Pts;
	};
	const FVector Top = FVector(Strike.X + Rng.FRandRange(-30000.f, 30000.f), Strike.Y + Rng.FRandRange(-30000.f, 30000.f), CloudBaseZ);
	TArray<TArray<FVector>> Strokes;
	TArray<float> Bright;
	Strokes.Add(Jag(Top, Strike, 7, 0.22f));
	Bright.Add(1.f);
	const int32 NumBranches = Rng.RandRange(3, 6);
	const double BoltLen = FVector::Dist(Top, Strike);
	for (int32 b = 0; b < NumBranches; ++b)
	{
		const TArray<FVector>& Main = Strokes[0];
		const int32 From = Rng.RandRange(Main.Num() / 10, Main.Num() * 6 / 10);
		const FVector Start = Main[From];
		const FVector Down = (Main.Last() - Start).GetSafeNormal();
		const FVector Side = FVector(Rng.FRandRange(-1.f, 1.f), Rng.FRandRange(-1.f, 1.f), 0.f).GetSafeNormal();
		const FVector End = Start + (Down * 0.6 + Side * 0.8).GetSafeNormal() * BoltLen * Rng.FRandRange(0.12f, 0.3f);
		Strokes.Add(Jag(Start, End, 5, 0.25f));
		Bright.Add(Rng.FRandRange(0.3f, 0.55f));
	}
	// Ribbons facing the camera, a few pixels wide wherever they are; UV x runs across, UV y is the brightness.
	TArray<FVector> Verts;
	TArray<int32> Tris;
	TArray<FVector> Normals;
	TArray<FVector2D> UV;
	for (int32 s = 0; s < Strokes.Num(); ++s)
	{
		const TArray<FVector>& Pts = Strokes[s];
		const int32 Base = Verts.Num();
		for (int32 i = 0; i < Pts.Num(); ++i)
		{
			const FVector Along = Pts[FMath::Min(i + 1, Pts.Num() - 1)] - Pts[FMath::Max(i - 1, 0)];
			const FVector ToCam = Camera - Pts[i];
			const double W = FMath::Max(ToCam.Size() * 0.0016, 120.0) * (s == 0 ? 1.0 : 0.6);
			const FVector Side = FVector::CrossProduct(Along, ToCam).GetSafeNormal() * W;
			// Branches fade out towards their tips.
			const float B = Bright[s] * (s == 0 ? 1.f : 1.f - float(i) / Pts.Num());
			Verts.Add(Pts[i] - Side - Strike);
			Verts.Add(Pts[i] + Side - Strike);
			UV.Add(FVector2D(0.0, B));
			UV.Add(FVector2D(1.0, B));
			Normals.Add(ToCam.GetSafeNormal());
			Normals.Add(ToCam.GetSafeNormal());
			if (i > 0)
			{
				const int32 V = Base + i * 2;
				Tris.Append({ V - 2, V - 1, V + 1, V - 2, V + 1, V });
			}
		}
	}
	BoltMesh->SetWorldLocation(Strike);
	BoltMesh->CreateMeshSection_LinearColor(0, Verts, Tris, Normals, UV, TArray<FLinearColor>(), TArray<FProcMeshTangent>(), false);
	BoltMesh->SetMaterial(0, BoltMID);
}

void UOceanWeather::PlayThunder(float DistanceM)
{
	using namespace OceanWeatherImpl;
	UWorld* W = GetWorld();
	if (!W || bUnderwater)
	{
		return;
	}
	// Thunder made up on the spot: low rumbling noise (white noise through two smoothing filters) swelling in a few
	// rolls; a close strike starts with a sharp crack. Far thunder is longer, deeper and quieter.
	const int32 Rate = 22050;
	const float Far = SmoothStep(500.f, 8000.f, DistanceM);
	const float Seconds = FMath::Lerp(3.5f, 7.5f, Far);
	const int32 N = int32(Rate * Seconds);
	FRandomStream R(Rng.RandHelper(1 << 30));
	struct FRoll { float At, Rise, Fall, Gain; };
	TArray<FRoll> Rolls;
	const int32 NumRolls = R.RandRange(3, 6);
	for (int32 i = 0; i < NumRolls; ++i)
	{
		FRoll Roll;
		Roll.At = i == 0 ? 0.f : float(R.FRandRange(0.1f, Seconds * 0.55f));
		Roll.Rise = float(R.FRandRange(0.04f, 0.25f)) + 0.3f * Far;
		Roll.Fall = float(R.FRandRange(0.5f, 1.4f)) + Far;
		Roll.Gain = float(R.FRandRange(0.4f, 1.f));
		Rolls.Add(Roll);
	}
	const float Crack = 1.f - SmoothStep(300.f, 2200.f, DistanceM);
	const float Smooth = FMath::Lerp(0.05f, 0.018f, Far);
	TArray<float> Mix;
	Mix.SetNumUninitialized(N);
	float Lp1 = 0.f, Lp2 = 0.f, Peak = 1e-6f;
	for (int32 i = 0; i < N; ++i)
	{
		const float T = float(i) / Rate;
		const float White = R.FRandRange(-1.f, 1.f);
		Lp1 += Smooth * (White - Lp1);
		Lp2 += Smooth * (Lp1 - Lp2);
		float Env = 0.f;
		for (const FRoll& Ro : Rolls)
		{
			const float Dt = T - Ro.At;
			if (Dt > 0.f)
			{
				Env += Ro.Gain * FMath::Min(Dt / Ro.Rise, 1.f) * FMath::Exp(-FMath::Max(Dt - Ro.Rise, 0.f) / Ro.Fall);
			}
		}
		// Fade out at the very end so it doesn't click.
		Env *= FMath::Clamp((Seconds - T) / 0.4f, 0.f, 1.f);
		const float Snap = Crack * FMath::Exp(-T / 0.09f) * (White - Lp1) * 0.6f;
		Mix[i] = Lp2 * 14.f * Env + Snap;
		Peak = FMath::Max(Peak, FMath::Abs(Mix[i]));
	}
	TArray<int16> Pcm;
	Pcm.SetNumUninitialized(N);
	for (int32 i = 0; i < N; ++i)
	{
		Pcm[i] = int16(FMath::Clamp(Mix[i] / Peak * 0.95f, -1.f, 1.f) * 32000.f);
	}
	USoundWaveProcedural* Wave = NewObject<USoundWaveProcedural>(this);
	Wave->SetSampleRate(Rate);
	Wave->NumChannels = 1;
	Wave->Duration = Seconds;
	Wave->SoundGroup = SOUNDGROUP_Default;
	Wave->bLooping = false;
	Wave->QueueAudio(reinterpret_cast<const uint8*>(Pcm.GetData()), Pcm.Num() * sizeof(int16));
	const float Volume = FMath::Lerp(1.f, 0.3f, Far);
	UGameplayStatics::PlaySound2D(this, Wave, Volume);
	UE_LOG(LogTemp, Log, TEXT("Weather: thunder from %.0f m (%.1f s, volume %.2f)"), DistanceM, Seconds, Volume);
}

FString UOceanWeather::GetWeatherName() const
{
	if (bUnderwater)
	{
		return TEXT("Under the sea");
	}
	const EOceanWeather Shown = (bChanging && Blend > 0.5f) ? Next : Current;
	const bool bThunder = Shown == EOceanWeather::Thunderstorm;
	const bool bGale = Shown == EOceanWeather::Storm || WindMean >= 17.2f;
	if (PrecipType == EOceanPrecip::Rain && PrecipAmount > 0.02f)
	{
		if (bThunder)
		{
			return TEXT("Thunderstorm");
		}
		if (bGale)
		{
			return TEXT("Storm");
		}
		return PrecipAmount < 0.3f ? TEXT("Light rain") : (PrecipAmount < 0.7f ? TEXT("Rain") : TEXT("Heavy rain"));
	}
	if (PrecipType == EOceanPrecip::Snow && PrecipAmount > 0.02f)
	{
		return (bThunder || bGale) ? TEXT("Blizzard") : (PrecipAmount < 0.3f ? TEXT("Light snow") : TEXT("Snow"));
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
		return bThunder ? TEXT("Dry thunderstorm") : TEXT("Dry rain clouds");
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
	case EOceanWeather::Thunderstorm: return TEXT("thunderstorm");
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

// ----------------------------------------------------------------------------------------------------
// The sea
// ----------------------------------------------------------------------------------------------------

float UOceanWeather::ShoreAt(double X, double Y, float* OutDistM) const
{
	if (OutDistM)
	{
		*OutDistM = -1.f;
	}
	if (Shore.Res <= 0 || Shore.Values.Num() != Shore.Res * Shore.Res)
	{
		return 1.f;
	}
	// The same bilinear look-up the materials make.
	const double U = ((X - Shore.Center.X) / Shore.SizeCm + 0.5) * Shore.Res - 0.5;
	const double V = ((Y - Shore.Center.Y) / Shore.SizeCm + 0.5) * Shore.Res - 0.5;
	if (U < 0.0 || V < 0.0 || U > Shore.Res - 1.0 || V > Shore.Res - 1.0)
	{
		return 1.f;
	}
	const int32 X0 = FMath::Min(int32(U), Shore.Res - 2), Y0 = FMath::Min(int32(V), Shore.Res - 2);
	const double Fx = U - X0, Fy = V - Y0;
	auto At = [this](int32 Ix, int32 Iy) { return double(Shore.Values[Iy * Shore.Res + Ix]) / 255.0; };
	const double Value = FMath::Lerp(FMath::Lerp(At(X0, Y0), At(X0 + 1, Y0), Fx), FMath::Lerp(At(X0, Y0 + 1), At(X0 + 1, Y0 + 1), Fx), Fy);
	if (OutDistM && Value < 0.999)
	{
		*OutDistM = float(Value * OceanWaves::ShoreRampCm * 0.01);
	}
	return float(OceanWaves::ShoreCurve(Value));
}

void UOceanWeather::UpdateSea(const FVector& Camera, float Dt, float SeaWind, float StormAmt, double WindAngle,
	const TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe>& Gen, UMaterialParameterCollectionInstance* P)
{
	using namespace OceanWeatherImpl;
	// --- How big the sea is ---
	// A sea that has had time to build up under this wind (about the open-ocean rule of thumb, kept a bit smaller),
	// bigger still in a storm's squalls, and bigger again round the full moon. It builds up over a minute or two and
	// dies down slower.
	// (Never more than about 9 m: a full gale under a full moon is as big as the sea gets here.)
	const float Target = FMath::Min(FMath::Clamp(0.25f + 0.018f * SeaWind * SeaWind, 0.25f, 7.f) * (1.f + 0.2f * StormAmt) * MoonBoost, 9.f);
	// The swell: the world's own, bigger in winter (Daylight is 0 at mid winter) and when a storm is about, bigger round
	// the full moon, and wandering slowly up and down. It runs in from its own side, not with the wind.
	static const float ForcedSwell = []() { float V = -1.f; FParse::Value(FCommandLine::Get(), TEXT("OceanWorldSwell="), V); return V; }();
	const float SwellTarget = ForcedSwell >= 0.f ? ForcedSwell
		: SwellBaseM * FMath::Lerp(1.35f, 0.8f, Season.Daylight) * (1.f + 0.35f * StormAmt) * float(1.0 + 0.2 * Wander(Clock * 0.3, 9.1)) * MoonBoost;
	SwellHsM = (bSnapNext || WaveClock == 0.0 || ForcedSwell >= 0.f) ? SwellTarget : FMath::Lerp(SwellHsM, SwellTarget, FMath::Clamp(Dt / 200.f, 0.f, 1.f));
	SwellAngle = PrevailingAngle + 0.6 + 0.25 * Wander(Clock * 0.2, 3.3);
	static const float ForcedHs = []() { float V = -1.f; FParse::Value(FCommandLine::Get(), TEXT("OceanWorldWaves="), V); return V; }();
	if (ForcedHs >= 0.f)
	{
		SeaHsM = ForcedHs;
	}
	else if (bSnapNext || WaveClock == 0.0)
	{
		SeaHsM = Target;
	}
	else
	{
		SeaHsM = FMath::Lerp(SeaHsM, Target, FMath::Clamp(Dt / (Target > SeaHsM ? 70.f : 140.f), 0.f, 1.f));
	}

	// --- The waves ---
	// They run with the wind, but swing round only slowly when it turns (old swell keeps rolling).
	if (WaveAngle > 1e8 || bSnapNext)
	{
		WaveAngle = WindAngle;
	}
	else
	{
		const double Diff = FMath::UnwindRadians(WindAngle - WaveAngle);
		WaveAngle += FMath::Clamp(Diff, -0.0006 * Dt, 0.0006 * Dt);
	}
	const bool bFirst = WaveClock == 0.0;
	if (bFirst)
	{
		for (int32 i = 0; i < OceanWaves::Num; ++i)
		{
			WaveSet[i].Phase = OceanWaves::StartPhase[i];
		}
	}
	OceanWaves::Make(SeaHsM * 100.0, SwellHsM * 100.0, WaveAngle, SwellAngle, WaveSet);
	WaveClock += Dt;
	// The origin follows the camera on a coarse grid; when it moves, each wave's phase there moves with it.
	FVector2D& Origin = WaveOriginCm;
	const FVector2D NewOrigin(FMath::RoundToDouble(Camera.X / OceanWaves::OriginGrid) * OceanWaves::OriginGrid,
		FMath::RoundToDouble(Camera.Y / OceanWaves::OriginGrid) * OceanWaves::OriginGrid);
	const bool bOriginMoved = NewOrigin != Origin;
	for (int32 i = 0; i < OceanWaves::Num; ++i)
	{
		OceanWaves::FWave& W = WaveSet[i];
		double Ph = W.Phase - W.Omega * Dt;
		if (bOriginMoved && Origin.X < 1e29)
		{
			Ph += W.K * FVector2D::DotProduct(W.Dir, NewOrigin - Origin);
		}
		else if (bOriginMoved)
		{
			// The very first origin: the same waves as if it were at the middle of the world.
			Ph += W.K * FVector2D::DotProduct(W.Dir, NewOrigin);
		}
		W.Phase = FMath::Fmod(Ph, 2.0 * PI);
		if (W.Phase < 0.0)
		{
			W.Phase += 2.0 * PI;
		}
	}
	Origin = NewOrigin;

	// --- The shore map (built in the background round the camera, again when the camera has gone a long way) ---
	if (bShoreJobRunning && ShoreJob.IsReady())
	{
		bShoreJobRunning = false;
		FShoreMap Map = ShoreJob.Get();
		if (Map.Res > 0 && Map.Values.Num() == Map.Res * Map.Res)
		{
			UTexture2D* Tex = MakeByteTexture(Map.Res, Map.Values, TEXT("ShoreDistance"));
			if (Tex)
			{
				ShoreTex = Tex;
				Shore = MoveTemp(Map);
				UE_LOG(LogTemp, Log, TEXT("Weather: shore map ready round %.0f, %.0f km"), Shore.Center.X * 1e-5, Shore.Center.Y * 1e-5);
			}
		}
	}
	const bool bNeedMap = Shore.Res == 0 || FVector2D::Distance(FVector2D(Camera.X, Camera.Y), Shore.Center) > ShoreRebuildCm;
	if (bNeedMap && !bShoreJobRunning && Gen.IsValid())
	{
		bShoreJobRunning = true;
		const FVector2D Center(FMath::RoundToDouble(Camera.X / OceanWaves::OriginGrid) * OceanWaves::OriginGrid,
			FMath::RoundToDouble(Camera.Y / OceanWaves::OriginGrid) * OceanWaves::OriginGrid);
		TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> G = Gen;
		ShoreJob = Async(EAsyncExecution::ThreadPool, [G, Center]()
		{
			FShoreMap Map;
			Map.Center = Center;
			Map.SizeCm = ShoreSizeCm;
			Map.Res = ShoreRes;
			const int32 R = ShoreRes;
			const double Texel = ShoreSizeCm / R;
			// Land (and the shallows right at the beach) is 0; the sea starts far away, then the distance to the
			// nearest land spreads out from it (two sweeps of a chamfer distance transform, in texels).
			TArray<float> Dist;
			Dist.SetNumUninitialized(R * R);
			ParallelFor(R, [&](int32 y)
			{
				const double Wy = Center.Y + ((y + 0.5) / R - 0.5) * ShoreSizeCm;
				for (int32 x = 0; x < R; ++x)
				{
					const double Wx = Center.X + ((x + 0.5) / R - 0.5) * ShoreSizeCm;
					Dist[y * R + x] = G->GetHeight(Wx, Wy) > -30.0 ? 0.f : 1e9f;
				}
			}, EParallelForFlags::BackgroundPriority); // (no hurry: the game's own work goes first)
			const float D1 = 1.f, D2 = 1.41421356f;
			for (int32 y = 0; y < R; ++y)
			{
				for (int32 x = 0; x < R; ++x)
				{
					float& D = Dist[y * R + x];
					if (x > 0) D = FMath::Min(D, Dist[y * R + x - 1] + D1);
					if (y > 0)
					{
						D = FMath::Min(D, Dist[(y - 1) * R + x] + D1);
						if (x > 0) D = FMath::Min(D, Dist[(y - 1) * R + x - 1] + D2);
						if (x + 1 < R) D = FMath::Min(D, Dist[(y - 1) * R + x + 1] + D2);
					}
				}
			}
			for (int32 y = R - 1; y >= 0; --y)
			{
				for (int32 x = R - 1; x >= 0; --x)
				{
					float& D = Dist[y * R + x];
					if (x + 1 < R) D = FMath::Min(D, Dist[y * R + x + 1] + D1);
					if (y + 1 < R)
					{
						D = FMath::Min(D, Dist[(y + 1) * R + x] + D1);
						if (x + 1 < R) D = FMath::Min(D, Dist[(y + 1) * R + x + 1] + D2);
						if (x > 0) D = FMath::Min(D, Dist[(y + 1) * R + x - 1] + D2);
					}
				}
			}
			Map.Values.SetNumUninitialized(R * R);
			for (int32 i = 0; i < R * R; ++i)
			{
				const double Cm = double(Dist[i]) * Texel;
				Map.Values[i] = uint8(FMath::Clamp(FMath::RoundToInt32(Cm / OceanWaves::ShoreRampCm * 255.0), 0, 255));
			}
			return Map;
		});
	}

	// --- The sea floor round the camera (the waves can be no higher than the water is deep) ---
	UpdateSeabedMap(Camera, Gen);

	// --- Here ---
	ShoreHere = ShoreAt(Camera.X, Camera.Y, &ShoreDistM);
	const double DepthCm = DepthAt(Camera.X, Camera.Y);
	DepthHere = float(OceanWaves::DepthScale(DepthCm, OceanWaves::CrestSum(WaveSet, ShoreHere)));
	SurfaceZ = TideCm + float(OceanWaves::HeightAt(WaveSet, Camera.X - Origin.X, Camera.Y - Origin.Y, ShoreHere, DepthCm));

	// --- Into the materials ---
	if (P)
	{
		for (int32 i = 0; i < OceanWaves::Num; ++i)
		{
			const OceanWaves::FWave& W = WaveSet[i];
			P->SetVectorParameterValue(WaveName(i, false), FLinearColor(float(W.Dir.X), float(W.Dir.Y), float(W.K), float(W.Amp)));
			P->SetVectorParameterValue(WaveName(i, true), FLinearColor(float(W.Phase), float(W.Q), float(OceanWaves::MeshReach(i)), 0.f));
		}
		P->SetVectorParameterValue(WaveOrigin, FLinearColor(float(Origin.X), float(Origin.Y), 0.f, 0.f));
		P->SetVectorParameterValue(ShoreOrigin, FLinearColor(float(Shore.Center.X), float(Shore.Center.Y), float(FMath::Max(Shore.SizeCm, 1.0)), (ShoreTex && Shore.Res > 0) ? 1.f : 0.f));
		P->SetVectorParameterValue(SeabedOrigin, FLinearColor(float(Seabed.Center.X), float(Seabed.Center.Y), float(FMath::Max(Seabed.SizeCm, 1.0)),
			(SeabedTex && Seabed.Res > 0) ? 1.f : 0.f));
		P->SetScalarParameterValue(Tide, TideCm);
	}
}

void UOceanWeather::UpdateSeabedMap(const FVector& Camera, const TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe>& Gen)
{
	using namespace OceanWeatherImpl;
	if (bSeabedJobRunning && SeabedJob.IsReady())
	{
		bSeabedJobRunning = false;
		FSeabedMap Map = SeabedJob.Get();
		if (Map.Res > 0 && Map.Heights.Num() == Map.Res * Map.Res)
		{
			UTexture2D* Tex = MakeByteTexture(Map.Res, Map.Heights, TEXT("SeaFloor"));
			if (Tex)
			{
				SeabedTex = Tex;
				Seabed = MoveTemp(Map);
				UE_LOG(LogTemp, Log, TEXT("Weather: sea floor map ready round %.2f, %.2f km"), Seabed.Center.X * 1e-5, Seabed.Center.Y * 1e-5);
			}
		}
	}
	const bool bNeed = Seabed.Res == 0 || FVector2D::Distance(FVector2D(Camera.X, Camera.Y), Seabed.Center) > SeabedRebuildCm;
	if (!bNeed || bSeabedJobRunning || !Gen.IsValid())
	{
		return;
	}
	// High in the air (flying, the tour's aerial shots) the near sea floor hardly matters: only when it has none at all.
	if (Seabed.Res > 0 && Camera.Z > 300000.0)
	{
		return;
	}
	bSeabedJobRunning = true;
	const FVector2D Center(FMath::RoundToDouble(Camera.X / OceanWaves::OriginGrid) * OceanWaves::OriginGrid,
		FMath::RoundToDouble(Camera.Y / OceanWaves::OriginGrid) * OceanWaves::OriginGrid);
	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> G = Gen;
	SeabedJob = Async(EAsyncExecution::ThreadPool, [G, Center]()
	{
		FSeabedMap Map;
		Map.Center = Center;
		Map.SizeCm = SeabedSizeCm;
		Map.Res = SeabedRes;
		const int32 R = SeabedRes;
		Map.Heights.SetNumUninitialized(R * R);
		// (Texel centres, so the bilinear look-ups here and in the materials agree.)
		ParallelFor(R, [&](int32 y)
		{
			const double Wy = Center.Y + ((y + 0.5) / R - 0.5) * SeabedSizeCm;
			for (int32 x = 0; x < R; ++x)
			{
				const double Wx = Center.X + ((x + 0.5) / R - 0.5) * SeabedSizeCm;
				Map.Heights[y * R + x] = OceanWaves::EncodeSeabed(G->GetHeight(Wx, Wy) * 0.01);
			}
		}, EParallelForFlags::BackgroundPriority);
		return Map;
	});
}

bool UOceanWeather::GetSeabedAt(double X, double Y, double& OutZ) const
{
	if (Seabed.Res <= 0 || Seabed.Heights.Num() != Seabed.Res * Seabed.Res)
	{
		return false;
	}
	// The same bilinear look-up the materials make.
	const double U = ((X - Seabed.Center.X) / Seabed.SizeCm + 0.5) * Seabed.Res - 0.5;
	const double V = ((Y - Seabed.Center.Y) / Seabed.SizeCm + 0.5) * Seabed.Res - 0.5;
	if (U < 0.0 || V < 0.0 || U > Seabed.Res - 1.0 || V > Seabed.Res - 1.0)
	{
		return false;
	}
	const int32 X0 = FMath::Min(int32(U), Seabed.Res - 2), Y0 = FMath::Min(int32(V), Seabed.Res - 2);
	const double Fx = U - X0, Fy = V - Y0;
	auto At = [this](int32 Ix, int32 Iy) { return double(Seabed.Heights[Iy * Seabed.Res + Ix]) / 255.0; };
	OutZ = OceanWaves::DecodeSeabed(FMath::Lerp(FMath::Lerp(At(X0, Y0), At(X0 + 1, Y0), Fx), FMath::Lerp(At(X0, Y0 + 1), At(X0 + 1, Y0 + 1), Fx), Fy)) * 100.0;
	return true;
}

double UOceanWeather::DepthAt(double X, double Y) const
{
	double Floor = 0.0;
	return GetSeabedAt(X, Y, Floor) ? double(TideCm) - Floor : 1e7;
}

float UOceanWeather::GetSurfaceAt(double X, double Y) const
{
	return WaveOriginCm.X < 1e29 ? TideCm + float(OceanWaves::HeightAt(WaveSet, X - WaveOriginCm.X, Y - WaveOriginCm.Y, ShoreAt(X, Y), DepthAt(X, Y))) : TideCm;
}

const TCHAR* UOceanWeather::SeaStateName(float HsM)
{
	// The sailors' (Douglas) sea state scale.
	if (HsM < 0.1f) return TEXT("Calm");
	if (HsM < 0.5f) return TEXT("Smooth");
	if (HsM < 1.25f) return TEXT("Slight");
	if (HsM < 2.5f) return TEXT("Moderate");
	if (HsM < 4.f) return TEXT("Rough");
	if (HsM < 6.f) return TEXT("Very rough");
	if (HsM < 9.f) return TEXT("High");
	return TEXT("Very high");
}
