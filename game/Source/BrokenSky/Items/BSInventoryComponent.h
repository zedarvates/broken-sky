#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "BSItemTypes.h"
#include "BSInventoryComponent.generated.h"

class ABSHeroCharacter;
class FJsonObject;
class UBSCombatComponent;
struct FBSGearBonus;
class UBSItemSubsystem;

/**
 * What a hero owns: a bag of slots and stacks, a purse of silver, and what he wears and wields. The player's hero
 * gets one from UBSItemSubsystem beside his combat component; what a creature drops for him goes into it, and what
 * is in his hands decides how hard he hits and what his body carries. The contract other lanes build against is
 * agents/reports/INVENTORY.md.
 *
 * Nothing is lost to a full bag: what does not fit waits outside the slots and goes in when there is room.
 */
UCLASS(ClassGroup = "BrokenSky", meta = (BlueprintSpawnableComponent))
class BROKENSKY_API UBSInventoryComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBSInventoryComponent();

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	/** So many empty slots, an empty purse, the class's own pieces worn. Called once by the subsystem. */
	void Setup(UBSItemSubsystem* InItems);

	// ------------------------------------------------------------------ reading

	UFUNCTION(BlueprintPure, Category = "Bag")
	int32 GetSlotCount() const { return Slots.Num(); }

	/** Every slot in order, always GetSlotCount() long; an empty one has no id. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	void GetSlots(TArray<FBSBagSlot>& OutSlots) const { OutSlots = Slots; }

	const TArray<FBSBagSlot>& ReadSlots() const { return Slots; }

	UFUNCTION(BlueprintPure, Category = "Bag")
	int32 GetUsedSlots() const;

	/** One item's row of the design; false if there is no such item. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	bool GetItemSpec(FName ItemId, FBSItemSpec& OutSpec) const;

	/** Silver, the design's one currency. */
	UFUNCTION(BlueprintPure, Category = "Bag")
	int32 GetMoney() const { return Money; }

	UFUNCTION(BlueprintPure, Category = "Bag")
	bool CanAfford(int32 Silver) const { return Money >= Silver; }

	/** How many of an item he has: in the slots and waiting for room. What he wears is not counted. */
	UFUNCTION(BlueprintPure, Category = "Bag")
	int32 CountOf(FName ItemId) const;

	/** How many more of an item would go into the slots now (onto its stacks and into empty slots). */
	UFUNCTION(BlueprintPure, Category = "Bag")
	int32 RoomFor(FName ItemId) const;

	/** How many things wait for room, all kinds together. */
	UFUNCTION(BlueprintPure, Category = "Bag")
	int32 GetWaitingCount() const;

	/** What waits for room, oldest first. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	void GetWaiting(TArray<FBSBagSlot>& OutWaiting) const;

	/** What is worn in a slot; none: nothing. */
	UFUNCTION(BlueprintPure, Category = "Bag")
	FName GetWorn(EBSEquipSlot Slot) const;

	bool IsWearing(FName ItemId) const { return !ItemId.IsNone() && Worn.Contains(ItemId); }

	/** The nine slots in the enum's order, each with what is worn there. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	void GetWornPieces(TArray<FBSWornPiece>& OutPieces) const;

	/**
	 * What others see him wear: the item id in each place (index = EBSEquipSlot), none where nothing shows (the trinket
	 * never does). The list the server sends to the other players (wiki tech-online, the gear lane's shape); a hero is
	 * dressed from it with IBSHeroPawn::ShowGearList.
	 */
	void GetShownList(TArray<FName>& OutIds) const;

	/** Seconds until an item can be used again, and the length of that wait; 0 when it can. */
	UFUNCTION(BlueprintPure, Category = "Bag")
	float GetUseCooldownLeft(FName ItemId) const;

	UFUNCTION(BlueprintPure, Category = "Bag")
	float GetUseCooldownTotal(FName ItemId) const;

	/** Could the thing in this slot be used now: Done, or the reason why not. Changes nothing. */
	UFUNCTION(BlueprintPure, Category = "Bag")
	EBSItemResult CanUseSlot(int32 Slot) const;

	/** The factor on his blows and heals from what is in his main hand. */
	UFUNCTION(BlueprintPure, Category = "Bag")
	float GetWeaponPower() const;

	/** The factor a weapon gives in the main hand (its own power, else its tier's); null: empty hands. */
	static float WeaponPowerOf(const FBSItemSpec* Weapon);

	// ------------------------------------------------------------------ what worn things add (design/items.md)

	/** Everything he wears now, summed. */
	FBSGearTotals GetGearTotals() const;

	/** The same as if this item were worn in its own slot in place of what is there: for a tooltip's "what changes". */
	FBSGearTotals GetGearTotalsWith(FName ItemId) const;

	/** The same with one slot empty: what taking a piece off would leave. */
	FBSGearTotals GetGearTotalsWithout(EBSEquipSlot Slot) const;

	/** The part of the totals combat applies. */
	static FBSGearBonus BonusOf(const FBSGearTotals& Totals);

	/** May he put this item on now: Done, or NotWearable, WrongClass, Dead. */
	EBSItemResult CanWearItem(FName ItemId) const;

	/**
	 * A new hero's own choice of basic armour (the New Hero window's four rows; online, the server's checked copy of
	 * the new hero's request): each piece that a new hero may choose (UBSItemSubsystem::IsBasicPiece) is worn in its
	 * place, instead of what is there. A place the list does not name, or names with anything else, keeps what it
	 * has (the class's default, WearStartArmour). Only the four armour places are ever written. Returns how many
	 * places changed. For a hero who has just been made: it gives no item to the bag and takes none.
	 */
	int32 WearStartChoice(const TArray<FName>& Pieces);
	/**
	 * The title's stage only (UBSUISubsystem::UpdateTitleBody): the saved hero's four armour places put back as they
	 * were before the hero being made stood in his body, in the order chest, hands, legs, feet; any piece, or none.
	 * Gives no item to the bag and takes none (Continue reads the saved bag again). Returns how many places changed.
	 */
	int32 PutBackWorn(const TArray<FName>& FourPlaces);
	/**
	 * The body shows the bag again: what is in the hands (Refit) and, in each place that has a look, what is worn, after a
	 * look lent to the body for a moment (the New Hero stage's sets, hero-screen-001: IBSHeroPawn::ShowGearList). The bag
	 * itself is not touched. Returns how many worn places the body changed; INDEX_NONE when the hero has no worn part (the
	 * hands are still set from the bag).
	 */
	int32 ShowBagOnBody();
	/**
	 * What a save's section "combat" (WriteSave) says its hero wears in the four armour places, in the order chest,
	 * hands, legs, feet; None where bare. False for a save that has not had its class's start armour (one from before
	 * the swap of the heroes, or one whose kit was never given): reading it gives him that set (ReadSave).
	 */
	static bool ReadSavedArmour(const FJsonObject& Section, TArray<FName>& OutFour);

	/** The classes that may wear it: its own class, or for the other hand the classes that carry something there; empty: every class. */
	void GetWearClasses(FName ItemId, TArray<FName>& OutClasses) const;

	/** What using it does for him now, in the numbers UseSlot applies; false for what is not used (worn things, loot). */
	bool GetUseFacts(FName ItemId, FBSItemUseFacts& OutFacts) const;

	/** What a weapon does in his hand, with the rest of what he wears; false for what is no weapon or has no class with skills. */
	bool GetWeaponFacts(FName ItemId, FBSItemWeaponFacts& OutFacts) const;

	/** What his blows do now, with what is in his hand (or empty hands), as a class's first skill: the worn side of a weapon's
	 *  comparison (weapons-002). ClassId none: his own class. False when the class has no first skill with damage. */
	bool GetWornWeaponFacts(FName ClassId, FBSItemWeaponFacts& OutFacts) const;

	/** The percent a worn trinket gives of an effect kind (jump_height, camera_distance); 0: none worn. */
	UFUNCTION(BlueprintPure, Category = "Bag")
	float GetWornEffect(FName EffectKind) const;

	/** The hero's own jump speed and camera distance, before a worn trinket changed them (0: not read yet). */
	float GetBaseJump() const { return BaseJump; }
	float GetBaseCameraDistance() const { return BaseCameraDistance; }

	/** Words for the interface's red line. */
	UFUNCTION(BlueprintPure, Category = "Bag")
	static FString ResultText(EBSItemResult Result);

	static const TCHAR* SlotWord(EBSEquipSlot Slot);
	static EBSEquipSlot SlotFromWord(const FString& Word);

	// ------------------------------------------------------------------ changing

	/**
	 * Put Count of an item in: onto stacks of it first, then into empty slots. Returns how many did not go into the
	 * slots now: they wait and go in when there is room. An id the design has not is refused (all of Count comes back).
	 */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	int32 AddItem(FName ItemId, int32 Count, EBSItemWhy Why = EBSItemWhy::Other);

	/** Take Count of an item out: the waiting ones first, then from the last slots. Returns how many were taken. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	int32 RemoveItem(FName ItemId, int32 Count);

	/** Take Count out of one slot (thrown away). False if the slot holds fewer. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	bool RemoveFromSlot(int32 Slot, int32 Count);

	/** A drag from one slot to another: the same item stacks (what does not fit stays), anything else swaps. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	bool MoveSlot(int32 From, int32 To);

	/** The right click: food and potions are used, what can be worn is put on, the pack is opened, a toy or the whistle only fires OnItemUsed. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	EBSItemResult UseSlot(int32 Slot);

	/** Put on what is in a bag slot; what was worn there comes back into that slot. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	EBSItemResult EquipFromSlot(int32 Slot);

	/** Take a worn piece off into a bag slot (-1: the first empty one). BagFull if there is none; the slot named must be empty. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	EBSItemResult Unequip(EBSEquipSlot Slot, int32 ToBagSlot = -1);

	/** Silver in (a reward, a sale) or out (negative: a purchase). False, and nothing changes, if the purse holds too little. */
	UFUNCTION(BlueprintCallable, Category = "Bag")
	bool AddMoney(int32 Change);

	// ------------------------------------------------------------------ events

	/** Any slot, the waiting queue or the number of slots changed: the window redraws. */
	UPROPERTY(BlueprintAssignable, Category = "Bag")
	FBSBagChanged OnBagChanged;

	/** So many of an item went into the slots; Slot is where the last of them went. An unequip does not fire it. */
	UPROPERTY(BlueprintAssignable, Category = "Bag")
	FBSBagItemAdded OnItemAdded;

	/** Used up, sold, handed in, thrown away. */
	UPROPERTY(BlueprintAssignable, Category = "Bag")
	FBSBagItemRemoved OnItemRemoved;

	/** So many of an item did not fit and now wait for room. */
	UPROPERTY(BlueprintAssignable, Category = "Bag")
	FBSBagFull OnBagFull;

	UPROPERTY(BlueprintAssignable, Category = "Bag")
	FBSBagMoneyChanged OnMoneyChanged;

	/** A piece was put on, taken off or swapped. */
	UPROPERTY(BlueprintAssignable, Category = "Bag")
	FBSBagWornChanged OnWornChanged;

	/** An item was used (after its effect began): for a sound, for a toy's or the whistle's own effect. */
	UPROPERTY(BlueprintAssignable, Category = "Bag")
	FBSBagItemUsed OnItemUsed;

	// ------------------------------------------------------------------ the save (the section "combat" writes and reads through these)

	/** Everything of the hero that is combat's and the inventory's to keep, as JSON fields (INVENTORY.md has the shape). */
	void WriteSave(FJsonObject& Out) const;

	/** Put it back, silently. Every field may be missing or wrong. */
	void ReadSave(const FJsonObject& In);

	/** What a new hero starts with: an empty bag, no silver, his class's pieces worn, no experience, whole. */
	void ResetState();

	/** As for a save being read, show a prepared bag once, without a toast for every piece in it. */
	void PrepareRecordingBag(TFunctionRef<void()> Fill);

	/** F1 rehearsal only. Keep the equipped outfit. Refuse a whole group before adding a partial set. */
	int32 RecordingBagCapacity() const;
	bool FillRecordingBag(TConstArrayView<FName> Gear);

	/** The first bag slot that holds an item, or -1 (tests name items, not slots). */
	int32 FindSlotOf(FName ItemId) const;

	// ------------------------------------------------------------------ online (Net/BSNetBag.cpp, task online-003)

	/** What his bag asks of the server on a client joined to one: a drag (A from, B to), a use (A slot), putting on (A
	 *  slot), taking off (A place, B to slot), throwing away (A slot, B count); and through UBSItemSubsystem a purchase
	 *  (A count, the person, the item), a sale (A slot, B count, the person), a lesson (the person, the skill; none:
	 *  all he can teach now) and the undoing of his level 6 choice (the person, the way his window shows as chosen).
	 *  Holds and HoldsB: what his window shows in slot A (or worn at place A) and in slot B when he asks; the server does
	 *  nothing if its bag holds something else there by then (a change of its own came first). */
	enum class EAsk : uint8 { Move, Use, Equip, Unequip, Drop, Buy, Sell, Learn, Undo };
	struct FAsk
	{
		EAsk Ask = EAsk::Move;
		int32 A = 0;
		int32 B = 0;
		FName Npc;
		FName Thing;
		FName Holds;
		FName HoldsB;
	};

	/**
	 * Set by the network code. On a client joined to a server, what the player's own bag is asked to do goes to the
	 * server, which does it by these same rules for his bag there, and the bag here shows what the server sends back
	 * (ShowServerBag). Unset in single player.
	 */
	static TFunction<bool(UBSInventoryComponent& Bag, const FAsk& Ask)> AskServer;
	/** Set with AskServer: whether this bag's requests can go to the server now (the player's own on a joined client,
	 *  once his bag has come from the server). */
	static TFunction<bool(const UBSInventoryComponent& Bag)> AsksServerFor;
	/** Whether this bag only shows the server's: every bag on a client joined to a server, from the moment it is made
	 *  (before his machine knows the hero is his). It then takes no loot, mends nobody and changes nothing by itself
	 *  (adding, removing and paying refuse; a new class sets no pieces); only ShowServerBag changes it, and what the
	 *  player does with it is asked of the server (AsksServer) or, until it can be, not done (Busy). */
	bool IsMirror() const;
	/** Whether what the player does with this bag is asked of the server now (IsMirror and AsksServerFor). */
	bool AsksServer() const { return IsMirror() && AsksServerFor && AsksServerFor(*this); }
	/** A mirror that cannot ask yet (the server's state has not come): what the player does with it is Busy, said
	 *  before anything it shows is looked at (it shows nothing of the server's yet, so "empty" would be a guess). */
	bool IsMirrorNotReady() const { return IsMirror() && !AsksServer(); }
	/** Send an ask (AsksServer must be true): false if it was not sent (too many of his requests wait for an answer). */
	bool Ask(const FAsk& What) { return AskServer && AskServer(*this, What); }
	/** What a change the player asks for on a mirror comes to: asked (Done), or not done (Busy). */
	EBSItemResult AskOrBusy(const FAsk& What) { return AsksServer() && Ask(What) ? EBSItemResult::Done : EBSItemResult::Busy; }

	/** Online, his client: the bag as the server has it. What changed in the purse and in the worn pieces is told by
	 *  their events, and the window redraws; a single change's own word (an item came, one was used) comes from the
	 *  network code. */
	void ShowServerBag(const TArray<FBSBagSlot>& InSlots, const TArray<FBSBagSlot>& InWaiting, int32 InMoney, const TArray<FName>& InWorn, const TMap<FName, FVector2D>& InCooldowns);

	/** The waits of his things: seconds left and the wait's length, by item or group. */
	const TMap<FName, FVector2D>& ReadCooldowns() const { return Cooldowns; }
	/** The same put back from a hero's record on a realm server (BSItemRealm.cpp), after ReadSave, which clears them. */
	void RestoreCooldowns(const TMap<FName, FVector2D>& InWaits) { Cooldowns = InWaits; }

	/** The bag, the purse, the worn pieces and the power, as lines for the log. */
	void Describe(TArray<FString>& OutLines) const;

private:
	/** A class's first skill as it lands with these totals (GetWeaponFacts and GetWornWeaponFacts). */
	bool WeaponFactsWith(FName ClassId, const FBSGearTotals& Totals, FBSItemWeaponFacts& OutFacts) const;

	UFUNCTION()
	void HandleLoot(UBSCombatComponent* Unit, FName ItemId, int32 Count);

	/** Combat made the hero anew (a class chosen, a level set): his hands hold his class's own pieces if the class changed. */
	void HandleHeroSetup();

	const FBSItemSpec* Find(FName ItemId) const;
	UBSCombatComponent* GetCombat() const;

	/** Put Count into the slots; returns what did not fit. OutSlot is where the last went. */
	int32 PlaceInSlots(const FBSItemSpec& Spec, int32 Count, int32& OutSlot);

	/** Whatever waits goes into the slots as far as there is room now. */
	void DeliverWaiting();

	/** May he wear this item in its slot: Done, or NotWearable, WrongClass. */
	EBSItemResult CanWear(const FBSItemSpec& Spec) const;

	/** CanWear's class rule alone: the item is made for his class or for any, and a thing for the other hand only for a
	 *  class that carries something there. Asked by itself where a hero who lies dead must still be answered (a save
	 *  is read: CanWear says Dead before it looks at the class). */
	bool ClassMayWear(const FBSItemSpec& Spec) const;

	/** His hands as the class's gear row has them (the main hand's item, the shield); none where the class has none. */
	void StartingPieces(FName ClassId, FName& OutMain, FName& OutOff) const;

	/** The class's start armour (items.json start_for, design/armour.md) put on where nothing is worn yet. Returns how many. */
	int32 WearStartArmour(FName ClassId);

	/** The body shows what is in the hands, combat hits with it, a trinket's effect is on or off. */
	void Refit();

	void SetWorn(EBSEquipSlot Slot, FName ItemId);
	void Changed(const TCHAR* Why);

	struct FWaiting
	{
		FName ItemId;
		int32 Count = 0;
		EBSItemWhy Why = EBSItemWhy::Other;
	};

	UPROPERTY()
	TArray<FBSBagSlot> Slots;
	// Stages both validated slot arrays before publishing any inventory notifications.
	friend class UBSP2PTradeSubsystem;

	UPROPERTY()
	TObjectPtr<UBSItemSubsystem> Items;

	TArray<FWaiting> Waiting;
	int32 Money = 0;

	/** By EBSEquipSlot; index 0 (None) is never used. */
	TArray<FName> Worn;

	/** Seconds left and the length of the wait, by item id. */
	TMap<FName, FVector2D> Cooldowns;

	/** Food at work: so much health a second for so long, while out of combat. */
	FName MendingItem;
	float MendPerSecond = 0.f;
	float MendLeft = 0.f;

	/** The class his hands were last fitted for. */
	FName KitClass;

	/** He has had his class's start armour: a new hero when his kit was given, a hero from before the swap of the heroes
	 *  when his save was read (armour-swap-light-001). Written into his save as "start_armour" and read back from it. */
	bool bStartArmour = false;

	/** True while a save is read or the state is reset: no "something happened" event, no request to save. */
	bool bQuiet = false;
	bool bDelivering = false;
	bool bBound = false;

	/** The stats of the things in these places, summed. */
	FBSGearTotals TotalsOf(const TArray<FName>& Pieces) const;

	/** Whose wait an item's use starts and asks: its group's (medicine), or its own. */
	static FName CooldownKey(const FBSItemSpec& Spec);

	/** The hero's own numbers before a trinket changed them. */
	float BaseJump = 0.f;
	float JumpGiven = 0.f;

	/** The speed he leaves the ground at, from his own and a worn trinket's higher jump (on foot; a mount sets its own). */
	void FitJump();
	float BaseCameraDistance = 0.f;
	TSet<FName> SaidNoMesh;
	FDelegateHandle SetupHandle;
};
