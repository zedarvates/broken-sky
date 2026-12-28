#pragma once

#include "CoreMinimal.h"
#include "BSNetHeroSection.h"
#include "BSTypes.h"
#include "GameFramework/GameModeBase.h"
#include "Async/Future.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSNetRealm.generated.h"

struct FBSNetAnswer;

/**
 * The realm server's side of the accounts service (online, stage 5, 12 Dec 2026; server/CONTRACT.md, "Calls from a realm
 * server"). It is there only on a dedicated server started with -BSRealmFile=<its caller's file>; without that switch a
 * server takes players as before, with the hero each client asks for, and nothing is saved.
 *
 * With it: the server says hello and then a beat every 5 s. A player comes in with a ticket (?Ticket= in the address he
 * opens); the server asks the service for it before it lets him log in, and his hero is the record's, whatever his
 * client asks for. His record's sections are read into his hero once its parts are there, written back when they changed
 * (every RealmSaveSeconds, and within a second of RequestSave), and for the last time when he leaves.
 */
UCLASS()
class BROKENSKY_API UBSNetRealm : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Null wherever there is no accounts service to talk to. */
	static UBSNetRealm* Get(const UObject* WorldContext);

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	// ------------------------------------------------------------------ for the systems that save something

	/** The lowest order is read first, as in single player (hero 0, combat 100, mounts 200, glide 250, quests 300). When the
	 *  world begins to play, and never later: a section that came after the first hero would be written without being read. */
	void RegisterSection(UObject* Owner, IBSNetHeroSection* Section, int32 Order);

	/** Write this player's hero within a second: after a step that must not be lost. Cheap; call it as often as you like. */
	void RequestSave(const APlayerController* Player, const TCHAR* Why);

	/** Snapshot both staged inventories before returning. False leaves both records untouched. */
	bool SaveTrade(APlayerController* A, APlayerController* B, TFunction<void(bool)> Done);
	int64 LoadedHeroId(const APlayerController* Player) const;
	/** Numeric account reference from the verified admission. Never a login or ticket. */
	int64 LoadedAccountId(const APlayerController* Player) const;
	// Dedicated realm controls. Only dispatched after verification of the administrator.
	bool Announce(const FString& Words);
	bool SetMaintenance(bool bEnable, const TSet<FString>& Grants);
	bool ScheduleRestart(int32 Seconds);
	bool SaveOnlineHeroes();
	FString ServerStatus() const;
	int32 HostRealmId() const { return Realm; }
	int32 StaffGrade(const APlayerController* Player, const TSet<FString>& Grants) const;
	void UpdateGrade(int64 Account, int32 Grade);
	void AccountRequest(APlayerController* Player, const TSet<FString>& Grants, const FString& Command, int32 Target, const FString& Words, TFunction<void(const FBSNetAnswer&)> Done);
	void GuildRequest(const TCHAR* Action, const TSharedRef<FJsonObject>& Fields, TFunction<void(const FBSNetAnswer&)> Done);

	/** Is this player's hero here, and his record not read into him yet? What stands there for those moments is a new hero's,
	 *  so his own client is told nothing of it: not his bag and not his lessons (it would say them all as just learned). False
	 *  for everybody where there is no accounts service. */
	static bool IsBeforeRecord(const APawn* Body);

	// ------------------------------------------------------------------ for the game mode and the player's part

	/** Before a login: his ticket is asked for at the service, and OnComplete hears the refusal, or nothing for yes. */
	void Admit(const FString& Options, const FString& Peer, const AGameModeBase::FOnPreLoginCompleteDelegate& OnComplete);

	/** At his login: his controller takes the admission his ticket gave. The refusal, or nothing for yes. */
	FString Bind(APlayerController* Player, const FString& Options);

	/** An admitted player whose hero has yet to receive his record. Also works before the pawn exists. */
	bool IsArriving(const APlayerController* Player) const;

	/** Check the service admission for this connection, never a client-provided hero name or ID. */
	bool CanInspectPlugins(const APlayerController* Player, const TSet<FString>& Grants) const
	{
		if (!bReady || bAway || bEnding || bOver || bTaken || Realm <= 0 || Grants.IsEmpty())
		{
			return false;
		}
		const FHeroPtr Hero = FindHero(Player);
		return Hero && MatchesPluginGrant(Grants, Realm, Hero->Id, Hero->Visit, Hero->bLoaded);
	}

	static bool MatchesPluginGrant(const TSet<FString>& Grants, int32 RealmId, int64 HeroId, int64 VisitId, bool bLoaded)
	{
		return bLoaded && RealmId > 0 && HeroId > 0 && VisitId > 0
			&& Grants.Contains(FString::Printf(TEXT("%d:%lld"), RealmId, HeroId));
	}

	/** He leaves: his hero is written for the last time while his body still stands. */
	void PlayerLeaves(APlayerController* Player);

	/** Sent away with a reason his client can read ("BSJoin:<code>"); his hero is written first. */
	void SendAway(APlayerController* Player, const TCHAR* Code);

	/** What a refusal starts with; the code follows ("BSJoin:ticket_old"). */
	static const TCHAR* const DoorWord;

private:
	/** What a record says: sections, level and place of one moment. */
	struct FRecord
	{
		TSharedPtr<FJsonObject> Sections;
		int32 Level = 1;
		FString Place;
		FString Text() const;
		bool IsSame(const FRecord& Other) const;
	};

	/** One admission: a hero the service let into this realm, from the ticket's answer until the leave's. */
	struct FHero
	{
		int64 Id = 0;
		int64 AccountId = 0;
		int32 Grade = 0;
		int64 Visit = 0;
		int64 Version = 0;
		FString Ticket;                     // until his login takes the admission
		FBSHeroIdentity Identity;
		TArray<FName> StartPieces;
		FRecord Is;                         // the record as it came, and then as he was last gathered
		FRecord Taken;                      // what the service has (as it gave it, or took it last)
		TOptional<FRecord> Sent;            // on its way, or with no answer yet: it goes again as it is until it is settled
		bool bSentLeave = false;
		bool bLeaveUnheard = false;         // this very leave had no answer once: "not here" may then be its own doing
		bool bBehind = false;               // he leaves, and what he has did not go into his record, or nobody can say that it did
		TWeakObjectPtr<APlayerController> Player;
		double Since = 0.0;                 // when he was let in, and then when his login took the admission
		bool bBound = false;
		bool bLoaded = false;               // every section read: only now is he written
		bool bLeaving = false;
		bool bInFlight = false;
		bool bSaveWanted = false;
		bool bManualQueued = false;
		bool bManualSent = false;
		int32 ToldOfEnd = 0;                // the server ends soon: which of its steps he was told of last (LookForStop); 0: none
		double NextSave = 0.0;
		double NextTry = 0.0;
		double SettledAt = 0.0;             // when his record last said all he is (the state file's unwritten_s counts from it)
		int32 Entries = 0;                  // the realm's own section: how often he came in, how long he played before
		double SecondsBefore = 0.0;
	};
	using FHeroPtr = TSharedPtr<FHero>;

	struct FAsk
	{
		FString Ticket;
		FString Peer;
		int64 VisitsThen = 0;               // the last visit known when it was first asked (the beat's upto)
		double NextTry = 0.0;               // 0: on its way
		AGameModeBase::FOnPreLoginCompleteDelegate OnComplete;
	};
	using FAskPtr = TSharedPtr<FAsk>;

	struct FSection
	{
		TWeakObjectPtr<UObject> Owner;
		IBSNetHeroSection* Section = nullptr;
		int32 Order = 0;
	};

	/** The realm's own section, and the pattern for every other: how often he came in and how long he has played. */
	class FHeroSection : public IBSNetHeroSection
	{
	public:
		UBSNetRealm* Realm = nullptr;
		virtual FName GetSectionName() const override { return TEXT("hero"); }
		virtual int32 GetSectionVersion() const override { return 1; }
		virtual bool IsReadyFor(const FBSNetHeroRef& Ref) const override { return true; }
		virtual bool WriteHero(const FBSNetHeroRef& Ref, FJsonObject& Out) const override;
		virtual bool ReadHero(const FBSNetHeroRef& Ref, const FJsonObject& In, int32 SavedVersion) override;
		virtual void StartHero(const FBSNetHeroRef& Ref) override;
	};

	// Preserve guild response order. Retry the same immutable payload and operation ID on lost replies.
	struct FOperation
	{
		FString Route;
		TSharedPtr<FJsonObject> Body;
		TFunction<void(const FBSNetAnswer&)> Done;
	};
	TArray<FOperation> Operations;
	bool bOperationPending = false;
	double RetryOperationAt = 0.;
	void PumpOperations();

	static double Now();
	TSharedRef<FJsonObject> Call() const;

	void SayHello();
	void SendBeat();
	/** The beat's answer says whose players ask to come in again ("back"): one whose old connection is silent is let go at
	 *  once, not after the engine's 60 s (a lost line, a game that ended badly). */
	void LetSilentGo(const FBSNetAnswer& Answer);
	/** A game wants an encrypted line and says its name: the service has the key for it, and says no to one it never gave, one
	 *  that is used or one that is too old. The engine has this connection wait until the delegate is called (BSNetLine.h). */
	void GiveLineKey(const FString& Line, const FOnEncryptionKeyResponse& Delegate);
	/** Closes connections that came and do not say who they are: too long, or too many at once (BSNetSettings, Door...). */
	void WatchTheDoor(double Time);
	/** Is every connection that shows this ticket encrypted, and is there one? */
	bool IsLineShut(const FString& Ticket) const;
	void AskTicket(const FAskPtr& Ask);
	void TakeTicket(const FAskPtr& Ask, const FBSNetAnswer& Answer);
	FString TakeAdmission(const FAskPtr& Ask, const FBSNetAnswer& Answer);

	void TickHero(const FHeroPtr& Hero);
	/** Is the connection that opened this address with his ticket still there? */
	bool IsOnHisWay(const FHero& Hero) const;
	bool FindParts(const FHero& Hero, FBSNetHeroRef& Out) const;
	/** False when his record cannot be read whole: he is not let play, and nothing of him is written. */
	bool LoadHero(const FHeroPtr& Hero, const FBSNetHeroRef& Ref);
	/** Takes down what he has now, all sections of one moment, or nothing at all (false: it stays to be done). */
	bool GatherHero(FHero& Hero, const FBSNetHeroRef& Ref);
	void SendRecord(const FHeroPtr& Hero);
	void TakeSaved(const FHeroPtr& Hero, const FBSNetAnswer& Answer);
	FHeroPtr FindHero(const APlayerController* Player) const;

	/** The service took this realm from this process: nobody stays, nothing more is written, and the process ends. */
	void EndRealm(const FString& Why);
	/** This process was asked to end (the stop file is there): the same for the players, and every hero is written first. */
	void CloseRealm();
	/** Is the stop file there, and for when does it ask? Until then the players are told how long is left. */
	void LookForStop();
	/** What this server says of itself every few seconds (-BSRealmStateFile=, BSNetRealmState.cpp): who plays, how even its
	 *  ticks are, its memory, how long the service is silent and a hero unwritten. server/realms.py looks at it. */
	void TickState(double Time);
	/** He is this realm's no more; one whose record is behind him (bBehind) counts while this server ends. */
	void LetGo(const FHeroPtr& Hero);
	bool HandleRealmRefusal(const FBSNetAnswer& Answer);
	void NoteTeardown(UWorld* World);

	TArray<FSection> Parts;
	FHeroSection OwnSection;
	TArray<FHeroPtr> Heroes;
	TArray<FAskPtr> Asks;
	/** A line's name is good for one connection, and a connection for one name: whoever copies a game's first words on the way gets
	 *  no second line with the same key. (The service knows no name two minutes after it was given.) */
	struct FLine
	{
		FString Name;
		TWeakObjectPtr<const UNetConnection> Connection;
		double At = 0.0;
	};
	TArray<FLine> Lines;
	int32 DoorClosed = 0;                   // connections that never said who they are, closed since the start; as last written to the log, and when
	int32 DoorTold = 0;
	double DoorToldAt = 0.0;
	int32 LinesAsked = 0;                   // keys on their way from the service
	FString Key;
	FString Instance;                       // this process of the realm, one for as long as it runs
	int32 Realm = 0;
	int32 Port = 0;
	int64 LastVisit = 0;
	double NextHello = 0.0;
	double NextBeat = 0.0;
	double EndAt = 0.0;
	/** -BSRealmStopFile=: once this file is there, this server ends in good order, at once or at the moment the file names
	 *  (server/realms.py stop makes it). */
	FString StopFile;
	FString RestartFile;
	double RestartAt = 0;
	int32 LastRestartNotice = 0;
	bool bRestartDue = false;
	TSet<FString> MaintenanceGrants;
	bool MaintenanceBlocks(const FHeroPtr& Hero) const;
	void TickRestart(double Time);
	void FinishManualSave(const FHeroPtr& Hero, bool bSuccess);
	int32 ManualLeft = 0;
	int32 ManualTotal = 0;
	int32 ManualFailed = 0;
	FString LastManualSave = TEXT("Not requested");
	bool bEndTold = false;
	FString StopFileWrong;
	double NextStopLook = 0.0;
	FString StateFile;
	double NextState = 0.0;
	double AnsweredAt = 0.0;                // when the service last answered
	struct FTickCount
	{
		int32 Ticks = 0;
		int32 Late = 0;
		double SumMs = 0.0;
		double WorstMs = 0.0;
	};
	FTickCount TickCounts[12];              // the last minute, five seconds each
	int32 TickCountNow = 0;
	double TickCountUntil = 0.0;
	double TickedAt = 0.0;
	bool bTaken = false;                    // another process has the realm: what was not written here is lost
	int32 Behind = 0;                       // heroes whose last state did not go into their record while this server ended
	bool bHelloOnWay = false;
	bool bReady = false;
	bool bAway = false;                     // the service did not answer the last beat: nobody new is let in
	bool bEnding = false;                   // the server ends: nobody new is let in, every hero is written
	bool bOver = false;
	FDelegateHandle TeardownHandle;
};
