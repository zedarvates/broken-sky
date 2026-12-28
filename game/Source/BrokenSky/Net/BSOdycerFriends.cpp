#include "BSOdycerFriends.h"
#include "BSNetCall.h"
#include "BSText.h"
#include "UI/BSUIStyle.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Styling/CoreStyle.h"
#include "TimerManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace BSFriendUI
{
    static FString Result(const FString& Code)
    {
        if (Code == TEXT("sent")) return FBSText::Tr(BSLOC("Request sent for 60 seconds."));
        if (Code == TEXT("declined")) return FBSText::Tr(BSLOC("Request declined."));
        if (Code == TEXT("refused")) return FBSText::Tr(BSLOC("Your request was declined."));
        if (Code == TEXT("accepted")) return FBSText::Tr(BSLOC("Friend added."));
        if (Code == TEXT("arrived")) return FBSText::Tr(BSLOC("Visit confirmed."));
        if (Code == TEXT("combat")) return FBSText::Tr(BSLOC("Both heroes must be out of combat."));
        if (Code == TEXT("cooldown")) return FBSText::Tr(BSLOC("Your next visit is on cooldown."));
        if (Code == TEXT("blocked")) return FBSText::Tr(BSLOC("Travel unavailable here."));
        if (Code == TEXT("busy")) return FBSText::Tr(BSLOC("Request unavailable."));
        return FBSText::Tr(BSLOC("Request expired or hero changed."));
    }

    // Closed window: only ask whether a request is waiting. No roster or account data.
    static void CheckInbox(APlayerController& PC, const FString& Session, double Now)
    {
        static TMap<TWeakObjectPtr<APlayerController>, double> CheckAt;
        const TWeakObjectPtr<APlayerController> Owner(&PC);
        if (Now < CheckAt.FindRef(Owner)) return;
        for (auto It = CheckAt.CreateIterator(); It; ++It)
            if (!It.Key().IsValid()) It.RemoveCurrent();
        CheckAt.Add(Owner, Now + 8.);
        auto Body = MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("session"), Session);
        Body->SetStringField(TEXT("action"), TEXT("peek"));
        FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/friends"), Body,
            [Owner](const FBSNetAnswer& Answer)
            {
                if (!Owner.IsValid() || !Answer.bOk || Answer.Text(TEXT("result")) != TEXT("waiting")) return;
                UWorld* World = Owner->GetWorld();
                if (!World || !World->GetGameViewport()) return;
                TWeakObjectPtr<UGameViewportClient> View(World->GetGameViewport());
                auto Hint = SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0,55)
                    .Visibility(EVisibility::HitTestInvisible)
                    [ SNew(SBorder).Padding(12.f)
                        [ SNew(STextBlock).Text(FText::FromString(FBSText::Tr(BSLOC("Friends  [O]  ·  Request waiting")))) ] ];
                View->AddViewportWidgetContent(Hint, 115);
                FTimerHandle Timer;
                World->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateLambda([View, Hint]()
                {
                    if (View.IsValid()) View->RemoveViewportWidgetContent(Hint);
                }), 4.f, false);
            }, 5.f);
    }
}

bool FBSOdycerFriends::Tick(TSharedPtr<FBSOdycerFriends>& Panel, APlayerController& PC,
    const FString& Session, double Now, bool bAllowed)
{
    const bool bToggle = PC.WasInputKeyJustPressed(EKeys::O);
    if (Panel && (!bAllowed || Panel->bClosing || Panel->SessionKey != Session || bToggle ||
        PC.WasInputKeyJustPressed(EKeys::Escape)))
    {
        Close(Panel);
        return true;
    }
    if (!Panel && bToggle && bAllowed && !Session.IsEmpty() && PC.GetWorld()->GetGameViewport())
    {
        Panel = MakeShared<FBSOdycerFriends>();
        Panel->Open(PC, Session);
    }
    if (Panel && !Panel->bBusy && Now >= Panel->NextPoll) Panel->Send(TEXT("poll"));
    if (!Panel && bAllowed && !Session.IsEmpty()) BSFriendUI::CheckInbox(PC, Session, Now);
    return Panel.IsValid();
}

void FBSOdycerFriends::Open(APlayerController& PC, const FString& Session)
{
    Controller = &PC;
    // The West Field client has no solo UI subsystem. Keep its composite fonts alive with the panel.
    Fonts = MakeShared<FBSUIStyle>();
    Fonts->Load(false);
    SessionKey = Session;
    bCursor = PC.bShowMouseCursor;
    PC.SetShowMouseCursor(true);
    PC.SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
    Root = SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
    [
        SNew(SBox).WidthOverride(570.f).HeightOverride(410.f)
        [
            SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
            .BorderBackgroundColor(FLinearColor(.025f,.037f,.055f,.99f)).Padding(20.f)
            [
                SNew(SVerticalBox)
                +SVerticalBox::Slot().AutoHeight()
                [
                    SNew(SHorizontalBox)
                    +SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
                    [ SNew(STextBlock).Font(Fonts->MakeFont(TEXT("text"), 700, false, 22.f))
                        .Text(FText::FromString(FBSText::Tr(BSLOC("Account friends")))) ]
                    +SHorizontalBox::Slot().AutoWidth()
                    [ Button(FBSText::Tr(BSLOC("Close  [O]")), TEXT("close"), FString()) ]
                ]
                +SVerticalBox::Slot().AutoHeight().Padding(0,8)
                [ SAssignNew(Notice, STextBlock).Font(Fonts->MakeFont(TEXT("text"), 500, false, 15.f)).AutoWrapText(true).ColorAndOpacity(FLinearColor(1.f,.78f,.42f))
                    .Text(FText::FromString(FBSText::Tr(BSLOC("Loading…")))) ]
                +SVerticalBox::Slot().FillHeight(1)
                [ SAssignNew(List, SScrollBox) ]
                +SVerticalBox::Slot().AutoHeight().Padding(0,8,0,0)
                [ SAssignNew(Delay, STextBlock).Font(Fonts->MakeFont(TEXT("text"), 500, false, 15.f)).AutoWrapText(true) ]
            ]
        ]
    ];
    PC.GetWorld()->GetGameViewport()->AddViewportWidgetContent(Root.ToSharedRef(), 116);
}

void FBSOdycerFriends::Close(TSharedPtr<FBSOdycerFriends>& Panel)
{
    if (!Panel) return;
    if (APlayerController* PC = Panel->Controller.Get())
    {
        if (auto* View = PC->GetWorld() ? PC->GetWorld()->GetGameViewport() : nullptr)
            View->RemoveViewportWidgetContent(Panel->Root.ToSharedRef());
        PC->SetShowMouseCursor(Panel->bCursor);
        PC->SetInputMode(FInputModeGameOnly());
    }
    Panel.Reset();
}

TSharedRef<SWidget> FBSOdycerFriends::Button(const FString& Label, const FString& Action,
    const FString& Ticket, bool bAvailable)
{
    TWeakPtr<FBSOdycerFriends> Weak = AsShared();
    return SNew(SButton).ContentPadding(FMargin(9,5))
        .IsFocusable(false).IsEnabled(bAvailable)
        .OnClicked_Lambda([Weak, Action, Ticket]()
        {
            if (auto Self = Weak.Pin())
            {
                if (Action == TEXT("close")) Self->bClosing = true;
                else if (!Self->bBusy) Self->Send(Action, Ticket);
            }
            return FReply::Handled();
        })
        [ SNew(STextBlock).Font(Fonts->MakeFont(TEXT("text"), 700, false, 15.f))
            .Text(FText::FromString(Label)) ];
}

void FBSOdycerFriends::Send(const FString& Action, const FString& Ticket)
{
    bBusy = true;
    List->SetEnabled(false);
    auto Request = MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("session"), SessionKey);
    Request->SetStringField(TEXT("action"), Action);
    if (!Ticket.IsEmpty()) Request->SetStringField(TEXT("ticket"), Ticket);
    TWeakPtr<FBSOdycerFriends> Weak = AsShared();
    FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/friends"), Request,
        [Weak](const FBSNetAnswer& Reply)
        {
            if (auto Self = Weak.Pin()) Self->Receive(Reply);
        });
}

void FBSOdycerFriends::Receive(const FBSNetAnswer& Reply)
{
    bBusy = false;
    NextPoll = FPlatformTime::Seconds() + 2.;
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    if (!Reply.bOk || !Reply.Body || !Reply.Body->TryGetArrayField(TEXT("rows"), Rows))
    {
        Notice->SetText(FText::FromString(FBSText::Tr(BSLOC("Friends unavailable. Retrying…"))));
        return;
    }
    const FString Code = Reply.Text(TEXT("result"));
    if (Code != TEXT("ok") || FPlatformTime::Seconds() >= NoticeUntil)
    {
        NoticeUntil = Code == TEXT("ok") ? 0. : FPlatformTime::Seconds() + 6.;
        const FString Message = Code == TEXT("ok")
            ? FBSText::Tr(BSLOC("The other hero must accept your visit."))
            : BSFriendUI::Result(Code);
        Notice->SetText(FText::FromString(Message));
    }
    const int32 Seconds = int32(Reply.Int(TEXT("remaining")));
    Delay->SetText(FText::FromString(Seconds > 0
        ? FString::Printf(TEXT("%s  %02d:%02d"), *FBSText::Tr(BSLOC("Next visit")), Seconds / 60, Seconds % 60)
        : FBSText::Tr(BSLOC("Ready to visit outside combat."))));
    List->SetEnabled(true);
    const float Previous = List->GetScrollOffset();
    List->ClearChildren();
    if (Rows->IsEmpty()) List->AddSlot().Padding(0,12)
        [ SNew(STextBlock).Font(Fonts->MakeFont(TEXT("text"), 500, false, 15.f)).Text(FText::FromString(FBSText::Tr(BSLOC("No other heroes in West Field.")))) ];
    // Requests first, then friends, then other heroes in the existing public roster.
    for (int32 Group = 0; Group < 3; ++Group)
    for (const auto& Value : *Rows)
    {
        const TSharedPtr<FJsonObject>* Row = nullptr;
        if (!Value || !Value->TryGetObject(Row) || !Row->IsValid()) continue;
        const FString State = (*Row)->GetStringField(TEXT("state"));
        const bool bIncoming = State.StartsWith(TEXT("incoming_"));
        if ((bIncoming ? 0 : State == TEXT("nearby") ? 2 : 1) != Group) continue;
        const FString Ticket = (*Row)->GetStringField(TEXT("ticket"));
        FString Detail = (*Row)->GetStringField(TEXT("zone"));
        if (State == TEXT("offline")) Detail = FBSText::Tr(BSLOC("Offline"));
        if (bIncoming) Detail = State == TEXT("incoming_visit")
            ? FBSText::Tr(BSLOC("Wants to visit you"))
            : FBSText::Tr(BSLOC("Friend request"));
        if (State == TEXT("adding") || State == TEXT("visiting"))
            Detail = FBSText::Tr(BSLOC("Waiting for a reply"));
        auto Line = SNew(SHorizontalBox);
        Line->AddSlot().FillWidth(1).VAlign(VAlign_Center)
        [
            SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight()
            [ SNew(STextBlock).Font(Fonts->MakeFont(TEXT("text"), 700, false, 16.f)).Text(FText::FromString((*Row)->GetStringField(TEXT("name")))) ]
            +SVerticalBox::Slot().AutoHeight()
            [ SNew(STextBlock).Font(Fonts->MakeFont(TEXT("text"), 500, false, 15.f)).AutoWrapText(true).ColorAndOpacity(FLinearColor(.62f,.78f,.83f)).Text(FText::FromString(Detail)) ]
        ];
        if (bIncoming)
        {
            Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
                [ Button(FBSText::Tr(BSLOC("Accept")), TEXT("accept"), Ticket) ];
            Line->AddSlot().AutoWidth().Padding(6,0).VAlign(VAlign_Center)
                [ Button(FBSText::Tr(BSLOC("Decline")), TEXT("decline"), Ticket) ];
        }
        else if (State == TEXT("friend"))
            Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
                [ Button(FBSText::Tr(BSLOC("Join")), TEXT("visit"), Ticket, Seconds == 0) ];
        else if (State == TEXT("nearby"))
            Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
                [ Button(FBSText::Tr(BSLOC("Add friend")), TEXT("add"), Ticket) ];
        List->AddSlot().Padding(0,7)[ Line ];
    }
    List->SetScrollOffset(Previous);
}
