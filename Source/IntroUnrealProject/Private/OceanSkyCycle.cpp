#include "OceanSkyCycle.h"
#include "Components/SkyAtmosphereComponent.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace OceanSky
{
	FORCEINLINE double SmoothStep(double A, double B, double X)
	{
		const double T = FMath::Clamp((X - A) / (B - A), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	}
}

UOceanSkyCycle::UOceanSkyCycle()
{
	PrimaryComponentTick.bCanEverTick = false; // the world actor drives it (after it has moved the camera)
}

void UOceanSkyCycle::BeginPlay()
{
	Super::BeginPlay();
	Hour = FMath::Fmod(FMath::Max(Hour, 0.f), 24.f);
	UWorld* W = GetWorld();
	if (!W || !W->IsGameWorld())
	{
		return;
	}
	// The level's sun (the first directional light) and its haze, as they were built.
	for (TActorIterator<ADirectionalLight> It(W); It; ++It)
	{
		if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(It->GetLightComponent()))
		{
			Sun = L;
			SunIntensity = L->Intensity;
			// A passing cloud dims the land rather than turning it nearly black.
			L->CloudShadowOnSurfaceStrength = 0.75f;
			L->MarkRenderStateDirty();
			BaseToSun = -It->GetActorForwardVector();
			bHaveBase = true;
			break;
		}
	}
	// The sky's blue haze over far land: a little thinner than the default, so a mountain 10 km off keeps its snow,
	// its crags and its colours instead of fading to a flat grey-blue cut-out.
	for (TActorIterator<ASkyAtmosphere> It(W); It; ++It)
	{
		if (USkyAtmosphereComponent* A = It->GetComponent())
		{
			A->SetAerialPespectiveViewDistanceScale(0.6f);
		}
		break;
	}
	for (TActorIterator<AExponentialHeightFog> It(W); It; ++It)
	{
		if (UExponentialHeightFogComponent* F = It->GetComponent())
		{
			Fog = F;
			FogColor = F->FogInscatteringLuminance;
			FogDirectionalColor = F->DirectionalInscatteringLuminance;
			break;
		}
	}
	FitSunPath();
}

void UOceanSkyCycle::SetHour(float InHour)
{
	Hour = FMath::Fmod(FMath::Fmod(InHour, 24.f) + 24.f, 24.f);
}

void UOceanSkyCycle::SetCalendarSeed(int32 Seed)
{
	CalendarSeed = Seed;
	RefreshDate();
}

void UOceanSkyCycle::SetWorldDay(double WorldDay)
{
	DayNumber = FMath::FloorToDouble(WorldDay);
	Hour = float((WorldDay - DayNumber) * 24.0);
	RefreshDate();
}

void UOceanSkyCycle::RefreshDate()
{
	Date = OceanCalendar::DateAt(CalendarSeed, GetWorldDay());
	Nature = OceanCalendar::Nature(Date);
	Declination = OceanCalendar::SunDeclination(Date);
	MoonNow = OceanMoon::At(CalendarSeed, GetWorldDay());
}

FString UOceanSkyCycle::GetMoonText() const
{
	const FOceanMoon& M = MoonNow;
	FString Text = FString::Printf(TEXT("%s, day %d of %d"), M.PhaseName(), M.CycleDay, M.CycleDays);
	if (M.CycleDay < M.CentreDay)
	{
		Text += FString::Printf(TEXT(" (full moon on day %d)"), M.CentreDay);
	}
	else if (M.IsCentreDay())
	{
		Text += TEXT(": the sea runs high today");
	}
	return Text;
}

FString UOceanSkyCycle::GetSeasonText() const
{
	return FString::Printf(TEXT("%s, day %d of %d"), OceanCalendar::SeasonName(Date.Season), Date.SeasonDay, Date.SeasonDays);
}

double UOceanSkyCycle::GetDaylightHours() const
{
	// The sun is up while its height, CosLat cos(dec) cos(H) + SinLat sin(dec), is above the horizon.
	const double CosH0 = -(SinLat * FMath::Sin(Declination)) / FMath::Max(CosLat * FMath::Cos(Declination), 1e-4);
	return 24.0 * FMath::Acos(FMath::Clamp(CosH0, -1.0, 1.0)) / PI;
}

bool UOceanSkyCycle::GetBaseSunDirection(FVector& OutToSun) const
{
	OutToSun = BaseToSun;
	return bHaveBase;
}

FString UOceanSkyCycle::GetClockText() const
{
	const int32 Minutes = FMath::FloorToInt32(Hour * 60.f) % (24 * 60);
	if (!b24HourClock)
	{
		const int32 H12 = (Minutes / 60) % 12 == 0 ? 12 : (Minutes / 60) % 12;
		return FString::Printf(TEXT("%d:%02d %s"), H12, Minutes % 60, Minutes < 12 * 60 ? TEXT("am") : TEXT("pm"));
	}
	return FString::Printf(TEXT("%02d:%02d"), Minutes / 60, Minutes % 60);
}

FString UOceanSkyCycle::GetPartOfDay() const
{
	if (Hour < 5.f || Hour >= 20.5f)
	{
		return TEXT("night");
	}
	if (Hour < 7.f)
	{
		return TEXT("dawn");
	}
	if (Hour < 12.f)
	{
		return TEXT("morning");
	}
	if (Hour < 17.f)
	{
		return TEXT("afternoon");
	}
	return Hour < 19.f ? TEXT("evening") : TEXT("dusk");
}

void UOceanSkyCycle::FitSunPath()
{
	// The sun turns round the sky's pole (tilted by the latitude) once a day, highest due south at noon. The latitude
	// and the south direction are worked out so the path passes exactly where the level's sun is at StartHour.
	const double H0 = FMath::DegreesToRadians((double(StartHour) - 12.0) * 15.0);
	const FVector B = BaseToSun.GetSafeNormal();
	const double SinE0 = FMath::Clamp(B.Z, 0.05, 0.95);
	CosLat = FMath::Clamp(SinE0 / FMath::Max(FMath::Cos(H0), 0.2), 0.3, 0.97);
	SinLat = FMath::Sqrt(1.0 - CosLat * CosLat);
	// Horizontal parts at the start hour, measured from south (towards east).
	const double S = SinLat * FMath::Cos(H0), E = -FMath::Sin(H0);
	const double YawB = FMath::Atan2(B.Y, B.X);
	const double A0 = YawB + FMath::Atan2(E, S);
	SouthDir = FVector(FMath::Cos(A0), FMath::Sin(A0), 0.0);
	EastDir = FVector(FMath::Cos(A0 - HALF_PI), FMath::Sin(A0 - HALF_PI), 0.0);
}

FVector UOceanSkyCycle::GetToMoon() const
{
	// The moon follows the sun's path, falling behind it a little more every day of its cycle: with the sun at new moon,
	// half a day behind at full moon (rising at sunset, highest at midnight). Its path is high when the sun's is low.
	const double MoonPhase = MoonNow.Phase;
	return ToBodyAt(double(Hour) - 24.0 * MoonPhase, Declination * FMath::Cos(2.0 * PI * MoonPhase));
}

FVector UOceanSkyCycle::ToSunAt(double InHour) const
{
	// (With the season's declination: the sun climbs higher and stays up longer in summer, keeps low in winter.)
	return ToBodyAt(InHour, Declination);
}

FVector UOceanSkyCycle::ToBodyAt(double InHour, double Decl) const
{
	const double H = FMath::DegreesToRadians((InHour - 12.0) * 15.0);
	const double Sd = FMath::Sin(Decl), Cd = FMath::Cos(Decl);
	return (SouthDir * (SinLat * Cd * FMath::Cos(H) - CosLat * Sd) + EastDir * -(Cd * FMath::Sin(H)) +
		FVector::UpVector * (CosLat * Cd * FMath::Cos(H) + SinLat * Sd)).GetSafeNormal();
}

void UOceanSkyCycle::CreateNightPieces()
{
	bPiecesMade = true;
	AActor* Owner = GetOwner();
	if (!Owner)
	{
		return;
	}
	// The moon: a second, faint, blue-white light in the sky (the sky atmosphere draws its disc).
	Moon = NewObject<UDirectionalLightComponent>(Owner, TEXT("MoonLight"));
	Moon->SetMobility(EComponentMobility::Movable);
	Moon->SetUsingAbsoluteRotation(true);
	Moon->SetAtmosphereSunLight(true);
	Moon->SetAtmosphereSunLightIndex(1);
	Moon->SetLightColor(FLinearColor(0.62f, 0.72f, 1.f));
	Moon->SetIntensity(0.f);
	Moon->SetCastShadows(true);
	Moon->SetDynamicShadowDistanceMovableLight(20000.f);
	Moon->bCastCloudShadows = false;
	Moon->SetVisibility(false);
	Moon->SetupAttachment(Owner->GetRootComponent());
	Moon->RegisterComponent();

	// The moon's disc, drawn with its phase (the sky's own disc for the moon light is a plain full moon, so it is hidden).
	if (UMaterialInterface* MoonMat = MoonMaterial.LoadSynchronous())
	{
		if (UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")))
		{
			MoonDisc = NewObject<UStaticMeshComponent>(Owner, TEXT("MoonDisc"));
			MoonDisc->SetStaticMesh(Plane);
			MoonDisc->SetUsingAbsoluteLocation(true);
			MoonDisc->SetUsingAbsoluteRotation(true);
			MoonDisc->SetUsingAbsoluteScale(true);
			MoonDisc->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			MoonDisc->SetCastShadow(false);
			MoonDisc->SetCanEverAffectNavigation(false);
			MoonDisc->bAffectDistanceFieldLighting = false;
			MoonDisc->bAffectDynamicIndirectLighting = false;
			MoonDisc->bVisibleInRayTracing = false;
			MoonDisc->bVisibleInReflectionCaptures = false;
			MoonDisc->bVisibleInRealTimeSkyCaptures = false;
			MoonDisc->SetVisibility(false);
			MoonMID = UMaterialInstanceDynamic::Create(MoonMat, this);
			MoonDisc->SetMaterial(0, MoonMID);
			MoonDisc->SetupAttachment(Owner->GetRootComponent());
			MoonDisc->RegisterComponent();
			Moon->SetAtmosphereSunDiskColorScale(FLinearColor(0.f, 0.f, 0.f, 1.f));
		}
	}

	// The stars: a huge sphere (500 km) kept round the camera, past all the land, so the land hides the stars behind it.
	if (StarMaterial)
	{
		if (UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")))
		{
			StarDome = NewObject<UStaticMeshComponent>(Owner, TEXT("StarDome"));
			StarDome->SetStaticMesh(Sphere);
			StarDome->SetUsingAbsoluteLocation(true);
			StarDome->SetUsingAbsoluteRotation(true);
			StarDome->SetUsingAbsoluteScale(true);
			StarDome->SetWorldScale3D(FVector(1000000.0)); // the sphere is 1 m across
			StarDome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			StarDome->SetCastShadow(false);
			StarDome->SetCanEverAffectNavigation(false);
			StarDome->bAffectDistanceFieldLighting = false;
			StarDome->bAffectDynamicIndirectLighting = false;
			StarDome->bVisibleInRayTracing = false;
			StarDome->bVisibleInReflectionCaptures = false;
			StarDome->bVisibleInRealTimeSkyCaptures = false;
			StarDome->SetVisibility(false);
			StarMID = UMaterialInstanceDynamic::Create(StarMaterial, this);
			StarDome->SetMaterial(0, StarMID);
			StarDome->SetupAttachment(Owner->GetRootComponent());
			StarDome->RegisterComponent();
		}
	}

	// Night exposure (the underwater one, which is stronger, adds this bias itself).
	NightPost = NewObject<UPostProcessComponent>(Owner, TEXT("NightExposure"));
	NightPost->bUnbound = true;
	NightPost->Priority = 1.f;
	NightPost->BlendWeight = 1.f;
	NightPost->Settings.bOverride_AutoExposureBias = true;
	NightPost->Settings.AutoExposureBias = 0.f;
	NightPost->SetupAttachment(Owner->GetRootComponent());
	NightPost->RegisterComponent();
}

void UOceanSkyCycle::Update(const FVector& CameraLocation, float DeltaSeconds)
{
	using namespace OceanSky;
	UWorld* W = GetWorld();
	if (!W || !W->IsGameWorld())
	{
		return;
	}
	if (!bPiecesMade)
	{
		CreateNightPieces();
	}
	if (bRunning && DayLengthMinutes > 0.f)
	{
		// (Past midnight the day count goes on.)
		const double Next = double(Hour) + DeltaSeconds * 24.0 / (DayLengthMinutes * 60.0);
		const double Whole = FMath::FloorToDouble(Next / 24.0);
		DayNumber += Whole;
		Hour = float(Next - Whole * 24.0);
	}
	RefreshDate();

	const FVector ToSun = ToSunAt(Hour);
	const FVector ToMoon = GetToMoon();
	// The sun keeps its strength a little below the horizon so the sky glows at dusk (the atmosphere takes the light off
	// the land itself), then it is switched off.
	const double SunZ = ToSun.Z;
	const double SunOn = SmoothStep(-0.2, -0.12, SunZ);
	Daylight = float(SmoothStep(-0.16, 0.18, SunZ));
	// Deep night only once the twilight has gone (the sun well under the horizon): dusk keeps its glow.
	const double Night = 1.0 - SmoothStep(-0.26, -0.05, SunZ);

	if (UDirectionalLightComponent* S = Sun.Get())
	{
		S->SetWorldRotation((-ToSun).Rotation());
		S->SetIntensity(float(SunIntensity * SunOn) * WeatherSun);
		const bool bSunVisible = SunOn > 0.001;
		if (S->IsVisible() != bSunVisible)
		{
			S->SetVisibility(bSunVisible);
		}
	}
	if (Moon)
	{
		// (Moonlight from a thin crescent is faint; a little is kept so the nights round new moon are not pitch black.)
		const double MoonUp = SmoothStep(-0.04, 0.12, ToMoon.Z) * Night * FMath::Lerp(0.2, 1.0, FMath::Pow(double(MoonNow.Lit), 1.5));
		Moon->SetWorldRotation((-ToMoon).Rotation());
		Moon->SetIntensity(float(SunIntensity * MoonBrightness * MoonUp) * WeatherNight);
		const bool bMoonVisible = MoonUp > 0.001;
		if (Moon->IsVisible() != bMoonVisible)
		{
			Moon->SetVisibility(bMoonVisible);
		}
	}
	// The disc: bright at night, pale by day, hidden under a thick grey sky and at new moon.
	UpdateMoonDisc(CameraLocation, ToMoon, ToSun, float(FMath::Lerp(0.3, 1.0, Night)) * WeatherNight);
	if (StarDome)
	{
		const bool bStars = Night * WeatherNight > 0.01;
		if (StarDome->IsVisible() != bStars)
		{
			StarDome->SetVisibility(bStars);
		}
		if (bStars)
		{
			StarDome->SetWorldLocation(CameraLocation);
			if (StarMID)
			{
				// The sky turns round the pole (north, raised by the latitude) once a day.
				const FVector Pole = (-SouthDir * CosLat + FVector::UpVector * SinLat).GetSafeNormal();
				StarMID->SetScalarParameterValue(TEXT("Night"), float(Night * Night) * StarBrightness * WeatherNight);
				StarMID->SetScalarParameterValue(TEXT("Angle"), float(Hour / 24.0 * 2.0 * PI));
				StarMID->SetVectorParameterValue(TEXT("Axis"), FLinearColor(float(Pole.X), float(Pole.Y), float(Pole.Z)));
			}
		}
	}
	// Any glow of the haze's own colour has to dim with the daylight (else it shines at night). (The level's haze takes
	// its colour from the sky, which darkens by itself.)
	if (UExponentialHeightFogComponent* F = Fog.Get())
	{
		const float Glow = FMath::Lerp(0.012f, 1.f, Daylight * Daylight);
		if (!FogColor.IsAlmostBlack())
		{
			F->SetFogInscatteringColor(FLinearColor(FogColor.R * Glow, FogColor.G * Glow, FogColor.B * Glow, FogColor.A));
		}
		if (!FogDirectionalColor.IsAlmostBlack())
		{
			const float Dir = float(SunOn) * Daylight;
			F->SetDirectionalInscatteringColor(FLinearColor(FogDirectionalColor.R * Dir, FogDirectionalColor.G * Dir, FogDirectionalColor.B * Dir, FogDirectionalColor.A));
		}
	}
	ExposureBias = float(NightExposureBias * Night) + WeatherStops;
	if (NightPost)
	{
		NightPost->Settings.AutoExposureBias = ExposureBias;
	}
	static double LastLog = 0.0;
	const double Now = FPlatformTime::Seconds();
	if (Now - LastLog > 10.0)
	{
		LastLog = Now;
		UE_LOG(LogTemp, Log, TEXT("Sky: %s (%.3f h) to sun %s sun on %.2f daylight %.2f night %.2f bias %.2f sun %s %.1f, moon %.2f, stars %d, fog %s"), *GetClockText(), Hour,
			*ToSun.ToString(), SunOn, Daylight, Night, ExposureBias, Sun.IsValid() && Sun->IsVisible() ? TEXT("on") : TEXT("off"), Sun.IsValid() ? Sun->Intensity : -1.f,
			Moon ? Moon->Intensity : -1.f, StarDome && StarDome->IsVisible() ? 1 : 0, Fog.IsValid() ? *Fog->FogInscatteringLuminance.ToString() : TEXT("none"));
	}
}

void UOceanSkyCycle::UpdateMoonDisc(const FVector& CameraLocation, const FVector& ToMoon, const FVector& ToSun, float Glow)
{
	if (!MoonDisc)
	{
		return;
	}
	const bool bShow = ToMoon.Z > -0.03 && MoonNow.Lit > 0.02f && Glow > 0.01f;
	if (MoonDisc->IsVisible() != bShow)
	{
		MoonDisc->SetVisibility(bShow);
	}
	if (!bShow)
	{
		return;
	}
	// 400 km off, inside the star dome (so it hides the stars behind it), facing the camera.
	constexpr double Distance = 40000000.0;
	const FMatrix Frame = FRotationMatrix::MakeFromZ(-ToMoon);
	const double Size = 2.0 * Distance * FMath::Tan(FMath::DegreesToRadians(double(MoonSizeDeg)) * 0.5);
	MoonDisc->SetWorldLocationAndRotation(CameraLocation + ToMoon * Distance, Frame.Rotator());
	MoonDisc->SetWorldScale3D(FVector(Size / 100.0, Size / 100.0, 1.0)); // (the plane is a metre across)
	if (MoonMID)
	{
		// The sun's direction in the disc's own frame (x, y across it, z towards the camera): its lit side faces it.
		const FVector Ax = Frame.GetUnitAxis(EAxis::X), Ay = Frame.GetUnitAxis(EAxis::Y), Az = Frame.GetUnitAxis(EAxis::Z);
		MoonMID->SetVectorParameterValue(TEXT("SunInDisc"), FLinearColor(float(FVector::DotProduct(ToSun, Ax)), float(FVector::DotProduct(ToSun, Ay)),
			float(FVector::DotProduct(ToSun, Az)), 0.f));
		MoonMID->SetScalarParameterValue(TEXT("Glow"), Glow);
	}
}
