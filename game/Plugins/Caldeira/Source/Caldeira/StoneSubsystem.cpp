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
    const FVector Site(-79900, -34400, 4498);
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

bool UCaldeiraStoneSubsystem::Place()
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
    APawn* Pawn=PC && PC->IsLocalController() ? PC->GetPawn() : nullptr;
    if (!Pawn || !W->GetGameViewport() || (Panel && OwnerPC.Get()!=PC)) { Close(); return; }
    if (!Stone.IsValid())
    {
        Close();
        if (FVector::DistSquared2D(Pawn->GetActorLocation(),Site)>FMath::Square(5000.0)
            || W->GetTimeSeconds()<NextTry) return;
        NextTry=W->GetTimeSeconds()+3;
        if (!Place()) return;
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
    // SWebBrowserView only uses an already loaded module in standalone games.
    if (!IWebBrowserModule::Get().IsWebModuleAvailable() || FParse::Param(FCommandLine::Get(), TEXT("nocef")))
    {
        UE_LOG(LogTemp, Warning, TEXT("Caldeira browser unavailable"));
        return;
    }
    const FString RootUrl = ResolveRootUrl();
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
            SAssignNew(Browser,SWebBrowser).InitialURL(RootUrl+TEXT("#rank")).ShowControls(false)
            .OnLoadCompleted_Lambda([](){ UE_LOG(LogTemp, Display, TEXT("Caldeira page loaded")); })
            .OnLoadError_Lambda([](){ UE_LOG(LogTemp, Warning, TEXT("Caldeira page unavailable")); })
            .OnBeforePopup_Lambda([](FString,FString){ return true; })
            .OnBeforeNavigation_Lambda([RootUrl](const FString& Url,const FWebNavigationRequest&){
                return !Url.StartsWith(RootUrl,ESearchCase::CaseSensitive);
            })
        ]
    ];
    UE_LOG(LogTemp, Display, TEXT("Caldeira panel open"));
    OwnerPC=PC;
    OldCursor=PC->bShowMouseCursor;
    GetWorld()->GetGameViewport()->AddViewportWidgetContent(Panel.ToSharedRef(),10000);
    PC->SetInputMode(FInputModeUIOnly().SetWidgetToFocus(Browser));
    PC->bShowMouseCursor=true;
}

void UCaldeiraStoneSubsystem::Close()
{
    if (!Panel) return;
    if (auto* V=GetWorld()->GetGameViewport()) V->RemoveViewportWidgetContent(Panel.ToSharedRef());
    if (OwnerPC.IsValid())
    {
        OwnerPC->SetInputMode(FInputModeGameOnly());
        OwnerPC->bShowMouseCursor=OldCursor;
    }
    Panel.Reset();
    UE_LOG(LogTemp, Display, TEXT("Caldeira panel closed"));
    OwnerPC.Reset();
}

void UCaldeiraStoneSubsystem::Deinitialize()
{
    Close();
    if (Stone.IsValid()) Stone->Destroy();
    Super::Deinitialize();
}
