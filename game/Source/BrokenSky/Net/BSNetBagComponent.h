#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Net/Serialization/FastArraySerializer.h"
#include "BSItemTypes.h"
#include "BSNetBagComponent.generated.h"

class AController;
class UBSInventoryComponent;
class UBSNetBagComponent;

/** One visible equipped piece replicated to other clients via FFastArraySerializer delta compression. */
USTRUCT()
struct FBSNetShownGearItem : public FFastArraySerializerItem
{
	GENERATED_BODY()

	UPROPERTY()
	uint8 Slot = 0;

	UPROPERTY()
	FName ItemId;

	void PreReplicatedRemove(const struct FBSNetShownGearList& InArraySerializer);
	void PostReplicatedAdd(const struct FBSNetShownGearList& InArraySerializer);
	void PostReplicatedChange(const struct FBSNetShownGearList& InArraySerializer);
};

/** Delta-replicated visible gear list sent to nearby clients (COND_SkipOwner). */
USTRUCT()
struct FBSNetShownGearList : public FFastArraySerializer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FBSNetShownGearItem> Items;

	UPROPERTY(NotReplicated)
	TWeakObjectPtr<UBSNetBagComponent> Owner;

	bool SetFromArray(const TArray<FName>& List);
	void ToArray(TArray<FName>& Out) const;

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FBSNetShownGearItem, FBSNetShownGearList>(Items, DeltaParms, *this);
	}
};

template<>
struct TStructOpsTypeTraits<FBSNetShownGearList> : public TStructOpsTypeTraitsBase2<FBSNetShownGearList>
{
	enum { WithNetDeltaSerializer = true };
};

/** One occupied bag slot replicated to the hero's own client via FFastArraySerializer delta compression (Mission M8). */
USTRUCT()
struct FBSNetBagSlotItem : public FFastArraySerializerItem
{
	GENERATED_BODY()

	UPROPERTY()
	uint16 Slot = 0;

	UPROPERTY()
	FName ItemId;

	UPROPERTY()
	int32 Count = 0;

	void PreReplicatedRemove(const struct FBSNetBagSlotList& InArraySerializer);
	void PostReplicatedAdd(const struct FBSNetBagSlotList& InArraySerializer);
	void PostReplicatedChange(const struct FBSNetBagSlotList& InArraySerializer);
};

/** Delta-replicated bag contents sent only to the owning client (COND_OwnerOnly, Mission M8). */
USTRUCT()
struct FBSNetBagSlotList : public FFastArraySerializer
{
	GENERATED_BODY()

	UPROPERTY()
	TArray<FBSNetBagSlotItem> Items;

	UPROPERTY(NotReplicated)
	TWeakObjectPtr<UBSNetBagComponent> Owner;

	bool SetFromArray(const TArray<FBSBagSlot>& List);
	void ToArray(int32 TotalSlots, TArray<FBSBagSlot>& Out) const;

	bool NetDeltaSerialize(FNetDeltaSerializeInfo& DeltaParms)
	{
		return FFastArraySerializer::FastArrayDeltaSerialize<FBSNetBagSlotItem, FBSNetBagSlotList>(Items, DeltaParms, *this);
	}
};

template<>
struct TStructOpsTypeTraits<FBSNetBagSlotList> : public TStructOpsTypeTraitsBase2<FBSNetBagSlotList>
{
	enum { WithNetDeltaSerializer = true };
};

/** One wait of an item's use (by its group or its own id): the seconds left when the server read the bag, and its
 *  whole length. (Seconds left, not the server's clock: a client that has just joined does not know that clock yet.) */
USTRUCT()
struct FBSNetBagCooldown
{
	GENERATED_BODY()

	UPROPERTY()
	FName Key;

	UPROPERTY()
	float Left = 0.f;

	UPROPERTY()
	float Total = 0.f;
};

/** What only the hero's own player sees of his bag: every slot, what waits for room, the purse, what he wears, the
 *  waits of his things, and which of his requests the server has dealt with. */
USTRUCT()
struct FBSNetBagState
{
	GENERATED_BODY()

	/** Total bag capacity (the occupied slots travel separately via FFastArraySerializer in BagSlots). */
	UPROPERTY()
	int32 SlotCount = 0;

	/** What waits for room, oldest first. */
	UPROPERTY()
	TArray<FBSBagSlot> Waiting;

	UPROPERTY()
	int32 Money = 0;

	/** By EBSEquipSlot; none: nothing worn there. */
	UPROPERTY()
	TArray<FName> Worn;

	UPROPERTY()
	TArray<FBSNetBagCooldown> Cooldowns;

	/** The last of his requests for the bag, a trade or a lesson that the server has dealt with (its number). */
	UPROPERTY()
	int32 Done = 0;

	/** Counts the server's changes: a word about a change (an item came, was used, a sale) is shown once the state that
	 *  has the change is here. */
	UPROPERTY()
	int32 Version = 0;

	/** The state goes as one piece, every part of it whenever any part changes, so a client never holds one version's
	 *  Version with another's slots or purse. (Sent member by member, a lost packet's members come again later, and a
	 *  later state's could come before them.) */
	bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess);
};

template<>
struct TStructOpsTypeTraits<FBSNetBagState> : public TStructOpsTypeTraitsBase2<FBSNetBagState>
{
	enum { WithNetSerializer = true };
};

/** How a player arranged his action bar (online, piece W): twelve places, in each a skill, a thing of his bag, or nothing.
 *  Not custom: the design's layout, which follows his skills by itself. */
USTRUCT()
struct FBSNetBar
{
	GENERATED_BODY()

	static constexpr int32 PlaceCount = 12;

	UPROPERTY()
	bool bCustom = false;

	/** By place; none: empty. */
	UPROPERTY()
	TArray<FName> Places;

	/** One bit a place: it holds a thing of his bag, not a skill. */
	UPROPERTY()
	int32 ItemBits = 0;

	FName Held(int32 Index) const { return Places.IsValidIndex(Index) ? Places[Index] : NAME_None; }
	bool IsItem(int32 Index) const { return (ItemBits & (1 << Index)) != 0; }
	void Put(int32 Index, FName Id, bool bItem)
	{
		if (Index >= 0 && Index < PlaceCount)
		{
			Places.SetNum(PlaceCount);
			Places[Index] = Id;
			ItemBits = bItem && !Id.IsNone() ? ItemBits | (1 << Index) : ItemBits & ~(1 << Index);
		}
	}
	bool operator==(const FBSNetBar& Other) const { return bCustom == Other.bCustom && Places == Other.Places && ItemBits == Other.ItemBits; }
};

/**
 * A hero's bag online (stage 3, part 2; task online-003). Part of every hero; in single player it does nothing.
 *
 * The server owns every hero's bag (UBSInventoryComponent, given by UBSItemSubsystem::GiveInventory when his unit is
 * ready): loot goes into it, and a player's requests (Net/BSNetBag.cpp) change it by the rules of single player. This
 * component sends what it holds: the whole bag to the hero's own player (FBSNetBagState), and what he wears that shows
 * to everyone else (the gear lane's list, IBSHeroPawn::ShowGearList).
 *
 * On the hero's own client his bag shows what the server holds (UBSInventoryComponent::ShowServerBag), and the words
 * of single changes (an item that came and why, one used, a sale, a refusal) are given to the bag's own events once the
 * state that has the change is here, so the windows see what they see in single player.
 */
UCLASS(ClassGroup = (BrokenSky))
class BROKENSKY_API UBSNetBagComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBSNetBagComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** The hero's bag part, if he has one. */
	static UBSNetBagComponent* Of(const AActor* Hero);

	// ---------------------------------------------------------------- the server

	/** Whose requests the numbers are: another controller that takes the hero numbers from 0 again. Called before a
	 *  request's number is read, and every tick. */
	void NoteController();
	/** A request of his (its number) has been dealt with: the state says so with its next change. */
	void NoteDone(int32 Number);
	/** The last number dealt with; a request must carry a higher one. */
	int32 GetDone() const { return DoneOnServer; }
	/** A request of his was refused: his client is told why (EBSItemResult), with the request's kind and number. */
	void Refuse(FName Kind, int32 Number, EBSItemResult Result);
	/** A trade was made for him (UBSItemSubsystem::OnTraded): his client hears of it with the state that has it. */
	void NoteTraded(FName NpcId, FName ItemId, int32 Count, int32 Silver, bool bBought);
	/** A trainer undid his level 6 choice (UBSItemSubsystem::OnChoiceUndone): his client hears of it the same way.
	 *  AskNumber: the number of his request that asked for it (his client keeps what his hero showed then under it). If
	 *  his unit's own state cannot be sent now (UBSNetUnitComponent::ReadOwnStateNow says -1), the word waits here and
	 *  goes when a state of his is sent whole (TickComponent): it never names a revision that does not show the undo. */
	void NoteUndone(FName NpcId, int32 Silver, int32 AskNumber);

	/** Is the hero's bag there and watched (BindServer)? */
	bool HasBound() const { return Bound.IsValid(); }

	// On a realm server (piece W, Items/BSItemRealm.cpp): how his player arranged his action bar, kept for his record. The
	// bar is the interface's: the server only holds it, and nothing of the rules reads it.
	/** His record has been read into him (or begun): the bar it holds goes to his client, and from here on each change of what
	 *  he carries asks for his record to be written. */
	void TakeRecord(const FBSNetBar& InBar);
	const FBSNetBar& GetBar() const { return Bar; }
	/** His client says how the bar is now (the request bar.set). False before his record is read: no game asks then. */
	bool SetBar(const FBSNetBar& InBar);

	/** Server: has his record been read into this body (or begun, for a new hero)? */
	bool IsRecordRead() const { return bRecordRead; }

	// ---------------------------------------------------------------- the hero's own client

	/** His player changed his action bar: the server is told, where it keeps it (TakeRecord). Nothing in single player, nor on
	 *  a server that keeps no heroes. */
	static void TellBar(const UWorld* World, const FBSNetBar& InBar);
	/** What the interface does with the bar of his record: set by the interface (UI/BSUIActionBar.cpp). False: no interface is
	 *  there yet, and it is asked again. */
	static TFunction<bool(UWorld* World, const FBSNetBar& InBar)> ShowBar;

	/** How far above the last number it dealt with the server takes a request's number. */
	static constexpr int32 AskAhead = 1000;

	/** The next number for a request of his: above his own last and the server's (a number the server took from
	 *  elsewhere is never sent again). 0 when it would be more than AskAhead above what the server has dealt with (so
	 *  many of his requests wait for its answer): the request is not sent, and no number is used twice. (The numbers
	 *  start from 0 again for each player who takes the hero; one player's 2,147,483,647th request is not sent.)
	 *  The wait always ends: the server deals with every number it gets, also of a request its limit dropped (FBSNetBag,
	 *  bag.over_limit), and requests are sent reliably. */
	int32 NextAsk()
	{
		const int64 DoneShown = FMath::Max<int64>(Bag.Done, 0);
		const int64 Next = FMath::Max<int64>(Asked, DoneShown) + 1;
		if (Next > DoneShown + AskAhead || Next >= MAX_int32)
		{
			return 0;
		}
		Asked = static_cast<int32>(Next);
		return Asked;
	}
	/** Whether his bag shows a state the server sent (before it, nothing is asked). */
	bool HasShownState() const { return ShownVersion > 0; }
	/** Whether his unit's own state has been shown too (UBSNetUnitComponent::HasShownOwnState); false for a pawn with no
	 *  unit part (the judge's seventeenth read: nothing is asked for a hero whose lessons cannot be shown). */
	bool HasShownUnitState() const;
	/** The state's Done: what the server has dealt with of his requests. */
	int32 GetDoneShown() const { return Bag.Done; }
	/** His client asks a trainer to undo his level 6 choice (the request of this number): what his hero shows taught of
	 *  a way now is kept under that number, so that the line said when the server has done it can show those talents
	 *  gone (GiveUndone; the judge's fifth read). The server's word of the undo names the request and takes its record;
	 *  a refusal of that request drops it; and a record of an older request than one answered is dropped too (the
	 *  server deals with his requests in their order). The judge's sixth read. */
	void NoteUndoAsked(int32 Number);
	/** His client: does a use of what lies in this slot wait for the server's answer? Until it comes his window still
	 *  shows the thing unused, so a second press would ask for a second one (piece EE, the action bar: a key pressed twice
	 *  uses one). It ends with the state that has the answer, which also shows the new count and the waiting time. */
	bool WaitsForUse(int32 Slot, FName Holds) const;
	void NoteUseAsked(int32 Number, int32 Slot, FName Holds);

	/** For the tests' snapshots (BSNetSee): "key=value" words. What everyone sees him wear (gear) on every machine; his
	 *  bag (silver, slots, bag, waiting, worn, bagdone: the last request dealt with) where it is known, the server and
	 *  his own client, and na on the others. */
	FString DescribeState() const;

private:
	UFUNCTION()
	void OnRep_Bag();

	UFUNCTION()
	void OnRep_BagSlots();

	/** Called by FBSNetBagSlotList FastArray callbacks whenever any occupied bag slot changes. */
	void NotifyBagSlotsChanged();
	friend struct FBSNetBagSlotItem;

	UFUNCTION()
	void OnRep_Shown();

	/** Called by FBSNetShownGearList FastArray callbacks whenever any visible slot is added, changed, or removed. */
	void NotifyShownChanged();
	friend struct FBSNetShownGearItem;

	// The words of single changes, to his client only. Each carries the version of the state that has the change.
	UFUNCTION(Client, Reliable)
	void ClientAdded(FName ItemId, int32 Count, int32 Slot, uint8 Why, int32 AtVersion);

	UFUNCTION(Client, Reliable)
	void ClientRemoved(FName ItemId, int32 Count, int32 AtVersion);

	UFUNCTION(Client, Reliable)
	void ClientFull(FName ItemId, int32 Waiting, int32 AtVersion);

	UFUNCTION(Client, Reliable)
	void ClientUsed(FName ItemId, int32 Slot, int32 AtVersion);

	UFUNCTION(Client, Reliable)
	void ClientTraded(FName NpcId, FName ItemId, int32 Count, int32 Silver, bool bBought, int32 AtVersion);

	UFUNCTION(Client, Reliable)
	void ClientUndone(FName NpcId, int32 Silver, int32 AtVersion, int32 UnitRevision, int32 AskNumber);

	UFUNCTION(Client, Reliable)
	void ClientRefused(FName Kind, int32 Number, uint8 Result, int32 AtVersion);

	/** The bar of his record, once, after it was read. */
	UFUNCTION(Client, Reliable)
	void ClientBar(const FBSNetBar& InBar);

	// The server hears of the bag's changes.
	UFUNCTION()
	void HandleChanged();
	UFUNCTION()
	void HandleAdded(FName ItemId, int32 Count, int32 Slot, EBSItemWhy Why);
	UFUNCTION()
	void HandleRemoved(FName ItemId, int32 Count);
	UFUNCTION()
	void HandleFull(FName ItemId, int32 Waiting);
	UFUNCTION()
	void HandleMoney(int32 Silver, int32 Change);
	UFUNCTION()
	void HandleWorn(EBSEquipSlot Slot, FName ItemId, FName Before);
	UFUNCTION()
	void HandleUsed(FName ItemId, int32 Slot);

	UBSInventoryComponent* GetInventory() const;
	/** The server: bind to the hero's bag once it is there. */
	void BindServer();
	/** The server: read the bag into the state (and the shown list), one version on. */
	void ReadBag();
	/** The version the next state will have: a word about a change made now is shown with it. */
	int32 NextVersion() const { return Bag.Version + 1; }
	/** His client: show the state in his bag, then the words it has caught up with. */
	void ShowBag();
	void GiveWords();
	void Word(int32 AtVersion, TFunction<void(UBSInventoryComponent&)>&& Give);
	/** Another's client: dress the hero in the shown list. */
	void ShowGear();

	UPROPERTY(ReplicatedUsing = OnRep_Bag)
	FBSNetBagState Bag;

	/** Occupied bag slots delta-replicated to the owning client only (COND_OwnerOnly, Mission M8). */
	UPROPERTY(ReplicatedUsing = OnRep_BagSlots)
	FBSNetBagSlotList BagSlots;

	/** What everyone else sees him wear (UBSInventoryComponent::GetShownList), delta-replicated per slot. */
	UPROPERTY(ReplicatedUsing = OnRep_Shown)
	FBSNetShownGearList Shown;

	/** The server: his record is to be written when what he carries, his level, his lessons or his bar changed. */
	void WatchRecord();
	bool bRecordRead = false;
	uint32 RecordSign = 0;
	TArray<FName> TaughtRead;   // (kept between the looks: one that finds nothing new allocates nothing)
	/** The server: his bar as his record or his client had it last. His client: the one that came, shown when his bag and his
	 *  lessons are (a skill that comes after it would pass for one just learned). */
	FBSNetBar Bar;
	bool bBarDue = false;
	bool bBarCame = false;

	TWeakObjectPtr<UBSInventoryComponent> Bound;
	bool bDirty = false;
	int32 DoneOnServer = 0;
	/** The server: whose requests DoneOnServer counts. Another controller that takes the hero numbers from 0 again (as
	 *  UBSNetUnitComponent's do); the same one that lets him go and takes him back goes on. */
	TWeakObjectPtr<AController> NumbersOf;

	/** His client. */
	int32 Asked = 0;
	/** The state's Done as it last came: when it goes down, the server numbers from 0 again (another player took the
	 *  hero, NoteController) and Asked follows it. */
	int32 DoneCame = 0;
	mutable TWeakObjectPtr<const class UBSNetUnitComponent> UnitPart;
	bool bBagDue = false;
	bool bShownDue = false;
	/** Another's client (piece MM): may he be dressed in this frame? Not while what he wears is still being loaded
	 *  (UBSWornComponent::LoadAhead), nor when others took this frame's time for it already. */
	bool MayDressNow();
	static constexpr double DressFrameSeconds = 0.004;
	static double DressedSeconds;
	bool bDressedOnce = false;
	int32 DressLooks = 0;
	bool bHiddenUntilDressed = false;
	double LookedFirstAt = 0.0;
	static constexpr double HideMostSeconds = 1.0;
	struct FWord
	{
		int32 AtVersion = 0;
		TFunction<void(UBSInventoryComponent&)> Give;
	};
	TArray<FWord> Words;
	/** His client: a trainer's undo the server has done, said to the window once his hero shows what came of it: his
	 *  unit's own state (it comes apart from the bag's) of the revision the server's word names, or a later one. If
	 *  that has not come by Latest, his client asks for it again, once; if it still has not come by the new Latest,
	 *  the line is not said (GiveUndone). */
	struct FUndone
	{
		FName Npc;
		int32 Silver = 0;
		int32 Revision = 0;
		double Latest = 0.0;
		bool bAskedAgain = false;
		/** The talents of a way his hero showed taught when he asked for the undo (NoteUndoAsked); none: not known
		 *  (bRecorded false: this client kept no record of that request), or he showed none then. */
		TArray<FName> TalentsBefore;
		bool bRecorded = false;
	};
	TArray<FUndone> UndoneDue;
	/** His client: the talents of a way his hero showed taught when he asked for an undo, by the request's number,
	 *  until the server's answer to that request takes or drops them (TakeUndoAsked). At most MostUndoAsked. */
	TMap<int32, TArray<FName>> UndoAsked;
	/** His client: the uses the server has not answered yet (NoteUseAsked; one of a slot and thing at a time). */
	struct FUseAsked
	{
		int32 Number = 0;
		int32 Slot = INDEX_NONE;
		FName Holds;
		double At = 0.0;
	};
	TArray<FUseAsked> UsesAsked;
	/** The answer always comes on a line that lives. Should one never come (the hero changed hands), the slot is free again then. */
	static constexpr double UseWaitMostSeconds = 10.0;
	static constexpr int32 MostUndoAsked = 8;
	/** The record of the request of this number (bFound says whether there was one), taken out; bOlderToo: and every
	 *  record of an older request is dropped (the server's word of an undo: his requests are done in their order). */
	TArray<FName> TakeUndoAsked(int32 Number, bool& bFound, bool bOlderToo);
	/** The server: undos done whose word waits for a state of his unit that can be sent (NoteUndone). */
	struct FUndoneWaiting
	{
		FName Npc;
		int32 Silver = 0;
		int32 Asked = 0;
		/** The player who asked: the word is his, and goes to nobody else (a hero another player plays by then). */
		TWeakObjectPtr<AController> For;
	};
	/** Whether a unit has a way chosen, or any talent of a way: what the trainer's undo takes away. */
	static bool HoldsWay(const class UBSCombatComponent* Unit);
	TArray<FUndoneWaiting> UndoneWaiting;
	/** No more of them than this wait: the oldest's word is given up (his bag's state has its silver all the same). */
	static constexpr int32 MostUndoneWaiting = 8;
	void GiveUndone();
	/** The state's version shown in his bag. */
	int32 ShownVersion = 0;
	/** When the state came (this machine's clock): its waits count down from then, also if his bag shows it later. */
	double BagCameAt = 0.0;
	/** More words than this waiting for their state: the oldest is dropped (a word is a message: the state shows the
	 *  bag). Far above what the sender makes: at most AskAhead requests wait for their answers. */
	static constexpr int32 WordsMost = 4 * AskAhead;
};
