#include "ProceduralOceanWorld.h"
#include "ProcForest.h"
#include "OceanTreasure.h"
#include "OceanWorldMap.h"
#include "OceanShips.h"
#include "OceanSailing.h"

#include <atomic>

#include "ProcWorldBuilders.h"
#include "ProcFarTrees.h"
#include "ProcPlantSpecies.h"
#include "ProcPlantPlacement.h"
#include "OceanPlantLoader.h"
#include "OceanNearTrunks.h"
#include "ProcPlantTour.h"
#include "ProcRiverWater.h"
#include "OceanSeaPlants.h"
#include "ProcTerrainTour.h"
#include "OceanBuildingKit.h"
#include "OceanSettlements.h"
#include "OceanSettlementStream.h"
#include "OceanTownsfolk.h"
#include "OceanExplorerComponent.h"
#include "QuicksandComponent.h"
#include "PirateCreaseComponent.h"
#include "PirateWetComponent.h"
#include "OceanSandKickComponent.h"
#include "PirateLook.h"
#include "OceanWorldMenu.h"
#include "OceanSkyCycle.h"
#include "OceanWeather.h"
#include "OceanCalendar.h"
#include "OceanCommandBox.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/Engine.h"
#include "ProceduralMeshComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimationAsset.h"
#include "Components/PostProcessComponent.h"
#include "Components/WindDirectionalSourceComponent.h"
#include "Components/BrushComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PhysicsVolume.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "GameFramework/SpringArmComponent.h"
#include "PhysicsEngine/BodySetup.h"
#include "UObject/ConstructorHelpers.h"
#include "Async/ParallelFor.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "OceanWorldDebugOverlay.h"
#include "ProcNaniteTerrain.h"
#include "Engine/GameViewportClient.h"
#include "Engine/DirectionalLight.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/SkyLight.h"
#include "HAL/IConsoleManager.h"
#include "RenderTimer.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "DynamicRHI.h"
#include "Misc/App.h"
#if WITH_EDITOR
#include "Editor.h"
#include "LevelEditorViewport.h"
#include "PlayInEditorDataTypes.h"
#include "Containers/Ticker.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"
#include "Layout/WidgetPath.h"
#include "Widgets/SViewport.h"
#include "LevelEditor.h"
#include "IAssetViewport.h"

namespace
{
	/** "north-east" and so on, from one place to another (X is north, Y east). */
	const TCHAR* ShipCompassName(const FVector& From, const FVector& To);
}

/** While playing in the editor, catches Esc before the editor's "stop playing" shortcut can. */
class FOceanEscapeProcessor : public IInputProcessor
{
public:
	explicit FOceanEscapeProcessor(AProceduralOceanWorld* InOcean) : Ocean(InOcean) {}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		if (InKeyEvent.GetKey() != EKeys::Escape || InKeyEvent.IsShiftDown())
		{
			return false; // Shift+Esc still stops playing
		}
		AProceduralOceanWorld* O = Ocean.Get();
		return O && O->HandleSlateEscape(InKeyEvent.IsRepeat());
	}

	virtual const TCHAR* GetDebugName() const override { return TEXT("OceanWorldEscape"); }

private:
	TWeakObjectPtr<AProceduralOceanWorld> Ocean;
};
#endif

DEFINE_LOG_CATEGORY_STATIC(LogOceanWorldActor, Log, All);

using namespace ProcWorldBuild;

namespace OceanWorldActor
{
	constexpr int32 MaxTerrainTasks = 24;
	constexpr int32 MaxCaveTasks = 2;
	constexpr int32 MaxFoliageTasks = 48;
	constexpr int32 MaxFoliageAppliesPerFrame = 24;

	// Switches for comparing the streaming settings (the performance test flips them from the command line).
	static TAutoConsoleVariable<int32> CVarBackgroundTasks(TEXT("ocean.BackgroundTasks"), 1,
		TEXT("Build terrain and plants on low priority background threads (1), or on the normal worker threads the renderer also needs (0)."));
	static TAutoConsoleVariable<float> CVarStreamingBudget(TEXT("ocean.StreamingBudgetMs"), -1.f,
		TEXT("Milliseconds per frame for handing finished terrain and plants to the renderer: -1 = the world's setting, 0 = no limit."));
	static TAutoConsoleVariable<int32> CVarEditorLite(TEXT("ocean.EditorLite"), 1,
		TEXT("Editor preview without playing: fewer, closer plants and no collision (1), or everything the game builds (0)."));
	static TAutoConsoleVariable<float> CVarFastCamera(TEXT("ocean.FastCameraMps"), 150.f,
		TEXT("While the camera moves faster than this (m/s) new plants wait until it slows down (0 = never wait)."));
	static TAutoConsoleVariable<int32> CVarUseHISM(TEXT("ocean.UseHISM"), 0,
		TEXT("Plants in hierarchical instanced components (1) or plain instanced components (0, cheaper to fill; Nanite culls them)."));
	static TAutoConsoleVariable<int32> CVarNaniteTerrain(TEXT("ocean.NaniteTerrain"), 1,
		TEXT("Build the terrain chunks as Nanite meshes where the engine can (1), or draw them as procedural meshes (0)."));
	static TAutoConsoleVariable<float> CVarTerrainDetail(TEXT("ocean.TerrainDetail"), 1.2f,
		TEXT("How far out each level of the terrain's detail reaches, times the world's DetailDistanceFactor (1 = as set; more = finer land further off, more to build and draw)."));
	static TAutoConsoleVariable<float> CVarCellsPerView(TEXT("ocean.CellsPerView"), 0.f,
		TEXT("Plant cells are at least view distance / this wide (0 = the size each plant type asks for)."));

	// How long the background chunk builds take (for the log).
	static std::atomic<int64> GChunkSampleUs{ 0 };
	static std::atomic<int64> GChunkNaniteUs{ 0 };
	static std::atomic<int32> GChunkBuilds{ 0 };
	static std::atomic<int32> GNaniteBuilds{ 0 };
	static int32 GChunkBuildsLogged = 0;

	static UE::Tasks::ETaskPriority TaskPriority()
	{
		return CVarBackgroundTasks.GetValueOnGameThread() != 0 ? UE::Tasks::ETaskPriority::BackgroundNormal : UE::Tasks::ETaskPriority::Normal;
	}

	static AProceduralOceanWorld* FindOceanWorld(UWorld* World)
	{
		if (World)
		{
			for (TActorIterator<AProceduralOceanWorld> It(World); It; ++It)
			{
				return *It;
			}
		}
		return nullptr;
	}

	// Coordinates from the console (` key): metres, X north and Y east from the middle of the world, Z up from the sea.
	static FAutoConsoleCommandWithWorldAndArgs GotoCommand(TEXT("ocean.Goto"),
		TEXT("ocean.Goto X Y [Z]: travel to these coordinates (metres; X north, Y east from the middle of the world). Without Z you land on the ground."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AProceduralOceanWorld* Ocean = FindOceanWorld(World);
			if (!Ocean || Args.Num() < 2)
			{
				UE_LOG(LogOceanWorldActor, Display, TEXT("Usage: ocean.Goto X Y [Z]   (metres, X north, Y east)"));
				return;
			}
			const FVector Target(FCString::Atod(*Args[0]) * 100.0, FCString::Atod(*Args[1]) * 100.0, Args.Num() >= 3 ? FCString::Atod(*Args[2]) * 100.0 : 0.0);
			Ocean->TeleportPlayer(Target, Args.Num() < 3);
		}));

	static FAutoConsoleCommandWithWorldAndArgs WaypointCommand(TEXT("ocean.Waypoint"),
		TEXT("ocean.Waypoint [Name]: save where you are.  ocean.Waypoint X Y [Name]: save these coordinates (metres)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			AProceduralOceanWorld* Ocean = FindOceanWorld(World);
			if (!Ocean)
			{
				return;
			}
			FVector Loc;
			FRotator View;
			if (Args.Num() >= 2 && FCString::IsNumeric(*Args[0]) && FCString::IsNumeric(*Args[1]))
			{
				const double X = FCString::Atod(*Args[0]) * 100.0, Y = FCString::Atod(*Args[1]) * 100.0;
				const double Ground = Ocean->GetTerrainHeight(FVector(X, Y, 0.0));
				Ocean->AddWaypoint(FVector(X, Y, FMath::Max(Ground, 0.0) + 120.0), Args.Num() >= 3 ? Args[2] : FString());
			}
			else if (Ocean->GetPlayerPosition(Loc, View))
			{
				Ocean->AddWaypoint(Loc, Args.Num() >= 1 ? FString::Join(Args, TEXT(" ")) : FString());
			}
		}));
}

AProceduralOceanWorld::AProceduralOceanWorld()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	static ConstructorHelpers::FObjectFinder<UStaticMesh> PlaneMesh(TEXT("/Engine/BasicShapes/Plane.Plane"));
	auto MakeSeaPlane = [this](const TCHAR* Name, UStaticMesh* Mesh)
	{
		UStaticMeshComponent* C = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		C->SetupAttachment(Root);
		C->SetUsingAbsoluteLocation(true);
		C->SetUsingAbsoluteRotation(true);
		C->SetUsingAbsoluteScale(true);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(false);
		C->SetCanEverAffectNavigation(false);
		// One huge quad: keep it out of distance fields and ray tracing (its giant triangles self-intersect there
		// and come out black in reflections) and out of the GI, where the underside would roof over the whole sea.
		C->bAffectDistanceFieldLighting = false;
		C->bVisibleInRayTracing = false;
		C->bAffectDynamicIndirectLighting = false;
		C->bVisibleInReflectionCaptures = false;
		C->bVisibleInRealTimeSkyCaptures = false;
		if (Mesh)
		{
			C->SetStaticMesh(Mesh);
		}
		return C;
	};
	WaterSurface = MakeSeaPlane(TEXT("WaterSurface"), PlaneMesh.Object);
	WaterUnderside = MakeSeaPlane(TEXT("WaterUnderside"), PlaneMesh.Object);

	UnderwaterPostProcess = CreateDefaultSubobject<UPostProcessComponent>(TEXT("UnderwaterPostProcess"));
	UnderwaterPostProcess->SetupAttachment(Root);
	UnderwaterPostProcess->bUnbound = true;
	UnderwaterPostProcess->BlendWeight = 0.f;
	UnderwaterPostProcess->Priority = 10.f;

	SkyCycle = CreateDefaultSubobject<UOceanSkyCycle>(TEXT("SkyCycle"));
	Weather = CreateDefaultSubobject<UOceanWeather>(TEXT("Weather"));
	TreasureHunt = CreateDefaultSubobject<UOceanTreasureHunt>(TEXT("TreasureHunt"));
	CoatWind = CreateDefaultSubobject<UWindDirectionalSourceComponent>(TEXT("CoatWind"));
	CoatWind->SetupAttachment(Root);
	CoatWind->SetUsingAbsoluteRotation(true);
	CoatWind->Speed = 0.f;
}

// ----------------------------------------------------------------------------------------------------
// Lifetime
// ----------------------------------------------------------------------------------------------------

void AProceduralOceanWorld::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	// The sea is always at Z = 0 and spans well past the world so its edge is never seen.
	// (At least as wide as a 100 km world's: a small world's sea still reaches the horizon.)
	// (A planet's sea, past 100 km, is the round mesh that follows the camera while playing: see CreateSeaMeshes.)
	const double WaterSizeCm = double(FProcWorldSettings::RegionSizeKm) * 100000.0 * 3.0;
	WaterSurface->SetWorldLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
	WaterSurface->SetWorldScale3D(FVector(WaterSizeCm / 100.0, WaterSizeCm / 100.0, 1.0));
	if (WaterMaterial)
	{
		WaterSurface->SetMaterial(0, WaterMaterial);
	}
	WaterSurface->SetVisibility(WaterMaterial != nullptr);

	// The same plane flipped over, a hair under the surface, facing down: what a diver sees looking up.
	WaterUnderside->SetWorldLocationAndRotation(FVector(0, 0, -1.0), FRotator(0.f, 0.f, 180.f));
	WaterUnderside->SetWorldScale3D(FVector(WaterSizeCm / 100.0, WaterSizeCm / 100.0, 1.0));
	if (WaterUndersideMaterial)
	{
		WaterUnderside->SetMaterial(0, WaterUndersideMaterial);
	}
	WaterUnderside->SetVisibility(WaterUndersideMaterial != nullptr);
}

namespace
{
	/** A world's name as a level URL option can carry it (letters and digits as they are, the rest as %XX of UTF-8). */
	FString EncodeOption(const FString& S)
	{
		FString Out;
		const FTCHARToUTF8 Utf8(*S);
		for (int32 i = 0; i < Utf8.Length(); ++i)
		{
			const uint8 C = uint8(Utf8.Get()[i]);
			if (C < 128 && FChar::IsAlnum(TCHAR(C)))
			{
				Out.AppendChar(TCHAR(C));
			}
			else
			{
				Out += FString::Printf(TEXT("%%%02X"), C);
			}
		}
		return Out;
	}

	FString DecodeOption(const FString& S)
	{
		TArray<ANSICHAR> Bytes;
		for (int32 i = 0; i < S.Len(); ++i)
		{
			if (S[i] == TEXT('%') && i + 2 < S.Len())
			{
				Bytes.Add(ANSICHAR(uint8(FParse::HexNumber(*S.Mid(i + 1, 2)))));
				i += 2;
			}
			else
			{
				Bytes.Add(ANSICHAR(S[i] < 128 ? S[i] : TEXT('?')));
			}
		}
		Bytes.Add(0);
		return FString(UTF8_TO_TCHAR(Bytes.GetData()));
	}
}

void AProceduralOceanWorld::BeginPlay()
{
	Super::BeginPlay();
	// The main menu level: the sea, the sky and a ship under the menu (OceanMainMenu.cpp).
	if (bMainMenu && GetWorld()->IsGameWorld())
	{
		BeginMainMenu();
		return;
	}
	int32 SavedWeather = -1;

	// Drop any generated components that came along from the editor world (they are rebuilt here).
	TArray<UActorComponent*> Comps;
	GetComponents(Comps);
	for (UActorComponent* C : Comps)
	{
		if ((C->IsA<UProceduralMeshComponent>() || C->IsA<UStaticMeshComponent>()) && C->IsCreatedByConstructionScript() == false &&
			C != WaterSurface && C != WaterUnderside)
		{
			C->DestroyComponent();
		}
	}
	// "New Game" and "Play Another Game" reload the level with ?Seed=N (and ?Continue=1 to carry on) in its URL.
	if (GetWorld()->IsGameWorld())
	{
		if (const TCHAR* SeedOption = GetWorld()->URL.GetOption(TEXT("Seed="), nullptr))
		{
			World.Seed = FCString::Atoi(SeedOption);
			UE_LOG(LogOceanWorldActor, Display, TEXT("New game: world seed %d"), World.Seed);
		}
		bContinueWorld = GetWorld()->URL.HasOption(TEXT("Continue"));
		// The new-game screen's choices: how big (?Size=km, 0 = endless), commands allowed (?Admin=1) and the season to
		// start in (?Season=0..11). A world made before keeps what it was made with.
		const TCHAR* SizeOption = GetWorld()->URL.GetOption(TEXT("Size="), nullptr);
		const bool bNewWorldChoices = SizeOption != nullptr;
		int32 StartSeason = int32(EOceanSeason::EarlySpring);
		bool bSizeChosen = SizeOption != nullptr;
		bool bHasRecord = false;
		if (SizeOption)
		{
			const float Km = FCString::Atof(SizeOption);
			World.bEndless = Km <= 0.f;
			World.WorldSizeKm = Km > 0.f ? FMath::Clamp(Km, 1.f, 20000.f) : FProcWorldSettings::RegionSizeKm;
			const TCHAR* AdminOption = GetWorld()->URL.GetOption(TEXT("Admin="), nullptr);
			bAdminWorld = AdminOption && FCString::Atoi(AdminOption) != 0;
			// Its name (?Name=, as a URL encodes it) and whether it is a crew's voyage (?Crew=1).
			if (const TCHAR* NameOption = GetWorld()->URL.GetOption(TEXT("Name="), nullptr))
			{
				WorldName = DecodeOption(NameOption).TrimStartAndEnd().Left(40);
			}
			const TCHAR* CrewOption = GetWorld()->URL.GetOption(TEXT("Crew="), nullptr);
			bCrewWorld = CrewOption && FCString::Atoi(CrewOption) != 0;
			if (const TCHAR* SeasonOption = GetWorld()->URL.GetOption(TEXT("Season="), nullptr))
			{
				StartSeason = FMath::Clamp(FCString::Atoi(SeasonOption), 0, OceanCalendar::NumSeasons - 1);
			}
		}
		// -OceanWorldWorldSize=KM (0 = endless) and -OceanWorldAdmin, for testing.
		{
			float Km = -1.f;
			if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldWorldSize="), Km) && Km >= 0.f)
			{
				World.bEndless = Km <= 0.f;
				World.WorldSizeKm = Km > 0.f ? FMath::Clamp(Km, 1.f, 20000.f) : FProcWorldSettings::RegionSizeKm;
				bSizeChosen = true;
			}
		}
		if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
		{
			PlayerName = Save->PlayerName.IsEmpty() ? FString(TEXT("Captain")) : Save->PlayerName;
			GameSettings = Save->Settings;
		}
		double SavedWorldDay = -1.0;
		// A new voyage on a seed sailed before starts that world over (the new-game screen says so before it sets sail).
		if (bNewWorldChoices && !FParse::Param(FCommandLine::Get(), TEXT("OceanWorldTour")))
		{
			UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load();
			if (Save->Worlds.RemoveAll([this](const FOceanWorldRecord& R) { return R.Seed == World.Seed; }) > 0)
			{
				Save->Save();
			}
		}
		// This world's waypoints, and where the player was if they are carrying on.
		if (UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
		{
			if (const FOceanWorldRecord* R = Save->Find(World.Seed))
			{
				bHasRecord = true;
				if (!bNewWorldChoices)
				{
					WorldName = R->Name;
					bCrewWorld = R->bCrew;
					if (R->WorldSizeKm > 0.f)
					{
						World.WorldSizeKm = R->WorldSizeKm;
						World.bEndless = R->bEndless;
					}
					bAdminWorld = R->bAdmin;
					Admins = R->Admins;
					WorldStartDay = R->StartDay;
					if (bContinueWorld && R->WorldDay >= 0.0)
					{
						SavedWorldDay = R->WorldDay;
					}
				}
				Waypoints = R->Waypoints;
				if (TreasureHunt)
				{
					TreasureHunt->SetProgress(R->TreasuresFound, R->Gold);
				}
				if (bContinueWorld && R->bHasPosition)
				{
					bHasContinuePosition = true;
					ContinueLocation = R->PlayerLocation;
					ContinueYaw = R->PlayerYaw;
				}
				// Carrying on: the time of day it was when the player left, and the weather.
				if (bContinueWorld && R->TimeOfDay >= 0.f && SkyCycle)
				{
					SkyCycle->SetHour(R->TimeOfDay);
				}
				if (bContinueWorld)
				{
					SavedWeather = R->Weather;
				}
			}
		}
		// A world nobody chose a size for, and not one played before: as big as the Earth (worlds already played keep the
		// size they were made with).
		if (!bSizeChosen && !bHasRecord)
		{
			World.WorldSizeKm = FProcWorldSettings::DefaultWorldSizeKm;
			World.bEndless = false;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldAdmin")))
		{
			bAdminWorld = true;
		}
		if (bAdminWorld && Admins.Num() == 0)
		{
			Admins.Add(PlayerName); // whoever made the world
		}
		// The calendar: a carried-on world goes on from the day it was left; a new one starts at the start of its season.
		if (SkyCycle)
		{
			SkyCycle->SetCalendarSeed(World.Seed);
			if (SavedWorldDay >= 0.0)
			{
				SkyCycle->SetWorldDay(SavedWorldDay);
			}
			else
			{
				WorldStartDay = OceanCalendar::WorldDayAt(World.Seed, 1, EOceanSeason(StartSeason));
				SkyCycle->SetWorldDay(WorldStartDay + SkyCycle->GetHour() / 24.0);
			}
			// -OceanWorldSeason=midautumn starts that far into the year (for testing).
			FString SeasonName;
			EOceanSeason Forced;
			if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldSeason="), SeasonName) && OceanCalendar::ParseSeason(SeasonName, Forced))
			{
				const int32 Year = SkyCycle->GetDate().Year;
				SkyCycle->SetWorldDay(FMath::FloorToDouble(OceanCalendar::WorldDayAt(World.Seed, Year, Forced, 0.5)) + SkyCycle->GetHour() / 24.0);
			}
		}
		PlayStartTime = FPlatformTime::Seconds();
		LastAutoSave = PlayStartTime;
		// The render distance from the settings (-OceanWorldRenderDistance=M overrides it, for testing).
		{
			float Rd = 10000.f;
			if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
			{
				Rd = Save->RenderDistanceM;
			}
			FParse::Value(FCommandLine::Get(), TEXT("OceanWorldRenderDistance="), Rd);
			SetRenderDistance(Rd, false);
		}
		if (SkyCycle)
		{
			SkyCycle->StarMaterial = StarMaterial;
			// -OceanWorldTime=21.5 starts at that hour (for testing the night).
			float StartAt = -1.f;
			if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldTime="), StartAt) && StartAt >= 0.f)
			{
				SkyCycle->SetHour(StartAt);
			}
			SkyCycle->SetWorldDay(FMath::FloorToDouble(SkyCycle->GetWorldDay()) + SkyCycle->GetHour() / 24.0);
		}
		SetupSeaMaterials();
	}
	ResetWorld();
	EnsureGenerator();
	if (GetWorld()->IsGameWorld())
	{
		// Closing the window saves the voyage first.
		if (UGameViewportClient* VP = GetWorld()->GetGameViewport())
		{
			CloseRequestedHandle = VP->OnCloseRequested().AddUObject(this, &AProceduralOceanWorld::OnViewportCloseRequested);
		}
		if (Weather && Generator.IsValid())
		{
			// The wind blows the way the dunes lie; a new world starts in fair weather, a continued one as it was left.
			Weather->SetWorld(World.Seed, Generator->GetWindAngle());
			Weather->SetWeather(SavedWeather >= 0 && SavedWeather < int32(EOceanWeather::Count) ? EOceanWeather(SavedWeather) : EOceanWeather::Fair, true);
			// -OceanWorldWeather=Storm (clear, fair, cloudy, overcast, rain, storm, fog) starts in that weather.
			FString Forced;
			if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldWeather="), Forced))
			{
				for (int32 k = 0; k < int32(EOceanWeather::Count); ++k)
				{
					if (Forced.Equals(UOceanWeather::KindName(EOceanWeather(k)), ESearchCase::IgnoreCase))
					{
						Weather->SetWeather(EOceanWeather(k), true);
					}
				}
			}
		}
		SetupPlayer();
		// The menu's settings (brightness, day length, weather, the camera and the mouse...).
		ApplySettings(GameSettings, false);
		if (GameSettings.bHints && !FParse::Param(FCommandLine::Get(), TEXT("OceanWorldTour")) && !FParse::Param(FCommandLine::Get(), TEXT("OceanWorldGallery")))
		{
			ShowMessage(FString::Printf(TEXT("Ahoy! %s (seed %d)\nEsc menu   F12 captain's log\nF9 save this spot   F7 go to a saved spot"), *GetWorldName(), World.Seed),
				EOceanMessage::Info, 10.f);
		}
	}
}

void AProceduralOceanWorld::SetupSeaMaterials()
{
	{
		// Our own copies of the sea's materials, so their painted sky colours can dim at night.
		if (WaterMaterial)
		{
			FLinearColor Refl;
			if (WaterMaterial->GetVectorParameterValue(FMaterialParameterInfo(TEXT("SkyReflection")), Refl))
			{
				WaterSkyReflection = Refl;
			}
			WaterMID = UMaterialInstanceDynamic::Create(WaterMaterial, this);
			WaterSurface->SetMaterial(0, WaterMID);
			// -OceanWorldFoamDebug: the sea shows where its foam comes from (white horses red, surf green, wash blue).
			// (-OceanWorldFoamDebug=2: the still water's depth red (5 m and more full), how much of the waves it leaves green.)
			float FoamDebug = 0.f;
			if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldFoamDebug")) || FParse::Value(FCommandLine::Get(), TEXT("OceanWorldFoamDebug="), FoamDebug))
			{
				WaterMID->SetScalarParameterValue(TEXT("FoamDebug"), FMath::Max(FoamDebug, 1.f));
			}
		}
		if (WaterUndersideMaterial)
		{
			float Bright = 0.f;
			if (WaterUndersideMaterial->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Brightness")), Bright))
			{
				UndersideBrightness = Bright;
			}
			UndersideMID = UMaterialInstanceDynamic::Create(WaterUndersideMaterial, this);
			WaterUnderside->SetMaterial(0, UndersideMID);
		}
		CreateSeaMeshes();
	}
}

void AProceduralOceanWorld::RestartWorld(int32 Seed)
{
	PlayWorld(Seed, false);
}

void AProceduralOceanWorld::PlayWorld(int32 Seed, bool bContinue)
{
	UWorld* W = GetWorld();
	if (!W)
	{
		return;
	}
	SaveProgress();
	const FString Map = bMainMenu ? FString(UOceanWorldMenu::GameLevel()) : UWorld::RemovePIEPrefix(W->GetOutermost()->GetName());
	UE_LOG(LogOceanWorldActor, Display, TEXT("Opening %s with seed %d%s"), *Map, Seed, bContinue ? TEXT(" (carrying on)") : TEXT(""));
	UGameplayStatics::OpenLevel(this, FName(*Map), true, FString::Printf(TEXT("Seed=%d%s"), Seed, bContinue ? TEXT("?Continue=1") : TEXT("")));
}

void AProceduralOceanWorld::StartNewWorld(int32 Seed, float SizeKm, bool bAdmin, int32 StartSeason, const FString& Name, bool bCrew)
{
	UWorld* W = GetWorld();
	if (!W)
	{
		return;
	}
	SaveProgress();
	const FString Map = bMainMenu ? FString(UOceanWorldMenu::GameLevel()) : UWorld::RemovePIEPrefix(W->GetOutermost()->GetName());
	const FString Named = Name.TrimStartAndEnd().Left(40);
	UE_LOG(LogOceanWorldActor, Display, TEXT("New world %d \"%s\": %s, admin %s, starting in %s, %s"), Seed, *Named,
		SizeKm > 0.f ? *FString::Printf(TEXT("%.0f km across"), SizeKm) : TEXT("endless"), bAdmin ? TEXT("on") : TEXT("off"),
		OceanCalendar::SeasonName(EOceanSeason(FMath::Clamp(StartSeason, 0, OceanCalendar::NumSeasons - 1))), bCrew ? TEXT("a crew") : TEXT("a lone landlubber"));
	FString Options = FString::Printf(TEXT("Seed=%d?Size=%g?Admin=%d?Season=%d"), Seed, FMath::Max(SizeKm, 0.f), bAdmin ? 1 : 0, StartSeason);
	if (!Named.IsEmpty())
	{
		Options += TEXT("?Name=") + EncodeOption(Named);
	}
	if (bCrew)
	{
		Options += TEXT("?Crew=1");
	}
	UGameplayStatics::OpenLevel(this, FName(*Map), true, Options);
}

FString AProceduralOceanWorld::GetWorldName() const
{
	return WorldName.IsEmpty() ? FString::Printf(TEXT("Ocean world %d"), World.Seed) : WorldName;
}

bool AProceduralOceanWorld::IsAdmin() const
{
	return bAdminWorld && Admins.ContainsByPredicate([this](const FString& A) { return A.Equals(PlayerName, ESearchCase::IgnoreCase); });
}

void AProceduralOceanWorld::OpenCommandBox()
{
	UWorld* W = GetWorld();
	APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
	UGameViewportClient* VP = W ? W->GetGameViewport() : nullptr;
	if (!PC || !VP)
	{
		return;
	}
	if (!CommandBox.IsValid())
	{
		TWeakObjectPtr<AProceduralOceanWorld> WeakThis(this);
		SAssignNew(CommandBox, SOceanCommandBox)
			.OnCommand([WeakThis](const FString& Line)
			{
				AProceduralOceanWorld* Self = WeakThis.Get();
				if (!Self || !Self->CommandBox.IsValid())
				{
					return;
				}
				Self->CommandBox->AddLine(Line);
				TArray<FString> Said;
				Self->RunCommand(Line, Said);
				for (const FString& S : Said)
				{
					// (What went wrong starts with "!".)
					const bool bError = S.StartsWith(TEXT("!"));
					Self->CommandBox->AddLine(bError ? S.RightChop(1) : S, bError);
				}
			})
			.OnClose([WeakThis]()
			{
				if (AProceduralOceanWorld* Self = WeakThis.Get())
				{
					Self->CloseCommandBox();
				}
			});
		VP->AddViewportWidgetContent(CommandBox.ToSharedRef(), 40);
	}
	CommandBox->Open(TEXT("/"));
	FInputModeUIOnly Mode;
	Mode.SetWidgetToFocus(CommandBox->GetTypingLine());
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PC->SetInputMode(Mode);
}

void AProceduralOceanWorld::CloseCommandBox()
{
	UWorld* W = GetWorld();
	APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
	if (PC && !(Menu && Menu->IsOpen()))
	{
		PC->SetInputMode(FInputModeGameOnly());
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

void AProceduralOceanWorld::RunCommand(const FString& InLine, TArray<FString>& Out)
{
	FString Line = InLine.TrimStartAndEnd();
	while (Line.RemoveFromStart(TEXT("/")))
	{
	}
	TArray<FString> Words, Raw;
	Line.ParseIntoArrayWS(Raw);
	for (const FString& R : Raw)
	{
		Words.Add(R.ToLower());
	}
	if (Words.Num() == 0)
	{
		return;
	}
	auto JoinFrom = [](const TArray<FString>& List, int32 First)
	{
		FString J;
		for (int32 i = First; i < List.Num(); ++i)
		{
			J += (i > First ? TEXT(" ") : TEXT("")) + List[i];
		}
		return J;
	};
	if (Words[0] == TEXT("help") || Words[0] == TEXT("?"))
	{
		Out.Add(TEXT("/set clear, /set rain, /set tempest  (the weather; \"weather\" after it is fine too)"));
		Out.Add(TEXT("/set weather fair, cloudy, overcast, fog, storm or thunderstorm"));
		Out.Add(TEXT("/set time day, noon, evening, night, midnight, dawn or 14:30"));
		Out.Add(TEXT("/set season early autumn  (any of the twelve)   /set day 3"));
		Out.Add(TEXT("/moon, /tide  (the moon's phase, the tide and the waves)   /set moon full, new or 1 to the cycle's last day   /set tide high or low"));
		Out.Add(TEXT("/set admin <name>  (lets that player use commands)"));
		Out.Add(TEXT("/treasure  (where the nearest buried treasure is)   /treasure go  (takes you there)"));
		Out.Add(TEXT("/town  (the nearest hamlet, village, town and city)   /town go  (takes you to the nearest)   /town go city  (or hamlet, village, town)"));
		Out.Add(TEXT("/where  (your latitude and longitude)   /continent go  (takes you to the nearest continent)"));
		Out.Add(TEXT("/ships  (the ships at sea round you)   /ships board  (onto the nearest)   /ships show  (every kind side by side ahead)   /ships clear"));
		Out.Add(TEXT("/clear  (empties this box)"));
		Out.Add(FString::Printf(TEXT("You are %s%s"), *PlayerName, IsAdmin() ? TEXT(", an admin here.") : (bAdminWorld ? TEXT(", not an admin here.") : TEXT(": commands are off in this world."))));
		return;
	}
	if (Words[0] == TEXT("clear") && Words.Num() == 1)
	{
		if (CommandBox.IsValid())
		{
			CommandBox->ClearLines();
		}
		return;
	}
	if (!IsAdmin())
	{
		Out.Add(bAdminWorld ? FString::Printf(TEXT("!%s isn't an admin in this world."), *PlayerName)
			: FString(TEXT("!Commands are off in this world. Turn Admin on when you make a new world.")));
		return;
	}
	// --- /continent [go]: the nearest continent's shore
	if (Words[0] == TEXT("continent") && Generator.IsValid())
	{
		FVector Loc;
		FRotator View;
		double Xm = 0.0, Ym = 0.0;
		if (!GetPlayerPosition(Loc, View))
		{
			Out.Add(TEXT("!There is no player to look from."));
			return;
		}
		if (!Generator->FindContinentShoreM(Loc.X * 0.01, Loc.Y * 0.01, Xm, Ym))
		{
			Out.Add(TEXT("!This world has no continents (only worlds of 1,000 km and more do)."));
			return;
		}
		const FVector Shore(Xm * 100.0, Ym * 100.0, Loc.Z);
		const double Km = FVector::Dist2D(Shore, Loc) / 100000.0;
		if (Words.Num() >= 2 && (Words[1] == TEXT("go") || Words[1] == TEXT("tp")))
		{
			TeleportPlayer(Shore, true);
			Out.Add(FString::Printf(TEXT("Took you %.0f km to the nearest continent, at %s."), Km, *Generator->FormatLatLong(Shore.X, Shore.Y)));
			return;
		}
		Out.Add(FString::Printf(TEXT("The nearest continent's shore is %.0f km away, at %s. (/continent go takes you there.)"), Km,
			*Generator->FormatLatLong(Shore.X, Shore.Y)));
		return;
	}
	// --- /ships [show|clear]: the ships at sea round you, or one of every kind out on the water ahead to look at
	if ((Words[0] == TEXT("ships") || Words[0] == TEXT("ship")) && Words.Num() >= 2 && Words[1] == TEXT("board"))
	{
		FVector Loc;
		FRotator View;
		AOceanShip* Ship = GetPlayerPosition(Loc, View) ? FindShipToBoard(Loc, true) : nullptr;
		if (!Ship)
		{
			Out.Add(TEXT("!There are no ships near you to board."));
			return;
		}
		const double Dist = FVector::Dist2D(Ship->GetActorLocation(), Loc) / 100.0;
		if (!BoardShip(Ship))
		{
			Out.Add(TEXT("!No clear spot on her deck: try again in a moment."));
			return;
		}
		Out.Add(FString::Printf(TEXT("Aboard the %s (she was %.0f m away)."), *Ship->GetSpec().Name.ToLower(), Dist));
		return;
	}
	if ((Words[0] == TEXT("ships") || Words[0] == TEXT("ship")) && (Words.Num() < 2 || Words[1] == TEXT("where")))
	{
		FVector Loc;
		FRotator View;
		if (!GetPlayerPosition(Loc, View))
		{
			Out.Add(TEXT("!There is no player to look from."));
			return;
		}
		int32 Anchored = 0, Sailing = 0;
		const AOceanShip* Nearest = nullptr;
		bool bNearestSailing = false;
		auto Consider = [&](const AOceanShip* Ship, bool bSail)
		{
			if (!Ship)
			{
				return;
			}
			(bSail ? Sailing : Anchored)++;
			if (!Nearest || FVector::Dist2D(Ship->GetActorLocation(), Loc) < FVector::Dist2D(Nearest->GetActorLocation(), Loc))
			{
				Nearest = Ship;
				bNearestSailing = bSail;
			}
		};
		for (const TPair<FIntPoint, TWeakObjectPtr<AOceanShip>>& It : AnchoredShips)
		{
			Consider(It.Value.Get(), false);
		}
		for (const FSailingShip& S : SailingShips)
		{
			Consider(S.Ship.Get(), true);
		}
		if (!Nearest)
		{
			Out.Add(FString::Printf(TEXT("No ships within %.0f km: none at anchor near here, and the sea round you is too shallow to sail. (/ships show puts the five ahead of you.)"), ShipViewDistanceM / 1000.0));
			return;
		}
		Out.Add(FString::Printf(TEXT("%d at anchor and %d under sail within %.0f km. The nearest is a %s %s, %.0f m to the %s."), Anchored, Sailing, ShipViewDistanceM / 1000.0,
			*Nearest->GetSpec().Name.ToLower(), bNearestSailing ? TEXT("under sail") : TEXT("at anchor"), FVector::Dist2D(Nearest->GetActorLocation(), Loc) / 100.0,
			ShipCompassName(Loc, Nearest->GetActorLocation())));
		return;
	}
	if (Words[0] == TEXT("ships") || Words[0] == TEXT("ship"))
	{
		for (const TWeakObjectPtr<AOceanShip>& Old : ShowShips)
		{
			if (Old.IsValid())
			{
				Old->Destroy();
			}
		}
		ShowShips.Reset();
		if (Words.Num() >= 2 && Words[1] == TEXT("clear"))
		{
			Out.Add(TEXT("The ships are gone."));
			return;
		}
		FVector Loc;
		FRotator View;
		if (!GetPlayerPosition(Loc, View) || !Generator.IsValid())
		{
			Out.Add(TEXT("!There is no player to look from."));
			return;
		}
		const FVector Fw = FRotator(0.f, View.Yaw, 0.f).Vector(), Rt = FRotator(0.f, View.Yaw + 90.f, 0.f).Vector();
		// The first stretch of open water ahead deep enough for a galleon, with room for the whole row.
		const double Span = 28000.0;
		double Dist = -1.0;
		for (double R = 6000.0; R <= 300000.0 && Dist < 0.0; R += 2000.0)
		{
			const FVector C = Loc + Fw * R;
			bool bOk = true;
			for (double Sd = -Span; Sd <= Span && bOk; Sd += 2000.0)
			{
				for (double Fd = -2500.0; Fd <= 2500.0 && bOk; Fd += 2500.0)
				{
					const FVector Q = C + Rt * Sd + Fw * Fd;
					bOk = Generator->GetHeight(Q.X, Q.Y) < -700.0;
				}
			}
			Dist = bOk ? R : -1.0;
		}
		if (Dist < 0.0)
		{
			Out.Add(TEXT("!No open water ahead within 3 km: face the sea and try again."));
			return;
		}
		// Bows to the right, starboard sides towards you.
		const FVector Mid = FVector(Loc.X, Loc.Y, 0.0) + Fw * Dist;
		const FRotator Facing(0.f, View.Yaw + 90.f, 0.f);
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		for (int32 i = 0; i < int32(EOceanShipType::Count); ++i)
		{
			if (AOceanShip* Ship = GetWorld()->SpawnActor<AOceanShip>(Mid + Rt * ((i - 3) * 8000.0), Facing, Params))
			{
				Ship->SetShipType(EOceanShipType(i));
				ShowShips.Add(Ship);
			}
		}
		Out.Add(FString::Printf(TEXT("Sloop, schooner, brigantine, frigate, galleon, rowing boat and longboat, %.0f m ahead, left to right. (/ships clear takes them away.)"), Dist / 100.0));
		return;
	}
	// --- /town [go] [kind]
	if ((Words[0] == TEXT("town") || Words[0] == TEXT("towns") || Words[0] == TEXT("settlement")) && Generator.IsValid())
	{
		RunTownCommand(Words, Out);
		return;
	}
	// --- /moon, /tide: the lunar cycle, the tide and what they do to the sea
	if ((Words[0] == TEXT("moon") || Words[0] == TEXT("tide") || Words[0] == TEXT("tides")) && Words.Num() == 1 && SkyCycle)
	{
		const FOceanMoon& M = SkyCycle->GetMoon();
		Out.Add(FString::Printf(TEXT("%s; %.0f%% of the moon lit."), *SkyCycle->GetMoonText(), M.Lit * 100.f));
		Out.Add(FString::Printf(TEXT("The tide: %s. It turns every %.1f hours; %.1f m between high and low water today (%.1f m at full moon)."),
			*OceanMoon::TideText(M), M.TideHours * 0.5, M.TideRangeM, OceanMoon::SpringRangeM(World.Seed)));
		if (Weather)
		{
			Out.Add(FString::Printf(TEXT("Waves out at sea %.1f m, swell %.1f m%s."), Weather->GetWaveHeightM(), Weather->GetSwellHeightM(),
				M.WaveBoost > 1.05f ? *FString::Printf(TEXT(" (%.0f%% bigger for the moon)"), (M.WaveBoost - 1.f) * 100.f) : TEXT("")));
		}
		return;
	}
	// --- /where, /treasure [go]
	if (Words[0] == TEXT("where") && Generator.IsValid())
	{
		FVector Loc;
		FRotator View;
		if (GetPlayerPosition(Loc, View))
		{
			Out.Add(FString::Printf(TEXT("You are at %s (X %.1f km north, Y %.1f km east of the start)."), *Generator->FormatLatLong(Loc.X, Loc.Y),
				Loc.X / 100000.0, Loc.Y / 100000.0));
		}
		return;
	}
	if (Words[0] == TEXT("treasure") && Generator.IsValid())
	{
		FVector Loc;
		FRotator View;
		if (!GetPlayerPosition(Loc, View))
		{
			Out.Add(TEXT("!There is no player to look from."));
			return;
		}
		FOceanTreasureSite Site;
		if (!OceanTreasure::FindNearest(*Generator, Loc, Site))
		{
			Out.Add(TEXT("!No buried treasure found where the treasure islands begin. Sail on and try again."));
			return;
		}
		const double Km = FVector::Dist2D(Site.Location, Loc) / 100000.0;
		if (Words.Num() >= 2 && (Words[1] == TEXT("go") || Words[1] == TEXT("tp")))
		{
			// A few steps from the X, looking at it.
			const FVector Back = FRotator(0.f, Site.Yaw, 0.f).Vector() * 600.0;
			TeleportPlayer(Site.Location - Back, true);
			if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
			{
				PC->SetControlRotation(FRotator(-15.f, Site.Yaw, 0.f));
			}
			Out.Add(FString::Printf(TEXT("Took you %.0f km to the treasure at %s. Hold E on the X to dig."), Km, *Generator->FormatLatLong(Site.Location.X, Site.Location.Y)));
			return;
		}
		Out.Add(FString::Printf(TEXT("The nearest buried treasure is %.0f km away, at %s. (/treasure go takes you there.)"), Km,
			*Generator->FormatLatLong(Site.Location.X, Site.Location.Y)));
		return;
	}
	if (Words[0] != TEXT("set") || Words.Num() < 2)
	{
		Out.Add(FString::Printf(TEXT("!Unknown command \"/%s\". Try /help."), *Line));
		return;
	}
	const FString& What = Words[1];

	// --- /set time ...
	if (What == TEXT("time"))
	{
		if (Words.Num() < 3 || !SkyCycle)
		{
			Out.Add(TEXT("!Set the time to what? /set time day, noon, night, 14:30 ..."));
			return;
		}
		static const TPair<const TCHAR*, float> Named[] = { { TEXT("day"), 8.f }, { TEXT("morning"), 8.f }, { TEXT("noon"), 12.f }, { TEXT("midday"), 12.f },
			{ TEXT("afternoon"), 15.f }, { TEXT("evening"), 19.f }, { TEXT("dusk"), 19.5f }, { TEXT("sunset"), 19.5f }, { TEXT("night"), 22.f },
			{ TEXT("midnight"), 0.f }, { TEXT("dawn"), 6.f }, { TEXT("sunrise"), 6.f } };
		float Hour = -1.f;
		for (const auto& N : Named)
		{
			if (Words[2] == N.Key)
			{
				Hour = N.Value;
			}
		}
		if (Hour < 0.f)
		{
			FString H, M;
			if (Words[2].Split(TEXT(":"), &H, &M))
			{
				Hour = FCString::Atof(*H) + FCString::Atof(*M) / 60.f;
			}
			else if (Words[2].IsNumeric())
			{
				Hour = FCString::Atof(*Words[2]);
			}
		}
		if (Hour < 0.f || Hour >= 24.f)
		{
			Out.Add(FString::Printf(TEXT("!\"%s\" isn't a time. Try day, noon, night or 14:30."), *Words[2]));
			return;
		}
		SkyCycle->SetHour(Hour);
		Out.Add(FString::Printf(TEXT("The time is now %s."), *SkyCycle->GetClockText()));
		return;
	}

	// --- /set admin <name>
	if (What == TEXT("admin"))
	{
		if (Raw.Num() < 3)
		{
			Out.Add(TEXT("!Who? /set admin <name>"));
			return;
		}
		const FString Name = JoinFrom(Raw, 2);
		if (Admins.ContainsByPredicate([&Name](const FString& A) { return A.Equals(Name, ESearchCase::IgnoreCase); }))
		{
			Out.Add(FString::Printf(TEXT("%s is already an admin."), *Name));
			return;
		}
		Admins.Add(Name);
		SaveProgress();
		Out.Add(FString::Printf(TEXT("%s can use commands now."), *Name));
		return;
	}

	// --- /set moon <day | full | new>, /set tide <high | low>
	if (What == TEXT("moon") && SkyCycle)
	{
		const FOceanMoon& M = SkyCycle->GetMoon();
		const FString Arg = Words.Num() >= 3 ? Words[2] : FString();
		const int32 Day = Arg == TEXT("full") ? M.CentreDay : (Arg == TEXT("new") ? 1 : (Arg.IsNumeric() ? FCString::Atoi(*Arg) : 0));
		if (Day < 1 || Day > M.CycleDays)
		{
			Out.Add(FString::Printf(TEXT("!The moon's cycle here has days 1 to %d (full on day %d). Try /set moon full."), M.CycleDays, M.CentreDay));
			return;
		}
		SkyCycle->SetWorldDay(OceanMoon::CycleDayStart(World.Seed, SkyCycle->GetWorldDay(), Day) + SkyCycle->GetHour() / 24.0);
		Out.Add(FString::Printf(TEXT("It is now %s. %s."), *SkyCycle->GetMoonText(), *OceanMoon::TideText(SkyCycle->GetMoon())));
		return;
	}
	if (What == TEXT("tide") && SkyCycle)
	{
		const bool bHigh = Words.Num() >= 3 && Words[2] == TEXT("high");
		if (Words.Num() < 3 || (!bHigh && Words[2] != TEXT("low")))
		{
			Out.Add(TEXT("!High or low? /set tide high"));
			return;
		}
		SkyCycle->SetWorldDay(OceanMoon::NextTide(World.Seed, SkyCycle->GetWorldDay(), bHigh));
		Out.Add(FString::Printf(TEXT("It is now %s: %s."), *SkyCycle->GetClockText(), *OceanMoon::TideText(SkyCycle->GetMoon())));
		return;
	}

	// --- /set season <name>, /set day <n>
	if ((What == TEXT("season") || What == TEXT("day")) && SkyCycle)
	{
		const FOceanDate Now = SkyCycle->GetDate();
		const float Hour = SkyCycle->GetHour();
		if (What == TEXT("day"))
		{
			const int32 Day = Words.Num() >= 3 && Words[2].IsNumeric() ? FCString::Atoi(*Words[2]) : 0;
			if (Day < 1 || Day > Now.SeasonDays)
			{
				Out.Add(FString::Printf(TEXT("!%s has days 1 to %d."), OceanCalendar::SeasonName(Now.Season), Now.SeasonDays));
				return;
			}
			SkyCycle->SetWorldDay(OceanCalendar::WorldDayAt(World.Seed, Now.Year, Now.Season) + (Day - 1) + Hour / 24.0);
		}
		else
		{
			EOceanSeason Season;
			const FString Name = JoinFrom(Words, 2);
			if (!OceanCalendar::ParseSeason(Name, Season))
			{
				Out.Add(TEXT("!Which season? early, mid or late spring, summer, autumn or winter."));
				return;
			}
			SkyCycle->SetWorldDay(OceanCalendar::WorldDayAt(World.Seed, Now.Year, Season) + Hour / 24.0);
		}
		Out.Add(FString::Printf(TEXT("It is now %s, year %d."), *SkyCycle->GetSeasonText(), SkyCycle->GetDate().Year));
		return;
	}

	// --- the weather: /set clear, /set rain weather, /set tempest, /set weather fog ...
	FString Kind = What;
	if (Kind == TEXT("weather") && Words.Num() >= 3)
	{
		Kind = Words[2];
	}
	static const TPair<const TCHAR*, EOceanWeather> Weathers[] = { { TEXT("clear"), EOceanWeather::Clear }, { TEXT("sunny"), EOceanWeather::Clear },
		{ TEXT("sun"), EOceanWeather::Clear }, { TEXT("fair"), EOceanWeather::Fair }, { TEXT("cloudy"), EOceanWeather::Cloudy }, { TEXT("clouds"), EOceanWeather::Cloudy },
		{ TEXT("overcast"), EOceanWeather::Overcast }, { TEXT("rain"), EOceanWeather::Rain }, { TEXT("rainy"), EOceanWeather::Rain },
		{ TEXT("tempest"), EOceanWeather::Storm }, { TEXT("storm"), EOceanWeather::Storm }, { TEXT("gale"), EOceanWeather::Storm },
		{ TEXT("thunderstorm"), EOceanWeather::Thunderstorm }, { TEXT("thunder"), EOceanWeather::Thunderstorm }, { TEXT("fog"), EOceanWeather::Fog },
		{ TEXT("foggy"), EOceanWeather::Fog } };
	for (const auto& Wx : Weathers)
	{
		if (Kind == Wx.Key)
		{
			if (Weather)
			{
				Weather->SetWeather(Wx.Value, true);
			}
			Out.Add(FString::Printf(TEXT("The weather is now %s."), UOceanWeather::KindName(Wx.Value)));
			return;
		}
	}
	Out.Add(FString::Printf(TEXT("!Can't set \"%s\". Try /help."), *Words[1]));
}

void AProceduralOceanWorld::OpenMenu(bool bPauseGame)
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC)
	{
		return;
	}
	if (!Menu)
	{
		Menu = CreateWidget<UOceanWorldMenu>(PC, UOceanWorldMenu::StaticClass());
		Menu->SetOceanWorld(this);
	}
	Menu->Open(bPauseGame);
}

void AProceduralOceanWorld::OnEscapePressed()
{
	if (bTourActive)
	{
		return;
	}
	if (Menu && Menu->IsOpen())
	{
		Menu->HandleEscape();
	}
	else if (IsBigMapShown())
	{
		ToggleMap();
	}
	else
	{
		OpenMenu();
	}
}

void AProceduralOceanWorld::EnsureMap()
{
	UWorld* W = GetWorld();
	APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
	if (WorldMap || !PC || !W->IsGameWorld() || bGallery)
	{
		return;
	}
	WorldMap = CreateWidget<UOceanWorldMap>(PC, UOceanWorldMap::StaticClass());
	WorldMap->SetOceanWorld(this);
	WorldMap->AddToViewport(35); // under the messages, the debug screen and the menu
	WorldMap->SetVisibility(ESlateVisibility::SelfHitTestInvisible); // (the big chart takes clicks: teleporting)
}

void AProceduralOceanWorld::ToggleMap()
{
	EnsureMap();
	if (WorldMap)
	{
		WorldMap->SetBig(!WorldMap->IsBig());
	}
}

bool AProceduralOceanWorld::IsBigMapShown() const
{
	return WorldMap && WorldMap->IsBig();
}

void AProceduralOceanWorld::UpdateTreasureAndMap(APlayerController* PC)
{
	EnsureMap();
	if (PC->WasInputKeyJustPressed(EKeys::M))
	{
		ToggleMap();
	}
	if (WorldMap && WorldMap->IsBig())
	{
		// Zoom: the mouse wheel, or + and -.
		if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp) || PC->WasInputKeyJustPressed(EKeys::Equals) || PC->WasInputKeyJustPressed(EKeys::Add))
		{
			WorldMap->Zoom(-1);
		}
		if (PC->WasInputKeyJustPressed(EKeys::MouseScrollDown) || PC->WasInputKeyJustPressed(EKeys::Hyphen) || PC->WasInputKeyJustPressed(EKeys::Subtract))
		{
			WorldMap->Zoom(1);
		}
	}
	ACharacter* Char = Cast<ACharacter>(PC->GetPawn());
	if (!TreasureHunt || !Generator.IsValid() || !Char || TourCamera)
	{
		return;
	}
	const bool bBoarded = UpdateBoarding(PC);
	const UCharacterMovementComponent* Move = Char->GetCharacterMovement();
	const bool bOnFoot = Move && (Move->MovementMode == MOVE_Walking || Move->MovementMode == MOVE_NavWalking);
	const double HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
	TreasureHunt->UpdateHunt(*Generator, Char->GetActorLocation() - FVector(0.0, 0.0, HalfHeight), bOnFoot, PC->IsInputKeyDown(EKeys::E) && !bBoarded,
		PC->WasInputKeyJustPressed(EKeys::E) && !bBoarded, GetWorld()->GetDeltaSeconds());
}

AOceanShip* AProceduralOceanWorld::FindShipToBoard(const FVector& Feet, bool bAnyDistance) const
{
	AOceanShip* Best = nullptr;
	double BestDist = 0.0;
	auto Consider = [&](AOceanShip* Ship)
	{
		if (!Ship)
		{
			return;
		}
		const FOceanShipSpec& S = Ship->GetSpec();
		// In her own frame: alongside her (within a few metres of the hull), and down by the water, not up on her deck.
		const FVector Local = Ship->GetActorTransform().InverseTransformPosition(Feet);
		const double Dist = FVector::Dist2D(Ship->GetActorLocation(), Feet);
		if (!bAnyDistance && (FMath::Abs(Local.X) > S.LengthM * 50.0 + 400.0 || FMath::Abs(Local.Y) > S.BeamM * 50.0 + 400.0 || Local.Z > S.FreeboardM * 100.0 - 60.0))
		{
			return;
		}
		if (!Best || Dist < BestDist)
		{
			Best = Ship;
			BestDist = Dist;
		}
	};
	for (const TPair<FIntPoint, TWeakObjectPtr<AOceanShip>>& It : AnchoredShips)
	{
		Consider(It.Value.Get());
	}
	for (const FSailingShip& S : SailingShips)
	{
		Consider(S.Ship.Get());
	}
	for (const TWeakObjectPtr<AOceanShip>& Ship : ShowShips)
	{
		Consider(Ship.Get());
	}
	for (const FMooredShip& M : MooredShips)
	{
		Consider(M.Ship.Get());
	}
	Consider(PlayerShip.Get());
	for (const TWeakObjectPtr<AOceanShip>& Left : LeftShips)
	{
		Consider(Left.Get());
	}
	return Best;
}

bool AProceduralOceanWorld::BoardShip(AOceanShip* Ship)
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	if (!Ship || !Char)
	{
		return false;
	}
	TArray<FVector> Spots;
	Ship->GetBoardingSpots(Spots);
	for (const FVector& Spot : Spots)
	{
		// (TeleportTo refuses a spot where the capsule would be stuck in a mast or a bulkhead.)
		if (Char->TeleportTo(Spot, Char->GetActorRotation()))
		{
			if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
			{
				Move->StopMovementImmediately();
				Move->SetMovementMode(MOVE_Falling);
			}
			AboardShip = Ship; // (from the first moment, or a wave beside her could keep them swimming)
			AboardWas = FTransform(FRotator(0.0, Ship->GetHeading(), 0.0), FVector(Ship->GetActorLocation().X, Ship->GetActorLocation().Y, 0.0));
			return true;
		}
	}
	return false;
}

bool AProceduralOceanWorld::UpdateBoarding(APlayerController* PC)
{
	ACharacter* Char = Cast<ACharacter>(PC->GetPawn());
	if (!Char)
	{
		return false;
	}
	if (UpdateHelm(PC))
	{
		return true;
	}
	const double HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
	const FVector Feet = Char->GetActorLocation() - FVector(0.0, 0.0, HalfHeight);
	// From the water (swimming, or wading at the sea's edge), or from a pier beside a ship tied up to it.
	const UCharacterMovementComponent* Move = Char->GetCharacterMovement();
	const bool bInWater = (Move && Move->MovementMode == MOVE_Swimming) || Feet.Z < 120.0;
	const bool bOnFoot = Move && Move->MovementMode == MOVE_Walking;
	AOceanShip* Ship = bInWater ? FindShipToBoard(Feet, false) : (bOnFoot ? FindMooredShipFromPier(Feet) : nullptr);
	if (!Ship)
	{
		return false;
	}
	constexpr int32 BoardKey = 0x5B0A;
	if (PC->WasInputKeyJustPressed(EKeys::E))
	{
		if (BoardShip(Ship))
		{
			ShowMessage(FString::Printf(TEXT("Aboard the %s."), *Ship->GetSpec().Name.ToLower()), EOceanMessage::Good, 2.5f, BoardKey);
		}
		return true;
	}
	ShowMessage(FString::Printf(TEXT("E: climb aboard the %s"), *Ship->GetSpec().Name.ToLower()), EOceanMessage::Info, 0.5f, BoardKey);
	return false;
}

void AProceduralOceanWorld::ToggleDebugOverlay()
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC)
	{
		return;
	}
	if (!DebugOverlay)
	{
		DebugOverlay = CreateWidget<UOceanWorldDebugOverlay>(PC, UOceanWorldDebugOverlay::StaticClass());
		DebugOverlay->SetOceanWorld(this);
	}
	DebugOverlay->SetShown(!DebugOverlay->IsShown());
}

void AProceduralOceanWorld::ShowMessage(const FString& Text, EOceanMessage Kind, float Seconds, int32 Key)
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->IsLocalController())
	{
		return;
	}
	if (!Hud)
	{
		Hud = CreateWidget<UOceanWorldHud>(PC, UOceanWorldHud::StaticClass());
	}
	if (Hud)
	{
		Hud->Show(Text, Kind, Seconds, Key);
	}
}

bool AProceduralOceanWorld::IsDebugOverlayShown() const
{
	return DebugOverlay && DebugOverlay->IsShown();
}

bool AProceduralOceanWorld::GetPlayerPosition(FVector& OutLocation, FRotator& OutView) const
{
	const UWorld* W = GetWorld();
	const APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn)
	{
		return false;
	}
	OutLocation = Pawn->GetActorLocation();
	OutView = PC->GetControlRotation();
	return true;
}

FOceanWorldStats AProceduralOceanWorld::GetWorldStats() const
{
	FOceanWorldStats S;
	S.TerrainChunks = Chunks.Num();
	for (const TPair<uint64, FChunk>& C : Chunks)
	{
		S.NaniteChunks += C.Value.NaniteComp ? 1 : 0;
	}
	S.Building = PendingChunks.Num() + PendingFoliage.Num() + PendingCaves.Num() + ReadyChunks.Num();
	for (const TPair<FFoliageCellKey, TArray<UInstancedStaticMeshComponent*>>& Cell : FoliageCells)
	{
		for (const UInstancedStaticMeshComponent* C : Cell.Value)
		{
			if (IsValid(C))
			{
				++S.PlantGroups;
				S.Plants += C->GetInstanceCount();
			}
		}
	}
	return S;
}

void AProceduralOceanWorld::AddWaypoint(FVector Location, const FString& Name)
{
	FOceanWaypoint W;
	W.Name = Name.IsEmpty() ? FString::Printf(TEXT("Spot %d"), Waypoints.Num() + 1) : Name;
	W.Location = Location;
	Waypoints.Add(W);
	SaveWaypoints();
	const FString Msg = FString::Printf(TEXT("Saved waypoint %d \"%s\" at X %.0f m, Y %.0f m, height %.0f m (F7 brings you back)"),
		Waypoints.Num(), *W.Name, Location.X * 0.01, Location.Y * 0.01, Location.Z * 0.01);
	UE_LOG(LogOceanWorldActor, Display, TEXT("%s"), *Msg);
	ShowMessage(Msg, EOceanMessage::Good, 5.f);
	if (DebugOverlay)
	{
		DebugOverlay->Flash(FString::Printf(TEXT("Saved waypoint %d"), Waypoints.Num()));
	}
}

bool AProceduralOceanWorld::TravelToNextWaypoint()
{
	if (Waypoints.Num() == 0)
	{
		ShowMessage(TEXT("No waypoints yet: press F9 to save where you are."), EOceanMessage::Warning, 4.f);
		return false;
	}
	const int32 Index = NextWaypoint % Waypoints.Num();
	NextWaypoint = Index + 1;
	const FOceanWaypoint& W = Waypoints[Index];
	TeleportPlayer(W.Location, false);
	const FString Msg = FString::Printf(TEXT("Waypoint %d of %d: %s"), Index + 1, Waypoints.Num(), *W.Name);
	ShowMessage(Msg, EOceanMessage::Info, 4.f);
	if (DebugOverlay)
	{
		DebugOverlay->Flash(Msg);
	}
	return true;
}

void AProceduralOceanWorld::TeleportPlayer(FVector Location, bool bToGround)
{
	UWorld* W = GetWorld();
	APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	if (!Char || !Generator.IsValid())
	{
		return;
	}
	Generator->ClampToWorld(Location.X, Location.Y, 25000.0);
	const double Ground = Generator->GetHeight(Location.X, Location.Y);
	const double HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
	if (bToGround)
	{
		// On the ground, or floating on the sea if the ground there is under water.
		Location.Z = Ground >= 0.0 ? Ground + HalfHeight + 20.0 : 20.0;
	}
	else
	{
		Location.Z = FMath::Max(Location.Z, Ground + HalfHeight + 10.0);
	}
	UpdateTerrain(Location, true); // ground under the player before they land
	Char->SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
	if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
	{
		Move->Velocity = FVector::ZeroVector;
		// Held there (not falling) until the ground's collision under them is in (see UpdateLandingHold).
		if (bToGround && Ground >= 0.0 && W->IsGameWorld() && (Move->IsMovingOnGround() || Move->IsFalling()))
		{
			LandingSpot = Location;
			LandingHoldUntil = W->GetTimeSeconds() + 20.0;
			Move->SetMovementMode(MOVE_Flying);
		}
	}
	UE_LOG(LogOceanWorldActor, Display, TEXT("Teleported the player to X %.1f m, Y %.1f m, Z %.1f m"), Location.X * 0.01, Location.Y * 0.01, Location.Z * 0.01);
}

void AProceduralOceanWorld::UpdateLandingHold()
{
	if (LandingHoldUntil <= 0.0)
	{
		return;
	}
	UWorld* W = GetWorld();
	APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	UCharacterMovementComponent* Move = Char ? Char->GetCharacterMovement() : nullptr;
	const UOceanExplorerComponent* Explorer = Char ? Char->FindComponentByClass<UOceanExplorerComponent>() : nullptr;
	if (!Move || !Generator.IsValid() || Move->MovementMode != MOVE_Flying || (Explorer && Explorer->IsFlying()))
	{
		LandingHoldUntil = 0.0; // (gone, or moved on: swimming, or flying of their own accord)
		return;
	}
	// Solid ground under them where the terrain is (or something standing on it: a building's floor, a quay)?
	const double Ground = Generator->GetHeight(LandingSpot.X, LandingSpot.Y);
	FHitResult Hit;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(OceanLanding), false, Char);
	const bool bHit = W->LineTraceSingleByChannel(Hit, LandingSpot + FVector(0, 0, 100.0), FVector(LandingSpot.X, LandingSpot.Y, Ground - 300.0), ECC_Visibility, Params);
	const bool bReady = bHit && Hit.ImpactPoint.Z > Ground - 40.0;
	if (bReady || W->GetTimeSeconds() > LandingHoldUntil)
	{
		LandingHoldUntil = 0.0;
		Move->SetMovementMode(MOVE_Falling);
		return;
	}
	Char->SetActorLocation(LandingSpot, false, nullptr, ETeleportType::TeleportPhysics);
	Move->Velocity = FVector::ZeroVector;
}

void AProceduralOceanWorld::SaveWaypoints()
{
	UWorld* W = GetWorld();
	if (!W || !W->IsGameWorld() || bGallery)
	{
		return;
	}
	UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load();
	FOceanWorldRecord* R = const_cast<FOceanWorldRecord*>(Save->Find(World.Seed));
	if (!R)
	{
		SaveProgress();
		return;
	}
	R->Waypoints = Waypoints;
	Save->Save();
}

void AProceduralOceanWorld::SaveProgress(bool bInBackground)
{
	UWorld* W = GetWorld();
	if (!W || !W->IsGameWorld() || bGallery || bPerfTest || bMainMenu)
	{
		return;
	}
	FVector Loc;
	FRotator View;
	if (!bTourActive && GetPlayerPosition(Loc, View))
	{
		bHasLastPlayerPos = true;
		LastPlayerLoc = Loc;
		LastPlayerYaw = float(View.Yaw);
	}
	UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load();
	FOceanWorldRecord& R = Save->Touch(World.Seed);
	if (bHasLastPlayerPos)
	{
		R.bHasPosition = true;
		R.PlayerLocation = LastPlayerLoc;
		R.PlayerYaw = LastPlayerYaw;
	}
	const double Now = FPlatformTime::Seconds();
	if (PlayStartTime > 0.0)
	{
		R.MinutesPlayed += float((Now - PlayStartTime) / 60.0);
	}
	PlayStartTime = Now;
	LastAutoSave = Now;
	R.Waypoints = Waypoints;
	if (SkyCycle)
	{
		R.TimeOfDay = SkyCycle->GetHour();
	}
	if (Weather && !bTourActive)
	{
		R.Weather = int32(Weather->GetKind());
	}
	if (SkyCycle && !bTourActive)
	{
		R.WorldDay = SkyCycle->GetWorldDay();
	}
	R.StartDay = WorldStartDay;
	R.WorldSizeKm = World.WorldSizeKm;
	R.bEndless = World.bEndless;
	R.bAdmin = bAdminWorld;
	R.Admins = Admins;
	if (!WorldName.IsEmpty())
	{
		R.Name = WorldName;
	}
	R.bCrew = bCrewWorld;
	if (TreasureHunt)
	{
		R.TreasuresFound = TreasureHunt->GetFound();
		R.Gold = TreasureHunt->GetGold();
	}
	if (bInBackground)
	{
		Save->SaveInBackground();
	}
	else
	{
		Save->Save();
	}
}

void AProceduralOceanWorld::HandleGameKeys()
{
	UWorld* W = GetWorld();
	APlayerController* PC = W->GetFirstPlayerController();
	if (!PC)
	{
		return;
	}
#if WITH_EDITOR
	HookEditorEscape();
#endif
	FVector Loc;
	FRotator View;
	if (!TourCamera && GetPlayerPosition(Loc, View))
	{
		bHasLastPlayerPos = true;
		LastPlayerLoc = Loc;
		LastPlayerYaw = float(View.Yaw);
	}
	if (bTourActive || (Menu && Menu->IsOpen()) || (CommandBox.IsValid() && CommandBox->IsOpen()))
	{
		return;
	}
	if (PC->WasInputKeyJustPressed(EKeys::Slash) || PC->WasInputKeyJustPressed(EKeys::Divide))
	{
		OpenCommandBox();
		return;
	}
	if (PC->WasInputKeyJustPressed(EKeys::Escape) || PC->WasInputKeyJustPressed(EKeys::Gamepad_Special_Right))
	{
		// (Esc puts the big map away first.)
		if (IsBigMapShown())
		{
			ToggleMap();
			return;
		}
		OpenMenu();
		return;
	}
	UpdateTreasureAndMap(PC);
	if (PC->WasInputKeyJustPressed(EKeys::F12))
	{
		ToggleDebugOverlay();
	}
	if (PC->WasInputKeyJustPressed(EKeys::F9) && bHasLastPlayerPos)
	{
		AddWaypoint(LastPlayerLoc, FString());
	}
	if (PC->WasInputKeyJustPressed(EKeys::F7))
	{
		TravelToNextWaypoint();
	}
	// Every couple of minutes (as the settings say), remember where the player is (in case the game is closed without
	// the menu).
	if (GameSettings.AutosaveMinutes > 0 && FPlatformTime::Seconds() - LastAutoSave > GameSettings.AutosaveMinutes * 60.0)
	{
		SaveProgress(true);
	}
	// A new pawn gets the view settings too.
	if (PC->GetPawn() && PC->GetPawn() != ViewSettingsPawn.Get())
	{
		ApplyPlayerViewSettings();
	}
}

#if WITH_EDITOR
void AProceduralOceanWorld::HookEditorEscape()
{
	// Only while playing in the editor, whose viewport hands Esc to "stop playing" before the game sees it.
	UWorld* W = GetWorld();
	if (!GIsEditor || !W || W->WorldType != EWorldType::PIE)
	{
		return;
	}
	if (!EscapeProcessor.IsValid() && FSlateApplication::IsInitialized())
	{
		EscapeProcessor = MakeShared<FOceanEscapeProcessor>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(EscapeProcessor, 0);
	}
	UGameViewportClient* Viewport = W->GetGameViewport();
	if (!Viewport || Viewport->OnGameViewportInputKey().IsBoundToObject(this))
	{
		return;
	}
	EditorKeyHandler = Viewport->OnGameViewportInputKey();
	Viewport->OnGameViewportInputKey().BindUObject(this, &AProceduralOceanWorld::HandleEditorViewportKey);
	HookedViewport = Viewport;
}

bool AProceduralOceanWorld::HandleSlateEscape(bool bRepeat)
{
	UWorld* W = GetWorld();
	UGameViewportClient* GVC = W ? W->GetGameViewport() : nullptr;
	TSharedPtr<SViewport> ViewportWidget = GVC ? GVC->GetGameViewportWidget() : nullptr;
	if (!ViewportWidget.IsValid() || bTourActive || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	// Only when the keyboard is in this game: its viewport, the menu over it, or the play window holding them
	// (Esc typed into some other editor panel keeps doing what it does there).
	FSlateApplication& App = FSlateApplication::Get();
	bool bOurs = ViewportWidget->HasAnyUserFocusOrFocusedDescendants();
	const TSharedPtr<SWidget> Focused = App.GetUserFocusedWidget(0);
	if (!bOurs && Focused.IsValid())
	{
		FWidgetPath Path;
		if (App.FindPathToWidget(ViewportWidget.ToSharedRef(), Path))
		{
			bOurs = Path.ContainsWidget(Focused.Get());
		}
	}
	if (!bOurs)
	{
		return false;
	}
	if (!bRepeat)
	{
		OnEscapePressed();
	}
	return true;
}

void AProceduralOceanWorld::UnhookEditorEscape()
{
	if (EscapeProcessor.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(EscapeProcessor);
	}
	EscapeProcessor.Reset();
	if (UGameViewportClient* Viewport = HookedViewport.Get())
	{
		if (Viewport->OnGameViewportInputKey().IsBoundToObject(this))
		{
			Viewport->OnGameViewportInputKey() = EditorKeyHandler;
		}
	}
	HookedViewport.Reset();
	EditorKeyHandler.Unbind();
}

bool AProceduralOceanWorld::HandleEditorViewportKey(FKey Key, FModifierKeysState Modifiers, EInputEvent Event)
{
	if (Key == EKeys::Escape && !bTourActive)
	{
		if (Modifiers.IsShiftDown())
		{
			// Shift+Esc still stops playing.
			return EditorKeyHandler.IsBound() && EditorKeyHandler.Execute(Key, FModifierKeysState(), Event);
		}
		if (Event == IE_Pressed)
		{
			OnEscapePressed();
		}
		return true;
	}
	return EditorKeyHandler.IsBound() && EditorKeyHandler.Execute(Key, Modifiers, Event);
}
#endif

void AProceduralOceanWorld::EndPlay(const EEndPlayReason::Type Reason)
{
	SaveProgress();
	UOceanWorldSaveGame::WaitForWrites(); // (nothing is left half written when the game closes)
	if (CloseRequestedHandle.IsValid())
	{
		if (UGameViewportClient* VP = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
		{
			VP->OnCloseRequested().Remove(CloseRequestedHandle);
		}
		CloseRequestedHandle.Reset();
	}
	if (GetWorld() && GetWorld()->IsGameWorld())
	{
		RemoveLookSettings();
	}
	if (CommandBox.IsValid())
	{
		if (UGameViewportClient* VP = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
		{
			VP->RemoveViewportWidgetContent(CommandBox.ToSharedRef());
		}
		CommandBox.Reset();
	}
#if WITH_EDITOR
	UnhookEditorEscape();
#endif
	PendingChunks.Empty();
	PendingCaves.Empty();
	PendingFoliage.Empty();
	PendingNanite.Empty();
	Super::EndPlay(Reason);
}

void AProceduralOceanWorld::Destroyed()
{
	DestroyGeneratedComponents();
	Super::Destroyed();
}

bool AProceduralOceanWorld::ShouldTickIfViewportsOnly() const
{
	return bGenerateInEditor;
}

#if WITH_EDITOR
void AProceduralOceanWorld::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	ResetWorld();
}
#endif

void AProceduralOceanWorld::RegenerateWorld()
{
	ResetWorld();
}

void AProceduralOceanWorld::EnsureGenerator()
{
	if (Generator.IsValid() && GeneratorSettings == World)
	{
		return;
	}
	const double T0 = FPlatformTime::Seconds();
	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> NewGen = MakeShared<FProcWorldGenerator, ESPMode::ThreadSafe>();
	// Sunny slopes keep less snow than shady ones: take the sun's direction from the level (as it was built: the sun
	// moves through the day while playing, the snow does not).
	FVector BaseToSun;
	if (SkyCycle && SkyCycle->GetBaseSunDirection(BaseToSun))
	{
		NewGen->SetSunDirection(FVector2D(BaseToSun.X, BaseToSun.Y));
	}
	else
	{
		for (TActorIterator<ADirectionalLight> It(GetWorld()); It; ++It)
		{
			const FVector LightDir = It->GetActorForwardVector(); // the way the light travels
			NewGen->SetSunDirection(FVector2D(-LightDir.X, -LightDir.Y));
			break;
		}
	}
	NewGen->Initialize(World);
	ProcNaniteTerrain::Initialize();
	Generator = NewGen;
	GeneratorSettings = World;
	UE_LOG(LogOceanWorldActor, Log, TEXT("Ocean world seed %d ready in %.2fs: %s, land %.1f%% (%d continents, %.1f%% of the planet), the start at %s"), World.Seed,
		FPlatformTime::Seconds() - T0,
		World.bEndless ? TEXT("endless") : *FString::Printf(TEXT("%.0f km wide%s"), World.WorldSizeKm, Generator->IsPlanet() ? TEXT(" (a planet)") : TEXT("")),
		Generator->GetMeasuredLandFraction() * 100.f, Generator->GetContinentCount(), Generator->GetPlanetLandFraction() * 100.f, *Generator->FormatLatLong(0.0, 0.0));

	if (TerrainMaterial)
	{
		TerrainMID = UMaterialInstanceDynamic::Create(TerrainMaterial, this);
		TerrainMID->SetScalarParameterValue(TEXT("SnowLine"), World.SnowLineM * 100.f);
		TerrainMID->SetScalarParameterValue(TEXT("TreeLine"), World.TreeLineM * 100.f);
		const double Wind = Generator->GetWindAngle();
		TerrainMID->SetVectorParameterValue(TEXT("WindDir"), FLinearColor(float(FMath::Cos(Wind)), float(FMath::Sin(Wind)), 0.f));
	}
	if (UnderwaterMaterial && !UnderwaterMID)
	{
		UnderwaterMID = UMaterialInstanceDynamic::Create(UnderwaterMaterial, this);
		UnderwaterPostProcess->Settings.WeightedBlendables.Array.Reset();
		UnderwaterPostProcess->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.f, UnderwaterMID));
	}
}

void AProceduralOceanWorld::ResetWorld()
{
	DestroyGeneratedComponents();
	PendingChunks.Empty();
	PendingCaves.Empty();
	PendingFoliage.Empty();
	PendingNanite.Empty();
	ReadyChunks.Empty();
	Desired.Empty();
	Generator.Reset();
	TerrainMID = nullptr;
	++GenerationId;
	LastFoliageView = FVector(1e30);
	LastCaveView = FVector(1e30);
	LastWreckView = FVector(1e30);
	bInitialBuildDone = false;
}

void AProceduralOceanWorld::DestroyGeneratedComponents()
{
	auto Kill = [](UActorComponent* C)
	{
		if (IsValid(C))
		{
			C->DestroyComponent();
		}
	};
	for (UProceduralMeshComponent* C : LiveMeshes) Kill(C);
	for (UProceduralMeshComponent* C : MeshPool) Kill(C);
	for (UStaticMeshComponent* C : LiveNanite) Kill(C);
	for (UStaticMeshComponent* C : NanitePool) Kill(C);
	LiveNanite.Empty();
	NanitePool.Empty();
	for (UActorComponent* C : CaveComponents) Kill(C);
	if (NearTrunks.IsValid())
	{
		NearTrunks->Release();
		NearTrunks.Reset();
	}
	PlantLoader.Reset();
	for (UActorComponent* C : FoliageComponents) Kill(C);
	if (FarTrees.IsValid())
	{
		FarTrees->Release();
		FarTrees.Reset();
	}
	for (UActorComponent* C : FarTreeComponents) Kill(C);
	FarTreeComponents.Empty();
	if (RiverWater.IsValid())
	{
		RiverWater->Release();
		RiverWater.Reset();
	}
	for (UActorComponent* C : RiverWaterComponents) Kill(C);
	RiverWaterComponents.Empty();
	if (SeaPlants.IsValid())
	{
		SeaPlants->Release();
		SeaPlants.Reset();
	}
	for (UActorComponent* C : SeaPlantComponents) Kill(C);
	SeaPlantComponents.Empty();
	if (Settlements.IsValid())
	{
		Settlements->Release();
		Settlements.Reset();
	}
	for (UActorComponent* C : SettlementComponents) Kill(C);
	SettlementComponents.Empty();
	ClearTownsfolk();
	for (UActorComponent* C : WreckComponents) Kill(C);
	DestroySeaShips();
	DestroyMooredShips();
	LiveMeshes.Empty();
	MeshPool.Empty();
	CaveComponents.Empty();
	FoliageComponents.Empty();
	WreckComponents.Empty();
	Wrecks.Empty();
	Chunks.Empty();
	Caves.Empty();
	FoliageCells.Empty();
	StaleFoliageCells.Empty();
	FoliagePool.Empty();
}

bool AProceduralOceanWorld::GetViewLocation(FVector& Out) const
{
	UWorld* W = GetWorld();
	if (!W)
	{
		return false;
	}
	if (W->IsGameWorld())
	{
		if (APlayerController* PC = W->GetFirstPlayerController())
		{
			if (PC->PlayerCameraManager)
			{
				Out = PC->PlayerCameraManager->GetCameraLocation();
				return true;
			}
			if (APawn* P = PC->GetPawn())
			{
				Out = P->GetActorLocation();
				return true;
			}
		}
	}
#if WITH_EDITOR
	else if (GEditor)
	{
		for (FLevelEditorViewportClient* VC : GEditor->GetLevelViewportClients())
		{
			if (VC && VC->IsPerspective() && VC->GetWorld() == W)
			{
				Out = VC->GetViewLocation();
				return true;
			}
		}
	}
#endif
	if (W->ViewLocationsRenderedLastFrame.Num() > 0)
	{
		Out = W->ViewLocationsRenderedLastFrame[0];
		return true;
	}
	return false;
}

float AProceduralOceanWorld::GetTerrainHeight(FVector WorldLocation) const
{
	return Generator.IsValid() ? float(Generator->GetHeight(WorldLocation.X, WorldLocation.Y)) : 0.f;
}

FVector AProceduralOceanWorld::GetSpawnLocation(float& OutYaw) const
{
	OutYaw = 0.f;
	return Generator.IsValid() ? Generator->FindSpawnPoint(OutYaw) : FVector::ZeroVector;
}

void AProceduralOceanWorld::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	// (A steady frame time for the screenshot tour's log.)
	TourFrameMs = FMath::Lerp(TourFrameMs, double(DeltaSeconds) * 1000.0, 0.03);
	UWorld* W = GetWorld();
	if (W && bMainMenu)
	{
		// The main menu level: only the sea, the sky and the ships (OceanMainMenu.cpp).
		if (W->IsGameWorld())
		{
			TickMainMenu(DeltaSeconds);
		}
		return;
	}
	if (!W || (!W->IsGameWorld() && !bGenerateInEditor))
	{
		return;
	}
	FrameWorkStart = FPlatformTime::Seconds();
	EnsureGenerator();

	if (W->IsGameWorld() && !bPlayerSetUp)
	{
		SetupPlayer();
	}
	if (W->IsGameWorld())
	{
		ApplyPlayerMesh();
		if (bCharacterView)
		{
			PlaceCharacterCamera(false);
		}
	}
	UpdatePerfTest(DeltaSeconds);

	FVector View;
	if (!GetViewLocation(View))
	{
		return;
	}
	// How fast the camera is moving (a jump of more than 20 km is a teleport, not speed).
	{
		const double Moved = FVector::Dist(View, LastTickView);
		const double Speed = (Moved < 2000000.0 && DeltaSeconds > 0.f) ? Moved / DeltaSeconds : 0.0;
		ViewSpeed = FMath::Lerp(ViewSpeed, Speed, 0.35);
		LastTickView = View;
	}
	UpdateTerrain(View, !bInitialBuildDone);
	bInitialBuildDone = true;
	if (UseNaniteTerrain())
	{
		UpdateNaniteUpgrades(View);
	}
	UpdateCaves(View);
	UpdateWrecks(View);
	UpdateShips(View, DeltaSeconds);
	if (W->IsGameWorld())
	{
		UpdateFootKick(DeltaSeconds);
	}
	UpdatePlantRows(View);
	UpdateFoliage(View);
	UpdateNearTrunks(View);
	// The woods past where the trees are drawn: cheap stand-ins out to the render distance (ProcFarTrees.h).
	if (FarTrees.IsValid() && !FarTrees->Uses(Generator.Get()))
	{
		FarTrees->Release();
		FarTrees.Reset();
	}
	if (!FarTrees.IsValid() && Generator.IsValid())
	{
		double TreeReach = 0.0;
		for (const FProcFoliageType& T : Foliage)
		{
			if (HasRoots(T))
			{
				TreeReach = FMath::Max(TreeReach, double(T.ViewDistanceM) * 100.0 * FoliageDistanceScale());
			}
		}
		FarTrees = MakeShared<FOceanFarTrees>(*this, Generator, TreeReach,
			OceanFarTrees::TreeKinds(Foliage, [this](const FProcFoliageType& T) { return HasRoots(T); }), FarTreeComponents, MinTreeSpacingM, ForestFill);
	}
	if (FarTrees.IsValid())
	{
		FarTrees->Update(View, RenderDistanceCm());
	}
	// The rivers' and lakes' water (ProcRiverWater.h).
	if (RiverWater.IsValid() && !RiverWater->Uses(Generator.Get()))
	{
		RiverWater->Release();
		RiverWater.Reset();
	}
	if (!RiverWater.IsValid() && Generator.IsValid())
	{
		RiverWater = MakeShared<FProcRiverWater>(*this, Generator, RiverWaterComponents, WaterMaterial.Get());
	}
	if (RiverWater.IsValid())
	{
		// (Never more than the furthest a player may set: in the editor RenderDistanceCm is endless, and the water
		// squares wanted out to there ran the editor out of memory.)
		RiverWater->Update(View, FMath::Min(RenderDistanceCm(), double(MaxRenderDistanceM) * 100.0));
	}
	// The sea plants and corals (OceanSeaPlants.h).
	if (SeaPlants.IsValid() && !SeaPlants->Uses(Generator.Get()))
	{
		SeaPlants->Release();
		SeaPlants.Reset();
	}
	if (!SeaPlants.IsValid() && Generator.IsValid())
	{
		SeaPlants = MakeShared<FOceanSeaPlants>(*this, Generator, SeaPlantComponents);
	}
	if (SeaPlants.IsValid())
	{
		SeaPlants->Update(View, Weather.Get(), FoliageDistanceScale());
	}
	UpdateSettlements(View);
	if (W->IsGameWorld())
	{
		UpdateTownLife(DeltaSeconds);
	}
	static const bool bNoSky = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldNoSky"));
	static const bool bNoWeather = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldNoWeather"));
	static const bool bForcedWeather = []() { FString V; return FParse::Value(FCommandLine::Get(), TEXT("OceanWorldWeather="), V); }();
	if (W->IsGameWorld() && Weather && !bNoWeather)
	{
		// (The weather holds still for the screenshot tour, which sets it per shot, and the performance test.)
		if (bTourActive || bPerfTest || bGallery || bForcedWeather)
		{
			Weather->bRunning = false;
		}
		Weather->Update(View, DeltaSeconds, Generator, bNoSky ? nullptr : SkyCycle.Get());
		UpdateCoatWind(DeltaSeconds);
	}
	if (W->IsGameWorld() && SkyCycle && !bNoSky)
	{
		// (The screenshot tour and the performance test stand still in time; the tour sets the hour per shot.)
		if (bTourActive || bPerfTest || bGallery)
		{
			SkyCycle->bRunning = false;
		}
		SkyCycle->Update(View, DeltaSeconds);
	}
	UpdateOcean(View);
	if (W->IsGameWorld())
	{
		KeepSkyOverhead(View);
	}
	if (W->IsGameWorld() && SkyCycle)
	{
		// A new season (or a jump in time): trees age, cones fall, seedlings come up.
		const FOceanDate& Today = SkyCycle->GetDate();
		const int32 Key = Today.Year * 16 + int32(Today.Season);
		if (SeasonalFoliageKey != Key)
		{
			if (SeasonalFoliageKey >= 0)
			{
				RefreshSeasonalFoliage();
			}
			SeasonalFoliageKey = Key;
		}
		// The leaves passed into another band (all out, changing, bare): every tree is looked at again (UpdateFoliage).
		const FOceanNature& Nat = SkyCycle->GetNature();
		auto Band = [](float S) { return S <= 0.02f ? 0 : (S < 0.5f ? 1 : (S < 0.995f ? 2 : 3)); };
		const int32 NewBand = Band(Nat.LeafOut) * 4 + Band(FMath::Max3(Nat.LeafOut, Nat.Blossom, Nat.FruitOnTree));
		if (NewBand != LeafBand)
		{
			LeafBand = NewBand;
			LastFoliageView = FVector(1e30);
		}
	}
	if (W->IsGameWorld())
	{
		UpdateSwimWater();
		if (!TourCamera)
		{
			KeepPlayerAboveGround();
		}
		UpdateTour();
		UpdateMenuShots(); // (-OceanMenuShots only)
		KeepCameraOutOfCrowns(DeltaSeconds);
		HidePlayerFromInsideCamera();
		HandleGameKeys();
	}
}

bool AProceduralOceanWorld::IsEditorPreview() const
{
	const UWorld* W = GetWorld();
	return W && !W->IsGameWorld() && OceanWorldActor::CVarEditorLite.GetValueOnGameThread() != 0;
}

double AProceduralOceanWorld::RenderDistanceCm() const
{
	const UWorld* W = GetWorld();
	return (W && W->IsGameWorld()) ? double(RenderDistanceM) * 100.0 : 1e12;
}

double AProceduralOceanWorld::FoliageReachCm(const FProcFoliageType& Type) const
{
	return FMath::Min(double(Type.ViewDistanceM) * 100.0 * FoliageDistanceScale(), RenderDistanceCm());
}

void AProceduralOceanWorld::SetRenderDistance(float Meters, bool bSave)
{
	RenderDistanceM = FMath::Clamp(FMath::RoundToFloat(Meters / 100.f) * 100.f, MinRenderDistanceM, MaxRenderDistanceM);
	if (Weather)
	{
		Weather->RenderDistanceM = RenderDistanceM;
	}
	// Plants, caves and wrecks are re-checked against the new distance on the next frame.
	LastFoliageView = FVector(1e30);
	LastCaveView = FVector(1e30);
	LastWreckView = FVector(1e30);
	if (bSave)
	{
		if (UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
		{
			Save->RenderDistanceM = RenderDistanceM;
			Save->SaveInBackground(); // (the menu's slider sends one every frame it moves)
		}
	}
}

float AProceduralOceanWorld::FoliageDistanceScale() const
{
	return IsEditorPreview() ? EditorFoliageDistanceScale : 1.f;
}

int32 AProceduralOceanWorld::FoliageParent(int32 TypeIndex) const
{
	if (!Foliage.IsValidIndex(TypeIndex) || Foliage[TypeIndex].Child == EProcFoliageChild::None)
	{
		return INDEX_NONE;
	}
	const FString& Name = Foliage[TypeIndex].Parent;
	return Foliage.IndexOfByPredicate([&Name](const FProcFoliageType& T) { return T.Name == Name && T.Child == EProcFoliageChild::None; });
}

double AProceduralOceanWorld::FoliageCellCm(int32 TypeIndex) const
{
	// (What lies round a type of tree is placed in that tree type's own cells.)
	const int32 ParentIndex = FoliageParent(TypeIndex);
	if (ParentIndex != INDEX_NONE)
	{
		return FoliageCellCm(ParentIndex);
	}
	// Far-reaching plants (trees) in bigger cells: fewer, fuller components to create, cull and draw.
	const FProcFoliageType& T = Foliage[TypeIndex];
	const float CellsPerView = OceanWorldActor::CVarCellsPerView.GetValueOnGameThread();
	double M = T.CellSizeM;
	if (CellsPerView > 0.f)
	{
		M = FMath::Max(M, double(T.ViewDistanceM * FoliageDistanceScale() / CellsPerView));
	}
	return M * 100.0;
}

bool AProceduralOceanWorld::HasStreamingTime() const
{
	const float Override = OceanWorldActor::CVarStreamingBudget.GetValueOnGameThread();
	const float BudgetMs = Override >= 0.f ? Override : StreamingBudgetMs;
	return BudgetMs <= 0.f || (FPlatformTime::Seconds() - FrameWorkStart) * 1000.0 < BudgetMs;
}

// ----------------------------------------------------------------------------------------------------
// Performance test: -OceanWorldEditorPerf flies the editor camera (not playing), -OceanWorldGamePerf a game camera,
// along the same path: high over a forest, zoom right in to the forest floor, stay there, then glide along it.
// Every second it logs the frame times; at the end a summary per part, then it quits.
// ----------------------------------------------------------------------------------------------------

namespace OceanPerf
{
	constexpr double Settle = 20.0;    // seconds to wait for the editor and the world to settle first
	constexpr double HighEnd = 15.0;   // high above the forest
	constexpr double ZoomEnd = 27.0;   // zooming in
	constexpr double CloseEnd = 47.0;  // right down on the forest floor
	constexpr double GlideEnd = 67.0;  // gliding along just above it

	static const TCHAR* PhaseAt(double T)
	{
		return T < HighEnd ? TEXT("high") : (T < ZoomEnd ? TEXT("zooming") : (T < CloseEnd ? TEXT("close") : TEXT("gliding")));
	}
}

bool AProceduralOceanWorld::GetPerfCamera(double T, FVector& OutLoc, FRotator& OutRot) const
{
	using namespace OceanPerf;
	if (!Generator.IsValid())
	{
		return false;
	}
	const FProcWorldGenerator& Gen = *Generator;
	const FRotator Look(-35.f, PerfYaw, 0.f);
	const FVector LookDir = Look.Vector();
	const double FarCm = 250000.0, NearCm = 450.0;
	if (T < CloseEnd)
	{
		const double Zoom = FMath::Clamp((T - HighEnd) / (ZoomEnd - HighEnd), 0.0, 1.0);
		const double Dist = FarCm * FMath::Pow(NearCm / FarCm, Zoom);
		OutLoc = PerfSpot - LookDir * Dist;
		OutRot = Look;
	}
	else
	{
		const FVector Fwd = FRotator(0.f, PerfYaw, 0.f).Vector();
		OutLoc = PerfSpot - LookDir * NearCm + Fwd * 1200.0 * (T - CloseEnd);
		OutRot = FRotator(-10.f, PerfYaw, 0.f);
	}
	OutLoc.Z = FMath::Max(OutLoc.Z, Gen.GetHeight(OutLoc.X, OutLoc.Y) + 250.0);
	return true;
}

#if WITH_EDITOR
// -OceanWorldPIETest (editor): starts Play In Editor, presses keys the way a player would and checks what happens:
// Esc opens the Games menu (instead of stopping the game), Esc again the Main menu, Esc back to Games, M closes the
// menu, F12 shows the debug screen, F9 saves a waypoint. Then it stops playing and quits the editor.
namespace OceanPIETest
{
	static int32 Step = 0;
	static double StepStart = 0.0;
	static int32 Failures = 0;

	static AProceduralOceanWorld* PlayOcean()
	{
		return GEditor && GEditor->PlayWorld ? OceanWorldActor::FindOceanWorld(GEditor->PlayWorld) : nullptr;
	}

	static void Press(const FKey& Key)
	{
		FSlateApplication& App = FSlateApplication::Get();
		FKeyEvent Down(Key, FModifierKeysState(), 0, false, 0, 0);
		App.ProcessKeyDownEvent(Down);
		FKeyEvent Up(Key, FModifierKeysState(), 0, false, 0, 0);
		App.ProcessKeyUpEvent(Up);
		UE_LOG(LogOceanWorldActor, Display, TEXT("PIE TEST pressed %s"), *Key.ToString());
	}

	static void Check(bool bOk, const FString& What)
	{
		Failures += bOk ? 0 : 1;
		UE_LOG(LogOceanWorldActor, Display, TEXT("PIE TEST %s: %s"), bOk ? TEXT("PASS") : TEXT("FAIL"), *What);
	}

	static FString MenuState(const AProceduralOceanWorld* O)
	{
		const UOceanWorldMenu* M = O ? O->GetMenu() : nullptr;
		if (!M || !M->IsOpen())
		{
			return TEXT("closed");
		}
		switch (M->GetPage())
		{
		case EOceanMenuPage::Games: return TEXT("Games");
		case EOceanMenuPage::Main: return TEXT("Main");
		default: return TEXT("OtherGames");
		}
	}

	static bool Tick(float)
	{
		const double Now = FPlatformTime::Seconds();
		const double Wait = Step == 1 ? 25.0 : 2.0; // the first wait lets the world stream in around the player
		if (Now - StepStart < Wait)
		{
			return true;
		}
		StepStart = Now;
		AProceduralOceanWorld* O = PlayOcean();
		switch (Step++)
		{
		case 0:
		{
			// In the level viewport like the editor's Play button, or in its own window with -OceanWorldPIEWindow.
			FRequestPlaySessionParams Params;
			const bool bWindow = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldPIEWindow"));
			if (!bWindow)
			{
				FLevelEditorModule& LevelEditor = FModuleManager::GetModuleChecked<FLevelEditorModule>(TEXT("LevelEditor"));
				Params.DestinationSlateViewport = LevelEditor.GetFirstActiveViewport();
			}
			GEditor->RequestPlaySession(Params);
			UE_LOG(LogOceanWorldActor, Display, TEXT("PIE TEST starting Play In Editor (%s)"), bWindow ? TEXT("new window") : TEXT("level viewport"));
			break;
		}
		case 1:
			Check(O != nullptr, TEXT("playing in the editor with the ocean world"));
			// Like clicking into the game.
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
			Press(EKeys::Escape);
			break;
		case 2:
			Check(GEditor->PlayWorld != nullptr, TEXT("Esc did not stop playing"));
			Check(MenuState(O) == TEXT("Games"), FString::Printf(TEXT("Esc opened the Games menu (menu is %s)"), *MenuState(O)));
			Press(EKeys::Escape);
			break;
		case 3:
			Check(MenuState(O) == TEXT("Main"), FString::Printf(TEXT("Esc on Games opened the Main menu (menu is %s)"), *MenuState(O)));
			Press(EKeys::Escape);
			break;
		case 4:
			Check(MenuState(O) == TEXT("Games"), FString::Printf(TEXT("Esc on Main went back to Games (menu is %s)"), *MenuState(O)));
			Press(EKeys::Gamepad_Special_Right);
			break;
		case 5:
			Check(MenuState(O) == TEXT("closed"), FString::Printf(TEXT("The gamepad's menu button closed the menu (menu is %s)"), *MenuState(O)));
			Press(EKeys::F12);
			break;
		case 6:
			Check(O && O->IsDebugOverlayShown(), TEXT("F12 showed the debug screen"));
			Press(EKeys::F9);
			break;
		case 7:
			Check(O && O->GetWaypoints().Num() > 0, FString::Printf(TEXT("F9 saved a waypoint (%d saved)"), O ? O->GetWaypoints().Num() : 0));
			Press(EKeys::F12);
			break;
		case 8:
			Check(O && !O->IsDebugOverlayShown(), TEXT("F12 again hid the debug screen"));
			GEditor->RequestEndPlayMap();
			break;
		default:
			UE_LOG(LogOceanWorldActor, Display, TEXT("PIE TEST finished: %d failure(s)"), Failures);
			FPlatformMisc::RequestExit(false, TEXT("OceanWorldPIETest"));
			return false;
		}
		return true;
	}
}
#endif

void AProceduralOceanWorld::UpdatePerfTest(float DeltaSeconds)
{
	using namespace OceanPerf;
	UWorld* W = GetWorld();
#if WITH_EDITOR
	static bool bPIETestStarted = false;
	if (!bPIETestStarted && !W->IsGameWorld() && GEditor && FParse::Param(FCommandLine::Get(), TEXT("OceanWorldPIETest")))
	{
		bPIETestStarted = true;
		OceanPIETest::StepStart = FPlatformTime::Seconds() + 15.0; // let the editor settle first
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&OceanPIETest::Tick), 0.1f);
	}
#endif
	if (!bPerfChecked)
	{
		bPerfChecked = true;
		bPerfTest = W->IsGameWorld() ? FParse::Param(FCommandLine::Get(), TEXT("OceanWorldGamePerf")) : FParse::Param(FCommandLine::Get(), TEXT("OceanWorldEditorPerf"));
		if (!bPerfTest || !Generator.IsValid())
		{
			bPerfTest = false;
			return;
		}
		// The test spot: the nearest stretch of deep forest to the spawn beach (the most plants anywhere).
		float Yaw = 0.f;
		const FVector Spawn = Generator->FindSpawnPoint(Yaw);
		// (Nearest first: the same spot a scan of the whole square finds, without working out the rivers of land tens of
		// km away first, which stalled the game for half a minute.)
		TArray<FIntPoint> Near;
		Near.Reserve(321 * 321);
		for (int32 j = -160; j <= 160; ++j)
		{
			for (int32 i = -160; i <= 160; ++i)
			{
				Near.Add(FIntPoint(i, j));
			}
		}
		Near.StableSort([](const FIntPoint& A, const FIntPoint& B) { return A.X * A.X + A.Y * A.Y < B.X * B.X + B.Y * B.Y; });
		for (const FIntPoint& P : Near)
		{
			const double X = Spawn.X + P.X * 25000.0, Y = Spawn.Y + P.Y * 25000.0;
			const FProcWorldSample S = Generator->Sample(X, Y);
			if (S.Weight(EProcBiome::Forest) > 0.9f && S.HeightCm > 1000.0 && Generator->GetNormal(X, Y, 300.0).Z > 0.96)
			{
				PerfSpot = FVector(X, Y, S.HeightCm);
				break;
			}
		}
		PerfYaw = Yaw + 30.f;
		// -OceanWorldPerfMeadow: the same flight over the meadow at the start instead (the lawn, weeds, sticks and stones).
		const bool bMeadow = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldPerfMeadow"));
		if (bMeadow)
		{
			PerfSpot = Spawn;
			PerfYaw = Yaw + FProcWorldGenerator::SpawnViewYawOffset;
		}
		PerfStart = FPlatformTime::Seconds();
		UE_LOG(LogOceanWorldActor, Display, TEXT("Perf test (%s) at the %s spot %s, cores %d, GPU %s"), W->IsGameWorld() ? TEXT("game") : TEXT("editor"),
			bMeadow ? TEXT("meadow") : TEXT("forest"), *PerfSpot.ToString(), FPlatformMisc::NumberOfCoresIncludingHyperthreads(), *GRHIAdapterName);
	}
	if (!bPerfTest)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const double T = Now - PerfStart - Settle;
	FVector Loc;
	FRotator Rot;
	GetPerfCamera(FMath::Max(T, 0.0), Loc, Rot);

	// Put the camera there.
	if (W->IsGameWorld())
	{
		APlayerController* PC = W->GetFirstPlayerController();
		if (PC && !TourCamera)
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			TourCamera = W->SpawnActor<ACameraActor>(Params);
			TourCamera->GetCameraComponent()->SetFieldOfView(90.f);
			TourCamera->GetCameraComponent()->bConstrainAspectRatio = false;
			if (ACharacter* Char = Cast<ACharacter>(PC->GetPawn()))
			{
				Char->GetCharacterMovement()->DisableMovement();
				Char->GetCharacterMovement()->GravityScale = 0.f;
			}
			PC->SetViewTarget(TourCamera);
		}
		if (TourCamera)
		{
			TourCamera->SetActorLocationAndRotation(Loc, Rot);
		}
	}
#if WITH_EDITOR
	else if (GEditor)
	{
		for (FLevelEditorViewportClient* VC : GEditor->GetLevelViewportClients())
		{
			if (VC && VC->IsPerspective() && VC->GetWorld() == W)
			{
				VC->SetRealtime(true);
				VC->SetViewLocation(Loc);
				VC->SetViewRotation(Rot);
				VC->Invalidate();
				break;
			}
		}
	}
#endif
	if (T < 0.0)
	{
		return;
	}

	// Frame times, reported once a second and summed up per part of the path.
	auto Summarise = [this]()
	{
		PerfFrames.Sort();
		const int32 N = PerfFrames.Num();
		double Sum = 0.0;
		for (float F : PerfFrames)
		{
			Sum += F;
		}
		if (N > 0 && Sum > 0.0)
		{
			UE_LOG(LogOceanWorldActor, Display, TEXT("PERF SUMMARY %-8s frames %4d  avg %6.2f ms (%5.1f fps)  median %6.2f ms  1%% worst %6.2f ms  max %6.2f ms"),
				*PerfPhase, N, Sum / N, 1000.0 * N / Sum, PerfFrames[N / 2], PerfFrames[FMath::Min(N - 1, N * 99 / 100)], PerfFrames.Last());
		}
		PerfFrames.Reset();
	};
	const FString Phase = T >= GlideEnd ? FString(TEXT("end")) : FString(PhaseAt(T));
	if (Phase != PerfPhase && !PerfPhase.IsEmpty())
	{
		Summarise();
	}
	PerfPhase = Phase;
	const float FrameMs = float(FApp::GetDeltaTime() * 1000.0);
	PerfFrames.Add(FrameMs);
	if (Now - PerfLastReport >= 1.0)
	{
		PerfLastReport = Now;
		const FOceanWorldStats St = GetWorldStats();
		UE_LOG(LogOceanWorldActor, Display, TEXT("PERF t=%5.1f %-8s frame %6.2f ms  game %5.2f  draw %5.2f  gpu %5.2f  height %6.0f m  chunks %4d (nanite %4d)  plants %7d in %5d groups  building %3d"),
			T, *Phase, FrameMs, FPlatformTime::ToMilliseconds(GGameThreadTime), FPlatformTime::ToMilliseconds(GRenderThreadTime),
			FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)), (Loc.Z - Generator->GetHeight(Loc.X, Loc.Y)) * 0.01,
			St.TerrainChunks, St.NaniteChunks, St.Plants, St.PlantGroups, St.Building);
	}
	if (T >= GlideEnd)
	{
		UE_LOG(LogOceanWorldActor, Display, TEXT("Perf test finished"));
		bPerfTest = false;
		if (W->IsGameWorld())
		{
			if (APlayerController* PC = W->GetFirstPlayerController())
			{
				PC->ConsoleCommand(TEXT("quit"));
			}
		}
		else
		{
			FPlatformMisc::RequestExit(false, TEXT("OceanWorldEditorPerf"));
		}
	}
}

// ----------------------------------------------------------------------------------------------------
// Screenshot tour (-OceanWorldTour)
// ----------------------------------------------------------------------------------------------------

bool AProceduralOceanWorld::IsStreamingSettled() const
{
	return PendingChunks.Num() == 0 && ReadyChunks.Num() == 0 && PendingFoliage.Num() == 0 && PendingCaves.Num() == 0 &&
		(!FarTrees.IsValid() || FarTrees->IsSettled()) && (!Settlements.IsValid() || Settlements->IsSettled()) &&
		(!SeaPlants.IsValid() || SeaPlants->IsSettled()) &&
		LastFoliageView.X < 1e29 && LastCaveView.X < 1e29;
}

void AProceduralOceanWorld::BuildTourStops()
{
	const FProcWorldGenerator& Gen = *Generator;
	float Yaw = 0.f;
	const FVector Spawn = Gen.FindSpawnPoint(Yaw);
	const FVector Fwd = FRotator(0.f, Yaw, 0.f).Vector();
	auto LookAt = [](const FVector& From, const FVector& To) { return (To - From).Rotation(); };
	auto Ground = [&Gen](double X, double Y) { return Gen.GetHeight(X, Y); };
	auto Slope = [&Gen](double X, double Y) { return Gen.GetNormal(X, Y, 300.0).Z; };
	const double Half = Gen.GetHalfSizeCm();

	// Nearest point to From (within RadiusM) that passes a test, on a StepM grid.
	auto FindNear = [&](const FVector& From, double RadiusM, double StepM, TFunctionRef<bool(double, double, double)> Test, FVector& Out)
	{
		const int32 N = int32(RadiusM / StepM);
		double Best = 1e30;
		for (int32 j = -N; j <= N; ++j)
		{
			for (int32 i = -N; i <= N; ++i)
			{
				const double X = From.X + i * StepM * 100.0;
				const double Y = From.Y + j * StepM * 100.0;
				const double D = double(i) * i + double(j) * j;
				if (D >= Best || FMath::Abs(X) > Half || FMath::Abs(Y) > Half)
				{
					continue;
				}
				const double H = Ground(X, Y);
				if (Test(X, Y, H))
				{
					Best = D;
					Out = FVector(X, Y, H);
				}
			}
		}
		return Best < 1e29;
	};
	// Nearest flat spot deep inside a biome, anywhere in the world.
	auto FindBiome = [&](EProcBiome Biome, float MinWeight, FVector& Out)
	{
		return FindNear(Spawn, 70000.0, 250.0, [&](double X, double Y, double H)
		{
			const FProcWorldSample S = Gen.Sample(X, Y);
			return S.Weight(Biome) >= MinWeight && H > 300.0 && Slope(X, Y) > 0.95;
		}, Out);
	};
	// A camera standing EyeCm above the ground at P, looking along Dir (and a little down).
	auto Standing = [&](const FVector& P, float Dir, double EyeCm, float Pitch)
	{
		return TPair<FVector, FRotator>(FVector(P.X, P.Y, Ground(P.X, P.Y) + EyeCm), FRotator(Pitch, Dir, 0.f));
	};

	TourStops.Reset();
	auto Add = [this](const TCHAR* Name, const FVector& Loc, const FRotator& Rot) { TourStops.Add({ Name, Loc, Rot }); };
	auto AddStanding = [&](const TCHAR* Name, const TPair<FVector, FRotator>& V) { Add(Name, V.Key, V.Value); };

	{
		// The island in the middle of the world, where the player starts, from the air off its coast.
		FVector Cam = Spawn - Fwd * 380000.0;
		Cam.Z = FMath::Max(Ground(Cam.X, Cam.Y), 0.0) + 45000.0;
		Add(TEXT("01_StartIsland"), Cam, LookAt(Cam, Spawn));
	}
	{
		// The lawn, weeds, sticks and stones at the start, seen from knee height, then from eye height.
		const float ViewYaw = Yaw + FProcWorldGenerator::SpawnViewYawOffset;
		AddStanding(TEXT("01b_GrassCloseUp"), Standing(Spawn, ViewYaw, 55.0, -18.f));
		AddStanding(TEXT("01c_Meadow"), Standing(Spawn + FRotator(0.f, ViewYaw + 120.f, 0.f).Vector() * 1500.0, ViewYaw + 120.f, 170.0, -6.f));
	}
	// A tree (the nearest one to Near of those kinds, on ground that steep): a transform like its instance's, and how tall it is.
	auto FindTree = [&](const FVector& Near, float MinSlope, std::initializer_list<const TCHAR*> Kinds, FTransform& Out, double& OutTall)
	{
		double Best = 1e30;
		for (int32 TypeIndex = 0; TypeIndex < Foliage.Num(); ++TypeIndex)
		{
			FProcFoliageType Rules = Foliage[TypeIndex];
			auto IsWanted = [&Kinds](const UStaticMesh* M)
			{
				for (const TCHAR* Kind : Kinds)
				{
					if (M && M->GetName().Contains(Kind))
					{
						return true;
					}
				}
				return false;
			};
			if (!HasRoots(Rules) || !Rules.Meshes.ContainsByPredicate(IsWanted))
			{
				continue;
			}
			const double Cs = FoliageCellCm(TypeIndex);
			Rules.CellSizeM = float(Cs / 100.0);
			const FIntPoint At(FMath::FloorToInt32(Near.X / Cs), FMath::FloorToInt32(Near.Y / Cs));
			for (int32 c = 0; c < 25; ++c)
			{
				FProcFoliageCell Cell;
				Cell.bWantSlopes = true;
				BuildFoliageCell(Gen, Rules, TypeIndex, Rules.Meshes.Num(), At + FIntPoint(c % 5 - 2, c / 5 - 2), FoliageDensityScale, Cell);
				for (int32 v = 0; v < Cell.Instances.Num(); ++v)
				{
					if (!IsWanted(Rules.Meshes[v]))
					{
						continue;
					}
					for (int32 i = 0; i < Cell.Instances[v].Num(); ++i)
					{
						const FVector L = Cell.Instances[v][i].GetLocation();
						const double D = FVector::DistSquared2D(L, Near);
						if (D < Best && L.Z > 200.0 && Cell.Slopes[v][i].Size() >= MinSlope)
						{
							Best = D;
							Out = Cell.Instances[v][i];
							OutTall = Rules.Meshes[v]->GetBoundingBox().Max.Z * Out.GetScale3D().Z;
						}
					}
				}
			}
		}
		return Best < 1e29;
	};
	// Looks at its foot from DistCm off and EyeCm up, from the side the sun is on.
	auto AddTreeFoot = [&](const TCHAR* Name, const FVector& Near, float MinSlope, double DistCm, double EyeCm, float Turn)
	{
		FTransform Tree;
		double Tall = 0.0;
		if (!FindTree(Near, MinSlope, { TEXT("Oak"), TEXT("Maple"), TEXT("Beech") }, Tree, Tall))
		{
			return;
		}
		float LightYaw = 0.f;
		for (TActorIterator<ADirectionalLight> It(GetWorld()); It; ++It)
		{
			LightYaw = It->GetActorRotation().Yaw;
			break;
		}
		const FVector Foot = Tree.GetLocation() + FVector(0, 0, 70.0 * Tree.GetScale3D().Z);
		FVector Cam = Foot - FRotator(0.f, LightYaw + Turn, 0.f).Vector() * DistCm;
		Cam.Z = FMath::Max(Ground(Cam.X, Cam.Y), Ground(Foot.X, Foot.Y) - 150.0) + EyeCm;
		Add(Name, Cam, LookAt(Cam, Foot));
	};
	// A whole tree from the side the sun is on: from Back tree-heights off and UpBy tree-heights up, looking at the point LookAtUp up it.
	auto AddWholeTree = [&](const TCHAR* Name, const FVector& Near, std::initializer_list<const TCHAR*> Kinds, double Back, double UpBy, double LookAtUp, float Turn)
	{
		FTransform Tree;
		double Tall = 0.0;
		if (!FindTree(Near, 0.f, Kinds, Tree, Tall))
		{
			return;
		}
		float LightYaw = 0.f;
		for (TActorIterator<ADirectionalLight> It(GetWorld()); It; ++It)
		{
			LightYaw = It->GetActorRotation().Yaw;
			break;
		}
		const FVector Foot = Tree.GetLocation();
		FVector Cam = Foot - FRotator(0.f, LightYaw + Turn, 0.f).Vector() * (Tall * Back);
		Cam.Z = FMath::Max(Ground(Cam.X, Cam.Y) + 170.0, Foot.Z + Tall * UpBy);
		Add(Name, Cam, LookAt(Cam, Foot + FVector(0, 0, Tall * LookAtUp)));
	};
	AddWholeTree(TEXT("02a_OakFromAbove"), Spawn, { TEXT("Oak") }, 0.35, 1.25, 0.55, 20.f);
	AddWholeTree(TEXT("02b_OakSide"), Spawn, { TEXT("Oak") }, 1.35, 0.1, 0.45, 25.f);
	AddWholeTree(TEXT("02c_MapleSide"), Spawn, { TEXT("Maple") }, 1.35, 0.1, 0.45, -25.f);
	AddWholeTree(TEXT("02d_BirchSide"), Spawn, { TEXT("Birch") }, 1.35, 0.1, 0.45, 25.f);
	AddWholeTree(TEXT("02e_BeechSide"), Spawn, { TEXT("Beech") }, 1.35, 0.1, 0.45, -25.f);
	AddWholeTree(TEXT("02f_EvergreenSide"), Spawn, { TEXT("Spruce"), TEXT("Fir"), TEXT("Pine") }, 1.35, 0.1, 0.45, 25.f);
	AddWholeTree(TEXT("02g_DeadSide"), Spawn, { TEXT("DeadTree") }, 1.35, 0.1, 0.45, 25.f);
	AddWholeTree(TEXT("02h_CedarSide"), Spawn, { TEXT("Cedar") }, 1.35, 0.1, 0.45, 25.f);
	{
		// The player standing under an oak, the camera where it puts itself (see UpdateTour).
		FTransform Tree;
		double Tall = 0.0;
		if (FindTree(Spawn, 0.f, { TEXT("Oak") }, Tree, Tall))
		{
			const FVector At = Tree.GetLocation() + FVector(130.0, 0.0, 0.0);
			Add(TEXT("02i_PlayerUnderOak"), FVector(At.X, At.Y, Ground(At.X, At.Y) + 100.0), FRotator(-42.f, 60.f, 0.f));
			Add(TEXT("02j_PlayerUnderOakLevel"), FVector(At.X, At.Y, Ground(At.X, At.Y) + 100.0), FRotator(-12.f, -120.f, 0.f));
		}
	}
	{
		// Straight down at the lawn from eye height, then the foot of the nearest tree, from above and from the side.
		const float ViewYaw = Yaw + FProcWorldGenerator::SpawnViewYawOffset;
		AddStanding(TEXT("01d_LawnDown"), Standing(Spawn + FRotator(0.f, ViewYaw + 120.f, 0.f).Vector() * 1500.0, ViewYaw + 120.f, 190.0, -62.f));
		AddTreeFoot(TEXT("01e_MeadowTree"), Spawn, 0.f, 330.0, 260.0, 35.f);
		AddTreeFoot(TEXT("01f_MeadowTreeSide"), Spawn, 0.f, 380.0, 75.0, -30.f);
	}
	{
		// High over the sea off the beach, clear of any land between the camera and the island.
		FVector Cam = Spawn - Fwd * 250000.0;
		double Top = 0.0;
		for (double T = -0.3; T <= 1.0; T += 0.02)
		{
			const FVector P = FMath::Lerp(Cam, Spawn + Fwd * 150000.0, T);
			Top = FMath::Max(Top, Ground(P.X, P.Y));
		}
		Cam.Z = FMath::Max(90000.0, Top + 40000.0);
		Add(TEXT("02_IslandAerial"), Cam, LookAt(Cam, Spawn + Fwd * 150000.0));
	}

	// The highest point of the nearest mountain range, seen from its side.
	FVector Peak(0, 0, -1e9);
	for (int32 j = -80; j <= 80; ++j)
	{
		for (int32 i = -80; i <= 80; ++i)
		{
			const double X = Spawn.X + i * 25000.0, Y = Spawn.Y + j * 25000.0;
			if (FMath::Abs(X) > Half || FMath::Abs(Y) > Half || Gen.GetRangeWeight(X, Y) < 0.5f)
			{
				continue;
			}
			const double H = Ground(X, Y) - FVector::Dist2D(FVector(X, Y, 0), Spawn) * 0.02;
			if (H > Peak.Z)
			{
				Peak = FVector(X, Y, H);
			}
		}
	}
	if (Peak.Z > 0.0)
	{
		Peak.Z = Ground(Peak.X, Peak.Y);
		const FVector Away = (Spawn - Peak).GetSafeNormal2D();
		FVector Cam = Peak + Away * 600000.0;
		Cam.Z = FMath::Max(Ground(Cam.X, Cam.Y) + 30000.0, Peak.Z * 0.7);
		Add(TEXT("03_MountainRange"), Cam, LookAt(Cam, Peak));
		FVector Snow;
		if (FindNear(Peak, 4000.0, 50.0, [&](double X, double Y, double H) { return H > Peak.Z - 50000.0 && H < Peak.Z - 30000.0 && Slope(X, Y) > 0.85; }, Snow))
		{
			const FVector C = Snow + FVector(0, 0, 300.0);
			FRotator R = LookAt(C, Peak);
			R.Pitch = FMath::Clamp(R.Pitch, -5.f, 25.f);
			Add(TEXT("04_SnowySlopes"), C, R);
		}
		// The summit from part way up the next slope, about 1.5 km off: the shape of the peak and its ribs.
		{
			FVector SummitCam = Peak + Away * 150000.0;
			SummitCam.Z = FMath::Max(Ground(SummitCam.X, SummitCam.Y) + 8000.0, Peak.Z - 45000.0);
			Add(TEXT("04b_Summit"), SummitCam, LookAt(SummitCam, Peak));
		}
	}
	if (Gen.GetLonePeaks().Num() > 0)
	{
		const FProcPeak* Best = nullptr;
		for (const FProcPeak& P : Gen.GetLonePeaks())
		{
			if (!Best || FVector2D::Distance(P.Center * 100.0, FVector2D(Spawn)) < FVector2D::Distance(Best->Center * 100.0, FVector2D(Spawn)))
			{
				Best = &P;
			}
		}
		const FVector Top(Best->Center.X * 100.0, Best->Center.Y * 100.0, Ground(Best->Center.X * 100.0, Best->Center.Y * 100.0));
		const FVector Dir = (Spawn - Top).GetSafeNormal2D();
		FVector Cam = Top + Dir * (Best->Radius * 100.0 * 2.6);
		Cam.Z = FMath::Max(Ground(Cam.X, Cam.Y), 0.0) + 25000.0; // above the sea if the spot is off the coast
		Add(TEXT("05_LonePeak"), Cam, LookAt(Cam, Top - FVector(0, 0, Top.Z * 0.3)));
	}
	FVector P;
	if (FindBiome(EProcBiome::Forest, 0.9f, P))
	{
		AddStanding(TEXT("06_Forest"), Standing(P, Yaw + 30.f, 170.0, -8.f));
		AddStanding(TEXT("06b_ForestCanopy"), Standing(P, Yaw + 30.f, 170.0, 30.f));
		AddTreeFoot(TEXT("06c_TreeFoot"), P, 0.f, 360.0, 120.0, -60.f);
		AddTreeFoot(TEXT("06d_TreeOnSlope"), P, 0.35f, 420.0, 150.0, 60.f);
		AddWholeTree(TEXT("06e_SpruceInForest"), P, { TEXT("Spruce") }, 1.2, 0.1, 0.42, 30.f);
		AddWholeTree(TEXT("06f_FirInForest"), P, { TEXT("Fir_") }, 1.2, 0.1, 0.42, 30.f);
		AddWholeTree(TEXT("06g_PineInForest"), P, { TEXT("Pine") }, 1.2, 0.1, 0.45, 30.f);
		AddWholeTree(TEXT("06h_ForestFromAbove"), P, { TEXT("Oak"), TEXT("Maple") }, 2.2, 2.6, 0.4, 30.f);
	}
	if (FindBiome(EProcBiome::Grassland, 0.9f, P))
	{
		AddStanding(TEXT("07_Grassland"), Standing(P, Yaw - 20.f, 170.0, -4.f));
	}
	// Rolling hill country: a hilltop in the hills biome, looking out over the next hills.
	if (FindNear(Spawn, 70000.0, 250.0, [&](double X, double Y, double H)
		{
			const FProcWorldSample S = Gen.Sample(X, Y);
			return S.Weight(EProcBiome::Hills) + S.Weight(EProcBiome::Forest) * S.HillCountry > 0.85f && S.HillCountry > 0.8f && H > 6000.0 && H < 20000.0 && Slope(X, Y) > 0.97;
		}, P))
	{
		AddStanding(TEXT("08_Hills"), Standing(P, Yaw + 60.f, 600.0, -4.f));
	}
	FVector DesertP;
	if (FindBiome(EProcBiome::Desert, 0.95f, DesertP))
	{
		AddStanding(TEXT("09_Desert"), Standing(DesertP, float(FMath::RadiansToDegrees(Gen.GetWindAngle())) + 90.f, 170.0, -4.f));
		FVector Pit;
		if (Gen.FindQuicksandPit(DesertP, 4000000.0, Pit))
		{
			const FVector C = Pit + FVector(-900.0, -900.0, 450.0);
			Add(TEXT("10_Quicksand"), C, LookAt(C, Pit));
		}
	}
	if (Gen.GetDesertIslands().Num() > 0)
	{
		const FProcDesertIsland* Best = nullptr;
		for (const FProcDesertIsland& I : Gen.GetDesertIslands())
		{
			if (!Best || FVector2D::Distance(I.Center * 100.0, FVector2D(Spawn)) < FVector2D::Distance(Best->Center * 100.0, FVector2D(Spawn)))
			{
				Best = &I;
			}
		}
		const FVector Center(Best->Center.X * 100.0, Best->Center.Y * 100.0, 0.0);
		const FVector Cam = Center + FVector(-Best->Radius * 100.0 * 2.2, -Best->Radius * 100.0 * 1.2, Best->Radius * 100.0 * 0.6 + 1500.0);
		Add(TEXT("11_DesertIsland"), Cam, LookAt(Cam, Center + FVector(0, 0, 200.0)));
	}
	{
		// The nearest sandy beach to the start, looking out to sea (straight away from the island's middle).
		FVector Beach;
		if (FindNear(Spawn, 8000.0, 60.0, [&](double X, double Y, double H)
			{
				return H > 40.0 && H < 180.0 && Gen.Sample(X, Y).Weight(EProcBiome::Beach) > 0.7f && Slope(X, Y) > 0.97;
			}, Beach))
		{
			const FVector Out = (Beach - Spawn).GetSafeNormal2D();
			Add(TEXT("12_BeachLookingOut"), Beach + FVector(0, 0, 170.0), FRotator(-6.f, float(FMath::RadiansToDegrees(FMath::Atan2(Out.Y, Out.X))), 0.f));
		}
	}
	FVector Reef;
	if (FindNear(Spawn, 6000.0, 20.0, [&](double X, double Y, double H) { return H > -1200.0 && H < -600.0 && Slope(X, Y) > 0.93; }, Reef))
	{
		const FVector C = Reef + FVector(0, 0, 300.0);
		Add(TEXT("13_Reef"), C, FRotator(-18.f, Yaw + 90.f, 0.f));
		Add(TEXT("14_LookingUpAtSurface"), C, FRotator(40.f, Yaw + 90.f, 0.f));
	}
	TArray<FProcWreckSite> WreckSites;
	{
		const double R = 3000000.0;
		Gen.GetWreckSites(FVector2D(Spawn.X - R, Spawn.Y - R), FVector2D(Spawn.X + R, Spawn.Y + R), WreckSites);
		WreckSites.Sort([&](const FProcWreckSite& A, const FProcWreckSite& B) { return FVector::DistSquared2D(A.Location, Spawn) < FVector::DistSquared2D(B.Location, Spawn); });
		for (const FProcWreckSite& W : WreckSites)
		{
			if (W.Location.Z > -3500.0)
			{
				const FVector Side = FRotator(0.f, W.Rotation.Yaw + 60.f, 0.f).Vector();
				FVector C = W.Location + Side * 2600.0 * W.Scale;
				C.Z = FMath::Min(FMath::Max(Ground(C.X, C.Y) + 500.0, W.Location.Z + 700.0), -300.0);
				Add(TEXT("15_Shipwreck"), C, LookAt(C, W.Location + FVector(0, 0, 300.0)));
				break;
			}
		}
	}
	TArray<FProcCaveSite> Sites;
	const double R = 2000000.0;
	Gen.GetCaveSites(FVector2D(Spawn.X - R, Spawn.Y - R), FVector2D(Spawn.X + R, Spawn.Y + R), Sites);
	Sites.Sort([&](const FProcCaveSite& A, const FProcCaveSite& B) { return FVector::DistSquared2D(A.Location, Spawn) < FVector::DistSquared2D(B.Location, Spawn); });
	for (const FProcCaveSite& Site : Sites)
	{
		if (Site.Location.Z > -6000.0 && Site.Location.Z < -1200.0)
		{
			const FVector Side = FRotator(0.f, Yaw + 40.f, 0.f).Vector();
			FVector C = Site.Location + Side * 5500.0 * Site.Size;
			C.Z = FMath::Min(FMath::Max(Ground(C.X, C.Y) + 600.0, Site.Location.Z + 900.0), -400.0);
			Add(TEXT("16_UnderwaterCave"), C, LookAt(C, Site.Location + FVector(0, 0, 600.0)));
			break;
		}
	}
	if (FindNear(Spawn, 12000.0, 60.0, [&](double X, double Y, double H) { return H > -25000.0 && H < -12000.0; }, P))
	{
		const FVector C = P + FVector(0, 0, 500.0);
		Add(TEXT("17_DeepSea"), C, FRotator(-10.f, Yaw, 0.f));
	}
	// Weather: some of the places above again in other weather (-OceanWorldWeatherTest shoots only these).
	auto AddWeather = [this](const TCHAR* Name, const TCHAR* From, EOceanWeather Kind)
	{
		for (int32 i = 0; i < TourStops.Num(); ++i)
		{
			if (TourStops[i].Name == From)
			{
				FTourStop Copy = TourStops[i];
				Copy.Name = Name;
				Copy.Weather = int32(Kind);
				Copy.Hour = 11.f;
				TourStops.Add(Copy);
				return;
			}
		}
	};
	// The land (-OceanWorldTourOnly=R): a river's mouth, a stream, a lake, a valley, the hills (ProcTerrainTour.h).
	for (const ProcTerrainTour::FStop& S : ProcTerrainTour::Stops(Gen, FVector(Spawn)))
	{
		Add(*S.Name, S.Location, S.Rotation);
		TourStops.Last().Weather = int32(EOceanWeather::Fair);
		TourStops.Last().Hour = 11.f;
	}
	// The mountain seen from the start (the grandest sight round it, which the player faces at first), then from the
	// sea, on its slope and from the air (-OceanWorldTourOnly=M shoots only these, in fair weather at 11:00).
	{
		const float ViewYaw = Yaw + FProcWorldGenerator::SpawnViewYawOffset;
		const FVector Dir = FRotator(0.f, ViewYaw, 0.f).Vector();
		const double H0 = Ground(Spawn.X, Spawn.Y) + 170.0;
		FVector Top = Spawn + Dir * 800000.0;
		double BestRise = -1.0;
		for (double D = 40000.0; D <= 1600000.0; D += 5000.0)
		{
			const FVector Q = Spawn + Dir * D;
			const double H = Ground(Q.X, Q.Y);
			if ((H - H0) / D > BestRise)
			{
				BestRise = (H - H0) / D;
				Top = FVector(Q.X, Q.Y, H);
			}
		}
		// The summit near there.
		for (int32 Pass = 0; Pass < 3; ++Pass)
		{
			const double Step = Pass == 0 ? 20000.0 : (Pass == 1 ? 5000.0 : 1000.0);
			FVector Best = Top;
			for (int32 j = -4; j <= 4; ++j)
			{
				for (int32 i = -4; i <= 4; ++i)
				{
					const FVector Q(Top.X + i * Step, Top.Y + j * Step, 0.0);
					const double H = Ground(Q.X, Q.Y);
					if (H > Best.Z)
					{
						Best = FVector(Q.X, Q.Y, H);
					}
				}
			}
			Top = Best;
		}
		const double Away = FVector::Dist2D(Spawn, Top);
		UE_LOG(LogOceanWorldActor, Display, TEXT("Tour: the mountain in the start view: summit %.0f m at %.1f, %.1f km, %.1f km away: %s"), Top.Z * 0.01, Top.X * 1e-5, Top.Y * 1e-5,
			Away * 1e-5, *Gen.DebugHeightParts(Top.X, Top.Y));
		for (const double F : { 0.25, 0.5, 0.75 })
		{
			const FVector Q = Top + (FVector(Spawn) - Top).GetSafeNormal2D() * (F * 400000.0);
			UE_LOG(LogOceanWorldActor, Display, TEXT("Tour:   %.0f m down its near side: %s"), F * 4000.0, *Gen.DebugHeightParts(Q.X, Q.Y));
		}
		// (A few steps behind where the player stands, so the camera isn't inside them.)
		const FVector Behind = FVector(Spawn) - Dir * 700.0;
		Add(TEXT("M0_MeadowView"), FVector(Behind.X, Behind.Y, Ground(Behind.X, Behind.Y) + 170.0), FRotator(2.f, ViewYaw, 0.f));
		TourStops.Last().Weather = int32(EOceanWeather::Fair);
		TourStops.Last().Hour = 11.f;
		const FVector Back = (FVector(Spawn) - Top).GetSafeNormal2D();
		{
			FVector Cam = Top + Back * 450000.0;
			Cam.Z = FMath::Max(Ground(Cam.X, Cam.Y), 0.0) + 600.0;
			Add(TEXT("M1_FromTheSea"), Cam, LookAt(Cam, FVector(Top.X, Top.Y, Top.Z * 0.45)));
			TourStops.Last().Weather = int32(EOceanWeather::Fair);
			TourStops.Last().Hour = 11.f;
		}
		{
			// Part way up its slope, looking up at the summit, then across the slope.
			FVector OnSlope = Top;
			for (double D = 5000.0; D < 600000.0; D += 2500.0)
			{
				OnSlope = Top + Back * D;
				if (Ground(OnSlope.X, OnSlope.Y) < Top.Z * 0.55)
				{
					break;
				}
			}
			const FVector Eye(OnSlope.X, OnSlope.Y, Ground(OnSlope.X, OnSlope.Y) + 180.0);
			Add(TEXT("M2_OnTheSlope"), Eye, LookAt(Eye, Top) + FRotator(-6.f, 0.f, 0.f));
			TourStops.Last().Weather = int32(EOceanWeather::Fair);
			TourStops.Last().Hour = 11.f;
			Add(TEXT("M3_AcrossTheSlope"), Eye, FRotator(-8.f, float(FMath::RadiansToDegrees(FMath::Atan2(Back.Y, Back.X))) + 90.f, 0.f));
			TourStops.Last().Weather = int32(EOceanWeather::Fair);
			TourStops.Last().Hour = 11.f;
		}
		{
			FVector Cam = Top + Back.RotateAngleAxis(40.0, FVector::UpVector) * 700000.0;
			Cam.Z = Top.Z + 120000.0;
			Add(TEXT("M4_FromTheAir"), Cam, LookAt(Cam, FVector(Top.X, Top.Y, Top.Z * 0.5)));
			TourStops.Last().Weather = int32(EOceanWeather::Fair);
			TourStops.Last().Hour = 11.f;
		}
	}
	AddWeather(TEXT("W0_FairMeadow"), TEXT("01c_Meadow"), EOceanWeather::Fair);
	if (TourStops.Last().Name.StartsWith(TEXT("W0")))
	{
		TourStops.Last().Rotation.Pitch = 12.f; // a little up, to see the clouds
	}
	AddWeather(TEXT("W1_MeadowRain"), TEXT("01c_Meadow"), EOceanWeather::Rain);
	AddWeather(TEXT("W2_SeaStorm"), TEXT("12_BeachLookingOut"), EOceanWeather::Storm);
	AddWeather(TEXT("W3_IslandClouds"), TEXT("02_IslandAerial"), EOceanWeather::Cloudy);
	AddWeather(TEXT("W4_MountainSnow"), TEXT("04_SnowySlopes"), EOceanWeather::Rain);
	if (TourStops.Last().Name.StartsWith(TEXT("W4")))
	{
		// Standing on the snow looking down the slope (the peak itself is lost in the falling snow).
		TourStops.Last().Rotation.Yaw += 160.f;
		TourStops.Last().Rotation.Pitch = -12.f;
	}
	AddWeather(TEXT("W5_DesertSandstorm"), TEXT("09_Desert"), EOceanWeather::Storm);
	AddWeather(TEXT("W6_ForestFog"), TEXT("06_Forest"), EOceanWeather::Fog);
	AddWeather(TEXT("W7_Overcast"), TEXT("01_StartIsland"), EOceanWeather::Overcast);
	// The sky itself: looking up from the meadow under a stormy sky, and the clouds from above on a cloudy day.
	{
		const float ViewYaw = Yaw + FProcWorldGenerator::SpawnViewYawOffset;
		Add(TEXT("W9_StormSkyUp"), FVector(Spawn.X, Spawn.Y, Ground(Spawn.X, Spawn.Y) + 170.0), FRotator(55.f, ViewYaw, 0.f));
		TourStops.Last().Weather = int32(EOceanWeather::Storm);
		TourStops.Last().Hour = 11.f;
		Add(TEXT("W10_AboveClouds"), FVector(Spawn.X, Spawn.Y, 0.0) - Fwd * 300000.0 + FVector(0, 0, 900000.0), FRotator(-25.f, Yaw, 0.f));
		TourStops.Last().Weather = int32(EOceanWeather::Cloudy);
		TourStops.Last().Hour = 11.f;
	}
	// A thunderstorm over the sea, from the beach.
	AddWeather(TEXT("W11_Thunderstorm"), TEXT("12_BeachLookingOut"), EOceanWeather::Thunderstorm);
	if (TourStops.Last().Name.StartsWith(TEXT("W11")))
	{
		TourStops.Last().Rotation.Pitch = 8.f;
	}
	// The open sea, well out from the shore: on a calm day, in a gale, and the same gale close in by the beach (W2).
	{
		FVector Out;
		if (FindNear(Spawn, 20000.0, 500.0, [&](double X, double Y, double H)
			{
				// Deep water with no land for 3.5 km around.
				if (H > -8000.0)
				{
					return false;
				}
				for (int32 a = 0; a < 12; ++a)
				{
					const double A = a * PI / 6.0;
					if (Ground(X + FMath::Cos(A) * 350000.0, Y + FMath::Sin(A) * 350000.0) > -500.0 ||
						Ground(X + FMath::Cos(A) * 170000.0, Y + FMath::Sin(A) * 170000.0) > -500.0)
					{
						return false;
					}
				}
				return true;
			}, Out))
		{
			Add(TEXT("W12_CalmSea"), FVector(Out.X, Out.Y, 800.0), FRotator(-9.f, Yaw, 0.f));
			TourStops.Last().Weather = int32(EOceanWeather::Clear);
			TourStops.Last().Hour = 11.f;
			Add(TEXT("W13_StormSea"), FVector(Out.X, Out.Y, 800.0), FRotator(-9.f, Yaw, 0.f));
			TourStops.Last().Weather = int32(EOceanWeather::Storm);
			TourStops.Last().Hour = 11.f;
			Add(TEXT("W13b_StormSeaUnder"), FVector(Out.X, Out.Y, -900.0), FRotator(35.f, Yaw, 0.f));
			TourStops.Last().Weather = int32(EOceanWeather::Storm);
			TourStops.Last().Hour = 11.f;
		}
	}
	// The sea and the moon (-OceanWorldTourOnly=O): the beach at low and at high water round the full moon, the surf up
	// close, the open sea on an ordinary day and on the middle day of the lunar cycle, the full moon and a half moon at night.
	{
		const int32 Seed = World.Seed;
		const int32 Len = OceanMoon::CycleDays(Seed);
		const int32 Centre = (Len + 1) / 2;
		// A cycle a few weeks into the world (any would do): its middle day and an ordinary day early in it.
		const double FullDay = OceanMoon::CycleDayStart(Seed, 40.0, Centre);
		const double OrdinaryDay = OceanMoon::CycleDayStart(Seed, 40.0, 3);
		// The first high (or low) water from From on that comes in the middle of the day.
		auto TideInDaylight = [Seed](double From, bool bHigh)
		{
			double T = OceanMoon::NextTide(Seed, From, bHigh);
			for (int32 i = 0; i < 60; ++i)
			{
				const double H = FMath::Frac(T) * 24.0;
				if (H > 8.0 && H < 17.0)
				{
					break;
				}
				T = OceanMoon::NextTide(Seed, T + 0.01, bHigh);
			}
			return T;
		};
		auto AddSea = [this, &Add](const TCHAR* Name, const FVector& Loc, const FRotator& Rot, EOceanWeather Kind, double Day)
		{
			Add(Name, Loc, Rot);
			TourStops.Last().Weather = int32(Kind);
			TourStops.Last().WorldDay = Day;
		};
		const FTourStop* Beach = TourStops.FindByPredicate([](const FTourStop& S) { return S.Name == TEXT("12_BeachLookingOut"); });
		if (Beach)
		{
			const FVector At = Beach->Location;
			const FRotator Look(-8.f, Beach->Rotation.Yaw, 0.f);
			const double LowDay = TideInDaylight(FullDay - 1.5, false);
			AddSea(TEXT("O0_LowTide"), At, Look, EOceanWeather::Fair, LowDay);
			AddSea(TEXT("O1_HighTide"), At, Look, EOceanWeather::Fair, TideInDaylight(LowDay, true));
			// The surf: walk out to the water's edge, then stand a few steps back from it.
			const FVector Out = FRotator(0.f, Beach->Rotation.Yaw, 0.f).Vector();
			FVector Edge = At;
			for (int32 i = 0; i < 80; ++i)
			{
				Edge = At + Out * (500.0 * i);
				if (Ground(Edge.X, Edge.Y) < 0.0)
				{
					break;
				}
			}
			const FVector Stand = Edge - Out * 1500.0;
			AddSea(TEXT("O2_Surf"), FVector(Stand.X, Stand.Y, FMath::Max(Ground(Stand.X, Stand.Y), 0.0) + 170.0), FRotator(-12.f, Beach->Rotation.Yaw + 30.f, 0.f),
				EOceanWeather::Fair, TideInDaylight(FullDay - 0.5, false) - 1.5 / 24.0);
			// The same beach in a gale on the middle day of the cycle: big seas breaking all the way in.
			AddSea(TEXT("O2b_StormSurf"), FVector(Stand.X, Stand.Y, FMath::Max(Ground(Stand.X, Stand.Y), 0.0) + 170.0), FRotator(-10.f, Beach->Rotation.Yaw + 30.f, 0.f),
				EOceanWeather::Storm, FullDay + 13.0 / 24.0);
			AddSea(TEXT("O5_FullMoonNight"), At, Look, EOceanWeather::Clear, FullDay + 23.0 / 24.0);
			AddSea(TEXT("O6_HalfMoon"), At, Look, EOceanWeather::Clear, FullDay + FMath::RoundToDouble(Len * 0.25) + 4.0 / 24.0);
		}
		FVector Open;
		if (FindNear(Spawn, 20000.0, 500.0, [&](double X, double Y, double H)
			{
				// Deep water with no land for 3.5 km around.
				if (H > -8000.0)
				{
					return false;
				}
				for (int32 a = 0; a < 12; ++a)
				{
					const double A = a * PI / 6.0;
					if (Ground(X + FMath::Cos(A) * 350000.0, Y + FMath::Sin(A) * 350000.0) > -500.0 || Ground(X + FMath::Cos(A) * 170000.0, Y + FMath::Sin(A) * 170000.0) > -500.0)
					{
						return false;
					}
				}
				return true;
			}, Open))
		{
			AddSea(TEXT("O3_SeaOrdinaryDay"), FVector(Open.X, Open.Y, 700.0), FRotator(-9.f, Yaw, 0.f), EOceanWeather::Fair, OrdinaryDay + 12.0 / 24.0);
			AddSea(TEXT("O4_SeaFullMoonDay"), FVector(Open.X, Open.Y, 700.0), FRotator(-9.f, Yaw, 0.f), EOceanWeather::Fair, FullDay + 12.0 / 24.0);
		}
	}
	// Puddles and wet mud, looking down in the rain.
	AddWeather(TEXT("W14_Puddles"), TEXT("01c_Meadow"), EOceanWeather::Rain);
	if (TourStops.Last().Name.StartsWith(TEXT("W14")))
	{
		TourStops.Last().Rotation.Pitch = -24.f;
	}
	AddWeather(TEXT("W14b_ForestRain"), TEXT("06_Forest"), EOceanWeather::Rain);
	if (TourStops.Last().Name.StartsWith(TEXT("W14b")))
	{
		TourStops.Last().Rotation.Pitch = -22.f;
	}
	// The clouds: from the ground, and from among them on a cloudy day.
	AddWeather(TEXT("W15_CloudsUp"), TEXT("01c_Meadow"), EOceanWeather::Cloudy);
	if (TourStops.Last().Name.StartsWith(TEXT("W15")))
	{
		TourStops.Last().Rotation.Pitch = 22.f;
	}
	Add(TEXT("W15b_CloudSides"), FVector(Spawn.X, Spawn.Y, 0.0) - Fwd * 500000.0 + FVector(0, 0, 130000.0), FRotator(8.f, Yaw, 0.f));
	TourStops.Last().Weather = int32(EOceanWeather::Fair);
	TourStops.Last().Hour = 11.f;
	// Land beyond the old edge of the world (the home square is 100 km across): the nearest island or coast out there.
	if (Gen.BuildsRoundPlayer())
	{
		bool bFound = false;
		for (double Away = 8000000.0; Away < 16000000.0 && !bFound; Away += 200000.0)
		{
			for (int32 a = 0; a < 48 && !bFound; ++a)
			{
				const double A = a * PI / 24.0;
				const double X = Spawn.X + FMath::Cos(A) * Away, Y = Spawn.Y + FMath::Sin(A) * Away;
				const double H = Ground(X, Y);
				if ((FMath::Abs(X) > Half + 1000000.0 || FMath::Abs(Y) > Half + 1000000.0) && H > 800.0 && H < 40000.0)
				{
					bFound = true;
					const FVector Dir(FMath::Cos(A), FMath::Sin(A), 0.0);
					const FVector C = FVector(X, Y, H) - Dir * 400000.0 + FVector(0, 0, 120000.0);
					Add(TEXT("W16_FarIslands"), C, LookAt(C, FVector(X, Y, H)));
					TourStops.Last().Weather = int32(EOceanWeather::Clear);
					TourStops.Last().Hour = 11.f;
					UE_LOG(LogOceanWorldActor, Display, TEXT("Tour: far land at %.0f, %.0f km"), X * 1e-5, Y * 1e-5);
				}
			}
		}
	}
	// The render distance turned right down, and right up.
	AddWeather(TEXT("W17_Render300"), TEXT("01c_Meadow"), EOceanWeather::Clear);
	if (TourStops.Last().Name.StartsWith(TEXT("W17")))
	{
		TourStops.Last().RenderM = 300.f;
	}
	AddWeather(TEXT("W17b_Render100"), TEXT("01c_Meadow"), EOceanWeather::Clear);
	if (TourStops.Last().Name.StartsWith(TEXT("W17b")))
	{
		TourStops.Last().RenderM = 100.f;
	}
	AddWeather(TEXT("W17c_Render12000"), TEXT("02_IslandAerial"), EOceanWeather::Clear);
	if (TourStops.Last().Name.StartsWith(TEXT("W17c")))
	{
		TourStops.Last().RenderM = 12000.f;
	}
	// The menu's settings page.
	Add(TEXT("W18_Settings"), FVector::ZeroVector, FRotator::ZeroRotator);
	TourStops.Last().Weather = int32(EOceanWeather::Fair);
	TourStops.Last().Hour = 11.f;
	// The player's own view in the rain with the captain's log up: the weather and biome boards.
	Add(TEXT("W8_WeatherLog"), FVector::ZeroVector, FRotator::ZeroRotator);
	TourStops.Last().Weather = int32(EOceanWeather::Rain);
	TourStops.Last().Hour = 11.f;
	TourStops.Last().bLog = true;
	// The start view at dusk and at night (the player's own view, so no camera position), in fair weather.
	Add(TEXT("17b_Dusk"), FVector::ZeroVector, FRotator::ZeroRotator);
	TourStops.Last().Hour = 18.f;
	TourStops.Last().Weather = int32(EOceanWeather::Fair);
	Add(TEXT("17c_Night"), FVector::ZeroVector, FRotator::ZeroRotator);
	TourStops.Last().Hour = 23.f;
	// Last: the menu screens and the debug screen over the player's own view (checks they draw), back in the day.
	Add(TEXT("18_Menu"), FVector::ZeroVector, FRotator::ZeroRotator);
	TourStops.Last().Hour = 10.f;
	Add(TEXT("19_MenuMain"), FVector::ZeroVector, FRotator::ZeroRotator);
	Add(TEXT("20_MenuOtherGames"), FVector::ZeroVector, FRotator::ZeroRotator);
	Add(TEXT("21_DebugScreen"), FVector::ZeroVector, FRotator::ZeroRotator);
	// The seasons: the forest and the meadow through the year, in fair weather at 11:00 (-OceanWorldTourOnly=S).
	auto AddSeason = [this](const TCHAR* Name, const TCHAR* From, float Season, bool bLog = false)
	{
		for (int32 i = 0; i < TourStops.Num(); ++i)
		{
			if (TourStops[i].Name == From)
			{
				FTourStop Copy = TourStops[i];
				Copy.Name = Name;
				Copy.Weather = int32(EOceanWeather::Fair);
				Copy.Hour = 11.f;
				Copy.Season = Season;
				Copy.bLog = bLog;
				TourStops.Add(Copy);
				return;
			}
		}
	};
	AddSeason(TEXT("S0_EarlySpringForest"), TEXT("06_Forest"), 0.4f);
	AddSeason(TEXT("S1_MidSpringMeadow"), TEXT("01c_Meadow"), 1.6f);
	AddSeason(TEXT("S2_LateSpringForest"), TEXT("06_Forest"), 2.6f);
	AddSeason(TEXT("S2b_LateSpringOak"), TEXT("02i_PlayerUnderOak"), 2.6f);
	AddSeason(TEXT("S3_MidSummerMeadow"), TEXT("01c_Meadow"), 4.5f);
	AddSeason(TEXT("S4_EarlyAutumnForest"), TEXT("06_Forest"), 6.7f);
	AddSeason(TEXT("S5_MidAutumnForest"), TEXT("06_Forest"), 7.6f, true);
	AddSeason(TEXT("S5b_MidAutumnOak"), TEXT("02i_PlayerUnderOak"), 7.6f);
	AddSeason(TEXT("S6_LateAutumnMeadow"), TEXT("01c_Meadow"), 8.7f);
	AddSeason(TEXT("S7_MidWinterForest"), TEXT("06_Forest"), 10.5f);
	AddSeason(TEXT("S7b_MidWinterMeadow"), TEXT("01c_Meadow"), 10.5f, true);
	AddSeason(TEXT("S8_LateWinterForest"), TEXT("06_Forest"), 11.6f);
	// The new-world page, and the command box (in the player's own view, back in summer).
	Add(TEXT("S9_NewGame"), FVector::ZeroVector, FRotator::ZeroRotator);
	TourStops.Last().Hour = 11.f;
	TourStops.Last().Season = 4.5f;
	Add(TEXT("S9b_Commands"), FVector::ZeroVector, FRotator::ZeroRotator);

	// The woods, the map and the buried treasure (-OceanWorldTourOnly=X), in summer at 11:00 in fair weather.
	auto Summer = [this]()
	{
		TourStops.Last().Hour = 11.f;
		TourStops.Last().Season = 4.5f;
		TourStops.Last().Weather = int32(EOceanWeather::Fair);
	};
	{
		// Thick woods up a hillside: broadleaf low down, more and more evergreens going up.
		FVector Hill;
		if (FindNear(Spawn, 40000.0, 300.0, [&](double X, double Y, double H)
			{
				return H > 30000.0 && H < 60000.0 && Gen.Sample(X, Y).TreeCover > 0.7f && Slope(X, Y) > 0.8;
			}, Hill))
		{
			// From the side the ground falls away to, well out, looking up at the slope.
			FVector Best = Hill;
			double Lowest = 1e30;
			for (int32 k = 0; k < 12; ++k)
			{
				const FVector Dir = FRotator(0.f, k * 30.f, 0.f).Vector();
				const FVector C = Hill + Dir * 90000.0;
				if (Ground(C.X, C.Y) < Lowest)
				{
					Lowest = Ground(C.X, C.Y);
					Best = C;
				}
			}
			Best.Z = FMath::Max(Lowest, 0.0) + FMath::Max(Hill.Z - FMath::Max(Lowest, 0.0), 0.0) * 0.6 + 6000.0;
			Add(TEXT("X0_HillForest"), Best, LookAt(Best, Hill + FVector(0, 0, 4000.0)));
			Summer();
		}
		// Standing in the thick of the lowland woods.
		FVector Wood;
		if (FindNear(Spawn, 30000.0, 250.0, [&](double X, double Y, double H)
			{
				return H > 1500.0 && H < 12000.0 && Gen.Sample(X, Y).TreeCover > 0.85f && Slope(X, Y) > 0.93;
			}, Wood))
		{
			AddStanding(TEXT("X0b_InTheWoods"), Standing(Wood, Yaw + 30.f, 170.0, -3.f));
			Summer();
		}
		// High up, near the tree line: nearly all evergreens.
		FVector High;
		if (FindNear(Spawn, 45000.0, 300.0, [&](double X, double Y, double H)
			{
				return H > 75000.0 && H < 110000.0 && Gen.Sample(X, Y).TreeCover > 0.4f && Slope(X, Y) > 0.85;
			}, High))
		{
			FVector C = High + FRotator(0.f, Yaw, 0.f).Vector() * 40000.0;
			C.Z = FMath::Max(Ground(C.X, C.Y), High.Z) + 9000.0;
			Add(TEXT("X0c_HighWoods"), C, LookAt(C, High));
			Summer();
		}
	}
	for (const TCHAR* Name : { TEXT("X1_MiniMap"), TEXT("X2_BigMap"), TEXT("X3_BigMapWorld"), TEXT("X4_TreasureX"), TEXT("X4b_TreasureHorizon"), TEXT("X5_TreasureDug"), TEXT("X6_TreasureMap") })
	{
		Add(Name, FVector::ZeroVector, FRotator::ZeroRotator);
		Summer();
	}
	// The chart's temperature and forest layers (L).
	for (const TCHAR* Name : { TEXT("X2b_ChartTemperature"), TEXT("X3b_ChartForests") })
	{
		Add(Name, FVector::ZeroVector, FRotator::ZeroRotator);
		Summer();
	}
	// Woods in climates far from the start (-OceanWorldTourOnly=V). Only searched for when those stops are wanted.
	if (FString Only; !FParse::Value(FCommandLine::Get(), TEXT("OceanWorldTourOnly="), Only) || Only.StartsWith(TEXT("V")) || Only.Contains(TEXT("+V")))
	{
		TArray<ProcPlantTour::FSpot> Woods;
		ProcPlantTour::FindWoods(Gen, Spawn, Woods);
		const FProcForest Trees(Foliage, FoliageDensityScale, MinTreeSpacingM, ForestFill, World.TreeLineM);
		for (const ProcPlantTour::FSpot& Spot : Woods)
		{
			// (Clear of trees and bushes; in the rainforest from over its big-leaved ground plants too.)
			const bool bJungle = FString(Spot.Name).Contains(TEXT("Rainforest"));
			const FVector At = ProcPlantTour::ClearView(Trees, Gen, Spot.Ground, Yaw + 30.f);
			AddStanding(Spot.Name, Standing(At, Yaw + 30.f, bJungle ? 260.0 : 170.0, bJungle ? -5.f : -2.f));
			Summer();
		}
	}
	{
		// The five ships, side on, in a row on open water off the start (only for this shot: they are not in the game).
		for (double Away = 300000.0; Away < 2000000.0; Away += 50000.0)
		{
			const FVector Sea = Spawn + Fwd * Away;
			if (Ground(Sea.X, Sea.Y) < -2000.0 && Ground(Sea.X + 30000.0, Sea.Y) < -1000.0 && Ground(Sea.X - 30000.0, Sea.Y) < -1000.0 &&
				Ground(Sea.X, Sea.Y + 30000.0) < -1000.0 && Ground(Sea.X, Sea.Y - 30000.0) < -1000.0)
			{
				const FVector Cam = FVector(Sea.X, Sea.Y, 0.0) - Fwd * 22000.0 + FVector(0, 0, 2500.0);
				Add(TEXT("X7_Ships"), Cam, FRotator(-4.f, (Fwd).Rotation().Yaw, 0.f));
				Summer();
				break;
			}
		}
	}
	if (const FOceanSettlementMap* Map = Gen.GetSettlements())
	{
		// The settlements (in summer at 11:00, fair): where a new voyage starts, and the harbours of the start's village and
		// of the nearest town and city on a coast, with their boats and ships; a city's street.
		auto Harbour = [&](const TCHAR* Name, const FOceanSettlement& S)
		{
			const FVector2D Sea = S.SeaDir, Side(-Sea.Y, Sea.X);
			const FVector2D C2 = S.Shore + Sea * 15000.0 + Side * 9000.0;
			const FVector Cam(C2.X, C2.Y, FMath::Max(Ground(C2.X, C2.Y), 0.0) + 3500.0);
			Add(Name, Cam, LookAt(Cam, FVector(S.Shore.X - Sea.X * 2500.0, S.Shore.Y - Sea.Y * 2500.0, 300.0)));
			Summer();
		};
		auto NearestOnCoast = [&](EOceanSettlementTier T, double RadiusCm, FOceanSettlement& Out)
		{
			TArray<FOceanSettlement> Found;
			Map->SitesIn(FBox2D(FVector2D(Spawn) - FVector2D(RadiusCm, RadiusCm), FVector2D(Spawn) + FVector2D(RadiusCm, RadiusCm)), 1u << int32(T), Found);
			double Best = 1e300;
			for (const FOceanSettlement& S : Found)
			{
				const double D = FVector2D::Distance(FVector2D(S.Center), FVector2D(Spawn));
				if (S.bCoastal && D < Best)
				{
					Best = D;
					Out = S;
				}
			}
			return Best < 1e299;
		};
		FOceanSettlement Home;
		if (Map->FindStart(Home))
		{
			const TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> L = Map->GetLayout(Home);
			const FVector At = L.IsValid() ? L->Arrival : Home.Center;
			Add(TEXT("T1_StartInTown"), FVector(At.X, At.Y, Ground(At.X, At.Y) + 170.0), FRotator(-3.f, L.IsValid() ? float(L->ArrivalYaw) : Yaw, 0.f));
			Summer();
			if (Home.bCoastal)
			{
				Harbour(TEXT("T2_VillageHarbour"), Home);
			}
			if (L.IsValid())
			{
				// The village from just above its roofs, and the land end of its pier.
				const FVector Mid = L->Middle;
				const FVector2D Back = FVector2D(FMath::Cos(FMath::DegreesToRadians(L->ArrivalYaw + 35.0)), FMath::Sin(FMath::DegreesToRadians(L->ArrivalYaw + 35.0)));
				const FVector Over(Mid.X - Back.X * 7500.0, Mid.Y - Back.Y * 7500.0, Ground(Mid.X, Mid.Y) + 2400.0);
				Add(TEXT("T9_VillageAbove"), Over, LookAt(Over, FVector(Mid.X, Mid.Y, Ground(Mid.X, Mid.Y) + 100.0)));
				Summer();
				// A cottage's vegetables from the end of its yard, the pump from across the lane, and a cart.
				for (const OceanBuildings::EKind Look : { OceanBuildings::EKind::VegBed, OceanBuildings::EKind::Pump, OceanBuildings::EKind::Cart })
				{
					for (const FOceanPlaced& It : L->Placed)
					{
						if (OceanBuildings::Catalogue()[It.Mesh].Kind == Look)
						{
							const bool bBed = Look == OceanBuildings::EKind::VegBed;
							const FVector E = It.Transform.TransformPosition(bBed ? FVector(-620.0, 330.0, 0.0) : FVector(420.0, 260.0, 0.0));
							const FVector Eye(E.X, E.Y, Ground(E.X, E.Y) + (bBed ? 210.0 : 165.0));
							Add(bBed ? TEXT("T11_Yard") : Look == OceanBuildings::EKind::Pump ? TEXT("T12_Pump") : TEXT("T13_Cart"), Eye, LookAt(Eye, It.Transform.TransformPosition(FVector(bBed ? 120.0 : 30.0, 0.0, 60.0))));
							Summer();
							break;
						}
					}
				}
				for (const FOceanPlaced& It : L->Placed)
				{
					if (OceanBuildings::Catalogue()[It.Mesh].Kind == OceanBuildings::EKind::PierRamp)
					{
						const FTransform At2(It.Transform.GetRotation(), It.Transform.GetLocation());
						const FVector E = At2.TransformPosition(FVector(1500.0, 900.0, 0.0));
						const FVector Eye(E.X, E.Y, FMath::Max(Ground(E.X, E.Y), 0.0) + 175.0);
						Add(TEXT("T10_PierRamp"), Eye, LookAt(Eye, At2.TransformPosition(FVector(-200.0, 0.0, -60.0))));
						Summer();
						break;
					}
				}
			}
		}
		FOceanSettlement Town, City;
		if (NearestOnCoast(EOceanSettlementTier::Town, 6000000.0, Town))
		{
			Harbour(TEXT("T3_TownHarbour"), Town);
		}
		if (NearestOnCoast(EOceanSettlementTier::City, 15000000.0, City))
		{
			Harbour(TEXT("T4_CityHarbour"), City);
			const TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> L = Map->GetLayout(City);
			if (L.IsValid())
			{
				// On the square, and in the longest streets of the middle and of the edge.
				const FVector At = L->Arrival;
				Add(TEXT("T5_CitySquare"), FVector(At.X, At.Y, Ground(At.X, At.Y) + 170.0), FRotator(0.f, float(L->ArrivalYaw), 0.f));
				Summer();
				{
					const TPair<FVector, FVector>* Best = nullptr;
					double BestLen = 0.0;
					for (const TPair<FVector, FVector>& Street : L->Paths)
					{
						const double Away = FVector::Dist2D((Street.Key + Street.Value) * 0.5, L->Middle);
						const double Len = FMath::Min(FVector::Dist2D(Street.Key, Street.Value), 9000.0);
						if (Away < 9000.0 && Len > BestLen)
						{
							BestLen = Len;
							Best = &Street;
						}
					}
					if (Best)
					{
						const FVector Dir = (Best->Value - Best->Key).GetSafeNormal2D();
						const FVector Eye = Best->Key + Dir * 600.0;
						Add(TEXT("T6_MiddleStreet"), FVector(Eye.X, Eye.Y, Ground(Eye.X, Eye.Y) + 175.0), FRotator(1.f, float(Dir.Rotation().Yaw) + 12.f, 0.f));
						Summer();
					}
				}
				// Where the poor and the rich live: the first hovel, and the first mansion.
				for (const OceanBuildings::EKind Kind : { OceanBuildings::EKind::Hovel, OceanBuildings::EKind::Mansion })
				{
					const bool bPoor = Kind == OceanBuildings::EKind::Hovel;
					bool bFound = false;
					for (const FOceanSettlement* Place : { &City, &Town, &Home })
					{
						const TSharedPtr<const FOceanSettlementLayout, ESPMode::ThreadSafe> Pl = Place->Id != 0 && !bFound ? Map->GetLayout(*Place) : nullptr;
						for (int32 i = 0; Pl.IsValid() && i < Pl->Placed.Num() && !bFound; ++i)
						{
							const FOceanPlaced& It = Pl->Placed[i];
							if (OceanBuildings::Catalogue()[It.Mesh].Kind == Kind)
							{
								const FVector Eye = It.Transform.TransformPosition(FVector(bPoor ? 900.0 : 1500.0, bPoor ? -350.0 : -500.0, 0.0));
								const FVector EyeAt(Eye.X, Eye.Y, Ground(Eye.X, Eye.Y) + 175.0);
								Add(bPoor ? TEXT("T7_Hovel") : TEXT("T8_Mansion"), EyeAt, LookAt(EyeAt, It.Transform.GetLocation() + FVector(0, 0, bPoor ? 190.0 : 330.0)));
								Summer();
								bFound = true;
							}
						}
					}
				}
			}
		}
	}
	// The sea plants and corals (-OceanWorldTourOnly=A; OceanSeaPlants.h): seagrass, kelp, the wracks at low and high
	// water, mangroves, a reef from under water and over its flat, soft corals and sargassum; in summer, fair, at 11:00.
	for (const OceanSeaPlants::FTourStop& S : OceanSeaPlants::TourStops(Gen, Spawn))
	{
		Add(*S.Name, S.Location, S.Rotation);
		TourStops.Last().Weather = int32(EOceanWeather::Fair);
		TourStops.Last().Hour = 11.f;
		TourStops.Last().Season = 4.5f;
		TourStops.Last().WorldDay = S.WorldDay;
	}
	BuildShipTourStops(Spawn, Fwd);
	UE_LOG(LogOceanWorldActor, Display, TEXT("Screenshot tour: %d stops"), TourStops.Num());
}

void AProceduralOceanWorld::BuildGalleryStops()
{
	// Every plant, tree, stone and wreck mesh in rows high in the sky, a page per screenshot.
	TArray<UStaticMesh*> Meshes;
	for (const FProcFoliageType& T : Foliage)
	{
		for (UStaticMesh* M : T.Meshes)
		{
			if (M && !Meshes.Contains(M) && !M->GetPathName().Contains(TEXT("/Fab/")))
			{
				Meshes.Add(M);
			}
		}
	}
	for (UStaticMesh* M : WreckMeshes)
	{
		if (M && !Meshes.Contains(M))
		{
			Meshes.Add(M);
		}
	}
	TourStops.Reset();
	const int32 PerPage = 12;
	const double Altitude = 600000.0;
	for (int32 Page = 0; Page * PerPage < Meshes.Num(); ++Page)
	{
		const int32 First = Page * PerPage;
		const int32 Count = FMath::Min(PerPage, Meshes.Num() - First);
		double Cell = 300.0;
		for (int32 i = 0; i < Count; ++i)
		{
			const FVector Size = Meshes[First + i]->GetBoundingBox().GetSize();
			Cell = FMath::Max(Cell, FMath::Max(Size.X, Size.Y) * 1.05);
		}
		double MaxH = 0.0;
		const FVector Origin(Page * 400000.0, 0.0, Altitude);
		for (int32 i = 0; i < Count; ++i)
		{
			UStaticMesh* M = Meshes[First + i];
			const int32 Col = i % 6, Row = i / 6;
			UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
			C->SetStaticMesh(M);
			C->SetMobility(EComponentMobility::Movable);
			C->SetUsingAbsoluteLocation(true);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetupAttachment(Root);
			C->SetWorldLocation(Origin + FVector(Row * Cell * 1.3, (Col - 2.5) * Cell, 0.0));
			C->RegisterComponent();
			WreckComponents.Add(C);
			MaxH = FMath::Max(MaxH, M->GetBoundingBox().Max.Z);
		}
		const double Width = 6.0 * Cell;
		const FVector Target = Origin + FVector(Cell * 0.65, 0.0, MaxH * 0.45);
		const FVector Cam = Target + FVector(-Width * 0.95, 0.0, Width * 0.18);
		TourStops.Add({ FString::Printf(TEXT("G%02d_%s"), Page, *Meshes[First]->GetName()), Cam, (Target - Cam).Rotation() });
	}
	// One tree of each kind (V), and close-ups of it (L, C, T): the edge of its crown from a few metres and from one and a half, and its bark.
	int32 CloseUps = 0;
	for (UStaticMesh* M : Meshes)
	{
		const FString Name = M->GetName();
		if (!Name.StartsWith(TEXT("SM_OW_Tree_")) || !Name.EndsWith(TEXT("_00")))
		{
			continue;
		}
		const FBox B = M->GetBoundingBox();
		const FVector Origin(-400000.0 - CloseUps * 20000.0, 0.0, Altitude);
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
		C->SetStaticMesh(M);
		C->SetMobility(EComponentMobility::Movable);
		C->SetUsingAbsoluteLocation(true);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetupAttachment(Root);
		C->SetWorldLocation(Origin);
		C->RegisterComponent();
		WreckComponents.Add(C);
		// Look across at the side of the crown from just outside it, and a second shot of the trunk.
		const double CrownZ = B.Min.Z + (B.Max.Z - B.Min.Z) * 0.62;
		const double Reach = FMath::Max(B.Max.X, -B.Min.X);
		const FVector Leaves = Origin + FVector(-Reach * 0.85, 0.0, CrownZ);
		const FVector Cam = Leaves + FVector(-420.0, -260.0, -60.0);
		TourStops.Add({ FString::Printf(TEXT("L%02d_%s"), CloseUps, *Name), Cam, (Leaves - Cam).Rotation() });
		// And the leaves from a metre or so off: just outside the crown, looking in at it.
		const FVector Near = Origin + FVector(-Reach - 40.0, -60.0, CrownZ * 0.97);
		TourStops.Add({ FString::Printf(TEXT("C%02d_%s"), CloseUps, *Name), Near, FRotator(-8.f, 10.f, 0.f) });
		const double TreeH = B.Max.Z;
		const FVector Whole = Origin + FVector(0.0, 0.0, TreeH * 0.5);
		const FVector WholeCam = Whole + FVector(-TreeH * 1.15, -TreeH * 0.5, TreeH * 0.12);
		TourStops.Add({ FString::Printf(TEXT("V%02d_%s"), CloseUps, *Name), WholeCam, (Whole - WholeCam).Rotation() });
		const FVector TrunkAt = Origin + FVector(0.0, 0.0, 180.0);
		const FVector TrunkCam = TrunkAt + FVector(-260.0, -120.0, 20.0);
		TourStops.Add({ FString::Printf(TEXT("T%02d_%s"), CloseUps, *Name), TrunkCam, (TrunkAt - TrunkCam).Rotation() });
		++CloseUps;
	}
	UE_LOG(LogOceanWorldActor, Display, TEXT("Gallery: %d meshes on %d pages (%d tree close-ups)"), Meshes.Num(), TourStops.Num(), CloseUps);
}

void AProceduralOceanWorld::BuildPirateStops()
{
	TourStops.Reset();
	USkeletalMesh* Pirate = PlayerMesh.LoadSynchronous();
	if (!Pirate)
	{
		UE_LOG(LogOceanWorldActor, Error, TEXT("Pirate test: no %s (run -run=OceanWorld -PirateBlender)"), *PlayerMesh.ToString());
		return;
	}
	const FProcWorldGenerator& Gen = *Generator;
	float Yaw = 0.f;
	const FVector Spawn = Gen.FindSpawnPoint(Yaw);
	// Look the way the sunlight falls, so the pirates are lit from the front.
	float ViewYaw = Yaw + FProcWorldGenerator::SpawnViewYawOffset;
	for (TActorIterator<ADirectionalLight> It(GetWorld()); It; ++It)
	{
		const FVector LightDir = It->GetActorForwardVector().GetSafeNormal2D();
		if (!LightDir.IsNearlyZero())
		{
			ViewYaw = LightDir.Rotation().Yaw;
		}
		break;
	}
	const FVector Fwd = FRotator(0.f, ViewYaw, 0.f).Vector();
	const FVector Right = FRotator(0.f, ViewYaw + 90.f, 0.f).Vector();
	const FVector Center = Spawn + Fwd * 500.0;
	auto Ground = [&Gen](const FVector& P) { return FVector(P.X, P.Y, Gen.GetHeight(P.X, P.Y)); };
	static const TCHAR* Anims[3] = {
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/MM_Idle.MM_Idle"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Jog/MF_Unarmed_Jog_Fwd.MF_Unarmed_Jog_Fwd"),
		TEXT("/Game/Characters/Mannequins/Anims/Unarmed/Attack/MM_Attack_01.MM_Attack_01") };
	for (int32 i = 0; i < 3; ++i)
	{
		const FVector P = Ground(Center + Right * ((i - 1) * 150.0));
		USkeletalMeshComponent* C = NewObject<USkeletalMeshComponent>(this, NAME_None, RF_Transient);
		C->SetSkeletalMesh(Pirate);
		C->SetMobility(EComponentMobility::Movable);
		C->SetUsingAbsoluteLocation(true);
		C->SetUsingAbsoluteRotation(true);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetupAttachment(Root);
		// The mesh faces +Y; turn it to face back along the camera's view.
		C->SetWorldLocationAndRotation(P, FRotator(0.f, ViewYaw + 90.f, 0.f));
		C->RegisterComponent();
		if (UAnimationAsset* Anim = LoadObject<UAnimationAsset>(nullptr, Anims[i]))
		{
			C->PlayAnimation(Anim, true);
		}
		UPirateCreaseComponent* Creases = NewObject<UPirateCreaseComponent>(this, NAME_None, RF_Transient);
		Creases->RegisterComponent();
		Creases->Watch(C);
		WreckComponents.Add(C);
	}
	auto Look = [](const FVector& From, const FVector& To) { return (To - From).Rotation(); };
	const FVector Mid = Ground(Center) + FVector(0, 0, 100.0);
	const FVector Idle = Ground(Center - Right * 150.0);
	{
		const FVector Cam = Ground(Center - Fwd * 430.0) + FVector(0, 0, 150.0);
		TourStops.Add({ TEXT("P1_Pirates"), Cam, Look(Cam, Mid) });
	}
	{
		const FVector Head = Idle + FVector(0, 0, 165.0);
		const FVector Cam = Head - Fwd * 95.0 - Right * 35.0 + FVector(0, 0, 5.0);
		TourStops.Add({ TEXT("P2_PirateFace"), Cam, Look(Cam, Head) });
	}
	{
		const FVector Cam = Ground(Center - Right * 480.0 + Fwd * 60.0) + FVector(0, 0, 130.0);
		TourStops.Add({ TEXT("P3_PiratesSide"), Cam, Look(Cam, Mid) });
	}
	{
		const FVector Cam = Ground(Center + Fwd * 430.0) + FVector(0, 0, 160.0);
		TourStops.Add({ TEXT("P4_PiratesBack"), Cam, Look(Cam, Mid) });
	}
	{
		const FVector Body = Idle + FVector(0, 0, 105.0);
		const FVector Cam = Body - Fwd * 170.0 + Right * 60.0 + FVector(0, 0, 10.0);
		TourStops.Add({ TEXT("P5_PirateCloseUp"), Cam, Look(Cam, Body) });
	}
	// And the player, from the front.
	if (APawn* Player = GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr)
	{
		const FVector At = Player->GetActorLocation() + FVector(0, 0, 25.0);
		const FVector Face = Player->GetActorForwardVector().GetSafeNormal2D();
		const FVector Cam = At + Face * 260.0 + FVector(0, 0, 30.0);
		TourStops.Add({ TEXT("P6_Player"), Cam, Look(Cam, At) });
	}
	// The coat in the wind: the standing pirate from his left, three times (it moves between shots), then a storm.
	{
		const FVector Body = Idle + FVector(0, 0, 95.0);
		const FVector Cam = Body + Right * 260.0 - Fwd * 60.0 + FVector(0, 0, 20.0);
		FTourStop Wind = { TEXT("P7_CoatWind1"), Cam, Look(Cam, Body) };
		Wind.Weather = int32(EOceanWeather::Cloudy);
		TourStops.Add(Wind);
		TourStops.Add({ TEXT("P7_CoatWind2"), Cam, Look(Cam, Body) });
		TourStops.Add({ TEXT("P7_CoatWind3"), Cam, Look(Cam, Body) });
		FTourStop Gale = { TEXT("P8_CoatGale"), Cam, Look(Cam, Body) };
		Gale.Weather = int32(EOceanWeather::Overcast);
		TourStops.Add(Gale);
	}
	// The creases in his clothes: the runner close up, twice, and the one standing still, all without motion blur.
	{
		const FVector Run = Ground(Center) + FVector(0, 0, 108.0);
		const FVector Cam = Run - Fwd * 165.0 - Right * 75.0 + FVector(0, 0, 25.0);
		TourStops.Add({ TEXT("P9_Creases1"), Cam, Look(Cam, Run) });
		TourStops.Add({ TEXT("P9_Creases2"), Cam, Look(Cam, Run) });
		const FVector Stand = Idle + FVector(0, 0, 108.0);
		const FVector Cam2 = Stand - Fwd * 150.0 + Right * 45.0 + FVector(0, 0, 15.0);
		TourStops.Add({ TEXT("P9_CreasesStill"), Cam2, Look(Cam2, Stand) });
		const FVector Cam3 = Run + Fwd * 190.0 - Right * 70.0 + FVector(0, 0, 25.0);
		TourStops.Add({ TEXT("P9_CreasesBack"), Cam3, Look(Cam3, Run) });
		// His beard, close up from the front and the side, and the runner's.
		const FVector Chin = Idle + FVector(0, 0, 161.0);
		const FVector Cam4 = Chin - Fwd * 42.0 + Right * 8.0 + FVector(0, 0, 3.0);
		TourStops.Add({ TEXT("P10_Beard"), Cam4, Look(Cam4, Chin) });
		const FVector Cam5 = Chin - Fwd * 28.0 + Right * 36.0 + FVector(0, 0, 4.0);
		TourStops.Add({ TEXT("P10_BeardSide"), Cam5, Look(Cam5, Chin) });
		const FVector RunChin = Ground(Center) + Fwd * -10.0 + FVector(0, 0, 148.0);
		const FVector Cam6 = RunChin - Fwd * 75.0 - Right * 20.0;
		TourStops.Add({ TEXT("P10_BeardRun"), Cam6, Look(Cam6, RunChin) });
		// His hair and ponytail from behind, and his eyebrows.
		const FVector Nape = Idle + FVector(0, 0, 168.0);
		const FVector Cam7 = Nape + Fwd * 55.0 + Right * 18.0 + FVector(0, 0, 4.0);
		TourStops.Add({ TEXT("P10_Hair"), Cam7, Look(Cam7, Nape) });
		const FVector Brow = Idle + FVector(0, 0, 171.0);
		const FVector Cam8 = Brow - Fwd * 45.0 + Right * 4.0 - FVector(0, 0, 6.0);
		TourStops.Add({ TEXT("P10_Brows"), Cam8, Look(Cam8, Brow) });
		if (IConsoleVariable* Blur = IConsoleManager::Get().FindConsoleVariable(TEXT("r.MotionBlurQuality")))
		{
			Blur->Set(0, ECVF_SetByConsole);
		}
	}
	// The Character page's looks side by side (7 m to the right of the others), then the page itself.
	{
		auto MakeLook = [](bool bFemale, float Height, float Weight, float Muscle, float Beard, int32 Skin, int32 Hair, int32 Coat)
		{
			FPirateLook L;
			L.bFemale = bFemale;
			L.Height = Height;
			L.Weight = Weight;
			L.Muscle = Muscle;
			L.Beard = Beard;
			L.Skin = Skin;
			L.Hair = Hair;
			L.Coat = Coat;
			return L;
		};
		const FPirateLook Looks[] = {
			MakeLook(true, 0.4f, 0.45f, 0.1f, 0.f, 1, 4, 1),      // a woman: fair, blond, navy coat
			MakeLook(false, 0.55f, 1.f, 0.2f, 1.f, 2, 3, 3),      // heavy, ginger beard, green coat
			MakeLook(false, 0.9f, 0.f, 0.f, 0.4f, 0, 0, 2),       // tall and thin, short black beard, black coat
			FPirateLook(),                                        // as he was made
			MakeLook(false, 0.6f, 0.5f, 1.f, 0.12f, 5, 0, 4),     // strong, dark skin, stubble, purple coat
			MakeLook(true, 0.2f, 0.75f, 0.3f, 0.f, 4, 2, 5),      // a short, round woman: brown skin, chestnut hair, mustard coat
		};
		const FVector LookCenter = Center + Right * 700.0;
		for (int32 i = 0; i < UE_ARRAY_COUNT(Looks); ++i)
		{
			const FVector P = Ground(LookCenter + Right * ((i - 2.5) * 115.0));
			USkeletalMeshComponent* C = NewObject<USkeletalMeshComponent>(this, NAME_None, RF_Transient);
			C->SetSkeletalMesh(Pirate);
			C->SetMobility(EComponentMobility::Movable);
			C->SetUsingAbsoluteLocation(true);
			C->SetUsingAbsoluteRotation(true);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetupAttachment(Root);
			C->SetWorldLocationAndRotation(P, FRotator(0.f, ViewYaw + 90.f, 0.f));
			C->RegisterComponent();
			if (UAnimationAsset* Anim = LoadObject<UAnimationAsset>(nullptr, Anims[0]))
			{
				C->PlayAnimation(Anim, true);
			}
			UPirateCreaseComponent* Creases = NewObject<UPirateCreaseComponent>(this, NAME_None, RF_Transient);
			Creases->RegisterComponent();
			Creases->Watch(C);
			UPirateLookComponent* Dress = NewObject<UPirateLookComponent>(this, NAME_None, RF_Transient);
			Dress->RegisterComponent();
			Dress->Watch(C);
			Dress->SetLook(Looks[i], true);
			WreckComponents.Add(C);
		}
		const FVector Row = Ground(LookCenter) + FVector(0, 0, 95.0);
		const FVector Cam = Row - Fwd * 520.0 + FVector(0, 0, 30.0);
		TourStops.Add({ TEXT("P11_Looks"), Cam, Look(Cam, Row) });
		const FVector CamSide = Row - Fwd * 330.0 + Right * 330.0 + FVector(0, 0, 20.0);
		TourStops.Add({ TEXT("P11_LooksSide"), CamSide, Look(CamSide, Row) });
		// The first three faces close up.
		const FVector Faces = Ground(LookCenter + Right * (-1.5 * 115.0)) + FVector(0, 0, 160.0);
		const FVector CamFaces = Faces - Fwd * 190.0 + FVector(0, 0, 5.0);
		TourStops.Add({ TEXT("P11_LooksFaces"), CamFaces, Look(CamFaces, Faces) });
		const FVector Woman = Ground(LookCenter + Right * (-2.5 * 115.0)) + FVector(0, 0, 150.0);
		const FVector CamWoman = Woman - Fwd * 70.0 + Right * 20.0;
		TourStops.Add({ TEXT("P11_WomanFace"), CamWoman, Look(CamWoman, Woman) });
		// The other woman (brown skin) face on: no shadow where a man's beard grows.
		const FVector Woman2 = Ground(LookCenter + Right * (2.5 * 115.0)) + FVector(0, 0, 143.0);
		const FVector CamWoman2 = Woman2 - Fwd * 60.0 + FVector(0, 0, 4.0);
		TourStops.Add({ TEXT("P11_WomanFace2"), CamWoman2, Look(CamWoman2, Woman2) });
		// The menu's Character page, with the player dressed two ways (the screenshot keeps the menu).
		TourStops.Add({ TEXT("P12_CharacterPage"), FVector::ZeroVector, FRotator::ZeroRotator });
		TourStops.Add({ TEXT("P12_CharacterPage2"), FVector::ZeroVector, FRotator::ZeroRotator });
		// The player close up, dressed tall, heavy and strong: the belly from the front and from the side, and what their
		// own camera sees with its arm pulled in (backed against a wall, a rock or a tree). Placed when they come up.
		TourStops.Add({ TEXT("P13_PlayerBelly"), FVector(1.0, 0.0, 0.0), FRotator::ZeroRotator });
		TourStops.Add({ TEXT("P13_PlayerBellySide"), FVector(1.0, 0.0, 0.0), FRotator::ZeroRotator });
		TourStops.Add({ TEXT("P13_PlayerCamClose"), FVector(1.0, 0.0, 0.0), FRotator::ZeroRotator });
		TourStops.Add({ TEXT("P13_PlayerCamNear"), FVector(1.0, 0.0, 0.0), FRotator::ZeroRotator });
		TourStops.Add({ TEXT("P13_PlayerCamIn"), FVector(1.0, 0.0, 0.0), FRotator::ZeroRotator });
	}
	// -OceanWorldTourOnly=P9+P10: only the stops whose names start like one of these.
	FString Only;
	if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldTourOnly="), Only))
	{
		TArray<FString> Starts;
		Only.ParseIntoArray(Starts, TEXT("+"));
		TourStops.RemoveAll([&Starts](const FTourStop& S) { return !Starts.ContainsByPredicate([&S](const FString& P) { return S.Name.StartsWith(P); }); });
	}
	UE_LOG(LogOceanWorldActor, Display, TEXT("Pirate test: %d stops"), TourStops.Num());
}

void AProceduralOceanWorld::ProbeTourPixels(APlayerController* PC, const FString& StopName)
{
	// Test switch -OceanWorldProbe=Stop@X,Y+X,Y...: what is under these pixels (1600x900 screenshot) at that stop.
	FString Spec;
	if (!Generator || !FParse::Value(FCommandLine::Get(), TEXT("OceanWorldProbe="), Spec, false))
	{
		return;
	}
	FString Stop, Pixels;
	if (!Spec.Split(TEXT("@"), &Stop, &Pixels) || !StopName.StartsWith(Stop))
	{
		return;
	}
	const FProcWorldGenerator& Gen = *Generator;
	FIntPoint ViewSize(1600, 900);
	if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
	{
		ViewSize = GEngine->GameViewport->Viewport->GetSizeXY();
	}
	TArray<FString> List;
	Pixels.ParseIntoArray(List, TEXT("+"));
	for (const FString& Px : List)
	{
		FString Sx, Sy;
		if (!Px.Split(TEXT(","), &Sx, &Sy))
		{
			continue;
		}
		const FVector2D Screen(FCString::Atod(*Sx) * ViewSize.X / 1600.0, FCString::Atod(*Sy) * ViewSize.Y / 900.0);
		FVector Origin, Dir;
		if (!PC->DeprojectScreenPositionToWorld(Screen.X, Screen.Y, Origin, Dir))
		{
			continue;
		}
		FHitResult Hit;
		FCollisionQueryParams Params(TEXT("OceanProbe"), true);
		const bool bHit = GetWorld()->LineTraceSingleByChannel(Hit, Origin, Origin + Dir * 3000000.0, ECC_Visibility, Params);
		UE_LOG(LogOceanWorldActor, Display, TEXT("Probe %s (%s,%s): trace %s %s %s at %.0f m"), *StopName, *Sx, *Sy,
			bHit ? TEXT("hit") : TEXT("missed"), bHit && Hit.GetComponent() ? *Hit.GetComponent()->GetClass()->GetName() : TEXT("-"),
			bHit && Hit.GetActor() ? *Hit.GetActor()->GetName() : TEXT("-"), bHit ? Hit.Distance * 0.01 : 0.0);
		// Where the ray meets the ground itself (whether or not it has collision there).
		double T = 0.0, Prev = 0.0;
		bool bGround = false;
		for (T = 50.0; T < 3000000.0; T += FMath::Max(50.0, T * 0.002))
		{
			const FVector P = Origin + Dir * T;
			if (P.Z <= Gen.GetHeight(P.X, P.Y))
			{
				bGround = true;
				break;
			}
			Prev = T;
		}
		if (!bGround)
		{
			UE_LOG(LogOceanWorldActor, Display, TEXT("  ground: none along the ray"));
			continue;
		}
		for (int32 It = 0; It < 30; ++It)
		{
			const double Mid = (Prev + T) * 0.5;
			const FVector P = Origin + Dir * Mid;
			(P.Z <= Gen.GetHeight(P.X, P.Y) ? T : Prev) = Mid;
		}
		const FVector G = Origin + Dir * T;
		const FProcWorldSample Smp = Gen.Sample(G.X, G.Y);
		const double E = 100.0;
		const FVector Nrm = FVector(Gen.GetHeight(G.X - E, G.Y) - Gen.GetHeight(G.X + E, G.Y), Gen.GetHeight(G.X, G.Y - E) - Gen.GetHeight(G.X, G.Y + E), 2.0 * E).GetSafeNormal();
		const FProcGroundCover Cover = Gen.GetGroundCover(Smp, Nrm);
		int32 ChunkLevel = -1;
		bool bNanite = false;
		for (const TPair<uint64, FChunk>& Pair : Chunks)
		{
			const double Size = (2.0 * Gen.GetTerrainHalfSizeCm()) / double(1 << ProcWorldBuild::KeyLevel(Pair.Key));
			const double X0 = -Gen.GetTerrainHalfSizeCm() + ProcWorldBuild::KeyX(Pair.Key) * Size, Y0 = -Gen.GetTerrainHalfSizeCm() + ProcWorldBuild::KeyY(Pair.Key) * Size;
			if (Desired.Contains(Pair.Key) && G.X >= X0 && G.X < X0 + Size && G.Y >= Y0 && G.Y < Y0 + Size)
			{
				ChunkLevel = ProcWorldBuild::KeyLevel(Pair.Key);
				bNanite = Pair.Value.NaniteComp != nullptr;
			}
		}
		UE_LOG(LogOceanWorldActor, Display, TEXT("  ground at %.0f m: (%.1f, %.1f) height %.1f m, normal %s, rock %.2f snow %.2f, chunk level %d%s"),
			T * 0.01, G.X * 0.01, G.Y * 0.01, G.Z * 0.01, *Nrm.ToCompactString(), Cover.Rock, Cover.Snow, ChunkLevel, bNanite ? TEXT(" (Nanite)") : TEXT(""));
		// A height profile across the view (left to right) through that point, every 3 m over 240 m.
		const FVector Side = FVector::CrossProduct(FVector::UpVector, Dir).GetSafeNormal2D();
		FString Row;
		for (int32 k = -40; k <= 40; ++k)
		{
			const FVector Q = G + Side * (k * 300.0);
			Row += FString::Printf(TEXT("%.0f "), Gen.GetHeight(Q.X, Q.Y) * 0.01);
		}
		UE_LOG(LogOceanWorldActor, Display, TEXT("  across (3 m steps): %s"), *Row);
	}
}

void AProceduralOceanWorld::UpdateTour()
{
	if (TourIndex == -2)
	{
		TourIndex = -1;
		bGallery = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldGallery"));
		const bool bPirateTest = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldPirateTest"));
		bTourActive = bGallery || bPirateTest || FParse::Param(FCommandLine::Get(), TEXT("OceanWorldTour"));
		if (bPirateTest)
		{
			BuildPirateStops();
		}
		else if (bGallery)
		{
			BuildGalleryStops();
			if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldCloseUps")))
			{
				TourStops.RemoveAll([](const FTourStop& S) { return !S.Name.StartsWith(TEXT("L")) && !S.Name.StartsWith(TEXT("T")) && !S.Name.StartsWith(TEXT("V")) && !S.Name.StartsWith(TEXT("C")); });
			}
			// (-OceanWorldTourOnly=V+G00 here too: only the pages whose names start like one of these.)
			FString Only;
			if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldTourOnly="), Only))
			{
				TArray<FString> Starts;
				Only.ParseIntoArray(Starts, TEXT("+"));
				TourStops.RemoveAll([&Starts](const FTourStop& S) { return !Starts.ContainsByPredicate([&S](const FString& P) { return S.Name.StartsWith(P); }); });
			}
		}
		else if (bTourActive)
		{
			BuildTourStops();
			if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldMenuTest")))
			{
				TourStops.RemoveAll([](const FTourStop& S) { return !S.Location.IsZero(); });
			}
			if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldSnowTest")))
			{
				TourStops.RemoveAll([](const FTourStop& S) { return !S.Name.StartsWith(TEXT("03")) && !S.Name.StartsWith(TEXT("04")) && !S.Name.StartsWith(TEXT("05")); });
			}
			// -OceanWorldGrassTest: the start island, the lawn close up and the grassland (with the start view first, as always).
			if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldGrassTest")))
			{
				TourStops.RemoveAll([](const FTourStop& S) { return !S.Name.StartsWith(TEXT("01")) && !S.Name.StartsWith(TEXT("07")) && !S.Name.StartsWith(TEXT("08")); });
			}
			// -OceanWorldWeatherTest: the weather shots only.
			if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldWeatherTest")))
			{
				TourStops.RemoveAll([](const FTourStop& S) { return !S.Name.StartsWith(TEXT("W")); });
			}
			// -OceanWorldTourOnly=W0+W12+W13: only the stops whose names start like one of these.
			FString Only;
			if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldTourOnly="), Only))
			{
				TArray<FString> Starts;
				Only.ParseIntoArray(Starts, TEXT("+"));
				TourStops.RemoveAll([&Starts](const FTourStop& S) { return !Starts.ContainsByPredicate([&S](const FString& P) { return S.Name.StartsWith(P); }); });
			}
			// -OceanWorldNightTest: dusk and night at the start, then the menu and the debug screen.
			if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldNightTest")))
			{
				TourStops.RemoveAll([](const FTourStop& S) { return !S.Name.StartsWith(TEXT("17b")) && !S.Name.StartsWith(TEXT("17c")) && !S.Name.StartsWith(TEXT("18")) &&
					!S.Name.StartsWith(TEXT("21")); });
			}
		}
		TourPhaseStart = FPlatformTime::Seconds();
	}
	if (!bTourActive)
	{
		return;
	}
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC)
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	const double Elapsed = Now - TourPhaseStart;
	const FString Dir = FPaths::ProjectSavedDir() / (bGallery ? TEXT("Screenshots/OceanGallery") : TEXT("Screenshots/OceanTour"));

	// Wait for the world to stream in around the current view, let exposure and lighting settle, then shoot.
	// (A shot at another time of day waits longer: the eye takes a while to get used to the dark.)
	const double MinWait = TourIndex < 0 ? 20.0 : (bGallery ? 4.0 : (TourStops.IsValidIndex(TourIndex) && (TourStops[TourIndex].Hour >= 0.f || TourStops[TourIndex].Weather >= 0) ? 22.0 : 8.0));
	if (!bTourShotTaken)
	{
		// A minimized window has a tiny back buffer and the screenshot copy would fail: wait until it is back.
		if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
		{
			const FIntPoint ViewSize = GEngine->GameViewport->Viewport->GetSizeXY();
			if (ViewSize.X < 200 || ViewSize.Y < 200)
			{
				return;
			}
		}
		if ((Elapsed > MinWait && IsStreamingSettled()) || Elapsed > 60.0)
		{
			const FString Name = TourIndex < 0 ? FString(TEXT("00_PlayerStart")) : TourStops[TourIndex].Name;
			const bool bWithUI = TourIndex >= 0 && TourStops[TourIndex].Location.IsZero();
			FScreenshotRequest::RequestScreenshot(Dir / Name + TEXT(".png"), bWithUI, false);
			const FOceanWorldStats St = GetWorldStats();
			UE_LOG(LogOceanWorldActor, Display, TEXT("Tour screenshot %s after %.1fs (settled %d) at %s, terrain %d pieces (%d Nanite), %d plants, frame %.2f ms, gpu %.2f ms"), *Name, Elapsed,
				IsStreamingSettled() ? 1 : 0, *PC->PlayerCameraManager->GetCameraLocation().ToString(), St.TerrainChunks, St.NaniteChunks, St.Plants, TourFrameMs,
				FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0)));
			ProbeTourPixels(PC, Name);
			if (Name.StartsWith(TEXT("O")) && Weather && SkyCycle)
			{
				UE_LOG(LogOceanWorldActor, Display, TEXT("Tour %s sea: %s, %s; tide %.0f cm, surface under the camera %.0f cm, waves out at sea %.2f m, here %.2f m, swell %.2f m, moon x%.2f"),
					*Name, *SkyCycle->GetMoonText(), *SkyCycle->GetClockText(), Weather->GetTideZ(), Weather->GetSurfaceZ(), Weather->GetWaveHeightM(),
					Weather->GetLocalWaveHeightM(), Weather->GetSwellHeightM(), Weather->GetMoonWaveBoost());
			}
			bTourShotTaken = true;
			TourPhaseStart = Now;
		}
		return;
	}
	if (Elapsed < 1.5)
	{
		return;
	}
	++TourIndex;
	bTourShotTaken = false;
	TourPhaseStart = Now;
	if (!TourStops.IsValidIndex(TourIndex))
	{
		UE_LOG(LogOceanWorldActor, Display, TEXT("Screenshot tour finished"));
		bTourActive = false;
		PC->ConsoleCommand(TEXT("quit"));
		return;
	}
	if (!TourCamera)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		TourCamera = GetWorld()->SpawnActor<ACameraActor>(Params);
		TourCamera->GetCameraComponent()->SetFieldOfView(75.f);
		TourCamera->GetCameraComponent()->bConstrainAspectRatio = false;
		// Park the player while the camera is away (the ground under them unloads as the camera moves off).
		if (ACharacter* Char = Cast<ACharacter>(PC->GetPawn()))
		{
			Char->GetCharacterMovement()->DisableMovement();
			Char->GetCharacterMovement()->GravityScale = 0.f;
		}
	}
	// The UI stops: the three menu screens, then the debug screen (with a waypoint saved so its list shows one).
	const FString& StopName = TourStops[TourIndex].Name;
	bTourMap = false;
	if (StopName.StartsWith(TEXT("02i")) || StopName.StartsWith(TEXT("02j")))
	{
		// The player there, seen by their own camera.
		if (APawn* Pawn = PC->GetPawn())
		{
			Pawn->SetActorLocation(TourStops[TourIndex].Location, false, nullptr, ETeleportType::TeleportPhysics);
			PC->SetControlRotation(TourStops[TourIndex].Rotation);
			PC->SetViewTarget(Pawn);
			return;
		}
	}
	if (StopName.StartsWith(TEXT("P12_")))
	{
		// The Character page over the player, dressed for the shot (not saved).
		FPirateLook L;
		if (StopName == TEXT("P12_CharacterPage"))
		{
			L.bFemale = true;
			L.Height = 0.4f;
			L.Weight = 0.45f;
			L.Beard = 0.f;
			L.Skin = 1;
			L.Hair = 4;
			L.Coat = 1;
		}
		else
		{
			L.Height = 0.75f;
			L.Weight = 0.9f;
			L.Muscle = 0.5f;
			L.Beard = 0.15f;
			L.Skin = 4;
			L.Hair = 0;
			L.Coat = 2;
		}
		SetPlayerLook(L, false);
		if (!Menu || !Menu->IsOpen())
		{
			OpenMenu(false);
		}
		if (Menu)
		{
			Menu->ShowPage(EOceanMenuPage::Character);
		}
		TurnCharacterView(StopName == TEXT("P12_CharacterPage") ? 0.f : 35.f);
		return;
	}
	if (StopName == TEXT("P6_Player") && PC->GetPawn())
	{
		// The player where they stand now: the stops were made before they were put on the start beach.
		const FVector At = PC->GetPawn()->GetActorLocation() + FVector(0, 0, 10.0);
		TourStops[TourIndex].Location = At + PC->GetPawn()->GetActorForwardVector().GetSafeNormal2D() * 300.0 + FVector(0, 0, 30.0);
		TourStops[TourIndex].Rotation = (At - TourStops[TourIndex].Location).Rotation();
	}
	if (StopName.StartsWith(TEXT("P13_")) && PC->GetPawn())
	{
		APawn* Pawn = PC->GetPawn();
		FPirateLook L;
		L.Height = 1.f;
		L.Weight = 1.f;
		L.Muscle = 1.f;
		L.Hair = 4;
		SetPlayerLook(L, false);
		const FVector Fw = Pawn->GetActorForwardVector().GetSafeNormal2D();
		const FVector Rt = FVector::CrossProduct(FVector::UpVector, Fw);
		const ACharacter* Char = Cast<ACharacter>(Pawn);
		const double Feet = Pawn->GetActorLocation().Z - (Char ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0);
		const FVector Belly(Pawn->GetActorLocation().X, Pawn->GetActorLocation().Y, Feet + 125.0);
		if (StopName.StartsWith(TEXT("P13_PlayerBelly")))
		{
			const FVector Cam = StopName == TEXT("P13_PlayerBelly") ? Belly + Fw * 60.0 + FVector(0, 0, 10.0) : Belly + Rt * 60.0 + Fw * 25.0;
			TourStops[TourIndex].Location = Cam;
			TourStops[TourIndex].Rotation = (Belly - Cam).Rotation();
		}
		else if (USpringArmComponent* Arm = Pawn->FindComponentByClass<USpringArmComponent>())
		{
			// Their own camera, from behind, close (he should show), then with its arm all but gone (he should not).
			Arm->TargetArmLength = StopName == TEXT("P13_PlayerCamIn") ? 0.f : (StopName == TEXT("P13_PlayerCamNear") ? 30.f : 90.f);
			PC->SetControlRotation(FRotator(-12.f, Fw.Rotation().Yaw, 0.f));
			PC->SetViewTarget(Pawn);
			UE_LOG(LogOceanWorldActor, Display, TEXT("%s: arm at %s (pawn %s), length %.0f, socket %s, target %s, probe %.0f"), *StopName, *Arm->GetComponentLocation().ToString(),
				*Pawn->GetActorLocation().ToString(), Arm->TargetArmLength, *Arm->SocketOffset.ToString(), *Arm->TargetOffset.ToString(), Arm->ProbeSize);
			return;
		}
	}
	if (TourStops[TourIndex].Season >= 0.f && SkyCycle)
	{
		const float S = TourStops[TourIndex].Season;
		const int32 Index = FMath::Clamp(FMath::FloorToInt32(S), 0, OceanCalendar::NumSeasons - 1);
		SkyCycle->SetWorldDay(FMath::FloorToDouble(OceanCalendar::WorldDayAt(World.Seed, SkyCycle->GetDate().Year, EOceanSeason(Index), S - Index)) + SkyCycle->GetHour() / 24.0);
	}
	if (TourStops[TourIndex].Hour >= 0.f && SkyCycle)
	{
		SkyCycle->SetHour(TourStops[TourIndex].Hour);
	}
	if (TourStops[TourIndex].Weather >= 0 && Weather)
	{
		Weather->SetWeather(EOceanWeather(TourStops[TourIndex].Weather), true);
	}
	if (TourStops[TourIndex].WorldDay >= 0.0 && SkyCycle)
	{
		SkyCycle->SetWorldDay(TourStops[TourIndex].WorldDay);
		UE_LOG(LogOceanWorldActor, Display, TEXT("Tour %s: day %.3f, %s, %s, tide %s"), *StopName, TourStops[TourIndex].WorldDay, *SkyCycle->GetClockText(),
			*SkyCycle->GetMoonText(), *OceanMoon::TideText(SkyCycle->GetMoon()));
		// The moon shots look at the moon (a little above the horizon under it).
		if (StopName.StartsWith(TEXT("O5")) || StopName.StartsWith(TEXT("O6")))
		{
			FRotator R = SkyCycle->GetToMoon().Rotation();
			R.Pitch = FMath::Clamp(R.Pitch - 12.f, 4.f, 50.f);
			R.Roll = 0.f;
			TourStops[TourIndex].Rotation = R;
		}
	}
	if (GetRenderDistance() != (TourStops[TourIndex].RenderM > 0.f ? TourStops[TourIndex].RenderM : 10000.f))
	{
		SetRenderDistance(TourStops[TourIndex].RenderM > 0.f ? TourStops[TourIndex].RenderM : 10000.f, false);
	}
	if (StopName != TEXT("W18_Settings") && StopName != TEXT("S9_NewGame") && Menu && (StopName.StartsWith(TEXT("W")) || StopName.StartsWith(TEXT("S"))))
	{
		Menu->Close();
	}
	if (StopName == TEXT("S9_NewGame"))
	{
		PC->SetViewTarget(PC->GetPawn());
		OpenMenu(false);
		if (Menu)
		{
			Menu->ShowPage(EOceanMenuPage::NewGame);
		}
		return;
	}
	if (StopName == TEXT("S9b_Commands"))
	{
		PC->SetViewTarget(PC->GetPawn());
		// (This world is made an admin world for the shot, and the player one of its admins.)
		bAdminWorld = true;
		Admins.AddUnique(PlayerName);
		OpenCommandBox();
		if (CommandBox.IsValid())
		{
			for (const TCHAR* Line : { TEXT("/help"), TEXT("/set time noon"), TEXT("/set clear weather") })
			{
				CommandBox->AddLine(Line);
				TArray<FString> Said;
				RunCommand(Line, Said);
				for (const FString& S : Said)
				{
					CommandBox->AddLine(S.StartsWith(TEXT("!")) ? S.RightChop(1) : S, S.StartsWith(TEXT("!")));
				}
			}
			CommandBox->Open(TEXT("/set season early winter"));
		}
		return;
	}
	if (StopName == TEXT("W18_Settings"))
	{
		PC->SetViewTarget(PC->GetPawn());
		OpenMenu(false);
		if (Menu)
		{
			Menu->ShowPage(EOceanMenuPage::Settings);
			Menu->SetRenderEditOpen(true);
		}
		return;
	}
	// The captain's log only where a stop asks for it (the debug screen stop shows it itself).
	if (!StopName.StartsWith(TEXT("21")) && (TourStops[TourIndex].bLog != (DebugOverlay && DebugOverlay->IsShown())))
	{
		ToggleDebugOverlay();
	}
	// The map and the treasure, in the player's own view.
	if (StopName.StartsWith(TEXT("X")) && TourStops[TourIndex].Location.IsZero() && Generator.IsValid())
	{
		if (Menu)
		{
			Menu->Close();
		}
		bTourMap = true;
		EnsureMap();
		if (WorldMap)
		{
			const bool bWholeWorld = StopName == TEXT("X3_BigMapWorld") || StopName == TEXT("X3b_ChartForests");
			WorldMap->SetBig(StopName.StartsWith(TEXT("X2")) || bWholeWorld || StopName == TEXT("X6_TreasureMap"));
			WorldMap->SetZoomLevel(bWholeWorld ? UOceanWorldMap::NumZoomLevels() - 1 : (StopName == TEXT("X6_TreasureMap") ? 9 : (StopName == TEXT("X2b_ChartTemperature") ? 10 : 3)));
			WorldMap->SetLayer(StopName == TEXT("X2b_ChartTemperature") ? 1 : (StopName == TEXT("X3b_ChartForests") ? 2 : 0));
		}
		if (StopName.StartsWith(TEXT("X4")) || StopName.StartsWith(TEXT("X5")) || StopName.StartsWith(TEXT("X6")))
		{
			// The buried treasure nearest the start: stand a few steps from its X, looking at it.
			FOceanTreasureSite Site;
			FVector Start;
			FRotator StartView;
			GetPlayerPosition(Start, StartView);
			if (StopName == TEXT("X4b_TreasureHorizon"))
			{
				// The sky and the sea from the treasure island, out along the coast.
				PC->SetControlRotation(FRotator(-4.f, StartView.Yaw + 150.f, 0.f));
			}
			else if (StopName.StartsWith(TEXT("X4")) && OceanTreasure::FindNearest(*Generator, FVector::ZeroVector, Site))
			{
				UE_LOG(LogOceanWorldActor, Display, TEXT("Tour: the nearest treasure to the start is %.0f km away at %s"), Site.Location.Size2D() / 100000.0,
					*Generator->FormatLatLong(Site.Location.X, Site.Location.Y));
				const FVector Back = FRotator(0.f, Site.Yaw, 0.f).Vector() * 450.0;
				TeleportPlayer(Site.Location - Back, true);
				PC->SetControlRotation(FRotator(-30.f, Site.Yaw, 0.f));
				TreasureHunt->UpdateHunt(*Generator, Site.Location - Back, true, false, false, 0.f);
			}
			else if (StopName.StartsWith(TEXT("X5")) && OceanTreasure::FindNearest(*Generator, Start, Site))
			{
				// Dig it up (all at once), and look at the chest.
				TreasureHunt->UpdateHunt(*Generator, Site.Location, true, true, false, 10.f);
				PC->SetControlRotation(FRotator(-30.f, Site.Yaw, 0.f));
			}
		}
		PC->SetViewTarget(PC->GetPawn());
		return;
	}
	if (StopName.StartsWith(TEXT("17b")) || StopName.StartsWith(TEXT("17c")) || StopName.StartsWith(TEXT("W8")))
	{
		PC->SetViewTarget(PC->GetPawn());
		return;
	}
	if (StopName == TEXT("18_Menu"))
	{
		PC->SetViewTarget(PC->GetPawn());
		OpenMenu(false);
		return;
	}
	if (StopName == TEXT("19_MenuMain") && Menu)
	{
		Menu->ShowPage(EOceanMenuPage::Main); // (the voyage: the main menu is no longer a page of its own)
		return;
	}
	if (StopName == TEXT("20_MenuOtherGames") && Menu)
	{
		Menu->ShowPage(EOceanMenuPage::OtherGames);
		return;
	}
	if (StopName == TEXT("21_DebugScreen"))
	{
		if (Menu)
		{
			Menu->Close();
		}
		PC->SetViewTarget(PC->GetPawn());
		FVector Loc;
		FRotator View;
		if (GetPlayerPosition(Loc, View))
		{
			AddWaypoint(Loc + FVector(2500.0, 1800.0, 0.0), TEXT("Test spot"));
		}
		if (!DebugOverlay || !DebugOverlay->IsShown())
		{
			ToggleDebugOverlay();
		}
		// The message scrolls too: the tip shown at the start, a warning and a danger message.
		ShowMessage(FString::Printf(TEXT("Ahoy! World seed %d\nEsc menu   F12 captain's log\nF9 save this spot   F7 go to a saved spot"), World.Seed), EOceanMessage::Info, 30.f, 101);
		ShowMessage(TEXT("No waypoints yet: press F9 to save where you are."), EOceanMessage::Warning, 30.f, 102);
		ShowMessage(TEXT("Can't breathe! 3.2 s"), EOceanMessage::Danger, 30.f, 103);
		return;
	}
	if (StopName == TEXT("X7_Ships"))
	{
		// Sloop to galleon, bows to the right, a little apart (made for the shot only, and gone with the tour).
		const FRotator R = TourStops[TourIndex].Rotation;
		const FVector Fw = FRotator(0.f, R.Yaw, 0.f).Vector(), Rt = FRotator(0.f, R.Yaw + 90.f, 0.f).Vector();
		const FVector Mid = FVector(TourStops[TourIndex].Location.X, TourStops[TourIndex].Location.Y, 0.0) + Fw * 22000.0;
		for (int32 i = 0; i < int32(EOceanShipType::Count); ++i)
		{
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			const FVector At = Mid + Rt * ((i - 2) * 6500.0);
			if (AOceanShip* Ship = GetWorld()->SpawnActor<AOceanShip>(At, FRotator(0.f, R.Yaw + 90.f, 0.f), Params))
			{
				Ship->SetShipType(EOceanShipType(i));
			}
		}
	}
	if (StopName.StartsWith(TEXT("N")) && StartShipTourStop(PC, StopName))
	{
		return;
	}
	TourCamera->SetActorLocationAndRotation(TourStops[TourIndex].Location, TourStops[TourIndex].Rotation);
	PC->SetViewTarget(TourCamera);
}

// ----------------------------------------------------------------------------------------------------
// Terrain
// ----------------------------------------------------------------------------------------------------

int32 AProceduralOceanWorld::GetMaxLevel() const
{
	const double WorldM = Generator.IsValid() ? 2.0 * Generator->GetTerrainHalfSizeCm() * 0.01 : double(World.WorldSizeKm) * 1000.0;
	int32 Level = 0;
	while (Level < 22 && WorldM / double(1 << Level) > FinestChunkSizeM * 1.01)
	{
		++Level;
	}
	return Level;
}

bool AProceduralOceanWorld::ShouldHaveCollision(int32 Level) const
{
	// Nothing walks on the terrain in the editor preview, so it skips the collision building.
	return Level >= GetMaxLevel() - 1 && !IsEditorPreview();
}

void AProceduralOceanWorld::SelectNodes(int32 Level, int32 X, int32 Y, const FVector& View, double ViewAboveGround, TArray<uint64>& Out) const
{
	const double Half = Generator->GetTerrainHalfSizeCm();
	const double Size = (2.0 * Half) / double(1 << Level);
	const double MinX = -Half + X * Size, MinY = -Half + Y * Size;
	const double Dx = FMath::Max3(MinX - View.X, 0.0, View.X - (MinX + Size));
	const double Dy = FMath::Max3(MinY - View.Y, 0.0, View.Y - (MinY + Size));
	// An endless world or a planet is only built round the player.
	if (Generator->BuildsRoundPlayer() && Dx * Dx + Dy * Dy > FMath::Square(GenerationRadiusCm()))
	{
		return;
	}
	const double Dist = FMath::Sqrt(Dx * Dx + Dy * Dy + ViewAboveGround * ViewAboveGround);
	// (Further out than the factor alone: far mountains looked faceted. Sampling the land costs half what it did.)
	if (Level < GetMaxLevel() && Dist < DetailDistanceFactor * OceanWorldActor::CVarTerrainDetail.GetValueOnGameThread() * Size)
	{
		SelectNodes(Level + 1, X * 2, Y * 2, View, ViewAboveGround, Out);
		SelectNodes(Level + 1, X * 2 + 1, Y * 2, View, ViewAboveGround, Out);
		SelectNodes(Level + 1, X * 2, Y * 2 + 1, View, ViewAboveGround, Out);
		SelectNodes(Level + 1, X * 2 + 1, Y * 2 + 1, View, ViewAboveGround, Out);
	}
	else
	{
		Out.Add(MakeKey(Level, X, Y));
	}
}

UProceduralMeshComponent* AProceduralOceanWorld::AcquireMeshComponent()
{
	UProceduralMeshComponent* C = nullptr;
	while (MeshPool.Num() > 0 && !C)
	{
		C = MeshPool.Pop();
		if (!IsValid(C))
		{
			C = nullptr;
		}
	}
	if (!C)
	{
		C = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
		C->SetMobility(EComponentMobility::Movable);
		C->SetUsingAbsoluteLocation(true);
		C->SetUsingAbsoluteRotation(true);
		C->SetUsingAbsoluteScale(true);
		C->SetCanEverAffectNavigation(false);
		C->bAffectDistanceFieldLighting = false;
		// Procedural meshes have no Lumen surface cache, so ray-traced reflections that hit them come out black;
		// leaving them out of ray tracing lets those rays reach the sky (screen traces still reflect what's on screen).
		C->bVisibleInRayTracing = false;
		C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		C->bUseComplexAsSimpleCollision = true;
		C->SetupAttachment(Root);
		C->RegisterComponent();
	}
	LiveMeshes.Add(C);
	return C;
}

void AProceduralOceanWorld::ReleaseMeshComponent(UProceduralMeshComponent* Comp)
{
	if (!IsValid(Comp))
	{
		return;
	}
	Comp->ClearAllMeshSections();
	Comp->SetVisibility(false);
	LiveMeshes.Remove(Comp);
	MeshPool.Add(Comp);
}

UStaticMeshComponent* AProceduralOceanWorld::AcquireNaniteComponent()
{
	UStaticMeshComponent* C = nullptr;
	while (NanitePool.Num() > 0 && !C)
	{
		C = NanitePool.Pop();
		if (!IsValid(C))
		{
			C = nullptr;
		}
	}
	if (!C)
	{
		C = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
		C->SetMobility(EComponentMobility::Movable);
		C->SetUsingAbsoluteLocation(true);
		C->SetUsingAbsoluteRotation(true);
		C->SetUsingAbsoluteScale(true);
		C->SetCanEverAffectNavigation(false);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision); // the procedural mesh underneath does the colliding
		C->bAffectDistanceFieldLighting = false;
		C->bVisibleInRayTracing = false;
		C->SetupAttachment(Root);
		C->RegisterComponent();
	}
	LiveNanite.Add(C);
	return C;
}

void AProceduralOceanWorld::ReleaseNaniteComponent(UStaticMeshComponent* Comp)
{
	if (!IsValid(Comp))
	{
		return;
	}
	Comp->SetVisibility(false);
	Comp->SetStaticMesh(nullptr); // lets the chunk's mesh go
	LiveNanite.Remove(Comp);
	NanitePool.Add(Comp);
}

void AProceduralOceanWorld::ReleaseChunk(FChunk& Chunk)
{
	if (Chunk.Mesh)
	{
		ReleaseMeshComponent(Chunk.Mesh);
		Chunk.Mesh = nullptr;
	}
	if (Chunk.NaniteComp)
	{
		ReleaseNaniteComponent(Chunk.NaniteComp);
		Chunk.NaniteComp = nullptr;
	}
}

bool AProceduralOceanWorld::IsChunkVisible(const FChunk& Chunk)
{
	return Chunk.NaniteComp ? Chunk.NaniteComp->IsVisible() : (Chunk.Mesh && Chunk.Mesh->IsVisible());
}

void AProceduralOceanWorld::SetChunkVisible(FChunk& Chunk, bool bVisible)
{
	// Under a Nanite chunk the procedural mesh is never drawn (it is there for collision).
	if (Chunk.NaniteComp)
	{
		Chunk.NaniteComp->SetVisibility(bVisible);
		if (Chunk.Mesh && Chunk.Mesh->IsVisible())
		{
			Chunk.Mesh->SetVisibility(false);
		}
	}
	else if (Chunk.Mesh)
	{
		Chunk.Mesh->SetVisibility(bVisible);
	}
}

bool AProceduralOceanWorld::UseNaniteTerrain() const
{
	static const bool bOffByCommandLine = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldNoNanite"));
	return bNaniteTerrain && !bOffByCommandLine && OceanWorldActor::CVarNaniteTerrain.GetValueOnGameThread() != 0 && ProcNaniteTerrain::IsAvailable();
}

int32 AProceduralOceanWorld::ChunkResolutionFor(int32 Level) const
{
	// Nanite keeps far triangles cheap, so the chunks right around the camera get much finer grids.
	return UseNaniteTerrain() && Level >= GetMaxLevel() - 1 ? NearChunkResolution : ChunkResolution;
}

void AProceduralOceanWorld::ApplyChunk(uint64 Key, FProcTerrainChunkData& Data, bool bAsyncCollision)
{
	// Every chunk appears as a procedural mesh straight away; chunks near the camera are swapped for a Nanite build
	// of the same surface once that is ready (UpdateNaniteUpgrades), and the procedural mesh stays for collision.
	UMaterialInterface* Mat = TerrainMID ? static_cast<UMaterialInterface*>(TerrainMID) : TerrainMaterial.Get();
	FChunk& Chunk = Chunks.FindOrAdd(Key);
	ReleaseChunk(Chunk);
	UProceduralMeshComponent* C = AcquireMeshComponent();
	C->bUseAsyncCooking = bAsyncCollision;
	C->SetWorldLocation(Data.Origin);
	const TArray<FVector2D> NoUVs;
	C->CreateMeshSection(0, Data.Surface.Vertices, Data.Surface.Triangles, Data.Surface.Normals, Data.Surface.UVs, Data.Surface.UV1s, Data.Surface.UV2s, NoUVs,
		Data.Surface.Colors, Data.Surface.Tangents, Data.bWantsCollision);
	C->CreateMeshSection(1, Data.Skirt.Vertices, Data.Skirt.Triangles, Data.Skirt.Normals, Data.Skirt.UVs, Data.Skirt.UV1s, Data.Skirt.UV2s, NoUVs,
		Data.Skirt.Colors, Data.Skirt.Tangents, false);
	C->SetMaterial(0, Mat);
	C->SetMaterial(1, Mat);
	C->SetCollisionEnabled(Data.bWantsCollision ? ECollisionEnabled::QueryAndPhysics : ECollisionEnabled::NoCollision);
	C->SetVisibility(false); // shown once the chunks it replaces can go
	Chunk.Mesh = C;
	Chunk.bBuilt = true;
	Chunk.bHasCollision = Data.bWantsCollision;
	Chunk.Serial = NextChunkSerial++;
	Chunk.EdgeSignature = Data.EdgeSignature;
}

uint64 AProceduralOceanWorld::ComputeEdgeSignature(uint64 Key) const
{
	const int32 Level = KeyLevel(Key), X = KeyX(Key), Y = KeyY(Key);
	const int32 Count = 1 << Level;
	const double WorldCm = 2.0 * Generator->GetTerrainHalfSizeCm();
	const double OwnStep = (WorldCm / Count) / ChunkResolutionFor(Level);
	// How much coarser the chunk drawn over cell (Nx, Ny) of this level is, in this chunk's vertex spacings.
	auto CoarserStride = [&](int32 Nx, int32 Ny) -> uint64
	{
		if (Nx < 0 || Ny < 0 || Nx >= Count || Ny >= Count || Desired.Contains(MakeKey(Level, Nx, Ny)))
		{
			return 1;
		}
		// Coarser if one of its ancestors is drawn; otherwise finer, and the finer chunks adapt to this one.
		for (int32 L = Level - 1; L >= 0; --L)
		{
			const int32 Shift = Level - L;
			if (Desired.Contains(MakeKey(L, Nx >> Shift, Ny >> Shift)))
			{
				const double NeighbourStep = (WorldCm / double(1 << L)) / ChunkResolutionFor(L);
				return uint64(FMath::Clamp(FMath::RoundToInt32(NeighbourStep / OwnStep), 1, 255));
			}
		}
		return 1;
	};
	static const int32 SideX[4] = { -1, 1, 0, 0 };
	static const int32 SideY[4] = { 0, 0, -1, 1 };
	static const int32 CornerX[4] = { -1, 1, -1, 1 };
	static const int32 CornerY[4] = { -1, -1, 1, 1 };
	uint64 Signature = 0;
	for (int32 Side = 0; Side < 4; ++Side)
	{
		Signature |= CoarserStride(X + SideX[Side], Y + SideY[Side]) << (Side * 8);
	}
	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		Signature |= CoarserStride(X + CornerX[Corner], Y + CornerY[Corner]) << (32 + Corner * 8);
	}
	return Signature;
}

bool AProceduralOceanWorld::IsNaniteLevel(int32 Level) const
{
	return Level > GetMaxLevel() - NaniteTerrainLevels;
}

namespace OceanWorldActor
{
	/** The mesh arrays of a procedural mesh section (what the Nanite builder takes). */
	static void BuffersFromSection(const FProcMeshSection* Section, FProcMeshBuffers& Out)
	{
		Out.Reset();
		if (!Section)
		{
			return;
		}
		const int32 N = Section->ProcVertexBuffer.Num();
		Out.Vertices.Reserve(N);
		Out.Normals.Reserve(N);
		Out.Tangents.Reserve(N);
		Out.UVs.Reserve(N);
		Out.UV1s.Reserve(N);
		Out.UV2s.Reserve(N);
		Out.Colors.Reserve(N);
		for (const FProcMeshVertex& V : Section->ProcVertexBuffer)
		{
			Out.Vertices.Add(V.Position);
			Out.Normals.Add(V.Normal);
			Out.Tangents.Add(V.Tangent);
			Out.UVs.Add(V.UV0);
			Out.UV1s.Add(V.UV1);
			Out.UV2s.Add(V.UV2);
			Out.Colors.Add(V.Color);
		}
		Out.Triangles.Reserve(Section->ProcIndexBuffer.Num());
		for (uint32 I : Section->ProcIndexBuffer)
		{
			Out.Triangles.Add(int32(I));
		}
	}
}

void AProceduralOceanWorld::UpdateNaniteUpgrades(const FVector& View)
{
	using namespace OceanWorldActor;
	UMaterialInterface* Mat = TerrainMID ? static_cast<UMaterialInterface*>(TerrainMID) : TerrainMaterial.Get();

	// Swap in finished builds (a few a frame, while the frame has time).
	int32 Swapped = 0;
	for (auto It = PendingNanite.CreateIterator(); It; ++It)
	{
		if (!It->Value.Task.IsCompleted())
		{
			continue;
		}
		if (Swapped > 0 && !HasStreamingTime())
		{
			break;
		}
		TSharedPtr<FProcNaniteChunk> Built = It->Value.Task.GetResult();
		const uint32 Serial = It->Value.Serial;
		const uint64 Key = It->Key;
		It.RemoveCurrent();
		FChunk* Chunk = Chunks.Find(Key);
		if (!Built.IsValid() || !Chunk || Chunk->Serial != Serial || !Chunk->Mesh || Chunk->NaniteComp)
		{
			continue;
		}
		UStaticMesh* NaniteMesh = ProcNaniteTerrain::CreateMesh(this, *Built, Mat);
		if (!NaniteMesh)
		{
			continue;
		}
		UStaticMeshComponent* S = AcquireNaniteComponent();
		S->SetWorldLocation(Chunk->Mesh->GetComponentLocation());
		S->SetStaticMesh(NaniteMesh);
		S->SetMaterial(0, Mat);
		const bool bWasVisible = Chunk->Mesh->IsVisible();
		Chunk->NaniteComp = S;
		SetChunkVisible(*Chunk, bWasVisible);
		if (!Chunk->bHasCollision)
		{
			// Nothing left for the procedural mesh to do.
			ReleaseMeshComponent(Chunk->Mesh);
			Chunk->Mesh = nullptr;
		}
		++Swapped;
	}

	// Start builds for the nearest chunks that should be Nanite and aren't yet.
	// Few at a time and at the lowest priority: each build keeps several cores busy, and the terrain and plants
	// streaming in must not wait behind them.
	constexpr int32 MaxNaniteTasks = 2;
	if (PendingNanite.Num() >= MaxNaniteTasks)
	{
		return;
	}
	const double Half = Generator->GetTerrainHalfSizeCm();
	TArray<TPair<double, uint64>> Candidates;
	for (const TPair<uint64, FChunk>& Pair : Chunks)
	{
		const int32 Level = KeyLevel(Pair.Key);
		if (!IsNaniteLevel(Level) || !Pair.Value.bBuilt || !Pair.Value.Mesh || Pair.Value.NaniteComp || PendingNanite.Contains(Pair.Key) || !Desired.Contains(Pair.Key))
		{
			continue;
		}
		const double Size = (2.0 * Half) / double(1 << Level);
		const FVector2D Center(-Half + (KeyX(Pair.Key) + 0.5) * Size, -Half + (KeyY(Pair.Key) + 0.5) * Size);
		Candidates.Add({ FVector2D::Distance(Center, FVector2D(View)) - Size * 0.5, Pair.Key });
	}
	Candidates.Sort([](const TPair<double, uint64>& A, const TPair<double, uint64>& B) { return A.Key < B.Key; });
	for (const TPair<double, uint64>& Cand : Candidates)
	{
		if (PendingNanite.Num() >= MaxNaniteTasks)
		{
			break;
		}
		const FChunk& Chunk = Chunks[Cand.Value];
		TSharedPtr<FProcMeshBuffers> Surface = MakeShared<FProcMeshBuffers>();
		TSharedPtr<FProcMeshBuffers> Skirt = MakeShared<FProcMeshBuffers>();
		BuffersFromSection(Chunk.Mesh->GetProcMeshSection(0), *Surface);
		BuffersFromSection(Chunk.Mesh->GetProcMeshSection(1), *Skirt);
		if (Surface->Vertices.Num() == 0)
		{
			continue;
		}
		FPendingNanite& P = PendingNanite.Add(Cand.Value);
		P.Serial = Chunk.Serial;
		P.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Surface, Skirt]()
		{
			const double T0 = FPlatformTime::Seconds();
			TSharedPtr<FProcNaniteChunk> Out = ProcNaniteTerrain::Build(*Surface, *Skirt);
			GChunkNaniteUs += int64((FPlatformTime::Seconds() - T0) * 1e6);
			++GNaniteBuilds;
			return Out;
		}, UE::Tasks::ETaskPriority::BackgroundLow);
	}
}

void AProceduralOceanWorld::UpdateTerrain(const FVector& View, bool bSynchronous)
{
	const FProcWorldGenerator& Gen = *Generator;
	const double Ground = Gen.GetHeight(View.X, View.Y);
	const double Above = FMath::Max(0.0, View.Z - Ground);

	TArray<uint64> Selected;
	SelectNodes(0, 0, 0, View, Above, Selected);
	Desired.Reset();
	Desired.Append(Selected);

	// Now and then, how long chunks take to build.
	{
		using namespace OceanWorldActor;
		const int32 Builds = GChunkBuilds.load();
		if (Builds - GChunkBuildsLogged >= 200)
		{
			GChunkBuildsLogged = Builds;
			UE_LOG(LogOceanWorldActor, Display, TEXT("Terrain chunks built: %d, average %.1f ms sampling; %d Nanite upgrades, average %.1f ms"), Builds,
				GChunkSampleUs.load() / 1000.0 / Builds, GNaniteBuilds.load(), GChunkNaniteUs.load() / 1000.0 / FMath::Max(1, GNaniteBuilds.load()));
		}
	}
	// Collect finished background builds.
	for (auto It = PendingChunks.CreateIterator(); It; ++It)
	{
		if (It->Value.IsCompleted())
		{
			TSharedPtr<FProcTerrainChunkData> Result = It->Value.GetResult();
			if (Result.IsValid() && Result->GenerationId == GenerationId && Desired.Contains(It->Key))
			{
				ReadyChunks.Add(Result);
			}
			It.RemoveCurrent();
		}
	}

	// Missing chunks, nearest first.
	TSet<uint64> ReadyKeys;
	for (const TSharedPtr<FProcTerrainChunkData>& R : ReadyChunks)
	{
		ReadyKeys.Add(R->Key);
	}
	TArray<uint64> Missing;
	TMap<uint64, uint64> Signatures;
	for (uint64 Key : Selected)
	{
		const FChunk* C = Chunks.Find(Key);
		// Rebuilt when it needs collision now, or its neighbours changed level (its edges must match theirs).
		const uint64 Signature = ComputeEdgeSignature(Key);
		Signatures.Add(Key, Signature);
		const bool bNeedsRebuild = C && C->bBuilt && (ShouldHaveCollision(KeyLevel(Key)) != C->bHasCollision || C->EdgeSignature != Signature);
		if ((!C || !C->bBuilt || bNeedsRebuild) && !PendingChunks.Contains(Key) && !ReadyKeys.Contains(Key))
		{
			Missing.Add(Key);
		}
	}
	const double Half = Gen.GetTerrainHalfSizeCm();
	auto NodeDist = [&](uint64 Key)
	{
		const double Size = (2.0 * Half) / double(1 << KeyLevel(Key));
		const FVector2D Center(-Half + (KeyX(Key) + 0.5) * Size, -Half + (KeyY(Key) + 0.5) * Size);
		return FVector2D::Distance(Center, FVector2D(View)) - Size * 0.5;
	};
	Missing.Sort([&](uint64 A, uint64 B) { return NodeDist(A) < NodeDist(B); });

	if (bSynchronous && Missing.Num() > 0)
	{
		TArray<FProcTerrainChunkData> Built;
		Built.SetNum(Missing.Num());
		// Everything read from the actor (and its console variables, which are game-thread only) is gathered
		// here, before the worker threads start.
		TArray<int32> Resolutions;
		TArray<bool> Collisions;
		for (uint64 Key : Missing)
		{
			Resolutions.Add(ChunkResolutionFor(KeyLevel(Key)));
			Collisions.Add(ShouldHaveCollision(KeyLevel(Key)));
		}
		const double TSync0 = FPlatformTime::Seconds();
		ParallelFor(Missing.Num(), [&](int32 i)
		{
			BuildTerrainChunk(Gen, Missing[i], Resolutions[i], Collisions[i], Built[i], Signatures.FindRef(Missing[i]));
		});
		const double TSync1 = FPlatformTime::Seconds();
		for (int32 i = 0; i < Missing.Num(); ++i)
		{
			// (Only the ground right round the view needs its collision before the next frame: the rest is cooked in the
			// background, which took most of the time here.)
			ApplyChunk(Missing[i], Built[i], NodeDist(Missing[i]) > 30000.0);
		}
		UE_LOG(LogOceanWorldActor, Display, TEXT("Terrain built at once: %d chunks, %.2f s to work out, %.2f s to hand over"), Missing.Num(), TSync1 - TSync0, FPlatformTime::Seconds() - TSync1);
		Missing.Reset();
	}
	for (uint64 Key : Missing)
	{
		if (PendingChunks.Num() >= OceanWorldActor::MaxTerrainTasks)
		{
			break;
		}
		TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> GenPtr = Generator;
		const bool bCollision = ShouldHaveCollision(KeyLevel(Key));
		const uint32 Gid = GenerationId;
		const int32 Res = ChunkResolutionFor(KeyLevel(Key));
		const uint64 Signature = Signatures.FindRef(Key);
		PendingChunks.Add(Key, UE::Tasks::Launch(UE_SOURCE_LOCATION, [GenPtr, Key, Res, bCollision, Gid, Signature]()
		{
			TSharedPtr<FProcTerrainChunkData> Data = MakeShared<FProcTerrainChunkData>();
			Data->GenerationId = Gid;
			const double T0 = FPlatformTime::Seconds();
			BuildTerrainChunk(*GenPtr, Key, Res, bCollision, *Data, Signature);
			OceanWorldActor::GChunkSampleUs += int64((FPlatformTime::Seconds() - T0) * 1e6);
			++OceanWorldActor::GChunkBuilds;
			return Data;
		}, OceanWorldActor::TaskPriority()));
	}

	// Hand finished chunks to the renderer, nearest first, a few per frame (and only while the frame has time).
	ReadyChunks.Sort([&](const TSharedPtr<FProcTerrainChunkData>& A, const TSharedPtr<FProcTerrainChunkData>& B) { return NodeDist(A->Key) < NodeDist(B->Key); });
	const int32 Budget = bSynchronous ? ReadyChunks.Num() : MaxChunkUploadsPerFrame;
	for (int32 i = 0; i < Budget && ReadyChunks.Num() > 0 && (bSynchronous || i == 0 || HasStreamingTime()); ++i)
	{
		TSharedPtr<FProcTerrainChunkData> Data = ReadyChunks[0];
		ReadyChunks.RemoveAt(0, EAllowShrinking::No);
		if (Desired.Contains(Data->Key))
		{
			ApplyChunk(Data->Key, *Data, true);
		}
	}

	// Retire chunks that are no longer wanted once everything replacing them is ready, and only show a
	// wanted chunk once nothing it overlaps is still on screen (no gaps, no double surfaces).
	TSet<uint64> UnbuiltAncestors;
	for (uint64 Key : Desired)
	{
		const FChunk* C = Chunks.Find(Key);
		if (!C || !C->bBuilt)
		{
			for (uint64 K = Key;; K = ParentKey(K))
			{
				bool bAlready = false;
				UnbuiltAncestors.Add(K, &bAlready);
				if (bAlready || KeyLevel(K) == 0)
				{
					break;
				}
			}
		}
	}
	TArray<uint64> ToRemove;
	for (const TPair<uint64, FChunk>& Pair : Chunks)
	{
		if (Desired.Contains(Pair.Key))
		{
			continue;
		}
		bool bFoundCover = false;
		bool bRemovable = false;
		for (uint64 K = Pair.Key;; K = ParentKey(K))
		{
			if (Desired.Contains(K))
			{
				const FChunk* Cover = Chunks.Find(K);
				bFoundCover = true;
				bRemovable = Cover && Cover->bBuilt;
				break;
			}
			if (KeyLevel(K) == 0)
			{
				break;
			}
		}
		if (!bFoundCover)
		{
			bRemovable = !UnbuiltAncestors.Contains(Pair.Key);
		}
		if (bRemovable || !Pair.Value.bBuilt)
		{
			ToRemove.Add(Pair.Key);
		}
	}
	for (uint64 Key : ToRemove)
	{
		ReleaseChunk(Chunks[Key]);
		Chunks.Remove(Key);
	}

	TSet<uint64> Remaining;
	TSet<uint64> RemainingAncestors;
	for (const TPair<uint64, FChunk>& Pair : Chunks)
	{
		if (!Desired.Contains(Pair.Key))
		{
			Remaining.Add(Pair.Key);
			for (uint64 K = Pair.Key;; K = ParentKey(K))
			{
				RemainingAncestors.Add(K);
				if (KeyLevel(K) == 0)
				{
					break;
				}
			}
		}
	}
	for (TPair<uint64, FChunk>& Pair : Chunks)
	{
		if (!Pair.Value.Mesh && !Pair.Value.NaniteComp)
		{
			continue;
		}
		bool bVisible = true;
		if (Desired.Contains(Pair.Key))
		{
			if (RemainingAncestors.Contains(Pair.Key))
			{
				bVisible = false; // finer chunks it replaces are still showing
			}
			else
			{
				for (uint64 K = ParentKey(Pair.Key); KeyLevel(Pair.Key) > 0; K = ParentKey(K))
				{
					if (Remaining.Contains(K))
					{
						bVisible = false; // a coarser chunk covering it is still showing
						break;
					}
					if (KeyLevel(K) == 0)
					{
						break;
					}
				}
			}
		}
		// Past the render distance it is built but not drawn.
		if (bVisible && NodeDist(Pair.Key) > RenderDistanceCm())
		{
			bVisible = false;
		}
		if (IsChunkVisible(Pair.Value) != bVisible)
		{
			SetChunkVisible(Pair.Value, bVisible);
		}
	}
}

// ----------------------------------------------------------------------------------------------------
// Caves
// ----------------------------------------------------------------------------------------------------

void AProceduralOceanWorld::UpdateCaves(const FVector& View)
{
	const FProcWorldGenerator& Gen = *Generator;
	const double Range = FMath::Min(CaveViewDistanceM * 100.0, RenderDistanceCm());

	// Finished builds.
	for (auto It = PendingCaves.CreateIterator(); It; ++It)
	{
		if (!It->Value.IsCompleted())
		{
			continue;
		}
		TSharedPtr<FProcCaveBuildResult> R = It->Value.GetResult();
		It.RemoveCurrent();
		if (!R.IsValid() || R->GenerationId != GenerationId || FVector::Dist2D(R->Origin, View) > Range * 1.2)
		{
			continue;
		}
		FCave& Cave = Caves.FindOrAdd(R->Cell);
		if (R->bValid)
		{
			UProceduralMeshComponent* M = NewObject<UProceduralMeshComponent>(this, NAME_None, RF_Transient);
			M->SetMobility(EComponentMobility::Movable);
			M->SetUsingAbsoluteLocation(true);
			M->SetUsingAbsoluteRotation(true);
			M->SetUsingAbsoluteScale(true);
			M->SetCanEverAffectNavigation(false);
			M->bVisibleInRayTracing = false;
			M->bUseAsyncCooking = true;
			M->bUseComplexAsSimpleCollision = true;
			M->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
			M->SetupAttachment(Root);
			M->SetWorldLocation(R->Origin);
			M->RegisterComponent();
			M->CreateMeshSection(0, R->Mesh.Vertices, R->Mesh.Triangles, R->Mesh.Normals, R->Mesh.UVs, R->Mesh.Colors, R->Mesh.Tangents, !IsEditorPreview());
			M->SetMaterial(0, CaveMaterial);
			Cave.Mesh = M;
			CaveComponents.Add(M);
			if (CaveGlowPlant && R->GlowPlants.Num() > 0)
			{
				UHierarchicalInstancedStaticMeshComponent* G = NewObject<UHierarchicalInstancedStaticMeshComponent>(this, NAME_None, RF_Transient);
				G->SetStaticMesh(CaveGlowPlant);
				G->SetMobility(EComponentMobility::Movable);
				G->SetUsingAbsoluteLocation(true);
				G->SetCollisionEnabled(ECollisionEnabled::NoCollision);
				G->SetCanEverAffectNavigation(false);
				G->SetCastShadow(false);
				G->SetupAttachment(Root);
				G->SetWorldLocation(R->Origin);
				G->RegisterComponent();
				G->AddInstances(R->GlowPlants, false, true);
				Cave.Glow = G;
				CaveComponents.Add(G);
			}
		}
	}

	if (FVector::Dist(View, LastCaveView) < 3000.0)
	{
		return;
	}
	LastCaveView = View;

	TArray<FProcCaveSite> Sites;
	Gen.GetCaveSites(FVector2D(View.X - Range, View.Y - Range), FVector2D(View.X + Range, View.Y + Range), Sites);
	TSet<FIntPoint> Wanted;
	Sites.Sort([&](const FProcCaveSite& A, const FProcCaveSite& B) { return FVector::DistSquared(A.Location, View) < FVector::DistSquared(B.Location, View); });
	for (const FProcCaveSite& Site : Sites)
	{
		if (FVector::Dist2D(Site.Location, View) > Range)
		{
			continue;
		}
		Wanted.Add(Site.Cell);
		if (Caves.Contains(Site.Cell) || PendingCaves.Contains(Site.Cell) || PendingCaves.Num() >= OceanWorldActor::MaxCaveTasks)
		{
			continue;
		}
		TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> GenPtr = Generator;
		const uint32 Gid = GenerationId;
		PendingCaves.Add(Site.Cell, UE::Tasks::Launch(UE_SOURCE_LOCATION, [GenPtr, Site, Gid]()
		{
			TSharedPtr<FProcCaveBuildResult> R = MakeShared<FProcCaveBuildResult>();
			R->GenerationId = Gid;
			BuildCave(*GenPtr, Site, *R);
			return R;
		}, OceanWorldActor::TaskPriority()));
		LastCaveView = FVector(1e30); // keep launching next frame until all wanted are queued
	}

	for (auto It = Caves.CreateIterator(); It; ++It)
	{
		if (Wanted.Contains(It->Key))
		{
			continue;
		}
		const FVector Loc = It->Value.Mesh ? It->Value.Mesh->GetComponentLocation() : FVector(1e30);
		if (FVector::Dist2D(Loc, View) > Range * 1.15)
		{
			if (It->Value.Mesh)
			{
				CaveComponents.Remove(It->Value.Mesh);
				It->Value.Mesh->DestroyComponent();
			}
			if (It->Value.Glow)
			{
				CaveComponents.Remove(It->Value.Glow);
				It->Value.Glow->DestroyComponent();
			}
			It.RemoveCurrent();
		}
	}
}

// ----------------------------------------------------------------------------------------------------
// Shipwrecks
// ----------------------------------------------------------------------------------------------------

void AProceduralOceanWorld::UpdateWrecks(const FVector& View)
{
	if (UpdateShipwrecks(View))
	{
		return;
	}
	if (WreckMeshes.Num() == 0 || FVector::Dist(View, LastWreckView) < 3000.0)
	{
		return;
	}
	LastWreckView = View;
	const FProcWorldGenerator& Gen = *Generator;
	const double Range = FMath::Min(WreckViewDistanceM * 100.0, RenderDistanceCm());
	TArray<FProcWreckSite> Sites;
	Gen.GetWreckSites(FVector2D(View.X - Range, View.Y - Range), FVector2D(View.X + Range, View.Y + Range), Sites);
	TSet<FIntPoint> Wanted;
	for (const FProcWreckSite& Site : Sites)
	{
		if (FVector::Dist2D(Site.Location, View) > Range)
		{
			continue;
		}
		Wanted.Add(Site.Cell);
		if (Wrecks.Contains(Site.Cell))
		{
			continue;
		}
		UStaticMesh* Mesh = WreckMeshes[Site.Seed % uint32(WreckMeshes.Num())];
		if (!Mesh)
		{
			continue;
		}
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this, NAME_None, RF_Transient);
		C->SetStaticMesh(Mesh);
		C->SetMobility(EComponentMobility::Movable);
		C->SetUsingAbsoluteLocation(true);
		C->SetUsingAbsoluteRotation(true);
		C->SetUsingAbsoluteScale(true);
		C->SetCanEverAffectNavigation(false);
		C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		if (IsEditorPreview())
		{
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		C->SetupAttachment(Root);
		C->SetWorldLocationAndRotation(Site.Location, Site.Rotation);
		C->SetWorldScale3D(FVector(Site.Scale));
		C->RegisterComponent();
		Wrecks.Add(Site.Cell, C);
		WreckComponents.Add(C);
	}
	for (auto It = Wrecks.CreateIterator(); It; ++It)
	{
		if (Wanted.Contains(It->Key))
		{
			continue;
		}
		UStaticMeshComponent* C = It->Value;
		if (!IsValid(C) || FVector::Dist2D(C->GetComponentLocation(), View) > Range * 1.15)
		{
			if (IsValid(C))
			{
				WreckComponents.Remove(C);
				C->DestroyComponent();
			}
			It.RemoveCurrent();
		}
	}
}

// ----------------------------------------------------------------------------------------------------
// Ships at sea: at anchor off the coasts (the same ones in the same places every time) and under sail round the player
// ----------------------------------------------------------------------------------------------------

namespace
{
	const double ShipCellCm = 250000.0; // a ship at anchor in some of these 2.5 km squares
	const FIntPoint HomeAnchorage(MAX_int32, MAX_int32); // the ship anchored off the start

	uint32 ShipHash(uint32 A, uint32 B, uint32 C)
	{
		uint32 H = (A * 0x9E3779B1u) ^ ((B + 0x7F4A7C15u) * 0x85EBCA77u) ^ ((C + 0x165667B1u) * 0xC2B2AE3Du);
		H ^= H >> 15;
		H *= 0x2C1B3C6Du;
		H ^= H >> 12;
		H *= 0x297A2D39u;
		H ^= H >> 15;
		return H;
	}
	double ShipUnit(uint32 H)
	{
		return double(H & 0xFFFFFFu) / double(0x1000000u);
	}
	/** Sloops and schooners are common, galleons rare. */
	uint8 PickShipType(double U)
	{
		static const double Share[] = { 0.30, 0.25, 0.20, 0.15, 0.10 };
		for (uint8 i = 0; i < 5; ++i)
		{
			if (U < Share[i])
			{
				return i;
			}
			U -= Share[i];
		}
		return 4;
	}
	/** "north-east" and so on (X is north, Y east). */
	const TCHAR* ShipCompassName(const FVector& From, const FVector& To)
	{
		static const TCHAR* Names[] = { TEXT("north"), TEXT("north-east"), TEXT("east"), TEXT("south-east"), TEXT("south"), TEXT("south-west"), TEXT("west"), TEXT("north-west") };
		const double Deg = FMath::RadiansToDegrees(FMath::Atan2(To.Y - From.Y, To.X - From.X));
		return Names[(FMath::RoundToInt(Deg / 45.0) % 8 + 8) % 8];
	}
}

bool AProceduralOceanWorld::ShipFits(const FVector& At, double Yaw, uint8 Type, double ExtraDepthCm) const
{
	const FOceanShipSpec& S = OceanShips::Spec(EOceanShipType(Type));
	// (With a metre to spare, so she still floats at low water.)
	const double Need = -(S.DraftM * 100.0 + ExtraDepthCm + 100.0);
	const FVector Fw = FRotator(0.0, Yaw, 0.0).Vector(), Rt = FRotator(0.0, Yaw + 90.0, 0.0).Vector();
	// Her length and the bowsprit, and a little room all round.
	const double HalfL = S.LengthM * 50.0 + 1200.0, HalfB = S.BeamM * 50.0 + 600.0;
	for (int32 i = -2; i <= 2; ++i)
	{
		for (int32 j = -1; j <= 1; ++j)
		{
			const FVector P = At + Fw * (HalfL * i * 0.5) + Rt * (HalfB * j);
			if (Generator->GetHeight(P.X, P.Y) > Need)
			{
				return false;
			}
		}
	}
	return true;
}

const AProceduralOceanWorld::FShipAnchorage& AProceduralOceanWorld::GetAnchorage(const FIntPoint& Cell)
{
	if (const FShipAnchorage* Known = Anchorages.Find(Cell))
	{
		return *Known;
	}
	FShipAnchorage A;
	const uint32 H0 = ShipHash(ShipSeed, uint32(Cell.X), uint32(Cell.Y));
	if (ShipUnit(H0) < AnchoredShipChance)
	{
		A.Type = PickShipType(ShipUnit(ShipHash(H0, 1u, 2u)));
		for (int32 Try = 0; Try < 10 && !A.bShip; ++Try)
		{
			const uint32 H = ShipHash(H0, 17u + uint32(Try), 3u);
			const FVector P((Cell.X + 0.05 + 0.9 * ShipUnit(H)) * ShipCellCm, (Cell.Y + 0.05 + 0.9 * ShipUnit(ShipHash(H, 5u, 6u))) * ShipCellCm, 0.0);
			const double Yaw = 360.0 * ShipUnit(ShipHash(H, 7u, 8u));
			if (!ShipFits(P, Yaw, A.Type, 200.0))
			{
				continue;
			}
			// Off a coast, in its lee: land within 800 m, but not within 120 m.
			bool bLand = false, bTooClose = false;
			for (int32 d = 0; d < 12 && !bTooClose; ++d)
			{
				const FVector Dir = FRotator(0.0, d * 30.0, 0.0).Vector();
				for (const double R : { 12000.0, 30000.0, 55000.0, 80000.0 })
				{
					if (Generator->GetHeight(P.X + Dir.X * R, P.Y + Dir.Y * R) > 0.0)
					{
						bLand = true;
						bTooClose = bTooClose || R < 13000.0;
						break;
					}
				}
			}
			if (bLand && !bTooClose)
			{
				A.bShip = true;
				A.Location = P;
				A.Yaw = float(Yaw);
			}
		}
	}
	return Anchorages.Add(Cell, A);
}

void AProceduralOceanWorld::FloatShip(AOceanShip* Ship, const FVector& At, double Yaw, double Heel, bool bWaves) const
{
	// (She rides the waves herself, with her own weight and damping, and heels to the wind: see OceanSailing.cpp.)
	Ship->Drive(At, Yaw, Heel, Weather, bWaves);
}

void AProceduralOceanWorld::DestroySeaShips()
{
	for (const TPair<FIntPoint, TWeakObjectPtr<AOceanShip>>& It : AnchoredShips)
	{
		if (It.Value.IsValid())
		{
			It.Value->Destroy();
		}
	}
	for (const FSailingShip& S : SailingShips)
	{
		if (S.Ship.IsValid())
		{
			S.Ship->Destroy();
		}
	}
	AnchoredShips.Empty();
	SailingShips.Empty();
	Anchorages.Empty();
	ForgetPlayerShip();
	LastShipView = FVector(1e30);
	bShipsStarted = false;
	SailSpawns = 0;
}

void AProceduralOceanWorld::UpdateShips(const FVector& View, float DeltaSeconds)
{
	UWorld* W = GetWorld();
	if (!Generator.IsValid() || !W || !W->IsGameWorld())
	{
		return;
	}
	const double Now = W->GetTimeSeconds();
	const double Range = ShipViewDistanceM * 100.0;
	FActorSpawnParameters Params;
	Params.ObjectFlags |= RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	if (!bShipsStarted)
	{
		bShipsStarted = true;
		float SpawnYaw = 0.f;
		const FVector Spawn = Generator->FindSpawnPoint(SpawnYaw);
		ShipSeed = ShipHash(uint32(int64(Spawn.X)), uint32(int64(Spawn.Y)), 0x5A11u);
		NextSailSpawn = Now + 1.0;
		// A brigantine (or, where the water is too shallow for her, a sloop) at anchor off the start, side on to the shore.
		FShipAnchorage Home;
		for (const uint8 Type : { uint8(EOceanShipType::Brigantine), uint8(EOceanShipType::Sloop) })
		{
			for (double R = 15000.0; R <= 200000.0 && !Home.bShip; R += 5000.0)
			{
				for (int32 d = 0; d < 36 && !Home.bShip; ++d)
				{
					const double Ang = d * 10.0 + SpawnYaw;
					const FVector P = FVector(Spawn.X, Spawn.Y, 0.0) + FRotator(0.0, Ang, 0.0).Vector() * R;
					if (ShipFits(P, Ang + 90.0, Type, 200.0))
					{
						Home.bShip = true;
						Home.Location = P;
						Home.Yaw = float(Ang + 90.0);
						Home.Type = Type;
					}
				}
			}
			if (Home.bShip)
			{
				break;
			}
		}
		Anchorages.Add(HomeAnchorage, Home);
	}

	// At anchor: the ones in reach, looked over every 200 m the player goes.
	if (FVector::Dist2D(View, LastShipView) > 20000.0)
	{
		LastShipView = View;
		TSet<FIntPoint> Wanted;
		auto Want = [&](const FIntPoint& Cell)
		{
			const FShipAnchorage A = GetAnchorage(Cell);
			const double Dist = FVector::Dist2D(A.Location, View);
			TWeakObjectPtr<AOceanShip>* Live = AnchoredShips.Find(Cell);
			if (!A.bShip || Dist > Range * ((Live && Live->IsValid()) ? 1.15 : 1.0))
			{
				return;
			}
			Wanted.Add(Cell);
			if ((!Live || !Live->IsValid()) && !IsShipSpotTaken(A.Location))
			{
				if (AOceanShip* Ship = W->SpawnActor<AOceanShip>(A.Location, FRotator(0.0, A.Yaw, 0.0), Params))
				{
					Ship->SetShipType(EOceanShipType(A.Type), true); // (at anchor, her sails furled)
					AnchoredShips.Add(Cell, Ship);
				}
			}
		};
		Want(HomeAnchorage);
		const int32 X0 = FMath::FloorToInt32((View.X - Range) / ShipCellCm), X1 = FMath::FloorToInt32((View.X + Range) / ShipCellCm);
		const int32 Y0 = FMath::FloorToInt32((View.Y - Range) / ShipCellCm), Y1 = FMath::FloorToInt32((View.Y + Range) / ShipCellCm);
		for (int32 x = X0; x <= X1; ++x)
		{
			for (int32 y = Y0; y <= Y1; ++y)
			{
				Want(FIntPoint(x, y));
			}
		}
		for (auto It = AnchoredShips.CreateIterator(); It; ++It)
		{
			if (!Wanted.Contains(It->Key) || !It->Value.IsValid())
			{
				if (It->Value.IsValid())
				{
					It->Value->Destroy();
				}
				It.RemoveCurrent();
			}
		}
	}
	// Riding at anchor: swinging a little round her cable, and up and down with the waves.
	for (const TPair<FIntPoint, TWeakObjectPtr<AOceanShip>>& It : AnchoredShips)
	{
		const FShipAnchorage* A = Anchorages.Find(It.Key);
		if (A && It.Value.IsValid())
		{
			const double Swing = 6.0 * FMath::Sin(Now * 0.03 + double((uint32(It.Key.X) * 13u + uint32(It.Key.Y) * 7u) % 100u));
			FloatShip(It.Value.Get(), A->Location, A->Yaw + Swing, 0.0, FVector::Dist2D(A->Location, View) < 250000.0);
		}
	}

	// Under sail: lost astern past the edge of sight, and new ones out on open water.
	SailingShips.RemoveAll([&](const FSailingShip& S)
	{
		if (S.Ship.IsValid() && FVector::Dist2D(S.Location, View) <= Range * 1.2)
		{
			return false;
		}
		if (S.Ship.IsValid())
		{
			S.Ship->Destroy();
		}
		return true;
	});
	// Clear water this far ahead of her, deep enough to sail.
	auto ClearAhead = [this](const FVector& From, double Yaw, double Dist, uint8 Type)
	{
		const double Need = -(OceanShips::Spec(EOceanShipType(Type)).DraftM * 100.0 + 400.0);
		const FVector Dir = FRotator(0.0, Yaw, 0.0).Vector();
		for (double D = 5000.0; D <= Dist; D += 5000.0)
		{
			const FVector P = From + Dir * D;
			if (Generator->GetHeight(P.X, P.Y) > Need)
			{
				return false;
			}
		}
		return true;
	};
	if (SailingShips.Num() < MaxSailingShips && Now >= NextSailSpawn)
	{
		NextSailSpawn = Now + 3.0;
		// The first few start in sight; the rest come in from out by the edge of it.
		const bool bOpening = SailSpawns < MaxSailingShips;
		for (int32 Try = 0; Try < 12; ++Try)
		{
			const double R = FMath::FRandRange(bOpening ? 0.2 : 0.75, 0.95) * Range;
			const FVector P = FVector(View.X, View.Y, 0.0) + FRotator(0.0, FMath::FRandRange(0.0, 360.0), 0.0).Vector() * R;
			const uint8 Type = PickShipType(FMath::FRand());
			if (!ShipFits(P, 0.0, Type, 800.0) || !ShipFits(P, 90.0, Type, 800.0))
			{
				continue;
			}
			const double Yaw0 = FMath::FRandRange(0.0, 360.0);
			double Yaw = -1.0;
			for (int32 k = 0; k < 8 && Yaw < 0.0; ++k)
			{
				if (ClearAhead(P, Yaw0 + k * 45.0, 60000.0, Type))
				{
					Yaw = FMath::Fmod(Yaw0 + k * 45.0, 360.0);
				}
			}
			if (Yaw < 0.0)
			{
				continue;
			}
			if (AOceanShip* Ship = W->SpawnActor<AOceanShip>(P, FRotator(0.0, Yaw, 0.0), Params))
			{
				Ship->SetShipType(EOceanShipType(Type));
				FSailingShip S;
				S.Ship = Ship;
				S.Location = P;
				S.Yaw = S.WantYaw = Yaw;
				// Cruising, not racing: about half her best speed (knots to cm/s).
				S.Speed = Ship->GetSpec().TopSpeedKnots * 51.44 * FMath::FRandRange(0.45, 0.65);
				S.NextLook = Now;
				S.NextWander = Now + FMath::FRandRange(30.0, 80.0);
				SailingShips.Add(S);
				++SailSpawns;
			}
			break;
		}
	}
	for (FSailingShip& S : SailingShips)
	{
		AOceanShip* Ship = S.Ship.Get();
		const FOceanShipSpec& Spec = Ship->GetSpec();
		const uint8 Type = uint8(Ship->GetShipType());
		if (Now >= S.NextLook)
		{
			// A look ahead for land, half a minute's sailing (and never less than 300 m): bear away from it in good time.
			S.NextLook = Now + 1.0;
			const double Look = FMath::Max(S.Speed * 30.0, 30000.0);
			if (!ClearAhead(S.Location, S.WantYaw, Look, Type))
			{
				bool bFound = false;
				for (int32 k = 1; k <= 9 && !bFound; ++k)
				{
					for (const double Side : { 1.0, -1.0 })
					{
						const double Y = S.Yaw + Side * k * 20.0;
						if (ClearAhead(S.Location, Y, Look, Type))
						{
							S.WantYaw = Y;
							bFound = true;
							break;
						}
					}
				}
				if (!bFound)
				{
					S.WantYaw = S.Yaw + 180.0;
				}
			}
			else if (Now >= S.NextWander)
			{
				// Now and then a new course, a little off the old one.
				S.NextWander = Now + FMath::FRandRange(40.0, 100.0);
				const double Y = S.Yaw + FMath::FRandRange(-40.0, 40.0);
				if (ClearAhead(S.Location, Y, Look, Type))
				{
					S.WantYaw = Y;
				}
			}
		}
		const double Diff = FMath::FindDeltaAngleDegrees(S.Yaw, S.WantYaw);
		const double Turn = Spec.TurnDegPerSec * 0.6 * DeltaSeconds;
		S.Yaw = FMath::UnwindDegrees(S.Yaw + FMath::Clamp(Diff, -Turn, Turn));
		S.WantYaw = S.Yaw + FMath::FindDeltaAngleDegrees(S.Yaw, S.WantYaw);
		// Slower coming round, and as the wind serves (she leans to it, and in the turn, by herself).
		const double Slow = FMath::Lerp(1.0, 0.6, FMath::Min(FMath::Abs(Diff) / 90.0, 1.0));
		S.Location += FRotator(0.0, S.Yaw, 0.0).Vector() * (S.Speed * Slow * OceanSailing::CruiseShare(Spec, Weather, S.Yaw) * DeltaSeconds);
		FloatShip(Ship, S.Location, S.Yaw, 0.0, FVector::Dist2D(S.Location, View) < 250000.0);
	}
	UpdatePlayerShip(View, DeltaSeconds);
}

// ----------------------------------------------------------------------------------------------------
// Sand and snow kicked up underfoot
// ----------------------------------------------------------------------------------------------------

void AProceduralOceanWorld::UpdateFootKick(float DeltaSeconds)
{
	constexpr int32 PoolSize = 360; // grains of each kind in flight at most
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	const UCharacterMovementComponent* Move = Char ? Char->GetCharacterMovement() : nullptr;
	if (!KickMesh[0])
	{
		UStaticMesh* Grain = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
		UMaterialInterface* Paint = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		if (!Grain || !Paint)
		{
			return;
		}
		const FLinearColor Colors[2] = { FLinearColor(0.72f, 0.60f, 0.40f), FLinearColor(0.93f, 0.95f, 0.98f) };
		for (int32 k = 0; k < 2; ++k)
		{
			UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(this, NAME_None, RF_Transient);
			C->SetStaticMesh(Grain);
			UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Paint, this);
			M->SetVectorParameterValue(TEXT("Color"), Colors[k]);
			C->SetMaterial(0, M);
			C->SetMobility(EComponentMobility::Movable);
			C->SetUsingAbsoluteLocation(true);
			C->SetUsingAbsoluteRotation(true);
			C->SetUsingAbsoluteScale(true);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetCanEverAffectNavigation(false);
			C->SetCastShadow(false);
			C->SetupAttachment(Root);
			C->RegisterComponent();
			TArray<FTransform> Hidden;
			Hidden.Init(FTransform(FQuat::Identity, FVector(0.0, 0.0, -1e6), FVector::ZeroVector), PoolSize);
			C->AddInstances(Hidden, false, true);
			KickMesh[k] = C;
		}
	}

	// What is underfoot, a few times a second: only the ground itself (not a ship's deck), and only out of the water.
	if (Char && Move && Generator.IsValid())
	{
		const double Now = FPlatformTime::Seconds();
		const double HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
		const FVector Feet = Char->GetActorLocation() - FVector(0.0, 0.0, HalfHeight);
		const bool bOnGround = Move->MovementMode == MOVE_Walking && Move->CurrentFloor.IsWalkableFloor() && Move->CurrentFloor.HitResult.GetActor() == this;
		if (Now - KickSampleTime > 0.12)
		{
			KickSampleTime = Now;
			KickSand = KickSnow = 0.f;
			const double Sea = Weather ? double(Weather->GetSurfaceAt(Feet.X, Feet.Y)) : 0.0;
			if (bOnGround && Feet.Z > Sea + 8.0)
			{
				const FProcWorldSample Smp = Generator->Sample(Feet.X, Feet.Y);
				const FProcGroundCover G = Generator->GetGroundCover(Smp, Generator->GetNormal(Feet.X, Feet.Y));
				KickSand = G.Sand;
				KickSnow = G.Snow;
			}
		}
		const FVector Vel = Char->GetVelocity();
		const double Speed = Vel.Size2D();
		const FVector Fwd = Speed > 1.0 ? FVector(Vel.X, Vel.Y, 0.0) / Speed : Char->GetActorForwardVector();
		const FVector Right(-Fwd.Y, Fwd.X, 0.0);
		auto Kick = [&](int32 Kind, const FVector& At, int32 Count, double Burst)
		{
			for (int32 i = 0; i < Count && KickGrains[Kind].Num() < PoolSize; ++i)
			{
				FKickGrain Gr;
				Gr.P = At + FVector(FMath::FRandRange(-6.0, 6.0), FMath::FRandRange(-6.0, 6.0), 2.0);
				const double Back = Burst > 0.0 ? 0.0 : FMath::FRandRange(40.0, 120.0) * (0.6 + Speed / 500.0);
				const FVector Out = Burst > 0.0 ? FRotator(0.0, FMath::FRandRange(0.0, 360.0), 0.0).Vector() * FMath::FRandRange(60.0, 160.0) * Burst : FVector::ZeroVector;
				Gr.V = -Fwd * Back + Right * FMath::FRandRange(-45.0, 45.0) + Out + FVector(0.0, 0.0, FMath::FRandRange(70.0, 190.0) * (Burst > 0.0 ? 0.8 : 1.0));
				// (Snow is lighter and fluffier: bigger flakes that hang in the air longer.)
				Gr.Life = Kind == 0 ? FMath::FRandRange(0.45f, 0.9f) : FMath::FRandRange(0.7f, 1.4f);
				Gr.Size = Kind == 0 ? FMath::FRandRange(0.9f, 1.9f) : FMath::FRandRange(1.4f, 3.0f);
				Gr.FloorZ = float(At.Z - 1.0);
				KickGrains[Kind].Add(Gr);
			}
		};
		// A step every stride: a little spray behind the foot coming off the ground, more running.
		if (bOnGround && Speed > 60.0 && (KickSand > 0.3f || KickSnow > 0.3f))
		{
			KickStride += float(Speed * DeltaSeconds);
			const float Step = float(70.0 + Speed * 0.12);
			if (KickStride > Step)
			{
				KickStride = 0.f;
				KickFoot ^= 1;
				const FVector Foot = Feet + Right * (KickFoot ? 11.0 : -11.0) - Fwd * 8.0;
				const int32 Count = FMath::RoundToInt32(6.0 + Speed / 45.0);
				if (KickSand > 0.3f)
				{
					Kick(0, Foot, FMath::RoundToInt32(Count * KickSand), 0.0);
				}
				if (KickSnow > 0.3f)
				{
					Kick(1, Foot, FMath::RoundToInt32(Count * KickSnow), 0.0);
				}
			}
		}
		// Landing from a jump or a fall: a ring of it.
		const bool bFalling = Move->MovementMode == MOVE_Falling;
		if (bKickWasFalling && bOnGround)
		{
			if (KickSand > 0.3f)
			{
				Kick(0, Feet, 24, 1.0);
			}
			if (KickSnow > 0.3f)
			{
				Kick(1, Feet, 24, 1.0);
			}
		}
		bKickWasFalling = bFalling;
	}

	// Flying, falling, settling and gone (sand drops quickly, snow drifts).
	for (int32 k = 0; k < 2; ++k)
	{
		TArray<FKickGrain>& Grains = KickGrains[k];
		if (Grains.Num() == 0 && KickMesh[k]->PerInstanceSMData.Num() > 0 && KickMesh[k]->PerInstanceSMData[0].Transform.GetOrigin().Z < -1e5)
		{
			continue; // (nothing in flight, and the pool already hidden)
		}
		const float Gravity = k == 0 ? 980.f : 420.f;
		const float Drag = k == 0 ? 1.2f : 3.5f;
		for (int32 i = Grains.Num() - 1; i >= 0; --i)
		{
			FKickGrain& Gr = Grains[i];
			Gr.Age += DeltaSeconds;
			if (Gr.Age >= Gr.Life)
			{
				Grains.RemoveAtSwap(i);
				continue;
			}
			Gr.V *= FMath::Exp(-Drag * DeltaSeconds);
			Gr.V.Z -= Gravity * DeltaSeconds;
			Gr.P += Gr.V * DeltaSeconds;
			if (Gr.P.Z < Gr.FloorZ)
			{
				Gr.P.Z = Gr.FloorZ;
				Gr.V = FVector::ZeroVector;
			}
		}
		TArray<FTransform> Xf;
		Xf.Reserve(PoolSize);
		for (const FKickGrain& Gr : Grains)
		{
			const float Fade = 1.f - FMath::Square(Gr.Age / Gr.Life);
			Xf.Add(FTransform(FQuat::Identity, Gr.P, FVector(Gr.Size * 0.01f * Fade)));
		}
		while (Xf.Num() < PoolSize)
		{
			Xf.Add(FTransform(FQuat::Identity, FVector(0.0, 0.0, -1e6), FVector::ZeroVector));
		}
		KickMesh[k]->BatchUpdateInstancesTransforms(0, Xf, true, true, true);
	}
}

// ----------------------------------------------------------------------------------------------------
// Foliage
// ----------------------------------------------------------------------------------------------------

void AProceduralOceanWorld::KeepCameraOutOfCrowns(float DeltaSeconds)
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	USpringArmComponent* Arm = Pawn ? Pawn->FindComponentByClass<USpringArmComponent>() : nullptr;
	if (!Arm)
	{
		return;
	}
	if (!FMath::IsNearlyEqual(Arm->TargetArmLength, CrownArmSet, 0.5f))
	{
		CrownArmFull = Arm->TargetArmLength; // its own length (or someone else has just changed it)
	}

	// The trees within reach, looked up now and then: an egg round each one's leaves, going by the size of its model.
	const FVector At = Pawn->GetActorLocation();
	const double Now = FPlatformTime::Seconds();
	if (Now - NearCrownsTime > 0.5 || FVector::DistSquared2D(At, NearCrownsAt) > FMath::Square(200.0))
	{
		NearCrownsTime = Now;
		NearCrownsAt = At;
		NearCrowns.Reset();
		const double Range = 1400.0;
		static const TPair<const TCHAR*, float> Kinds[] = { // where the leaves begin, as a fraction of the tree's height
			{ TEXT("Oak"), 0.28f }, { TEXT("Maple"), 0.27f }, { TEXT("Birch"), 0.22f }, { TEXT("Beech"), 0.23f }, { TEXT("Willow"), 0.34f }, { TEXT("Poplar"), 0.08f },
			{ TEXT("Cypress"), 0.04f }, { TEXT("Acacia"), 0.58f }, { TEXT("Pine"), 0.42f }, { TEXT("Spruce"), 0.04f }, { TEXT("Fir"), 0.04f }, { TEXT("Cedar"), 0.24f } };
		for (const TPair<FFoliageCellKey, TArray<UInstancedStaticMeshComponent*>>& Cell : FoliageCells)
		{
			if (!Foliage.IsValidIndex(Cell.Key.Type) || !HasRoots(Foliage[Cell.Key.Type]))
			{
				continue;
			}
			const double Cs = FoliageCellCm(Cell.Key.Type);
			const FBox2D Square(FVector2D(Cell.Key.Cell.X * Cs, Cell.Key.Cell.Y * Cs), FVector2D((Cell.Key.Cell.X + 1) * Cs, (Cell.Key.Cell.Y + 1) * Cs));
			if (Square.ComputeSquaredDistanceToPoint(FVector2D(At)) > Range * Range)
			{
				continue;
			}
			for (const UInstancedStaticMeshComponent* C : Cell.Value)
			{
				const UStaticMesh* Mesh = IsValid(C) ? C->GetStaticMesh() : nullptr;
				float Leaves = -1.f;
				for (const TPair<const TCHAR*, float>& Kind : Kinds)
				{
					Leaves = Mesh && Mesh->GetName().Contains(Kind.Key) ? Kind.Value : Leaves;
				}
				if (Leaves < 0.f)
				{
					continue; // bare, a palm or a sapling
				}
				const FBox Box = Mesh->GetBoundingBox();
				const double Wide = (Box.GetExtent().X + Box.GetExtent().Y) * 0.5 * 0.88;
				for (const FInstancedStaticMeshInstanceData& I : C->PerInstanceSMData)
				{
					const FVector Foot = C->GetComponentLocation() + I.Transform.GetOrigin();
					if (FVector::DistSquared2D(Foot, At) < Range * Range)
					{
						const FVector S = I.Transform.GetScaleVector();
						const double Tall = Box.Max.Z * S.Z;
						NearCrowns.Add({ Foot + FVector(0, 0, Tall * (1.0 + Leaves) * 0.5), FVector(Wide * (S.X + S.Y) * 0.5, Wide * (S.X + S.Y) * 0.5, Tall * (1.0 - Leaves) * 0.5) });
					}
				}
			}
		}
	}

	// How far back along the arm the first leaves are. (Never mind a tree whose leaves the player is standing in.)
	const FVector From = Arm->GetComponentLocation() + Arm->TargetOffset;
	const FVector Back = -PC->GetControlRotation().Vector();
	double Clear = CrownArmFull;
	for (const FCrown& Crown : NearCrowns)
	{
		const FVector O = (From - Crown.Center) / Crown.Radii, D = Back / Crown.Radii;
		const double A = D.SizeSquared(), B = FVector::DotProduct(O, D), K = O.SizeSquared() - 1.0;
		const double Disc = B * B - A * K;
		if (K > 0.0 && B < 0.0 && Disc > 0.0)
		{
			Clear = FMath::Min(Clear, (-B - FMath::Sqrt(Disc)) / A - 25.0);
		}
	}
	const float Want = FMath::Clamp(float(Clear), FMath::Min(130.f, CrownArmFull), CrownArmFull);
	const float Length = FMath::FInterpTo(Arm->TargetArmLength, Want, DeltaSeconds, Want < Arm->TargetArmLength ? 12.f : 3.5f);
	Arm->TargetArmLength = FMath::IsNearlyEqual(Length, Want, 1.f) ? Want : Length;
	CrownArmSet = Arm->TargetArmLength;
}

void AProceduralOceanWorld::HidePlayerFromInsideCamera()
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	USkeletalMeshComponent* Body = Char ? Char->GetMesh() : nullptr;
	if (!Body || !PC->PlayerCameraManager)
	{
		return;
	}
	bool bHide = false;
	if (PC->GetViewTarget() == Char)
	{
		// Where the camera is in his own space (cm as modelled: his size on the Character page divides out; he faces
		// +Y, the origin between his feet). Inside an upright oval round him, as wide as his arms and as deep as his
		// belly and coat tails plus the camera's near clip, he would be cut open; a little further out he shows again.
		const FVector C = Body->GetComponentTransform().InverseTransformPosition(PC->PlayerCameraManager->GetCameraLocation());
		const double Oval = FMath::Square(C.X / 46.0) + FMath::Square(C.Y / 34.0);
		const bool bTall = C.Z > -12.0 && C.Z < 205.0;
		bHide = bTall && Oval < (bPlayerHiddenFromCamera ? 1.25 : 1.0);
	}
	if (bHide == bPlayerHiddenFromCamera)
	{
		return;
	}
	bPlayerHiddenFromCamera = bHide;
	// Only from the player's own view (the Character page and other cameras still see him), keeping his shadow.
	TArray<USceneComponent*> Parts;
	Body->GetChildrenComponents(true, Parts);
	Parts.Add(Body);
	for (USceneComponent* Part : Parts)
	{
		if (UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(Part))
		{
			Prim->SetCastHiddenShadow(true);
			Prim->SetOwnerNoSee(bHide);
		}
	}
}

bool AProceduralOceanWorld::HasRoots(const FProcFoliageType& Type) const
{
	// (A species' row goes by its species: its models may not be in yet.)
	if (!Type.Species.IsEmpty())
	{
		const FPlantSpecies* Sp = Type.Child == EProcFoliageChild::None ? ProcPlantSpecies::Find(Type.Species) : nullptr;
		return Sp && Sp->IsTree();
	}
	return Type.Meshes.Num() > 0 && Type.Meshes[0] && Type.Meshes[0]->GetName().StartsWith(TEXT("SM_OW_Tree_"));
}

int32 AProceduralOceanWorld::FoliageMotionDistance(const FProcFoliageType& Type) const
{
	// (The species table's undergrowth is very many small plants: they sway only near by.)
	const FPlantSpecies* Sp = Type.Species.IsEmpty() ? nullptr : ProcPlantSpecies::Find(Type.Species);
	const int32 Most = HasRoots(Type) ? 9000 : (!Sp ? 25000 : (Sp->IsBush() ? 7000 : 4000));
	return FMath::Min(int32(FoliageReachCm(Type)), Most);
}

namespace OceanTreeLook
{
	/** Trees nearer the player than this (cell middle) show their leaves coming and going leaf by leaf. */
	constexpr double NearCm = 40000.0;
	/** ...and move this far out: past their cell. */
	constexpr int32 NearMotionCm = 60000;
}

float AProceduralOceanWorld::TreeLeafState(const FProcFoliageType& Type) const
{
	if (!SkyCycle || !GetWorld() || !GetWorld()->IsGameWorld() || (Type.TreeLife != EProcTreeLife::Deciduous && Type.TreeLife != EProcTreeLife::Fruit))
	{
		return 1.f;
	}
	const FOceanNature& N = SkyCycle->GetNature();
	float State = N.LeafOut;
	if (Type.TreeLife == EProcTreeLife::Fruit)
	{
		// (Blossom comes before the leaves, and fruit hangs on after them.)
		State = FMath::Max3(State, N.Blossom, N.FruitOnTree);
	}
	return State;
}

void AProceduralOceanWorld::ApplyTreeLook(int32 TypeIndex, const FVector2D& CellCenter, const FVector& View, UInstancedStaticMeshComponent* C) const
{
	if (!IsValid(C) || !Foliage.IsValidIndex(TypeIndex))
	{
		return;
	}
	const FProcFoliageType& T = Foliage[TypeIndex];
	UStaticMesh* Current = C->GetStaticMesh();
	int32 Variant = T.Meshes.IndexOfByKey(Current);
	Variant = Variant != INDEX_NONE ? Variant : T.BareMeshes.IndexOfByKey(Current);
	if (Variant == INDEX_NONE || !T.Meshes.IsValidIndex(Variant))
	{
		return;
	}
	UStaticMesh* Leafy = T.Meshes[Variant];
	UStaticMesh* Bare = T.BareMeshes.IsValidIndex(Variant) && T.BareMeshes[Variant] ? T.BareMeshes[Variant].Get() : Leafy;
	const float State = TreeLeafState(T);
	const bool bNear = FVector2D::Distance(CellCenter, FVector2D(View)) < OceanTreeLook::NearCm;
	UStaticMesh* Want = Leafy;
	int32 Motion = FoliageMotionDistance(T);
	if (State <= 0.02f)
	{
		Want = Bare; // winter: bare everywhere
	}
	else if (State < 0.995f)
	{
		if (bNear)
		{
			// Leaf by leaf: the material draws each one in to its stalk, as far as the cell reaches.
			Motion = FMath::Max(Motion, OceanTreeLook::NearMotionCm);
		}
		else
		{
			Want = State < 0.5f ? Bare : Leafy;
		}
	}
	if (Want != Current)
	{
		C->SetStaticMesh(Want);
	}
	if (C->WorldPositionOffsetDisableDistance != Motion)
	{
		C->SetWorldPositionOffsetDisableDistance(Motion);
	}
}

UInstancedStaticMeshComponent* AProceduralOceanWorld::AcquireFoliageComponent(int32 Type, int32 Variant)
{
	TArray<UInstancedStaticMeshComponent*>& Pool = FoliagePool.FindOrAdd((uint32(Type) << 16) | uint32(Variant));
	while (Pool.Num() > 0)
	{
		UInstancedStaticMeshComponent* C = Pool.Pop();
		if (IsValid(C))
		{
			C->SetVisibility(true);
			C->SetWorldPositionOffsetDisableDistance(FoliageMotionDistance(Foliage[Type]));
			return C;
		}
	}
	const FProcFoliageType& T = Foliage[Type];
	// Plain instanced components by default: Nanite culls each instance on the GPU anyway, so the hierarchical
	// component's cluster tree only costs time on the game thread every time a cell is filled.
	UInstancedStaticMeshComponent* C = OceanWorldActor::CVarUseHISM.GetValueOnGameThread() != 0
		? NewObject<UHierarchicalInstancedStaticMeshComponent>(this, NAME_None, RF_Transient)
		: NewObject<UInstancedStaticMeshComponent>(this, NAME_None, RF_Transient);
	C->SetStaticMesh(T.Meshes[Variant]);
	C->SetMobility(EComponentMobility::Movable);
	C->SetUsingAbsoluteLocation(true);
	C->SetUsingAbsoluteRotation(true);
	C->SetUsingAbsoluteScale(true);
	C->SetCanEverAffectNavigation(false);
	C->SetCastShadow(T.bCastShadow);
	C->bAffectDistanceFieldLighting = T.bCastShadow;
	if (T.bCollision && !IsEditorPreview())
	{
		C->SetCollisionProfileName(UCollisionProfile::BlockAll_ProfileName);
		C->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
	}
	else
	{
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	}
	const int32 End = int32(FoliageReachCm(T));
	C->SetCullDistances(int32(End * 0.75f), End);
	// Swaying in the wind is invisible far away but still costs shadow updates; stop it beyond 250 m. Trees, with half a
	// million triangles each, stop at 90 m (their own shapes fade out before that: see M_OW_Vegetation).
	C->SetWorldPositionOffsetDisableDistance(FoliageMotionDistance(T));
	if (HasRoots(T))
	{
		// A tree's shadow keeps still while its leaves sway: redrawing the shadows of trees this detailed every frame
		// costs more than the sway is worth.
		C->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
	}
	if (!HasRoots(T) && !T.Species.IsEmpty())
	{
		// Undergrowth: far too many small plants for the ray tracing scene, and their shadows need not sway with them.
		C->bVisibleInRayTracing = false;
		C->ShadowCacheInvalidationBehavior = EShadowCacheInvalidationBehavior::Rigid;
	}
	if (HasRoots(T))
	{
		// The ground's slopes under it, where its own trunk is cut off (OceanNearTrunks) and its own random number.
		C->SetNumCustomDataFloats(4);
	}
	C->SetupAttachment(Root);
	C->RegisterComponent();
	FoliageComponents.Add(C);
	return C;
}

void AProceduralOceanWorld::RefreshSeasonalFoliage()
{
	// Trees that have died, grown or dropped cones, and seedlings come up since: their cells are built again for the
	// new date (cells still being built for the old one are thrown away when they finish). The old ones stay up until
	// their new ones are ready, so the woods never blink out.
	++FoliageEpoch;
	for (const TPair<FFoliageCellKey, TArray<UInstancedStaticMeshComponent*>>& Cell : FoliageCells)
	{
		const int32 TypeIndex = Cell.Key.Type;
		if (Foliage.IsValidIndex(TypeIndex) && (Foliage[TypeIndex].TreeLife != EProcTreeLife::None || Foliage[TypeIndex].Child != EProcFoliageChild::None))
		{
			StaleFoliageCells.Add(Cell.Key);
		}
	}
	LastFoliageView = FVector(1e30);
}

void AProceduralOceanWorld::UpdatePlantRows(const FVector& View)
{
	// The species' models are loaded as their plants come near, and let go of again (OceanPlantLoader.h).
	if (!Generator.IsValid())
	{
		return;
	}
	if (!PlantLoader.IsValid())
	{
		PlantLoader = MakeShared<FOceanPlantLoader>();
	}
	const double Now = FPlatformTime::Seconds();
	if (PlantLoader->Update(Foliage, *Generator, View, Now))
	{
		LastFoliageView = FVector(1e30);
	}
	TArray<int32> Old;
	PlantLoader->RowsToForget(Foliage, Old, Now);
	for (const int32 TypeIndex : Old)
	{
		ForgetPlantRow(TypeIndex);
	}
}

void AProceduralOceanWorld::ForgetPlantRow(int32 TypeIndex)
{
	auto Drop = [this](TArray<UInstancedStaticMeshComponent*>& Comps)
	{
		for (UInstancedStaticMeshComponent* C : Comps)
		{
			if (IsValid(C))
			{
				FoliageComponents.Remove(C);
				C->DestroyComponent();
			}
		}
	};
	for (auto It = FoliageCells.CreateIterator(); It; ++It)
	{
		if (It->Key.Type == TypeIndex)
		{
			Drop(It->Value);
			StaleFoliageCells.Remove(It->Key);
			It.RemoveCurrent();
			bNearTreesChanged = true;
		}
	}
	for (auto It = PendingFoliage.CreateIterator(); It; ++It)
	{
		if (It->Key.Type == TypeIndex)
		{
			It.RemoveCurrent();
		}
	}
	for (auto It = FoliagePool.CreateIterator(); It; ++It)
	{
		if (int32(It->Key >> 16) == TypeIndex)
		{
			Drop(It->Value);
			It.RemoveCurrent();
		}
	}
	if (Foliage.IsValidIndex(TypeIndex))
	{
		Foliage[TypeIndex].Meshes.Reset();
		Foliage[TypeIndex].BareMeshes.Reset();
	}
	PlantLoader->Forgot(TypeIndex);
}

void AProceduralOceanWorld::UpdateNearTrunks(const FVector& View)
{
	// A trunk of its own for every tree near the view (OceanNearTrunks.h).
	if (NearTrunks.IsValid() && !NearTrunks->Uses(Generator.Get()))
	{
		NearTrunks->Release();
		NearTrunks.Reset();
	}
	if (!NearTrunks.IsValid() && Generator.IsValid())
	{
		NearTrunks = MakeShared<FOceanNearTrunks>(*this, Generator, FoliageComponents);
		bNearTreesChanged = true;
	}
	if (!NearTrunks.IsValid())
	{
		return;
	}
	NearTrunks->Update(View, [this, &View](TArray<UInstancedStaticMeshComponent*>& Trees)
	{
		for (const TPair<FFoliageCellKey, TArray<UInstancedStaticMeshComponent*>>& Cell : FoliageCells)
		{
			if (!Foliage.IsValidIndex(Cell.Key.Type) || Cell.Value.Num() == 0)
			{
				continue;
			}
			const double Cs = FoliageCellCm(Cell.Key.Type);
			const double Dx = FMath::Max3(Cell.Key.Cell.X * Cs - View.X, 0.0, View.X - (Cell.Key.Cell.X + 1) * Cs);
			const double Dy = FMath::Max3(Cell.Key.Cell.Y * Cs - View.Y, 0.0, View.Y - (Cell.Key.Cell.Y + 1) * Cs);
			if (Dx * Dx + Dy * Dy <= FMath::Square(FOceanNearTrunks::BuildCm) && HasRoots(Foliage[Cell.Key.Type]))
			{
				Trees.Append(Cell.Value);
			}
		}
	}, bNearTreesChanged);
	bNearTreesChanged = false;
}

void AProceduralOceanWorld::Serialize(FArchive& Ar)
{
	// (The species' rows' models come and go as the player moves (OceanPlantLoader.h); none of them is saved.)
	TArray<TTuple<int32, TArray<TObjectPtr<UStaticMesh>>, TArray<TObjectPtr<UStaticMesh>>>> Held;
	if (Ar.IsSaving() && Ar.IsPersistent() && !Ar.IsTransacting())
	{
		for (int32 i = 0; i < Foliage.Num(); ++i)
		{
			FProcFoliageType& T = Foliage[i];
			if (T.SoftMeshes.Num() > 0 && (T.Meshes.Num() > 0 || T.BareMeshes.Num() > 0))
			{
				Held.Emplace(i, MoveTemp(T.Meshes), MoveTemp(T.BareMeshes));
				T.Meshes.Reset();
				T.BareMeshes.Reset();
			}
		}
	}
	Super::Serialize(Ar);
	for (auto& Row : Held)
	{
		Foliage[Row.Get<0>()].Meshes = MoveTemp(Row.Get<1>());
		Foliage[Row.Get<0>()].BareMeshes = MoveTemp(Row.Get<2>());
	}
}

void AProceduralOceanWorld::UpdateFoliage(const FVector& View)
{
	const FProcWorldGenerator& Gen = *Generator;
	const double Ground = Gen.GetHeight(View.X, View.Y);
	const double Above = FMath::Max(0.0, View.Z - FMath::Max(Ground, -100000.0));
	const float DistScale = FoliageDistanceScale();
	auto ReleaseCell = [this](int32 TypeIndex, TArray<UInstancedStaticMeshComponent*>& Comps)
	{
		for (UInstancedStaticMeshComponent* C : Comps)
		{
			if (IsValid(C))
			{
				int32 Variant = Foliage.IsValidIndex(TypeIndex) ? Foliage[TypeIndex].Meshes.IndexOfByKey(C->GetStaticMesh()) : 0;
				if (Variant == INDEX_NONE && Foliage.IsValidIndex(TypeIndex))
				{
					// (a bare tree: the same variant's leafy model)
					Variant = Foliage[TypeIndex].BareMeshes.IndexOfByKey(C->GetStaticMesh());
					if (Foliage[TypeIndex].Meshes.IsValidIndex(Variant))
					{
						C->SetStaticMesh(Foliage[TypeIndex].Meshes[Variant]);
					}
				}
				C->ClearInstances();
				C->SetVisibility(false);
				FoliagePool.FindOrAdd((uint32(TypeIndex) << 16) | uint32(FMath::Max(Variant, 0))).Add(C);
			}
		}
		Comps.Reset();
	};

	// While the camera races along (zooming in the editor, a teleport), plants it would only pass would be built and
	// thrown away again: wait until it slows down.
	const float FastCm = OceanWorldActor::CVarFastCamera.GetValueOnGameThread() * 100.f;
	if (FastCm > 0.f && ViewSpeed > FastCm && LastFoliageView.X < 1e29)
	{
		return;
	}

	// Apply finished cells, nearest jobs first come first, while this frame has time for it.
	int32 Applied = 0;
	for (auto It = PendingFoliage.CreateIterator(); It && Applied < OceanWorldActor::MaxFoliageAppliesPerFrame && (Applied == 0 || HasStreamingTime()); ++It)
	{
		if (!It->Value.IsCompleted())
		{
			continue;
		}
		const FFoliageCellKey Key = It->Key;
		TSharedPtr<FProcFoliageCell> Result = It->Value.GetResult();
		It.RemoveCurrent();
		if (!Foliage.IsValidIndex(Key.Type) || Foliage[Key.Type].Meshes.Num() == 0)
		{
			continue;
		}
		// Built for an earlier season: it is queued again for this one.
		if (Result.IsValid() && Result->bSeasons && Result->Epoch != FoliageEpoch)
		{
			LastFoliageView = FVector(1e30);
			continue;
		}
		const FProcFoliageType& Type = Foliage[Key.Type];
		const double Cs = FoliageCellCm(Key.Type);
		const FVector2D Center((Key.Cell.X + 0.5) * Cs, (Key.Cell.Y + 0.5) * Cs);
		if (FVector2D::Distance(Center, FVector2D(View)) > FoliageReachCm(Type) * 1.3 + Cs)
		{
			continue;
		}
		TArray<UInstancedStaticMeshComponent*> Comps;
		if (Result.IsValid())
		{
			for (int32 v = 0; v < Result->Instances.Num() && v < Type.Meshes.Num(); ++v)
			{
				if (Result->Instances[v].Num() > 0 && Type.Meshes[v])
				{
					UInstancedStaticMeshComponent* C = AcquireFoliageComponent(Key.Type, v);
					if (Type.TreeLife == EProcTreeLife::Deciduous || Type.TreeLife == EProcTreeLife::Fruit)
					{
						ApplyTreeLook(Key.Type, Center, View, C);
					}
					C->SetWorldLocation(FVector(Center, 0.0));
					C->AddInstances(Result->Instances[v], false, true);
					if (C->NumCustomDataFloats == 4)
					{
						const float Cut = FOceanNearTrunks::CutOf(Type.Meshes[v]);
						for (int32 i = 0; i < Result->Instances[v].Num(); ++i)
						{
							const FVector At = Result->Instances[v][i].GetLocation();
							const FVector2f Slope = Result->bWantSlopes && Result->Slopes.IsValidIndex(v) && Result->Slopes[v].IsValidIndex(i)
								? Result->Slopes[v][i] : FVector2f::ZeroVector;
							const float Data[4] = { Slope.X, Slope.Y, Cut, ProcPlantPlacement::TreeRandom(World.Seed, At.X, At.Y) };
							C->SetCustomData(i, MakeArrayView(Data, 4));
						}
					}
					Comps.Add(C);
				}
			}
			Applied += Comps.Num() > 0 ? 1 : 0;
		}
		// (The cell this one replaces, built for an earlier season, goes now.)
		if (TArray<UInstancedStaticMeshComponent*>* Old = FoliageCells.Find(Key))
		{
			ReleaseCell(Key.Type, *Old);
		}
		StaleFoliageCells.Remove(Key);
		FoliageCells.Add(Key, MoveTemp(Comps));
		bNearTreesChanged = true;
	}

	if (FVector::Dist(View, LastFoliageView) < 800.0)
	{
		return;
	}
	LastFoliageView = View;

	// How far each kind of plant reaches from here (the view height eats into it).
	struct FReach
	{
		double Cs = 0.0;
		double Horizontal = 0.0;
		bool bInRange = false;
	};
	TArray<FReach> Reach;
	Reach.SetNum(Foliage.Num());
	for (int32 TypeIndex = 0; TypeIndex < Foliage.Num(); ++TypeIndex)
	{
		const FProcFoliageType& Type = Foliage[TypeIndex];
		const double R = FoliageReachCm(Type);
		FReach& Rc = Reach[TypeIndex];
		Rc.Cs = FoliageCellCm(TypeIndex);
		Rc.bInRange = Type.Meshes.Num() > 0 && Type.DensityPer100m2 > 0.f && Above < R && (!PlantLoader.IsValid() || PlantLoader->IsWanted(TypeIndex)) &&
			// (The old kelp, sea grass and coral rows give way to the sea plants, once their models are built.)
			!(SeaPlants.IsValid() && SeaPlants->HasMeshes() && OceanSeaPlants::ReplacesFoliageRow(Type.Name));
		Rc.Horizontal = Rc.bInRange ? FMath::Sqrt(FMath::Max(R * R - Above * Above, 0.0)) : 0.0;
	}

	// Drop cells that are out of range (one pass over all of them).
	for (auto It = FoliageCells.CreateIterator(); It; ++It)
	{
		const int32 TypeIndex = It->Key.Type;
		if (!Reach.IsValidIndex(TypeIndex))
		{
			ReleaseCell(TypeIndex, It->Value);
			It.RemoveCurrent();
			continue;
		}
		const FReach& Rc = Reach[TypeIndex];
		const FVector2D Center((It->Key.Cell.X + 0.5) * Rc.Cs, (It->Key.Cell.Y + 0.5) * Rc.Cs);
		if (!Rc.bInRange || FVector2D::Distance(Center, FVector2D(View)) > Rc.Horizontal * 1.2 + Rc.Cs * 0.75)
		{
			ReleaseCell(TypeIndex, It->Value);
			StaleFoliageCells.Remove(It->Key);
			It.RemoveCurrent();
			bNearTreesChanged = true;
		}
		else if (Foliage[TypeIndex].TreeLife == EProcTreeLife::Deciduous || Foliage[TypeIndex].TreeLife == EProcTreeLife::Fruit)
		{
			for (UInstancedStaticMeshComponent* C : It->Value)
			{
				ApplyTreeLook(TypeIndex, Center, View, C);
			}
		}
	}

	// Queue cells that came into range, nearest first.
	const float DensityScale = FoliageDensityScale * (IsEditorPreview() ? EditorFoliageDensityScale : 1.f);
	// The trees' shared spots (made again for a new world or new settings; cells already up keep theirs till rebuilt).
	if (!ForestSpots.IsValid() || ForestSpotsFor != Generator.Get() || !ForestSpots->Matches(DensityScale, MinTreeSpacingM, ForestFill, Foliage.Num()))
	{
		ForestSpots = MakeShared<FProcForest, ESPMode::ThreadSafe>(Foliage, DensityScale, MinTreeSpacingM, ForestFill, World.TreeLineM);
		ForestSpotsFor = Generator.Get();
	}
	TSharedPtr<const FProcForest, ESPMode::ThreadSafe> Forest = ForestSpots;
	for (int32 TypeIndex = 0; TypeIndex < Foliage.Num(); ++TypeIndex)
	{
		const FProcFoliageType& Type = Foliage[TypeIndex];
		const FReach& Rc = Reach[TypeIndex];
		if (!Rc.bInRange)
		{
			continue;
		}
		const double Cs = Rc.Cs;
		const double Horizontal = Rc.Horizontal;
		const int32 X0 = FMath::FloorToInt32((View.X - Horizontal) / Cs), X1 = FMath::FloorToInt32((View.X + Horizontal) / Cs);
		const int32 Y0 = FMath::FloorToInt32((View.Y - Horizontal) / Cs), Y1 = FMath::FloorToInt32((View.Y + Horizontal) / Cs);
		TArray<TPair<double, FIntPoint>> Wanted;
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			for (int32 X = X0; X <= X1; ++X)
			{
				const double Dx = FMath::Max3(X * Cs - View.X, 0.0, View.X - (X + 1) * Cs);
				const double Dy = FMath::Max3(Y * Cs - View.Y, 0.0, View.Y - (Y + 1) * Cs);
				const double D = FMath::Sqrt(Dx * Dx + Dy * Dy);
				if (D <= Horizontal)
				{
					Wanted.Add({ D, FIntPoint(X, Y) });
				}
			}
		}
		Wanted.Sort([](const TPair<double, FIntPoint>& A, const TPair<double, FIntPoint>& B) { return A.Key < B.Key; });
		FProcFoliageType Rules = Type;
		const int32 NumVariants = Type.Meshes.Num();
		const bool bWantSlopes = HasRoots(Type);
		Rules.Meshes.Reset(); // workers only need the rules
		Rules.CellSizeM = float(Cs / 100.0);
		// The calendar, for trees' ages and what lies round them; and for those, the tree type they come from.
		const bool bSeasons = SkyCycle && GetWorld() && GetWorld()->IsGameWorld();
		const double WorldDay = bSeasons ? SkyCycle->GetWorldDay() : 0.0;
		const double StartDay = WorldStartDay;
		const int32 Epoch = FoliageEpoch;
		const int32 ParentIndex = FoliageParent(TypeIndex);
		FProcFoliageType ParentRules;
		int32 ParentVariants = 0;
		if (ParentIndex != INDEX_NONE)
		{
			ParentRules = Foliage[ParentIndex];
			ParentVariants = ParentRules.Meshes.Num();
			ParentRules.Meshes.Reset();
			ParentRules.CellSizeM = float(Cs / 100.0);
		}
		for (const TPair<double, FIntPoint>& W : Wanted)
		{
			const FFoliageCellKey Key{ TypeIndex, W.Value };
			if ((FoliageCells.Contains(Key) && !StaleFoliageCells.Contains(Key)) || PendingFoliage.Contains(Key))
			{
				continue;
			}
			if (PendingFoliage.Num() >= OceanWorldActor::MaxFoliageTasks)
			{
				LastFoliageView = FVector(1e30); // come back next frame for the rest
				break;
			}
			TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> GenPtr = Generator;
			PendingFoliage.Add(Key, UE::Tasks::Launch(UE_SOURCE_LOCATION, [GenPtr, Rules, TypeIndex, NumVariants, Cell = W.Value, DensityScale, bWantSlopes, bSeasons,
				WorldDay, StartDay, Epoch, ParentRules, ParentIndex, ParentVariants, Forest]()
			{
				TSharedPtr<FProcFoliageCell> Out = MakeShared<FProcFoliageCell>();
				Out->Forest = Forest;
				Out->bWantSlopes = bWantSlopes;
				Out->bSeasons = bSeasons;
				Out->WorldDay = WorldDay;
				Out->StartDay = StartDay;
				Out->Epoch = Epoch;
				BuildFoliageCell(*GenPtr, Rules, TypeIndex, NumVariants, Cell, DensityScale, *Out, ParentIndex != INDEX_NONE ? &ParentRules : nullptr, ParentIndex,
					ParentVariants);
				return Out;
			}, OceanWorldActor::TaskPriority()));
		}
	}
}

// ----------------------------------------------------------------------------------------------------
// Ocean and player
// ----------------------------------------------------------------------------------------------------

void AProceduralOceanWorld::UpdateSwimWater()
{
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	if (!SwimVolume || !Char || !Weather)
	{
		return;
	}
	const FVector Loc = Char->GetActorLocation();
	const double Surface = Weather->GetSurfaceAt(Loc.X, Loc.Y);
	// Up in the air or inland there is no sea to keep up with.
	if (Loc.Z < 5000.0)
	{
		// (Aboard a ship her deck keeps them out of a wave that stands higher than it.)
		const double Top = AboardShip.IsValid() ? FMath::Min(Surface, Loc.Z - 150.0) : Surface;
		const FVector Want(Loc.X, Loc.Y, Top - SwimDepthCm * 0.5);
		const FVector Have = SwimVolume->GetActorLocation();
		if (FVector::Dist2D(Want, Have) > 4000.0)
		{
			SwimVolume->SetActorLocation(Want, false, nullptr, ETeleportType::TeleportPhysics);
			Char->GetRootComponent()->UpdatePhysicsVolume(true);
		}
		else if (FMath::Abs(Want.Z - Have.Z) > 1.0)
		{
			SwimVolume->SetActorLocation(FVector(Have.X, Have.Y, Want.Z), false, nullptr, ETeleportType::TeleportPhysics);
			Char->GetRootComponent()->UpdatePhysicsVolume(true);
		}
	}
	// A swimmer rides up and down with the waves (less the deeper they are). Not across a jump: a teleport.
	const UCharacterMovementComponent* Move = Char->GetCharacterMovement();
	if (Move && Move->MovementMode == MOVE_Swimming && FVector::Dist2D(Loc, LastSwimAt) < 2000.0)
	{
		const double Share = FMath::Exp(FMath::Min(Loc.Z - Surface, 0.0) / 1300.0);
		const double Rise = FMath::Clamp(Surface - LastSwimSurface, -60.0, 60.0) * Share;
		if (FMath::Abs(Rise) > 0.01)
		{
			Char->AddActorWorldOffset(FVector(0.0, 0.0, Rise), true);
		}
	}
	LastSwimAt = Loc;
	LastSwimSurface = Surface;
	// -OceanWorldSwimTest: how the swimmer keeps up with the waves.
	static const bool bSwimTest = FParse::Param(FCommandLine::Get(), TEXT("OceanWorldSwimTest"));
	if (bSwimTest)
	{
		static double LastSwimLog = 0.0;
		static double SwimStart = 0.0;
		static int32 SwimShots = 0;
		const double Now = FPlatformTime::Seconds();
		// Three pictures, then the test is over.
		SwimStart = SwimStart > 0.0 ? SwimStart : Now;
		if (SwimShots < 3 && Now - SwimStart > 35.0 + 8.0 * SwimShots)
		{
			FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / FString::Printf(TEXT("Screenshots/OceanTour/S%d_Swim.png"), SwimShots), false, false);
			++SwimShots;
		}
		if (Now - SwimStart > 60.0)
		{
			PC->ConsoleCommand(TEXT("quit"));
		}
		if (Now - LastSwimLog > 0.5)
		{
			LastSwimLog = Now;
			UE_LOG(LogOceanWorldActor, Display, TEXT("SwimTest: player z %.0f cm, sea %.0f cm, mode %d, in water %d, at %.1f, %.1f km"), Loc.Z, Surface,
				int32(Move ? Move->MovementMode.GetValue() : 0), Char->GetPhysicsVolume() && Char->GetPhysicsVolume()->bWaterVolume ? 1 : 0, Loc.X * 1e-5, Loc.Y * 1e-5);
		}
	}
}

void AProceduralOceanWorld::CreateSeaMeshes()
{
	if (!WaterMID && !UndersideMID)
	{
		return;
	}
	// Rings round the middle: 320 points round each, the rings 2% further out each time (so the cells stay square,
	// a couple of centimetres across at the middle and a few metres a kilometre off), then much coarser past 2.5 km,
	// out to 400 km. The waves only move the mesh where it is fine enough for them (see OceanWaves::MeshReach).
	const int32 Seg = 320;
	TArray<double> Radii;
	for (double R = 100.0; R < 250000.0; R *= 1.0198)
	{
		Radii.Add(R);
	}
	for (double R = Radii.Last() * 1.08; R < 40000000.0; R *= 1.08)
	{
		Radii.Add(R);
	}
	Radii.Add(40000000.0);
	TArray<FVector> Verts;
	TArray<FVector> Normals;
	TArray<FVector2D> UV;
	TArray<FProcMeshTangent> Tangents;
	Verts.Reserve(1 + Radii.Num() * Seg + 2);
	Verts.Add(FVector::ZeroVector);
	for (const double R : Radii)
	{
		for (int32 s = 0; s < Seg; ++s)
		{
			const double A = 2.0 * PI * s / Seg;
			Verts.Add(FVector(FMath::Cos(A) * R, FMath::Sin(A) * R, 0.0));
		}
	}
	// Two loose points above and below so the mesh's bounds take in the wave crests and troughs.
	Verts.Add(FVector(0.0, 0.0, 5000.0));
	Verts.Add(FVector(0.0, 0.0, -5000.0));
	UV.Init(FVector2D::ZeroVector, Verts.Num());
	TArray<int32> Up;
	Up.Reserve((Radii.Num() * 2 - 1) * Seg * 3);
	for (int32 s = 0; s < Seg; ++s)
	{
		Up.Append({ 0, 1 + (s + 1) % Seg, 1 + s });
	}
	for (int32 r = 0; r + 1 < Radii.Num(); ++r)
	{
		for (int32 s = 0; s < Seg; ++s)
		{
			const int32 A = 1 + r * Seg + s, B = 1 + r * Seg + (s + 1) % Seg;
			const int32 C = A + Seg, D = B + Seg;
			Up.Append({ A, B, D, A, D, C }); // up-facing in UE winding
		}
	}
	auto Make = [this, &Verts, &Normals, &UV, &Tangents](const TCHAR* Name, const TArray<int32>& Tris, const FVector& Nrm, UMaterialInterface* Mat)
	{
		UProceduralMeshComponent* M = NewObject<UProceduralMeshComponent>(this, Name);
		M->SetUsingAbsoluteLocation(true);
		M->SetUsingAbsoluteRotation(true);
		M->SetUsingAbsoluteScale(true);
		M->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		M->SetCastShadow(false);
		M->SetCanEverAffectNavigation(false);
		M->bAffectDistanceFieldLighting = false;
		M->bVisibleInRayTracing = false;
		M->bAffectDynamicIndirectLighting = false;
		M->bVisibleInReflectionCaptures = false;
		M->bVisibleInRealTimeSkyCaptures = false;
		M->SetupAttachment(Root);
		M->RegisterComponent();
		Normals.Init(Nrm, Verts.Num());
		Tangents.Init(FProcMeshTangent(1.f, 0.f, 0.f), Verts.Num());
		M->CreateMeshSection_LinearColor(0, Verts, Tris, Normals, UV, TArray<FLinearColor>(), Tangents, false);
		M->SetMaterial(0, Mat);
		return M;
	};
	if (WaterMID)
	{
		SeaMesh = Make(TEXT("SeaMesh"), Up, FVector::UpVector, WaterMID);
		WaterSurface->SetVisibility(false);
	}
	if (UndersideMID)
	{
		TArray<int32> Down;
		Down.Reserve(Up.Num());
		for (int32 i = 0; i < Up.Num(); i += 3)
		{
			Down.Append({ Up[i], Up[i + 2], Up[i + 1] });
		}
		SeaUnderMesh = Make(TEXT("SeaUnderMesh"), Down, FVector::DownVector, UndersideMID);
		SeaUnderMesh->SetWorldLocation(FVector(0.0, 0.0, -1.0));
		WaterUnderside->SetVisibility(false);
	}
	UE_LOG(LogOceanWorldActor, Log, TEXT("Sea mesh: %d rings, %d points"), Radii.Num(), Verts.Num());
}

void AProceduralOceanWorld::KeepSkyOverhead(const FVector& View)
{
	if (!bSkyAtmosphereLooked)
	{
		bSkyAtmosphereLooked = true;
		for (TActorIterator<ASkyAtmosphere> It(GetWorld()); It; ++It)
		{
			if (USkyAtmosphereComponent* A = It->GetComponent())
			{
				A->SetMobility(EComponentMobility::Movable);
				A->TransformMode = ESkyAtmosphereTransformMode::PlanetTopAtComponentTransform;
				A->MarkRenderStateDirty();
				SkyAtmosphere = A;
			}
			break;
		}
		for (TActorIterator<ASkyLight> It(GetWorld()); It; ++It)
		{
			if (USkyLightComponent* L = It->GetLightComponent())
			{
				L->SetMobility(EComponentMobility::Movable);
				SkyLightFollows = L;
				SkyLightHeight = L->GetComponentLocation().Z;
			}
			break;
		}
	}
	USkyAtmosphereComponent* A = SkyAtmosphere.Get();
	// (Every half kilometre is plenty: the ball is thousands of km round.)
	if (A && FVector::Dist2D(View, SkyAtmosphereAt) > 50000.0)
	{
		SkyAtmosphereAt = FVector(View.X, View.Y, 0.0);
		A->SetWorldLocation(SkyAtmosphereAt);
		if (USkyLightComponent* L = SkyLightFollows.Get())
		{
			L->SetWorldLocation(FVector(View.X, View.Y, SkyLightHeight));
		}
	}
}

void AProceduralOceanWorld::UpdateOcean(const FVector& CameraLocation)
{
	// Under the sea means under the wave over the camera (the weather knows the waves).
	const UOceanWeather* WaveWx = (GetWorld() && GetWorld()->IsGameWorld()) ? Weather.Get() : nullptr;
	const double SurfaceZ = WaveWx ? double(WaveWx->GetSurfaceZ()) : 0.0;
	const bool bUnder = CameraLocation.Z < SurfaceZ - 3.0;
	UnderwaterPostProcess->BlendWeight = bUnder ? 1.f : 0.f;
	// The round sea follows the camera; from above only its top is drawn, from below only its underside.
	if (SeaMesh)
	{
		SeaMesh->SetWorldLocation(FVector(CameraLocation.X, CameraLocation.Y, 0.0));
		if (SeaMesh->IsVisible() == bUnder)
		{
			SeaMesh->SetVisibility(!bUnder);
		}
	}
	if (SeaUnderMesh)
	{
		SeaUnderMesh->SetWorldLocation(FVector(CameraLocation.X, CameraLocation.Y, -1.0));
		if (SeaUnderMesh->IsVisible() != bUnder)
		{
			SeaUnderMesh->SetVisibility(bUnder);
		}
	}
	// The map of the distance from the shore (the waves die down towards the beach).
	if (WaveWx && WaveWx->GetShoreTexture() && SeaShoreTexSet.Get() != WaveWx->GetShoreTexture())
	{
		SeaShoreTexSet = WaveWx->GetShoreTexture();
		if (WaterMID)
		{
			WaterMID->SetTextureParameterValue(TEXT("ShoreTex"), WaveWx->GetShoreTexture());
		}
		if (UndersideMID)
		{
			UndersideMID->SetTextureParameterValue(TEXT("ShoreTex"), WaveWx->GetShoreTexture());
		}
	}
	// The map of the sea floor round the camera (a wave is no higher than the water is deep).
	if (WaveWx && WaveWx->GetSeabedTexture() && SeaBedTexSet.Get() != WaveWx->GetSeabedTexture())
	{
		SeaBedTexSet = WaveWx->GetSeabedTexture();
		if (WaterMID)
		{
			WaterMID->SetTextureParameterValue(TEXT("SeabedTex"), WaveWx->GetSeabedTexture());
			UTexture* Held = nullptr;
			WaterMID->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("SeabedTex")), Held);
			UE_LOG(LogOceanWorldActor, Verbose, TEXT("Sea: the water now reads the sea floor map %s (asked for %s)"), *GetNameSafe(Held), *GetNameSafe(WaveWx->GetSeabedTexture()));
		}
		if (UndersideMID)
		{
			UndersideMID->SetTextureParameterValue(TEXT("SeabedTex"), WaveWx->GetSeabedTexture());
		}
	}
	// Less light reaches the deep, and the eye adaptation would otherwise brighten it right back up: darken the
	// exposure with depth so the deep sea stays dim and the glowing plants stand out.
	const double Light = FMath::Exp(-FMath::Max(-CameraLocation.Z, 0.0) / 4500.0);
	const UOceanSkyCycle* Sky = (GetWorld() && GetWorld()->IsGameWorld()) ? SkyCycle.Get() : nullptr;
	const float NightBias = Sky ? Sky->GetExposureBias() : 0.f;
	UnderwaterPostProcess->Settings.bOverride_AutoExposureBias = true;
	UnderwaterPostProcess->Settings.AutoExposureBias = float(FMath::Log2(0.06 + 0.94 * Light) * 0.7) + NightBias;
	// The water's glow and the sky seen through the surface are painted colours: they follow the daylight.
	float SkyLight = Sky ? FMath::Max(Sky->GetDaylight(), 0.015f) : 1.f;
	// Under a grey sky the sea mirrors grey, and less light comes down through it.
	float Grey = 0.f;
	if (const UOceanWeather* Wx = (GetWorld() && GetWorld()->IsGameWorld()) ? Weather.Get() : nullptr)
	{
		Grey = FMath::Pow(Wx->GetCloudCover(), 1.5f) * (0.35f + 0.65f * FMath::Min(Wx->GetPrecipAmount() + 0.4f, 1.f));
		SkyLight *= 1.f - 0.4f * Grey;
	}
	if (UnderwaterMID)
	{
		UnderwaterMID->SetScalarParameterValue(TEXT("CameraDepth"), float(FMath::Max(-CameraLocation.Z, 0.0)));
		UnderwaterMID->SetScalarParameterValue(TEXT("Brightness"), SkyLight);
	}
	if (WaterMID)
	{
		const FLinearColor GreySky = FLinearColor(0.36f, 0.4f, 0.44f) * (WaterSkyReflection.R + WaterSkyReflection.G + WaterSkyReflection.B) / 3.f * 1.4f;
		WaterMID->SetVectorParameterValue(TEXT("SkyReflection"), FMath::Lerp(WaterSkyReflection, GreySky, Grey * 0.8f) * SkyLight);
	}
	if (UndersideMID)
	{
		UndersideMID->SetScalarParameterValue(TEXT("Brightness"), UndersideBrightness * SkyLight);
	}
}

void AProceduralOceanWorld::SetupPlayer()
{
	UWorld* W = GetWorld();
	APlayerController* PC = W ? W->GetFirstPlayerController() : nullptr;
	APawn* Pawn = PC ? PC->GetPawn() : nullptr;
	if (!Pawn || !Generator.IsValid())
	{
		return;
	}
	bPlayerSetUp = true;
	// Tick after the controller has read this frame's keys, so the "just pressed" checks see them.
	AddTickPrerequisiteActor(PC);

	const float HalfHeight = Pawn->GetRootComponent() ? Pawn->GetRootComponent()->Bounds.BoxExtent.Z : 100.f;
	if (bMovePlayerToSpawnBeach)
	{
		float Yaw = 0.f;
		const FVector Spawn = Generator->FindSpawnPoint(Yaw);
		FVector Target = Spawn;
		// Test runs (-OceanWorldQuicksandTest) start in the middle of the nearest quicksand pit.
		FVector Pit;
		if (FParse::Param(FCommandLine::Get(), TEXT("OceanWorldQuicksandTest")) && Generator->FindQuicksandPit(Spawn, 6000000.0, Pit))
		{
			Target = Pit;
			UE_LOG(LogOceanWorldActor, Display, TEXT("Quicksand test: starting in the pit at %s"), *Pit.ToString());
		}
		// Test runs (-OceanWorldSwimTest, or =KM to start that far north of the middle) start in deep water.
		float SwimKm = 0.f;
		if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldSwimKm="), SwimKm) || FParse::Param(FCommandLine::Get(), TEXT("OceanWorldSwimTest")))
		{
			for (int32 i = 0; i < 4000; ++i)
			{
				const double A = i * 2.399963, R = 20000.0 * FMath::Sqrt(double(i));
				const FVector Try(SwimKm * 100000.0 + FMath::Cos(A) * R, FMath::Sin(A) * R, 0.0);
				if (Generator->GetHeight(Try.X, Try.Y) < -6000.0)
				{
					Target = FVector(Try.X, Try.Y, -100.0);
					break;
				}
			}
			UE_LOG(LogOceanWorldActor, Display, TEXT("Swim test: starting in the sea at %s"), *Target.ToString());
		}
		float ViewYaw = Yaw + FProcWorldGenerator::SpawnViewYawOffset;
		FVector PawnLoc = Target + FVector(0, 0, HalfHeight + 40.0);
		// A new voyage starts in a settlement: the square of the village on the start's island. (Test runs that start
		// somewhere of their own, the screenshot tour, and -OceanWorldStartOnBeach keep to the meadow.)
		bool bInTown = false;
		FVector TownAt;
		float TownYaw = 0.f;
		const TCHAR* Cmd = FCommandLine::Get();
		if (!bHasContinuePosition && Target.Equals(Spawn) && W->IsGameWorld() && !FParse::Param(Cmd, TEXT("OceanWorldStartOnBeach"))
			&& !FParse::Param(Cmd, TEXT("OceanWorldTour")) && !FParse::Param(Cmd, TEXT("OceanWorldGamePerf")) && FindStartSettlement(TownAt, TownYaw))
		{
			PawnLoc = TownAt + FVector(0, 0, HalfHeight + 40.0);
			ViewYaw = TownYaw;
			bInTown = true;
		}
		if (bHasContinuePosition)
		{
			// Carrying on with a world from Play Another Game: back where the player was.
			const double Ground = Generator->GetHeight(ContinueLocation.X, ContinueLocation.Y);
			PawnLoc = FVector(ContinueLocation.X, ContinueLocation.Y, FMath::Max(ContinueLocation.Z, Ground + HalfHeight + 10.0));
			ViewYaw = ContinueYaw;
			UE_LOG(LogOceanWorldActor, Display, TEXT("Carrying on in world %d at %s"), World.Seed, *PawnLoc.ToString());
		}
		if (bInTown)
		{
			// (Held over the square until the paving's and the buildings' collision is in under them.)
			TeleportPlayer(PawnLoc, true);
			Pawn->SetActorRotation(FRotator(0.f, ViewYaw, 0.f));
			PC->SetControlRotation(FRotator(-8.f, ViewYaw, 0.f));
		}
		else if (FVector::Dist2D(PawnLoc, Pawn->GetActorLocation()) > 5000.0)
		{
			Pawn->SetActorLocation(PawnLoc, false, nullptr, ETeleportType::TeleportPhysics);
			Pawn->SetActorRotation(FRotator(0.f, ViewYaw, 0.f));
			PC->SetControlRotation(FRotator(-8.f, ViewYaw, 0.f));
		}
	}

	// Ground under the player right away, so nothing falls through before the background builds catch up.
	UpdateTerrain(Pawn->GetActorLocation(), true);
	bInitialBuildDone = true;

	if (bCreateSwimVolume && !SwimVolume)
	{
		bool bHasWater = false;
		for (TActorIterator<APhysicsVolume> It(W); It; ++It)
		{
			bHasWater |= It->bWaterVolume && It->GetBrushComponent() && It->GetBrushComponent()->Bounds.GetBox().IsInside(FVector(0, 0, -100));
		}
		if (!bHasWater)
		{
			// A block of sea 400 m across that follows the player (see UpdateSwimWater): the world has no edge.
			const double Size = 40000.0;
			const double Depth = (double(World.AbyssDepthM) + 3000.0) * 100.0;
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			SwimDepthCm = Depth;
			const FVector Here = Pawn->GetActorLocation();
			SwimVolume = W->SpawnActor<APhysicsVolume>(FVector(Here.X, Here.Y, -Depth * 0.5), FRotator::ZeroRotator, Params);
			if (SwimVolume)
			{
				UBrushComponent* Brush = SwimVolume->GetBrushComponent();
				Brush->SetMobility(EComponentMobility::Movable); // it follows the player (see UpdateOcean)
				UBodySetup* Body = NewObject<UBodySetup>(Brush);
				Body->CollisionTraceFlag = CTF_UseSimpleAsComplex;
				Body->AggGeom.BoxElems.Add(FKBoxElem(Size, Size, Depth));
				Body->CreatePhysicsMeshes();
				Brush->BrushBodySetup = Body;
				Brush->UpdateBounds();
				Brush->RecreatePhysicsState();
				SwimVolume->bWaterVolume = true;
				SwimVolume->FluidFriction = 0.6f;
				SwimVolume->Priority = 1;
				// Make everyone already in the sea notice it.
				Pawn->GetRootComponent()->UpdatePhysicsVolume(true);
			}
		}
	}

	if (bAddExplorerControls && Pawn->IsA<ACharacter>() && !Pawn->FindComponentByClass<UOceanExplorerComponent>())
	{
		UOceanExplorerComponent* Explorer = NewObject<UOceanExplorerComponent>(Pawn, TEXT("OceanExplorer"));
		Explorer->RegisterComponent();
	}
	if (Pawn->IsA<ACharacter>() && !Pawn->FindComponentByClass<UQuicksandComponent>())
	{
		UQuicksandComponent* Quicksand = NewObject<UQuicksandComponent>(Pawn, TEXT("Quicksand"));
		Quicksand->OceanWorld = this;
		Quicksand->RegisterComponent();
	}
}

void AProceduralOceanWorld::UpdateCoatWind(float DeltaSeconds)
{
	if (!CoatWind || !Weather)
	{
		return;
	}
	CoatWindTime += DeltaSeconds;
	const float T = float(CoatWindTime);
	// Little gusts a second or so apart, on top of the weather's slower ones, and a wavering direction, so it flutters.
	const float Flutter = 1.f + 0.2f * FMath::Sin(T * 6.1f) * FMath::Sin(T * 2.3f + 1.7f) + 0.25f * FMath::PerlinNoise1D(T * 1.9f);
	const float Speed = FMath::Max(0.f, Weather->GetWindSpeed() * Flutter) * CoatWindStrength;
	const float Yaw = Weather->GetWindToYaw() + 14.f * FMath::PerlinNoise1D(T * 0.8f + 40.f);
	CoatWind->SetWorldRotation(FRotator(0.f, Yaw, 0.f));
	CoatWind->SetSpeed(Speed);
}

void AProceduralOceanWorld::ApplyPlayerMesh()
{
	if (PlayerMesh.IsNull())
	{
		return;
	}
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	if (!Char || !Char->GetMesh() || PlayerMeshAppliedTo.Get() == Char)
	{
		return;
	}
	PlayerMeshAppliedTo = Char;
	USkeletalMesh* Mesh = PlayerMesh.LoadSynchronous();
	USkeletalMeshComponent* Body = Char->GetMesh();
	if (!Mesh)
	{
		UE_LOG(LogOceanWorldActor, Warning, TEXT("Player mesh %s not found (run -run=OceanWorld -Pirate); keeping the character's own"), *PlayerMesh.ToString());
		return;
	}
	// Its animation blueprint is made for the old mesh's skeleton.
	const USkeletalMesh* Old = Body->GetSkeletalMeshAsset();
	if (Old && Mesh->GetSkeleton() != Old->GetSkeleton())
	{
		UE_LOG(LogOceanWorldActor, Warning, TEXT("Player mesh %s uses another skeleton than %s; keeping the character's own"), *Mesh->GetName(), *Old->GetName());
		return;
	}
	if (Body->GetSkeletalMeshAsset() != Mesh)
	{
		// The character's material overrides belong to its old mesh.
		Body->EmptyOverrideMaterials();
		Body->SetSkeletalMesh(Mesh, true);
		UE_LOG(LogOceanWorldActor, Display, TEXT("Player is now %s"), *Mesh->GetName());
	}
	// Creases in his clothes that follow his joints.
	if (!Char->FindComponentByClass<UPirateCreaseComponent>())
	{
		UPirateCreaseComponent* Creases = NewObject<UPirateCreaseComponent>(Char, TEXT("PirateCreases"), RF_Transient);
		Creases->RegisterComponent();
		Creases->Watch(Body);
	}
	// Clothes that get wet in the rain and the sea, and sand kicked up by his feet.
	if (!Char->FindComponentByClass<UPirateWetComponent>())
	{
		UPirateWetComponent* Wet = NewObject<UPirateWetComponent>(Char, TEXT("PirateWet"), RF_Transient);
		Wet->RegisterComponent();
		Wet->Watch(Body);
	}
	if (!Char->FindComponentByClass<UOceanSandKickComponent>())
	{
		UOceanSandKickComponent* Sand = NewObject<UOceanSandKickComponent>(Char, TEXT("SandKick"), RF_Transient);
		Sand->RegisterComponent();
		Sand->Watch(Body);
	}
	// And the look chosen on the menu's Character page.
	if (!bPlayerLookLoaded)
	{
		bPlayerLookLoaded = true;
		if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
		{
			PlayerLook = Save->Look;
			PlayerLook.Sanitize();
		}
	}
	if (!Char->FindComponentByClass<UPirateLookComponent>())
	{
		UPirateLookComponent* Looks = NewObject<UPirateLookComponent>(Char, TEXT("PirateLook"), RF_Transient);
		Looks->RegisterComponent();
		Looks->Watch(Body);
		Looks->SetLook(PlayerLook, true);
	}
}

void AProceduralOceanWorld::SetPlayerLook(const FPirateLook& Look, bool bSave)
{
	PlayerLook = Look;
	PlayerLook.Sanitize();
	bPlayerLookLoaded = true;
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr)
	{
		if (UPirateLookComponent* Looks = Char->FindComponentByClass<UPirateLookComponent>())
		{
			Looks->SetLook(PlayerLook);
		}
	}
	if (bSave)
	{
		if (UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
		{
			Save->Look = PlayerLook;
			Save->Save();
		}
	}
}

void AProceduralOceanWorld::BeginCharacterView()
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC || !PC->GetPawn())
	{
		return;
	}
	if (!CharacterCamera)
	{
		FActorSpawnParameters Params;
		Params.ObjectFlags |= RF_Transient;
		CharacterCamera = GetWorld()->SpawnActor<ACameraActor>(Params);
		CharacterCamera->GetCameraComponent()->SetFieldOfView(40.f);
		CharacterCamera->GetCameraComponent()->bConstrainAspectRatio = false;
	}
	if (!bCharacterView)
	{
		CharacterViewYaw = 0.f;
		CharacterViewFocus = 0;
	}
	bCharacterView = true;
	PlaceCharacterCamera(true);
	PC->SetViewTargetWithBlend(CharacterCamera, 0.6f, VTBlend_Cubic);
}

void AProceduralOceanWorld::EndCharacterView()
{
	if (!bCharacterView)
	{
		return;
	}
	bCharacterView = false;
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (PC && PC->GetPawn() && PC->GetViewTarget() == CharacterCamera)
	{
		PC->SetViewTargetWithBlend(PC->GetPawn(), 0.5f, VTBlend_Cubic);
	}
}

void AProceduralOceanWorld::TurnCharacterView(float DeltaYaw)
{
	CharacterViewYaw = FMath::UnwindDegrees(CharacterViewYaw + DeltaYaw);
	PlaceCharacterCamera(false);
}

void AProceduralOceanWorld::FocusCharacterView(int32 Part)
{
	CharacterViewFocus = FMath::Clamp(Part, 0, 2);
	PlaceCharacterCamera(false);
}

void AProceduralOceanWorld::PlaceCharacterCamera(bool bJump)
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	if (!Char || !CharacterCamera)
	{
		return;
	}
	// Feet, and how tall he is now (the look scales the mesh from his feet).
	const USkeletalMeshComponent* Body = Char->GetMesh();
	const float Scale = Body ? float(Body->GetRelativeScale3D().Z) : 1.f;
	const FVector Feet = Body ? Body->GetComponentLocation() : Char->GetActorLocation() - FVector(0, 0, 90.0);
	// Look at his front (the mesh faces its +Y), a little from his right, walked round by the player.
	const float FaceYaw = Body ? float(Body->GetComponentRotation().Yaw) + 90.f : float(Char->GetActorRotation().Yaw);
	const float Yaw = FaceYaw + 180.f - 18.f + CharacterViewYaw;
	const FRotator Rot(-6.f, Yaw, 0.f);
	const FVector Fwd = Rot.Vector();
	const FVector Right = FRotator(0.f, Yaw + 90.f, 0.f).Vector();
	// He stands in the left of the screen (the page is on the right), hat to boots between the title and the rail; or,
	// for the page's Head and Coat tabs, closer: his head and shoulders, or his coat.
	static const double FocusDist[] = { 800.0, 300.0, 470.0 };
	static const double FocusHeight[] = { 97.0, 160.0, 128.0 };
	const int32 Focus = FMath::Clamp(CharacterViewFocus, 0, 2);
	const double Dist = FocusDist[Focus] * FMath::Max(Scale, 0.9f);
	FVector Aim = Feet + FVector(0, 0, FocusHeight[Focus] * Scale) + Right * (0.30 * Dist * FMath::Tan(FMath::DegreesToRadians(20.0)) * 2.0);
	if (!bJump && !CharacterViewAim.IsZero())
	{
		Aim = FMath::VInterpTo(CharacterViewAim, Aim, GetWorld()->GetDeltaSeconds(), 8.f);
	}
	CharacterViewAim = Aim;
	FVector Loc = Aim - Fwd * Dist;
	// Not inside a hill (a trace would stop at every blade of grass): above the ground and the sea there.
	if (Generator.IsValid())
	{
		Loc.Z = FMath::Max(Loc.Z, FMath::Max(double(Generator->GetHeight(Loc.X, Loc.Y)), 0.0) + 60.0);
	}
	if (!bJump)
	{
		Loc = FMath::VInterpTo(CharacterCamera->GetActorLocation(), Loc, GetWorld()->GetDeltaSeconds(), 8.f);
	}
	CharacterCamera->SetActorLocationAndRotation(Loc, (Aim - Loc).Rotation());
}

void AProceduralOceanWorld::KeepPlayerAboveGround()
{
	const double Now = FPlatformTime::Seconds();
	if (Now - LastPlayerFixTime < 0.25)
	{
		return;
	}
	LastPlayerFixTime = Now;
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	ACharacter* Char = PC ? Cast<ACharacter>(PC->GetPawn()) : nullptr;
	if (!Char || !Generator.IsValid())
	{
		return;
	}
	if (const UQuicksandComponent* Quicksand = Char->FindComponentByClass<UQuicksandComponent>())
	{
		if (Quicksand->IsInQuicksand())
		{
			return; // sinking on purpose
		}
	}
	const FVector Loc = Char->GetActorLocation();
	const double Ground = Generator->GetHeight(Loc.X, Loc.Y);
	const double HalfHeight = Char->GetCapsuleComponent() ? Char->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.0;
	// The terrain is a height field and caves sit on top of it, so being under it always means falling through.
	if (Loc.Z - HalfHeight < Ground - 120.0)
	{
		UE_LOG(LogOceanWorldActor, Warning, TEXT("Player was below the terrain at %s, lifting back up"), *Loc.ToString());
		UpdateTerrain(Loc, true);
		Char->SetActorLocation(FVector(Loc.X, Loc.Y, Ground + HalfHeight + 30.0), false, nullptr, ETeleportType::TeleportPhysics);
		if (UCharacterMovementComponent* Move = Char->GetCharacterMovement())
		{
			Move->Velocity = FVector::ZeroVector;
		}
	}
}
