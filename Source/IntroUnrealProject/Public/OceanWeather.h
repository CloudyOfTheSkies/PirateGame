#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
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

/** The kinds of weather that pass over the whole world, one after another. */
UENUM(BlueprintType, meta = (ScriptName = "OceanWeatherKind"))
enum class EOceanWeather : uint8
{
	Clear,
	Fair,     // sunny spells between a few clouds
	Cloudy,
	Overcast,
	Rain,
	Storm,    // wind, heavy rain and lightning
	Fog,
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
 * Wind and weather for the ocean world. Spells of weather (clear, fair, cloudy, overcast, rain, storm, fog) follow
 * each other every quarter of an hour or so, blending over a minute and a half. The wind blows mostly from one
 * side of the world (the way the desert dunes lie), veers as the weather changes and gusts; it is stronger at sea
 * and up mountains and weaker among trees. What you see:
 *  - clouds (the level's volumetric clouds get our own cloud material) that cover the sky and drift with the wind,
 *  - trees, grass and weeds that sway harder and lean further as the wind gets up, whitecaps on a rough sea,
 *  - rain streaks (snowflakes up high, blown sand in a desert gale) round the camera, wet dark ground after rain,
 *  - thicker haze in rain and a real fog, dimmer sunshine under thick cloud, lightning in a storm.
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

	/** Rain streaks, snowflakes and blown sand. */
	UPROPERTY(EditAnywhere, Category = "Weather")
	TSoftObjectPtr<UMaterialInterface> PrecipMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/OceanWorld/Materials/M_OW_Precip.M_OW_Precip")));

	/** Moves the weather on by DeltaSeconds and shows it round the camera. */
	void Update(const FVector& CameraLocation, float DeltaSeconds, const FProcWorldGenerator* Generator, UOceanSkyCycle* Sky);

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
	/** 0..1 how wet the ground is. */
	float GetWetness() const { return Wetness; }
	/** 0..1 how thick the fog is. */
	float GetFogginess() const { return Fogginess; }
	bool IsUnderwater() const { return bUnderwater; }
	bool IsAtSea() const { return bAtSea; }
	/** The water temperature, when the player is in the sea. */
	float GetWaterTemperatureC() const { return WaterTemperatureC; }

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
		float Storm = 0.f;   // 0..1 tall storm clouds, lightning
	};
	static FLook LookOf(EOceanWeather Kind);
	FLook CurrentLook() const;
	EOceanWeather PickNext(EOceanWeather From, float Hour);
	void StartSpell();
	void FindLevelPieces();
	void CreatePrecipMesh();
	void AnnounceChange() const;
	/** Where the player is: biome, height, snow line... (re-sampled a few times a second). */
	void SampleSurroundings(const FVector& Camera, const FProcWorldGenerator* Gen, float Hour);
	void ApplyLook(const FLook& L, const FVector& Camera, float DeltaSeconds, float Daylight, float Hour);
	void UpdateLightning(const FLook& L, float DeltaSeconds);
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

	// What it moves
	double WindPhase = 0.0;
	FVector2D CloudOffsetKm = FVector2D::ZeroVector;
	FVector PrecipFall = FVector::ZeroVector;
	float LightningLeft = 0.f, LightningWait = 8.f, LightningFlash = 0.f;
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
	TObjectPtr<UDirectionalLightComponent> Lightning;
};
