#include "ProceduralOceanWorld.h"

#include <atomic>

#include "ProcWorldBuilders.h"
#include "OceanExplorerComponent.h"
#include "QuicksandComponent.h"
#include "OceanWorldMenu.h"
#include "OceanSkyCycle.h"
#include "OceanWeather.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/Engine.h"
#include "ProceduralMeshComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimationAsset.h"
#include "Components/PostProcessComponent.h"
#include "Components/BrushComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PhysicsVolume.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Materials/MaterialInstanceDynamic.h"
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
}

// ----------------------------------------------------------------------------------------------------
// Lifetime
// ----------------------------------------------------------------------------------------------------

void AProceduralOceanWorld::OnConstruction(const FTransform& Transform)
{
	Super::OnConstruction(Transform);

	// The sea is always at Z = 0 and spans well past the world so its edge is never seen.
	const double WaterSizeCm = double(World.WorldSizeKm) * 100000.0 * 3.0;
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

void AProceduralOceanWorld::BeginPlay()
{
	Super::BeginPlay();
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
		// This world's waypoints, and where the player was if they are carrying on.
		if (UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
		{
			if (const FOceanWorldRecord* R = Save->Find(World.Seed))
			{
				Waypoints = R->Waypoints;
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
		PlayStartTime = FPlatformTime::Seconds();
		LastAutoSave = PlayStartTime;
		if (SkyCycle)
		{
			SkyCycle->StarMaterial = StarMaterial;
			// -OceanWorldTime=21.5 starts at that hour (for testing the night).
			float StartAt = -1.f;
			if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldTime="), StartAt) && StartAt >= 0.f)
			{
				SkyCycle->SetHour(StartAt);
			}
		}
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
	}
	ResetWorld();
	EnsureGenerator();
	if (GetWorld()->IsGameWorld())
	{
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
		if (!FParse::Param(FCommandLine::Get(), TEXT("OceanWorldTour")) && !FParse::Param(FCommandLine::Get(), TEXT("OceanWorldGallery")))
		{
			ShowMessage(FString::Printf(TEXT("Ahoy! World seed %d\nEsc menu   F12 captain's log\nF9 save this spot   F7 go to a saved spot"), World.Seed),
				EOceanMessage::Info, 10.f);
		}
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
	const FString Map = UWorld::RemovePIEPrefix(W->GetOutermost()->GetName());
	UE_LOG(LogOceanWorldActor, Display, TEXT("Opening %s with seed %d%s"), *Map, Seed, bContinue ? TEXT(" (carrying on)") : TEXT(""));
	UGameplayStatics::OpenLevel(this, FName(*Map), true, FString::Printf(TEXT("Seed=%d%s"), Seed, bContinue ? TEXT("?Continue=1") : TEXT("")));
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
	else
	{
		OpenMenu();
	}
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
	const double Half = Generator->GetHalfSizeCm() * 0.995;
	Location.X = FMath::Clamp(Location.X, -Half, Half);
	Location.Y = FMath::Clamp(Location.Y, -Half, Half);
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
	}
	UE_LOG(LogOceanWorldActor, Display, TEXT("Teleported the player to X %.1f m, Y %.1f m, Z %.1f m"), Location.X * 0.01, Location.Y * 0.01, Location.Z * 0.01);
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

void AProceduralOceanWorld::SaveProgress()
{
	UWorld* W = GetWorld();
	if (!W || !W->IsGameWorld() || bGallery || bPerfTest)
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
	Save->Save();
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
	if (bTourActive || (Menu && Menu->IsOpen()))
	{
		return;
	}
	if (PC->WasInputKeyJustPressed(EKeys::Escape) || PC->WasInputKeyJustPressed(EKeys::M) || PC->WasInputKeyJustPressed(EKeys::Gamepad_Special_Right))
	{
		OpenMenu();
		return;
	}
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
	// Every couple of minutes, remember where the player is (in case the game is closed without the menu).
	if (FPlatformTime::Seconds() - LastAutoSave > 120.0)
	{
		SaveProgress();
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
	UE_LOG(LogOceanWorldActor, Log, TEXT("Ocean world seed %d ready in %.2fs: %.1f km wide, land %.1f%%"), World.Seed, FPlatformTime::Seconds() - T0,
		World.WorldSizeKm, Generator->GetMeasuredLandFraction() * 100.f);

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
	for (UActorComponent* C : FoliageComponents) Kill(C);
	for (UActorComponent* C : WreckComponents) Kill(C);
	LiveMeshes.Empty();
	MeshPool.Empty();
	CaveComponents.Empty();
	FoliageComponents.Empty();
	WreckComponents.Empty();
	Wrecks.Empty();
	Chunks.Empty();
	Caves.Empty();
	FoliageCells.Empty();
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
	UWorld* W = GetWorld();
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
	UpdateFoliage(View);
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
		Weather->Update(View, DeltaSeconds, Generator.Get(), bNoSky ? nullptr : SkyCycle.Get());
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
		if (!TourCamera)
		{
			KeepPlayerAboveGround();
		}
		UpdateTour();
		HandleGameKeys();
	}
}

bool AProceduralOceanWorld::IsEditorPreview() const
{
	const UWorld* W = GetWorld();
	return W && !W->IsGameWorld() && OceanWorldActor::CVarEditorLite.GetValueOnGameThread() != 0;
}

float AProceduralOceanWorld::FoliageDistanceScale() const
{
	return IsEditorPreview() ? EditorFoliageDistanceScale : 1.f;
}

double AProceduralOceanWorld::FoliageCellCm(int32 TypeIndex) const
{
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
			Press(EKeys::M);
			break;
		case 5:
			Check(MenuState(O) == TEXT("closed"), FString::Printf(TEXT("M closed the menu (menu is %s)"), *MenuState(O)));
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
		double Best = 1e30;
		for (int32 j = -160; j <= 160; ++j)
		{
			for (int32 i = -160; i <= 160; ++i)
			{
				const double X = Spawn.X + i * 25000.0, Y = Spawn.Y + j * 25000.0;
				const double D = double(i) * i + double(j) * j;
				if (D >= Best)
				{
					continue;
				}
				const FProcWorldSample S = Generator->Sample(X, Y);
				if (S.Weight(EProcBiome::Forest) > 0.9f && S.HeightCm > 1000.0 && Generator->GetNormal(X, Y, 300.0).Z > 0.96)
				{
					Best = D;
					PerfSpot = FVector(X, Y, S.HeightCm);
				}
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
	// Close-ups of one tree of each kind: the edge of its crown from a few metres, to see the leaves and bark.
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
	USkeletalMesh* Pirate = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/OceanWorld/Characters/SKM_OW_Pirate.SKM_OW_Pirate"));
	if (!Pirate)
	{
		UE_LOG(LogOceanWorldActor, Error, TEXT("Pirate test: no /Game/OceanWorld/Characters/SKM_OW_Pirate (run -run=OceanWorld -Pirate)"));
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
			const double Size = (2.0 * Gen.GetHalfSizeCm()) / double(1 << ProcWorldBuild::KeyLevel(Pair.Key));
			const double X0 = -Gen.GetHalfSizeCm() + ProcWorldBuild::KeyX(Pair.Key) * Size, Y0 = -Gen.GetHalfSizeCm() + ProcWorldBuild::KeyY(Pair.Key) * Size;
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
				TourStops.RemoveAll([](const FTourStop& S) { return !S.Name.StartsWith(TEXT("L")) && !S.Name.StartsWith(TEXT("T")); });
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
			UE_LOG(LogOceanWorldActor, Display, TEXT("Tour screenshot %s after %.1fs (settled %d) at %s, terrain %d pieces (%d Nanite), %d plants"), *Name, Elapsed,
				IsStreamingSettled() ? 1 : 0, *PC->PlayerCameraManager->GetCameraLocation().ToString(), St.TerrainChunks, St.NaniteChunks, St.Plants);
			ProbeTourPixels(PC, Name);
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
	if (TourStops[TourIndex].Hour >= 0.f && SkyCycle)
	{
		SkyCycle->SetHour(TourStops[TourIndex].Hour);
	}
	if (TourStops[TourIndex].Weather >= 0 && Weather)
	{
		Weather->SetWeather(EOceanWeather(TourStops[TourIndex].Weather), true);
	}
	// The captain's log only where a stop asks for it (the debug screen stop shows it itself).
	if (!StopName.StartsWith(TEXT("21")) && (TourStops[TourIndex].bLog != (DebugOverlay && DebugOverlay->IsShown())))
	{
		ToggleDebugOverlay();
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
		Menu->HandleEscape();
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
	TourCamera->SetActorLocationAndRotation(TourStops[TourIndex].Location, TourStops[TourIndex].Rotation);
	PC->SetViewTarget(TourCamera);
}

// ----------------------------------------------------------------------------------------------------
// Terrain
// ----------------------------------------------------------------------------------------------------

int32 AProceduralOceanWorld::GetMaxLevel() const
{
	const double WorldM = double(World.WorldSizeKm) * 1000.0;
	int32 Level = 0;
	while (Level < 16 && WorldM / double(1 << Level) > FinestChunkSizeM * 1.01)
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
	const double Half = Generator->GetHalfSizeCm();
	const double Size = (2.0 * Half) / double(1 << Level);
	const double MinX = -Half + X * Size, MinY = -Half + Y * Size;
	const double Dx = FMath::Max3(MinX - View.X, 0.0, View.X - (MinX + Size));
	const double Dy = FMath::Max3(MinY - View.Y, 0.0, View.Y - (MinY + Size));
	const double Dist = FMath::Sqrt(Dx * Dx + Dy * Dy + ViewAboveGround * ViewAboveGround);
	if (Level < GetMaxLevel() && Dist < DetailDistanceFactor * Size)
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
	const double WorldCm = 2.0 * Generator->GetHalfSizeCm();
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
	const double Half = Generator->GetHalfSizeCm();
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
	const double Half = Gen.GetHalfSizeCm();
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
		ParallelFor(Missing.Num(), [&](int32 i)
		{
			BuildTerrainChunk(Gen, Missing[i], Resolutions[i], Collisions[i], Built[i], Signatures.FindRef(Missing[i]));
		});
		for (int32 i = 0; i < Missing.Num(); ++i)
		{
			ApplyChunk(Missing[i], Built[i], false);
		}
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
	const double Range = CaveViewDistanceM * 100.0;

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
	if (WreckMeshes.Num() == 0 || FVector::Dist(View, LastWreckView) < 3000.0)
	{
		return;
	}
	LastWreckView = View;
	const FProcWorldGenerator& Gen = *Generator;
	const double Range = WreckViewDistanceM * 100.0;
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
// Foliage
// ----------------------------------------------------------------------------------------------------

UInstancedStaticMeshComponent* AProceduralOceanWorld::AcquireFoliageComponent(int32 Type, int32 Variant)
{
	TArray<UInstancedStaticMeshComponent*>& Pool = FoliagePool.FindOrAdd((uint32(Type) << 16) | uint32(Variant));
	while (Pool.Num() > 0)
	{
		UInstancedStaticMeshComponent* C = Pool.Pop();
		if (IsValid(C))
		{
			C->SetVisibility(true);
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
	const int32 End = int32(T.ViewDistanceM * 100.f * FoliageDistanceScale());
	C->SetCullDistances(int32(End * 0.75f), End);
	// Swaying in the wind is invisible far away but still costs shadow updates; stop it beyond 250 m.
	C->SetWorldPositionOffsetDisableDistance(FMath::Min(End, 25000));
	C->SetupAttachment(Root);
	C->RegisterComponent();
	FoliageComponents.Add(C);
	return C;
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
				const int32 Variant = Foliage.IsValidIndex(TypeIndex) ? Foliage[TypeIndex].Meshes.IndexOfByKey(C->GetStaticMesh()) : 0;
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
		TSharedPtr<TArray<TArray<FTransform>>> Result = It->Value.GetResult();
		It.RemoveCurrent();
		if (!Foliage.IsValidIndex(Key.Type) || Foliage[Key.Type].Meshes.Num() == 0)
		{
			continue;
		}
		const FProcFoliageType& Type = Foliage[Key.Type];
		const double Cs = FoliageCellCm(Key.Type);
		const FVector2D Center((Key.Cell.X + 0.5) * Cs, (Key.Cell.Y + 0.5) * Cs);
		if (FVector2D::Distance(Center, FVector2D(View)) > Type.ViewDistanceM * 100.0 * DistScale * 1.3 + Cs)
		{
			continue;
		}
		TArray<UInstancedStaticMeshComponent*> Comps;
		if (Result.IsValid())
		{
			for (int32 v = 0; v < Result->Num() && v < Type.Meshes.Num(); ++v)
			{
				if ((*Result)[v].Num() > 0 && Type.Meshes[v])
				{
					UInstancedStaticMeshComponent* C = AcquireFoliageComponent(Key.Type, v);
					C->SetWorldLocation(FVector(Center, 0.0));
					C->AddInstances((*Result)[v], false, true);
					Comps.Add(C);
				}
			}
			Applied += Comps.Num() > 0 ? 1 : 0;
		}
		FoliageCells.Add(Key, MoveTemp(Comps));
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
		const double R = Type.ViewDistanceM * 100.0 * DistScale;
		FReach& Rc = Reach[TypeIndex];
		Rc.Cs = FoliageCellCm(TypeIndex);
		Rc.bInRange = Type.Meshes.Num() > 0 && Type.DensityPer100m2 > 0.f && Above < R;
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
			It.RemoveCurrent();
		}
	}

	// Queue cells that came into range, nearest first.
	const float DensityScale = FoliageDensityScale * (IsEditorPreview() ? EditorFoliageDensityScale : 1.f);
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
		Rules.Meshes.Reset(); // workers only need the rules
		Rules.CellSizeM = float(Cs / 100.0);
		for (const TPair<double, FIntPoint>& W : Wanted)
		{
			const FFoliageCellKey Key{ TypeIndex, W.Value };
			if (FoliageCells.Contains(Key) || PendingFoliage.Contains(Key))
			{
				continue;
			}
			if (PendingFoliage.Num() >= OceanWorldActor::MaxFoliageTasks)
			{
				LastFoliageView = FVector(1e30); // come back next frame for the rest
				break;
			}
			TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> GenPtr = Generator;
			PendingFoliage.Add(Key, UE::Tasks::Launch(UE_SOURCE_LOCATION, [GenPtr, Rules, TypeIndex, NumVariants, Cell = W.Value, DensityScale]()
			{
				TSharedPtr<TArray<TArray<FTransform>>> Out = MakeShared<TArray<TArray<FTransform>>>();
				BuildFoliageCell(*GenPtr, Rules, TypeIndex, NumVariants, Cell, DensityScale, *Out);
				return Out;
			}, OceanWorldActor::TaskPriority()));
		}
	}
}

// ----------------------------------------------------------------------------------------------------
// Ocean and player
// ----------------------------------------------------------------------------------------------------

void AProceduralOceanWorld::UpdateOcean(const FVector& CameraLocation)
{
	const bool bUnder = CameraLocation.Z < -3.0;
	UnderwaterPostProcess->BlendWeight = bUnder ? 1.f : 0.f;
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
		float ViewYaw = Yaw + FProcWorldGenerator::SpawnViewYawOffset;
		FVector PawnLoc = Target + FVector(0, 0, HalfHeight + 40.0);
		if (bHasContinuePosition)
		{
			// Carrying on with a world from Play Another Game: back where the player was.
			const double Ground = Generator->GetHeight(ContinueLocation.X, ContinueLocation.Y);
			PawnLoc = FVector(ContinueLocation.X, ContinueLocation.Y, FMath::Max(ContinueLocation.Z, Ground + HalfHeight + 10.0));
			ViewYaw = ContinueYaw;
			UE_LOG(LogOceanWorldActor, Display, TEXT("Carrying on in world %d at %s"), World.Seed, *PawnLoc.ToString());
		}
		if (FVector::Dist2D(PawnLoc, Pawn->GetActorLocation()) > 5000.0)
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
			const double Size = double(World.WorldSizeKm) * 100000.0 * 1.5;
			const double Depth = (double(World.AbyssDepthM) + 3000.0) * 100.0;
			FActorSpawnParameters Params;
			Params.ObjectFlags |= RF_Transient;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			SwimVolume = W->SpawnActor<APhysicsVolume>(FVector(0, 0, -Depth * 0.5), FRotator::ZeroRotator, Params);
			if (SwimVolume)
			{
				UBrushComponent* Brush = SwimVolume->GetBrushComponent();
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
