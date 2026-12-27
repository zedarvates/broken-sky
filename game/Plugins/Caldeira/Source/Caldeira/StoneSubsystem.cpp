#include "StoneSubsystem.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Culture.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/GameModeBase.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"
#include "HAL/PlatformMisc.h"
#include "Modules/ModuleManager.h"
#include "SWebBrowser.h"
#include "WebBrowserModule.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SBoxPanel.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, Caldeira)

namespace
{
    // Provisional site, 8 m east of the existing blessing. Never replace the rune.
    const FVector LongLook(-79900, -34400, 4498);
    const FVector Dawnglade(-153125, 56450, 924);
    constexpr int32 DefaultPort = 8766;

    bool ParseCaldeiraAddonEnv(bool& bOutEnabled, int32& OutPort)
    {
        const FString Raw = FPlatformMisc::GetEnvironmentVariable(TEXT("BS_CALDEIRA_ADDON")).TrimStartAndEnd();
        if (Raw.IsEmpty())
        {
            return false;
        }
        TArray<FString> Parts;
        Raw.ParseIntoArray(Parts, TEXT(":"), false);
        if (Parts.Num() != 6 || Parts[0] != TEXT("1"))
        {
            return false;
        }
        if (Parts[1] != TEXT("0") && Parts[1] != TEXT("1"))
        {
            return false;
        }
        if (!Parts[2].IsNumeric())
        {
            return false;
        }
        const int32 Port = FCString::Atoi(*Parts[2]);
        if (Port < 1024 || Port > 65535)
        {
            return false;
        }
        bOutEnabled = (Parts[1] == TEXT("1"));
        OutPort = Port;
        return true;
    }

    FString ResolveRootUrl()
    {
        bool bEnabled = false;
        int32 Port = DefaultPort;
        ParseCaldeiraAddonEnv(bEnabled, Port);
        return FString::Printf(TEXT("http://127.0.0.1:%d/"), Port);
    }
}

bool UCaldeiraStoneSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
    if (!Super::ShouldCreateSubsystem(Outer))
    {
        return false;
    }
    bool bAddonEnabled = false;
    int32 Port = DefaultPort;
    if (ParseCaldeiraAddonEnv(bAddonEnabled, Port))
    {
        return bAddonEnabled;
    }
    return FParse::Param(FCommandLine::Get(), TEXT("CaldeiraLocal"));
}

TStatId UCaldeiraStoneSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(UCaldeiraStoneSubsystem, STATGROUP_Tickables);
}

bool UCaldeiraStoneSubsystem::Place(const FVector& Site)
{
    FHitResult Ground;
    const FVector Up(0,0,1200);
    if (!GetWorld()->LineTraceSingleByObjectType(Ground,Site+Up,Site-Up,
        FCollisionObjectQueryParams(ECC_WorldStatic)) || Ground.ImpactNormal.Z < 0.75f) return false;
    auto* Mesh = LoadObject<UStaticMesh>(nullptr,
        TEXT("/Game/BrokenSky/Environment/Flora/Runestones/SM_Rune_Stone_05.SM_Rune_Stone_05"));
    if (!Mesh) return false;
    const FBox Box = Mesh->GetBoundingBox();
    const double Scale = 210.0 / FMath::Max(1.0,Box.GetSize().Z);
    const FVector Base = Ground.ImpactPoint - FVector(0,0,Box.Min.Z*Scale);
    FActorSpawnParameters Params;
    Params.ObjectFlags |= RF_Transient;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Actor = GetWorld()->SpawnActor<AStaticMeshActor>(Base, FRotator::ZeroRotator, Params);
    if (!Actor) return false;
    auto* C = Actor->GetStaticMeshComponent();
    C->SetMobility(EComponentMobility::Movable);
    C->SetStaticMesh(Mesh);
    C->SetWorldScale3D(FVector(Scale));
    C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Stone=Actor;
    UE_LOG(LogTemp, Display, TEXT("Caldeira stone placed %s"), *Base.ToString());
    return true;
}

void UCaldeiraStoneSubsystem::Tick(float)
{
    auto* W=GetWorld();
    if (!W || !W->GetMapName().EndsWith(TEXT("L_Zone"))) return;
    auto* PC=W->GetFirstPlayerController();
    bOnline = FParse::Param(FCommandLine::Get(), TEXT("BSOdycerWestField"));
    if (bOnline)
    {
        const auto* Mode = W->GetAuthGameMode();
        if (!PC || !PC->IsLocalController() || !W->GetGameViewport() || !Mode ||
            !Mode->ActorHasTag(TEXT("CaldeiraDawnglade")) || (Panel && OwnerPC.Get()!=PC))
        { Close(); return; }
        if (!Stone.IsValid() && W->GetTimeSeconds() >= NextTry)
        {
            NextTry=W->GetTimeSeconds()+3;
            Place(Dawnglade);
        }
        Probe();
        if (Instance)
        {
            if (OwnerPC.Get()!=PC || (!InDungeon() && PC->WasInputKeyJustPressed(EKeys::F8))) Close();
            else UpdateInstance(TEXT(""));
            return;
        }
        if (Panel) return;
        if (GEngine) GEngine->AddOnScreenDebugMessage(812745,0.2f,FColor::Orange,
            TEXT("Caldeira  /  Dawnglade  [F8]"));
        if (bProbeOpen || PC->WasInputKeyJustPressed(EKeys::F8))
        {
            bProbeOpen = false;
            Open(PC);
        }
        return;
    }
    APawn* Pawn=PC && PC->IsLocalController() ? PC->GetPawn() : nullptr;
    if (!Pawn || !W->GetGameViewport() || (Panel && OwnerPC.Get()!=PC)) { Close(); return; }
    if (!Stone.IsValid())
    {
        Close();
        if (FVector::DistSquared2D(Pawn->GetActorLocation(),LongLook)>FMath::Square(5000.0)
            || W->GetTimeSeconds()<NextTry) return;
        NextTry=W->GetTimeSeconds()+3;
        if (!Place(LongLook)) return;
    }
    const FBox Bounds=Stone->GetComponentsBoundingBox(true);
    const FVector Target=Bounds.GetCenter();
    FCollisionQueryParams Query(SCENE_QUERY_STAT(CaldeiraSight),false,Pawn);
    if (FVector::DistSquared(Pawn->GetActorLocation(),Target)>FMath::Square(450.0)
        || W->LineTraceTestByChannel(Pawn->GetPawnViewLocation(),Target,ECC_Visibility,Query))
    { Close(); return; }
    if (Panel) return;
    if (GEngine) GEngine->AddOnScreenDebugMessage(812745,0.2f,FColor::Orange,
        FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName() == TEXT("fr")
            ? TEXT("Caldeira | Pierre des scores  [F8]") : TEXT("Caldeira | Score stone  [F8]"));
    bool Activate=PC->WasInputKeyJustPressed(EKeys::F8);
    if (PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))
    {
        FVector Origin,Dir;
        if (PC->DeprojectMousePositionToWorld(Origin,Dir))
            Activate |= FMath::LineBoxIntersection(Bounds,Origin,Origin+Dir*10000,Dir*10000);
    }
    if (Activate) Open(PC);
}

void UCaldeiraStoneSubsystem::Open(APlayerController* PC)
{
    if (bOnline && !FParse::Param(FCommandLine::Get(),TEXT("CaldeiraBoard")))
    {
        if (PanelKey.IsEmpty())
        {
            PanelKey=FPlatformMisc::GetEnvironmentVariable(TEXT("BS_CALDEIRA_BIND"));
            FPlatformMisc::SetEnvironmentVar(TEXT("BS_CALDEIRA_BIND"), TEXT(""));
        }
        if (PanelKey.Len()!=64) return;
        for (const TCHAR Ch : PanelKey) if (!FChar::IsHexDigit(Ch)) return;
        EnterInstance(PC,ResolveRootUrl());
        return;
    }
    // SWebBrowserView only uses an already loaded module in standalone games.
    if (!IWebBrowserModule::Get().IsWebModuleAvailable() || FParse::Param(FCommandLine::Get(), TEXT("nocef")))
    {
        UE_LOG(LogTemp, Warning, TEXT("Caldeira browser unavailable"));
        return;
    }
    const FString RootUrl = ResolveRootUrl();
    if (bOnline && PanelKey.IsEmpty())
    {
        // This random capability only authorizes the board on its dedicated
        // loopback port. Never pass the login session to the web view.
        const FString Key=FPlatformMisc::GetEnvironmentVariable(TEXT("BS_CALDEIRA_BIND"));
        FPlatformMisc::SetEnvironmentVar(TEXT("BS_CALDEIRA_BIND"), TEXT(""));
        if (Key.Len()!=64) return;
        for (const TCHAR Ch : Key) if (!FChar::IsHexDigit(Ch)) return;
        PanelKey=Key;
    }
    TSharedPtr<SWebBrowser> Browser;
    Panel=SNew(SBorder).Padding(24)
    [
        SNew(SVerticalBox)
        +SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right)
        [
            SNew(SButton).Text(FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName() == TEXT("fr")
                ? NSLOCTEXT("Caldeira","CloseFR","Fermer") : NSLOCTEXT("Caldeira","Close","Close"))
            .OnClicked_Lambda([Weak=TWeakObjectPtr<UCaldeiraStoneSubsystem>(this)]{
                if (Weak.IsValid()) Weak->Close();
                return FReply::Handled();
            })
        ]
        +SVerticalBox::Slot().FillHeight(1)
        [
            SAssignNew(Browser,SWebBrowser).InitialURL(RootUrl+(bOnline?TEXT("#zig"):TEXT("#rank"))).ShowControls(false)
            .OnLoadCompleted_UObject(this, &UCaldeiraStoneSubsystem::Loaded)
            .OnLoadError_Lambda([](){ UE_LOG(LogTemp, Warning, TEXT("Caldeira page unavailable")); })
            .OnBeforePopup_Lambda([](FString,FString){ return true; })
            .OnBeforeNavigation_Lambda([RootUrl, Online=bOnline](const FString& Url,const FWebNavigationRequest&){
                if (Online) return Url != RootUrl+TEXT("#zig") && Url != RootUrl;
                return !Url.StartsWith(RootUrl,ESearchCase::CaseSensitive);
            })
        ]
    ];
    Embedded=Browser;
    UE_LOG(LogTemp, Display, TEXT("Caldeira panel open"));
    OwnerPC=PC;
    OldCursor=PC->bShowMouseCursor;
    GetWorld()->GetGameViewport()->AddViewportWidgetContent(Panel.ToSharedRef(),10000);
    PC->SetInputMode(FInputModeUIOnly().SetWidgetToFocus(Browser));
    PC->bShowMouseCursor=true;
}

void UCaldeiraStoneSubsystem::Loaded()
{
    UE_LOG(LogTemp, Display, TEXT("Caldeira page loaded"));
    const auto Browser=Embedded.Pin();
    if (!bOnline || !Browser || PanelKey.IsEmpty()) return;
    const FString Root=ResolveRootUrl();
    if (Browser->GetUrl()!=Root+TEXT("#zig")) return;
    Browser->ExecuteJavascript(FString::Printf(
        TEXT("if(location.href==='%s#zig')window.bindCaldeira('%s')"),*Root,*PanelKey));
}

void UCaldeiraStoneSubsystem::Probe()
{
#if !UE_BUILD_SHIPPING
    // The pawnless game mode has no BSTest controller. Accept only the
    // fixed operations below, in an isolated unattended development run.
    if (!FApp::IsUnattended() || !FParse::Param(FCommandLine::Get(),TEXT("CaldeiraProbe")) ||
        FPlatformTime::Seconds()<NextProbe || FScreenshotRequest::IsScreenshotRequested()) return;
    NextProbe=FPlatformTime::Seconds()+0.2;
    FString Command;
    if (!FFileHelper::LoadFileToString(Command, *(FPaths::ProjectSavedDir()/TEXT("Caldeira.probe")))) return;
    Command.TrimStartAndEndInline();
    if (LastCommand==Command) return;
    LastCommand=Command;
    if (Command==TEXT("open")) bProbeOpen=true;
    else if (Command==TEXT("close")) Close();
    else if (Command==TEXT("quit")) FPlatformMisc::RequestExit(false, TEXT("Caldeira probe finished"));
    else if (Instance && (Command==TEXT("jump") || Command==TEXT("diagonal") || Command==TEXT("reverse") || Command.StartsWith(TEXT("walk ")) || Command==TEXT("start") || Command==TEXT("leave"))) UpdateInstance(Command);
    else if (Command==TEXT("guardian") || Command==TEXT("before") || Command==TEXT("party") || Command==TEXT("run") ||
             Command==TEXT("seals") || Command==TEXT("done") || Command==TEXT("return"))
    {
        const FString Path=FPaths::ProjectSavedDir()/TEXT("Tests")/(Command+TEXT(".png"));
        FScreenshotRequest::RequestScreenshot(FPaths::ConvertRelativePathToFull(Path),true,false);
    }
    UE_LOG(LogTemp,Display,TEXT("Caldeira probe command processed"));
#endif
}

void UCaldeiraStoneSubsystem::Close()
{
    if (Instance) { Instance.Reset(); OwnerPC.Reset(); }
    if (!Panel) return;
    if (auto* V=GetWorld()->GetGameViewport()) V->RemoveViewportWidgetContent(Panel.ToSharedRef());
    if (OwnerPC.IsValid())
    {
        OwnerPC->SetInputMode(FInputModeGameOnly());
        OwnerPC->bShowMouseCursor=OldCursor;
    }
    Embedded.Reset();
    Panel.Reset();
    UE_LOG(LogTemp, Display, TEXT("Caldeira panel closed"));
    OwnerPC.Reset();
}

void UCaldeiraStoneSubsystem::Deinitialize()
{
    PanelKey.Reset();
    Close();
    if (Stone.IsValid()) Stone->Destroy();
    Super::Deinitialize();
}
