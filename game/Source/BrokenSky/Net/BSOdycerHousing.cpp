#include "BSOdycerHousing.h"
#include "BSOdycerZone.h"
#include "BSNetCall.h"
#include "BSText.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInterface.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace BSHome
{
    // The projected room is purely visual. It is never a network position.
    const FVector Origin(0., 0., 18000.);
    const TCHAR* AreaName(int32 Id, bool Fr)
    {
        switch (Id)
        {
        case 1: return Fr ? TEXT("Chambre") : TEXT("Bedroom");
        case 2: return Fr ? TEXT("Atelier") : TEXT("Workshop");
        case 3: return Fr ? TEXT("Jardin") : TEXT("Garden");
        default: return Fr ? TEXT("Séjour") : TEXT("Living room");
        }
    }
    struct FModel
    {
        const TCHAR* Asset;
        const TCHAR* Fr;
        const TCHAR* En;
        FVector Size;
    };
    // Slot 1..100. Each block of ten repeats the same ten types.
    const FModel Models[] = {
        {TEXT("PorchTable"), TEXT("Table"), TEXT("Table"), {148,70,80}},
        {TEXT("Bench"), TEXT("Banc"), TEXT("Bench"), {144,52,72}},
        {TEXT("Barrel"), TEXT("Tonneau"), TEXT("Barrel"), {62,62,85}},
        {TEXT("CrateSmall"), TEXT("Caisse"), TEXT("Crate"), {56,56,52}},
        {TEXT("FlowerPots"), TEXT("Pots de fleurs"), TEXT("Flower pots"), {60,54,62}},
        {TEXT("Stool"), TEXT("Tabouret"), TEXT("Stool"), {42,42,45}},
        {TEXT("LanternGround"), TEXT("Lanterne"), TEXT("Lantern"), {36,36,88}},
        {TEXT("BarrelApples"), TEXT("Tonneau de pommes"), TEXT("Apple barrel"), {64,64,88}},
        {TEXT("Basket_Flowers"), TEXT("Panier fleuri"), TEXT("Flower basket"), {46,46,42}},
        {TEXT("CrateLow_Plums"), TEXT("Cagette de prunes"), TEXT("Plum crate"), {60,46,32}}
    };

    UStaticMesh* PropMesh(const TCHAR* Name)
    {
        const FString Id = FString(TEXT("SM_Dawnglade_")) + Name;
        const FString Path = TEXT("/Game/BrokenSky/Environment/Village/Props/") + Id + TEXT(".") + Id;
        return LoadObject<UStaticMesh>(nullptr,*Path);
    }

    void Fit(AActor& Piece, UStaticMesh& Mesh, FVector Centre, FVector Size, FRotator Rotation)
    {
        const FBox Bounds = Mesh.GetBoundingBox();
        const FVector Scale = Size / Bounds.GetSize().ComponentMax(FVector(1.));
        Piece.SetActorScale3D(Scale);
        Piece.SetActorLocationAndRotation(Centre - Rotation.RotateVector(Bounds.GetCenter()*Scale), Rotation);
    }
}

FBSOdycerHousing::FBSOdycerHousing(AActor& Mode, APlayerController& PC, FBSOdycerZone& InZone,
    const FString& Key, TFunction<bool()> Live, TFunction<void()> Lost)
    : Owner(&Mode), Player(&PC), Zone(InZone), Session(Key), IsLive(MoveTemp(Live)), OnLost(MoveTemp(Lost))
{
}

FBSOdycerHousing::~FBSOdycerHousing()
{
    ClearDecor();
    Clear(Room);
    Clear(Door);
    if (Overlay && Player.IsValid() && Player->GetWorld())
        if (auto* View = Player->GetWorld()->GetGameViewport()) View->RemoveViewportWidgetContent(Overlay.ToSharedRef());
}

TStatId FBSOdycerHousing::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(FBSOdycerHousing, STATGROUP_Tickables);
}

UWorld* FBSOdycerHousing::GetTickableGameObjectWorld() const
{
    return Owner.IsValid() ? Owner->GetWorld() : nullptr;
}

void FBSOdycerHousing::Notice(const TCHAR* Fr, const TCHAR* En)
{
    if (!*Fr)
    {
        if (Overlay) Overlay->SetVisibility(EVisibility::Collapsed);
        return;
    }
    if (!Overlay)
    {
        UWorld* World = GetTickableGameObjectWorld();
        if (!World || !World->GetGameViewport()) return;
        Overlay = SNew(SOverlay)
            + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(
                TAttribute<FMargin>::CreateLambda([Weak = AsWeak()]()
                {
                    const auto Self = Weak.Pin();
                    return FMargin(0,0,0,Self && Self->bInside ? 12.f : 110.f);
                }))
            [
                SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                .BorderBackgroundColor(FLinearColor(.025f,.042f,.052f,.96f)).Padding(FMargin(24,12))
                [
                    SAssignNew(Label, STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 15))
                    .ColorAndOpacity(FLinearColor(1.f,.82f,.47f))
                ]
            ];
        World->GetGameViewport()->AddViewportWidgetContent(Overlay.ToSharedRef(), 60);
    }
    Label->SetText(FText::FromString(FBSText::GetLanguage().StartsWith(TEXT("fr")) ? Fr : En));
    Overlay->SetVisibility(EVisibility::HitTestInvisible);
}

void FBSOdycerHousing::Clear(TArray<TWeakObjectPtr<AActor>>& Pieces)
{
    for (auto& Piece : Pieces) if (Piece.IsValid()) Piece->Destroy();
    Pieces.Reset();
}

bool FBSOdycerHousing::Build(bool bInterior)
{
    UWorld* World = GetTickableGameObjectWorld();
    if (!World) return false;
    auto& Pieces = bInterior ? Room : Door;
    const FVector Base = Zone.Project(bInterior ? BSHome::Origin : Threshold);
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    auto Surface = [](const TCHAR* Name)
    {
        const FString Id = FString(TEXT("MI_Village_")) + Name;
        return LoadObject<UMaterialInterface>(nullptr, *(TEXT("/Game/BrokenSky/Environment/Village/Shared/") + Id + TEXT(".") + Id));
    };
    auto* Wood = Surface(TEXT("Wood"));
    auto* Stone = Surface(TEXT("GreyStone"));
    auto* Iron = Surface(TEXT("Iron"));
    auto* Canvas = Surface(TEXT("Canvas"));
    if (!Cube || !Wood || !Stone || !Iron || !Canvas) return false;
    bool bReady = true;
    auto Place = [&](UStaticMesh* Mesh, UMaterialInterface* Material, FVector Centre, FVector Size, double Tilt = 0.)
    {
        if (!Mesh) return;
        auto* Piece = World->SpawnActor<AStaticMeshActor>();
        if (!Piece) { bReady = false; return; }
        Pieces.Add(Piece);
        Piece->SetActorEnableCollision(false);
        auto* Component = Piece->GetStaticMeshComponent();
        Component->SetMobility(EComponentMobility::Movable);
        Component->SetStaticMesh(Mesh);
        if (Material) Component->SetMaterial(0, Material);
        BSHome::Fit(*Piece, *Mesh, Base + Centre, Size, FRotator(Tilt,0,0));
    };
    auto Prop = [&](const TCHAR* Name, FVector Centre, FVector Size)
    {
        Place(BSHome::PropMesh(Name), nullptr, Centre, Size);
    };
    if (!bInterior)
    {
        Place(Cube, Stone, {0,0,2}, {240,96,12});
        Place(Cube, Wood, {0,0,114}, {148,18,216});
        for (int Sign : {-1,1})
        {
            Place(Cube, Stone, {Sign*86.,0,118}, {28,54,232});
            Place(Cube, Wood, {Sign*52.,0,264}, {135,68,18}, -Sign*30.);
            Prop(TEXT("LanternGround"), {Sign*97.,34,48}, {28,28,80});
        }
        Place(Cube,Wood,{0,0,228},{208,64,20});
        for (double Height : {43.,181.}) Place(Cube,Iron,{0,11,Height},{142,5,9});
        Place(Cube,Iron,{45,16,101},{9,12,22});
        Prop(TEXT("FlowerPots"), {-146,0,40}, {78,68,80});
        return bReady;
    }

    Place(Cube,Stone,{0,0,-42},{2900,2600,72});
    if (Area == 3)
    {
        // Border planting outside the walkable plot, with a central path.
        auto* Paving = Surface(TEXT("Paving"));
        auto* Straw = Surface(TEXT("Straw"));
        if (!Paving || !Straw) return false;
        Place(Cube,Theme == 2 ? Wood : Straw,{0,0,-6},{1060,880,12});
        for (int Row = -4; Row <= 4; ++Row)
            Place(Cube,Paving,{0,Row*76.,.8},{123,74,1.6});
        for (int Sign : {-1,1})
        {
            Place(Cube,Wood,{Sign*457.,0,41},{13,764,82});
            Place(Cube,Wood,{Sign*264.,-385,41},{402,13,82});
            for (int Row = -2; Row <= 2; ++Row)
            {
                Place(Cube,Wood,{Sign*457.,Row*186.,52},{23,23,104});
                Prop(Theme == 2 ? TEXT("FlowerTub") : TEXT("FlowerBedRound"),
                    {Sign*419.,Row*132.,32},{55,91,64});
            }
            Prop(Theme == 1 ? TEXT("KitchenGarden") : Theme == 2 ? TEXT("FlowerBox") : TEXT("FlowerBed"),
                {Sign*235.,-321,42},{288,102,84});
            Prop(TEXT("LanternGround"),{Sign*77.,-315,61},{34,34,122});
        }
    }
    else
    {
        for (int Row = -6; Row <= 6; ++Row)
            Place(Cube,Wood,{0,Row*45.,-4},{820,44.5,8});
        if (Area != 2) Place(Cube,Canvas,{0,0,1},{348,270,2});
        else Place(Cube,Stone,{0,0,1},{348,270,2});
        for (int Sign : {-1,1})
        {
            Place(Cube,Stone,{Sign*412.,0,187},{24,610,374});
            Place(Cube,Wood,{Sign*398.,0,37},{12,584,74});
            Place(Cube,Wood,{Sign*398.,0,345},{15,610,26});
            Place(Cube,Wood,{Sign*157.,0,3},{6,258,1});
        }
        // The rear alcove sits beyond the editable floor, keeping its entire
        // 21 x 15 grid and the protected doorway clear.
        if (Area == 1 || Area == 2)
        {
            Place(Cube,Wood,{0,-327,-4},{820,100,8});
            Place(Cube,Stone,{0,-389,190},{850,25,380});
            for (int Sign : {-1,1})
            {
                Place(Cube,Stone,{Sign*412.,-339,187},{24,95,374});
                Place(Cube,Wood,{Sign*92.,-321,165},{18,110,330});
                Prop(TEXT("LanternGround"),{Sign*360.,-308,52},{42,42,104});
            }
            if (Area == 1)
            {
                Place(Cube,Wood,{-226,-321,22},{208,100,44});
                Place(Cube,Canvas,{-226,-321,55},{201,95,23});
                Place(Cube,Canvas,{-294,-321,74},{47,78,15});
                Place(Cube,Wood,{-331,-321,52},{10,102,104});
                Place(Cube,Wood,{222,-323,49},{180,85,98});
                for (double Height : {25.,72.}) Place(Cube,Iron,{222,-278,Height},{28,6,7});
                Prop(TEXT("FlowerPots"),{220,-324,128},{65,55,60});
            }
            else
            {
                Prop(TEXT("PorchTable"),{-225,-317,44},{200,86,88});
                Prop(TEXT("WeaponRack"),{-225,-355,161},{185,37,146});
                Prop(TEXT("Woodpile"),{222,-321,56},{190,92,112});
            }
        }
        else Place(Cube,Stone,{0,-304,190},{850,25,380});
        Place(Cube,Wood,{0,-286,345},{820,24,26});
        for (int Beam = -2; Beam <= 2; ++Beam)
            Place(Cube,Wood,{Beam*192.,-281,181},{24,27,362});
        Place(Cube,Wood,{0,-269,125},{147,12,250});
        for (double Height : {42.,205.}) Place(Cube,Iron,{0,-259,Height},{142,6,9});
    }
    const FVector Eye = Base + FVector(0,715,650);
    auto* Camera = World->SpawnActor<ACameraActor>(Eye, (Base+FVector(0,0,60)-Eye).Rotation());
    if (!Camera) return false;
    Camera->GetCameraComponent()->SetFieldOfView(61.f);
    Pieces.Add(Camera);
    RoomCamera = Camera;
    return bReady;
}

void FBSOdycerHousing::ClearDecor()
{
    for (auto& Pair : Furniture) if (Pair.Value.IsValid()) Pair.Value->Destroy();
    Furniture.Empty();
    if (Highlight.IsValid()) Highlight->Destroy();
    Highlight.Reset();
    Layout.Empty();
    Elsewhere.Empty();
    Selected = Limit = 0;
    Revision = 0;
    bEditing = bStorage = bPreview = false;
}

bool FBSOdycerHousing::ReadDecor(const FBSNetAnswer& Reply)
{
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    const int64 NewLimit = Reply.Int(TEXT("limit"));
    const int64 NewRevision = Reply.Int(TEXT("revision"), -1);
    if (!Reply.Body->TryGetArrayField(TEXT("items"), Rows) || Rows->Num() > 100 ||
        NewLimit < 1 || NewLimit > 100 || NewRevision < 0 || NewRevision > MAX_uint32) return false;
    TMap<int32, FIntVector> Saved;
    for (const auto& Row : *Rows)
    {
        const TArray<TSharedPtr<FJsonValue>>* Fields = nullptr;
        if (!Row || !Row->TryGetArray(Fields) || Fields->Num() != 4) return false;
        int32 Parts[4];
        for (int32 I = 0; I < 4; ++I)
            if (!(*Fields)[I] || !(*Fields)[I]->TryGetNumber(Parts[I])) return false;
        if (Parts[0] < 1 || Parts[0] > 100 || Saved.Contains(Parts[0]) ||
            Parts[1] < -10 || Parts[1] > 10 || Parts[2] < -7 || Parts[2] > 7 ||
            Parts[3] < 0 || Parts[3] > 3) return false;
        Saved.Add(Parts[0], FIntVector(Parts[1], Parts[2], Parts[3]));
    }
    if (Reply.Int(TEXT("area")) != Area) return false;
    TSet<int32> Reserved;
    const TArray<TSharedPtr<FJsonValue>>* Others = nullptr;
    if (Reply.Body->TryGetArrayField(TEXT("elsewhere"), Others))
    {
        for (const auto& Value : *Others)
        {
            int32 Id = 0;
            if (!Value || !Value->TryGetNumber(Id) || Id < 1 || Id > 100 || Saved.Contains(Id) || Reserved.Contains(Id))
                return false;
            Reserved.Add(Id);
        }
    }
    Elsewhere = MoveTemp(Reserved);
    Revision = static_cast<uint32>(NewRevision);
    Limit = static_cast<int32>(NewLimit);
    Layout = MoveTemp(Saved);
    const FString Result = Reply.Text(TEXT("result"));
    // A rejected location can be corrected in place. A stale selection must
    // be discarded, including after an ambiguous acknowledgement.
    if (Result != TEXT("blocked"))
    {
        bPreview = false;
        if (bEditing)
        {
            bStorage = Layout.IsEmpty();
            if (!Layout.Contains(Selected)) SelectPiece(1);
        }
    }
    RefreshDecor(Result);
    return true;
}

void FBSOdycerHousing::SelectPiece(int32 Direction)
{
    // Storage groups duplicates, selecting the first available serial number.
    int32 Candidate = Selected;
    Selected = 0;
    for (int32 Step = 0; Step < (bStorage ? 10 : 100); ++Step)
    {
        Candidate = (Candidate + Direction + 99) % 100 + 1;
        if (!bStorage && Layout.Contains(Candidate)) { Selected = Candidate; return; }
        if (bStorage)
        {
            for (int32 Id = (Candidate - 1) % 10 + 1; Id <= 100; Id += 10)
                if (!Layout.Contains(Id) && !Elsewhere.Contains(Id)) { Selected = Id; return; }
        }
    }
}

void FBSOdycerHousing::RefreshDecor(const FString& Result)
{
    UWorld* World = GetTickableGameObjectWorld();
    if (!World) return;
    const FVector Base = Zone.Project(BSHome::Origin);
    if (Highlight.IsValid()) Highlight->SetActorHiddenInGame(true);
    auto Spawn = [World](UStaticMesh* Mesh) -> AStaticMeshActor*
    {
        if (!Mesh) return nullptr;
        auto* Actor = World->SpawnActor<AStaticMeshActor>();
        if (!Actor) return nullptr;
        Actor->SetActorEnableCollision(false);
        Actor->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);
        Actor->GetStaticMeshComponent()->SetStaticMesh(Mesh);
        return Actor;
    };
    for (int32 Id = 1; Id <= 100; ++Id)
    {
        const FIntVector* Pose = bPreview && Id == Selected ? &Preview : Layout.Find(Id);
        if (!Pose)
        {
            if (auto* Old = Furniture.Find(Id))
            {
                if (Old->IsValid()) (*Old)->Destroy();
                Furniture.Remove(Id);
            }
            continue;
        }
        const auto& Model = BSHome::Models[(Id-1)%10];
        auto& Ref = Furniture.FindOrAdd(Id);
        if (!Ref.IsValid()) Ref = Spawn(BSHome::PropMesh(Model.Asset));
        if (!Ref.IsValid())
        {
            Notice(TEXT("Meuble indisponible. Retour dans la vallée."), TEXT("Missing furniture. Returning to the valley."));
            bExit = true;
            return;
        }
        const FVector Floor = Base + FVector(Pose->X*32., Pose->Y*32., 2.);
        const FRotator Rotation(0., Pose->Z*90., 0.);
        UStaticMesh* Mesh = CastChecked<AStaticMeshActor>(Ref.Get())->GetStaticMeshComponent()->GetStaticMesh();
        BSHome::Fit(*Ref.Get(), *Mesh, Floor + FVector(0,0,Model.Size.Z*.5), Model.Size, Rotation);
        if (bEditing && Id == Selected)
        {
            if (!Highlight.IsValid()) Highlight = Spawn(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
            if (Highlight.IsValid())
            {
                Highlight->SetActorHiddenInGame(false);
                Highlight->SetActorScale3D(FVector((Model.Size.X+12.)*.01, (Model.Size.Y+12.)*.01, .012));
                Highlight->SetActorLocationAndRotation(Floor + FVector(0,0,1.3), Rotation);
            }
        }
    }
    if (bPlan) { ShowPlan(); return; }
    if (!bEditing)
    {
        FString Fr = BSHome::AreaName(Area, true), En = BSHome::AreaName(Area, false);
        Fr += bGuest ? TEXT("    ·    En visite    [P] Plan et travaux    [Échap] Vallée")
                     : TEXT("    [P] Plan et travaux    [B] Décorer    [Inser] Invités    [Échap] Vallée");
        En += bGuest ? TEXT("    ·    Visiting    [P] Floor plan    [Esc] Valley")
                     : TEXT("    [P] Floor plan    [B] Decorate    [Insert] Guests    [Esc] Valley");
        Notice(*Fr, *En);
        return;
    }
    const bool Fr = FBSText::GetLanguage().StartsWith(TEXT("fr"));
    FString Line = Fr ? TEXT("Pièce") : TEXT("Room");
    if (bStorage) Line = Fr ? TEXT("Réserve") : TEXT("Storage");
    Line += FString::Printf(TEXT("  ·  %d / %d    "), Layout.Num()+Elsewhere.Num(), Limit);
    if (Selected)
    {
        const auto& Model = BSHome::Models[(Selected-1)%10];
        Line += Fr ? Model.Fr : Model.En;
        if (bStorage)
        {
            int32 Stock = 0;
            for (int32 Id = (Selected-1)%10 + 1; Id <= 100; Id += 10) if (!Layout.Contains(Id) && !Elsewhere.Contains(Id)) ++Stock;
            Line += FString::Printf(TEXT("  × %d"), Stock);
        }
        else Line += FString::Printf(TEXT("  #%d"), Selected);
        if (bPreview) Line += FString::Printf(TEXT("    (%d, %d)    %d°"), Preview.X, Preview.Y, Preview.Z*90);
    }
    else Line += Fr ? TEXT("Vide") : TEXT("Empty");
    if (Result == TEXT("blocked")) Line += Fr ? TEXT("    Emplacement bloqué") : TEXT("    Space blocked");
    else if (Result == TEXT("limit")) Line += Fr ? TEXT("    Limite atteinte") : TEXT("    Limit reached");
    else if (Result == TEXT("state") || Result == TEXT("stale")) Line += Fr ? TEXT("    Disposition actualisée") : TEXT("    Layout refreshed");
    else if (Result == TEXT("ok")) Line += Fr ? TEXT("    Synchronisé") : TEXT("    Synced");
    if (bPreview)
        Line += Fr ? TEXT("\nFlèches · Déplacer    [R] Tourner    [Entrée] Enregistrer    [Échap] Annuler")
                   : TEXT("\nArrows · Move    [R] Rotate    [Enter] Save    [Esc] Cancel");
    else
    {
        Line += Fr ? TEXT("\n[Tab] Pièce / Réserve    [← →] Choisir    [Échap] Fermer")
                   : TEXT("\n[Tab] Room / Storage    [← →] Select    [Esc] Close");
        if (Selected && bStorage) Line += Fr ? TEXT("\n[Entrée] Placer") : TEXT("\n[Enter] Place");
        if (Selected && !bStorage) Line += Fr ? TEXT("\n[Entrée] Déplacer ou tourner    [Retour arrière] Ranger")
                                                : TEXT("\n[Enter] Move or rotate    [Backspace] Store");
    }
    Notice(*Line, *Line);
}

bool FBSOdycerHousing::EditInput()
{
    auto Pressed = [this](const FKey& Key) { return Player->WasInputKeyJustPressed(Key); };
    if (!bEditing)
    {
        if (!Pressed(EKeys::B) || !Limit) return false;
        bEditing = true;
        bStorage = Layout.IsEmpty();
        Selected = 0;
        SelectPiece(1);
    }
    else if (Pressed(EKeys::Escape))
    {
        if (bPreview) bPreview = false;
        else bEditing = false;
    }
    else if (bPreview)
    {
        if (Pressed(EKeys::Enter))
        {
            const TCHAR* Verb = bStorage ? TEXT("place") : TEXT("move");
            FString Command = FString::Printf(TEXT("%s %u %d %d %d %d"), Verb, Revision, Selected, Preview.X, Preview.Y, Preview.Z);
            if (Area) Command += FString::Printf(TEXT(" %d"), Area);
            Send(Command);
            return true;
        }
        if (Pressed(EKeys::R)) Preview.Z = (Preview.Z+1)%4;
        else if (Pressed(EKeys::Left)) Preview.X = FMath::Max(-10, Preview.X-1);
        else if (Pressed(EKeys::Right)) Preview.X = FMath::Min(10, Preview.X+1);
        else if (Pressed(EKeys::Up)) Preview.Y = FMath::Max(-7, Preview.Y-1);
        else if (Pressed(EKeys::Down)) Preview.Y = FMath::Min(7, Preview.Y+1);
        else return false;
    }
    else if (Pressed(EKeys::Tab))
    {
        bStorage = !bStorage;
        Selected = 0;
        SelectPiece(1);
    }
    else if (Pressed(EKeys::Left)) SelectPiece(-1);
    else if (Pressed(EKeys::Right)) SelectPiece(1);
    else if (Selected && Pressed(EKeys::Enter))
    {
        bPreview = true;
        Preview = bStorage ? FIntVector::ZeroValue : Layout.FindChecked(Selected);
    }
    else if (Selected && !bStorage && Pressed(EKeys::BackSpace))
    {
        FString Command = FString::Printf(TEXT("store %u %d"), Revision, Selected);
        if (Area) Command += FString::Printf(TEXT(" %d"), Area);
        Send(Command);
        return true;
    }
    else return false;
    RefreshDecor();
    return true;
}

bool FBSOdycerHousing::RebuildArea()
{
    Clear(Room);
    if (!Build(true))
    {
        bExit = true;
        return false;
    }
    Player->SetViewTarget(RoomCamera.Get());
    return true;
}

void FBSOdycerHousing::ReadPlan(const FBSNetAnswer& Reply)
{
    bPlan = true;
    const uint32 NewRevision = static_cast<uint32>(Reply.Int(TEXT("revision")));
    if (PlanRevision != NewRevision) bConfirmBuild = false;
    PlanRevision = NewRevision;
    PlanResult = Reply.Text(TEXT("result"));
    Level = static_cast<int32>(Reply.Int(TEXT("level")));
    Areas = static_cast<int32>(Reply.Int(TEXT("mask")));
    Project = static_cast<int32>(Reply.Int(TEXT("job")));
    Duration = static_cast<int32>(Reply.Int(TEXT("duration")));
    SecondsLeft = static_cast<int32>(Reply.Int(TEXT("seconds")));
    Due = FPlatformTime::Seconds() + SecondsLeft;
    bHostPresent = Reply.Body->GetBoolField(TEXT("owner_present"));
    bExtensions = Reply.Body->GetBoolField(TEXT("extensions"));
    bGarden = Reply.Body->GetBoolField(TEXT("garden"));
    bHelp = Reply.Body->GetBoolField(TEXT("helper"));
    bOffline = Reply.Body->GetBoolField(TEXT("offline"));
    const int32 NewTheme = static_cast<int32>(Reply.Int(TEXT("theme")));
    if (Theme != NewTheme)
    {
        Theme = NewTheme;
        if (Area == 3 && !RebuildArea()) return;
    }
    ShowPlan();
}

void FBSOdycerHousing::ShowPlan()
{
    const bool Fr = FBSText::GetLanguage().StartsWith(TEXT("fr"));
    const double Now = FPlatformTime::Seconds();
    NextCountdown = Now + .5;
    const TCHAR* Gardens[] = {Fr ? TEXT("Fleuri") : TEXT("Flowers"),
        Fr ? TEXT("Potager") : TEXT("Kitchen garden"), Fr ? TEXT("Terrasse") : TEXT("Deck")};
    FString Line = FString::Printf(TEXT("%s %d"), Fr ? TEXT("Maison · Niveau") : TEXT("House · Level"), Level);
    if (Project)
    {
        const bool bFrozen = !bOffline && !bHostPresent;
        const int32 Left = bFrozen ? SecondsLeft : FMath::Max(0, FMath::CeilToInt(Due - Now));
        Line += FString::Printf(TEXT("    %s    %02d:%02d:%02d"), BSHome::AreaName(Project, Fr),
            Left / 3600, (Left / 60) % 60, Left % 60);
        if (bFrozen) Line += Fr ? TEXT(" · En pause") : TEXT(" · Paused");
        else if (!bOffline) Line += Fr ? TEXT(" · Présence du propriétaire") : TEXT(" · Owner at home");
        if (bHelp) Line += Fr ? TEXT("    [H] Aider") : TEXT("    [H] Help");
    }
    Line += TEXT("\n");
    for (int32 I = 0; I < 4; ++I)
    {
        const FString Name = BSHome::AreaName(I, Fr);
        Line += (Choice == I ? TEXT(" [ ") + Name + TEXT(" ] ") : TEXT("   ") + Name + TEXT("   "));
    }
    Line += TEXT("\n");
    const bool Open = (Areas & (1 << Choice)) != 0;
    if (Choice == 3 && !bGarden)
        Line += Fr ? TEXT("Jardin désactivé") : TEXT("Garden disabled");
    else if (Open)
    {
        if (Choice == Area) Line += Fr ? TEXT("Vous êtes ici") : TEXT("You are here");
        else Line += Fr ? TEXT("[Entrée] Rejoindre") : TEXT("[Enter] Go there");
        if (Choice == 3)
        {
            Line += FString::Printf(TEXT("    ·    %s"), Gardens[Theme]);
            if (Area == 3 && !bGuest) Line += Fr ? TEXT("    [R] Changer l’aménagement") : TEXT("    [R] Change garden style");
        }
    }
    else if (Choice == Project) Line += Fr ? TEXT("Travaux en cours") : TEXT("Under construction");
    else if (bGuest) Line += Fr ? TEXT("À construire par le propriétaire") : TEXT("Owner can build this");
    else if (Project) Line += Fr ? TEXT("Terminez d’abord le chantier en cours") : TEXT("Finish the current project first");
    else if (Choice != 3 && !bExtensions) Line += Fr ? TEXT("Extensions désactivées") : TEXT("Extensions disabled");
    else
    {
        Line += bConfirmBuild ? (Fr ? TEXT("[Entrée] Confirmer les travaux") : TEXT("[Enter] Confirm construction"))
            : (Fr ? TEXT("[Entrée] Construire") : TEXT("[Enter] Build"));
        Line += FString::Printf(TEXT("    ·    %02d:%02d:%02d"), Duration / 3600, (Duration / 60) % 60, Duration % 60);
    }
    if (PlanResult == TEXT("helped")) Line += Fr ? TEXT("    Aide enregistrée") : TEXT("    Help recorded");
    if (PlanResult == TEXT("stale")) Line += Fr ? TEXT("    Plan actualisé") : TEXT("    Plan refreshed");
    if (PlanResult == TEXT("completed")) Line += Fr ? TEXT("    Travaux terminés") : TEXT("    Construction complete");
    if (PlanResult == TEXT("already")) Line += Fr ? TEXT("    Déjà effectué") : TEXT("    Already done");
    Line += Fr ? TEXT("\n[← →] Choisir    [Échap] Retour") : TEXT("\n[← →] Select    [Esc] Back");
    Notice(*Line, *Line);
}

bool FBSOdycerHousing::PlanInput()
{
    auto Pressed = [this](const FKey& Key) { return Player->WasInputKeyJustPressed(Key); };
    if (!bPlan)
    {
        if (!Pressed(EKeys::P)) return false;
        Choice = Area;
        bConfirmBuild = false;
        Send(TEXT("plan"));
        return true;
    }
    if (Pressed(EKeys::Escape) || Pressed(EKeys::P))
    {
        if (bConfirmBuild) { bConfirmBuild = false; ShowPlan(); }
        else { bPlan = false; RefreshDecor(); }
        return true;
    }
    if (Pressed(EKeys::Left) || Pressed(EKeys::Right))
    {
        Choice = (Choice + (Pressed(EKeys::Left) ? 3 : 1)) % 4;
        bConfirmBuild = false;
        PlanResult.Reset();
        ShowPlan();
        return true;
    }
    if (bGuest && bHelp && Pressed(EKeys::H))
    {
        Send(FString::Printf(TEXT("help %u"), PlanRevision));
        return true;
    }
    if (Area == 3 && Choice == 3 && !bGuest && bGarden && Pressed(EKeys::R))
    {
        Send(FString::Printf(TEXT("land %u %d"), PlanRevision, (Theme + 1) % 3));
        return true;
    }
    if (Pressed(EKeys::Enter) && (Choice != 3 || bGarden))
    {
        if (Areas & (1 << Choice))
        {
            bPlan = false;
            if (Area == Choice) RefreshDecor();
            else Send(FString::Printf(TEXT("room %d"), Choice));
        }
        else if (!bGuest && !Project && (Choice == 3 || bExtensions))
        {
            if (!bConfirmBuild) { bConfirmBuild = true; ShowPlan(); }
            else
            {
                bConfirmBuild = false;
                Send(FString::Printf(TEXT("build %u %d"), PlanRevision, Choice));
            }
        }
        return true;
    }
    if (Project && FPlatformTime::Seconds() >= NextCountdown) ShowPlan();
    return false;
}

void FBSOdycerHousing::ShowGuests(const FString& Result)
{
    const bool Fr = FBSText::GetLanguage().StartsWith(TEXT("fr"));
    FString Line = Fr ? TEXT("Invités") : TEXT("Guests");
    int32 Count = 0;
    for (const auto& Row : Guests) if (Row.State != TEXT("available")) ++Count;
    Line += FString::Printf(TEXT("    %d / %d"), Count, GuestLimit);
    if (Result == TEXT("sent")) Line += Fr ? TEXT("    Invitation envoyée") : TEXT("    Invitation sent");
    if (Result == TEXT("removed")) Line += Fr ? TEXT("    Accès retiré") : TEXT("    Access removed");
    if (Result == TEXT("full")) Line += Fr ? TEXT("    Complet") : TEXT("    Full");
    if (Result == TEXT("unavailable")) Line += Fr ? TEXT("    Indisponible") : TEXT("    Unavailable");
    if (!GuestLimit) Line += Fr ? TEXT("    Visites désactivées") : TEXT("    Visits disabled");
    else if (Guests.IsEmpty()) Line += Fr ? TEXT("    Aucun joueur disponible") : TEXT("    No available players");
    else
    {
        const auto& Row = Guests[GuestIndex];
        Line += FString::Printf(TEXT("\n[← →]   %d/%d    %s    "), GuestIndex+1, Guests.Num(), *Row.Name);
        if (Row.State == TEXT("inside")) Line += Fr ? TEXT("En visite · [Suppr] Raccompagner") : TEXT("Visiting · [Delete] End visit");
        else if (Row.State == TEXT("pending")) Line += Fr ? TEXT("En attente · [Suppr] Annuler") : TEXT("Pending · [Delete] Cancel");
        else Line += Fr ? TEXT("[Entrée] Inviter") : TEXT("[Enter] Invite");
    }
    Line += Fr ? TEXT("\n[Inser] Actualiser    [Échap] Fermer") : TEXT("\n[Insert] Refresh    [Esc] Close");
    if (NextPage) Line += Fr ? TEXT("    [Tab] Suite") : TEXT("    [Tab] Next page");
    Notice(*Line, *Line);
}

bool FBSOdycerHousing::GuestInput()
{
    auto Pressed = [this](const FKey& Key) { return Player->WasInputKeyJustPressed(Key); };
    if (Pressed(EKeys::Insert))
    {
        bGuestMenu = true;
        Send(TEXT("guests"));
        return true;
    }
    if (!bGuestMenu) return false;
    if (NextPage && Pressed(EKeys::Tab))
    {
        Send(FString::Printf(TEXT("page %lld"), NextPage));
        return true;
    }
    if (Pressed(EKeys::Escape))
    {
        bGuestMenu = false;
        RefreshDecor();
        return true;
    }
    if (Guests.IsEmpty()) return false;
    const auto& Row = Guests[GuestIndex];
    if (Pressed(EKeys::Left) || Pressed(EKeys::Right))
    {
        GuestIndex = (GuestIndex + Guests.Num() + (Pressed(EKeys::Left) ? -1 : 1)) % Guests.Num();
        ShowGuests();
    }
    else if (Pressed(EKeys::Enter) && Row.State == TEXT("available"))
        Send(FString::Printf(TEXT("invite %lld"), Row.Id));
    else if (Pressed(EKeys::Delete) && Row.State != TEXT("available"))
        Send(FString::Printf(TEXT("cancel %lld"), Row.Id));
    else return false;
    return true;
}

void FBSOdycerHousing::ShowInvitation(bool bNear, double Now)
{
    const bool Fr = FBSText::GetLanguage().StartsWith(TEXT("fr"));
    const int32 Seconds = FMath::CeilToInt(OfferUntil - Now);
    FString Line = Fr ? FString::Printf(TEXT("Invitation de %s   ·   %d s\n"), *HostName, Seconds)
                      : FString::Printf(TEXT("%s invites you home   ·   %d s\n"), *HostName, Seconds);
    if (bDirect) Line += Fr ? TEXT("[Inser] Accès direct    ") : TEXT("[Insert] Go now    ");
    if (bNear) Line += Fr ? TEXT("[Fin] Visiter par la porte") : TEXT("[End] Visit via door");
    else if (bGate || !bDirect) Line += Fr ? TEXT("Rejoignez la porte du village") : TEXT("Go to the village door");
    else Line += Fr ? TEXT("[Fin] Passer par le village") : TEXT("[End] Go via village");
    Line += Fr ? TEXT("    [Suppr] Refuser") : TEXT("    [Delete] Decline");
    if (bNear) Line += Fr ? TEXT("\n[Début] Ma maison") : TEXT("\n[Home] My house");
    Notice(*Line, *Line);
}

bool FBSOdycerHousing::Input(const FVector& Confirmed, bool bFree, bool bPending, double Now)
{
    if (bDisabled || !Player.IsValid() || !Owner.IsValid()) return false;
    if (Door.IsEmpty())
    {
        if (!bBusy && Now >= Next) Send(TEXT("door"));
        return false;
    }
    const bool bNear = bFree && FVector::DistSquared2D(Confirmed, Threshold) <= 250.*250.
        && FMath::Abs(Confirmed.Z - Threshold.Z) <= 150.;
    if (Ticket && Now >= OfferUntil)
    {
        Ticket = 0;
        QueuedVisit.Reset();
    }
    if (!bFree)
    {
        QueuedVisit.Reset();
        bQueued = false;
        Notice(TEXT(""),TEXT(""));
        return false;
    }
    if (Ticket)
    {
        if (Player->WasInputKeyJustPressed(EKeys::Delete)) QueuedVisit = TEXT("decline");
        else if (bDirect && Player->WasInputKeyJustPressed(EKeys::Insert)) QueuedVisit = TEXT("direct");
        else if (Player->WasInputKeyJustPressed(EKeys::End))
        {
            bGate = true;
            if (bNear) QueuedVisit = TEXT("gate");
        }
        if (Now >= MessageUntil) ShowInvitation(bNear, Now);
    }
    if (!QueuedVisit.IsEmpty())
    {
        if (bBusy || bPending) return true;
        bQueued = false;
        if (QueuedVisit != TEXT("decline"))
        {
            ReturnPoint = Confirmed;
            bPaused = true;
            Owner->SetActorTickEnabled(false);
            Notice(TEXT("Ouverture de la porte…"), TEXT("Opening the door…"));
        }
        const FString Request = FString::Printf(TEXT("%s %lld"), *QueuedVisit, Ticket);
        QueuedVisit.Reset();
        Send(Request);
        return true;
    }
    if (!bBusy && !bPending && Now >= PollAt && !bQueued && !Player->WasInputKeyJustPressed(EKeys::Home))
    {
        PollAt = Now + 3.;
        Send(TEXT("inbox"));
    }
    if (!bNear)
    {
        bQueued = false;
        if (!Ticket && Now >= MessageUntil) Notice(TEXT(""),TEXT(""));
        return false;
    }
    if (!Ticket && Now >= MessageUntil)
        Notice(TEXT("Porte des maisons    ·    [Début]  Entrer"), TEXT("Village homes    ·    [Home]  Enter"));
    bQueued |= Player->WasInputKeyJustPressed(EKeys::Home);
    if (!bQueued) return false;
    // Do not race a move that has already been sent to the TLS session.
    if (!bBusy && !bPending)
    {
        bQueued = false;
        ReturnPoint = Confirmed;
        bPaused = true;
        Owner->SetActorTickEnabled(false);
        Notice(TEXT("Ouverture de la porte…"), TEXT("Opening the door…"));
        Send(TEXT("enter"));
    }
    return true;
}

void FBSOdycerHousing::Send(const FString& Verb)
{
    if (bBusy) return;
    bBusy = true;
    auto Request = MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("session"), Session);
    Request->SetStringField(TEXT("action"), TEXT("housing.") + Verb);
    const TWeakPtr<FBSOdycerHousing> Weak = AsShared();
    FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/uo/friends"), Request,
        [Weak](const FBSNetAnswer& Reply)
        {
            if (const auto Self = Weak.Pin()) Self->Receive(Reply);
        }, 5.f);
}

void FBSOdycerHousing::Receive(const FBSNetAnswer& Reply)
{
    bBusy = false;
    if (!IsLive() || !Player.IsValid()) return;
    const double Now = FPlatformTime::Seconds();
    if (!Reply.bOk || !Reply.Body)
    {
        if (!bPaused) { Next = Now + 30.; return; }
        // An acknowledgement may be lost after the transition. Read the
        // actual state before resuming valley inputs. Never repeat a claim.
        if (RetryUntil == 0.) RetryUntil = Now + 22.;
        if (Now >= RetryUntil) { Resume(); OnLost(); return; }
        Notice(TEXT("Vérification de la porte…"), TEXT("Checking the door…"));
        bRecover = true;
        Next = Now + 1.;
        return;
    }
    const bool bResync = bRecover;
    const FString Status = Reply.Text(TEXT("status"));
    // A successful portal probe alone does not recover the furniture snapshot.
    if (!bResync || Status != TEXT("inside") || bExit) RetryUntil = 0.;
    bRecover = false;
    if (Status == TEXT("plan") && bInside)
    {
        ReadPlan(Reply);
        return;
    }
    if (Status == TEXT("invitation"))
    {
        const int64 NewTicket = Reply.Int(TEXT("id"));
        if (Ticket != NewTicket)
        {
            QueuedVisit.Reset();
            bGate = false;
        }
        Ticket = NewTicket;
        HostName = Reply.Text(TEXT("name"));
        bDirect = Reply.Body->GetBoolField(TEXT("direct"));
        OfferUntil = Now + Reply.Int(TEXT("seconds"));
        return;
    }
    if (Status == TEXT("empty"))
    {
        Ticket = 0;
        QueuedVisit.Reset();
        return;
    }
    if (Status == TEXT("guests") && bInside && !bGuest)
    {
        Guests.Reset();
        for (const auto& Value : Reply.Body->GetArrayField(TEXT("rows")))
        {
            const auto& Row = Value->AsObject();
            Guests.Add(FGuestRow{static_cast<int64>(Row->GetNumberField(TEXT("id"))),
                Row->GetStringField(TEXT("name")), Row->GetStringField(TEXT("state"))});
        }
        GuestIndex = 0;
        NextPage = Reply.Int(TEXT("next"));
        GuestLimit = static_cast<int32>(Reply.Int(TEXT("limit")));
        ShowGuests(Reply.Text(TEXT("result")));
        return;
    }
    if (Status == TEXT("expired") || Status == TEXT("full") || Status == TEXT("unsafe") || Status == TEXT("door_only"))
    {
        if (bPaused) Resume();
        if (Status == TEXT("expired")) Ticket = 0;
        MessageUntil = Now + 2.;
        if (Status == TEXT("unsafe")) Notice(TEXT("Visite impossible en combat ou à terre."), TEXT("Cannot visit while fighting or downed."));
        else if (Status == TEXT("full")) Notice(TEXT("Maison complète."), TEXT("The house is full."));
        else if (Status == TEXT("door_only")) Notice(TEXT("Passez par la porte du village."), TEXT("Use the village door."));
        else Notice(TEXT("Invitation expirée ou annulée."), TEXT("Invitation expired or cancelled."));
        PollAt = Now;
        return;
    }
    if (Status == TEXT("decor") && bInside)
    {
        if (!ReadDecor(Reply)) bExit = true;
        Next = Now;
        return;
    }
    if (Status == TEXT("door"))
    {
        if (bPaused) Resume();
        Threshold = FVector(Reply.Body->GetNumberField(TEXT("z")), Reply.Body->GetNumberField(TEXT("x")),
            Reply.Body->GetNumberField(TEXT("y"))) * 100.;
        if (Door.IsEmpty() && !Build(false))
        {
            Clear(Door);
            Next = Now + 30.;
        }
        return;
    }
    if (Status == TEXT("unowned") && bPaused && !bInside)
    {
        ConfirmUntil = Now + 30.;
        Notice(TEXT("Votre première maison est gratuite    ·    [Entrée]  Acquérir    [Échap]  Annuler"),
            TEXT("Your first home is free    ·    [Enter]  Claim    [Esc]  Cancel"));
        return;
    }
    if (Status == TEXT("inside"))
    {
        if (!bPaused)
        {
            // Recover an existing private session, without a new acquisition.
            bPaused = true;
            Owner->SetActorTickEnabled(false);
        }
        // Project exchanges X and Y in the authored valley, including the
        // player model. The room meshes use world axes from the projected base.
        Ticket = 0;
        QueuedVisit.Reset();
        bGuest = false;
        Reply.Body->TryGetBoolField(TEXT("guest"), bGuest);
        if (bResync) bGuestMenu = bPlan = bConfirmBuild = false;
        const int32 NewArea = static_cast<int32>(Reply.Int(TEXT("area")));
        const int32 NewTheme = static_cast<int32>(Reply.Int(TEXT("theme")));
        const bool bNewArea = Area != NewArea;
        const bool bRebuild = bNewArea || (NewArea == 3 && Theme != NewTheme);
        Area = NewArea;
        Theme = NewTheme;
        auto Position = [this](const FJsonObject& State)
        {
            const double East = State.GetNumberField(TEXT("east")), South = State.GetNumberField(TEXT("south"));
            return BSHome::Origin + (Zone.bLoaded ? FVector(South,East,2.) : FVector(East,South,2.));
        };
        Target = Position(*Reply.Body);
        if (bInside && bRebuild)
        {
            if (bNewArea)
            {
                ClearDecor();
                Feet = Target;
            }
            if (!RebuildArea()) return;
        }
        RoomPeers.Reset();
        const TArray<TSharedPtr<FJsonValue>>* Peers = nullptr;
        if (Reply.Body->TryGetArrayField(TEXT("peers"), Peers))
            for (const auto& Value : *Peers)
            {
                const auto& Peer = Value->AsObject();
                RoomPeers.Add(FString::Printf(TEXT("home-%d"), Peer->GetIntegerField(TEXT("slot"))), Position(*Peer));
            }
        if (!bInside)
        {
            if (bExit || !Build(true))
            {
                Clear(Room);
                bExit = true;
                Send(TEXT("leave"));
                return;
            }
            bInside = true;
            PreviousCamera = Player->GetViewTarget();
            Player->SetViewTarget(RoomCamera.Get());
            if (auto* HUD = Player->GetHUD())
            {
                bHadHUD = HUD->bShowHUD;
                HUD->bShowHUD = false;
            }
            Feet = Target;
            Notice(TEXT("Chargement des meubles…"), TEXT("Loading furniture…"));
        }
        if (!bExit && (!Limit || bResync || (bGuest && Reply.Int(TEXT("revision")) != Revision))) Send(TEXT("decor"));
        else if (!bExit && bPlan && (Reply.Int(TEXT("plan_revision")) != PlanRevision ||
            Reply.Body->GetBoolField(TEXT("owner_present")) != bHostPresent)) Send(TEXT("plan"));
        Next = Now + .095;
        return;
    }
    if (bPaused) Resume();
    if (Status == TEXT("disabled"))
    {
        bDisabled = true;
        Clear(Door);
    }
    if (Status == TEXT("too_far"))
    {
        MessageUntil = Now + 2.;
        Notice(TEXT("Rapprochez-vous de la porte."), TEXT("Move closer to the door."));
    }
}

void FBSOdycerHousing::Resume()
{
    if (bInside && Player.IsValid())
    {
        if (PreviousCamera.IsValid()) Player->SetViewTarget(PreviousCamera.Get());
        if (auto* HUD = Player->GetHUD()) HUD->bShowHUD = bHadHUD;
        if (IsLive()) Zone.UpdateView(GetTickableGameObjectWorld(), ReturnPoint, {}, 0.f);
    }
    ClearDecor();
    Clear(Room);
    RoomPeers.Reset();
    Guests.Reset();
    bGuest = bGuestMenu = false;
    bPlan = bConfirmBuild = false;
    Area = Theme = 0;
    PlanRevision = 0;
    PollAt = 0.;
    bInside = bPaused = bExit = bRecover = false;
    ConfirmUntil = RetryUntil = 0.;
    Notice(TEXT(""), TEXT(""));
    if (Owner.IsValid()) Owner->SetActorTickEnabled(true);
}

void FBSOdycerHousing::Tick(float DeltaTime)
{
    if (!IsLive() || !Player.IsValid())
    {
        if (bPaused) Resume();
        if (Overlay) Overlay->SetVisibility(EVisibility::Collapsed);
        Clear(Door);
        return;
    }
    if (!bPaused) return;
    const double Now = FPlatformTime::Seconds();
    const bool bCancel = Player->WasInputKeyJustPressed(EKeys::Escape);
    if (ConfirmUntil > 0.)
    {
        if (bCancel || Now >= ConfirmUntil) { Resume(); return; }
        if (Player->WasInputKeyJustPressed(EKeys::Enter))
        {
            ConfirmUntil = 0.;
            Notice(TEXT("Remise des clés…"), TEXT("Collecting your keys…"));
            Send(TEXT("claim"));
        }
        return;
    }
    if ((bCancel && !bEditing && !bGuestMenu && !bPlan) || (bInside && Player->WasInputKeyJustPressed(EKeys::Home))) bExit = true;
    if (bInside)
    {
        Feet = FMath::VInterpConstantTo(Feet, Target, DeltaTime, 330.f);
        if (!Zone.UpdateView(GetTickableGameObjectWorld(), Feet, RoomPeers, DeltaTime)) bExit = true;
    }
    if (bBusy) return;
    if (bInside && !bRecover && !bExit && !bEditing && !bGuestMenu && PlanInput()) return;
    if (bInside && !bGuest && !bRecover && !bExit && !bPlan)
    {
        if (!bEditing && GuestInput()) return;
        if (!bGuestMenu && EditInput()) return;
    }
    if (Now < Next) return;
    if (bRecover) { Send(TEXT("door")); return; }
    if (bExit) { Send(TEXT("leave")); return; }
    if (!bInside) return;
    const double Refresh = bGuest || !RoomPeers.IsEmpty() ? .5 : 2.;
    if (bEditing || bGuestMenu || bPlan)
    {
        if (Now >= Next + Refresh) Send(TEXT("door"));
        return;
    }
    if (Player->IsInputKeyDown(EKeys::Up) || Player->IsInputKeyDown(EKeys::W)) Send(TEXT("north"));
    else if (Player->IsInputKeyDown(EKeys::Down) || Player->IsInputKeyDown(EKeys::S)) Send(TEXT("south"));
    else if (Player->IsInputKeyDown(EKeys::Right) || Player->IsInputKeyDown(EKeys::D)) Send(TEXT("east"));
    else if (Player->IsInputKeyDown(EKeys::Left) || Player->IsInputKeyDown(EKeys::A)) Send(TEXT("west"));
    else if (Now >= Next + Refresh) Send(TEXT("door"));
}
