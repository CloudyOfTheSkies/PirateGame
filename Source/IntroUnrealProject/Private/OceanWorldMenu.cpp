#include "OceanWorldMenu.h"

#include "OceanCharacterPage.h"
#include "OceanPixelUI.h"
#include "OceanSkyCycle.h"
#include "OceanCalendar.h"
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

	/** A board's text sizes and spacing. */
	struct FBoardSize
	{
		float Heading;
		float Body;
		float Small;
		float Frame; // the board's frame and icons
		float Gap;   // times the usual space between lines
	};
	// Biggest first. Each board is built at every size and shows the biggest that fits (SPixelFit): the art's sizes
	// step with the screen's resolution, so how much fits changes from one screen to another.
	const FBoardSize BoardSizes[] = {
		{ 5.f, BodyText, SmallText, BoardScale, 1.f },
		{ 5.f, BodyText, 2.4f, BoardScale, 0.4f }, // the same big text, closer together (2.4: below 2.3 it is unreadable at 720 lines)
		{ 4.f, 3.f, 3.f, BoardScale, 0.6f },
		{ 4.f, 3.f, 2.4f, 3.f, 0.4f },
	};
	constexpr int32 NumBoardSizes = UE_ARRAY_COUNT(BoardSizes);

	// Paint on the planks: a little green for a new voyage, sea-blue for the other games, red for quitting.
	const FLinearColor NewGameTint(0.8f, 1.f, 0.72f);
	/** The sizes a new world can be made (km across; 0 = endless). Over 100 km a world is a planet (the Earth is 12,742 km). */
	constexpr float WorldSizes[] = { 1.f, 2.f, 5.f, 10.f, 20.f, 50.f, 100.f, 1000.f, 12742.f, 0.f };
	constexpr int32 NumWorldSizes = UE_ARRAY_COUNT(WorldSizes);
	const FLinearColor OtherTint(0.76f, 0.9f, 1.f);
	const FLinearColor PlainTint(1.f, 1.f, 1.f);
	const FLinearColor QuitTint(1.f, 0.62f, 0.55f);
	const FLinearColor WorldTint(0.82f, 1.f, 0.95f);
	const FLinearColor OpenPageTint(1.3f, 1.08f, 0.55f); // the rail's button for the page that is open: lit up gold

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
	static TSharedRef<SWidget> PlankButton(const FString& Label, const FLinearColor& Tint, TFunction<void()> OnClick, float Scale = ButtonScale)
	{
		return SNew(SPixelButton)
			.Scale(Scale)
			.Tint(Tint)
			.Padding(FMargin(10.f, 3.f))
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				SNew(SPixelText)
				.Text(Label)
				.Scale(Scale * ButtonText / ButtonScale)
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

	/** A gold heading on a board. */
	static TSharedRef<SWidget> BoardHeading(const FString& Text, float Scale)
	{
		return SNew(SPixelText).Text(Text).Scale(Scale).Color(Color::Gold()).ShadowColor(Color::DarkOutline());
	}

	struct FKeyLine
	{
		const TCHAR* Key;
		const TCHAR* Value;
	};

	/** Keys and what they do, in two columns. */
	static TSharedRef<SWidget> KeyList(std::initializer_list<FKeyLine> Keys, const FBoardSize& S)
	{
		TSharedRef<SVerticalBox> Box = SNew(SVerticalBox);
		for (const FKeyLine& K : Keys)
		{
			Box->AddSlot().AutoHeight().Padding(0.f, 3.f * S.Gap)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.34f)
				[
					SNew(SPixelText).Text(K.Key).Scale(S.Body).Color(Color::Gold()).ShadowColor(Color::DarkOutline())
				]
				+ SHorizontalBox::Slot().FillWidth(0.66f)
				[
					SNew(SPixelText).Text(K.Value).Scale(S.Body).Color(Color::Bone()).ShadowColor(Color::DarkOutline())
				]
			];
		}
		return Box;
	}

	/** A board built at every size, showing the biggest that fits. */
	static TSharedRef<SWidget> FitBoard(TFunctionRef<TSharedRef<SWidget>(int32)> Make)
	{
		TArray<TSharedRef<SWidget>> Versions;
		for (int32 Step = 0; Step < NumBoardSizes; ++Step)
		{
			Versions.Add(Make(Step));
		}
		return SNew(SPixelFit, Versions);
	}
}

// ----------------------------------------------------------------------------------------------------
// Building the screens
// ----------------------------------------------------------------------------------------------------

bool UOceanWorldMenu::IsNightNow() const
{
	const UOceanSkyCycle* Sky = OceanWorld.IsValid() ? OceanWorld->GetSkyCycle() : nullptr;
	return Sky && Sky->IsNight();
}

TSharedRef<SWidget> UOceanWorldMenu::MakeVoyageBoard(int32 Step)
{
	using namespace OceanMenu;
	using namespace OceanPixelUI;
	const FBoardSize& S = BoardSizes[Step];
	const TWeakObjectPtr<UOceanWorldMenu> Weak(this);
	auto Line = [&S](const TSharedRef<SWidget>& Icon, TArray<TSharedPtr<SPixelText>>& Texts)
	{
		TSharedPtr<SPixelText> Out;
		TSharedRef<SWidget> Row = SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 18.f, 0.f)[IconCell(Icon, S.Frame)]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
			[
				SAssignNew(Out, SPixelText).Scale(S.Body).Color(Color::Bone()).ShadowColor(Color::DarkOutline()).WrapWidth(560.f)
			];
		Texts.Add(Out);
		return Row;
	};
	// The sun by day, the moon by night.
	const TSharedRef<SWidget> SunOrMoon = SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SPixelIcon).Icon(EIcon::Sun).Scale(S.Frame)
			.Visibility_Lambda([Weak]() { return Weak.IsValid() && Weak->IsNightNow() ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
		]
		+ SOverlay::Slot()
		[
			SNew(SPixelIcon).Icon(EIcon::Moon).Scale(S.Frame)
			.Visibility_Lambda([Weak]() { return Weak.IsValid() && Weak->IsNightNow() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
		];
	return SNew(SPixelFrame)
		.Frame(EFrame::Log)
		.Scale(S.Frame)
		.Padding(FMargin(7.f, S.Gap < 1.f ? 4.f : 6.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[BoardHeading(TEXT("THE VOYAGE"), S.Heading)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 16.f * S.Gap, 0.f, 0.f)[Line(SNew(SPixelIcon).Icon(EIcon::Anchor).Scale(S.Frame), SeedTexts)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f * S.Gap, 0.f, 0.f)[Line(SunOrMoon, TimeTexts)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f * S.Gap, 0.f, 0.f)[Line(SNew(SPixelIcon).Icon(EIcon::Coin).Scale(S.Frame), PlayedTexts)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 12.f * S.Gap, 0.f, 0.f)[Line(SNew(SPixelIcon).Icon(EIcon::XMark).Scale(S.Frame), WaypointsTexts)]
		];
}

TSharedRef<SWidget> UOceanWorldMenu::MakeControlsBoard(int32 Step)
{
	using namespace OceanMenu;
	const FBoardSize& S = BoardSizes[Step];
	return SNew(SPixelFrame)
		.Frame(EFrame::Log)
		.Scale(S.Frame)
		.Padding(FMargin(7.f, S.Gap < 1.f ? 4.f : 6.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()[BoardHeading(TEXT("HOW TO PLAY"), S.Heading)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 14.f * S.Gap, 0.f, 0.f)
			[
				KeyList({ { TEXT("W A S D"), TEXT("walk and swim") }, { TEXT("Mouse"), TEXT("look around") }, { TEXT("Space"), TEXT("jump, swim up") },
					{ TEXT("C / Ctrl"), TEXT("dive down") }, { TEXT("F"), TEXT("fly on or off") }, { TEXT("F9"), TEXT("save this spot") },
					{ TEXT("F7"), TEXT("go to a saved spot") }, { TEXT("F12"), TEXT("captain's log") }, { TEXT("M"), TEXT("the map, big or small") },
					{ TEXT("E"), TEXT("dig for treasure") }, { TEXT("Esc"), TEXT("back to the game") } }, S)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 22.f * S.Gap, 0.f, 0.f)
			[
				SNew(SPixelText).Text(TEXT("A whole day and night pass in two hours of play.")).Scale(S.Small).Color(Color::Sand()).ShadowColor(Color::DarkOutline())
				.WrapWidth(600.f)
			]
		];
}

TSharedRef<SWidget> UOceanWorldMenu::RebuildWidget()
{
	using namespace OceanMenu;
	using namespace OceanPixelUI;
	// (The voyage board adds its lines again as it is built.)
	SeedTexts.Reset();
	TimeTexts.Reset();
	PlayedTexts.Reset();
	WaypointsTexts.Reset();
	RenderButtonTexts.Reset();
	RenderValueTexts.Reset();
	NewSizeTexts.Reset();
	NewAdminTexts.Reset();
	NewSeasonTexts.Reset();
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

	// The middle of the screen, first the voyage (what the menu opens on): how it is going and the keys, side by side.
	// (The keys need the wider board; on a narrow screen both shrink together.)
	const TSharedRef<SWidget> Voyage = SNew(SBox)
		.WidthOverride(1660.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(0.47f).VAlign(VAlign_Center).Padding(0.f, 0.f, 20.f, 0.f)[FitBoard([this](int32 Step) { return MakeVoyageBoard(Step); })]
			+ SHorizontalBox::Slot().FillWidth(0.53f).VAlign(VAlign_Center).Padding(20.f, 0.f, 0.f, 0.f)[FitBoard([this](int32 Step) { return MakeControlsBoard(Step); })]
		];

	// The other pages are a sheet of parchment in the same place.
	auto Sheet = [](const TSharedRef<SWidget>& Body)
	{
		return SNew(SBox)
			.WidthOverride(1400.f)
			[
				SNew(SPixelFrame)
				.Frame(EFrame::Panel)
				.Scale(BoardScale)
				.Padding(FMargin(8.f, 6.f))
				[
					Body
				]
			];
	};

	// Play Another Game: the ocean worlds you have played and the project's other levels.
	const TSharedRef<SWidget> Other = Sheet(
		SAssignNew(OtherList, SScrollBox)
		.ScrollBarStyle(&ScrollBarStyle())
		.ScrollBarThickness(FVector2D(16.f, 16.f)));

	// Settings: the render distance.
	const float MinRd = AProceduralOceanWorld::MinRenderDistanceM, MaxRd = AProceduralOceanWorld::MaxRenderDistanceM;
	auto Step = [Call](float Delta)
	{
		return Call([Delta](UOceanWorldMenu& M) { M.SetRenderDistance((M.OceanWorld.IsValid() ? M.OceanWorld->GetRenderDistance() : 10000.f) + Delta); });
	};
	auto SmallPlank = [](const FString& Label, float Scale, float TextScale, TFunction<void()> OnClick)
	{
		return SNew(SPixelButton)
			.Scale(Scale)
			.Tint(FLinearColor::White)
			.Padding(FMargin(5.f, 2.f))
			.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
			[
				SNew(SPixelText).Text(Label).Scale(TextScale).Color(Color::Bone()).ShadowColor(Color::DarkOutline()).Justification(ETextJustify::Center)
			];
	};
	// Built at several sizes, biggest first: the biggest that fits shows (SPixelFit).
	struct FSettingsSize
	{
		float Plank;     // the Render Distance button, and its words
		float PlankText;
		float Board;     // the frame and the little buttons, and the words on them
		float Body;
		float Value;     // the number
		float Gap;
	};
	TArray<TSharedRef<SWidget>> SettingsSizes;
	for (const FSettingsSize& Sz : { FSettingsSize{ ButtonScale, ButtonText, BoardScale, BodyText, 6.f, 18.f }, FSettingsSize{ ButtonScale, ButtonText, BoardScale, BodyText, 5.f, 8.f },
		FSettingsSize{ 4.f, 4.f, 3.f, 3.f, 5.f, 10.f }, FSettingsSize{ 3.f, 3.f, 3.f, 2.4f, 4.f, 4.f } })
	{
		TSharedPtr<SPixelText> ButtonLine, ValueLine;
		SettingsSizes.Add(
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SPixelButton)
				.Scale(Sz.Plank)
				.Tint(WorldTint)
				.Padding(FMargin(10.f, 3.f))
				.OnClicked_Lambda([Weak]()
				{
					if (UOceanWorldMenu* M = Weak.Get())
					{
						M->bRenderEditOpen = !M->bRenderEditOpen;
						M->RefreshSettings();
					}
					return FReply::Handled();
				})
				[
					SAssignNew(ButtonLine, SPixelText).Text(TEXT("Render Distance")).Scale(Sz.PlankText).Color(Color::Bone()).ShadowColor(Color::DarkOutline())
					.Justification(ETextJustify::Center)
				]
			]
			// Opened by the button: the value, buttons to step it and a slider.
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
			[
				SNew(SPixelFrame)
				.Frame(EFrame::Panel)
				.Scale(Sz.Board)
				.Padding(FMargin(6.f, 4.f))
				.Visibility_Lambda([Weak]() { const UOceanWorldMenu* M = Weak.Get(); return M && M->bRenderEditOpen ? EVisibility::Visible : EVisibility::Collapsed; })
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)[SmallPlank(TEXT("-1000"), Sz.Board, Sz.Body, Step(-1000.f))]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlank(TEXT("-100"), Sz.Board, Sz.Body, Step(-100.f))]
						+ SHorizontalBox::Slot().FillWidth(1.f).HAlign(HAlign_Center).VAlign(VAlign_Center)
						[
							SAssignNew(ValueLine, SPixelText).Text(TEXT("10,000 m")).Scale(Sz.Value).Color(Color::Gold()).OutlineColor(Color::DarkOutline())
							.Justification(ETextJustify::Center)
						]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlank(TEXT("+100"), Sz.Board, Sz.Body, Step(100.f))]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(8.f, 0.f, 0.f, 0.f)[SmallPlank(TEXT("+1000"), Sz.Board, Sz.Body, Step(1000.f))]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
					[
						SNew(SPixelSlider)
						.Value_Lambda([Weak, MinRd, MaxRd]()
						{
							const UOceanWorldMenu* M = Weak.Get();
							const float Rd = (M && M->OceanWorld.IsValid()) ? M->OceanWorld->GetRenderDistance() : 10000.f;
							return (Rd - MinRd) / (MaxRd - MinRd);
						})
						.OnChanged([Weak, MinRd, MaxRd](float V)
						{
							if (UOceanWorldMenu* M = Weak.Get())
							{
								M->SetRenderDistance(FMath::Lerp(MinRd, MaxRd, V));
							}
						})
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.f)[SNew(SPixelText).Text(TEXT("100 m")).Scale(SmallText).Color(Color::Ink())]
						+ SHorizontalBox::Slot().AutoWidth()[SNew(SPixelText).Text(TEXT("12,000 m")).Scale(SmallText).Color(Color::Ink())]
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
			[
				SNew(SPixelText).Text(TEXT("How far you can see. Less runs faster.")).Scale(Sz.Body).Color(Color::Ink()).Justification(ETextJustify::Center)
			]);
		RenderButtonTexts.Add(ButtonLine);
		RenderValueTexts.Add(ValueLine);
	}
	const TSharedRef<SWidget> Settings = Sheet(SNew(SPixelFit, SettingsSizes));

	// New Voyage: the new world's size, whether commands are allowed in it, and the season it starts in.
	struct FNewSize
	{
		float Board;   // the frame, its little buttons and the words on them
		float Body;
		float Value;   // the choice itself
		float Plank;   // Set Sail
		float Gap;
	};
	TArray<TSharedRef<SWidget>> NewGameSizes;
	for (const FNewSize& Sz : { FNewSize{ BoardScale, BodyText, 5.f, ButtonScale, 16.f }, FNewSize{ BoardScale, 3.f, 4.f, 4.f, 8.f }, FNewSize{ 3.f, 2.4f, 3.f, 3.f, 4.f } })
	{
		TSharedPtr<SPixelText> SizeLine, AdminLine, SeasonLine;
		// A row: its name, then < the choice >.
		auto ChoiceRow = [&](const TCHAR* Name, TSharedPtr<SPixelText>& Line, TFunction<void()> Back, TFunction<void()> On)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.36f).VAlign(VAlign_Center)
				[
					SNew(SPixelText).Text(Name).Scale(Sz.Body).Color(Color::Ink())
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlank(TEXT("<"), Sz.Board, Sz.Body, Back)]
				+ SHorizontalBox::Slot().FillWidth(0.64f).HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SAssignNew(Line, SPixelText).Text(TEXT("")).Scale(Sz.Value).Color(Color::Gold()).OutlineColor(Color::DarkOutline()).Justification(ETextJustify::Center)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlank(TEXT(">"), Sz.Board, Sz.Body, On)];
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
		NewGameSizes.Add(
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
			[
				SNew(SPixelText).Text(TEXT("A new world")).Scale(Sz.Value).Color(Color::RedInk())
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
			[
				ChoiceRow(TEXT("World size"), SizeLine,
					Change([](UOceanWorldMenu& M) { M.NewSizeIndex = FMath::Max(M.NewSizeIndex - 1, 0); }),
					Change([](UOceanWorldMenu& M) { M.NewSizeIndex = FMath::Min(M.NewSizeIndex + 1, NumWorldSizes - 1); }))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap * 0.5f, 0.f, 0.f)
			[
				SNew(SPixelSlider)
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
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f)[SNew(SPixelText).Text(TEXT("1,000 m")).Scale(SmallText).Color(Color::Ink())]
				+ SHorizontalBox::Slot().AutoWidth()[SNew(SPixelText).Text(TEXT("Infinite")).Scale(SmallText).Color(Color::Ink())]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
			[
				ChoiceRow(TEXT("Admin"), AdminLine,
					Change([](UOceanWorldMenu& M) { M.bNewAdmin = !M.bNewAdmin; }),
					Change([](UOceanWorldMenu& M) { M.bNewAdmin = !M.bNewAdmin; }))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[
				SNew(SPixelText).Text(TEXT("Admin lets you use commands: press / in the game (/help lists them).")).Scale(SmallText).Color(Color::FadedInk())
				.Justification(ETextJustify::Center).WrapWidth(1240.f)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap, 0.f, 0.f)
			[
				ChoiceRow(TEXT("Start in"), SeasonLine,
					Change([](UOceanWorldMenu& M) { M.NewSeason = (M.NewSeason + OceanCalendar::NumSeasons - 1) % OceanCalendar::NumSeasons; }),
					Change([](UOceanWorldMenu& M) { M.NewSeason = (M.NewSeason + 1) % OceanCalendar::NumSeasons; }))
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, Sz.Gap * 1.5f, 0.f, 0.f)
			[
				SNew(SPixelButton)
				.Scale(Sz.Plank)
				.Tint(NewGameTint)
				.Padding(FMargin(14.f, 3.f))
				.OnClicked_Lambda([Weak]()
				{
					if (UOceanWorldMenu* M = Weak.Get())
					{
						M->SetSail();
					}
					return FReply::Handled();
				})
				[
					SNew(SPixelText).Text(TEXT("Set Sail")).Scale(Sz.Plank).Color(Color::Bone()).ShadowColor(Color::DarkOutline()).Justification(ETextJustify::Center)
				]
			]);
		NewSizeTexts.Add(SizeLine);
		NewAdminTexts.Add(AdminLine);
		NewSeasonTexts.Add(SeasonLine);
	}
	const TSharedRef<SWidget> NewGame = Sheet(SNew(SPixelFit, NewGameSizes));

	// The rail along the bottom: everything you can do, in one row. The button of the page that is open is lit.
	struct FRailButton
	{
		const TCHAR* Label;
		FLinearColor Tint;
		TFunction<void()> OnClick;
		int32 Page; // the page it opens (a second click goes back to the voyage), or -1
	};
	auto Toggle = [](EOceanMenuPage Page)
	{
		return [Page](UOceanWorldMenu& M) { M.ShowPage(M.CurrentPage == Page ? EOceanMenuPage::Games : Page); };
	};
	const TArray<FRailButton> RailButtons = {
		{ TEXT("Continue"), WorldTint, Call([](UOceanWorldMenu& M) { M.Close(); }), -1 },
		{ TEXT("New Voyage"), NewGameTint, Call(Toggle(EOceanMenuPage::NewGame)), int32(EOceanMenuPage::NewGame) },
		{ TEXT("Pirate"), PlainTint, Call(Toggle(EOceanMenuPage::Character)), int32(EOceanMenuPage::Character) },
		{ TEXT("Other Games"), OtherTint, Call(Toggle(EOceanMenuPage::OtherGames)), int32(EOceanMenuPage::OtherGames) },
		{ TEXT("Settings"), PlainTint, Call(Toggle(EOceanMenuPage::Settings)), int32(EOceanMenuPage::Settings) },
		{ TEXT("Quit"), QuitTint, Call([](UOceanWorldMenu& M) { M.HandleQuit(); }), -1 },
	};
	// Built at a few sizes, biggest first: the biggest that fits the screen's width shows (SPixelFit by width).
	struct FRailSize
	{
		float Scale; // the planks and their words
		float Pad;   // art pixels either side of a label
		float Gap;   // between planks
	};
	TArray<TSharedRef<SWidget>> RailVersions;
	for (const FRailSize& Sz : { FRailSize{ 4.f, 6.f, 16.f }, FRailSize{ 4.f, 3.f, 10.f }, FRailSize{ 3.f, 3.f, 10.f }, FRailSize{ 2.4f, 2.f, 6.f } })
	{
		TSharedRef<SHorizontalBox> Row = SNew(SHorizontalBox);
		for (const FRailButton& B : RailButtons)
		{
			const int32 Page = B.Page;
			const FLinearColor Base = B.Tint;
			const TFunction<void()> OnClick = B.OnClick;
			// (each plank as wide as its words need: with six of them, equal shares were too narrow for "Other Games")
			Row->AddSlot().FillWidth(float(FCString::Strlen(B.Label)) + 4.f).Padding(Row->NumSlots() > 0 ? Sz.Gap : 0.f, 0.f, 0.f, 0.f)
			[
				SNew(SPixelButton)
				.Scale(Sz.Scale)
				.Padding(FMargin(Sz.Pad, 3.f))
				.Tint_Lambda([Weak, Page, Base]()
				{
					const UOceanWorldMenu* M = Weak.Get();
					return (M && Page >= 0 && int32(M->CurrentPage) == Page) ? OpenPageTint : Base;
				})
				.OnClicked_Lambda([OnClick]() { OnClick(); return FReply::Handled(); })
				[
					SNew(SPixelText).Text(B.Label).Scale(Sz.Scale).Color(Color::Bone()).ShadowColor(Color::DarkOutline()).Justification(ETextJustify::Center)
				]
			];
		}
		RailVersions.Add(Row);
	}
	const TSharedRef<SWidget> Rail = SNew(SPixelFrame)
		.Frame(EFrame::Log)
		.Scale(3.f)
		.Padding(FMargin(6.f, 4.f))
		[
			SNew(SPixelFit, RailVersions).ByWidth(true)
		];

	// The name of the game in the top left corner, and the page under it.
	const TSharedRef<SWidget> Title = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 18.f, 0.f)
		[
			SNew(SPixelIcon).Icon(EIcon::Skull).Scale(4.f)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SPixelTitle).Text(TEXT("Ocean World")).Scale(7.f)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 0.f, 0.f, 0.f)
			[
				SAssignNew(PageNameText, SPixelText).Text(TEXT("The voyage so far")).Scale(4.f).Color(Color::Bone()).ShadowColor(Color::DarkOutline())
			]
		];

	// The game shows through a dark veil: the title in the corner, the page in the middle, the rail at the bottom.
	return SNew(SOverlay)
		+ SOverlay::Slot()
		[
			SNew(SImage)
			.Image(FCoreStyle::Get().GetBrush("WhiteBrush"))
			// (none on the Character page: the pirate is to be seen)
			.ColorAndOpacity_Lambda([Weak]()
			{
				const UOceanWorldMenu* M = Weak.Get();
				return FSlateColor(FLinearColor(0.02f, 0.012f, 0.004f, M && M->CurrentPage == EOceanMenuPage::Character ? 0.f : 0.6f));
			})
		]
		+ SOverlay::Slot()
		.Padding(FMargin(44.f, 30.f, 44.f, 26.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
			[
				Title
			]
			+ SVerticalBox::Slot().FillHeight(1.f).Padding(0.f, 18.f, 0.f, 14.f)
			[
				SAssignNew(Switcher, SWidgetSwitcher)
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[Voyage]
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Center).VAlign(VAlign_Fill)[Other]
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[Settings]
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Fill)[OceanCharacterPage::Make(OceanWorld)]
				+ SWidgetSwitcher::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[NewGame]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 0.f, 0.f, 10.f)
			[
				SAssignNew(StatusText, SPixelText).Text(TEXT("Esc takes you back to the sea")).Scale(3.f).Color(Color::Sand()).ShadowColor(Color::DarkOutline())
				.Justification(ETextJustify::Center).WrapWidth(1500.f)
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				Rail
			]
		];
}

void UOceanWorldMenu::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	Switcher.Reset();
	SeedTexts.Reset();
	TimeTexts.Reset();
	PlayedTexts.Reset();
	WaypointsTexts.Reset();
	StatusText.Reset();
	PageNameText.Reset();
	OtherList.Reset();
	RenderButtonTexts.Reset();
	RenderValueTexts.Reset();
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
	const float Rd = OceanWorld.IsValid() ? OceanWorld->GetRenderDistance() : 10000.f;
	FNumberFormattingOptions Opts;
	Opts.UseGrouping = true;
	Opts.MaximumFractionalDigits = 0;
	const FString Value = FText::AsNumber(FMath::RoundToInt32(Rd), &Opts).ToString() + TEXT(" m");
	for (const TSharedPtr<SPixelText>& T : RenderButtonTexts)
	{
		T->SetText(FString::Printf(TEXT("Render Distance: %s"), *Value));
	}
	for (const TSharedPtr<SPixelText>& T : RenderValueTexts)
	{
		T->SetText(Value);
	}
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
	// (Each line is in every size of the board.)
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
	const int32 Seed = OceanWorld->World.Seed;
	SetAll(SeedTexts, FString::Printf(TEXT("World %d"), Seed));
	const UOceanSkyCycle* Sky = OceanWorld->GetSkyCycle();
	SetAll(TimeTexts, Sky ? FString::Printf(TEXT("%s, %s"), *Sky->GetClockText(), *Sky->GetPartOfDay()) : FString(TEXT("Daytime")));
	float Minutes = 0.f;
	if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
	{
		if (const FOceanWorldRecord* R = Save->Find(Seed))
		{
			Minutes = R->MinutesPlayed;
		}
	}
	const int32 M = FMath::RoundToInt(Minutes);
	SetAll(PlayedTexts, M >= 60 ? FString::Printf(TEXT("Sailed %d h %02d min"), M / 60, M % 60) : FString::Printf(TEXT("Sailed %d min"), M));
	const int32 N = OceanWorld->GetWaypoints().Num();
	SetAll(WaypointsTexts, N == 0 ? FString(TEXT("No spots saved yet")) : FString::Printf(TEXT("%d spot%s saved"), N, N == 1 ? TEXT("") : TEXT("s")));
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
	bPausedGame = bPauseGame;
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
	// The main menu has gone: its keys are beside the voyage now, its buttons on the rail.
	if (Page == EOceanMenuPage::Main)
	{
		Page = EOceanMenuPage::Games;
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
	if (Page == EOceanMenuPage::OtherGames)
	{
		FillOtherGames();
	}
	if (Page == EOceanMenuPage::Settings)
	{
		RefreshSettings();
	}
	if (Page == EOceanMenuPage::NewGame)
	{
		RefreshNewGame();
	}
	Switcher->SetActiveWidgetIndex(Page == EOceanMenuPage::OtherGames ? 1 : (Page == EOceanMenuPage::Settings ? 2 : (Page == EOceanMenuPage::Character ? 3
		: (Page == EOceanMenuPage::NewGame ? 4 : 0))));
	if (PageNameText.IsValid())
	{
		PageNameText->SetText(Page == EOceanMenuPage::NewGame ? TEXT("New voyage: make your world")
			: Page == EOceanMenuPage::OtherGames ? TEXT("Pick a world or another game")
			: (Page == EOceanMenuPage::Settings ? TEXT("Settings: how your game looks")
			: (Page == EOceanMenuPage::Character ? TEXT("Your pirate: make them your own") : TEXT("The voyage so far"))));
	}
	// The button that was clicked may just have been hidden: keep the keyboard on the menu so Esc still works.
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

void UOceanWorldMenu::RefreshNewGame()
{
	using namespace OceanMenu;
	NewSizeIndex = FMath::Clamp(NewSizeIndex, 0, NumWorldSizes - 1);
	const float Km = WorldSizes[NewSizeIndex];
	FNumberFormattingOptions Opts;
	Opts.UseGrouping = true;
	const FString Size = Km <= 0.f ? FString(TEXT("Infinite"))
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
}

void UOceanWorldMenu::SetSail()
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
	const float Km = OceanMenu::WorldSizes[FMath::Clamp(NewSizeIndex, 0, OceanMenu::NumWorldSizes - 1)];
	SetStatus(FString::Printf(TEXT("Creating world %d..."), Seed));
	if (APlayerController* PC = GetOwningPlayer())
	{
		PC->SetPause(false);
	}
	OceanWorld->StartNewWorld(Seed, Km, bNewAdmin, NewSeason);
}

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
