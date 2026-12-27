#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "BSCombatTypes.h"
#include "BSCombatComponent.generated.h"

class ACharacter;
class UBSCombatSubsystem;

/** A hit on its way: what lands when a swing connects or a projectile arrives. */
struct FBSPendingHit
{
	TWeakObjectPtr<UBSCombatComponent> Target;
	FBSSkillSpec Skill;
	float Damage = 0.f;
	float Heal = 0.f;
	/** A hero's critical hit: Damage is already the larger number. */
	bool bCritical = false;
	float Delay = 0.f;
	/** Above 0: when the delay is over the hit leaves as a projectile at this speed instead of landing. */
	float ProjectileSpeed = 0.f;
};

/** Someone did this unit harm or tried to: a blow, a root, a slow. For the unit's own brain; the interface has OnDamageTaken. */
DECLARE_MULTICAST_DELEGATE_OneParam(FBSCombatProvoked, UBSCombatComponent* /*By*/);
DECLARE_MULTICAST_DELEGATE_ThreeParams(FBSCombatHeld, UBSCombatComponent* /*By*/, FName /*SkillId*/, bool /*bTook*/);

/**
 * What makes an actor a unit of combat: the player's hero, an AI player, a creature. Health, level, side,
 * a target, skills with cast times and cooldowns, death and standing up again. The numbers come from the
 * design's JSON (BSCombatData); this component only keeps the state and plays by the rules.
 *
 * The interface reads the getters and binds the delegates of the player's component
 * (UBSCombatSubsystem::GetPlayerCombat) and of its target. Every delegate also fires on the subsystem for
 * all units at once (floating numbers, a combat log).
 */
UCLASS(ClassGroup = (BrokenSky), meta = (BlueprintSpawnableComponent))
class BROKENSKY_API UBSCombatComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBSCombatComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	// ------------------------------------------------------------------ setting a unit up

	/** Make this a hero of a class and a level: health from the level table, the class's skills. */
	void SetupHero(FName InClassId, int32 InLevel, const FString& InName);

	/** Make this a creature of a kind: its health, level and attack from the design. */
	void SetupCreature(const FBSCreatureSpec& Spec);

	// ------------------------------------------------------------------ what the interface reads

	UFUNCTION(BlueprintPure, Category = "Combat")
	FString GetUnitName() const { return UnitName; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	FName GetClassId() const { return ClassId; }

	/** The creature's id in the design, none for a hero. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	FName GetCreatureId() const { return CreatureId; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	int32 GetLevel() const { return Level; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	EBSFaction GetFaction() const { return Faction; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetHealth() const { return Health; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetMaxHealth() const { return MaxHealth; }

	/** 0 to 1. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetHealthShare() const { return MaxHealth > 0.f ? Health / MaxHealth : 0.f; }

	/** The class's resource. The design's first build has none (cooldowns only): false, and the bar stays hidden. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	bool HasResource() const { return MaxResource > 0.f; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetResource() const { return Resource; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetMaxResource() const { return MaxResource; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsDead() const { return bDead; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsInCombat() const { return bInCombat; }

	/** The current effects on this unit, including circles under it and blessings still on its own clock. */
	void GetStatuses(TArray<FBSCombatStatusView>& Out) const;

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsStunned() const { return StunLeft > 0.f; }

	/** True while nothing can hurt it: a creature on its way home past its leash ("Evade" over its head). */
	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsEvading() const { return bUntouchable; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsRooted() const { return RootLeft > 0.f || StunLeft > 0.f; }

	/** An administrator froze this unit (wave 1b): the server refuses its movement until it is let go. */
	void StaffRestore() { Resource = MaxResource; }
	void SetStaffGuard(bool bOn) { bStaffGuard = bOn; }
	bool HasStaffGuard() const { return bStaffGuard; }
	bool IsAdminFrozen() const { return bAdminFrozen; }
	/** An administrator muted this unit (wave 1b): the server refuses its chat until it is let speak again. */
	bool IsAdminMuted() const { return bAdminMuted; }
	void SetAdminFrozen(bool bOn) { bAdminFrozen = bOn; }
	void SetAdminMuted(bool bOn) { bAdminMuted = bOn; }

	/** Share of its speed the unit keeps right now: 1, or less while slowed. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetSpeedShare() const { return SlowLeft > 0.f ? SlowShare : 1.f; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	UBSCombatComponent* GetTarget() const { return Target.Get(); }

	/** True if this unit may attack Other: the other side, or a neutral one that can be attacked. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsHostileTo(const UBSCombatComponent* Other) const;

	/**
	 * Online, on the server: this unit is one hero's own (an animal his quest has him find and lead, the pack that comes
	 * out for it; game rule of 7 Dec 2026: what a quest changes in the world is seen only by the player who did it).
	 * It is there for him and for what else is his alone: nobody else's blows, skills or eyes meet it, and it meets
	 * nobody else. With no hero (he has left) it is there for nobody. A unit that was never given a hero is there for
	 * every other such unit.
	 */
	void SetOnlyFor(UBSCombatComponent* Hero);
	bool IsThereFor(const UBSCombatComponent* Other) const;
	bool IsOnlyForOne() const { return bOnlyForOne; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsCasting() const { return bCasting; }

	/** A key can hold the bow on the last pose before release. Only accepted on a standalone player's active draw. */
	bool HoldDraw();
	int32 HeldDrawSlot() const { return bDrawKey && bCasting ? CastSkill.Slot : 0; }
	void ReleaseDraw() { bDrawKey = false; }
	float FlurryClock() const
	{
		if (!bCasting || CastSkill.Id != TEXT("sk_six_cuts") || CastTotal <= 0.f)
		{
			return -1.f;
		}
		const float Elapsed = CastTotal - CastLeft;
		const float Lead = CastSkill.LeadIn;
		return Elapsed < Lead ? .4f * Elapsed / Lead : .4f + 1.5f * (Elapsed - Lead) / FMath::Max(.01f, CastTotal - Lead);
	}
	double GetWardHitTime() const { return WardHitTime; }
	float GetExtraDrawShare() const { return bCasting ? FMath::Clamp(ExtraDraw / MaxExtraDraw, 0.f, 1.f) : 0.f; }

	/** 0 to 1 through the cast; 0 when not casting. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetCastShare() const { return (bCasting && CastTotal > 0.f) ? 1.f - CastLeft / CastTotal : 0.f; }

	/** The skill being cast (none when not casting), and its name for the cast bar. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	FName GetCastSkillId() const { return bCasting ? CastSkill.Id : NAME_None; }

	UFUNCTION(BlueprintPure, Category = "Combat")
	FString GetCastSkillName() const { return bCasting ? CastSkill.Name : FString(); }

	/** Seconds of the global cooldown still to run. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetGlobalCooldownLeft() const { return GlobalCooldownLeft; }
	/** The skill's own cooldown left, in seconds, apart from the global pause (0 when it is over or never ran). */
	float GetOwnCooldownLeft(FName SkillId) const { const FVector2D* Own = Cooldowns.Find(SkillId); return Own ? FMath::Max(static_cast<float>(Own->X), 0.f) : 0.f; }

	/** The action bar: every skill of the class, slot by slot, with its cooldown. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	void GetSkillViews(TArray<FBSSkillView>& OutSkills) const;

	/** The skill in a slot (1 to 10); false if the class has none there. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	bool GetSkillInSlot(int32 Slot, FBSSkillSpec& OutSkill) const;

	/** Whether the skill in a slot could start now, and if not, why. Starts nothing. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	EBSSkillResult CanUseSkill(int32 Slot) const;

	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsAutoAttacking() const { return bAutoAttack; }
	/** No swing of the plain attack begins until this frame has passed (0: none held). The attack stays on: a left
	 *  click in a fight is judged two frames after it (UBSCombatSubsystem::OnClickReleased). Online, on a client, the
	 *  server holds his swings too, from the hold to its end (0). bSameClick: a click joined to one still waiting for its
	 *  judgement keeps that click's hold on the server (no new hold is asked for, even if this machine's frames of it
	 *  ran out), so the judgement and the end carry the number of the hold that stands there. */
	void HoldAutoAttack(uint64 UntilFrame, bool bSameClick = false);
	/** How often the plain attack was switched on by an order (an attack pressed, a right click): a click's judgement
	 *  leaves an attack ordered after the click alone. */
	uint32 GetAttackOrders() const { return AttackOrders; }

	/**
	 * Why the plain attack does not swing now, while it is on: Started when it swings in its turn; else what stands
	 * in its way (OutOfRange, TooClose, NotInSight, Moving for a first skill with a cast time, Stunned, NotFacing for
	 * one who is asked to face). It swings again by itself when that is over, without a key.
	 */
	EBSSkillResult GetAutoAttackWait() const { return bAutoAttack ? AutoAttackWait : EBSSkillResult::Started; }

	/**
	 * The half angle, to either side of his facing, his foe must be in for a skill aimed at it: the player's own
	 * hero's (UBSCombatSettings::PlayerFacingHalfAngle; 180 asks nothing) or everybody's (FacingHalfAngle).
	 */
	float GetFacingHalfAngle() const;

	/**
	 * The foe the player's own hero turns to while no hand is on him: his living hostile target while his plain attack
	 * is on (UBSCombatSettings::bPlayerTurnsToFoe; the controller does the turning). Null for everybody else.
	 */
	const UBSCombatComponent* GetFoeToFace() const;

	UFUNCTION(BlueprintPure, Category = "Combat")
	int32 GetExperience() const { return Experience; }

	/** Experience from this level to the next; 0 at the top level. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	int32 GetExperienceForNextLevel() const;

	/** Distance between this unit's body and Other's, edge to edge on the ground (footprint to footprint); 0 when they touch. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetDistanceTo(const UBSCombatComponent* Other) const;

	/** The same, and under zero when the two bodies overlap, by that much. */
	float GetGapTo(const UBSCombatComponent* Other) const;

	/**
	 * The ground its body covers: Front cm ahead of its middle along the way it faces, Back behind it, HalfWidth
	 * to each side. A creature measures its mesh; a unit that says nothing covers its capsule's circle.
	 */
	void SetBodyShape(float Front, float Back, float HalfWidth);

	/** Where its body is on the ground now. */
	FBSFootprint GetFootprint() const;

	/** The longest way from its middle to its body's edge. */
	float GetBodyReach() const;

	/** The middle of the unit's body, and where a bar over its head goes. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	FVector GetUnitLocation() const;

	UFUNCTION(BlueprintPure, Category = "Combat")
	FVector GetPlateLocation() const;

	/** Moves the name plate with a head that is not over the capsule's top (one who sits on a seat): added to the plate's place. Zero gives it back. */
	void SetPlateOffset(const FVector& Offset) { PlateOffset = Offset; }
	const FVector& GetPlateOffset() const { return PlateOffset; }

	/** True if the unit is the one the person plays. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsPlayer() const { return bPlayer; }

	/**
	 * True when nothing solid of the world (the ground, rock, a wall, a house) stands between this unit's eyes and
	 * Other's body: its middle or the top of it is seen. Thin and living things (the settings' SightPassWords),
	 * creatures, people and unseen things hide no one. OutBlocker names what hides it.
	 */
	bool HasLineOfSight(const UBSCombatComponent* Other, FString* OutBlocker = nullptr) const;

	/** Whether this unit's strikes from afar ask for a clear line to their target at their start: the player's
	 *  (bPlayerNeedsSight) and a creature's (bCreaturesNeedSight; not with bs.OldWay.CreatureSight 1, as before
	 *  online-a-001). AI players and the party do not ask. */
	bool AsksSight() const;

	/** True while a guard halves (or otherwise scales) the damage it takes. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsGuarding() const { return GuardLeft > 0.f; }

	/** Seconds a stun, a hold, a slow or a guard still has to run (the tooltips' checks measure them against what the tooltip told). */
	float GetStunLeft() const { return StunLeft; }
	float GetRootLeft() const { return RootLeft; }
	float GetSlowLeft() const { return SlowLeft; }
	float GetGuardLeft() const { return GuardLeft; }

	/** True if its body showed the death clip; false if nothing played and whoever owns the body must lay it down. */
	bool DidDeathClipPlay() const { return bDeathClipPlayed; }

	void SetIsPlayer(bool bOn) { bPlayer = bOn; }

	/**
	 * He fights for this unit's party (an AI player in the player's party fights for the player): what he kills is
	 * that unit's kill, with its experience, its loot and its quest count. None: his kills are his own.
	 */
	void SetCreditTo(UBSCombatComponent* Leader) { CreditTo = Leader; }
	UBSCombatComponent* GetCreditTo() const { return CreditTo.Get(); }

	/** True if Other is of his party: the unit he fights for, one who fights for him, or one who fights for the same unit. */
	bool IsPartyOf(const UBSCombatComponent* Other) const;

	/** A creature's: the hero who struck it first in this fight (online its kill is his, whoever lands the last blow:
	 *  the rule of 3 Dec 2026). None before the first blow, and again once the fight is over. */
	UBSCombatComponent* GetTagger() const { return Tagger.Get(); }
	FString BossRanking() const;
	int32 OptionalDropMisses = 0;
	bool HasBossShare(UBSCombatComponent* Hero, int32 Percent) const;

	static FString ResultText(EBSSkillResult Result);

	// ------------------------------------------------------------------ what a unit does

	/** Choose a target (any unit, friend or foe), or none. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	void SetTarget(UBSCombatComponent* NewTarget);

	UFUNCTION(BlueprintCallable, Category = "Combat")
	void ClearTarget() { SetTarget(nullptr); }

	/**
	 * Mixed aiming (task skills-001): the game picks a target for the player's hero (the enemy under the pointer, the
	 * soft target). A picked target is a convenience: the next skill that cannot be used on it lets the game pick again.
	 * A target the player chose (Tab, a click, SetTarget) is never replaced.
	 */
	void PickTarget(UBSCombatComponent* Unit);
	bool IsTargetPicked() const { return bTargetPicked && Target.IsValid(); }

	/** The aim of the next UseSkill only (mixed aiming); it is spent by that use, started or refused. */
	void SetNextAim(const FBSSkillAim& Aim) { NextAim = Aim; bHasNextAim = true; }
	/** Online, on a client: the aim of the next use is taken out to go to the server with the request (spent, as a use
	 *  here would spend it). False when none was set. */
	bool TakeNextAim(FBSSkillAim& OutAim)
	{
		const bool bHad = bHasNextAim;
		OutAim = bHad ? NextAim : FBSSkillAim();
		bHasNextAim = false;
		NextAim = FBSSkillAim();
		return bHad;
	}

	/**
	 * Could this skill be used on this enemy now, as far as the aim goes: alive, hostile, between its least and greatest
	 * reach, and in sight where the player's skills ask for sight. (Cooldowns and the rest are CheckSkill's.)
	 */
	bool CouldAimAt(const FBSSkillSpec& Skill, const UBSCombatComponent* Unit) const;

	/** Use the skill in a slot (1 to 10) on the target. Fires OnSkillRefused with the reason if it does not start. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	EBSSkillResult UseSkill(int32 Slot);
	/** UseSkill with room on the skill's reach for its own check only (online, the server: FBSNetSkill::ReachRoom, he
	 *  asked where his screen had the two of them). No other check, nor a skill a listener uses meanwhile, gets it. */
	EBSSkillResult UseSkillWithRoom(int32 Slot, float Room);

	/** Stop the cast in progress. */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	void CancelCast();

	/**
	 * With auto-attack on, the first skill of the class is used by itself on a hostile target in reach. Switched off,
	 * a cast it began is given up with it (one that a key began goes on).
	 */
	UFUNCTION(BlueprintCallable, Category = "Combat")
	void SetAutoAttack(bool bOn);

	/**
	 * The plain attack is over because he does something that is no fighting: he gets on a mount, talks to somebody,
	 * uses a thing. The target stays. Moving, jumping, turning and a cast that moving broke never end it.
	 */
	void EndAutoAttackFor(const TCHAR* Why);

	/**
	 * A left click's judgement (UBSCombatSubsystem::JudgeFightClick): the plain attack is over, and with bLetTargetGo
	 * the target is let go as well. Online, on a client, the server judges it: it ends the attack there unless an attack
	 * was ordered after the click began (a skill at a foe that the server started), as the judgement counts orders here.
	 */
	void EndAutoAttackForClick(bool bLetTargetGo);

	// ------------------------------------------------------------------ online (Net/BSNetCombat.cpp, task online-003)

	/** What the player's own unit asks of the server on a client joined to one (Escape: AskEscape). Attack: Slot 0 ends
	 *  the plain attack, 1 switches it on again, 2 holds its swings (a left click is being judged), 3 lets them go, 4
	 *  ends it for a click unless an attack was ordered after the hold began, 5 the same and lets the target go. */
	enum class EAsk : uint8 { Skill, Target, Cancel, Escape, Attack };

	/** Online, the server: the plain attack on again at a player's word, counted as an order as SetAutoAttack counts
	 *  it. Its count to the next swing ran on while it was off, from where it stood (SetAutoAttack starts it afresh,
	 *  which a word sent again and again must not do). */
	void ResumeAutoAttack();

	/**
	 * Set by the network code. On a client joined to a server a request of the player's own unit (a skill, a target, a
	 * cast stopped) goes to the server, which plays it by these same rules, and true is returned: the unit then decides
	 * nothing here (a target is still shown at once). Unset in single player; false on the server.
	 */
	static TFunction<bool(UBSCombatComponent& Unit, EAsk Ask, int32 Slot, UBSCombatComponent* Other)> AskServer;
	/** Set by the network code with AskServer: whether this unit's requests go to the server (the player's own unit on
	 *  a joined client). Asks nothing. Unset in single player. */
	static TFunction<bool(const UBSCombatComponent& Unit)> AsksServerFor;
	/** Whether this unit's requests go to the server (AsksServerFor). */
	bool AsksServer() const { return AsksServerFor && AsksServerFor(*this); }

	/** Online, on a client: the number of the next request for a skill (the network code sends it with the request). */
	int32 NextSkillAsk() { return ++SkillAskSerial; }
	/** Online, on a client: what the server's state says of his requests for a skill: the last it has dealt with, and
	 *  the one whose cast runs there now (0: none, or a cast no request of his began). */
	void NoteSkillAsks(int32 Done, int32 Casting) { SkillAskDone = Done; SkillAskCasting = Casting; }
	/** Online, on a client: a request of his for a skill may have begun a cast that this machine does not show yet
	 *  (the server has not dealt with every request, or says a cast one began runs). */
	bool MayCastUnseen() const { return !bCasting && (SkillAskSerial != SkillAskDone || SkillAskCasting != 0); }
	/** Escape with no cast shown. Online, on a client where MayCastUnseen: the server is asked to do Escape's work there
	 *  (that cast stopped, or else his auto-attack and his target let go) and true is returned. False anywhere else:
	 *  the caller lets them go here, as always. */
	bool AskEscape();

	/** A clip this unit's body plays (0), holds dead (1), lets go of the death hold (2) or stops (3), with its rate:
	 *  the server's bodies are not drawn, so the network code sends it on to the machines that draw them. */
	DECLARE_MULTICAST_DELEGATE_FourParams(FBSCombatClipEvent, const UBSCombatComponent* /*Unit*/, FName /*Clip*/, float /*Rate*/, uint8 /*Mode*/);
	mutable FBSCombatClipEvent OnClip;

	/** Hurt this unit; Source may be none. Returns what was really taken. */
	float ApplyDamage(float Amount, UBSCombatComponent* Source, FName SkillId, bool bCritical = false);

	/**
	 * A creature's tell: a cast of Seconds under a name of its own (the interface's cast bar shows it) that releases
	 * nothing when its time is up; the creature does what follows. Moving does not break it; a stun or the death of
	 * At does. False if it cannot begin (dead, stunned, casting already).
	 */
	bool BeginTell(FName AbilityId, const FString& AbilityName, float Seconds, UBSCombatComponent* At);

	/** True once after a tell ran its whole time. */
	bool ConsumeTellDone();

	/** What a shell of light on this unit can still soak up (Warding Glow); 0 when it has none. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetAbsorb() const { return AbsorbSecondsLeft > 0.f ? AbsorbLeft : 0.f; }
	/** How long the shell on this unit has still to run, whichever skill laid it (Warding Glow, Mud Coat); 0 when none. */
	float GetAbsorbSecondsLeft() const { return AbsorbLeft > 0.f ? FMath::Max(AbsorbSecondsLeft, 0.f) : 0.f; }
	/** A skill this hero holds by its id: his class's, his tree's or his race's ability (the effects time their blows by it). */
	const FBSSkillSpec* FindSkillById(FName SkillId) const
	{
		return Skills.FindByPredicate([SkillId](const FBSSkillSpec& Skill) { return Skill.Id == SkillId; });
	}

	/** True while the unit is carried by a charge, a dash or a leap of its own. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsDashing() const { return bDashing; }

	/** True where nothing that stops this unit's body shares its place: no wall, and no other living body deeper
	 *  than a brush (the settings' DashFreeSlack). The dash's own end asks it; a test's BSCombatExpectFree too.
	 *  OutWhat names what stands there. */
	bool IsPlaceFree(FString* OutWhat = nullptr) const;
	bool IsPlaceFree(const FVector& Place, FString* OutWhat) const;

	/** For tests: this unit's next dash is cut short after so many cm, as a stun would cut it (BSCombatDashCut). */
	void CutNextDash(float AfterCm) { DashCutAfter = AfterCm; }

	/** Online (task online-003): a dash of this unit begins (true) or has ended (false), where the rules run. The
	 *  network layer hears it: the server runs a hero's dash itself, and his own client shows it (ShowDash). */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FBSCombatDashEvent, UBSCombatComponent* /*Unit*/, bool /*bBegan*/);
	FBSCombatDashEvent OnDashChanged;
	/** Where the running dash goes, whether it is there at once (Rune Step), and whether it passes bodies. */
	const FVector& GetDashTo() const { return DashTo; }
	bool IsDashAtOnce() const { return DashSkill.bArrivesAtOnce; }
	bool DoesDashPassBodies() const { return bDashPassesBodies; }
	/** Whether other bodies block his capsule now, asked of the capsule itself (its answer to pawns), not of the dash. */
	bool DoBodiesBlockHim() const;
	/** Online, on the hero's own client: his body goes the way of a dash the server runs, by the dash's own steps
	 *  (a wall, the ground's end) and with none of its rules. EndShownDash ends it at the place the server ended it.
	 *  It ends by itself a while after the way's own length, and no later than EndsBy (a moment of this machine's real
	 *  clock, FPlatformTime::Seconds: when the server stops waiting for it, as the caller made it from its reading of
	 *  the server's clock; under 0: none), whichever comes first; IsShowingDash reads that clock whenever it is asked. */
	void ShowDash(const FVector& To, bool bAtOnce, bool bPassBodies, double EndsBy = -1.0);
	void EndShownDash(const FVector& Place);
	bool IsShowingDash() const;

	/** A blow outside the skills (a rush): the first skill's damage times Factor, to Struck, under SkillId. Returns what it took. */
	float StrikeFor(UBSCombatComponent* Struck, float Factor, FName SkillId);

	void ApplyHeal(float Amount, UBSCombatComponent* Source, FName SkillId);

	/** A hit of this unit's arrives (a swing connects, a projectile lands). */
	void LandHit(const FBSPendingHit& Hit);

	/** Stand up again here (or where it lies if the place is the zero vector) with a share of its health. */
	void Revive(const FVector& Where, float HealthShare);

	/** Returns the amount actually granted after world rules and the cap. From names the source for chat. */
	enum class EExperienceSource : uint8 { Other, Combat, Quest };
	int32 GiveExperience(int32 Amount, const FString& From = FString(), EExperienceSource SourceKind = EExperienceSource::Other);

	/** What the experience being announced now was gained from (read while OnExperienceGained fires; empty otherwise). */
	const FString& GetExperienceFrom() const { return ExperienceFrom; }

	/** bTeach: he is made at this level and knows what it allows; false for a level gained in play (the trainer teaches). */
	void SetLevel(int32 NewLevel, bool bTeach = true);

	// ------------------------------------------------------------------ what a trainer taught, what the hands hold

	/** True if the unit may use this skill of its class: its level allows it and, beyond level 1, a trainer taught it. */
	UFUNCTION(BlueprintPure, Category = "Combat")
	bool IsSkillKnown(FName SkillId) const;

	/** How many skills his level allows that no trainer has taught him yet ("visit your trainer"). */
	UFUNCTION(BlueprintPure, Category = "Combat")
	int32 GetTeachableCount() const;

	/** A trainer teaches a skill of the class. False if the class has none such, the level is too low or he knows it. Fires OnSkillLearned. */
	bool TeachSkill(FName SkillId);

	/** The skills beyond level 1 he was taught and the nodes of his tree he holds, for the save; and putting them back, silently. */
	void GetTaught(TArray<FName>& OutSkills) const;
	void SetTaught(const TArray<FName>& InSkills);

	// ------------------------------------------------------------------ the skill tree and the race (task skills-001)

	/** His class's tree (design/skill_trees.json); null for a creature or a class with none. */
	const FBSSkillTree* GetTree() const;

	/** Where a node of his tree stands for him: known, to learn, too high, waiting for another node, or closed by the choice. */
	EBSNodeState GetNodeState(FName NodeId) const;

	/** True if he holds this node of his tree (a skill, a rank, a talent) or knows this skill of his class. */
	bool HoldsNode(FName NodeId) const;

	/** The branch he chose at level 6 ("a", "b"), none before the choice. */
	FName GetBranch() const;

	/**
	 * The trainer undoes the level 6 choice: both of its talents and the branch's level 10 talent are forgotten (their
	 * silver is not given back). Returns how many nodes were forgotten.
	 */
	int32 ForgetChoice();

	/**
	 * The branch a hero made at a level takes (SetupHero, SetLevel): none lets his name choose it, as the design proposes
	 * for AI players, so that the same AI player always fights the same way. Tests set it.
	 */
	void SetPreferredBranch(FName Branch) { PreferredBranch = Branch; }
	static FName BranchForName(const FString& Name);

	/** His race's id as his body's identity gives it, or as a test set it. */
	FName GetRaceId() const;

	/** His race's part (its ability and trait); null when the race has none in the data. */
	const FBSRaceSpec* GetRace() const;

	/**
	 * A test's stand-in: he is of this race for combat whatever his body is (the War Pigs, whose body is not in the game
	 * yet). None gives the body's race back.
	 */
	void SetRaceForTest(FName InRaceId);

	/** Seconds left of an armed use of a skill (empower), 0 when it is not armed. */
	float GetArmedSecondsLeft(FName SkillId) const;

	/** Seconds left of Sharp Hour's like: what he does hurts more (and by how much). */
	float GetDamageBuffLeft() const { return DamageBuffLeft; }
	float GetDamageBuffMultiplier() const { return DamageBuffLeft > 0.f ? DamageBuffMultiplier : 1.f; }

	/** A mark laid on this unit (Cracking Hold): the damage it takes is multiplied while it lasts. */
	float GetMarkLeft() const { return MarkLeft; }

	/** Seconds this unit cannot be held again (a hold that ended lasts as long again as a guard against the next). */
	float GetHoldGuardLeft() const { return HoldGuardLeft; }

	/** Slows it to Share of its speed for Seconds, as a skill's slow does (a circle on the ground that slows). */
	void ApplySlowFor(float Share, float Seconds, FName SkillId = NAME_None);

	/** How much race or elite rules shorten a hold, stun or slow. Negative extends it. */
	float GetHoldsShorterShare() const;

	/** The chance of a critical hit of one of his blows with this skill: the game's, the skill's own and his race's. */
	float GetCritChanceFor(const FBSSkillSpec& Skill) const;

	/** For a test: every cooldown and the global pause over; every stun, hold, slow, guard, mark, shell and burst on him gone. */
	void ResetForTest();

	/**
	 * For the race test: his race's trait checked with a measured stimulus on him (a heal, a blow, a slow) against the
	 * numbers of races.json. Fills a line of what was measured; false if anything differs. His health is full after.
	 */
	bool CheckTraitForTest(FString& OutWhat);

	/** Experience inside the level and health as a share, put back from a save: no event but the health bar's. */
	void RestoreState(int32 InExperience, float HealthShare);

	/** The waits of his skills (seconds left and the whole length, by skill id), and the same put back from a hero's record
	 *  on a realm server (Items/BSItemRealm.cpp): he does not leave and come back to be rid of them. */
	const TMap<FName, FVector2D>& ReadCooldowns() const { return Cooldowns; }
	void RestoreCooldowns(const TMap<FName, FVector2D>& InWaits) { Cooldowns = InWaits; }

	/** The factor on a hero's blows and heals from what he wields (the inventory sets it); 1 for everyone else. */
	void SetGearPower(float Factor) { GearPower = FMath::Max(Factor, 0.f); }

	UFUNCTION(BlueprintPure, Category = "Combat")
	float GetGearPower() const { return GearPower; }

	/**
	 * What his worn things add (the inventory sets it whenever a piece goes on or off). His greatest health follows at
	 * once and his health keeps its share of it.
	 */
	void SetGearBonus(const FBSGearBonus& Bonus);
	const FBSGearBonus& GetGearBonus() const { return GearBonus; }

	/**
	 * What the rune stones' blessings do to him now (runes-001; UBSRuneSubsystem sets it when one is given or ends, on
	 * the machine that runs the rules and on his own client). His greatest health follows at once, his health keeping
	 * its share of it, as with gear.
	 */
	void SetBlessingScale(const FBSBlessingScale& Scale);
	const FBSBlessingScale& GetBlessingScale() const { return Blessing; }
	/** The blessing's factor on a blow from a creature of this kind (1 for any other kind, for none, for a creature). */
	float BlessingTakenFactorFor(FName CreatureKind) const;
	/** The same for a blow from this unit (a creature's kind; 1 for a hero or nobody). */
	float BlessingTakenFactorFrom(const UBSCombatComponent* Source) const;

	// What the game applies, each in one place: combat itself and whoever tells the player his numbers (a tooltip, the
	// character window, the items' check) ask the same functions. The "With" ones answer for other gear than he wears.

	/** A hero's greatest health with such gear: the class's and the level's, the gear's points, then its percent; then,
	 *  bBlessed, his blessing's factor on that whole number, rounded again (runes-001). */
	float MaxHealthWith(const FBSGearBonus& Bonus, bool bBlessed = true) const;
	/** The factor on the damage of his skills with such a weapon factor and such gear (and his blessing's, bBlessed); 1
	 *  for a creature. */
	float DamageFactorWith(float WeaponPower, const FBSGearBonus& Bonus, bool bBlessed = true) const;
	/** The factor on the heals and wards he gives (and his blessing's, bBlessed). */
	float HealFactorWith(float WeaponPower, const FBSGearBonus& Bonus, bool bBlessed = true) const;
	/** The factor on damage he takes from armour and its opposite, before a guard's. */
	static float DamageTakenFactorOf(const FBSGearBonus& Bonus);
	/** The chance, 0 to 1, that a blow of his is a critical hit. */
	static float CritChanceOf(const FBSGearBonus& Bonus);
	/** The factor on a killed creature's experience. */
	static float KillExperienceFactorOf(const FBSGearBonus& Bonus);
	/** The factor on a quest's experience (an accessory's "experience from quests"). */
	static float QuestExperienceFactorOf(const FBSGearBonus& Bonus);

	float GetDamageFactor() const { return DamageFactorWith(GearPower, GearBonus); }
	float GetHealFactor() const { return HealFactorWith(GearPower, GearBonus); }
	float GetDamageTakenFactor() const { return bCreature ? 1.f : DamageTakenFactorOf(GearBonus); }
	float GetCritChance() const { return CritChanceOf(GearBonus); }
	/** The experience factors: his gear's, then his blessing's (runes-001). */
	float GetKillExperienceFactor() const { return bCreature ? 1.f : KillExperienceFactorOf(GearBonus) * Blessing.Experience; }
	float GetQuestExperienceFactor() const { return bCreature ? 1.f : QuestExperienceFactorOf(GearBonus) * Blessing.Experience; }
	/** The health a kill gives back now (an accessory's "health back on a kill"): a share of his greatest health; 0 without one. */
	float GetKillHeal() const { return bCreature ? 0.f : MaxHealth * FMath::Max(GearBonus.KillHealPercent, 0.f) / 100.f; }

	/** What a hit of a skill does before the target's armour or guard: the least and the most of one blow of it, as AddHit rounds them. */
	void GetSkillDamage(const FBSSkillSpec& Skill, float& OutMin, float& OutMax) const;
	void GetSkillHeal(const FBSSkillSpec& Skill, float& OutMin, float& OutMax) const;

	/** Seconds between two blows of his when he only attacks: the first skill's own wait, at least the settings' AutoAttackSeconds. */
	float GetAutoAttackInterval() const;

	/** His skills as the class has them, in slot order (a tooltip for a weapon of the class reads the first). */
	const TArray<FBSSkillSpec>& ReadSkills() const { return Skills; }

	/** SetupHero ran: the unit is of a class and a level anew (the inventory fits its hands). */
	FSimpleMulticastDelegate OnHeroSetup;

	/** A trainer taught this unit a skill. */
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatSkillLearned OnSkillLearned;

	void SetHealthForTest(float NewHealth);

	/** A test's hand (the comb): no stun, root or slow on it now. */
	void ClearHoldsForTest() { StunLeft = RootLeft = SlowLeft = 0.f; SlowShare = 1.f; }

	/** While true nothing hurts it (a creature running home past its leash). */
	void SetUntouchable(bool bOn) { bUntouchable = bOn; }

	/** The admin panel's god mode (D043): blows land and are shown, but none takes its last point of health. */
	void SetUndying(bool bOn) { bUndying = bOn; }
	bool IsUndying() const { return bUndying; }

	/** Health coming back by itself (a creature on its way home): no healer, no line in the log. */
	void Restore(float Amount);

	void ApplyStun(float Seconds, FName SkillId = NAME_None);

	/** Mark that the unit fought just now (a creature that notices someone is in combat before the first blow). */
	void TouchCombat();

	/** The fight is over for this unit now (a creature back at home). */
	void EndCombat();

	float GetSecondsDead() const { return SecondsDead; }
	float GetReviveDelay() const;
	const FBSCreatureSpec* GetCreatureSpec() const { return bCreature ? &Creature : nullptr; }
	/** A creature other creatures go for (the Lost Lamb among Driftstones). */
	bool IsPrey() const { return bCreature && Creature.bPrey; }

	// ------------------------------------------------------------------ what the interface binds

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatTargetChanged OnTargetChanged;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatHealthChanged OnHealthChanged;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatCastStarted OnCastStarted;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatCastEnded OnCastEnded;

	/** This unit dealt damage. */
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatDamageDealt OnDamageDealt;

	/** This unit took damage. */
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatDamageDealt OnDamageTaken;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatHealed OnHealed;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatDied OnDied;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatRevived OnRevived;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatExperienceGained OnExperienceGained;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatLootReceived OnLootReceived;

	/** A skill was asked for and did not start: out of range, on cooldown, ... */
	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatSkillRefused OnSkillRefused;

	UPROPERTY(BlueprintAssignable, Category = "Combat")
	FBSCombatStateChanged OnCombatStateChanged;

	FBSCombatProvoked OnProvoked;
	/** A skill's hold reached this unit (a stun, a root or a slow), by whom, which skill, and whether it took or was refused: a hold that does no damage has no blow to tell it (skills-001, the trees test). */
	FBSCombatHeld OnHeld;

private:
	/** Online: on a client the network code puts the server's state into the unit and plays its clips. */
	friend class UBSNetUnitComponent;

	/** Added to the name plate's place (one who sits has his head elsewhere). */
	FVector PlateOffset = FVector::ZeroVector;
	float BodyFront = 0.f;
	float BodyBack = 0.f;
	float BodyHalfWidth = 0.f;
	const FBSSkillSpec* FindSkill(int32 Slot) const;
	/** Room: cm more on a skill's reach and less under its shortest (the server's check of a player's request). */
	EBSSkillResult CheckSkill(const FBSSkillSpec& Skill, UBSCombatComponent*& OutTarget, bool bSwing, float Room = 0.f) const;
	void StartSkill(const FBSSkillSpec& Skill, UBSCombatComponent* SkillTarget, bool bSwing);
	float CooldownScale() const;
	void StartSkillCooldown(const FBSSkillSpec& Skill);
	void ReleaseSkill(const FBSSkillSpec& Skill, UBSCombatComponent* SkillTarget, float Delay);
	/** Seconds into a skill's clip at which it hits: the clip's own (hero_clips.json) for a hero, the settings' swing otherwise. */
	float HitSecondsOf(const FBSSkillSpec& Skill) const;
	bool HasHeroClips() const;
	void Die(UBSCombatComponent* Killer);
	bool PlayClip(FName Clip, float Rate = 1.f) const;
	bool HoldClip(bool bHold) const;
	void StopClip() const;
	void RecomputeHealth(bool bFill);
	UBSCombatSubsystem* GetCombat() const;
	bool Knows(const FBSSkillSpec& Skill) const;
	void TeachUpToLevel();
	/** A hero's level and what he wields, as a factor on what a skill does; 1 for a creature. */
	float HeroPower() const;
	TSet<FName> Taught;
	/** The class's skills, the tree's skills, ranks and talents he holds, and his race's ability, as one list (Skills). */
	void RebuildSkills();
	/** The race his body's identity names, or the test's stand-in: rebuilds his skills and health when it changes. */
	void ReadRace();
	/** A skill as it is used now: an armed use (empower) has its cast time and its damage. */
	FBSSkillSpec Armed(const FBSSkillSpec& Skill) const;
	/** A share more greatest health from his talents (Iron Patience) and his race's trait. */
	float HealthBonusShare() const;
	/** Mixed aiming: the aim of the next use (SetNextAim), the one kept from a skill's start to its release, and a free swing waiting for its hit moment. */
	FBSSkillAim NextAim;
	bool bHasNextAim = false;
	FBSSkillAim CastAim;
	FBSSkillAim ReleaseAim;
	/** The aim CheckSkill reads while UseSkill asks it (a friend under the pointer). */
	const FBSSkillAim* CheckingAim = nullptr;
	bool bTargetPicked = false;
	FBSSkillSpec FreeSwingSkill;
	float FreeSwingLeft = -1.f;
	/** The free swing lands now: on the nearest enemy in its arc, or on nobody. */
	void LandFreeSwing();
	/** The facing a fan or a line lies along: the aim's foe within the help angle, else the hero's facing. */
	FVector ShapeAhead(const FBSSkillAim& Aim, float Reach) const;
	FName PreferredBranch;
	FName RaceId;
	FName RaceForTest;
	FBSRaceSpec RaceSpec;
	bool bHasRace = false;
	/** The empower rules of the talents he holds, and the armed uses that are waiting (skill id to seconds, cast time, factor). */
	TArray<FBSEmpowerRule> EmpowerRules;
	struct FArmedUse
	{
		float Left = 0.f;
		float CastTime = -1.f;
		float DamageMultiplier = 1.f;
	};
	TMap<FName, FArmedUse> ArmedUses;
	float TalentHealthShare = 0.f;
	float DamageBuffLeft = 0.f;
	float DamageBuffMultiplier = 1.f;
	float MarkLeft = 0.f;
	float MarkMultiplier = 1.f;
	float HoldGuardLeft = 0.f;
	/** The heal of a ward that broke (Last Glow), given after the blow that broke it, and only to the living. */
	void HealOfBrokenWard(float Heal, UBSCombatComponent* Healer, FName SkillId);
	/** A shell that heals its wearer when it ends (Last Glow): how much, and from whom. */
	float AbsorbHealAtEnd = 0.f;
	FName AbsorbSkillId;
	TWeakObjectPtr<UBSCombatComponent> AbsorbHealer;
	void EndAbsorb(bool bBroken);
	float GearPower = 1.f;
	FBSGearBonus GearBonus;
	FBSBlessingScale Blessing;
	TWeakObjectPtr<UBSCombatComponent> CreditTo;
	/** One hero's own (SetOnlyFor): his unit, and that it was given one at all. */
	TWeakObjectPtr<UBSCombatComponent> OnlyFor;
	bool bOnlyForOne = false;
	TWeakObjectPtr<UBSCombatComponent> Tagger;
	// The current encounter only. A wipe starts a fresh clock and contribution list.
	float BossSeconds = 0.f;
	TMap<TWeakObjectPtr<UBSCombatComponent>, float> BossCredit;
	TWeakObjectPtr<UBSCombatComponent> LastBoss;
	void CreditBossFight(UBSCombatComponent* Hero, float Points);

	/** Online, on a client: the number of its last request for a skill, and what the server says of them (NoteSkillAsks). */
	int32 SkillAskSerial = 0;
	int32 SkillAskDone = 0;
	int32 SkillAskCasting = 0;

	// Who it is.
	FString UnitName;
	FName ClassId;
	FName CreatureId;
	int32 Level = 1;
	EBSFaction Faction = EBSFaction::Heroes;
	bool bCreature = false;
	bool bPlayer = false;
	bool bDeathClipPlayed = false;
	bool bAttackable = true;
	FBSCreatureSpec Creature;
	TArray<FBSSkillSpec> Skills;

	// How it is.
	float Health = 100.f;
	float MaxHealth = 100.f;
	float Resource = 0.f;
	float MaxResource = 0.f;
	bool bDead = false;
	bool bInCombat = false;
	bool bUntouchable = false;
	bool bUndying = false;
	float CombatLeft = 0.f;
	float SecondsDead = 0.f;
	int32 Experience = 0;
	/** GiveExperience's From while its event fires. */
	FString ExperienceFrom;

	// What is done to it.
	// Provenance only. Membership always comes from the rule clocks below.
	struct FStatusSource
	{
		FName Skill;
		float Total = 0.f;
	};
	FStatusSource StunSource, RootSource, SlowSource, GuardSource, WardSource, DamageSource;
	float StunLeft = 0.f;
	float RootLeft = 0.f;
	/** An administrator's hold (wave 1b): frozen refuses movement, muted refuses chat. Never saved, never replicated. */
	bool bStaffGuard = false;
	bool bAdminFrozen = false;
	bool bAdminMuted = false;
	float SlowLeft = 0.f;
	float SlowShare = 1.f;
	float GuardLeft = 0.f;
	float GuardMultiplier = 1.f;

	// What it does.
	TWeakObjectPtr<UBSCombatComponent> Target;
	bool bCasting = false;
	FBSSkillSpec CastSkill;
	TWeakObjectPtr<UBSCombatComponent> CastTarget;
	float CastLeft = 0.f;
	float CastTotal = 0.f;
	float GlobalCooldownLeft = 0.f;
	/** Seconds left and the length of the cooldown, by skill id. */
	TMap<FName, FVector2D> Cooldowns;
	/** The optional part of Drawn Shot. A tap still plays the normal cast. */
	static constexpr float MaxExtraDraw = .7f;
	float ExtraDraw = 0.f;
	double WardHitTime = -100.;
	bool bDrawKey = false;
	bool bBowPaused = false;
	void PauseBow(bool bPause, bool bSnap = false);
	float DrawDelay(float DeltaTime);
	/** A dead body's death clip is held on its last pose from this moment. */
	float DeathHoldLeft = -1.f;
	bool bCastIsAuto = false;
	bool bCastIsTell = false;

	// ---- a shell of absorbed damage
	float AbsorbLeft = 0.f;
	float AbsorbSecondsLeft = 0.f;

	// ---- a charge, a dash, a leap
	void StartDash(const FBSSkillSpec& Skill, UBSCombatComponent* At);
	void TickDash(float DeltaTime);
	void StartPush(const UBSCombatComponent& Source, float Distance);
	void TickPush(float DeltaTime);
	FVector PushDirection = FVector::ZeroVector;
	float PushRemaining = 0.f;
	float PushClock = 0.f;
	/** One frame of the dash's way from Here: the place it reaches, and why it goes no further (it is there, a wall,
	 *  the ground's end). The rules' dash and the show of one on the hero's own client (online) both go by it. */
	FVector DashStep(const ACharacter& Body, const FVector& Here, float DeltaTime, bool& bArrived, bool& bWall, bool& bLedge) const;
	/** Online, on the hero's own client: the show of a dash the server runs. */
	void TickShownDash(float DeltaTime);
	bool bShowsDash = false;
	/** When the show ends by itself (this machine's real clock, FPlatformTime::Seconds: a stall of the machine counts). */
	double ShownDashEndsAt = 0.0;
	/** One blow of a skill on its way to one unit (the delay, the roll, the critical hit). */
	void AddHit(const FBSSkillSpec& Skill, UBSCombatComponent* At, float Delay, bool bFlies);
	bool bDashing = false;
	FBSSkillSpec DashSkill;
	TWeakObjectPtr<UBSCombatComponent> DashAt;
	FVector DashTo = FVector::ZeroVector;
	FVector DashFrom = FVector::ZeroVector;
	float DashLeft = 0.f;
	float PushOffLeft = 0.f;
	/** The last place of this dash where his body was free (IsPlaceFree) and on ground he can walk: where a dash
	 *  that stops inside a body or a wall goes back to. */
	FVector DashFree = FVector::ZeroVector;
	bool bDashFreeKnown = false;
	/** The dash began on the ground: it keeps to ground he could walk on and stops where that ends. */
	bool bDashOnGround = false;
	float DashCutAfter = 0.f;
	/** A dash through passes bodies: what the capsule answered other bodies before it, given back when the dash ends. */
	bool bDashPassesBodies = false;
	TEnumAsByte<ECollisionResponse> DashBodyResponse = ECR_Block;
	void SetDashPassesBodies(bool bPass);
	/** The dash ends where it stands: the bodies answered again, nothing more of it ticks. (bTellEnd false: the caller
	 *  says OnDashChanged itself, after what the dash came for: its blow, and the turn to the foe it went through.) */
	void EndDash(bool bTellEnd = true);
	bool bTellDone = false;
	bool bAutoAttack = false;
	/** The plain attack is off, and a cast it began is given up: the one way it ends, whatever ended it. */
	void StopAutoAttack();
	float AutoAttackLeft = 0.f;
	/** What the plain attack's last try met (GetAutoAttackWait). */
	EBSSkillResult AutoAttackWait = EBSSkillResult::Started;
	/** HoldAutoAttack: no swing begins, and a cast the plain attack began does not end, until this frame has passed. */
	uint64 AutoAttackHeldUntil = 0;
	uint32 AttackOrders = 0;
	/** When the plain attack was last switched off (the world's seconds; ResumeAutoAttack). */
	double AutoAttackStoppedAt = 0.0;
	TArray<FBSPendingHit> PendingHits;
};
