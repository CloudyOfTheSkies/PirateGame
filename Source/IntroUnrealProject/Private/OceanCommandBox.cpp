#include "OceanCommandBox.h"

#include "OceanPixelUI.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"

namespace OceanCommand
{
	constexpr int32 MaxLines = 9;
	constexpr int32 MaxHistory = 30;
	constexpr float LinesStay = 8.f;
}

void SOceanCommandBox::Construct(const FArguments& InArgs)
{
	using namespace OceanPixelUI;
	OnCommand = InArgs._OnCommand;
	OnClose = InArgs._OnClose;
	TWeakPtr<SOceanCommandBox> WeakSelf = SharedThis(this);
	ChildSlot
	.HAlign(HAlign_Left)
	.VAlign(VAlign_Bottom)
	.Padding(FMargin(24.f, 0.f, 0.f, 120.f))
	[
		SNew(SBox)
		.WidthOverride(900.f)
		.Visibility_Lambda([WeakSelf]()
		{
			const TSharedPtr<SOceanCommandBox> Self = WeakSelf.Pin();
			return Self.IsValid() && (Self->bOpen || (Self->LinesLeft > 0.f && Self->Lines.Num() > 0)) ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed;
		})
		[
			SNew(SPixelFrame)
			.Frame(EFrame::Log)
			.Scale(3.f)
			.Padding(FMargin(4.f, 3.f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SAssignNew(LineList, SVerticalBox)
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
				[
					SNew(SBox)
					.Visibility_Lambda([WeakSelf]()
					{
						const TSharedPtr<SOceanCommandBox> Self = WeakSelf.Pin();
						return Self.IsValid() && Self->bOpen ? EVisibility::Visible : EVisibility::Collapsed;
					})
					[
						SAssignNew(Text, SEditableText)
						.Font(FCoreStyle::GetDefaultFontStyle("Mono", 18))
						.ColorAndOpacity(Color::Bone())
						.HintText(FText::FromString(TEXT("/help for the commands")))
						.ClearKeyboardFocusOnCommit(false)
						.OnKeyDownHandler(this, &SOceanCommandBox::OnLineKey)
						.OnTextCommitted_Lambda([WeakSelf](const FText& Typed, ETextCommit::Type How)
						{
							const TSharedPtr<SOceanCommandBox> Self = WeakSelf.Pin();
							if (!Self.IsValid() || How != ETextCommit::OnEnter || !Self->bOpen)
							{
								return;
							}
							const FString Line = Typed.ToString().TrimStartAndEnd();
							if (!Line.IsEmpty() && Line != TEXT("/"))
							{
								Self->History.Remove(Line);
								Self->History.Add(Line);
								if (Self->History.Num() > OceanCommand::MaxHistory)
								{
									Self->History.RemoveAt(0);
								}
								if (Self->OnCommand)
								{
									Self->OnCommand(Line);
								}
							}
							Self->Close();
						})
					]
				]
			]
		]
	];
}

TSharedPtr<SWidget> SOceanCommandBox::GetTypingLine() const
{
	return Text;
}

void SOceanCommandBox::Open(const FString& Start)
{
	bOpen = true;
	bJustOpened = true;
	HistoryAt = INDEX_NONE;
	if (Text.IsValid())
	{
		Text->SetText(FText::FromString(Start));
		FSlateApplication::Get().SetAllUserFocus(Text, EFocusCause::SetDirectly);
		Text->GoTo(ETextLocation::EndOfDocument);
	}
}

void SOceanCommandBox::Close()
{
	if (!bOpen)
	{
		return;
	}
	bOpen = false;
	LinesLeft = OceanCommand::LinesStay;
	if (OnClose)
	{
		OnClose();
	}
}

void SOceanCommandBox::AddLine(const FString& InText, bool bError)
{
	TArray<FString> Parts;
	InText.ParseIntoArrayLines(Parts, false);
	for (const FString& P : Parts)
	{
		Lines.Add({ P, bError });
	}
	while (Lines.Num() > OceanCommand::MaxLines)
	{
		Lines.RemoveAt(0);
	}
	LinesLeft = OceanCommand::LinesStay;
	RebuildLines();
}

void SOceanCommandBox::ClearLines()
{
	Lines.Reset();
	RebuildLines();
}

void SOceanCommandBox::RebuildLines()
{
	using namespace OceanPixelUI;
	if (!LineList.IsValid())
	{
		return;
	}
	LineList->ClearChildren();
	for (const FLine& L : Lines)
	{
		LineList->AddSlot().AutoHeight().Padding(0.f, 1.f)
		[
			SNew(SPixelText).Text(L.Text).Scale(2.f).Color(L.bError ? Color::RedInk() * 1.8f : Color::Bone()).ShadowColor(Color::DarkOutline()).WrapWidth(860.f)
		];
	}
}

void SOceanCommandBox::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	if (!bOpen && LinesLeft > 0.f)
	{
		LinesLeft -= InDeltaTime;
	}
	// (Keep the keyboard on the line while it is open: a click on the game would take it away.)
	if (bOpen && Text.IsValid() && !Text->HasKeyboardFocus())
	{
		FSlateApplication::Get().SetAllUserFocus(Text, EFocusCause::SetDirectly);
	}
}

FReply SOceanCommandBox::OnLineKey(const FGeometry& Geometry, const FKeyEvent& Key)
{
	if (Key.GetKey() == EKeys::Escape)
	{
		Close();
		return FReply::Handled();
	}
	if ((Key.GetKey() == EKeys::Up || Key.GetKey() == EKeys::Down) && History.Num() > 0)
	{
		if (Key.GetKey() == EKeys::Up)
		{
			HistoryAt = HistoryAt == INDEX_NONE ? History.Num() - 1 : FMath::Max(HistoryAt - 1, 0);
		}
		else
		{
			HistoryAt = HistoryAt == INDEX_NONE ? INDEX_NONE : HistoryAt + 1;
			if (HistoryAt >= History.Num())
			{
				HistoryAt = INDEX_NONE;
			}
		}
		Text->SetText(FText::FromString(HistoryAt == INDEX_NONE ? FString(TEXT("/")) : History[HistoryAt]));
		Text->GoTo(ETextLocation::EndOfDocument);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}
