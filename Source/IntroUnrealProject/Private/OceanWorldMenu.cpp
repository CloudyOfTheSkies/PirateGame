#include "OceanWorldMenu.h"

#include "OceanPixelUI.h"
#include "OceanSkyCycle.h"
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
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

namespace OceanMenu
{
	using namespace OceanPixelUI;

	// Sizes (in the chunky pixels of the first design; the art is drawn with as many fine pixels as that size allows).
	constexpr float FrameScale = 5.f;   // the big wooden frame
	constexpr float ButtonScale = 5.f;  // the plank buttons
	constexpr float ButtonText = 5.f;
	constexpr float BodyText = 4.f;
	constexpr float SmallText = 3.f;
	constexpr float BoardScale = 4.f;   // the boards on the right
	// The panel fills this much of the screen's width and height.
	constexpr float ScreenShareX = 0.86f, ScreenShareY = 0.88f;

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

	/** A big plank button with its label burnt into it. */
	static TSharedRef<SWidget> PlankButton(const FString& Label, const FLinearColor& Tint, TFunction<void()> OnClick)
	{
		return SNew(SPixelButton)
			.Scale(ButtonScale)
			.Tint(Tint)
			.Padding(FMargin(10.f, 3.f))
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				SNew(SPixelText)
				.Text(Label)
				.Scale(ButtonText)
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
			.ContentPadding(FMargin(6.f, 3.f))
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				SNew(SPixelText)
				.Text(Label)
				.Scale(BodyText)
				.Color_Lambda([Self]()
				{
					const TSharedPtr<SButton> B = Self->Pin();
					return B.IsValid() && B->IsHovered() ? Color::RedInk() : Color::FadedInk();
				})
			];
		*Self = Button;
		return Button;
	}

	/** An icon in a box as wide as the widest icon, so the lines of a board start level. */
	static TSharedRef<SWidget> IconCell(const TSharedRef<SWidget>& Icon)
	{
		return SNew(SBox)
			.WidthOverride_Lambda([]() { return FOptionalSize(17.f * Unit(BoardScale)); })
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				Icon
			];
	}

	/** A gold heading on a board. */
	static TSharedRef<SWidget> BoardHeading(const FString& Text)
	{
		return SNew(SPixelText).Text(Text).Scale(5.f).Color(Color::Gold()).ShadowColor(Color::DarkOutline());
	}

	struct FKeyLine
	{
		const TCHAR* Key;
		const TCHAR* Value;
	};

	/** Keys and what they do, in two columns. */
	static TSharedRef<SWidget> KeyList(std::initializer_list<FKeyLine> Keys)
	{
		TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		for (const FKeyLine& K : Keys)
		{
			Box->AddSlot().AutoHeight().Padding(0.f, 3.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.34f)
				[
					SNew(SPixelText).Text(K.Key).Scale(BodyText).Color(Color::Gold()).ShadowColor(Color::DarkOutline())
				]
				+ SHorizontalBox::Slot().FillWidth(0.66f)
				[
					SNew(SPixelText).Text(K.Value).Scale(BodyText).Color(Color::Bone()).ShadowColor(Color::DarkOutline())
				]
			];
		}
		return Box;
	}
}

// ----------------------------------------------------------------------------------------------------
// Building the screens
// ----------------------------------------------------------------------------------------------------

TSharedRef<SVerticalBox> UOceanWorldMenu::MakePage(const FString& Title, const FString& Subtitle)
{
	using namespace OceanPixelUI;
	// Short titles big between two skulls; long ones a little smaller.
	const bool bShort = Title.Len() <= 12;
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot()
		.AutoHeight()
		.HAlign(HAlign_Center)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 24.f, 0.f)
			[
				SNew(SPixelIcon).Icon(EIcon::Skull).Scale(bShort ? 5.f : 4.f)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SPixelText).Text(Title).Scale(bShort ? 8.f : 7.f).Color(Color::Gold()).OutlineColor(Color::DarkOutline()).ShadowColor(FLinearColor(0.f, 0.f, 0.f, 0.4f))
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(24.f, 0.f, 0.f, 0.f)
			[
				SNew(SPixelIcon).Icon(EIcon::Skull).Scale(bShort ? 5.f : 4.f)
			]
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 10.f, 0.f, 6.f)
		[
			SNew(SPixelText).Text(Subtitle).Scale(5.f).Color(Color::RedInk()).Justification(ETextJustify::Center)
		]
		+ SVerticalBox::Slot()
		.AutoHeight()
		.Padding(0.f, 4.f, 0.f, 18.f)
		[
			SNew(SPixelRope).Scale(4.f)
		];
}

bool UOceanWorldMenu::IsNightNow() const
{
	const UOceanSkyCycle* Sky = OceanWorld.IsValid() ? OceanWorld->GetSkyCycle() : nullptr;
	return Sky && Sky->IsNight();
}

TSharedRef<SWidget> UOceanWorldMenu::MakeVoyageBoard()
{
	using namespace OceanMenu;
	using namespace OceanPixelUI;
	const TWeakObjectPtr<UOceanWorldMenu> Weak(this);
	auto Line = [](const TSharedRef<SWidget>& Icon, TSharedPtr<SPixelText>& Out)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 18.f, 0.f)[IconCell(Icon)]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SAssignNew(Out, SPixelText).Scale(BodyText).Color(Color::Bone()).ShadowColor(Color::DarkOutline()).WrapWidth(560.f)
			];
	};
	// The sun by day, the moon by night.
	const TSharedRef<SWidget> SunOrMoon = SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SPixelIcon).Icon(EIcon::Sun).Scale(BoardScale)
			.Visibility_Lambda([Weak]() { return Weak.IsValid() && Weak->IsNightNow() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
		]
		+ SOverlay::Slot()
		[
			SNew(SPixelIcon).Icon(EIcon::Moon).Scale(BoardScale)
			.Visibility_Lambda([Weak]() { return Weak.IsValid() && Weak->IsNightNow() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
		];
	return SNew(SPixelFrame)
		.Frame(EFrame::Log)
		.Scale(BoardScale)
		.Padding(FMargin(7.f, 6.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[BoardHeading(TEXT("THE VOYAGE"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 16.f, 0.f, 0.f)[Line(SNew(SPixelIcon).Icon(EIcon::Anchor).Scale(BoardScale), SeedText)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)[Line(SunOrMoon, TimeText)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)[Line(SNew(SPixelIcon).Icon(EIcon::Coin).Scale(BoardScale), PlayedText)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)[Line(SNew(SPixelIcon).Icon(EIcon::XMark).Scale(BoardScale), WaypointsText)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 22.f, 0.f, 14.f)[SNew(SPixelRope).Scale(3.f)]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SPixelText).Text(TEXT("All the keys are on the Main Menu (Esc).")).Scale(SmallText).Color(Color::Sand()).ShadowColor(Color::DarkOutline())
				.WrapWidth(600.f)
			]
		];
}

TSharedRef<SWidget> UOceanWorldMenu::MakeControlsBoard()
{
	using namespace OceanMenu;
	return SNew(SPixelFrame)
		.Frame(EFrame::Log)
		.Scale(BoardScale)
		.Padding(FMargin(7.f, 6.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[BoardHeading(TEXT("HOW TO PLAY"))]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 14.f, 0.f, 0.f)
			[
				KeyList({ { TEXT("W A S D"), TEXT("walk and swim") }, { TEXT("Mouse"), TEXT("look around") }, { TEXT("Space"), TEXT("jump, swim up") },
					{ TEXT("C / Ctrl"), TEXT("dive down") }, { TEXT("F"), TEXT("fly on or off") }, { TEXT("F9"), TEXT("save this spot") },
					{ TEXT("F7"), TEXT("go to a saved spot") }, { TEXT("F12"), TEXT("captain's log") }, { TEXT("M"), TEXT("back to the game") } })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 22.f, 0.f, 0.f)
			[
				SNew(SPixelText).Text(TEXT("A whole day and night pass in two hours of play.")).Scale(SmallText).Color(Color::Sand()).ShadowColor(Color::DarkOutline())
				.WrapWidth(600.f)
			]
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
	auto Buttons = [](std::initializer_list<TSharedRef<SWidget>> List)
	{
		TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		for (const TSharedRef<SWidget>& W : List)
		{
			Box->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 18.f)[W];
		}
		return Box;
	};
	auto TwoColumns = [](const TSharedRef<SWidget>& Left, const TSharedRef<SWidget>& Right)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.05f).Padding(0.f, 0.f, 36.f, 0.f)[Left]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Top)[Right];
	};

	// Screen 1, Games: what to play, and how the voyage is going.
	TSharedRef<SVerticalBox> Games = MakePage(TEXT("OCEAN WORLD"), TEXT("Games"));
	Games->AddSlot().FillHeight(1.f)
	[
		TwoColumns(
			Buttons({
				PlankButton(TEXT("New Game"), NewGameTint, Call([](UOceanWorldMenu& M) { M.HandleNewGame(); })),
				PlankButton(TEXT("Play Another Game"), OtherTint, Call([](UOceanWorldMenu& M) { M.ShowPage(EOceanMenuPage::OtherGames); })),
				PlankButton(TEXT("Main Menu (Esc)"), PlainTint, Call([](UOceanWorldMenu& M) { M.ShowPage(EOceanMenuPage::Main); })),
				PlankButton(TEXT("Back to the Game (M)"), WorldTint, Call([](UOceanWorldMenu& M) { M.Close(); })),
			}),
			MakeVoyageBoard())
	];
	Games->AddSlot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f)
	[
		SAssignNew(StatusText, SPixelText).Text(TEXT("Esc opens the main menu")).Scale(BodyText).Color(Color::FadedInk())
		.Justification(ETextJustify::Center).WrapWidth(1300.f)
	];

	// Screen 2, the main menu.
	TSharedRef<SVerticalBox> Main = MakePage(TEXT("OCEAN WORLD"), TEXT("Main Menu"));
	Main->AddSlot().FillHeight(1.f)
	[
		TwoColumns(
			Buttons({
				PlankButton(TEXT("Games"), OtherTint, Call([](UOceanWorldMenu& M) { M.ShowPage(EOceanMenuPage::Games); })),
				PlankButton(TEXT("Back to the Game (M)"), WorldTint, Call([](UOceanWorldMenu& M) { M.Close(); })),
				PlankButton(TEXT("Quit"), QuitTint, Call([](UOceanWorldMenu& M) { M.HandleQuit(); })),
			}),
			MakeControlsBoard())
	];
	Main->AddSlot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f)
	[
		SNew(SPixelText).Text(TEXT("Esc goes back to Games")).Scale(BodyText).Color(Color::FadedInk()).Justification(ETextJustify::Center)
	];

	// Screen 3, Play Another Game: the ocean worlds you have played and the project's other levels.
	TSharedRef<SVerticalBox> Other = MakePage(TEXT("PLAY ANOTHER GAME"), TEXT("Pick a world or another game"));
	Other->AddSlot().FillHeight(1.f).Padding(0.f, 0.f, 0.f, 14.f)
	[
		SAssignNew(OtherList, SScrollBox)
		.ScrollBarStyle(&ScrollBarStyle())
		.ScrollBarThickness(FVector2D(16.f, 16.f))
	];
	Other->AddSlot().AutoHeight().HAlign(HAlign_Center)
	[
		SNew(SBox).MinDesiredWidth(560.f)
		[
			PlankButton(TEXT("Back"), PlainTint, Call([](UOceanWorldMenu& M) { M.ShowPage(EOceanMenuPage::Games); }))
		]
	];

	// A dark veil over the game, the framed parchment filling most of the screen.
	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SImage)
			.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.ColorAndOpacity(FSlateColor(FLinearColor(0.02f, 0.012f, 0.004f, 0.68f)))
		]
		+ SOverlay::Slot()
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().FillHeight((1.f - ScreenShareY) * 0.5f)[SNew(SSpacer)]
			+ SVerticalBox::Slot().FillHeight(ScreenShareY)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth((1.f - ScreenShareX) * 0.5f)[SNew(SSpacer)]
				+ SHorizontalBox::Slot().FillWidth(ScreenShareX)
				[
					SNew(SPixelFrame)
					.Frame(EFrame::Panel)
					.Scale(FrameScale)
					.Padding(FMargin(8.f, 6.f))
					[
						SAssignNew(Switcher, SWidgetSwitcher)
						+ SWidgetSwitcher::Slot()[Games]
						+ SWidgetSwitcher::Slot()[Main]
						+ SWidgetSwitcher::Slot()[Other]
					]
				]
				+ SHorizontalBox::Slot().FillWidth((1.f - ScreenShareX) * 0.5f)[SNew(SSpacer)]
			]
			+ SVerticalBox::Slot().FillHeight((1.f - ScreenShareY) * 0.5f)[SNew(SSpacer)]
		];
}

void UOceanWorldMenu::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Switcher.Reset();
	SeedText.Reset();
	TimeText.Reset();
	PlayedText.Reset();
	WaypointsText.Reset();
	StatusText.Reset();
	OtherList.Reset();
}

// ----------------------------------------------------------------------------------------------------
// Opening, closing and moving between screens
// ----------------------------------------------------------------------------------------------------

void UOceanWorldMenu::RefreshVoyage()
{
	if (!OceanWorld.IsValid())
	{
		return;
	}
	const int32 Seed = OceanWorld->World.Seed;
	if (SeedText.IsValid())
	{
		SeedText->SetText(FString::Printf(TEXT("World %d"), Seed));
	}
	if (TimeText.IsValid())
	{
		const UOceanSkyCycle* Sky = OceanWorld->GetSkyCycle();
		TimeText->SetText(Sky ? FString::Printf(TEXT("%s, %s"), *Sky->GetClockText(), *Sky->GetPartOfDay()) : FString(TEXT("Daytime")));
	}
	float Minutes = 0.f;
	if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
	{
		if (const FOceanWorldRecord* R = Save->Find(Seed))
		{
			Minutes = R->MinutesPlayed;
		}
	}
	if (PlayedText.IsValid())
	{
		const int32 M = FMath::RoundToInt(Minutes);
		PlayedText->SetText(M >= 60 ? FString::Printf(TEXT("Sailed %d h %02d min"), M / 60, M % 60) : FString::Printf(TEXT("Sailed %d min"), M));
	}
	if (WaypointsText.IsValid())
	{
		const int32 N = OceanWorld->GetWaypoints().Num();
		WaypointsText->SetText(N == 0 ? FString(TEXT("No spots saved yet")) : FString::Printf(TEXT("%d spot%s saved"), N, N == 1 ? TEXT("") : TEXT("s")));
	}
}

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
	if (OceanWorld.IsValid())
	{
		OceanWorld->SaveProgress(); // so the list of worlds and the time played are up to date
	}
	RefreshVoyage();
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
	constexpr float DetailWrap = 1250.f;

	auto Heading = [this](const FString& Text)
	{
		OtherList->AddSlot().Padding(4.f, 14.f, 0.f, 8.f)
		[
			SNew(SPixelText).Text(Text).Scale(BodyText).Color(Color::RedInk()).WrapWidth(DetailWrap + 100.f)
		];
	};
	auto Entry = [this, Weak](const FString& Label, const FString& Detail, const FLinearColor& Tint, int32 Seed, const FString& Level)
	{
		OtherList->AddSlot().Padding(0.f, 5.f, 24.f, 5.f)
		[
			SNew(SPixelButton)
			.Scale(4.f)
			.Tint(Tint)
			.Padding(FMargin(8.f, 3.f))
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
					SNew(SPixelText).Text(Label).Scale(BodyText).Color(Color::Bone()).ShadowColor(Color::DarkOutline())
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
				[
					SNew(SPixelText).Text(Detail).Scale(SmallText).Color(Color::Sand()).ShadowColor(Color::DarkOutline()).WrapWidth(DetailWrap)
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
			FString Detail = FString::Printf(TEXT("Played %s - %d min - %d waypoint%s"), *R.LastPlayed.ToString(TEXT("%d %b %H:%M")),
				FMath::RoundToInt(R.MinutesPlayed), R.Waypoints.Num(), R.Waypoints.Num() == 1 ? TEXT("") : TEXT("s"));
			if (R.TimeOfDay >= 0.f)
			{
				const int32 Mins = FMath::FloorToInt32(R.TimeOfDay * 60.f) % (24 * 60);
				Detail += FString::Printf(TEXT(" - it was %02d:%02d there"), Mins / 60, Mins % 60);
			}
			Entry(FString::Printf(TEXT("Ocean world %d"), R.Seed), Detail, WorldTint, R.Seed, FString());
			++NumWorlds;
		}
	}
	if (NumWorlds == 0)
	{
		OtherList->AddSlot().Padding(4.f, 2.f)
		[
			SNew(SPixelText).Text(TEXT("Worlds you make with New Game show up here.")).Scale(BodyText).Color(Color::FadedInk()).WrapWidth(DetailWrap)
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
