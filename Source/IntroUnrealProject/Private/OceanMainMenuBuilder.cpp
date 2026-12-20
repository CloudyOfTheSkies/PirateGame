// The commandlet's -MainMenu step: builds /Game/Levels/MainMenu, the level the game opens on. It holds an ocean world
// actor in its backdrop mode (bMainMenu: the sea, the sky and a ship, no land, no player) with the same sky, light,
// fog, clouds and sea materials as the ocean world level, and the menu's game mode (no pawn). Nothing else is touched.

#if WITH_EDITOR

#include "OceanWorldAssetBuilder.h"
#include "OceanMainMenu.h"
#include "OceanWorldMenu.h"
#include "ProceduralOceanWorld.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Factories/WorldFactory.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/FeedbackContext.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanMainMenuBuild, Log, All);

bool OceanWorldAssets::BuildMainMenu()
{
	// What the ocean world level was built with: the sea's and the sky's materials, and the clouds'.
	const FString GamePackage = UOceanWorldMenu::GameLevel();
	UWorld* Game = LoadObject<UWorld>(nullptr, *(GamePackage + TEXT(".") + FPackageName::GetShortName(GamePackage)));
	if (!Game || !Game->PersistentLevel)
	{
		UE_LOG(LogOceanMainMenuBuild, Error, TEXT("Can't load %s: build it first (-run=OceanWorld -Build)"), *GamePackage);
		return false;
	}
	const AProceduralOceanWorld* From = nullptr;
	UMaterialInterface* CloudMaterial = nullptr;
	for (AActor* A : Game->PersistentLevel->Actors)
	{
		if (const AProceduralOceanWorld* O = Cast<AProceduralOceanWorld>(A))
		{
			From = O;
		}
		if (const UVolumetricCloudComponent* C = A ? A->FindComponentByClass<UVolumetricCloudComponent>() : nullptr)
		{
			CloudMaterial = C->GetMaterial();
		}
	}
	if (!From)
	{
		UE_LOG(LogOceanMainMenuBuild, Error, TEXT("%s has no ocean world actor"), *GamePackage);
		return false;
	}

	// A new level over any old one.
	const FString MenuPackage = UOceanWorldMenu::MenuLevel();
	const FString MenuName = FPackageName::GetShortName(MenuPackage);
	UPackage* Package = CreatePackage(*MenuPackage);
	if (UWorld* Old = FindObject<UWorld>(Package, *MenuName))
	{
		Old->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
	}
	Package->MarkAsFullyLoaded();
	UWorldFactory* Factory = NewObject<UWorldFactory>();
	Factory->WorldType = EWorldType::Inactive;
	Factory->bInformEngineOfWorld = true;
	Factory->bCreateWorldPartition = false;
	Factory->FeatureLevel = GMaxRHIFeatureLevel;
	UWorld* World = CastChecked<UWorld>(Factory->FactoryCreateNew(UWorld::StaticClass(), Package, *MenuName, RF_Public | RF_Standalone, nullptr, GWarn));
	FAssetRegistryModule::AssetCreated(World);

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	AProceduralOceanWorld* Ocean = World->SpawnActor<AProceduralOceanWorld>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	Ocean->SetActorLabel(TEXT("MainMenuSea"));
	Ocean->bMainMenu = true;
	Ocean->bGenerateInEditor = false;
	Ocean->TerrainMaterial = From->TerrainMaterial;
	Ocean->WaterMaterial = From->WaterMaterial;
	Ocean->WaterUndersideMaterial = From->WaterUndersideMaterial;
	Ocean->UnderwaterMaterial = From->UnderwaterMaterial;
	Ocean->StarMaterial = From->StarMaterial;
	Ocean->RerunConstructionScripts();

	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 100000), FRotator(-38.f, 150.f, 0.f), Params);
	Sun->SetActorLabel(TEXT("Sun"));
	if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
	{
		L->SetMobility(EComponentMobility::Movable);
		L->SetAtmosphereSunLight(true);
		L->SetIntensity(10.f);
		L->bCastCloudShadows = true;
		L->SetDynamicShadowDistanceMovableLight(30000.f);
	}
	ASkyAtmosphere* Atmosphere = World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	Atmosphere->SetActorLabel(TEXT("SkyAtmosphere"));
	ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0, 0, 20000), FRotator::ZeroRotator, Params);
	Sky->SetActorLabel(TEXT("SkyLight"));
	if (USkyLightComponent* SL = Sky->GetLightComponent())
	{
		SL->SetMobility(EComponentMobility::Movable);
		SL->bRealTimeCapture = true;
		SL->SourceType = SLS_CapturedScene;
	}
	AExponentialHeightFog* Fog = World->SpawnActor<AExponentialHeightFog>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	Fog->SetActorLabel(TEXT("HeightFog"));
	if (UExponentialHeightFogComponent* F = Fog->GetComponent())
	{
		F->SetFogDensity(0.004f);
		F->SetFogHeightFalloff(0.06f);
		F->SetStartDistance(3000.f);
	}
	AVolumetricCloud* CloudActor = World->SpawnActor<AVolumetricCloud>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	CloudActor->SetActorLabel(TEXT("Clouds"));
	if (UVolumetricCloudComponent* CC = CloudActor->FindComponentByClass<UVolumetricCloudComponent>())
	{
		CC->SetMobility(EComponentMobility::Movable);
		if (CloudMaterial)
		{
			CC->SetMaterial(CloudMaterial);
		}
		CC->SetLayerBottomAltitude(1.4f);
		CC->SetLayerHeight(6.f);
	}
	APostProcessVolume* PP = World->SpawnActor<APostProcessVolume>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	PP->SetActorLabel(TEXT("GlobalPostProcess"));
	PP->bUnbound = true;
	PP->Settings.bOverride_ReflectionMethod = true;
	PP->Settings.ReflectionMethod = EReflectionMethod::ScreenSpace;

	if (AWorldSettings* WS = World->GetWorldSettings())
	{
		WS->DefaultGameMode = AOceanMenuGameMode::StaticClass();
	}

	// Saved.
	Package->MarkPackageDirty();
	const FString File = FPackageName::LongPackageNameToFilename(Package->GetName(), FPackageName::GetMapPackageExtension());
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.Error = GLog;
	const bool bOk = UPackage::SavePackage(Package, World, *File, Args);
	UE_LOG(LogOceanMainMenuBuild, Display, TEXT("%s %s"), bOk ? TEXT("Saved the main menu level") : TEXT("FAILED to save the main menu level"), *File);
	return bOk;
}

#endif
