#include "BSDevSubsystem.h"

#include "Algo/Find.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSGameState.h"
#include "BSWorldRules.h"
#include "BSCreature.h"
#include "BSCreatureSubsystem.h"
#include "BSDevSettings.h"
#include "BSGameSettings.h"
#include "BSHeroMovementComponent.h"
#include "BSNetHeroComponent.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSMountComponent.h"
#include "BSNetRealm.h"
#include "BSNetCall.h"
#include "BSNetChat.h"
#include "BSNetRequests.h"
#include "BSPluginAdmin.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "BSUISubsystem.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "Misc/App.h"
#include "Misc/EngineVersion.h"
#include "SBSDevPanel.h"

namespace BSRealmPanel
{
	const FName Kind(TEXT("admin.panel"));
	// Wire order is fixed. Structured account requests and drafts are validated by the host and the service.
	enum EAction : int32
	{
		Open, Refresh, Level, GiveGear, Mount, Visit, Light, Spawn, Clear, Enable, Disable, Ticket, Kick, FreezePlayer, MutePlayer, UnfreezePlayer, UnmutePlayer, GoToPlayer, BringPlayer, HealPlayer, RevivePlayer, HideSelf, RevealSelf, GuardSelf, UnguardSelf, RestorePower, Slay, ReturnPlayer, JailPlayer, ReleasePlayer, Journal, RealmBroadcast, SaveAllHeroes, ToggleDoor, ScheduleReboot, CancelReboot, EditGameRule, AccountList, AccountInfo, BanAccount, BanHero, LiftBan, AccountNote, AccountWarn, AccountDrop, IpList, IpPreview, IpBlock, IpRemove, SetGrade, ChangeAddon, Count
	};
	const TCHAR* const Actions[] = {
		TEXT("open"), TEXT("refresh"), TEXT("level"), TEXT("gear"), TEXT("mount"), TEXT("visit"),
		TEXT("light"), TEXT("spawn"), TEXT("clear"), TEXT("enable"), TEXT("disable"), TEXT("ticket"), TEXT("kick"), TEXT("freeze"), TEXT("mute"), TEXT("unfreeze"), TEXT("unmute"),
		TEXT("goto"), TEXT("bring"), TEXT("heal"), TEXT("resurrect"), TEXT("hide"), TEXT("unhide"), TEXT("guard"), TEXT("unguard"), TEXT("restore"), TEXT("slay"), TEXT("returnplayer"), TEXT("jail"), TEXT("release"), TEXT("journal"),
		TEXT("announce"), TEXT("saveall"), TEXT("maintenance"), TEXT("restart"), TEXT("cancelrestart"), TEXT("gamerule"), TEXT("directory"), TEXT("accountinfo"), TEXT("banaccount"), TEXT("banhero"), TEXT("unban"), TEXT("note"), TEXT("warn"), TEXT("disconnect"),
		TEXT("iplist"), TEXT("ippreview"), TEXT("ipblock"), TEXT("ipremove"), TEXT("setgrade"), TEXT("addon")
	};
	const TCHAR* const Grades[] = { TEXT("Player"), TEXT("Counselor"), TEXT("Game Master"), TEXT("Seer"), TEXT("Developer"), TEXT("Administrator"), TEXT("Owner") };
	bool Allowed(int32 Rank, int32 Op)
	{
		if (Rank < 1 || Rank > 6) return false;
		if (Op == SetGrade || Op == Enable || Op == Disable) return Rank == 6;
		if (Op == ChangeAddon) return Rank >= 5;
		if (Rank >= 5) return true;
		if (Op == Open || Op == Refresh || Op == Ticket || Op == GoToPlayer || Op == Journal) return true;
		if (Rank == 1) return false;
		if (Op >= HideSelf && Op <= UnguardSelf) return true;
		if (Rank == 2) return (Op >= Kick && Op <= RevivePlayer) || Op == RestorePower ||
			(Op >= ReturnPlayer && Op <= ReleasePlayer) || Op == AccountList || Op == AccountInfo ||
			Op == BanAccount || Op == BanHero || Op == AccountNote || Op == AccountWarn || Op == AccountDrop;
		if (Rank == 3) return Op == Spawn || Op == Light || Op == Visit || Op == HealPlayer || Op == RevivePlayer;
		return Op == Light || Op == Visit || Op == Level || Op == GiveGear || Op == Mount;
	}
	static_assert(UE_ARRAY_COUNT(Actions) == Count);
	/** A class id's short name for the roster, in step with the panel's own class list. */
	const TCHAR* ClassLabel(FName Id)
	{
		if (Id == TEXT("cl_knight")) return TEXT("Knight");
		if (Id == TEXT("cl_archer")) return TEXT("Archer");
		if (Id == TEXT("cl_mage")) return TEXT("Mage");
		if (Id == TEXT("cl_mender")) return TEXT("Mender");
		if (Id == TEXT("cl_skirmisher")) return TEXT("Skirmisher");
		return TEXT("?");
	}
	constexpr int32 Levels[] = {1, 3, 5, 7, 8, 10, 15, 20, 25};
	struct FPack { const TCHAR* Label; const TCHAR* Creature; int32 Size; };
	const FPack Packs[] = {
		{TEXT("One boar"), TEXT("cr_furrow_boar"), 1}, {TEXT("Three boars"), TEXT("cr_furrow_boar"), 3},
		{TEXT("One wolf"), TEXT("cr_grey_wolf"), 1}, {TEXT("Three wolves"), TEXT("cr_grey_wolf"), 3},
		{TEXT("One Rimcutter"), TEXT("cr_rimcutter_chiseler"), 1}
	};
	const FName CampTag(TEXT("realm_admin"));
	enum EField : int32 { Serial, Action, Value, Success, HeroLevel, Players, Creatures, Items, Uptime, FPS, Addons, Rider, MemoryMb, AddonRevision, TrackerSettings, TradeSettings, FieldCount };

	FBSNetArgs Request(int32 Sequence, int32 Op, int32 Parameter)
	{
		return FBSNetArgs().AddInt(Sequence).AddInt(Op).AddInt(Parameter);
	}
}

void UBSDevSubsystem::StartRealmAddons(int32 RealmId)
{
	if (IsPanelAllowed()) RealmAddons.Start(GetWorld(), RealmId);
}

void UBSDevSubsystem::SendRealmAddon(int32 Slot, int32 Revision, int32 Change, int32 First, int32 Second)
{
	using namespace BSRealmPanel;
	FBSNetArgs Payload = Request(++RealmSequence, ChangeAddon, Slot);
	Payload.AddInt(Revision).AddInt(Change).AddInt(First).AddInt(Second);
	FBSNetRequests::Send(GetWorld(), Kind, Payload);
}

void UBSDevSubsystem::RegisterRealmAdmin()
{
	using namespace BSRealmPanel;
	if (!IsPanelAllowed()) return;
	if (GetWorld()->GetNetMode() == NM_DedicatedServer)
	{
		TArray<FString> Entries;
		FPlatformMisc::GetEnvironmentVariable(TEXT("BS_REALM_ADMINS")).ParseIntoArray(Entries, TEXT(","), true);
		for (const FString& Entry : Entries)
		{
			const FString Grant = Entry.TrimStartAndEnd();
			if (!Grant.IsEmpty() && Grant != TEXT("*")) RealmAdmins.Add(Grant);
		}
	}
	// The registry survives travel. Resolve the world anew from the calling connection.
	FBSNetRequests::Handle(Kind, [](APlayerController* From, APawn* Pawn, const FBSNetArgs& Args)
	{
		if (UBSDevSubsystem* Dev = UBSDevSubsystem::Get(From)) Dev->ServeRealmAction(From, Pawn, Args);
	});
	FBSNetRequests::HandleNotice(Kind, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSDevSubsystem* Dev = UBSDevSubsystem::Get(World)) Dev->ReceiveRealmPanel(Args);
	});
}

bool UBSDevSubsystem::IsRealmAdmin(const APlayerController* Player) const
{
	const UBSNetRealm* Realm = UBSNetRealm::Get(this);
	// The verified admission predicate uses the grant set supplied by the caller.
	// In particular BS_PLUGIN_VIEWERS never supplies a grant here.
	return IsPanelAllowed() && GetWorld()->GetNetMode() == NM_DedicatedServer && Player
		&& Player->GetWorld() == GetWorld() && Realm && Realm->StaffGrade(Player, RealmAdmins) > 0;
}

bool UBSDevSubsystem::HasRealmPanelAccess() const
{
	return GetWorld()->GetNetMode() == NM_Client && IsPanelAllowed() && FPlatformTime::Seconds() < RealmAccessUntil;
}

void UBSDevSubsystem::RequestRealmPanel()
{
	using namespace BSRealmPanel;
	if (GetWorld()->GetNetMode() != NM_Client || !FBSNetRequests::CanSend(GetWorld())) return;
	const double Now = FPlatformTime::Seconds();
	if (RealmOpenRequest && Now < RealmOpenUntil) return;
	RealmOpenUntil = Now + 6.0;
	RealmOpenRequest = ++RealmSequence;
	FBSNetRequests::Send(GetWorld(), Kind, Request(RealmOpenRequest, Open, 0));
}

void UBSDevSubsystem::TickRealmAdmin()
{
	if (RealmAccessUntil <= 0) return;
	const double Now = FPlatformTime::Seconds();
	if (!HasRealmPanelAccess())
	{
		RealmAccessUntil = 0;
		RealmStats.Reset();
		RealmDetails.Reset();
		if (bPanelOpen) SetPanelOpen(false, TEXT("realm permission expired"));
		if (!TimeId.IsNone()) SetTime(nullptr);
	}
	else if (bPanelOpen && Now >= RealmRefreshAt)
	{
		RealmRefreshAt = Now + 4.0;
		FBSNetRequests::Send(GetWorld(), BSRealmPanel::Kind, BSRealmPanel::Request(++RealmSequence, BSRealmPanel::Refresh, 0));
	}
}

bool UBSDevSubsystem::IsPlayerSearchActive() const
{
	if (bRuleSearch && bPanelOpen && Page == PageByWord(TEXT("Game rules"))) return true;
	return bEditingPlayerQuery && bPanelOpen && (Page == 5 || bServerTools || bAccountView) && HasRealmPanelAccess();
}

void UBSDevSubsystem::EndPlayerSearch()
{
	bRuleSearch = false;
	bEditingPlayerQuery = false;
}

void UBSDevSubsystem::PlayerSearchChar(TCHAR Ch)
{
	if (!IsPlayerSearchActive()) return;
	FString& Draft = bRuleSearch ? RuleQuery : (bServerTools ? NoticeDraft : PlayerQuery);
	if (Ch == 8 && !Draft.IsEmpty()) Draft.LeftChopInline(1);
	else if (Ch >= 32 && Ch != 127 && Draft.Len() < (bServerTools ? 120 : bFirewallView ? 45 : 24)) Draft.AppendChar(Ch);
}

void UBSDevSubsystem::AuditIntervention(APlayerController* From, int32 Op, int64 TargetId, const TCHAR* Outcome)
{
	using namespace BSRealmPanel;
	if (Op <= Refresh || Op == Journal || Op == AccountList || Op == AccountInfo || Op == IpList || Op == IpPreview || Op >= Count) return;
	const UBSNetRealm* Host = UBSNetRealm::Get(this);
	const int64 ActorId = Host ? Host->LoadedHeroId(From) : 0;
	const FString Stamp = FDateTime::UtcNow().ToIso8601();
	UE_LOG(LogBrokenSky, Display, TEXT("RealmAudit utc=%s actor=%lld action=%s target=%lld outcome=%s"),
		*Stamp, ActorId, Actions[Op], TargetId, Outcome);
	RealmAudit.Insert(FString::Printf(TEXT("%s    #%lld    %s    %s    %s"), *Stamp.Mid(11, 8), ActorId,
		Actions[Op], TargetId ? *FString::Printf(TEXT("#%lld"), TargetId) : TEXT("-"), Outcome), 0);
	if (RealmAudit.Num() > 12) RealmAudit.Pop();
}

void UBSDevSubsystem::PressRealmButton(const FBSDevButton& Button)
{
	using namespace BSRealmPanel;
	EndPlayerSearch();
	if (Button.Line.StartsWith(TEXT("addon.")))
	{
		using A = FBSRealmAddons;
		const int32 Slot = Button.RealmValue;
		if (!A::ValidSlot(Slot) || RealmStats.Num() != FieldCount) return;
		const int32 Code = RealmStats[TrackerSettings + Slot];
		const int32 Rev = RealmStats[AddonRevision];
		if (Button.Line == TEXT("addon.edit"))
			AddonDraft = FAddonDraft{Slot, Rev, Code & 1023, (Code >> 10) & 1023};
		else if (Button.Line == TEXT("addon.cancel")) AddonDraft.Reset();
		else if (Button.Line == TEXT("addon.grant") || Button.Line == TEXT("addon.revoke"))
			SendRealmAddon(Slot, Rev, Button.Line == TEXT("addon.grant") ? A::Delegate : A::Revoke, 0, 0);
		else if (AddonDraft && AddonDraft->Slot == Slot)
		{
			auto& Draft = AddonDraft.GetValue();
			const bool bTracker = Slot == A::Tracker;
			if (Button.Line == TEXT("addon.minus")) Draft.First = FMath::Max(bTracker ? 1 : 2, Draft.First - 1);
			if (Button.Line == TEXT("addon.plus")) Draft.First = FMath::Min(bTracker ? 5 : 20, Draft.First + 1);
			if (Button.Line == TEXT("addon.less")) Draft.Second = FMath::Max(bTracker ? 0 : 10, Draft.Second - (bTracker ? 1 : 10));
			if (Button.Line == TEXT("addon.more")) Draft.Second = FMath::Min(bTracker ? 12 : 300, Draft.Second + (bTracker ? 1 : 10));
			if (Button.Line == TEXT("addon.apply")) SendRealmAddon(Slot, Draft.Revision, A::TurnOn, Draft.First, Draft.Second);
			if (Button.Line == TEXT("addon.off")) SendRealmAddon(Slot, Draft.Revision, A::TurnOff, 0, 0);
			if (Button.Line == TEXT("addon.undo")) SendRealmAddon(Slot, Draft.Revision, A::Restore, 0, 0);
		}
		if (Panel.IsValid()) Panel->OnPageChanged();
		return;
	}
	if (Button.Line == TEXT("banoptions"))
	{
		const int32 Account = Button.RealmValue;
		SetPage(9);
		bAccountView = true;
		AccountRows.Reset();
		AccountSerial = ++RealmSequence;
		FBSNetRequests::Send(GetWorld(), Kind, Request(AccountSerial, AccountInfo, Account));
		return;
	}
	if (Button.Line == TEXT("grades"))
	{
		bGradeEditor = !bGradeEditor;
		GradeDraft.Reset();
		return;
	}
	if (Button.Line == TEXT("pickgrade")) { GradeDraft = Button.Label; return; }
	if (Button.Line == TEXT("firewall"))
	{
		SetPage(9);
		bAccountView = bFirewallView = true;
		PlayerQuery.Reset();
		AccountRows.Reset();
		SelectedAccount = 0;
		AccountSerial = ++RealmSequence;
		FBSNetRequests::Send(GetWorld(), Kind, Request(AccountSerial, IpList, 0));
		return;
	}
	if (Button.Line == TEXT("ipcancel"))
	{
		RuleAddress.Reset();
		RemoveIpId = 0;
		return;
	}
	if (Button.Line == TEXT("ipprepare") || Button.Line == TEXT("iplift"))
	{
		RemoveIpId = Button.RealmValue;
		RuleAddress = PlayerQuery.TrimStartAndEnd();
		if (RemoveIpId)
		{
			RuleAddress.Reset();
			for (const FString& Line : AccountRows)
			{
				TArray<FString> Fields;
				Line.ParseIntoArray(Fields, TEXT("|"));
				if (Fields.Num() == 4 && FCString::Atoi(*Fields[1]) == RemoveIpId) RuleAddress = Fields[2];
			}
		}
		SanctionMinutes = 15;
		SanctionReason = TEXT("Rules");
		return;
	}
	if (Button.Line == TEXT("accounts") || Button.Line == TEXT("bans"))
	{
		SetPage(9);
		bAccountView = true;
		SelectedAccount = AccountPage = 0;
		AccountRows.Reset();
		PlayerQuery.Reset();
		AccountSearch.Reset();
		AccountFilter = Button.Line == TEXT("bans") ? TEXT("banned") : TEXT("all");
	}
	if (Button.Line == TEXT("directory") || Button.Line == TEXT("accounts") || Button.Line == TEXT("bans") || Button.Line == TEXT("filteraccounts"))
	{
		if (Button.Line == TEXT("filteraccounts"))
		{
			static const TCHAR* Modes[] = { TEXT("all"), TEXT("online"), TEXT("offline"), TEXT("banned"), TEXT("staff") };
			if (Button.RealmValue < 0 || Button.RealmValue >= UE_ARRAY_COUNT(Modes)) return;
			AccountFilter = Modes[Button.RealmValue];
			AccountPage = 0;
		}
		else if (Button.Line == TEXT("directory")) AccountPage = Button.RealmValue;
		if (!SelectedAccount) AccountSearch = PlayerQuery;
		else PlayerQuery = AccountSearch;
		PendingSanction.Reset();
		AccountSerial = ++RealmSequence;
		FBSNetArgs Payload = Request(AccountSerial, AccountList, AccountPage);
		Payload.SetText(AccountFilter + TEXT("|") + AccountSearch);
		FBSNetRequests::Send(GetWorld(), Kind, Payload);
		return;
	}
	if (Button.Line == TEXT("duration")) { SanctionMinutes = Button.RealmValue; return; }
	if (Button.Line == TEXT("reason")) { SanctionReason = Button.Label; return; }
	if (Button.Line == TEXT("prepareban"))
	{
		PendingSanction = FString::FromInt(Button.RealmValue);
		SanctionMinutes = 15;
		SanctionReason = TEXT("Rules");
		return;
	}
	if (Button.Line == TEXT("abortban")) { PendingSanction.Reset(); return; }
	if (Button.Line == TEXT("preparelift") || Button.Line == TEXT("preparedrop"))
	{
		PendingSanction = Button.Line == TEXT("preparelift") ? TEXT("lift") + FString::FromInt(Button.RealmValue) : TEXT("drop");
		return;
	}
	if (Button.Line == TEXT("servertools"))
	{
		SetPage(9);
		bServerTools = true;
		return;
	}
	if (Button.Line == TEXT("compose")) { bEditingPlayerQuery = true; return; }
	if (Button.Line == TEXT("cleartext")) { NoticeDraft.Reset(); return; }
	if (Button.Line == TEXT("prepare"))
	{
		PendingRestartSeconds = Button.RealmValue;
		ConfirmRestartUntil = FPlatformTime::Seconds() + 15.;
		return;
	}
	if (Button.Line == TEXT("restart") && bPanelOpen)
	{
		if (Button.RealmValue != PendingRestartSeconds || FPlatformTime::Seconds() > ConfirmRestartUntil) return;
		PendingRestartSeconds = 0;
	}
	if (Button.Line == TEXT("search")) { bEditingPlayerQuery = true; return; }
	if (Button.Line == TEXT("resetquery")) { PlayerQuery.Reset(); return; }
	if (Button.Line == TEXT("profile") || Button.Line == TEXT("list"))
	{
		SetPage(5);
		if (Button.Line == TEXT("profile")) ProfileHandle = Button.RealmValue;
		return;
	}
	if (Button.Line == TEXT("inspect"))
	{
		if (UBSPluginAdmin* Admin = GetWorld()->GetSubsystem<UBSPluginAdmin>()) Admin->Toggle(false);
		return;
	}
	if (Button.Line == TEXT("page"))
	{
		SetPage(Button.RealmValue);
		return;
	}
	for (int32 Op = Refresh; Op < Count; ++Op)
	{
		if (Button.Line == Actions[Op])
		{
			FBSNetArgs Payload = Request(++RealmSequence, Op, Button.RealmValue);
			if (Op >= AccountList && Op <= SetGrade)
			{
				AccountSerial = RealmSequence;
				if (Op == BanAccount || Op == BanHero)
					Payload.SetText(FString::Printf(TEXT("%d|%s|%s"), SanctionMinutes, *SanctionReason, *PendingSanction));
				if (Op == SetGrade) Payload.SetText(GradeDraft);
				if (Op == IpList) Payload.SetText(PlayerQuery.TrimStartAndEnd());
				if (Op == IpBlock)
					Payload.SetText(FString::Printf(TEXT("%s|%d|%s"), *RuleAddress, SanctionMinutes, *SanctionReason));
				if (Op == LiftBan) Payload.SetText(PendingSanction.Mid(4));
				if (Op == AccountNote || Op == AccountWarn) Payload.SetText(PlayerQuery);
				PendingSanction.Reset();
			}
			if (Op == RealmBroadcast) Payload.SetText(NoticeDraft);
			if (Op == EditGameRule) Payload.SetText(FBSWorldRules::Get().Pack(RuleDraft));
			FBSNetRequests::Send(GetWorld(), Kind, Payload);
			return;
		}
	}
}

void UBSDevSubsystem::ServeRealmAction(APlayerController* From, APawn* Pawn, const FBSNetArgs& Args)
{
	using namespace BSRealmPanel;
	if (!From || GetWorld()->GetNetMode() != NM_DedicatedServer) return;
	ACharacter* Character = Cast<ACharacter>(Pawn);
	const int32 Op = Args.Int(Action, -1);
	const int32 Arg = Args.Int(Value);
	const UBSNetRealm* Authority = UBSNetRealm::Get(this);
	const int32 Rank = Authority ? Authority->StaffGrade(From, RealmAdmins) : 0;
	if (!Allowed(Rank, Op) || !IsRealmAdmin(From) || !Character || Character->GetController() != From
		|| Args.Ints.Num() != (Op == ChangeAddon ? 7 : 3) || !Args.Floats.IsEmpty() || !Args.Actors.IsEmpty() || !Args.Names.IsEmpty()
		|| (Op == RealmBroadcast || (Op >= AccountList && Op <= SetGrade) ? Args.Text.Len() > 120 : Op == EditGameRule ? Args.Text.Len() > 2048 : !Args.Text.IsEmpty()) || Args.Int(Serial) <= 0 || Op < Open || Op >= Count)
	{
		AuditIntervention(From, Op, 0, TEXT("denied"));
		FBSNetRequests::Refuse(From, Kind, TEXT("realm admin denied"), true);
		FBSNetRequests::Notify(From, Kind, Request(Args.Int(Serial), -1, 0));
		return;
	}
	const double Now = FPlatformTime::Seconds();
	for (auto It = RealmNextAction.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid()) It.RemoveCurrent();
	}
	// A scheduled refresh must never consume the next operator click.
	FRealmCooldown& Limits = RealmNextAction.FindOrAdd(From);
	double& Next = Op == Refresh ? Limits.Refresh : Limits.Action;
	if (Now < Next)
	{
		if (Op == Refresh) return; // Coalesce duplicate snapshots already in flight.
		AuditIntervention(From, Op, 0, TEXT("throttled"));
		FBSNetRequests::Refuse(From, Kind, TEXT("admin rate limit"), true);
		return;
	}
	Next = Now + 0.2;
	UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Character);
	UBSMountComponent* Riding = Character->FindComponentByClass<UBSMountComponent>();
	UBSCreatureSubsystem* Camps = UBSCreatureSubsystem::Get(this);
	const auto& Mounts = UBSGameSettings::Get()->Mounts;
	UBSNetRealm* Realm = UBSNetRealm::Get(this);
	if (Op >= AccountList && Op <= SetGrade)
	{
		const TWeakObjectPtr<UBSDevSubsystem> Weak(this);
		const TWeakObjectPtr<APlayerController> Caller(From);
		const int64 Actor = Realm->LoadedHeroId(From);
		const int32 Seq = Args.Int(Serial);
		const FString Words = Args.Text;
		const FString Command = Op == AccountInfo ? TEXT("profile") : Actions[Op];
		Realm->AccountRequest(From, RealmAdmins, Command, Arg, Words,
			[Weak, Caller, Actor, Op, Arg, Seq, Words](const FBSNetAnswer& Answer)
		{
			auto* Dev = Weak.Get();
			auto* PC = Caller.Get();
			if (!Dev) return;
			UBSNetRealm* Host = UBSNetRealm::Get(Dev);
			if (!Host) return;
			UE_LOG(LogBrokenSky, Display, TEXT("AccountAdmin actor=%lld action=%s account=%d applied=%d"), Actor, Actions[Op], Arg, Answer.bOk);
			if (Answer.bOk && Op == SetGrade)
			{
				const int32 NewGrade = Answer.Int(TEXT("grade"));
				Host->UpdateGrade(Arg, NewGrade);
				for (auto It = Dev->GetWorld()->GetPlayerControllerIterator(); It; ++It)
				{
					APlayerController* Changed = It->Get();
					if (!Changed || Host->LoadedAccountId(Changed) != Arg) continue;
					if (APawn* Body = Changed->GetPawn())
					{
						Body->SetActorHiddenInGame(false);
						if (auto* Member = UBSCombatSubsystem::GetCombatOf(Body)) Member->SetStaffGuard(false);
					}
					FBSNetRequests::Notify(Changed, Kind, Request(Seq, -2, NewGrade));
				}
			}
			if (Answer.bOk && (Op == BanAccount || Op == BanHero || Op == AccountWarn || Op == AccountDrop))
			{
				TArray<FString> Parts;
				Words.ParseIntoArray(Parts, TEXT("|"));
				TArray<TWeakObjectPtr<APlayerController>> Recipients;
				for (auto It = Dev->GetWorld()->GetPlayerControllerIterator(); It; ++It)
				{
					APlayerController* Other = It->Get();
					if (Other && Host->LoadedAccountId(Other) == Arg && !Dev->IsRealmAdmin(Other)
						&& (Op != BanHero || (Parts.Num() == 3 && LexToString(Host->LoadedHeroId(Other)) == Parts[2])))
						Recipients.Add(Other);
				}
				for (auto Recipient : Recipients)
				{
					if (!Recipient.IsValid()) continue;
					if (Op == AccountWarn)
						FBSNetRequests::Notify(Recipient.Get(), TEXT("chat.realm_notice"), FBSNetArgs().SetText(TEXT("Warning: ") + Words.Left(36)));
					else Host->SendAway(Recipient.Get(), Op == AccountDrop ? TEXT("admin_kick") : TEXT("realm_banned"));
				}
			}
			if (!PC || !Dev->IsRealmAdmin(PC) || Host->LoadedHeroId(PC) != Actor) return;
			Dev->AuditIntervention(PC, Op, Arg, Answer.bOk ? TEXT("applied") : TEXT("refused"));
			FBSNetArgs Result = Request(Seq, Op, Arg);
			Result.AddInt(Answer.bOk ? 1 : 0);
			Result.SetText(Answer.bOk ? Answer.Text(TEXT("panel")) : TEXT("Action refused or service unavailable."));
			FBSNetRequests::Notify(PC, Kind, Result);
		});
		return;
	}
	// Session handles never shift to another player after a disconnect or a roster reorder.
	for (auto It = StaffReturns.CreateIterator(); It; ++It)
		if (!It.Key().IsValid()) It.RemoveCurrent();
	for (auto It = StaffJail.CreateIterator(); It; ++It)
		if (!(*It).IsValid()) It.RemoveCurrent();
	for (auto It = Limits.Targets.CreateIterator(); It; ++It)
		if (!It.Key().IsValid()) It.RemoveCurrent();
	APlayerController* Target = nullptr;
	TArray<APlayerController*> Others;
	TArray<APlayerController*> Admins;
	for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		if (APlayerController* PC = It->Get())
		{
			if (PC == From) continue;
			if (Realm->StaffGrade(PC, RealmAdmins) > 0) { Admins.Add(PC); continue; }
			if (!PC->GetPawn() || Realm->LoadedHeroId(PC) <= 0) continue;
			if (!Limits.Targets.Contains(PC)) Limits.Targets.Add(PC, Limits.NextTarget++);
			if (Limits.Targets.FindChecked(PC) == Arg) Target = PC;
			Others.Add(PC);
		}
	}
	Others.Sort([Realm](const APlayerController& A, const APlayerController& B)
	{
		const int64 Ha = Realm ? Realm->LoadedHeroId(&A) : 0;
		const int64 Hb = Realm ? Realm->LoadedHeroId(&B) : 0;
		if (Ha != Hb) return Ha < Hb;
		return A.GetName() < B.GetName();
	});
	const int64 TargetId = Target && Op >= Kick && Op < Journal ? Realm->LoadedHeroId(Target) : 0;
	bool bOK = false;
	bool bSaveHero = false;
	switch (Op)
	{
	case EditGameRule:
		if (ABSGameState* State = GetWorld()->GetGameState<ABSGameState>()) bOK = State->CommitRules(Arg, Args.Text);
		break;
	case RealmBroadcast:
	{
		int32 Removed = 0;
		const FString Words = FBSNetChat::CleanWords(Args.Text, Removed);
		bOK = Arg == 0 && !Removed && FBSNetChat::HasSeenCharacter(Words) && Realm->Announce(Words);
		break;
	}
	case SaveAllHeroes:
		bOK = Arg == 0 && Realm->SaveOnlineHeroes();
		break;
	case ToggleDoor:
		bOK = (Arg == 0 || Arg == 1) && Realm->SetMaintenance(Arg == 1, RealmAdmins);
		break;
	case ScheduleReboot:
		bOK = Arg > 0 && Realm->ScheduleRestart(Arg);
		break;
	case CancelReboot:
		bOK = Arg == 0 && Realm->ScheduleRestart(0);
		break;
	case Open:
	case Journal:
	case Refresh:
		bOK = Arg == 0;
		break;
	case Level:
		if (Unit && !Unit->IsDead() && Algo::Find(Levels, Arg))
		{
			Unit->SetLevel(Arg, true);
			bSaveHero = bOK = Unit->GetLevel() == Arg;
		}
		break;
	case BSRealmPanel::GiveGear:
		if (Unit)
		{
			const auto* Set = GearSets.Find(Unit->GetClassId());
			UBSInventoryComponent* Bag = Character->FindComponentByClass<UBSInventoryComponent>();
			if (Bag && Set && Set->IsValidIndex(Arg) && Bag->GetUsedSlots() < Bag->GetSlotCount())
			{
				bSaveHero = bOK = Bag->AddItem((*Set)[Arg], 1) == 0;
			}
		}
		break;
	case Mount:
		if (Riding && Unit && !Unit->IsDead() && (Arg == -1 || Mounts.IsValidIndex(Arg)))
		{
			UBSNetHeroComponent* NetHero = Character->FindComponentByClass<UBSNetHeroComponent>();
			bOK = NetHero && NetHero->SetRealmMount(Arg == -1 ? NAME_None : Mounts[Arg].Id);
		}
		break;
	case BSRealmPanel::Visit:
		if (FeaturedPlaces.IsValidIndex(Arg) && Unit && !Unit->IsDead())
		{
			const FBSDevPlace* Place = FindPlace(FeaturedPlaces[Arg]);
			FVector Ground;
			float Away = 0;
			bool bClear = false;
			if (Place && Place->Line.IsEmpty() && FindGround(*Place, Ground, Away, bClear, Character) && bClear)
			{
				const FVector At = Ground + FVector(0, 0, Character->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 3.f);
				if (UBSHeroMovementComponent* Move = Character->FindComponentByClass<UBSHeroMovementComponent>())
				{
					Move->ServerPlace(At, Place->Yaw);
					bOK = FVector::DistSquared(Character->GetActorLocation(), At) <= 25.0;
				}
			}
		}
		break;
	case Light:
		bOK = Arg == -1 || Times.IsValidIndex(Arg);
		break;
	case Spawn:
		if (Camps && Arg >= 0 && Arg < UE_ARRAY_COUNT(Packs))
		{
			const FPack& Pack = Packs[Arg];
			const FVector At = Character->GetActorLocation() + Character->GetActorForwardVector() * UBSDevSettings::Get()->SpawnForwardCm;
			bOK = Camps->AddOnceCamp(FName(Pack.Creature), At, Pack.Size == 1 ? 40.f : 260.f, Pack.Size, 0, CampTag, 0.f) != INDEX_NONE;
		}
		break;
	case Clear:
		if (Camps && Arg == 0)
		{
			Camps->RemoveTagged(CampTag);
			bOK = true;
		}
		break;
	case ChangeAddon:
		bOK = RealmAddons.Realm == Realm->HostRealmId()
			&& RealmAddons.Commit(GetWorld(), Rank, Arg, Args.Int(3), Args.Int(4), Args.Int(5), Args.Int(6));
		UE_LOG(LogBrokenSky, Display, TEXT("RealmAddon actor=%lld grade=%d slot=%d change=%d expected=%d current=%d applied=%d"),
			Realm->LoadedHeroId(From), Rank, Arg, Args.Int(4), Args.Int(3), RealmAddons.Revision, bOK);
		break;
	case Enable:
	case Disable:
		bOK = SetRealmAddon(Arg, Op == Enable);
		break;
	case Ticket:
		// Closed presets only. The client cannot supply file names, commands or note text.
		if (Arg == 0) bOK = Run(TEXT("tickets add Player report: test ticket"));
		if (Arg == 1) bOK = Run(TEXT("tickets add Survey: gameplay feedback"));
		if (Arg == 2) bOK = Run(TEXT("tickets add Bug: needs repro"));
		break;
	case GoToPlayer:
	case BringPlayer:
	case HealPlayer:
	case RevivePlayer:
	{
		ACharacter* Other = Target ? Cast<ACharacter>(Target->GetPawn()) : nullptr;
		UBSCombatComponent* Member = Other ? UBSCombatSubsystem::GetCombatOf(Other) : nullptr;
		if (!Member || !TargetId || Other->GetController() != Target || !Unit) break;
		if (Op == HealPlayer || Op == RevivePlayer)
		{
			if (Op == HealPlayer && !Member->IsDead() && Member->GetHealth() < Member->GetMaxHealth())
				Member->ApplyHeal(Member->GetMaxHealth(), nullptr, NAME_None);
			else if (Op == RevivePlayer && Member->IsDead())
				Member->Revive(FVector::ZeroVector, 1.f);
			else break;
			bOK = !Member->IsDead() && Member->GetHealth() >= Member->GetMaxHealth();
			if (bOK) Realm->RequestSave(Target, TEXT("admin recovery"));
			break;
		}
		if (Unit->IsDead() || Member->IsDead()) break;
		ACharacter* Mover = Op == GoToPlayer ? Character : Other;
		ACharacter* Anchor = Op == GoToPlayer ? Other : Character;
		auto* Movement = Mover->FindComponentByClass<UBSHeroMovementComponent>();
		if (!Movement || (Op == GoToPlayer ? Unit : Member)->IsAdminFrozen()) break;
		const FVector Center = Anchor->GetActorLocation();
		for (int32 Side = 0; Side < 8; ++Side)
		{
			FBSDevPlace Spot;
			Spot.Ground = EBSDevGround::Top;
			Spot.At = FVector2D(Center + FRotator(0, 45.f * Side, 0).Vector() * 200.f);
			Spot.Z = Center.Z;
			FVector Ground;
			float Away = 0;
			bool bClear = false;
			if (!FindGround(Spot, Ground, Away, bClear, Mover) || !bClear) continue;
			const FVector At = Ground + FVector(0, 0, Mover->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 3.f);
			if (FMath::Abs(At.Z - Center.Z) > 160.f) continue;
			const FTransform Before = Mover->GetActorTransform();
			Movement->ServerPlace(At, (Center - At).Rotation().Yaw);
			bOK = Mover->GetActorLocation().Equals(At, 5.f);
			if (bOK && Op == BringPlayer) StaffReturns.Add(Target, Before);
			if (bOK) Realm->RequestSave(Op == GoToPlayer ? From : Target, TEXT("admin travel"));
			break;
		}
		break;
	}
	case HideSelf:
	case RevealSelf:
		Character->SetActorHiddenInGame(Op == HideSelf);
		bOK = Character->IsHidden() == (Op == HideSelf);
		break;
	case GuardSelf:
	case UnguardSelf:
		if (Unit) { Unit->SetStaffGuard(Op == GuardSelf); bOK = true; }
		break;
	case RestorePower:
	case Slay:
	case ReturnPlayer:
	case JailPlayer:
	case ReleasePlayer:
		if (Target && Target->GetPawn())
		{
			APawn* Body = Target->GetPawn();
			auto* Member = UBSCombatSubsystem::GetCombatOf(Body);
			if (!Member) break;
			if (Op == RestorePower && !Member->IsDead())
			{
				Member->StaffRestore();
				bOK = Member->GetResource() == Member->GetMaxResource();
			}
			if (Op == Slay && !Member->IsDead())
			{
				Member->ApplyDamage(Member->GetMaxHealth()*100.f, nullptr, NAME_None);
				bOK = Member->IsDead();
			}
			if (Op == JailPlayer && !Member->IsAdminFrozen() && !Member->IsAdminMuted())
			{
				StaffJail.Add(Target);
				Member->SetAdminFrozen(true);
				Member->SetAdminMuted(true);
				bOK = true;
			}
			if (Op == ReleasePlayer && StaffJail.Remove(Target))
			{
				Member->SetAdminFrozen(false);
				Member->SetAdminMuted(false);
				bOK = true;
			}
			if (Op == ReturnPlayer && !Member->IsAdminFrozen())
			{
				const auto* Saved = StaffReturns.Find(Target);
				auto* Move = Body->FindComponentByClass<UBSHeroMovementComponent>();
				if (Saved && Move && !Member->IsDead())
				{
					Move->ServerPlace(Saved->GetLocation(), Saved->Rotator().Yaw);
					bOK = Body->GetActorLocation().Equals(Saved->GetLocation(), 5.f);
					if (bOK) { StaffReturns.Remove(Target); Realm->RequestSave(Target, TEXT("staff return")); }
				}
			}
		}
		break;
	case Kick:
	case FreezePlayer:
	case UnfreezePlayer:
	case MutePlayer:
	case UnmutePlayer:
		if (Target)
		{
			if (UBSCombatComponent* Member = UBSCombatSubsystem::GetCombatOf(Target->GetPawn()))
			{
				if (StaffJail.Contains(Target) && Op != Kick) break;
				if (Op == Kick) Realm->SendAway(Target, TEXT("admin_kick"));
				else if (Op == FreezePlayer || Op == UnfreezePlayer)
				{
					Member->SetAdminFrozen(Op == FreezePlayer);
					if (Op == FreezePlayer)
						if (auto* Move = Target->GetPawn()->GetMovementComponent()) Move->StopMovementImmediately();
				}
				else Member->SetAdminMuted(Op == MutePlayer);
				bOK = true;
			}
		}
		break;
	}
	AuditIntervention(From, Op, TargetId, bOK ? TEXT("applied") : TEXT("refused"));
	if (bSaveHero) Realm->RequestSave(From, TEXT("realm admin"));
	if (Op != Refresh)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("RealmAdmin hero=%lld action=%s value=%d applied=%d"), Realm->LoadedHeroId(From), Actions[Op], Arg, bOK);
	}
	if (!bOK) FBSNetRequests::Refuse(From, Kind, TEXT("admin action refused"), true);
	FBSNetArgs Reply = Request(Args.Int(Serial), Op, Arg);
	Reply.AddInt(bOK).AddInt(Unit ? Unit->GetLevel() : 0).AddInt(GetWorld()->GetNumPlayerControllers());
	int32 Living = 0;
	for (TActorIterator<ABSCreature> It(GetWorld()); It; ++It) ++Living;
	const UBSItemSubsystem* Catalogue = UBSItemSubsystem::Get(this);
	Reply.AddInt(Living).AddInt(Catalogue ? Catalogue->GetItemCount() : 0);
	Reply.AddInt(FMath::FloorToInt(GetWorld()->GetRealTimeSeconds()));
	Reply.AddInt(FMath::RoundToInt(1.0 / FMath::Max(FApp::GetDeltaTime(), 0.0001)));
	Reply.AddInt(Rank >= 5 ? RealmAddonState() : 0);
	Reply.AddInt(Riding && Riding->HasMount() ? Mounts.IndexOfByPredicate([Riding](const FBSMountSpec& M) { return M.Id == Riding->GetSpec().Id; }) : -1);
	const int64 ProcessMb = static_cast<int64>(FPlatformMemory::GetStats().UsedPhysical) / (1024 * 1024);
	Reply.AddInt(static_cast<int32>(FMath::Min<int64>(ProcessMb, MAX_int32)));
	static_assert(FieldCount <= FBSNetArgs::MostInts);
	Reply.AddInt(Rank >= 5 ? RealmAddons.Revision : 0);
	Reply.AddInt(Rank >= 5 ? RealmAddons.Describe(FBSRealmAddons::Tracker) : 0);
	Reply.AddInt(Rank >= 5 ? RealmAddons.Describe(FBSRealmAddons::Trade) : 0);
	// Bound both lists independently to stay below MostTextBytes even with UTF-8 names.
	RefreshTickets();
	auto Append = [&Reply](const FString& S)
	{
		const FString Line = S.Replace(TEXT("\n"), TEXT(" ")).Replace(TEXT("\r"), TEXT(" "));
		if (FTCHARToUTF8(*Reply.Text).Length() + FTCHARToUTF8(*Line).Length() + 1 <= FBSNetArgs::MostTextBytes)
			Reply.Text += Line + TEXT("\n");
	};
	if (Op == Journal)
	{
		for (const FString& Entry : RealmAudit) Append(Entry);
		FBSNetRequests::Notify(From, Kind, Reply);
		return;
	}
	Append(RecentTickets.Title);
	Append(FString::Printf(TEXT("GRADE %d"), Rank));
	Append(Realm->ServerStatus());
	FString OSName, OSVersion;
	FPlatformMisc::GetOSVersions(OSName, OSVersion);
	FString PlatformLabel, PlatformBuild;
	if (OSName.Split(TEXT(" ["), &PlatformLabel, &PlatformBuild))
	{
		PlatformBuild.RemoveFromEnd(TEXT("]"));
		Append(TEXT("OS ") + PlatformLabel);
		Append(TEXT("BUILD ") + PlatformBuild);
	}
	else Append(TEXT("OS ") + OSName);
	Append(TEXT("ENG ") + FEngineVersion::Current().ToString(EVersionComponent::Patch));
	if (FApp::IsUnattended())
		UE_LOG(LogBrokenSky, Display, TEXT("RealmHealth players=%d creatures=%d fps=%d uptime=%d ram=%d engine=%s os=%s"),
			Reply.Int(Players), Living, Reply.Int(FPS), Reply.Int(Uptime), Reply.Int(MemoryMb),
			*FEngineVersion::Current().ToString(EVersionComponent::Patch), *OSName);
	for (const FBSDevRow& Row : RecentTickets.Rows) Append(TEXT("T ") + Row.Label);
	if (Unit) Append(FString::Printf(TEXT("ME %s    /    %s"), *Unit->GetUnitName(), Grades[Rank]));
	for (APlayerController* Admin : Admins)
	{
		const APawn* AdminPawn = Admin ? Admin->GetPawn() : nullptr;
		const UBSCombatComponent* AdminUnit = AdminPawn ? UBSCombatSubsystem::GetCombatOf(AdminPawn) : nullptr;
		if (AdminUnit) Append(FString::Printf(TEXT("ADMIN %s    /    %s"), *AdminUnit->GetUnitName(), Grades[Realm->StaffGrade(Admin, RealmAdmins)]));
	}
	for (APlayerController* PC : Others)
	{
		const APawn* Other = PC ? PC->GetPawn() : nullptr;
		const UBSCombatComponent* Member = Other ? UBSCombatSubsystem::GetCombatOf(Other) : nullptr;
		if (Member && Unit && Unit->GetTarget() == Member)
			Append(FString::Printf(TEXT("TARGET %d"), Limits.Targets.FindChecked(PC)));
		if (Member) Append(FString::Printf(TEXT("P %d %d %s    %s    Lv. %d"), Limits.Targets.FindChecked(PC),
			(Member->IsAdminFrozen() ? 1 : 0) | (Member->IsAdminMuted() ? 2 : 0) | (StaffJail.Contains(PC) ? 4 : 0), *Member->GetUnitName(), ClassLabel(Member->GetClassId()), Member->GetLevel()));
	}
	// Keep the roster ahead of optional detail lines in the bounded reply.
	for (APlayerController* PC : Others)
	{
		const APawn* Body = PC->GetPawn();
		const auto* Member = Body ? UBSCombatSubsystem::GetCombatOf(Body) : nullptr;
		if (!Member) continue;
		const FVector Pos = Body->GetActorLocation();
		Append(FString::Printf(TEXT("D %d %lld %lld %d %d %d %d %.0f %.0f %.0f"), Limits.Targets.FindChecked(PC),
			Realm->LoadedAccountId(PC), Realm->LoadedHeroId(PC), FMath::CeilToInt(Member->GetHealth()),
			FMath::CeilToInt(Member->GetMaxHealth()), Member->IsDead(),
			PC->PlayerState ? FMath::RoundToInt(PC->PlayerState->GetPingInMilliseconds()) : -1, Pos.X, Pos.Y, Pos.Z));
	}
	FBSNetRequests::Notify(From, Kind, Reply);
}

void UBSDevSubsystem::ReceiveRealmPanel(const FBSNetArgs& Args)
{
	using namespace BSRealmPanel;
	if (GetWorld()->GetNetMode() != NM_Client || !IsPanelAllowed()) return;
	const double Now = FPlatformTime::Seconds();
	const int32 Op = Args.Int(Action, -1);
	if (Op == -2)
	{
		RealmAccessUntil = 0;
		RealmStats.Reset();
		RealmDetails.Reset();
		AccountRows.Reset();
		RealmJournalView.Reset();
		if (bPanelOpen) SetPanelOpen(false, TEXT("realm grade changed"));
		UE_LOG(LogBrokenSky, Display, TEXT("StaffGrade changed=%d"), Args.Int(Value));
		return;
	}
	if (Op == -1)
	{
		RealmOpenRequest = 0;
		RealmAccessUntil = Now;
		TickRealmAdmin();
		Say(TEXT("Realm administrator access denied."), true);
		return;
	}
	if (Op >= AccountList && Op <= SetGrade && Args.Ints.Num() == 4)
	{
		if (!bPanelOpen || !bAccountView || !HasRealmPanelAccess() || AccountSerial != Args.Int(Serial)) return;
		PendingSanction.Reset();
		if (!Args.Int(Success)) { Say(Args.Text, true); return; }
		if (Op == IpPreview)
		{
			FString Address = Args.Text;
			if (!Address.RemoveFromStart(TEXT("preview|"))) return;
			SetPage(9);
			bAccountView = bFirewallView = true;
			SelectedAccount = 0;
			AccountRows.Reset();
			PlayerQuery.Reset();
			RuleAddress = Address;
			SanctionMinutes = 15;
			SanctionReason = TEXT("Rules");
			return;
		}
		if (Op == SetGrade)
		{
			GradeDraft.Reset();
			bGradeEditor = false;
		}
		if (Op >= IpList && Op <= IpRemove)
		{
			RuleAddress.Reset();
			RemoveIpId = 0;
			Args.Text.ParseIntoArrayLines(AccountRows, true);
			if (Op != IpList) PlayerQuery.Reset();
			Say(Op == IpList ? TEXT("Active IP rules updated.") : TEXT("Firewall updated."));
			if (Panel.IsValid()) Panel->OnPageChanged();
			return;
		}
		Args.Text.ParseIntoArrayLines(AccountRows, true);
		SelectedAccount = Op == AccountList ? 0 : Args.Int(Value);
		if (Op != AccountList) PlayerQuery.Reset();
		Say(Op <= AccountInfo ? TEXT("Account service updated.") : TEXT("Recorded by the account service."));
		if (Panel.IsValid()) Panel->OnPageChanged();
		return;
	}
	if (Args.Ints.Num() != FieldCount || Op < Open || Op >= Count) return;
	if (Op == Open)
	{
		if (!RealmOpenRequest || RealmOpenRequest != Args.Int(Serial) || Now > RealmOpenUntil || !Args.Int(Success)) return;
		RealmOpenRequest = 0;
	}
	else if (!bPanelOpen || !HasRealmPanelAccess()) return;
	RealmAccessUntil = Now + 12.0;
	RealmRefreshAt = Now + 4.0;
	if (Op == Journal)
	{
		Args.Text.ParseIntoArrayLines(RealmJournalView, true);
		SetPage(5);
		bShowJournal = true;
		return;
	}
	if (Op == Open || Op == ChangeAddon) AddonDraft.Reset();
	RealmStats = Args.Ints;
	Args.Text.ParseIntoArrayLines(RealmDetails, true);
	if (Op == Open)
	{
		TGuardValue<bool> Approved(bOpeningFromServer, true);
		SetPanelOpen(true, TEXT("verified realm administrator"));
	}
	if (Op == EditGameRule && Args.Int(Success)) RuleDraft.Reset();
	if (Op == ChangeAddon) Say(Args.Int(Success) ? TEXT("Realm add-on saved.") : TEXT("No change. Check access, revision, or active trades."), !Args.Int(Success));
	else if (!Args.Int(Success)) Say(Op == EditGameRule ? TEXT("Rules rejected. Cancel and refresh before retrying.") : TEXT("The server refused this action."), true);
	else if (Op == RealmBroadcast) { NoticeDraft.Reset(); Say(TEXT("Announcement sent to the realm.")); }
	else if (Op == SaveAllHeroes) Say(TEXT("Save requested. Check the confirmed count above."));
	else if (Op == Light)
	{
		const int32 Index = Args.Int(Value);
		SetTime(Times.IsValidIndex(Index) ? &Times[Index] : nullptr);
	}
	else if (Op != Refresh) Say(Op == Open ? TEXT("Realm administrator") : TEXT("Applied by the server."));
	if (Panel.IsValid() && Op != Refresh && Op != EditGameRule) Panel->OnPageChanged();
}

void UBSDevSubsystem::BuildRealmPage(int32 InPage, TArray<FBSDevSection>& Out) const
{
	using namespace BSRealmPanel;
	if (RealmStats.Num() != FieldCount) return;
	auto Section = [&Out](const FString& Title, const FString& Note, int32 Columns = 3) -> FBSDevSection&
	{
		auto& S = Out.AddDefaulted_GetRef();
		S.Title = Title;
		S.Note = Note;
		S.Columns = Columns;
		return S;
	};
	int32 Rank = 0;
	for (const FString& Line : RealmDetails)
		if (Line.StartsWith(TEXT("GRADE "))) Rank = FCString::Atoi(*Line.Mid(6));
	auto Add = [&Out, Rank](const FString& Label, const TCHAR* Key, int32 Arg = 0, bool bOn = false) -> FBSDevButton&
	{
		auto& S = Out.Last();
		if (S.Rows.IsEmpty() || !S.Rows.Last().Label.IsEmpty() || S.Rows.Last().Buttons.Num() == S.Columns) S.Rows.AddDefaulted();
		auto& B = S.Rows.Last().Buttons.AddDefaulted_GetRef();
		B.Label = Label;
		B.Line = Key;
		B.RealmValue = Arg;
		B.bOn = bOn;
		for (int32 Op = Refresh; Op < Count; ++Op)
			if (B.Line == Actions[Op]) B.bEnabled = Allowed(Rank, Op);
		return B;
	};
	auto RosterList = [&]()
	{
		auto& S = Section(TEXT("Players in this realm"), TEXT("Administrators are listed separately. Freeze blocks movement. Mute blocks chat."), 2);
		for (const FString& Line : RealmDetails)
		{
			if (Line.StartsWith(TEXT("ME "))) S.Rows.AddDefaulted_GetRef().Label = TEXT("You    /    ") + Line.Mid(3);
		}
		for (const FString& Line : RealmDetails)
		{
			if (!Line.StartsWith(TEXT("ADMIN "))) continue;
			FBSDevRow& Row = S.Rows.AddDefaulted_GetRef();
			Row.Label = Line.Mid(6);
			Row.Note = TEXT("Staff");
		}
		for (const FString& Line : RealmDetails)
		{
			if (!Line.StartsWith(TEXT("P "))) continue;
			FBSDevRow& Row = S.Rows.AddDefaulted_GetRef();
			FString Handle, Rest, Flags;
			if (!Line.Mid(2).Split(TEXT(" "), &Handle, &Rest) || !Rest.Split(TEXT(" "), &Flags, &Row.Label)) continue;
			const int32 Index = FCString::Atoi(*Handle);
			const int32 State = FCString::Atoi(*Flags);
			if (!Allowed(Rank, Kick)) continue;
			FBSDevButton& KickButton = Row.Buttons.AddDefaulted_GetRef();
			KickButton.Label = TEXT("Kick");
			KickButton.Line = TEXT("kick");
			KickButton.RealmValue = Index;
			FBSDevButton& FreezeButton = Row.Buttons.AddDefaulted_GetRef();
			FreezeButton.Label = (State & 1) ? TEXT("Unfreeze") : TEXT("Freeze");
			FreezeButton.Line = (State & 1) ? TEXT("unfreeze") : TEXT("freeze");
			FreezeButton.RealmValue = Index;
			FBSDevButton& MuteButton = Row.Buttons.AddDefaulted_GetRef();
			MuteButton.Label = (State & 2) ? TEXT("Unmute") : TEXT("Mute");
			MuteButton.Line = (State & 2) ? TEXT("unmute") : TEXT("mute");
			MuteButton.RealmValue = Index;
		}
		Add(TEXT("Refresh players"), TEXT("refresh"));
		Add(TEXT("Player directory"), TEXT("list"));
	};
	auto DetailLine = [this](const TCHAR* Prefix) -> FString
	{
		for (const FString& Line : RealmDetails)
		{
			if (Line.StartsWith(Prefix)) return Line.Mid(FCString::Strlen(Prefix));
		}
		return FString(TEXT("Unavailable"));
	};
	const ACharacter* Character = GetHero();
	const UBSCombatComponent* Unit = Character ? UBSCombatSubsystem::GetCombatOf(Character) : nullptr;
	if (Rank < 1 || Rank > 6) return;
	auto StaffTools = [&]()
	{
		Section(TEXT("Staff commands"), FString::Printf(TEXT("Access: %s    /    Self"), Grades[Rank]), 2);
		if (Rank >= 2)
		{
			Add(TEXT("Hide"), TEXT("hide"));
			Add(TEXT("Unhide"), TEXT("unhide"));
			Add(TEXT("Invulnerable"), TEXT("guard"));
			Add(TEXT("Vulnerable"), TEXT("unguard"));
		}
		Add(TEXT("Players"), TEXT("list"));
		for (const FString& Line : RealmDetails)
			if (Line.StartsWith(TEXT("TARGET "))) Add(TEXT("Inspect target"), TEXT("profile"), FCString::Atoi(*Line.Mid(7)));
	};
	switch (InPage)
	{
	case 0:
	{
		auto& Profile = Section(TEXT("Realm character"), TEXT("Changes apply to your connected character and are saved by the server."));
		if (Unit)
		{
			Profile.Facts.Emplace(TEXT("Hero"), Unit->GetUnitName());
			Profile.Facts.Emplace(TEXT("Class"), Unit->GetClassId().ToString());
		}
		Profile.Facts.Emplace(TEXT("Server level"), FString::FromInt(RealmStats[HeroLevel]));
		Profile.Facts.Emplace(TEXT("Access"), Grades[Rank]);
		Section(TEXT("Choose a level"), TEXT("Changes your level and skills. Quest history stays intact."));
		for (int32 N : Levels) Add(FString::Printf(TEXT("Level %d"), N), TEXT("level"), N, RealmStats[HeroLevel] == N);
		break;
	}
	case 1:
		Section(TEXT("Travel"), TEXT("Move your character to a destination with clear ground on the server."), 2);
		for (int32 I = 0; I < FeaturedPlaces.Num(); ++I)
		{
			const auto* Place = FindPlace(FeaturedPlaces[I]);
			if (Place && Place->Line.IsEmpty()) Add(Place->Name, TEXT("visit"), I);
		}
		break;
	case 2:
		Section(TEXT("Light preview"), TEXT("Only your view changes. The original lighting returns when access expires."), 2);
		for (int32 I = 0; I < Times.Num(); ++I) Add(Times[I].Name, TEXT("light"), I, Times[I].Id == TimeId);
		Add(TEXT("Original light"), TEXT("light"), -1, TimeId.IsNone());
		break;
	case 3:
		Section(TEXT("Realm encounters"), TEXT("Spawn a group in front of you. Clear removes only groups summoned by realm administrators."), 2);
		for (int32 I = 0; I < UE_ARRAY_COUNT(Packs); ++I) Add(Packs[I].Label, TEXT("spawn"), I);
		Add(TEXT("Clear mobs"), TEXT("clear"));
		RosterList();
		break;
	case 4:
	{
		Section(TEXT("Class equipment"), TEXT("Each click adds one item to your saved inventory. Open the bag to equip it."), 2);
		const auto* Gear = Unit ? GearSets.Find(Unit->GetClassId()) : nullptr;
		if (Gear)
		{
			for (int32 I = 0; I < Gear->Num(); ++I)
			{
				FString Label = (*Gear)[I].ToString();
				Label.RemoveFromStart(TEXT("it_"));
				Add(Label.Replace(TEXT("_"), TEXT(" ")), TEXT("gear"), I);
			}
		}
		if (!Gear || Gear->IsEmpty()) Out.Last().Note = TEXT("No equipment set for this class.");
		break;
	}
	case 5:
	{
		if (bShowJournal)
		{
			Section(TEXT("Action journal"), TEXT("Last 12 interventions on this server. UTC time, actor, action, target and result. IDs refer to heroes."), 2);
			Add(TEXT("Players"), TEXT("list"));
			Add(TEXT("Refresh journal"), TEXT("journal"));
			auto& History = Section(TEXT("Recent actions"), RealmJournalView.IsEmpty() ? TEXT("No interventions yet.") : TEXT("Newest first"));
			for (const FString& Entry : RealmJournalView) History.Rows.AddDefaulted_GetRef().Label = Entry;
			break;
		}
		const bool bList = ProfileHandle == INDEX_NONE;
		if (bList)
		{
			auto& Controls = Section(TEXT("Online players"), TEXT("Search by character name or #account ID. Press Enter to finish typing."), 3);
			Controls.Facts.Emplace(TEXT("Filter"), PlayerQuery.IsEmpty() && !bEditingPlayerQuery ? TEXT("All players") : PlayerQuery + (bEditingPlayerQuery ? TEXT("|") : TEXT("")));
			Add(TEXT("Search"), TEXT("search"), 0, bEditingPlayerQuery);
			Add(TEXT("Clear filter"), TEXT("resetquery"));
			Add(TEXT("Action journal"), TEXT("journal"));
			auto& Staff = Section(TEXT("Administration"), TEXT(""));
			for (const FString& Line : RealmDetails)
			{
				if (Line.StartsWith(TEXT("ME "))) Staff.Rows.AddDefaulted_GetRef().Label = TEXT("You    /    ") + Line.Mid(3);
				if (Line.StartsWith(TEXT("ADMIN "))) Staff.Rows.AddDefaulted_GetRef().Label = Line.Mid(6);
			}
			Section(TEXT("Players"), TEXT("Character, class, level and location    /    Account and latency"));
		}
		int32 Matches = 0;
		for (const FString& Line : RealmDetails)
		{
			if (!Line.StartsWith(TEXT("P "))) continue;
			FString Handle, Rest, Flags, Label;
			if (!Line.Mid(2).Split(TEXT(" "), &Handle, &Rest) || !Rest.Split(TEXT(" "), &Flags, &Label)) continue;
			const int32 Id = FCString::Atoi(*Handle);
			if (!bList && ProfileHandle != Id) continue;
			TArray<FString> Fields;
			DetailLine(*(TEXT("D ") + Handle + TEXT(" "))).ParseIntoArrayWS(Fields);
			const bool bDetails = Fields.Num() == 9;
			const FString Account = bDetails && Fields[0] != TEXT("0") ? TEXT("#") + Fields[0] : TEXT("Unknown");
			const FString Ping = bDetails && Fields[5] != TEXT("-1") ? Fields[5] + TEXT(" ms") : TEXT("N/A");
			auto Location = [this, &Fields]() -> FString
			{
				if (Fields.Num() != 9) return TEXT("Unknown");
				const FVector Position(FCString::Atod(*Fields[6]), FCString::Atod(*Fields[7]), FCString::Atod(*Fields[8]));
				FString Place, Region;
				if (const auto* UI = UBSUISubsystem::Get(this)) UI->DescribePlaceAt(Position, Place, Region);
				FString Area = Place.IsEmpty() ? Region : Place;
				if (Area.IsEmpty()) Area = GetWorld()->GetName();
				return Area;
			};
			if (bList)
			{
				FString Name, Tail;
				Label.Split(TEXT("    "), &Name, &Tail);
				const FString Query = PlayerQuery.TrimStartAndEnd();
				if (!Query.IsEmpty() && !Name.Contains(Query) && Account != Query && Account != TEXT("#") + Query) continue;
				++Matches;
				auto& Row = Out.Last().Rows.AddDefaulted_GetRef();
				Row.Label = Label + TEXT("     ") + Location();
				Row.Note = Account + TEXT("   ") + Ping;
				auto& Button = Row.Buttons.AddDefaulted_GetRef();
				Button.Label = TEXT("Details");
				Button.Line = TEXT("profile");
				Button.RealmValue = Id;
				continue;
			}
			if (!bDetails) break;
			++Matches;
			const int32 State = FCString::Atoi(*Flags);
			const FString Area = Location();
			auto& Detail = Section(Label, TEXT("Verified realm character"), 2);
			Detail.Facts.Emplace(TEXT("Account"), Account);
			Detail.Facts.Emplace(TEXT("Hero ID"), TEXT("#") + Fields[1]);
			Detail.Facts.Emplace(TEXT("Health"), Fields[2] + TEXT(" / ") + Fields[3]);
			Detail.Facts.Emplace(TEXT("Status"), Fields[4] == TEXT("1") ? TEXT("Dead") : (State & 4) ? TEXT("Jailed") : TEXT("Alive"));
			Detail.Facts.Emplace(TEXT("Location"), Area);
			Detail.Facts.Emplace(TEXT("Ping"), Ping);
			Add(TEXT("Players"), TEXT("list"));
			Add(TEXT("Action journal"), TEXT("journal"));
			Section(TEXT("Interventions"), TEXT("Travel requires clear ground. Heal a living player or revive a fallen one."), 2);
			Add(TEXT("Go To"), TEXT("goto"), Id);
			Add(TEXT("Bring Here"), TEXT("bring"), Id);
			Add(TEXT("Heal"), TEXT("heal"), Id);
			Add(TEXT("Resurrect"), TEXT("resurrect"), Id);
			Add(TEXT("Restore mana"), TEXT("restore"), Id);
			Add(TEXT("Return"), TEXT("returnplayer"), Id);
			Add(TEXT("Jail"), TEXT("jail"), Id).bEnabled = Allowed(Rank, JailPlayer) && !(State & 7);
			Add(TEXT("Release"), TEXT("release"), Id).bEnabled = Allowed(Rank, ReleasePlayer) && (State & 4);
			if (Rank >= 5) Add(TEXT("Kill"), TEXT("slay"), Id).bEnabled = Fields[4] != TEXT("1");
			Section(TEXT("Moderation"), TEXT("Jail holds and silences until release or disconnect."));
			Add((State & 1) ? TEXT("Unfreeze") : TEXT("Freeze"), (State & 1) ? TEXT("unfreeze") : TEXT("freeze"), Id);
			Add((State & 2) ? TEXT("Unmute") : TEXT("Mute"), (State & 2) ? TEXT("unmute") : TEXT("mute"), Id);
			Add(TEXT("Kick"), TEXT("kick"), Id);
			if ((Rank == 2 || Rank >= 5) && bDetails)
				Add(TEXT("Ban options"), TEXT("banoptions"), FCString::Atoi(*Fields[0]));
			break;
		}
		if (!Matches && bList) Out.Last().Note = TEXT("No players match this filter.");
		if (!Matches && !bList)
		{
			Section(TEXT("Player unavailable"), TEXT("Return to the list to select a connected player."));
			Add(TEXT("Players"), TEXT("list"));
		}
		break;
	}
	case 6:
	{
		Section(TEXT("Mounts"), TEXT("Ride or dismount your current realm character."));
		const auto& Choices = UBSGameSettings::Get()->Mounts;
		for (int32 I = 0; I < Choices.Num(); ++I) Add(Choices[I].DisplayName.ToString(), TEXT("mount"), I, RealmStats[Rider] == I);
		Add(TEXT("On foot"), TEXT("mount"), -1, RealmStats[Rider] == -1);
		break;
	}
	case 7:
		Section(TEXT("Story guide"), TEXT("Rehearsals that reset quests and replace a save are available in single player."));
		for (const auto& Scene : Tour)
		{
			auto& Row = Out.Last().Rows.AddDefaulted_GetRef();
			Row.Label = Scene.Title;
			Row.Note = Scene.Look;
			Row.bTall = true;
		}
		break;
	case 8:
	{
		using A = FBSRealmAddons;
		if (Rank < 5 || RealmStats[AddonRevision] == 0)
		{
			Section(TEXT("Server add-ons"), Rank < 5 ? TEXT("Owner or administrator required.") : TEXT("Realm profile unavailable."));
			break;
		}
		Section(FString::Printf(TEXT("Server add-ons  /  revision %d"), RealmStats[AddonRevision]),
			TEXT("Close all trades and invitations before changing trade rules."), 2);
		Add(TEXT("Refresh"), TEXT("refresh"));
		Add(TEXT("Inspect (F10)"), TEXT("inspect"));
		for (int32 I = 0; I < A::Slots; ++I)
		{
			const int32 Code = RealmStats[TrackerSettings + I];
			const bool bTracker = I == A::Tracker;
			const bool bOn = (Code & (1 << 20)) != 0;
			const bool bLocked = (Code & (1 << 21)) != 0;
			const bool bDelegated = (Code & (1 << 23)) != 0;
			const bool bCanEdit = !bLocked && (Rank == 6 || bDelegated);
			const auto Describe = [bTracker](int32 AValue, int32 BValue)
			{
				return bTracker ? FString::Printf(TEXT("%d quests  /  gap %d"), AValue, BValue)
					: FString::Printf(TEXT("%d m  /  %d s"), AValue, BValue);
			};
			const FString Settings = Describe(Code & 1023, (Code >> 10) & 1023);
			const FString Status = bLocked ? TEXT("Host override (F10)") : (bOn ? TEXT("Active  /  ") : TEXT("Off  /  preset  ")) + Settings;
			Section(bTracker ? TEXT("Compact Tracker") : TEXT("P2P Trade"), Status, 2);
			Add(bTracker ? TEXT("Edit tracker") : TEXT("Edit trade"), TEXT("addon.edit"), I).bEnabled = bCanEdit;
			if (Rank == 6)
				Add(bTracker ? (bDelegated ? TEXT("Revoke tracker") : TEXT("Delegate tracker")) :
					(bDelegated ? TEXT("Revoke trade") : TEXT("Delegate trade")), bDelegated ? TEXT("addon.revoke") : TEXT("addon.grant"), I, bDelegated).bEnabled = !bLocked || bDelegated;
			else Add(bDelegated ? TEXT("Delegated") : TEXT("Owner only"), TEXT(""), I).bEnabled = false;
			if (AddonDraft && AddonDraft->Slot == I)
			{
				const auto& Draft = AddonDraft.GetValue();
				const bool bFresh = bCanEdit && Draft.Revision == RealmStats[AddonRevision];
				Section(bFresh ? TEXT("Preview  /  enable on apply") : TEXT("Changed on server. Reopen to edit."),
					Describe(Draft.First, Draft.Second), 2);
				Add(bTracker ? TEXT("Quests -1") : TEXT("Distance -1"), TEXT("addon.minus"), I).bEnabled = bFresh;
				Add(bTracker ? TEXT("Quests +1") : TEXT("Distance +1"), TEXT("addon.plus"), I).bEnabled = bFresh;
				Add(bTracker ? TEXT("Gap -1") : TEXT("Timeout -10"), TEXT("addon.less"), I).bEnabled = bFresh;
				Add(bTracker ? TEXT("Gap +1") : TEXT("Timeout +10"), TEXT("addon.more"), I).bEnabled = bFresh;
				Add(bTracker ? TEXT("Apply tracker") : TEXT("Apply trade"), TEXT("addon.apply"), I).bEnabled = bFresh;
				Add(bTracker ? TEXT("Disable tracker") : TEXT("Disable trade"), TEXT("addon.off"), I).bEnabled = bFresh && bOn;
				Add(TEXT("Restore previous"), TEXT("addon.undo"), I).bEnabled = bFresh && (Code & (1 << 22));
				Add(TEXT("Cancel edit"), TEXT("addon.cancel"), I);
			}
		}
		if (Rank == 6)
		{
			const TCHAR* Names[] = { TEXT("Caldeira Dungeon"), TEXT(""), TEXT("UO Respawn Override"), TEXT("LLM Bots") };
			for (int32 I : {0, 2, 3})
			{
				const bool bOn = (RealmStats[Addons] & (1 << I)) != 0;
				const bool bLocked = (RealmStats[Addons] & (1 << (I + 8))) != 0;
				Section(Names[I], bLocked ? TEXT("Locked by host") : TEXT("Host preset only. Configure the external service separately."), 2);
				Add(TEXT("Enable"), TEXT("enable"), I, bOn).bEnabled = !bLocked;
				Add(TEXT("Disable"), TEXT("disable"), I, !bOn).bEnabled = !bLocked;
			}
		}
		break;
	}
	case 9:
	{
		if (bAccountView)
		{
			TArray<FString> Meta;
			if (AccountRows.Num()) AccountRows[0].ParseIntoArray(Meta, TEXT("|"));
			if (bFirewallView)
			{
				if (!RuleAddress.IsEmpty())
				{
					const bool bRemove = RemoveIpId != 0;
					Section(bRemove ? TEXT("Remove IP restriction") : TEXT("Block IP on this realm"), RuleAddress, 3);
					if (!bRemove)
					{
						Section(TEXT("Duration"), TEXT("All new non-staff visits from this IP will be denied. Shared IPs affect multiple players."), 3);
						for (int32 Minutes : {15,60,1440,10080,43200,0})
						{
							const FString Label = !Minutes ? TEXT("Permanent") : Minutes==15 ? TEXT("15 minutes") :
								Minutes==60 ? TEXT("1 hour") : Minutes==1440 ? TEXT("1 day") : FString::Printf(TEXT("%d days"), Minutes/1440);
							Add(Label, TEXT("duration"), Minutes, Minutes==SanctionMinutes);
						}
						Section(TEXT("Reason"), TEXT("Current sessions stay connected."), 4);
						for (const TCHAR* Why : { TEXT("Spam"), TEXT("Harassment"), TEXT("Cheating"), TEXT("Rules") })
							Add(Why, TEXT("reason"), 0, SanctionReason==Why);
					}
					Section(TEXT("Confirmation"), TEXT("Account bans remain independent."), 2);
					Add(TEXT("Cancel"), AccountRows.IsEmpty() ? TEXT("firewall") : TEXT("ipcancel"));
					Add(bRemove ? TEXT("Confirm removal") : TEXT("Confirm block"), bRemove ? TEXT("ipremove") : TEXT("ipblock"), RemoveIpId);
					break;
				}
				Section(TEXT("Firewall  /  New visits"), TEXT("Exact IPv4 or IPv6 address. Realm staff are exempt."), 4);
				Add(TEXT("Enter IP"), TEXT("search"), 0, bEditingPlayerQuery);
				Add(TEXT("Search IP"), TEXT("iplist"));
				Add(TEXT("Add IP"), TEXT("ipprepare")).bEnabled = !PlayerQuery.TrimStartAndEnd().IsEmpty();
				Add(TEXT("Show all"), TEXT("firewall"));
				Section(TEXT("Address"), PlayerQuery + (bEditingPlayerQuery ? TEXT("|") : TEXT("")), 1);
				if (Meta.Num() == 5 && Meta[0] == TEXT("firewall"))
				{
					const int32 CurrentPage = FCString::Atoi(*Meta[1]);
					Section(FString::Printf(TEXT("Active rules  /  Page %d"), CurrentPage+1),
						AccountRows.Num()==1 ? TEXT("No active rules found.") : TEXT("Reason / issuer / expiration"), 1);
					for (const FString& Line : AccountRows)
					{
						TArray<FString> Fields;
						Line.ParseIntoArray(Fields, TEXT("|"));
						if (Fields.Num()!=4 || Fields[0]!=TEXT("I")) continue;
						Add(TEXT("Remove ") + Fields[2], TEXT("iplift"), FCString::Atoi(*Fields[1]));
						auto& Detail = Out.Last().Rows.AddDefaulted_GetRef();
						Detail.Label = Fields[3];
					}
					Section(TEXT("Navigation"), TEXT(""), 3);
					Add(TEXT("Previous"), TEXT("iplist"), CurrentPage-1).bEnabled = CurrentPage>0;
					Add(TEXT("Dashboard"), TEXT("page"), 9);
					Add(TEXT("Next"), TEXT("iplist"), CurrentPage+1).bEnabled = Meta[2]==TEXT("1");
				}
				else Add(TEXT("Dashboard"), TEXT("page"), 9);
				break;
			}
			if (Meta.Num() < 5)
			{
				Section(TEXT("Accounts"), TEXT("Waiting for the account service."));
				Add(TEXT("Retry"), TEXT("accounts"));
				Add(TEXT("Dashboard"), TEXT("page"), 9);
				break;
			}
			if (Meta[0] == TEXT("list"))
			{
				Section(TEXT("Accounts"), FString::Printf(TEXT("Staff accounts: %s    /    Page %d    /    Filter: %s"), *Meta[4], AccountPage+1, *Meta[1]), 5);
				Add(TEXT("All"), TEXT("filteraccounts"), 0);
				Add(TEXT("Online"), TEXT("filteraccounts"), 1);
				Add(TEXT("Offline"), TEXT("filteraccounts"), 2);
				Add(TEXT("Banned"), TEXT("filteraccounts"), 3);
				Add(TEXT("Staff"), TEXT("filteraccounts"), 4);
				Section(TEXT("Hero name or account number"), PlayerQuery + (bEditingPlayerQuery ? TEXT("|") : TEXT("")), 3);
				Add(TEXT("Type search"), TEXT("search"), 0, bEditingPlayerQuery);
				Add(TEXT("Clear"), TEXT("resetquery"));
				Add(TEXT("Find"), TEXT("directory"));
				Section(TEXT("Account    /    Hero    /    Characters    /    Status"), AccountRows.Num()==1 ? TEXT("No accounts found.") : TEXT(""), 1);
				for (int32 I=1; I<AccountRows.Num(); ++I)
				{
					TArray<FString> Col;
					AccountRows[I].ParseIntoArray(Col, TEXT("|"));
					if (Col.Num()!=4) continue;
					Add(FString::Printf(TEXT("#%s    %s    /    %s    /    %s"), *Col[0], *Col[1], *Col[2], *Col[3]), TEXT("accountinfo"), FCString::Atoi(*Col[0]));
				}
				Section(TEXT("Navigation"), TEXT(""), 3);
				Add(TEXT("Previous"), TEXT("directory"), AccountPage-1).bEnabled = AccountPage>0;
				Add(TEXT("Dashboard"), TEXT("page"), 9);
				Add(TEXT("Next"), TEXT("directory"), AccountPage+1).bEnabled = Meta[3]==TEXT("1");
				break;
			}
			if (Meta.Num()!=6) break;
			const bool bRead = Meta[5] == TEXT("read");
			const bool bFull = Meta[5] == TEXT("admin");
			const FString Title = FString::Printf(TEXT("Account #%d    /    %s"), SelectedAccount, *Meta[2]);
			if (!PendingSanction.IsEmpty())
			{
				const bool bLift = PendingSanction.StartsWith(TEXT("lift"));
				const bool bDrop = PendingSanction == TEXT("drop");
				const bool bHero = PendingSanction != TEXT("0");
				Section(Title, bLift ? TEXT("Lift this sanction and restore access?") : bDrop ? TEXT("Disconnect this account now?") :
					bHero ? TEXT("Ban hero #") + PendingSanction : FString(TEXT("Block all characters of this account on this realm and disconnect them.")), 3);
				if (!bLift && !bDrop)
				{
					Section(TEXT("Duration"), TEXT("Temporary bans expire automatically."), 3);
					for (int32 Minutes : {15,60,1440,10080,43200,0})
					{
						if (!bFull && (!Minutes || Minutes>1440)) continue;
						const FString Label = !Minutes ? TEXT("Permanent") : Minutes==15 ? TEXT("15 minutes") : Minutes==60 ? TEXT("1 hour") : Minutes==1440 ? TEXT("1 day") : FString::Printf(TEXT("%d days"), Minutes/1440);
						Add(Label, TEXT("duration"), Minutes, Minutes==SanctionMinutes);
					}
					Section(TEXT("Reason"), TEXT(""), 4);
					for (const TCHAR* Why : { TEXT("Spam"), TEXT("Harassment"), TEXT("Cheating"), TEXT("Rules") })
						Add(Why, TEXT("reason"), 0, SanctionReason==Why);
				}
				Section(TEXT("Confirmation"), TEXT("Recorded in the account history."), 2);
				Add(TEXT("Cancel"), TEXT("abortban"));
				Add(bLift ? TEXT("Confirm unban") : bDrop ? TEXT("Confirm kick") : TEXT("Confirm ban"),
					bLift ? TEXT("unban") : bDrop ? TEXT("disconnect") : bHero ? TEXT("banhero") : TEXT("banaccount"), SelectedAccount);
				break;
			}
			FString CurrentGrade;
			bool bCanGrade = false;
			for (const FString& Line : AccountRows)
			{
				TArray<FString> Parts;
				Line.ParseIntoArray(Parts, TEXT("|"));
				if (Parts.Num() == 3 && Parts[0] == TEXT("G"))
				{
					CurrentGrade = Parts[1];
					bCanGrade = Parts[2] == TEXT("1");
				}
			}
			if (bGradeEditor && bCanGrade)
			{
				Section(Title, TEXT("Current access: ") + CurrentGrade, 2);
				for (const TCHAR* Name : Grades)
					Add(Name, TEXT("pickgrade"), 0, GradeDraft == Name).bEnabled = CurrentGrade != Name;
				Section(TEXT("Realm access"), TEXT("All characters on this account. Changes apply immediately."), 2);
				Add(TEXT("Cancel"), TEXT("grades"));
				Add(TEXT("Confirm grade"), TEXT("setgrade"), SelectedAccount).bEnabled = !GradeDraft.IsEmpty();
				Section(TEXT("Recent grade changes"), TEXT(""), 1);
				for (const FString& Line : AccountRows)
					if (Line.StartsWith(TEXT("R|"))) Out.Last().Rows.AddDefaulted_GetRef().Label = Line.Mid(2).Replace(TEXT("|"), TEXT("   "));
				break;
			}
			Section(Title + TEXT(" / ") + CurrentGrade, FString::Printf(TEXT("Created %s    /    Last visit %s UTC"), *Meta[3], *Meta[4]), 3);
			Add(TEXT("Accounts"), TEXT("directory"), AccountPage);
			Add(TEXT("Refresh profile"), TEXT("accountinfo"), SelectedAccount);
			if (bCanGrade) Add(TEXT("Staff & Access"), TEXT("grades"));
			Add(TEXT("Disconnect"), TEXT("preparedrop")).bEnabled = !bRead && Meta[2]==TEXT("Online");
			Section(TEXT("Characters"), bRead ? TEXT("Protected or read-only account.") : TEXT(""), 1);
			for (const FString& Line : AccountRows)
			{
				TArray<FString> Col;
				Line.ParseIntoArray(Col, TEXT("|"));
				if (Col.Num()!=6 || Col[0]!=TEXT("H")) continue;
				Add(FString::Printf(TEXT("%s / Lv %s / %s / %s%s"), *Col[2], *Col[3], *Col[4], *Col[5], bRead ? TEXT("") : TEXT(" / Ban hero")), TEXT("prepareban"), FCString::Atoi(*Col[1])).bEnabled = !bRead;
			}
			if (!bRead)
			{
				Section(TEXT("Moderation"), PlayerQuery + (bEditingPlayerQuery ? TEXT("|") : TEXT("")), 4);
				Add(TEXT("Write text"), TEXT("search"), 0, bEditingPlayerQuery);
				Add(TEXT("Note"), TEXT("note"), SelectedAccount).bEnabled = !PlayerQuery.IsEmpty();
				Add(TEXT("Warn"), TEXT("warn"), SelectedAccount).bEnabled = !PlayerQuery.IsEmpty() && Meta[2]==TEXT("Online");
				Add(TEXT("Ban account"), TEXT("prepareban"));
				if (bFull && Meta[2] == TEXT("Online")) Add(TEXT("Block IP"), TEXT("ippreview"), SelectedAccount);
			}
			Section(TEXT("Sanctions and notes"), TEXT("Active bans first. Up to eight recent entries. Times in UTC."), 1);
			for (const FString& Line : AccountRows)
			{
				TArray<FString> Col;
				Line.ParseIntoArray(Col, TEXT("|"));
				if (Col.Num()!=4) continue;
				if (Col[0]==TEXT("B") && bFull) Add(TEXT("Lift ban #")+Col[1], TEXT("preparelift"), FCString::Atoi(*Col[1]));
				auto& Row = Out.Last().Rows.AddDefaulted_GetRef();
				Row.bTall = true;
				Row.Label = Col[2];
				Row.Note = Col[3];
			}
			break;
		}
		if (bServerTools)
		{
			TArray<FString> Status;
			DetailLine(TEXT("OPS ")).ParseIntoArray(Status, TEXT("|"));
			if (Status.Num() != 3) { Section(TEXT("Server controls"), TEXT("Waiting for the server.")); break; }
			const bool bClosed = Status[0] == TEXT("Maintenance");
			auto& Host = Section(TEXT("Server controls"), TEXT("Maintenance blocks new player entries. Connected heroes and authorized staff keep access."), 3);
			Host.Facts.Emplace(TEXT("Access"), Status[0]);
			Host.Facts.Emplace(TEXT("Restart"), Status[1]);
			Host.Facts.Emplace(TEXT("Heroes saved"), Status[2]);
			Add(TEXT("Save players"), TEXT("saveall")).bEnabled = !Status[2].Contains(TEXT("pending"));
			Add(bClosed ? TEXT("Reopen realm") : TEXT("Maintenance"), TEXT("maintenance"), bClosed ? 0 : 1, bClosed);
			Add(TEXT("Dashboard"), TEXT("page"), 9);
			Section(TEXT("Global announcement"), TEXT("Write a message for every connected player. Press Enter to finish typing."), 3);
			Add(TEXT("Write"), TEXT("compose"), 0, bEditingPlayerQuery);
			Add(TEXT("Clear text"), TEXT("cleartext"));
			Add(TEXT("Send to all"), TEXT("announce")).bEnabled = FBSNetChat::HasSeenCharacter(NoticeDraft);
			auto& Draft = Out.Last().Rows.AddDefaulted_GetRef();
			Draft.bTall = true;
			Draft.Label = FString::Printf(TEXT("Message   %d / 120"), NoticeDraft.Len());
			Draft.Note = NoticeDraft + (bEditingPlayerQuery ? TEXT("|") : TEXT(""));
			if (Status[1] == TEXT("Unavailable"))
				Section(TEXT("Scheduled restart"), TEXT("Requires the supervised realm launcher."));
			else if (Status[1] != TEXT("Idle"))
			{
				Section(TEXT("Scheduled restart"), TEXT("Players have been notified. The realm saves everyone before restarting."), 2);
				Add(TEXT("Cancel restart"), TEXT("cancelrestart"));
			}
			else if (PendingRestartSeconds && FPlatformTime::Seconds() <= ConfirmRestartUntil)
			{
				Section(TEXT("Confirm restart"), FString::Printf(TEXT("Disconnect all players in %d seconds, save and restart? Maintenance ends on restart."), PendingRestartSeconds), 2);
				Add(TEXT("Confirm restart"), TEXT("restart"), PendingRestartSeconds);
				Add(TEXT("Back"), TEXT("prepare"));
			}
			else
			{
				Section(TEXT("Scheduled restart"), TEXT("Choose a delay, then confirm. All players receive a countdown."));
				Add(TEXT("30 seconds"), TEXT("prepare"), 30);
				Add(TEXT("5 minutes"), TEXT("prepare"), 300);
				Add(TEXT("15 minutes"), TEXT("prepare"), 900);
			}
			break;
		}
		if (Rank < 5)
		{
			StaffTools();
			if (Rank == 2) Add(TEXT("Accounts"), TEXT("accounts"));
			Add(TEXT("Action journal"), TEXT("journal"));
			RosterList();
			break;
		}
		auto& Info = Section(TEXT("Dedicated server"), TEXT("Verified realm session. The host refreshes these values every four seconds."));
		Info.Facts.Emplace(TEXT("Players"), FString::FromInt(RealmStats[Players]));
		Info.Facts.Emplace(TEXT("Creatures"), FString::FromInt(RealmStats[Creatures]));
		Info.Facts.Emplace(TEXT("Server FPS"), FString::FromInt(RealmStats[FPS]));
		Info.Facts.Emplace(TEXT("Uptime"), FString::Printf(TEXT("%02d:%02d:%02d"), RealmStats[Uptime]/3600, RealmStats[Uptime]/60%60, RealmStats[Uptime]%60));
		Info.Facts.Emplace(TEXT("RAM"), FString::Printf(TEXT("%d MB"), RealmStats[MemoryMb]));
		Info.Facts.Emplace(TEXT("Engine"), DetailLine(TEXT("ENG ")));
		Info.Facts.Emplace(TEXT("OS"), DetailLine(TEXT("OS ")));
		Info.Facts.Emplace(TEXT("OS build"), DetailLine(TEXT("BUILD ")));
		Add(TEXT("Accounts"), TEXT("accounts"));
		Add(TEXT("Bans"), TEXT("bans"));
		Add(TEXT("Firewall"), TEXT("firewall"));
		Add(TEXT("Action journal"), TEXT("journal"));
		Add(TEXT("Server controls"), TEXT("servertools"));
		Add(TEXT("Refresh dashboard"), TEXT("refresh"));
		Add(TEXT("Plugin inspection"), TEXT("inspect"));
		Add(TEXT("Server add-ons"), TEXT("page"), 8);
		StaffTools();
		RosterList();
		break;
	}
	case 10:
	{
		auto& Data = Section(TEXT("Game definitions"), TEXT("Server item count and local panel catalogue."));
		Data.Facts.Emplace(TEXT("Server items"), FString::FromInt(RealmStats[Items]));
		Data.Facts.Emplace(TEXT("Panel quests"), FString::FromInt(Quests.Num()));
		Data.Facts.Emplace(TEXT("Places"), FString::FromInt(Places.Num()));
		Data.Facts.Emplace(TEXT("Creature types"), FString::FromInt(CreatureNames.Num()));
		Add(TEXT("Browse gear"), TEXT("page"), 4);
		Add(TEXT("Visit a place"), TEXT("page"), 1);
		Add(TEXT("Story scenes"), TEXT("page"), 7);
		break;
	}
	case 11:
	{
		Section(TEXT("Server support"), TEXT("These notes are stored on the realm host."), 2);
		Add(TEXT("List tickets"), TEXT("refresh"));
		Add(TEXT("New test ticket"), TEXT("ticket"), 0);
		Add(TEXT("Survey note"), TEXT("ticket"), 1);
		Add(TEXT("Bug note"), TEXT("ticket"), 2);
		auto& Tickets = Section(RealmDetails.IsEmpty() ? TEXT("Tickets") : RealmDetails[0], TEXT(""));
		for (const FString& Line : RealmDetails)
		{
			if (Line.StartsWith(TEXT("T "))) Tickets.Rows.AddDefaulted_GetRef().Label = Line.Mid(2);
		}
		break;
	}
	}
}
