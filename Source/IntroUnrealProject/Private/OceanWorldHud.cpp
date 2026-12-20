#include "OceanWorldHud.h"

#include "OceanPixelUI.h"
#include "ProceduralOceanWorld.h"
#include "OceanWorldDebugOverlay.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SBoxPanel.h"

namespace OceanHud
{
	constexpr int32 MaxMessages = 4;
	constexpr double FadeSeconds = 0.5;
}

TSharedRef<SWidget> UOceanWorldHud::RebuildWidget()
{
	// Top middle of the screen; while the captain's log is up (on the right), the middle of what is left of it.
	// (While the log is up its weather board fills the top left, so the scrolls drop to the bottom.)
	return SNew(SBox)
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		.Padding(FMargin(0.f, 56.f, 0.f, 40.f))
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(0.54f).HAlign(HAlign_Center)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().FillHeight(1.f)
				[
					SNew(SSpacer).Visibility_Lambda([]() { return UOceanWorldDebugOverlay::IsAnyShown() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SAssignNew(List, SVerticalBox)
				]
			]
			+ SHorizontalBox::Slot().FillWidth(0.46f)
			[
				SNew(SSpacer).Visibility_Lambda([]() { return UOceanWorldDebugOverlay::IsAnyShown() ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
			]
		];
}

void UOceanWorldHud::ReleaseSlateResources(bool bReleaseChildren)
{
	Super::ReleaseSlateResources(bReleaseChildren);
	List.Reset();
	for (FMessage& M : Messages)
	{
		M.Text.Reset();
		M.Widget.Reset();
	}
}

TSharedRef<SWidget> UOceanWorldHud::MakeMessageWidget(const FString& Text, EOceanMessage Kind, TSharedPtr<SPixelText>& OutText) const
{
	using namespace OceanPixelUI;
	EIcon Icon = EIcon::Anchor;
	FLinearColor Ink = Color::Ink();
	float TextScale = 3.f;
	switch (Kind)
	{
	case EOceanMessage::Good: Icon = EIcon::Coin; Ink = Color::GreenInk(); break;
	case EOceanMessage::Warning: Icon = EIcon::XMark; Ink = Color::Srgb(246, 178, 92); break;
	case EOceanMessage::Danger: Icon = EIcon::Skull; Ink = Color::RedInk(); TextScale = 4.f; break;
	default: break;
	}
	return SNew(SBox)
		.HAlign(HAlign_Center)
		.Padding(FMargin(0.f, 3.f))
		[
			SNew(SPixelFrame)
			.Frame(EFrame::Scroll)
			.Scale(3.f)
			.Padding(FMargin(4.f, 3.f))
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 16.f, 0.f)
				[
					SNew(SPixelIcon).Icon(Icon).Scale(3.f)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SAssignNew(OutText, SPixelText).Text(Text).Scale(TextScale).Color(Ink).WrapWidth(760.f)
				]
			]
		];
}

void UOceanWorldHud::RebuildList()
{
	if (!List.IsValid())
	{
		return;
	}
	List->ClearChildren();
	for (const FMessage& M : Messages)
	{
		if (M.Widget.IsValid())
		{
			List->AddSlot().AutoHeight().HAlign(HAlign_Center)[M.Widget.ToSharedRef()];
		}
	}
}

void UOceanWorldHud::Show(const FString& Text, EOceanMessage Kind, float Seconds, int32 Key)
{
	if (!IsInViewport())
	{
		AddToViewport(40); // under the debug screen and the menu
		SetVisibility(ESlateVisibility::HitTestInvisible);
	}
	TakeWidget(); // make sure the list exists
	// (Something sent every frame, like the quicksand warning, stays up a moment between frames.)
	const double Until = FPlatformTime::Seconds() + FMath::Max(double(Seconds), 0.25) + OceanHud::FadeSeconds;
	if (Key != -1)
	{
		for (FMessage& M : Messages)
		{
			if (M.Key == Key && M.Kind == Kind && M.Text.IsValid())
			{
				M.Text->SetText(Text);
				M.Until = Until;
				if (M.Widget.IsValid())
				{
					M.Widget->SetRenderOpacity(1.f);
				}
				return;
			}
		}
		Messages.RemoveAll([Key](const FMessage& M) { return M.Key == Key; });
	}
	FMessage& M = Messages.AddDefaulted_GetRef();
	M.Key = Key;
	M.Kind = Kind;
	M.Until = Until;
	M.Widget = MakeMessageWidget(Text, Kind, M.Text);
	while (Messages.Num() > OceanHud::MaxMessages)
	{
		Messages.RemoveAt(0);
	}
	RebuildList();
}

void UOceanWorldHud::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	const double Now = FPlatformTime::Seconds();
	const int32 Before = Messages.Num();
	Messages.RemoveAll([Now](const FMessage& M) { return M.Until <= Now; });
	for (FMessage& M : Messages)
	{
		if (M.Widget.IsValid())
		{
			M.Widget->SetRenderOpacity(float(FMath::Clamp((M.Until - Now) / OceanHud::FadeSeconds, 0.0, 1.0)));
		}
	}
	if (Messages.Num() != Before)
	{
		RebuildList();
	}
}
