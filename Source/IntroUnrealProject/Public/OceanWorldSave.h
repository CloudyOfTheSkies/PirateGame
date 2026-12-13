#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "PirateLook.h"
#include "OceanWorldSave.generated.h"

/** A place the player marked in a world (F9 in the game, or the ocean.Waypoint console command). */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FOceanWaypoint
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Waypoint")
	FString Name;

	/** World position in cm (X = north, Y = east, Z = up, sea level at 0). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Waypoint")
	FVector Location = FVector::ZeroVector;
};

/** One ocean world the player has played: which seed, where they were and the places they marked. */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FOceanWorldRecord
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	int32 Seed = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	FDateTime LastPlayed;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	float MinutesPlayed = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	bool bHasPosition = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	FVector PlayerLocation = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	float PlayerYaw = 0.f;

	/** The hour (0-24) it was in this world when the player left (-1: not saved yet). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	float TimeOfDay = -1.f;

	/** The weather it was (an EOceanWeather, -1: not saved yet). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	int32 Weather = -1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	TArray<FOceanWaypoint> Waypoints;

	/** The calendar: the day it was when the player left (-1: not saved yet), and the day the world began. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	double WorldDay = -1.0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	double StartDay = 0.0;

	/** As it was made on the new-game screen: its size (km; 0: not saved, from before there was a choice), or endless. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	float WorldSizeKm = 0.f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	bool bEndless = true;

	/** Commands are allowed in this world (the Admin switch on the new-game screen), and who may use them. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	bool bAdmin = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	TArray<FString> Admins;

	/** Where the player has dug up buried treasure in this world (cm), and the gold doubloons they have. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	TArray<FVector> TreasuresFound;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	int32 Gold = 0;
};

/** The ocean worlds the player has played, most recent first (the menu's "Play Another Game" list). */
UCLASS()
class INTROUNREALPROJECT_API UOceanWorldSaveGame : public USaveGame
{
	GENERATED_BODY()

public:
	UPROPERTY()
	TArray<FOceanWorldRecord> Worlds;

	/** Settings: how far the land is drawn (m). */
	UPROPERTY()
	float RenderDistanceM = 10000.f;

	/** How the player's pirate looks (the menu's Character page), the same in every world. */
	UPROPERTY()
	FPirateLook Look;

	/** The player's name (for "/set admin <name>"). */
	UPROPERTY()
	FString PlayerName = TEXT("Captain");

	/** Load the saved worlds (or an empty list). */
	static UOceanWorldSaveGame* Load();
	void Save();

	const FOceanWorldRecord* Find(int32 Seed) const;
	/** The record for Seed (made if new), moved to the top of the list and stamped as played now. */
	FOceanWorldRecord& Touch(int32 Seed);

	static constexpr int32 MaxWorlds = 12;

private:
	static FString SlotName();
};
