#include "OceanWorldMenu.h"

#include "OceanCharacterPage.h"
#include "OceanPixelUI.h"
#include "OceanSkyCycle.h"
#include "OceanTreasure.h"
#include "OceanWeather.h"
#include "OceanCalendar.h"
#include "ProceduralOceanWorld.h"
#include "OceanWorldSave.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/GameUserSettings.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/Crc.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"

DEFINE_LOG_CATEGORY_STATIC(LogOceanMenu, Log, All);

namespace OceanMenu
{
	using namespace OceanPixelUI;

	// Sizes (Scale: 4 is body text).
	constexpr float SidebarWidth = 500.f;
	constexpr float SideFrame = 3.f;     // the board down the left
	constexpr float SheetFrame = 3.2f;   // the page's board
	constexpr float PlaqueScale = 3.f;   // the plaques down the left
	constexpr float PlaqueText = 4.1f;
	constexpr float HeadingText = 4.6f;
	constexpr float BodyText = 3.6f;
	constexpr float ValueText = 3.7f;
	constexpr float SmallText = 2.9f;
	constexpr float StepScale = 2.6f;    // the < > and Roll plaques

	// Tints on the brass: plain, the page that is open (it glows), a little verdigris for setting sail, copper for leaving.
	const FLinearColor PlainTint(1.f, 1.f, 1.f);
	const FLinearColor LitTint(1.25f, 1.1f, 0.9f);
	const FLinearColor SailTint(0.84f, 1.f, 0.8f);
	const FLinearColor QuitTint(1.f, 0.76f, 0.68f);
	const FLinearColor DimTint(0.66f, 0.62f, 0.58f);

	/** The sizes a new world can be made (km across; 0 = endless). Over 100 km a world is a planet (the Earth is 12,742 km). */
	constexpr float WorldSizes[] = { 1.f, 2.f, 5.f, 10.f, 20.f, 50.f, 100.f, 1000.f, 12742.f, 0.f };
	constexpr int32 NumWorldSizes = UE_ARRAY_COUNT(WorldSizes);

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

	/** Every level (map) in the project's content but the voyages' and the main menu's, as long package names (looked up once). */
	static const TArray<FString>& OtherLevels()
	{
		static TArray<FString> Out;
		static bool bFound = false;
		if (bFound)
		{
			return Out;
		}
		bFound = true;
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
		// Uncooked runs may not have scanned the content yet: look in the levels folder too.
		TArray<FString> Files;
		IFileManager::Get().FindFilesRecursive(Files, *(FPaths::ProjectContentDir() / TEXT("Levels")), TEXT("*.umap"), true, false);
		for (const FString& File : Files)
		{
			FString Package;
			if (FPackageName::TryConvertFilenameToLongPackageName(File, Package))
			{
				Found.Add(Package);
			}
		}
		for (const FString& P : Found)
		{
			if (!P.Equals(UOceanWorldMenu::GameLevel(), ESearchCase::IgnoreCase) && !P.Equals(UOceanWorldMenu::MenuLevel(), ESearchCase::IgnoreCase) &&
				!P.Contains(TEXT("/__ExternalActors__/")) && !P.Contains(TEXT("/Developers/")))
			{
				Out.Add(P);
			}
		}
		Out.Sort([](const FString& A, const FString& B) { return FPackageName::GetShortName(A) < FPackageName::GetShortName(B); });
		return Out;
	}

	/** A brass plaque with its words cut into it. */
	static TSharedRef<SWidget> Plaque(const FString& Label, TAttribute<FLinearColor> Tint, TFunction<void()> OnClick, float Scale = PlaqueScale,
		float TextScale = PlaqueText, const FMargin& Pad = FMargin(6.f, 1.4f))
	{
		return SNew(SPixelButton)
			.Scale(Scale)
			.Tint(Tint)
			.Padding(Pad)
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				PlaqueLabel(Label, TextScale)
			];
	}

	/** A heading on a board: carved gold. */
	static TSharedRef<SPixelText> Heading(const FString& Text, float Scale = HeadingText)
	{
		return SNew(SPixelText).Text(Text).Scale(Scale).Color(Color::Gold()).OutlineColor(Color::DarkOutline()).ShadowColor(Color::Shadow());
	}

	/** Writing on a board. */
	static TSharedRef<SPixelText> Words(const FString& Text, float Scale = BodyText, const FLinearColor& Col = Color::Ink(), float Wrap = 0.f)
	{
		return SNew(SPixelText).Text(Text).Scale(Scale).Color(Col).ShadowColor(Color::Shadow()).WrapWidth(Wrap);
	}

	/** An icon in a box as wide as the widest icon, so the lines of a board start level. */
	static TSharedRef<SWidget> IconCell(const TSharedRef<SWidget>& Icon, float Scale)
	{
		return SNew(SBox)
			.WidthOverride_Lambda([Scale]() { return FOptionalSize(17.f * Unit(Scale)); })
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			[
				Icon
			];
	}

	struct FKeyLine
	{
		const TCHAR* Key;
		const TCHAR* Value;
	};

	/** Keys and what they do, in two columns. */
	static TSharedRef<SWidget> KeyList(std::initializer_list<FKeyLine> Keys, float Scale, float Gap)
	{
		TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		for (const FKeyLine& K : Keys)
		{
			Box->AddSlot().AutoHeight().Padding(0.f, Gap)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.3f).VAlign(VAlign_Center)
				[
					SNew(SPixelText).Text(K.Key).Scale(Scale).Bold(true).Color(Color::Gold()).ShadowColor(Color::Shadow())
				]
				+ SHorizontalBox::Slot().FillWidth(0.7f).VAlign(VAlign_Center)
				[
					Words(K.Value, Scale)
				]
			];
		}
		return Box;
	}

	/** A box to type in, set into the board: what is typed shows in the menu's lettering. OnChanged gets it (no longer than MaxLen). */
	static TSharedRef<SWidget> TextField(TSharedPtr<SEditableText>& OutEdit, const FString& Initial, const FString& Hint, int32 MaxLen, float Scale, float Width,
		TFunction<void(const FString&)> OnChanged)
	{
		TSharedRef<TWeakPtr<SEditableText>> WeakEdit = MakeShared<TWeakPtr<SEditableText>>();
		TSharedPtr<SEditableText> Edit;
		TSharedRef<SWidget> Box = SNew(SPixelFrame)
			.Frame(EFrame::Log)
			.Scale(2.f)
			.Padding(FMargin(3.f, 1.5f))
			[
				SNew(SBox)
				.WidthOverride(Width)
				.VAlign(VAlign_Center)
				[
					SAssignNew(Edit, SEditableText)
					.Text(FText::FromString(Initial))
					.HintText(FText::FromString(Hint))
					.Font(Font(Scale))
					.ColorAndOpacity(FSlateColor(Color::Ink()))
					.OnTextChanged_Lambda([WeakEdit, OnChanged, MaxLen](const FText& Typed)
					{
						FString S = Typed.ToString().Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(""));
						if (S.Len() > MaxLen)
						{
							S = S.Left(MaxLen);
							if (const TSharedPtr<SEditableText> E = WeakEdit->Pin())
							{
								E->SetText(FText::FromString(S));
							}
						}
						OnChanged(S);
					})
				]
			];
		*WeakEdit = Edit;
		OutEdit = Edit;
		return Box;
	}

	/** One step along a list of values from the one nearest Current (clamped at the ends). */
	template <typename T>
	static T StepAlong(std::initializer_list<T> Values, T Current, int32 Dir)
	{
		const TArray<T> V(Values);
		int32 Best = 0;
		double BestD = 1e30;
		for (int32 i = 0; i < V.Num(); ++i)
		{
			const double D = FMath::Abs(double(V[i]) - double(Current));
			if (D < BestD)
			{
				BestD = D;
				Best = i;
			}
		}
		return V[FMath::Clamp(Best + Dir, 0, V.Num() - 1)];
	}

	static UGameUserSettings* GraphicsSettings()
	{
		return GEngine ? GEngine->GetGameUserSettings() : nullptr;
	}

	static FString Duration(float Minutes)
	{
		const int32 M = FMath::RoundToInt(Minutes);
		return M >= 60 ? FString::Printf(TEXT("%d h %02d min"), M / 60, M % 60) : FString::Printf(TEXT("%d min"), M);
	}

	static FString DayLengthText(float DayMinutes)
	{
		const int32 Min = FMath::RoundToInt32(DayMinutes);
		return Min % 60 == 0 ? FString::Printf(TEXT("%d hour%s"), Min / 60, Min == 60 ? TEXT("") : TEXT("s")) : FString::Printf(TEXT("%d minutes"), Min);
	}

	/** "19 Dec 21:30" (FDateTime's own formatting has no month names). */
	static FString When(const FDateTime& T)
	{
		static const TCHAR* Months[] = { TEXT("Jan"), TEXT("Feb"), TEXT("Mar"), TEXT("Apr"), TEXT("May"), TEXT("Jun"), TEXT("Jul"), TEXT("Aug"), TEXT("Sep"),
			TEXT("Oct"), TEXT("Nov"), TEXT("Dec") };
		return FString::Printf(TEXT("%d %s %02d:%02d"), T.GetDay(), Months[FMath::Clamp(T.GetMonth() - 1, 0, 11)], T.GetHour(), T.GetMinute());
	}

	static FString VoyageName(const FOceanWorldRecord& R)
	{
		return R.Name.IsEmpty() ? FString::Printf(TEXT("Ocean world %d"), R.Seed) : R.Name;
	}
}

const TCHAR* UOceanWorldMenu::GameLevel()
{
	return TEXT("/Game/Levels/OceanWorld");
}

const TCHAR* UOceanWorldMenu::MenuLevel()
{
	return TEXT("/Game/Levels/MainMenu");
}

// ----------------------------------------------------------------------------------------------------
// Building the screens
// ----------------------------------------------------------------------------------------------------

bool UOceanWorldMenu::IsNightNow() const
{
	const UOceanSkyCycle* Sky = OceanWorld.IsValid() ? OceanWorld->GetSkyCycle() : nullptr;
	return Sky && Sky->IsNight();
}

FString UOceanWorldMenu::GameName() const
{
	const FString Name = OceanWorld.IsValid() ? OceanWorld->GetGameSettings().GameName.TrimStartAndEnd() : FString();
	return Name.IsEmpty() ? FString(TEXT("Ocean World")) : Name;
}

void UOceanWorldMenu::RefreshTitle()
{
	if (TitleText.IsValid())
	{
		TitleText->SetText(GameName());
	}
}

FString UOceanWorldMenu::IdleStatus() const
{
	if (bTitleMode)
	{
		const FString Name = OceanWorld.IsValid() ? OceanWorld->GetPlayerName() : FString();
		return Name.IsEmpty() || Name.Equals(TEXT("Captain"), ESearchCase::IgnoreCase) ? FString(TEXT("Fair winds, Captain.")) : FString::Printf(TEXT("Fair winds, Captain %s."), *Name);
	}
	return TEXT("Esc takes you back on deck.");
}

TSharedRef<SWidget> UOceanWorldMenu::MakeVoyageBoard(bool bCompact)
{
	using namespace OceanMenu;
	const float Body = bCompact ? 3.1f : BodyText;
	const float IconScale = bCompact ? 2.6f : 3.2f;
	const float Gap = bCompact ? 8.f : 16.f;
	const TWeakObjectPtr<UOceanWorldMenu> Weak(this);
	auto Line = [Body, IconScale, bCompact](const TSharedRef<SWidget>& Icon, TArray<TSharedPtr<SPixelText>>& Texts)
	{
		TSharedPtr<SPixelText> Out;
		TSharedRef<SWidget> Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 16.f, 0.f)[IconCell(Icon, IconScale)]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SAssignNew(Out, SPixelText).Scale(Body).Color(Color::Ink()).ShadowColor(Color::Shadow()).WrapWidth(bCompact ? 900.f : 480.f)
			];
		Texts.Add(Out);
		return Row;
	};
	// The sun by day, the moon by night.
	const TSharedRef<SWidget> SunOrMoon = SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SPixelIcon).Icon(EIcon::Sun).Scale(IconScale)
			.Visibility_Lambda([Weak]() { return Weak.IsValid() && Weak->IsNightNow() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
		]
		+ SOverlay::Slot()
		[
			SNew(SPixelIcon).Icon(EIcon::Moon).Scale(IconScale)
			.Visibility_Lambda([Weak]() { return Weak.IsValid() && Weak->IsNightNow() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
		];
	TSharedPtr<SPixelText> HeadLine, DayNote;
	TSharedRef<SWidget> Board = SNew(SPixelFrame)
		.Frame(EFrame::Panel)
		.Scale(bCompact ? 2.6f : SheetFrame)
		.Padding(FMargin(6.f, 4.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[SAssignNew(HeadLine, SPixelText).Text(TEXT("This Voyage")).Scale(bCompact ? 3.8f : HeadingText).Color(Color::Gold())
				.OutlineColor(Color::DarkOutline()).ShadowColor(Color::Shadow()).WrapWidth(bCompact ? 900.f : 560.f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 4.f)[SNew(SPixelRope).Scale(2.f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)[Line(SNew(SPixelIcon).Icon(EIcon::Anchor).Scale(IconScale), SeedTexts)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)[Line(SunOrMoon, TimeTexts)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)[Line(SNew(SPixelIcon).Icon(EIcon::Coin).Scale(IconScale), PlayedTexts)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)[Line(SNew(SPixelIcon).Icon(EIcon::XMark).Scale(IconScale), WaypointsTexts)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap * 1.4f, 0.f, 0.f)
			[
				SAssignNew(DayNote, SPixelText).Scale(SmallText).Color(Color::FadedInk()).ShadowColor(Color::Shadow()).WrapWidth(bCompact ? 900.f : 560.f)
			]
		];
	VoyageHeadings.Add(HeadLine);
	DayNoteTexts.Add(DayNote);
	return Board;
}

TSharedRef<SWidget> UOceanWorldMenu::MakeControlsBoard(bool bCompact)
{
	using namespace OceanMenu;
	return SNew(SPixelFrame)
		.Frame(EFrame::Panel)
		.Scale(bCompact ? 2.6f : SheetFrame)
		.Padding(FMargin(6.f, 4.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Heading(TEXT("How to Sail"), bCompact ? 3.8f : HeadingText)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 4.f)[SNew(SPixelRope).Scale(2.f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
			[
				KeyList({ { TEXT("W A S D"), TEXT("walk and swim") }, { TEXT("Mouse"), TEXT("look about") }, { TEXT("Space"), TEXT("jump, swim up") },
					{ TEXT("C / Ctrl"), TEXT("dive") }, { TEXT("F"), TEXT("fly, or stop flying") }, { TEXT("E"), TEXT("dig for treasure, climb aboard") },
					{ TEXT("F9"), TEXT("mark this spot") }, { TEXT("F7"), TEXT("sail to a marked spot") }, { TEXT("M"), TEXT("the chart (admins: click to teleport)") },
					{ TEXT("L"), TEXT("on the chart: temperature and forests") },
					{ TEXT("/"), TEXT("captain's commands (admins)") }, { TEXT("F12"), TEXT("captain's log") }, { TEXT("Esc"), TEXT("this menu") } },
					bCompact ? 2.9f : 3.3f, bCompact ? 1.f : 3.f)
			]
		];
}

TSharedRef<SWidget> UOceanWorldMenu::MakeSidebar()
{
	using namespace OceanMenu;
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
	// A plaque that opens a page (lit while it is open): a second click goes back.
	auto PagePlaque = [&](const TCHAR* Label, EOceanMenuPage Page, const FLinearColor& Base)
	{
		return Plaque(Label, TAttribute<FLinearColor>::CreateLambda([Weak, Page, Base]()
			{
				const UOceanWorldMenu* M = Weak.Get();
				return M && M->CurrentPage == Page ? LitTint : Base;
			}),
			Call([Page](UOceanWorldMenu& M)
			{
				const EOceanMenuPage Home = M.bTitleMode ? EOceanMenuPage::Main : EOceanMenuPage::Games;
				M.ShowPage(M.CurrentPage == Page && Page != EOceanMenuPage::Games ? Home : Page);
			}));
	};
	TSharedRef<SVerticalBox> Plaques = SNew(SVerticalBox);
	auto Add = [&Plaques](const TSharedRef<SWidget>& W, float Before = 10.f)
	{
		Plaques->AddSlot().AutoHeight().Padding(0.f, Before, 0.f, 0.f)[W];
	};
	if (bTitleMode)
	{
		// Continue Voyage, with the voyage it carries on under its name.
		Add(SNew(SPixelButton)
			.Scale(PlaqueScale)
			.Tint(SailTint)
			.Padding(FMargin(6.f, 1.4f))
			.Visibility_Lambda([]()
			{
				const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load();
				return Save && Save->Worlds.Num() > 0 ? EVisibility::Visible : EVisibility::Collapsed;
			})
			.OnClicked_Lambda([Weak]()
			{
				if (UOceanWorldMenu* M = Weak.Get())
				{
					M->ContinueVoyage();
				}
				return FReply::Handled();
			})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[PlaqueLabel(TEXT("Continue Voyage"), PlaqueText)]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SAssignNew(ContinueText, SPixelText).Scale(SmallText).Color(Color::Engraved()).ShadowColor(Color::EngravedLight()).Justification(ETextJustify::Center)
				]
			], 0.f);
		Add(PagePlaque(TEXT("Set Sail"), EOceanMenuPage::NewGame, PlainTint));
		Add(PagePlaque(TEXT("Ship's Log"), EOceanMenuPage::OtherGames, PlainTint));
		Add(PagePlaque(TEXT("Captain's Orders"), EOceanMenuPage::Settings, PlainTint));
		Add(Plaque(TEXT("Abandon Ship"), QuitTint, Call([](UOceanWorldMenu& M) { M.HandleQuit(); })), 26.f);
	}
	else
	{
		Add(Plaque(TEXT("Back on Deck"), SailTint, Call([](UOceanWorldMenu& M) { M.Close(); })), 0.f);
		Add(PagePlaque(TEXT("This Voyage"), EOceanMenuPage::Games, PlainTint));
		Add(PagePlaque(TEXT("Ship's Log"), EOceanMenuPage::OtherGames, PlainTint));
		Add(PagePlaque(TEXT("Set Sail"), EOceanMenuPage::NewGame, PlainTint));
		Add(PagePlaque(TEXT("Your Pirate"), EOceanMenuPage::Character, PlainTint));
		Add(PagePlaque(TEXT("Captain's Orders"), EOceanMenuPage::Settings, PlainTint));
		Add(Plaque(TEXT("Return to Port"), PlainTint, Call([](UOceanWorldMenu& M) { M.ReturnToPort(); })), 22.f);
		Add(Plaque(TEXT("Abandon Ship"), QuitTint, Call([](UOceanWorldMenu& M) { M.HandleQuit(); })));
	}
	return SNew(SBox)
		.WidthOverride(SidebarWidth)
		[
			SNew(SPixelFrame)
			.Frame(EFrame::Panel)
			.Scale(SideFrame)
			.Padding(FMargin(5.f, 4.f))
			[
				SNew(SVerticalBox)
				// The game's name, carved, under a skull and crossbones.
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
				[
					SNew(SPixelIcon).Icon(EIcon::Skull).Scale(3.4f)
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 6.f, 0.f, 0.f)
				[
					SNew(SBox)
					.MaxDesiredWidth(SidebarWidth - 70.f)
					[
						SNew(SScaleBox)
						.Stretch(EStretch::ScaleToFit)
						.StretchDirection(EStretchDirection::DownOnly)
						[
							SAssignNew(TitleText, SPixelTitle).Text(GameName()).Scale(6.4f)
						]
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
				[
					SNew(SPixelRope).Scale(2.f)
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 6.f, 0.f, 10.f)
				[
					SAssignNew(PageNameText, SPixelText).Text(TEXT(" ")).Scale(3.f).Color(Color::FadedInk()).ShadowColor(Color::Shadow()).Justification(ETextJustify::Center)
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					Plaques
				]
				+ SVerticalBox::Slot().FillHeight(1.f)
				[
					SNew(SSpacer)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)
				[
					SAssignNew(StatusText, SPixelText).Text(IdleStatus()).Scale(SmallText).Color(Color::Sand()).ShadowColor(Color::Shadow())
					.Justification(ETextJustify::Center).WrapWidth(SidebarWidth - 70.f)
				]
			]
		];
}

TSharedRef<SWidget> UOceanWorldMenu::RebuildWidget()
{
	using namespace OceanMenu;
	// (The boards add their lines again as they are built.)
	SeedTexts.Reset();
	TimeTexts.Reset();
	PlayedTexts.Reset();
	WaypointsTexts.Reset();
	VoyageHeadings.Reset();
	DayNoteTexts.Reset();
	SettingLines.Reset();
	NewNameEdits.Reset();
	NewSeedEdits.Reset();
	NewSizeTexts.Reset();
	NewAdminTexts.Reset();
	NewSeasonTexts.Reset();
	OceanPixelUI::Warm();
	const TWeakObjectPtr<UOceanWorldMenu> Weak(this);

	// This Voyage: how it is going and the keys, side by side (one over the other on a narrow screen).
	TArray<TSharedRef<SWidget>> VoyageVersions;
	VoyageVersions.Add(SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(0.46f).VAlign(VAlign_Center).Padding(0.f, 0.f, 14.f, 0.f)[MakeVoyageBoard(false)]
		+ SHorizontalBox::Slot().FillWidth(0.54f).VAlign(VAlign_Center).Padding(14.f, 0.f, 0.f, 0.f)[MakeControlsBoard(false)]);
	VoyageVersions.Add(SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[MakeVoyageBoard(true)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f, 0.f, 0.f)[MakeControlsBoard(true)]);
	const TSharedRef<SWidget> Voyage = SNew(SPixelFit, VoyageVersions).ByWidth(true);

	// The other pages are one big board.
	auto Sheet = [](const TSharedRef<SWidget>& Body)
	{
		return SNew(SPixelFrame)
			.Frame(EFrame::Panel)
			.Scale(SheetFrame)
			.Padding(FMargin(6.f, 4.f))
			[
				Body
			];
	};

	// Ship's Log: your voyages and the project's other levels.
	const TSharedRef<SWidget> Other = Sheet(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()[Heading(TEXT("Ship's Log"))]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 8.f)[SNew(SPixelRope).Scale(2.f)]
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SAssignNew(OtherList, SScrollBox)
			.ScrollBarStyle(&ScrollBarStyle())
			.ScrollBarThickness(FVector2D(12.f, 12.f))
		]);

	auto SmallPlaque = [](const FString& Label, float Scale, float TextScale, TFunction<void()> OnClick)
	{
		return Plaque(Label, PlainTint, OnClick, Scale, TextScale, FMargin(4.f, 0.6f));
	};

	// Captain's Orders: two tabs, The Ship (game settings) and The Captain (player settings), each a list of lines: a name,
	// then the value with < > to step it, a slider, or a box to type in.
	auto Current = [Weak]() -> FOceanSettings
	{
		const UOceanWorldMenu* M = Weak.Get();
		return M && M->OceanWorld.IsValid() ? M->OceanWorld->GetGameSettings() : FOceanSettings();
	};
	auto ChangeGame = [Weak](TFunction<void(FOceanSettings&, int32)> Fn)
	{
		return [Weak, Fn](int32 Dir)
		{
			if (UOceanWorldMenu* M = Weak.Get())
			{
				M->ChangeSetting([&](FOceanSettings& S) { Fn(S, Dir); });
			}
		};
	};
	auto Graphics = [Weak](TFunction<void(UGameUserSettings&, int32)> Fn)
	{
		return [Weak, Fn](int32 Dir)
		{
			UOceanWorldMenu* M = Weak.Get();
			UGameUserSettings* G = GraphicsSettings();
			if (M && G)
			{
				Fn(*G, Dir);
				M->ApplyGraphics();
			}
		};
	};
	auto OnOff = [](bool b) { return FString(b ? TEXT("On") : TEXT("Off")); };
	auto Percent = [](float V) { return FString::Printf(TEXT("%d%%"), FMath::RoundToInt32(V * 100.f)); };
	auto MakeSettingsList = [&](bool bPlayer) -> TSharedRef<SWidget>
	{
		TSharedRef<SVerticalBox> List = SNew(SVerticalBox);
		auto Section = [&](const TCHAR* Title)
		{
			List->AddSlot().AutoHeight().Padding(0.f, List->NumSlots() > 0 ? 16.f : 0.f, 0.f, 4.f)
			[
				Heading(Title, 3.8f)
			];
		};
		auto Line = [&](const FString& Label, const FString& Note, const TSharedRef<SWidget>& Control)
		{
			List->AddSlot().AutoHeight().Padding(0.f, 5.f, 0.f, Note.IsEmpty() ? 5.f : 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.42f).VAlign(VAlign_Center)
				[
					Words(Label)
				]
				+ SHorizontalBox::Slot().FillWidth(0.58f).VAlign(VAlign_Center)
				[
					Control
				]
			];
			if (!Note.IsEmpty())
			{
				List->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
				[
					Words(Note, SmallText, Color::FadedInk(), 1100.f)
				];
			}
		};
		auto Choice = [&](const FString& Label, const FString& Note, TFunction<FString()> Get, TFunction<void(int32)> Step)
		{
			TSharedPtr<SPixelText> Value;
			Line(Label, Note, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlaque(TEXT("<"), StepScale, 3.6f, [Step]() { Step(-1); })]
				+ SHorizontalBox::Slot().FillWidth(1.f).HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SAssignNew(Value, SPixelText).Text(Get()).Scale(ValueText).Color(Color::Gold()).OutlineColor(Color::DarkOutline()).Justification(ETextJustify::Center)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlaque(TEXT(">"), StepScale, 3.6f, [Step]() { Step(1); })]);
			SettingLines.Add(TPair<TSharedPtr<SPixelText>, TFunction<FString()>>(Value, Get));
		};
		auto Slider = [&](const FString& Label, const FString& Note, TFunction<FString()> Get, TFunction<float()> Get01, TFunction<void(float)> Set01)
		{
			TSharedPtr<SPixelText> Value;
			Line(Label, Note, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.68f).VAlign(VAlign_Center)
				[
					SNew(SPixelSlider).Scale(2.6f).Value_Lambda([Get01]() { return Get01(); }).OnChanged([Set01](float V) { Set01(V); })
				]
				+ SHorizontalBox::Slot().FillWidth(0.32f).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(12.f, 0.f, 0.f, 0.f)
				[
					SAssignNew(Value, SPixelText).Text(Get()).Scale(ValueText).Color(Color::Gold()).OutlineColor(Color::DarkOutline()).Justification(ETextJustify::Right)
				]);
			SettingLines.Add(TPair<TSharedPtr<SPixelText>, TFunction<FString()>>(Value, Get));
		};
		auto SetSlider = [Weak](TFunction<void(FOceanSettings&, float)> Fn)
		{
			return [Weak, Fn](float V)
			{
				if (UOceanWorldMenu* M = Weak.Get())
				{
					M->ChangeSetting([&](FOceanSettings& S) { Fn(S, V); });
				}
			};
		};

		if (!bPlayer)
		{
			// --- The Ship: game settings ---
			Section(TEXT("The Voyage"));
			Line(TEXT("Name of the Game"), TEXT("Carved on the title, and on the window and the menus."),
				TextField(GameNameEdit, Current().GameName, TEXT("Ocean World"), 32, BodyText, 440.f, [Weak](const FString& Typed)
				{
					UOceanWorldMenu* M = Weak.Get();
					if (!M || !M->OceanWorld.IsValid())
					{
						return;
					}
					FOceanSettings S = M->OceanWorld->GetGameSettings();
					S.GameName = Typed.TrimStartAndEnd();
					M->OceanWorld->ApplySettings(S, true);
					M->RefreshTitle();
				}));
			Choice(TEXT("Admin Rights"), bTitleMode ? FString(TEXT("For a voyage: board one first (Continue Voyage, or Set Sail).")) :
				FString(TEXT("This voyage only: lets you use / commands (/help lists them) and teleport from the chart (M).")),
				[Weak]()
				{
					const UOceanWorldMenu* M = Weak.Get();
					if (!M || !M->OceanWorld.IsValid() || M->bTitleMode)
					{
						return FString(TEXT("-"));
					}
					return FString(M->OceanWorld->IsAdmin() ? TEXT("On") : TEXT("Off"));
				},
				[Weak](int32)
				{
					UOceanWorldMenu* M = Weak.Get();
					if (M && M->OceanWorld.IsValid() && !M->bTitleMode)
					{
						M->OceanWorld->SetAdminWorld(!M->OceanWorld->IsAdmin());
						M->RefreshSettings();
					}
				});
			Choice(TEXT("Length of a Day"), TEXT("How long a whole day and night lasts, in real time."),
				[Current]() { return OceanMenu::DayLengthText(Current().DayLengthMinutes); },
				ChangeGame([](FOceanSettings& S, int32 Dir) { S.DayLengthMinutes = StepAlong<float>({ 10.f, 20.f, 40.f, 60.f, 120.f, 180.f, 240.f, 360.f }, S.DayLengthMinutes, Dir); }));
			Choice(TEXT("Weather at Sea"), TEXT("Fair winds and foul by turns, or always the same."),
				[Current]()
				{
					const int32 W = Current().WeatherMode;
					return W <= 0 ? FString(TEXT("Changes")) : FString(TEXT("Always ")) + UOceanWeather::KindName(EOceanWeather(FMath::Clamp(W - 1, 0, int32(EOceanWeather::Count) - 1)));
				},
				ChangeGame([](FOceanSettings& S, int32 Dir) { S.WeatherMode = (S.WeatherMode + Dir + int32(EOceanWeather::Count) + 1) % (int32(EOceanWeather::Count) + 1); }));
			Choice(TEXT("Autosave"), TEXT("The log is also saved every time you leave: Return to Port, Abandon Ship, or closing the window."),
				[Current]()
				{
					const int32 A = Current().AutosaveMinutes;
					return A <= 0 ? FString(TEXT("Only when you leave")) : FString::Printf(TEXT("Every %d min"), A);
				},
				ChangeGame([](FOceanSettings& S, int32 Dir)
				{
					const int32 Next = StepAlong<int32>({ 1, 2, 5, 10, 30, 1000 }, S.AutosaveMinutes <= 0 ? 1000 : S.AutosaveMinutes, Dir);
					S.AutosaveMinutes = Next >= 1000 ? 0 : Next;
				}));

			Section(TEXT("The Picture"));
			const float MinRd = AProceduralOceanWorld::MinRenderDistanceM, MaxRd = AProceduralOceanWorld::MaxRenderDistanceM;
			Slider(TEXT("Spyglass Range"), TEXT("How far you can see (the render distance). Less runs faster."),
				[Weak]()
				{
					const UOceanWorldMenu* M = Weak.Get();
					FNumberFormattingOptions Opts;
					Opts.UseGrouping = true;
					Opts.MaximumFractionalDigits = 0;
					return FText::AsNumber(FMath::RoundToInt32(M && M->OceanWorld.IsValid() ? M->OceanWorld->GetRenderDistance() : 10000.f), &Opts).ToString() + TEXT(" m");
				},
				[Weak, MinRd, MaxRd]()
				{
					const UOceanWorldMenu* M = Weak.Get();
					return ((M && M->OceanWorld.IsValid() ? M->OceanWorld->GetRenderDistance() : 10000.f) - MinRd) / (MaxRd - MinRd);
				},
				[Weak, MinRd, MaxRd](float V)
				{
					if (UOceanWorldMenu* M = Weak.Get())
					{
						M->SetRenderDistance(FMath::RoundToFloat(FMath::Lerp(MinRd, MaxRd, V) / 100.f) * 100.f);
					}
				});
			Choice(TEXT("Graphics Quality"), FString(),
				[]()
				{
					static const TCHAR* Names[] = { TEXT("Low"), TEXT("Medium"), TEXT("High"), TEXT("Epic"), TEXT("Cinematic") };
					const UGameUserSettings* G = GraphicsSettings();
					const int32 L = G ? G->GetOverallScalabilityLevel() : -1;
					return FString(L >= 0 && L <= 4 ? Names[L] : TEXT("Custom"));
				},
				Graphics([](UGameUserSettings& G, int32 Dir)
				{
					const int32 L = G.GetOverallScalabilityLevel();
					G.SetOverallScalabilityLevel(FMath::Clamp((L < 0 ? 3 : L) + Dir, 0, 4));
				}));
			Choice(TEXT("Frame Rate Limit"), FString(),
				[]()
				{
					const UGameUserSettings* G = GraphicsSettings();
					const int32 F = G ? FMath::RoundToInt32(G->GetFrameRateLimit()) : 0;
					return F <= 0 ? FString(TEXT("None")) : FString::Printf(TEXT("%d fps"), F);
				},
				Graphics([](UGameUserSettings& G, int32 Dir)
				{
					const float F = G.GetFrameRateLimit() <= 0.f ? 1000.f : G.GetFrameRateLimit();
					const float Next = StepAlong<float>({ 30.f, 60.f, 90.f, 120.f, 144.f, 240.f, 1000.f }, F, Dir);
					G.SetFrameRateLimit(Next >= 1000.f ? 0.f : Next);
				}));
			Choice(TEXT("VSync"), TEXT("Waits for the screen: no tearing, a little more lag."),
				[OnOff]() { const UGameUserSettings* G = GraphicsSettings(); return OnOff(G && G->IsVSyncEnabled()); },
				Graphics([](UGameUserSettings& G, int32) { G.SetVSyncEnabled(!G.IsVSyncEnabled()); }));
			Choice(TEXT("Window"), GIsEditor ? FString(TEXT("(Playing in the editor, the window stays as it is.)")) : FString(),
				[]()
				{
					const UGameUserSettings* G = GraphicsSettings();
					const EWindowMode::Type Mode = G ? G->GetFullscreenMode() : EWindowMode::Windowed;
					return FString(Mode == EWindowMode::Fullscreen ? TEXT("Fullscreen") : (Mode == EWindowMode::WindowedFullscreen ? TEXT("Borderless") : TEXT("Windowed")));
				},
				Graphics([](UGameUserSettings& G, int32 Dir)
				{
					const int32 Order[] = { int32(EWindowMode::Fullscreen), int32(EWindowMode::WindowedFullscreen), int32(EWindowMode::Windowed) };
					int32 i = 0;
					while (i < 2 && Order[i] != int32(G.GetFullscreenMode()))
					{
						++i;
					}
					G.SetFullscreenMode(EWindowMode::Type(Order[(i + Dir + 3) % 3]));
				}));
			Slider(TEXT("Resolution"), TEXT("How sharp the picture is drawn. Less runs faster."),
				[]()
				{
					float Norm = 1.f, Value = 100.f, Min = 0.f, Max = 100.f;
					if (const UGameUserSettings* G = GraphicsSettings())
					{
						G->GetResolutionScaleInformationEx(Norm, Value, Min, Max);
					}
					return FString::Printf(TEXT("%d%%"), FMath::RoundToInt32(Value));
				},
				[]() { const UGameUserSettings* G = GraphicsSettings(); return G ? G->GetResolutionScaleNormalized() : 1.f; },
				[Weak](float V)
				{
					UOceanWorldMenu* M = Weak.Get();
					if (UGameUserSettings* G = GraphicsSettings(); M && G)
					{
						G->SetResolutionScaleNormalized(V);
						M->ApplyGraphics();
					}
				});
			Slider(TEXT("Brightness"), FString(),
				[Current, Percent]() { return Percent(Current().Brightness / 2.2f); },
				[Current]() { return (Current().Brightness - 1.6f) / 1.4f; },
				SetSlider([](FOceanSettings& S, float V) { S.Brightness = FMath::Lerp(1.6f, 3.f, V); }));
			Choice(TEXT("Motion Blur"), FString(),
				[Current, OnOff]() { return OnOff(Current().bMotionBlur); },
				ChangeGame([](FOceanSettings& S, int32) { S.bMotionBlur = !S.bMotionBlur; }));
			Choice(TEXT("Show FPS"), FString(),
				[Current, OnOff]() { return OnOff(Current().bShowFps); },
				ChangeGame([](FOceanSettings& S, int32) { S.bShowFps = !S.bShowFps; }));

			Section(TEXT("The Sound"));
			Slider(TEXT("Volume"), FString(),
				[Current, Percent]() { return Percent(Current().MasterVolume); },
				[Current]() { return Current().MasterVolume; },
				SetSlider([](FOceanSettings& S, float V) { S.MasterVolume = V; }));
		}
		else
		{
			// --- The Captain: player settings ---
			Section(TEXT("You"));
			{
				const FString Name = OceanWorld.IsValid() ? OceanWorld->GetPlayerName() : FString(TEXT("Captain"));
				Line(TEXT("Pirate Name"), TEXT("Your name in every world (\"/set admin <name>\" goes by it)."),
					TextField(PlayerNameEdit, Name, TEXT("Captain"), 24, BodyText, 440.f, [Weak](const FString& Typed)
					{
						UOceanWorldMenu* M = Weak.Get();
						if (M && M->OceanWorld.IsValid() && !Typed.TrimStartAndEnd().IsEmpty())
						{
							M->OceanWorld->SetPlayerName(Typed);
						}
					}));
			}
			Section(TEXT("The Spyglass and the Helm"));
			Slider(TEXT("Mouse Sensitivity"), FString(),
				[Current, Percent]() { return Percent(Current().MouseSensitivity); },
				[Current]() { return (Current().MouseSensitivity - 0.2f) / 2.8f; },
				SetSlider([](FOceanSettings& S, float V) { S.MouseSensitivity = FMath::RoundToFloat(FMath::Lerp(0.2f, 3.f, V) * 20.f) / 20.f; }));
			Choice(TEXT("Invert Look"), TEXT("Mouse up looks down."),
				[Current, OnOff]() { return OnOff(Current().bInvertLook); },
				ChangeGame([](FOceanSettings& S, int32) { S.bInvertLook = !S.bInvertLook; }));
			Slider(TEXT("Field of View"), FString(),
				[Current]() { return FString::Printf(TEXT("%d°"), FMath::RoundToInt32(Current().FieldOfView)); },
				[Current]() { return (Current().FieldOfView - 60.f) / 50.f; },
				SetSlider([](FOceanSettings& S, float V) { S.FieldOfView = FMath::RoundToFloat(FMath::Lerp(60.f, 110.f, V)); }));
			Choice(TEXT("Camera Distance"), FString(),
				[Current]()
				{
					const float D = Current().CameraDistance;
					return FString(D < 0.6f ? TEXT("Close") : (D < 0.9f ? TEXT("Near") : (D < 1.2f ? TEXT("Normal") : (D < 1.6f ? TEXT("Far") : TEXT("Very far")))));
				},
				ChangeGame([](FOceanSettings& S, int32 Dir) { S.CameraDistance = StepAlong<float>({ 0.5f, 0.75f, 1.f, 1.35f, 1.8f }, S.CameraDistance, Dir); }));
			Section(TEXT("On Deck"));
			Choice(TEXT("Ship's Clock"), FString(),
				[Current]() { return FString(Current().bClock24 ? TEXT("24 hours (14:30)") : TEXT("12 hours (2:30 pm)")); },
				ChangeGame([](FOceanSettings& S, int32) { S.bClock24 = !S.bClock24; }));
			Choice(TEXT("Corner Chart"), TEXT("The small map in the corner (M opens the big chart either way)."),
				[Current, OnOff]() { return OnOff(Current().bMinimap); },
				ChangeGame([](FOceanSettings& S, int32) { S.bMinimap = !S.bMinimap; }));
			Choice(TEXT("Bosun's Hints"), TEXT("The welcome aboard and the keys when a voyage starts."),
				[Current, OnOff]() { return OnOff(Current().bHints); },
				ChangeGame([](FOceanSettings& S, int32) { S.bHints = !S.bHints; }));
		}
		return SNew(SScrollBox)
			.ScrollBarStyle(&ScrollBarStyle())
			.ScrollBarThickness(FVector2D(12.f, 12.f))
			+ SScrollBox::Slot().Padding(0.f, 0.f, 22.f, 0.f)
			[
				List
			];
	};
	// The tabs: The Ship and The Captain (the open one glows).
	auto Tab = [Weak](const TCHAR* Label, bool bPlayer)
	{
		return Plaque(Label, TAttribute<FLinearColor>::CreateLambda([Weak, bPlayer]() { const UOceanWorldMenu* M = Weak.Get(); return M && M->bPlayerTab == bPlayer ? LitTint : PlainTint; }),
			[Weak, bPlayer]()
			{
				if (UOceanWorldMenu* M = Weak.Get())
				{
					M->ShowSettingsTab(bPlayer);
				}
			}, 2.8f, 3.8f, FMargin(8.f, 1.f));
	};
	const TSharedRef<SWidget> Settings = Sheet(
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)[Heading(TEXT("Captain's Orders"))]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)[Tab(TEXT("The Ship"), false)]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Tab(TEXT("The Captain"), true)]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 8.f)[SNew(SPixelRope).Scale(2.f)]
		+ SVerticalBox::Slot().FillHeight(1.f)
		[
			SAssignNew(SettingsTabs, SWidgetSwitcher)
			.WidgetIndex(bPlayerTab ? 1 : 0)
			+ SWidgetSwitcher::Slot()[MakeSettingsList(false)]
			+ SWidgetSwitcher::Slot()[MakeSettingsList(true)]
		]);

	// Set Sail: the new world's name and seed, alone or with a crew, its size, whether commands are allowed in it, and the
	// season it sets out in.
	struct FNewSize
	{
		float Body;
		float Value;   // the choice itself
		float Plank;   // Weigh Anchor!
		float Small;   // the notes under the rows, and the < > plaques
		float Gap;
		bool bCompact; // the slider's ends beside it, and no notes under Seed and Crew
	};
	// Biggest first; the last for short or narrow windows.
	TArray<TSharedRef<SWidget>> NewGameSizes;
	for (const FNewSize& Sz : { FNewSize{ BodyText, 3.9f, 4.4f, SmallText, 14.f, false }, FNewSize{ 3.2f, 3.4f, 3.8f, 2.7f, 8.f, false },
		FNewSize{ 2.9f, 3.f, 3.3f, 2.5f, 4.f, true } })
	{
		const EVisibility InCompact = Sz.bCompact ? EVisibility::Visible : EVisibility::Collapsed;
		const EVisibility NotInCompact = Sz.bCompact ? EVisibility::Collapsed : EVisibility::Visible;
		TSharedPtr<SPixelText> SizeLine, AdminLine, SeasonLine;
		TSharedPtr<SEditableText> NameEdit, SeedEdit;
		auto RowName = [&Sz](const TCHAR* Name) { return Words(Name, Sz.Body); };
		// A row with a box to type in (and a plaque after it, if any).
		auto TextRow = [&](const TCHAR* Name, const TSharedRef<SWidget>& Box, const TSharedRef<SWidget>& After)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.36f).VAlign(VAlign_Center)[RowName(Name)]
				+ SHorizontalBox::Slot().FillWidth(0.64f).VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)[Box]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10.f, 0.f, 0.f, 0.f)[After]
				];
		};
		const TSharedRef<SWidget> NameBox = TextField(NameEdit, NewName, TEXT("Name your world"), 32, Sz.Body, 420.f, [Weak](const FString& Typed)
		{
			if (UOceanWorldMenu* M = Weak.Get())
			{
				M->NewName = Typed;
				M->RefreshNewGame();
			}
		});
		const TSharedRef<SWidget> SeedBox = TextField(SeedEdit, NewSeedText, TEXT("Random"), 24, Sz.Body, 300.f, [Weak](const FString& Typed)
		{
			if (UOceanWorldMenu* M = Weak.Get())
			{
				M->NewSeedText = Typed;
				M->RefreshNewGame();
			}
		});
		// Alone, or with a crew: the crew's plaque does nothing yet (there is no multiplayer).
		auto ModePlaque = [&](const TCHAR* Label, bool bCrewPlaque)
		{
			return Plaque(Label, TAttribute<FLinearColor>::CreateLambda([Weak, bCrewPlaque]() { const UOceanWorldMenu* M = Weak.Get(); return M && M->bNewCrew == bCrewPlaque ? LitTint : DimTint; }),
				[]() {}, StepScale, Sz.Body, FMargin(6.f, 0.6f));
		};
		// A row: its name, then < the choice >.
		auto ChoiceRow = [&](const TCHAR* Name, TSharedPtr<SPixelText>& Line, TFunction<void()> Back, TFunction<void()> On)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.36f).VAlign(VAlign_Center)[RowName(Name)]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlaque(TEXT("<"), StepScale, Sz.Body, Back)]
				+ SHorizontalBox::Slot().FillWidth(0.64f).HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SAssignNew(Line, SPixelText).Text(TEXT(" ")).Scale(Sz.Value).Color(Color::Gold()).OutlineColor(Color::DarkOutline()).Justification(ETextJustify::Center)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlaque(TEXT(">"), StepScale, Sz.Body, On)];
		};
		auto Change = [Weak](TFunction<void(UOceanWorldMenu&)> Fn)
		{
			return [Weak, Fn]()
			{
				if (UOceanWorldMenu* M = Weak.Get())
				{
					Fn(*M);
					M->RefreshNewGame();
				}
			};
		};
		auto Note = [&](const TCHAR* Text, EVisibility Vis)
		{
			return Words(Text, Sz.Small, Color::FadedInk(), 1100.f)->AsShared();
		};
		NewGameSizes.Add(
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[Heading(TEXT("Chart a New Course"), Sz.Value + 0.6f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)[SNew(SPixelRope).Scale(2.f)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
			[
				TextRow(TEXT("Name of the World"), NameBox, SNew(SSpacer))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap * 0.6f, 0.f, 0.f)
			[
				TextRow(TEXT("Seed"), SeedBox, SmallPlaque(TEXT("Roll"), StepScale, Sz.Body, [Weak]()
				{
					if (UOceanWorldMenu* M = Weak.Get())
					{
						M->RollSeed();
					}
				}))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[
				SNew(SBox).Visibility(NotInCompact)[Note(TEXT("The same seed charts the same world: type a number, or any words."), NotInCompact)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap * 0.6f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.36f).VAlign(VAlign_Center)[RowName(TEXT("Crew"))]
				+ SHorizontalBox::Slot().FillWidth(0.64f).VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ModePlaque(TEXT("Lone Landlubber"), false)]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.f, 0.f, 0.f, 0.f)[ModePlaque(TEXT("A Crew"), true)]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[
				SNew(SBox).Visibility(NotInCompact)[Note(TEXT("Lone Landlubber: you sail alone. (Sailing with a crew of friends is not ready yet.)"), NotInCompact)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
			[
				ChoiceRow(TEXT("Size of the Seas"), SizeLine,
					Change([](UOceanWorldMenu& M) { M.NewSizeIndex = FMath::Max(M.NewSizeIndex - 1, 0); }),
					Change([](UOceanWorldMenu& M) { M.NewSizeIndex = FMath::Min(M.NewSizeIndex + 1, NumWorldSizes - 1); }))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap * 0.5f, 0.f, 0.f)
			[
				// (compact: its two ends written beside it rather than on a line of their own)
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)
				[
					SNew(SBox).Visibility(InCompact)[Words(TEXT("1,000 m"), Sz.Small, Color::FadedInk())]
				]
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(SPixelSlider)
					.Scale(2.6f)
					.Value_Lambda([Weak]() { const UOceanWorldMenu* M = Weak.Get(); return M ? float(M->NewSizeIndex) / float(NumWorldSizes - 1) : 1.f; })
					.OnChanged([Weak](float V)
					{
						if (UOceanWorldMenu* M = Weak.Get())
						{
							M->NewSizeIndex = FMath::Clamp(FMath::RoundToInt32(V * (NumWorldSizes - 1)), 0, NumWorldSizes - 1);
							M->RefreshNewGame();
						}
					})
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.f, 0.f, 0.f, 0.f)
				[
					SNew(SBox).Visibility(InCompact)[Words(TEXT("Endless"), Sz.Small, Color::FadedInk())]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox).Visibility(NotInCompact)
				+ SHorizontalBox::Slot().FillWidth(1.f)[Words(TEXT("1,000 m"), Sz.Small, Color::FadedInk())]
				+ SHorizontalBox::Slot().AutoWidth()[Words(TEXT("Endless"), Sz.Small, Color::FadedInk())]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
			[
				ChoiceRow(TEXT("Admin Rights"), AdminLine,
					Change([](UOceanWorldMenu& M) { M.bNewAdmin = !M.bNewAdmin; }),
					Change([](UOceanWorldMenu& M) { M.bNewAdmin = !M.bNewAdmin; }))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[
				Note(TEXT("Admin lets you use commands (press / in the game, /help lists them) and teleport from the chart. You can change it later in Captain's Orders."), EVisibility::Visible)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
			[
				ChoiceRow(TEXT("Set Out In"), SeasonLine,
					Change([](UOceanWorldMenu& M) { M.NewSeason = (M.NewSeason + OceanCalendar::NumSeasons - 1) % OceanCalendar::NumSeasons; }),
					Change([](UOceanWorldMenu& M) { M.NewSeason = (M.NewSeason + 1) % OceanCalendar::NumSeasons; }))
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, Sz.Gap * 1.5f, 0.f, 0.f)
			[
				Plaque(TEXT("Weigh Anchor!"), SailTint, [Weak]()
				{
					if (UOceanWorldMenu* M = Weak.Get())
					{
						M->SetSail();
					}
				}, Sz.Plank * 0.8f, Sz.Plank, FMargin(14.f, 1.2f))
			]);
		NewSizeTexts.Add(SizeLine);
		NewAdminTexts.Add(AdminLine);
		NewSeasonTexts.Add(SeasonLine);
		NewNameEdits.Add(NameEdit);
		NewSeedEdits.Add(SeedEdit);
	}
	// (Clipped: in a window too short even for the smallest, it is cut off at the board's edge.)
	const TSharedRef<SWidget> NewGame = Sheet(SNew(SPixelFit, NewGameSizes).Clipping(EWidgetClipping::ClipToBounds));

	// The Character page's way back (the board down the left steps aside so the pirate can be seen).
	const TSharedRef<SWidget> Done = SNew(SBox)
		.Visibility_Lambda([Weak]() { const UOceanWorldMenu* M = Weak.Get(); return M && M->CurrentPage == EOceanMenuPage::Character ? EVisibility::Visible : EVisibility::Collapsed; })
		[
			Plaque(TEXT("Done"), SailTint, [Weak]()
			{
				if (UOceanWorldMenu* M = Weak.Get())
				{
					M->ShowPage(EOceanMenuPage::Games);
				}
			}, PlaqueScale, PlaqueText, FMargin(10.f, 1.4f))
		];

	// The world shows through a veil (none over the title's sea until a page opens, none on the Character page).
	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SImage)
			.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.Visibility(EVisibility::HitTestInvisible)
			.ColorAndOpacity_Lambda([Weak]()
			{
				const UOceanWorldMenu* M = Weak.Get();
				float A = 0.5f;
				if (M && M->CurrentPage == EOceanMenuPage::Character)
				{
					A = 0.f;
				}
				else if (M && M->bTitleMode)
				{
					A = M->CurrentPage == EOceanMenuPage::Main ? 0.f : 0.3f;
				}
				return FSlateColor(FLinearColor(0.02f, 0.012f, 0.004f, A));
			})
		]
		+ SOverlay::Slot()
		.Padding(FMargin(36.f, 30.f, 36.f, 30.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SBox)
				.Visibility_Lambda([Weak]() { const UOceanWorldMenu* M = Weak.Get(); return M && M->CurrentPage == EOceanMenuPage::Character ? EVisibility::Collapsed : EVisibility::Visible; })
				[
					MakeSidebar()
				]
			]
			+ SHorizontalBox::Slot().FillWidth(1.f).Padding(30.f, 0.f, 0.f, 0.f)
			[
				SAssignNew(Switcher, SWidgetSwitcher)
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Center)[Voyage]
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)[Other]
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)[Settings]
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)[bTitleMode ? StaticCastSharedRef<SWidget>(SNew(SSpacer)) : OceanCharacterPage::Make(OceanWorld)]
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Center)[NewGame]
				+ SWidgetSwitcher::Slot()[SNew(SSpacer)]
			]
		]
		+ SOverlay::Slot()
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Top)
		.Padding(FMargin(36.f, 30.f, 0.f, 0.f))
		[
			Done
		];
}

void UOceanWorldMenu::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Switcher.Reset();
	TitleText.Reset();
	SeedTexts.Reset();
	TimeTexts.Reset();
	PlayedTexts.Reset();
	WaypointsTexts.Reset();
	VoyageHeadings.Reset();
	DayNoteTexts.Reset();
	StatusText.Reset();
	PageNameText.Reset();
	ContinueText.Reset();
	OtherList.Reset();
	SettingLines.Reset();
	SettingsTabs.Reset();
	PlayerNameEdit.Reset();
	GameNameEdit.Reset();
	NewNameEdits.Reset();
	NewSeedEdits.Reset();
	NewSizeTexts.Reset();
	NewAdminTexts.Reset();
	NewSeasonTexts.Reset();
}

void UOceanWorldMenu::SetRenderDistance(float Meters)
{
	if (OceanWorld.IsValid())
	{
		OceanWorld->SetRenderDistance(Meters, true);
	}
	RefreshSettings();
}

void UOceanWorldMenu::RefreshSettings()
{
	for (const TPair<TSharedPtr<SPixelText>, TFunction<FString()>>& L : SettingLines)
	{
		if (L.Key.IsValid() && L.Value)
		{
			L.Key->SetText(L.Value());
		}
	}
}

void UOceanWorldMenu::ShowSettingsTab(bool bPlayer)
{
	bPlayerTab = bPlayer;
	if (SettingsTabs.IsValid())
	{
		SettingsTabs->SetActiveWidgetIndex(bPlayer ? 1 : 0);
	}
	if (PageNameText.IsValid() && CurrentPage == EOceanMenuPage::Settings)
	{
		PageNameText->SetText(bPlayer ? TEXT("The Captain: player settings") : TEXT("The Ship: game settings"));
	}
	// (The names as they are now, in case a command changed them.)
	if (OceanWorld.IsValid())
	{
		if (bPlayer && PlayerNameEdit.IsValid() && !PlayerNameEdit->HasKeyboardFocus())
		{
			PlayerNameEdit->SetText(FText::FromString(OceanWorld->GetPlayerName()));
		}
		if (!bPlayer && GameNameEdit.IsValid() && !GameNameEdit->HasKeyboardFocus())
		{
			GameNameEdit->SetText(FText::FromString(OceanWorld->GetGameSettings().GameName));
		}
	}
	RefreshSettings();
	if (bOpen)
	{
		SetKeyboardFocus();
	}
}

void UOceanWorldMenu::ChangeSetting(TFunctionRef<void(FOceanSettings&)> Change)
{
	if (!OceanWorld.IsValid())
	{
		return;
	}
	FOceanSettings S = OceanWorld->GetGameSettings();
	Change(S);
	OceanWorld->ApplySettings(S, true);
	RefreshSettings();
}

void UOceanWorldMenu::ApplyGraphics()
{
	if (UGameUserSettings* G = OceanMenu::GraphicsSettings())
	{
		// (Playing in the editor, the window and its resolution are the editor's: only the rest.)
		if (GIsEditor)
		{
			G->ApplyNonResolutionSettings();
		}
		else
		{
			G->ApplySettings(false);
		}
		G->SaveSettings();
	}
	RefreshSettings();
}

// ----------------------------------------------------------------------------------------------------
// Opening, closing and moving between screens
// ----------------------------------------------------------------------------------------------------

void UOceanWorldMenu::RefreshVoyage()
{
	using namespace OceanMenu;
	// The voyage that Continue Voyage carries on (the title screen).
	if (ContinueText.IsValid())
	{
		const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load();
		if (Save && Save->Worlds.Num() > 0)
		{
			const FOceanWorldRecord& R = Save->Worlds[0];
			ContinueText->SetText(FString::Printf(TEXT("%s, %s at sea"), *VoyageName(R), *Duration(R.MinutesPlayed)));
		}
	}
	if (!OceanWorld.IsValid() || bTitleMode)
	{
		return;
	}
	auto SetAll = [](const TArray<TSharedPtr<SPixelText>>& Texts, const FString& Text)
	{
		for (const TSharedPtr<SPixelText>& T : Texts)
		{
			if (T.IsValid())
			{
				T->SetText(Text);
			}
		}
	};
	const AProceduralOceanWorld& O = *OceanWorld;
	const int32 Seed = O.World.Seed;
	SetAll(VoyageHeadings, TEXT("Aboard ") + O.GetWorldName());
	FNumberFormattingOptions Opts;
	Opts.UseGrouping = true;
	const FString Seas = O.World.bEndless ? FString(TEXT("endless seas"))
		: (O.World.WorldSizeKm > 100.f ? FString::Printf(TEXT("a world %s km round"), *FText::AsNumber(FMath::RoundToInt32(O.World.WorldSizeKm), &Opts).ToString())
		: FString::Printf(TEXT("%s km of sea"), *FText::AsNumber(FMath::RoundToInt32(O.World.WorldSizeKm), &Opts).ToString()));
	SetAll(SeedTexts, FString::Printf(TEXT("Seed %d, %s"), Seed, *Seas));
	const UOceanSkyCycle* Sky = O.GetSkyCycle();
	SetAll(TimeTexts, Sky ? FString::Printf(TEXT("%s, %s\n%s"), *Sky->GetClockText(), *Sky->GetPartOfDay(), *Sky->GetSeasonText()) : FString(TEXT("Daytime")));
	float Minutes = 0.f;
	if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
	{
		if (const FOceanWorldRecord* R = Save->Find(Seed))
		{
			Minutes = R->MinutesPlayed;
		}
	}
	const int32 Gold = O.GetTreasureHunt() ? O.GetTreasureHunt()->GetGold() : 0;
	SetAll(PlayedTexts, FString::Printf(TEXT("At sea %s\n%d gold doubloon%s"), *Duration(Minutes), Gold, Gold == 1 ? TEXT("") : TEXT("s")));
	const int32 N = O.GetWaypoints().Num();
	SetAll(WaypointsTexts, N == 0 ? FString(TEXT("No spots marked yet (F9 marks one)")) : FString::Printf(TEXT("%d spot%s marked"), N, N == 1 ? TEXT("") : TEXT("s")));
	SetAll(DayNoteTexts, FString::Printf(TEXT("A whole day and night pass in %s of play."), *DayLengthText(O.GetGameSettings().DayLengthMinutes)));
}

void UOceanWorldMenu::Open(bool bPauseGame)
{
	APlayerController* PC = GetOwningPlayer();
	if (bOpen || !PC)
	{
		return;
	}
	const double OpenStart = FPlatformTime::Seconds();
	bOpen = true;
	if (!IsInViewport())
	{
		AddToViewport(100); // builds the widget on first open
	}
	if (OceanWorld.IsValid() && !bTitleMode)
	{
		OceanWorld->SaveProgress(true); // so the log and the time at sea are up to date (written in the background)
	}
	RefreshVoyage();
	RefreshTitle();
	bPausedGame = bPauseGame && !bTitleMode;
	SetVisibility(ESlateVisibility::Visible);
	SetIsFocusable(true);
	ShowPage(bTitleMode ? EOceanMenuPage::Main : EOceanMenuPage::Games);
	FInputModeUIOnly Mode;
	Mode.SetWidgetToFocus(TakeWidget());
	Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	PC->SetInputMode(Mode);
	PC->SetShowMouseCursor(true);
	PC->SetPause(bPausedGame);
	UE_LOG(LogOceanMenu, Display, TEXT("Menu opened in %.1f ms"), (FPlatformTime::Seconds() - OpenStart) * 1000.0);
}

void UOceanWorldMenu::Close()
{
	APlayerController* PC = GetOwningPlayer();
	if (!bOpen || bTitleMode)
	{
		return;
	}
	if (CurrentPage == EOceanMenuPage::Character)
	{
		LeaveCharacterPage();
		CurrentPage = EOceanMenuPage::Games;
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
	// While playing there is no empty page: Main is This Voyage. On the title screen there is no voyage or pirate.
	if (Page == EOceanMenuPage::Main && !bTitleMode)
	{
		Page = EOceanMenuPage::Games;
	}
	if (bTitleMode && (Page == EOceanMenuPage::Games || Page == EOceanMenuPage::Character))
	{
		Page = EOceanMenuPage::Main;
	}
	if (CurrentPage == EOceanMenuPage::Character && Page != EOceanMenuPage::Character)
	{
		LeaveCharacterPage();
		if (APlayerController* PC = GetOwningPlayer(); PC && bOpen)
		{
			PC->SetPause(bPausedGame);
		}
	}
	if (Page == EOceanMenuPage::Character && CurrentPage != EOceanMenuPage::Character && OceanWorld.IsValid())
	{
		// The game runs on behind this page (the pirate breathes, the coat blows, the changes ease in).
		if (APlayerController* PC = GetOwningPlayer())
		{
			PC->SetPause(false);
		}
		OceanWorld->BeginCharacterView();
	}
	CurrentPage = Page;
	if (!Switcher.IsValid())
	{
		return;
	}
	if (Page != EOceanMenuPage::NewGame)
	{
		SetStatus(IdleStatus());
	}
	if (Page == EOceanMenuPage::OtherGames)
	{
		FillOtherGames();
	}
	if (Page == EOceanMenuPage::Settings)
	{
		ShowSettingsTab(bPlayerTab);
	}
	if (Page == EOceanMenuPage::Games)
	{
		RefreshVoyage();
	}
	if (Page == EOceanMenuPage::NewGame)
	{
		if (NewSeedText.IsEmpty())
		{
			RollSeed();
		}
		RefreshNewGame();
	}
	Switcher->SetActiveWidgetIndex(Page == EOceanMenuPage::OtherGames ? 1 : (Page == EOceanMenuPage::Settings ? 2 : (Page == EOceanMenuPage::Character ? 3
		: (Page == EOceanMenuPage::NewGame ? 4 : (Page == EOceanMenuPage::Main ? 5 : 0)))));
	if (PageNameText.IsValid())
	{
		PageNameText->SetText(Page == EOceanMenuPage::NewGame ? TEXT("Set Sail: chart a new world")
			: Page == EOceanMenuPage::OtherGames ? TEXT("Ship's Log: your voyages")
			: Page == EOceanMenuPage::Settings ? (bPlayerTab ? TEXT("The Captain: player settings") : TEXT("The Ship: game settings"))
			: Page == EOceanMenuPage::Character ? TEXT("Your pirate")
			: Page == EOceanMenuPage::Main ? TEXT("A pirate's life for you")
			: TEXT("This voyage so far"));
	}
	// The plaque that was clicked may just have been hidden: keep the keyboard on the menu so Esc still works.
	if (bOpen)
	{
		SetKeyboardFocus();
	}
}

void UOceanWorldMenu::LeaveCharacterPage()
{
	if (OceanWorld.IsValid())
	{
		OceanWorld->EndCharacterView();
		OceanWorld->SetPlayerLook(OceanWorld->GetPlayerLook(), true);
	}
}

void UOceanWorldMenu::HandleEscape()
{
	if (bTitleMode)
	{
		// The title screen stays: Esc only puts a page away.
		ShowPage(EOceanMenuPage::Main);
		return;
	}
	if (CurrentPage == EOceanMenuPage::Games || CurrentPage == EOceanMenuPage::Main)
	{
		Close();
	}
	else
	{
		ShowPage(EOceanMenuPage::Games);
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
	if (Key == EKeys::Gamepad_Special_Right)
	{
		if (bTitleMode)
		{
			ShowPage(EOceanMenuPage::Main);
		}
		else
		{
			Close();
		}
		return FReply::Handled();
	}
	if (Key == EKeys::F12 && OceanWorld.IsValid() && !bTitleMode)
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
	if (!OtherList.IsValid())
	{
		return;
	}
	OtherList->ClearChildren();
	const TWeakObjectPtr<UOceanWorldMenu> Weak(this);

	auto Heading2 = [this](const FString& Text, bool bFirst)
	{
		OtherList->AddSlot().Padding(2.f, bFirst ? 0.f : 18.f, 0.f, 8.f)
		[
			Heading(Text, 3.8f)
		];
	};
	auto Entry = [this, Weak](const FString& Label, const FString& Detail, const FLinearColor& Tint, int32 Seed, const FString& Level)
	{
		OtherList->AddSlot().Padding(0.f, 5.f, 18.f, 5.f)
		[
			SNew(SPixelButton)
			.Scale(2.8f)
			.Tint(Tint)
			.Padding(FMargin(8.f, 1.4f))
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
				+ SVerticalBox::Slot().AutoHeight()[PlaqueLabel(Label, 3.8f, ETextJustify::Left)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)
				[
					SNew(SPixelText).Text(Detail).Scale(SmallText).Color(Color::Engraved()).ShadowColor(Color::EngravedLight()).WrapWidth(1000.f)
				]
			]
		];
	};

	// Your voyages, latest first: each carries on where you left off.
	const int32 Current = OceanWorld.IsValid() && !bTitleMode ? OceanWorld->World.Seed : MIN_int32;
	Heading2(TEXT("Your Voyages (carry on where you left off)"), true);
	int32 NumWorlds = 0;
	if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
	{
		for (const FOceanWorldRecord& R : Save->Worlds)
		{
			if (R.Seed == Current)
			{
				continue;
			}
			FString Detail = FString::Printf(TEXT("At sea %s, %d spot%s marked, %d doubloon%s. Last aboard %s"), *Duration(R.MinutesPlayed), R.Waypoints.Num(),
				R.Waypoints.Num() == 1 ? TEXT("") : TEXT("s"), R.Gold, R.Gold == 1 ? TEXT("") : TEXT("s"), *When(R.LastPlayed));
			if (R.bAdmin)
			{
				Detail += TEXT(". Admin");
			}
			Entry(FString::Printf(TEXT("%s (seed %d)"), *VoyageName(R), R.Seed), Detail, PlainTint, R.Seed, FString());
			++NumWorlds;
		}
	}
	if (NumWorlds == 0)
	{
		OtherList->AddSlot().Padding(4.f, 2.f)
		[
			Words(bTitleMode ? TEXT("No voyages yet: Set Sail charts your first.") : TEXT("Voyages you chart with Set Sail are logged here."), BodyText, Color::FadedInk(), 1000.f)
		];
	}

	// The other levels in this project.
	const TArray<FString>& Levels = OtherLevels();
	if (Levels.Num() > 0)
	{
		Heading2(TEXT("Other Shores (the project's other levels)"), false);
		for (const FString& Level : Levels)
		{
			Entry(PrettyLevelName(FPackageName::GetShortName(Level)), FPackageName::GetLongPackagePath(Level), DimTint, 0, Level);
		}
	}
	OtherList->ScrollToStart();
}

// ----------------------------------------------------------------------------------------------------
// Plaques
// ----------------------------------------------------------------------------------------------------

void UOceanWorldMenu::RefreshNewGame()
{
	using namespace OceanMenu;
	NewSizeIndex = FMath::Clamp(NewSizeIndex, 0, NumWorldSizes - 1);
	const float Km = WorldSizes[NewSizeIndex];
	FNumberFormattingOptions Opts;
	Opts.UseGrouping = true;
	const FString Size = Km <= 0.f ? FString(TEXT("Endless"))
		: Km >= 1000.f ? FText::AsNumber(int32(Km), &Opts).ToString() + (Km == 12742.f ? TEXT(" km (the Earth)") : TEXT(" km across"))
		: FText::AsNumber(int32(Km * 1000.f), &Opts).ToString() + TEXT(" m across");
	for (const TSharedPtr<SPixelText>& T : NewSizeTexts)
	{
		if (T.IsValid())
		{
			T->SetText(Size);
		}
	}
	for (const TSharedPtr<SPixelText>& T : NewAdminTexts)
	{
		if (T.IsValid())
		{
			T->SetText(bNewAdmin ? TEXT("On") : TEXT("Off"));
		}
	}
	for (const TSharedPtr<SPixelText>& T : NewSeasonTexts)
	{
		if (T.IsValid())
		{
			T->SetText(OceanCalendar::SeasonName(EOceanSeason(FMath::Clamp(NewSeason, 0, OceanCalendar::NumSeasons - 1))));
		}
	}
	// The name and the seed are in a box at each size the page is built at: all show what was typed.
	auto Sync = [](const TArray<TSharedPtr<SEditableText>>& Edits, const FString& Value)
	{
		for (const TSharedPtr<SEditableText>& E : Edits)
		{
			if (E.IsValid() && !E->HasKeyboardFocus() && E->GetText().ToString() != Value)
			{
				E->SetText(FText::FromString(Value));
			}
		}
	};
	Sync(NewNameEdits, NewName);
	Sync(NewSeedEdits, NewSeedText);
	// A seed sailed before: say that a new voyage starts that world over.
	FString Status = TEXT("Weigh Anchor! charts the world and puts you ashore in it.");
	if (!NewSeedText.TrimStartAndEnd().IsEmpty())
	{
		if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
		{
			if (const FOceanWorldRecord* R = Save->Find(NewWorldSeed()))
			{
				Status = FString::Printf(TEXT("You have sailed this seed before (%s): a new voyage starts it over. The Ship's Log carries on with it."), *VoyageName(*R));
			}
		}
	}
	if (CurrentPage == EOceanMenuPage::NewGame)
	{
		SetStatus(Status);
	}
}

int32 UOceanWorldMenu::NewWorldSeed() const
{
	const FString T = NewSeedText.TrimStartAndEnd();
	bool bNumber = !T.IsEmpty() && T.Len() <= 10;
	for (int32 i = 0; i < T.Len() && bNumber; ++i)
	{
		bNumber = FChar::IsDigit(T[i]) || (i == 0 && T[i] == TEXT('-') && T.Len() > 1);
	}
	if (bNumber)
	{
		const int64 V = FCString::Atoi64(*T);
		if (V >= MIN_int32 && V <= MAX_int32)
		{
			return int32(V);
		}
	}
	// Words make a seed too (the same words, the same world, whatever their capitals).
	return int32(FCrc::StrCrc32(*T.ToLower()) & 0x7FFFFFFFu);
}

void UOceanWorldMenu::RollSeed()
{
	int32 Seed = FMath::RandRange(1, 999999999);
	while (OceanWorld.IsValid() && !bTitleMode && Seed == OceanWorld->World.Seed)
	{
		Seed = FMath::RandRange(1, 999999999);
	}
	NewSeedText = FString::FromInt(Seed);
	RefreshNewGame();
}

void UOceanWorldMenu::SetSail()
{
	if (bLeaving || !OceanWorld.IsValid())
	{
		return;
	}
	bLeaving = true;
	// The seed typed (a number, or words), or a fresh random one.
	if (NewSeedText.TrimStartAndEnd().IsEmpty())
	{
		RollSeed();
	}
	const int32 Seed = NewWorldSeed();
	const float Km = OceanMenu::WorldSizes[FMath::Clamp(NewSizeIndex, 0, OceanMenu::NumWorldSizes - 1)];
	const FString Name = NewName.TrimStartAndEnd();
	SetStatus(FString::Printf(TEXT("Weighing anchor for %s..."), Name.IsEmpty() ? *FString::Printf(TEXT("world %d"), Seed) : *Name));
	if (APlayerController* PC = GetOwningPlayer())
	{
		PC->SetPause(false);
	}
	// (Next time the page opens it rolls a new seed and has no name.)
	const bool bCrew = bNewCrew;
	NewSeedText.Reset();
	NewName.Reset();
	OceanWorld->StartNewWorld(Seed, Km, bNewAdmin, NewSeason, Name, bCrew);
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
		SetStatus(TEXT("Hoisting the sails..."));
		if (OceanWorld.IsValid())
		{
			OceanWorld->PlayWorld(Seed, true);
		}
		else
		{
			UGameplayStatics::OpenLevel(this, FName(GameLevel()), true, FString::Printf(TEXT("Seed=%d?Continue=1"), Seed));
		}
		return;
	}
	if (OceanWorld.IsValid() && !bTitleMode)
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

void UOceanWorldMenu::ContinueVoyage()
{
	const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load();
	if (Save && Save->Worlds.Num() > 0)
	{
		PlayChoice(Save->Worlds[0].Seed, FString());
	}
}

void UOceanWorldMenu::ReturnToPort()
{
	if (bLeaving)
	{
		return;
	}
	bLeaving = true;
	SetStatus(TEXT("Saving the ship's log and returning to port..."));
	if (OceanWorld.IsValid())
	{
		OceanWorld->SaveProgress();
	}
	if (APlayerController* PC = GetOwningPlayer())
	{
		PC->SetPause(false);
	}
	UGameplayStatics::OpenLevel(this, FName(MenuLevel()), true);
}

void UOceanWorldMenu::HandleQuit()
{
	if (bLeaving)
	{
		return;
	}
	bLeaving = true;
	if (OceanWorld.IsValid() && !bTitleMode)
	{
		SetStatus(TEXT("Saving the ship's log..."));
		OceanWorld->SaveProgress();
	}
	UKismetSystemLibrary::QuitGame(this, GetOwningPlayer(), EQuitPreference::Quit, false);
}
