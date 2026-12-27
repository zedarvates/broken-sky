#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/NetSerialization.h"
#include "BSNetRequests.h"
#include "BSNetHeroComponent.generated.h"

/** A hero's right to ride, as the server holds it from his book (UBSQuestSubsystem::RideRightOf), for his own client. */
USTRUCT()
struct FBSNetRideRight
{
	GENERATED_BODY()

	/** False until the server has his book (and on every machine but the server and his own client). */
	UPROPERTY()
	bool bKnown = false;
	UPROPERTY()
	bool bMay = true;
	/** The mount he chose (none: the stable's first, DefaultMountId). */
	UPROPERTY()
	FName OwnMount;

	bool operator==(const FBSNetRideRight& Other) const { return bKnown == Other.bKnown && bMay == Other.bMay && OwnMount == Other.OwnMount; }
	/** All three in one, so that his client never pairs a new right with an older choice, or the other way round. */
	bool NetSerialize(FArchive& Ar, class UPackageMap* Map, bool& bOutSuccess);
};

template<>
struct TStructOpsTypeTraits<FBSNetRideRight> : public TStructOpsTypeTraitsBase2<FBSNetRideRight>
{
	enum
	{
		WithNetSerializer = true,
		WithIdenticalViaEquality = true,
	};
};

class ACharacter;
class AController;
class UBSGlideComponent;
class UBSHeroMovementComponent;
class UBSMountComponent;
class UBSSwimComponent;

/**
 * A hero's part in the online game (stage 1; the wiki page tech-online, steps 4, 7 and 8): what the other machines
 * must know of him besides where he is. Part of every hero; in single player it does not tick and does nothing.
 *
 * The hero's own client goes on doing everything as in single player: it gets on the mount, opens the wing, goes
 * afloat. This component watches what its hero does there and tells the server (the Server... requests below). The
 * server checks each request against what it holds of him, takes it, and sends it to the other clients as the
 * replicated state below; a request it refuses is undone on the hero's client (the Client... answers). On the server
 * and on the other clients the hero is "net-driven" (FBSNet::IsNetDriven): his mount, glide and swim components do
 * not decide anything there, they show what arrives.
 *
 * Why the hero's client leads and the server follows, and not the other way round as the first plan said: getting on
 * a mount moves the hero (a step aside, a higher capsule), and the client moves the hero. If the server went first,
 * its capsule and the client's would disagree for the length of the connection's delay, and every move in between
 * would be corrected.
 *
 * What arrives is applied in the tick, not in the moment it arrives: a hero can come with his state already set
 * (someone who joins while another rides), before he has begun play, and in any order with his player's identity.
 * The tick compares what is wanted with what is shown and puts it right.
 *
 * It is also where the server's movement check (UBSHeroMovementComponent) asks what the hero's state allows: his top
 * speed, his jump, whether he glides, whether a place is one to swim in.
 */
UCLASS(ClassGroup = (BrokenSky))
class BROKENSKY_API UBSNetHeroComponent : public UActorComponent
{
	GENERATED_BODY()

public:
	UBSNetHeroComponent();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// ---------------------------------------------------------------- what the server's movement check asks

	/** The fastest he may go over the ground in this way of moving: on foot, on his mount (at a gallop while the
	 *  server has him galloping), under the wing (bGlides), afloat. */
	float GetSpeedCeiling(EMovementMode Mode, bool bGlides) const;

	/** The speed up his jump gives him now (the mount's on a mount). */
	float GetJumpSpeed() const;

	/** The server holds him as gliding. */
	bool IsGlidingOnServer() const { return bGliding; }

	/** This machine has shown who he is by the player state he has now (his name, his race's body, his hair). */
	bool HasShownIdentity() const;

	/** The server would take a wing now (a move that says "gliding" before the request has come is believed then). */
	bool MayGlide() const;

	/** The server's: a move of his says he gallops. The gallop begins here as his request would begin it (in the
	 *  saddle, with the charge, which drains from now on); the request itself may come a moment later. */
	void NoteMoveGallops();

	/** Is a capsule with its middle here one that swims: in a water deep enough to swim, with its feet no higher
	 *  over the surface than he comes afloat at. */
	bool IsSwimPlace(const FVector& CapsuleMiddle, float HalfHeight) const;

	// ---------------------------------------------------------------- what the hero's own client puts into its moves

	bool OwnerGlides() const;
	bool OwnerGallops() const;

	/** For tests (BSNetCheat ride): the request his own call would send for this mount, whatever his client holds of his
	 *  right to ride (bOwnCall false: a test command's or the admin panel's request). The hero's own client only. */
	void TestAskMount(FName InMountId, bool bOwnCall);
	/** For tests (BSNetBookHold): his own client asks the server to hold his book unknown at his next request. */
	void TestAskBookHold(float Seconds);
	/** The server, for tests only (ServerTestBookHold): his next request for a mount finds his book unknown for so many
	 *  seconds from its coming, as for a body whose book has not come yet. 0: none armed. */
	float TestBookHoldSeconds = 0.f;
	/** For tests (BSNetCheat rideoff): the word his client sends when he wants no mount, sent alone. Own client only. */
	void TestAskMountOff();

	// ---------------------------------------------------------------- the hero's client to the server

	/** Serial: the client's count of its requests. A refusal names the request it answers, and one that answers
	 *  an older request than the client's last undoes nothing. StepFrom, StepEnd: the step aside the client made as he
	 *  got on, which the server makes too (UBSHeroMovementComponent::ServerTakeMountStep). bOwnCall: his own call (the H
	 *  key, the bar's button, Oswin's Whistle: UBSMountComponent::IsByOwnCall), which the server holds to his right to ride
	 *  and to his own mount; any other call (a test command, the admin panel) only a server started for tests takes. */
	UFUNCTION(Server, Reliable)
	void ServerMount(const FBSNetName& InMountId, uint8 Serial, const FVector_NetQuantize10& StepFrom, const FVector_NetQuantize10& StepEnd, bool bOwnCall);
	/** For tests (BSNetBookHold), heard only by a server started for tests: his next request for a mount finds his book
	 *  unknown for so many seconds from its coming (TestBookHoldSeconds). Sent on the hero's own channel, as ServerMount
	 *  is, so that it comes before the request that follows it. */
	UFUNCTION(Server, Reliable)
	void ServerTestBookHold(float Seconds);

	/** He began to get off (the clip plays); the body is still the rider's. */
	UFUNCTION(Server, Reliable)
	void ServerDismount();

	/** He is on his feet again: the body is the walker's. */
	UFUNCTION(Server, Reliable)
	void ServerMountOff();

	UFUNCTION(Server, Reliable)
	void ServerGallop(bool bOn, uint8 Serial);

	/** The panel's endless stamina (devpanel-001) on his own mount component, on or off: while it is on the server keeps
	 *  its own count of his gallop's charge full. Taken only where test tools are allowed (never in a public build), and
	 *  read as a cheater's might be: it changes nothing but his own charge here. Serial: his client's count of the
	 *  switch's changes (UBSMountComponent::GetGallopEndlessChanges), which the answer names. */
	UFUNCTION(Server, Reliable)
	void ServerGallopEndless(bool bOn, uint8 Serial);

	UFUNCTION(Server, Reliable)
	void ServerGlide(bool bOn, uint8 EndReason, uint8 Serial);

	/** The wing's bank (-127 left to 127 right), dive and flare (0 to 127), a few times a second. */
	UFUNCTION(Server, Unreliable)
	void ServerGlidePose(int8 Bank, int8 Dive, int8 Flare);

	// ---------------------------------------------------------------- the server to the hero's client

	/** The server did not take the mount: he is on his feet again. */
	UFUNCTION(Client, Reliable)
	void ClientMountRefused(uint8 Serial);

	/** Local server call after realm authorization. Never a client-to-server RPC. */
	bool SetRealmMount(FName Id);

	/** MountId replication skips the predicting owner, so send it this server decision explicitly. */
	UFUNCTION(Client, Reliable)
	void ClientRealmMount(FName Id);

	/** The server did not take the glide, or ended it itself: the wing closes. */
	UFUNCTION(Client, Reliable)
	void ClientGlideRefused(uint8 Serial);

	/** The server did not take the gallop (bSpent false: a refusal, Shift wants a fresh press), or its count of the
	 *  charge ran out (bSpent true): he rides on at a run, with this charge. Said why, not guessed from the charge. */
	UFUNCTION(Client, Reliable)
	void ClientGallopEnded(float ServerCharge, uint8 Serial, bool bSpent);

	/** The server's answer to ServerGallopEndless: whether it keeps his gallop's charge full now, and the charge as it
	 *  counts it. Taken only when it answers the client's last change of the switch; then his client keeps its own bar
	 *  full, or takes the server's charge (UBSMountComponent::SetGallopEndlessFromServer). */
	UFUNCTION(Client, Reliable)
	void ClientGallopEndless(bool bOn, uint8 Serial, float ServerCharge);

	/** The server's: its own count of his gallop's charge (0 to 1), and whether the panel's endless stamina keeps it full
	 *  (a test's guard line writes both: BSNetTools). */
	float GetServerGallopCharge() const { return ServerGallopCharge; }
	bool IsServerGallopEndless() const { return bServerGallopEndless; }

	// ---------------------------------------------------------------- an AI player's hero, which no player has (piece N)

	/** The dedicated server, for an AI player's body only: his own mount part gets him on and off by the crowd's choice
	 *  (UBSAIPlayerSubsystem::TellRiders), and this puts what that part says now in what every client is sent: the mount he
	 *  rides, that he is getting off it, that he is off it. It takes no mount's name, so nothing is shown that he does not
	 *  ride. No request reaches it. False, and nothing is changed: anywhere else, and for a hero a player has (his mount
	 *  goes by ServerMount, with its checks). */
	bool ServerShowCrowdMount();
	/** What every client is sent of his mount now: which he is on (none: on foot), and whether he is getting off it. */
	FName GetSentMount(bool& bOutGettingOff) const { bOutGettingOff = bGettingOff; return MountId; }
	/** The same for his wing: his own glide part flies him by the crowd's choice, and this puts what it says now in what every
	 *  client is sent: that he glides, with the bank, dive and flare it shows, or how his glide ended. (IsGlidingOnServer
	 *  says what was sent last.) */
	bool ServerShowCrowdGlide();

	/** One part of a test's line: mount, its state, gallop, glide and swim as this machine shows them. */
	FString DescribeState() const;

private:
	ACharacter* GetHero() const;
	UBSMountComponent* GetMount() const;
	UBSGlideComponent* GetGlide() const;
	UBSSwimComponent* GetSwim() const;
	UBSHeroMovementComponent* GetHeroMovement() const;
	mutable TWeakObjectPtr<UBSMountComponent> Mount;
	mutable TWeakObjectPtr<UBSGlideComponent> Glide;
	mutable TWeakObjectPtr<UBSSwimComponent> Swim;

	/** Is he an AI player's body on the dedicated server (a bot's player state, no player's controller, moved by the server
	 *  itself)? The one gate of the crowd's calls; a refusal is said once for a body. */
	bool IsCrowdBodyHere(const TCHAR* Call);
	bool bSaidNoCrowdBody = false;

	/** Who he is: from his player's state, whenever that changes or arrives. Every machine. */
	void TickIdentity();
	/** The hero's own client: what he does now against what the server was last told. */
	void TickOwner(float DeltaTime);
	/** Another player's hero on a client: what the server sent against what is shown. */
	void TickOther();
	/** The server: its own count of the gallop's charge, a mount that waits for his landing, a glide that ended on the ground. */
	void TickServer(float DeltaTime);
	/** The server: he gets on. False: refused (the mount component would not have it). Counted for tests by whose call it
	 *  was: mount.taken_own (his own), mount.taken_test (a test command's or the panel's). */
	bool TakeMount(FName InMountId, const FVector& StepFrom, const FVector& StepEnd, bool bOwnCall);
	/** The server: why he may not get on this mount now (the count of the refusal; OutWhy for the log), or null. Nobody
	 *  gets on in a fight or dead (mount.refused_fight), as in single player. His own
	 *  call is held to his right to ride and to his own mount, asked of his book at once (UBSQuestSubsystem::RideRightOf);
	 *  bOutUnknown when it cannot say yet (no book of his is served: a new body), and the request waits. Any other call
	 *  only a server started for tests takes. */
	const TCHAR* RideRefusal(FName InMountId, bool bOwnCall, FString& OutWhy, bool& bOutUnknown) const;
	/** The server: his right to ride and his own mount from his book (UBSQuestSubsystem::RideRightOf). False when it
	 *  cannot say: no book of his is served, or no quests are here at all and they are not switched off. */
	bool LookUpRideRight(bool& bOutMay, FName& OutOwnMount) const;

	// ---- What the server holds of him and sends to the other clients.

	/** The mount he is on; None on his feet. */
	UPROPERTY(Replicated)
	FName MountId;

	/** His right to ride and his own mount, as the server holds them from his book: to his own client only, both in one,
	 *  so that his bar shows the mount locked and his own call asks nothing until he may (TickOwner). */
	UPROPERTY(Replicated)
	FBSNetRideRight RideRight;

	/** He is getting off (the body is still the rider's). */
	UPROPERTY(Replicated)
	bool bGettingOff = false;

	UPROPERTY(Replicated)
	bool bGalloping = false;

	UPROPERTY(Replicated)
	bool bGliding = false;

	/** Why the last glide ended (EBSGlideEnd): a landing furls the wing later than a wing closed in the air. */
	UPROPERTY(Replicated)
	uint8 GlideEnd = 0;

	UPROPERTY(Replicated)
	int8 GlideBank = 0;

	UPROPERTY(Replicated)
	int8 GlideDive = 0;

	UPROPERTY(Replicated)
	int8 GlideFlare = 0;

	// ---- The hero's own client: what the server was last told, and its count of the requests.
	uint8 MountRequest = 0;
	uint8 GlideRequest = 0;
	uint8 GallopRequest = 0;
	FName SentMountId;
	bool bSentGettingOff = false;
	bool bSentGalloping = false;
	bool bSentGliding = false;
	/** The panel's endless stamina: his mount component's count of the switch's changes when the server was last told
	 *  (a change and its undoing between two ticks are told too, and an answer to an older change is not taken). */
	uint8 SentGallopEndlessChanges = 0;
	float PoseLeft = 0.f;

	// ---- Every machine: the identity that is on the hero now, and whether he was this machine's player's then.
	uint8 ShownIdentity = 0;
	/** The player state whose identity that was: each state counts its own serial from 1, so a hero given another state
	 *  (a body taken over, or a state made anew) can come with the same serial and another identity (the judge's fifth
	 *  read of lane fx's piece F). */
	TWeakObjectPtr<const APlayerState> ShownState;
	bool bShownLocal = false;

	// ---- Another player's hero: has anything been shown yet (one who joins while another rides sees him seated at once).
	bool bShownOnce = false;
	/** He is another's and this machine saves on him what nobody sees (FBSAnimCost::SaveOnOthersHero). */
	bool bSavesOnHim = false;

	// ---- The server: the gallop's charge as it counts it; a gallop asked for before he sat; a mount asked for
	// while he was in the air; the last glide request's number, and how long a glide has had him off the air.
	float ServerGallopCharge = 1.f;
	/** ServerGallopEndless: the charge here is kept full and a gallop spends none. */
	bool bServerGallopEndless = false;
	/** A refused ServerGallopEndless is said in the server's log once a hero (and counted every time). */
	bool bEndlessRefusalSaid = false;
	bool bGallopWanted = false;
	/** The server begins a gallop here (the request, his move's flag, or the moment he sits): counted for tests,
	 *  mount.gallop_taken, and mount.gallop_taken_full on a full charge (kept at exactly 1 once filled),
	 *  mount.gallop_taken_part on a part-filled one (from 0 to below 1), mount.gallop_taken_odd on any other. */
	void BeginGallopHere(UBSMountComponent* M);
	FName WaitingMountId;
	uint8 WaitingMountSerial = 0;
	double WaitingMountUntil = 0.0;
	bool bWaitingOwnCall = false;
	/** The server: until when his book is held unknown by a test (TestBookHoldSeconds; never on a server for players). */
	double BookHeldUntil = -1.0;
	/** The controller whose request waits: a body that changes hands drops it (DropWaitingMount). */
	TWeakObjectPtr<AController> WaitingController;
	/** The server: a waiting request ends with no answer, counted (mount.wait_dropped): a newer request came, he wants no
	 *  mount now, or the body is not his player's any more. Nothing when none waits. */
	void DropWaitingMount(const TCHAR* Why);
	/** The step aside he asked with, kept while the request waits for his book alone (a fall's wait keeps none). */
	FVector WaitingStepFrom = FVector::ZeroVector;
	FVector WaitingStepEnd = FVector::ZeroVector;
	/** The server: the newest mount, gallop and glide it dropped over the limit (FBSNetRequests::TakeCall), not told yet. */
	struct FDroppedCalls
	{
		TOptional<uint8> Mount;
		TOptional<uint8> Gallop;
		TOptional<uint8> Glide;
	};
	FDroppedCalls DroppedCalls;
	uint8 GlideSerialSeen = 0;
	uint8 GallopSerialSeen = 0;
	/** Until then a move's gallop flag begins nothing: moves made before he stopped can come after his word that he did. */
	double GallopFlagQuietUntil = 0.0;
	float GlideOffAir = 0.f;
};
