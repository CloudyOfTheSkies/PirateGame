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

/**
 * The menu's settings that are the game's own (graphics quality, frame rate, the window and resolution are Unreal's own
 * game user settings): kept in the save, the same in every world. See AProceduralOceanWorld::ApplySettings.
 */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FOceanSettings
{
	GENERATED_BODY()

	// --- Game settings ---

	/** The game's name: carved on the title, and on the window and the menus. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Game")
	FString GameName = TEXT("Ocean World");

	/** Brightness: the display gamma (1.6 dark .. 3.0 bright; 2.2 as it was made). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Game")
	float Brightness = 2.2f;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Game")
	bool bMotionBlur = true;
	/** Real minutes a whole day and night lasts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Game")
	float DayLengthMinutes = 120.f;
	/** 0 the weather changes by itself; else always this weather (an EOceanWeather + 1). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Game")
	int32 WeatherMode = 0;
	/** How often the game saves where you are (minutes; 0 only when you leave). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Game")
	int32 AutosaveMinutes = 2;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Game")
	bool bShowFps = false;
	/** 0..1 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Game")
	float MasterVolume = 1.f;

	// --- Player settings ---

	/** How fast the mouse (and stick) turns the view: 1 as it was made. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player")
	float MouseSensitivity = 1.f;
	/** Mouse up looks down. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player")
	bool bInvertLook = false;
	/** Degrees across the screen. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player")
	float FieldOfView = 90.f;
	/** How far behind the pirate the camera rides: times its own distance (0.5 close .. 1.8 far). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player")
	float CameraDistance = 1.f;
	/** The clock in 24 hours (14:30) or 12 (2:30 pm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player")
	bool bClock24 = true;
	/** The small map in the corner. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player")
	bool bMinimap = true;
	/** The welcome message and the keys at the start of a voyage. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Player")
	bool bHints = true;
};

/** One ocean world the player has played: which seed, where they were and the places they marked. */
USTRUCT(BlueprintType)
struct INTROUNREALPROJECT_API FOceanWorldRecord
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	int32 Seed = 0;
	/** The name it was given on the new-game screen (empty: "Ocean world <seed>"). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	FString Name;
	/** Made as a crew's voyage (not yet: every voyage is a lone landlubber's for now). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "World")
	bool bCrew = false;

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
	/** The menu's Game and Player settings. */
	UPROPERTY()
	FOceanSettings Settings;

	/**
	 * The saved worlds (or an empty list). Read from the disk once: every caller after that gets the same object, so a
	 * change made through one is seen by all, and the menus never wait on the disk.
	 */
	static UOceanWorldSaveGame* Load();
	/** Writes it now (and waits for any write still going on in the background first). */
	void Save();
	/** Writes it on a worker thread (autosaves, the menu opening): the game does not stop for the disk. */
	void SaveInBackground();
	/** Waits for a background write to finish. */
	static void WaitForWrites();

	const FOceanWorldRecord* Find(int32 Seed) const;
	/** The record for Seed (made if new), moved to the top of the list and stamped as played now. */
	FOceanWorldRecord& Touch(int32 Seed);

	static constexpr int32 MaxWorlds = 12;

private:
	static FString SlotName();
};
