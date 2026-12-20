#include "OceanWorldSave.h"

#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "PlatformFeatures.h"
#include "SaveGameSystem.h"
#include "Tasks/Task.h"

namespace
{
	/** The save, as read once from the disk (rooted: it outlives the levels), and the slot it came from. */
	UOceanWorldSaveGame* GCached = nullptr;
	FString GCachedSlot;
	/** The last write made on a worker thread. */
	UE::Tasks::FTask GWrite;
}

FString UOceanWorldSaveGame::SlotName()
{
	// Test runs can keep their worlds apart from the player's with -OceanWorldSaveSlot=Name.
	FString Slot;
	if (FParse::Value(FCommandLine::Get(), TEXT("OceanWorldSaveSlot="), Slot) && !Slot.IsEmpty())
	{
		return Slot;
	}
	return TEXT("OceanWorlds");
}

UOceanWorldSaveGame* UOceanWorldSaveGame::Load()
{
	const FString Slot = SlotName();
	if (GCached && GCachedSlot == Slot && IsValid(GCached))
	{
		return GCached;
	}
	UOceanWorldSaveGame* Loaded = nullptr;
	if (UGameplayStatics::DoesSaveGameExist(Slot, 0))
	{
		Loaded = Cast<UOceanWorldSaveGame>(UGameplayStatics::LoadGameFromSlot(Slot, 0));
	}
	if (!Loaded)
	{
		Loaded = Cast<UOceanWorldSaveGame>(UGameplayStatics::CreateSaveGameObject(UOceanWorldSaveGame::StaticClass()));
	}
	if (GCached && GCached != Loaded)
	{
		GCached->RemoveFromRoot();
	}
	GCached = Loaded;
	GCachedSlot = Slot;
	if (GCached)
	{
		GCached->AddToRoot();
	}
	return GCached;
}

void UOceanWorldSaveGame::WaitForWrites()
{
	if (GWrite.IsValid())
	{
		GWrite.Wait();
		GWrite = UE::Tasks::FTask();
	}
}

void UOceanWorldSaveGame::Save()
{
	WaitForWrites();
	UGameplayStatics::SaveGameToSlot(this, SlotName(), 0);
}

void UOceanWorldSaveGame::SaveInBackground()
{
	// Packed up here (quick), written to the disk on a worker thread (the slow part).
	TArray<uint8> Data;
	if (!UGameplayStatics::SaveGameToMemory(this, Data))
	{
		return;
	}
	WaitForWrites();
	const FString Slot = SlotName();
	GWrite = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Slot, Data = MoveTemp(Data)]()
	{
		if (ISaveGameSystem* System = IPlatformFeaturesModule::Get().GetSaveGameSystem())
		{
			System->SaveGame(false, *Slot, 0, Data);
		}
	}, UE::Tasks::ETaskPriority::BackgroundNormal);
}

const FOceanWorldRecord* UOceanWorldSaveGame::Find(int32 Seed) const
{
	return Worlds.FindByPredicate([Seed](const FOceanWorldRecord& R) { return R.Seed == Seed; });
}

FOceanWorldRecord& UOceanWorldSaveGame::Touch(int32 Seed)
{
	const int32 Index = Worlds.IndexOfByPredicate([Seed](const FOceanWorldRecord& R) { return R.Seed == Seed; });
	FOceanWorldRecord Record;
	if (Index != INDEX_NONE)
	{
		Record = Worlds[Index];
		Worlds.RemoveAt(Index);
	}
	else
	{
		Record.Seed = Seed;
	}
	Record.LastPlayed = FDateTime::Now();
	Worlds.Insert(MoveTemp(Record), 0);
	if (Worlds.Num() > MaxWorlds)
	{
		Worlds.SetNum(MaxWorlds);
	}
	return Worlds[0];
}
