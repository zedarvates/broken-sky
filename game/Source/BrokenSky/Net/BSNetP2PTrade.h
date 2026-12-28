#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSNetP2PTrade.generated.h"

class APlayerController;
class APawn;
class UBSInventoryComponent;
struct FBSNetArgs;
struct FBSBagSlot;

/** One offered bag slot in a player-to-player trade. */
struct FBSP2POfferSlot
{
	int32 BagSlot = INDEX_NONE;
	FName ItemId;
	int32 Count = 0;
};

/** Client-side mirror of the local player's current P2P trade invite or active session. */
struct FBSP2PTradeView
{
	bool bHasInvite = false;
	FString InviteFrom;
	bool bActive = false;
	int32 TradeId = 0;
	int32 Revision = 0;
	FString PartnerName;
	int32 OwnSilver = 0;
	int32 OtherSilver = 0;
	bool bOwnLocked = false;
	bool bOtherLocked = false;
	bool bOwnConfirmed = false;
	bool bOtherConfirmed = false;
	int32 CompletedCount = 0;
	FString LastNotice;
	FString LastRefusal;
	TArray<FBSP2POfferSlot> OwnOffers;
	TArray<FBSP2POfferSlot> OtherOffers;
	double StateChangedAt = 0.0;
};

/**
 * Server-authoritative player-to-player (P2P) trading subsystem (Mission M6).
 *
 * Protocol over FBSNetRequests:
 *   p2p.invite   text=<target hero name> (or actor 0 = target hero)
 *   p2p.accept   (accept pending invite)
 *   p2p.decline  (decline pending invite)
 *   p2p.offer    int 0 = bag slot, int 1 = count (0 removes), name 0 = expected ItemId
 *   p2p.silver   int 0 = offered silver (>= 0)
 *   p2p.lock     (lock current offer; any offer change unlocks & unconfirms both sides)
 *   p2p.confirm  int 0 = Revision (both must be locked on the exact same Revision)
 *   p2p.cancel   (cancel active trade or pending invite)
 *
 * Security invariants:
 *   - All checks (alive, distance <= 10 m, tradable item, slot ownership, silver balance, bag capacity)
 *     are enforced on the server before any mutation.
 *   - Modifying items or silver resets lock + confirm on both sides and increments Revision.
 *   - Commit executes atomically and triggers immediate UBSNetRealm::RequestSave for both players.
 */
UCLASS()
class BROKENSKY_API UBSP2PTradeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	struct FBSMarketLot
	{
		int32 Id = 0;
		FBSP2POfferSlot Stack;
		int32 Unit = 0;
		double End = 0;
		int32 SaleTax = 0;
		bool bMine = false;
		TWeakObjectPtr<APlayerController> Seller;
		TWeakObjectPtr<APawn> Hero;
	};

	static constexpr int32 MaxOfferSlots = 6;
	static constexpr float TradeReachCm = 1000.f;
	static constexpr float TradeBreakCm = 1200.f;
	static constexpr double InviteTimeoutSeconds = 30.0;
	static constexpr double TradeTimeoutSeconds = 120.0;

	static UBSP2PTradeSubsystem* Get(const UObject* WorldContext);

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	// ------------------------------------------------------------------ client-side helpers

	enum class EMarket : int32 { Browse, Post, Buy, Withdraw };
	void MarketRequest(EMarket Action, int32 Id = 0, FName Item = NAME_None, int32 Count = 0, int32 Unit = 0, int32 Hours = 0);
	TArray<FBSMarketLot> Listings;
	TArray<FBSMarketLot> Receipts;
	FString MarketStatus;
	void SendInvite(const FString& TargetName);
	void SendAccept();
	void SendDecline();
	void SendOffer(int32 BagSlot, int32 Count, FName ExpectedItemId);
	void SendSilver(int32 Silver);
	void SendLock();
	void SendConfirm();
	void SendCancel();

	const FBSP2PTradeView& GetClientView() const { return ClientView; }
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	void SetDragTestView(const FBSP2PTradeView& View) { ClientView = View; }
#endif
	bool CanOfferBagSlot(int32 BagSlot) const;
	FString DescribeState() const;
	bool CanChangeRealmTrade() const { return Invites.IsEmpty() && Sessions.IsEmpty(); }
	void SetRealmTrade(bool bEnabled, int32 Meters, int32 Seconds);
	bool IsAddonConfigured() const { return bAddonConfigured; }
	int32 GetEffectiveReachMeters() const { return FMath::RoundToInt(EffectiveReachCm / 100.f); }
	int32 GetEffectiveTimeoutSeconds() const { return FMath::RoundToInt(EffectiveTimeoutSeconds); }

private:
	struct FInvite
	{
		TWeakObjectPtr<APlayerController> From;
		TWeakObjectPtr<APlayerController> To;
		double ExpiresAt = 0.0;
	};

	struct FSide
	{
		TWeakObjectPtr<APlayerController> Controller;
		TArray<FBSP2POfferSlot> Offers;
		int32 Silver = 0;
		bool bLocked = false;
		bool bConfirmed = false;
	};

	struct FSession
	{
		int32 Id = 0;
		FBSMarketLot Purchase;
		int32 Revision = 1;
		int32 AcceptedTax = 0;
		double LastActivityAt = 0.0;
		bool bCommitting = false;
		FSide A;
		FSide B;

		FSide* FindSide(const APlayerController* PC);
		FSide* OtherSide(const APlayerController* PC);
	};

	TArray<FBSMarketLot> Market;
	int32 NextLot = 1;
	void HandleMarket(APlayerController* From, APawn* Hero, const FBSNetArgs& Args);
	void MarketReply(APlayerController* To, const FString& Status, const FBSMarketLot* Receipt = nullptr);
	void PruneMarket();
	static void RegisterOnce();
	static bool IsTradableItem(const UBSInventoryComponent& Bag, FName ItemId);
	static bool ValidateSideAssets(const APlayerController* PC, const FSide& Side, FString& OutWhy);
	static bool PlanTransfer(TArray<FBSBagSlot>& Sim, TArray<int32>& Destinations, const UBSInventoryComponent& Receiver, const TArray<FBSP2POfferSlot>& Incoming, const TArray<FBSP2POfferSlot>& Outgoing);

	APlayerController* FindHeroByName(const FString& Name) const;
	FSession* FindSession(const APlayerController* PC);
	bool AreBothValidAndNear(const APlayerController* A, const APlayerController* B, float MaxDistCm, FString& OutWhy) const;

	void HandleInvite(APlayerController* From, APawn* Hero, const FBSNetArgs& Args);
	void HandleAccept(APlayerController* From, APawn* Hero);
	void HandleDecline(APlayerController* From, APawn* Hero);
	void HandleOffer(APlayerController* From, APawn* Hero, const FBSNetArgs& Args);
	void HandleSilver(APlayerController* From, APawn* Hero, const FBSNetArgs& Args);
	void HandleLock(APlayerController* From, APawn* Hero);
	void HandleConfirm(APlayerController* From, APawn* Hero, const FBSNetArgs& Args);
	void HandleCancel(APlayerController* From, APawn* Hero);

	void NotifyRefused(APlayerController* PC, const TCHAR* Code) const;
	void NotifySessionState(const FSession& Session) const;
	void CancelSession(int32 SessionIndex, const TCHAR* Reason);
	void FinishTrade(int32 Id, bool bSaved);
	void CommitSession(int32 SessionIndex);

	void OnClientInvited(const FBSNetArgs& Args);
	void OnClientState(const FBSNetArgs& Args);
	void OnClientRefused(const FBSNetArgs& Args);
	void OnClientDone(const FBSNetArgs& Args);
	void OnClientCancelled(const FBSNetArgs& Args);

	TArray<FInvite> Invites;
	TArray<FSession> Sessions;
	int32 NextTradeId = 1;
	FBSP2PTradeView ClientView;
	float EffectiveReachCm = TradeReachCm;
	float EffectiveBreakCm = TradeBreakCm;
	double EffectiveTimeoutSeconds = TradeTimeoutSeconds;
	bool bAddonConfigured = false;
};
