#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "OceanWorldHud.generated.h"

class SPixelText;
class SVerticalBox;
class SWidget;

/** What kind of message: sets its ink colour and icon. */
enum class EOceanMessage : uint8
{
	Info,    // brown ink, an anchor
	Good,    // green ink, a gold coin
	Warning, // amber ink, a red X
	Danger,  // big red ink, skull and crossbones
};

/**
 * Messages for the player on strips of parchment at the top of the screen (waypoint saved, quicksand, the keys at the
 * start), in the pirate pixel-art style. They let every click and key through to the game.
 */
UCLASS()
class INTROUNREALPROJECT_API UOceanWorldHud : public UUserWidget
{
	GENERATED_BODY()

public:
	/**
	 * Shows Text for Seconds (fading out over the last half second). A message with the same Key (other than -1) replaces
	 * the one before it in place, so something repeated every frame just stays up and changes.
	 */
	void Show(const FString& Text, EOceanMessage Kind, float Seconds, int32 Key);

protected:
	virtual TSharedRef<SWidget> RebuildWidget() override;
	virtual void ReleaseSlateResources(bool bReleaseChildren) override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;

private:
	struct FMessage
	{
		int32 Key = -1;
		EOceanMessage Kind = EOceanMessage::Info;
		double Until = 0.0;
		TSharedPtr<SPixelText> Text;
		TSharedPtr<SWidget> Widget;
	};
	TSharedRef<SWidget> MakeMessageWidget(const FString& Text, EOceanMessage Kind, TSharedPtr<SPixelText>& OutText) const;
	void RebuildList();

	TArray<FMessage> Messages;
	TSharedPtr<SVerticalBox> List;
};
