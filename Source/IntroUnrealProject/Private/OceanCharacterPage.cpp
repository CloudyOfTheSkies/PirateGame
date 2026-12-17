#include "OceanCharacterPage.h"

#include "OceanPixelUI.h"
#include "PirateLook.h"
#include "ProceduralOceanWorld.h"
#include "HAL/PlatformTime.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"

namespace
{
using namespace OceanPixelUI;

const FLinearColor ChosenTint(1.3f, 1.08f, 0.55f); // a plank that is chosen: lit gold, like the rail's open page
const FLinearColor PlainTint(1.f, 1.f, 1.f);
const FLinearColor DiceTint(0.8f, 1.f, 0.72f);

/** The board's tabs, and what the camera frames for each (AProceduralOceanWorld::FocusCharacterView). */
enum class ETab : int32
{
	Body,
	Head,
	Coat,
	Gear,
	Count
};
const TCHAR* TabNames[] = { TEXT("Body"), TEXT("Head"), TEXT("Coat"), TEXT("Gear") };
const int32 TabFocus[] = { 0, 1, 2, 0 };

/** What the page shows, and the lines of text to bring up to date after a change (every size of the board has its own). */
struct FPageState
{
	TWeakObjectPtr<AProceduralOceanWorld> World;
	TArray<TPair<TSharedPtr<SPixelText>, TFunction<FString(const FPirateLook&)>>> Lines;
	/** Which tab of the board is open. */
	ETab Tab = ETab::Body;

	/** What the lines show now (to notice changes made elsewhere: the tour, or a look loaded later). */
	mutable FPirateLook Shown;

	FPirateLook Get() const { return World.IsValid() ? World->GetPlayerLook() : FPirateLook(); }
	void Set(const FPirateLook& Look)
	{
		if (World.IsValid())
		{
			World->SetPlayerLook(Look, false);
		}
		Refresh();
	}
	void Open(ETab InTab)
	{
		Tab = InTab;
		if (World.IsValid())
		{
			World->FocusCharacterView(TabFocus[int32(InTab)]);
		}
	}
	void Refresh() const
	{
		const FPirateLook L = Get();
		Shown = L;
		for (const auto& Line : Lines)
		{
			if (Line.Key.IsValid())
			{
				Line.Key->SetText(Line.Value(L));
			}
		}
	}
};

/** The empty left of the screen, where the pirate stands: dragging across it walks the camera round him. */
class STurnArea : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(STurnArea) {}
		SLATE_ARGUMENT(TSharedPtr<FPageState>, State)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs)
	{
		State = InArgs._State;
	}

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(40.0, 40.0); }

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32 Layer, const FWidgetStyle&, bool) const override
	{
		return Layer;
	}

	virtual void Tick(const FGeometry& Geo, const double Now, const float DeltaTime) override
	{
		if (!State.IsValid())
		{
			return;
		}
		// Catch up with a look changed elsewhere (the tour, or the save read after the page was built).
		if (State->Get() != State->Shown)
		{
			State->Refresh();
		}
		// The camera eases on to what the open tab frames.
		if (State->World.IsValid() && State->World->IsCharacterViewOn())
		{
			State->World->FocusCharacterView(TabFocus[int32(State->Tab)]);
		}
	}

	virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent& E) override
	{
		if (E.GetEffectingButton() != EKeys::LeftMouseButton)
		{
			return FReply::Unhandled();
		}
		bDragging = true;
		return FReply::Handled().CaptureMouse(SharedThis(this));
	}

	virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& E) override
	{
		if (bDragging && HasMouseCapture())
		{
			if (State.IsValid() && State->World.IsValid())
			{
				State->World->TurnCharacterView(-float(E.GetCursorDelta().X) * 0.35f);
			}
			return FReply::Handled();
		}
		return FReply::Unhandled();
	}

	virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override
	{
		if (bDragging)
		{
			bDragging = false;
			return FReply::Handled().ReleaseMouseCapture();
		}
		return FReply::Unhandled();
	}

	virtual FCursorReply OnCursorQuery(const FGeometry&, const FPointerEvent&) const override
	{
		return FCursorReply::Cursor(bDragging ? EMouseCursor::GrabHandClosed : EMouseCursor::GrabHand);
	}

private:
	TSharedPtr<FPageState> State;
	bool bDragging = false;
};

/** Sizes of the board, biggest first (the biggest that fits the screen's height shows). */
struct FBoardSize
{
	float Frame;
	float Heading;
	float Body;    // the names of the rows, the tabs, and the words on the planks
	float Small;   // what each row is set to, and the hint
	float Plank;   // the planks, sliders and swatches
	float Gap;     // times the usual space between rows
	bool bSide;    // a row's name beside its planks (short screens), not over them
};
const FBoardSize BoardSizes[] = {
	{ 4.f, 5.f, 4.f, 3.f, 3.f, 1.f, false },
	{ 4.f, 5.f, 3.f, 3.f, 3.f, 0.6f, false },
	{ 3.f, 4.f, 3.f, 2.4f, 2.4f, 0.6f, false },
	{ 3.f, 4.f, 3.f, 2.4f, 2.4f, 0.4f, true },
	{ 3.f, 3.f, 2.4f, 2.4f, 2.4f, 0.2f, true },
};

FString MuscleName(float Muscle)
{
	return Muscle < 0.15f ? TEXT("Soft") : (Muscle < 0.45f ? TEXT("Fit") : (Muscle < 0.8f ? TEXT("Strong") : TEXT("Mighty")));
}

using FGetF = TFunction<float(const FPirateLook&)>;
using FPutF = TFunction<void(FPirateLook&, float)>;
using FGetI = TFunction<int32(const FPirateLook&)>;
using FPutI = TFunction<void(FPirateLook&, int32)>;
using FLineFn = TFunction<FString(const FPirateLook&)>;
using FShowFn = TFunction<bool(const FPirateLook&)>;

/** One of the planks a row offers: its word, and the value it sets. */
struct FOption
{
	FString Name;
	int32 Value;
};

TSharedRef<SWidget> MakeBoard(const TSharedRef<FPageState>& State, const FBoardSize& S)
{
	auto Change = [State](TFunction<void(FPirateLook&)> Fn)
	{
		FPirateLook L = State->Get();
		Fn(L);
		State->Set(L);
	};
	auto Label = [&S](const TCHAR* Text) -> TSharedRef<SWidget>
	{
		return SNew(SPixelText).Text(Text).Scale(S.Body).Color(Color::Gold()).ShadowColor(Color::DarkOutline());
	};
	auto Live = [&S, &State](FLineFn Fn) -> TSharedRef<SWidget>
	{
		TSharedPtr<SPixelText> T;
		TSharedRef<SWidget> W = SAssignNew(T, SPixelText).Text(Fn(State->Get())).Scale(S.Small).Color(Color::Bone()).ShadowColor(Color::DarkOutline());
		State->Lines.Add({ T, Fn });
		return W;
	};
	auto Plank = [&S](const FString& Text, TAttribute<FLinearColor> Tint, TFunction<void()> Click, float TextScale) -> TSharedRef<SWidget>
	{
		return SNew(SPixelButton)
			.Scale(S.Plank)
			.Tint(Tint)
			.Padding(FMargin(4.f, 2.f))
			.OnClicked_Lambda([Click]() { Click(); return FReply::Handled(); })
			[
				SNew(SPixelText).Text(Text).Scale(TextScale).Color(Color::Bone()).ShadowColor(Color::DarkOutline()).Justification(ETextJustify::Center)
			];
	};
	auto Slider = [&S, &Plank, Change, State](FGetF Get, FPutF Put) -> TSharedRef<SWidget>
	{
		auto Step = [Change, Get, Put](float D)
		{
			return [Change, Get, Put, D]() { Change([&](FPirateLook& L) { Put(L, FMath::Clamp(Get(L) + D, 0.f, 1.f)); }); };
		};
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Plank(TEXT("-"), PlainTint, Step(-0.1f), S.Body)]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(8.f, 0.f)
			[
				SNew(SPixelSlider)
				.Scale(S.Plank)
				.Value_Lambda([State, Get]() { return Get(State->Get()); })
				.OnChanged([Change, Put](float V) { Change([&](FPirateLook& L) { Put(L, V); }); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Plank(TEXT("+"), PlainTint, Step(0.1f), S.Body)];
	};
	auto Swatches = [&S, Change, State](int32 N, TFunction<FLinearColor(int32)> Colour, FGetI Get, FPutI Put) -> TSharedRef<SWidget>
	{
		TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);
		for (int32 i = 0; i < N; ++i)
		{
			Box->AddSlot().AutoWidth().Padding(i > 0 ? 6.f : 0.f, 0.f, 0.f, 0.f)
			[
				SNew(SPixelSwatch)
				.Scale(S.Plank)
				.Colour(Colour(i))
				.Selected_Lambda([State, Get, i]() { return Get(State->Get()) == i; })
				.OnClicked([Change, Put, i]() { Change([&](FPirateLook& L) { Put(L, i); }); })
			];
		}
		return Box;
	};
	// Planks side by side, one of them chosen: three to a line, more on the line under.
	auto Choice = [&S, &Plank, Change, State](const TArray<FOption>& Options, FGetI Get, FPutI Put) -> TSharedRef<SWidget>
	{
		constexpr int32 PerLine = 3;
		TSharedRef<SVerticalBox> Lines = SNew(SVerticalBox);
		for (int32 First = 0; First < Options.Num(); First += PerLine)
		{
			TSharedRef<SHorizontalBox> Line = SNew(SHorizontalBox);
			for (int32 k = 0; k < PerLine; ++k)
			{
				const int32 i = First + k;
				if (i >= Options.Num())
				{
					// (an empty place: the planks on a short last line are as wide as those above)
					Line->AddSlot().FillWidth(1.f).Padding(6.f, 0.f, 0.f, 0.f)[SNew(SBox)];
					continue;
				}
				const int32 V = Options[i].Value;
				Line->AddSlot().FillWidth(1.f).Padding(k > 0 ? 6.f : 0.f, 0.f, 0.f, 0.f)
				[
					Plank(Options[i].Name, TAttribute<FLinearColor>::CreateLambda([State, Get, V]() { return Get(State->Get()) == V ? ChosenTint : PlainTint; }),
						[Change, Put, V]() { Change([&](FPirateLook& L) { Put(L, V); }); }, S.Small)
				];
			}
			Lines->AddSlot().AutoHeight().Padding(0.f, First > 0 ? 6.f : 0.f, 0.f, 0.f)[Line];
		}
		return Lines;
	};
	auto Toggle = [&Choice](const TCHAR* Off, const TCHAR* On, TFunction<bool(const FPirateLook&)> Get, TFunction<void(FPirateLook&, bool)> Put)
	{
		return Choice({ { Off, 0 }, { On, 1 } }, [Get](const FPirateLook& L) { return Get(L) ? 1 : 0; }, [Put](FPirateLook& L, int32 V) { Put(L, V == 1); });
	};

	const float Gap = 12.f * S.Gap;
	TSharedRef<SVerticalBox> Rows = SNew(SVerticalBox);
	// A row of a tab: its name and what it is set to, and its planks, slider or swatches under them (or beside them on a
	// short screen). Show: whether it shows at all for the look as it is (a beard for a man, a waistcoat's colour when
	// one is worn); the rows under it move up when it does not.
	auto Row = [&](ETab Tab, const TCHAR* Name, FLineFn Value, const TSharedRef<SWidget>& Control, FShowFn Show = nullptr)
	{
		TSharedPtr<SWidget> Inner;
		if (S.bSide)
		{
			Inner = SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.36f).VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[Label(Name)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 2.f, 0.f, 0.f)[Live(Value)]
				]
				+ SHorizontalBox::Slot().FillWidth(0.64f).VAlign(VAlign_Center)[Control];
		}
		else
		{
			Inner = SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Bottom)[Label(Name)]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Bottom)[Live(Value)]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 5.f, 0.f, 0.f)[Control];
		}
		Rows->AddSlot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
		[
			SNew(SBox)
			.Visibility_Lambda([State, Tab, Show]()
			{
				return State->Tab == Tab && (!Show || Show(State->Get())) ? EVisibility::Visible : EVisibility::Collapsed;
			})
			[
				Inner.ToSharedRef()
			]
		];
	};

	// Body: who they are.
	Row(ETab::Body, TEXT("Body"), [](const FPirateLook& L) { return FString(L.bFemale ? TEXT("A woman") : TEXT("A man")); },
		// (the beard is left as it was: a woman has none, and a man gets his own back)
		Choice({ { TEXT("Man"), 0 }, { TEXT("Woman"), 1 } }, [](const FPirateLook& L) { return L.bFemale ? 1 : 0; }, [](FPirateLook& L, int32 V) { L.bFemale = V == 1; }));
	Row(ETab::Body, TEXT("Height"), [](const FPirateLook& L) { return FString::Printf(TEXT("%.2f m"), L.GetMetres()); },
		Slider([](const FPirateLook& L) { return L.Height; }, [](FPirateLook& L, float V) { L.Height = V; }));
	Row(ETab::Body, TEXT("Build"), [](const FPirateLook& L) { return L.WeightName(); },
		Slider([](const FPirateLook& L) { return L.Weight; }, [](FPirateLook& L, float V) { L.Weight = V; }));
	Row(ETab::Body, TEXT("Muscle"), [](const FPirateLook& L) { return MuscleName(L.Muscle); },
		Slider([](const FPirateLook& L) { return L.Muscle; }, [](FPirateLook& L, float V) { L.Muscle = V; }));
	Row(ETab::Body, TEXT("Skin"), [](const FPirateLook& L) { return FPirateLook::SkinName(L.Skin); },
		Swatches(FPirateLook::NumSkins(), &FPirateLook::SkinSwatch, [](const FPirateLook& L) { return L.Skin; }, [](FPirateLook& L, int32 I) { L.Skin = I; }));
	Row(ETab::Body, TEXT("Hair"), [](const FPirateLook& L) { return FPirateLook::HairName(L.Hair); },
		Swatches(FPirateLook::NumHairs(), &FPirateLook::HairSwatch, [](const FPirateLook& L) { return L.Hair; }, [](FPirateLook& L, int32 I) { L.Hair = I; }));
	Row(ETab::Body, TEXT("Beard"), [](const FPirateLook& L) { return L.BeardName(); },
		Slider([](const FPirateLook& L) { return L.Beard; }, [](FPirateLook& L, float V) { L.Beard = V; }),
		[](const FPirateLook& L) { return !L.bFemale; });

	// Head: hat, eyes, ears and neck.
	Row(ETab::Head, TEXT("Hat"), [](const FPirateLook& L) { return L.HeadwearName(); },
		Choice({ { TEXT("Tricorn"), 0 }, { TEXT("Bicorne"), 2 }, { TEXT("Headscarf"), 1 }, { TEXT("Knit cap"), 3 }, { TEXT("None"), 4 } },
			[](const FPirateLook& L) { return L.Headwear; }, [](FPirateLook& L, int32 V) { L.Headwear = V; }));
	// (the headscarf's, the cap's and the sash's)
	Row(ETab::Head, TEXT("Scarf, cap & sash"), [](const FPirateLook& L) { return FPirateLook::ScarfName(L.Scarf); },
		Swatches(FPirateLook::NumScarves(), &FPirateLook::ScarfSwatch, [](const FPirateLook& L) { return L.Scarf; }, [](FPirateLook& L, int32 I) { L.Scarf = I; }));
	Row(ETab::Head, TEXT("Eyes"), [](const FPirateLook& L) { return FString(L.HasEyePatch() ? TEXT("An eye patch") : TEXT("Both eyes")); },
		Toggle(TEXT("Both eyes"), TEXT("Eye patch"), [](const FPirateLook& L) { return L.HasEyePatch(); }, [](FPirateLook& L, bool B) { L.EyePatch = B ? 1 : 0; }));
	Row(ETab::Head, TEXT("Earrings"), [](const FPirateLook& L) { return FString(L.Earrings == 0 ? TEXT("None") : (L.Earrings == 1 ? TEXT("A gold hoop") : TEXT("A pair of hoops"))); },
		Choice({ { TEXT("None"), 0 }, { TEXT("One"), 1 }, { TEXT("A pair"), 2 } }, [](const FPirateLook& L) { return L.Earrings; }, [](FPirateLook& L, int32 V) { L.Earrings = V; }));
	Row(ETab::Head, TEXT("Neck"), [](const FPirateLook& L) { return FPirateLook::NeckwearName(L.Neckwear); },
		Choice({ { TEXT("Neckerchief"), 0 }, { TEXT("Cravat"), 1 }, { TEXT("Open"), 2 } }, [](const FPirateLook& L) { return L.Neckwear; }, [](FPirateLook& L, int32 V) { L.Neckwear = V; }));

	// Coat: its cut, its colour, what goes on it and under it.
	Row(ETab::Coat, TEXT("Coat"), [](const FPirateLook& L) { return L.CoatCutName(); },
		Choice({ { TEXT("Long"), 0 }, { TEXT("Short"), 1 } }, [](const FPirateLook& L) { return L.CoatCut; }, [](FPirateLook& L, int32 V) { L.CoatCut = V; }));
	Row(ETab::Coat, TEXT("Colour"), [](const FPirateLook& L) { return FPirateLook::CoatName(L.Coat); },
		Swatches(FPirateLook::NumCoats(), &FPirateLook::CoatSwatch, [](const FPirateLook& L) { return L.Coat; }, [](FPirateLook& L, int32 I) { L.Coat = I; }));
	Row(ETab::Coat, TEXT("Shoulders"), [](const FPirateLook& L) { return FString(L.bEpaulettes ? TEXT("Gold epaulettes") : TEXT("Plain")); },
		Toggle(TEXT("Plain"), TEXT("Epaulettes"), [](const FPirateLook& L) { return L.bEpaulettes; }, [](FPirateLook& L, bool B) { L.bEpaulettes = B; }));
	Row(ETab::Coat, TEXT("Waistcoat"), [](const FPirateLook& L) { return FString(L.bWaistcoat ? TEXT("Brocade") : TEXT("None")); },
		Toggle(TEXT("None"), TEXT("Waistcoat"), [](const FPirateLook& L) { return L.bWaistcoat; }, [](FPirateLook& L, bool B) { L.bWaistcoat = B; }));
	Row(ETab::Coat, TEXT("Its colour"), [](const FPirateLook& L) { return FPirateLook::WaistcoatName(L.Waistcoat); },
		Swatches(FPirateLook::NumWaistcoats(), &FPirateLook::WaistcoatSwatch, [](const FPirateLook& L) { return L.Waistcoat; }, [](FPirateLook& L, int32 I) { L.Waistcoat = I; }),
		[](const FPirateLook& L) { return L.bWaistcoat; });

	// Gear: the rest of the clothes, and a hook.
	Row(ETab::Gear, TEXT("Shirt"), [](const FPirateLook& L) { return FPirateLook::ShirtName(L.Shirt); },
		Swatches(FPirateLook::NumShirts(), &FPirateLook::ShirtSwatch, [](const FPirateLook& L) { return L.Shirt; }, [](FPirateLook& L, int32 I) { L.Shirt = I; }));
	Row(ETab::Gear, TEXT("Trousers"), [](const FPirateLook& L) { return FPirateLook::TrousersName(L.Trousers); },
		Swatches(FPirateLook::NumTrousers(), &FPirateLook::TrousersSwatch, [](const FPirateLook& L) { return L.Trousers; }, [](FPirateLook& L, int32 I) { L.Trousers = I; }));
	Row(ETab::Gear, TEXT("Sash"), [](const FPirateLook& L) { return FString(L.bSash ? TEXT("A sash") : TEXT("None")); },
		Toggle(TEXT("None"), TEXT("Sash"), [](const FPirateLook& L) { return L.bSash; }, [](FPirateLook& L, bool B) { L.bSash = B; }));
	Row(ETab::Gear, TEXT("Gloves"), [](const FPirateLook& L) { return FString(L.bGloves ? TEXT("Leather gloves") : TEXT("Bare hands")); },
		Toggle(TEXT("Bare"), TEXT("Leather"), [](const FPirateLook& L) { return L.bGloves; }, [](FPirateLook& L, bool B) { L.bGloves = B; }));
	Row(ETab::Gear, TEXT("Boots"), [](const FPirateLook& L) { return FString(L.Boots == 1 ? TEXT("Cuffed boots") : TEXT("Tall boots")); },
		Choice({ { TEXT("Tall"), 0 }, { TEXT("Cuffed"), 1 } }, [](const FPirateLook& L) { return L.Boots; }, [](FPirateLook& L, int32 V) { L.Boots = V; }));
	Row(ETab::Gear, TEXT("Left hand"), [](const FPirateLook& L) { return FString(L.bHook ? TEXT("An iron hook") : TEXT("A hand")); },
		Toggle(TEXT("Hand"), TEXT("Hook"), [](const FPirateLook& L) { return L.bHook; }, [](FPirateLook& L, bool B) { L.bHook = B; }));

	// The tabs: planks along the top of the board, the open one lit.
	TSharedRef<SHorizontalBox> Tabs = SNew(SHorizontalBox);
	for (int32 t = 0; t < int32(ETab::Count); ++t)
	{
		const ETab Tab = ETab(t);
		Tabs->AddSlot().FillWidth(1.f).Padding(t > 0 ? 6.f : 0.f, 0.f, 0.f, 0.f)
		[
			Plank(TabNames[t], TAttribute<FLinearColor>::CreateLambda([State, Tab]() { return State->Tab == Tab ? ChosenTint : PlainTint; }),
				[State, Tab]() { State->Open(Tab); }, S.Body)
		];
	}
	const TSharedRef<SWidget> Dice = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)
		[
			Plank(TEXT("Surprise me"), DiceTint, [Change]()
			{
				const int32 Seed = int32(FPlatformTime::Cycles());
				FRandomStream Rand(Seed);
				Change([&Rand](FPirateLook& L) { L = FPirateLook::Random(Rand); });
			}, S.Body)
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(6.f, 0.f, 0.f, 0.f)
		[
			Plank(TEXT("Start over"), PlainTint, [Change]() { Change([](FPirateLook& L) { L = FPirateLook(); }); }, S.Body)
		];

	return SNew(SPixelFrame)
		.Frame(EFrame::Log)
		.Scale(S.Frame)
		.Padding(FMargin(7.f, S.Gap < 0.5f ? 4.f : 6.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center)
				[
					SNew(SPixelText).Text(TEXT("YOUR PIRATE")).Scale(S.Heading).Color(Color::Gold()).ShadowColor(Color::DarkOutline())
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(SPixelIcon).Icon(EIcon::Skull).Scale(S.Small)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap * 1.2f + 4.f, 0.f, 0.f)
			[
				Tabs
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap * 0.8f + 2.f, 0.f, 0.f)
			[
				SNew(SPixelRope).Scale(S.Small)
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				Rows
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap * 1.6f + 4.f, 0.f, 0.f)
			[
				Dice
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SPixelText).Text(TEXT("Drag across the left of the screen to walk round your pirate.")).Scale(S.Small).Color(Color::Sand())
				.ShadowColor(Color::DarkOutline()).WrapWidth(760.f)
				.Visibility(S.bSide ? EVisibility::Collapsed : EVisibility::Visible)
			]
		];
}
}

TSharedRef<SWidget> OceanCharacterPage::Make(TWeakObjectPtr<AProceduralOceanWorld> World)
{
	TSharedRef<FPageState> State = MakeShared<FPageState>();
	State->World = World;
	TArray<TSharedRef<SWidget>> Versions;
	for (const FBoardSize& S : BoardSizes)
	{
		Versions.Add(MakeBoard(State, S));
	}
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f)
		[
			SNew(STurnArea).State(State)
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Fill)
		[
			SNew(SBox)
			.WidthOverride(820.f)
			.VAlign(VAlign_Center)
			[
				SNew(SPixelFit, Versions)
			]
		];
}
