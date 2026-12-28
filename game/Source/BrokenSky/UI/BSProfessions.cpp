#include "BSProfessions.h"
#include "BSGameState.h"
#include "SBSHud.h"
#include "BSUIPaint.h"
#include "Framework/Application/SlateApplication.h"
#include "BSWestWindow.h"
#include "Widgets/SOverlay.h"
#include "Net/BSNetCall.h"
#include "Net/BSOdycerMode.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"

namespace BSProfessions
{
// Only the first book has wire IDs. A second book uses its own zero-based ingredient IDs.
constexpr int32 JobsPerBook = 4;
constexpr int32 RecipesPerBook = 16;
constexpr int32 MaxJobs = 2 * JobsPerBook;
constexpr int32 MaxRecipes = 2 * RecipesPerBook;
constexpr int32 OpenJobKey = MaxRecipes;
constexpr int32 AshRod = 22;
constexpr int32 FirstMeal = 29;
constexpr int32 FishingJob = 6;

// These bonuses exist only on the local ledger. One charge is spent only
// when a successful harvest can actually fit the extra unit.
struct FPracticeBonuses
{
    int32 Charges = 0;

    static constexpr int32 Seconds(int32 J, bool HasRod)
    {
        if (J==FishingJob) return HasRod ? 3 : 5;
        return J==2 ? 3 : 4;
    }

    constexpr bool Eat(int32 Id, int32& Portions)
    {
        if (Id<FirstMeal || Id>=MaxRecipes || Portions<=0 || Charges) return false;
        --Portions;
        Charges=Id-FirstMeal+1;
        return true;
    }

    constexpr int32 Harvest(int32 Stock, int32 Quantity)
    {
        if (!Charges || Stock+Quantity>=99) return Quantity;
        --Charges;
        return Quantity+1;
    }
};

static_assert(FPracticeBonuses::Seconds(FishingJob,false)==5 && FPracticeBonuses::Seconds(FishingJob,true)==3);
static_assert([] {
    FPracticeBonuses Bonus;
    int32 Portions=2;
    if (Bonus.Eat(FirstMeal-1,Portions) || !Bonus.Eat(FirstMeal+2,Portions) || Bonus.Eat(FirstMeal,Portions)) return false;
    return Portions==1 && Bonus.Harvest(96,3)==3 && Bonus.Charges==3 &&
        Bonus.Harvest(95,3)==4 && Bonus.Harvest(0,1)==2 && Bonus.Harvest(0,1)==2 &&
        Bonus.Harvest(0,1)==1 && Bonus.Eat(FirstMeal,Portions) && Portions==0;
}());

struct FRecipe
{
    int32 Rank, Amount, Delay;
    TMap<int32,int32> Needs;
};

struct FWorkshop : TSharedFromThis<FWorkshop>
{
    TWeakObjectPtr<UWorld> World;
    TSharedPtr<SOverlay> Window;
    TMap<int32,TSharedPtr<SWidget>> Panels;
    FString Hero;
    void Show(int32 Panel, int32 Recipe = INDEX_NONE);
    void Dismiss(int32 Panel);
    BSWestInput::FHarvest Harvest;
    bool bQuick = false;
    double CloseAt = 0.;
    bool bHadCursor = false;
    int32 Nearby = INDEX_NONE;
    FString Session, Message;
    TArray<FString> Names, Tools, Items;
    FRecipe Recipes[MaxRecipes];
    int32 Rank[MaxJobs]{}, Stock[MaxRecipes]{}, First[MaxJobs]{};
    bool Enabled[MaxJobs]{}, ShowStock[MaxJobs]{}, Pending = false, Synced = false;
    double Ready[MaxJobs]{}, Regrow[MaxRecipes]{};
    int32 Wear[MaxJobs]{}, Progress[MaxJobs]{};
    int32 DirectoryStart = 0;
    FPracticeBonuses Bonuses;

    int32 HarvestSeconds(int32 J) const
    {
        return FPracticeBonuses::Seconds(J,Stock[AshRod]>0);
    }

    void Eat(int32 Id)
    {
        if (Pending || Casting() || !Items.IsValidIndex(Id) || !Enabled[Id/4] || Id<FirstMeal ||
            !Stock[Id] || Bonuses.Charges) return;
        if (!Session.IsEmpty())
        {
            if (!Synced) return;
            Selected=Id;
            Job=Id/4;
            Request(Id,EPhase::Eat);
            return;
        }
        if (!Bonuses.Eat(Id,Stock[Id])) return;
        Message=TEXT("Repas pris. Bonus de récolte actif.");
        Selected=Id;
        Job=Id/4;
        Refresh();
    }
    int32 Rule(const TCHAR* Key, int32 Default) const
    {
        return Session.IsEmpty() ? ABSGameState::Rule(World.Get(), Key, Default) : Default;
    }
    int32 Amount(int32 Id) const
    {
        const int32 Base = Recipes[Id].Amount;
        return (Id/4) % 2 ? Base : FMath::Clamp((Base * Rule(TEXT("yield"),100)+50)/100,1,99);
    }
    int32 Delay(int32 Id) const
    {
        const int32 Speed = (Id/4) % 2 ? 100 : FMath::Max(1,Rule(TEXT("harvest"),100));
        return (Recipes[Id].Delay*100+Speed-1)/Speed;
    }
    int32 Job = 0, Selected = 0, Sequence = 0, Revision = 0;

    bool LoadBook(const TCHAR* File)
    {
        const int32 Offset = Items.Num();
        if (Offset!=0 && Offset!=RecipesPerBook) return false;
        TArray<FString> BookNames, BookTools, BookItems;
        FString Source;
        TSharedPtr<FJsonObject> Root;
        if (!FFileHelper::LoadFileToString(Source, *(FPaths::ProjectContentDir()/TEXT("BrokenSky/Data")/File)) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Root) || !Root ||
            !Root->TryGetStringArrayField(TEXT("names"), BookNames) || BookNames.Num()!=JobsPerBook ||
            !Root->TryGetStringArrayField(TEXT("tools"), BookTools) || BookTools.Num()!=JobsPerBook ||
            !Root->TryGetStringArrayField(TEXT("items"), BookItems) || BookItems.Num()!=RecipesPerBook) return false;
        const TArray<TSharedPtr<FJsonValue>>* Data = nullptr;
        if (!Root->TryGetArrayField(TEXT("recipes"), Data) || Data->Num()!=RecipesPerBook) return false;
        for (int32 I=0; I<RecipesPerBook; ++I)
        {
            const auto Row = (*Data)[I]->AsObject();
            FRecipe& R = Recipes[Offset+I];
            const TArray<TSharedPtr<FJsonValue>>* Needs = nullptr;
            if (!Row || !Row->TryGetNumberField(TEXT("rank"),R.Rank) || !Row->TryGetNumberField(TEXT("amount"),R.Amount) ||
                !Row->TryGetNumberField(TEXT("delay"),R.Delay) || !Row->TryGetArrayField(TEXT("needs"),Needs) ||
                R.Rank<1 || R.Rank>75 || R.Amount<1 || R.Amount>99 || R.Delay<1 || R.Delay>60) return false;
            if (Needs->Num()>3 || Needs->IsEmpty() != (I%8<4)) return false;
            for (const auto& Pair : *Needs)
            {
                const TArray<TSharedPtr<FJsonValue>>* Two = nullptr;
                int32 Id, N;
                if (!Pair->TryGetArray(Two) || Two->Num()!=2 || !(*Two)[0]->TryGetNumber(Id) || !(*Two)[1]->TryGetNumber(N) ||
                    Id<I/8*8 || Id>=I || N<1 || N>99 || R.Needs.Contains(Offset+Id)) return false;
                R.Needs.Add(Offset+Id,N);
            }
        }
        Names.Append(BookNames);
        Tools.Append(BookTools);
        Items.Append(BookItems);
        return true;
    }

    bool Load()
    {
        if (!LoadBook(TEXT("professions.json"))) return false;
        if (!LoadBook(TEXT("professions_practice.json")))
        {
            UE_LOG(LogTemp, Warning, TEXT("Practice professions unavailable. Using the base book."));
        }
        const TCHAR* Keys[] = {TEXT("BS_MINING"),TEXT("BS_SMITHING"),TEXT("BS_HERBALISM"),TEXT("BS_ALCHEMY"),
            TEXT("BS_WOODCUTTING"),TEXT("BS_CARPENTRY"),TEXT("BS_FISHING"),TEXT("BS_COOKING")};
        static_assert(UE_ARRAY_COUNT(Keys)==MaxJobs);
        Job = INDEX_NONE;
        for (int32 J=0; J<Names.Num(); ++J)
        {
            Rank[J]=1;
            const FString Raw = FPlatformMisc::GetEnvironmentVariable(Keys[J]);
            Enabled[J] = Raw != TEXT("0");
            if (Enabled[J] && Job==INDEX_NONE) Job=J;
            TArray<FString> Parts;
            Raw.ParseIntoArray(Parts,TEXT(":"));
            First[J] = 4*J + (Parts.Num()==3 ? FMath::Clamp(FCString::Atoi(*Parts[1]),1,4)-1 : 0);
            ShowStock[J] = Parts.Num()!=3 || Parts[2]!=TEXT("0");
        }
        if (Job==INDEX_NONE) return false;
        Selected = First[Job];
        DirectoryStart=Job/JobsPerBook*JobsPerBook;
        return true;
    }

    FString Requirement(int32 Id) const
    {
        const int32 J = Id / 4;
        const FRecipe& R = Recipes[Id];
        if (Rank[J]<R.Rank || R.Rank>Rule(TEXT("craft_level"),75)) return TEXT("Rang insuffisant");
        if (!(J%2) && (!Rule(TEXT("harvest"),100) || !Rule(TEXT("nodes"),100) || !Rule(TEXT("yield"),100)))
            return TEXT("Récolte désactivée");
        if (J%2 && Rank[J]==1 && !Progress[J])
        {
            int32 Trained=0;
            for (int32 Other=1; Other<Names.Num(); Other+=2)
                if (Rank[Other]>1 || Progress[Other]>0) ++Trained;
            if (Trained>=Rule(TEXT("specializations"),2)) return TEXT("Limite de spécialisations atteinte");
        }
        if (Stock[Id]+Amount(Id)>99) return TEXT("Stock plein");
        for (const auto& Need : R.Needs)
            if (Stock[Need.Key]<Need.Value) return TEXT("Composants manquants");
        return {};
    }

    enum class EPhase { Begin, Finish, Cancel, Eat };
    EPhase LastPhase=EPhase::Begin;
    double Due = 0., Duration = 0.;
    bool bOutcome = false;
    bool Casting() const { return Due > 0.; }
    void StartBar(double Seconds)
    {
        Duration=Seconds;
        Due=FPlatformTime::Seconds()+Seconds;
        Message.Reset();
        Refresh();
    }

    void Request(int32 Id, EPhase Phase=EPhase::Begin)
    {
        if (Pending || (Casting() && Phase==EPhase::Begin)) return;
        const bool Query=Id==255 && !Session.IsEmpty();
        if (!Query && (!Items.IsValidIndex(Id) || Id/4!=Job || !Enabled[Job])) return;
        const bool IsGather=!Query && Id%8<4;
        LastPhase=Phase;
        Due=0.;
        bOutcome=false;
        if (Phase==EPhase::Cancel)
        {
            Message=TEXT("Récolte interrompue");
            if (Session.IsEmpty()) { Refresh(); return; }
        }
        if (Session.IsEmpty())
        {
            const FRecipe& R = Recipes[Id];
            Message = Requirement(Id);
            const double Now = FPlatformTime::Seconds();
            if (Message.IsEmpty() && Now<Ready[Job]) Message=TEXT("Outil en recharge");
            if (Message.IsEmpty())
            {
                const bool Gathering = Job%2==0;
                if (Gathering && Now<Regrow[Id]) { Message=TEXT("Ressource en repousse"); Refresh(); return; }
                if (Gathering && Phase==EPhase::Begin)
                {
                    StartBar(HarvestSeconds(Job));
                    return;
                }
                const int32 Roll=Gathering?FMath::RandRange(0,99):99;
                if (Roll<10) { Message=TEXT("Échec de la récolte. Réessayez."); Refresh(); return; }
                Ready[Job]=Now+Delay(Id);
                if (!Gathering && FMath::RandRange(1,100)>Rule(TEXT("craft_success"),100))
                {
                    Message=TEXT("Échec de fabrication, composants conservés"); Refresh(); return;
                }
                int32 Quantity=Amount(Id);
                if (Gathering)
                {
                    if (FMath::RandRange(1,100)<=Rule(TEXT("exceptional"),0) && Stock[Id]+2*Quantity<=99) Quantity*=2;
                    Quantity=Bonuses.Harvest(Stock[Id],Quantity);
                    Regrow[Id]=Now+FMath::CeilToInt(20.f*100/Rule(TEXT("nodes"),100));
                }
                for (const auto& Need : R.Needs) Stock[Need.Key]-=Need.Value;
                Stock[Id]+=Quantity;
                const int32 Cap=Rule(TEXT("craft_level"),75);
                if (Rank[Job]<Cap)
                {
                    Progress[Job]+=Rule(TEXT("craft_xp"),100);
                    Rank[Job]=FMath::Min(Cap,Rank[Job]+Progress[Job]/100);
                    Progress[Job]=Rank[Job]==Cap?0:Progress[Job]%100;
                }
                Wear[Job]+=Rule(TEXT("tools"),100);
                if (Wear[Job]>=10000) { Wear[Job]-=10000; Ready[Job]+=30; }
                Message=FString::Printf(TEXT("+%d %s"),Quantity,*Items[Id]);
                const int32 Extra=Id%4==3?Id:Id+1;
                if (Roll<25 && Stock[Extra]<99)
                {
                    ++Stock[Extra];
                    Message+=TEXT("   ·   Bonus +1 ")+Items[Extra];
                }
            }
            Refresh();
            return;
        }
        Pending=true;
        Message=TEXT("Synchronisation…");
        Refresh();
        auto Body=MakeShared<FJsonObject>();
        Body->SetStringField(TEXT("session"),Session);
        // The three messages share a ticket. A reopened window must not
        // accidentally finish an earlier cast with the same bag revision.
        if (Items.Num()==MaxRecipes) Body->SetNumberField(TEXT("edition"),2);
        if (Phase==EPhase::Eat) Body->SetStringField(TEXT("phase"),TEXT("eat"));
        if (Phase==EPhase::Begin || Phase==EPhase::Eat) Sequence=FMath::RandRange(1,1000000000);
        Body->SetNumberField(TEXT("sequence"),Sequence);
        if (IsGather) Body->SetStringField(TEXT("phase"),Phase==EPhase::Begin?TEXT("start"):Phase==EPhase::Cancel?TEXT("cancel"):TEXT("finish"));
        Body->SetNumberField(TEXT("recipe"),Id);
        Body->SetNumberField(TEXT("revision"),Revision);
        FBSNetCall::Post(FBSNetCall::GetPort(),TEXT("/uo/professions"),Body,
            [Self=AsShared(), Sent=Sequence](const FBSNetAnswer& Reply)
            {
                if (Sent!=Self->Sequence) return;
                Self->Pending=false;
                Self->Synced=Self->Receive(Reply);
                if (!Self->Synced) Self->Message=TEXT("Réponse indisponible. Actualisez le stock.");
                if (Self->Harvest.Recipe!=INDEX_NONE)
                {
                    // Consume the edge before posting. No retries on a stale or failed read.
                    const auto* Field=Self->World.IsValid() ? Self->World->GetAuthGameMode<ABSOdycerMode>() : nullptr;
                    const bool Ready=Self->Synced && Reply.Text(TEXT("result"))==TEXT("ok");
                    if (Self->Harvest.Take(Self->Window.IsValid(),Ready,Field ? Field->NearbyRecipe() : INDEX_NONE))
                    {
                        Self->Message=Self->Requirement(Self->Selected);
                        if (Self->Message.IsEmpty()) { Self->Request(Self->Selected); return; }
                    }
                    else if (Ready) Self->Message=TEXT("Ressource hors de portée.");
                }
                if (!Self->Window && Self->Casting()) Self->Request(Self->Selected,EPhase::Cancel);
                if (Self->bQuick && !Self->Casting()) Self->CloseAt=FPlatformTime::Seconds()+1.6;
                Self->Refresh();
            },20.f);
    }

    bool Receive(const FBSNetAnswer& Reply)
    {
        if (!Reply.bOk || !Reply.Body || Reply.Int(TEXT("sequence"))!=Sequence) return false;
        const int64 Rev=Reply.Int(TEXT("revision"),-1);
        if (Rev<Revision || Rev>MAX_int32) return false;
        auto Read=[&](const TCHAR* Field,int32* Out,int32 Count,int32 Min,int32 Max)
        {
            const TArray<TSharedPtr<FJsonValue>>* Array=nullptr;
            if (!Reply.Body->TryGetArrayField(Field,Array) || Array->Num()!=Count) return false;
            for (int32 I=0; I<Count; ++I)
                if (!(*Array)[I]->TryGetNumber(Out[I]) || Out[I]<Min || Out[I]>Max) return false;
            return true;
        };
        int32 NewRank[MaxJobs]{}, NewStock[MaxRecipes]{};
        const int64 Charges=Items.Num()==MaxRecipes ? Reply.Int(TEXT("charges"),-1) : 0;
        if (Charges<0 || Charges>3 || !Read(TEXT("rank"),NewRank,Names.Num(),1,75) ||
            !Read(TEXT("stock"),NewStock,Items.Num(),0,99)) return false;
        Bonuses.Charges=int32(Charges);
        const int32 Gain=NewStock[Selected]-Stock[Selected];
        FMemory::Memcpy(Rank,NewRank,sizeof(NewRank));
        FMemory::Memcpy(Stock,NewStock,sizeof(NewStock));
        Revision=int32(Rev);
        const FString Result=Reply.Text(TEXT("result"));
        if (Result==TEXT("started")) StartBar(HarvestSeconds(Job));
        else if (Result==TEXT("early")) StartBar(.2);
        else if (Result==TEXT("ok") && LastPhase==EPhase::Eat) Message=TEXT("Repas pris. Bonus de récolte actif.");
        else if (Result==TEXT("busy") && LastPhase==EPhase::Eat) Message=TEXT("Bonus déjà actif.");
        else if (Result==TEXT("busy")) Message=TEXT("Récolte déjà en cours. Réessayez.");
        else if (Result==TEXT("interrupted") || Result==TEXT("cancelled")) Message=TEXT("Récolte interrompue");
        else if (Result==TEXT("failed")) { Message=TEXT("Échec de la récolte. Réessayez."); bOutcome=true; }
        else if (Result==TEXT("extra"))
        {
            const int32 Bonus=Selected%4==3?Selected:Selected+1;
            Message=FString::Printf(TEXT("+%d %s   ·   Bonus +1 %s"),Gain-int32(Bonus==Selected),*Items[Selected],*Items[Bonus]);
            bOutcome=true;
        }
        else if (Result==TEXT("ok") && Job%2==0 && Gain>0 && Revision>0 && LastPhase==EPhase::Finish)
        { Message=FString::Printf(TEXT("Récolte réussie   ·   +%d %s"),Gain,*Items[Selected]); bOutcome=true; }
        else if (Result==TEXT("distant")) Message=TEXT("Approchez-vous à moins de 3 m de la ressource.");
        else if (Result==TEXT("depleted")) Message=TEXT("Déjà récolté. Repousse en cours.");
        else if (Result==TEXT("unavailable")) Message=TEXT("Sac ou objet indisponible sur ce serveur.");
        else if (Result==TEXT("cooling")) Message=TEXT("Outil en recharge.");
        else if (Result==TEXT("full")) Message=TEXT("Sac ou pile plein.");
        else if (Result==TEXT("stale")) Message=TEXT("Le sac a changé. Vérifiez les quantités.");
        else if (Result==TEXT("ok")) Message=TEXT("Sac synchronisé");
        else Message=Requirement(Selected);
        return true;
    }

    void Refresh()
    {
        for (auto& Panel : Panels) Panel.Value->Invalidate(EInvalidateWidgetReason::Paint);
    }
};

FName RecipeIcon(int32 Id)
{
    static const FName Icons[] = {
        TEXT("icon_item_core"), TEXT("icon_item_whetstone"), TEXT("icon_item_cragheart_shard"), TEXT("icon_item_sky_shard"),
        TEXT("icon_item_whetstone"), TEXT("icon_item_humming_lodestone"), TEXT("icon_item_smiths_sword"), TEXT("icon_item_gloves"),
        TEXT("icon_item_dreambloom"), TEXT("icon_item_dreambloom"), TEXT("icon_item_dreambloom"), TEXT("icon_item_dreambloom"),
        TEXT("icon_item_potion_blue"), TEXT("icon_skill_bandage"), TEXT("icon_item_potion_blue"), TEXT("icon_item_potion_red"),
        TEXT("icon_item_woodsmans_cleaver"), TEXT("icon_item_woodsmans_cleaver"), TEXT("icon_item_woodsmans_cleaver"), TEXT("icon_item_woodsmans_cleaver"),
        TEXT("icon_item_woodsmans_cleaver"), TEXT("icon_item_bowstring"), TEXT("icon_item_curlwood_crook"), TEXT("icon_item_ashwood_bow"),
        TEXT("icon_item_curlwood_crook"), TEXT("icon_item_curlwood_crook"), TEXT("icon_item_curlwood_crook"), TEXT("icon_item_curlwood_crook"),
        TEXT("icon_item_stew"), TEXT("icon_item_stew"), TEXT("icon_item_stew"), TEXT("icon_item_stew")
    };
    static_assert(UE_ARRAY_COUNT(Icons)==MaxRecipes);
    return Id>=0 && Id<int32(UE_ARRAY_COUNT(Icons)) ? Icons[Id] : FName(TEXT("icon_ui_bag"));
}

class SBSWorkshop final : public SLeafWidget
{
    TWeakPtr<FWorkshop> State;
    int32 PanelId = INDEX_NONE;
    int32 RecipeId = 0;
    bool bQuick = false;
    mutable FBSUIStyle Kit;
    struct FHit { FBox2f Rect; int32 Key; };
    mutable TArray<FHit> Hits;
public:
    SLATE_BEGIN_ARGS(SBSWorkshop) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, TSharedPtr<FWorkshop> In, int32 Panel, int32 Recipe)
    {
        State=In;
        PanelId=Panel;
        RecipeId=Recipe;
        bQuick=In->bQuick;
        Kit.Load(false);
    }
    void Tick(const FGeometry&,double,float) override
    {
        const auto S=State.Pin();
        if (!S || !S->Window || S->Pending || PanelId!=S->Job) return;
        if (bQuick && S->CloseAt>0. && FPlatformTime::Seconds()>=S->CloseAt)
        {
            Close(S->World.Get());
            return;
        }
        if (!S->Casting()) return;
        if (FPlatformTime::Seconds()>=S->Due) S->Request(S->Selected,FWorkshop::EPhase::Finish);
        else Invalidate(EInvalidateWidgetReason::Paint);
    }
    FVector2D ComputeDesiredSize(float) const override { return bQuick ? FVector2D(460,128) : FVector2D(780,462); }
    int32 OnPaint(const FPaintArgs&,const FGeometry& Geo,const FSlateRect&,FSlateWindowElementList& Out,
                  int32 Layer,const FWidgetStyle&,bool) const override
    {
        Hits.Reset();
        auto S=State.Pin();
        if (!S || !Kit.IsLoaded()) return Layer;
        FBSUIPaint P(Kit,Geo,Out,Layer+1);
        const FVector2f Mouse(Geo.AbsoluteToLocal(FSlateApplication::Get().GetCursorPos()));
        auto Box=[](float X,float Y,float W,float H){return FBox2f(FVector2f(X,Y),FVector2f(X+W,Y+H));};
        const FName Gold(TEXT("thread.300")), Ivory(TEXT("ivory")), Dim(TEXT("ivory.dim"));
        auto Label=[&](float X,float Y,float W,const FString& Title,FName Color,bool Bold=false){
            P.Text(Title,Kit.Type(Bold?TEXT("body.bold"):TEXT("body")),Box(X,Y,W,26),Kit.Color(Color));
        };
        auto Button=[&](float X,float Y,float W,const FString& Title,int32 Key,bool Primary,bool Ready){
            const auto R=Box(X,Y,W,38);
            P.Button(R,Title,R.IsInside(Mouse),false,Ready,Primary,true);
            if(Ready) Hits.Add({R,Key});
        };
        const int32 J=PanelId, Id=RecipeId;
        if (bQuick)
        {
            const auto Mini=Box(0,0,460,128);
            BSUIPaintWindowFrame(P,Mini,S->Items[Id],Mouse);
            Hits.Add({BSUIWindowCloseButton(Mini),-1});
            if (S->Casting())
            {
                const double Left=FMath::Max(0.,S->Due-FPlatformTime::Seconds());
                Label(24,56,410,FString::Printf(TEXT("%.1f s   ·   Échap pour interrompre"),Left),Ivory);
                P.Fill(Box(24,91,412,12),Kit.Color(TEXT("thread.400"),.35f));
                P.Fill(Box(24,91,412*FMath::Clamp(float(1.-Left/S->Duration),0.f,1.f),12),Kit.Color(Gold));
            }
            else Label(24,62,412,S->Message,Ivory);
            return P.GetLayer()+1;
        }
        const bool Passive=J%2==0;
        const auto Frame=Box(0,0,780,462);
        const FString Title=J==INDEX_NONE ? FString(TEXT("Compétences et métiers")) :
            Passive ? FString(TEXT("Passifs   /   "))+S->Names[J] : S->Names[J];
        BSUIPaintWindowFrame(P,Frame,Title,Mouse);
        P.Line(FVector2f(760,454), FVector2f(772,442), P.Hairline(), Kit.Color(Gold));
        Hits.Add({BSUIWindowCloseButton(Frame),-1});
        if(S->Session.IsEmpty()) Label(20,14,186,TEXT("Entraînement local"),Dim);
        const auto Rule=Kit.Color(TEXT("thread.400"),.48f);
        if(J==INDEX_NONE)
        {
            for(int32 Row=0;Row<JobsPerBook;++Row)
            {
                const int32 I=S->DirectoryStart+Row;
                const float X=25+376*(Row%2), Y=110+135*(Row/2);
                if(Row<2) Label(X,65,338,Row?TEXT("Métiers principaux"):TEXT("Compétences passives"),Gold,true);
                P.Fill(Box(X,Y,352,122),Kit.Color(TEXT("thread.400"),.09f));
                P.Item(RecipeIcon(I*4+(I%2?2:0)),Box(X+12,Y+15,46,46),TEXT("item.common"),false);
                Label(X+72,Y+11,268,S->Names[I]+FString::Printf(TEXT("    ·    %d"),S->Rank[I]),Ivory,true);
                Label(X+72,Y+39,268,S->Tools[I],Dim);
                Button(X+12,Y+72,328,I%2?TEXT("Ouvrir l’atelier"):TEXT("Voir les ressources"),OpenJobKey+I,I%2!=0,S->Enabled[I]&&!S->Pending);
            }
            if (S->Names.Num()>JobsPerBook)
            {
                Label(28,399,385,FString::Printf(TEXT("Spécialisations possibles   ·   %d"),S->Rule(TEXT("specializations"),2)),Dim);
                Button(418,393,330,S->DirectoryStart ? TEXT("‹ Métal et plantes   ·   1/2") : TEXT("Bois et pêche   ·   2/2 ›"),-5,false,true);
            }
            else Label(28,399,720,S->Session.IsEmpty() ? TEXT("Choisissez une compétence ou un atelier.") :
                TEXT("F pour récolter à proximité   ·   Maj + J pour examiner la ressource"),Dim);
            return P.GetLayer()+1;
        }
        static const TCHAR* Actions[]={TEXT("Miner"),TEXT("Forger"),TEXT("Cueillir"),TEXT("Préparer"),
            TEXT("Couper"),TEXT("Façonner"),TEXT("Pêcher"),TEXT("Cuisiner")};
        static_assert(UE_ARRAY_COUNT(Actions)==MaxJobs);
        const auto Accent=J<2?FLinearColor(.87f,.38f,.085f):J>=6?FLinearColor(.10f,.51f,.83f):
            J>=4?FLinearColor(.69f,.41f,.14f):FLinearColor(.10f,.64f,.48f);
        Label(26,65,283,Passive?TEXT("Progression passive"):J==5?TEXT("Travail du bois"):J==7?TEXT("Cuisine de rivière"):J==1?TEXT("Forge   ·   Travail du métal"):TEXT("Alchimie   ·   Préparations"),Gold,true);
        const int32 Cap=FMath::Max(1,S->Rule(TEXT("craft_level"),75));
        Label(338,65,220,FString::Printf(TEXT("Rang   %d / %d"),S->Rank[J],Cap),Ivory,true);
        Button(574,59,180,TEXT("Compétences"),-2,false,!S->Pending);
        P.Fill(Box(26,101,520,5),Rule);
        P.Fill(Box(26,101,520*FMath::Clamp(float(S->Rank[J])/Cap,0.f,1.f),5),Accent);
        P.Fill(Box(313,122,1,307),Rule);
        for(int32 I=4*J;I<4*J+4;++I)
        {
            const float Y=125+68*(I%4);
            const auto R=Box(24,Y,272,62);
            const bool Locked=S->Rank[J]<S->Recipes[I].Rank;
            P.Fill(R,I==Id?Accent.CopyWithNewOpacity(.24f):Kit.Color(TEXT("thread.400"),R.IsInside(Mouse)?.19f:.06f));
            if(I==Id) P.Fill(Box(24,Y,3,62),Accent);
            P.Item(RecipeIcon(I),Box(35,Y+10,42,42),TEXT("item.common"),false);
            Label(88,Y+6,200,S->Items[I],I==Id?Gold:Ivory,true);
            Label(88,Y+31,200,FString(Locked?TEXT("Verrouillé   ·   Rang "):TEXT("Rang "))+FString::FromInt(S->Recipes[I].Rank),Dim);
            if(!S->Pending) Hits.Add({R,I});
        }
        if(Id<FirstMeal) Label(25,407,275,S->Tools[J],Dim);
        P.Item(RecipeIcon(Id),Box(337,125,58,58),TEXT("item.uncommon"),false);
        Label(411,126,337,S->Items[Id]+FString::Printf(TEXT("   × %d"),S->Amount(Id)),Gold,true);
        FString Timing=FString::Printf(TEXT("Recharge %d s"),S->Delay(Id));
        if(S->ShowStock[J]) Timing+=FString::Printf(TEXT("   ·   En sac %d"),S->Stock[Id]);
        if(Passive) Timing=FString::Printf(TEXT("Durée %d s   ·   "),S->HarvestSeconds(J))+Timing;
        Label(411,155,337,Timing,Dim);
        FString Effect=Passive?TEXT("Récolte à 3 m   ·   Repousse partagée"):J==1?TEXT("Composant de forge"):TEXT("Base de préparation");
        if(Id==6) Effect=TEXT("Main principale   ·   Dégâts max. 8");
        if(Id==7) Effect=TEXT("Mains   ·   Armure 5");
        if(Passive && (S->Session.IsEmpty() || S->Bonuses.Charges || (J==FishingJob && S->Stock[AshRod])))
        {
            Effect=J==FishingJob && S->Stock[AshRod] ? TEXT("Canne en frêne   ·   −2 s") : (S->Session.IsEmpty()?TEXT("Récolte locale"):TEXT("Récolte à 3 m"));
            if (S->Bonuses.Charges) Effect+=FString::Printf(TEXT("   ·   Bonus +1 × %d"),S->Bonuses.Charges);
        }
        if(Id>=13 && Id<RecipesPerBook) Effect=FString::Printf(TEXT("Rend %d %% des PV en 10 s hors combat"),(Id-12)*25);
        if(J==5) Effect=Id==AshRod ? TEXT("Réduit la pêche de 5 s à 3 s en stock") :
            Id==20 ? TEXT("Composant de menuiserie") : (S->Session.IsEmpty()?TEXT("Objet d’entraînement"):TEXT("Objet de menuiserie"));
        if(J==7) Effect=Id<FirstMeal ? TEXT("Base des plats de rivière") :
            FString::Printf(TEXT("+1 par récolte   ·   Charges %d"),Id-FirstMeal+1);
        Label(337,195,412,Effect,Ivory);
        P.Fill(Box(337,229,411,1),Rule);
        Label(337,235,412,Passive?(S->Session.IsEmpty()?TEXT("Entraînement"):TEXT("Action de proximité")):(J==1 || J==5)?TEXT("Matériaux nécessaires"):TEXT("Ingrédients nécessaires"),Gold,true);
        float Y=265;
        for(const auto& N:S->Recipes[Id].Needs)
        {
            P.Item(RecipeIcon(N.Key),Box(337,Y,26,26),TEXT("item.common"),false);
            Label(374,Y,273,S->Items[N.Key],Ivory);
            Label(655,Y,93,FString::Printf(TEXT("%d / %d"),S->Stock[N.Key],N.Value),S->Stock[N.Key]<N.Value?Gold:Ivory,true);
            Y+=30;
        }
        if(Id>=FirstMeal)
            Button(24,393,272,S->Bonuses.Charges ? FString::Printf(TEXT("Bonus actif   ·   %d"),S->Bonuses.Charges) : FString(TEXT("Manger une portion")),
                   -6,false,S->Stock[Id]>0 && !S->Bonuses.Charges && !S->Casting() && !S->Pending && (S->Session.IsEmpty() || S->Synced));
        const bool InRange=S->Session.IsEmpty() || !Passive || S->Nearby==Id;
        if(Passive) Label(337,Y,414,InRange?TEXT("Ressource à portée"):TEXT("Approchez-vous de cette ressource."),Ivory);
        if(Passive && !S->Casting()) Label(337,308,416,TEXT("10 % d’échec   ·   15 % de récolte bonus"),Dim);
        const FString Missing=S->Requirement(Id);
        const bool Browse=!S->Session.IsEmpty()&&!S->Synced;
        if (S->Casting() && S->Job==J)
        {
            const double Left=FMath::Max(0.,S->Due-FPlatformTime::Seconds());
            const float Fraction=FMath::Clamp(float(1.-Left/S->Duration),0.f,1.f);
            const FLinearColor Fill=J==0?FLinearColor(.97f,.53f,.12f):FLinearColor(.16f,.81f,.5f);
            Label(337,305,412,FString::Printf(TEXT("%s   ·   %.1f s / %.0f s"),J==0?TEXT("Extraction"):J==2?TEXT("Cueillette"):J==4?TEXT("Coupe"):TEXT("Pêche"),Left,S->Duration),Gold,true);
            P.Fill(Box(337,341,415,19),Rule);
            P.Fill(Box(339,343,411,15),FLinearColor(.006f,.012f,.02f));
            if (Fraction>0.f) P.Fill(Box(339,343,411*Fraction,15),Fill);
            Button(337,391,415,TEXT("Interrompre"),-4,false,true);
            return P.GetLayer()+1;
        }
        const bool Mine = Id==S->Selected || Browse;
        const FString Feedback = Mine && !S->Message.IsEmpty() ? S->Message : Missing;
        Label(337,363,416,Feedback,Mine && S->bOutcome?Gold:Dim);
        Button(337,391,415,Browse?TEXT("Actualiser"):Actions[J],-3,true,
               !S->Pending && !S->Casting() && (Browse || (InRange && Missing.IsEmpty())));
        return P.GetLayer()+1;
    }
    FReply OnMouseButtonDown(const FGeometry& Geo,const FPointerEvent& E) override
    {
        auto S=State.Pin();
        if(!S || E.GetEffectingButton()!=EKeys::LeftMouseButton) return FReply::Unhandled();
        const FVector2f Point(Geo.AbsoluteToLocal(E.GetScreenSpacePosition()));
        for(const auto& H:Hits) if(H.Rect.IsInside(Point))
        {
            if(H.Key==-1) { S->Dismiss(PanelId); break; }
            if(S->Pending) break;
            if(H.Key==-4 && S->Casting()) { S->Request(S->Selected,FWorkshop::EPhase::Cancel); break; }
            if(S->Casting()) break;
            if(H.Key==-5 && S->Names.Num()>JobsPerBook)
            {
                S->DirectoryStart=S->DirectoryStart ? 0 : JobsPerBook;
                Invalidate(EInvalidateWidgetReason::Paint);
                break;
            }
            if(H.Key==-6) { S->Eat(RecipeId); break; }
            if(H.Key==-3)
            {
                S->Job=PanelId;
                S->Selected=RecipeId;
                S->Request(!S->Session.IsEmpty()&&!S->Synced?255:RecipeId);
                break;
            }
            if(H.Key==-2) S->Show(INDEX_NONE);
            else if(H.Key>=OpenJobKey)
            {
                const int32 Target=H.Key-OpenJobKey;
                S->Show(Target,S->Nearby>=0 && S->Nearby/4==Target?S->Nearby:S->First[Target]);
                S->Dismiss(INDEX_NONE);
            }
            else if(H.Key>=0)
            {
                RecipeId=H.Key;
                Invalidate(EInvalidateWidgetReason::Paint);
            }
            break;
        }
        return FReply::Handled();
    }
};

// Separate windows, one server inventory revision and one request in flight.
void FWorkshop::Show(int32 Panel, int32 Recipe)
{
    TSharedPtr<SWidget>& Frame=Panels.FindOrAdd(Panel);
    if (Frame) Window->RemoveSlot(Frame.ToSharedRef());
    else
    {
        const FString Key=bQuick ? TEXT("Harvest") : Panel==INDEX_NONE ? TEXT("Directory") :
            FString::Printf(TEXT("Workshop%d"),Panel);
        const FVector2f Home=bQuick ? FVector2f(.5f,.82f) : Panel==INDEX_NONE ? FVector2f(.5f,.5f) :
            FVector2f(Panel%JobsPerBook<2 ? .08f : .92f,Panel%2 ? .66f : .16f);
        Frame=SNew(SBSWestFrame, Hero, Key, Home)[SNew(SBSWorkshop,AsShared(),Panel,Recipe)];
    }
    Window->AddSlot()[Frame.ToSharedRef()];
}

void FWorkshop::Dismiss(int32 Panel)
{
    if (Panels.Num()<=1) { Close(World.Get()); return; }
    if (Panel==Job)
    {
        if (Pending) return;
        if (Casting()) Request(Selected,EPhase::Cancel);
    }
    if (auto* Frame=Panels.Find(Panel)) Window->RemoveSlot(Frame->ToSharedRef());
    Panels.Remove(Panel);
}

static TMap<TWeakObjectPtr<UWorld>,TSharedPtr<FWorkshop>> Workshops;

bool IsOpen(UWorld* World)
{
    auto S=Workshops.FindRef(World);
    return S && S->Window.IsValid();
}

void Close(UWorld* World)
{
    auto S=Workshops.FindRef(World);
    if (!S || !S->Window) return;
    if (auto* View=World->GetGameViewport()) View->RemoveViewportWidgetContent(S->Window.ToSharedRef());
    S->Panels.Reset();
    S->Window.Reset();
    if(S->Casting()) S->Request(S->Selected,FWorkshop::EPhase::Cancel);

    if (auto* PC=World->GetFirstPlayerController())
    {
        // Preserve the free mouse used by the regular HUD. GameOnly captures all later panel clicks.
        PC->bShowMouseCursor = S->bHadCursor;
        if (S->bHadCursor)
        {
            FInputModeGameAndUI Mode;
            Mode.SetHideCursorDuringCapture(true);
            Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
            PC->SetInputMode(Mode);
        }
        else PC->SetInputMode(FInputModeGameOnly());
    }
    if (!S->Session.IsEmpty()) Workshops.Remove(World);
}

bool Open(UWorld* World, const FString& Session, int32 FocusRecipe, const FString& Hero, bool bHarvestNow)
{
    if (!World || !World->GetGameViewport() || !World->GetFirstPlayerController() || IsOpen(World)) return false;
    for (auto It=Workshops.CreateIterator();It;++It) if (!It.Key().IsValid()) It.RemoveCurrent();
    auto& S=Workshops.FindOrAdd(World);
    if (!S || S->Session!=Session)
    {
        S=MakeShared<FWorkshop>();
        S->World=World;
        S->Session=Session;
        if (!S->Load()) { Workshops.Remove(World); return false; }
    }
    const bool Focused=S->Items.IsValidIndex(FocusRecipe) && S->Enabled[FocusRecipe/4];
    if (bHarvestNow && (!Focused || (FocusRecipe/4)%2 || Session.IsEmpty()))
    {
        if (!Session.IsEmpty()) Workshops.Remove(World);
        return false;
    }
    if (Focused)
    {
        S->Job=FocusRecipe/4;
        S->Selected=FocusRecipe;
    }
    S->Hero=Hero;
    S->bQuick=bHarvestNow;
    S->Harvest.Recipe=bHarvestNow ? FocusRecipe : INDEX_NONE;
    S->CloseAt=0.;
    const auto* Field=World->GetAuthGameMode<ABSOdycerMode>();
    S->Nearby=Field?Field->NearbyRecipe():INDEX_NONE;
    S->Window=SNew(SOverlay).Visibility(EVisibility::SelfHitTestInvisible);
    S->Show(Focused ? S->Job : INDEX_NONE, S->Selected);
    World->GetGameViewport()->AddViewportWidgetContent(S->Window.ToSharedRef(),110);
    auto* PC=World->GetFirstPlayerController();
    S->bHadCursor = PC->bShowMouseCursor;
    PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
    PC->bShowMouseCursor=true;
    if (Session.IsEmpty()) S->Refresh(); else S->Request(255);
    return true;
}
}
