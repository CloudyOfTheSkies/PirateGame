#include "OceanWorldMap.h"
#include "OceanPlantMap.h"

#include "OceanPixelUI.h"
#include "OceanSailing.h"
#include "OceanTreasure.h"
#include "OceanSettlements.h"
#include "OceanWorldDebugOverlay.h"
#include "OceanWorldMenu.h"
#include "ProcWorldGenerator.h"
#include "ProceduralOceanWorld.h"
#include "Async/ParallelFor.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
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
		// (Dark evergreen woods in the cold and the tropics, broadleaf green between.)
		const float TempC = Gen.MeanTempC(S.Xcm, Hm);
		const FColor Wood = Mix(Broadleaf, Evergreen, FMath::Max(1.f - FMath::SmoothStep(2.f, 8.f, TempC), FMath::SmoothStep(19.f, 24.f, TempC)));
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
			return M ? M->PaintChart(bBig, Geo, Out, Layer, &Args, &Cull) : Layer;
		}
		// The mouse: a click marks a spot or teleports there (UOceanWorldMap::OnChartClicked), the wheel zooms the big chart.
		virtual FReply OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& E) override
		{
			UOceanWorldMap* M = Map.Get();
			const bool bRight = E.GetEffectingButton() == EKeys::RightMouseButton;
			if (!M || (!bRight && E.GetEffectingButton() != EKeys::LeftMouseButton))
			{
				return FReply::Unhandled();
			}
			const FVector2f Local = FVector2f(Geo.AbsoluteToLocal(E.GetScreenSpacePosition()));
			return M->OnChartClicked(bBig, Local, FVector2f(Geo.GetLocalSize()), bRight) ? FReply::Handled() : FReply::Unhandled();
		}
		virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& E) override
		{
			if (UOceanWorldMap* M = Map.Get())
			{
				M->OnChartHover(bBig, FVector2f(Geo.AbsoluteToLocal(E.GetScreenSpacePosition())), FVector2f(Geo.GetLocalSize()), true);
			}
			return FReply::Unhandled();
		}
		virtual void OnMouseLeave(const FPointerEvent& E) override
		{
			SLeafWidget::OnMouseLeave(E);
			if (UOceanWorldMap* M = Map.Get())
			{
				M->OnChartHover(bBig, FVector2f::ZeroVector, FVector2f(1.f, 1.f), false);
			}
		}
		virtual FReply OnMouseWheel(const FGeometry& Geo, const FPointerEvent& E) override
		{
			UOceanWorldMap* M = Map.Get();
			if (!M || !bBig)
			{
				return FReply::Unhandled();
			}
			M->Zoom(E.GetWheelDelta() > 0.f ? -1 : 1);
			return FReply::Handled();
		}
		virtual FCursorReply OnCursorQuery(const FGeometry&, const FPointerEvent&) const override
		{
			return FCursorReply::Cursor(EMouseCursor::Crosshairs);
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
			.Visibility_Lambda([Weak]()
			{
				const UOceanWorldMap* M = Weak.Get();
				return !M || !M->IsMiniShown() ? EVisibility::Collapsed : (M->WantsPointer() ? EVisibility::SelfHitTestInvisible : EVisibility::HitTestInvisible);
			})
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
						SAssignNew(MiniText, SPixelText).Text(TEXT(" ")).Scale(2.4f).Color(Color::Ink()).Justification(ETextJustify::Center)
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
			.Visibility_Lambda([Weak]()
			{
				const UOceanWorldMap* M = Weak.Get();
				return !M || !M->IsBigShown() ? EVisibility::Collapsed : (M->WantsPointer() ? EVisibility::SelfHitTestInvisible : EVisibility::HitTestInvisible);
			})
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
							SAssignNew(BigInfo, SPixelText).Text(TEXT(" ")).Scale(2.6f).Color(Color::Ink()).Justification(ETextJustify::Right)
						]
					]
					+ SVerticalBox::Slot().FillHeight(1.f)
					[
						SNew(SOceanChart).Map(Weak).Big(true)
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(4.f, 6.f, 4.f, 0.f)
					[
						SNew(SPixelText)
						.Text(TEXT("Wheel or + and - to zoom.   M or Esc puts the chart away.\nAdmins: click a spot to mark it, then click the mark (or press Enter) to teleport there. Right click clears it. On the corner chart, hold Alt and click.\nRed: the equator.   Gold: the treasure islands lie between the gold lines.   X: treasure dug up.   Places: dot a hamlet, square a village, framed square a town, red fort a city."))
						.Scale(2.5f).Color(Color::FadedInk()).WrapWidth(1500.f)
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
	TownLabels.Reset();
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

TSharedPtr<UOceanWorldMap::FChartPixels> UOceanWorldMap::DrawPixels(TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> GenPtr, FVector2D Center, double CmPerPx, int32 W, int32 H,
	bool bBigChart, uint8 Layer)
{
	using namespace OceanMap;
	TSharedPtr<FChartPixels> R = MakeShared<FChartPixels>();
	R->Layer = Layer;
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
			// The other layers colour it their own way (past the world's edge it stays bare parchment).
			const EOceanMapLayer Shown = EOceanMapLayer(Layer);
			if (Shown != EOceanMapLayer::Chart && (!bBounded || (Wx >= Min.X && Wx <= Max.X && Wy >= Min.Y && Wy <= Max.Y)))
			{
				C = OceanPlantMap::PixelColor(Shown, Gen, Wx, Wy, Hm, bDetailed, CmPerPx);
			}
			// The polar snows and the pack ice.
			if (Shown == EOceanMapLayer::Chart && (!bBounded || (Wx >= Min.X && Wx <= Max.X && Wy >= Min.Y && Wy <= Max.Y)))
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
	// The settlements on it: all of them close up, only the bigger ones as it zooms out (and their names by them).
	if (const FOceanSettlementMap* Towns = Gen.GetSettlements())
	{
		const double Km = CmPerPx * (bBigChart ? OceanMap::BigPx : OceanMap::MiniPx) / 100000.0;
		uint32 Mask = 0, Labels = 0;
		if (Km <= 30.0)
		{
			Mask = 0xF;
			Labels = 0xF;
		}
		else if (Km <= 120.0)
		{
			Mask = 0xE;
			Labels = Km <= 60.0 ? 0xE : 0xC;
		}
		else if (Km <= 700.0)
		{
			Mask = 0xC;
			Labels = Km <= 300.0 ? 0xC : 0x8;
		}
		else if (Km <= 2000.0)
		{
			Mask = 0x8;
			Labels = 0x8;
		}
		if (!bBigChart)
		{
			Labels = 0;
		}
		if (Mask)
		{
			const FVector2D Half(W * CmPerPx * 0.5, H * CmPerPx * 0.5);
			TArray<FOceanSettlement> Found;
			Towns->SitesIn(FBox2D(Center - Half, Center + Half), Mask, Found);
			for (const FOceanSettlement& S : Found)
			{
				FChartTown T;
				T.At = FVector2D(S.Center);
				T.Tier = uint8(S.Tier);
				T.bLabel = (Labels & (1u << uint32(S.Tier))) != 0;
				T.Name = S.Name;
				R->Towns.Add(MoveTemp(T));
			}
			// (Bigger ones drawn last, on top.)
			R->Towns.Sort([](const FChartTown& A, const FChartTown& B) { return A.Tier < B.Tier; });
		}
	}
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
	const uint8 Layer = Index == 1 ? BigLayer : 0;
	bool bNeed = !C.bValid || FMath::Abs(C.CmPerPx - CmPerPx) > CmPerPx * 0.01 || FMath::Abs(C.H - H) > 2 || C.Layer != Layer;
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
	const bool bBigChart = Index == 1;
	C.Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Gen, Center, CmPerPx, W, H, bBigChart, Layer]()
		{
			return DrawPixels(Gen, Center, CmPerPx, W, H, bBigChart, Layer);
		},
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
	// The mouse, free over the big chart (or the corner one while Alt is held); Enter teleports to the mark.
	UpdatePointer();
	UpdateLayer(*O);
	if (bMarked && IsBigShown())
	{
		if (APlayerController* PC = GetOwningPlayer(); PC && PC->WasInputKeyJustPressed(EKeys::Enter))
		{
			TeleportTo(MarkAt);
		}
	}
	// Charts that have finished drawing go up.
	Textures.SetNum(2);
	if (TownLabels.Num() > 300)
	{
		TownLabels.Reset(); // (names from far behind)
	}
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
		C.Towns = MoveTemp(P->Towns);
		C.Layer = P->Layer;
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
	FOceanSettlement Here;
	FString MiniLine = O->GetSettlementHere(Here) ? Where + TEXT("\n") + Here.Name + TEXT(" (") + FOceanSettlement::TierName(Here.Tier) + TEXT(")") : Where;
	if (bPointer && !bBig)
	{
		MiniLine += O->IsAdmin() ? TEXT("\nClick to teleport there") : TEXT("\nTeleporting is for admins");
	}
	if (MiniText.IsValid() && MiniLine != LastMiniText)
	{
		LastMiniText = MiniLine;
		MiniText->SetText(MiniLine);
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
		if (O->GetSettlementHere(Here))
		{
			Info = TEXT("In ") + Here.Describe() + TEXT("   ") + Info;
		}
		if (Charts[1].bBusy)
		{
			Info = TEXT("Drawing the chart...   ") + Info;
		}
		Info += FString::Printf(TEXT("\nL: %s layer"), OceanPlantMap::LayerName(EOceanMapLayer(BigLayer)));
		if (BigLayer != 0 && !HoverText.IsEmpty() && bHover && bHoverBig)
		{
			Info = HoverText + TEXT("\n") + Info;
		}
		// Where the mouse points, and the spot marked.
		if (bMarked)
		{
			Info = FString::Printf(TEXT("Marked: %s (%s)\n"), *Gen.FormatLatLong(MarkAt.X, MarkAt.Y),
				O->IsAdmin() ? TEXT("click the mark or press Enter to teleport") : TEXT("teleporting is for admins")) + Info;
		}
		else if (bHover && bHoverBig)
		{
			Info = FString::Printf(TEXT("Pointing at %s\n"), *Gen.FormatLatLong(HoverAt.X, HoverAt.Y)) + Info;
		}
		if (Info != LastBigInfo)
		{
			LastBigInfo = Info;
			BigInfo->SetText(Info);
		}
	}
}

int32 UOceanWorldMap::PaintChart(bool bBigChart, const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer, const FPaintArgs* Args, const FSlateRect* Cull) const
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

	// The spot marked for teleporting (a red X, with a dotted line to it), and a ring where the mouse points.
	if (bBigChart && bMarked)
	{
		const FVector2f M = ToLocal(MarkAt.X, MarkAt.Y);
		const FVector2f From = ToLocal(PlayerLoc.X, PlayerLoc.Y);
		const float Len = (M - From).Size();
		const FVector2f Dir = Len > 1.f ? (M - From) / Len : FVector2f(1.f, 0.f);
		for (float D = 8.f; D < Len - 10.f; D += 14.f)
		{
			TArray<FVector2f> Seg = { From + Dir * D, From + Dir * FMath::Min(D + 7.f, Len - 10.f) };
			FSlateDrawElement::MakeLines(Out, Top + 1, Geo.ToPaintGeometry(), Seg, ESlateDrawEffect::None, Color::Gold(), true, 2.f);
		}
		const FVector2f Half = FVector2f(IconSize(EIcon::XMark)) * Unit(2.6f) * 0.5f;
		PaintIcon(EIcon::XMark, Geo, Out, Top + 7, 2.6f, M - Half);
	}
	if (bHover && bHoverBig == bBigChart && bPointer)
	{
		TArray<FVector2f> Ring;
		for (int32 k = 0; k <= 24; ++k)
		{
			const float A = 2.f * PI * k / 24.f;
			Ring.Add(HoverLocal + FVector2f(FMath::Cos(A), FMath::Sin(A)) * 9.f);
		}
		FSlateDrawElement::MakeLines(Out, Top + 7, Geo.ToPaintGeometry(), Ring, ESlateDrawEffect::None, Color::Bone(), true, 2.f);
	}

	// The settlements: a mark for each (bigger for bigger places) and the names of those big enough at this zoom.
	{
		auto Square = [&](int32 L, const FVector2f& Mid, float Size, const FLinearColor& Col)
		{
			FSlateDrawElement::MakeBox(Out, L, Geo.ToPaintGeometry(FVector2f(Size, Size), FSlateLayoutTransform(Mid - FVector2f(Size * 0.5f, Size * 0.5f))), White,
				ESlateDrawEffect::None, Col);
		};
		const float K = bBigChart ? 1.f : 0.8f;
		TSet<FString> Used;
		for (const FChartTown& T : C.Towns)
		{
			const FVector2f L = ToLocal(T.At.X, T.At.Y);
			if (L.X < -60.f || L.Y < -20.f || L.X > Size.X + 20.f || L.Y > Size.Y + 20.f)
			{
				continue;
			}
			float Mark = 6.f * K;
			switch (T.Tier)
			{
			case 0:
				Square(Top + 1, L, 6.f * K, Color::DarkOutline());
				Square(Top + 2, L, 2.f * K, Color::Bone());
				break;
			case 1:
				Square(Top + 1, L, 9.f * K, Color::DarkOutline());
				Square(Top + 2, L, 5.f * K, Color::Bone());
				Mark = 9.f * K;
				break;
			case 2:
				Square(Top + 1, L, 12.f * K, Color::DarkOutline());
				Square(Top + 2, L, 8.f * K, Color::Bone());
				Square(Top + 3, L, 4.f * K, Color::DarkOutline());
				Mark = 12.f * K;
				break;
			default:
				// A little fort: a red square with a tower at each corner.
				Square(Top + 1, L, 14.f * K, Color::DarkOutline());
				Square(Top + 2, L, 10.f * K, Color::RedInk());
				for (int32 c = 0; c < 4; ++c)
				{
					const FVector2f Corner = L + FVector2f((c & 1) ? 7.f : -7.f, (c & 2) ? 7.f : -7.f) * K;
					Square(Top + 3, Corner, 6.f * K, Color::DarkOutline());
					Square(Top + 4, Corner, 3.f * K, Color::Gold());
				}
				Mark = 16.f * K;
				break;
			}
			if (!T.bLabel || !Args || !Cull || Used.Contains(T.Name))
			{
				continue;
			}
			Used.Add(T.Name);
			TSharedPtr<SPixelText>& Label = TownLabels.FindOrAdd(T.Name);
			if (!Label.IsValid())
			{
				Label = SNew(SPixelText).Text(T.Name).Scale(2.f).Color(Color::Ink());
			}
			const FVector2f LabelSize = FVector2f(Label->ComputeDesiredSize(1.f));
			const FVector2f At = L + FVector2f(Mark * 0.5f + 4.f, -LabelSize.Y * 0.5f);
			FSlateDrawElement::MakeBox(Out, Top + 5, Geo.ToPaintGeometry(LabelSize + FVector2f(6.f, 2.f), FSlateLayoutTransform(At - FVector2f(3.f, 1.f))), White,
				ESlateDrawEffect::None, FLinearColor(0.03f, 0.018f, 0.008f, 0.62f));
			Label->OnPaint(*Args, Geo.MakeChild(LabelSize, FSlateLayoutTransform(At)), *Cull, Out, Top + 6, FWidgetStyle(), true);
		}
	}

	// The player's ship (OceanSailing.cpp).
	OceanSailing::PaintChartShip(O, Geo, Out, Top + 6, [&](double X, double Y) { return ToLocal(X, Y); }, bBigChart ? 1.3f : 1.f);
	if (bBigChart && C.bValid && C.Layer != 0 && Args && Cull)
	{
		PaintLegend(Geo, Out, Top + 6, *Args, *Cull);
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
		FSlateDrawElement::MakeLines(Out, Top + 8, Geo.ToPaintGeometry(), Arrow, ESlateDrawEffect::None, Color::DarkOutline(), false, 5.f);
		// (Filled in with lines from the tip.)
		for (float T = 0.f; T <= 1.f; T += 0.125f)
		{
			const FVector2f Back = T < 0.5f ? FMath::Lerp(Left, Notch, T * 2.f) : FMath::Lerp(Notch, Right, T * 2.f - 1.f);
			TArray<FVector2f> Fill = { Tip, Back };
			FSlateDrawElement::MakeLines(Out, Top + 9, Geo.ToPaintGeometry(), Fill, ESlateDrawEffect::None, Color::RedInk(), false, 2.f);
		}
	}

	// North, at the top of the corner map.
	if (!bBigChart)
	{
		const FVector2f N(Size.X * 0.5f, 3.f);
		TArray<FVector2f> Tick = { N, N + FVector2f(0.f, 10.f) };
		FSlateDrawElement::MakeLines(Out, Top + 3, Geo.ToPaintGeometry(), Tick, ESlateDrawEffect::None, Color::Gold(), false, 3.f);
	}
	return Top + 10;
}

// ----------------------------------------------------------------------------------------------------
// The other layers (OceanPlantMap.h)
// ----------------------------------------------------------------------------------------------------

void UOceanWorldMap::UpdateLayer(AProceduralOceanWorld& World)
{
	APlayerController* PC = GetOwningPlayer();
	// L, while the big chart is up (not while typing in the command box).
	bool bTyping = false;
	if (FSlateApplication::IsInitialized())
	{
		const TSharedPtr<SWidget> Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		bTyping = Focus.IsValid() && Focus->GetType().ToString().Contains(TEXT("EditableText"));
	}
	if (PC && IsBigShown() && !bTyping && PC->WasInputKeyJustPressed(EKeys::L))
	{
		BigLayer = uint8((BigLayer + 1) % uint8(EOceanMapLayer::Count));
		HoverText.Reset();
		HoverTextAt = FVector2D(1e30, 1e30);
	}
	// What grows where the mouse points (worked out off the game thread).
	if (bHoverBusy && HoverTask.IsCompleted())
	{
		HoverText = HoverTask.GetResult();
		bHoverBusy = false;
	}
	const TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> Gen = World.GetGeneratorShared();
	if (BigLayer == 0 || !bHover || !bHoverBig || bHoverBusy || !Gen.IsValid() || FVector2D::Distance(HoverAt, HoverTextAt) < 200.0)
	{
		return;
	}
	HoverTextAt = HoverAt;
	bHoverBusy = true;
	HoverTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Gen, At = HoverAt]() { return OceanPlantMap::Describe(*Gen, At.X, At.Y); },
		UE::Tasks::ETaskPriority::BackgroundNormal);
}

int32 UOceanWorldMap::PaintLegend(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer, const FPaintArgs& Args, const FSlateRect& Cull) const
{
	using namespace OceanPixelUI;
	const EOceanMapLayer Shown = EOceanMapLayer(Charts[1].Layer);
	TArray<TPair<FColor, FString>> Key;
	OceanPlantMap::Legend(Shown, Key);
	if (LegendFor != Charts[1].Layer || LegendLabels.Num() != Key.Num())
	{
		LegendLabels.Reset();
		for (const TPair<FColor, FString>& K : Key)
		{
			LegendLabels.Add(SNew(SPixelText).Text(K.Value).Scale(2.f).Color(Color::Bone()));
		}
		LegendFor = Charts[1].Layer;
	}
	const FSlateBrush* White = FCoreStyle::Get().GetBrush("GenericWhiteBox");
	const float Row = 20.f, Swatch = 14.f;
	float Widest = 0.f;
	for (const TSharedPtr<SPixelText>& L : LegendLabels)
	{
		Widest = FMath::Max(Widest, float(L->ComputeDesiredSize(1.f).X));
	}
	const FVector2f Size = FVector2f(Geo.GetLocalSize());
	const FVector2f Box(Swatch + Widest + 24.f, Row * Key.Num() + 12.f);
	const FVector2f From(8.f, FMath::Max(8.f, Size.Y - Box.Y - 8.f));
	FSlateDrawElement::MakeBox(Out, Layer, Geo.ToPaintGeometry(Box, FSlateLayoutTransform(From)), White, ESlateDrawEffect::None,
		FLinearColor(0.02f, 0.012f, 0.006f, 0.78f));
	for (int32 i = 0; i < Key.Num(); ++i)
	{
		const FVector2f At = From + FVector2f(8.f, 6.f + Row * i);
		FSlateDrawElement::MakeBox(Out, Layer + 1, Geo.ToPaintGeometry(FVector2f(Swatch, Swatch), FSlateLayoutTransform(At + FVector2f(0.f, 2.f))), White,
			ESlateDrawEffect::None, FLinearColor::FromSRGBColor(Key[i].Key));
		const FVector2f TextSize = FVector2f(LegendLabels[i]->ComputeDesiredSize(1.f));
		LegendLabels[i]->OnPaint(Args, Geo.MakeChild(TextSize, FSlateLayoutTransform(At + FVector2f(Swatch + 8.f, 0.f))), Cull, Out, Layer + 1, FWidgetStyle(), true);
	}
	return Layer + 2;
}

// ----------------------------------------------------------------------------------------------------
// Teleporting from the charts (admins)
// ----------------------------------------------------------------------------------------------------

FVector2D UOceanWorldMap::ChartToWorld(bool bBigChart, const FVector2f& Local, const FVector2f& Size) const
{
	const double ViewW = bBigChart ? BigWidthCm() : OceanMap::MiniKm * 100000.0;
	const double CmPerUnit = ViewW / FMath::Max(double(Size.X), 1.0);
	const FVector2D P = bBigChart ? BigCenter() : FVector2D(PlayerLoc.X, PlayerLoc.Y);
	return FVector2D(P.X - (Local.Y - Size.Y * 0.5) * CmPerUnit, P.Y + (Local.X - Size.X * 0.5) * CmPerUnit);
}

FVector2f UOceanWorldMap::WorldToChart(bool bBigChart, const FVector2D& At, const FVector2f& Size) const
{
	const double ViewW = bBigChart ? BigWidthCm() : OceanMap::MiniKm * 100000.0;
	const double CmPerUnit = ViewW / FMath::Max(double(Size.X), 1.0);
	const FVector2D P = bBigChart ? BigCenter() : FVector2D(PlayerLoc.X, PlayerLoc.Y);
	return FVector2f(float(Size.X * 0.5 + (At.Y - P.Y) / CmPerUnit), float(Size.Y * 0.5 - (At.X - P.X) / CmPerUnit));
}

void UOceanWorldMap::OnChartHover(bool bBigChart, const FVector2f& Local, const FVector2f& Size, bool bOver)
{
	bHover = bOver && bPointer;
	bHoverBig = bBigChart;
	HoverLocal = Local;
	if (bHover)
	{
		HoverAt = ChartToWorld(bBigChart, Local, Size);
	}
}

bool UOceanWorldMap::OnChartClicked(bool bBigChart, const FVector2f& Local, const FVector2f& Size, bool bRightButton)
{
	AProceduralOceanWorld* O = OceanWorld.Get();
	if (!O || !O->GetGenerator() || !bPointer)
	{
		return false;
	}
	if (bRightButton)
	{
		bMarked = false;
		return true;
	}
	const FVector2D At = ChartToWorld(bBigChart, Local, Size);
	// The corner chart (Alt held): straight there.
	if (!bBigChart)
	{
		TeleportTo(At);
		return true;
	}
	// The big chart: a click on the mark goes there; anywhere else marks the spot.
	if (bMarked && (WorldToChart(true, MarkAt, Size) - Local).Size() < 16.f)
	{
		TeleportTo(MarkAt);
		return true;
	}
	bMarked = true;
	MarkAt = At;
	if (!O->IsAdmin())
	{
		TeleportTo(At); // (says why it can't)
	}
	return true;
}

void UOceanWorldMap::TeleportTo(const FVector2D& At)
{
	AProceduralOceanWorld* O = OceanWorld.Get();
	if (!O || !O->GetGenerator())
	{
		return;
	}
	if (!O->IsAdmin())
	{
		O->ShowMessage(O->IsAdminWorld() ? FString::Printf(TEXT("Only this voyage's admins can teleport, and %s isn't one of them."), *O->GetPlayerName())
			: FString(TEXT("Teleporting is for admins: turn on Admin Rights in Captain's Orders (The Ship).")), EOceanMessage::Warning, 5.f);
		return;
	}
	const FString Where = O->GetGenerator()->FormatLatLong(At.X, At.Y);
	O->TeleportPlayer(FVector(At.X, At.Y, 0.0), true);
	O->ShowMessage(TEXT("Teleported to ") + Where, EOceanMessage::Good, 4.f);
	bMarked = false;
	bHover = false;
	SetBig(false);
}

void UOceanWorldMap::UpdatePointer()
{
	AProceduralOceanWorld* O = OceanWorld.Get();
	APlayerController* PC = GetOwningPlayer();
	if (!O || !PC)
	{
		return;
	}
	// The menu has the mouse while it is up (and gives it back to the game when it closes).
	const UOceanWorldMenu* Menu = O->GetMenu();
	if (Menu && Menu->IsOpen())
	{
		bPointer = false;
		bHover = false;
		return;
	}
	// Typing (the command box): the keyboard and the mouse are left to it.
	if (FSlateApplication::IsInitialized())
	{
		const TSharedPtr<SWidget> Focus = FSlateApplication::Get().GetKeyboardFocusedWidget();
		if (Focus.IsValid() && Focus->GetType().ToString().Contains(TEXT("EditableText")))
		{
			return;
		}
	}
	bAltHeld = PC->IsInputKeyDown(EKeys::LeftAlt) || PC->IsInputKeyDown(EKeys::RightAlt);
	const bool bWant = IsBigShown() || (IsMiniShown() && bAltHeld);
	if (bWant && (!bPointer || !PC->ShouldShowMouseCursor()))
	{
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		PC->SetInputMode(Mode);
		PC->SetShowMouseCursor(true);
	}
	else if (!bWant && bPointer)
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->SetShowMouseCursor(false);
		bHover = false;
	}
	bPointer = bWant;
}
