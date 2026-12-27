#include "BSProfessions.h"
#include "BSGameState.h"
#include "SBSHud.h"
#include "BSUIPaint.h"
#include "Framework/Application/SlateApplication.h"
#include "BSWindowDrag.h"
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
struct FRecipe
{
    int32 Rank, Amount, Delay;
    TMap<int32,int32> Needs;
};

struct FWorkshop : TSharedFromThis<FWorkshop>
{
    TWeakObjectPtr<UWorld> World;
    TSharedPtr<SWidget> Window;
    bool bHadCursor = false;
    bool Directory = false;
    int32 Nearby = INDEX_NONE;
    FString Session, Message;
    TArray<FString> Names, Tools, Items;
    FRecipe Recipes[16];
    int32 Rank[4]{1,1,1,1}, Stock[16]{}, First[4]{};
    bool Enabled[4]{}, ShowStock[4]{}, Pending = false, Synced = false;
    double Ready[4]{}, Regrow[16]{};
    int32 Wear[4]{}, Progress[4]{};
    int32 Rule(const TCHAR* Key, int32 Default) const
    {
        return Session.IsEmpty() ? ABSGameState::Rule(World.Get(), Key, Default) : Default;
    }
    int32 Amount() const
    {
        const int32 Base = Recipes[Selected].Amount;
        return Job % 2 ? Base : FMath::Clamp((Base * Rule(TEXT("yield"),100)+50)/100,1,99);
    }
    int32 Delay() const
    {
        const int32 Speed = Job % 2 ? 100 : FMath::Max(1,Rule(TEXT("harvest"),100));
        return (Recipes[Selected].Delay*100+Speed-1)/Speed;
    }
    int32 Job = 0, Selected = 0, Sequence = 0, Revision = 0;

    bool Load()
    {
        FString Source;
        TSharedPtr<FJsonObject> Root;
        if (!FFileHelper::LoadFileToString(Source, *(FPaths::ProjectContentDir()/TEXT("BrokenSky/Data/professions.json"))) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Source), Root) || !Root ||
            !Root->TryGetStringArrayField(TEXT("names"), Names) || Names.Num()!=4 ||
            !Root->TryGetStringArrayField(TEXT("tools"), Tools) || Tools.Num()!=4 ||
            !Root->TryGetStringArrayField(TEXT("items"), Items) || Items.Num()!=16) return false;
        const TArray<TSharedPtr<FJsonValue>>* Data = nullptr;
        if (!Root->TryGetArrayField(TEXT("recipes"), Data) || Data->Num()!=16) return false;
        for (int32 I=0; I<16; ++I)
        {
            const auto Row = (*Data)[I]->AsObject();
            FRecipe& R = Recipes[I];
            const TArray<TSharedPtr<FJsonValue>>* Needs = nullptr;
            if (!Row || !Row->TryGetNumberField(TEXT("rank"),R.Rank) || !Row->TryGetNumberField(TEXT("amount"),R.Amount) ||
                !Row->TryGetNumberField(TEXT("delay"),R.Delay) || !Row->TryGetArrayField(TEXT("needs"),Needs) ||
                R.Rank<1 || R.Rank>75 || R.Amount<1 || R.Amount>99 || R.Delay<1 || R.Delay>60) return false;
            for (const auto& Pair : *Needs)
            {
                const TArray<TSharedPtr<FJsonValue>>* Two = nullptr;
                int32 Id, N;
                if (!Pair->TryGetArray(Two) || Two->Num()!=2 || !(*Two)[0]->TryGetNumber(Id) || !(*Two)[1]->TryGetNumber(N) ||
                    Id<0 || Id>=I || N<1 || N>99 || R.Needs.Contains(Id)) return false;
                R.Needs.Add(Id,N);
            }
        }
        const TCHAR* Keys[] = {TEXT("BS_MINING"),TEXT("BS_SMITHING"),TEXT("BS_HERBALISM"),TEXT("BS_ALCHEMY")};
        Job = INDEX_NONE;
        for (int32 J=0; J<4; ++J)
        {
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
        return true;
    }

    FString Requirement() const
    {
        const FRecipe& R = Recipes[Selected];
        if (Rank[Job]<R.Rank || R.Rank>Rule(TEXT("craft_level"),75)) return TEXT("Rang insuffisant");
        if (!(Job%2) && (!Rule(TEXT("harvest"),100) || !Rule(TEXT("nodes"),100) || !Rule(TEXT("yield"),100)))
            return TEXT("Récolte désactivée");
        if (Job%2 && Rank[Job]==1 && !Progress[Job] && Rule(TEXT("specializations"),2) <= int32(Rank[4-Job]>1 || Progress[4-Job]>0))
            return TEXT("Limite de spécialisations atteinte");
        if (Stock[Selected]+Amount()>99) return TEXT("Stock plein");
        for (const auto& Need : R.Needs)
            if (Stock[Need.Key]<Need.Value) return TEXT("Composants manquants");
        return {};
    }

    enum class EPhase { Begin, Finish, Cancel };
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
        const bool IsGather=Id>=0 && Id<16 && Id%8<4;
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
            Message = Requirement();
            const double Now = FPlatformTime::Seconds();
            if (Message.IsEmpty() && Now<Ready[Job]) Message=TEXT("Outil en recharge");
            if (Message.IsEmpty())
            {
                const bool Gathering = Job%2==0;
                if (Gathering && Now<Regrow[Id]) { Message=TEXT("Ressource en repousse"); Refresh(); return; }
                if (Gathering && Phase==EPhase::Begin)
                {
                    StartBar(Job==0?4.:3.);
                    return;
                }
                const int32 Roll=Gathering?FMath::RandRange(0,99):99;
                if (Roll<10) { Message=TEXT("Échec de la récolte. Réessayez."); Refresh(); return; }
                Ready[Job]=Now+Delay();
                if (!Gathering && FMath::RandRange(1,100)>Rule(TEXT("craft_success"),100))
                {
                    Message=TEXT("Échec de fabrication, composants conservés"); Refresh(); return;
                }
                int32 Quantity=Amount();
                if (Gathering)
                {
                    if (FMath::RandRange(1,100)<=Rule(TEXT("exceptional"),0) && Stock[Id]+2*Quantity<=99) Quantity*=2;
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
        if (Phase==EPhase::Begin) Sequence=FMath::RandRange(1,1000000000);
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
                if (!Self->Window && Self->Casting()) Self->Request(Self->Selected,EPhase::Cancel);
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
        int32 NewRank[4], NewStock[16];
        if (!Read(TEXT("rank"),NewRank,4,1,75) || !Read(TEXT("stock"),NewStock,16,0,99)) return false;
        const int32 Gain=NewStock[Selected]-Stock[Selected];
        FMemory::Memcpy(Rank,NewRank,sizeof(Rank));
        FMemory::Memcpy(Stock,NewStock,sizeof(Stock));
        Revision=int32(Rev);
        const FString Result=Reply.Text(TEXT("result"));
        if (Result==TEXT("started")) StartBar(Job==0?4.:3.);
        else if (Result==TEXT("early")) StartBar(.2);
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
        else Message=Requirement();
        return true;
    }

    void Refresh() { if (Window) Window->Invalidate(EInvalidateWidgetReason::Paint); }
};

FName RecipeIcon(int32 Id)
{
    static const FName Icons[] = {
        TEXT("icon_item_core"), TEXT("icon_item_whetstone"), TEXT("icon_item_cragheart_shard"), TEXT("icon_item_sky_shard"),
        TEXT("icon_item_whetstone"), TEXT("icon_item_humming_lodestone"), TEXT("icon_item_smiths_sword"), TEXT("icon_item_gloves"),
        TEXT("icon_item_dreambloom"), TEXT("icon_item_dreambloom"), TEXT("icon_item_dreambloom"), TEXT("icon_item_dreambloom"),
        TEXT("icon_item_potion_blue"), TEXT("icon_skill_bandage"), TEXT("icon_item_potion_blue"), TEXT("icon_item_potion_red")
    };
    return Id>=0 && Id<int32(UE_ARRAY_COUNT(Icons)) ? Icons[Id] : FName(TEXT("icon_ui_bag"));
}

class SBSWorkshop final : public SLeafWidget
{
    TWeakPtr<FWorkshop> State;
    mutable FBSUIStyle Kit;
    struct FHit { FBox2f Rect; int32 Key; };
    mutable TArray<FHit> Hits;
public:
    SLATE_BEGIN_ARGS(SBSWorkshop) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, TSharedPtr<FWorkshop> In) { State=In; Kit.Load(false); }
    void Tick(const FGeometry&,double,float) override
    {
        const auto S=State.Pin();
        if (!S || !S->Casting() || S->Pending) return;
        if (FPlatformTime::Seconds()>=S->Due) S->Request(S->Selected,FWorkshop::EPhase::Finish);
        else Invalidate(EInvalidateWidgetReason::Paint);
    }
    FVector2D ComputeDesiredSize(float) const override { return FVector2D(780,462); }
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
        const int32 J=S->Job, Id=S->Selected;
        const bool Passive=J%2==0;
        const auto Frame=Box(0,0,780,462);
        const FString Title=S->Directory ? FString(TEXT("Compétences et métiers")) :
            Passive ? FString(TEXT("Passifs   /   "))+S->Names[J] : S->Names[J];
        BSUIPaintWindowFrame(P,Frame,Title,Mouse);
        Hits.Add({BSUIWindowCloseButton(Frame),-1});
        if(S->Session.IsEmpty()) Label(20,14,186,TEXT("Entraînement local"),Dim);
        const auto Rule=Kit.Color(TEXT("thread.400"),.48f);
        if(S->Directory)
        {
            for(int32 I=0;I<4;++I)
            {
                const float X=25+376*(I%2), Y=110+135*(I/2);
                if(I<2) Label(X,65,338,I?TEXT("Métiers principaux"):TEXT("Compétences passives"),Gold,true);
                P.Fill(Box(X,Y,352,122),Kit.Color(TEXT("thread.400"),.09f));
                P.Item(RecipeIcon(I*4+(I%2?2:0)),Box(X+12,Y+15,46,46),TEXT("item.common"),false);
                Label(X+72,Y+11,268,S->Names[I]+FString::Printf(TEXT("    ·    %d"),S->Rank[I]),Ivory,true);
                Label(X+72,Y+39,268,S->Tools[I],Dim);
                Button(X+12,Y+72,328,I%2?TEXT("Ouvrir l’atelier"):TEXT("Voir les ressources"),20+I,I%2!=0,S->Enabled[I]&&!S->Pending);
            }
            Label(28,399,720,TEXT("Près d’une ressource, J ouvre directement l’action de récolte."),Dim);
            return P.GetLayer()+1;
        }
        const auto Accent=J<2?FLinearColor(.87f,.38f,.085f):FLinearColor(.10f,.64f,.48f);
        Label(26,65,283,Passive?TEXT("Progression passive"):J==1?TEXT("Forge   ·   Travail du métal"):TEXT("Alchimie   ·   Préparations"),Gold,true);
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
        Label(25,407,275,S->Tools[J],Dim);
        P.Item(RecipeIcon(Id),Box(337,125,58,58),TEXT("item.uncommon"),false);
        Label(411,126,337,S->Items[Id]+FString::Printf(TEXT("   × %d"),S->Amount()),Gold,true);
        FString Timing=FString::Printf(TEXT("Recharge %d s"),S->Delay());
        if(S->ShowStock[J]) Timing+=FString::Printf(TEXT("   ·   En sac %d"),S->Stock[Id]);
        if(Passive) Timing=FString::Printf(TEXT("Durée %d s   ·   "),J==0?4:3)+Timing;
        Label(411,155,337,Timing,Dim);
        FString Effect=Passive?TEXT("Récolte à 3 m   ·   Repousse partagée"):J==1?TEXT("Composant de forge"):TEXT("Base de préparation");
        if(Id==6) Effect=TEXT("Main principale   ·   Dégâts max. 8");
        if(Id==7) Effect=TEXT("Mains   ·   Armure 5");
        if(Id>=13) Effect=FString::Printf(TEXT("Rend %d %% des PV en 10 s hors combat"),(Id-12)*25);
        Label(337,195,412,Effect,Ivory);
        P.Fill(Box(337,229,411,1),Rule);
        Label(337,235,412,Passive?TEXT("Action de proximité"):J==1?TEXT("Matériaux nécessaires"):TEXT("Ingrédients nécessaires"),Gold,true);
        float Y=265;
        for(const auto& N:S->Recipes[Id].Needs)
        {
            P.Item(RecipeIcon(N.Key),Box(337,Y,26,26),TEXT("item.common"),false);
            Label(374,Y,273,S->Items[N.Key],Ivory);
            Label(655,Y,93,FString::Printf(TEXT("%d / %d"),S->Stock[N.Key],N.Value),S->Stock[N.Key]<N.Value?Gold:Ivory,true);
            Y+=30;
        }
        const bool InRange=S->Session.IsEmpty() || !Passive || S->Nearby==Id;
        if(Passive) Label(337,Y,414,InRange?TEXT("Ressource à portée"):TEXT("Approchez-vous de cette ressource."),Ivory);
        if(Passive && !S->Casting()) Label(337,308,416,TEXT("10 % d’échec   ·   15 % de récolte bonus"),Dim);
        const FString Missing=S->Requirement();
        const bool Browse=!S->Session.IsEmpty()&&!S->Synced;
        if (S->Casting())
        {
            const double Left=FMath::Max(0.,S->Due-FPlatformTime::Seconds());
            const float Fraction=FMath::Clamp(float(1.-Left/S->Duration),0.f,1.f);
            const FLinearColor Fill=J==0?FLinearColor(.97f,.53f,.12f):FLinearColor(.16f,.81f,.5f);
            Label(337,305,412,FString::Printf(TEXT("%s   ·   %.1f s / %.0f s"),J==0?TEXT("Extraction"):TEXT("Cueillette"),Left,S->Duration),Gold,true);
            P.Fill(Box(337,341,415,19),Rule);
            P.Fill(Box(339,343,411,15),FLinearColor(.006f,.012f,.02f));
            if (Fraction>0.f) P.Fill(Box(339,343,411*Fraction,15),Fill);
            Button(337,391,415,TEXT("Interrompre"),-4,false,true);
            return P.GetLayer()+1;
        }
        Label(337,363,416,!Missing.IsEmpty()&&!Browse?Missing:S->Message,S->bOutcome?Gold:Dim);
        Button(337,391,415,Browse?TEXT("Actualiser"):J==0?TEXT("Miner"):J==2?TEXT("Cueillir"):J==1?TEXT("Forger"):TEXT("Préparer"),-3,true,
               !S->Pending && (Browse || (InRange && Missing.IsEmpty())));
        return P.GetLayer()+1;
    }
    FReply OnMouseButtonDown(const FGeometry& Geo,const FPointerEvent& E) override
    {
        auto S=State.Pin();
        if(!S || E.GetEffectingButton()!=EKeys::LeftMouseButton) return FReply::Unhandled();
        const FVector2f Point(Geo.AbsoluteToLocal(E.GetScreenSpacePosition()));
        for(const auto& H:Hits) if(H.Rect.IsInside(Point))
        {
            if(H.Key==-1) { Close(S->World.Get()); break; }
            if(S->Pending) break;
            if(H.Key==-4 && S->Casting()) { S->Request(S->Selected,FWorkshop::EPhase::Cancel); break; }
            if(S->Casting()) break;
            if(H.Key==-3) { S->Request(!S->Session.IsEmpty()&&!S->Synced?255:S->Selected); break; }
            S->Directory=H.Key==-2;
            if(H.Key>=20)
            {
                S->Job=H.Key-20;
                S->Selected=S->Nearby>=0 && S->Nearby/4==S->Job?S->Nearby:S->First[S->Job];
            }
            else if(H.Key>=0) S->Selected=H.Key;
            S->Message.Reset();
            S->Refresh();
            break;
        }
        return FReply::Handled();
    }
};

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

bool Open(UWorld* World, const FString& Session, int32 FocusRecipe)
{
    if (!World || !World->GetGameViewport() || !World->GetFirstPlayerController() || IsOpen(World)) return false;
    for (auto It=Workshops.CreateIterator();It;++It) if (!It.Key().IsValid()) It.RemoveCurrent();
    auto& S=Workshops.FindOrAdd(World);
    if (!S || S->Session!=Session)
    {
        S=MakeShared<FWorkshop>();
        if (!S->Load()) { Workshops.Remove(World); return false; }
        S->World=World;
        S->Session=Session;
    }
    if (FocusRecipe >= 0 && FocusRecipe < 16 && S->Enabled[FocusRecipe/4])
    {
        S->Job=FocusRecipe/4;
        S->Selected=FocusRecipe;
    }
    S->Directory=FocusRecipe<0 || FocusRecipe>=16 || !S->Enabled[FocusRecipe/4];
    const auto* Field=World->GetAuthGameMode<ABSOdycerMode>();
    S->Nearby=Field?Field->NearbyRecipe():INDEX_NONE;
    S->Window=SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
        [SNew(SBSMovableWindow, World->GetGameViewport()->GetGameViewportWidget())
        [SNew(SBSWorkshop,S)]];
    World->GetGameViewport()->AddViewportWidgetContent(S->Window.ToSharedRef(),110);
    auto* PC=World->GetFirstPlayerController();
    S->bHadCursor = PC->bShowMouseCursor;
    PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false));
    PC->bShowMouseCursor=true;
    if (Session.IsEmpty()) S->Refresh(); else S->Request(255);
    return true;
}
}
