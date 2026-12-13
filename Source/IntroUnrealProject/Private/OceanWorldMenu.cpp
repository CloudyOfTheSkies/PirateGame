#include "OceanWorldMenu.h"

#include "OceanCharacterPage.h"
#include "OceanPixelUI.h"
#include "OceanSkyCycle.h"
#include "OceanWeather.h"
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
#include "Widgets/Input/SEditableText.h"
#include "GameFramework/GameUserSettings.h"
#include "Engine/Engine.h"
#include "Misc/Crc.h"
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

	/**
	 * A box to type in, in the pixel style: what is typed shows in the pixel font (with a blinking caret while the box has
	 * the keyboard, and Hint in faded ink while it is empty and not being typed in); the typing itself goes to an unseen
	 * text field over it. OnChanged gets the words as typed (no longer than MaxLen).
	 */
	static TSharedRef<SWidget> PixelTextBox(TSharedPtr<SEditableText>& OutEdit, TSharedPtr<SPixelText>& OutShown, const FString& Initial, const FString& Hint,
		int32 MaxLen, float Scale, float Width, TFunction<void(const FString&)> OnChanged)
	{
		TSharedRef<TWeakPtr<SEditableText>> WeakEdit = MakeShared<TWeakPtr<SEditableText>>();
		auto IsEmpty = [WeakEdit]() { const TSharedPtr<SEditableText> E = WeakEdit->Pin(); return !E.IsValid() || E->GetText().IsEmpty(); };
		auto HasFocus = [WeakEdit]() { const TSharedPtr<SEditableText> E = WeakEdit->Pin(); return E.IsValid() && E->HasKeyboardFocus(); };
		TSharedPtr<SPixelText> Shown;
		TSharedPtr<SEditableText> Edit;
		TSharedRef<SWidget> Box = SNew(SPixelFrame)
			.Frame(EFrame::Panel)
			.Scale(FMath::Max(Scale * 0.6f, 2.f))
			.Padding(FMargin(5.f, 2.f))
			[
				SNew(SBox)
				.WidthOverride(Width)
				.HeightOverride(Scale * 12.f)
				[
					SNew(SOverlay)
					+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Center)
					[
						SNew(SPixelText).Text(Hint).Scale(Scale).Color(Color::FadedInk())
						.Visibility_Lambda([IsEmpty, HasFocus]() { return IsEmpty() && !HasFocus() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					]
					+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Center)
					[
						SNew(SHorizontalBox)
						.Visibility(EVisibility::HitTestInvisible)
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SAssignNew(Shown, SPixelText).Text(Initial).Scale(Scale).Color(Color::Ink())
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SPixelText).Text(TEXT("_")).Scale(Scale)
							.Color_Lambda([HasFocus]() { return HasFocus() && FMath::Frac(FPlatformTime::Seconds()) < 0.55 ? Color::RedInk() : FLinearColor::Transparent; })
						]
					]
					+ SOverlay::Slot()
					[
						SAssignNew(Edit, SEditableText)
						.Text(FText::FromString(Initial))
						.Font(FCoreStyle::GetDefaultFontStyle("Regular", FMath::RoundToInt32(Scale * 5.f)))
						.RenderOpacity(0.f)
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
				]
			];
		*WeakEdit = Edit;
		OutEdit = Edit;
		OutShown = Shown;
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
	SettingLines.Reset();
	NewNameEdits.Reset();
	NewNameTexts.Reset();
	NewSeedEdits.Reset();
	NewSeedTexts.Reset();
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

	// Settings: two tabs, Game Settings (the world, the graphics and the sound) and Player Settings (you, the mouse and
	// the camera), each a list of lines: a name, then the value with < > to step it, or a slider.
	SettingLines.Reset();
	auto Current = [Weak]() -> FOceanSettings
	{
		const UOceanWorldMenu* M = Weak.Get();
		return M && M->OceanWorld.IsValid() ? M->OceanWorld->GetGameSettings() : FOceanSettings();
	};
	// A change to the game's own settings (applied and kept at once).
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
	// A change to Unreal's own graphics settings.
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
		constexpr float NameScale = 4.f, ValueScale = 4.f, ButtonScale3 = 3.f;
		auto Line = [&](const FString& Label, const FString& Note, const TSharedRef<SWidget>& Control)
		{
			List->AddSlot().AutoHeight().Padding(0.f, 4.f, 0.f, Note.IsEmpty() ? 4.f : 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.44f).VAlign(VAlign_Center)
				[
					SNew(SPixelText).Text(Label).Scale(NameScale).Color(Color::Ink())
				]
				+ SHorizontalBox::Slot().FillWidth(0.56f).VAlign(VAlign_Center)
				[
					Control
				]
			];
			if (!Note.IsEmpty())
			{
				List->AddSlot().AutoHeight().Padding(0.f, 0.f, 0.f, 6.f)
				[
					SNew(SPixelText).Text(Note).Scale(SmallText).Color(Color::FadedInk()).WrapWidth(1180.f)
				];
			}
		};
		auto Choice = [&](const FString& Label, const FString& Note, TFunction<FString()> Get, TFunction<void(int32)> Step)
		{
			TSharedPtr<SPixelText> Value;
			Line(Label, Note, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlank(TEXT("<"), ButtonScale3, ButtonScale3, [Step]() { Step(-1); })]
				+ SHorizontalBox::Slot().FillWidth(1.f).HAlign(HAlign_Center).VAlign(VAlign_Center)
				[
					SAssignNew(Value, SPixelText).Text(Get()).Scale(ValueScale).Color(Color::Gold()).OutlineColor(Color::DarkOutline()).Justification(ETextJustify::Center)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[SmallPlank(TEXT(">"), ButtonScale3, ButtonScale3, [Step]() { Step(1); })]);
			SettingLines.Add(TPair<TSharedPtr<SPixelText>, TFunction<FString()>>(Value, Get));
		};
		auto Slider = [&](const FString& Label, const FString& Note, TFunction<FString()> Get, TFunction<float()> Get01, TFunction<void(float)> Set01)
		{
			TSharedPtr<SPixelText> Value;
			Line(Label, Note, SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.68f).VAlign(VAlign_Center)
				[
					SNew(SPixelSlider).Scale(3.f).Value_Lambda([Get01]() { return Get01(); }).OnChanged([Set01](float V) { Set01(V); })
				]
				+ SHorizontalBox::Slot().FillWidth(0.32f).HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(12.f, 0.f, 0.f, 0.f)
				[
					SAssignNew(Value, SPixelText).Text(Get()).Scale(ValueScale).Color(Color::Gold()).OutlineColor(Color::DarkOutline()).Justification(ETextJustify::Right)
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
			// --- Game settings ---
			const float MinRd = AProceduralOceanWorld::MinRenderDistanceM, MaxRd = AProceduralOceanWorld::MaxRenderDistanceM;
			Slider(TEXT("Render Distance"), TEXT("How far you can see. Less runs faster."),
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
			Choice(TEXT("Day Length"), TEXT("How long a whole day and night lasts, in real time."),
				[Current]()
				{
					const int32 Min = FMath::RoundToInt32(Current().DayLengthMinutes);
					return Min % 60 == 0 ? FString::Printf(TEXT("%d hour%s"), Min / 60, Min == 60 ? TEXT("") : TEXT("s")) : FString::Printf(TEXT("%d minutes"), Min);
				},
				ChangeGame([](FOceanSettings& S, int32 Dir) { S.DayLengthMinutes = StepAlong<float>({ 10.f, 20.f, 40.f, 60.f, 120.f, 180.f, 240.f, 360.f }, S.DayLengthMinutes, Dir); }));
			Choice(TEXT("Weather"), TEXT("Changing by itself, or always the same."),
				[Current]()
				{
					const int32 W = Current().WeatherMode;
					return W <= 0 ? FString(TEXT("Changes")) : FString(TEXT("Always ")) + UOceanWeather::KindName(EOceanWeather(FMath::Clamp(W - 1, 0, int32(EOceanWeather::Count) - 1)));
				},
				ChangeGame([](FOceanSettings& S, int32 Dir) { S.WeatherMode = (S.WeatherMode + Dir + int32(EOceanWeather::Count) + 1) % (int32(EOceanWeather::Count) + 1); }));
			Choice(TEXT("Autosave"), FString(),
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
			Choice(TEXT("Show FPS"), FString(),
				[Current, OnOff]() { return OnOff(Current().bShowFps); },
				ChangeGame([](FOceanSettings& S, int32) { S.bShowFps = !S.bShowFps; }));
			Slider(TEXT("Volume"), FString(),
				[Current, Percent]() { return Percent(Current().MasterVolume); },
				[Current]() { return Current().MasterVolume; },
				SetSlider([](FOceanSettings& S, float V) { S.MasterVolume = V; }));
		}
		else
		{
			// --- Player settings ---
			{
				const FString Name = OceanWorld.IsValid() ? OceanWorld->GetPlayerName() : FString(TEXT("Captain"));
				Line(TEXT("Pirate Name"), TEXT("Your name in every world (\"/set admin <name>\" goes by it)."),
					PixelTextBox(PlayerNameEdit, PlayerNameText, Name, TEXT("Captain"), 24, 4.f, 420.f, [Weak](const FString& Typed)
					{
						UOceanWorldMenu* M = Weak.Get();
						if (M && M->PlayerNameText.IsValid())
						{
							M->PlayerNameText->SetText(Typed);
						}
						if (M && M->OceanWorld.IsValid() && !Typed.TrimStartAndEnd().IsEmpty())
						{
							M->OceanWorld->SetPlayerName(Typed);
						}
					}));
			}
			Slider(TEXT("Mouse Sensitivity"), FString(),
				[Current, Percent]() { return Percent(Current().MouseSensitivity); },
				[Current]() { return (Current().MouseSensitivity - 0.2f) / 2.8f; },
				SetSlider([](FOceanSettings& S, float V) { S.MouseSensitivity = FMath::RoundToFloat(FMath::Lerp(0.2f, 3.f, V) * 20.f) / 20.f; }));
			Choice(TEXT("Invert Look"), TEXT("Mouse up looks down."),
				[Current, OnOff]() { return OnOff(Current().bInvertLook); },
				ChangeGame([](FOceanSettings& S, int32) { S.bInvertLook = !S.bInvertLook; }));
			Slider(TEXT("Field of View"), FString(),
				[Current]() { return FString::Printf(TEXT("%d\u00B0"), FMath::RoundToInt32(Current().FieldOfView)); },
				[Current]() { return (Current().FieldOfView - 60.f) / 50.f; },
				SetSlider([](FOceanSettings& S, float V) { S.FieldOfView = FMath::RoundToFloat(FMath::Lerp(60.f, 110.f, V)); }));
			Choice(TEXT("Camera Distance"), FString(),
				[Current]()
				{
					const float D = Current().CameraDistance;
					return FString(D < 0.6f ? TEXT("Close") : (D < 0.9f ? TEXT("Near") : (D < 1.2f ? TEXT("Normal") : (D < 1.6f ? TEXT("Far") : TEXT("Very far")))));
				},
				ChangeGame([](FOceanSettings& S, int32 Dir) { S.CameraDistance = StepAlong<float>({ 0.5f, 0.75f, 1.f, 1.35f, 1.8f }, S.CameraDistance, Dir); }));
			Choice(TEXT("Clock"), FString(),
				[Current]() { return FString(Current().bClock24 ? TEXT("24 hours (14:30)") : TEXT("12 hours (2:30 pm)")); },
				ChangeGame([](FOceanSettings& S, int32) { S.bClock24 = !S.bClock24; }));
			Choice(TEXT("Minimap"), TEXT("The small map in the corner (M opens the big one either way)."),
				[Current, OnOff]() { return OnOff(Current().bMinimap); },
				ChangeGame([](FOceanSettings& S, int32) { S.bMinimap = !S.bMinimap; }));
			Choice(TEXT("Hints"), TEXT("The welcome and the keys when a voyage starts."),
				[Current, OnOff]() { return OnOff(Current().bHints); },
				ChangeGame([](FOceanSettings& S, int32) { S.bHints = !S.bHints; }));
		}
		return SNew(SScrollBox)
			.ScrollBarStyle(&ScrollBarStyle())
			.ScrollBarThickness(FVector2D(14.f, 14.f))
			+ SScrollBox::Slot().Padding(0.f, 0.f, 20.f, 0.f)
			[
				List
			];
	};
	// The tabs: Game Settings and Player Settings (the open one lit).
	auto Tab = [Weak](const TCHAR* Label, bool bPlayer)
	{
		return SNew(SPixelButton)
			.Scale(4.f)
			.Padding(FMargin(10.f, 3.f))
			.Tint_Lambda([Weak, bPlayer]() { const UOceanWorldMenu* M = Weak.Get(); return M && M->bPlayerTab == bPlayer ? OpenPageTint : WorldTint; })
			.OnClicked_Lambda([Weak, bPlayer]()
			{
				if (UOceanWorldMenu* M = Weak.Get())
				{
					M->ShowSettingsTab(bPlayer);
				}
				return FReply::Handled();
			})
			[
				SNew(SPixelText).Text(Label).Scale(4.f).Color(Color::Bone()).ShadowColor(Color::DarkOutline()).Justification(ETextJustify::Center)
			];
	};
	const TSharedRef<SWidget> Settings = SNew(SBox)
		.WidthOverride(1400.f)
		.MaxDesiredHeight(860.f)
		[
			SNew(SPixelFrame)
			.Frame(EFrame::Panel)
			.Scale(BoardScale)
			.Padding(FMargin(8.f, 6.f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 0.f, 0.f, 10.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0.f, 0.f, 16.f, 0.f)[Tab(TEXT("Game Settings"), false)]
					+ SHorizontalBox::Slot().AutoWidth()[Tab(TEXT("Player Settings"), true)]
				]
				+ SVerticalBox::Slot().FillHeight(1.f)
				[
					SAssignNew(SettingsTabs, SWidgetSwitcher)
					.WidgetIndex(bPlayerTab ? 1 : 0)
					+ SWidgetSwitcher::Slot()[MakeSettingsList(false)]
					+ SWidgetSwitcher::Slot()[MakeSettingsList(true)]
				]
			]
		];

	// New Voyage: the new world's name and seed, alone or with a crew, its size, whether commands are allowed in it, and
	// the season it starts in.
	struct FNewSize
	{
		float Board;   // the frame, its little buttons and the words on them
		float Body;
		float Value;   // the choice itself
		float Plank;   // Set Sail
		float Gap;
	};
	TArray<TSharedRef<SWidget>> NewGameSizes;
	for (const FNewSize& Sz : { FNewSize{ BoardScale, BodyText, 5.f, ButtonScale, 12.f }, FNewSize{ BoardScale, 3.f, 4.f, 4.f, 7.f }, FNewSize{ 3.f, 2.4f, 3.f, 3.f, 4.f } })
	{
		TSharedPtr<SPixelText> SizeLine, AdminLine, SeasonLine, NameShown, SeedShown;
		TSharedPtr<SEditableText> NameEdit, SeedEdit;
		// A row with a box to type in (and a button after it, if any).
		auto TextRow = [&](const TCHAR* Name, const TSharedRef<SWidget>& Box, const TSharedRef<SWidget>& After)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.36f).VAlign(VAlign_Center)
				[
					SNew(SPixelText).Text(Name).Scale(Sz.Body).Color(Color::Ink())
				]
				+ SHorizontalBox::Slot().FillWidth(0.64f).VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)[Box]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10.f, 0.f, 0.f, 0.f)[After]
				];
		};
		const TSharedRef<SWidget> NameBox = PixelTextBox(NameEdit, NameShown, NewName, TEXT("Name your world"), 32, Sz.Body, 520.f, [Weak](const FString& Typed)
		{
			if (UOceanWorldMenu* M = Weak.Get())
			{
				M->NewName = Typed;
				M->RefreshNewGame();
			}
		});
		const TSharedRef<SWidget> SeedBox = PixelTextBox(SeedEdit, SeedShown, NewSeedText, TEXT("Random"), 24, Sz.Body, 420.f, [Weak](const FString& Typed)
		{
			if (UOceanWorldMenu* M = Weak.Get())
			{
				M->NewSeedText = Typed;
				M->RefreshNewGame();
			}
		});
		// Alone, or with a crew: the crew's button does nothing yet (there is no multiplayer).
		auto ModeButton = [&](const TCHAR* Label, bool bCrewButton)
		{
			return SNew(SPixelButton)
				.Scale(Sz.Board)
				.Padding(FMargin(8.f, 2.f))
				.Tint_Lambda([Weak, bCrewButton]() { const UOceanWorldMenu* M = Weak.Get(); return M && M->bNewCrew == bCrewButton ? OpenPageTint : FLinearColor(0.78f, 0.74f, 0.7f); })
				.OnClicked_Lambda([]() { return FReply::Handled(); })
				[
					SNew(SPixelText).Text(Label).Scale(Sz.Body).Color(Color::Bone()).ShadowColor(Color::DarkOutline()).Justification(ETextJustify::Center)
				];
		};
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
				TextRow(TEXT("World name"), NameBox, SNew(SSpacer))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap * 0.6f, 0.f, 0.f)
			[
				TextRow(TEXT("Seed"), SeedBox, SmallPlank(TEXT("Roll"), Sz.Board, Sz.Body, [Weak]()
				{
					if (UOceanWorldMenu* M = Weak.Get())
					{
						M->RollSeed();
					}
				}))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[
				SNew(SPixelText).Text(TEXT("The same seed makes the same world: type a number, or any words.")).Scale(SmallText).Color(Color::FadedInk())
				.Justification(ETextJustify::Center).WrapWidth(1240.f)
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Sz.Gap * 0.6f, 0.f, 0.f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.36f).VAlign(VAlign_Center)
				[
					SNew(SPixelText).Text(TEXT("Voyage")).Scale(Sz.Body).Color(Color::Ink())
				]
				+ SHorizontalBox::Slot().FillWidth(0.64f).VAlign(VAlign_Center)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[ModeButton(TEXT("Lone Landlubber"), false)]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(12.f, 0.f, 0.f, 0.f)[ModeButton(TEXT("Crew"), true)]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
			[
				SNew(SPixelText).Text(TEXT("Lone Landlubber: you sail alone. (Crew, sailing with friends, is not ready yet.)")).Scale(SmallText).Color(Color::FadedInk())
				.Justification(ETextJustify::Center).WrapWidth(1240.f)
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
		NewNameEdits.Add(NameEdit);
		NewNameTexts.Add(NameShown);
		NewSeedEdits.Add(SeedEdit);
		NewSeedTexts.Add(SeedShown);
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
	SettingLines.Reset();
	SettingsTabs.Reset();
	PlayerNameEdit.Reset();
	PlayerNameText.Reset();
	NewNameEdits.Reset();
	NewNameTexts.Reset();
	NewSeedEdits.Reset();
	NewSeedTexts.Reset();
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
		PageNameText->SetText(bPlayer ? TEXT("Player settings: you and your view") : TEXT("Game settings: the world and the picture"));
	}
	// (The pirate's name as it is now, in case a command changed it.)
	if (bPlayer && PlayerNameEdit.IsValid() && OceanWorld.IsValid() && !PlayerNameEdit->HasKeyboardFocus())
	{
		PlayerNameEdit->SetText(FText::FromString(OceanWorld->GetPlayerName()));
		if (PlayerNameText.IsValid())
		{
			PlayerNameText->SetText(OceanWorld->GetPlayerName());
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
	SetAll(SeedTexts, OceanWorld->GetWorldName().StartsWith(TEXT("Ocean world")) ? FString::Printf(TEXT("World %d"), Seed)
		: FString::Printf(TEXT("%s (seed %d)"), *OceanWorld->GetWorldName(), Seed));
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
	if (Page != EOceanMenuPage::NewGame)
	{
		SetStatus(TEXT("Esc takes you back to the sea"));
	}
	if (Page == EOceanMenuPage::OtherGames)
	{
		FillOtherGames();
	}
	if (Page == EOceanMenuPage::Settings)
	{
		ShowSettingsTab(bPlayerTab);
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
		: (Page == EOceanMenuPage::NewGame ? 4 : 0))));
	if (PageNameText.IsValid())
	{
		PageNameText->SetText(Page == EOceanMenuPage::NewGame ? TEXT("New voyage: make your world")
			: Page == EOceanMenuPage::OtherGames ? TEXT("Pick a world or another game")
			: (Page == EOceanMenuPage::Settings ? (bPlayerTab ? TEXT("Player settings: you and your view") : TEXT("Game settings: the world and the picture"))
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
			Entry(R.Name.IsEmpty() ? FString::Printf(TEXT("Ocean world %d"), R.Seed) : FString::Printf(TEXT("%s (seed %d)"), *R.Name, R.Seed), Detail, WorldTint, R.Seed, FString());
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
	// The name and the seed are in a box at each size the page is built at: all show what was typed.
	auto Sync = [](const TArray<TSharedPtr<SEditableText>>& Edits, const TArray<TSharedPtr<SPixelText>>& Texts, const FString& Value)
	{
		for (const TSharedPtr<SEditableText>& E : Edits)
		{
			if (E.IsValid() && !E->HasKeyboardFocus() && E->GetText().ToString() != Value)
			{
				E->SetText(FText::FromString(Value));
			}
		}
		for (const TSharedPtr<SPixelText>& T : Texts)
		{
			if (T.IsValid())
			{
				T->SetText(Value);
			}
		}
	};
	Sync(NewNameEdits, NewNameTexts, NewName);
	Sync(NewSeedEdits, NewSeedTexts, NewSeedText);
	// A seed sailed before: say that a new voyage starts that world over.
	FString Status = TEXT("Set Sail makes the world and puts you in it.");
	if (!NewSeedText.TrimStartAndEnd().IsEmpty())
	{
		if (const UOceanWorldSaveGame* Save = UOceanWorldSaveGame::Load())
		{
			if (const FOceanWorldRecord* R = Save->Find(NewWorldSeed()))
			{
				Status = FString::Printf(TEXT("You have sailed this seed before (%s): a new voyage starts it over. Other Games carries on with it."),
					R->Name.IsEmpty() ? *FString::Printf(TEXT("Ocean world %d"), R->Seed) : *R->Name);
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
	while (OceanWorld.IsValid() && Seed == OceanWorld->World.Seed)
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
	SetStatus(FString::Printf(TEXT("Creating %s..."), Name.IsEmpty() ? *FString::Printf(TEXT("world %d"), Seed) : *Name));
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
