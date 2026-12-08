#include "OceanWorldSave.h"

#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"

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
	if (UGameplayStatics::DoesSaveGameExist(SlotName(), 0))
	{
		if (UOceanWorldSaveGame* Loaded = Cast<UOceanWorldSaveGame>(UGameplayStatics::LoadGameFromSlot(SlotName(), 0)))
		{
			return Loaded;
		}
	}
	return Cast<UOceanWorldSaveGame>(UGameplayStatics::CreateSaveGameObject(UOceanWorldSaveGame::StaticClass()));
}

void UOceanWorldSaveGame::Save()
{
	UGameplayStatics::SaveGameToSlot(this, SlotName(), 0);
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
