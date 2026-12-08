#include "OceanWorldMenu.h"

#include "OceanPixelUI.h"
#include "ProceduralOceanWorld.h"
#include "OceanWorldSave.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

namespace OceanMenu
{
	using namespace OceanPixelUI;

	constexpr float PanelWidth = 600.f;
	constexpr float FrameScale = 3.f;
	constexpr float TextScale = 2.f;

	// Paint on the planks: a little green for a new voyage, sea-blue for the other games, red for quitting.
	const FLinearColor NewGameTint(0.8f, 1.f, 0.72f);
	const FLinearColor OtherTint(0.76f, 0.9f, 1.f);
	const FLinearColor PlainTint(1.f, 1.f, 1.f);
	const FLinearColor QuitTint(1.f, 0.62f, 0.55f);
	const FLinearColor WorldTint(0.82f, 1.f, 0.95f);

	/** "Lvl_ThirdPerson" -> "Third Person", "Castlelevel" -> "Castlelevel". */
	static FString PrettyLevelName(const FString& Name)
	{
		FString N = Name;
		for (const TCHAR* Prefix : { TEXT("Lvl_"), TEXT("LVL_"), TEXT("Map_"), TEXT("L_") })
		{
			N.RemoveFromStart(Prefix);
		}
		N.ReplaceInline(TEXT("_"), TEXT(" "));
		FString Out;
		for (int32 i = 0; i < N.Len(); ++i)
		{
			const TCHAR C = N[i];
			if (i > 0 && FChar::IsUpper(C) && FChar::IsLower(N[i - 1]))
			{
				Out.AppendChar(TEXT(' '));
			}
			Out.AppendChar(C);
		}
		return Out;
	}

	/** Every level (map) in the project's content except the ocean world itself, as long package names. */
	static TArray<FString> FindOtherLevels(const FString& Exclude)
	{
		TSet<FString> Found;
		IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
		TArray<FAssetData> Maps;
		Registry.GetAssetsByClass(UWorld::StaticClass()->GetClassPathName(), Maps, true);
		for (const FAssetData& A : Maps)
		{
			const FString Package = A.PackageName.ToString();
			if (Package.StartsWith(TEXT("/Game/")))
			{
				Found.Add(Package);
			}
		}
		// Uncooked runs may not have scanned the content yet: look at the files too.
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *FPaths::ProjectContentDir(), TEXT("*.umap"), true, false);
		for (const FString& File : Files)
		{
			FString Package;
			if (FPackageName::TryConvertFilenameToLongPackageName(File, Package))
			{
				Found.Add(Package);
			}
		}
		TArray<FString> Out;
		for (const FString& P : Found)
		{
			if (!P.Equals(Exclude, ESearchCase::IgnoreCase) && !P.Contains(TEXT("/__ExternalActors__/")) && !P.Contains(TEXT("/Developers/")))
			{
				Out.Add(P);
			}
		}
		Out.Sort([](const FString& A, const FString& B) { return FPackageName::GetShortName(A) < FPackageName::GetShortName(B); });
		return Out;
	}

	/** A plank button with its label burnt into it. */
	static TSharedRef<SWidget> PlankButton(const FString& Label, const FLinearColor& Tint, TFunction<void()> OnClick)
	{
		return SNew(SPixelButton)
			.Scale(FrameScale)
			.Tint(Tint)
			.Padding(FMargin(8.f, 3.f))
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				SNew(SPixelText)
				.Text(Label)
				.Scale(3.f)
				.Color(Color::Bone())
				.ShadowColor(Color::DarkOutline())
				.Justification(ETextJustify::Center)
			];
	}

	/** Words on the parchment that work as a button: red while the mouse is on them. */
	static TSharedRef<SWidget> InkLink(const FString& Label, TFunction<void()> OnClick)
	{
		TSharedRef<TWeakPtr<SButton>> Self = MakeShared<TWeakPtr<SButton>>();
		TSharedRef<SButton> Button = SNew(SButton)
			.ButtonStyle(&InvisibleButtonStyle())
			.ContentPadding(FMargin(4.f, 2.f))
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				SNew(SPixelText)
				.Text(Label)
				.Scale(TextScale)
				.Color_Lambda([Self]()
				{
					const TSharedPtr<SButton> B = Self->Pin();
					return B.IsValid() && B->IsHovered() ? Color::RedInk() : Color::FadedInk();
				})
			];
		*Self = Button;
		return Button;
	}
}

// ----------------------------------------------------------------------------------------------------
// Building the screens
// ----------------------------------------------------------------------------------------------------

TSharedRef<SVerticalBox> UOceanWorldMenu::MakePage(const FString& Title, const FString& Subtitle)
{
	using namespace OceanPixelUI;
	// Short titles big between two skulls; long ones smaller on their own so they fit.
	const bool bShort = Title.Len() <= 12;
	const EVisibility Skulls = bShort ? EVisibility::Visible : EVisibility::Collapsed;
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)
			[
				SNew(SPixelIcon).Icon(EIcon::Skull).Scale(3.f).Visibility(Skulls)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SPixelText).Text(Title).Scale(bShort ? 4.f : 3.f).Color(Color::Gold()).OutlineColor(Color::DarkOutline()).ShadowColor(FLinearColor(0.f, 0.f, 0.f, 0.4f))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.f, 0.f, 0.f, 0.f)
			[
				SNew(SPixelIcon).Icon(EIcon::Skull).Scale(3.f).Visibility(Skulls)
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 8.f, 0.f, 4.f)
		[
			SNew(SPixelText).Text(Subtitle).Scale(3.f).Color(Color::RedInk()).Justification(ETextJustify::Center)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 2.f, 0.f, 14.f)
		[
			SNew(SPixelRope).Scale(2.f)
		];
}

TSharedRef<SWidget> UOceanWorldMenu::RebuildWidget()
{
	using namespace OceanMenu;
	using namespace OceanPixelUI;
	const TWeakObjectPtr<UOceanWorldMenu> Weak(this);
	auto Call = [Weak](TFunction<void(UOceanWorldMenu&)> Fn)
	{
		return [Weak, Fn]()
		{
			if (UOceanWorldMenu* M = Weak.Get())
			{
				Fn(*M);
			}
		};
	};

	// Screen 1, Games: what to play.
	TSharedRef<SVerticalBox> Games = MakePage(TEXT("OCEAN WORLD"), TEXT("Games"));
	Games->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 10.f)
	[
		SAssignNew(SeedText, SPixelText).Scale(TextScale).Color(Color::Ink()).Justification(ETextJustify::Center)
	];
	Games->AddSlot().AutoHeight().Padding(0.f, 5.f)[PlankButton(TEXT("New Game"), NewGameTint, Call([](UOceanWorldMenu& M) { M.HandleNewGame(); }))];
	Games->AddSlot().AutoHeight().Padding(0.f, 5.f)[PlankButton(TEXT("Play Another Game"), OtherTint, Call([](UOceanWorldMenu& M) { M.ShowPage(EOceanMenuPage::OtherGames); }))];
	Games->AddSlot().AutoHeight().Padding(0.f, 5.f)[PlankButton(TEXT("Esc"), PlainTint, Call([](UOceanWorldMenu& M) { M.ShowPage(EOceanMenuPage::Main); }))];
	Games->AddSlot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 10.f, 0.f, 0.f)[InkLink(TEXT("Back to the game (M)"), Call([](UOceanWorldMenu& M) { M.Close(); }))];
	Games->AddSlot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
	[
		SAssignNew(StatusText, SPixelText).Text(TEXT("Esc opens the main menu")).Scale(TextScale).Color(Color::FadedInk())
		.Justification(ETextJustify::Center).WrapWidth(PanelWidth - 120.f)
	];

	// Screen 2, the main menu.
	TSharedRef<SVerticalBox> Main = MakePage(TEXT("OCEAN WORLD"), TEXT("Main Menu"));
	Main->AddSlot().AutoHeight().Padding(0.f, 5.f)[PlankButton(TEXT("Games"), OtherTint, Call([](UOceanWorldMenu& M) { M.ShowPage(EOceanMenuPage::Games); }))];
	Main->AddSlot().AutoHeight().Padding(0.f, 5.f)[PlankButton(TEXT("Quit"), QuitTint, Call([](UOceanWorldMenu& M) { M.HandleQuit(); }))];
	Main->AddSlot().AutoHeight().Padding(0.f, 14.f, 0.f, 0.f)
	[
		SNew(SPixelText).Text(TEXT("Esc goes back to Games")).Scale(TextScale).Color(Color::FadedInk()).Justification(ETextJustify::Center)
	];

	// Screen 3, Play Another Game: the ocean worlds you have played and the project's other levels.
	TSharedRef<SVerticalBox> Other = MakePage(TEXT("PLAY ANOTHER GAME"), TEXT("Pick a world or another game"));
	Other->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 10.f)
	[
		SNew(SBox)
		.MaxDesiredHeight(380.f)
		[
			SAssignNew(OtherList, SScrollBox)
			.ScrollBarStyle(&ScrollBarStyle())
			.ScrollBarThickness(FVector2D(10.f, 10.f))
		]
	];
	Other->AddSlot().AutoHeight().Padding(0.f, 5.f)[PlankButton(TEXT("Back"), PlainTint, Call([](UOceanWorldMenu& M) { M.ShowPage(EOceanMenuPage::Games); }))];

	// A dark veil over the game, the framed parchment in the middle.
	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SImage)
			.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.02f, 0.012f, 0.004f, 0.62f)))
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SBox)
			.WidthOverride(PanelWidth)
			[
				SNew(SPixelFrame)
				.Frame(EFrame::Panel)
				.Scale(FrameScale)
				.Padding(FMargin(6.f, 5.f))
				[
					SAssignNew(Switcher, SWidgetSwitcher)
					+ SWidgetSwitcher::Slot()[Games]
					+ SWidgetSwitcher::Slot()[Main]
					+ SWidgetSwitcher::Slot()[Other]
				]
			]
		];
}

void UOceanWorldMenu::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Switcher.Reset();
	SeedText.Reset();
	StatusText.Reset();
	OtherList.Reset();
}

// ----------------------------------------------------------------------------------------------------
// Opening, closing and moving between screens
// ----------------------------------------------------------------------------------------------------

void UOceanWorldMenu::Open(bool bPauseGame)
{
	APlayerController* PC = GetOwningPlayer();
	if (bOpen || !PC)
	{
		return;
	}
	bOpen = true;
	if (!IsInViewport())
	{
		AddToViewport(100); // builds the widget on first open
	}
	if (SeedText.IsValid() && OceanWorld.IsValid())
	{
		SeedText->SetText(FString::Printf(TEXT("World seed %d"), OceanWorld->World.Seed));
		OceanWorld->SaveProgress(); // so the list of worlds is up to date
	}
	SetVisibility(ESlateVisibility::Visible);
	SetIsFocusable(true);
	ShowPage(EOceanMenuPage::Games);
	FInputModeUIOnly Mode;
	Mode.SetWidgetToFocus(TakeWidget());
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PC->SetInputMode(Mode);
	PC->SetShowMouseCursor(true);
	PC->SetPause(bPauseGame);
}

void UOceanWorldMenu::Close()
{
	APlayerController* PC = GetOwningPlayer();
	if (!bOpen)
	{
		return;
	}
	bOpen = false;
	SetVisibility(ESlateVisibility::Collapsed);
	if (PC)
	{
		PC->SetPause(false);
		PC->SetInputMode(FInputModeGameOnly());
		PC->SetShowMouseCursor(false);
	}
}

void UOceanWorldMenu::ShowPage(EOceanMenuPage Page)
{
	CurrentPage = Page;
	if (!Switcher.IsValid())
	{
		return;
	}
	if (Page == EOceanMenuPage::OtherGames)
	{
		FillOtherGames();
	}
	Switcher->SetActiveWidgetIndex(int32(Page));
	// The button that was clicked may just have been hidden: keep the keyboard on the menu so Esc still works.
	if (bOpen)
	{
		SetKeyboardFocus();
	}
}

void UOceanWorldMenu::HandleEscape()
{
	switch (CurrentPage)
	{
	case EOceanMenuPage::Games: ShowPage(EOceanMenuPage::Main); break;
	case EOceanMenuPage::Main: ShowPage(EOceanMenuPage::Games); break;
	case EOceanMenuPage::OtherGames: ShowPage(EOceanMenuPage::Games); break;
	}
}

FReply UOceanWorldMenu::NativeOnKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	if (Key == EKeys::Escape || Key == EKeys::Gamepad_FaceButton_Right)
	{
		HandleEscape();
		return FReply::Handled();
	}
	if (Key == EKeys::M || Key == EKeys::Gamepad_Special_Right)
	{
		Close();
		return FReply::Handled();
	}
	if (Key == EKeys::F12 && OceanWorld.IsValid())
	{
		OceanWorld->ToggleDebugOverlay();
		return FReply::Handled();
	}
	return Super::NativeOnKeyDown(Geometry, KeyEvent);
}

void UOceanWorldMenu::SetStatus(const FString& Text)
{
	if (StatusText.IsValid())
	{
		StatusText->SetText(Text);
	}
}

void UOceanWorldMenu::FillOtherGames()
{
	using namespace OceanMenu;
	using namespace OceanPixelUI;
	if (!OtherList.IsValid())
	{
		return;
	}
	OtherList->ClearChildren();
	const TWeakObjectPtr<UOceanWorldMenu> Weak(this);
	constexpr float DetailWrap = PanelWidth - 150.f;

	auto Heading = [this, DetailWrap](const FString& Text)
	{
		OtherList->AddSlot().Padding(2.f, 10.f, 0.f, 4.f)
		[
			SNew(SPixelText).Text(Text).Scale(TextScale).Color(Color::RedInk()).WrapWidth(DetailWrap + 30.f)
		];
	};
	auto Entry = [this, Weak, DetailWrap](const FString& Label, const FString& Detail, const FLinearColor& Tint, int32 Seed, const FString& Level)
	{
		OtherList->AddSlot().Padding(0.f, 3.f, 14.f, 3.f)
		[
			SNew(SPixelButton)
			.Scale(2.f)
			.Tint(Tint)
			.Padding(FMargin(6.f, 3.f))
			.OnClicked_Lambda([Weak, Seed, Level]()
			{
				if (UOceanWorldMenu* M = Weak.Get())
				{
					M->PlayChoice(Seed, Level);
				}
				return FReply::Handled();
			})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SPixelText).Text(Label).Scale(TextScale).Color(Color::Bone()).ShadowColor(Color::DarkOutline())
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f, 0.f, 0.f)
				[
					SNew(SPixelText).Text(Detail).Scale(TextScale).Color(Color::Sand()).ShadowColor(Color::DarkOutline()).WrapWidth(DetailWrap)
				]
			]
		];
	};

	// Ocean worlds played before, newest first; each carries on where you left off.
	const int32 Current = OceanWorld.IsValid() ? OceanWorld->World.Seed : 0;
	Heading(TEXT("YOUR OCEAN WORLDS (carry on where you were)"));
	int32 NumWorlds = 0;
	if (UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
	{
		for (const FOceanWorldRecord& R : Save->Worlds)
		{
			if (R.Seed == Current)
			{
				continue;
			}
			const FString Detail = FString::Printf(TEXT("Played %s - %d min - %d waypoint%s"), *R.LastPlayed.ToString(TEXT("%d %b %H:%M")),
				FMath::RoundToInt(R.MinutesPlayed), R.Waypoints.Num(), R.Waypoints.Num() == 1 ? TEXT("") : TEXT("s"));
			Entry(FString::Printf(TEXT("Ocean world %d"), R.Seed), Detail, WorldTint, R.Seed, FString());
			++NumWorlds;
		}
	}
	if (NumWorlds == 0)
	{
		OtherList->AddSlot().Padding(2.f, 2.f)
		[
			SNew(SPixelText).Text(TEXT("Worlds you make with New Game show up here.")).Scale(TextScale).Color(Color::FadedInk()).WrapWidth(DetailWrap)
		];
	}

	// The other levels in this project.
	FString OwnLevel;
	if (const UWorld* W = GetWorld())
	{
		OwnLevel = UWorld::RemovePIEPrefix(W->GetOutermost()->GetName());
	}
	const TArray<FString> Levels = FindOtherLevels(OwnLevel);
	if (Levels.Num() > 0)
	{
		Heading(TEXT("OTHER GAMES IN THIS PROJECT"));
		for (const FString& Level : Levels)
		{
			Entry(PrettyLevelName(FPackageName::GetShortName(Level)), FPackageName::GetLongPackagePath(Level), OtherTint, 0, Level);
		}
	}
	OtherList->ScrollToStart();
}

// ----------------------------------------------------------------------------------------------------
// Buttons
// ----------------------------------------------------------------------------------------------------

void UOceanWorldMenu::HandleNewGame()
{
	if (bLeaving || !OceanWorld.IsValid())
	{
		return;
	}
	bLeaving = true;
	// A fresh world: any seed but the current one.
	int32 Seed = OceanWorld->World.Seed;
	while (Seed == OceanWorld->World.Seed)
	{
		Seed = FMath::RandRange(1, 999999);
	}
	SetStatus(FString::Printf(TEXT("Creating world %d..."), Seed));
	if (APlayerController* PC = GetOwningPlayer())
	{
		PC->SetPause(false);
	}
	OceanWorld->PlayWorld(Seed, false);
}

void UOceanWorldMenu::PlayChoice(int32 Seed, const FString& LevelPath)
{
	if (bLeaving)
	{
		return;
	}
	bLeaving = true;
	if (APlayerController* PC = GetOwningPlayer())
	{
		PC->SetPause(false);
	}
	if (LevelPath.IsEmpty())
	{
		if (OceanWorld.IsValid())
		{
			OceanWorld->PlayWorld(Seed, true);
		}
		return;
	}
	if (OceanWorld.IsValid())
	{
		OceanWorld->SaveProgress();
	}
	// Another level: give it the normal game controls back.
	if (APlayerController* PC = GetOwningPlayer())
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->SetShowMouseCursor(false);
	}
	UGameplayStatics::OpenLevel(this, FName(*LevelPath), true);
}

void UOceanWorldMenu::HandleQuit()
{
	if (bLeaving)
	{
		return;
	}
	bLeaving = true;
	if (OceanWorld.IsValid())
	{
		OceanWorld->SaveProgress();
	}
	UKismetSystemLibrary::QuitGame(this, GetOwningPlayer(), EQuitPreference::Quit, false);
}
