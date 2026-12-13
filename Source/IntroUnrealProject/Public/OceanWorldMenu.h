#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "OceanWorldMenu.generated.h"

class AProceduralOceanWorld;
class SPixelText;
class SWidgetSwitcher;
class SScrollBox;
class SVerticalBox;

/** The menu's screens. */
UENUM()
enum class EOceanMenuPage : uint8
{
	Games,      // the voyage so far and the keys (what Esc opens)
	Main,       // (no longer a page of its own: shows the voyage)
	OtherGames, // Play Another Game: your other ocean worlds and the project's other levels
	Settings,   // Settings: the render distance
	Character,  // Pirate: how your pirate looks (OceanCharacterPage), with the camera in front of them
	NewGame,    // New Voyage: make a new world (its size, admin commands, the season it starts in), then Set Sail
};

/**
 * The ocean world's game menu (built in code, no widget Blueprint needed), drawn in the pirate pixel-art style of
 * OceanPixelUI over the game: the title in the top left corner, a page in the middle, and a wooden rail along the
 * bottom with every choice in one row (Continue, New Voyage, Other Games, Settings, Quit).
 *  - Esc while playing opens it on the voyage: the voyage so far (world, time, time played, waypoints) and the keys.
 *  - Other Games and Settings open their page on parchment in the middle (their button lit); a second click, or Esc,
 *    goes back to the voyage. Settings: Render Distance opens a slider and buttons (100 m to 12,000 m).
 *  - Pirate opens the Character page: the camera swings round in front of the player and a board on the right
 *    changes how they look (the game runs on behind it, so the coat blows and the changes show).
 *  - Esc on the voyage, M anywhere, or Continue closes the menu.
 */
UCLASS()
class INTROUNREALPROJECT_API UOceanWorldMenu : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetOceanWorld(AProceduralOceanWorld* InWorld) { OceanWorld = InWorld; }

	/** Show (pauses the game and frees the mouse) on the Games screen, or hide the menu. */
	void Open(bool bPauseGame = true);
	void Close();
	bool IsOpen() const { return bOpen; }

	void ShowPage(EOceanMenuPage Page);
	EOceanMenuPage GetPage() const { return CurrentPage; }
	/** Opens (or folds away) the slider under Render Distance on the Settings page. */
	void SetRenderEditOpen(bool bOpenIt) { bRenderEditOpen = bOpenIt; }

	/** What the Esc key does while the menu is open: back to the voyage, and from the voyage back to the game. */
	void HandleEscape();

	/** Start an ocean world from a seed (bContinue: put the player back where they were in it) or another level. */
	void PlayChoice(int32 Seed, const FString& LevelPath);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual FReply NativeOnKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent) override;

	void HandleNewGame();
	void HandleQuit();

private:
	/**
	 * The board on the Games screen: world, time of day, time played and waypoints, then the keys. Step: which of
	 * OceanMenu::BoardSizes (each board is built at every size and shows the biggest that fits the screen).
	 */
	TSharedRef<SWidget> MakeVoyageBoard(int32 Step);
	/** The board beside it: how to play. */
	TSharedRef<SWidget> MakeControlsBoard(int32 Step);
	/** Fills in the voyage board (when the menu opens). */
	void RefreshVoyage();
	void FillOtherGames();
	/** Sets the render distance (m), keeps it in the save and shows it. */
	void SetRenderDistance(float Meters);
	void RefreshSettings();
	/** The new-world page: shows its choices, and sets sail with them. */
	void RefreshNewGame();
	void SetSail();
	void SetStatus(const FString& Text);
	bool IsNightNow() const;

	TWeakObjectPtr<AProceduralOceanWorld> OceanWorld;

	TSharedPtr<SWidgetSwitcher> Switcher;
	// The voyage board's lines, one per size the board is built at.
	TArray<TSharedPtr<SPixelText>> SeedTexts;
	TArray<TSharedPtr<SPixelText>> TimeTexts;
	TArray<TSharedPtr<SPixelText>> PlayedTexts;
	TArray<TSharedPtr<SPixelText>> WaypointsTexts;
	TSharedPtr<SPixelText> StatusText;
	TSharedPtr<SPixelText> PageNameText; // under the title: which page is open
	TSharedPtr<SScrollBox> OtherList;
	// The settings page's button and number, one per size the page is built at.
	TArray<TSharedPtr<SPixelText>> RenderButtonTexts;
	TArray<TSharedPtr<SPixelText>> RenderValueTexts;
	/** The slider and buttons under Render Distance are open. */
	bool bRenderEditOpen = false;
	// The new world: which of OceanMenu::WorldSizes, commands allowed, the season it starts in; and their lines.
	int32 NewSizeIndex = 8; // (the Earth's size)
	bool bNewAdmin = false;
	int32 NewSeason = 0;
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
