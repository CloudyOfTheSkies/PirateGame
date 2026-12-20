// The main menu level (/Game/Levels/MainMenu): its game mode, and the ocean world actor's backdrop mode (bMainMenu):
// the open sea, the sky and a ship or two sailing by under a slowly swaying camera, with the menu over them.

#include "OceanMainMenu.h"

#include "OceanCalendar.h"
#include "OceanPixelUI.h"
#include "OceanShips.h"
#include "OceanSkyCycle.h"
#include "OceanWeather.h"
#include "OceanWorldMap.h"
#include "OceanWorldMenu.h"
#include "OceanWorldSave.h"
#include "ProceduralOceanWorld.h"
#include "ProcWorldGenerator.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanMainMenu, Log, All);

AOceanMenuGameMode::AOceanMenuGameMode()
{
	DefaultPawnClass = nullptr;
}

namespace OceanMainMenu
{
	/** The backdrop's world: small (quick to set up) and all sea where the camera is. */
	constexpr int32 Seed = 1717;
	constexpr float SizeKm = 20.f;
	/** The hour it opens at (the sun low over the sea), and how slowly the day goes by behind the menu. */
	constexpr float StartHour = 17.7f;
	constexpr float DayMinutes = 24.f * 60.f;
	/** The camera's height over the water (on a ship's deck), cm. */
	constexpr double EyeCm = 520.0;

	/** A spot of deep, open sea, well away from land (the deepest found, if none is clear all round). */
	FVector FindOpenSea(const FProcWorldGenerator& Gen)
	{
		FVector Best = FVector::ZeroVector;
		double BestScore = 1e30;
		FVector2D Min(-1e9, -1e9), Max(1e9, 1e9);
		Gen.GetWorldBoundsCm(Min, Max);
		for (int32 Ring = 0; Ring <= 6; ++Ring)
		{
			const int32 N = FMath::Max(1, Ring * 8);
			for (int32 i = 0; i < N; ++i)
			{
				const double A = 2.0 * PI * i / N;
				const FVector2D P = FVector2D(FMath::Cos(A), FMath::Sin(A)) * (Ring * 120000.0);
				if (P.X < Min.X + 300000.0 || P.X > Max.X - 300000.0 || P.Y < Min.Y + 300000.0 || P.Y > Max.Y - 300000.0)
				{
					continue;
				}
				// Deep here, and sea for 3 km all round.
				double Shallowest = Gen.GetHeight(P.X, P.Y);
				for (int32 k = 0; k < 12; ++k)
				{
					const double B = 2.0 * PI * k / 12.0;
					for (const double R : { 1000.0, 3000.0 })
					{
						Shallowest = FMath::Max(Shallowest, Gen.GetHeight(P.X + FMath::Cos(B) * R * 100.0, P.Y + FMath::Sin(B) * R * 100.0));
					}
				}
				if (Shallowest < -2000.0)
				{
					return FVector(P.X, P.Y, 0.0);
				}
				if (Shallowest < BestScore)
				{
					BestScore = Shallowest;
					Best = FVector(P.X, P.Y, 0.0);
				}
			}
		}
		return Best;
	}
}

void AProceduralOceanWorld::BeginMainMenu()
{
	UWorld* W = GetWorld();
	OceanPixelUI::Warm();
	// (Nothing generated comes along from the editor world.)
	TArray<UActorComponent*> Comps;
	GetComponents(Comps);
	for (UActorComponent* C : Comps)
	{
		if ((C->IsA<UProceduralMeshComponent>() || C->IsA<UStaticMeshComponent>()) && !C->IsCreatedByConstructionScript() && C != WaterSurface && C != WaterUnderside)
		{
			C->DestroyComponent();
		}
	}
	// The player's name and settings (the menu changes them here too).
	if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
	{
		PlayerName = Save->PlayerName.IsEmpty() ? FString(TEXT("Captain")) : Save->PlayerName;
		GameSettings = Save->Settings;
		RenderDistanceM = Save->RenderDistanceM;
	}
	World.Seed = OceanMainMenu::Seed;
	World.WorldSizeKm = OceanMainMenu::SizeKm;
	World.bEndless = false;
	if (SkyCycle)
	{
		SkyCycle->StarMaterial = StarMaterial;
		SkyCycle->SetCalendarSeed(World.Seed);
		SkyCycle->SetWorldDay(OceanCalendar::WorldDayAt(World.Seed, 1, EOceanSeason::EarlySummer, 0.5) + OceanMainMenu::StartHour / 24.0);
		SkyCycle->SetHour(OceanMainMenu::StartHour);
	}
	SetupSeaMaterials();
	ResetWorld();
	EnsureGenerator();
	if (Generator.IsValid())
	{
		MenuSpot = OceanMainMenu::FindOpenSea(*Generator);
	}
	if (Weather && Generator.IsValid())
	{
		Weather->SetWorld(World.Seed, Generator->GetWindAngle());
		Weather->SetWeather(EOceanWeather::Fair, true);
	}
	// Brightness, the volume, the window's title... then the sky and the weather as the backdrop wants them.
	ApplySettings(GameSettings, false);
	if (SkyCycle)
	{
		SkyCycle->DayLengthMinutes = OceanMainMenu::DayMinutes;
	}
	if (Weather)
	{
		Weather->bRunning = false;
	}
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	MenuCamera = W->SpawnActor<ACameraActor>(MenuSpot + FVector(0.0, 0.0, OceanMainMenu::EyeCm), FRotator::ZeroRotator, Params);
	if (MenuCamera)
	{
		MenuCamera->GetCameraComponent()->SetFieldOfView(68.f);
		MenuCamera->GetCameraComponent()->bConstrainAspectRatio = false;
	}
	MenuClock = 0.0;
	UE_LOG(LogOceanMainMenu, Display, TEXT("Main menu over open sea at %.1f km, %.1f km (seed %d)"), MenuSpot.X / 100000.0, MenuSpot.Y / 100000.0, World.Seed);
}

void AProceduralOceanWorld::TickMainMenu(float DeltaSeconds)
{
	UWorld* W = GetWorld();
	APlayerController* PC = W->GetFirstPlayerController();
	const bool bFirst = MenuClock <= 0.0;
	MenuClock += DeltaSeconds;
	if (bFirst)
	{
		// The evening: the hour at which the sun stands low over the sea (it goes down slowly behind the menu).
		ADirectionalLight* Sun = nullptr;
		for (TActorIterator<ADirectionalLight> It(W); It; ++It)
		{
			Sun = *It;
			break;
		}
		const FVector Start = MenuSpot + FVector(0.0, 0.0, OceanMainMenu::EyeCm);
		if (SkyCycle && Sun)
		{
			for (float Hour = OceanMainMenu::StartHour; Hour < 21.5f; Hour += 0.2f)
			{
				SkyCycle->SetHour(Hour);
				SkyCycle->Update(Start, 0.f);
				if (-Sun->GetActorForwardVector().Z < FMath::Sin(FMath::DegreesToRadians(11.f)))
				{
					break;
				}
			}
		}
		// Look out a little to the right of the sun (it shows just past the board on the left), and put the ships out
		// on the open water to the right.
		MenuYaw = 0.0;
		if (Sun)
		{
			const FVector ToSun = -Sun->GetActorForwardVector();
			MenuYaw = FMath::RadiansToDegrees(FMath::Atan2(ToSun.Y, ToSun.X)) + 9.0;
		}
		const FVector Fw = FRotator(0.0, MenuYaw, 0.0).Vector(), Rt = FRotator(0.0, MenuYaw + 90.0, 0.0).Vector();
		struct FPlan
		{
			EOceanShipType Type;
			double Ahead, Across, YawOff, Speed;
		};
		const FPlan Plans[] = { { EOceanShipType::Galleon, 17000.0, 4200.0, 118.0, 110.0 }, { EOceanShipType::Sloop, 34000.0, 13000.0, -70.0, 300.0 } };
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		for (const FPlan& P : Plans)
		{
			FMenuShip S;
			S.Location = MenuSpot + Fw * P.Ahead + Rt * P.Across;
			S.Yaw = MenuYaw + P.YawOff;
			S.Speed = P.Speed;
			AOceanShip* Ship = W->SpawnActor<AOceanShip>(S.Location, FRotator(0.0, S.Yaw, 0.0), Params);
			if (Ship)
			{
				Ship->SetShipType(P.Type);
				S.Ship = Ship;
				MenuShips.Add(S);
			}
		}
	}
	// The menu over it all (once the player is there to own it).
	if (PC && !Menu)
	{
		Menu = CreateWidget<UOceanWorldMenu>(PC, UOceanWorldMenu::StaticClass());
		Menu->SetOceanWorld(this);
		Menu->SetTitleMode(true);
		Menu->Open(false);
	}
	// The camera rides a deck: up and down with the sea, swaying a little.
	const double T = MenuClock;
	FVector View = MenuSpot + FVector(0.0, 0.0, OceanMainMenu::EyeCm);
	if (Weather)
	{
		View.Z = Weather->GetSurfaceAt(MenuSpot.X, MenuSpot.Y) * 0.6 + OceanMainMenu::EyeCm;
	}
	if (MenuCamera)
	{
		const FRotator Rot(-2.0 + 0.7 * FMath::Sin(T * 0.37), MenuYaw + 4.0 * FMath::Sin(T * 0.045), 0.9 * FMath::Sin(T * 0.23));
		MenuCamera->SetActorLocationAndRotation(View, Rot);
		if (PC && PC->GetViewTarget() != MenuCamera)
		{
			PC->SetViewTarget(MenuCamera);
		}
	}
	// The sky, the weather and the sea round the camera.
	if (Weather)
	{
		Weather->Update(View, DeltaSeconds, Generator, SkyCycle.Get());
	}
	if (SkyCycle)
	{
		SkyCycle->Update(View, DeltaSeconds);
	}
	UpdateOcean(View);
	KeepSkyOverhead(View);
	// The ships sail by, and come round again.
	const FVector Rt = FRotator(0.0, MenuYaw + 90.0, 0.0).Vector();
	for (FMenuShip& S : MenuShips)
	{
		AOceanShip* Ship = S.Ship.Get();
		if (!Ship)
		{
			continue;
		}
		S.Location += FRotator(0.0, S.Yaw, 0.0).Vector() * S.Speed * DeltaSeconds;
		const double Across = FVector::DotProduct(S.Location - MenuSpot, Rt);
		const double Limit = S.Speed > 200.0 ? 30000.0 : 16000.0;
		if (FMath::Abs(Across) > Limit)
		{
			S.Location -= Rt * (2.0 * Across);
		}
		FloatShip(Ship, S.Location, S.Yaw, 2.5 * FMath::Sin(T * 0.3 + S.Speed), true);
	}
	UpdateMenuShots();
}

void AProceduralOceanWorld::UpdateMenuShots()
{
	// -OceanMenuShots: a screenshot of each page of the menu (the title screen's on the main menu level; the game
	// menu's and the charts in the ocean world), into Saved/Screenshots/OceanMenu, then the game quits.
	static const bool bShots = FParse::Param(FCommandLine::Get(), TEXT("OceanMenuShots"));
	if (!bShots || MenuShot == -2)
	{
		return;
	}
	struct FShot
	{
		const TCHAR* Name;
		EOceanMenuPage Page;
		bool bPlayerTab;
		int32 Chart; // 0 a menu page, 1 the big chart, 2 the corner chart
	};
	static const FShot TitleShots[] = {
		{ TEXT("M1_Title"), EOceanMenuPage::Main, false, 0 },
		{ TEXT("M2_SetSail"), EOceanMenuPage::NewGame, false, 0 },
		{ TEXT("M3_ShipsLog"), EOceanMenuPage::OtherGames, false, 0 },
		{ TEXT("M4_OrdersShip"), EOceanMenuPage::Settings, false, 0 },
		{ TEXT("M5_OrdersCaptain"), EOceanMenuPage::Settings, true, 0 },
	};
	static const FShot GameShots[] = {
		{ TEXT("G1_ThisVoyage"), EOceanMenuPage::Games, false, 0 },
		{ TEXT("G2_ShipsLog"), EOceanMenuPage::OtherGames, false, 0 },
		{ TEXT("G3_SetSail"), EOceanMenuPage::NewGame, false, 0 },
		{ TEXT("G4_OrdersShip"), EOceanMenuPage::Settings, false, 0 },
		{ TEXT("G5_OrdersCaptain"), EOceanMenuPage::Settings, true, 0 },
		{ TEXT("G6_YourPirate"), EOceanMenuPage::Character, false, 0 },
		{ TEXT("G7_Chart"), EOceanMenuPage::Games, false, 1 },
		{ TEXT("G8_CornerChart"), EOceanMenuPage::Games, false, 2 },
	};
	const FShot* Shots = bMainMenu ? TitleShots : GameShots;
	const int32 NumShots = bMainMenu ? UE_ARRAY_COUNT(TitleShots) : UE_ARRAY_COUNT(GameShots);
	const double Now = FPlatformTime::Seconds();
	// (The first waits for the world, the sky and the light to settle.)
	if (MenuShot < 0)
	{
		MenuShot = 0;
		MenuShotAt = Now + (bMainMenu ? 8.0 : 30.0);
		return;
	}
	if (Now < MenuShotAt || (!bMainMenu && !bPlayerSetUp))
	{
		return;
	}
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const int32 Index = MenuShot / 2;
	if (Index >= NumShots)
	{
		UE_LOG(LogOceanMainMenu, Display, TEXT("Menu shots finished"));
		MenuShot = -2;
		if (PC)
		{
			PC->ConsoleCommand(TEXT("quit"));
		}
		return;
	}
	const FShot& S = Shots[Index];
	if (MenuShot % 2 == 0)
	{
		if (S.Chart > 0)
		{
			if (Menu && Menu->IsOpen())
			{
				Menu->Close();
			}
			EnsureMap();
			if (WorldMap)
			{
				WorldMap->SetBig(S.Chart == 1);
			}
		}
		else
		{
			if (!Menu || !Menu->IsOpen())
			{
				OpenMenu(false);
			}
			if (Menu)
			{
				Menu->ShowPage(S.Page);
				if (S.Page == EOceanMenuPage::Settings)
				{
					Menu->ShowSettingsTab(S.bPlayerTab);
				}
			}
		}
		MenuShotAt = Now + (S.Page == EOceanMenuPage::Character || S.Chart > 0 ? 4.0 : 1.5);
	}
	else
	{
		const FString Path = FPaths::ProjectSavedDir() / TEXT("Screenshots/OceanMenu") / FString(S.Name) + TEXT(".png");
		FScreenshotRequest::RequestScreenshot(Path, true, false);
		UE_LOG(LogOceanMainMenu, Display, TEXT("Menu shot %s (frame %.1f ms)"), S.Name, TourFrameMs);
		MenuShotAt = Now + 1.0;
	}
	++MenuShot;
}

void AProceduralOceanWorld::OnViewportCloseRequested(FViewport* Viewport)
{
	// The window is closing: the voyage is saved now, while the player is still where they stand.
	SaveProgress();
	UOceanWorldSaveGame::WaitForWrites();
}
