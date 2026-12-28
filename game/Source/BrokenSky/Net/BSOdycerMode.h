#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "BSOdycerZone.h"
#include "BSOdycerDawn.h"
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
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	// Empty JSON reads. A successful response always contains the server's canonical template.
	void RequestRules(const FString& Json, TFunction<void(bool, const FString&)> Done);
#endif

private:
	TSharedPtr<class FBSOdycerFriends> FriendsPanel;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	void ToggleRules();
	void EveningCommand(FString Action);
	void ToggleEvening();
	TSharedPtr<class SBSOdycerLogout> EveningPanel;
	double EveningNext = 0., EveningRetryUntil = 0.;
	bool bEveningPending = false, bEveningCursor = false;
	FString EveningQueued;
	int32 EveningStep = 0;
	double EveningAt = 0.;
	bool bEveningConfirmed = false;
	void CloseRules();
	TSharedPtr<class SWidget> RulesPanel;
	uint32 RulesRequest = 0;
	bool bReadingRules = false, bRulesCursor = false;
	void UpdateInspector(APlayerController& PC, double Now);
	void ProbeMarket(APlayerController* PC, double Now);
	FString ProbeMarketItem;
	int32 MarketRole = 0, MarketStep = 0;
	double MarketAt = 0;
	void CloseInspector();
	friend class SBSOdycerBag;
	void ShowBagPanel(const TArray<TSharedPtr<class FJsonValue>>& Items);
	void HideBagPanel();
	bool HasVendorPanel() const;
	void TickBagProbe(double Now);
	TSharedPtr<class SBSOdycerBag> BagPanel;
	TMap<FString, int32> BagLayout;
	bool bBagMouse = false, bPreviousCursor = false;
	int32 BagProbeStep = 0;
	double BagProbeAt = 0.;
	FString ProbeItem;
	TSharedPtr<class SWidget> Inspector;
	TSharedPtr<class STextBlock> InspectorBody;
	FString WorldGeneration;
	double SentAt = 0, SnapshotAt = 0, RoundTripMs = 0, NextRefresh = 0;
	int32 ConfirmedSequence = 0, BlockedCount = 0;
	bool bLastBlocked = false, bShowPeers = false;
#endif
	friend class ABSOdycerHUD;
	friend struct FBSOdycerMending;
	FString MendTarget, MendCast;
	double MendStarted = 0., MendRead = 0.;
	TSet<FString> PartyIds;
	FBSOdycerDawn Dawn;
	bool DawnProbePaid = false;
	struct FCryptUnit
	{
		FVector Feet = FVector::ZeroVector;
		int32 Kind = 0, HP = 0, MaxHP = 0;
		int32 Channel = 0, Held = 0, Protection = 0;
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
		int32 Look = 0, Swing = 0;
#endif
	};
	TMap<FString, FCryptUnit> CryptUnits;
	TMap<FString, TWeakObjectPtr<class ASkeletalMeshActor>> CryptModels;
	TArray<TWeakObjectPtr<AActor>> CryptRoom;
	FString CryptCopy, CryptTarget, CryptError;
	FVector CryptAnchor = FVector::ZeroVector;
	int32 CryptSequence = 0, CryptGold = 0, CryptXP = 0, CryptPhase = 0, CryptAttacks = 0;
	double CryptNext = 0., CryptAt = 0., CryptStrike = 0.;
	bool bCryptInvited = false, bCryptBusy = false, bCryptWon = false, bCryptEnter = false, bCryptExit = false;
	bool TickCrypt(APlayerController& PC, double Now, float Delta);
	void SendCrypt(const FString& Action, int32 Direction = -1);
	void ReadCrypt(const FBSNetAnswer& Reply, const FString& Action);
	bool RenderCrypt(float Delta);
	void ClearCrypt();
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	struct FTakeState
	{
		int32 Swing = 0;
		double Began = 0., Flash = 0., End = 0.;
		FVector Aim = FVector::ZeroVector;
	};
	TMap<FString, FTakeState> TakeStates;
	double TakeStart = 0.;
	bool bFilmTake = false;
	bool RenderCryptTake(float Delta, const FVector& Floor);
#endif
	friend class SBSOdycerMarket;
	friend class SBSOdycerRules;
	struct FMarketRow
	{
		FString Name, Item, Lot, TemplateId, Amount;
		int32 Count = 0, Unit = 0;
		bool bMine = false;
		int64 Expires = 0;
	};
	TSharedPtr<class SWidget> MarketWidget;
	TArray<FMarketRow> MarketLots, MarketBag;
	TArray<FString> MarketPages;
	FString MarketBefore, MarketSilver, MarketMessage, MarketOperation, MarketIntent;
	int32 MarketTab = 0, MarketIndex = 0, MarketUnit = 1;
	bool bMarketMore = false, bMarketConfirm = false, bMarketWait = false, bMarketReload = false;
	bool bMarketCursor = false, bMarketReady = false;
	bool bMarketAccess = false;
	bool AtMarket() const { return !Vendor.Actor.IsEmpty() && FVector::Dist2D(Confirmed,Vendor.Feet) <= 300.; }
	void ToggleMarket(APlayerController* PC, bool Admin = false, bool MailOnly = false);
	void MarketCommand(FName Command, int32 Value = 0);
	void RequestMarket(const FString& Action);
	void ReceiveMarket(const FBSNetAnswer& Reply, const FString& Action);
	const TArray<FMarketRow>& MarketRows() const { return MarketTab == 1 ? MarketBag : MarketLots; }
	FString RewardSummary;
	bool bSheetEnabled = false, bSheetOpen = false;
	FString SheetName, SheetClass;
	void ToggleSheet();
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
	void ToggleBag();
	bool BagCanAct() const;
	bool ActOnItem(int32 Index, bool bSell);
	bool BuyOffer(int32 Index);
	bool bBagInputProbe = false;
	TMap<FString, FString> PeerTitles;
	int32 HonorRole = -1, HonorStep = 0;
	struct FFeat
	{
		int32 Progress = 0, Goal = 0, Title = 0;
		bool Earned = false;
		FString Reward;
	};
	TArray<FFeat> Feats;
	bool bFeatsOpen = false, bFeatsPending = false;
	int32 FeatIndex = 0;
	void ToggleFeats();
	void RequestFeats();
	void TickFeatProbe(double Now);
	double HonorAt = 0.;
	FString BagSilver, BagGems;
	TArray<int32> TitleIds;
	TArray<FString> TitleNames;
	int32 ActiveTitle = 0, TitleSequence = 0;
	bool bTitlesPending = false, bTitlesReady = false, bTitleDenied = false;
	void RequestTitles(const FString& Action, int32 Id = 0);
	int32 BagPage = 0;
	bool bBagOpen = false, bBagRefresh = false;
	double BagProofUntil = 0.;
	FBSOdycerZone Zone;
    struct FResourceSite
    {
        FVector Point;
        int32 Recipe;
        const TCHAR* Label;
        TWeakObjectPtr<class AStaticMeshActor> Model;
    };
    TArray<FResourceSite> ResourceSites;
    void PlaceResources();
public:
    int32 NearbyRecipe() const;
private:
    bool bWorkshopWasOpen = false;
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
	void Finish(bool bFailed = false);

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
	TArray<FString> OfferIds, ShopRows, OfferNames;
	TArray<int32> OfferPrices;
	bool bVendorWindow = false;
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
	FString QuestPhase, Journal, FirstVictory;
	double NextVictoryRead = 0.;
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
