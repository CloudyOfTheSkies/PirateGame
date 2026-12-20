#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OceanWaves.h"
#include "OceanCalendar.h"
#include "Async/Future.h"
#include "OceanWeather.generated.h"

class FProcWorldGenerator;
class UOceanSkyCycle;
class UMaterialInterface;
class UMaterialParameterCollection;
class UMaterialParameterCollectionInstance;
class UProceduralMeshComponent;
class UDirectionalLightComponent;
class UExponentialHeightFogComponent;
class UVolumetricCloudComponent;
class UTexture2D;
class FOceanRainField;

/** The kinds of weather that pass over the whole world, one after another. */
UENUM(BlueprintType, meta = (ScriptName = "OceanWeatherKind"))
enum class EOceanWeather : uint8
{
	Clear,
	Fair,     // sunny spells between a few clouds
	Cloudy,
	Overcast,
	Rain,
	Storm,        // a gale: driving rain, huge seas, now and then lightning
	Fog,
	Thunderstorm, // towering black clouds, a downpour, lightning and thunder (after Fog: saved games keep their numbers)
	Count UMETA(Hidden)
};

/** What falls from the sky where the player is (the same rain is snow up a mountain and dries up over a desert). */
UENUM(BlueprintType)
enum class EOceanPrecip : uint8
{
	None,
	Rain,
	Snow,
	Sand, // blown sand in a desert gale
};

/**
 * Wind and weather for the ocean world. Spells of weather (clear, fair, cloudy, overcast, rain, storm, thunderstorm, fog) follow
 * each other every quarter of an hour or so, blending over a minute and a half. The wind blows mostly from one
 * side of the world (the way the desert dunes lie), veers as the weather changes and gusts; it is stronger at sea
 * and up mountains and weaker among trees. What you see:
 *  - clouds (the level's volumetric clouds get our own cloud material) that cover the sky and drift with the wind,
 *  - trees, grass and weeds that sway harder and lean further as the wind gets up, whitecaps on a rough sea,
 *  - rain streaks (snowflakes up high, blown sand in a desert gale) round the camera, wet dark ground after rain,
 *  - rain only under the raining clouds (their cores, FOceanRainField): showers with dry spells between, darker clouds
 *    over them, and grey rain shafts hanging under the far ones,
 *  - thicker haze in rain and a real fog, dimmer sunshine under thick cloud, lightning bolts and thunder,
 *  - waves that grow with the wind (a storm whips up a big sea) and are bigger the further out from the shore,
 *  - puddles and wet, glossy mud after rain, sand streaming over the dunes in a sandstorm.
 * The values the materials need go through the MPC_OW_Weather parameter collection. The world actor calls Update
 * every frame while playing, after it has moved the camera (it does not run in the editor).
 */
UCLASS(ClassGroup = (OceanWorld))
class INTROUNREALPROJECT_API UOceanWeather : public UActorComponent
{
	GENERATED_BODY()

public:
	UOceanWeather();

	/** Shortest spell of one kind of weather, in real minutes. */
	UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "1"))
	float MinSpellMinutes = 7.f;

	/** Longest spell of one kind of weather, in real minutes. */
	UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "1"))
	float MaxSpellMinutes = 18.f;

	/** Seconds one kind of weather takes to turn into the next. */
	UPROPERTY(EditAnywhere, Category = "Weather", meta = (ClampMin = "1"))
	float ChangeSeconds = 100.f;

	/** The weather changes by itself (off for the screenshot tour and the performance test). */
	UPROPERTY(EditAnywhere, Category = "Weather")
	bool bRunning = true;

	/** The values the plant, ground, sea, cloud and rain materials read. */
	UPROPERTY(EditAnywhere, Category = "Weather")
	TSoftObjectPtr<UMaterialParameterCollection> Parameters = TSoftObjectPtr<UMaterialParameterCollection>(FSoftObjectPath(TEXT("/Game/OceanWorld/Materials/MPC_OW_Weather.MPC_OW_Weather")));

	/** Put on the level's volumetric clouds. */
	UPROPERTY(EditAnywhere, Category = "Weather")
	TSoftObjectPtr<UMaterialInterface> CloudMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/OceanWorld/Materials/M_OW_Clouds.M_OW_Clouds")));

	/**
	 * How far the land is drawn (m, set by the world actor from the settings). A short distance thickens the haze so
	 * the land fades out before it ends.
	 */
	float RenderDistanceM = 10000.f;

	/** The glowing lightning bolts. */
	UPROPERTY(EditAnywhere, Category = "Weather")
	TSoftObjectPtr<UMaterialInterface> LightningMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/OceanWorld/Materials/M_OW_Lightning.M_OW_Lightning")));

	/** Rain streaks, snowflakes and blown sand. */
	UPROPERTY(EditAnywhere, Category = "Weather")
	TSoftObjectPtr<UMaterialInterface> PrecipMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/OceanWorld/Materials/M_OW_Precip.M_OW_Precip")));

	/** The grey curtains of rain under the raining clouds, seen from afar. */
	UPROPERTY(EditAnywhere, Category = "Weather")
	TSoftObjectPtr<UMaterialInterface> ShaftMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/OceanWorld/Materials/M_OW_RainShafts.M_OW_RainShafts")));

	/** Moves the weather on by DeltaSeconds and shows it round the camera. */
	void Update(const FVector& CameraLocation, float DeltaSeconds, const TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe>& Generator, UOceanSkyCycle* Sky);

	/** Turns the weather to Kind (at once, or over ChangeSeconds) and keeps it for a whole spell. */
	void SetWeather(EOceanWeather Kind, bool bInstant);
	/** The world's seed: the wind's home direction and the order of the weather come from it. */
	void SetWorld(int32 Seed, double PrevailingWindAngle);

	// --- What the captain's log shows ---

	EOceanWeather GetKind() const { return Current; }
	EOceanWeather GetNextKind() const { return Next; }
	bool IsChanging() const { return bChanging; }
	/** Seconds until the next change of weather starts (0 while it is changing). */
	float GetSecondsToChange() const { return bChanging ? 0.f : FMath::Max(SpellLeft, 0.f); }
	/** "Heavy rain", "Snow", "Sandstorm", "Clear night", ... for where the player is. */
	FString GetWeatherName() const;
	static const TCHAR* KindName(EOceanWeather Kind);

	/** Wind where the player is, m/s: now (with the gusts), the mean, and the strongest gusts. */
	float GetWindSpeed() const { return WindNow; }
	float GetWindMean() const { return WindMean; }
	float GetGustSpeed() const { return WindGustTop; }
	/** Which way the wind blows to, as a yaw in degrees (0 = north, 90 = east). It comes from the opposite side. */
	float GetWindToYaw() const { return WindToYaw; }
	/** 0..1 how much of the sky is cloud. */
	float GetCloudCover() const { return Cover; }
	float GetTemperatureC() const { return TemperatureC; }
	/** Relative humidity, percent. */
	float GetHumidity() const { return Humidity; }
	EOceanPrecip GetPrecipType() const { return PrecipType; }
	/** 0..1 how hard it is raining (or snowing) here. */
	float GetPrecipAmount() const { return PrecipAmount; }
	/**
	 * Rain and snow fall only under the raining clouds (FOceanRainField): 0..1 how much of their rain falls where the player
	 * is (0 in a dry patch between them), and the share of the sky raining now.
	 */
	float GetRainHere() const { return RainHere; }
	float GetRainShare() const { return RainShareNow; }
	/** 0..1 how hard it would rain right under a raining cloud now. */
	float GetPrecipStrength() const { return PrecipStrength; }
	/** How hard it rains (0..1) at any world point near the player, by the raining clouds (0 when there is no rain about). */
	float GetRainAt(double Xcm, double Ycm) const;
	/** 0..1 how wet the ground is. */
	float GetWetness() const { return Wetness; }
	/** 0..1 how thick the fog is. */
	float GetFogginess() const { return Fogginess; }
	bool IsUnderwater() const { return bUnderwater; }
	bool IsAtSea() const { return bAtSea; }
	/** The water temperature, when the player is in the sea. */
	float GetWaterTemperatureC() const { return WaterTemperatureC; }

	/** 0..1 how much water stands in the puddles. */
	float GetPuddles() const { return Puddles; }
	/** 0..1 how hard the sand is blowing over the dunes here. */
	float GetSandBlow() const { return SandBlow; }

	// --- The sea ---

	/** The significant wave height out on the open sea (m): it builds up with the wind. */
	float GetWaveHeightM() const { return SeaHsM; }
	/** The height of the long swell rolling in from far away (m). */
	float GetSwellHeightM() const { return SwellHsM; }
	/** The significant wave height where the player is (m): smaller near the shore and in shallow water. */
	float GetLocalWaveHeightM() const { return SeaHsM * float(FMath::Lerp(OceanWaves::ShoreMin, 1.0, double(ShoreHere)) * DepthHere); }
	/** How much bigger than usual the waves are for the moon (1, up to 1.8 on the middle day of the lunar cycle). */
	float GetMoonWaveBoost() const { return MoonBoost; }
	/** The tide: how far the still water stands above its mean level now (cm). */
	float GetTideZ() const { return TideCm; }
	/** The sea floor (cm, sea level 0) at a point near the camera, or false off the map of it. */
	bool GetSeabedAt(double X, double Y, double& OutZ) const;
	/** The map of the sea floor round the camera (the sea materials read it), or null before the first one. */
	UTexture2D* GetSeabedTexture() const { return SeabedTex; }
	/** How far the nearest shore is (m), or -1 if not known yet (or further than the map reaches). */
	float GetShoreDistanceM() const { return ShoreDistM; }
	/** Height of the sea surface under the camera (cm, sea level 0): a wave crest or a trough. */
	float GetSurfaceZ() const { return SurfaceZ; }
	/** Height of the sea surface (cm) at any point near the camera, now. */
	float GetSurfaceAt(double X, double Y) const;
	/** The distance-from-shore map round the camera (the sea materials read it), or null before the first one. */
	UTexture2D* GetShoreTexture() const { return ShoreTex; }
	/** The sailors' name for a sea of that significant height (m): "Calm", "Slight", "Rough", "High"... */
	static const TCHAR* SeaStateName(float HsM);
	/** Lightning strikes so far. */
	int32 GetStrikes() const { return Strikes; }

	/** The Beaufort wind force (0 calm .. 12 hurricane) and its sailors' name. */
	static int32 Beaufort(float MetresPerSecond);
	static const TCHAR* BeaufortName(int32 Force);
	/** What a wind of that force does, at sea or on land. */
	static const TCHAR* BeaufortSigns(int32 Force, bool bAtSea);

	virtual void BeginPlay() override;

private:
	struct FLook
	{
		float Cover = 0.f;   // share of the sky under cloud
		float Precip = 0.f;  // 0..1 rain
		float Wind = 0.f;    // m/s at ground level
		float Fog = 1.f;     // haze density multiplier
		float Dark = 0.f;    // 0..1 how grey and thick the clouds are
		float Storm = 0.f;   // 0..1 tall storm clouds
		float Lightning = 0.f; // 0..1 how often lightning strikes
		float RainShare = 0.f; // 0..1 the share of the sky the rain falls from (the cores of the clouds)
	};
	static FLook LookOf(EOceanWeather Kind);
	FLook CurrentLook() const;
	EOceanWeather PickNext(EOceanWeather From, float Hour);
	void StartSpell();
	void FindLevelPieces();
	void CreatePrecipMesh();
	/** The rain shafts: a grid of upright quads round the camera, which M_OW_RainShafts turns to face it and shows under the rain. */
	void CreateShaftMesh();
	/** Where the rain falls, and how the drops and the shafts show it (after the wind and the precipitation are known). */
	void ApplyRainCells(const FLook& L, const FVector& Camera, const FVector& Vel, float Daylight);
	void AnnounceChange() const;
	/** Where the player is: biome, height, snow line... (re-sampled a few times a second). */
	void SampleSurroundings(const FVector& Camera, const FProcWorldGenerator* Gen, float Hour);
	void ApplyLook(const FLook& L, const FVector& Camera, float DeltaSeconds, float Daylight, float Hour);
	void UpdateLightning(const FLook& L, const FVector& Camera, float DeltaSeconds, const FProcWorldGenerator* Gen);
	/** A jagged glowing bolt from the cloud base down to Strike (the ground or the sea), facing Camera. */
	void MakeBolt(const FVector& Strike, double CloudBaseZ, const FVector& Camera);
	/** Synthesised thunder for a strike DistanceM away (a crack close by, a long low rumble far off). */
	void PlayThunder(float DistanceM);
	/** The sea: its height from the wind, the waves, the shore map, all into the materials. */
	void UpdateSea(const FVector& Camera, float DeltaSeconds, float SeaWind, float StormAmt, double WindAngle,
		const TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe>& Gen, class UMaterialParameterCollectionInstance* P);
	/** 0..1 how far out to sea a point is by the shore map (1 off the map), and the distance to the shore (m, -1 off the map). */
	float ShoreAt(double X, double Y, float* OutDistM = nullptr) const;
	/** The still water's depth at a point (cm; very deep off the sea floor map). */
	double DepthAt(double X, double Y) const;
	/** Starts building the sea floor map round the camera when it is needed, and takes it when it is ready. */
	void UpdateSeabedMap(const FVector& Camera, const TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe>& Gen);
	UMaterialParameterCollectionInstance* GetCollectionInstance() const;

	EOceanWeather Current = EOceanWeather::Fair;
	EOceanWeather Next = EOceanWeather::Fair;
	bool bChanging = false;
	float Blend = 0.f;          // 0..1 through a change
	float SpellLeft = 600.f;    // seconds of this spell left
	float SpellVeer = 0.f;      // radians the wind is turned from its home direction in this spell
	float NextVeer = 0.f;
	FRandomStream Rng;
	double PrevailingAngle = 0.6;
	double Clock = 0.0;         // seconds of weather so far
	double FirstClock = -1.0;

	// Where the player is
	FVector LastSampleAt = FVector(1e30);
	double LastSampleTime = -1.0;
	float BiomeTempC = 18.f, DayRange = 6.f, BaseHumidity = 60.f, DesertShare = 0.f, TreeShelter = 0.f, SeaShare = 0.f;
	float SnowLineM = 1e6f, GroundM = 0.f, AltitudeM = 0.f;
	float WindFactor = 1.f;     // how much stronger (at sea, up high) or weaker (among trees) the wind is here
	bool bUnderwater = false;
	bool bAtSea = false;
	bool bInCave = false;
	bool bNight = false;
	bool bSnapNext = false;     // the next update jumps straight to the new weather (no fading)

	// The weather there
	float Cover = 0.f;
	float WindMean = 4.f, WindNow = 4.f, WindGustTop = 4.f, WindToYaw = 0.f;
	float TemperatureC = 18.f, WaterTemperatureC = 22.f, Humidity = 60.f;
	EOceanPrecip PrecipType = EOceanPrecip::None;
	float PrecipAmount = 0.f, Wetness = 0.f, Fogginess = 0.f;
	bool bRainDriesUp = false;  // rain clouds over a desert
	/** How hard it rains under a raining cloud (the amount here is this times RainHere); the share of the sky raining. */
	float PrecipStrength = 0.f;
	float RainHere = 1.f, RainNear = 1.f, RainShareNow = 0.f;
	/** Rain falls from the clouds' cores (the CPU's copy of what the materials work out). */
	TSharedPtr<FOceanRainField> RainField;

	// What it moves
	double WindPhase = 0.0;
	FVector2D CloudOffsetKm = FVector2D::ZeroVector;
	FVector PrecipFall = FVector::ZeroVector;
	float LightningLeft = 0.f, LightningWait = 8.f, LightningFlash = 0.f, LightningPeak = 1.f;
	float CloudGlow = 0.f;
	FVector BoltAt = FVector::ZeroVector;
	int32 Strikes = 0;
	struct FThunder
	{
		float Delay = 0.f;
		float DistanceM = 0.f;
	};
	TArray<FThunder> Thunders;
	float Puddles = 0.f;
	/** What the season is doing (from the sky's calendar): warmer or colder, and the plants' and the ground's look. */
	FOceanNature Season;
	double SandDriftCm = 0.0; // how far the blown sand has streamed downwind (wraps round)
	float SandBlow = 0.f;
	FVector2D CloudOffset2Km = FVector2D(37.0, 11.0);

	// The sea
	float SeaHsM = 0.5f;
	/** The swell: how high (m) and which way it runs (radians); how big the world's swell is on an ordinary day (m). */
	float SwellHsM = 0.5f;
	double SwellAngle = 0.0;
	float SwellBaseM = 0.55f;
	/** The moon's say (from the sky's calendar): the waves' boost and the tide (cm above the mean). */
	float MoonBoost = 1.f;
	float TideCm = 0.f;
	/** 0..1 how much of the waves the depth of the water leaves where the camera is. */
	float DepthHere = 1.f;
	float ShoreHere = 1.f, ShoreDistM = -1.f;
	float SurfaceZ = 0.f;
	double WaveClock = 0.0;
	double WaveAngle = 1e9;                         // radians the waves run towards (lags the wind)
	FVector2D WaveOriginCm = FVector2D(1e30, 1e30); // the point the waves' phases are kept at
	OceanWaves::FWave WaveSet[OceanWaves::Num];
	/** The distance-from-shore map: Res x Res texels over SizeCm round Center (0 on land and at the shore .. 255 far out). */
	struct FShoreMap
	{
		FVector2D Center = FVector2D::ZeroVector;
		double SizeCm = 0.0;
		int32 Res = 0;
		TArray<uint8> Values;
	};
	FShoreMap Shore;
	TFuture<FShoreMap> ShoreJob;
	bool bShoreJobRunning = false;
	/** The sea floor round the camera: Res x Res heights over SizeCm round Center, as OceanWaves::EncodeSeabed bytes (the
	 *  materials read the same texture). */
	struct FSeabedMap
	{
		FVector2D Center = FVector2D::ZeroVector;
		double SizeCm = 0.0;
		int32 Res = 0;
		TArray<uint8> Heights;
	};
	FSeabedMap Seabed;
	TFuture<FSeabedMap> SeabedJob;
	bool bSeabedJobRunning = false;
	bool bAnnounce = false;

	float BaseFogDensity = 0.004f;
	float BaseFogStart = 3000.f;
	FLinearColor BaseFogColor = FLinearColor::Black;
	bool bLevelPiecesFound = false;

	TWeakObjectPtr<UExponentialHeightFogComponent> Fog;
	TWeakObjectPtr<UVolumetricCloudComponent> Clouds;

	UPROPERTY(Transient)
	TObjectPtr<UMaterialParameterCollection> Collection;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> CloudMID;
	/** Greyer, less saturated colours under a grey sky (the only light left is the blue sky's). */
	UPROPERTY(Transient)
	TObjectPtr<class UPostProcessComponent> Grade;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> PrecipMesh;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> PrecipMID;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> ShaftMesh;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> ShaftMID;
	UPROPERTY(Transient)
	TObjectPtr<UDirectionalLightComponent> Lightning;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> BoltMesh;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInstanceDynamic> BoltMID;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> ShoreTex;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> SeabedTex;
};
