// Opt-in West Field smoke test. Run only on an isolated offscreen development client.
#include "CoreMinimal.h"
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
#include "Containers/Ticker.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Net/BSOdycerMode.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"
#include "Widgets/SWindow.h"

namespace BSWestSession
{
struct FRun
{
    FString Pass;
    TWeakObjectPtr<UWorld> World;
    TArray<FKey> Held;
    int32 Phase = 0;
    double Start = FPlatformTime::Seconds(), Next = Start + 5.;
    FBox2D Bag = FBox2D(ForceInit);

    static void Find(const TSharedRef<SWidget>& Node, TArray<TSharedPtr<SWidget>>& Panels, TSharedPtr<SWidget>& Grid)
    {
        if (!Node->GetVisibility().IsVisible()) return;
        const FString Type = Node->GetTypeAsString();
        if (Type == TEXT("SBSWorkshop")) { Panels.Add(Node); return; }
        if (Type == TEXT("SBSOdycerBag")) { Grid = Node; return; }
        auto* Children = Node->GetChildren();
        for (int32 I=0; I<Children->Num(); ++I) Find(Children->GetChildAt(I), Panels, Grid);
    }

    static FPointerEvent Pointer(FVector2D At, FVector2D Before, FKey Key, bool Down)
    {
        TSet<FKey> Pressed;
        if (Down) Pressed.Add(EKeys::LeftMouseButton);
        return FPointerEvent(FSlateApplicationBase::CursorPointerIndex, At, Before, Pressed, Key, 0.f, FModifierKeysState());
    }

    static void Drag(FVector2D From, FVector2D Delta)
    {
        auto& Slate = FSlateApplication::Get();
        Slate.ProcessMouseButtonDownEvent(nullptr, Pointer(From, From, EKeys::LeftMouseButton, true));
        Slate.ProcessMouseMoveEvent(Pointer(From+Delta, From, EKeys::Invalid, true));
        Slate.ProcessMouseButtonUpEvent(Pointer(From+Delta, From+Delta, EKeys::LeftMouseButton, false));
    }

    // The bag is painted inside a full-screen leaf. Measure its active bounds
    // using the live hit test, independently of saved settings and layout math.
    static FBox2D MeasureBag(SWidget& Grid)
    {
        const FGeometry& G = Grid.GetTickSpaceGeometry();
        const FVector2D Size(G.GetLocalSize());
        auto Hit = [&](double X, double Y)
        {
            const FVector2D At = G.LocalToAbsolute(FVector2D(X,Y));
            return Grid.OnMouseMove(G, Pointer(At,At,EKeys::Invalid,false)).IsEventHandled();
        };
        for (int32 Y=16; Y<Size.Y; Y+=32)
        for (int32 X=16; X<Size.X; X+=32)
        {
            if (!Hit(X,Y)) continue;
            int32 L=X,R=X,T=Y,B=Y;
            while (L>0 && Hit(L-1,Y)) --L;
            while (R<Size.X && Hit(R+1,Y)) ++R;
            while (T>0 && Hit(X,T-1)) --T;
            while (B<Size.Y && Hit(X,B+1)) ++B;
            Hit(0,0);
            return FBox2D(G.LocalToAbsolute(FVector2D(L,T)), G.LocalToAbsolute(FVector2D(R,B)));
        }
        return FBox2D(ForceInit);
    }

    static FBox2D Bounds(SWidget& Panel)
    {
        const auto& G = Panel.GetTickSpaceGeometry();
        return FBox2D(G.LocalToAbsolute(FVector2D::ZeroVector), G.LocalToAbsolute(G.GetLocalSize()));
    }

    void Record(const TCHAR* What, const FBox2D& Box) const
    {
        UE_LOG(LogTemp, Display, TEXT("West03 rect %s %s %.1f %.1f %.1f %.1f"),
            *Pass, What, Box.Min.X, Box.Min.Y, Box.GetSize().X, Box.GetSize().Y);
    }

    void Shot(const TCHAR* Name) const
    {
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(FPaths::ScreenShotDir() /
            FString::Printf(TEXT("West03-%s-%s.png"), *Pass, Name)), true, false);
    }

    bool Tick(float)
    {
        const double Now = FPlatformTime::Seconds();
        if (Now - Start > 100.)
        {
            UE_LOG(LogTemp, Error, TEXT("West03 timeout %s step=%d"), *Pass, Phase);
            FPlatformMisc::RequestExitWithStatus(false, 1, TEXT("West03 timeout"));
            return false;
        }
        if (!World.IsValid()) return false;
        auto* PC = World->GetFirstPlayerController();
        auto* View = World->GetGameViewport();
        if (!PC || !View || !View->GetGameViewportWidget() || !World->GetAuthGameMode<ABSOdycerMode>()) return true;
        if (!Held.IsEmpty())
        {
            for (const FKey& Key : Held) PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Released, 0.f));
            Held.Reset();
        }
        if (Now < Next || FScreenshotRequest::IsScreenshotRequested()) return true;
        auto Window = FSlateApplication::Get().FindWidgetWindow(View->GetGameViewportWidget().ToSharedRef());
        if (!Window) return true;
        TArray<TSharedPtr<SWidget>> Panels;
        TSharedPtr<SWidget> Grid;
        Find(Window.ToSharedRef(),Panels,Grid);
        const bool Write = Pass == TEXT("write");
        auto KeyDown = [&](FKey Key)
        {
            // Cycles64 is raw QPC on Windows. The gateway compares these
            // bounds after exit, independently of when UE flushes its log.
            const uint64 Before = FPlatformTime::Cycles64();
            PC->InputKey(FInputKeyEventArgs::CreateSimulated(Key, IE_Pressed, 1.f));
            const uint64 After = FPlatformTime::Cycles64();
            if (Key == EKeys::E || Key == EKeys::F)
                UE_LOG(LogTemp, Display, TEXT("West03 edge %s step=%d key=%s down=%llu up=%llu"),
                    *Pass, Phase, Key == EKeys::F ? TEXT("F") : TEXT("E"), Before, After);
            Held.Add(Key);
        };
        auto Combo = [&](){ KeyDown(EKeys::E); KeyDown(EKeys::F); };
        auto Click = [&](FVector2D Local)
        {
            const auto& Geo = Panels.Last()->GetTickSpaceGeometry();
            Drag(Geo.LocalToAbsolute(Local), FVector2D::ZeroVector);
        };
        Next = Now + .55;
        switch (Phase)
        {
        case 0:
            KeyDown(EKeys::I);
            break;
        case 1:
            if (!Grid) { if (Now-Start>15.) KeyDown(EKeys::I); Next=Now+1.; return true; }
            Bag = MeasureBag(*Grid);
            if (!Bag.bIsValid) return true;
            Record(TEXT("before"),Bag);
            Combo();
            if (Write) Drag(Bag.Min+FVector2D(75,14), FVector2D(-145,-80));
            break;
        case 2:
            if (!Grid) return true;
            Bag = MeasureBag(*Grid);
            if (!Bag.bIsValid) return true;
            if (Write) Drag(Bag.Max-FVector2D(7,7), FVector2D(-52,-43));
            break;
        case 3:
            if (!Grid) return true;
            Bag = MeasureBag(*Grid);
            if (!Bag.bIsValid) return true;
            Record(TEXT("bag"),Bag);
            Shot(TEXT("bag"));
            break;
        case 4:
            KeyDown(EKeys::I);
            break;
        case 5:
            if (Grid) return true;
            KeyDown(EKeys::K);
            Next = Now + 1.6;
            break;
        case 6:
            if (Panels.Num()!=1) return true;
            Click(FVector2D(572,201)); // Forge
            break;
        case 7:
            if (Panels.Num()!=1) return true;
            if (Write) Drag(Bounds(*Panels[0]).Min+FVector2D(185,19), FVector2D(-22,-104));
            break;
        case 8:
            if (Panels.Num()!=1) return true;
            if (Write) Drag(Bounds(*Panels[0]).Max-FVector2D(10,10), FVector2D(-190,-110));
            break;
        case 9:
            if (Panels.Num()!=1) return true;
            Click(FVector2D(660,76)); // Compétences
            break;
        case 10:
            if (Panels.Num()!=2) return true;
            Click(FVector2D(572,336)); // Alchimie
            break;
        case 11:
            if (Panels.Num()!=2) return true;
            if (Write) Drag(Bounds(*Panels[1]).Max-FVector2D(10,10), FVector2D(-195,-115));
            break;
        case 12:
            if (Panels.Num()!=2) return true;
            if (Write) Drag(Bounds(*Panels[1]).Min+FVector2D(180,14), FVector2D(192,147));
            break;
        case 13:
            if (Panels.Num()!=2) return true;
            Record(TEXT("forge"),Bounds(*Panels[0]));
            Record(TEXT("alchemy"),Bounds(*Panels[1]));
            Shot(TEXT("jobs"));
            Combo();
            break;
        case 14:
            if (Panels.Num()!=2) return true;
            KeyDown(EKeys::K);
            break;
        case 15:
            if (Grid || !Panels.IsEmpty()) return true;
            UE_LOG(LogTemp,Display,TEXT("West03 input %s"),*Pass);
            if (Write) KeyDown(EKeys::F);
            if (Pass==TEXT("legacy")) KeyDown(EKeys::E);
            if (Pass==TEXT("other")) Combo();
            Next = Now + 2.5;
            break;
        case 16:
            Shot(TEXT("field"));
            break;
        case 17:
            UE_LOG(LogTemp, Display, TEXT("West03 end %s tick=%llu"), *Pass, FPlatformTime::Cycles64());
            UE_LOG(LogTemp,Display,TEXT("West03 PASS %s"),*Pass);
            FPlatformMisc::RequestExitWithStatus(false,0,TEXT("West03 completed"));
            return false;
        }
        UE_LOG(LogTemp,Display,TEXT("West03 %s step=%d workshops=%d bag=%d"), *Pass, Phase, Panels.Num(), int32(Grid.IsValid()));
        ++Phase;
        return true;
    }
};

static void Begin(const TArray<FString>& Args, UWorld* World)
{
    FString UserDir;
    const TCHAR* Cmd=FCommandLine::Get();
    if (!World || !World->IsGameWorld() || !FParse::Param(Cmd,TEXT("unattended")) ||
        !FParse::Param(Cmd,TEXT("RenderOffscreen")) || !FParse::Param(Cmd,TEXT("BSOdycerWestField")) ||
        !FParse::Param(Cmd,TEXT("BSOdycerWelcome")) || !FParse::Value(Cmd,TEXT("-UserDir="),UserDir) || UserDir.IsEmpty() ||
        Args.Num()!=1 || (Args[0]!=TEXT("write") && Args[0]!=TEXT("read") &&
        Args[0]!=TEXT("other") && Args[0]!=TEXT("legacy"))) return;
    auto Run=MakeShared<FRun>();
    Run->World=World;
    Run->Pass=Args[0];
    UE_LOG(LogTemp,Display,TEXT("West03 init %s"),*Run->Pass);
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float Dt){ return Run->Tick(Dt); }),.15f);
}
static FAutoConsoleCommandWithWorldAndArgs Command(TEXT("BSWestSessionProbe"),
    TEXT("Disposable West Field test only: write, read, other or legacy"), FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(Begin));
}
#endif
