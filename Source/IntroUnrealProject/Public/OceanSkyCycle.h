#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "OceanCalendar.h"
#include "OceanSkyCycle.generated.h"

class UDirectionalLightComponent;
class UExponentialHeightFogComponent;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UPostProcessComponent;
class UStaticMeshComponent;

/**
 * Day and night for the ocean world. The level's sun goes round the sky (a whole day and night in DayLengthMinutes of
 * play): it rises in the east, stands highest at noon and sets in the west. At night a moon gives a faint blue light,
 * stars come out and slowly turn round the pole, the haze and the sea's sky reflections dim, and the exposure is held
 * lower so the night looks like night. The level's sun is placed at StartHour, so the daytime look is the same as ever.
 * The owning world actor calls Update every frame while playing (it does not run in the editor).
 */
UCLASS(ClassGroup = (OceanWorld))
class INTROUNREALPROJECT_API UOceanSkyCycle : public UActorComponent
{
	GENERATED_BODY()

public:
	UOceanSkyCycle();

	/** Real minutes for a whole day and night (120 = two hours). */
	UPROPERTY(EditAnywhere, Category = "Day and Night", meta = (ClampMin = "1"))
	float DayLengthMinutes = 120.f;

	/** The hour (0-24) the level's sun is placed at, and the hour a new world starts at. */
	UPROPERTY(EditAnywhere, Category = "Day and Night", meta = (ClampMin = "0", ClampMax = "24"))
	float StartHour = 10.f;

	/** Time passes (off for the screenshot tour and the performance test). */
	UPROPERTY(EditAnywhere, Category = "Day and Night")
	bool bRunning = true;

	/** The clock reads in 24 hours (14:30) or in 12 (2:30 pm): a Player setting. */
	bool b24HourClock = true;

	/** How bright the moonlight is next to the sun's (at full moon: less of the moon is lit the rest of the cycle). */
	UPROPERTY(EditAnywhere, Category = "Day and Night", meta = (ClampMin = "0"))
	float MoonBrightness = 0.06f;

	/** The moon's disc (drawn with its phase: the lit part faces the sun). Without it the sky draws a plain disc. */
	UPROPERTY(EditAnywhere, Category = "Day and Night")
	TSoftObjectPtr<UMaterialInterface> MoonMaterial = TSoftObjectPtr<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/OceanWorld/Materials/M_OW_Moon.M_OW_Moon")));

	/** How wide the moon looks (degrees: the real one is about half a degree). */
	UPROPERTY(EditAnywhere, Category = "Day and Night", meta = (ClampMin = "0.1"))
	float MoonSizeDeg = 1.4f;

	/** Exposure lowered by this many stops at night (the eye adaptation would otherwise make night as bright as day). */
	UPROPERTY(EditAnywhere, Category = "Day and Night")
	float NightExposureBias = -2.f;

	/** The stars (drawn on a huge dome kept round the camera). */
	UPROPERTY(EditAnywhere, Category = "Day and Night")
	TObjectPtr<UMaterialInterface> StarMaterial;

	/** How bright the stars are. */
	UPROPERTY(EditAnywhere, Category = "Day and Night", meta = (ClampMin = "0"))
	float StarBrightness = 6.f;

	float GetHour() const { return Hour; }
	/** Sets the time of day (the same day). */
	void SetHour(float InHour);

	// --- The calendar (see OceanCalendar): days go by as the sky turns, and the year's seasons with them ---

	/** The world's seed: how long each season lasts comes from it. */
	void SetCalendarSeed(int32 Seed);
	/** Days since the world's first year began (the fraction is the time of day). */
	double GetWorldDay() const { return DayNumber + Hour / 24.0; }
	/** Jumps to that day and time. */
	void SetWorldDay(double WorldDay);
	const FOceanDate& GetDate() const { return Date; }
	/** The moon and the tide now (see FOceanMoon). */
	const FOceanMoon& GetMoon() const { return MoonNow; }
	/** "Waxing gibbous, day 8 of 19 (full moon on day 10)" */
	FString GetMoonText() const;
	/** Unit vector to the moon now. */
	FVector GetToMoon() const;
	int32 GetCalendarSeed() const { return CalendarSeed; }
	const FOceanNature& GetNature() const { return Nature; }
	/** "Mid autumn, day 3 of 9" */
	FString GetSeasonText() const;
	/** Hours from sunrise to sunset today (longest at midsummer, shortest at midwinter). */
	double GetDaylightHours() const;
	/** 1 in full daylight, 0 at night (how bright the sky is). */
	float GetDaylight() const { return Daylight; }
	/** The exposure bias for the time of day (stops). */
	float GetExposureBias() const { return ExposureBias; }
	bool IsNight() const { return Daylight < 0.25f; }
	/** "14:05" */
	FString GetClockText() const;
	/** "morning", "night", ... */
	FString GetPartOfDay() const;
	/** Which way the sun was when the level was loaded (the snow is laid out by it and must not move with the sun). */
	bool GetBaseSunDirection(FVector& OutToSun) const;

	/** Moves time on by DeltaSeconds and lights the sky for it (the camera is where the star dome goes). */
	void Update(const FVector& CameraLocation, float DeltaSeconds);

	/**
	 * The weather's say: how much of the sunshine gets through the clouds, and of the moon and the stars (0..1 each),
	 * and how many stops darker the exposure is held under a grey sky (the eye adaptation would brighten it back).
	 */
	void SetWeatherShade(float SunScale, float NightSkyScale, float ExposureStops)
	{
		WeatherSun = SunScale;
		WeatherNight = NightSkyScale;
		WeatherStops = ExposureStops;
	}

	virtual void BeginPlay() override;

private:
	/** The sun's path is a circle round the sky fitted so it passes the level's sun at StartHour. */
	void FitSunPath();
	/** Unit vector to the sun at an hour of the day. */
	FVector ToSunAt(double InHour) const;
	/** Unit vector to something going round the sky like the sun, at that hour angle and declination (radians). */
	FVector ToBodyAt(double InHour, double Decl) const;
	/** Places the moon's disc in the sky round the camera, lit on the sun's side. */
	void UpdateMoonDisc(const FVector& CameraLocation, const FVector& ToMoon, const FVector& ToSun, float Glow);
	void CreateNightPieces();

	/** Works the date, the season's look and the sun's height through the year out again. */
	void RefreshDate();

	float Hour = 10.f;
	double DayNumber = 0.0;
	int32 CalendarSeed = 0;
	FOceanDate Date;
	FOceanNature Nature;
	FOceanMoon MoonNow;
	/** The sun's declination today (radians): high in summer, low in winter. */
	double Declination = 0.0;
	float Daylight = 1.f;
	float ExposureBias = 0.f;
	bool bHaveBase = false;
	bool bPiecesMade = false;
	FVector BaseToSun = FVector(0.0, 0.0, 1.0);
	FVector SouthDir = FVector(1.0, 0.0, 0.0);
	FVector EastDir = FVector(0.0, -1.0, 0.0);
	double CosLat = 0.7, SinLat = 0.7;
	float SunIntensity = 10.f;
	float WeatherSun = 1.f;
	float WeatherNight = 1.f;
	float WeatherStops = 0.f;
	FLinearColor FogColor = FLinearColor::White;
	FLinearColor FogDirectionalColor = FLinearColor::White;

	TWeakObjectPtr<UDirectionalLightComponent> Sun;
	TWeakObjectPtr<UExponentialHeightFogComponent> Fog;

	UPROPERTY(Transient)
	TObjectPtr<UDirectionalLightComponent> Moon;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> StarDome;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> StarMID;
	UPROPERTY(Transient)
	TObjectPtr<UPostProcessComponent> NightPost;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> MoonDisc;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> MoonMID;
};
