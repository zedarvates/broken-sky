#pragma once
#include "CoreMinimal.h"

class APlayerController;
class SScrollBox;
class STextBlock;
struct FBSNetAnswer;

/** Non-null only while the social window owns input. No client-side position writes. */
class FBSOdycerFriends final : public TSharedFromThis<FBSOdycerFriends>
{
public:
    static bool Tick(TSharedPtr<FBSOdycerFriends>& Panel, APlayerController& PC,
        const FString& Session, double Now, bool bAllowed);
    static void Close(TSharedPtr<FBSOdycerFriends>& Panel);

private:
    void Open(APlayerController& PC, const FString& Session);
    void Send(const FString& Action, const FString& Ticket = FString());
    void Receive(const FBSNetAnswer& Reply);
    TSharedRef<class SWidget> Button(const FString& Label, const FString& Action,
        const FString& Ticket, bool bAvailable = true);

    TWeakObjectPtr<APlayerController> Controller;
    TSharedPtr<class FBSUIStyle> Fonts;
    TSharedPtr<class SWidget> Root;
    TSharedPtr<SScrollBox> List;
    TSharedPtr<STextBlock> Notice, Delay;
    FString SessionKey;
    double NextPoll = 0.;
    double NoticeUntil = 0.;
    bool bBusy = false;
    bool bCursor = false;
    bool bClosing = false;
};
