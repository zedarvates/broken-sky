#include "SBSHud.h"
#include "BSWindowDrag.h"
#include "BSUICost.h"
#include "BSText.h"
#include "BSChatSubsystem.h"
#include "BSKeyMap.h"
#include "BSNet.h"
#include "BSPartySubsystem.h"
#include "BSUISettings.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SBox.h"

namespace
{
	const float ChatPad = 8.f;

	bool InRect(const FBox2f& Rect, const FVector2f& Point)
	{
		return Point.X >= Rect.Min.X && Point.X < Rect.Max.X && Point.Y >= Rect.Min.Y && Point.Y < Rect.Max.Y;
	}
}

void SBSChatWindow::Construct(const FArguments& InArgs, UBSUISubsystem* InOwner)
{
	Owner = InOwner;
	FBSUIStyle& Style = InOwner->GetStyle();
	const FBSUITypeStyle& Body = Style.Type(TEXT("body"));

	InputStyle = FCoreStyle::Get().GetWidgetStyle<FEditableTextStyle>("NormalEditableText");
	InputStyle.SetFont(Body.Font);
	InputStyle.SetColorAndOpacity(FSlateColor(Style.Color(TEXT("ivory"))));

	ChildSlot
	[
		SNew(SBox)
		.Padding(this, &SBSChatWindow::GetInputPadding)
		.VAlign(VAlign_Top)
		.HAlign(HAlign_Fill)
		[
			SAssignNew(Input, SEditableText)
			.Style(&InputStyle)
			.Font(Body.Font)
			.ColorAndOpacity(FSlateColor(Style.Color(TEXT("ivory"))))
			.Visibility_Lambda([this]() { return bInputOpen ? EVisibility::Visible : EVisibility::Collapsed; })
			.OnTextChanged(this, &SBSChatWindow::HandleTextChanged)
			.OnTextCommitted(this, &SBSChatWindow::HandleTextCommitted)
			.OnKeyDownHandler(this, &SBSChatWindow::HandleKeyDown)
			.ClearKeyboardFocusOnCommit(false)
			.RevertTextOnEscape(false)
			.SelectAllTextWhenFocused(false)
			.AllowContextMenu(false)
		]
	];
}

FVector2D SBSChatWindow::ComputeDesiredSize(float LayoutScaleMultiplier) const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return FVector2D::ZeroVector;
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(TEXT("hud.chat"));
	return FVector2D(Group.Size.X, Group.Size.Y);
}

FString SBSChatWindow::ChannelLabel() const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return FString();
	}
	const FBSUIChatModel& Chat = const_cast<UBSUISubsystem*>(Subsystem)->GetChat();
	if (Chat.TypeChannel == EBSChatChannel::Whisper)
	{
		return BSFMT("To {Name}:", FBSArg::Plain(TEXT("Name"), Chat.WhisperTo));
	}
	return BSFMT("{Channel}:", { TEXT("Channel"), UBSChatSubsystem::ChannelName(Chat.TypeChannel) });
}

FMargin SBSChatWindow::GetInputPadding() const
{
	const UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem)
	{
		return FMargin(0.f);
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(TEXT("hud.chat"));
	const FBox2f InputRect = Group.Part(TEXT("input"));
	const FBSUITypeStyle& Body = Subsystem->GetStyle().Type(TEXT("body"));
	const float Top = InputRect.Min.Y + (InputRect.GetSize().Y - Body.LinePx) * 0.5f;
	return FMargin(InputRect.Min.X + 12.f + LabelWidth + 6.f, Top, 12.f, 0.f);
}

int32 SBSChatWindow::OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !Subsystem->GetStyle().IsLoaded())
	{
		return LayerId;
	}
	BSUI_COST("chat");
	FBSUIStyle& Style = Subsystem->GetStyle();
	const UBSUISettings* Settings = Subsystem->GetSettings();
	const FBSUIModel& Model = Subsystem->GetModel();
	FBSUIChatModel& Chat = Subsystem->GetChat();
	const FBSUIGroup& Group = Style.Group(TEXT("hud.chat"));
	FBSUIPaint Paint(Style, AllottedGeometry, OutDrawElements, LayerId + 1, InWidgetStyle.GetColorAndOpacityTint().A);

	const FBox2f Tabs = Group.Part(TEXT("tabs"));
	const FBox2f Log = Group.Part(TEXT("log"));
	const FBox2f InputRect = Group.Part(TEXT("input"));
	const FVector2f Pointer(GetTickSpaceGeometry().AbsoluteToLocal(Subsystem->GetPointerAbsolute()));

	// The chat is "in use" while the pointer is over it or the input is open: the backing shows and nothing fades.
	const bool bInUse = IsHovered() || bInputOpen;
	if (bInUse)
	{
		LastHover = Model.Now;
	}
	const float SinceUse = static_cast<float>(Model.Now - LastHover);
	const float Backing = bInUse ? 1.f : 1.f - FMath::Clamp((SinceUse - Settings->ChatBackingSeconds) / 0.5f, 0.f, 1.f);
	const bool bScrolled = Chat.ScrollRows > 0;
	if (Backing > 0.f && LastHover > -500.0)
	{
		// The kit's inset plate at the chat's own opacity (the picture carries the inset's 62 percent).
		const float Ratio = Style.Opacity(TEXT("plate.chat"), 0.34f) / FMath::Max(Style.Opacity(TEXT("plate.inset"), 0.62f), 0.01f);
		Paint.Piece(TEXT("plate_inset"), Log, FLinearColor(1.f, 1.f, 1.f, Backing * Ratio));
	}

	// Tabs: the kit's tab plates standing on the backing, the open one lighter with its gold line. They come
	// and go with the backing, so nothing floats over the world while the chat is left alone.
	const float TabsAlpha = (LastHover > -500.0) ? Backing : 0.f;
	TabRects[0] = TabRects[1] = Chat.GroupTabRect = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	// The Group tab is for a group of real players: single player has the two tabs it always had.
	const bool bOnline = FBSNet::IsJoinedClient(Subsystem->GetWorld());
	if (Chat.bGroupTab && !bOnline)
	{
		Chat.OpenTab(EBSUIChatTab::General);
	}
	const auto Drag = GetMetaData<FBSWindowDrag>();
	if (Drag)
	{
		Drag->Frame = FBox2f(FVector2f::ZeroVector, Group.Size);
		Drag->Grip = FBox2f(ForceInit);
	}
	if (TabsAlpha > 0.f)
	{
		const FBSUITypeStyle& TabType = Style.Type(TEXT("button"));
		float TabX = Tabs.Min.X + 6.f;
		for (int32 Tab = 0; Tab < (bOnline ? 3 : 2); ++Tab)
		{
			const FString Word = Tab == 0 ? BSLOC("General") : Tab == 1 ? BSLOC("Combat") : BSLOC("Group");
			const bool bOpen = Tab == static_cast<int32>(Chat.GetTab());
			const float Width = Paint.Measure(FBSText::Upper(FBSText::Tr(Word)), TabType.Font) + 30.f;
			// The tab stands on the log's top edge.
			const FBox2f Rect(FVector2f(TabX, Log.Min.Y - 28.f), FVector2f(TabX + Width, Log.Min.Y));
			(Tab < 2 ? TabRects[Tab] : Chat.GroupTabRect) = Rect;
			Paint.Piece(bOpen ? TEXT("tab_selected") : (InRect(Rect, Pointer) ? TEXT("tab_hover") : TEXT("tab_normal")), Rect, FLinearColor(1.f, 1.f, 1.f, TabsAlpha));
			Paint.Text(Word, TabType, FBox2f(FVector2f(Rect.Min.X, Rect.Min.Y + 3.f), Rect.Max),
				Style.Color(bOpen ? FName(TEXT("thread.300")) : FName(TEXT("ivory.dim")), TabsAlpha), EBSUIAlign::Centre, false);
			TabX += Width + 4.f;
		}
		if (Drag)
		{
			Drag->Grip = FBox2f(FVector2f(TabX, Log.Min.Y - 28.f), FVector2f(Log.Max.X, Log.Min.Y));
		}
	}

	// The rows, newest at the bottom.
	const FBSUITypeStyle& Plain = Style.Type(TEXT("chat"));
	const FBSUITypeStyle Bold = Style.Faced(Plain, TEXT("text"), 700, false);
	const FBSUITypeStyle Italic = Style.Faced(Plain, TEXT("text"), 400, true);
	const float RowHeight = Plain.LinePx;
	int32 MaxRows = FMath::Max(FMath::Min(Settings->ChatRows, FMath::FloorToInt32((Log.GetSize().Y - 2.f) / RowHeight)), 1);
	// No row under an open window (21 Nov: the chat's top rows ran under a vendor's and a trainer's window): rows are
	// drawn from the bottom up to the lowest edge of any window that stands over them.
	RowsHeld = 0;
	RowsClear = 0.f;
	bWindowOverRows = false;
	if (const TSharedPtr<SBSHudRoot> HudRoot = Subsystem->GetRoot())
	{
		const FGeometry& Mine = GetTickSpaceGeometry();
		const float ToDesign = 1.f / FMath::Max(Mine.Scale, 0.01f);
		const FVector2f MyTopLeft = HudRoot->AbsoluteToPicture(FVector2f(Mine.GetAbsolutePosition())) * ToDesign;
		const float RowsBottom = MyTopLeft.Y + Log.Max.Y - 3.f;
		const float RowsTop = RowsBottom - RowHeight * static_cast<float>(MaxRows);
		float LowestEdge = -1.f;
		TArray<SBSHudRoot::FPartRect> Rects;
		HudRoot->GetPartRects(Rects);
		for (const SBSHudRoot::FPartRect& Rect : Rects)
		{
			if (!Rect.bVisible || !Rect.Group.ToString().StartsWith(TEXT("win.")))
			{
				continue;
			}
			const FBox2f Window(Rect.Widget.Min * ToDesign, Rect.Widget.Max * ToDesign);
			if (Window.Min.X < MyTopLeft.X + Log.Max.X && MyTopLeft.X + Log.Min.X < Window.Max.X && Window.Min.Y < RowsBottom && RowsTop < Window.Max.Y)
			{
				LowestEdge = FMath::Max(LowestEdge, Window.Max.Y);
			}
		}
		if (LowestEdge >= 0.f)
		{
			const int32 Free = FMath::Max(FMath::FloorToInt32((RowsBottom - (LowestEdge + Settings->ChatWindowGap)) / RowHeight), 0);
			bWindowOverRows = true;
			RowsHeld = FMath::Max(MaxRows - Free, 0);
			MaxRows = FMath::Min(MaxRows, Free);
			RowsClear = (RowsBottom - RowHeight * static_cast<float>(MaxRows)) - LowestEdge;
		}
	}
	const float TextWidth = Log.GetSize().X - 2.f * ChatPad;
	const float Scale = Paint.GetScale();

	int32 Skip = Chat.ScrollRows;
	int32 Drawn = 0;
	int32 Total = 0;
	for (int32 Index = Chat.Lines.Num() - 1; Index >= 0; --Index)
	{
		FBSUIChatLine& Line = Chat.Lines[Index];
		if (!Chat.IsOnTab(Line))
		{
			continue;
		}
		FBSUIChatModel::Layout(Line, Style, TextWidth, Scale);
		Total += Line.Rows.Num();
		if (Drawn >= MaxRows)
		{
			continue;   // still counted, for the scroll limit
		}
		const float Age = static_cast<float>(Model.Now - Line.Time);
		float Alpha = FMath::Clamp(Age / 0.12f, 0.f, 1.f);
		if (!bInUse && !bScrolled)
		{
			Alpha *= 1.f - FMath::Clamp((Age - Settings->ChatLineSeconds) / FMath::Max(Settings->ChatLineFadeSeconds, 0.01f), 0.f, 1.f);
		}
		const FLinearColor Color = Style.Color(Line.ColorToken, Alpha);
		for (int32 Row = Line.Rows.Num() - 1; Row >= 0 && Drawn < MaxRows; --Row)
		{
			if (Skip > 0)
			{
				--Skip;
				continue;
			}
			const float Y = Log.Max.Y - 3.f - RowHeight * static_cast<float>(Drawn + 1);
			++Drawn;
			if (Alpha <= 0.003f)
			{
				continue;
			}
			const float GlyphY = Y + (RowHeight - FBSUIPaint::GlyphHeight(Plain.Font, Scale)) * 0.5f;
			for (const FBSUIChatSegment& Segment : Line.Rows[Row].Segments)
			{
				Paint.TextAt(FBSText::Raw(Segment.Text), Segment.bBold ? Bold : (Line.bItalic ? Italic : Plain), FVector2f(Log.Min.X + ChatPad + Segment.X, GlyphY), Color);
			}
		}
	}
	// The Group tab with nobody to hear him says how he comes to a group.
	if (Chat.bGroupTab && Total == 0 && TabsAlpha > 0.f && !UBSPartySubsystem::LocalParty(Subsystem->GetWorld()))
	{
		TArray<FString> Hint;
		FBSUIPaint::WrapText(BSLOC("You are in no group. Right-click a player to invite them to one, or to join theirs."), Plain.Font, TextWidth, Scale, FMath::Min(MaxRows, 3), Hint);
		for (int32 Row = 0; Row < Hint.Num(); ++Row)
		{
			const float Y = Log.Max.Y - 3.f - RowHeight * static_cast<float>(Hint.Num() - Row);
			Paint.Text(FBSText::Raw(Hint[Row]), Plain, FBox2f(FVector2f(Log.Min.X + ChatPad, Y), FVector2f(Log.Max.X - ChatPad, Y + RowHeight)), Style.Color(TEXT("ivory.dim"), TabsAlpha), EBSUIAlign::Left, false);
		}
	}
	RowsDrawn = Drawn;
	TotalRows = Total;
	// Never scrolled past the first line.
	Chat.ScrollRows = FMath::Clamp(Chat.ScrollRows, 0, FMath::Max(Total - MaxRows, 0));

	// A thumb at the right while scrolled back.
	if (bScrolled && Total > MaxRows)
	{
		const float TrackHeight = Log.GetSize().Y - 8.f;
		const float ThumbHeight = FMath::Max(TrackHeight * MaxRows / Total, 24.f);
		const float Share = static_cast<float>(Chat.ScrollRows) / static_cast<float>(Total - MaxRows);
		const float ThumbY = Log.Min.Y + 4.f + (TrackHeight - ThumbHeight) * (1.f - Share);
		Paint.Piece(TEXT("scroll_thumb"), FBox2f(FVector2f(Log.Max.X - 10.f, ThumbY), FVector2f(Log.Max.X - 2.f, ThumbY + ThumbHeight)));
	}

	// The input line.
	if (bInputOpen)
	{
		Paint.Piece(TEXT("input_focus"), InputRect);
		const FBSUITypeStyle LabelType = Style.Faced(Style.Type(TEXT("body")), TEXT("text"), 700, false);
		const FString Label = ChannelLabel();
		LabelWidth = Paint.Measure(Label, LabelType.Font);
		Paint.Text(Label, LabelType, FBox2f(FVector2f(InputRect.Min.X + 12.f, InputRect.Min.Y), InputRect.Max),
			Style.Color(FBSUIChatModel::ChannelColor(Chat.TypeChannel)), EBSUIAlign::Left, false);
	}
	else
	{
		Paint.Piece(TEXT("input_normal"), InputRect, FLinearColor(1.f, 1.f, 1.f, 0.85f));
		// The chat's key as the player has it (controls-001).
		Paint.Text(BSFMT("Press {Key} to talk", UBSKeyMap::Arg(Owner.Get(), TEXT("Key"), EBSKey::Chat)), Style.Type(TEXT("body")), FBox2f(FVector2f(InputRect.Min.X + 12.f, InputRect.Min.Y), InputRect.Max),
			Style.Color(TEXT("ivory.faint")), EBSUIAlign::Left, false);
	}

	return SCompoundWidget::OnPaint(Args, AllottedGeometry, MyCullingRect, OutDrawElements, Paint.GetLayer() + 1, InWidgetStyle, bParentEnabled);
}

FReply SBSChatWindow::OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || MouseEvent.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	const FBSUIGroup& Group = Subsystem->GetStyle().Group(TEXT("hud.chat"));
	const FVector2f Local(MyGeometry.AbsoluteToLocal(MouseEvent.GetScreenSpacePosition()));
	if (InRect(Group.Part(TEXT("input")), Local))
	{
		if (!bInputOpen)
		{
			Subsystem->OpenChatInput();
		}
		return FReply::Handled();
	}
	FBSUIChatModel& Chat = Subsystem->GetChat();
	const FBox2f Drawn[3] = { TabRects[0], TabRects[1], Chat.GroupTabRect };
	for (int32 Tab = 0; Tab < 3; ++Tab)
	{
		// The tabs are where the last paint drew them (nowhere while the chat is idle).
		if (InRect(Drawn[Tab], Local))
		{
			Chat.OpenTab(static_cast<EBSUIChatTab>(Tab));
			// With a group's tab there, a line that is being typed goes on: the click does not take the keyboard from it.
			return bInputOpen && Input.IsValid() && FBSNet::IsJoinedClient(Subsystem->GetWorld()) ? FReply::Handled().SetUserFocus(Input.ToSharedRef(), EFocusCause::SetDirectly) : FReply::Handled();
		}
	}
	// The log itself lets a click through to the world: the text has no plate to click on.
	return FReply::Unhandled();
}

FReply SBSChatWindow::OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	Scroll(MouseEvent.GetWheelDelta() > 0.f ? 3 : -3);
	return FReply::Handled();
}

void SBSChatWindow::Scroll(int32 Rows)
{
	if (UBSUISubsystem* Subsystem = Owner.Get())
	{
		FBSUIChatModel& Chat = Subsystem->GetChat();
		const int32 Limit = FMath::Max(TotalRows - Subsystem->GetSettings()->ChatRows, 0);
		Chat.ScrollRows = FMath::Clamp(Chat.ScrollRows + Rows, 0, Limit);
		Chat.LastActivity = Subsystem->GetModel().Now;
	}
}

void SBSChatWindow::OpenInput(const FString& StartText)
{
	bInputOpen = true;
	if (Input.IsValid())
	{
		// On the Group tab a line goes to the group, whatever channel the last one named.
		if (UBSUISubsystem* Subsystem = Owner.Get(); Subsystem && Subsystem->GetChat().bGroupTab)
		{
			Subsystem->GetChat().TypeChannel = EBSChatChannel::Party;
		}
		SetInputText(StartText);
		FSlateApplication::Get().SetKeyboardFocus(Input, EFocusCause::SetDirectly);
		Input->GoTo(ETextLocation::EndOfDocument);
	}
}

void SBSChatWindow::CloseInput(bool bReturnFocus)
{
	if (!bInputOpen)
	{
		return;
	}
	bInputOpen = false;
	SetInputText(FString());
	if (bReturnFocus && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

FString SBSChatWindow::GetInputText() const
{
	return Input.IsValid() ? Input->GetText().ToString() : FString();
}

void SBSChatWindow::SetInputText(const FString& Text)
{
	if (Input.IsValid())
	{
		bSettingText = true;
		Input->SetText(FText::FromString(Text));
		bSettingText = false;
	}
}

void SBSChatWindow::HandleTextChanged(const FText& Text)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || bSettingText)
	{
		return;
	}
	// "/g " at the start chooses the channel at once, and the name of the channel takes its place before the caret.
	FString Typed = Text.ToString();
	if (Subsystem->ConsumeChannelCommand(Typed))
	{
		SetInputText(Typed);
		if (Input.IsValid())
		{
			Input->GoTo(ETextLocation::EndOfDocument);
		}
	}
}

void SBSChatWindow::HandleTextCommitted(const FText& Text, ETextCommit::Type CommitType)
{
	UBSUISubsystem* Subsystem = Owner.Get();
	if (!Subsystem || !bInputOpen)
	{
		return;
	}
	if (CommitType == ETextCommit::OnEnter)
	{
		const FString Typed = Text.ToString();
		CloseInput(true);
		Subsystem->SubmitChat(Typed);
	}
	else if (CommitType == ETextCommit::OnCleared)
	{
		CloseInput(true);
	}
	else
	{
		// The player clicked somewhere else: the line closes and the focus stays where it went.
		CloseInput(false);
	}
}

FReply SBSChatWindow::HandleKeyDown(const FGeometry& Geometry, const FKeyEvent& KeyEvent)
{
	const FKey Key = KeyEvent.GetKey();
	if (Key == EKeys::Escape)
	{
		CloseInput(true);
		return FReply::Handled();
	}
	if (Key == EKeys::PageUp)
	{
		Scroll(4);
		return FReply::Handled();
	}
	if (Key == EKeys::PageDown)
	{
		Scroll(-4);
		return FReply::Handled();
	}
	return FReply::Unhandled();
}
