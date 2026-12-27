#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerState.h"
#include "BSTypes.h"
#include "BSPlayerState.generated.h"

enum class EBSPartyPart : uint8;

/**
 * A player in the online game: who his hero is, as the server checked it (online, stage 1).
 *
 * The identity lives here and not on the hero because a login comes before the hero exists and a hero can be made
 * again. The server sets it; every client gets it; each side then dresses the hero from it, in whatever order the
 * hero and this state arrive (UBSNetHeroComponent). In single player nothing sets it and nothing reads it.
 */
UCLASS()
class BROKENSKY_API ABSPlayerState : public APlayerState
{
	GENERATED_BODY()

public:
	/** The server's: the identity it checked becomes this player's, and goes to every client. */
	void SetHero(const FBSHeroIdentity& Checked);

	/** Private estimate for the experience tooltip. Calculated on the realm. */
	UPROPERTY(Replicated)
	int32 RestedBonus = 0;

	UPROPERTY(Replicated)
	float SpellMana = 100.f;
	double ManaUpdatedAt = -1.;
	void RefreshMana();

	/** Who the hero is. Empty until the server has set it (HasHero is false). */
	const FBSHeroIdentity& GetHero() const { return Hero; }

	/** 0 until an identity is set, and another number each time it changes: what a hero compares to know it is dressed. */
	uint8 GetHeroSerial() const { return HeroSerial; }
	bool HasHero() const { return HeroSerial != 0; }

	/** None, a member of a group, the one who leads it, or who leads AI players only (Party/BSPartyBook.h): all that another
	 *  player may know of his group, so that a menu offers what can be asked of him. Who is in it goes to its members only. */
	EBSPartyPart GetGroupPart() const { return static_cast<EBSPartyPart>(GroupPart); }

	/** The server's (its parties say it, Party/BSPartySubsystem.h). */
	void SetGroupPart(EBSPartyPart Part);

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

private:
	UPROPERTY(Replicated)
	FBSHeroIdentity Hero;

	UPROPERTY(Replicated)
	uint8 HeroSerial = 0;

	/** EBSPartyPart. */
	UPROPERTY(Replicated)
	uint8 GroupPart = 0;
};
