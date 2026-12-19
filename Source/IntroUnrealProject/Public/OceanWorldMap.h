#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Styling/SlateBrush.h"
#include "Tasks/Task.h"
#include "OceanWorldMap.generated.h"

class AProceduralOceanWorld;
class FProcWorldGenerator;
class SPixelText;
class UTexture2D;

/**
 * The map: a small chart of the waters round the player in the top right corner, and (M) a big one over most of the
 * screen (80 percent of its width and height) that zooms from a couple of kilometres across to the whole world. Both
 * are drawn from the world itself in chunky pixels, north up, in a wooden frame like the menus: the sea darker the
 * deeper it is, sand, meadows, woods, rock and snow, inked coasts and hill shading. On them: the player (an arrow), the
 * saved spots, the start (an anchor), the treasure already dug up (red X), the equator (red) and the edges of the band
 * of treasure islands round it (gold).
 */
UCLASS()
class INTROUNREALPROJECT_API UOceanWorldMap : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetOceanWorld(AProceduralOceanWorld* InWorld) { OceanWorld = InWorld; }

	/** The big map (true) or the corner one. */
	void SetBig(bool bInBig);
	bool IsBig() const { return bBig; }

	/** Zooms the big map in (negative steps) or out. */
	void Zoom(int32 Steps);
	/** 0 (1.5 km across) .. NumZoomLevels() - 1 (a whole Earth-sized world). */
	void SetZoomLevel(int32 Level);
	static int32 NumZoomLevels();

	/** Paints the corner chart or the big one over Geometry (the chart widgets call this). */
	int32 PaintChart(bool bBigChart, const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, const FPaintArgs* Args = nullptr,
		const FSlateRect* Cull = nullptr) const;

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	/** A settlement on a chart: where (cm), its tier, its name, and whether its name is written by it. */
	struct FChartTown
	{
		FVector2D At = FVector2D::ZeroVector;
		uint8 Tier = 0;
		bool bLabel = false;
		FString Name;
	};
	/** A chart's pixels, worked out on a worker thread. Row 0 is the north edge. */
	struct FChartPixels
	{
		TArray<FColor> Pixels;
		int32 W = 0, H = 0;
		FVector2D Center = FVector2D::ZeroVector; // cm
		double CmPerPx = 1.0;
		TArray<FChartTown> Towns;
	};
	struct FChart
	{
		// What is shown.
		bool bValid = false;
		FVector2D Center = FVector2D::ZeroVector;
		double CmPerPx = 1.0;
		int32 W = 0, H = 0;
		mutable FSlateBrush Brush;
		TArray<FChartTown> Towns;
		// What is being drawn.
		bool bBusy = false;
		UE::Tasks::TTask<TSharedPtr<FChartPixels>> Task;
		double BusyCmPerPx = 0.0;
	};
	static TSharedPtr<FChartPixels> DrawPixels(TSharedPtr<FProcWorldGenerator, ESPMode::ThreadSafe> Gen, FVector2D Center, double CmPerPx, int32 W, int32 H,
		bool bBigChart);
	/** The settlements' names written on the big chart (one text each, kept while it is shown). */
	mutable TMap<FString, TSharedPtr<SPixelText>> TownLabels;
	/** Starts drawing a chart again when the player has moved too near its edge, or it is at another zoom. */
	void KeepChart(int32 Index, const FVector& Player, double ViewWidthCm, int32 ViewW, int32 ViewH, double Spare);
	/** The big map's width (cm) at the zoom it is at, and where its middle is (the player, or the middle of the world
	 * when it shows all of it). */
	double BigWidthCm() const;
	FVector2D BigCenter() const;
	/** The big map is zoomed right out, to all of a world that has edges. */
	bool ShowsWholeWorld() const;
	bool IsMiniShown() const;
	bool IsBigShown() const;

	TWeakObjectPtr<AProceduralOceanWorld> OceanWorld;
	bool bBig = false;
	int32 ZoomLevel = 3;
	FChart Charts[2]; // the corner one, the big one
	UPROPERTY(Transient)
	TArray<TObjectPtr<UTexture2D>> Textures;
	FVector PlayerLoc = FVector::ZeroVector;
	float PlayerYaw = 0.f;
	bool bHasPlayer = false;
	/** Height / width of the big chart as last painted. */
	mutable float BigAspect = 0.55f;

	TSharedPtr<SPixelText> MiniText;
	TSharedPtr<SPixelText> BigInfo;
	FString LastMiniText, LastBigInfo;
};
