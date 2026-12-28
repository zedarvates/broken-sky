#pragma once
#include "BSOdycerMode.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

// Server supplies labels, resolved values, bounds and provenance in a single revision.
class SBSOdycerEvening final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SBSOdycerEvening) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, ABSOdycerMode* Game)
    {
        Mode = Game;
        TSharedRef<SHorizontalBox> Contexts = SNew(SHorizontalBox);
        const TCHAR* Labels[] = { TEXT("Général"), TEXT("Monde ouvert"), TEXT("Donjon"), TEXT("Raid"), TEXT("PvP") };
        for (int32 I = 0; I < 5; ++I)
            Contexts->AddSlot().AutoWidth().Padding(2)
            [SNew(SButton).Text(FText::FromString(Labels[I]))
                .IsEnabled_Lambda([this,I]{return !Busy && I != Context;})
                .OnClicked_Lambda([this,I]{ Context=I; Filter=false; Request(); return FReply::Handled(); })];
        ChildSlot
        [
            SNew(SVerticalBox)
            +SVerticalBox::Slot().AutoHeight()[Contexts]
            +SVerticalBox::Slot().AutoHeight().Padding(2,4)
            [
                SNew(SHorizontalBox).IsEnabled_Lambda([this]{return !Busy && (Context == 2 || Context == 3);})
                +SHorizontalBox::Slot().AutoWidth()[SNew(STextBlock).Text(FText::FromString(TEXT("Boss n° ")))]
                +SHorizontalBox::Slot().AutoWidth()[Number(Boss, 4)]
                +SHorizontalBox::Slot().AutoWidth()[SNew(STextBlock).Text(FText::FromString(TEXT("  Difficulté ")))]
                +SHorizontalBox::Slot().AutoWidth()[Number(Difficulty, 1000)]
                +SHorizontalBox::Slot().AutoWidth().Padding(6,0)
                [SNew(SButton).Text_Lambda([this]{return FText::FromString(Filter ? TEXT("Tous les boss") : TEXT("Seuils de ce boss"));})
                    .OnClicked_Lambda([this]{Filter=!Filter; Request(); return FReply::Handled();})]
            ]
            +SVerticalBox::Slot().AutoHeight()
            [SAssignNew(Info,STextBlock).AutoWrapText(true)]
            +SVerticalBox::Slot().FillHeight(1)
            [SAssignNew(List,SScrollBox).IsEnabled_Lambda([this]{return !Busy && !Stale;})]
        ];
        Request();
    }
private:
    TWeakObjectPtr<ABSOdycerMode> Mode;
    TSharedPtr<SScrollBox> List;
    TSharedPtr<STextBlock> Info;
    int32 Context=0, Boss=1, Difficulty=100;
    int64 Revision=0;
    bool Filter=false, Busy=false, Stale=false;
    TSharedRef<SWidget> Number(int32& Field, int32 Max)
    {
        return SNew(SNumericEntryBox<int32>).MinDesiredValueWidth(72.f).AllowSpin(false)
            .IsEnabled_Lambda([this]{return !Filter;}).MinValue(1).MaxValue(Max)
            .Value_Lambda([&Field]()->TOptional<int32>{return Field;})
            .OnValueCommitted_Lambda([&Field](int32 V,ETextCommit::Type){Field=V;});
    }
    void Request(FString Key=FString(), TOptional<int32> Value={})
    {
        if (Busy || !Mode.IsValid()) return;
        const TCHAR* Names[]={TEXT("general"),TEXT("outdoor"),TEXT("dungeon"),TEXT("raid"),TEXT("pvp")};
        auto Scope=MakeShared<FJsonObject>();
        Scope->SetStringField(TEXT("context"), Names[Context]);
        Scope->SetNumberField(TEXT("boss"), Filter ? Boss : 0);
        Scope->SetNumberField(TEXT("difficulty"), Filter ? Difficulty : 0);
        auto Root=MakeShared<FJsonObject>();
        Root->SetNumberField(TEXT("evening"),1);
        Root->SetObjectField(TEXT("scope"),Scope);
        if (!Key.IsEmpty())
        {
            Root->SetNumberField(TEXT("revision"),double(Revision));
            Root->SetStringField(TEXT("key"),Key);
            if (Value.IsSet()) Root->SetNumberField(TEXT("value"),Value.GetValue());
            else Root->SetField(TEXT("value"),MakeShared<FJsonValueNull>());
        }
        FString Json;
        if (!FJsonSerializer::Serialize(Root,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Json))) return;
        Busy=true;
        const float Offset=Key.IsEmpty()?0.f:List->GetScrollOffset();
        Info->SetText(FText::FromString(TEXT("Lecture du royaume…")));
        TWeakPtr<SBSOdycerEvening> Weak=SharedThis(this);
        Mode->RequestRules(Json,[Weak,Offset](bool Ok,const FString& Answer)
        {
            auto Panel=Weak.Pin();
            if (!Panel) return;
            Panel->Busy=false;
            Panel->List->ClearChildren();
            Panel->Stale=!Ok || !Panel->Render(Answer);
            Panel->List->SetScrollOffset(Offset);
            Panel->Info->SetText(FText::FromString(Panel->Stale ?
                TEXT("Refus ou révision périmée. Rouvrez Multijoueur.") :
                TEXT("Entrée pour appliquer · Bleu hérité ou par défaut · Or personnalisé · Gris indisponible")));
        });
    }
    bool Render(const FString& Answer)
    {
        TSharedPtr<FJsonObject> Root;
        const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Answer),Root) || !Root ||
            !Root->TryGetNumberField(TEXT("revision"),Revision) || !Root->TryGetArrayField(TEXT("rows"),Rows) ||
            Rows->IsEmpty() || Rows->Num()>200) return false;
        FString Previous;
        for (const auto& Entry:*Rows)
        {
            const TSharedPtr<FJsonObject>* Row=nullptr;
            FString Group,Label,Key;
            int32 Min,Max,V;
            bool Custom, Connected;
            if (!Entry->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("key"),Key) ||
                !(*Row)->TryGetStringField(TEXT("group"),Group) || !(*Row)->TryGetStringField(TEXT("label"),Label) ||
                !(*Row)->TryGetNumberField(TEXT("min"),Min) || !(*Row)->TryGetNumberField(TEXT("max"),Max) ||
                !(*Row)->TryGetNumberField(TEXT("value"),V) || !(*Row)->TryGetBoolField(TEXT("custom"),Custom) ||
                !(*Row)->TryGetBoolField(TEXT("connected"),Connected) || V<Min || V>Max) return false;
            if (Previous!=Group)
            {
                Previous=Group;
                List->AddSlot().Padding(2,9)[SNew(STextBlock).Text(FText::FromString(Group)).Font(FCoreStyle::GetDefaultFontStyle("Bold",13))];
            }
            TSharedPtr<SHorizontalBox> Line;
            List->AddSlot().Padding(2,3)[SAssignNew(Line,SHorizontalBox)];
            Line->AddSlot().VAlign(VAlign_Center)
            [SNew(STextBlock).Text(FText::FromString(Label)).AutoWrapText(true)
                .ColorAndOpacity(!Connected ? FLinearColor(.68f,.68f,.68f) : (Custom?FLinearColor(1,.75f,.29f):FLinearColor(.57f,.84f,1)))
                .ToolTipText(FText::FromString(FString::Printf(TEXT("%s   [%d – %d]"),*Key,Min,Max)))];
            if (!Connected)
            {
                Line->AddSlot().AutoWidth().VAlign(VAlign_Center)
                [SNew(STextBlock).Text(FText::FromString(TEXT("Indisponible")))
                    .ColorAndOpacity(FLinearColor(.68f,.68f,.68f))
                    .ToolTipText(FText::FromString(TEXT("Ce contexte ne prend pas en charge ce réglage.")))];
                continue;
            }
            if (Max==1 && Min==0)
                Line->AddSlot().AutoWidth()[SNew(SButton).Text(FText::FromString(V?TEXT("Oui"):TEXT("Non")))
                    .OnClicked_Lambda([this,Key,V]{Request(Key,1-V); return FReply::Handled();})];
            else
                Line->AddSlot().AutoWidth()[SNew(SNumericEntryBox<int32>).MinDesiredValueWidth(90.f).AllowSpin(false)
                    .MinValue(Min).MaxValue(Max).Value(V)
                    .OnValueCommitted_Lambda([this,Key](int32 N,ETextCommit::Type How){if(How==ETextCommit::OnEnter) Request(Key,N);})];
            Line->AddSlot().AutoWidth().Padding(5,0)
            [SNew(SButton).Text(FText::FromString(Context?TEXT("Hériter"):TEXT("Défaut"))).IsEnabled(Custom)
                .OnClicked_Lambda([this,Key]{Request(Key);return FReply::Handled();})];
        }
        return true;
    }
};
