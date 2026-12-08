#include "LandscapeHoleCutter.h"

#include "Components/BoxComponent.h"

#if WITH_EDITOR
#include "ComponentRecreateRenderStateContext.h"
#include "ComponentReregisterContext.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "InstancedFoliageActor.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeHeightfieldCollisionComponent.h"
#include "LandscapeInfo.h"
#include "LandscapeProxy.h"
#include "LandscapeWeightmapUsage.h"
#include "MaterialShared.h"
#include "ScopedTransaction.h"
#include "TimerManager.h"
#endif

ALandscapeHoleCutter::ALandscapeHoleCutter()
{
	PrimaryActorTick.bCanEverTick = false;
	bIsEditorOnlyActor = true;

	Area = CreateDefaultSubobject<UBoxComponent>(TEXT("Area"));
	RootComponent = Area;
	Area->SetBoxExtent(FVector(50.f));
	Area->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Area->ShapeColor = FColor::Orange;
}

#if WITH_EDITOR

namespace LandscapeHole
{
	/** Mirrors FEdModeLandscape::DeleteLandscapeComponents (the Landscape editor's Delete tool). */
	static void DeleteComponents(ULandscapeInfo* Info, const TSet<ULandscapeComponent*>& ToDelete)
	{
		Info->Modify();
		ALandscapeProxy* MainProxy = Info->GetLandscapeProxy();
		check(MainProxy);

		TSet<ALandscapeProxy*> AffectedProxies;
		for (ULandscapeComponent* Component : ToDelete)
		{
			if (ALandscapeProxy* Proxy = Component->GetLandscapeProxy())
			{
				AffectedProxies.Add(Proxy);
			}
			Component->Modify();
			if (ULandscapeHeightfieldCollisionComponent* Collision = Component->GetCollisionComponent())
			{
				Collision->Modify();
			}
		}

		// Components that share a heightmap texture with a deleted one get their own copy first.
		const int32 ComponentSizeVerts = Info->ComponentNumSubsections * (Info->SubsectionSizeQuads + 1);
		const int32 NeedHeightmapSize = 1 << FMath::CeilLogTwo(ComponentSizeVerts);
		TSet<ULandscapeComponent*> HeightmapUpdateComponents;
		for (ULandscapeComponent* Component : ToDelete)
		{
			const int32 SearchX = Component->GetHeightmap()->Source.GetSizeX() / NeedHeightmapSize;
			const int32 SearchY = Component->GetHeightmap()->Source.GetSizeY() / NeedHeightmapSize;
			const FIntPoint Base = Component->GetSectionBase() / Component->ComponentSizeQuads;
			for (int32 Y = 0; Y < SearchY; ++Y)
			{
				for (int32 X = 0; X < SearchX; ++X)
				{
					for (int32 Dir = 0; Dir < 4; ++Dir)
					{
						const int32 XDir = (Dir >> 1) ? 1 : -1;
						const int32 YDir = (Dir % 2) ? 1 : -1;
						ULandscapeComponent* Neighbor = Info->XYtoComponentMap.FindRef(Base + FIntPoint(XDir * X, YDir * Y));
						if (Neighbor && Neighbor->GetHeightmap() == Component->GetHeightmap() && !HeightmapUpdateComponents.Contains(Neighbor))
						{
							Neighbor->Modify();
							HeightmapUpdateComponents.Add(Neighbor);
						}
					}
				}
			}
		}

		TArray<FComponentRecreateRenderStateContext> RecreateRenderStateContexts;
		{
			TArray<UActorComponent*> ComponentsToReregister(HeightmapUpdateComponents.Array());
			FMaterialUpdateContext MaterialUpdateContext(FMaterialUpdateContext::EOptions::Default & ~FMaterialUpdateContext::EOptions::RecreateRenderStates);
			for (ULandscapeComponent* Component : HeightmapUpdateComponents)
			{
				ALandscape::SplitHeightmap(Component, nullptr, &MaterialUpdateContext, &RecreateRenderStateContexts, false);
			}
			FMultiComponentReregisterContext RegisterContext(ComponentsToReregister);
		}
		RecreateRenderStateContexts.Empty();

		// Foliage painted on the removed sections goes too.
		for (ULandscapeComponent* Component : ToDelete)
		{
			if (ULandscapeHeightfieldCollisionComponent* Collision = Component->GetCollisionComponent())
			{
				AInstancedFoliageActor::DeleteInstancesForComponent(MainProxy->GetWorld(), Collision);
			}
		}

		TArray<UActorComponent*> NeighborsToReregister;
		for (ULandscapeComponent* Component : ToDelete)
		{
			const FIntPoint Base = Component->GetSectionBase() / Component->ComponentSizeQuads;
			for (int32 DY = -1; DY <= 1; ++DY)
			{
				for (int32 DX = -1; DX <= 1; ++DX)
				{
					ULandscapeComponent* Neighbor = Info->XYtoComponentMap.FindRef(Base + FIntPoint(DX, DY));
					if (Neighbor && !ToDelete.Contains(Neighbor))
					{
						Neighbor->Modify();
						Neighbor->InvalidateLightingCache();
						NeighborsToReregister.AddUnique(Neighbor);
					}
				}
			}

			// Release the textures only this component used (they are cleaned up when nothing references them).
			TSet<UTexture2D*> OldTextures;
			OldTextures.Add(Component->GetHeightmap(FGuid()));
			TArray<UTexture2D*> Weightmaps(Component->GetWeightmapTextures(FGuid()));
			TArray<ULandscapeWeightmapUsage*> Usages(Component->GetWeightmapTexturesUsage(FGuid()));
			Component->ForEachLayer([&](const FGuid& LayerGuid, FLandscapeLayerComponentData&)
			{
				OldTextures.Add(Component->GetHeightmap(LayerGuid));
				Weightmaps.Append(Component->GetWeightmapTextures(LayerGuid));
				Usages.Append(Component->GetWeightmapTexturesUsage(LayerGuid));
			});
			OldTextures.Append(Weightmaps);
			for (UTexture2D* Texture : OldTextures)
			{
				if (Texture)
				{
					Texture->SetFlags(RF_Transactional);
					Texture->Modify();
					Texture->MarkPackageDirty();
					Texture->ClearFlags(RF_Standalone);
				}
			}
			for (ULandscapeWeightmapUsage* Usage : Usages)
			{
				if (Usage)
				{
					Usage->ClearUsage(Component);
				}
			}

			if (ULandscapeHeightfieldCollisionComponent* Collision = Component->GetCollisionComponent())
			{
				Collision->DestroyComponent();
			}
			Component->DestroyComponent();

			for (ALandscapeProxy* Proxy : AffectedProxies)
			{
				Proxy->UpdateRenderingMethod();
			}
		}

		{
			FMultiComponentReregisterContext RegisterContext(NeighborsToReregister);
		}
		Info->ClearSelectedRegion(true);
		GEngine->BroadcastLevelActorListChanged();
	}
}

void ALandscapeHoleCutter::PostActorCreated()
{
	Super::PostActorCreated();

	// Only when placed in the editor (not in PIE or the game); cut on the next tick, once placement has settled.
	UWorld* World = GetWorld();
	if (!GEditor || !World || World->WorldType != EWorldType::Editor || bCutScheduled)
	{
		return;
	}
	bCutScheduled = true;
	GEditor->GetTimerManager()->SetTimerForNextTick(FTimerDelegate::CreateUObject(this, &ALandscapeHoleCutter::CutNow));
}

void ALandscapeHoleCutter::CutNow()
{
	UWorld* World = GetWorld();
	if (!IsValid(this) || !World)
	{
		return;
	}

	const FBox Footprint = Area->Bounds.GetBox();
	const FScopedTransaction Transaction(NSLOCTEXT("IntroUnrealProject", "CutLandscapeHole", "Cut Landscape Hole"));

	int32 Removed = 0;
	TMap<ULandscapeInfo*, TSet<ULandscapeComponent*>> ByLandscape;
	for (TActorIterator<ALandscapeProxy> It(World); It; ++It)
	{
		ULandscapeInfo* Info = It->GetLandscapeInfo();
		if (!Info)
		{
			continue;
		}
		for (ULandscapeComponent* Component : It->LandscapeComponents)
		{
			if (!Component)
			{
				continue;
			}
			const FBox Box = Component->Bounds.GetBox();
			const bool bOverlaps = Box.Min.X < Footprint.Max.X && Box.Max.X > Footprint.Min.X &&
				Box.Min.Y < Footprint.Max.Y && Box.Max.Y > Footprint.Min.Y;
			if (bOverlaps)
			{
				ByLandscape.FindOrAdd(Info).Add(Component);
			}
		}
	}
	for (TPair<ULandscapeInfo*, TSet<ULandscapeComponent*>>& Pair : ByLandscape)
	{
		Removed += Pair.Value.Num();
		LandscapeHole::DeleteComponents(Pair.Key, Pair.Value);
	}

	UE_LOG(LogTemp, Display, TEXT("LandscapeHoleCutter: removed %d landscape section(s) under X %.0f..%.0f, Y %.0f..%.0f"),
		Removed, Footprint.Min.X, Footprint.Max.X, Footprint.Min.Y, Footprint.Max.Y);

	World->EditorDestroyActor(this, true);
}

#endif // WITH_EDITOR
