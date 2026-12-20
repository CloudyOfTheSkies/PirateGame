#pragma once

#include "CoreMinimal.h"
#include "Fonts/SlateFontInfo.h"
#include "Framework/SlateDelegates.h"
#include "Framework/Text/TextLayout.h"
#include "Input/Reply.h"
#include "Layout/Children.h"
#include "Styling/SlateTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/SPanel.h"

class SButton;
class SPixelText;

/**
 * The look of the ocean world's screens: a captain's cabin. Dark varnished planks framed in rope with brass corner
 * brackets, brass plaques for buttons, and smooth lettering (a book serif; carved gold for titles). Everything is drawn
 * from textures made in code at the resolution it is shown, so it stays sharp at any screen size.
 *
 * (The names still say "Pixel": the screens were pixel art once, and every screen builds on these widgets.) A Scale
 * says how big something is, in the units of the first design: 2 = small text, 4 = body text, 7 = a title.
 */
namespace OceanPixelUI
{
	enum class EFrame : uint8
	{
		Panel,        // varnished planks framed in rope, brass brackets at the corners (menus, the map)
		Log,          // a darker see-through board with a thin brass rim (the debug screen, the command box)
		Plank,        // a brass plaque (a button)
		PlankHover,   // ... polished, the mouse over it
		PlankPressed, // ... pressed in
		Scroll,       // a dark wooden nameplate with brass screws at its ends (messages)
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

	/** The palette. "Ink" is the writing on the boards (light on the dark wood). */
	namespace Color
	{
		inline FLinearColor Srgb(uint8 R, uint8 G, uint8 B, uint8 A = 255) { return FLinearColor::FromSRGBColor(FColor(R, G, B, A)); }
		inline FLinearColor Ink() { return Srgb(240, 226, 196); }      // cream writing on the dark wood
		inline FLinearColor FadedInk() { return Srgb(188, 168, 132); }
		inline FLinearColor RedInk() { return Srgb(236, 116, 86); }    // a lantern's red-orange
		inline FLinearColor GreenInk() { return Srgb(146, 212, 124); }
		inline FLinearColor Gold() { return Srgb(250, 200, 72); }
		inline FLinearColor DarkOutline() { return Srgb(26, 14, 6); }
		inline FLinearColor Bone() { return Srgb(250, 238, 210); }     // light text
		inline FLinearColor Sand() { return Srgb(214, 190, 140); }
		inline FLinearColor Shadow() { return FLinearColor(0.f, 0.f, 0.f, 0.55f); }
		/** Letters cut into a brass plaque, and the light catching their lower edge. */
		inline FLinearColor Engraved() { return Srgb(52, 30, 10); }
		inline FLinearColor EngravedLight() { return Srgb(255, 240, 186, 150); }
	}

	/**
	 * Slate units per unit of the first design for something drawn Scale times its size (at a 1080-line screen): a
	 * whole number of screen pixels, so frames and icons line up with the screen.
	 */
	INTROUNREALPROJECT_API float Unit(float Scale);

	/** Slate units per screen pixel (two on a 4K screen). */
	INTROUNREALPROJECT_API float FinePx();

	/** Screen pixels per design unit at Scale: how much detail the art is drawn with. */
	INTROUNREALPROJECT_API int32 Res(float Scale);

	/** Every widget tells this the scale it is painted at (the screen's DPI scale), which Unit() works from. */
	void NoteGeometryScale(float Scale);

	/**
	 * The lettering: a book serif (Palatino, or Georgia, or else Unreal's own Roboto), bold for headings and buttons, or
	 * a typewriter face for columns of numbers. FontSize: the size text of this Scale is set in.
	 */
	INTROUNREALPROJECT_API FSlateFontInfo Font(float Scale, bool bBold = false, bool bMono = false);
	INTROUNREALPROJECT_API float FontSize(float Scale);

	/** Draws a frame and its fill over the whole of Geometry (FillTint tints the fill, or a plaque's brass). */
	void PaintFrame(EFrame Frame, const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale, const FLinearColor& FillTint = FLinearColor::White);

	/** How thick a frame's border is, in design units (left, top, right, bottom). */
	FMargin FrameBorder(EFrame Frame);

	/** Size of an icon in design units. */
	FIntPoint IconSize(EIcon Icon);
	void PaintIcon(EIcon Icon, const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale, const FVector2f& TopLeft, const FLinearColor& Tint = FLinearColor::White);

	/** A twisted-rope line across the whole width of Geometry. */
	void PaintRope(const FGeometry& Geometry, FSlateWindowElementList& Out, int32 Layer, float Scale);

	/** A button style that draws nothing (the plaque paints itself). */
	INTROUNREALPROJECT_API const FButtonStyle& InvisibleButtonStyle();

	/** A brass scroll bar for lists. */
	INTROUNREALPROJECT_API const FScrollBarStyle& ScrollBarStyle();

	/** The words on a brass plaque: cut into the brass (dark, with the light catching their lower edge). */
	INTROUNREALPROJECT_API TSharedRef<SPixelText> PlaqueLabel(const FString& Text, float Scale, ETextJustify::Type Justify = ETextJustify::Center);

	/** Makes the textures and loads the fonts now (the first menu then opens without a pause). */
	INTROUNREALPROJECT_API void Warm();
}

/** Text on the boards. '\n' starts a new line; long lines wrap at WrapWidth (Slate units) if set. */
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
		, _Bold(false)
	{}
		SLATE_ARGUMENT(FString, Text)
		/** Size: 2 = small text, 3 = notes, 4 = body text, 5 = big labels. */
		SLATE_ARGUMENT(float, Scale)
		SLATE_ATTRIBUTE(FLinearColor, Color)
		/** A little down and right (transparent = none). */
		SLATE_ARGUMENT(FLinearColor, ShadowColor)
		/** All round (transparent = none); outlined text is set bold and lit like metal, lighter at the top. */
		SLATE_ARGUMENT(FLinearColor, OutlineColor)
		SLATE_ARGUMENT(ETextJustify::Type, Justification)
		SLATE_ARGUMENT(float, WrapWidth)
		/** Every character the same width (for columns of numbers). */
		SLATE_ARGUMENT(bool, Mono)
		SLATE_ARGUMENT(bool, Bold)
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
		FString Text;
		float Width = 0.f;
	};
	/** Breaks the text into lines (once per text). */
	void EnsureLayout() const;
	/** Room round the letters for the outline and the shadow (Slate units). */
	float Margin() const;
	float OutlineSize() const;
	float ShadowOffset() const;

	FString Text;
	float Scale = 2.f;
	TAttribute<FLinearColor> Color;
	FLinearColor ShadowColor = FLinearColor::Transparent;
	FLinearColor OutlineColor = FLinearColor::Transparent;
	ETextJustify::Type Justification = ETextJustify::Left;
	float WrapWidth = 0.f;
	bool bMono = false;
	bool bBold = false;
	FSlateFontInfo FontInfo;

	mutable bool bLayoutValid = false;
	mutable TArray<FLine> Lines;
	mutable float LineHeight = 0.f;
	mutable float MaxWidth = 0.f;
};

/** The lettering at the top of a menu: carved gold capitals, or a plain line in light ink (Ink). */
class INTROUNREALPROJECT_API SPixelTitle : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SPixelTitle)
		: _Scale(8.f)
		, _Ink(false)
	{}
		SLATE_ARGUMENT(FString, Text)
		/** As SPixelText's (7 = the menu's title). */
		SLATE_ARGUMENT(float, Scale)
		/** Light ink instead of carved gold. */
		SLATE_ARGUMENT(bool, Ink)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetText(const FString& InText);

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;

private:
	FString Text;
	float Scale = 8.f;
	bool bInk = false;
	FSlateFontInfo FontInfo;
};

/** A frame with its content inside (padding in design units, on top of the frame's own border). */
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

/** A brass plaque button: polished and glowing under the mouse, pressed in when clicked. */
class INTROUNREALPROJECT_API SPixelButton : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPixelButton)
		: _Scale(3.f)
		, _Tint(FLinearColor::White)
		, _Padding(FMargin(6.f, 3.f))
	{}
		SLATE_ARGUMENT(float, Scale)
		/** Tints the brass (white = plain brass). It may change, e.g. to light up the button of the page that is open. */
		SLATE_ATTRIBUTE(FLinearColor, Tint)
		/** Design units between the frame and the content. */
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
	TAttribute<FLinearColor> Tint;
	FMargin Padding;
};

/** One of the icons. */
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

/**
 * The same content built at a few sizes, biggest first: shows the first that fits the height it is given (the last
 * when none does). Each version is laid out at its own height, at the top; the panel asks for the first version's
 * size. ByWidth: the first that fits the width instead (a row of buttons), laid out over the whole of the panel, which
 * asks for the size of the one last shown.
 */
class INTROUNREALPROJECT_API SPixelFit : public SPanel
{
public:
	SLATE_BEGIN_ARGS(SPixelFit) : _ByWidth(false) {}
		SLATE_ARGUMENT(bool, ByWidth)
	SLATE_END_ARGS()

	SPixelFit();
	void Construct(const FArguments& InArgs, const TArray<TSharedRef<SWidget>>& InVersions);

	virtual void OnArrangeChildren(const FGeometry& AllottedGeometry, FArrangedChildren& ArrangedChildren) const override;
	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual FChildren* GetChildren() override { return &Versions; }

private:
	TSlotlessChildren<SWidget> Versions;
	bool bByWidth = false;
	mutable int32 LastPick = 0;
};

/**
 * A slider: a groove cut in the board, brass up to the value, a gold coin to drag. Value is 0..1; clicking or dragging
 * anywhere on it moves the coin there.
 */
class INTROUNREALPROJECT_API SPixelSlider : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SPixelSlider) : _Scale(4.f) {}
		SLATE_ATTRIBUTE(float, Value)
		SLATE_ARGUMENT(TFunction<void(float)>, OnChanged)
		/** Size (the slider is 14 design units tall). */
		SLATE_ARGUMENT(float, Scale)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Cull, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& E) override;
	virtual FReply OnMouseMove(const FGeometry& Geo, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& E) override;
	virtual FCursorReply OnCursorQuery(const FGeometry&, const FPointerEvent&) const override;

private:
	void SetFrom(const FGeometry& Geo, const FPointerEvent& E);

	TAttribute<float> Value;
	TFunction<void(float)> OnChanged;
	float Scale = 4.f;
	bool bDragging = false;
};

/** A square of colour in a little frame, to pick (brass when Selected, lighter under the mouse). */
class INTROUNREALPROJECT_API SPixelSwatch : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SPixelSwatch) : _Scale(3.f) {}
		/** The colour as shown (sRGB values). */
		SLATE_ARGUMENT(FLinearColor, Colour)
		SLATE_ATTRIBUTE(bool, Selected)
		SLATE_ARGUMENT(TFunction<void()>, OnClicked)
		SLATE_ARGUMENT(float, Scale)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Cull, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& E) override;
	virtual FCursorReply OnCursorQuery(const FGeometry&, const FPointerEvent&) const override;

private:
	FLinearColor Colour = FLinearColor::White;
	TAttribute<bool> Selected;
	TFunction<void()> OnClicked;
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
