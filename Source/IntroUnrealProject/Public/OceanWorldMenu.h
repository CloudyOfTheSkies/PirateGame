#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "OceanWorldMenu.generated.h"

class AProceduralOceanWorld;
class SPixelText;
class SPixelTitle;
class SEditableText;
class SWidgetSwitcher;
class SScrollBox;
class SVerticalBox;

/** The menu's screens. */
UENUM()
enum class EOceanMenuPage : uint8
{
	Games,      // This Voyage: the voyage so far and how to sail (what Esc opens while playing)
	Main,       // the title screen with no page open (the main menu level); while playing, the same as Games
	OtherGames, // Ship's Log: your voyages, to carry on with any of them, and the project's other levels
	Settings,   // Captain's Orders: two tabs, The Ship (game settings) and The Captain (player settings)
	Character,  // Your Pirate: how your pirate looks (OceanCharacterPage), with the camera in front of them
	NewGame,    // Set Sail: chart a new world (its name, seed, size, admin, the season it starts in, alone or with a crew)
};

/**
 * The ocean world's menus (built in code), in the captain's-cabin look of OceanPixelUI: a board of brass plaques down
 * the left (the game's name carved at its top) and the page that is open on the right.
 *  - On the main menu level (title mode) the sea and a ship show through the right: Continue Voyage, Set Sail,
 *    Ship's Log, Captain's Orders and Abandon Ship. Starting or loading a voyage opens the ocean world level.
 *  - While playing, Esc opens it on This Voyage: Back on Deck, This Voyage, Ship's Log, Set Sail, Your Pirate,
 *    Captain's Orders, Return to Port (save and go to the main menu) and Abandon Ship (save and quit).
 *  - A plaque opens its page (lit while open); a second click, or Esc, goes back.
 */
UCLASS()
class INTROUNREALPROJECT_API UOceanWorldMenu : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetOceanWorld(AProceduralOceanWorld* InWorld) { OceanWorld = InWorld; }
	/** The main menu level's menu: always up, over the sea, with no voyage under it. */
	void SetTitleMode(bool bTitle) { bTitleMode = bTitle; }
	bool IsTitleMode() const { return bTitleMode; }

	/** Show (pauses the game and frees the mouse) on This Voyage (the title screen in title mode), or hide the menu. */
	void Open(bool bPauseGame = true);
	void Close();
	bool IsOpen() const { return bOpen; }

	void ShowPage(EOceanMenuPage Page);
	EOceanMenuPage GetPage() const { return CurrentPage; }
	/** (Kept for the screenshot tour: the render distance is always on The Ship tab now.) */
	void SetRenderEditOpen(bool bOpenIt) { bPlayerTab = false; }
	/** Shows The Ship (game settings) or The Captain (player settings) tab of Captain's Orders. */
	void ShowSettingsTab(bool bPlayer);

	/** What the Esc key does while the menu is open: back from a page, and from This Voyage back to the game. */
	void HandleEscape();

	/** Carry on with an ocean world (Seed), or open another level. */
	void PlayChoice(int32 Seed, const FString& LevelPath);

	/** The level the voyages are sailed in, and the main menu's. */
	static const TCHAR* GameLevel();
	static const TCHAR* MenuLevel();

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual FReply NativeOnKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) override;

	void HandleQuit();
	void ReturnToPort();
	void ContinueVoyage();

private:
	/** The boards of This Voyage: how it is going, and the keys (Compact: smaller, for a narrow screen). */
	TSharedRef<SWidget> MakeVoyageBoard(bool bCompact);
	TSharedRef<SWidget> MakeControlsBoard(bool bCompact);
	/** The plaques down the left. */
	TSharedRef<SWidget> MakeSidebar();
	/** Fills in This Voyage (when the menu opens). */
	void RefreshVoyage();
	void FillOtherGames();
	/** Sets the render distance (m), keeps it in the save and shows it. */
	void SetRenderDistance(float Meters);
	void RefreshSettings();
	/** The new-world page: shows its choices, and sets sail with them. */
	void RefreshNewGame();
	void SetSail();
	void SetStatus(const FString& Text);
	/** The status line's words when nothing is happening. */
	FString IdleStatus() const;
	bool IsNightNow() const;
	/** The game's name (a Game setting), and the line under it: which page is open. */
	FString GameName() const;
	void RefreshTitle();

	TWeakObjectPtr<AProceduralOceanWorld> OceanWorld;
	bool bTitleMode = false;

	TSharedPtr<SWidgetSwitcher> Switcher;
	TSharedPtr<SPixelTitle> TitleText;
	// This Voyage's lines, one per size its boards are built at.
	TArray<TSharedPtr<SPixelText>> SeedTexts;
	TArray<TSharedPtr<SPixelText>> TimeTexts;
	TArray<TSharedPtr<SPixelText>> PlayedTexts;
	TArray<TSharedPtr<SPixelText>> WaypointsTexts;
	TArray<TSharedPtr<SPixelText>> VoyageHeadings;
	TArray<TSharedPtr<SPixelText>> DayNoteTexts;
	TSharedPtr<SPixelText> StatusText;
	TSharedPtr<SPixelText> PageNameText; // under the title: which page is open
	TSharedPtr<SPixelText> ContinueText; // under Continue Voyage: the voyage it carries on
	TSharedPtr<SScrollBox> OtherList;
	// Captain's Orders: which tab, and each line's value and how to read it.
	bool bPlayerTab = false;
	TSharedPtr<SWidgetSwitcher> SettingsTabs;
	TArray<TPair<TSharedPtr<SPixelText>, TFunction<FString()>>> SettingLines;
	TSharedPtr<SEditableText> PlayerNameEdit;
	TSharedPtr<SEditableText> GameNameEdit;
	/** Changes a setting of the game (FOceanSettings) and keeps it. */
	void ChangeSetting(TFunctionRef<void(struct FOceanSettings&)> Change);
	/** Unreal's own graphics settings (quality, frame rate, vsync, window, resolution) after a change. */
	void ApplyGraphics();
	// Set Sail: which of OceanMenu::WorldSizes, commands allowed, the season it starts in; and their lines.
	int32 NewSizeIndex = 8; // (the Earth's size)
	bool bNewAdmin = false;
	int32 NewSeason = 0;
	/** Its name and seed as typed (a number, or any words: they make a seed too), and alone or with a crew. */
	FString NewName;
	FString NewSeedText;
	bool bNewCrew = false;
	/** The seed the new world gets from what is typed (empty: a new random one). */
	int32 NewWorldSeed() const;
	/** Rolls a new random seed into the seed box. */
	void RollSeed();
	TArray<TSharedPtr<SEditableText>> NewNameEdits;
	TArray<TSharedPtr<SEditableText>> NewSeedEdits;
	TArray<TSharedPtr<SPixelText>> NewSizeTexts;
	TArray<TSharedPtr<SPixelText>> NewAdminTexts;
	TArray<TSharedPtr<SPixelText>> NewSeasonTexts;

	EOceanMenuPage CurrentPage = EOceanMenuPage::Games;
	bool bOpen = false;
	/** The menu paused the game when it opened (the Character page lets it run while it is up). */
	bool bPausedGame = true;
	/** Leaving the Character page: back to the player's own camera, and the look saved. */
	void LeaveCharacterPage();
	bool bLeaving = false;
};
