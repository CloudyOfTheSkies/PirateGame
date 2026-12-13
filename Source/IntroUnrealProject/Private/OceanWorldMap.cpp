#include "OceanWorldMap.h"

#include "OceanPixelUI.h"
#include "OceanTreasure.h"
#include "OceanWorldDebugOverlay.h"
#include "OceanWorldMenu.h"
#include "ProcForest.h"
#include "ProcWorldGenerator.h"
#include "ProceduralOceanWorld.h"
#include "Async/ParallelFor.h"
#include "Engine/Texture2D.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SLeafWidget.h"

namespace OceanMap
{
	/** The big map's widths (km across), nearest first; the last shows a whole Earth-sized world. */
	constexpr double ZoomKm[] = { 1.5, 3.0, 6.0, 12.0, 25.0, 50.0, 100.0, 250.0, 600.0, 1500.0, 4000.0, 14000.0 };
	constexpr int32 NumZooms = UE_ARRAY_COUNT(ZoomKm);
	/** The corner map's width (km) and its chart's pixels across. */
	constexpr double MiniKm = 3.0;
	constexpr int32 MiniPx = 112;
	/** The big map's chart pixels across. */
	constexpr int32 BigPx = 300;
	/** Up to this many cm a pixel the chart is drawn from the land itself; past it, from the islands' outlines alone. */
	constexpr double DetailedCmPerPx = 40000.0;

	FColor Mix(const FColor& A, const FColor& B, float T)
	{
		T = FMath::Clamp(T, 0.f, 1.f);
		return FColor(uint8(FMath::Lerp(float(A.R), float(B.R), T)), uint8(FMath::Lerp(float(A.G), float(B.G), T)), uint8(FMath::Lerp(float(A.B), float(B.B), T)), 255);
	}
	FColor Shade(const FColor& C, float F)
	{
		return FColor(uint8(FMath::Clamp(C.R * F, 0.f, 255.f)), uint8(FMath::Clamp(C.G * F, 0.f, 255.f)), uint8(FMath::Clamp(C.B * F, 0.f, 255.f)), 255);
	}

	// The chart's palette: a sea chart's muted blues and a painted map's greens and browns.
	const FColor Shallows(104, 176, 178), Sea(54, 112, 150), Deep(30, 62, 104);
	const FColor Sand(226, 206, 150), Lush(108, 152, 66), Dry(178, 166, 92), Broadleaf(60, 106, 46), Evergreen(36, 80, 56);
	const FColor Rock(132, 118, 104), Snow(236, 238, 242), Coast(70, 52, 34);

	/** A land or sea colour from a full sample. */
	FColor LandColor(const FProcWorldGenerator& Gen, const FProcWorldSample& S)
	{
		const float Hm = float(S.HeightCm * 0.01);
		if (Hm < 0.f)
		{
			const float D = -Hm;
			return D < 40.f ? Mix(Shallows, Sea, D / 40.f) : Mix(Sea, Deep, (D - 40.f) / 500.f);
		}
		const FProcWorldSettings& Set = Gen.GetSettings();
		FColor C = Mix(Lush, Dry, S.Dryness);
		C = Mix(C, Sand, S.Sand + (Hm < 1.2f ? 1.f : 0.f));
		const FColor Wood = Mix(Broadleaf, Evergreen, ProcForest::EvergreenShareAt(Gen, S.Xcm, Hm));
		C = Mix(C, Wood, FMath::SmoothStep(0.25f, 0.7f, S.TreeCover));
		C = Mix(C, Rock, FMath::Max(S.Alpine, S.Weight(EProcBiome::Mountain) * (1.f - S.TreeCover)) * 0.8f);
		C = Mix(C, Snow, FMath::SmoothStep(Set.SnowLineM - 60.f, Set.SnowLineM + 60.f, Hm));
		return C;
	}

	/** The same from the cheap height alone (whole oceans at once). */
	FColor RoughColor(const FProcWorldGenerator& Gen, float Hm)
	{
		if (Hm < 0.f)
		{
			const float D = -Hm;
			return D < 40.f ? Mix(Shallows, Sea, D / 40.f) : Mix(Sea, Deep, (D - 40.f) / 500.f);
		}
		const FProcWorldSettings& Set = Gen.GetSettings();
		FColor C = Mix(Sand, Lush, Hm / 20.f);
		C = Mix(C, Broadleaf, (Hm - 40.f) / 200.f);
		C = Mix(C, Rock, (Hm - 500.f) / 600.f);
		return Mix(C, Snow, (Hm - Set.SnowLineM) / 200.f);
	}

	/** A chart in a frame: paints itself through the map (see UOceanWorldMap::PaintChart). */
	class SOceanChart : public SLeafWidget
	{
	public:
		SLATE_BEGIN_ARGS(SOceanChart) : _Big(false) {}
			SLATE_ARGUMENT(TWeakObjectPtr<UOceanWorldMap>, Map)
			SLATE_ARGUMENT(bool, Big)
		SLATE_END_ARGS()

		void Construct(const FArguments& InArgs)
		{
			Map = InArgs._Map;
			bBig = InArgs._Big;
			SetClipping(EWidgetClipping::ClipToBounds);
		}
		virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(64.0, 64.0); }
		virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Cull, FSlateWindowElementList& Out, int32 Layer,
			const FWidgetStyle& Style, bool bParentEnabled) const override
		{
			const UOceanWorldMap* M = Map.Get();
			return M ? M->PaintChart(bBig, Geo, Out, Layer) : Layer;
		}

	private:
		TWeakObjectPtr<UOceanWorldMap> Map;
		bool bBig = false;
	};
}

// ----------------------------------------------------------------------------------------------------
// Layout
// ----------------------------------------------------------------------------------------------------

TSharedRef<SWidget> UOceanWorldMap::RebuildWidget()
{
	using namespace OceanPixelUI;
	using namespace OceanMap;
	TWeakObjectPtr<UOceanWorldMap> Weak(this);
	return SNew(SConstraintCanvas)
		// The corner map: top right.
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(1.f, 0.f, 1.f, 0.f))
		.Alignment(FVector2D(1.0, 0.0))
		.Offset(FMargin(-20.f, 20.f, 0.f, 0.f))
		.AutoSize(true)
		[
			SNew(SBox)
			.Visibility_Lambda([Weak]() { const UOceanWorldMap* M = Weak.Get(); return M && M->IsMiniShown() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
			[
				SNew(SPixelFrame)
				.Frame(EFrame::Panel)
				.Scale(2.f)
				.Padding(FMargin(2.f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
					[
						SNew(SBox).WidthOverride(230.f).HeightOverride(230.f)
						[
							SNew(SOceanChart).Map(Weak).Big(false)
						]
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 4.f, 0.f, 0.f)
					[
						SAssignNew(MiniText, SPixelText).Text(TEXT(" ")).Scale(2.f).Color(Color::Ink())
					]
				]
			]
		]
		// The big map: 80 percent of the screen, in the middle.
		+ SConstraintCanvas::Slot()
		.Anchors(FAnchors(0.1f, 0.1f, 0.9f, 0.9f))
		.Offset(FMargin(0.f))
		[
			SNew(SBox)
			.Visibility_Lambda([Weak]() { const UOceanWorldMap* M = Weak.Get(); return M && M->IsBigShown() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
			[
				SNew(SPixelFrame)
				.Frame(EFrame::Panel)
				.Scale(3.f)
				.Padding(FMargin(3.f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 0.f, 4.f, 6.f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
						[
							SNew(SPixelTitle).Text(TEXT("Chart of the Seas")).Scale(4.f).Ink(true)
						]
						+ SHorizontalBox::Slot().FillWidth(1.f).HAlign(HAlign_Right).VAlign(VAlign_Center)
						[
							SAssignNew(BigInfo, SPixelText).Text(TEXT(" ")).Scale(2.f).Color(Color::Ink()).Justification(ETextJustify::Right)
						]
					]
					+ SVerticalBox::Slot().FillHeight(1.f)
					[
						SNew(SOceanChart).Map(Weak).Big(true)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 6.f, 4.f, 0.f)
					[
						SNew(SPixelText)
						.Text(TEXT("Wheel or + and - to zoom    M or Esc to put it away\nRed: the equator.   Gold: the treasure islands lie between the gold lines.   X: treasure dug up"))
						.Scale(2.f).Color(Color::FadedInk())
					]
				]
			]
		];
}

void UOceanWorldMap::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	MiniText.Reset();
	BigInfo.Reset();
}

bool UOceanWorldMap::IsMiniShown() const
{
	const AProceduralOceanWorld* O = OceanWorld.Get();
	if (!O || bBig || !bHasPlayer || O->HidesMapForTour() || UOceanWorldDebugOverlay::IsAnyShown() || !O->IsMinimapOn())
	{
		return false;
	}
	const UOceanWorldMenu* Menu = O->GetMenu();
	return !(Menu && Menu->IsOpen());
}

bool UOceanWorldMap::IsBigShown() const
{
	const AProceduralOceanWorld* O = OceanWorld.Get();
	if (!O || !bBig || !bHasPlayer || O->HidesMapForTour())
	{
		return false;
	}
	const UOceanWorldMenu* Menu = O->GetMenu();
	return !(Menu && Menu->IsOpen());
}

void UOceanWorldMap::SetBig(bool bInBig)
{
	bBig = bInBig;
}

void UOceanWorldMap::SetZoomLevel(int32 Level)
{
	ZoomLevel = FMath::Clamp(Level, 0, OceanMap::NumZooms - 1);
}

int32 UOceanWorldMap::NumZoomLevels()
{
	return OceanMap::NumZooms;
}

void UOceanWorldMap::Zoom(int32 Steps)
{
	ZoomLevel = FMath::Clamp(ZoomLevel + Steps, 0, OceanMap::NumZooms - 1);
}

bool UOceanWorldMap::ShowsWholeWorld() const
{
	const AProceduralOceanWorld* O = OceanWorld.Get();
	FVector2D Min, Max;
	return ZoomLevel == OceanMap::NumZooms - 1 && O && O->GetGenerator() && O->GetGenerator()->GetWorldBoundsCm(Min, Max);
}

double UOceanWorldMap::BigWidthCm() const
{
	FVector2D Min, Max;
	if (ShowsWholeWorld() && OceanWorld->GetGenerator()->GetWorldBoundsCm(Min, Max))
	{
		// All of it, with a little parchment round it (north-south is up the chart: X).
		return FMath::Max(Max.Y - Min.Y, (Max.X - Min.X) / FMath::Max(double(BigAspect), 0.2)) * 1.04;
	}
	return OceanMap::ZoomKm[FMath::Clamp(ZoomLevel, 0, OceanMap::NumZooms - 1)] * 100000.0;
}

FVector2D UOceanWorldMap::BigCenter() const
{
	FVector2D Min, Max;
	if (ShowsWholeWorld() && OceanWorld->GetGenerator()->GetWorldBoundsCm(Min, Max))
	{
		return (Min + Max) * 0.5;
	}
	return FVector2D(PlayerLoc.X, PlayerLoc.Y);
}

// ----------------------------------------------------------------------------------------------------
// Drawing the charts
// ----------------------------------------------------------------------------------------------------

TSharedPtr<UOceanWorldMap::FChartPixels> UOceanWorldMap::DrawPixels(TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> GenPtr, FVector2D Center, double CmPerPx, int32 W, int32 H)
{
	using namespace OceanMap;
	TSharedPtr<FChartPixels> R = MakeShared<FChartPixels>();
	R->W = W;
	R->H = H;
	R->Center = Center;
	R->CmPerPx = CmPerPx;
	R->Pixels.SetNumUninitialized(W * H);
	if (!GenPtr.IsValid())
	{
		return R;
	}
	const FProcWorldGenerator& Gen = *GenPtr;
	const bool bDetailed = CmPerPx <= DetailedCmPerPx;
	FVector2D Min, Max;
	const bool bBounded = Gen.GetWorldBoundsCm(Min, Max);
	TArray<float> Heights;
	Heights.SetNumUninitialized(W * H);
	ParallelFor(H, [&](int32 Y)
	{
		// (Only features as big as a pixel: much quicker far out.)
		const FProcDetailScope Detail(CmPerPx * 0.01);
		for (int32 X = 0; X < W; ++X)
		{
			const double Wx = Center.X - (Y + 0.5 - H * 0.5) * CmPerPx; // north
			const double Wy = Center.Y + (X + 0.5 - W * 0.5) * CmPerPx; // east
			FColor C;
			float Hm;
			if (bBounded && (Wx < Min.X || Wx > Max.X || Wy < Min.Y || Wy > Max.Y))
			{
				// Past the edge of the world (beyond the poles): the chart's bare parchment.
				C = FColor(196, 172, 126);
				Hm = 0.f;
			}
			else if (bDetailed)
			{
				const FProcWorldSample S = Gen.Sample(Wx, Wy);
				Hm = float(S.HeightCm * 0.01);
				C = LandColor(Gen, S);
			}
			else
			{
				// (Islands a pixel or less across: quiet dots on an even sea, not inked coasts.)
				Hm = Gen.MapHeightM(Wx, Wy);
				C = Hm < 0.f ? Mix(Sea, Deep, -Hm / 600.f) : Mix(Sea, RoughColor(Gen, Hm), 0.8f);
			}
			// The polar snows and the pack ice.
			if (!bBounded || (Wx >= Min.X && Wx <= Max.X && Wy >= Min.Y && Wy <= Max.Y))
			{
				if (Hm >= 0.f)
				{
					const double Polar = Gen.PolarSnow(Wx * 0.01, Wy * 0.01);
					if (Polar > 0.0)
					{
						C = Mix(C, FColor(238, 242, 246), float(Polar) * 0.85f);
					}
				}
				else if (Gen.SeaIceM(Wx * 0.01, Wy * 0.01) > 0.0)
				{
					C = FColor(214, 228, 238);
					Hm = 0.5f;
				}
			}
			Heights[Y * W + X] = Hm;
			R->Pixels[Y * W + X] = C;
		}
	});
	// Hill shading (light from the north-west) and an inked coastline (not on charts of whole oceans).
	if (!bDetailed)
	{
		return R;
	}
	TArray<FColor> Out = R->Pixels;
	const float PxM = float(CmPerPx * 0.01);
	for (int32 Y = 0; Y < H; ++Y)
	{
		for (int32 X = 0; X < W; ++X)
		{
			const float H0 = Heights[Y * W + X];
			const float L = Heights[Y * W + FMath::Max(X - 1, 0)], Rt = Heights[Y * W + FMath::Min(X + 1, W - 1)];
			const float Up = Heights[FMath::Max(Y - 1, 0) * W + X], Dn = Heights[FMath::Min(Y + 1, H - 1) * W + X];
			if (H0 >= 0.f)
			{
				const bool bCoast = L < 0.f || Rt < 0.f || Up < 0.f || Dn < 0.f;
				if (bCoast)
				{
					Out[Y * W + X] = Mix(R->Pixels[Y * W + X], Coast, 0.65f);
					continue;
				}
				// (Ground rising to the east or the south faces the light.)
				const float Slope = ((Rt - L) + (Dn - Up)) / (2.f * FMath::Max(PxM, 1.f));
				Out[Y * W + X] = Shade(R->Pixels[Y * W + X], 1.f + FMath::Clamp(Slope * 1.6f, -0.3f, 0.3f));
			}
		}
	}
	R->Pixels = MoveTemp(Out);
	return R;
}

void UOceanWorldMap::KeepChart(int32 Index, const FVector& Player, double ViewWidthCm, int32 ViewW, int32 ViewH, double Spare)
{
	FChart& C = Charts[Index];
	AProceduralOceanWorld* O = OceanWorld.Get();
	if (!O || C.bBusy)
	{
		return;
	}
	const double CmPerPx = ViewWidthCm / ViewW;
	const int32 W = FMath::CeilToInt32(ViewW * Spare), H = FMath::CeilToInt32(ViewH * Spare);
	bool bNeed = !C.bValid || FMath::Abs(C.CmPerPx - CmPerPx) > CmPerPx * 0.01 || FMath::Abs(C.H - H) > 2;
	if (!bNeed)
	{
		// Moved most of the way to the edge of what was drawn.
		const double RoomX = (C.W * C.CmPerPx - ViewWidthCm) * 0.5, RoomY = (C.H * C.CmPerPx - ViewH * CmPerPx) * 0.5;
		bNeed = FMath::Abs(Player.Y - C.Center.Y) > RoomX * 0.7 || FMath::Abs(Player.X - C.Center.X) > RoomY * 0.7;
	}
	if (!bNeed)
	{
		return;
	}
	TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> Gen = O->GetGeneratorShared();
	if (!Gen.IsValid())
	{
		return;
	}
	const FVector2D Center(Player.X, Player.Y);
	C.bBusy = true;
	C.BusyCmPerPx = CmPerPx;
	C.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Gen, Center, CmPerPx, W, H]() { return DrawPixels(Gen, Center, CmPerPx, W, H); },
		UE::Tasks::ETaskPriority::BackgroundNormal);
}

void UOceanWorldMap::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	AProceduralOceanWorld* O = OceanWorld.Get();
	if (!O || !O->GetGenerator())
	{
		return;
	}
	FRotator View;
	bHasPlayer = O->GetPlayerPosition(PlayerLoc, View);
	PlayerYaw = float(View.Yaw);
	if (!bHasPlayer)
	{
		return;
	}
	// Charts that have finished drawing go up.
	Textures.SetNum(2);
	for (int32 i = 0; i < 2; ++i)
	{
		FChart& C = Charts[i];
		if (!C.bBusy || !C.Task.IsCompleted())
		{
			continue;
		}
		C.bBusy = false;
		TSharedPtr<FChartPixels> P = C.Task.GetResult();
		if (!P.IsValid() || P->Pixels.Num() != P->W * P->H || P->W <= 0)
		{
			continue;
		}
		UTexture2D* Tex = UTexture2D::CreateTransient(P->W, P->H, PF_B8G8R8A8, NAME_None,
			TConstArrayView64<uint8>(reinterpret_cast<const uint8*>(P->Pixels.GetData()), int64(P->Pixels.Num()) * 4));
		if (!Tex)
		{
			continue;
		}
		Tex->Filter = TF_Nearest; // (chunky pixels, like the rest of the screens)
		Tex->SRGB = true;
		Tex->AddressX = TA_Clamp;
		Tex->AddressY = TA_Clamp;
		Tex->UpdateResource();
		Textures[i] = Tex;
		C.Brush = FSlateBrush();
		C.Brush.SetResourceObject(Tex);
		C.Brush.ImageSize = FVector2D(P->W, P->H);
		C.Brush.DrawAs = ESlateBrushDrawType::Image;
		C.Center = P->Center;
		C.CmPerPx = P->CmPerPx;
		C.W = P->W;
		C.H = P->H;
		C.bValid = true;
	}
	// Keep them drawn round the player: the corner one always, the big one while it is up.
	if (IsMiniShown() || !Charts[0].bValid)
	{
		KeepChart(0, PlayerLoc, OceanMap::MiniKm * 100000.0, OceanMap::MiniPx, OceanMap::MiniPx, 1.6);
	}
	if (IsBigShown())
	{
		const int32 ViewH = FMath::Clamp(FMath::RoundToInt32(OceanMap::BigPx * BigAspect), 60, 400);
		const FVector2D C = BigCenter();
		KeepChart(1, FVector(C.X, C.Y, 0.0), BigWidthCm(), OceanMap::BigPx, ViewH, ShowsWholeWorld() ? 1.0 : 1.3);
	}
	// The lines of text.
	const FProcWorldGenerator& Gen = *O->GetGenerator();
	const FString Where = Gen.FormatLatLong(PlayerLoc.X, PlayerLoc.Y);
	if (MiniText.IsValid() && Where != LastMiniText)
	{
		LastMiniText = Where;
		MiniText->SetText(Where);
	}
	if (BigInfo.IsValid())
	{
		const UOceanTreasureHunt* Hunt = O->GetTreasureHunt();
		const double Km = OceanMap::ZoomKm[ZoomLevel];
		const FString KmText = ShowsWholeWorld() ? FString(TEXT("The whole world"))
			: TEXT("Map ") + (Km >= 10.0 ? FText::AsNumber(int32(Km)).ToString() : FString::Printf(TEXT("%.1f"), Km)) + TEXT(" km across");
		const int32 Chests = Hunt ? Hunt->GetFound().Num() : 0;
		FString Info = FString::Printf(TEXT("%s   %s\nGold: %d doubloons (%d %s found)"), *Where, *KmText, Hunt ? Hunt->GetGold() : 0, Chests,
			Chests == 1 ? TEXT("chest") : TEXT("chests"));
		if (Charts[1].bBusy)
		{
			Info = TEXT("Drawing the chart...   ") + Info;
		}
		if (Info != LastBigInfo)
		{
			LastBigInfo = Info;
			BigInfo->SetText(Info);
		}
	}
}

int32 UOceanWorldMap::PaintChart(bool bBigChart, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
	using namespace OceanPixelUI;
	const FChart& C = Charts[bBigChart ? 1 : 0];
	const AProceduralOceanWorld* O = OceanWorld.Get();
	const FVector2f Size = FVector2f(Geo.GetLocalSize());
	if (!O || !O->GetGenerator() || Size.X < 4.f || Size.Y < 4.f)
	{
		return Layer;
	}
	if (bBigChart)
	{
		BigAspect = Size.Y / Size.X;
	}
	const FProcWorldGenerator& Gen = *O->GetGenerator();
	const double ViewW = bBigChart ? BigWidthCm() : OceanMap::MiniKm * 100000.0;
	const double CmPerUnit = ViewW / Size.X;
	const double ViewH = Size.Y * CmPerUnit;
	// (The chart's middle: the player, or the middle of the world when the big one shows all of it.)
	const FVector2D P = bBigChart ? BigCenter() : FVector2D(PlayerLoc.X, PlayerLoc.Y);
	// World (X north, Y east, cm) to this widget's space (north up).
	auto ToLocal = [&](double X, double Y) { return FVector2f(float(Size.X * 0.5 + (Y - P.Y) / CmPerUnit), float(Size.Y * 0.5 - (X - P.X) / CmPerUnit)); };

	// The sea round the chart while it is first drawn.
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
	FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(), White, ESlateDrawEffect::None, FLinearColor::FromSRGBColor(OceanMap::Sea));
	if (C.bValid)
	{
		const double TexW = C.W * C.CmPerPx, TexH = C.H * C.CmPerPx;
		const float U0 = float(((P.Y - ViewW * 0.5) - (C.Center.Y - TexW * 0.5)) / TexW);
		const float V0 = float(((C.Center.X + TexH * 0.5) - (P.X + ViewH * 0.5)) / TexH);
		C.Brush.SetUVRegion(FBox2f(FVector2f(U0, V0), FVector2f(U0 + float(ViewW / TexW), V0 + float(ViewH / TexH))));
		FSlateDrawElement::MakeBox(Out, Layer + 1, Geo.ToPaintGeometry(), &C.Brush, ESlateDrawEffect::None, FLinearColor::White);
	}
	const int32 Top = Layer + 2;

	// Lines of latitude: the equator in red, the edges of the band of treasure islands in gold (dashed).
	auto LatLine = [&](double LatDeg, const FLinearColor& Color, float Dash, float Thick)
	{
		const float Ly = ToLocal(Gen.GetXAtLatitudeCm(LatDeg), P.Y).Y;
		if (Ly < -2.f || Ly > Size.Y + 2.f)
		{
			return;
		}
		for (float X = 0.f; X < Size.X; X += Dash * 2.f)
		{
			TArray<FVector2f> Seg = { FVector2f(X, Ly), FVector2f(FMath::Min(X + Dash, Size.X), Ly) };
			FSlateDrawElement::MakeLines(Out, Top, Geo.ToPaintGeometry(), Seg, ESlateDrawEffect::None, Color, false, Thick);
		}
	};
	LatLine(OceanTreasure::BandDeg, Color::Gold(), 6.f, 2.f);
	LatLine(-OceanTreasure::BandDeg, Color::Gold(), 6.f, 2.f);
	LatLine(0.0, Color::RedInk(), 12.f, 3.f);

	// The edge of the world.
	FVector2D Min, Max;
	if (Gen.GetWorldBoundsCm(Min, Max))
	{
		const FVector2f A = ToLocal(Max.X, Min.Y), B = ToLocal(Max.X, Max.Y), Cc = ToLocal(Min.X, Max.Y), D = ToLocal(Min.X, Min.Y);
		TArray<FVector2f> Rim = { A, B, Cc, D, A };
		FSlateDrawElement::MakeLines(Out, Top, Geo.ToPaintGeometry(), Rim, ESlateDrawEffect::None, Color::DarkOutline(), false, 3.f);
	}

	// The start (an anchor), the treasure dug up (red X) and the saved spots (gold squares).
	const float IconScale = bBigChart ? 2.f : 1.5f;
	auto Icon = [&](EIcon I, double X, double Y)
	{
		const FVector2f L = ToLocal(X, Y);
		const FVector2f Half = FVector2f(IconSize(I)) * Unit(IconScale) * 0.5f;
		if (L.X > -Half.X && L.Y > -Half.Y && L.X < Size.X + Half.X && L.Y < Size.Y + Half.Y)
		{
			PaintIcon(I, Geo, Out, Top + 1, IconScale, L - Half);
		}
	};
	Icon(EIcon::Anchor, 0.0, 0.0);
	if (const UOceanTreasureHunt* Hunt = O->GetTreasureHunt())
	{
		for (const FVector& F : Hunt->GetFound())
		{
			Icon(EIcon::XMark, F.X, F.Y);
		}
	}
	for (const FOceanWaypoint& Wp : O->GetWaypoints())
	{
		const FVector2f L = ToLocal(Wp.Location.X, Wp.Location.Y);
		if (L.X >= -6.f && L.Y >= -6.f && L.X <= Size.X + 6.f && L.Y <= Size.Y + 6.f)
		{
			FSlateDrawElement::MakeBox(Out, Top + 1, Geo.ToPaintGeometry(FVector2f(9.f, 9.f), FSlateLayoutTransform(L - FVector2f(4.5f, 4.5f))), White,
				ESlateDrawEffect::None, Color::DarkOutline());
			FSlateDrawElement::MakeBox(Out, Top + 2, Geo.ToPaintGeometry(FVector2f(5.f, 5.f), FSlateLayoutTransform(L - FVector2f(2.5f, 2.5f))), White,
				ESlateDrawEffect::None, Color::Gold());
		}
	}

	// The player: an arrow in the middle, pointing the way they look (yaw 0 is north, up).
	{
		const float Yaw = FMath::DegreesToRadians(PlayerYaw);
		const FVector2f Dir(FMath::Sin(Yaw), -FMath::Cos(Yaw));
		const FVector2f Side(-Dir.Y, Dir.X);
		const FVector2f Mid = ToLocal(PlayerLoc.X, PlayerLoc.Y);
		const float L = bBigChart ? 13.f : 10.f;
		const FVector2f Tip = Mid + Dir * L, Left = Mid - Dir * (L * 0.6f) - Side * (L * 0.65f), Notch = Mid - Dir * (L * 0.2f), Right = Mid - Dir * (L * 0.6f) + Side * (L * 0.65f);
		TArray<FVector2f> Arrow = { Tip, Left, Notch, Right, Tip };
		FSlateDrawElement::MakeLines(Out, Top + 3, Geo.ToPaintGeometry(), Arrow, ESlateDrawEffect::None, Color::DarkOutline(), false, 5.f);
		// (Filled in with lines from the tip.)
		for (float T = 0.f; T <= 1.f; T += 0.125f)
		{
			const FVector2f Back = T < 0.5f ? FMath::Lerp(Left, Notch, T * 2.f) : FMath::Lerp(Notch, Right, T * 2.f - 1.f);
			TArray<FVector2f> Fill = { Tip, Back };
			FSlateDrawElement::MakeLines(Out, Top + 4, Geo.ToPaintGeometry(), Fill, ESlateDrawEffect::None, Color::RedInk(), false, 2.f);
		}
	}

	// North, at the top of the corner map.
	if (!bBigChart)
	{
		const FVector2f N(Size.X * 0.5f, 3.f);
		TArray<FVector2f> Tick = { N, N + FVector2f(0.f, 10.f) };
		FSlateDrawElement::MakeLines(Out, Top + 3, Geo.ToPaintGeometry(), Tick, ESlateDrawEffect::None, Color::Gold(), false, 3.f);
	}
	return Top + 5;
}
