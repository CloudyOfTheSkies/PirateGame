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

/** What the page shows, and the lines of text to bring up to date after a change (every size of the board has its own). */
struct FPageState
{
	TWeakObjectPtr<AProceduralOceanWorld> World;
	TArray<TPair<TSharedPtr<SPixelText>, TFunction<FString(const FPirateLook&)>>> Lines;
	/** Which half of the board shows: his body, or his clothes. */
	bool bClothes = false;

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
		// Catch up with a look changed elsewhere (the tour, or the save read after the page was built).
		if (State.IsValid() && State->Get() != State->Shown)
		{
			State->Refresh();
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
	float Body;   // the names of the rows, and the words on the planks
	float Small;  // what each row is set to
	float Plank;  // the planks, sliders and swatches
	float Gap;    // times the usual space between rows
	bool bCompact; // a row's name and setting on one line, and no hint at the bottom (short screens)
};
const FBoardSize BoardSizes[] = {
	{ 4.f, 5.f, 4.f, 3.f, 3.f, 1.f, false },
	{ 4.f, 5.f, 4.f, 3.f, 3.f, 0.5f, false },
	{ 3.f, 4.f, 3.f, 2.4f, 2.4f, 0.6f, false },
	{ 3.f, 4.f, 3.f, 2.4f, 2.4f, 0.3f, true },
	{ 3.f, 3.f, 2.4f, 2.4f, 2.4f, 0.15f, true },
};

FString MuscleName(float Muscle)
{
	return Muscle < 0.15f ? TEXT("Soft") : (Muscle < 0.45f ? TEXT("Fit") : (Muscle < 0.8f ? TEXT("Strong") : TEXT("Mighty")));
}

TSharedRef<SWidget> MakeBoard(const TSharedRef<FPageState>& State, const FBoardSize& S)
{
	using FGetF = TFunction<float(const FPirateLook&)>;
	using FPutF = TFunction<void(FPirateLook&, float)>;
	using FGetI = TFunction<int32(const FPirateLook&)>;
	using FPutI = TFunction<void(FPirateLook&, int32)>;
	using FLineFn = TFunction<FString(const FPirateLook&)>;

	auto Change = [State](TFunction<void(FPirateLook&)> Fn)
	{
		FPirateLook L = State->Get();
		Fn(L);
		State->Set(L);
	};
	auto Name = [&S](const TCHAR* Text) -> TSharedRef<SWidget>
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
	auto Row = [&S, &Name, &Live](const TCHAR* Label, FLineFn Value, const TSharedRef<SWidget>& Control) -> TSharedRef<SWidget>
	{
		if (S.bCompact)
		{
			return SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(0.40f).VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)[Name(Label)]
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Live(Value)]
				]
				+ SHorizontalBox::Slot().FillWidth(0.60f).VAlign(VAlign_Center)[Control];
		}
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(0.33f).VAlign(VAlign_Center).Padding(0.f, 0.f, 10.f, 0.f)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[Name(Label)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)[Live(Value)]
			]
			+ SHorizontalBox::Slot().FillWidth(0.67f).VAlign(VAlign_Center)[Control];
	};
	auto Plank = [&S](const FString& Text, TAttribute<FLinearColor> Tint, TFunction<void()> Click) -> TSharedRef<SWidget>
	{
		return SNew(SPixelButton)
			.Scale(S.Plank)
			.Tint(Tint)
			.Padding(FMargin(5.f, 2.f))
			.OnClicked_Lambda([Click]() { Click(); return FReply::Handled(); })
			[
				SNew(SPixelText).Text(Text).Scale(S.Body).Color(Color::Bone()).ShadowColor(Color::DarkOutline()).Justification(ETextJustify::Center)
			];
	};
	auto Slider = [&S, &Plank, Change, State](FGetF Get, FPutF Put) -> TSharedRef<SWidget>
	{
		auto Step = [Change, Get, Put](float D)
		{
			return [Change, Get, Put, D]() { Change([&](FPirateLook& L) { Put(L, FMath::Clamp(Get(L) + D, 0.f, 1.f)); }); };
		};
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Plank(TEXT("-"), PlainTint, Step(-0.1f))]
			+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Center).Padding(8.f, 0.f)
			[
				SNew(SPixelSlider)
				.Scale(S.Plank)
				.Value_Lambda([State, Get]() { return Get(State->Get()); })
				.OnChanged([Change, Put](float V) { Change([&](FPirateLook& L) { Put(L, V); }); })
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Plank(TEXT("+"), PlainTint, Step(0.1f))];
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
	auto Chosen = [State](bool bFemale)
	{
		return TAttribute<FLinearColor>::CreateLambda([State, bFemale]() { return State->Get().bFemale == bFemale ? ChosenTint : PlainTint; });
	};
	// Planks side by side, one of them chosen.
	auto Choice = [&Plank, Change, State](const TArray<FString>& Names, FGetI Get, FPutI Put) -> TSharedRef<SWidget>
	{
		TSharedRef<SHorizontalBox> Box = SNew(SHorizontalBox);
		for (int32 i = 0; i < Names.Num(); ++i)
		{
			Box->AddSlot().FillWidth(1.f).Padding(i > 0 ? 6.f : 0.f, 0.f, i + 1 < Names.Num() ? 6.f : 0.f, 0.f)
			[
				Plank(Names[i], TAttribute<FLinearColor>::CreateLambda([State, Get, i]() { return Get(State->Get()) == i ? ChosenTint : PlainTint; }),
					[Change, Put, i]() { Change([&](FPirateLook& L) { Put(L, i); }); })
			];
		}
		return Box;
	};
	// The board's two halves: rows of one show, the other's are collapsed (and the rows below move up).
	auto OnHalf = [State](bool bClothes)
	{
		return TAttribute<EVisibility>::CreateLambda([State, bClothes]() { return State->bClothes == bClothes ? EVisibility::Visible : EVisibility::Collapsed; });
	};
	auto Half = [State](bool bClothes)
	{
		return TAttribute<FLinearColor>::CreateLambda([State, bClothes]() { return State->bClothes == bClothes ? ChosenTint : PlainTint; });
	};

	const float Gap = 12.f * S.Gap;
	const TSharedRef<SWidget> Body = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)
		[
			// (the beard is left as it was: a woman has none, and a man gets his own back)
			Plank(TEXT("Man"), Chosen(false), [Change]() { Change([](FPirateLook& L) { L.bFemale = false; }); })
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(6.f, 0.f, 0.f, 0.f)
		[
			Plank(TEXT("Woman"), Chosen(true), [Change]() { Change([](FPirateLook& L) { L.bFemale = true; }); })
		];
	const TSharedRef<SWidget> Halves = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)
		[
			Plank(TEXT("Body"), Half(false), [State]() { State->bClothes = false; })
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(6.f, 0.f, 0.f, 0.f)
		[
			Plank(TEXT("Clothes"), Half(true), [State]() { State->bClothes = true; })
		];
	const TSharedRef<SWidget> Dice = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(0.f, 0.f, 6.f, 0.f)
		[
			Plank(TEXT("Surprise me"), DiceTint, [Change]()
			{
				const int32 Seed = int32(FPlatformTime::Cycles());
				FRandomStream Rand(Seed);
				Change([&Rand](FPirateLook& L) { L = FPirateLook::Random(Rand); });
			})
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(6.f, 0.f, 0.f, 0.f)
		[
			Plank(TEXT("Start over"), PlainTint, [Change]() { Change([](FPirateLook& L) { L = FPirateLook(); }); })
		];

	return SNew(SPixelFrame)
		.Frame(EFrame::Log)
		.Scale(S.Frame)
		.Padding(FMargin(7.f, S.Gap < 0.5f ? 4.f : 6.f))
		[
			SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SPixelText).Text(TEXT("YOUR PIRATE")).Scale(S.Heading).Color(Color::Gold()).ShadowColor(Color::DarkOutline())
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap * 1.2f, 0.f, 0.f)
			[
				Halves
			]
			// His body.
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap * 1.2f, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(false))
				[
					Row(TEXT("Body"), [](const FPirateLook& L) { return FString(L.bFemale ? TEXT("A woman") : TEXT("A man")); }, Body)
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(false))
				[
					Row(TEXT("Height"), [](const FPirateLook& L) { return FString::Printf(TEXT("%.2f m"), L.GetMetres()); },
						Slider([](const FPirateLook& L) { return L.Height; }, [](FPirateLook& L, float V) { L.Height = V; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(false))
				[
					Row(TEXT("Build"), [](const FPirateLook& L) { return L.WeightName(); },
						Slider([](const FPirateLook& L) { return L.Weight; }, [](FPirateLook& L, float V) { L.Weight = V; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(false))
				[
					Row(TEXT("Muscle"), [](const FPirateLook& L) { return MuscleName(L.Muscle); },
						Slider([](const FPirateLook& L) { return L.Muscle; }, [](FPirateLook& L, float V) { L.Muscle = V; }))
				]
			]
			// (not for a woman: the row goes, and the rows below move up)
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox)
				.Visibility_Lambda([State]() { return State->bClothes || State->Get().bFemale ? EVisibility::Collapsed : EVisibility::Visible; })
				[
					Row(TEXT("Beard"), [](const FPirateLook& L) { return L.BeardName(); },
						Slider([](const FPirateLook& L) { return L.Beard; }, [](FPirateLook& L, float V) { L.Beard = V; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(false))
				[
					Row(TEXT("Skin"), [](const FPirateLook& L) { return FPirateLook::SkinName(L.Skin); },
						Swatches(FPirateLook::NumSkins(), &FPirateLook::SkinSwatch, [](const FPirateLook& L) { return L.Skin; }, [](FPirateLook& L, int32 I) { L.Skin = I; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(false))
				[
					Row(TEXT("Hair"), [](const FPirateLook& L) { return FPirateLook::HairName(L.Hair); },
						Swatches(FPirateLook::NumHairs(), &FPirateLook::HairSwatch, [](const FPirateLook& L) { return L.Hair; }, [](FPirateLook& L, int32 I) { L.Hair = I; }))
				]
			]
			// His clothes.
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap * 1.2f, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(true))
				[
					Row(TEXT("Hat"), [](const FPirateLook& L) { return L.HeadwearName(); },
						Choice(TArray<FString>{ FString(TEXT("Tricorn")), FString(TEXT("Headscarf")) }, [](const FPirateLook& L) { return L.Headwear; }, [](FPirateLook& L, int32 I) { L.Headwear = I; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(true))
				[
					Row(TEXT("Coat"), [](const FPirateLook& L) { return L.CoatCutName(); },
						Choice(TArray<FString>{ FString(TEXT("Long")), FString(TEXT("Short")) }, [](const FPirateLook& L) { return L.CoatCut; }, [](FPirateLook& L, int32 I) { L.CoatCut = I; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(true))
				[
					Row(TEXT("Colour"), [](const FPirateLook& L) { return FPirateLook::CoatName(L.Coat); },
						Swatches(FPirateLook::NumCoats(), &FPirateLook::CoatSwatch, [](const FPirateLook& L) { return L.Coat; }, [](FPirateLook& L, int32 I) { L.Coat = I; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(true))
				[
					Row(TEXT("Shirt"), [](const FPirateLook& L) { return FPirateLook::ShirtName(L.Shirt); },
						Swatches(FPirateLook::NumShirts(), &FPirateLook::ShirtSwatch, [](const FPirateLook& L) { return L.Shirt; }, [](FPirateLook& L, int32 I) { L.Shirt = I; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(true))
				[
					Row(TEXT("Trousers"), [](const FPirateLook& L) { return FPirateLook::TrousersName(L.Trousers); },
						Swatches(FPirateLook::NumTrousers(), &FPirateLook::TrousersSwatch, [](const FPirateLook& L) { return L.Trousers; }, [](FPirateLook& L, int32 I) { L.Trousers = I; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(true))
				[
					Row(TEXT("Sash"), [](const FPirateLook& L) { return FString(L.bSash ? TEXT("A sash") : TEXT("None")); },
						Choice(TArray<FString>{ FString(TEXT("None")), FString(TEXT("Sash")) }, [](const FPirateLook& L) { return L.bSash ? 1 : 0; }, [](FPirateLook& L, int32 I) { L.bSash = I == 1; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SBox).Visibility(OnHalf(true))
				[
					// (the headscarf's and the sash's)
					Row(TEXT("Scarf"), [](const FPirateLook& L) { return FPirateLook::ScarfName(L.Scarf); },
						Swatches(FPirateLook::NumScarves(), &FPirateLook::ScarfSwatch, [](const FPirateLook& L) { return L.Scarf; }, [](FPirateLook& L, int32 I) { L.Scarf = I; }))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap * 1.4f, 0.f, 0.f)
			[
				Dice
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, Gap, 0.f, 0.f)
			[
				SNew(SPixelText).Text(TEXT("Drag across the left of the screen to look round your pirate.")).Scale(S.Small).Color(Color::Sand())
				.ShadowColor(Color::DarkOutline()).WrapWidth(700.f)
				.Visibility(S.bCompact ? EVisibility::Collapsed : EVisibility::Visible)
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
			.WidthOverride(800.f)
			.VAlign(VAlign_Center)
			[
				SNew(SPixelFit, Versions)
			]
		];
}
