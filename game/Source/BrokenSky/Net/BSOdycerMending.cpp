#include "BSOdycerMending.h"
#include "BSOdycerHousing.h"
#include "BSOdycerMode.h"
#include "BSNetCall.h"
#include "BSText.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"

bool FBSOdycerMending::Tick(ABSOdycerMode& Mode, APlayerController& PC, bool bFree, double Now)
{
    // West Field's pre-movement input pass runs for every class, before skill selection.
    if (!Mode.Zone.Housing && !Mode.Session.IsEmpty() && !Mode.TestDirection && !Mode.bResumeProbe &&
        !Mode.bPartyProbe && !Mode.bBagInputProbe && Mode.HonorRole < 0)
    {
        const TWeakObjectPtr<ABSOdycerMode> Weak(&Mode);
        Mode.Zone.Housing = MakeShared<FBSOdycerHousing>(Mode, PC, Mode.Zone, Mode.Session,
            [Weak]() { return Weak.IsValid() && !Weak->bDone; },
            [Weak]() { if (Weak.IsValid() && !Weak->bDone) Weak->Fail(); });
    }
    if (Mode.Zone.Housing && Mode.Zone.Housing->Input(Mode.Confirmed,
        bFree && !Mode.bFeatsOpen && Mode.MendCast.IsEmpty() && Mode.HewIntent.IsEmpty() && !Mode.bInteract,
        Mode.bPending, Now)) return true;
    // Both classes use the existing ally selector and combat sequence.
    const bool bGuard = Mode.PrimarySkill == TEXT("sk_hew");
    if (!bGuard && Mode.PrimarySkill != TEXT("sk_dawn_spark")) return false;
    const bool bCanStart = bFree && !Mode.bFeatsOpen && !Mode.bLootPending && !Mode.bPickup &&
        Mode.HewIntent.IsEmpty() && !Mode.bInteract;
    if (Mode.MendCast.IsEmpty())
    {
        const bool bCycle = bCanStart && PC.WasInputKeyJustPressed(EKeys::V);
        if (bCycle || !Mode.Peers.Contains(Mode.MendTarget))
        {
            TArray<FString> Ids;
            Mode.Peers.GetKeys(Ids);
            Ids.Sort([&Mode](const FString& A, const FString& B)
            {
                const double DA = FVector::DistSquared(Mode.Confirmed, Mode.Peers.FindChecked(A));
                const double DB = FVector::DistSquared(Mode.Confirmed, Mode.Peers.FindChecked(B));
                return DA == DB ? A < B : DA < DB;
            });
            const int32 Index = Ids.IndexOfByKey(Mode.MendTarget);
            Mode.MendTarget = Ids.IsEmpty() ? FString() : Ids[(Index + 1) % Ids.Num()];
        }
        if (!bCanStart || !PC.WasInputKeyJustPressed(bGuard ? EKeys::T : EKeys::Two) || Mode.MendTarget.IsEmpty()) return false;
        Mode.MendCast = Mode.MendTarget;
        Mode.MendStarted = 0.;
    }
    const bool bReading = Mode.MendStarted > 0.;
    if (!bReading && (!bCanStart || !Mode.Peers.Contains(Mode.MendCast)))
    {
        Mode.MendCast.Reset();
        return false;
    }
    if (Mode.bPending || (bReading && Now < Mode.MendRead)) return false;
    if (!bReading)
    {
        ++Mode.HewSequence;
        Mode.MendStarted = Now;
    }
    auto Request = MakeShared<FJsonObject>();
    Request->SetStringField(TEXT("session"), Mode.Session);
    Request->SetStringField(TEXT("target"), Mode.MendCast);
    Request->SetStringField(TEXT("skill"), bGuard ? TEXT("bs_interpose") : TEXT("sk_mending_light"));
    Request->SetNumberField(TEXT("sequence"), Mode.HewSequence);
    Mode.bPending = true;
    FBSNetCall::Post(FBSNetCall::GetPort(), bReading ? TEXT("/uo/cast-result") : TEXT("/uo/attack"), Request,
        [Weak = TWeakObjectPtr<ABSOdycerMode>(&Mode)](const FBSNetAnswer& Reply)
        {
            if (Weak.IsValid()) FBSOdycerMending::Receive(*Weak.Get(), Reply);
        });
    return true;
}

void FBSOdycerMending::Receive(ABSOdycerMode& Mode, const FBSNetAnswer& Reply)
{
    if (Mode.bDone) return;
    if (!Reply.bOk || Reply.Int(TEXT("sequence")) != Mode.HewSequence ||
        Reply.Text(TEXT("target")) != Mode.MendCast) return Mode.Fail();
    const FString Result = Reply.Text(TEXT("result"));
    const bool bGuard = Mode.PrimarySkill == TEXT("sk_hew");
    const bool bFrench = FBSText::GetLanguage() == TEXT("fr");
    const double Now = FPlatformTime::Seconds();
    Mode.bPending = false;
    if (Result == TEXT("pending") && Now - Mode.MendStarted < 8.)
    {
        Mode.MendRead = bGuard ? Now + .25 : FMath::Max(Mode.MendStarted + 2., Now + .15);
        return;
    }
    if (bGuard && Result == TEXT("ok"))
    {
        const int64 Prevented = Reply.Int(TEXT("prevented"));
        if (Prevented <= 0 || Prevented > 65535) return Mode.Fail();
        Mode.HewResult = bFrench ? FString::Printf(TEXT("Garde · %lld PV préservés"), Prevented) :
            FString::Printf(TEXT("Guard · %lld HP saved"), Prevented);
    }
    else if (Result == TEXT("ok"))
    {
        const int64 Healed = Reply.Int(TEXT("healed"));
        if (Healed <= 0 || Healed > 65535 || Reply.Int(TEXT("hp")) <= Healed) return Mode.Fail();
        Mode.HewResult = FString::Printf(TEXT("%s   +%lld %s"), *FBSText::Tr(TEXT("Mending Light")),
            Healed, FBSText::GetLanguage() == TEXT("fr") ? TEXT("PV") : TEXT("HP"));
    }
    else
    {
        if (bGuard && Result == TEXT("cooldown"))
            Mode.HewResult = bFrench ? TEXT("Garde en recharge ou cible protégée") : TEXT("Guard on cooldown or ally covered");
        else if (bGuard && Result == TEXT("invalid_target"))
            Mode.HewResult = bFrench ? TEXT("Allié indisponible") : TEXT("Ally unavailable");
        else if (Result == TEXT("invalid_target"))
            Mode.HewResult = bFrench ? TEXT("Cible absente ou déjà soignée") : TEXT("Missing or healthy target");
        else if (Result == TEXT("out_of_range") || Result == TEXT("obstructed"))
            Mode.HewResult = bFrench ? TEXT("Hors de portée ou obstacle") : TEXT("Out of range or blocked");
        else if (bGuard)
            Mode.HewResult = bFrench ? TEXT("Aucun coup bloqué · Vérifiez le bouclier") : TEXT("No hit blocked · Check shield");
        else Mode.HewResult = bFrench ? TEXT("Soin interrompu ou indisponible") : TEXT("Heal interrupted or unavailable");
    }
    Mode.MendCast.Reset();
    Mode.MendStarted = 0.;
    Mode.FeedbackUntil = Now + 2.5;
    Mode.NextInput = 0.;
}
