#pragma once

#include "CoreMinimal.h"
#include "Framework/SlateDelegates.h"
#include "Framework/Text/TextLayout.h"
#include "Input/Reply.h"
#include "Styling/SlateTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

class SButton;

/**
 * The pirate pixel-art look of the ocean world's screens: a pixel font, wooden frames with gold corners round
 * parchment, wooden plank buttons, rope, and a few icons (skull and crossbones, anchor, a red X, a gold coin).
 * Everything is drawn from textures made in code, in fine pixels: one art pixel per screen pixel (two on a 4K
 * screen), so the pixels stay square and crisp at any screen size. A Scale says how big something is (in the
 * chunky pixels of the first design); the art is drawn at that size with Res(Scale) times as many pixels.
 */
namespace OceanPixelUI
{
	enum class EFrame : uint8
	{
		Panel,        // a wooden frame with gold corners round parchment (the menu)
		Log,          // the same frame round a dark, see-through board (the debug screen)
		Plank,        // a wooden button
		PlankHover,   // ... the mouse over it (gold edge)
		PlankPressed, // ... pressed in
		Scroll,       // a strip of parchment with rolled ends (messages)
		Count
	};

	enum class EIcon : uint8
	{
		Skull,  // skull and crossbones
		Anchor,
		XMark,  // X marks the spot
		Coin,
		Sun,
		Moon,   // a crescent
		Cloud,  // a puffy cloud
		Palm,   // a palm tree on a sandy mound
		Count
	};

	/** The palette. */
	namespace Color
	{
		inline FLinearColor Srgb(uint8 R, uint8 G, uint8 B, uint8 A = 255) { return FLinearColor::FromSRGBColor(FColor(R, G, B, A)); }
		inline FLinearColor Ink() { return Srgb(58, 32, 14); }        // dark brown ink on parchment
		inline FLinearColor FadedInk() { return Srgb(110, 78, 46); }
		inline FLinearColor RedInk() { return Srgb(150, 30, 22); }
		inline FLinearColor GreenInk() { return Srgb(36, 96, 40); }
		inline FLinearColor Gold() { return Srgb(250, 200, 64); }
		inline FLinearColor DarkOutline() { return Srgb(30, 16, 8); }
		inline FLinearColor Bone() { return Srgb(250, 236, 200); }   // light text on wood and on the dark board
		inline FLinearColor Sand() { return Srgb(214, 190, 140); }
		inline FLinearColor Shadow() { return FLinearColor(0.f, 0.f, 0.f, 0.55f); }
	}

	/**
	 * Slate units per chunky pixel of the design for art drawn Scale times its size (at a 1080-line screen): always a
	 * whole number of fine pixels.
	 */
	INTROUNREALPROJECT_API float Unit(float Scale);

	/** Slate units per fine pixel (one screen pixel, or two on a 4K screen). */
	INTROUNREALPROJECT_API float FinePx();

	/** Fine pixels per chunky pixel of the design at Scale: how much more detailed the art is drawn. */
	INTROUNREALPROJECT_API int32 Res(float Scale);

	/** Every pixel widget tells this the scale it is painted at (the screen's DPI scale), which Unit() works from. */
	void NoteGeometryScale(float Scale);

	/** Draws a frame and its fill over the whole of Geometry (FillTint tints the fill, e.g. green-painted planks). */
	void PaintFrame(EFrame Frame, const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale, const FLinearColor& FillTint = FLinearColor::White);

	/** How thick a frame's border is, in art pixels (left, top, right, bottom). */
	FMargin FrameBorder(EFrame Frame);

	/** Size of an icon in art pixels. */
	FIntPoint IconSize(EIcon Icon);
	void PaintIcon(EIcon Icon, const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale, const FVector2f& TopLeft, const FLinearColor& Tint = FLinearColor::White);

	/** A twisted-rope line across the whole width of Geometry. */
	void PaintRope(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale);

	/** A button style that draws nothing (the pixel button paints its own planks). */
	INTROUNREALPROJECT_API const FButtonStyle& InvisibleButtonStyle();

	/** Wooden scroll bar for lists. */
	INTROUNREALPROJECT_API const FScrollBarStyle& ScrollBarStyle();
}

/** Text in the pixel font. Plain ASCII; '\n' starts a new line; long lines wrap at WrapWidth (Slate units) if set. */
class INTROUNREALPROJECT_API SPixelText : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SPixelText)
		: _Scale(2.f)
		, _Color(FLinearColor::White)
		, _ShadowColor(FLinearColor::Transparent)
		, _OutlineColor(FLinearColor::Transparent)
		, _Justification(ETextJustify::Left)
		, _WrapWidth(0.f)
		, _Mono(false)
	{}
		SLATE_ARGUMENT(FString, Text)
		/** Size: 2 = body text (14-pixel capitals at 1080 lines), 3 = big labels, 4 = titles. Bigger text gets finer pixels. */
		SLATE_ARGUMENT(float, Scale)
		SLATE_ATTRIBUTE(FLinearColor, Color)
		/** A pixel or two down and right (transparent = none). */
		SLATE_ARGUMENT(FLinearColor, ShadowColor)
		/** A pixel or two all round (transparent = none); outlined text is also shaded light to dark like metal. */
		SLATE_ARGUMENT(FLinearColor, OutlineColor)
		SLATE_ARGUMENT(ETextJustify::Type, Justification)
		SLATE_ARGUMENT(float, WrapWidth)
		/** Every character the same width (for columns of numbers). */
		SLATE_ARGUMENT(bool, Mono)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	void SetText(const FString& InText);
	void SetText(const FText& InText) { SetText(InText.ToString()); }
	const FString& GetText() const { return Text; }
	void SetColor(const FLinearColor& InColor);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;

private:
	struct FLine
	{
		int32 Start = 0;
		int32 Len = 0;
		int32 Width = 0; // text pixels
	};
	// R: text pixels per pixel of the font's design (the font is drawn 1 to 4 times finer).
	void Layout(int32 R, int32 WrapPx, TArray<FLine>& Out) const;
	int32 Advance(TCHAR C, int32 R) const;
	int32 Margin(int32 R) const; // text pixels of outline / shadow round the text

	FString Text;
	float Scale = 2.f;
	TAttribute<FLinearColor> Color;
	FLinearColor ShadowColor = FLinearColor::Transparent;
	FLinearColor OutlineColor = FLinearColor::Transparent;
	ETextJustify::Type Justification = ETextJustify::Left;
	float WrapWidth = 0.f;
	bool bMono = false;
};

/** A pixel-art frame with its content inside (padding in art pixels, on top of the frame's own border). */
class INTROUNREALPROJECT_API SPixelFrame : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPixelFrame)
		: _Frame(OceanPixelUI::EFrame::Panel)
		, _Scale(3.f)
		, _FillTint(FLinearColor::White)
		, _Padding(FMargin(4.f))
	{}
		SLATE_ARGUMENT(OceanPixelUI::EFrame, Frame)
		SLATE_ARGUMENT(float, Scale)
		SLATE_ARGUMENT(FLinearColor, FillTint)
		SLATE_ARGUMENT(FMargin, Padding)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	FMargin GetPadding() const;

	OceanPixelUI::EFrame Frame = OceanPixelUI::EFrame::Panel;
	float Scale = 3.f;
	FLinearColor FillTint = FLinearColor::White;
	FMargin Padding;
};

/** A wooden plank button: lighter with a gold edge under the mouse, pressed in when clicked. */
class INTROUNREALPROJECT_API SPixelButton : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPixelButton)
		: _Scale(3.f)
		, _Tint(FLinearColor::White)
		, _Padding(FMargin(6.f, 3.f))
	{}
		SLATE_ARGUMENT(float, Scale)
		/** Paint on the planks (white = bare wood). */
		SLATE_ARGUMENT(FLinearColor, Tint)
		/** Art pixels between the frame and the content. */
		SLATE_ARGUMENT(FMargin, Padding)
		SLATE_EVENT(FOnClicked, OnClicked)
		SLATE_DEFAULT_SLOT(FArguments, Content)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	bool IsButtonHovered() const;
	bool IsButtonPressed() const;

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;

private:
	FMargin GetContentPadding() const;

	TSharedPtr<SButton> Button;
	float Scale = 3.f;
	FLinearColor Tint = FLinearColor::White;
	FMargin Padding;
};

/** One of the pixel icons. */
class INTROUNREALPROJECT_API SPixelIcon : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SPixelIcon)
		: _Icon(OceanPixelUI::EIcon::Skull)
		, _Scale(3.f)
	{}
		SLATE_ARGUMENT(OceanPixelUI::EIcon, Icon)
		SLATE_ARGUMENT(float, Scale)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs) { Icon = InArgs._Icon; Scale = InArgs._Scale; }
	void SetIcon(OceanPixelUI::EIcon InIcon);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;

private:
	OceanPixelUI::EIcon Icon = OceanPixelUI::EIcon::Skull;
	float Scale = 3.f;
};

/** A twisted rope running across the width it is given. */
class INTROUNREALPROJECT_API SPixelRope : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SPixelRope) : _Scale(2.f) {}
		SLATE_ARGUMENT(float, Scale)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs) { Scale = InArgs._Scale; }

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;

private:
	float Scale = 2.f;
};
