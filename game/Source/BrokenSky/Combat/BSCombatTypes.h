#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "BSCombatTypes.generated.h"

/** A read-only snapshot. An active server flag without its clock has zero seconds, never a fake countdown. */
struct FBSCombatStatusView
{
	FName Kind;
	FName SkillId;
	FName Icon;
	FString Name;
	FString Does;
	float SecondsLeft = 0.f;
	float SecondsTotal = 0.f;
	int32 Points = 0;
	bool bHarmful = false;
	bool bBlessing = false;
	FLinearColor Colour = FLinearColor::White;
};

class UBSCombatComponent;

/**
 * The ground a body covers, seen from above: a line along the way it faces (its spine) with a radius round it.
 * A hero's is a circle (a line of no length); a boar's reaches from its tail to its tusks. Two bodies share a
 * place when the gap between their footprints is under zero.
 */
struct FBSFootprint
{
	FVector2D Start = FVector2D::ZeroVector;
	FVector2D End = FVector2D::ZeroVector;
	float Radius = 40.f;

	static FBSFootprint Circle(const FVector& Centre, float InRadius)
	{
		FBSFootprint Print;
		Print.Start = Print.End = FVector2D(Centre.X, Centre.Y);
		Print.Radius = InRadius;
		return Print;
	}

	/** A body that faces YawDegrees and reaches Front cm ahead of its middle, Back behind it and HalfWidth to each side. */
	static FBSFootprint Long(const FVector& Centre, float YawDegrees, float Front, float Back, float HalfWidth)
	{
		FBSFootprint Print;
		Print.Radius = FMath::Min3(HalfWidth, Front, Back);
		const float Yaw = FMath::DegreesToRadians(YawDegrees);
		const FVector2D Ahead(FMath::Cos(Yaw), FMath::Sin(Yaw));
		const FVector2D Middle(Centre.X, Centre.Y);
		Print.Start = Middle - Ahead * (Back - Print.Radius);
		Print.End = Middle + Ahead * (Front - Print.Radius);
		return Print;
	}

	/**
	 * From A's edge to B's: under zero when they overlap, by that much. OutAway is the way A must go to be
	 * further from B (zero when one lies exactly on the other).
	 */
	static float Gap(const FBSFootprint& A, const FBSFootprint& B, FVector2D* OutAway = nullptr)
	{
		FVector OnA;
		FVector OnB;
		FMath::SegmentDistToSegmentSafe(FVector(A.Start, 0.0), FVector(A.End, 0.0), FVector(B.Start, 0.0), FVector(B.End, 0.0), OnA, OnB);
		const FVector2D Off(OnA.X - OnB.X, OnA.Y - OnB.Y);
		const double Apart = Off.Size();
		if (OutAway)
		{
			*OutAway = Apart > 0.5 ? Off / Apart : ((A.Start + A.End) - (B.Start + B.End)).GetSafeNormal();
		}
		return static_cast<float>(Apart) - A.Radius - B.Radius;
	}
};

/** Whose side a unit is on. Heroes (the player and AI players) and creatures are hostile to each other. */
UENUM(BlueprintType)
enum class EBSFaction : uint8
{
	Heroes,
	Creatures,
	/** Takes no side: nobody's enemy until struck (a passive beast), never attacks first. */
	Neutral
};

/** What a skill is aimed at, as design/classes.json names it. */
UENUM(BlueprintType)
enum class EBSSkillTarget : uint8
{
	Enemy,
	Self,
	SelfArea,
	Cone,
	Ground,
	AllyOrSelf,
	/** A strip in front of the unit, Range long and LineWidth wide: every enemy whose body touches it (Shard Lance; the design's word "line"). */
	Line
};

/** What a skill does in mixed aiming when the player's hero has no target chosen and none is found (design/skill_trees.json, aim.with_no_target). */
UENUM(BlueprintType)
enum class EBSNoTarget : uint8
{
	/** Refused with "no target", as in classic aiming. */
	Refuse,
	/** A blow with no cast time: the clip plays and the blow lands on the nearest enemy in the arc at its hit moment, or on nobody. */
	FreeSwing,
	/** Done along the facing with nobody struck (a dash), or at a point ahead (a circle). */
	Ahead,
	/** Done on the hero (a heal, a ward). */
	OnSelf,
	/** Laid at the hero's feet (a circle). */
	OwnFeet,
	/** The skill never asks for a target. */
	NoneNeeded
};

/** Why a skill did not start, for the interface's red line of text. */
UENUM(BlueprintType)
enum class EBSSkillResult : uint8
{
	Started,
	NoSuchSkill,
	NotLearned,
	Dead,
	Stunned,
	Busy,
	OnCooldown,
	NoTarget,
	WrongTarget,
	TargetDead,
	OutOfRange,
	TooClose,
	NotFacing,
	Moving,
	/** The design has it; this stage of the code does not yet. */
	NotBuiltYet,
	/** Solid world (the ground, rock, a wall, a house) stands between the player's hero and the target of a ranged skill. */
	NotInSight,
	DisabledByRule
};

/**
 * What a hero's worn things add to his numbers, summed over everything he wears (the inventory sets it:
 * UBSCombatComponent::SetGearBonus). Percents are whole percents (3: three in a hundred); a loss is negative,
 * but for DamageTakenPercent, which is a loss when it is above 0. The stats and what they cost: design/items.md.
 */
struct FBSGearBonus
{
	/** Points of health on top of the class's and the level's. */
	float Health = 0.f;
	/** Percent of his greatest health, after the points. */
	float HealthPercent = 0.f;
	/** Percent on the damage of everything he does. */
	float DamagePercent = 0.f;
	/** Percent on every heal he gives. */
	float HealingPercent = 0.f;
	/** One point: a hundredth less of the damage he takes. */
	float Armour = 0.f;
	/** Percent more of the damage he takes: armour's opposite, carried by things that trade it for something. */
	float DamageTakenPercent = 0.f;
	/** Points added to the chance of a critical hit, in percent. */
	float CritPercent = 0.f;
	/** Percent on the experience of the creatures he kills (a quest's reward is not changed). */
	float ExperiencePercent = 0.f;
	/** Percent on a quest's experience when he hands it in (an accessory's effect, acc-001). */
	float QuestExperiencePercent = 0.f;
	/** Percent of his greatest health back when he kills a creature (an accessory's effect, acc-001). */
	float KillHealPercent = 0.f;
};

/**
 * What the blessings of the rune stones do to a hero now (runes-001; UBSRuneSubsystem sets it with
 * UBSCombatComponent::SetBlessingScale): each a factor, 1 for none. Kept apart from his gear's bonus, so that an item's
 * tooltip still tells what the item does, and a blessing what the blessing does.
 */
struct FBSBlessingScale
{
	/** On his greatest health, after his gear's (and rounded again). */
	float Health = 1.f;
	/** On the damage of everything he does. */
	float Damage = 1.f;
	/** On the heals and wards he gives (the Dreamer's Draught doubles them with his damage; dreamer-001). */
	float Heal = 1.f;
	/** On the damage he takes from creatures of TakenKind (a creature kind of design/creatures.json: "beast"). */
	float Taken = 1.f;
	FName TakenKind;
	/** On the experience of a kill and of a quest. */
	float Experience = 1.f;

	bool operator==(const FBSBlessingScale& Other) const
	{
		return Health == Other.Health && Damage == Other.Damage && Heal == Other.Heal && Taken == Other.Taken && TakenKind == Other.TakenKind
			&& Experience == Other.Experience;
	}
	bool operator!=(const FBSBlessingScale& Other) const { return !(*this == Other); }
};

/** One skill of a class, or a creature's attack, as the data gives it. Distances in cm, times in seconds. */
USTRUCT(BlueprintType)
struct FBSSkillSpec
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	FName Id;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	FString Name;

	/** The kind of its damage, a word of the design (slashing, blunt, piercing, rune, stone, light); none: it does none. No rule hangs on it yet: it is told in the tooltips. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	FString DamageKind;

	/** The action bar's slot, 1 to 10. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	int32 Slot = 1;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	int32 LearnedAtLevel = 1;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	EBSSkillTarget Target = EBSSkillTarget::Enemy;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float Range = 250.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float MinRange = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float CastTime = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float Cooldown = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float DamageMin = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float DamageMax = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float HealMin = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float HealMax = 0.f;

	/** How many times the damage lands (the skirmisher's two cuts). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	int32 Hits = 1;

	/** Between two of its blows, where they are more than one and not a channel's; 0: a flurry's 0.18 s. (A creature's
	 *  attack whose clip has two blows, the demon's two chops, demon-001: the clip's hit2_s less its hit_s.) */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float HitGapSeconds = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float StunSeconds = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float RootSeconds = 0.f;

	/** Share of its speed the target keeps, for SlowSeconds; 0 is no slow. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float Slow = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float SlowSeconds = 0.f;

	/** A self skill that makes the unit take this share of damage for BuffSeconds; 0 is none. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float DamageTakenMultiplier = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float BuffSeconds = 0.f;

	/** Above 0 the hit travels as a projectile at this speed and lands when it arrives. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float ProjectileSpeed = 0.f;

	/** The one-shot clip played when it starts: Attack1H, Attack2H, Shoot, Cast, Channel. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	FName Clip;

	/** The clip that goes on through its cast, its hit moment the cast's end (Drawn Shot: ShootHeld, the bow held at the full
	 *  draw). None: Clip, begun late. A use with no cast (a talent's, after Leap Back) plays Clip. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	FName CastClip;

	/** The tooltip's sentence. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	FString Does;

	/** False for a skill whose special part (a charge, a cone, a patch of ground) this stage does not do. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	bool bBuilt = true;

	/** Seconds from the start of the skill's clip to its blow, where the unit's own clips say (a creature's bite). Negative: not said. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float HitSeconds = -1.f;

	/** An area: round the target for a skill aimed at an enemy (Falling Shard), round the unit for SelfArea, the circle of a Ground skill. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float Radius = 0.f;

	/** A cone in front of the unit, this wide in all, as far as Range; at most MaxTargets are hit. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float ConeDegrees = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	int32 MaxTargets = 0;

	/** Whoever it hits is thrown this far from the unit. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float Knockback = 0.f;

	/** A shell that soaks up this much damage for BuffSeconds. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float Absorb = 0.f;

	/** The unit moves itself this far along its facing (negative: backwards). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float MoveDistance = 0.f;

	/** It runs to its target and the blow lands on arrival (a skill with a least range). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	bool bCharge = false;

	/** It dashes through its target and stops behind it. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	bool bDashThrough = false;

	/** Its hits land one after another during the cast, and stop if the cast is broken. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	bool bChannel = false;

	/** Time spent preparing before a channel's repeated hits begin. Included in CastTime. */
	float LeadIn = 0.f;

	/** A Ground skill: every second, this much health to friends and this much damage to enemies inside the circle, for BuffSeconds. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float HealPerSecond = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float DamagePerSecond = 0.f;

	// ---- the skill trees' additions (design/skill_trees.md, task skills-001)

	/** Added to the chance of a critical hit of this skill's blows, 0 to 1 (Clean Line, Keen Edges). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float CritChanceAdd = 0.f;

	/** A Line skill: how wide its strip is, edge to edge. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float LineWidth = 0.f;

	/** Where its blow falls (Falling Shard with Scattered Chips) a circle of Radius burns this much a second for LingerSeconds. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float LingerDamagePerSecond = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float LingerSeconds = 0.f;

	/** What it holds takes this many times the damage until the hold ends (Cracking Hold: 1.2); 0 is none. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float TargetDamageTakenMultiplier = 0.f;

	/** The unit that uses it takes this share of the damage for SelfGuardSeconds, whatever it is aimed at (Gone Already). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float SelfDamageTakenMultiplier = 0.f;

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float SelfGuardSeconds = 0.f;

	/** A shell (Absorb): when it breaks or runs out its wearer is healed this much, grown with the level (Last Glow). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float HealAtEnd = 0.f;

	/** A move that is there at once, not a run (Rune Step, Long Stride). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	bool bArrivesAtOnce = false;

	// ---- the racial abilities' own (task skills-001)

	/** A heal of this share of the unit's greatest health, on top of HealMin/HealMax (Shrug It Off). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float HealShareOfMax = 0.f;

	/** A shell that soaks up this share of the unit's greatest health for BuffSeconds (Mud Coat). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float AbsorbShareOfMax = 0.f;

	/** For BuffSeconds everything the unit does hurts this many times as much (Sharp Hour: 1.1); 0 is none. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float DamageDoneMultiplier = 0.f;

	/** It frees the unit of a hold and a slow that are on it (Long Stride, Shrug It Off). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	bool bFreesHolds = false;

	/** A racial ability, not a skill of the class: the trainer does not teach it, every hero of the race knows it from level 1. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	bool bRacial = false;

	/** The rank the hero holds (1 for the class's own numbers, 2 after the trainer's rank). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	int32 Rank = 1;

	/** Mixed aiming: what it does with no target chosen and none found (task skills-001). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	EBSNoTarget NoTarget = EBSNoTarget::Refuse;
};

/**
 * Mixed aiming (task skills-001): the aim the player's side worked out for one use of a skill, kept from its start to
 * its release. Classic aiming, AI players, the party and creatures never give one.
 */
struct FBSSkillAim
{
	/** A friend under the pointer for a heal (when no friend is chosen); the foe a fan or a line turns to. */
	TWeakObjectPtr<UBSCombatComponent> Unit;
	/** A circle's middle on the ground: the mouse's ground point, or a point ahead. */
	bool bHasPoint = false;
	FVector Point = FVector::ZeroVector;
	/** No enemy found for a blow: it swings anyway and lands on the nearest enemy in its arc at the hit moment. */
	bool bFreeSwing = false;
	/** No enemy found for a dash: it goes along the facing and cuts nobody. */
	bool bAhead = false;
};

/** A class of heroes, from design/classes.json. */
struct FBSClassSpec
{
	FName Id;
	FString Name;
	FString Weapon;
	float HealthBonus = 0.f;
	TArray<FBSSkillSpec> Skills;
};

/** Where a node of a skill tree stands for one hero (the trainer's window shows it). */
UENUM(BlueprintType)
enum class EBSNodeState : uint8
{
	Known,
	CanLearn,
	LevelTooLow,
	/** A node it needs (a skill, the branch's choice) is not held yet. */
	NeedsFirst,
	/** The other side of the level 6 choice was chosen: closed until the trainer undoes the choice. */
	OtherBranch,
	NoSuchNode
};

/** What a node of a skill tree is (design/skill_trees.json, "kind"). */
enum class EBSTreeNodeKind : uint8
{
	/** A button on the action bar: slot 5 or 6. */
	Skill,
	/** New numbers for a skill the hero has. */
	Rank,
	/** Changes skills he has, arms one skill by another (empower) or changes the hero. */
	Talent
};

/** One talent's change to one skill: the fields it names, by the design's words, with their new numbers. */
struct FBSSkillChange
{
	FName SkillId;
	TSharedPtr<FJsonObject> Set;
};

/** A talent that makes one skill strengthen the next use of another within some seconds (design: "empower"). */
struct FBSEmpowerRule
{
	FName After;
	FName Next;
	float WithinSeconds = 4.f;
	/** The armed use's cast time; below 0 it keeps its own. */
	float CastTime = -1.f;
	float DamageMultiplier = 1.f;
};

/** A node of a class's tree, from design/skill_trees.json: got by level from the class trainer for silver. */
struct FBSTreeNode
{
	FName Id;
	FString Name;
	FString Does;
	EBSTreeNodeKind Kind = EBSTreeNodeKind::Skill;
	int32 Level = 1;
	int32 CostSilver = 0;
	/** Nodes (or class skills) the hero must hold first. */
	TArray<FName> Requires;
	/** "a" or "b" for a branch's two talents, none for everyone's. */
	FName Branch;
	/** The level 6 choice it is one side of (ch_knight_6), none otherwise. */
	FName Choice;
	/** A node of the class's own four (the design lists them too): nothing to teach or to change. */
	bool bInGame = false;
	/** A skill node: the skill (slot 5 or 6). A rank: its skill (Of) and the numbers that replace the skill's (Set). */
	FBSSkillSpec Skill;
	FName Of;
	TSharedPtr<FJsonObject> Set;
	TArray<FBSSkillChange> Changes;
	TArray<FBSEmpowerRule> Empowers;
	/** A talent that changes the hero: a share more of his greatest health (Iron Patience: 0.1). */
	float HealthBonusAdd = 0.f;
};

/** A class's tree: its two branches and its nodes in the design's order. */
struct FBSSkillTree
{
	FName ClassId;
	/** "a" and "b", with their names (the Wall, the Charge). */
	TArray<TPair<FName, FString>> Branches;
	TArray<FBSTreeNode> Nodes;
	/** What the trainer asks to undo the level 6 choice. */
	int32 BranchChangeSilver = 10;

	const FBSTreeNode* FindNode(FName Id) const { return Nodes.FindByPredicate([Id](const FBSTreeNode& Node) { return Node.Id == Id; }); }
	FString BranchName(FName Branch) const
	{
		const TPair<FName, FString>* Found = Branches.FindByPredicate([Branch](const TPair<FName, FString>& Pair) { return Pair.Key == Branch; });
		return Found ? Found->Value : Branch.ToString();
	}
};

/**
 * A race's own part (task skills-001, design/races.json): the same for every class of the race. A racial ability is a
 * button with its own cooldown from level 1; a trait is a passive of a few per cent. A trait's numbers are each 0 when
 * the race has none of it.
 */
struct FBSRaceSpec
{
	FName Id;
	/** As a player reads it: "Light Elf", "War Pig"; and the plural, "War Pigs". */
	FString Name;
	FString Plural;
	/** Offered at the New Hero stage (the War Pigs are not, until their body is in the game). */
	bool bPlayable = true;
	FBSSkillSpec Ability;
	FName TraitId;
	FString TraitName;
	FString TraitDoes;
	/** Points added to the chance of a critical hit, as a share (0.02: two in a hundred). */
	float TraitCritChance = 0.f;
	/** Stuns, holds and slows on him last this share less (0.15). */
	float TraitHoldsShorter = 0.f;
	/** Heals on him are this share larger (0.05). */
	float TraitHealingTaken = 0.f;
	/** This share more greatest health (0.03). */
	float TraitHealth = 0.f;
	/** He takes this share less damage (0.02). */
	float TraitDamageTakenLess = 0.f;
	/** Out of a fight his health comes back this share faster (0.5: half again as fast). */
	float TraitRegen = 0.f;
};

/** One thing a creature may leave behind. The item "silver" is coin: it goes into the killer's purse (wolf-001). */
struct FBSDropSpec
{
	FName Item;
	float Chance = 1.f;
	int32 CountMin = 1;
	int32 CountMax = 1;
};

/** Where a creature kind lives: a camp of the design, a centre and a radius in world centimetres. */
struct FBSCreatureCamp
{
	FName Place;
	FVector Centre = FVector::ZeroVector;
	float Radius = 1000.f;
	int32 Count = 1;
	/** The camp's own level (the spawn's "level"); 0: the kind's (wolf-001: a pack of the far meadows is older). */
	int32 Level = 0;
};

/** How a creature treats heroes, as design/creatures.json names it. */
enum class EBSCreatureBehaviour : uint8
{
	/** Ignores heroes; fights back if struck. */
	Passive,
	/** Runs away (this stage: stands, like a passive one). */
	Skittish,
	/** Warns at its warn radius, attacks at its aggro radius or when crowded. */
	Territorial,
	/** Attacks at its aggro radius. */
	Hostile
};

/** A spawn has a single rank. Its modifiers replace the ordinary ones. */
enum class EBSCreatureRank : uint8 { Normal, Veteran, Elite, Champion, Rare, Boss, WorldBoss };
enum class EBSCreatureStat : uint8 { Health, Damage, Experience, Loot };

/** A creature kind, from design/creatures.json. */
struct FBSCreatureSpec
{
	FName Id;
	FString Name;
	FName Kind;
	EBSCreatureBehaviour Behaviour = EBSCreatureBehaviour::Passive;
	int32 Level = 1;
	float Health = 50.f;
	float WalkSpeed = 150.f;
	float RunSpeed = 600.f;
	float AggroRadius = 0.f;
	float WarnRadius = 0.f;
	float Leash = 3500.f;
	float RespawnSeconds = 60.f;
	int32 Experience = 0;
	bool bAttackable = true;
	/** The design's "attackable_by_creatures" (the Lost Lamb): the kinds of UBSCombatSettings::PreyHunters go for it as they go for a hero. */
	bool bPrey = false;
	bool bHasAttack = false;
	/** The design's "group" is a herd: struck, the whole camp runs; now and then the whole camp gallops a loop. */
	bool bHerd = false;
	/** It lifts its head at a rider this near ("watch_radius_cm"; 0: the settings' WatchRadius for a passive kind). */
	float WatchRadius = 0.f;
	/** A timid kind runs from anyone this near ("flee_radius_cm"). */
	float FleeRadius = 0.f;
	/** One that strikes from afar steps back between its shots no further than this from where it lives ("back_room_cm"; 0: the settings' RangedBackRoom). */
	float BackRoom = 0.f;
	/** The design's "group" is a flock: it shuffles away from a mount. */
	bool bFlock = false;
	/** The kind it trots after (the design's group "follows the nearest <name>"). */
	FName Follows;
	/** The design's "group" is pairs: two live beside each other, and one that fights calls the other. */
	bool bPairs = false;
	/** The design's "ambush": it lies where it lives and does not stroll. */
	bool bAmbush = false;
	/** The design's "named": one of its kind, with a name of its own. It never waits its turn at a hero. */
	bool bNamed = false;
	EBSCreatureRank Rank = EBSCreatureRank::Normal;
	float RuleScale(const UObject* Context, EBSCreatureStat Stat) const;
	/** The design's group "pack" (the Grey Wolf): when one of a camp fights, the others of its camp come too, and those
	 *  that do not bite circle the fight (UBSCombatSettings::CircleSpeed) instead of standing at their place. */
	bool bPack = false;
	/** The design's "spares_prey" (the Grey Wolf): its blows never take prey (the Lost Lamb) below
	 *  UBSCombatSettings::PreySliver of its health. The wolves cannot kill the lamb. */
	bool bSparesPrey = false;
	/** The design's "howls": now and then, while the sun stands low, it howls and the rest of its pack answer. */
	bool bHowls = false;
	/** The design's "per_level": what each level of a camp above (or below) the kind's own adds to its health, to both
	 *  ends of its bite and to its experience. */
	float HealthPerLevel = 0.f;
	float DamagePerLevel = 0.f;
	float ExperiencePerLevel = 0.f;
	/** Its attack's abilities, by id (design/creatures.json: attack.abilities). */
	TArray<FName> Abilities;
	/** Its attack as a skill in slot 1: range, damage, the interval as the cooldown. */
	FBSSkillSpec Attack;
	TArray<FBSDropSpec> Drops;
	TArray<FBSCreatureCamp> Camps;

	/** This kind at another level (a camp's own, a quest's): its health, its bite and its experience changed by the
	 *  per-level numbers for each level between. The same kind for a level of 0 or its own. */
	FBSCreatureSpec AtLevel(int32 NewLevel) const
	{
		FBSCreatureSpec Out = *this;
		if (NewLevel <= 0 || NewLevel == Level)
		{
			return Out;
		}
		const float Steps = static_cast<float>(NewLevel - Level);
		Out.Level = NewLevel;
		Out.Health = FMath::Max(FMath::RoundToFloat(Health + HealthPerLevel * Steps), 1.f);
		Out.Attack.DamageMin = FMath::Max(FMath::RoundToFloat(Attack.DamageMin + DamagePerLevel * Steps), 1.f);
		Out.Attack.DamageMax = FMath::Max(FMath::RoundToFloat(Attack.DamageMax + DamagePerLevel * Steps), Out.Attack.DamageMin);
		Out.Experience = FMath::Max(FMath::RoundToInt32(static_cast<float>(Experience) + ExperiencePerLevel * Steps), 0);
		return Out;
	}
};

/** One of the creatures' abilities, from the "abilities" of design/creatures.json. */
struct FBSAbilitySpec
{
	FName Id;
	FString Name;
	/** How long the creature shows what is coming before it does it. */
	float TellSeconds = 0.8f;
};

/** How one of the creatures' abilities strikes. */
UENUM()
enum class EBSAbilityKind : uint8
{
	/** It goes in a straight line it cannot leave and strikes whoever is in it (the Tusk Rush, the Lunge). */
	Rush,
	/** It turns its shoulder to its target and strikes everyone in an arc behind and beside it (the Tail Sweep). */
	Sweep,
	/** It throws something at where its target stands when the tell ends (the Ember Spit). */
	Spit,
	/** It strikes everyone within a ring round it (the Stone Stamp, the Shoulder Flare). */
	Ring,
	/** It stands as it faces and strikes everyone in an arc in front of it (the Pick Swing, the Sledge Swing). */
	Swing,
	/** It calls others of its camp, who come and fight its target beside it (Call the Crew). */
	Call
};

/**
 * How one of the design's abilities (design/creatures.json, "abilities") is played: the design gives its name, its
 * tell and a sentence; what the sentence means in numbers is a row here (UBSCombatSettings::CreatureAbilities).
 * The tell's clip and its moments come from the body's own clips (mount_clips.json: go_s, hit_s, fire_s).
 */
USTRUCT()
struct FBSCreatureAbilityRow
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	FName Id;

	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	EBSAbilityKind Kind = EBSAbilityKind::Rush;

	/** Rush: how long its line is. Sweep, Ring: how far from its middle it strikes. Spit: how far the thing flies. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", Units = "cm"))
	float Reach = 800.f;

	/** Its bite times this to whoever it strikes. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0"))
	float DamageFactor = 1.5f;

	/** From one beginning of it to the next. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", Units = "s"))
	float Cooldown = 10.f;

	/** It begins only with its target between these two distances (body to body). */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", Units = "cm"))
	float MinDistance = 0.f;

	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", Units = "cm"))
	float MaxDistance = 300.f;

	/** Not before the fight is this old. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", Units = "s"))
	float FirstAfter = 0.f;

	/** The clip that shows it, by the design's name in the body's creature_clips ("charge_tell", "tail sweep", "spit", "stamp", "flare"). */
	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	FName TellClip;

	/** The clip's named time at which it strikes ("hit_s", "fire_s"); the tell ends at the clip's "go_s". */
	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	FName HitTime = TEXT("hit_s");

	/** With no clip: what its body shows through the tell ("Alert": crouched, head low). */
	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	FName TellStance = TEXT("Alert");

	/** With no clip: how long after the tell it strikes. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", Units = "s"))
	float HitDelay = 0.1f;

	/** It stands this long after it struck. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", Units = "s"))
	float RecoverSeconds = 0.5f;

	/** Rush: its run speed times this. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "1"))
	float SpeedFactor = 1.5f;

	/** Spit: how fast the thing flies. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "100", Units = "cm/s"))
	float ProjectileSpeed = 2000.f;

	/** Sweep: how wide the arc behind it is, and how far it turns its nose from its target through the tell. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", ClampMax = "360", Units = "deg"))
	float ArcDegrees = 180.f;

	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", ClampMax = "180", Units = "deg"))
	float TurnAway = 110.f;

	/** It begins only while its own health is under this share of the whole (the design's "at half health"); 0: at any health. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0", ClampMax = "1"))
	float HealthUnder = 0.f;

	/** Once it has been done to its end it is not done again in the same fight (a tell that was broken comes again after the cooldown). */
	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	bool bOnce = false;

	/** Call: the kinds that answer, how many of them at most (the nearest first), and of those how many go in and strike beside the caller whatever the turn rule says. They live within Reach of the caller. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	TArray<FName> Calls;

	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0"))
	int32 CallCount = 2;

	UPROPERTY(EditAnywhere, Config, Category = "Ability", meta = (ClampMin = "0"))
	int32 CallBiters = 1;

	/** A thing thrown (Spit) from this kind of body leaves it this high over its feet's middle, as a share of its half height (a snout: 0.4; a crossbow at the shoulder: 0.55). */
	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	float LaunchHeightShare = 0.4f;

	/** With a clip that has no go_s of its own (a person's swing or shot): the clip is begun late, so that its blow's moment is the ability's. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	bool bClipEndsWithBlow = false;

	/** Spit: the bone or socket of its body the thing leaves from, where the body has it (the demon's fireball leaves his
	 *  palm, demon-001); none: before its snout at LaunchHeightShare. */
	UPROPERTY(EditAnywhere, Config, Category = "Ability")
	FName LaunchSocket;

	FBSCreatureAbilityRow() {}
	FBSCreatureAbilityRow(const TCHAR* InId, EBSAbilityKind InKind, float InReach, float InFactor, float InCooldown, float InMin, float InMax, float InFirstAfter, const TCHAR* InClip, const TCHAR* InHitTime = TEXT("hit_s"), float InSpeedFactor = 1.5f)
		: Id(InId), Kind(InKind), Reach(InReach), DamageFactor(InFactor), Cooldown(InCooldown), MinDistance(InMin), MaxDistance(InMax), FirstAfter(InFirstAfter), TellClip(InClip), HitTime(InHitTime), SpeedFactor(InSpeedFactor)
	{
	}

	/** For a row written in code: the same row with one more thing said. */
	FBSCreatureAbilityRow WithArc(float InArcDegrees) const { FBSCreatureAbilityRow Row = *this; Row.ArcDegrees = InArcDegrees; return Row; }
	FBSCreatureAbilityRow WithLateClip(float InHitDelay, float InRecover) const { FBSCreatureAbilityRow Row = *this; Row.bClipEndsWithBlow = true; Row.HitDelay = InHitDelay; Row.RecoverSeconds = InRecover; Row.TellStance = NAME_None; return Row; }
	FBSCreatureAbilityRow WithFlight(float InSpeed, float InHeightShare) const { FBSCreatureAbilityRow Row = *this; Row.ProjectileSpeed = InSpeed; Row.LaunchHeightShare = InHeightShare; return Row; }
	FBSCreatureAbilityRow WithSocket(FName InSocket) const { FBSCreatureAbilityRow Row = *this; Row.LaunchSocket = InSocket; return Row; }
	/** It stands this long after the blow (the rest of a long clip: the demon's, demon-001). */
	FBSCreatureAbilityRow WithRecover(float InRecover) const { FBSCreatureAbilityRow Row = *this; Row.RecoverSeconds = InRecover; return Row; }
	FBSCreatureAbilityRow WithCall(float InHealthUnder, int32 InCount, int32 InBiters, std::initializer_list<FName> InKinds) const
	{
		FBSCreatureAbilityRow Row = *this;
		Row.HealthUnder = InHealthUnder;
		Row.bOnce = true;
		Row.CallCount = InCount;
		Row.CallBiters = InBiters;
		Row.Calls = InKinds;
		return Row;
	}
};

/** A skill on the action bar with what the interface needs to draw its button. */
USTRUCT(BlueprintType)
struct FBSSkillView
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	FBSSkillSpec Spec;

	/** Learned at the unit's level. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	bool bKnown = false;

	/** Seconds until it can be used again (its own cooldown or the global one, whichever is longer). */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float CooldownLeft = 0.f;

	/** The length of the cooldown that is running, for the sweep on the button. */
	UPROPERTY(BlueprintReadOnly, Category = "Skill")
	float CooldownTotal = 0.f;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBSCombatTargetChanged, UBSCombatComponent*, Unit, UBSCombatComponent*, NewTarget);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FBSCombatHealthChanged, UBSCombatComponent*, Unit, float, Health, float, MaxHealth, float, Change);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FBSCombatCastStarted, UBSCombatComponent*, Unit, FName, SkillId, float, Seconds);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FBSCombatCastEnded, UBSCombatComponent*, Unit, FName, SkillId, bool, bCompleted);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FiveParams(FBSCombatDamageDealt, UBSCombatComponent*, Source, UBSCombatComponent*, Target, float, Amount, FName, SkillId, bool, bKilled);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FBSCombatHealed, UBSCombatComponent*, Source, UBSCombatComponent*, Target, float, Amount, FName, SkillId);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBSCombatDied, UBSCombatComponent*, Unit, UBSCombatComponent*, Killer);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBSCombatRevived, UBSCombatComponent*, Unit);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FBSCombatSkillLearned, UBSCombatComponent*, Unit, FName, SkillId, int32, Slot);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FBSCombatExperienceGained, UBSCombatComponent*, Unit, int32, Amount, int32, Experience, int32, Level);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FBSCombatLootReceived, UBSCombatComponent*, Unit, FName, ItemId, int32, Count);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FBSCombatSkillRefused, UBSCombatComponent*, Unit, FName, SkillId, EBSSkillResult, Reason);

/** Why a blow did no harm. */
UENUM(BlueprintType)
enum class EBSMissKind : uint8
{
	/** It did not reach: the target was out of its line (a rush past a hero who stepped aside). */
	Miss,
	/** The target cannot be hurt now (a creature running home). */
	Evade
};

/** Every blow that lands, with what OnDamage does not say: whether it was a critical hit. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_SixParams(FBSCombatHit, UBSCombatComponent*, Source, UBSCombatComponent*, Target, float, Amount, FName, SkillId, bool, bKilled, bool, bCritical);
/** A circle laid on the ground for a time (Quiet Ground): for whoever draws it. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FiveParams(FBSCombatGroundEffect, UBSCombatComponent*, Source, FName, SkillId, FVector, Location, float, Radius, float, Seconds);
/** A blow that did no harm. */
DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FBSCombatMissed, UBSCombatComponent*, Source, UBSCombatComponent*, Target, FName, SkillId, EBSMissKind, Kind);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FBSCombatStateChanged, UBSCombatComponent*, Unit, bool, bInCombat);
