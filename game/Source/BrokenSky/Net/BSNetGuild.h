#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSNetGuild.generated.h"

class APlayerController;
class APawn;
struct FBSNetArgs;

/** One member entry shown in a player guild's roster. */
struct FBSGuildMemberView
{
	FString Name;
	FString Rank; // "leader", "officer", "member"
	int32 Level = 1;
	bool bOnline = true;
};

/** Client-side mirror of the local player's guild membership, roster and pending invite. */
struct FBSGuildClientView
{
	bool bInGuild = false;
	int32 GuildId = 0;
	FString GuildName;
	FString OwnRank;
	TArray<FBSGuildMemberView> Members;

	bool bHasInvite = false;
	int32 InviteId = 0;
	FString InviteFrom;
	FString InviteGuildName;

	FString LastNotice;
	FString LastRefusal;
};

/**
 * Server-authoritative multiplayer player-guild subsystem (Mission M7).
 *
 * Manages player-founded guilds shared across real players on a dedicated server:
 *   guild.found   text=<guild name>
 *   guild.invite  text=<target hero name>
 *   guild.accept  (accept pending guild invite)
 *   guild.decline (decline pending guild invite)
 *   guild.leave   (leave current guild; promotes officer/oldest member if leader leaves, disbands if empty)
 *   guild.kick    text=<member hero name>
 *   guild.rank    text=<member hero name>, name 0=<leader|officer|member>
 *
 * Updates each hero's replicated FBSHeroIdentity::Guild via FBSNet::ShareIdentity so guild chat,
 * nameplates and tabards work across all real guild members, and triggers UBSNetRealm::RequestSave.
 */
UCLASS()
class BROKENSKY_API UBSGuildSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static constexpr double InviteTimeoutSeconds = 30.0;
	static constexpr int32 MaxGuildMembers = 50;

	static UBSGuildSubsystem* Get(const UObject* WorldContext);

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	// ------------------------------------------------------------------ client-side helpers

	void Restore(APlayerController* Player);
	void SendFound(const FString& GuildName);
	void SendInvite(const FString& TargetName);
	void SendAccept();
	void SendDecline();
	void SendLeave();
	void SendKick(const FString& TargetName);
	void SendRank(const FString& TargetName, FName Rank);

	const FBSGuildClientView& GetClientView() const { return ClientView; }
	bool CanInviteFromClient() const;
	FString DescribeState() const;

private:
	struct FMemberRecord
	{
		FString Name;
		FString Rank;
		int32 Level = 1;
		TWeakObjectPtr<APlayerController> Controller;
		int64 HeroId = 0;
	};

	struct FGuildRecord
	{
		int32 Id = 0;
		FString Name;
		TArray<FMemberRecord> Members;

		FMemberRecord* FindMember(const FString& HeroName);
		const FMemberRecord* FindMember(const FString& HeroName) const;
	};

	struct FInviteRecord
	{
		int32 GuildId = 0;
		FString GuildName;
		FString FromName;
		TWeakObjectPtr<APlayerController> From;
		TWeakObjectPtr<APlayerController> To;
		double ExpiresAt = 0.0;
		int32 InviteId = 0;
	};

	static void RegisterOnce();
	static bool IsValidGuildName(const FString& Raw, FString& OutClean);
	static FString HeroNameOf(const APlayerController* PC);
	static int32 HeroLevelOf(const APlayerController* PC);

	APlayerController* FindHeroByName(const FString& Name) const;
	FGuildRecord* FindGuildById(int32 GuildId);
	FGuildRecord* FindGuildOfHero(const FString& HeroName);
	void ApplyGuildToHero(APlayerController* PC, const FString& GuildName, const TCHAR* SaveReason) const;
	void BroadcastRoster(const FGuildRecord& Guild) const;
	void NotifyRefused(APlayerController* PC, const TCHAR* Code) const;

	void HandleFound(APlayerController* From, APawn* Hero, const FBSNetArgs& Args);
	void HandleInvite(APlayerController* From, APawn* Hero, const FBSNetArgs& Args);
	void HandleAccept(APlayerController* From, APawn* Hero, int32 InviteId);
	void HandleDecline(APlayerController* From, APawn* Hero, int32 InviteId);
	void HandleLeave(APlayerController* From, APawn* Hero);
	void HandleKick(APlayerController* From, APawn* Hero, const FBSNetArgs& Args);
	void HandleRank(APlayerController* From, APawn* Hero, const FBSNetArgs& Args);

	void OnClientInvited(const FBSNetArgs& Args);
	void OnClientRoster(const FBSNetArgs& Args);
	void OnClientLeft(const FBSNetArgs& Args);
	void OnClientRefused(const FBSNetArgs& Args);

	TArray<FGuildRecord> Guilds;
	TArray<FInviteRecord> Invites;
	int32 NextGuildId = 1;
	int32 NextInviteId = 1;
	TSet<int64> PendingHeroes;
	void Persist(APlayerController* From, const TCHAR* Action, int32 GuildId = 0, const FString& Value = FString(), int64 Target = 0);
	void SyncRoster(const TSharedPtr<class FJsonObject>& Data);
	FBSGuildClientView ClientView;
};
