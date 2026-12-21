#pragma once

#include "CoreMinimal.h"
#include "BSItemTypes.generated.h"

/** Where a thing is worn or wielded. The design's "slot" words (hands, off hand, back ...), plus the hand a weapon goes in and the trinket. */
UENUM(BlueprintType)
enum class EBSEquipSlot : uint8
{
	None,
	MainHand,
	OffHand,
	Hands,
	Wrists,
	Back,
	Tabard,
	Neck,
	Belt,
	Trinket,
	/**
	 * Armour (3 Dec 2026; design/armour.md): one piece in each place, of any set. The character window shows these
	 * three once the design has an item worn there. There is no head place: no helmets or head-wear of any kind (design/armour.md; taken out with the swap, armour-swap-001). A save keeps a worn piece under its place's word, so
	 * the places after it kept their saves.
	 */
	/** The torso to just below the waist, with its sleeves. */
	Chest,
	/** The legs. */
	Legs,
	/** Boots. */
	Feet,
	/**
	 * A ring (task acc-001, 4 Dec 2026): an accessory, like the neck, the belt and the trinket, not drawn on the body. The
	 * character window shows it after the trinket.
	 */
	Ring,
	/** Not a slot: how many there are. New places go above this, never between: a worn component counts them. */
	Count UMETA(Hidden)
};

/**
 * What a worn thing adds to its wearer or takes from him, as the design's "stats" name it. The budget that says how
 * much a thing may carry is in design/items.md and is checked by design/check.py.
 */
UENUM(BlueprintType, meta=(ScriptName="BSItemStatKind"))
enum class EBSItemStat : uint8
{
	/** "health": points of greatest health. */
	Health,
	/** "health_pct": percent of greatest health. */
	HealthPercent,
	/** "damage_pct": percent on all damage dealt. */
	DamagePercent,
	/** "healing_pct": percent on all healing given. */
	HealingPercent,
	/** "armour": one point takes a hundredth off the damage taken. */
	Armour,
	/** "damage_taken_pct": percent more damage taken; always a loss. */
	DamageTakenPercent,
	/** "crit_pct": points of critical chance, in percent. */
	CritPercent,
	/** "speed_pct": percent on the run on foot. */
	SpeedPercent,
	/** "xp_pct": percent on the experience of kills. */
	ExperiencePercent,
	/** Not a stat: how many there are. */
	Count UMETA(Hidden)
};

/** One stat of a worn thing: which, and how much (a loss is negative; DamageTakenPercent is a loss above 0). */
USTRUCT(BlueprintType)
struct FBSItemStat
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Item")
	EBSItemStat Stat = EBSItemStat::Health;

	UPROPERTY(BlueprintReadOnly, Category = "Item")
	float Value = 0.f;

	/** True when it makes the wearer weaker. */
	bool IsLoss() const { return Stat == EBSItemStat::DamageTakenPercent ? Value > 0.f : Value < 0.f; }
};

/**
 * Everything a set of worn things adds, summed: the stats by EBSItemStat, the factor of the weapon in the main hand,
 * and the effects accessories have (a higher jump, a camera that pulls back further, more experience from quests, a
 * faster mount, health back on a kill). The inventory makes one for what is worn and one for "what if this were worn
 * instead"; the tooltip's comparison is the difference.
 */
struct FBSGearTotals
{
	float Stats[static_cast<int32>(EBSItemStat::Count)] = {};
	float WeaponPower = 1.f;
	float JumpPercent = 0.f;
	float CameraPercent = 0.f;
	/** "experience from quests +N%": a quest's experience, in percent (acc-001). */
	float QuestExperiencePercent = 0.f;
	/** "mounted speed +N%": the mount's top speed, in percent. */
	float MountSpeedPercent = 0.f;
	/** "health back on a kill +N%": a share of his greatest health back when he kills a creature, in percent. */
	float KillHealPercent = 0.f;

	float Of(EBSItemStat Stat) const { return Stats[static_cast<int32>(Stat)]; }
};

/** What using a thing does for this hero now, in the numbers the game will apply (UBSInventoryComponent::GetUseFacts). */
struct FBSItemUseFacts
{
	/** Health at once: the points, and the share of his greatest health they are (0 to 1). */
	float HealNow = 0.f;
	float HealNowShare = 0.f;
	/** Health over time: the share of his greatest health in all (1: all of it), the points that is, and over how long. */
	float HealOverShare = 0.f;
	float HealOver = 0.f;
	float HealOverSeconds = 0.f;
	/** Only out of combat; a fight that begins stops it. */
	bool bOutOfCombatOnly = false;
	/** The wait after a use, and whose it is: none for the thing's own, or a group every thing of the kind shares (medicine). */
	float Cooldown = 0.f;
	FName CooldownGroup;
	/** Seconds of that wait still to run now. */
	float CooldownLeft = 0.f;
	/** One of the stack is used up. */
	bool bConsumed = false;
	/** Slots it adds to the bag, once. */
	int32 BagSlots = 0;
	/** The bag was opened already: a second pack does nothing. */
	bool bBagAlreadyOpened = false;
	/** The blessings a use gives (an elixir's, FBSItemSpec::Blesses). */
	TArray<FName> Blesses;
};

/** What a weapon does in this hero's hand now (UBSInventoryComponent::GetWeaponFacts): his class's first skill with it. */
struct FBSItemWeaponFacts
{
	/** The class's first skill, the blow auto-attack repeats. */
	FName SkillId;
	FString SkillName;
	FString DamageKind;
	/** One blow of it, least and most, as the game rounds it; and how many blows one use lands (Twin Cut: 2). */
	float DamageMin = 0.f;
	float DamageMax = 0.f;
	int32 Hits = 1;
	/** Seconds between two uses when he only attacks. */
	float Interval = 0.f;
	/** The middle damage of a use over the interval. */
	float PerSecond = 0.f;
	/** The weapon's own factor on blows and heals (1: the plain weapon of the class). */
	float Power = 1.f;
};

/** Why an item came into the bag: the interface chooses its words by it. */
UENUM(BlueprintType)
enum class EBSItemWhy : uint8
{
	Other,
	Loot,
	Quest,
	Bought
};

/** What using, wearing, buying, selling and learning answer: Done, or why not. */
UENUM(BlueprintType)
enum class EBSItemResult : uint8
{
	Done,
	/** The slot is empty or there is no such slot. */
	Empty,
	NoSuchItem,
	/** Nothing happens when this is used. */
	NotUsable,
	OnCooldown,
	/** It works only out of combat. */
	InCombat,
	/** There is nothing to mend; the pack is open already. */
	NotNeeded,
	Dead,
	NotWearable,
	/** A weapon of another class; a shield for a class that carries none. */
	WrongClass,
	BagFull,
	TooPoor,
	/** This vendor does not sell it. */
	NotSold,
	/** No vendor takes it: a quest item, a thing without a price. */
	NotSellable,
	NotAVendor,
	NotATrainer,
	/** A trainer of another class. */
	OtherClass,
	LevelTooLow,
	AlreadyKnown,
	/** A node of the skill tree that waits for another first (a skill, the branch's choice). */
	NeedsFirst,
	/** The other side of the level 6 choice was chosen. */
	OtherBranch,
	/** Online: the server finds him too far from the person he trades with or learns from. */
	TooFar,
	/** Online: the slot no longer holds what his window showed there when he asked (a change of the server's came
	 *  first): nothing is done, and his window shows what is there now. */
	Changed,
	/** Online, his client: nothing can be asked yet (his bag has not come from the server) or now (too many of his
	 *  requests wait for the server's answer): nothing is done. Never sent by the server. */
	Busy
};

/** One item of the design (Content/BrokenSky/Data/items.json), and what the design leaves to the code. */
USTRUCT(BlueprintType)
struct FBSItemSpec
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FName Id;

	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FString Name;

	/** The design's kind: quest, loot, trophy, food, potion, supply, toy, weapon, armour, cosmetic, trinket, bag, mount_call, glider,
	 *  emblem (the guild emblem: never worn, never sold, kept). */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FName Kind;

	/**
	 * The bag keeps it: no trader takes it and a slot does not let it go (UBSInventoryComponent::RemoveFromSlot), on the server
	 * too. The quest gives it once and nothing else does, so one thrown away could not be had again.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	bool bKept = false;

	/** The tooltip's sentence. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FString Description;

	/** What it does, in the design's words (its "restores", "use" or "effect"); empty for most. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FString UseText;

	/** What a vendor asks, in silver (the design's vendor_price_silver); 0: no vendor sells it. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	int32 PriceSilver = 0;

	/** What a vendor gives for one; 0: he will not take it. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	int32 SellSilver = 0;

	/** How many lie in one slot: 1 for what is worn, the pack, the whistle and the glider, the settings' BagStack for the rest. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	int32 MaxStack = 1;

	/** By the tier (design/items.md, "Tiers"): common (none or 1), rare (2, magic), epic (3, unique), legendary (4 elite, 5 the
	 *  boss's); quest for a quest's thing. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FName Quality = TEXT("common");

	/** A picture of the interface's kit. The design names none: none, and the interface chooses by kind. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FName Icon;

	/** A right click does something with it (UseSlot): eaten, drunk, put on, opened, blown, played with. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	bool bUsable = false;

	/**
	 * quests-002 (the treasure map): pictures it shows when it is opened (the design's "pictures": textures of the game),
	 * in a window of their own; using it opens them and uses nothing up.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	TArray<FSoftObjectPath> Pictures;

	/** quests-002: the quest opening it starts, if the hero has not taken it yet (the design's "starts_quest"). */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FName StartsQuest;

	/** One of the stack is used up by using it. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	bool bConsumed = false;

	/** Where it is worn; None for what is not. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	EBSEquipSlot EquipSlot = EBSEquipSlot::None;

	/** The class a weapon is made for (the design's for_class); none for everyone. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FName ForClass;

	/** The classes whose new hero wears it from the start (the design's start_for: class ids, or "all"): the start armour
	 *  (design/armour.md). Empty for most; a start weapon comes from the class's +ClassGear= row instead. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	TArray<FName> StartFor;

	/** The set a piece of the armour belongs to (the design's "armour_set": Ord1 to Ord6, Med1 to Med5, Uni1 to Uni5,
	 *  design/armour_sets.json); none for the rest and for the cloaks. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FName ArmourSet;

	/** A weapon's rarity step (the design's "tier"): 1 common, 2 magic, 3 unique, 4 elite, 5 the boss's (weapons-001); 0 for the
	 *  rest. It sets the weapon's power (UBSItemSettings) and the colour of its name. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	int32 Tier = 0;

	/** A weapon's own power (the design's "power", weapons-002): the factor on every skill of the hero who wields it, from its
	 *  rarity, its level and its damage step (design/items.md, "A weapon's own damage"). 0: its tier's (UBSItemSettings). */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	float WeaponPower = 0.f;

	/** A worn thing's level (the design's "level"): what its stats are paid from. Not a level a hero needs to put it on (an open design question, design/items.md "Item level"). */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	int32 Level = 1;

	/** A weapon's hand, the design's "hand": one_hand or two_hands; none for what is no weapon. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	FName Hand;

	/** What it adds and takes while worn (the design's "stats"), in the design's order. */
	UPROPERTY(BlueprintReadOnly, Category = "Item")
	TArray<FBSItemStat> Stats;

	/** The wait it shares with every thing of its kind (medicine for potions); none: its wait is its own. */
	UPROPERTY(BlueprintReadOnly, Category = "Item|Use")
	FName CooldownGroup;

	// ---- what using it does, read out of the design's "restores" sentence

	/** Health given at once ("40 health"). */
	UPROPERTY(BlueprintReadOnly, Category = "Item|Use")
	float HealNow = 0.f;

	/** His health comes back evenly over this long ("health over 10 s"); 0: not at all. */
	UPROPERTY(BlueprintReadOnly, Category = "Item|Use")
	float HealOverSeconds = 0.f;

	/** It cannot be used again for this long ("60 s cooldown"). */
	UPROPERTY(BlueprintReadOnly, Category = "Item|Use")
	float UseCooldown = 0.f;

	/** It can be used, and goes on working, only out of combat. */
	UPROPERTY(BlueprintReadOnly, Category = "Item|Use")
	bool bOutOfCombatOnly = false;

	/** An elixir's blessings (the design's "blesses": kinds of draughts.json, UBSRuneSubsystem::GrantBlessing), given at
	 *  each use where the rules run; each of the stack is one charge (the Dreamer's Draught, dreamer-001). */
	UPROPERTY(BlueprintReadOnly, Category = "Item|Use")
	TArray<FName> Blesses;

	/** Opened, the bag grows by this many slots (the Traveller's Pack: 28). */
	UPROPERTY(BlueprintReadOnly, Category = "Item|Use")
	int32 BagSlots = 0;

	/**
	 * An accessory's effect while worn, read out of the design's "effect": jump_height, camera_distance, quest_xp,
	 * mount_speed, kill_heal; none if it is not understood.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Item|Use")
	FName EffectKind;

	/** The effect's size in percent (10: a tenth more). */
	UPROPERTY(BlueprintReadOnly, Category = "Item|Use")
	float EffectPercent = 0.f;
};

/** One slot of the bag; an empty slot has no id and a count of 0. */
USTRUCT(BlueprintType)
struct FBSBagSlot
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Bag")
	FName ItemId;

	UPROPERTY(BlueprintReadOnly, Category = "Bag")
	int32 Count = 0;
};

/** One place on the hero and what is worn there; none: nothing. */
USTRUCT(BlueprintType)
struct FBSWornPiece
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Bag")
	EBSEquipSlot Slot = EBSEquipSlot::None;

	UPROPERTY(BlueprintReadOnly, Category = "Bag")
	FName ItemId;
};

/** One line of a vendor's window. */
USTRUCT(BlueprintType)
struct FBSVendorOffer
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Vendor")
	FName ItemId;

	UPROPERTY(BlueprintReadOnly, Category = "Vendor")
	int32 PriceSilver = 0;

	/** How many the player could buy now: what the purse pays for and the bag has room for, at most one stack. */
	UPROPERTY(BlueprintReadOnly, Category = "Vendor")
	int32 MaxBuy = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Vendor")
	bool bCanAfford = false;

	/** One more of it would go into the bag. */
	UPROPERTY(BlueprintReadOnly, Category = "Vendor")
	bool bFits = false;
};

UENUM(BlueprintType)
enum class EBSTrainState : uint8
{
	Known,
	CanLearn,
	LevelTooLow,
	/** A node of the tree that waits for another first: a skill he lacks, or the choice at level 6 for a branch's talent. */
	NeedsFirst,
	/** The other side of the level 6 choice: closed until the trainer undoes the choice. */
	OtherBranch
};

/**
 * One line of a trainer's window: a skill of the class, or a node of its tree (a skill of slot 5 or 6, a rank, a
 * talent; task skills-001), and whether he can teach it now.
 */
USTRUCT(BlueprintType)
struct FBSTrainerOffer
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	FName SkillId;

	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	FString Name;

	/** The tooltip's sentence. */
	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	FString Does;

	/** The action bar's slot, 1 to 6; 0 for a rank or a talent. */
	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	int32 Slot = 1;

	/** The level it is taught at. */
	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	int32 Level = 1;

	/** The class's own four are free; a node of the tree costs its silver (3 to 12). */
	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	int32 CostSilver = 0;

	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	EBSTrainState State = EBSTrainState::LevelTooLow;

	/** "skill", "rank" or "talent". */
	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	FName Kind = TEXT("skill");

	/** A branch's talent: its branch ("a", "b") and the branch's name (the Wall); none for everyone's nodes. */
	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	FName Branch;

	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	FString BranchName;

	/** One side of the level 6 choice: the two sides share this id and stand side by side in the window. */
	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	FName Choice;

	/** The skill whose icon it shows: its own, a rank's skill, the first skill a talent changes. */
	UPROPERTY(BlueprintReadOnly, Category = "Trainer")
	FName IconOf;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FBSBagChanged);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FBSBagItemAdded, FName, ItemId, int32, Count, int32, Slot, EBSItemWhy, Why);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBSBagItemRemoved, FName, ItemId, int32, Count);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBSBagFull, FName, ItemId, int32, Waiting);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBSBagMoneyChanged, int32, Silver, int32, Change);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FBSBagWornChanged, EBSEquipSlot, Slot, FName, ItemId, FName, Before);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBSBagItemUsed, FName, ItemId, int32, Slot);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FiveParams(FBSItemTraded, FName, NpcId, FName, ItemId, int32, Count, int32, Silver, bool, bBought);
/** A trainer undid the level 6 choice of the player's hero, for this much silver. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBSChoiceUndone, FName, NpcId, int32, Silver);
