// Server-authoritative multiplayer player guilds (Mission M7).
// Mirrors BSNetP2PTrade.cpp's request/notice architecture over FBSNetRequests.

#include "BSNetGuild.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSGameState.h"
#include "BSCombatComponent.h"
#include "BSHeroPawn.h"
#include "BSNet.h"
#include "BSNetRealm.h"
#include "BSNetCall.h"
#include "BSNetRequests.h"
#include "BSOdycerIsolation.h"
#include "BSPlayerState.h"
#include "BrokenSky.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"

namespace BSNetGuildInternal
{
	const FName KindGuildFound(TEXT("guild.found"));
	const FName KindGuildInvite(TEXT("guild.invite"));
	const FName KindGuildAccept(TEXT("guild.accept"));
	const FName KindGuildDecline(TEXT("guild.decline"));
	const FName KindGuildLeave(TEXT("guild.leave"));
	const FName KindGuildKick(TEXT("guild.kick"));
	const FName KindGuildRank(TEXT("guild.rank"));

	const FName NoticeGuildInvited(TEXT("guild.invited"));
	const FName NoticeGuildRoster(TEXT("guild.roster"));
	const FName NoticeGuildLeft(TEXT("guild.left"));
	const FName NoticeGuildRefused(TEXT("guild.refused"));

	const FName RankLeader(TEXT("leader"));
	const FName RankOfficer(TEXT("officer"));
	const FName RankMember(TEXT("member"));

	int32 RankOrder(const FString& Rank)
	{
		if (Rank == TEXT("leader")) { return 0; }
		if (Rank == TEXT("officer")) { return 1; }
		return 2;
	}

#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
	void HandleGuildCommand(const TArray<FString>& Args, UWorld* World)
	{
		UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(World);
		if (!Guilds || Args.IsEmpty())
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("BSGuild: usage: BSGuild <found|invite|accept|decline|leave|kick|promote|demote|state> [args]"));
			return;
		}
		const FString Verb = Args[0].ToLower();
		auto JoinTail = [&Args]()
		{
			FString Out;
			for (int32 I = 1; I < Args.Num(); ++I)
			{
				if (I > 1) { Out += TEXT(" "); }
				Out += Args[I];
			}
			return Out;
		};
		if (Verb == TEXT("found") && Args.Num() >= 2)
		{
			Guilds->SendFound(JoinTail());
		}
		else if (Verb == TEXT("invite") && Args.Num() >= 2)
		{
			Guilds->SendInvite(JoinTail());
		}
		else if (Verb == TEXT("accept"))
		{
			Guilds->SendAccept();
		}
		else if (Verb == TEXT("decline"))
		{
			Guilds->SendDecline();
		}
		else if (Verb == TEXT("leave"))
		{
			Guilds->SendLeave();
		}
		else if (Verb == TEXT("kick") && Args.Num() >= 2)
		{
			Guilds->SendKick(JoinTail());
		}
		else if (Verb == TEXT("promote") && Args.Num() >= 2)
		{
			Guilds->SendRank(JoinTail(), RankOfficer);
		}
		else if (Verb == TEXT("demote") && Args.Num() >= 2)
		{
			Guilds->SendRank(JoinTail(), RankMember);
		}
		else if (Verb == TEXT("leader") && Args.Num() >= 2)
		{
			Guilds->SendRank(JoinTail(), RankLeader);
		}
		else if (Verb == TEXT("state"))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSGuild: %s"), *Guilds->DescribeState());
		}
		else
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("BSGuild: unknown or incomplete command '%s'"), *Verb);
		}
	}

	void HandleGuildExpectCommand(const TArray<FString>& Args, UWorld* World)
	{
		UBSGuildSubsystem* Guilds = UBSGuildSubsystem::Get(World);
		if (!Guilds || Args.Num() < 2)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSGuildExpect: usage: BSGuildExpect <in_guild|invite|members|rank|name> <value>"));
			return;
		}
		const FBSGuildClientView& View = Guilds->GetClientView();
		const FString Key = Args[0].ToLower();
		FString Expected;
		for (int32 I = 1; I < Args.Num(); ++I)
		{
			if (I > 1) { Expected += TEXT(" "); }
			Expected += Args[I];
		}
		bool bMatch = false;
		FString Got;
		if (Key == TEXT("in_guild"))
		{
			const int32 V = View.bInGuild ? 1 : 0;
			Got = FString::FromInt(V);
			bMatch = (V == FCString::Atoi(*Expected));
		}
		else if (Key == TEXT("invite"))
		{
			const int32 V = View.bHasInvite ? 1 : 0;
			Got = FString::FromInt(V);
			bMatch = (V == FCString::Atoi(*Expected));
		}
		else if (Key == TEXT("members"))
		{
			Got = FString::FromInt(View.Members.Num());
			bMatch = (View.Members.Num() == FCString::Atoi(*Expected));
		}
		else if (Key == TEXT("rank"))
		{
			Got = View.OwnRank;
			bMatch = View.OwnRank.Equals(Expected, ESearchCase::IgnoreCase);
		}
		else if (Key == TEXT("name"))
		{
			Got = View.GuildName;
			bMatch = View.GuildName.Equals(Expected, ESearchCase::IgnoreCase);
		}
		if (bMatch)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSGuildExpect %s=%s: YES (%s)"), *Key, *Expected, *Guilds->DescribeState());
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSGuildExpect %s=%s: NO, got %s (%s)"), *Key, *Expected, *Got, *Guilds->DescribeState());
		}
	}

	FAutoConsoleCommandWithWorldAndArgs GCmdBSGuild(
		TEXT("BSGuild"),
		TEXT("Player guild commands (Mission M7): found/invite/accept/decline/leave/kick/promote/demote/state"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&HandleGuildCommand));

	FAutoConsoleCommandWithWorldAndArgs GCmdBSGuildExpect(
		TEXT("BSGuildExpect"),
		TEXT("Assert local guild client state in automated online tests (Mission M7)"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&HandleGuildExpectCommand));
#endif
}

// ------------------------------------------------------------------ subsystem lifecycle

UBSGuildSubsystem* UBSGuildSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSGuildSubsystem>() : nullptr;
}

bool UBSGuildSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient())
	{
		return false;
	}
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UBSGuildSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	RegisterOnce();
}

void UBSGuildSubsystem::Deinitialize()
{
	Guilds.Reset();
	Invites.Reset();
	ClientView = FBSGuildClientView();
	Super::Deinitialize();
}

TStatId UBSGuildSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSGuildSubsystem, STATGROUP_Tickables);
}

void UBSGuildSubsystem::RegisterOnce()
{
	static bool bRegistered = false;
	if (bRegistered)
	{
		return;
	}
	bRegistered = true;

	FBSNetRequests::Handle(BSNetGuildInternal::KindGuildFound, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(From)) { Sub->HandleFound(From, Hero, Args); }
	});
	FBSNetRequests::Handle(BSNetGuildInternal::KindGuildInvite, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(From)) { Sub->HandleInvite(From, Hero, Args); }
	});
	FBSNetRequests::Handle(BSNetGuildInternal::KindGuildAccept, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(From)) { Sub->HandleAccept(From, Hero, Args.Int(0)); }
	});
	FBSNetRequests::Handle(BSNetGuildInternal::KindGuildDecline, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(From)) { Sub->HandleDecline(From, Hero, Args.Int(0)); }
	});
	FBSNetRequests::Handle(BSNetGuildInternal::KindGuildLeave, [](APlayerController* From, APawn* Hero, const FBSNetArgs&)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(From)) { Sub->HandleLeave(From, Hero); }
	});
	FBSNetRequests::Handle(BSNetGuildInternal::KindGuildKick, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(From)) { Sub->HandleKick(From, Hero, Args); }
	});
	FBSNetRequests::Handle(BSNetGuildInternal::KindGuildRank, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(From)) { Sub->HandleRank(From, Hero, Args); }
	});

	FBSNetRequests::HandleNotice(BSNetGuildInternal::NoticeGuildInvited, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(World)) { Sub->OnClientInvited(Args); }
	});
	FBSNetRequests::HandleNotice(BSNetGuildInternal::NoticeGuildRoster, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(World)) { Sub->OnClientRoster(Args); }
	});
	FBSNetRequests::HandleNotice(BSNetGuildInternal::NoticeGuildLeft, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(World)) { Sub->OnClientLeft(Args); }
	});
	FBSNetRequests::HandleNotice(BSNetGuildInternal::NoticeGuildRefused, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSGuildSubsystem* Sub = UBSGuildSubsystem::Get(World)) { Sub->OnClientRefused(Args); }
	});
}

void UBSGuildSubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || !FBSNet::IsDedicatedServer(World))
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	for (int32 Index = Invites.Num() - 1; Index >= 0; --Index)
	{
		const FInviteRecord& Inv = Invites[Index];
		if (!Inv.To.IsValid() || Now >= Inv.ExpiresAt)
		{
			if (Inv.From.IsValid())
			{
				NotifyRefused(Inv.From.Get(), TEXT("invite_expired"));
			}
			if (Inv.To.IsValid())
			{
				FBSNetRequests::Notify(Inv.To.Get(), BSNetGuildInternal::NoticeGuildLeft,
					FBSNetArgs().AddInt(Inv.InviteId).SetText(TEXT("invite_expired")));
			}
			Invites.RemoveAtSwap(Index);
		}
	}
}

// ------------------------------------------------------------------ helpers

UBSGuildSubsystem::FMemberRecord* UBSGuildSubsystem::FGuildRecord::FindMember(const FString& HeroName)
{
	return Members.FindByPredicate([&HeroName](const FMemberRecord& M)
	{
		return M.Name.Equals(HeroName, ESearchCase::IgnoreCase);
	});
}

const UBSGuildSubsystem::FMemberRecord* UBSGuildSubsystem::FGuildRecord::FindMember(const FString& HeroName) const
{
	return Members.FindByPredicate([&HeroName](const FMemberRecord& M)
	{
		return M.Name.Equals(HeroName, ESearchCase::IgnoreCase);
	});
}

bool UBSGuildSubsystem::IsValidGuildName(const FString& Raw, FString& OutClean)
{
	OutClean = Raw.TrimStartAndEnd();
	while (OutClean.Contains(TEXT("  ")))
	{
		OutClean.ReplaceInline(TEXT("  "), TEXT(" "));
	}
	if (OutClean.Len() < 3 || OutClean.Len() > 32)
	{
		return false;
	}
	for (const TCHAR Ch : OutClean)
	{
		if (Ch < 32 || Ch == TEXT('\t') || Ch == TEXT('|'))
		{
			return false;
		}
	}
	return true;
}

FString UBSGuildSubsystem::HeroNameOf(const APlayerController* PC)
{
	if (!PC)
	{
		return FString();
	}
	if (const ABSPlayerState* PS = PC->GetPlayerState<ABSPlayerState>(); PS && PS->HasHero())
	{
		return PS->GetHero().Name;
	}
	if (const IBSHeroPawn* Body = Cast<IBSHeroPawn>(PC->GetPawn()))
	{
		return Body->GetIdentity().Name;
	}
	return FString();
}

int32 UBSGuildSubsystem::HeroLevelOf(const APlayerController* PC)
{
	if (const APawn* Pawn = PC ? PC->GetPawn() : nullptr)
	{
		if (const UBSCombatComponent* Combat = Pawn->FindComponentByClass<UBSCombatComponent>())
		{
			return FMath::Max(Combat->GetLevel(), 1);
		}
	}
	return 1;
}

APlayerController* UBSGuildSubsystem::FindHeroByName(const FString& Name) const
{
	UWorld* World = GetWorld();
	if (!World || Name.IsEmpty())
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC && HeroNameOf(PC).Equals(Name, ESearchCase::IgnoreCase))
		{
			return PC;
		}
	}
	return nullptr;
}

UBSGuildSubsystem::FGuildRecord* UBSGuildSubsystem::FindGuildById(int32 GuildId)
{
	return Guilds.FindByPredicate([GuildId](const FGuildRecord& G) { return G.Id == GuildId; });
}

UBSGuildSubsystem::FGuildRecord* UBSGuildSubsystem::FindGuildOfHero(const FString& HeroName)
{
	if (HeroName.IsEmpty())
	{
		return nullptr;
	}
	return Guilds.FindByPredicate([&HeroName](const FGuildRecord& G) { return G.FindMember(HeroName) != nullptr; });
}

void UBSGuildSubsystem::ApplyGuildToHero(APlayerController* PC, const FString& GuildName, const TCHAR* SaveReason) const
{
	if (!PC)
	{
		return;
	}
	if (APawn* Pawn = PC->GetPawn())
	{
		if (IBSHeroPawn* Body = Cast<IBSHeroPawn>(Pawn))
		{
			Body->EditIdentity().Guild = GuildName;
			FBSNet::ShareIdentity(Pawn);
		}
	}
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		Realm->RequestSave(PC, SaveReason);
	}
}

void UBSGuildSubsystem::NotifyRefused(APlayerController* PC, const TCHAR* Code) const
{
	if (PC)
	{
		FBSNetRequests::Notify(PC, BSNetGuildInternal::NoticeGuildRefused, FBSNetArgs().SetText(Code));
	}
}

void UBSGuildSubsystem::BroadcastRoster(const FGuildRecord& Guild) const
{
	FString Rows;
	for (int32 I = 0; I < Guild.Members.Num(); ++I)
	{
		const FMemberRecord& M = Guild.Members[I];
		const bool bOnline = M.Controller.IsValid();
		const int32 Level = bOnline ? HeroLevelOf(M.Controller.Get()) : M.Level;
		if (I > 0)
		{
			Rows += TEXT("\n");
		}
		Rows += FString::Printf(TEXT("%s|%s|%d|%d"), *M.Name, *M.Rank, Level, bOnline ? 1 : 0);
	}
	for (const FMemberRecord& M : Guild.Members)
	{
		if (APlayerController* PC = M.Controller.Get())
		{
			FBSNetArgs Args;
			Args.AddInt(Guild.Id)
				.AddInt(Guild.Members.Num())
				.SetText(FString::Printf(TEXT("%s\t%s\t%s"), *Guild.Name, *M.Rank, *Rows));
			FBSNetRequests::Notify(PC, BSNetGuildInternal::NoticeGuildRoster, Args);
		}
	}
}

void UBSGuildSubsystem::Restore(APlayerController* Player)
{
	Persist(Player, TEXT("info"));
}

void UBSGuildSubsystem::Persist(APlayerController* From, const TCHAR* Action, int32 GuildId, const FString& Value, int64 Target)
{
	auto* Realm = UBSNetRealm::Get(this);
	const int64 Actor = Realm ? Realm->LoadedHeroId(From) : 0;
	if (!Actor) return NotifyRefused(From, TEXT("no_hero"));
	const FString Intent(Action);
	if (Intent != TEXT("info") && PendingHeroes.Contains(Actor)) return NotifyRefused(From, TEXT("guild_busy"));
	const int32 Fee = Intent == TEXT("create") ? ABSGameState::Rule(this, TEXT("guild_cost"), 0) : 0;
	if (Fee)
	{
		auto* Bag = UBSItemSubsystem::GetInventoryOf(From->GetPawn());
		if (!Bag || !Bag->AddMoney(-Fee)) return NotifyRefused(From, TEXT("no_silver"));
	}
	PendingHeroes.Add(Actor);
	auto Fields = MakeShared<FJsonObject>();
	if (Target)
	{
		Fields->SetNumberField(TEXT("actor"), Actor);
		Fields->SetNumberField(TEXT("target"), Target);
	}
	else Fields->SetNumberField(TEXT("hero"), Actor);
	if (Intent == TEXT("create")) Fields->SetStringField(TEXT("name"), Value);
	if (Intent == TEXT("join"))
	{
		Fields->SetNumberField(TEXT("guild"), GuildId);
		Fields->SetNumberField(TEXT("member_limit"), ABSGameState::Rule(this, TEXT("guild_size"), MaxGuildMembers));
	}
	if (Intent == TEXT("rank")) Fields->SetStringField(TEXT("rank"), Value);

	Realm->GuildRequest(Action, Fields, [Weak = TWeakObjectPtr<UBSGuildSubsystem>(this),
		Player = TWeakObjectPtr<APlayerController>(From), Actor, GuildId, Intent, Target, Fee](const FBSNetAnswer& Answer)
	{
		auto* Self = Weak.Get();
		if (!Self) return;
		Self->PendingHeroes.Remove(Actor);
		auto* ActiveRealm = UBSNetRealm::Get(Self);
		if (!ActiveRealm) return;
		APlayerController* PC = Player.Get();
		if (PC && ActiveRealm->LoadedHeroId(PC) != Actor) PC = nullptr;
		if (!Answer.bOk || !Answer.Body)
		{
			if (PC && Fee)
				if (auto* Bag = UBSItemSubsystem::GetInventoryOf(PC->GetPawn())) Bag->AddMoney(Fee);
			return Self->NotifyRefused(PC, *Answer.Why);
		}

		if (Intent == TEXT("kick"))
		{
			PC = nullptr;
			if (auto* Old = Self->FindGuildById(GuildId))
			{
				for (const auto& Member : Old->Members)
				{
					if (Member.HeroId == Target && Member.Controller.IsValid() &&
						ActiveRealm->LoadedHeroId(Member.Controller.Get()) == Target) PC = Member.Controller.Get();
				}
			}
		}
		bool bFormerMember = false;
		Answer.Body->TryGetBoolField(TEXT("former_member"), bFormerMember);
		if (PC && (Intent == TEXT("leave") || Intent == TEXT("kick") || bFormerMember))
		{
			Self->ApplyGuildToHero(PC, FString(), TEXT("guild left"));
			FBSNetRequests::Notify(PC, BSNetGuildInternal::NoticeGuildLeft,
				FBSNetArgs().SetText(Intent == TEXT("kick") ? TEXT("kicked") : TEXT("left")));
		}
		const TSharedPtr<FJsonObject>* Data = nullptr;
		if (Answer.Body->TryGetObjectField(TEXT("guild"), Data)) Self->SyncRoster(*Data);
		else if (Intent == TEXT("leave")) Self->Guilds.RemoveAll([GuildId](const FGuildRecord& G) { return G.Id == GuildId; });
	});
}

void UBSGuildSubsystem::SyncRoster(const TSharedPtr<FJsonObject>& Data)
{
	auto* Realm = UBSNetRealm::Get(this);
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	FGuildRecord Updated;
	if (!Realm || !Data || !Data->TryGetNumberField(TEXT("id"), Updated.Id) ||
		!Data->TryGetStringField(TEXT("name"), Updated.Name) || !Data->TryGetArrayField(TEXT("members"), Rows)) return;
	for (const auto& Row : *Rows)
	{
		const TSharedPtr<FJsonObject>* Item = nullptr;
		FMemberRecord& Member = Updated.Members.AddDefaulted_GetRef();
		if (!Row->TryGetObject(Item) || !(*Item)->TryGetNumberField(TEXT("hero"), Member.HeroId) ||
			!(*Item)->TryGetStringField(TEXT("name"), Member.Name) || !(*Item)->TryGetStringField(TEXT("rank"), Member.Rank) ||
			!(*Item)->TryGetNumberField(TEXT("level"), Member.Level)) return;
		APlayerController* Online = FindHeroByName(Member.Name);
		if (Online && Realm->LoadedHeroId(Online) == Member.HeroId) Member.Controller = Online;
	}
	FGuildRecord* Guild = FindGuildById(Updated.Id);
	if (!Guild) Guild = &Guilds.AddDefaulted_GetRef();
	*Guild = MoveTemp(Updated);
	for (const auto& Member : Guild->Members)
	{
		if (Member.Controller.IsValid()) ApplyGuildToHero(Member.Controller.Get(), Guild->Name, TEXT("guild roster"));
	}
	BroadcastRoster(*Guild);
}

// ------------------------------------------------------------------ server handlers

void UBSGuildSubsystem::HandleFound(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const FString Founder = HeroNameOf(From);
	if (Founder.IsEmpty())
	{
		NotifyRefused(From, TEXT("no_hero"));
		return;
	}
	if (FindGuildOfHero(Founder))
	{
		NotifyRefused(From, TEXT("already_in_guild"));
		return;
	}
	FString CleanName;
	if (!IsValidGuildName(Args.Text, CleanName))
	{
		NotifyRefused(From, TEXT("guild_name_invalid"));
		return;
	}
	const bool bTaken = Guilds.ContainsByPredicate([&CleanName](const FGuildRecord& G)
	{
		return G.Name.Equals(CleanName, ESearchCase::IgnoreCase);
	});
	if (bTaken)
	{
		NotifyRefused(From, TEXT("guild_name_taken"));
		return;
	}

	if (UBSNetRealm::Get(this)) return Persist(From, TEXT("create"), 0, CleanName);
	if (const int32 Fee = ABSGameState::Rule(this, TEXT("guild_cost"), 0))
	{
		auto* Bag = UBSItemSubsystem::GetInventoryOf(From->GetPawn());
		if (!Bag || !Bag->AddMoney(-Fee)) return NotifyRefused(From, TEXT("no_silver"));
	}
	FGuildRecord& Created = Guilds.AddDefaulted_GetRef();
	Created.Id = NextGuildId++;
	Created.Name = CleanName;
	Created.Members.Add({ Founder, TEXT("leader"), HeroLevelOf(From), From });

	ApplyGuildToHero(From, Created.Name, TEXT("guild founded"));
	BroadcastRoster(Created);
	UE_LOG(LogBrokenSky, Display, TEXT("BSGuild: %s founded guild <%s> (id=%d)"), *Founder, *Created.Name, Created.Id);
}

void UBSGuildSubsystem::HandleInvite(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const FString InviterName = HeroNameOf(From);
	FGuildRecord* Guild = FindGuildOfHero(InviterName);
	if (!Guild)
	{
		NotifyRefused(From, TEXT("not_in_guild"));
		return;
	}
	const FMemberRecord* Inviter = Guild->FindMember(InviterName);
	if (!Inviter || (Inviter->Rank != TEXT("leader") && Inviter->Rank != TEXT("officer")))
	{
		NotifyRefused(From, TEXT("no_permission"));
		return;
	}
	if (Guild->Members.Num() >= ABSGameState::Rule(this, TEXT("guild_size"), MaxGuildMembers))
	{
		NotifyRefused(From, TEXT("guild_full"));
		return;
	}
	APlayerController* Target = FindHeroByName(Args.Text.TrimStartAndEnd());
	if (!Target || Target == From)
	{
		NotifyRefused(From, TEXT("not_found"));
		return;
	}
	const FString TargetName = HeroNameOf(Target);
	if (FindGuildOfHero(TargetName))
	{
		NotifyRefused(From, TEXT("already_in_guild"));
		return;
	}
	Invites.RemoveAll([Target](const FInviteRecord& Inv) { return Inv.To.Get() == Target; });
	const int32 InviteId = NextInviteId++;
	Invites.Add({ Guild->Id, Guild->Name, InviterName, From, Target, GetWorld()->GetTimeSeconds() + InviteTimeoutSeconds, InviteId });

	FBSNetArgs Notice;
	Notice.AddInt(Guild->Id).AddInt(InviteId).SetText(FString::Printf(TEXT("%s\t%s"), *InviterName, *Guild->Name));
	FBSNetRequests::Notify(Target, BSNetGuildInternal::NoticeGuildInvited, Notice);
	UE_LOG(LogBrokenSky, Display, TEXT("BSGuild: %s invited %s to <%s>"), *InviterName, *TargetName, *Guild->Name);
}

void UBSGuildSubsystem::HandleAccept(APlayerController* From, APawn* Hero, int32 InviteId)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const int32 Found = Invites.IndexOfByPredicate([From, InviteId](const FInviteRecord& Inv)
	{
		return Inv.To.Get() == From && Inv.InviteId == InviteId;
	});
	if (Found == INDEX_NONE || Invites[Found].ExpiresAt <= GetWorld()->GetTimeSeconds())
	{
		FBSNetRequests::Notify(From, BSNetGuildInternal::NoticeGuildLeft, FBSNetArgs().AddInt(InviteId).SetText(TEXT("no_invite")));
		NotifyRefused(From, TEXT("no_invite"));
		return;
	}
	const FInviteRecord Inv = Invites[Found];
	FBSNetRequests::Notify(From, BSNetGuildInternal::NoticeGuildLeft, FBSNetArgs().AddInt(InviteId).SetText(TEXT("accepted")));
	Invites.RemoveAtSwap(Found);

	FGuildRecord* Guild = FindGuildById(Inv.GuildId);
	if (!Guild)
	{
		NotifyRefused(From, TEXT("guild_unknown"));
		return;
	}
	const FString JoinerName = HeroNameOf(From);
	if (JoinerName.IsEmpty() || FindGuildOfHero(JoinerName))
	{
		NotifyRefused(From, TEXT("already_in_guild"));
		return;
	}
	if (Guild->Members.Num() >= ABSGameState::Rule(this, TEXT("guild_size"), MaxGuildMembers))
	{
		NotifyRefused(From, TEXT("guild_full"));
		return;
	}
	if (UBSNetRealm::Get(this)) return Persist(From, TEXT("join"), Guild->Id);
	Guild->Members.Add({ JoinerName, TEXT("member"), HeroLevelOf(From), From });
	ApplyGuildToHero(From, Guild->Name, TEXT("guild joined"));
	BroadcastRoster(*Guild);
	UE_LOG(LogBrokenSky, Display, TEXT("BSGuild: %s joined <%s>"), *JoinerName, *Guild->Name);
}

void UBSGuildSubsystem::HandleDecline(APlayerController* From, APawn* Hero, int32 InviteId)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const int32 Found = Invites.IndexOfByPredicate([From, InviteId](const FInviteRecord& Inv)
	{
		return Inv.To.Get() == From && Inv.InviteId == InviteId;
	});
	if (Found == INDEX_NONE || Invites[Found].ExpiresAt <= GetWorld()->GetTimeSeconds())
	{
		FBSNetRequests::Notify(From, BSNetGuildInternal::NoticeGuildLeft, FBSNetArgs().AddInt(InviteId).SetText(TEXT("no_invite")));
		NotifyRefused(From, TEXT("no_invite"));
		return;
	}
	APlayerController* Inviter = Invites[Found].From.Get();
	Invites.RemoveAtSwap(Found);
	if (Inviter)
	{
		NotifyRefused(Inviter, TEXT("declined"));
	}
	FBSNetRequests::Notify(From, BSNetGuildInternal::NoticeGuildLeft, FBSNetArgs().AddInt(InviteId).SetText(TEXT("declined")));
}

void UBSGuildSubsystem::HandleLeave(APlayerController* From, APawn* Hero)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const FString Name = HeroNameOf(From);
	FGuildRecord* Guild = FindGuildOfHero(Name);
	if (!Guild)
	{
		NotifyRefused(From, TEXT("not_in_guild"));
		return;
	}
	if (UBSNetRealm::Get(this)) return Persist(From, TEXT("leave"), Guild->Id);
	const int32 MemberIdx = Guild->Members.IndexOfByPredicate([&Name](const FMemberRecord& M)
	{
		return M.Name.Equals(Name, ESearchCase::IgnoreCase);
	});
	const bool bWasLeader = MemberIdx != INDEX_NONE && Guild->Members[MemberIdx].Rank == TEXT("leader");
	if (MemberIdx != INDEX_NONE)
	{
		Guild->Members.RemoveAt(MemberIdx);
	}
	ApplyGuildToHero(From, FString(), TEXT("guild left"));
	FBSNetRequests::Notify(From, BSNetGuildInternal::NoticeGuildLeft, FBSNetArgs().SetText(TEXT("left")));

	if (Guild->Members.IsEmpty())
	{
		const int32 GuildId = Guild->Id;
		Guilds.RemoveAll([GuildId](const FGuildRecord& G) { return G.Id == GuildId; });
		UE_LOG(LogBrokenSky, Display, TEXT("BSGuild: %s left and disbanded guild id=%d"), *Name, GuildId);
		return;
	}
	if (bWasLeader)
	{
		int32 BestIdx = 0;
		for (int32 I = 1; I < Guild->Members.Num(); ++I)
		{
			if (BSNetGuildInternal::RankOrder(Guild->Members[I].Rank) < BSNetGuildInternal::RankOrder(Guild->Members[BestIdx].Rank))
			{
				BestIdx = I;
			}
		}
		Guild->Members[BestIdx].Rank = TEXT("leader");
	}
	BroadcastRoster(*Guild);
}

void UBSGuildSubsystem::HandleKick(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const FString ActorName = HeroNameOf(From);
	FGuildRecord* Guild = FindGuildOfHero(ActorName);
	if (!Guild)
	{
		NotifyRefused(From, TEXT("not_in_guild"));
		return;
	}
	const FMemberRecord* Actor = Guild->FindMember(ActorName);
	if (!Actor || (Actor->Rank != TEXT("leader") && Actor->Rank != TEXT("officer")))
	{
		NotifyRefused(From, TEXT("no_permission"));
		return;
	}
	const FString TargetName = Args.Text.TrimStartAndEnd();
	const int32 TargetIdx = Guild->Members.IndexOfByPredicate([&TargetName](const FMemberRecord& M)
	{
		return M.Name.Equals(TargetName, ESearchCase::IgnoreCase);
	});
	if (TargetIdx == INDEX_NONE)
	{
		NotifyRefused(From, TEXT("not_found"));
		return;
	}
	const FMemberRecord Target = Guild->Members[TargetIdx];
	if (Target.Rank == TEXT("leader") || (Actor->Rank == TEXT("officer") && Target.Rank == TEXT("officer")))
	{
		NotifyRefused(From, TEXT("no_permission"));
		return;
	}
	if (UBSNetRealm::Get(this)) return Persist(From, TEXT("kick"), Guild->Id, FString(), Target.HeroId);
	Guild->Members.RemoveAt(TargetIdx);
	if (APlayerController* TargetPC = Target.Controller.Get())
	{
		ApplyGuildToHero(TargetPC, FString(), TEXT("guild kicked"));
		FBSNetRequests::Notify(TargetPC, BSNetGuildInternal::NoticeGuildLeft, FBSNetArgs().SetText(TEXT("kicked")));
	}
	BroadcastRoster(*Guild);
}

void UBSGuildSubsystem::HandleRank(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	if (!From || !Hero || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	const FString ActorName = HeroNameOf(From);
	FGuildRecord* Guild = FindGuildOfHero(ActorName);
	if (!Guild)
	{
		NotifyRefused(From, TEXT("not_in_guild"));
		return;
	}
	FMemberRecord* Actor = Guild->FindMember(ActorName);
	if (!Actor || Actor->Rank != TEXT("leader"))
	{
		NotifyRefused(From, TEXT("no_permission"));
		return;
	}
	const FName NewRank = Args.Name(0);
	if (NewRank != BSNetGuildInternal::RankLeader && NewRank != BSNetGuildInternal::RankOfficer && NewRank != BSNetGuildInternal::RankMember)
	{
		NotifyRefused(From, TEXT("bad_rank"));
		return;
	}
	FMemberRecord* Target = Guild->FindMember(Args.Text.TrimStartAndEnd());
	if (!Target || Target == Actor)
	{
		NotifyRefused(From, TEXT("not_found"));
		return;
	}
	if (UBSNetRealm::Get(this)) return Persist(From, TEXT("rank"), Guild->Id, NewRank.ToString().ToLower(), Target->HeroId);
	if (NewRank == BSNetGuildInternal::RankLeader)
	{
		Actor->Rank = TEXT("officer");
		Target->Rank = TEXT("leader");
	}
	else
	{
		Target->Rank = NewRank.ToString();
	}
	BroadcastRoster(*Guild);
}

// ------------------------------------------------------------------ client API & notices

void UBSGuildSubsystem::SendFound(const FString& GuildName)
{
	FBSNetRequests::Send(GetWorld(), BSNetGuildInternal::KindGuildFound, FBSNetArgs().SetText(GuildName));
}

void UBSGuildSubsystem::SendInvite(const FString& TargetName)
{
	FBSNetRequests::Send(GetWorld(), BSNetGuildInternal::KindGuildInvite, FBSNetArgs().SetText(TargetName));
}

void UBSGuildSubsystem::SendAccept()
{
	FBSNetRequests::Send(GetWorld(), BSNetGuildInternal::KindGuildAccept, FBSNetArgs().AddInt(ClientView.InviteId));
}

void UBSGuildSubsystem::SendDecline()
{
	FBSNetRequests::Send(GetWorld(), BSNetGuildInternal::KindGuildDecline, FBSNetArgs().AddInt(ClientView.InviteId));
}

void UBSGuildSubsystem::SendLeave()
{
	FBSNetRequests::Send(GetWorld(), BSNetGuildInternal::KindGuildLeave, FBSNetArgs());
}

void UBSGuildSubsystem::SendKick(const FString& TargetName)
{
	FBSNetRequests::Send(GetWorld(), BSNetGuildInternal::KindGuildKick, FBSNetArgs().SetText(TargetName));
}

void UBSGuildSubsystem::SendRank(const FString& TargetName, FName Rank)
{
	FBSNetRequests::Send(GetWorld(), BSNetGuildInternal::KindGuildRank, FBSNetArgs().AddName(Rank).SetText(TargetName));
}

bool UBSGuildSubsystem::CanInviteFromClient() const
{
	return ClientView.bInGuild && (ClientView.OwnRank == TEXT("leader") || ClientView.OwnRank == TEXT("officer"));
}

void UBSGuildSubsystem::OnClientInvited(const FBSNetArgs& Args)
{
	ClientView.bHasInvite = true;
	ClientView.InviteId = Args.Int(1);
	FString FromStr, GuildStr;
	if (Args.Text.Split(TEXT("\t"), &FromStr, &GuildStr))
	{
		ClientView.InviteFrom = FromStr;
		ClientView.InviteGuildName = GuildStr;
	}
	else
	{
		ClientView.InviteFrom = Args.Text;
		ClientView.InviteGuildName.Reset();
	}
	ClientView.LastNotice = TEXT("invited");
	ClientView.LastRefusal.Reset();
	UE_LOG(LogBrokenSky, Display, TEXT("BSGuild: invited by %s to <%s>"), *ClientView.InviteFrom, *ClientView.InviteGuildName);
}

void UBSGuildSubsystem::OnClientRoster(const FBSNetArgs& Args)
{
	ClientView.bHasInvite = false;
	ClientView.InviteId = 0;
	ClientView.InviteFrom.Reset();
	ClientView.InviteGuildName.Reset();
	ClientView.bInGuild = true;
	ClientView.GuildId = Args.Int(0);
	ClientView.Members.Reset();

	TArray<FString> Parts;
	Args.Text.ParseIntoArray(Parts, TEXT("\t"), false);
	ClientView.GuildName = Parts.IsValidIndex(0) ? Parts[0] : FString();
	ClientView.OwnRank = Parts.IsValidIndex(1) ? Parts[1] : TEXT("member");
	if (Parts.IsValidIndex(2) && !Parts[2].IsEmpty())
	{
		TArray<FString> Lines;
		Parts[2].ParseIntoArray(Lines, TEXT("\n"), true);
		for (const FString& Line : Lines)
		{
			TArray<FString> Cols;
			Line.ParseIntoArray(Cols, TEXT("|"), false);
			if (Cols.Num() >= 4)
			{
				ClientView.Members.Add({ Cols[0], Cols[1], FCString::Atoi(*Cols[2]), FCString::Atoi(*Cols[3]) != 0 });
			}
		}
	}
	ClientView.LastNotice = TEXT("roster");
	ClientView.LastRefusal.Reset();
	UE_LOG(LogBrokenSky, Display, TEXT("BSGuild: roster <%s> rank=%s members=%d"), *ClientView.GuildName, *ClientView.OwnRank, ClientView.Members.Num());
}

void UBSGuildSubsystem::OnClientLeft(const FBSNetArgs& Args)
{
	if (Args.Text != TEXT("left") && Args.Text != TEXT("kicked"))
	{
		if (!ClientView.bHasInvite || ClientView.InviteId != Args.Int(0)) return;
		ClientView.InviteId = 0;
		ClientView.bHasInvite = false;
		ClientView.InviteFrom.Reset();
		ClientView.InviteGuildName.Reset();
	}
	else
	{
		ClientView.bInGuild = false;
		ClientView.GuildId = 0;
		ClientView.GuildName.Reset();
		ClientView.OwnRank.Reset();
		ClientView.Members.Reset();
	}
	ClientView.LastNotice = Args.Text;
	UE_LOG(LogBrokenSky, Display, TEXT("BSGuild: left (%s)"), *Args.Text);
}

void UBSGuildSubsystem::OnClientRefused(const FBSNetArgs& Args)
{
	ClientView.LastRefusal = Args.Text;
	ClientView.LastNotice = TEXT("refused");
	UE_LOG(LogBrokenSky, Display, TEXT("BSGuild: refused (%s)"), *ClientView.LastRefusal);
}

FString UBSGuildSubsystem::DescribeState() const
{
	return FString::Printf(TEXT("in_guild=%d id=%d name=%s rank=%s members=%d invite=%d from=%s last=%s refusal=%s"),
		ClientView.bInGuild ? 1 : 0, ClientView.GuildId, *ClientView.GuildName, *ClientView.OwnRank,
		ClientView.Members.Num(), ClientView.bHasInvite ? 1 : 0, *ClientView.InviteFrom,
		*ClientView.LastNotice, *ClientView.LastRefusal);
}
