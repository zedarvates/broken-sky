#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "BSTravelComponent.generated.h"

/** Why a hero may not travel now (none: he may). */
UENUM()
enum class EBSTravelRefusal : uint8
{
	None,
	NoHero,
	/** The destination is not in the data, or its sign does not stand in this world. */
	NoSign,
	Dead,
	/** In a fight (UBSCombatComponent::IsInCombat). */
	Fight,
	/** Not standing at a sign of the level (within its reach). */
	Far,
	/** The destination's sign has not been reached yet. */
	Locked,
	/** The destination is the sign he stands at. */
	Here,
	/** A trip of his is under way already. */
	Busy,
	/** In the air: falling, jumping or gliding. */
	Air,
	/** Nobody can stand at the destination's arrival point now (a crowd round it): he is not moved. */
	Room, Fare
};

/** A destination of the data (Content/BrokenSky/Data/travel.json, "destinations"); its sign is placed in the level by the
 *  same tool (Tools/Travel/make_travel.py). */
struct FBSTravelDestination
{
	FName Id;
	/** "Dawnglade": a whole text of the game (looked up where it is drawn and where its sign is painted). */
	FString Name;
	/** The design's place it stands for (places.json) and its region. */
	FName Place;
	FName Region;
	/** Open from the start (Dawnglade): every other one unlocks when the hero first reaches its sign. */
	bool bOpen = false;
	/** The sign's post's foot on the ground, and its yaw (its arm, +Y, points at the way). */
	FVector Sign = FVector::ZeroVector;
	float SignYaw = 0.f;
	/** Where a traveller arrives (on the way's middle line past the sign; the ground there) and the way he faces. */
	FVector Arrive = FVector::ZeroVector;
	float ArriveYaw = 0.f;
	FName Way;
	FString What;
};

/** Everything of travel.json. */
struct FBSTravelData
{
	/** How near (flat) a hero's feet stand to a sign's post for F to reach it. */
	float ReachCm = 380.f;
	/** How near the hero comes to a sign for its destination to unlock. */
	float FoundCm = 900.f;
	/** The tag of the signs' actors in the level (the second tag is the destination's id). */
	FName LevelTag;
	TArray<FBSTravelDestination> Destinations;

	const FBSTravelDestination* Find(FName Id) const { return Destinations.FindByPredicate([Id](const FBSTravelDestination& Each) { return Each.Id == Id; }); }
};

/**
 * One hero's fast travel (UBSTravelSubsystem keeps the rules): the destinations he has unlocked, and his trip while it
 * is under way. The subsystem puts one on every player's hero where the rules run (single player, the server) and on the
 * player's own hero on a joined client, where it holds what the server said, for the map.
 */
UCLASS(ClassGroup = (BrokenSky))
class BROKENSKY_API UBSTravelComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBSTravelComponent();

	/** The destinations whose sign he has reached (the ones open from the start are not listed: they are always open). */
	TSet<FName> Unlocked;

	/** A realm server: his record was read (or begun); until then nothing he passes counts. */
	bool bRead = false;
	/** A realm server: his client is told all of it, without a word to the player, once it hears of its hero. */
	bool bTellAll = false;

	/** A trip under way: the screen is coming, or (on a joined client) the server has been asked and has not answered,
	 *  or has answered and his place has not come yet. TravelSince is real time (FPlatformTime::Seconds). */
	bool bTravelling = false;
	FName Going;
	double TravelSince = -1000.0;
	/** Counted up at each trip begun: a screen's late action, or a hold, of an older trip is not this one's. */
	int32 TripSerial = 0;
	/** A joined client: the server said he arrived, at AwaitAt (his feet); the trip ends when he stands there (the
	 *  server's correction of his place may come after its word), or AnswerSeconds after the word. */
	bool bAwaitPlace = false;
	FVector AwaitAt = FVector::ZeroVector;
	double AwaitSince = 0.0;

	/** Counted up at each unlock, each arrival and each refusal: the interface and the tests see each once. */
	int32 Serial = 0;
	int32 Arrivals = 0;
	int32 RefusalSerial = 0;
	EBSTravelRefusal LastRefusal = EBSTravelRefusal::None;
	/** The last trip: from which sign to which destination; his place and yaw where he stood after it (for the tests). */
	FName LastFrom;
	FName LastTo;
	FVector LastArrivedAt = FVector::ZeroVector;
	float LastArrivedYaw = 0.f;
	bool bLastGotOff = false;
};
