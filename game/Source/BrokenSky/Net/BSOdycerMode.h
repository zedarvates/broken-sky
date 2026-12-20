#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "BSOdycerZone.h"
#include "BSOdycerMode.generated.h"

struct FBSNetAnswer;

/** Development-only UO transport and movement view on Entry or L_Zone. */
UCLASS()
class BROKENSKY_API ABSOdycerMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ABSOdycerMode();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	void UpdateInspector(APlayerController& PC, double Now);
	void CloseInspector();
	TSharedPtr<class SWidget> Inspector;
	TSharedPtr<class STextBlock> InspectorBody;
	FString WorldGeneration;
	double SentAt = 0, SnapshotAt = 0, RoundTripMs = 0, NextRefresh = 0;
	int32 ConfirmedSequence = 0, BlockedCount = 0;
	bool bLastBlocked = false, bShowPeers = false;
#endif
	friend class ABSOdycerHUD;
	FString RewardSummary;
	void RequestBag();
	void ReceiveBag(const FBSNetAnswer& Reply);
	static constexpr int32 BagPageSize = 12;
	TArray<FString> BagRows, BagIds;
	TArray<bool> BagWorn, BagConsumable;
	FString FoodIntent, FoodOperation;
	int32 FoodSequence = 0;
	bool bFoodProbeWaiting = false;
	void RequestFood();
	void ReceiveFood(const FBSNetAnswer& Reply);
	int32 BagCursor = 0, GearSequence = 0;
	FString GearResult, GearIntent;
	bool bRemoveGear = false, bGearPending = false;
	void RequestGear();
	void ReceiveGear(const FBSNetAnswer& Reply);
	void ClearBag();
	FString BagSilver;
	int32 BagPage = 0;
	bool bBagOpen = false, bBagRefresh = false;
	double BagProofUntil = 0.;
	FBSOdycerZone Zone;
	void Fail();
	void Enter();
	void Receive(const FBSNetAnswer& Reply);
	uint32 PlayerHP = 0, PlayerMaxHP = 0;
	uint32 HeroLevel = 0, HeroXP = 0, HeroNextXP = 0, HeroLevelCap = 0;
	FString ProbeKillXP;
	bool bLootPending = false;
	double HurtUntil = 0., BagFeedbackUntil = 0., WatchReturnUntil = 0.;
	bool IsFallen() const { return PlayerMaxHP && !PlayerHP; }
	void RequestLoot();
	void ReceiveLoot(const FBSNetAnswer& Reply);
	FString LootTarget;
	TMap<FString, FVector> LootPoints;
	int32 LootSequence = 0;
	bool bPickup = false;
	bool IsRuneBolt() const { return PrimarySkill == TEXT("sk_rune_bolt"); }
	bool IsRangedPrimary() const { return IsRuneBolt() || PrimarySkill == TEXT("sk_quick_shot") || PrimarySkill == TEXT("sk_dawn_spark"); }
	bool IsTwinCut() const { return PrimarySkill == TEXT("sk_twin_cut"); }
	bool HasWeaponView() const { return IsRangedPrimary() || IsTwinCut(); }
	const TCHAR* PrimaryName() const;
	bool bAwaitingBolt = false;
	double NextBoltRead = 0., BoltStart = 0.;
	FVector BoltTarget = FVector::ZeroVector;
	void RequestHew();
	void ReceiveHew(const FBSNetAnswer& Reply);
	void SelectCreature(bool bCycle);
	FString HewTarget, HewIntent, HewResult, PrimarySkill;
	int32 HewSequence = 0;
	double NextHew = 0., FeedbackUntil = 0.;
	bool bHewProbe = false, bHewComplete = false;
	void RequestQuest(const TCHAR* Action);
	void ReceiveQuest(const FBSNetAnswer& Reply);
	void RenderPlayers();
	void Finish();

	FString Session, Hero, ActorId;
	int32 Sequence = 0;
	int32 QuestSequence = 0;
	bool bWelcome = false, bInteract = false;
	struct FContact
	{
		FString Actor, Name;
		FVector Feet = FVector::ZeroVector;
	};
	FContact Contacts[2], Vendor;
	void RequestShop();
	void ReceiveShop(const FBSNetAnswer& Reply);
	TArray<FString> OfferIds, ShopRows;
	FString ShopAction, ShopOperation, ShopSelector, ShopResult;
	void RequestParty();
	void ReceiveParty(const FBSNetAnswer& Reply);
	void SendParty(const TCHAR* Action, const FString& Target);
	TArray<FString> PartyRows;
	FString PartyLeader, PartyResult;
	int32 PartyRevision = 0, PartySequence = 0;
	double NextPartyPoll = 0.;
	bool bPartyOpen = false, bPartyPoll = false;
	// Development probe: drives the party panel without a keyboard (-BSOdycerPartyProbe).
	bool bPartyProbe = false;
	int32 PartyProbeRole = 0;
	int32 PartyProbePhase = 0;
	bool bPartyShot = false;
	double PartyShotAt = 0., PartyExitAt = 0.;
	void RequestFaction();
	void ReceiveFaction(const FBSNetAnswer& Reply);
	FString FactionId, FactionName, FactionResult;
	int32 FactionStanding = 0;
	bool bFactionOpen = false, bFactionPoll = false;
	double NextFactionPoll = 0.;
	int32 ShopSequence = 0;
	bool bShopOpen = false, bShopProbe = false, bVisitShop = false;
	FVector QuestPoint = FVector::ZeroVector;
	FString QuestPhase, Journal;
	int32 TestDirection = 0;
	bool bResumeProbe = false, bPeerStarted = false;
	double Started = 0, NextInput = 0, ReadyAt = 0;
	bool bPending = true, bDone = false, bSawPeer = false, bPeerMoved = false, bMoved = false;
	FVector Confirmed = FVector::ZeroVector, Initial = FVector::ZeroVector, Display = FVector::ZeroVector;
	TMap<FString, FVector> Peers, FirstSeen;
	TWeakObjectPtr<class ACameraActor> Camera;
	FVector ShotDirection = FVector::ZeroVector;
	double ViewYaw = -90.;
	double FrameShotUntil = 0.;
};
