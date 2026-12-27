#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSCombatTypes.h"
#include "BSCreatureSubsystem.generated.h"

class ABSCreature;
class APawn;
class UBSCombatComponent;
enum class EBSFollowWay : uint8;

DECLARE_MULTICAST_DELEGATE_ThreeParams(FBSFollowerNews, const ABSCreature* /*Creature*/, const UBSCombatComponent* /*Leader*/, EBSFollowWay /*Way*/);

/** One creature's place in a camp: where it lives, its body if it has one now, and when it comes back after dying. */
struct FBSCreatureSlot
{
	FVector Home = FVector::ZeroVector;
	TWeakObjectPtr<ABSCreature> Body;
	bool bDead = false;
	double RespawnAt = 0.0;
	double CorpseUntil = 0.0;
	bool bBossNoticePending = false;
	int32 Mate = INDEX_NONE;
	/** Its home has been looked at on the ground (not in water, not on a steep face, not down a drop). */
	bool bPlaced = false;
	/** No ground under its home on this level: not tried again before this time. */
	double RetryAt = 0.0;
};

/** A camp: one kind of creature, a centre, a radius and so many of them. */
struct FBSCreatureCampState
{
	FName CreatureId;
	FName Place;
	FVector Centre = FVector::ZeroVector;
	float Radius = 1000.f;
	TArray<FBSCreatureSlot> Slots;
	/** A herd: struck, they all run; now and then they all gallop a loop inside the camp. */
	bool bHerd = false;
	double NextHerdRun = 0.0;
	/** Two and two live beside each other. */
	bool bPairs = false;
	/** How far apart they (or the pairs) live where the camp has room; 0: a few steps. */
	float Spacing = 0.f;
	/** For the log: homes looked at on the ground, how many of them were moved and why, how many found no better place, the ground's lowest and highest. */
	int32 Placed = 0;
	int32 Moved = 0;
	int32 Unfit = 0;
	FString MovedWhy;
	float LowZ = 0.f;
	float HighZ = 0.f;
	/** The camp's own level (the design's spawn "level", a quest's); 0: the kind's (wolf-001). */
	int32 Level = 0;
	/** Made once for a quest (an ambush, wolf-001): its dead do not come back, and when the last corpse is taken away
	 *  the camp is gone. Found again by its tag. */
	bool bOnce = false;
	FName Tag;
	/** Its creatures turn back no nearer than this to where they were made (an ambush runs out to the lamb). */
	float LeashAtLeast = 0.f;
	/** Online: its creatures are this hero's own (ABSCreature::SetQuestHero), each from the moment it is made. With him
	 *  gone no body is made. OnlyForPlayer: the player whose hero that is, named when the camp is made. A body is made,
	 *  and sent, only while that player has that hero: one made after the hero changed hands would have been the new
	 *  player's (the judge's third read). */
	TWeakObjectPtr<APawn> OnlyFor;
	TWeakObjectPtr<class AController> OnlyForPlayer;
	bool bOnlyForOne = false;
	/** When one of a pack was last heard howling, and when the camp may howl next (wolf-001). */
	double NextHowl = 0.0;
};

/**
 * The zone's creatures: camps from design/creatures.json (each kind's "spawns"), kept as counts and timers and
 * given bodies only near the player. A creature that dies lies for a while, is taken away, and a new one stands
 * in the camp after the kind's respawn time. On a level named in UBSCombatSettings::CampMaps the camps of the
 * kinds named in CampCreatures are there when play begins; anywhere else a test asks for them.
 * A herd (the design's "group") is kept together here: one struck and they all run, and every few minutes
 * they gallop a loop inside their camp.
 */
UCLASS()
class BROKENSKY_API UBSCreatureSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UBSCreatureSubsystem* Get(const UObject* WorldContext);

	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** A camp of Count creatures of a kind within Radius of Centre. Returns its index, -1 if the kind is unknown. */
	int32 AddCamp(FName CreatureId, const FVector& Centre, float Radius, int32 Count, FName Place = NAME_None, int32 Level = 0);

	/**
	 * A camp made once for a quest (wolf-001: an ambush of two wolves on the lamb's way): Count of a kind at Level (0: the
	 * kind's own), made at once wherever a player is near, never back when they die, gone when the last corpse is taken
	 * away. Its creatures turn back no nearer than LeashAtLeast to Centre. Tag names it for the calls below. OnlyFor
	 * (online): they are that hero's own, sent to his client alone and met by nothing that is not his. OnlyForPlayer:
	 * the player they are for (his quest book's; none named: whoever has that hero now). No body is made while another
	 * player has the hero.
	 */
	int32 AddOnceCamp(FName CreatureId, const FVector& Centre, float Radius, int32 Count, int32 Level, FName Tag, float LeashAtLeast, APawn* OnlyFor = nullptr,
		class AController* OnlyForPlayer = nullptr);

	/** The bodies of the camps with this tag (the living only, or the dead too), and how many of them are not dead yet
	 *  (with a body or still to be made). */
	void GetTaggedBodies(FName Tag, TArray<ABSCreature*>& OutBodies, bool bLivingOnly = true) const;
	int32 CountTaggedAlive(FName Tag) const;
	bool HasTagged(FName Tag) const;

	/** Every camp with this tag goes, its bodies with it (a quest given up, a step begun again). How many camps. */
	int32 RemoveTagged(FName Tag);
	/** The sun's height in degrees as the howls read it (a test's line). */
	float GetSunDegreesNow() { return GetSunDegrees(GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0); }

	/** The camp a creature's body belongs to (its tag, its level), or null. */
	const FBSCreatureCampState* FindCampOf(const ABSCreature* Body) const;

	/** The others of a creature's camp that have a living body, not counting itself. */
	void GetCampMates(const ABSCreature* Body, TArray<ABSCreature*>& OutMates) const;

	/** The camps the design gives the kinds named in the settings (all kinds if none is named). Returns how many camps. */
	int32 StartDesignCamps();

	/** Every creature and camp goes. */
	UFUNCTION(BlueprintCallable, Category = "Creatures")
	void ClearAll();

	/** The living creatures with a body within Radius of a point, nearest first. */
	UFUNCTION(BlueprintCallable, Category = "Creatures")
	void GetCreaturesNear(FVector Origin, float Radius, TArray<ABSCreature*>& OutCreatures) const;

	/** The nearest living creature of a kind with a body within Radius of a point (any kind if the id is none), or null. */
	UFUNCTION(BlueprintCallable, Category = "Creatures")
	ABSCreature* FindNearestOfKind(FName CreatureId, FVector Origin, float Radius) const;

	UFUNCTION(BlueprintPure, Category = "Creatures")
	int32 GetCampCount() const { return Camps.Num(); }

	/** One of a herd was struck from Threat: all of its camp that can run do, to the camp's far side. Returns how many run. */
	int32 AlarmCamp(const ABSCreature* Struck, const FVector& Threat);

	/** Every herd with bodies in the level gallops its loop now. Returns how many herds run. */
	int32 StartHerdRuns();

	void LogStatus() const;

	/**
	 * A dead creature of this kind is due again within Seconds at the latest (never later than its own time). For a quest
	 * that has just begun to ask for what only this creature carries: the hero is not left before an empty camp for the
	 * five minutes of its usual return. At most Most of them, and a kind is hurried only once in its own respawn time: a
	 * quest given up and taken again after every kill does not bring its creature back every half minute. How many were hurried.
	 */
	int32 HurryBack(FName CreatureId, float Seconds, int32 Most = 1);

	/** One line for each camp: where it is, how many live there, how their homes sit on the ground (BSCombatGrounds). */
	void LogGrounds() const;

	/** Every living creature of a kind (any kind if none) with a body within Radius of Origin fights Target now. Returns how many. */
	int32 EngageAll(FName CreatureId, const FVector& Origin, float Radius, UBSCombatComponent* Target);

	/**
	 * A creature that follows a unit stopped (its leader rides, or it is lost behind him) or came again. Logged,
	 * announced through OnFollowerNews, and for the player's own follower said on the screen: the red line when it
	 * stops, a toast when it is with him again. Called by the creature when its way changes.
	 */
	void NoteFollower(const ABSCreature* Creature, const UBSCombatComponent* Leader, EBSFollowWay Way, float Distance);

	/** The player's screen: his follower stopped (the red line) or came again (a toast). */
	void ShowFollowerNews(FName CreatureId, const FString& Name, EBSFollowWay Way);

	/** The words the screen is given for a follower's news. */
	static FString FollowerLine(const FString& Name, EBSFollowWay Way);

	FBSFollowerNews OnFollowerNews;

	/** The cost measures on or off for every creature, now and for those made later (a test compares the two). */
	void SetSaving(bool bOn);

	/** The slowest making of a creature's body since the level began, in milliseconds, and how many were made. */
	float GetWorstBodyMs() const { return WorstBodyMs; }
	int32 GetBodiesMade() const { return BodiesMade; }

private:
	UFUNCTION()
	void HandleUnitDied(UBSCombatComponent* Unit, UBSCombatComponent* Killer);

	bool SpawnBody(FBSCreatureCampState& Camp, FBSCreatureSlot& Slot);
	/** The herd gallops one loop round the camp's middle and stops where it began. Returns how many run. */
	int32 StartHerdRun(FBSCreatureCampState& Camp);
	/**
	 * Those of a camp that could run now, the middle of them, and each one's place beside the others: where it
	 * stands as seen from the middle, drawn in so that none is further out than the settings' HerdSpread.
	 */
	void GatherHerd(const FBSCreatureCampState& Camp, TArray<ABSCreature*>& OutHerd, FVector& OutMiddle, TArray<FVector>& OutPlaces) const;
	FVector PickHome(const FBSCreatureCampState& Camp) const;
	/** A home for one slot: beside its mate's for one of a pair, else PickHome. */
	FVector HomeFor(const FBSCreatureCampState& Camp, int32 SlotIndex) const;
	/** True if a creature can live at Home: ground there, not steep, not deep water, not far above or below the camp's middle. */
	bool CheckHome(const FBSCreatureCampState& Camp, const FVector& Home, FVector& OutGround, const TCHAR*& OutWhy) const;
	bool TraceGround(const FVector& At, FVector& OutGround, FVector* OutNormal = nullptr) const;
	/** The packs that howl (wolf-001): while the sun stands lower than the settings' HowlSunBelow, now and then one of a
	 *  camp at peace howls and the others of it answer a moment later. */
	void TickHowls(double Now);
	/** The sun's height in degrees (the level's atmosphere sun), looked at every few seconds; 90 if there is none. */
	float GetSunDegrees(double Now);
	float SunDegrees = 90.f;
	double NextSunLook = 0.0;

	/** Every look's mesh, coats and animation class, loaded before play begins and kept, so the first body of a kind loads nothing. */
	UPROPERTY()
	TArray<TObjectPtr<UObject>> HeldLooks;

	float WorstBodyMs = 0.f;
	int32 BodiesMade = 0;

	TArray<FBSCreatureCampState> Camps;
	/** When a kind was last hurried back for a quest (HurryBack), by the world's seconds. */
	TMap<FName, double> HurriedAt;
	bool bStartChecked = false;
	bool bBoundDeaths = false;
	double NextLook = 0.0;
};
