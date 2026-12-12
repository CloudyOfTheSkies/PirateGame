#pragma once

#include "CoreMinimal.h"

/**
 * The lettering at the top of the menus: heavy Roman capitals with wedge serifs, drawn from shapes rather than from
 * the 5 x 7 text font, which is far too coarse to be blown up to that size.
 */
namespace OceanTitleArt
{
	enum class EStyle : uint8
	{
		Gold, // carved gold with a dark outline, standing out from the page (the title)
		Ink   // flat red ink (the line under it)
	};

	struct FArt
	{
		int32 W = 0, H = 0;
		TArray<FColor> Pixels;
	};

	/**
	 * Draws one line of text. Lower case comes out as small capitals; anything but A-Z, - ' and ! is left as a space.
	 * K: pixels per pixel of the text font at the same Scale (OceanPixelUI::Res), so it takes up the same room.
	 */
	FArt Draw(const FString& Text, int32 K, EStyle Style);
}
