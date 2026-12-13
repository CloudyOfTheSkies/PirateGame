#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class SEditableText;
class SVerticalBox;
class SWidget;

/**
 * The command box: "/" in the game opens a line at the bottom left to type a command in ("/set time day"), with what
 * the commands said above it. Enter runs the line, Esc closes the box, Up and Down go back through what was typed.
 * The world actor runs the commands (AProceduralOceanWorld::RunCommand).
 */
class SOceanCommandBox : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SOceanCommandBox) {}
		SLATE_ARGUMENT(TFunction<void(const FString&)>, OnCommand)
		SLATE_ARGUMENT(TFunction<void()>, OnClose)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Shows the typing line with Start in it. */
	void Open(const FString& Start);
	void Close();
	bool IsOpen() const { return bOpen; }
	/** The line to give the keyboard to. */
	TSharedPtr<SWidget> GetTypingLine() const;

	/** A line of what the commands said (errors in red). */
	void AddLine(const FString& Text, bool bError = false);
	void ClearLines();

	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	FReply OnLineKey(const FGeometry& Geometry, const FKeyEvent& Key);
	void RebuildLines();

	struct FLine
	{
		FString Text;
		bool bError = false;
	};
	TArray<FLine> Lines;
	TArray<FString> History;
	int32 HistoryAt = INDEX_NONE;
	bool bOpen = false;
	/** Seconds the lines stay up after the box closes. */
	float LinesLeft = 0.f;
	bool bJustOpened = false;

	TFunction<void(const FString&)> OnCommand;
	TFunction<void()> OnClose;
	TSharedPtr<SEditableText> Text;
	TSharedPtr<SVerticalBox> LineList;
};
