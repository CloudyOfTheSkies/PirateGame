#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "OceanWorldDebugOverlay.generated.h"

class AProceduralOceanWorld;
class SPixelText;
class SPixelIcon;

/**
 * The F12 debug screen, a ship's log in the pirate pixel-art style: frames per second with a frame-time graph, where
 * you are (coordinates, height, which way you face), your saved waypoints and what the computer is, and beside it a
 * second board with the weather (a wind rose, the wind, temperature, clouds, what comes next, the time of day) and
 * the biome you are in. It is see-through and lets every click and key through to the game, so you can keep playing
 * while it is up.
 */
UCLASS()
class INTROUNREALPROJECT_API UOceanWorldDebugOverlay : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetOceanWorld(AProceduralOceanWorld* InWorld) { OceanWorld = InWorld; }

	/** Show or hide (built and added to the screen on first show). */
	void SetShown(bool bShow);
	bool IsShown() const { return bShown; }
	/** Whether the log is up (the message scrolls keep out of its way). */
	static bool IsAnyShown();

	/** A one-line message under the coordinates for a few seconds ("Waypoint 3 saved"). */
	void Flash(const FString& Message);

	/** Compass name (N, NE, E ...) for a yaw in degrees (yaw 0 = +X = north, 90 = +Y = east). */
	static FString CompassName(double YawDegrees);

	/** The last frames' times (ms), oldest first from GetFrameHead(). */
	const TArray<float>& GetFrameMs() const { return FrameMs; }
	int32 GetFrameHead() const { return FrameHead; }

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	void Refresh();
	void RefreshWeatherAndBiome(const FVector& Loc, bool bHasPlayer);
	static FString DescribeComputer();

	TWeakObjectPtr<AProceduralOceanWorld> OceanWorld;
	bool bShown = false;

	TSharedPtr<SPixelText> FpsText;
	TSharedPtr<SPixelText> PositionText;
	TSharedPtr<SPixelText> WaypointText;
	TSharedPtr<SPixelText> WorldText;
	TSharedPtr<SPixelText> SpecsText;
	TSharedPtr<SPixelText> WeatherText;
	TSharedPtr<SPixelText> BiomeText;
	TSharedPtr<SPixelIcon> WeatherIcon;

	static constexpr int32 GraphFrames = 200;
	TArray<float> FrameMs;
	int32 FrameHead = 0;

	double LastRefresh = 0.0;
	double FlashUntil = 0.0;
	FString FlashMessage;
	FString ComputerText;
};
