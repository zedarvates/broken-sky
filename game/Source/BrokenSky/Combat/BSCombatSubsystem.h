#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSCombatData.h"
#include "BSCombatBot.h"
#include "BSCombatTypes.h"
#include "BSCombatSubsystem.generated.h"

class ABSNpcCharacter;
class APlayerController;
class UBSCombatComponent;
class UInputComponent;
struct FBSPendingHit;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_FourParams(FBSCombatProjectileLaunched, UBSCombatComponent*, Source, UBSCombatComponent*, Target, FName, SkillId, AActor*, Projectile);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FBSCombatPlayerReady, UBSCombatComponent*, PlayerCombat);

/** A shot or a throw as it leaves, for the network code (online, stage 3): the clients draw the same flight. */
struct FBSShotFlight
{
	UBSCombatComponent* Source = nullptr;
	/** The unit it flies at (a shot), or the one it was meant for (a throw along a line). */
	UBSCombatComponent* Target = nullptr;
	FName SkillId;
	float Speed = 0.f;
	/** A throw along a line from From through Aim, for Range cm; else a shot that follows its target. */
	bool bAimed = false;
	FVector From = FVector::ZeroVector;
	FVector Aim = FVector::ZeroVector;
	float Range = 0.f;
};
DECLARE_MULTICAST_DELEGATE_OneParam(FBSShotLaunched, const FBSShotFlight&);
/** A ring round its caster has picked what it strikes, in the call that releases it: the caster, the skill, and the
 *  units its blows were queued for, after its cap (the network code's tests count what a ring took). */
DECLARE_MULTICAST_DELEGATE_ThreeParams(FBSRingPicked, const UBSCombatComponent*, const FBSSkillSpec&, const TArray<UBSCombatComponent*>&);

/** Online: one share of a creature's kill that its owner's party shares (NoteDeath; the rule of 3 Dec 2026).
 *  Sent for each who shares it, its owner too, whenever more than one does. */
struct FBSKillShare
{
	/** The creature killed. */
	UBSCombatComponent* Unit = nullptr;
	/** The one whose share this is. */
	UBSCombatComponent* Member = nullptr;
	/** He owns the kill (he struck it first): what is his alone of it (his quests' count) goes by OnUnitDied, as before. */
	bool bOwner = false;
	/** The experience his share gave him. */
	int32 Experience = 0;
	/** The kill's loot was his, by the party's turn. */
	bool bLoot = false;
};
DECLARE_MULTICAST_DELEGATE_OneParam(FBSKillShared, const FBSKillShare&);

/**
 * Combat for the whole level: the design's numbers, every unit, the player's targeting and keys.
 *
 *   Tab            the next hostile unit in front (Shift+Tab the one before)
 *   Left click     on a unit selects it (a click; holding and dragging still turns the camera)
 *   Escape         stops a cast, else clears the target
 *   1 2 3 ... 0    the action bar's slots 1 to 10
 *
 * The player's hero gets its combat component here when play begins (the hero class itself is not touched).
 * The interface reads GetPlayerCombat() and binds the delegates on it; the ones below fire for every unit.
 */
UCLASS()
class BROKENSKY_API UBSCombatSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UBSCombatSubsystem* Get(const UObject* WorldContext);

	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	FBSCombatData& GetData();

	// ------------------------------------------------------------------ units

	/** The player's combat component; null until the hero is in the level (OnPlayerReady fires then). */
	UFUNCTION(BlueprintPure, Category = "Combat")
	UBSCombatComponent* GetPlayerCombat() const { return PlayerCombat.Get(); }

	/** The combat component of an actor, or null. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	static UBSCombatComponent* GetCombatOf(const AActor* Actor);

	/** Give a hero actor a combat component of a class and level if it has none, and return it. */
	UBSCombatComponent* MakeHeroUnit(AActor* Hero, FName ClassId, int32 Level, const FString& Name);
	/** A hero's unit is given up for good: out of the fights and off the hero. The next one made for him is another object.
	 *  (Under the same name it would be made in the place of this one until the garbage is collected, and every weak
	 *  pointer to this one would then mean the new one.) */
	static void GiveUpUnit(UBSCombatComponent& Unit);

	void Register(UBSCombatComponent* Unit);
	void Unregister(UBSCombatComponent* Unit);

	/** Every unit in the level, dead or alive. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	void GetUnits(TArray<UBSCombatComponent*>& OutUnits) const;

	/** The living units Unit may attack within Radius of it (edge to edge), nearest first. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	void GetHostilesNear(const UBSCombatComponent* Unit, float Radius, TArray<UBSCombatComponent*>& OutUnits) const;

	/** Where the living units of the heroes stand (the player and the AI players who fight). */
	void GetHeroPositions(TArray<FVector>& OutPositions) const;

	/** True if a living hero hostile to this unit is within Radius of it (the gap between their footprints, as GetHostilesNear measures): the first one found ends the look, with no list and no sort. */
	bool IsHostileHeroNear(const UBSCombatComponent* Unit, float Radius) const;

	/** True if the left click of that frame chose a unit (the interface asks, one frame later: a click that chose
	 *  nobody and nothing clears the target). */
	bool ClickTookUnit(uint64 Frame) const { return LastClickFrame == Frame && bLastClickTook; }
	/** The frame of the last left click the game had (a press and release, not a drag, outside the prompt): tests. */
	uint64 GetLastClickFrame() const { return LastClickFrame; }

	/**
	 * A rectangle of the picture (the viewport's own pixels) where a left click is the interface's and chooses no
	 * unit: the interaction prompt over the action bar, which a click uses as the key does. An empty box: none.
	 * Whoever draws such a thing says where it is (the interface, every frame); combat knows nothing of what it is.
	 */
	void SetNoClickBox(const FBox2f& Box) { NoClickBox = Box; }

	// ------------------------------------------------------------------ the player's targeting and action bar

	/** Tab: the next hostile unit in front of the camera, nearest first, going round. False if there is none. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	bool TabTarget(bool bBackwards = false);

	/** Select the unit under a point of the screen (a click). False, and the target stays, if there is none there. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	bool SelectAtScreen(float X, float Y);

	/** Escape: stop the cast if one runs, else clear the target. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	void EscapePressed();

	UFUNCTION(BlueprintCallable, Category = "Combat")
	void ClearPlayerTarget();

	/** Press an action bar slot, 1 to 10. In mixed aiming the skill first finds its aim (AimPlayerSkill). */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	EBSSkillResult UsePlayerSkill(int32 Slot);
	/**
	 * The player pressed or let go the key of a slot (the interface's action bar, by the skill's own slot). In mixed
	 * aiming a circle on the ground waits for the release and shows its ring meanwhile (the press answers true: it is
	 * held); anything else is used on the press.
	 */
	bool PressPlayerSlot(int32 Slot);
	void ReleasePlayerSlot(int32 Slot);
	/** A mixed aiming circle or a bow being drawn by key, until its release. */
	int32 GetHeldPlayerSlot() const;
	/** The held key is given up (the title, the spyglass): its ring goes and nothing is used. */
	void CancelHeldPlayerSlot();
	/**
	 * A test's press (bDown) or release of a slot's key, by the player's own way (OnSlotKey, OnSlotKeyUp: in mixed aiming
	 * a circle on the ground waits for the release). True when that press or release used a skill; OutResult is what
	 * the use gave.
	 */
	bool PressSlotKeyForTest(int32 Slot, bool bDown, EBSSkillResult& OutResult);
	/** A test's clean ground: the circles a unit laid are gone (one step's circle must not beat in the next). */
	void ClearGroundEffectsForTest(const UBSCombatComponent* Source);

	// ------------------------------------------------------------------ mixed aiming (design/skill_trees.md, task skills-001)

	/** Classic (the default: a skill for one foe needs a chosen target) or mixed (a skill used with none finds its aim). Kept in GameUserSettings.ini. */
	static bool IsMixedAim();
	static void SetMixedAim(bool bMixed);

	/**
	 * Works out the aim of the skill in a slot for the player's hero and hands it to his next UseSkill: for one foe, the
	 * chosen target, else the enemy under the pointer, else the soft target (picked, so it becomes the target); for a
	 * friend, the one under the pointer before himself; for a fan or a line, the foe it turns to; for a circle on the
	 * ground, the mouse's ground point, else a point ahead. Returns what it found, for the log and the tests.
	 */
	FString AimPlayerSkill(int32 Slot);

	/** The enemy within the soft target's angle of the hero's facing that this skill could be used on, nearest the facing. */
	UBSCombatComponent* FindSoftTarget(const FBSSkillSpec& Skill) const;

	/**
	 * Mixed aiming's circle on the ground for a skill (steps 2 and 3 of its order): the mouse's ground point, pulled in
	 * to the reach and seen from the hero; else a point ahead when the skill goes ahead. False if neither (the hero's
	 * own feet then, or under the chosen target, which UseSkill keeps). OutHow says which, for the log.
	 */
	bool FindGroundAim(const FBSSkillSpec& Skill, FVector& OutPoint, FString* OutHow = nullptr) const;

	/**
	 * Mixed aiming, stage 2 (design/skill_trees.md, step 7): while the key of a circle on the ground is held, where the
	 * circle would fall and how wide it is (the skill goes when the key is let go). False when no such key is held.
	 */
	bool GetHeldGroundAim(FVector& OutPoint, float& OutRadius) const;

	/** Mixed aiming, stage 2: the unit the thin ring stands under (the soft target of slot 1's skill while nobody is chosen); null otherwise. */
	UBSCombatComponent* GetShownSoftTarget() const;

	/** The unit under a point of the screen (a body, or a near miss of 48 pixels), the player's own aside; null if none. */
	UBSCombatComponent* UnitAtScreen(float X, float Y) const;

	/** The ground under a point of the screen, if the ray meets the world. */
	bool GroundAtScreen(float X, float Y, FVector& OutPoint) const;

	/** The ground under a point (the world's static things, straight down from high above). */
	bool TraceGround(const FVector& At, FVector& OutGround) const;

	/** Is a place on the ground seen from this unit (nothing of the world between a point above its feet and one above
	 *  the place)? Mixed aiming's rule for a circle's middle; online the server asks it again of the place a client sends. */
	bool IsGroundSeenFrom(const UBSCombatComponent& Unit, const FVector& At) const;

	/** Where the pointer is, if it is shown over the world (not during a drag, which hides it). */
	bool PointerOverWorld(FVector2D& OutAt) const;

	/** For a test: the next aim's pointer, as if the mouse stood there (none: the real pointer). */
	void SetTestPointer(TOptional<FVector2D> At) { TestPointer = At; }

	/** Tests (the online click test, Net/BSNetTools.cpp): a left click in a fight, taken as OnClickReleased takes one,
	 *  at the foe the player fights now (the hold, the foe, the count of his orders). What the click chose comes from the
	 *  caller after it, as from the click's other handlers (a body chosen, a skill key pressed in the same moment);
	 *  bOnThing: a thing of a quest lay under it and nothing else took it. The judgement two frames on is the game's own
	 *  (JudgeFightClick). False when he fights nobody. */
	bool BeginFightClickForTest(bool bOnThing);

	/** A test's player takes the keys: it kills Goal creatures of a kind as a person would, or dies trying (FBSCombatBot). Goal 0 stops it. */
	void StartBot(FName CreatureId, int32 Goal, bool bQuitWhenDone = false, float RestShare = 0.6f, bool bMayDie = false, float TimeLimit = 0.f, float StartWait = 0.f)
	{
		Bot.Start(*this, CreatureId, Goal);
		Bot.bQuitWhenDone = bQuitWhenDone;
		Bot.RestShare = FMath::Clamp(RestShare, 0.f, 1.f);
		Bot.bMayDie = bMayDie;
		Bot.TimeLimit = TimeLimit;
		Bot.StartWait = StartWait;
	}

	/** The same fight by one class after another, each on camps made anew (FBSBotSeries). No classes: all five. */
	void StartSeries(FName CreatureId, int32 Goal, int32 Level, const FVector2D& Start, bool bQuitWhenDone, const TArray<FName>& Classes, float RestShare = 0.6f)
	{
		Series = FBSBotSeries();
		Series.bOn = true;
		Series.Kind = CreatureId;
		Series.Goal = Goal;
		Series.Level = Level;
		Series.Start = Start;
		Series.bQuitWhenDone = bQuitWhenDone;
		Series.RestShare = RestShare;
		Series.Classes = Classes;
		if (Series.Classes.Num() == 0)
		{
			GetData().Classes.GenerateKeyArray(Series.Classes);
		}
	}
	bool IsBotOn() const { return Bot.bOn; }

	/** How many units the player has killed since the level began (a test asks, to be sure its fight happened). */
	UFUNCTION(BlueprintPure, Category = "Combat")
	int32 GetPlayerKills() const { return PlayerKills; }

	/** How many creatures of a kind the player and those who fight for him have killed since the level began. */
	int32 GetPlayerKillsOf(FName CreatureId) const { return PlayerKillsByKind.FindRef(CreatureId); }

	/** The player's last kill that taught experience (board-001's test): what, at which levels, and the sum. */
	struct FKillExperience
	{
		FName Creature;
		int32 CreatureLevel = 0;
		int32 HeroLevel = 0;
		int32 Base = 0;
		float Share = 0.f;
		float WornFactor = 1.f;
		int32 Gained = 0;
		int32 Count = 0;
	};
	const FKillExperience& GetLastKillExperience() const { return LastKillExperience; }

	// ------------------------------------------------------------------ for every unit at once

	/** The player's hero has its combat component: bind to it now. */
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatPlayerReady OnPlayerReady;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatDamageDealt OnDamage;

	/** The same blows as OnDamage, each with bCritical (a hero's critical hit: the larger number). Bind one of the two. */
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatHit OnHit;

	/** A circle was laid on the ground for a time (Quiet Ground): for whoever draws it. */
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatGroundEffect OnGroundEffect;

	/** Lay a Ground skill's circle at a point: every second it heals the source's friends inside and hurts those the source may attack. */
	void AddGroundEffect(UBSCombatComponent* Source, const FBSSkillSpec& Skill, const FVector& Location, float Delay = 0.f);
	void AppendGroundStatuses(const UBSCombatComponent& Unit, TArray<FBSCombatStatusView>& Out) const;

	/** A blow that did no harm: a rush that missed, an arrow at a creature running home. */
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatMissed OnMiss;

	/** Tell everyone a blow did no harm (the unit or the creature that saw it calls this). */
	void NoteMiss(UBSCombatComponent* Source, UBSCombatComponent* Target, FName SkillId, EBSMissKind Kind);

	/** The player, dead, stands again at once at the nearest safe place in place of waiting PlayerReviveSeconds. False if he is not dead. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	bool ReleasePlayer();

	/** Seconds until a dead player stands again by himself; 0 when he is alive. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetPlayerReviveLeft() const;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatHealed OnHeal;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatDied OnUnitDied;

	/** Online: a creature's kill shared by its owner's party, once for each who shares it (FBSKillShare), right after
	 *  OnUnitDied. The quests count it for each member but its owner; the parties count it for the tests. */
	FBSKillShared OnKillShared;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatRevived OnUnitRevived;

	/** An arrow or a spell left its caster: the effects lane dresses the Projectile actor. */
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatProjectileLaunched OnProjectileLaunched;

	/** The same shots and throws, with their flight (the network code sends it to the clients that draw them). */
	FBSShotLaunched OnShotLaunched;

	/** A ring picked its targets (ReleaseSkill), in the frame it was released, before their blows land. */
	FBSRingPicked OnRingPicked;

	// ------------------------------------------------------------------ used by the combat code

	/** Send a hit on its way as a projectile from Source; it lands when it reaches its target. */
	void LaunchProjectile(UBSCombatComponent* Source, const FBSPendingHit& Hit, float Speed);

	/** A thing thrown from From at a place (a creature's ember, ABSProjectile::LaunchAimed): it strikes the first hero in its line for Source's bite times Factor, or nobody. */
	void LaunchAimed(UBSCombatComponent* Source, UBSCombatComponent* Meant, FName SkillId, const FVector& From, const FVector& Aim, float Speed, float Range, float Factor);

	/** A unit died: hand out experience and loot. */
	void NoteDeath(UBSCombatComponent* Unit, UBSCombatComponent* Killer);

	/** A kill's loot roll (NoteDeath's, and the test's BSCombatRollDrops): each of the creature's drops against its
	 *  chance, from the combat's random stream. Give hears each item that comes up, with its count. */
	void RollDrops(const FBSCreatureSpec& Creature, TFunctionRef<void(FName Item, int32 Count)> Give, UBSCombatComponent* Recipient = nullptr);

	/** Where a dead hero comes back: the nearest safe place with ground under it, else where the player began. A place
	 *  that names its own stand point gives it, and the way he faces there (OutYaw, when asked; unset otherwise). */
	FVector FindRevivePoint(const FVector& From, FString& OutPlaceName, TOptional<float>* OutYaw = nullptr) const;

	/** A place with its own rule for where its fallen stand up (the demon's arena, demon-001: at the pentagram in the
	 *  wood). FindRevivePoint asks every rule first; one that says true gives the point (ground under it), the place's
	 *  name and the facing. Set by its owner's name; an empty rule takes it away. */
	using FBSReviveRule = TFunction<bool(const FVector& From, FVector& OutPoint, FString& OutPlaceName, float& OutYaw)>;
	void SetReviveRule(FName Owner, FBSReviveRule Rule);

	/** A ring wall no dash goes through, kept as numbers (the demon's arena, demon-001-fix-3). A dash looks for walls by
	 *  a line through the body's middle, which misses a wall that only the body's side meets (a dash at a slant to a
	 *  ring). The fence is the wall's inner face: Faces flat faces round Center, face I's middle FaceCm out at the angle
	 *  360 * I / Faces degrees, from BottomZ to TopZ. The numbers are the same on the server and on every client. Set by
	 *  its owner's name; FaceCm 0 takes it away. */
	void SetDashFence(FName Owner, const FVector& Center, float FaceCm, int32 Faces, float BottomZ, float TopZ);
	/** True when a body of Radius and HalfHeight whose middle is inside a fence would, going from From to To, bring its
	 *  side to within 1 cm of a face; OutRoom is then how far it may go first (flat cm along the way; 0 when it is that
	 *  near already). Where it stops does not depend on how the way is cut into steps. A step that goes no nearer to
	 *  any face it is already that near to is let go. */
	bool CrossesDashFence(const FVector& From, const FVector& To, float Radius, float HalfHeight, double& OutRoom) const;

	FRandomStream& GetRandom() { return Random; }

	/** True while a kill's loot is being announced (OnLootReceived): whoever hears of the same item twice then knows why. */
	bool IsGivingLoot() const { return bGivingLoot; }

	void SetDebugDraw(bool bOn) { bDebugDraw = bOn; }
	bool GetDebugDraw() const { return bDebugDraw; }

	/** Write every combat event to LogBrokenSky (tests). */
	void SetLogEvents(bool bOn) { bLogEvents = bOn; }
	void Note(const FString& Text) const;

	/** One line for the log: the unit's name, level, health, state, target. */
	static FString Describe(const UBSCombatComponent* Unit);

private:
	/** SetReviveRule's, by owner. */
	TMap<FName, FBSReviveRule> ReviveRules;
	/** SetDashFence's, by owner. */
	struct FDashFence
	{
		FVector Center = FVector::ZeroVector;
		double FaceCm = 0.0;
		int32 Faces = 0;
		double BottomZ = 0.0;
		double TopZ = 0.0;
	};
	TMap<FName, FDashFence> DashFences;

	void HookPlayer();
	/** The player does something that is no fighting (he talks to somebody, he uses a thing of the world): his plain
	 *  attack is over, and his target stays (UBSCombatComponent::EndAutoAttackFor). */
	UFUNCTION()
	void HandleTalkStarted(FName NpcId, ABSNpcCharacter* Npc);
	UFUNCTION()
	void HandleThingUsed(FName ObjectId, int32 Point);
	bool bHookedTalk = false;
	bool bHookedThings = false;
	void OnTabKey();
	void OnEscapeKey();
	void OnSlotKey(FKey Key);
	void OnSlotKeyUp(FKey Key);
	void OnClickPressed();
	void OnClickReleased();
	/** A left click in a fight that chose somebody else than the foe ends the plain attack on the foe (OnClickReleased
	 *  says the whole rule). Heard on the player's unit; the click is judged two frames after it (JudgeFightClick). */
	UFUNCTION()
	void HandlePlayerTargetChanged(UBSCombatComponent* Unit, UBSCombatComponent* NewTarget);
	void JudgeFightClick();
	/** A click in a fight begins: the foe it is judged against, its frame, the count of his orders, the hold. */
	void BeginFightClick(UBSCombatComponent* Player, UBSCombatComponent* Foe);
	TWeakObjectPtr<UBSCombatComponent> TargetsHeardOf;
	/** The foe the player fought when the left button went down (none when his plain attack was off); the one of the
	 *  last click still to be judged, its frame, whether it chose somebody else (for a moment or for good) and whether
	 *  a thing of a quest lay under it. */
	TWeakObjectPtr<UBSCombatComponent> PressFoe;
	TWeakObjectPtr<UBSCombatComponent> FightClickFoe;
	uint64 FightClickFrame = 0;
	bool bFightClickChose = false;
	bool bFightClickThing = false;
	uint32 FightClickOrders = 0;
	void DrawDebug();

	FBSCombatData Data;
	FRandomStream Random;

	struct FGroundEffect
	{
		TWeakObjectPtr<UBSCombatComponent> Source;
		FBSSkillSpec Skill;
		FVector Location = FVector::ZeroVector;
		float Left = 0.f;
		float NextBeat = 1.f;
		float UntilImpact = 0.f;
		/** The caster's factors when he laid it, with his worn things' percents: on what it singes and on what it heals.
		 *  A burst on him (Sharp Hour) is read at each beat instead, so that it counts once and only while it lasts. */
		float DamagePower = 1.f;
		float HealPower = 1.f;
	};
	TArray<FGroundEffect> GroundEffects;

	/** A joined client sees the server's ground events. This copy never participates in a rule tick. */
	TArray<FGroundEffect> ShownCircles;
	UFUNCTION()
	void ShowCircle(UBSCombatComponent* Source, FName SkillId, FVector Location, float Radius, float Seconds);
	/** When a unit last took a beat of a skill's circle: one of two circles of the same skill beats on it. Only beats that
	 *  did something are kept, by the unit's weak pointer, and each is forgotten two seconds later. */
	TMap<TPair<TWeakObjectPtr<UBSCombatComponent>, FName>, double> GroundBeats;
	FBSCombatBot Bot;
	FBSBotSeries Series;
	int32 PlayerKills = 0;
	TMap<FName, int32> PlayerKillsByKind;
	FKillExperience LastKillExperience;
	bool bGivingLoot = false;
	TArray<TWeakObjectPtr<UBSCombatComponent>> Units;
	TWeakObjectPtr<UBSCombatComponent> PlayerCombat;
	TWeakObjectPtr<APlayerController> HookedController;

	UPROPERTY(Transient)
	TObjectPtr<UInputComponent> PlayerInput;

	FVector PlayerStart = FVector::ZeroVector;
	bool bHasPlayerStart = false;
	bool bDebugDraw = false;
	bool bLogEvents = false;
	bool bClickHeld = false;
	double ClickTime = 0.0;
	float ClickMoved = 0.f;
	FVector2D ClickAt = FVector2D::ZeroVector;
	bool bHasClickAt = false;
	float PlayerDeadSeconds = 0.f;
	double NextLabels = 0.0;
	uint64 LastClickFrame = 0;
	bool bLastClickTook = false;
	FBox2f NoClickBox = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	/** A test's pointer for the aim (SetTestPointer). */
	TOptional<FVector2D> TestPointer;

	/** Mixed aiming: the slot whose circle on the ground waits for its key to be let go (0: none). */
	int32 HeldGroundSlot = 0;
	/** How many uses UsePlayerSkill made, and what the last gave (PressSlotKeyForTest reads them). */
	int32 PlayerSkillUses = 0;
	EBSSkillResult LastPlayerSkillResult = EBSSkillResult::NoSuchSkill;
	/** The soft target shown under the ring, and when it was looked for (GetShownSoftTarget scans ten times a second). */
	mutable TWeakObjectPtr<UBSCombatComponent> ShownSoftTarget;
	mutable double ShownSoftTargetAt = -1.0;
};
