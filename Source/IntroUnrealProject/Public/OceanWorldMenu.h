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
	Games,      // Esc while playing: New Game / Play Another Game / Esc
	Main,       // Esc on the games screen: Quit / Games
	OtherGames, // Play Another Game: your other ocean worlds and the project's other levels
};

/**
 * The ocean world's game menu (built in code, no widget Blueprint needed), drawn in the pirate pixel-art style of
 * OceanPixelUI: a wooden frame with gold corners round a parchment, plank buttons and a pixel font.
 *  - Esc while playing opens the Games screen: New Game, Play Another Game, Esc.
 *  - Esc (the key or the button) there opens the Main menu: Quit, Games. Games goes back to the Games screen.
 *  - M (or "Back to the game") closes the menu from any screen.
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

	/** What the Esc key does while the menu is open: Games -> Main -> Games; Play Another Game -> Games. */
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
	/** A screen: the title between two skulls, its name under it, a rope, then whatever the screen holds. */
	TSharedRef<SVerticalBox> MakePage(const FString& Title, const FString& Subtitle);
	void FillOtherGames();
	void SetStatus(const FString& Text);

	TWeakObjectPtr<AProceduralOceanWorld> OceanWorld;

	TSharedPtr<SWidgetSwitcher> Switcher;
	TSharedPtr<SPixelText> SeedText;
	TSharedPtr<SPixelText> StatusText;
	TSharedPtr<SScrollBox> OtherList;

	EOceanMenuPage CurrentPage = EOceanMenuPage::Games;
	bool bOpen = false;
	bool bLeaving = false;
};
