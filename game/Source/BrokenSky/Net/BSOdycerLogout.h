#pragma once
#include "BSNetCall.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

class SBSOdycerLogout final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SBSOdycerLogout) {}
    SLATE_END_ARGS()
    void Construct(const FArguments&, TFunction<void(FString)> Action)
    {
        Dispatch=MoveTemp(Action);
        ChildSlot.HAlign(HAlign_Center).VAlign(VAlign_Center)
        [
            SNew(SBox).WidthOverride(550.f)
            [
                SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
                .BorderBackgroundColor(FLinearColor(.025f,.037f,.055f,.99f)).Padding(23.f)
                [
                    SNew(SVerticalBox)
                    +SVerticalBox::Slot().AutoHeight()
                    [SNew(STextBlock).Text(FText::FromString(TEXT("Multijoueur   /   Déconnexion"))).Font(FCoreStyle::GetDefaultFontStyle("Bold",16))]
                    +SVerticalBox::Slot().AutoHeight().Padding(0,12)
                    [SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FLinearColor(1.f,.78f,.42f)).Text_Lambda([this]{return FText::FromString(Message);})]
                    +SVerticalBox::Slot().AutoHeight().Padding(0,3)
                    [Button(TEXT("Rester en jeu"),TEXT("stay"))]
                    +SVerticalBox::Slot().AutoHeight().Padding(0,3)
                    [Button(TEXT("Quitter quand même"),TEXT("leave"))]
                    +SVerticalBox::Slot().AutoHeight().Padding(0,3)
                    [SNew(SBox).Visibility_Lambda([this]{return AllowSafe && !Waiting ? EVisibility::Visible:EVisibility::Collapsed;})
                        [Button(TEXT("Quitter automatiquement dès que je suis en sécurité"),TEXT("safe"))]]
                    +SVerticalBox::Slot().AutoHeight().Padding(0,3)
                    [SNew(SBox).Visibility_Lambda([this]{return Waiting && CanCancel ? EVisibility::Visible:EVisibility::Collapsed;})
                        [Button(TEXT("Annuler le compte à rebours"),TEXT("cancel"))]]
                    +SVerticalBox::Slot().AutoHeight().Padding(0,3)
                    [SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin(7,6))
                        .IsEnabled_Lambda([this]{return HelpKnown;})
                        .Text_Lambda([this]{return FText::FromString(!HelpKnown ? TEXT("Aide des alliés indisponible") :
                            (HelpEnabled ? TEXT("Refuser les soins et la garde des alliés") : TEXT("Accepter les soins et la garde des alliés")));})
                        .ToolTipText(FText::FromString(TEXT("Choix valable pour cette session de jeu.")))
                        .OnClicked_Lambda([this]{Dispatch(HelpEnabled ? TEXT("help_off") : TEXT("help_on"));return FReply::Handled();})]
                    +SVerticalBox::Slot().AutoHeight().Padding(0,10)
                    [SNew(SEditableTextBox).HintText(FText::FromString(TEXT("/afk   /retour   /vote identifiant motif")))
                        .OnTextCommitted_Lambda([this](const FText& Text,ETextCommit::Type How)
                        {
                            if(How!=ETextCommit::OnEnter) return;
                            FString S=Text.ToString().TrimStartAndEnd();
                            if(S==TEXT("/afk")) Dispatch(TEXT("afk"));
                            else if(S==TEXT("/retour")) Dispatch(TEXT("back"));
                            else if(S.StartsWith(TEXT("/vote "))) Dispatch(S.Mid(1));
                            else Message=TEXT("Commande inconnue.");
                        })]
                    +SVerticalBox::Slot().AutoHeight()
                    [SNew(SHorizontalBox).Visibility_Lambda([this]{return HasVote?EVisibility::Visible:EVisibility::Collapsed;})
                        +SHorizontalBox::Slot().FillWidth(1)[Button(TEXT("Pour l’exclusion"),TEXT("yes"))]
                        +SHorizontalBox::Slot().FillWidth(1)[Button(TEXT("Contre"),TEXT("no"))]]
                ]
            ]
        ];
    }
    void Update(const FBSNetAnswer& Answer)
    {
        HelpKnown=false;
        if(!Answer.bOk || !Answer.Body) {Message=TEXT("Demande non confirmée par le royaume."); return;}
        auto Flag=[&Answer](const TCHAR* Name){bool B=false;return Answer.Body->TryGetBoolField(Name,B) && B;};
        Waiting=Answer.Int(TEXT("remaining"),-1)>=0;
        HelpKnown=Answer.Body->TryGetBoolField(TEXT("help_enabled"),HelpEnabled);
        CanCancel=Flag(TEXT("cancel"));
        AllowSafe=Flag(TEXT("safe"));
        HasVote=Answer.Int(TEXT("seconds"))>0;
        Message=Flag(TEXT("warning")) && Flag(TEXT("combat")) ?
            TEXT("Vous êtes en combat. Votre personnage restera dans le monde et pourra mourir après votre déconnexion.") :
            TEXT("La partie continue pendant que ce menu est ouvert.");
        if(Flag(TEXT("afk"))) Message+=TEXT("\nAbsent. Utilisez /retour pour signaler votre retour.");
        if(Waiting) Message+=Flag(TEXT("countdown"))?
            FString::Printf(TEXT("\nDépart automatique dans %lld s"),Answer.Int(TEXT("remaining"))) : FString(TEXT("\nDépart automatique en attente."));
        if(HasVote) Message+=FString::Printf(TEXT("\nExclure le membre %s ?   %lld s\nMotif : %s"),*Answer.Text(TEXT("target")),Answer.Int(TEXT("seconds")),*Answer.Text(TEXT("reason")));
    }
    bool Waiting=false, CanCancel=false;
private:
    TFunction<void(FString)> Dispatch;
    FString Message=TEXT("Lecture de l’état du personnage…");
    bool AllowSafe=false, HasVote=false, HelpKnown=false, HelpEnabled=false;
    TSharedRef<SWidget> Button(const TCHAR* Label,FString Name)
    {
        return SNew(SButton).HAlign(HAlign_Center).ContentPadding(FMargin(7,6)).Text(FText::FromString(Label))
            .OnClicked_Lambda([this,Name]{Dispatch(Name);return FReply::Handled();});
    }
};
