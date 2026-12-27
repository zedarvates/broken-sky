#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSCombatTypes.h"
#include "BSNetCombat.generated.h"

class APawn;
class UBSCombatComponent;
class UBSNetUnitComponent;

/** What the server found for a circle's middle a client sent (UBSNetCombatSubsystem::FindAimGround). */
struct FBSNetAimGround
{
	/** The ground the circle lies on. */
	FVector Point = FVector::ZeroVector;
	/** Where the search straight down began. */
	FVector From = FVector::ZeroVector;
	/** The way out of the thing the place sent is deepest in, as the search took it (zero: it touches nothing). */
	FVector Out = FVector::ZeroVector;
	/** How far a ball of Ball cm at the place sent must go to be out of that thing (under 0: it touches nothing). */
	float Depth = -1.f;
	static constexpr float Ball = 1.f;
	/** That thing is the land ... */
	bool bLand = false;
	/** ... and its slope there was read from the land itself (a line straight through the place sent), ... */
	bool bRead = false;
	/** ... or, where no such line met it, the engine's way out led down, through the land: the search turned it round. */
	bool bTurned = false;
	/** The place touches nothing and lies under a surface with no inside, no further than the tolerance: the search
	 *  began just clear of that surface (bRead: its slope was read from it; bLand: it is the land). */
	bool bUnder = false;
};

/**
 * The shared fight (online, stage 3; task online-003): combat and the creatures are the server's.
 *
 * On the server it hands what the combat subsystem tells everyone (a hit, a heal, a miss, a shot, a circle on the
 * ground) to the unit it is about, whose UBSNetUnitComponent sends it to the clients near it. It also takes the
 * players' requests of their own heroes ("combat.skill", "combat.target", "combat.cancel", "combat.release") and plays
 * them by the rules of single player, after checking them as if a cheater had sent them.
 *
 * On a client it routes what the player's own unit asks (UBSCombatComponent::AskServer) to the server.
 *
 * In single player it does nothing.
 */
UCLASS()
class BROKENSKY_API UBSNetCombatSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;

	/** The unit's network part, if it has one. */
	static UBSNetUnitComponent* NetOf(const UBSCombatComponent* Unit);

	/**
	 * The ground for a circle's middle sent by a client: straight under the place sent, searched from just outside
	 * whatever solid thing that place touches (BSNetCombat.cpp's ReadAim says the rule in full). False: no place for a
	 * circle (inside something solid, or over no ground). Asker: his own body is not in the way.
	 */
	static bool FindAimGround(const UWorld* World, const AActor* Asker, const FVector& Sent, FBSNetAimGround& Out);

	/** Tests only (a server started for tests): the server uses that slot for this hero as his key's request would,
	 *  with the same counts (combat.started_..., combat.skill_refused_...), but with no request and no ask of his
	 *  client's. True when the skill started. (BSNetSkillNear: at the moment a unit stands within a reach of him.) */
	static bool UseForTest(APawn* Hero, int32 Slot);

	/** The server counts the pair in both directions. Realm accounts survive reconnects. */
	bool AllowDuelReward(const UBSCombatComponent* First, const UBSCombatComponent* Second);
	bool TakeLootPriority(UBSCombatComponent* Unit);

private:
	TMap<TPair<int64, int64>, double> DuelWins;
	struct FLootTag
	{
		TWeakObjectPtr<UBSCombatComponent> Owner;
		double At = -1.0;
	};
	TMap<TWeakObjectPtr<UBSCombatComponent>, FLootTag> LootTags;

	UFUNCTION()
	void HandleTagReset(UBSCombatComponent* Unit, bool bInCombat);

	/** Once for the whole process: the requests' handlers and the client's route for the player's asks. */
	static void RegisterOnce();

	UFUNCTION()
	void HandleHit(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId, bool bKilled, bool bCritical);

	UFUNCTION()
	void HandleHeal(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId);

	UFUNCTION()
	void HandleMiss(UBSCombatComponent* Source, UBSCombatComponent* Target, FName SkillId, EBSMissKind Kind);

	UFUNCTION()
	void HandleGround(UBSCombatComponent* Source, FName SkillId, FVector Location, float Radius, float Seconds);

	/** Tests: what a hero's ring picked, from the list its blows were queued for (combat.ring_...). */
	void HandleRingPicked(const UBSCombatComponent* Source, const FBSSkillSpec& Skill, const TArray<UBSCombatComponent*>& Picked);
};
