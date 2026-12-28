// Private two-client West Field test. The runner advances both views together.
#include "CoreMinimal.h"
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
#include "Containers/Ticker.h"
#include "BSText.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Net/BSOdycerMode.h"
#include "UnrealClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace BSWestFriendsProbe
{
struct FRun
{
    TWeakObjectPtr<UWorld> World;
    FString Directory;
    bool bHost = false;
    bool bHeld = false;
    int32 Step = 0;
    int32 DiagnosticStep = -1;
    double Start = FPlatformTime::Seconds(), Next = Start + 5.;

    struct FView
    {
        TArray<FString> Lines;
        TMap<FString, TSharedPtr<SButton>> Buttons;
        void Read(const TSharedRef<SWidget>& Node, TSharedPtr<SButton> Button = nullptr)
        {
            if (!Node->GetVisibility().IsVisible() || !Node->IsEnabled()) return;
            const FString Type = Node->GetTypeAsString();
            if (Type == TEXT("SButton")) Button = StaticCastSharedRef<SButton>(Node);
            if (Type == TEXT("STextBlock"))
            {
                const FString Text = StaticCastSharedRef<STextBlock>(Node)->GetText().ToString();
                if (Button) Buttons.Add(Text, Button);
                Lines.Add(Text);
                return;
            }
            FChildren* Children = Node->GetChildren();
            for (int32 I=0; I<Children->Num(); ++I) Read(Children->GetChildAt(I), Button);
        }
    };

    bool Tick(float)
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - Start > 260.)
        {
            UE_LOG(LogTemp, Error, TEXT("Friends probe timeout step=%d"), Step);
            FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("Friends probe timeout"));
            return false;
        }
        if (!World.IsValid()) return false;
        auto* PC = World->GetFirstPlayerController();
        auto* View = World->GetGameViewport();
        if (!PC || !View || !View->GetGameViewportWidget() || !World->GetAuthGameMode<ABSOdycerMode>()) return true;
        if (bHeld)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::O, IE_Released, 0.f));
            bHeld = false;
        }
        if (Now < Next || FScreenshotRequest::IsScreenshotRequested()) return true;
        const FString Gate = Directory / FString::Printf(TEXT("friends-step-%d"), Step);
        if (!FPaths::FileExists(Gate)) return true;
        if (Step == 0)
        {
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::O, IE_Pressed, 1.f));
            bHeld = true;
        }
        else if (Step == 14)
        {
            UE_LOG(LogTemp, Display, TEXT("Friends probe complete"));
            FPlatformMisc::RequestExitWithStatus(false, 0, TEXT("Friends probe completed"));
            return false;
        }
        else
        {
            auto Window = FSlateApplication::Get().FindWidgetWindow(View->GetGameViewportWidget().ToSharedRef());
            if (!Window) return true;
            FView UI;
            UI.Read(Window.ToSharedRef());
            if (Now - Next > 12. && DiagnosticStep != Step)
            {
                DiagnosticStep = Step;
                UE_LOG(LogTemp, Warning, TEXT("Friends probe waiting step=%d panel=%d buttons=%d"),
                    Step, UI.Lines.Contains(FBSText::Tr(TEXT("Account friends"))) ? 1 : 0, UI.Buttons.Num());
                FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ScreenShotDir() /
                    FString::Printf(TEXT("waiting-%02d.png"), Step)), true, false);
                return true;
            }
            if (!UI.Lines.Contains(FBSText::Tr(TEXT("Account friends")))) return true;
            if (Step % 2 == 1)
            {
                const bool bVisit = Step == 7 || Step == 11;
                const bool bPending = Step == 3 || bVisit;
                const bool bCooldown = Step == 13 && !bHost;
                const TCHAR* Source = bPending
                    ? (bHost ? (bVisit ? TEXT("Wants to visit you") : TEXT("Friend request")) : TEXT("Waiting for a reply"))
                    : Step == 1 ? TEXT("Add friend") : bCooldown ? TEXT("Next visit") : TEXT("Join");
                const FString Expected = FBSText::Tr(Source);
                const FString Delay = FBSText::Tr(bCooldown ? TEXT("Next visit") : TEXT("Ready to visit outside combat."));
                const FString* ActualDelay = UI.Lines.FindByPredicate([&](const FString& S){
                    return bCooldown ? S.StartsWith(Delay + TEXT("  ")) : S == Delay;
                });
                if (!ActualDelay || (!bCooldown && !UI.Lines.Contains(Expected)) ||
                    !UI.Buttons.Contains(FBSText::Tr(TEXT("Close  [O]")))) return true;
                const bool bDeciding = bPending && bHost;
                if (UI.Buttons.Contains(FBSText::Tr(TEXT("Accept"))) != bDeciding ||
                    UI.Buttons.Contains(FBSText::Tr(TEXT("Decline"))) != bDeciding ||
                    UI.Buttons.Contains(FBSText::Tr(TEXT("Join"))) != (!bPending && !bCooldown && Step != 1) ||
                    UI.Buttons.Contains(FBSText::Tr(TEXT("Add friend"))) != (Step == 1)) return true;
                UE_LOG(LogTemp, Display, TEXT("Friends UI %d|%s|%s|%s|%s"), Step, *FBSText::GetLanguage(),
                    *FBSText::Tr(TEXT("Account friends")), *Expected, **ActualDelay);
                Shot();
            }
            else
            {
                const bool bSender = Step == 2 || Step == 6 || Step == 10;
                if (bSender != bHost)
                {
                    const FString Action = Step == 2 ? TEXT("Add friend") : bSender ? TEXT("Join") :
                        Step == 8 ? TEXT("Decline") : TEXT("Accept");
                    auto Button = UI.Buttons.FindRef(FBSText::Tr(Action));
                    if (!Button) return true;
                    if (Step == 12) UE_LOG(LogTemp, Display, TEXT("Friends probe visit consent"));
                    Button->SimulateClick();
                }
            }
        }
        UE_LOG(LogTemp, Display, TEXT("Friends probe step=%d"), Step);
        ++Step;
        Next = Now + .45;
        return true;
    }

    void Shot() const
    {
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ScreenShotDir() /
            FString::Printf(TEXT("friends-%02d.png"), Step)), true, false);
    }
};

static void Begin(const TArray<FString>& Args, UWorld* World)
{
    const TCHAR* Cmd = FCommandLine::Get();
    FString UserDir;
    if (!World || !World->IsGameWorld() || !FParse::Param(Cmd,TEXT("unattended")) ||
        !FParse::Param(Cmd,TEXT("RenderOffscreen")) || !FParse::Param(Cmd,TEXT("BSOdycerWestField")) ||
        !FParse::Param(Cmd,TEXT("BSOdycerWelcome")) || !FParse::Value(Cmd,TEXT("-UserDir="),UserDir) ||
        UserDir.IsEmpty() || Args.Num()!=1 || (Args[0]!=TEXT("host") && Args[0]!=TEXT("visitor"))) return;
    auto Run = MakeShared<FRun>();
    Run->World = World;
    Run->Directory = UserDir;
    Run->bHost = Args[0]==TEXT("host");
    UE_LOG(LogTemp, Display, TEXT("Friends probe ready"));
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float Dt){return Run->Tick(Dt);}), .15f);
}
static FAutoConsoleCommandWithWorldAndArgs Command(TEXT("BSWestFriendsProbe"),
    TEXT("Isolated West Field friends scenario"), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(Begin));
}
#endif
