#include "OceanWorldDebugOverlay.h"

#include "OceanPixelUI.h"
#include "ProceduralOceanWorld.h"
#include "OceanWorldSave.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "DynamicRHI.h"
#include "RHIGlobals.h"
#include "RenderTimer.h"
#include "Scalability.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "HAL/PlatformMemory.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "OceanSkyCycle.h"
#include "OceanWeather.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SGridPanel.h"

namespace OceanDebug
{
	using namespace OceanPixelUI;

	// The log fills the right part of the screen; text and art at this size (chunky pixels of the first design).
	constexpr float ScreenShare = 0.46f;
	constexpr float Px = 3.f;
	constexpr float HeadingScale = 4.f;
	constexpr float TextWrap = 800.f;
	/** The log is up (see UOceanWorldDebugOverlay::IsAnyShown). */
	static bool GAnyShown = false;

	/** 12,345.6 style numbers. */
	static FString Num(double Value, int32 Decimals = 0)
	{
		FNumberFormattingOptions Opts;
		Opts.UseGrouping = true;
		Opts.MinimumFractionalDigits = Decimals;
		Opts.MaximumFractionalDigits = Decimals;
		return FText::AsNumber(Value, &Opts).ToString();
	}

	static FString Distance(double Cm)
	{
		const double M = Cm * 0.01;
		return M >= 1000.0 ? Num(M / 1000.0, 1) + TEXT(" km") : Num(M, 0) + TEXT(" m");
	}

	static FString QualityName(int32 Level)
	{
		switch (Level)
		{
		case 0: return TEXT("Low");
		case 1: return TEXT("Medium");
		case 2: return TEXT("High");
		case 3: return TEXT("Epic");
		case 4: return TEXT("Cinematic");
		default: return TEXT("Custom");
		}
	}

	/** A gold heading with its icon. */
	static TSharedRef<SWidget> Heading(EIcon Icon, const FString& Text)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)
			[
				SNew(SPixelIcon).Icon(Icon).Scale(Px)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SPixelText).Text(Text).Scale(HeadingScale).Color(Color::Gold()).ShadowColor(Color::DarkOutline())
			];
	}

	/**
	 * The frame times of the last few seconds as pixel bars: green when a frame keeps up with 60 a second, yellow down
	 * to 30, red below that. The dotted lines mark 60 and 30 frames a second.
	 */
	class SFrameGraph : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SFrameGraph) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, TWeakObjectPtr<UOceanWorldDebugOverlay> InOwner) { Owner = InOwner; }

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(100.0, DesignRows * Unit(Px));
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
			int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			const UOceanWorldDebugOverlay* O = Owner.Get();
			if (!O)
			{
				return LayerId;
			}
			NoteGeometryScale(AllottedGeometry.Scale);
			// In fine pixels: one frame per screen pixel across, as many rows as the graph is high.
			const float U = FinePx();
			const int32 Rows = DesignRows * Res(Px);
			const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
			const int32 Cols = FMath::Max(FMath::FloorToInt(float(AllottedGeometry.GetLocalSize().X) / U), 1);
			const TArray<float>& Ms = O->GetFrameMs();
			const int32 N = Ms.Num();
			if (N == 0)
			{
				return LayerId;
			}
			auto Box = [&](int32 X, int32 Y, int32 W, int32 H, const FLinearColor& C, int32 Layer)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, Layer, AllottedGeometry.ToPaintGeometry(FVector2f(W * U, H * U), FSlateLayoutTransform(FVector2f(X * U, Y * U))),
					White, ESlateDrawEffect::None, C);
			};
			// A dark groove to draw in.
			Box(0, 0, Cols, Rows, FLinearColor(0.f, 0.f, 0.f, 0.35f), LayerId);
			constexpr float MaxMs = 50.f;
			auto RowsFor = [Rows](float V) { return FMath::Clamp(FMath::RoundToInt(V / MaxMs * Rows), 0, Rows); };
			// The newest frames on the right, one art pixel each.
			const int32 Shown = FMath::Min(Cols, N);
			for (int32 i = 0; i < Shown; ++i)
			{
				const float V = Ms[(O->GetFrameHead() - 1 - i + N * 2) % N];
				if (V <= 0.f)
				{
					continue;
				}
				const FLinearColor C = V <= 17.5f ? Color::Srgb(96, 210, 92) : (V <= 34.f ? Color::Srgb(250, 200, 64) : Color::Srgb(222, 64, 40));
				const int32 H = FMath::Max(RowsFor(V), 1);
				Box(Cols - 1 - i, Rows - H, 1, H, C, LayerId + 1);
				// A brighter cap on each bar.
				Box(Cols - 1 - i, Rows - H, 1, 1, C + FLinearColor(0.35f, 0.35f, 0.3f, 0.f), LayerId + 1);
			}
			// Dotted lines at 60 and 30 frames a second.
			for (const float Line : { 1000.f / 60.f, 1000.f / 30.f })
			{
				const int32 Y = Rows - RowsFor(Line);
				for (int32 X = 0; X < Cols; X += 4)
				{
					Box(X, Y, 2, 1, FLinearColor(1.f, 0.9f, 0.7f, 0.55f), LayerId + 2);
				}
			}
			return LayerId + 2;
		}

	private:
		static constexpr int32 DesignRows = 24; // graph height in the chunky pixels of the design
		TWeakObjectPtr<UOceanWorldDebugOverlay> Owner;
	};

	/**
	 * A compass card, north up: the gold arrow points the way the wind blows (the longer, the stronger; it lives with
	 * the gusts), the red notch on the rim the way you face. Drawn in fine pixels, row by row in runs of one colour.
	 */
	class SWindRose : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SWindRose) {}
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs, TWeakObjectPtr<AProceduralOceanWorld> InWorld) { World = InWorld; }

		virtual FVector2D ComputeDesiredSize(float) const override
		{
			return FVector2D(Design * Unit(Px));
		}

		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
			int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override
		{
			NoteGeometryScale(AllottedGeometry.Scale);
			const float U = FinePx();
			const int32 N = Design * Res(Px);
			float ToYaw = 0.f, Speed = 0.f, Facing = 0.f;
			bool bWind = false, bFacing = false;
			if (const AProceduralOceanWorld* W = World.Get())
			{
				if (const UOceanWeather* Wx = W->GetWeather())
				{
					bWind = !Wx->IsUnderwater();
					ToYaw = Wx->GetWindToYaw();
					Speed = Wx->GetWindSpeed();
				}
				FVector L;
				FRotator V;
				bFacing = W->GetPlayerPosition(L, V);
				Facing = float(V.Yaw);
			}
			const uint64 Key = uint64(N) | (uint64(bWind) << 10) | (uint64(bFacing) << 11) | (uint64(FMath::RoundToInt32(FRotator::ClampAxis(ToYaw) * 2.f)) << 12) |
				(uint64(FMath::RoundToInt32(FMath::Min(Speed, 60.f) * 4.f)) << 22) | (uint64(FMath::RoundToInt32(FRotator::ClampAxis(Facing) * 2.f)) << 32);
			if (Key != CachedKey)
			{
				CachedKey = Key;
				Build(N, bWind, ToYaw, Speed, bFacing, Facing);
			}
			const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
			for (const FRun& R : Runs)
			{
				FSlateDrawElement::MakeBox(OutDrawElements, LayerId, AllottedGeometry.ToPaintGeometry(FVector2f(R.W * U, U), FSlateLayoutTransform(FVector2f(R.X * U, R.Y * U))),
					White, ESlateDrawEffect::None, R.C);
			}
			return LayerId;
		}

	private:
		static constexpr int32 Design = 40; // across, in chunky pixels of the design
		struct FRun
		{
			int32 X = 0, Y = 0, W = 0;
			FLinearColor C;
		};

		void Build(int32 N, bool bWind, float ToYaw, float Speed, bool bFacing, float Facing) const
		{
			Runs.Reset();
			const float C = N * 0.5f;
			const float R = C - 0.5f;
			const float O = FMath::Max(1.f, FMath::RoundToFloat(N / 60.f));      // outline
			const float Ring = FMath::Max(3.f, FMath::RoundToFloat(N * 0.075f)); // the brass rim
			const float Inner = R - O - Ring - O;
			// Screen directions for a yaw: north up, east right.
			auto ScreenDir = [](float YawDeg) { const float A = FMath::DegreesToRadians(YawDeg); return FVector2f(FMath::Sin(A), -FMath::Cos(A)); };
			const FVector2f WindD = ScreenDir(ToYaw);
			const FVector2f FaceD = ScreenDir(Facing);
			const float Len = Inner * (0.38f + 0.55f * FMath::Clamp(Speed / 18.f, 0.f, 1.f));
			const float Head = FMath::Max(Inner * 0.3f, 4.f);
			const float HalfW = FMath::Max(N * 0.032f, 1.2f);
			const float Tail = -Len * 0.8f;
			const FLinearColor Dark = Color::DarkOutline(), Fill(0.01f, 0.03f, 0.06f, 0.6f), Rim = Color::Bone(), RimShade = Color::Sand(),
				GoldC = Color::Gold(), GoldHi = Color::Srgb(255, 236, 150), Red = Color::Srgb(222, 64, 40), Tick = Color::Srgb(214, 190, 140, 200);
			// The arrow as a rough distance field: shaft, head and a round tail.
			auto ArrowSd = [&](const FVector2f& P)
			{
				const float Along = FVector2f::DotProduct(P, WindD);
				const float Across = FMath::Abs(P.X * WindD.Y - P.Y * WindD.X);
				const float Shaft = FMath::Max3(Along - (Len - Head), Tail - Along, Across - HalfW);
				const float K = 0.6f; // the head's half width per unit of its length
				const float HeadSd = FMath::Max3(Along - Len, (Across - (Len - Along) * K) / FMath::Sqrt(1.f + K * K), (Len - Head) - Along);
				const float TailDot = (P - WindD * Tail).Size() - HalfW * 1.9f;
				return FMath::Min3(Shaft, HeadSd, TailDot);
			};
			for (int32 Y = 0; Y < N; ++Y)
			{
				int32 RunStart = 0;
				FLinearColor RunC(0.f, 0.f, 0.f, 0.f);
				for (int32 X = 0; X <= N; ++X)
				{
					FLinearColor Pix(0.f, 0.f, 0.f, 0.f);
					if (X < N)
					{
						const FVector2f P(X + 0.5f - C, Y + 0.5f - C);
						const float Rad = P.Size();
						if (Rad < R)
						{
							if (Rad >= R - O || (Rad < R - O - Ring && Rad >= Inner))
							{
								Pix = Dark;
							}
							else if (Rad >= R - O - Ring)
							{
								// The rim, lit from the top left.
								const float Lit = FVector2f::DotProduct(P / FMath::Max(Rad, 0.01f), FVector2f(-0.6f, -0.8f));
								Pix = Lit > -0.2f ? Rim : RimShade;
							}
							else
							{
								Pix = Fill;
								// Ticks every 45 degrees, the north one gold.
								for (int32 k = 0; k < 8; ++k)
								{
									const FVector2f D = ScreenDir(k * 45.f);
									const float Along = FVector2f::DotProduct(P, D);
									const float Across = FMath::Abs(P.X * D.Y - P.Y * D.X);
									const float TickLen = (k % 2 == 0 ? 0.22f : 0.12f) * Inner;
									if (Along > Inner - TickLen && Across < FMath::Max(O * 0.75f, 0.6f))
									{
										Pix = k == 0 ? GoldC : Tick;
									}
								}
							}
							if (bWind)
							{
								const float Sd = ArrowSd(P);
								if (Sd < 0.f)
								{
									Pix = (P.X * WindD.Y - P.Y * WindD.X) < 0.f ? GoldHi : GoldC;
								}
								else if (Sd < O)
								{
									Pix = Dark;
								}
							}
							if (bFacing)
							{
								// A notch on the rim pointing in at the middle.
								const float Along = FVector2f::DotProduct(P, FaceD);
								const float Across = FMath::Abs(P.X * FaceD.Y - P.Y * FaceD.X);
								const float Top = R - O * 0.5f, Bottom = Inner - Ring * 0.6f;
								const float HalfAt = (Along - Bottom) / (Top - Bottom) * Ring * 0.9f;
								if (Along > Bottom && Along < Top && Across < HalfAt)
								{
									Pix = Across > HalfAt - O ? Dark : Red;
								}
							}
						}
					}
					if (X == N || !Pix.Equals(RunC, 1e-4f))
					{
						if (X > RunStart && RunC.A > 0.f)
						{
							Runs.Add({ RunStart, Y, X - RunStart, RunC });
						}
						RunStart = X;
						RunC = Pix;
					}
				}
			}
		}

		TWeakObjectPtr<AProceduralOceanWorld> World;
		mutable TArray<FRun> Runs;
		mutable uint64 CachedKey = ~0ull;
	};

	/** The look of the weather above the waves, for someone under them. */
	static const TCHAR* SkyWords(EOceanWeather Kind)
	{
		switch (Kind)
		{
		case EOceanWeather::Clear: return TEXT("clear skies");
		case EOceanWeather::Fair: return TEXT("sunny spells");
		case EOceanWeather::Cloudy: return TEXT("cloudy");
		case EOceanWeather::Overcast: return TEXT("overcast");
		case EOceanWeather::Rain: return TEXT("rain");
		case EOceanWeather::Storm: return TEXT("a storm");
		case EOceanWeather::Fog: return TEXT("fog");
		case EOceanWeather::Thunderstorm: return TEXT("a thunderstorm");
		default: return TEXT("?");
		}
	}

	static const TCHAR* BiomeWords(EProcBiome B)
	{
		switch (B)
		{
		case EProcBiome::Ocean: return TEXT("the open sea");
		case EProcBiome::Beach: return TEXT("a sandy shore where land meets sea");
		case EProcBiome::Forest: return TEXT("thick, shady woods");
		case EProcBiome::Grassland: return TEXT("open grassy meadows");
		case EProcBiome::Desert: return TEXT("dry dunes and quicksand");
		case EProcBiome::Mountain: return TEXT("high, rocky peaks");
		case EProcBiome::DesertIsland: return TEXT("a small sandy isle");
		case EProcBiome::Hills: return TEXT("rolling green hills");
		default: return TEXT("?");
		}
	}

	static const TCHAR* ClimateWords(EProcBiome B)
	{
		switch (B)
		{
		case EProcBiome::Ocean: return TEXT("warm and breezy; storms build out here");
		case EProcBiome::Beach: return TEXT("warm, salty and windy");
		case EProcBiome::Forest: return TEXT("mild and damp; the trees break the wind");
		case EProcBiome::Grassland: return TEXT("mild; showers come and go");
		case EProcBiome::Desert: return TEXT("hot days, cold nights, rain dries up");
		case EProcBiome::Mountain: return TEXT("cold and windy; snow up high");
		case EProcBiome::DesertIsland: return TEXT("hot and dry, cooled by the sea");
		case EProcBiome::Hills: return TEXT("mild and breezy");
		default: return TEXT("?");
		}
	}
}

FString UOceanWorldDebugOverlay::CompassName(double YawDegrees)
{
	static const TCHAR* Names[] = { TEXT("N"), TEXT("NE"), TEXT("E"), TEXT("SE"), TEXT("S"), TEXT("SW"), TEXT("W"), TEXT("NW") };
	const double Yaw = FRotator::ClampAxis(YawDegrees);
	return Names[int32(FMath::RoundToInt(Yaw / 45.0)) % 8];
}

TSharedRef<SWidget> UOceanWorldDebugOverlay::RebuildWidget()
{
	using namespace OceanDebug;
	using namespace OceanPixelUI;
	FrameMs.Init(0.f, GraphFrames);
	const float Wrap = TextWrap;
	auto Body = [Wrap](TSharedPtr<SPixelText>& Out, const FLinearColor& C)
	{
		return SAssignNew(Out, SPixelText).Scale(Px).Color(C).ShadowColor(Color::DarkOutline()).Mono(true).WrapWidth(Wrap);
	};
	const FLinearColor BodyCol = Color::Bone(), DimCol = Color::Sand();

	// The weather and the land on a second board in the top left corner, with a wind rose.
	TSharedRef<SWidget> Rose = SNew(SGridPanel)
		+ SGridPanel::Slot(1, 0).HAlign(HAlign_Center).Padding(0.f, 0.f, 0.f, 2.f)[SNew(SPixelText).Text(TEXT("N")).Scale(2.f).Color(Color::Gold()).ShadowColor(Color::DarkOutline())]
		+ SGridPanel::Slot(0, 1).VAlign(VAlign_Center).Padding(0.f, 0.f, 4.f, 0.f)[SNew(SPixelText).Text(TEXT("W")).Scale(2.f).Color(DimCol).ShadowColor(Color::DarkOutline())]
		+ SGridPanel::Slot(1, 1)[SNew(SWindRose, TWeakObjectPtr<AProceduralOceanWorld>(OceanWorld))]
		+ SGridPanel::Slot(2, 1).VAlign(VAlign_Center).Padding(4.f, 0.f, 0.f, 0.f)[SNew(SPixelText).Text(TEXT("E")).Scale(2.f).Color(DimCol).ShadowColor(Color::DarkOutline())]
		+ SGridPanel::Slot(1, 2).HAlign(HAlign_Center).Padding(0.f, 2.f, 0.f, 0.f)[SNew(SPixelText).Text(TEXT("S")).Scale(2.f).Color(DimCol).ShadowColor(Color::DarkOutline())];
	TSharedRef<SWidget> SkyBoard = SNew(SBox)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Top)
		.Padding(16.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f - ScreenShare)
			[
				SNew(SPixelFrame)
				.Frame(EFrame::Log)
				.Scale(Px)
				.Padding(FMargin(5.f, 4.f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 8.f, 0.f)[SAssignNew(WeatherIcon, SPixelIcon).Icon(EIcon::Sun).Scale(Px)]
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(SPixelText).Text(TEXT("WEATHER")).Scale(HeadingScale).Color(Color::Gold()).ShadowColor(Color::DarkOutline())
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Top).Padding(0.f, 0.f, 16.f, 0.f)[Rose]
						+ SHorizontalBox::Slot().FillWidth(1.f).VAlign(VAlign_Top)
						[
							SAssignNew(WeatherText, SPixelText).Scale(Px).Color(BodyCol).ShadowColor(Color::DarkOutline()).WrapWidth(700.f)
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f)[Heading(EIcon::Palm, TEXT("BIOME"))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)
					[
						SAssignNew(BiomeText, SPixelText).Scale(Px).Color(BodyCol).ShadowColor(Color::DarkOutline()).WrapWidth(920.f)
					]
				]
			]
			+ SHorizontalBox::Slot().FillWidth(ScreenShare)[SNew(SSpacer)]
		];

	// A see-through log board in the top right corner. Nothing in it takes the mouse or the keyboard.
	TSharedRef<SWidget> Log = SNew(SBox)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Top)
		.Padding(16.f)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.f - ScreenShare)[SNew(SSpacer)]
			+ SHorizontalBox::Slot().FillWidth(ScreenShare)
			[
				SNew(SPixelFrame)
				.Frame(EFrame::Log)
				.Scale(Px)
				.Padding(FMargin(5.f, 4.f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()[Heading(EIcon::Skull, TEXT("CAPTAIN'S LOG   (F12 hides)"))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)[Body(FpsText, BodyCol)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 2.f)[SNew(SFrameGraph, TWeakObjectPtr<UOceanWorldDebugOverlay>(this))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f)[Heading(EIcon::Anchor, TEXT("WHERE YOU ARE"))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)[Body(PositionText, BodyCol)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f)[Heading(EIcon::XMark, TEXT("WAYPOINTS  (F9 save, F7 go)"))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)[Body(WaypointText, BodyCol)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f)[Heading(EIcon::Coin, TEXT("WORLD"))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)[Body(WorldText, DimCol)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 10.f, 0.f, 0.f)[Heading(EIcon::Coin, TEXT("COMPUTER"))]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 4.f, 0.f, 0.f)[Body(SpecsText, DimCol)]
				]
			]
		];
	return SNew(SOverlay)
		+ SOverlay::Slot()[Log]
		+ SOverlay::Slot()[SkyBoard];
}

void UOceanWorldDebugOverlay::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	OceanDebug::GAnyShown = false;
	FpsText.Reset();
	PositionText.Reset();
	WaypointText.Reset();
	WorldText.Reset();
	SpecsText.Reset();
	WeatherText.Reset();
	BiomeText.Reset();
	WeatherIcon.Reset();
}

bool UOceanWorldDebugOverlay::IsAnyShown()
{
	return OceanDebug::GAnyShown;
}

void UOceanWorldDebugOverlay::SetShown(bool bShow)
{
	if (bShow == bShown)
	{
		return;
	}
	bShown = bShow;
	OceanDebug::GAnyShown = bShow;
	if (bShow)
	{
		if (!IsInViewport())
		{
			AddToViewport(50); // under the menu
		}
		SetVisibility(ESlateVisibility::HitTestInvisible);
		LastRefresh = 0.0;
		Refresh();
	}
	else
	{
		SetVisibility(ESlateVisibility::Collapsed);
	}
}

void UOceanWorldDebugOverlay::Flash(const FString& Message)
{
	FlashMessage = Message;
	FlashUntil = FPlatformTime::Seconds() + 4.0;
	LastRefresh = 0.0;
}

void UOceanWorldDebugOverlay::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	if (!bShown)
	{
		return;
	}
	if (FrameMs.Num() != GraphFrames)
	{
		FrameMs.Init(0.f, GraphFrames);
	}
	// The real frame time (FApp's delta is not slowed by pausing or time dilation).
	FrameMs[FrameHead] = float(FApp::GetDeltaTime() * 1000.0);
	FrameHead = (FrameHead + 1) % GraphFrames;

	const double Now = FPlatformTime::Seconds();
	if (Now - LastRefresh >= 0.2)
	{
		LastRefresh = Now;
		Refresh();
	}
}

void UOceanWorldDebugOverlay::Refresh()
{
	using namespace OceanDebug;
	if (!FpsText.IsValid())
	{
		return;
	}

	// --- Frames ---
	{
		// Average over about the last second, and the slowest frames (the "1% low").
		double Sum = 0.0, Worst = 0.0;
		int32 Count = 0;
		TArray<float> Recent;
		for (int32 i = 1; i <= GraphFrames; ++i)
		{
			const float Ms = FrameMs[(FrameHead - i + GraphFrames) % GraphFrames];
			if (Ms <= 0.f)
			{
				break;
			}
			if (Sum < 1000.0)
			{
				Sum += Ms;
				++Count;
			}
			Recent.Add(Ms);
		}
		const double AvgMs = Count > 0 ? Sum / Count : 0.0;
		Recent.Sort([](float A, float B) { return A > B; });
		Worst = Recent.Num() > 0 ? Recent[FMath::Min(Recent.Num() - 1, FMath::Max(0, Recent.Num() / 100))] : 0.0;
		const double GameMs = FPlatformTime::ToMilliseconds(GGameThreadTime);
		const double DrawMs = FPlatformTime::ToMilliseconds(GRenderThreadTime);
		const double GpuMs = FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0));
		FString Bottleneck = TEXT("?");
		const double Top = FMath::Max3(GameMs, DrawMs, GpuMs);
		if (Top > 0.0)
		{
			Bottleneck = Top == GpuMs ? TEXT("graphics card") : (Top == GameMs ? TEXT("game code") : TEXT("drawing (CPU)"));
		}
		FpsText->SetText(FString::Printf(TEXT("FPS %-4s %5.1f ms   slowest %s fps\nGame %4.1f  Draw %4.1f  GPU %4.1f ms\nSlowest part: %s"),
			*Num(AvgMs > 0.0 ? 1000.0 / AvgMs : 0.0), AvgMs, *Num(Worst > 0.0 ? 1000.0 / Worst : 0.0), GameMs, DrawMs, GpuMs, *Bottleneck));
	}

	AProceduralOceanWorld* World = OceanWorld.Get();
	const FProcWorldGenerator* Gen = World ? World->GetGenerator() : nullptr;

	// --- Where you are ---
	FVector Loc = FVector::ZeroVector;
	FRotator View = FRotator::ZeroRotator;
	const bool bHasPlayer = World && World->GetPlayerPosition(Loc, View);
	if (bHasPlayer)
	{
		FString Text = FString::Printf(TEXT("X %s m (north)  Y %s m (east)\n"), *Num(Loc.X * 0.01, 1), *Num(Loc.Y * 0.01, 1));
		if (Gen)
		{
			const double Ground = Gen->GetHeight(Loc.X, Loc.Y);
			Text += Loc.Z >= 0.0
				? FString::Printf(TEXT("Height %s m   ground %s m\n"), *Num(Loc.Z * 0.01, 1), *Num(Ground * 0.01, 1))
				: FString::Printf(TEXT("%s m under the sea   floor %s m\n"), *Num(-Loc.Z * 0.01, 1), *Num(-Ground * 0.01, 1));
			Text += FString::Printf(TEXT("Facing %3d deg %-2s"), int32(FRotator::ClampAxis(View.Yaw)) % 360, *CompassName(View.Yaw));
		}
		else
		{
			Text += FString::Printf(TEXT("Height %s m   facing %s"), *Num(Loc.Z * 0.01, 1), *CompassName(View.Yaw));
		}
		if (!FlashMessage.IsEmpty() && FPlatformTime::Seconds() < FlashUntil)
		{
			Text += TEXT("\n>> ") + FlashMessage;
		}
		PositionText->SetText(Text);
	}
	else
	{
		PositionText->SetText(FString(TEXT("(no player)")));
	}

	RefreshWeatherAndBiome(Loc, bHasPlayer);

	// --- Waypoints (the last four) ---
	{
		FString Text;
		if (World)
		{
			const TArray<FOceanWaypoint>& Wps = World->GetWaypoints();
			if (Wps.Num() == 0)
			{
				Text = TEXT("None yet. Press F9 to save where you are.");
			}
			const int32 First = FMath::Max(0, Wps.Num() - 4);
			for (int32 i = First; i < Wps.Num(); ++i)
			{
				const FOceanWaypoint& W = Wps[i];
				const FVector D = W.Location - Loc;
				// Where it is in km (X north, Y east).
				Text += FString::Printf(TEXT("%s%d %-10s %8s %-2s (%s, %s km)"), Text.IsEmpty() ? TEXT("") : TEXT("\n"), i + 1, *W.Name.Left(10),
					*Distance(D.Size2D()), D.SizeSquared2D() > 1.0 ? *CompassName(FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X))) : TEXT("-"),
					*Num(W.Location.X * 0.00001, 1), *Num(W.Location.Y * 0.00001, 1));
			}
		}
		WaypointText->SetText(Text);
	}

	// --- World ---
	if (World)
	{
		const FOceanWorldStats St = World->GetWorldStats();
		WorldText->SetText(FString::Printf(TEXT("Seed %d   still building %d\nTerrain %s pieces (%s Nanite)\nPlants %s in %s groups"),
			World->World.Seed, St.Building, *Num(St.TerrainChunks), *Num(St.NaniteChunks), *Num(St.Plants), *Num(St.PlantGroups)));
	}

	// --- Computer ---
	if (ComputerText.IsEmpty())
	{
		ComputerText = DescribeComputer();
	}
	{
		const FPlatformMemoryStats Mem = FPlatformMemory::GetStats();
		FIntPoint Res(0, 0);
		if (GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport)
		{
			Res = GEngine->GameViewport->Viewport->GetSizeXY();
		}
		const Scalability::FQualityLevels Q = Scalability::GetQualityLevels();
		SpecsText->SetText(ComputerText + FString::Printf(TEXT("\nGame uses %s GB RAM (%s GB free)\nScreen %d x %d   quality %s"),
			*Num(double(Mem.UsedPhysical) / (1024.0 * 1024.0 * 1024.0), 1), *Num(double(Mem.AvailablePhysical) / (1024.0 * 1024.0 * 1024.0), 1),
			Res.X, Res.Y, *QualityName(Q.GetSingleQualityLevel())));
	}
}

void UOceanWorldDebugOverlay::RefreshWeatherAndBiome(const FVector& Loc, bool bHasPlayer)
{
	using namespace OceanDebug;
	using namespace OceanPixelUI;
	if (!WeatherText.IsValid() || !BiomeText.IsValid())
	{
		return;
	}
	AProceduralOceanWorld* World = OceanWorld.Get();
	const FProcWorldGenerator* Gen = World ? World->GetGenerator() : nullptr;
	const UOceanWeather* Wx = World ? World->GetWeather() : nullptr;
	const UOceanSkyCycle* Sky = World ? World->GetSkyCycle() : nullptr;
	const TCHAR* DegC = TEXT("\u00B0C");

	// --- Weather ---
	FString T;
	if (Wx)
	{
		if (Wx->IsUnderwater())
		{
			T += FString::Printf(TEXT("Under the sea, the water %d%s\nNo wind down here.\nUp above the waves: %s\n"), FMath::RoundToInt32(Wx->GetWaterTemperatureC()), DegC,
				SkyWords(Wx->GetKind()));
		}
		else
		{
			T += FString::Printf(TEXT("%s   %d%s   humidity %d%%\n"), *Wx->GetWeatherName(), FMath::RoundToInt32(Wx->GetTemperatureC()), DegC,
				FMath::RoundToInt32(Wx->GetHumidity()));
			const float Mean = Wx->GetWindMean();
			const int32 Force = UOceanWeather::Beaufort(Mean);
			if (Mean < 0.5f)
			{
				T += TEXT("No wind at all (calm)\n");
			}
			else
			{
				T += FString::Printf(TEXT("Wind %s m/s (%d km/h) from the %s\n"), *Num(Mean, Mean < 10.f ? 1 : 0), FMath::RoundToInt32(Mean * 3.6f),
					*CompassName(Wx->GetWindToYaw() + 180.f));
				T += FString::Printf(TEXT("%s, gusts to %s m/s, force %d\n"), UOceanWeather::BeaufortName(Force), *Num(Wx->GetGustSpeed(), 0), Force);
			}
			T += FString::Printf(TEXT("%s\n"), UOceanWeather::BeaufortSigns(Force, Wx->IsAtSea()));
			// The waves grow with the wind, and with the distance from the shore.
			if (Wx->IsAtSea())
			{
				const float Here = Wx->GetLocalWaveHeightM();
				T += FString::Printf(TEXT("Waves %s m (%s)"), *Num(Here, 1), *FString(UOceanWeather::SeaStateName(Here)).ToLower());
				if (Wx->GetShoreDistanceM() >= 0.f)
				{
					T += FString::Printf(TEXT(", shore %s off\n"), Wx->GetShoreDistanceM() < 1000.f
						? *FString::Printf(TEXT("%d m"), FMath::RoundToInt32(Wx->GetShoreDistanceM())) : *FString::Printf(TEXT("%s km"), *Num(Wx->GetShoreDistanceM() / 1000.f, 1)));
				}
				else
				{
					T += TEXT(", far from shore\n");
				}
			}
			else
			{
				T += FString::Printf(TEXT("Out at sea: waves %s m (%s)\n"), *Num(Wx->GetWaveHeightM(), 1), *FString(UOceanWeather::SeaStateName(Wx->GetWaveHeightM())).ToLower());
			}
			FString Sky2 = FString::Printf(TEXT("Clouds %d%%"), FMath::RoundToInt32(Wx->GetCloudCover() * 100.f));
			if (Wx->GetFogginess() > 0.3f)
			{
				Sky2 += TEXT("   foggy");
			}
			if (Wx->GetWetness() > 0.15f)
			{
				Sky2 += Wx->GetWetness() > 0.6f ? TEXT("   ground soaked") : TEXT("   ground wet");
			}
			if (Wx->GetPuddles() > 0.3f && !Wx->IsAtSea())
			{
				Sky2 += TEXT("   puddles");
			}
			T += Sky2 + TEXT("\n");
		}
		if (Wx->IsChanging())
		{
			T += FString::Printf(TEXT("Turning %s now...\n"), UOceanWeather::KindName(Wx->GetNextKind()));
		}
		else
		{
			T += FString::Printf(TEXT("Settled %s for about %d more min\n"), UOceanWeather::KindName(Wx->GetKind()),
				FMath::Max(1, FMath::RoundToInt32(Wx->GetSecondsToChange() / 60.f)));
		}
	}
	if (Sky)
	{
		T += FString::Printf(TEXT("Time %s, %s (a day lasts %.0f min)"), *Sky->GetClockText(), *Sky->GetPartOfDay(), Sky->DayLengthMinutes);
		// The season: which, how far into it, the year, and how long the daylight is now.
		const FOceanNature& N = Sky->GetNature();
		T += FString::Printf(TEXT("\n%s, year %d: daylight %.1f h, leaves %d%%%s%s"), *Sky->GetSeasonText(), Sky->GetDate().Year,
			Sky->GetDaylightHours(), FMath::RoundToInt32(N.LeafOut * 100.f),
			N.Blossom > 0.2f ? TEXT(", fruit trees in blossom") : (N.FruitOnTree > 0.3f ? TEXT(", fruit on the trees") : TEXT("")),
			N.Frost > 0.3f ? TEXT(", frost") : TEXT(""));
		// The moon and the tide.
		T += FString::Printf(TEXT("\nMoon: %s\nTide: %s"), *Sky->GetMoonText(), *OceanMoon::TideText(Sky->GetMoon()));
	}
	WeatherText->SetText(T.TrimEnd());
	if (WeatherIcon.IsValid())
	{
		const bool bCloudy = Wx && (Wx->GetCloudCover() > 0.6f || Wx->GetPrecipAmount() > 0.05f || Wx->GetFogginess() > 0.3f);
		WeatherIcon->SetIcon(bCloudy ? EIcon::Cloud : (Sky && Sky->IsNight() ? EIcon::Moon : EIcon::Sun));
	}

	// --- Biome ---
	FString B;
	if (Gen && bHasPlayer)
	{
		const FProcWorldSample S = Gen->Sample(Loc.X, Loc.Y);
		B += FString::Printf(TEXT("%s: %s\n"), FProcWorldGenerator::BiomeName(S.Biome), BiomeWords(S.Biome));
		// The mix of biomes here (they blend into each other at their edges).
		TArray<TPair<float, int32>> Mix;
		for (int32 b = 0; b < ProcBiomeCount; ++b)
		{
			if (S.W[b] >= 0.06f)
			{
				Mix.Add({ S.W[b], b });
			}
		}
		Mix.Sort([](const TPair<float, int32>& A, const TPair<float, int32>& C) { return A.Key > C.Key; });
		FString MixText;
		for (int32 i = 0; i < Mix.Num() && i < 3; ++i)
		{
			MixText += FString::Printf(TEXT("%s%d%% %s"), i > 0 ? TEXT(", ") : TEXT(""), FMath::RoundToInt32(Mix[i].Key * 100.f),
				*FString(FProcWorldGenerator::BiomeName(EProcBiome(Mix[i].Value))).ToLower());
		}
		B += TEXT("Here: ") + MixText + TEXT("\n");
		if (S.HeightCm < 0.0)
		{
			const double DepthM = -S.HeightCm * 0.01;
			const TCHAR* Zone = DepthM < 15.0 ? TEXT("sunlit shallows") : (DepthM < 60.0 ? TEXT("reefs and sea grass") : (DepthM < 200.0 ? TEXT("kelp and blue water") : TEXT("the dark deep")));
			B += FString::Printf(TEXT("Sea floor %s m down: %s\n"), *Num(DepthM, 0), Zone);
		}
		else
		{
			// What covers the ground: the two biggest of grass, sand, rock and snow.
			const FProcGroundCover G = Gen->GetGroundCover(S, Gen->GetNormal(Loc.X, Loc.Y, 300.0));
			TArray<TPair<float, const TCHAR*>> Cover = { { G.Grass, TEXT("grass") }, { G.Sand, TEXT("sand") }, { G.Rock, TEXT("rock") }, { G.Snow, TEXT("snow") } };
			Cover.Sort([](const TPair<float, const TCHAR*>& A, const TPair<float, const TCHAR*>& C) { return A.Key > C.Key; });
			FString Ground = Cover[0].Key > 0.02f ? FString(Cover[0].Value) : FString(TEXT("bare earth"));
			if (Cover[1].Key > 0.15f)
			{
				Ground += FString(TEXT(" and ")) + Cover[1].Value;
			}
			B += FString::Printf(TEXT("Trees %d%%   ground: %s\n"), FMath::RoundToInt32(S.TreeCover * 100.f), *Ground);
		}
		B += FString::Printf(TEXT("Climate: %s"), ClimateWords(S.Biome));
		{
			// The climate band the trees go by: which grow here (see ProcForest::ClimateFit).
			const float MeanC = Gen->MeanTempC(Loc.X, FMath::Max(S.HeightCm * 0.01, 0.0));
			const bool bNorth = Gen->GetLatitudeDeg(Loc.X) >= 0.0;
			const TCHAR* Trees = MeanC >= FProcWorldGenerator::TropicalMinC ? TEXT("rainforest canopy trees and palms")
				: MeanC >= FProcWorldGenerator::WarmMinC ? TEXT("broadleaf trees, olives and fruit trees")
				: MeanC >= FProcWorldGenerator::TemperateMinC ? TEXT("broadleaf trees, olives (the warmer half) and fruit trees")
				: MeanC >= -6.f ? (bNorth ? TEXT("pines, spruces and firs, and birches") : TEXT("hardy broadleaf trees (no evergreens south of the equator)"))
				: TEXT("hardly any trees");
			B += FString::Printf(TEXT("\nZone: %s, %s C a year on average: %s"), FProcWorldGenerator::ClimateName(MeanC), *Num(MeanC, 1), Trees);
		}
		if (S.HeightCm > 80000.0)
		{
			B += FString::Printf(TEXT("\nSnow starts here at %s m"), *Num(Gen->GetSnowLineM(Loc.X, Loc.Y, Gen->GetNormal(Loc.X, Loc.Y, 300.0)), 0));
		}
	}
	else
	{
		B = TEXT("(no player)");
	}
	BiomeText->SetText(B);
}

FString UOceanWorldDebugOverlay::DescribeComputer()
{
	using namespace OceanDebug;
	const FString Cpu = FPlatformMisc::GetCPUBrand().TrimStartAndEnd();
	FString Gpu = GRHIAdapterName.TrimStartAndEnd();
	if (Gpu.IsEmpty())
	{
		Gpu = FPlatformMisc::GetPrimaryGPUBrand();
	}
	const double VramGB = double(GRHIGlobals.GpuInfo.DedicatedVideoMemory) / (1024.0 * 1024.0 * 1024.0);
	FString OsLabel, OsSub;
	FPlatformMisc::GetOSVersions(OsLabel, OsSub);
	const FPlatformMemoryConstants& Mem = FPlatformMemory::GetConstants();
	return FString::Printf(TEXT("CPU %s\n    %d cores, %d threads, %d GB RAM\nGPU %s\n    %s GB video memory, driver %s\n%s %s\n%s   Unreal %s"),
		*Cpu, FPlatformMisc::NumberOfCores(), FPlatformMisc::NumberOfCoresIncludingHyperthreads(), int32(Mem.TotalPhysicalGB),
		*Gpu, *Num(VramGB, 1), GRHIAdapterUserDriverVersion.IsEmpty() ? TEXT("?") : *GRHIAdapterUserDriverVersion,
		*OsLabel, *OsSub, GDynamicRHI ? GDynamicRHI->GetName() : TEXT("?"), *FEngineVersion::Current().ToString(EVersionComponent::Patch));
}
