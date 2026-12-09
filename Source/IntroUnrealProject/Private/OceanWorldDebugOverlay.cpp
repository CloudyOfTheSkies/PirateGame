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
#include "Widgets/SBoxPanel.h"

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

	// A see-through log board in the top right corner. Nothing in it takes the mouse or the keyboard.
	return SNew(SBox)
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
			const FProcWorldSample S = Gen->Sample(Loc.X, Loc.Y);
			Text += Loc.Z >= 0.0
				? FString::Printf(TEXT("Height %s m   ground %s m\n"), *Num(Loc.Z * 0.01, 1), *Num(Ground * 0.01, 1))
				: FString::Printf(TEXT("%s m under the sea   floor %s m\n"), *Num(-Loc.Z * 0.01, 1), *Num(-Ground * 0.01, 1));
			Text += FString::Printf(TEXT("Facing %3d deg %-2s  biome %s"), int32(FRotator::ClampAxis(View.Yaw)) % 360, *CompassName(View.Yaw),
				FProcWorldGenerator::BiomeName(S.Biome));
			if (const UOceanSkyCycle* Sky = World->GetSkyCycle())
			{
				Text += FString::Printf(TEXT("\nTime %s, %s (a day lasts %.0f min)"), *Sky->GetClockText(), *Sky->GetPartOfDay(), Sky->DayLengthMinutes);
			}
			if (Ground > 80000.0)
			{
				Text += FString::Printf(TEXT("\nSnow starts here at %s m"), *Num(Gen->GetSnowLineM(Loc.X, Loc.Y, Gen->GetNormal(Loc.X, Loc.Y, 300.0)), 0));
			}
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
