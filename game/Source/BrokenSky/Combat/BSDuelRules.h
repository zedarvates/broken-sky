#pragma once

#include "CoreMinimal.h"
#include "BSCombatTypes.h"
#include "Components/ActorComponent.h"
#include "BSDuelRules.generated.h"

class APawn;
class APlayerController;
class UBSCombatComponent;

/** Per-body preferences. The server creates this component on demand, never from a client-supplied actor. */
UCLASS()
class BROKENSKY_API UBSDuelRules : public UActorComponent
{
	GENERATED_BODY()

public:
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	static bool SetChoice(APlayerController* From, APawn* Body, bool bCombat, int32 Choice);
	static bool CanFight(const UBSCombatComponent* First, const UBSCombatComponent* Second);
	static EBSSkillResult Strike(UBSCombatComponent* Attacker, UBSCombatComponent* Target, const FBSSkillSpec& Skill);
	static bool LocksXP(const UBSCombatComponent* Unit);
	static int32 LevelCap(const UBSCombatComponent* Unit, int32 RealmCap);
	static int32 Overflow(UBSCombatComponent* Unit, int32 Current, int32 Award, int32 Need);
	static void ResolveKill(UBSCombatComponent* Winner, UBSCombatComponent* Defeated);

private:
	UPROPERTY(Replicated)
	uint8 Consent = 0;

	bool bLockXP = false;
	double NextStrike = 0.0;
};
