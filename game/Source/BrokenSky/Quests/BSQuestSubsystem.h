#pragma once

#include "Net/BSOdycerIsolation.h"
#include "CoreMinimal.h"
#include "InputCoreTypes.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/ObjectKey.h"
#include "BSQuestData.h"
#include "BSQuestTypes.h"
#include "BSSaveSection.h"
#include "BSTestLegs.h"
#include "BSQuestSubsystem.generated.h"

class ABSCreature;
class ACharacter;
class ABSNpcCharacter;
class ABSQuestObject;
class ABSShellGame;
class APlayerController;
class UBSInventoryComponent;
struct FBSGlideReport;
struct FBSNetArgs;
struct FBSKillShare;
class UBSCombatComponent;
class UBSNpcSubsystem;
class UBSQuestSettings;
class UInputComponent;
enum class EBSFollowWay : uint8;

/** How far the player is with one quest. */
struct FBSQuestProgress
{
	EBSQuestState State = EBSQuestState::Active;
	/** The step being worked on; past the last when every step is done. */
	int32 Step = 0;
	TMap<FName, int32> Counts;
	/** Game seconds when an objective's count last changed. */
	TMap<FName, float> ChangedAt;
	/** What he has seen through a spyglass, by objective and sight ("o2.beacon"). */
	TSet<FName> Sights;
	/** The answer he gave to the quest's choice (a "choose" objective's option, quests-002), or none yet. */
	FName Chosen;
};

/**
 * What the quests' rules did, for the hero's own window to say and show (online-003). In single player it is said at
 * once; on a server it goes to the hero's own client, which says it from its own data and in its own language.
 */
UENUM()
enum class EBSQuestWord : uint8
{
	/** Quest: taken. Its line in the chat. */
	Accepted,
	/** Quest: taken, and what it hands over is in the bag. The toast, and whoever listens. */
	AcceptedShown,
	/** Quest, Thing (the objective), Count (how many now). */
	Counted,
	/** Quest: every objective is done. */
	Ready,
	/** Quest: a step opened; its giver may have words for it. */
	StepOpened,
	/** Quest: handed in. Its line in the chat. */
	Completed,
	/** Quest: handed in, and its rewards are his. The toast, and whoever listens. */
	CompletedShown,
	Abandoned,
	/** Thing, Count: put into the bag by a quest. */
	Received,
	/** Count: silver put into the purse by a quest. */
	Silver,
	/** Thing: a title earned. */
	Title,
	/** The log is full. */
	LogFull,
	/** Thing: what a delivery asks for is not in the bag. */
	NotCarried,
	/** Thing: it left the bag while a quest needs it, and was put back. */
	Kept,
	/** Count: how many rewards there are to choose from. */
	ChooseOne,
	/** Thing: what the use of a thing asks for is not in the bag. */
	NeedItem,
	/** Online only. Thing, Count: the object he used and its point (from 0): done, or refused (then it is there again). */
	ThingUsed,
	ThingRefused,
	/** Online only. Thing: the person his talk or his hand-in named, with Count 1 for done, 0 for refused. */
	Answered,
	/** Online only. Thing: why the server refused what his window asked for ("TooFar", "Dead"). */
	Refused,
	/** Quest: its silver does not fit into the purse; the quest stays ready. */
	PurseFull,
	/** Quest, Thing, Count (PlaceOfObjective: which objective took it): what he gave the person who asks for it. */
	Gave,
	/** Quest, Thing (the objective): nothing he carries is what the person would take. */
	NothingToGive,
	/** Quest, Thing: the sight he found through the glass. */
	Sight,
	/** Thing: the creature he leads has stopped (Count 1: he rides; 0: he is too far ahead). */
	LedStopped,
	/** Online only. Thing, Count (EBSFollowWay): it stopped, or is with him again: the red line or the toast. */
	LedNews,
	/** Quest, Thing: the creature died while he led it; the quest is at its finding again. */
	LedLost,
	/** It will not come with him now. */
	LedWontCome,
	/** Quest, Thing (the ambush): what is said as it springs. */
	AmbushSaid,
	/** Quest (which line: "glide.outside", "board.taken", "mount.taken"; UBSQuestSubsystem::SayKind has them all), Thing
	 *  and Count (what the line names): a line of the last kinds of quest (online-a-001; BSQuestOnlineKinds.cpp). */
	Said,
	/** Online only. Quest (what he asked: "sit", "heard", "mount", "choose", "board", "shell", "guild"), Thing (what of),
	 *  Count (0 refused, 1 done, or that kind's own number), Ask: the server's answer to a request of those kinds. */
	Own,
};

USTRUCT()
struct FBSQuestWord
{
	GENERATED_BODY()

	UPROPERTY()
	EBSQuestWord Word = EBSQuestWord::Accepted;

	UPROPERTY()
	FName Quest;

	UPROPERTY()
	FName Thing;

	UPROPERTY()
	int32 Count = 0;

	/** An answer (ThingUsed, ThingRefused, Answered): the number his client gave the request. */
	UPROPERTY()
	int32 Ask = 0;
};

/** How far the player's hero is with sitting on a seat (BSQuestSeats.cpp). */
enum class EBSSeatPhase : uint8 { None, Walking, Easing, GoingDown, Seated, Rising };

/** A seat of the world: the sixth chair, a spot of a bench or of the fountain's ring (Content/BrokenSky/Data/seats.json). */
struct FBSQuestSeat
{
	/** bench_3_a, fountain_seat_07; the object's id for a chair of the design (ob_sixth_chair). */
	FName Id;
	/** The thing it is a spot of: bench_3, fountain_seat, ob_sixth_chair. */
	FName On;
	/** bench, fountain ledge, chair. */
	FString Kind;
	/** Where the body stands and sits in this level, on the ground: in front of the seat's middle line. */
	FVector Stand = FVector::ZeroVector;
	/** The middle of the seat under him. */
	FVector Middle = FVector::ZeroVector;
	/** The way the sitter faces, his back to the seat. */
	float Yaw = 0.f;
	/** The seat's top above the ground at his feet. */
	float SeatHeight = 49.6f;
	/** A chair of the design: its row of the things. */
	int32 Thing = INDEX_NONE;
	bool bGrounded = false;
	bool bNoGround = false;
};

/** One thing of the world a quest names: a point of an object of the design, or a creature to find and lead. */
struct FBSQuestThing
{
	FName Id;
	int32 Point = 0;
	bool bCreature = false;
	/** A mark seen from afar (a banner pole at a place of a glide): its row of UBSQuestSettings::Marks; Point is then the pole of a ring. Never used, only looked at. */
	int32 Mark = INDEX_NONE;
	/** Where the design (or the level's layout) puts it, zone centimetres. */
	FVector2D DesignPos = FVector2D::ZeroVector;
	/** A point of a ride that stands beside its way: the middle of the way beside it (FBSQuestPointMove::PassAt), where its gate of light stands. */
	bool bHasPass = false;
	FVector2D DesignPass = FVector2D::ZeroVector;
	/** Where it is in this level; Z is the ground once found. */
	FVector Pos = FVector::ZeroVector;
	float Yaw = 0.f;
	bool bHasHeight = false;
	float Height = 0.f;
	bool bGrounded = false;
	bool bNoGround = false;
	TWeakObjectPtr<ABSQuestObject> Actor;
	/** A creature to find and lead has combat's own body where combat knows its kind (the Lost Lamb), in place of a stand-in. */
	TWeakObjectPtr<ABSCreature> Creature;
	bool bCampAdded = false;
	/** Online: no camp could be made for it, and none is tried again before this time. */
	double NextCampTry = 0.0;
	/** Centimetres it was moved from the design's point to ground a hero can stand beside (0: it stands where the design put it). */
	float MovedBy = 0.f;
	/** A thing that is a model of the level (a village's notice board): the model it was found to be, and its box in
	 *  the world. The thing stands at the box's middle, on the ground, and its name over the box's top. */
	TWeakObjectPtr<class UPrimitiveComponent> Model;
	FBox ModelBox = FBox(ForceInit);
	bool bHasModel = false;
	/** The model is one of many instances of its component: which (INDEX_NONE: a component of its own). */
	int32 ModelInstance = INDEX_NONE;
	/** A row of ObjectMeshes names a model of the level as this thing's body (LevelModel; paddock-fence-001), and where
	 *  the thing stood when that model was first looked for (its own point in this level): each time its body is made
	 *  without the model, or with a model that has gone, the level is looked through again from there. */
	bool bModelWanted = false;
	FVector2D ModelFrom = FVector2D::ZeroVector;
	/** Picked up: back at this time. */
	double GoneUntil = -1.e9;
	/** A joined client: the number of his request for it that the server has not answered yet (0: none). */
	int32 Asked = 0;
	/** A creature that was found and follows the hero. */
	bool bFollowing = false;
	/** ... and was brought where it belongs, for this quest. */
	bool bDelivered = false;
	FName DeliveredFor;
	float PlayerDistance = 1.e9f;
	/** One of the stable's animals a hero may choose (UBSStableSubsystem's row): it stands for its own row of the mount choice. Its body is the stable's. */
	int32 Animal = INDEX_NONE;
};

/** How an escort's ambushes go (wolf-001: Home Before Dark's wolves), one for each quest that leads a creature. */
struct FBSQuestAmbushRun
{
	/** The ambush that comes next, and the one that is out now. */
	int32 Next = 0;
	int32 Live = INDEX_NONE;
	/** The creature that is led waits where it is until the ambush is over. */
	bool bHolding = false;
	/** For the tests: how many came out, the led creature's lowest health in them (a share of its whole), the farthest
	 *  any of them was from its lair when its body first stood in the world, and creatures of the ambushes' kinds near
	 *  the led creature that were none of its ambushes'. */
	int32 Sprung = 0;
	float LowestShare = 1.f;
	float FarthestBirth = 0.f;
	int32 Strays = 0;
	TArray<TWeakObjectPtr<class ABSCreature>> Seen;
	TArray<TWeakObjectPtr<class ABSCreature>> StraysSeen;
	/** How many bodies of its ambushes stood in the world (each once), and the ambushes that ended because no body of
	 *  theirs stood in the world for a while (their lair gave none, or the rest went out of reach), so the led creature did
	 *  not wait for them for ever. */
	int32 Born = 0;
	int32 Empty = 0;
	/** Ambushes the led creature was taken past because their lair was out of reach (beyond where camps have bodies). */
	int32 Passed = 0;
	/** Creatures of its ambushes still alive when the run ended, and taken away then (none when the led creature came home). */
	int32 TakenAlive = 0;
	/** When a body of the ambush that is out last stood in the world, or when it sprang (the world's seconds); when the
	 *  strays are counted next. */
	double LastBodyAt = 0.0;
	double NextStrayCount = 0.0;
	/** The led creature could not follow again the moment an ambush ended (it was still shying or turning home): it is
	 *  asked again each look until it does. */
	bool bResume = false;
	/** The next ambush is due but its lair is beyond where camps have bodies: said once. */
	bool bWaitSaid = false;
};

/** A notice pinned to a village's board (board-001): one of its tasks, the person to report to, how many, what it pays. */
struct FBSBoardNotice
{
	FName Task;
	FName Reporter;
	int32 Count = 1;
	/** The hero's level when it was pinned: its reward follows it. */
	int32 Level = 1;
	int32 Experience = 0;
	int32 Silver = 0;
	/** An accessory it pays as well, or none. */
	FName Accessory;
	/** Which of the reporter's words of thanks he says (a number the words are chosen by). */
	int32 Thanks = 0;
	/** The hero took it (board-002): it stays in its place, marked, and its quest (the board's quest of that place) is in the log. */
	bool bTaken = false;
	/** Which notice it is. Single player: FBSBoardState::Made when it was made (from 1). A server: the next of its own
	 *  count over every hero's notices, so that no two notices of any heroes share one. A take names it, so a late request
	 *  never takes another notice pinned there since, nor one of another hero's (online-h). Never 0 on a server. Not saved:
	 *  single player does not use it, and a server gives one to each notice of a book that comes without (PinServedBoards). */
	int32 Number = 0;

	bool IsSet() const { return !Task.IsNone(); }
};

/** A board's notices for this hero: the three pinned (taken or not), how many were pinned and handed in so far. */
struct FBSBoardState
{
	/** By place (0 to 2): the notice in place N, once taken, is the board's quest QuestIds[N]. A place may be empty only
	 *  for a frame, before the hero has a body (the notices follow his level). */
	TArray<FBSBoardNotice> Offers;
	int32 Made = 0;
	int32 HandedIn = 0;
	/** Who thanked the hero for the last notices (up to three, the newest last): the next notices name others. Saved. */
	TArray<FName> Recent;
};

/** One notice as the board's window shows it, in the player's language. */
struct FBSBoardNoticeView
{
	FName Kind;
	FName Task;
	/** The creature, gatherable or recipient this particular notice names. */
	FName Target;
	FString Title;
	/** What the notice says. */
	FString Notice;
	/** What to do, with the count: the tracker's line as it will read ("Drive off Furrow Boars in the Barley Field (0/6)"). */
	FString Line;
	/** Whom to report to, and where: "Report to Tobin Weir (The Old Wheel)". */
	FString Report;
	FName Reporter;
	/** What it pays: "40 experience and 3 silver"; the accessory by its name beside it. */
	FString Reward;
	int32 Experience = 0;
	int32 Silver = 0;
	FName Accessory;
	FString AccessoryName;
	/** Its place on the board (0 to 2): TakeBoardNotice's index. */
	int32 Place = INDEX_NONE;
	/** He took it: it is in his quest log. */
	bool bTaken = false;
	/** He may take it now: not taken, and no notice he holds (of any board) names its creature, thing or person. */
	bool bMayTake = false;
	/** Not taken, and a notice he holds from another board names its creature, thing or person: it waits until that one is done. */
	bool bLikeHeld = false;
};

/**
 * The player's quests for the session: what was accepted, counted and handed in, the titles earned and what the
 * quests unlocked. It lives with the game instance, so it outlasts a change of level, and it is the quests' section
 * of the save. What a quest hands over or pays goes into the hero's own bag and purse (the inventory, combat's
 * section of the save): nothing of that is kept here.
 */
UCLASS()
class BROKENSKY_API UBSQuestSession : public UGameInstanceSubsystem, public IBSSaveSection
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override
	{
		return !BSIsOdycerClient() && Super::ShouldCreateSubsystem(Outer);
	}

	TMap<FName, FBSQuestProgress> Progress;
	/** Active and ready quests in the order they were accepted: the log's and the tracker's order. */
	TArray<FName> AcceptOrder;
	TArray<FName> Titles;
	TArray<FString> Unlocks;
	/** Things used once and for all this session: a lamp lit ("ob_skysteps_lamp#2"). */
	TSet<FName> UsedPoints;
	/** The quest each of those points was used for: a quest given up frees only its own (the reviewer, 22 Nov 2026). A
	 *  save of an older build has none; the restore gives each point to the quest that holds it (ReconcileUsedPoints). */
	TMap<FName, FName> UsedPointQuests;
	/** The mount chosen at the paddock gate (the stable's id), or none. */
	FName ChosenMount;
	/** Each village board's notices for this hero, by the board's id (board-001). */
	TMap<FName, FBSBoardState> Boards;
	/** What the session counts for the quests besides objectives (quests-002: "shell_game", the silver lost at the
	 *  swindler's table from the first round on, which one ending pays back). */
	TMap<FName, int32> Tallies;
	/** A tally's ceiling: added to and read from a save alike (the judge's read: one ceiling, so a load keeps it whole). */
	static constexpr int32 TallyMost = 1000000000;

	void Reset();

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// The quests' section of the save (agents/reports/SAVE.md, part 2), read after the bag's (order 300).
	virtual FName GetSaveName() const override { return TEXT("quests"); }
	/** 2: the items and the silver are the inventory's (a file of version 1 has them in combat's section as well; its two fields are passed over). */
	virtual int32 GetSaveVersion() const override { return 2; }
	virtual void WriteSave(FJsonObject& Out) const override;
	virtual void ReadSave(const FJsonObject& In, int32 SavedVersion) override;
	virtual void ResetSave() override;

	/** Counts up each time the save read or reset this session: the world's quests see it and put the world right. */
	int32 RestoreSerial = 0;
};

/**
 * What the last kinds of quest keep for one hero on a dedicated server (online-a-001; BSQuestOnlineKinds.cpp): the seat
 * the server set him on and the tale he hears there, his glide, the grass he offers an animal of the paddock, the wait
 * after he left a guild, his round at the swindler's table, and what his own client was told of all this.
 */
struct FBSQuestKinds
{
	/** The seat he is on (a row of the seats, by its id), where the server set him, and the thing it is a spot of. None: he stands. */
	FName Seat;
	FVector SeatAt = FVector::ZeroVector;
	FName SeatThing;
	/** The told piece an open step of his listens for: its quest, the objective, for how many seconds he has sat in
	 *  earshot of its teller since it opened for him (seated and alive, as single player tells it only to one who sits),
	 *  and when he last did (the server's clock; below 0: not yet). */
	FName Tale;
	FName TaleQuest;
	FName TaleObjective;
	double TaleSat = 0.0;
	double TaleLastSat = -1.0;

	/** His wing was open at the last look, where it opened, and when it closed last. */
	bool bWasGliding = false;
	FVector GlideFrom = FVector::ZeroVector;
	double GlideEndedAt = -1.e9;
	/** The practice glide began where it may (UBSQuestSettings::PracticeFromPlaces), for this quest. */
	FName PracticeQuest;
	/** The practice landing (firstwind-001's rule; UBSQuestSubsystem::WatchPracticeFall): in the air since he last stood,
	 *  the highest he was, where he left the ground, where he was at the last look, and whether the wing was open when he
	 *  came down. */
	bool bPracticeAirborne = false;
	double PracticeAirTop = 0.0;
	FVector PracticeTakeOff = FVector::ZeroVector;
	FVector PracticeLast = FVector::ZeroVector;
	bool bPracticeWingLanded = false;
	/** The jump from the Leap ended short of the landing: the tracker's line says where to go (his client is told). */
	bool bLandedShort = false;
	/** He fell into the rift with the jump counted: back on the Leap at this time (0: not asked). */
	double RiftReturnAt = 0.0;

	/** The grass he holds out to an animal of the paddock: the mount it is, the animal (its row of the stable), the quest
	 *  and the step it was held out for, and when it has eaten. */
	bool bOffering = false;
	FName OfferMount;
	FName OfferAnimal;
	FName OfferQuest;
	FName OfferObjective;
	double OfferDoneAt = 0.0;

	/** He left a guild or changed it: no guild takes him before this time. */
	double GuildRejoinAt = -1.e9;

	/** The stake of a round at the swindler's table that his client has not ended yet (0: no round), and when it began. */
	int32 ShellStake = 0;
	double ShellAt = 0.0;
	/** ... and its number: the server's own count of his paid rounds (his client says it with the round's end). */
	int32 ShellRound = 0;
	/** The swindler's state for him at the last look (-1: not looked yet), and when he began to run (his flight is
	 *  timed from it: the plea is asked where he has got to). */
	int32 SwindleSeen = -1;
	double SwindleFledAt = -1.e9;

	/** What his client was told of his own state (a number made of all of it; 0: nothing yet), and the next look. */
	uint32 OwnTold = 0;
	double NextOwnLook = 0.0;
};

/**
 * One hero's quests on a dedicated server (online-003, stage 3, part 3; BSQuestOnline.cpp): his book, his unit and bag,
 * and what the rules said that his client has not been told yet. The quests' rules act for him while
 * UBSQuestSubsystem::Served is this. Lane online's UBSNetQuestComponent asks for it and sends what it holds.
 */
UCLASS()
class BROKENSKY_API UBSQuestServed : public UObject
{
	GENERATED_BODY()

public:
	/** His quests: the same kind of record single player keeps and saves, one for each hero. */
	UPROPERTY()
	TObjectPtr<UBSQuestSession> Book;

	/** Whose book it is: it goes with him to another body of his, and never with a body to another player. */
	TWeakObjectPtr<class AController> Player;
	/** Which hero's component told his client last (another one tells it the whole book). */
	TWeakObjectPtr<const UObject> Teller;
	TWeakObjectPtr<AActor> Hero;
	TWeakObjectPtr<UBSCombatComponent> Unit;
	TWeakObjectPtr<UBSInventoryComponent> Bag;
	TWeakObjectPtr<class UBSQuestSubsystem> Quests;

	/** The things he picked up (UsedKey), each back for him at this time: every player has his own (online-003). */
	TMap<FName, double> GoneUntil;

	/** His boards' quests, each place's filled from his own notice (online-h): a copy of FBSQuestData::BoardQuests, made
	 *  when he first takes one; FBSQuestData::Find finds them while the rules act for him. Every hero has his own. */
	TArray<FBSQuestSpec> BoardQuests;
	/** His notices were pinned on every board once (PinServedBoards): before any of his board's requests is served.
	 *  A book given to him anew (the server's saved heroes, stage 5) must set it and bBoardsNumbered back to false, and
	 *  BoardsPinAgain to 0. */
	bool bBoardsPinned = false;
	/** While a place of a board stays empty (no task may hang there for him yet), when to try again. */
	double BoardsPinAgain = 0.0;
	/** His book's notices have numbers of this server's own count (at his first pin); a new book sets it back too. */
	bool bBoardsNumbered = false;

	/** The creatures his quests have him find and lead, each his own body (tagged with Number), and their ambushes. */
	TArray<FBSQuestThing> Led;
	TMap<FName, FBSQuestAmbushRun> AmbushRuns;
	int32 Number = 0;
	double NextHint = 0.0;
	/** An animal of his has a body, or an ambush is out: looked at every frame. Else four times a second. */
	bool bLedOut = false;
	double NextLedLook = 0.0;

	/** The glass he looks through (a use of it the server took): whose body opened it, which glass and where it stands,
	 *  and when it was opened or last counted a sight (the lens holds one sight at a time, each for its own time). */
	FName GlassQuest;
	FName GlassObjective;
	FName GlassObject;
	FVector GlassPlace = FVector::ZeroVector;
	TWeakObjectPtr<AActor> GlassHero;
	double GlassLast = 0.0;

	/** The body, the unit and the bag his quests act for, and the events of the two (null: none now). */
	void Bind(AActor* NewHero, UBSCombatComponent* NewUnit, UBSInventoryComponent* NewBag);

	/** The seat, the glide, the offer of grass, the guild's wait, the shell round: the last kinds of quest (online-a-001). */
	FBSQuestKinds Kinds;

	/** A realm server: the steps of his book that his record was last asked to hold (WatchRecord), and whether his book or
	 *  his guild changed since it was looked at. */
	uint32 RecordSign = 0;
	bool bRecordLook = false;

	/** Said by the rules since his client was last told. */
	TArray<FBSQuestWord> Words;
	/** The book changed since then. */
	bool bChanged = true;

	/** His bag: a thing a quest of his needs that leaves it by another hand is put back (the bag's event names no hero). */
	UFUNCTION()
	void HandleBagItemRemoved(FName ItemId, int32 Count);

	UFUNCTION()
	void HandleLoot(UBSCombatComponent* For, FName ItemId, int32 Count);

	/** His bag: a thing that starts a quest was opened (the treasure's map). */
	UFUNCTION()
	void HandleBagItemUsed(FName ItemId, int32 Slot);
};

/**
 * The quests of the zone: all sixteen of design/quests.json as data, offered by their givers, accepted, counted
 * and handed in.
 *
 *   Talk to a person (right click, F)   an offer, a reminder or a turn-in opens with what they say
 *   Y                                   accept the offer; hand in the finished quest (taking the reward of the hero's class)
 *   N                                   decline; leave the turn-in for later
 *
 * A quest runs its steps in order; the objectives of a step in any order if the design says so, else top to
 * bottom. What counts an objective: talking to a person (talk, deliver), a creature's death by the player's
 * hand (kill, through combat's OnUnitDied), an item looted from a creature (collect, through combat's
 * OnLootReceived), a told piece heard to its end (listen); things of the world gathered, used, ridden past and led
 * home (BSQuestThings.cpp); a glide begun from a mark and landed in a place or near a ring (BSQuestGlide.cpp).
 * What a quest hands over, takes or pays goes through the hero's inventory (agents/reports/INVENTORY.md).
 *
 * Until the interface has a quest window, the offer, the objectives and the rewards are written into the chat
 * (BSQuestSettings::bChatDialog). The interface lane draws the window, the log and the tracker from the getters
 * and delegates below.
 */
UCLASS()
class BROKENSKY_API UBSQuestSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UBSQuestSubsystem* Get(const UObject* WorldContext);

	// UWorldSubsystem
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	// ------------------------------------------------------------------ the quest log

	/** The quests the player has: accepted and not yet handed in, in the order they were accepted. */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	void GetQuestLog(TArray<FBSQuestLogEntry>& OutEntries) const;

	/** Every quest of the design with its state, in the design's order (a list of what is done; tests). */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	void GetAllQuests(TArray<FBSQuestLogEntry>& OutEntries) const;

	/** One quest of the design. False if there is no such quest. */
	UFUNCTION(BlueprintPure, Category = "Quest")
	bool GetQuest(FName QuestId, FBSQuestLogEntry& OutEntry) const;

	UFUNCTION(BlueprintPure, Category = "Quest")
	EBSQuestState GetQuestState(FName QuestId) const;

	/** The tracker at the screen's edge: for each quest of the log its title, then the objectives that can be worked on now. */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	void GetTrackerLines(TArray<FBSQuestTrackerLine>& OutLines) const;
	/**
	 * The tracker's lines as it shows them (board-002): at most MaxTrackedQuests quests, the story's first in the order they
	 * were taken, then the boards' notices nearest the hero (at most MaxTrackedNotices of them; the order is looked at again
	 * every two seconds, so that it does not flicker). OutFolded: how many quests of the log it leaves out ("+2 more").
	 */
	void GetTrackedLines(TArray<FBSQuestTrackerLine>& OutLines, int32& OutFolded) const;
	static constexpr int32 MaxTrackedQuests = 5;
	static constexpr int32 MaxTrackedNotices = 3;

	UFUNCTION(BlueprintPure, Category = "Quest")
	int32 GetActiveCount() const;

	UFUNCTION(BlueprintPure, Category = "Quest")
	int32 GetCompletedCount() const;

	// ------------------------------------------------------------------ the offer and the turn-in (the quest window)

	/** True while a person's offer, reminder or turn-in is open. */
	UFUNCTION(BlueprintPure, Category = "Quest")
	bool HasDialog() const { return Dialog.Kind != EBSQuestDialogKind::None; }

	/** What the window shows now. False, and Kind None, when nothing is open. */
	UFUNCTION(BlueprintPure, Category = "Quest")
	bool GetDialog(FBSQuestDialog& OutDialog) const;

	/** Accept the offer that is open. False if none is, or the log is full. */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool AcceptOffer();

	/** Decline the offer that is open: the person offers it again when asked. */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool DeclineOffer();

	/**
	 * Hand in the quest whose turn-in is open and take the rewards. Choice is the index in Rewards.ChooseOne
	 * (-1 takes the suggested one, the item of the hero's class). False if no turn-in is open or the choice is out of range.
	 */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool CompleteTurnIn(int32 Choice = -1);

	/**
	 * Give the person whose window is open one thing of the bag for its "give" objective (quests-002: something that
	 * heals, to the wounded man in the wood). An offer is taken with it. The thing leaves the bag, the objective counts,
	 * and what the person has to say next opens (his thanks and the hand-in). False if the window asks for nothing, or
	 * the thing is not among what it would take (FBSQuestDialog::GiveOptions).
	 */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool GiveFromDialog(FName ItemId);

	/**
	 * Answer what the window asks (FBSQuestDialog::bChoice, quests-002) with the answer at Index: a "choose" objective's
	 * option (the swindler's plea: the answer is the quest's for good, he says his words to it and pays what it pays), or
	 * the swindler's table (0 plays a round, 1 walks away). False if nothing is asked or Index is out of range.
	 */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool ChooseFromDialog(int32 Index);

	// ------------------------------------------------------------------ the swindler in Highcrown (BSQuestSwindle.cpp)

	/** True while a round of the shell game runs: the camera is on the table and the hero's click picks a cup. */
	bool IsShellRoundRunning() const { return bShellRound; }
	/** What a round leaves behind once over (a test's check): empty when the camera, the controls, the hero and the bars are back. */
	FString CheckShellRoundLeftNothing() const;
	/** The table of the shell game, if it stands. */
	class ABSShellGame* GetShellTable() const { return ShellTable.Get(); }

	/** The hero picks the cup in slot 0, 1 or 2 (from his left). False unless a round waits for it. */
	bool PickShell(int32 Slot);

	/** A click at a point of the screen in a round: the cup under it is picked (a click beside the cups is the round's too). */
	bool PickShellAtScreen(float X, float Y);

	/** Where the swindler is in his story: "table", "fled", "bribed" or "held" (the watchman with him); for tests. */
	FString GetSwindleState() const;
	/** The swindler's body (and the watchman's) where his state says, in the pose it says (a test's check). */
	FString CheckSwindlePlace(bool& bOk) const;

	/** A tally of the session (UBSQuestSession::Tallies): "shell_game", the silver lost at the swindler's table. */
	int32 GetTally(FName Tally) const;

	/** The table of the shell game, if it is in this level. */
	ABSShellGame* GetShellGame() const { return ShellTable.Get(); }

	/** How many rounds were played since the level began, and how many the hero won (never one). */
	int32 GetShellRounds() const { return ShellRounds; }

	/** The round's mouse and keys (UBSShellPick, quests-002-fix-1), once a round was played; for tests. */
	class UBSShellPick* GetShellPick() const { return ShellPick; }

	/** Close the window without doing anything (the exchange with the person goes on). */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	void CloseDialog();

	/** Give a quest up: its progress and the items it handed out are gone, its giver offers it again. */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool AbandonQuest(FName QuestId);

	// ------------------------------------------------------------------ online (BSQuestOnline.cpp; online-003)

	/**
	 * Whether a quest can be played online yet: every objective is a talk, a delivery, a kill, a creature's loot, a thing
	 * to gather or a plain thing to use (a lamp, the beacon). The others are not offered there
	 * (GetQuestState says Unavailable) until the escorts, the rides, the glides and the rest are the server's too.
	 */
	bool WorksOnline(const FBSQuestSpec& Quest) const;
	/** A quest's state for one hero: on a dedicated server in his own book, elsewhere the player's. */
	EBSQuestState GetQuestStateFor(const AActor* Hero, FName QuestId);

	/** On a dedicated server: the quests of the player whose hero this is, made the first time (null until the hero is a
	 *  unit of combat with a bag, and while the quests are switched off). */
	UBSQuestServed* ServeHero(AActor* Hero);
	UBSQuestServed* FindServed(const AActor* Hero) const;
	/** The server: whether a hero's own call may call a mount, and which is his (none: the stable's first), from his book
	 *  by MayRideBy, at once (UBSNetHeroComponent asks it for each such request, and tells his client). True with the
	 *  quests off (he may, as in single player). False when it cannot say yet: no book of his is served (a new body). */
	bool RideRightOf(const AActor* Hero, bool& bOutMay, FName& OutOwnMount) const;
	/**
	 * On a dedicated server, what a player asks, judged by the rules of single player in his own book. The caller has
	 * checked that the person is there and in his reach. False when refused; OutWhy is a word for the log and the tests.
	 */
	bool ServeTalk(UBSQuestServed& For, FName NpcId, FString& OutWhy);
	bool ServeAccept(UBSQuestServed& For, FName QuestId, FName NpcId, FString& OutWhy);
	/** Reward: the one he chose, where there is a choice; none takes the one for his class. */
	bool ServeTurnIn(UBSQuestServed& For, FName QuestId, FName NpcId, FName Reward, FString& OutWhy);
	bool ServeAbandon(UBSQuestServed& For, FName QuestId, FString& OutWhy);
	/** A thing of the world gathered or used (Point from 0). Where it stands and how near he is are judged here. */
	bool ServeUse(UBSQuestServed& For, FName ObjectId, int32 Point, FString& OutWhy);
	/** ... a sight he found through the glass he stands at. */
	bool ServeSight(UBSQuestServed& For, FName QuestId, FName ObjectiveId, FName SightId, FString& OutWhy);
	/** ... what a person asks for in a quest's window, given out of his bag (with the offer, the quest is taken). */
	bool ServeGive(UBSQuestServed& For, FName QuestId, FName NpcId, FName ItemId, FString& OutWhy);
	/** ... all that a quest's chest holds, which ends the quest. */
	bool ServeLoot(UBSQuestServed& For, FName QuestId, FString& OutWhy);
	/** A test's gift on a server: the quest is in his book as handed in. */
	bool ServeDone(UBSQuestServed& For, FName QuestId);
	/** ... and an objective of a quest of his counted on. */
	bool ServeCount(UBSQuestServed& For, FName QuestId, FName ObjectiveId, int32 Amount);
	/** ... the animal he leads, put beside him (a test's long way home). */
	bool ServeBringLed(UBSQuestServed& For, FName CreatureId);

	// ---- the last kinds of quest (online-a-001; BSQuestOnlineKinds.cpp and each kind's own file). On a dedicated
	// server, what a player asks of them, judged as a cheater's: where he stands, what his book holds, what he carries.
	/** A seat his client walked him to (a row of the seats by its id): the server sets him on its point and counts the
	 *  quest that asks him to sit there (OutQuest: which, or none). Asked again while he sits there: a quest taken in
	 *  the chair counts. */
	bool ServeSit(UBSQuestServed& For, FName SeatId, FName& OutQuest, FString& OutWhy);
	/** His client says he got up from the seat the server gave him (SeatId: that seat): he is off it, and a tale told to
	 *  it waits. (Standing up where he sat moves him too little for WatchSeat to see.) */
	bool ServeStand(UBSQuestServed& For, FName SeatId, FString& OutWhy);
	/** A told piece his client heard to its end: counted if he sat through it on the seat that opened it. */
	bool ServeHeard(UBSQuestServed& For, FName SceneId, FString& OutWhy);
	/** The mount he chooses: "choose" at the paddock's gate (What: a mount of its list), "feed" an animal of the paddock
	 *  the quest's grass is held out to (What: the animal's row of the stable; the mount is his when it has eaten,
	 *  WatchOffer), "take" an animal of the paddock after the quest (its kind is his mount from now). */
	bool ServeMount(UBSQuestServed& For, FName Verb, FName What, FString& OutWhy);
	/** His answer to a quest's choice (an option of a "choose" objective), given to the person who asks. */
	bool ServeChoose(UBSQuestServed& For, FName QuestId, FName ObjectiveId, FName OptionId, FString& OutWhy);
	/** A round at the swindler's table: "play" (the stake is taken and he is set at the table; asked again before his
	 *  client said the round is over, the same round is his again with no second stake), "end" (his client's round,
	 *  Round, is over). Ask: the request's number (for the log). OutRound: the round he is at, the server's number. */
	bool ServeShell(UBSQuestServed& For, FName Verb, int32 Ask, int32 Round, int32& OutRound, FString& OutWhy);
	/** A village's board: "open" (its notices are pinned for him and told), "take" (the notice in Place, which his
	 *  window showed as Task, its number Number), "all" (every free one, of the board as his window showed it: Number is
	 *  the board's count of notices made then). OutCount: how many he took. */
	bool ServeBoard(UBSQuestServed& For, FName Verb, FName BoardId, int32 Place, FName Task, int32 Number, int32& OutCount, FString& OutWhy);
	/** The guild book: "join", "found", "leave", "switch", with the guild's name. */
	bool ServeGuild(UBSQuestServed& For, FName Verb, const FString& Name, FString& OutWhy);
	/** What only his own client must know of his quests besides the book's news (the mount he chose, an answer he gave,
	 *  his boards' notices, the tallies, the guild's wait): all of it is told again. */
	void ServeOwn(UBSQuestServed& For);
	/** The server's answer to one of these requests, among the words his client is told (EBSQuestWord::Own). */
	void AnswerOwn(UBSQuestServed& For, FName What, FName Thing, int32 Count, int32 Ask);
	/** A joined client: a notice of that state ("quest.own"). */
	void HearOwnState(const FBSNetArgs& Args);
	/** A joined client: the guild book's signature is the server's. It is asked ("join", "found", "leave", "switch";
	 *  "sign": he came to the ledger under a banner already), and its answer says the line and shows the red one. True
	 *  on a joined client, where the caller does nothing more; false anywhere else. */
	bool AskGuild(FName Verb, const FString& Name);
	/** A guild the ledger lists (the design's), by its name; a guild a player founded is none of them. */
	bool IsGuildOfDesign(const FString& Name) const;
	/** Whether one of the last kinds of quest is played online yet ("seats", "guild", "mount", "glide", "board",
	 *  "swindle"): a kind stays shut there until its test has passed. */
	bool IsKindOpen(FName Kind) const;

	/**
	 * On a joined client: the server's word of his own hero's quests. Fill writes the changes into the book, which the
	 * log, the tracker, the windows and the marks read as in single player; then the words are said and shown. False:
	 * this machine cannot take it yet (nothing is done; it is asked again).
	 */
	bool ShowServerBook(TFunctionRef<void(UBSQuestSession&)> Fill, const TArray<FBSQuestWord>& Words);
	/** For lane online's component and its tests: the book as this machine has it (null before the server's first word). */
	const UBSQuestSession* GetShownBook() const { return GetSession(); }
	/** A test only: give a quest up as a build before 22 Nov 2026 did (what its things used stays used), and forget which
	 *  quest used each point, as a save of such a build has it; with no quest, only the second. */
	bool AbandonQuestAsOldBuild(FName QuestId);

	// ------------------------------------------------------------------ people, items, silver, titles

	/** True while an open step of an accepted quest needs this person: to talk to, to hand something to, to hear a tale from. */
	bool IsNpcNeededByStep(FName NpcId) const;

	/** The kit's piece over a person's head (marker_quest_available, marker_quest_turnin, marker_quest_step, marker_quest_inactive), or none. */
	UFUNCTION(BlueprintPure, Category = "Quest")
	FName GetNpcMarker(FName NpcId) const;
	/** A quest of the log wants this person talked to now: a hand-in is ready for them, an open objective is met by
	 *  talking to them, or they have a quest to offer. The talk key and its prompt go to such a one before a nearer neighbour. */
	int32 IsNpcWanted(FName NpcId) const;

	/** How many of an item the hero has: asked of his inventory (in the bag and waiting for room). 0 while he has none. */
	UFUNCTION(BlueprintPure, Category = "Quest")
	int32 GetItemCount(FName ItemId) const;

	/**
	 * How many of an item the quests of the log still count on: what he must deliver or use, and what he gathered for a
	 * quest. 0: it may be sold or thrown away. For the bag ("A quest needs it") and for whoever takes things out of it:
	 * what leaves the bag by another hand than the quests' while it is needed is put back (HandleBagItemRemoved).
	 */
	UFUNCTION(BlueprintPure, Category = "Quest")
	int32 GetItemNeeded(FName ItemId) const;

	/** The silver in the hero's purse: asked of his inventory. */
	UFUNCTION(BlueprintPure, Category = "Quest")
	int32 GetSilver() const;

	/** Titles earned, as shown with the hero's name ("Saelis, Friend of the Watch"). */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	void GetTitles(TArray<FString>& OutTitles) const;

	/** The hero's name as it is shown: with the title he earned last, as the design writes it ("Saelis the Windborne",
	 *  "Lamplighter Saelis"); the bare name while he has none. */
	FString GetTitledName(const FString& Name) const;

	// ------------------------------------------------------------------ things of the world, and the choice of a mount

	/** Every thing a quest names that is in this level, as points: for the map and the minimap. */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	void GetThings(TArray<FBSQuestThingView>& OutThings) const;

	/** The F key: pick up or use the nearest thing in reach that a quest wants. False if there is none (the key then talks to a person). */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool UseNearest();

	/** A right click at a pixel of the screen: the thing there is picked up or used; too far away gives the red line. False if no thing is there. */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool UseAtScreen(float X, float Y);

	/** True while the paddock gate's choice of a mount is open. */
	UFUNCTION(BlueprintPure, Category = "Quest")
	bool HasMountChoice() const { return bMountChoice; }

	/** The mounts to choose from, in the design's order; those the game has are marked. */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	void GetMountChoices(TArray<FBSQuestMountChoice>& OutChoices) const;

	/** Take the mount at this index of GetMountChoices. False with the red line if it is not in the stable, or no choice is open. */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool ChooseMount(int32 Index);

	UFUNCTION(BlueprintCallable, Category = "Quest")
	void CloseMountChoice();

	/**
	 * The button "Choose your mount" of a person's window (GetDialog's bMountChoice: the stable master while the quest's
	 * step asks for the choice; 2 Dec 2026): the window closes and the choice of a mount opens. False if he offers none now.
	 */
	UFUNCTION(BlueprintCallable, Category = "Quest")
	bool OpenMountChoiceFromDialog();

	/**
	 * The gate of light that stands now: the thing it stands at (its object and which of several, from 0) and what of it
	 * is shown. False if none stands.
	 */
	bool GetGate(FName& OutObject, int32& OutPoint, bool& bOutShown, FString& OutWhat) const;

	/** The faint gate at the point after the next one (lap-001), as GetGate says the lit one. False if none stands. */
	bool GetGateAfter(FName& OutObject, int32& OutPoint, bool& bOutShown, FString& OutWhat) const;

	/** True while the hero holds the grass out to an animal of the stable (the choice is made a moment later). */
	UFUNCTION(BlueprintPure, Category = "Quest")
	bool IsOfferingGrass() const { return bOffering; }

	/** The guild ledger (the Bannerhouse) is open: the interface shows its window (the guilds to sign under, a guild to found). */
	bool HasGuildLedger() const { return bGuildLedger; }
	void CloseGuildLedger() { bGuildLedger = false; }
	FVector GetGuildLedgerAt() const { return GuildLedgerAt; }
	/** The hero joined or founded a guild (at the ledger, or by an invitation): every open guild objective of the log counts now. */
	void NoteGuildJoined();

	// ---- the guild book's rules (BSQuestGuild.cpp; set by the lane's agent for task items-001, 3 Dec 2026, on the wiki page ai-players)
	/**
	 * May the hero join, found or switch to a guild now? Not before the guild quest (UBSQuestSettings::GuildQuest) is in
	 * the log or done, and not within GuildRejoinSeconds of a leave or a switch. False with the reason a
	 * player reads (where to get the quest, or how long he still waits). The ledger, Yrvane's book, a recruiter's
	 * invitation and /accept all ask here.
	 */
	bool MayJoinGuild(FString& OutWhy) const;
	/** Where the guild quest is to be had, from the data: its giver and her place, or what it waits for first (an
	 *  earlier quest, a level). Empty once it is in the log or done, or when the quests are off. */
	FString GuildQuestHint() const;
	/** Seconds left of the wait after a leave or a switch; 0 for none. */
	double GetGuildWaitLeft() const;
	/** The hero left his guild (to be guildless, or to sign under another): the wait against hopping begins. */
	void NoteGuildLeft();
	/** Tests: the wait's length for this session (-1: the settings' again); the wait ended now. */
	void SetGuildRejoinOverride(float Seconds) { GuildRejoinOverride = Seconds; }
	void EndGuildWait() { GuildRejoinAt = -1.e9; }
	/** The guild book opened by a person where she stands (Yrvane's window): the same window as the lectern's. */
	void OpenGuildBookAt(const FVector& At);
	/** Does this person keep the guild book (UBSNpcSubsystem::HasService with UBSQuestSettings::GuildBookService)? */
	bool OffersGuildBook(FName NpcId) const;
	/**
	 * What the hero has done already and an objective just opened asks for counts at once, with the usual message
	 * (task items-001): he is in a guild (a guild objective), he has a mount of his own (the choice of a mount), he sits
	 * in the chair the objective names. Asked when a quest is taken, when a step opens and after a save is loaded.
	 */
	void CreditStates(FName QuestId);

	/** Every frame: when the hero's guild becomes another (a save's identity read after the quests', an invitation, a
	 *  test), the log's open objectives are asked again what he has done already (CreditStates). */
	void WatchGuild();

	/** The mount the hero chose at the paddock gate (the stable's id: the mount key calls it), or none. */
	UFUNCTION(BlueprintPure, Category = "Quest")
	FName GetChosenMount() const;
	/** Tests: riding as the quests say (-1), open (1) or held (0). */
	void SetRidingOverride(int32 Value) { RidingOverride = Value; }
	/** The level a giver's waiting quest asks of the hero (FindNotYet), 0 if none waits for his level. */
	int32 GetNotYetLevel(FName NpcId) const;

	/** The choice of a mount opened (the mount window); closed; a mount was taken. */
	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestSimpleEvent OnMountChoiceOpened;

	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestSimpleEvent OnMountChoiceClosed;

	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestMountEvent OnMountChosen;

	/** A thing was picked up or used. */
	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestThingEvent OnThingUsed;

	// ------------------------------------------------------------------ events

	/** A person's offer, reminder or turn-in opened: show the window. */
	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestDialogEvent OnDialogOpened;

	/** It closed: accepted, declined, handed in, or the player walked away. */
	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestSimpleEvent OnDialogClosed;

	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestEvent OnQuestAccepted;

	/** An objective's count changed (the tracker's line flashes). */
	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestObjectiveEvent OnObjectiveProgress;

	/** Every objective is done: go and hand it in. */
	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestEvent OnQuestReadyToTurnIn;

	/** Handed in and rewarded. */
	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestEvent OnQuestCompleted;

	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestEvent OnQuestAbandoned;

	/** Anything in the log or the tracker changed: read them again. */
	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestSimpleEvent OnQuestLogChanged;

	/**
	 * No longer fired: what a quest hands over or takes goes straight into the hero's inventory (INVENTORY.md), whose
	 * own events say so (OnItemAdded with EBSItemWhy::Quest, OnItemRemoved, OnMoneyChanged). Kept declared so that what
	 * was bound to them still compiles; they go when the interface lane has taken its two handlers out.
	 */
	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestItemEvent OnQuestItemChanged;

	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestSilverEvent OnSilverChanged;

	UPROPERTY(BlueprintAssignable, Category = "Quest")
	FBSQuestTitleEvent OnTitleEarned;

	// ------------------------------------------------------------------ tests (BSQuestCheats calls these)

	/** Count an objective by hand, as if it had happened Amount times. False if the quest is not active or has no such objective. */
	bool CheatCount(FName QuestId, FName ObjectiveId, int32 Amount);

	/** Count every open objective of a quest to its end: it is ready to hand in. */
	bool CheatFinish(FName QuestId);

	/** Put a quest into the log without its giver (prerequisites are not asked). */
	bool CheatStart(FName QuestId);
	/**
	 * Tests: the quest window with one of a quest's own texts, whatever the log holds (0 none: the window closes;
	 * 1 its offer, 2 its reminder, 3 its hand-in), as its giver's or receiver's: for the check that no quest's
	 * words are cut in either language (Tools/Tests/fx2_quest_texts.txt). False: no such quest.
	 */
	bool CheatShowDialog(FName QuestId, int32 Which);
#if !BS_PUBLIC_BUILD && !UE_BUILD_SHIPPING
	void ShowMountsForDragTest() { OpenMountChoice(); }
#endif

	/**
	 * Tests: the log and the tracker as they were before board-001 (the log every step at once, the tracker the step at
	 * hand only), for the check that lists what differed (BSQuestCheckAllShown).
	 */
	void CheatOldShownRule(bool bOn) { bOldShownRule = bOn; }
	bool IsOldShownRule() const { return bOldShownRule; }

	// ---- the villages' notice boards (BSQuestBoard.cpp; board-001)

	/** F at a board opens its window: three notices, to take one by one or all at once (board-002). */
	bool IsBoardOpen() const { return !OpenBoardId.IsNone(); }
	FName GetOpenBoard() const { return OpenBoardId; }
	double GetBoardChangedAt() const { return BoardChangedAt; }
	/** The open board's name ("Dawnglade's notice board"), in the player's language. */
	FString GetOpenBoardName() const;
	void GetBoardNotices(TArray<FBSBoardNoticeView>& Out) const;
	/** Takes the notice in place Index (0 to 2) of the open board: its quest is in the log. False, with the reason in red,
	 *  if it is taken already, a notice he holds names the same creature, thing or person, or his log is full. */
	bool TakeBoardNotice(int32 Index);
	/** Takes every notice of the open board he may take, in their order (the window's "Take all"). How many were taken. */
	int32 TakeAllBoardNotices();
	/** A test's raw board request on a joined client (BSBoardAsk; online-h): what it sent in OutSaid; its number, or 0. */
	int32 CheatAskBoard(FName Verb, FName BoardId, int32 Place, FName Task, FString& OutSaid);
	/** Tests, a joined client with a board open (online-h, the judge's sixth read): the window draws the board while the
	 *  taken notice in LikePlace asks for the same as the one in Place (its task set so on this machine alone), so that
	 *  Place is drawn as one he may not take; LikePlace is then as it was, with nothing drawn again, and Place is clicked.
	 *  The asks sent by the click (none is right); OutSaid: what was drawn and what the click did. -1: it could not be set. */
	int32 CheatClickUndrawn(int32 Place, int32 LikePlace, FString& OutSaid);
	/** Tests, a joined client with a board open (online-h, the judge's seventh read): the window draws the notice in Place
	 *  as his to take; then his state has another notice there (on this machine alone: the same task, another number and
	 *  another reporter, its quest filled from it, as a word from the server since would leave it), and Place is clicked
	 *  with nothing drawn again. True when the ask names the notice he saw (its number) and his quest still names the
	 *  replacement's reporter (nothing of the notice he saw was written into it). His state is set back after the click
	 *  (the server takes the notice he saw, which is still his there). OutSaid: what happened. */
	bool CheatClickStale(int32 Place, FString& OutSaid);
	/** At: where the board stands (the window closes when the hero walks off from it); zero: a test's, it stays. */
	void OpenBoard(FName BoardId, const FVector& At = FVector::ZeroVector);
	void CloseBoard();
	/** The board has a notice he may take now: its "!" over it and on the maps. */
	bool BoardHasNoticeFor(FName BoardId) const;
	/** The notice he holds that names the same creature, thing or person as this task, of any board but the one in
	 *  (SkipBoard, SkipPlace); null when none does. Two notices he holds never count the same things (board-002). */
	const FBSBoardNotice* FindHeldLike(const FBSBoardSpec& Board, const FBSBoardTaskSpec& Task, FName SkipBoard = NAME_None, int32 SkipPlace = INDEX_NONE) const;
	/** Do two of the boards' tasks name the same creature (or one counted as it), thing, item gathered or person? */
	bool BoardTasksMeet(const FBSBoardTaskSpec& A, const FBSBoardTaskSpec& B) const;
	/** A new notice's weight from naming what a notice the hero holds names (ChooseBoardTask): heavier than all else together. */
	static constexpr int32 LikeHeldScore = 1000;
	bool IsBoardQuest(FName QuestId) const { return Data.BoardQuestIndex.Contains(QuestId); }
	const FBSBoardState* GetBoardState(FName BoardId) const;
	/** Tests: the reward of the last notice handed in and what the hero had before and after it (experience over all levels, silver). */
	struct FBSBoardPaid
	{
		FName QuestId;
		FName Task;
		FName Kind;
		FName Reporter;
		/** What the notice on the board offered, and the hero's worn gear's share on a quest's experience then. */
		int32 OfferedExperience = 0;
		int32 OfferedSilver = 0;
		FName OfferedAccessory;
		float QuestFactor = 1.f;
		int32 Experience = 0;
		int32 Silver = 0;
		FName Accessory;
		int64 TotalBefore = 0;
		int64 TotalAfter = 0;
		int64 SilverBefore = 0;
		int64 SilverAfter = 0;
		int32 AccessoriesBefore = 0;
		int32 AccessoriesAfter = 0;
	};
	const FBSBoardPaid& GetLastBoardPaid() const { return LastBoardPaid; }
	/** Tests: the free notices of a board pinned anew now. */
	void CheatPinBoard(FName BoardId);
	/** Tests: the task a new notice in that place would be made of now, and its weight (ChooseBoardTask), drawn with Seed. */
	const FBSBoardTaskSpec* CheatChooseBoardTask(const FBSBoardSpec& Board, const FBSBoardState& State, int32 Place, int32& OutScore, int32 Seed = 0) const
	{
		FRandomStream Random(Seed);
		return ChooseBoardTask(Board, State, Place, NAME_None, Random, OutScore);
	}
	/** Tests: a deliver objective's thing handed over as its person takes it (one from the bag) and counted. False if it is not carried. */
	bool CheatHandOver(FName QuestId, FName ObjectiveId);
	/** A board's places in one line, for the log and the tests: each notice, and whether it is taken. */
	static FString DescribeBoardPlaces(const FBSBoardState& State);

private:
	bool bOldShownRule = false;
	FName OpenBoardId;
	FVector OpenBoardAt = FVector::ZeroVector;
	double BoardChangedAt = -1000.0;
	FBSBoardPaid LastBoardPaid;
	/** The notices of the log nearest the hero first, and when that was looked at (GetTrackedLines). */
	mutable TArray<FName> TrackedNoticeOrder;
	mutable double TrackedOrderAt = -1000.0;
	/** Where a notice of the log sends the hero now: its person to hand in to when it is ready, a parcel's person, or its ground. */
	bool GetBoardQuestGoal(FName QuestId, FVector& OutWhere) const;
	/** Pins three new notices on a board's free places (those not taken): a hunt at the hero's level, a thing to gather and
	 *  a thing to carry where it has them, each to report to another of its people. */
	void PinBoardNotices(const FBSBoardSpec& Board, FBSBoardState& State);
	/**
	 * Pins a new notice in place Place (board-002: after its notice was handed in or given up, or pinned for another level).
	 * It is never one the board shows in its other places, nor names a creature, thing or person of a notice the hero holds
	 * (of any board) while the board has another task; the kind the board's other places lack comes first, then a task other
	 * than Instead (the one it replaces), then the hero's level.
	 */
	void PinBoardPlace(const FBSBoardSpec& Board, FBSBoardState& State, int32 Place, FName Instead, FRandomStream& Random);
	/** The task PinBoardPlace makes a notice of, drawn from the lightest by its rules, and their weight (LikeHeldScore or
	 *  more: it names what a notice the hero holds names). Null when every task is in another place. */
	const FBSBoardTaskSpec* ChooseBoardTask(const FBSBoardSpec& Board, const FBSBoardState& State, int32 Place, FName Instead, FRandomStream& Random, int32& OutScore) const;
	FBSBoardNotice MakeBoardNotice(const FBSBoardSpec& Board, const FBSBoardTaskSpec& Task, FBSBoardState& State, const TArray<FName>& Taken, FRandomStream& Random) const;
	/** The quest of a board's place as its notice says it: its title, its step, whom to report to, its words and its reward. */
	void FillBoardQuest(const FBSBoardSpec& Board, int32 Place, const FBSBoardNotice& Notice);
	/** After a restore and at a world's start: each board's quests filled from the notices taken; notices pinned where none are. */
	void SyncBoards();
	/** As the board's window opens: notices pinned where none are, and a free one of another level (or like one he holds)
	 *  pinned anew for him. */
	void RefreshBoard(const FBSBoardSpec& Board, FBSBoardState& State);
	/** Online (online-h), a joined client: a board's request ("open", "take" with the place, the notice's task and its
	 *  number, "all" with the board's count of notices made); the request's number. AskBoardNotices: the notice in place
	 *  Index of the open board, or every free one (INDEX_NONE), asked for, each one's quest filled from its notice first;
	 *  how many were asked for. */
	int32 AskBoard(const TCHAR* Verb, FName BoardId, int32 Place, FName Task, int32 Number);
	int32 AskBoardNotices(int32 Index);
	/** The numbers of this board window's requests the server has not answered yet: each answer says its line once, and
	 *  none after the window closes. */
	TArray<int32> BoardAsksOpen;
	/** A joined client: the open board's notices as its window last drew them (GetBoardNotices), so that a click asks
	 *  for the notice he saw, never one the server's word put there since; and the board's count of notices made then,
	 *  and the places it showed he may take (a bit for each), for "Take all". */
	mutable FName BoardShownId;
	mutable TArray<FBSBoardNotice> BoardShown;
	mutable int32 BoardShownMade = 0;
	mutable int32 BoardShownMask = 0;
	/** Tests: the number the last board request named (AskBoard). */
	int32 BoardLastAskNumber = 0;
	/** A test's notice kept by BSBoardAsk "keep", asked for again by "takekept" (a notice that is gone). */
	FBSBoardNotice BoardKept;
	/** A server: the last number given to a notice of any hero's (FBSBoardNotice::Number), and the next one. */
	mutable int32 ServedNoticeNumber = 0;
	int32 NextServedNumber() const;
	/** The places "Take all" may take (a bit for each; all of them but for a joined client's ask: ServeBoard). */
	int32 TakeAllMask = -1;
	/** A server: he is alive and as near the board as its window stays open (and the request's slack). */
	bool IsAtBoard(const UBSQuestServed& For, const FBSBoardSpec& Board, FString& OutWhy);
	/** A server: a hero's notices on every board, once, as soon as he has a body (SyncBoards, acting for him; it fills
	 *  the quests of notices he holds too). The tick calls it, and every board request before it is served. */
	void PinServedBoards(UBSQuestServed& For);
	/** A board's quest handed in: it leaves the log for good (no Done), and a new notice hangs in its place at once. */
	void BoardHandedIn(const FBSQuestSpec& Quest);
	/** A board's quest given up (board-002): its place gets a new notice too. */
	void BoardGivenUp(FName QuestId);
	/** The random numbers a board's next notices are made with (its id, how many it made and how many were handed in). */
	FRandomStream BoardRandom(const FBSBoardSpec& Board, const FBSBoardState& State) const;
	/** A view of one of a board's notices. */
	void MakeBoardView(const FBSBoardSpec& Board, const FBSBoardNotice& Notice, FBSBoardNoticeView& Out) const;
	/** The hero's experience over all his levels (what he had at the levels below and has of this one). */
	int64 TotalExperience() const;
	int64 PurseSilver() const;
	int32 BagAccessories() const;
	/** The open objectives of every active quest, as IsNpcNeededByStep found them in this frame (they point into Data). */
	mutable TArray<const FBSQuestObjectiveSpec*> NeededOpen;
	mutable uint64 NeededFrame = 0;

public:

	/** Hand the hero a quest item as if it had been looted or given. */
	void CheatGive(FName ItemId, int32 Count) { EnsureData(); GiveItem(ItemId, Count, true); }

	/** Forget everything: no quest accepted or done, nothing held. */
	void CheatReset();

	/** A test's: hold back the counting of deeds done already (WatchGuild, CreditStates), as a build from before task
	 *  items-001 did, so that a test can write an old save (in a guild with A Banner to Stand Under open, its step not
	 *  counted). Memory only; a new session starts without it. */
	void CheatHoldCredits(bool bHold) { bCreditsHeld = bHold; }

	/**
	 * A test's hands: fight creatures of a kind as a player would until Count have fallen or Seconds are over. The hero
	 * takes the nearest living one as his target, walks into reach, uses what is ready (the first skill last), steps out
	 * of a rush's line while its tell shows, and rests between fights until his health is back. With no creature near he
	 * walks towards Towards (if given). The log says how it went; an Error if the time ran out or he died.
	 */
	void StartTestFight(FName CreatureId, int32 Count, float Seconds, const FVector2D* Towards);

	/**
	 * A test's hands at a camp (BSQuestClear): the hero fights like a player until nothing hostile lives within Radius of
	 * Centre. Whatever attacks him is fought, the nearest and weakest first (one that bites before one that keeps off);
	 * with nothing at him he rests while his health is under RestUnder (a share), then walks at the nearest that is left
	 * and pulls it; an enemy that shoots is closed with; he steps out of whatever a tell announces the way the creature
	 * itself says is out of it (ABSCreature::GetDodge), and not over an edge. He uses his four slots as a player would:
	 * a heal, a ward or a guard only when hurt, a leap back only with room behind him, a ring only with someone in it.
	 * The log's last line says what fell and what it cost him; an Error if he died or the time ran out, or if the camp
	 * emptied with fewer than Goal fallen. DieMode 1: the test means him to die (an Error if he lived); 2: to die, or to
	 * live through it with his lowest health under 15% (an Error if he ended it with more). A Goal under 0 on a leg of his
	 * way (Radius 0): nothing should come at him there, and an Error says what did (one that stood again too soon).
	 */
	void StartTestClear(const FVector2D& Centre, float Radius, float Seconds, float RestUnder, int32 DieMode, int32 Goal = 0);

	/** That fight goes on until this quest of his is ready, not until so many fell or nothing is left (BSQuestClearFor). */
	void SetTestClearUntil(FName QuestId) { TestFight.Until = QuestId; }

	/**
	 * A test's legs to a point of the ground: the hero runs straight to X, Y with the keys' own path and stops
	 * StopDistance short. The order ends when he is there, when something attacks him on the way (a player would turn
	 * and fight: the script's next line does), or with an Error when he has not moved for 6 s or Seconds are over.
	 */
	void StartTestWalkXY(const FVector2D& To, float StopDistance, float Seconds);

	/**
	 * A test's eye: a picture (Saved/Tests/<Name>.png, with the interface, from the player's camera) at a moment a
	 * script's clock cannot know. What is "tell:<ability id>" (a creature within 40 m that is the hero's target shows
	 * that ability's tell and half of it is over: its name is on the cast bar under the target) or
	 * "blow:<ability id>:<seconds>" (that long after a creature within 40 m has done it: a bolt in the air, a crew on
	 * its way). Each is taken once. LogTestShots says which were taken; an Error for each that was not.
	 */
	void AddTestShot(const FString& What, const FString& Name);
	void LogTestShots();

	/** What the hero has been struck with since the watch began (StartHurtWatch): how often by this skill or ability, and for how much. */
	void StartHurtWatch();
	FIntPoint GetWatchedHurt(FName SkillId) const;
	/** The camp's fight that ran last (BSQuestClear): how many tells its hero stepped out of. */
	int32 GetTestDodges() const { return TestFight.Dodges; }
	/** ...how many fought him at once at the most, and whether one of this kind came at him at all. */
	int32 GetTestMostAtHim() const { return TestFight.MostAtHim; }
	bool GetTestCame(FName CreatureId) const { return TestFight.CameKinds.Contains(CreatureId); }
	/** ...his lowest and highest level while it ran (0 and 0: no fight ran). */
	void GetTestLevels(int32& OutLow, int32& OutHigh) const { OutLow = TestFight.LevelLow; OutHigh = TestFight.LevelHigh; }
	/**
	 * Since StartHurtWatch: the casts of an ability whose tell began with the hero in its reach and which came to their
	 * blow (X), and how many of those the test's hands stepped out of, out of that very cast (Y).
	 */
	FIntPoint GetWatchedTells(FName AbilityId) const;

	/** A test's legs: walk (or ride, if he is in the saddle) the hero straight to a thing and stop StopDistance short. The log says when he is there; an Error after two minutes. */
	bool StartTestWalk(FName ObjectId, int32 Point, float StopDistance);

	/**
	 * Where a hero can stand beside a point: Distance from it, on ground level enough to stand on and no more than two
	 * metres above or below it. The side he would look along PreferYaw from is tried first, then the other seven.
	 * False if no side will do (OutWhere is then the preferred side all the same).
	 */
	bool FindStandBeside(const FVector& At, float Distance, float PreferYaw, FVector& OutWhere, float& OutYaw) const;

	/** The nearest level ground to a point, within Radius across and 8 m up or down, that a hero can stand beside. */
	bool FindLevelGroundNear(const FVector& At, float Radius, FVector& OutGround) const;

	/** The level's model of this mesh nearest to a point, within Reach of it: its component and its box in the world
	 *  (one instance's, where the level keeps many in one component). False when none stands there. */
	bool FindModelNear(FName MeshName, const FVector2D& At, float Reach, FBox& OutBox, class UPrimitiveComponent*& OutComponent, int32* OutInstance = nullptr) const;

	/** What the boards' check reads (BSBoardMarkers): each board's thing with its model and where its name hangs. */
	const TArray<FBSQuestThing>& GetThingRecords() const { return Things; }

	/** True if a hero at HeroLocation (his capsule's middle) is within reach of a thing at At: its range across (the
	 *  thing's own in ThingUses, else UseRange), UseHeight up or down. */
	bool IsInUseReach(const FVector& At, const AActor* Hero, FName ObjectId = NAME_None) const;

	/** How far F and a click reach this thing, flat: its own range in the settings' ThingUses, else UseRange. */
	float UseRangeOf(FName ObjectId) const;

	/** The usable thing nearest a pixel of the screen, within the click's reach in pixels: for a left click that
	 *  chooses what F does (nothing is used). False if none is there. */
	bool FindThingAtScreen(float X, float Y, FName& OutObjectId, int32& OutPoint) const;

	/** Use one thing as F does, if it is usable and in reach now (the interface's choice among everything in reach). */
	bool UseThing(FName ObjectId, int32 Point);

	/** True if a thing of the settings' UsedFromBelow stands at At, higher over the hero than F reaches, and he is near enough beneath it. */
	bool IsUsedFromBelow(FName ObjectId, const FVector& At, const AActor* Hero) const;

	/** The session remembers this point of a thing as used (a lamp lit, a pig fed; Point from 1, as the design counts). */
	bool IsPointUsed(FName ObjectId, int32 Point) const;

	/** A test's finger: press a key through the game's own input the first moment the hero is falling at least MinHeight over the ground; an Error after Seconds. */
	void StartTestKeyInAir(FKey Key, float MinHeight, float Seconds);

	/** The glider the quests give or lend, the places of the glides and how far the hero is from each, as lines for the log. */
	void LogGlide() const;

	/** CHEAT for a test that begins in the middle of the quest line: a quest counts as handed in, with no reward. */
	bool CheatMarkDone(FName QuestId);
	/** Rebuild a single-player recording book in one pass. Leave open quests and repeatable boards out. */
	void PrepareRecordingBook(const TArray<FName>& Done);
	void StopTestFight(const TCHAR* Why, bool bError);

	void LogStatus(bool bEveryQuest) const;
	void LogThings(bool bEveryThing) const;

	/** A mark's poles that have a body in the level now; where the first stands, whether it shows its name, and whether the map has it as a goal of its own. */
	int32 GetMarkBodies(FName ObjectId, FVector& OutFirst, bool& bOutNamed, bool& bOutGoal) const;

	/** Where a thing stands in this level, on the ground (Point from 0). False if there is none, or no ground there. */
	bool GetThingLocation(FName ObjectId, int32 Point, FVector& OutLocation);

	/** Use a thing by name as a right click on it would (reach is checked). */
	bool UseThingByName(FName ObjectId, int32 Point);

	/** A spyglass's sights (BSSpyglass.h): the list of an active quest's objective; whether one is seen; one seen now (it counts once, and its line goes to the chat). */
	bool GetSights(FName QuestId, FName ObjectiveId, TArray<FBSQuestSight>& Out);
	bool IsSightFound(FName QuestId, FName ObjectiveId, FName SightId) const;
	bool CountSight(FName QuestId, FName ObjectiveId, FName SightId);
	void SetLogEvents(bool bOn) { bLogEvents = bOn; }
	const FBSQuestData& GetData() const { EnsureData(); return Data; }

	/** Whether a quest gives this reward to the player: a thing made for one class (a weapon) goes only to that class. */
	bool GivesToPlayer(FName ItemId) const;

	/** A quest's reward items. */
	static const TArray<FBSQuestItemSpec>& RewardItemsOf(const FBSQuestSpec& Quest);

private:
	bool EnsureData() const;
	UBSQuestSession* GetSession() const;
	UBSNpcSubsystem* GetPeople() const;
	UBSCombatComponent* GetPlayerCombat() const;
	int32 PlayerLevel() const;
	FName PlayerClass() const;
	FString NpcName(FName NpcId) const;

	void HookInput(APlayerController* Controller);
	void OnYesKey();
	void OnNoKey();

	bool HandleOpeningLine(FName NpcId, FString& OutText);

	UFUNCTION()
	void HandleTalkStarted(FName NpcId, ABSNpcCharacter* Npc);

	UFUNCTION()
	void HandleTalkEnded(FName NpcId);

	UFUNCTION()
	void HandleUnitDied(UBSCombatComponent* Unit, UBSCombatComponent* Killer);

	/** Online: a party's member who shares a kill (combat's OnKillShared) counts it in his own book, as its owner does
	 *  his: only what that book asks (piece G). */
	void HandleKillShared(const FBSKillShare& Share);

	/**
	 * Quest drops. At a kill by the hero, every open "collect" objective with "drop" that names the creature (target or
	 * also_counts) notes its item, once per item and kill, at the best chance among them, with every objective that
	 * wanted it; the kill's own loot (HandleLoot, a moment later in the same call and frame: UBSCombatSubsystem::NoteDeath
	 * tells the death, then gives the loot) strikes off what it brought of that kill's; the next tick gives the rest as
	 * loot of its kill, so the bag, the toast and the count take it as they take any loot, but only while the hero is the
	 * same and one of the objectives still wants it.
	 */
	struct FQuestDropWant
	{
		FName Quest;
		FName Objective;
	};
	struct FQuestDropDue
	{
		TWeakObjectPtr<UBSCombatComponent> Killer;
		FName Item;
		/** Every open objective that wanted it at the kill: it is given once if any of them still wants it. */
		TArray<FQuestDropWant, TInlineAllocator<2>> Wants;
		/** Which kill it came from (QuestDropKill then), and in which frame: only that kill's loot, in that frame, strikes it off. */
		int32 Kill = 0;
		uint64 Frame = 0;
		/** On a server: whose book wanted it (null in single player). */
		TWeakObjectPtr<UBSQuestServed> For;
	};
	friend class UBSQuestServed;
	/** On a dedicated server: the hero the rules act for now (only for the length of one call). Then GetSession is his
	 *  book, GetPlayerCombat his unit and GetBag his bag, and what single player would say and show goes into his Words. */
	UBSQuestServed* Served = nullptr;
	UPROPERTY()
	TArray<TObjectPtr<UBSQuestServed>> ServedHeroes;
	/** Each bound book by its body, kept as each is bound, bound again or let go (BindServed), and checked again on every
	 *  use: the server asks for each hero's book each tick (UBSNetHeroComponent's right to ride), so FindServed searches
	 *  nothing, and a body with no book here is answered at once. TickServer sweeps it only after a
	 *  player left or a bound body was destroyed (bServedGone). */
	TMap<FObjectKey, TWeakObjectPtr<UBSQuestServed>> ServedIndex;
	bool bServedGone = false;
	/** Binds a book to a body (or to none) and keeps ServedIndex with it. */
	void BindServed(UBSQuestServed& Each, AActor* Hero, UBSCombatComponent* Unit, UBSInventoryComponent* Bag);
	/** On a dedicated server: whose quests a unit's kills and loot count in; null elsewhere, and for anyone else. */
	UBSQuestServed* ServedFor(const UBSCombatComponent* Unit) const;
	void TickServer(float DeltaTime);
	void TickJoined();
	/** Say it: at once in single player, through his client when a server's rules act for a hero. */
	void Tell(EBSQuestWord Word, FName Quest = NAME_None, FName Thing = NAME_None, int32 Count = 0);
	void ShowWord(const FBSQuestWord& Word);
	/** A joined client: what a person opens with, from the server's book; what the talk counts is asked of the server. */
	bool OpenTalkOnline(FName NpcId, FString& OutText);
	/** A joined client: the use is asked of the server. A thing to gather is gone at the press, as in single player. */
	bool AskUse(FBSQuestThing& Thing, const FBSQuestObjectiveSpec& Objective);
	/** A joined client: the server's answer to it. */
	void HearUse(FName ObjectId, int32 Point, bool bDone, int32 Ask);
	/** A joined client, a server: the things are placed with the people (a server makes no bodies of them). */
	void PlaceThingsOnline();
	/** A thing to gather, or a plain thing to use, that an open objective wants: what it gives, takes and counts. */
	bool CountGathered(FBSQuestThing& Thing, FName QuestId, const FBSQuestObjectiveSpec& Objective);
	bool CountUsed(FBSQuestThing& Thing, FName QuestId, const FBSQuestObjectiveSpec& Objective);
	/** Seconds until a thing picked up is there again. */
	double RespawnSecondsOf(FName ObjectId) const;
	/** A joined client: the server answered the talk or the hand-in with this person. */
	void HearAnswer(FName NpcId, bool bDone, int32 Ask);
	/** A joined client: the server's book of his quests, made with its first word. A record of this world's alone: what
	 *  this process keeps of a single-player game is left as it is, and no save knows this one. */
	UPROPERTY()
	TObjectPtr<UBSQuestSession> JoinedBook;
	/** A joined client: the person whose talk or hand-in the server has not answered yet; whether they had words of the
	 *  step for him (then no new offer follows them, as in single player); the quest whose thanks they have said already. */
	FName AskedNpc;
	bool bAskedSaid = false;
	/** The number of that request: the answer to one asked before it is not its answer. */
	int32 AskedNo = 0;
	/** A joined client: the number its last request got. */
	int32 LastAsk = 0;
	FName AskedThanked;
	/** A joined client: the number of a chest's "take all" the server has not answered (0: none), and the sights of a
	 *  glass asked for and not answered, by their numbers. */
	struct FAskedSight
	{
		FName Quest;
		FName Objective;
		FName Sight;
		double At = 0.0;
		int32 Opening = 0;
	};
	int32 LootAsk = 0;
	double LootAskAt = 0.0;
	TMap<int32, FAskedSight> AskedSights;
	/** A joined client: how often it has opened a glass (a sight's answer is for the opening it was asked in). */
	int32 GlassOpening = 0;
	/** A sight the server did not count, or never answered, is to be held in the lens again: in the opening it was asked
	 *  in, and only while the book has not got it. */
	void UnfindSight(const FAskedSight& Asked);

	/** What a person opens with by the book alone, once nothing is to count or to hand in: what they offer, the reminder
	 *  of a quest under way, or that a quest waits for his level. */
	bool OpenWithBook(FName NpcId, FString& OutText);
	/** What talking to this person counts (a talk, a delivery), and the first step's words for it. False: it counted nothing. */
	bool CountTalk(FName NpcId, FString& OutSaid);
	/** A quest ready to hand in is handed in and paid. Choice: an index of its rewards to choose from, -1 for the hero's class's. */
	bool PayTurnIn(const FBSQuestSpec& Quest, FName NpcId, int32 Choice, bool bLoot);
	/** What the person asks for in the quest's window is given: the quest is taken with it where it is still an offer. */
	bool GiveTo(const FBSQuestSpec& Quest, const FBSQuestObjectiveSpec& Objective, FName NpcId, FName ItemId);
	/** On a server: the hero is alive and within reach of one of the object's points (any, or the one named). */
	bool IsNearObject(const UBSQuestServed& For, FName ObjectId, FString& OutWhy);
	/** The purse can take this much more. */
	bool PurseTakes(int32 Silver) const;

	// ---- the last kinds of quest online (online-a-001; BSQuestOnlineKinds.cpp)
	/** A server: every hero's seat, glide, ride, offer of grass and own state, each tick. */
	void TickServerKinds(float DeltaTime);
	/** Whether an objective of these kinds is played online yet (WorksOnline asks; a kind stays shut until its test passes). */
	bool IsKindOnline(const FBSQuestSpec& Quest, const FBSQuestObjectiveSpec& Objective) const;
	/** ... and whether quest.use may count this objective: a seat, a guild's book, a mount's choice have their own requests. */
	bool IsUsedByKey(const FBSQuestObjectiveSpec& Objective) const;
	/** A joined client: his seat, the tale, the lent glider, the swindler's staging; the own state put into the book. */
	void TickJoinedKinds(float DeltaTime);
	/** A line of these kinds, by its key (EBSQuestWord::Said): the chat, the red line or the toast, in this machine's language. */
	void SayKind(FName Line, FName Thing, int32 Count);
	/** A joined client: the server's answer to a request of these kinds (EBSQuestWord::Own). */
	void HearOwn(const FBSQuestWord& Word);
	/** A server: his own state as one number, and all of it sent to his client. */
	uint32 OwnStateHash(const UBSQuestServed& For) const;
	void TellOwnState(UBSQuestServed& For);
	/** A joined client: the own state the server told, kept apart from the book (whose news may come before or after
	 *  it, and which a whole book's news empties) and written into the book whenever the two differ. */
	struct FOwnState
	{
		bool bTold = false;
		int32 Serial = 0;
		FName Mount;
		TMap<FName, FName> Chosen;
		TMap<FName, FBSBoardState> Boards;
		TMap<FName, int32> Tallies;
	};
	FOwnState OwnKept;
	FOwnState OwnComing;
	int32 OwnApplied = -1;
	double NextOwnAsk = 0.0;
	void ApplyOwnState();
	/** A joined client: a request of these kinds gets the next number (LastAsk) and goes to the server. 0: not sent. */
	int32 AskKind(const TCHAR* Kind, FBSNetArgs& Args);
	/** A joined client, the seat: the number of the request to sit that the server has not answered (0: none), when it
	 *  was sent, and whether the server has set him on the seat (then the body is eased onto it and sits down). */
	int32 SeatAsk = 0;
	double SeatAskedAt = 0.0;
	bool bSeatGranted = false;
	/** ... the number of the first request of this sitting (0: he does not sit): an answer to it or to any later one (he
	 *  asks again as he sits; numbers only grow) starts a tale, even one that comes after a request sent again; an answer
	 *  from a seat he has left, with a lower number, is let go. */
	int32 SeatFirstAsk = 0;
	/** ... the tale he heard to its end, to be told to the server (asked again a few times while it says "too soon"), and
	 *  the number of the first request for it (0: none yet): an answer to it or a later one is taken, so a late "heard"
	 *  counts after a request sent again, and an answer about an older tale never ends this one. A refusal ends the asking
	 *  only when it answers the last request (HeardLastAsk): an older request's late "too soon" does not. */
	FName HeardTale;
	double NextHeardAsk = 0.0;
	int32 HeardAsks = 0;
	int32 HeardFirstAsk = 0;
	int32 HeardLastAsk = 0;
	bool bSceneBoundOnline = false;
	/** A server: the seconds a told piece takes on this machine, by its lines. 0: no such piece. */
	double TaleSeconds(FName SceneId) const;
	/** A joined client: F on a thing of these kinds (a seat, the guild's book, a mount's choice, a board), which have
	 *  requests of their own. False: it is none of them (the plain use goes on). */
	bool UseKindOnline(int32 Index, const FBSQuestObjectiveSpec* Objective, bool bUsable, FName QuestId, bool& bOutDone);
	/** A joined client, the guild book: the number of the request the server has not answered, what it asked and under
	 *  which banner he stood then. */
	int32 GuildAskNo = 0;
	FName GuildAskVerb;
	FString GuildAskName;
	FString GuildAskWas;
	/** A server: he stands at a guild ledger of the design, or beside a keeper of the book. */
	bool IsAtGuildBook(const UBSQuestServed& For, FString& OutWhy);
	/** A server: he is off the seat the server set him on (he moved, died, fights, rides): noted. */
	void WatchSeat(UBSQuestServed& For);
	/** A server: the told piece a step of his listens for, and the time he spends in earshot of its teller. */
	void WatchTale(UBSQuestServed& For, float DeltaTime);
	/** Online: a served hero's glides, as the server sees them (BSQuestGlide.cpp): the jump, the practice glide, the
	 *  landing at home, and a fall into the rift (back to the Leap). */
	void WatchGlide(UBSQuestServed& For);
	void WatchPracticeFall(UBSQuestServed& For, ACharacter& Hero, const class UCharacterMovementComponent& Movement, const class UBSGlideComponent& Glide);
	/** A server: the grass a served hero holds out to an animal of the paddock, eaten (then the mount is his), and the
	 *  posts of the lap he rides past in the saddle (BSQuestThings.cpp). */
	void WatchOffer(UBSQuestServed& For);
	void WatchRide(UBSQuestServed& For);
	/** A server: the served hero stands beside the animal (its row of the stable), alive, and still carries what the
	 *  mount's quest had him gather for it (the grass). Why not, if not. */
	bool MayFeedAnimal(const UBSQuestServed& For, FName Animal, FName QuestId, FString& OutWhy) const;
	/** A joined client: the mount's choice is the server's ("choose", "feed", "take"; What: the mount or the animal's
	 *  row). True when it was asked. */
	bool AskMount(const TCHAR* Verb, FName What);
	int32 MountAskNo = 0;
	/** A joined client: the next look for the gate of light at the lap's next post. */
	double NextGateOnline = 0.0;

	/** The creatures to find and lead, and their ambushes: the world's in single player, one player's own on a server. */
	TArray<FBSQuestThing>& LedThings() { return Served ? Served->Led : Things; }
	const TArray<FBSQuestThing>& LedThings() const { return Served ? Served->Led : Things; }
	TMap<FName, FBSQuestAmbushRun>& LedRuns() { return Served ? Served->AmbushRuns : AmbushRuns; }
	const TMap<FName, FBSQuestAmbushRun>& LedRuns() const { return Served ? Served->AmbushRuns : AmbushRuns; }
	/** Who leads them: the player's hero, or the one a server's rules act for. */
	const class ACharacter* LeadHero() const;
	/** An ambush's camp of creatures, and a led creature's own: each player's has its own name on a server. */
	FName TagOf(FName QuestId, FName AmbushId) const;
	FName LedTag(FName CreatureId) const;
	/** A creature to find is found, or called again: it follows the hero. */
	bool UseLed(FBSQuestThing& Thing, FName QuestId, const FBSQuestObjectiveSpec& Objective);
	bool ServeLed(UBSQuestServed& For, FName CreatureId, FString& OutWhy);
	/** On a server: his animals have their bodies near him, follow him and are ambushed. */
	void UpdateLedOnServer(UBSQuestServed& For, float DeltaTime);
	/** He left, or has another body: his animals and their ambushes go (found before, they are called again). */
	void DropLed(UBSQuestServed& For, const TCHAR* Why);
	/** The quest he brought this creature home for is handed in. */
	bool IsLedHandedIn(const FBSQuestThing& Thing) const;
	/** On a server: the glass he opened is shut for him (he left it, died, or has another body). */
	void CloseGlass(UBSQuestServed& For);
	/** On a server: he stands alive at the glass he opened, in the body that opened it. */
	bool IsAtGlass(const UBSQuestServed& For) const;
	/** An objective's place in its quest as one number (a word carries ids and numbers), and the objective at it. */
	static int32 PlaceOfObjective(const FBSQuestSpec& Quest, FName ObjectiveId);
	static const FBSQuestObjectiveSpec* ObjectiveAtPlace(const FBSQuestSpec& Quest, int32 Place);
	/** The camera goes into a glass (single player at the press; a joined client with the server's answer). */
	bool OpenGlass(FBSQuestThing& Thing, FName QuestId, FName ObjectiveId);
	/** A joined client: the body the server made for this player's animal. */
	void FindOwnLed(FBSQuestThing& Thing, const ACharacter* Hero);
	void HandleFollowerNews(const ABSCreature* Creature, const UBSCombatComponent* Leader, EBSFollowWay Way);
	void ShowLedLost(FName QuestId, FName CreatureId);
	void CountDeath(UBSCombatComponent* Unit, UBSCombatComponent* Killer);
	int32 LastServedNumber = 0;
	bool bFollowersBound = false;

	void NoteQuestDrops(UBSCombatComponent* Killer, FName CreatureId);
	void GiveQuestDrops();
	TArray<FQuestDropDue> QuestDropsDue;
	int32 QuestDropKill = 0;
	bool bGivingQuestDrops = false;

	/** A test's hands count what each kind of blow cost the hero. */
	UFUNCTION()
	void HandleTestHurt(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId, bool bKilled);

	UFUNCTION()
	void HandleLoot(UBSCombatComponent* Unit, FName ItemId, int32 Count);

	void HandleSceneFinished(FName SceneId, bool bCompleted);

	/** A thing left the bag. If a quest of the log still needs it and the quests did not take it themselves, it is put back and the player is told. */
	UFUNCTION()
	void HandleBagItemRemoved(FName ItemId, int32 Count);

	/** A thing of the bag was used: one that starts a quest when opened (the treasure map, quests-002) starts it. */
	UFUNCTION()
	void HandleBagItemUsed(FName ItemId, int32 Slot);

	/**
	 * The people and the stable's animals a quest stages (FBSQuestSpec::LiesUntilReady, RestsOnceTaken): the wounded man
	 * lies until he has been helped, the dog that led the hero to him rests beside him once the quest is taken. With the
	 * markers, and at once when a quest changes.
	 */
	void UpdateQuestStaging();

	// The swindler (BSQuestSwindle.cpp): his talk, the round of the shell game, where he is in his quest.
	bool HandleSwindlerTalk(FName NpcId, FString& OutText);
	bool OpenObjectiveChoice(FName NpcId, FString& OutText);
	/** bPaid: online, the server took the stake and set him at the table (ServeShell); the round is shown. */
	bool StartShellRound(bool bPaid = false);
	/** Online (online-a-001): the swindler's talk on a joined client, from his own book: no breath on the run, his hands
	 *  full with the watchman, his table's round, or the quest's choice. True: it was his (bOutResult: what the caller
	 *  returns). */
	bool OpenSwindleOnline(FName NpcId, FString& OutText, bool& bOutResult);
	/** A joined client: a button of a choice's window (the quest's answer, or the table's round) asked of the server. */
	bool ChooseOnline(int32 Index);
	/** A joined client: the server's answer to the choice or to the round (EBSQuestWord::Own: "choose", "shell"). */
	void HearSwindleOnline(const FBSQuestWord& Word);
	/** A server: where a person stands for this hero (the swindler's place follows his own quest: on his flight, where
	 *  he has run to by now), in the level. */
	bool PersonPlaceFor(FName NpcId, FVector& OutAt) const;
	/** A server: when the served hero's swindler began to run (his accusation, as the server saw it). */
	void WatchSwindler(UBSQuestServed& For);
	/** A joined client: the choice and the round asked of the server and not answered yet. */
	int32 ChooseAskNo = 0;
	FName ChooseAskNpc;
	FName ChooseAskQuest;
	FName ChooseAskObjective;
	FName ChooseAskOption;
	int32 ShellAskNo = 0;
	void EndShellRound(bool bEarly);
	/** The round's layer and keys go, and its player and its hero get back what the round took (the moves, the view,
	 *  the body shown): at a round's end and at the world's end alike. */
	void GiveShellBack();
	void SpawnShellGame();
	void UpdateSwindle(float DeltaTime);
	int32 WantedSwindleState() const;
	void ShowSwindleState(int32 Wanted, bool bAtOnce);
	FVector2D SwindlerHome() const;
	TWeakObjectPtr<ABSShellGame> ShellTable;
	/** The looks for the ground under the table in this level so far, and when the next may be. The land can come a
	 *  moment after the level; a level with no ground there (the small test level) is given up after a few looks, said
	 *  once (online-a-001: until then the warning came every frame). */
	int32 ShellTableLooks = 0;
	double ShellTableNextLook = 0.0;
	double ShellTableFirstLook = -1.0;
	/** The swindler's state as shown (0 at his table, 1 fled, 2 back at his table paid off, 3 held by the watch; -1 not
	 *  yet shown) and what a move under way ends in (the same numbers; -1: none). */
	int32 SwindleShown = -1;
	int32 SwindleArriving = -1;
	double SwindleNextTalk = 0.0;
	int32 SwindleTalkTurn = 0;
	bool bShellRound = false;
	bool bShellBannerShown = false;
	double ShellOverAt = -1.0;
	double ShellPickSince = -1.0;
	int32 ShellRounds = 0;
	int32 ShellWins = 0;
	/** What a round changes, given back at its end: the camera's turn and whether the hero was shown. */
	FRotator ShellPrevControl = FRotator::ZeroRotator;
	bool bShellHeroWasHidden = false;
	/** The parts of the interface a round hid (the bars, frames, map and tracker: the table has the screen), shown again after it. */
	TArray<FName> ShellHidParts;
	/** The parts the last round hid and gave back: the idle check looks at these, not at a list of its own (a part the
	 *  player had hidden before the round stays hidden, and is right to). */
	TArray<FName> ShellGaveBackParts;
	void ShowRoundInterface(bool bRound);
	/** The round's mouse and keys (quests-002-fix-1): a cup chosen by them, and Escape at the table. */
	UPROPERTY(Transient)
	TObjectPtr<class UBSShellPick> ShellPick;
	/** The player whose round runs: the round's camera, moves and view are given back to him (the judge's read of
	 *  quests-002-fix-1: not to whoever is the world's first player by then). */
	TWeakObjectPtr<APlayerController> ShellPlayer;
	/** The hero the round hid and turned, kept with the player: the round's end gives back to these two and to nobody else (a hero made anew meanwhile is not the one it hid). */
	TWeakObjectPtr<ACharacter> ShellHero;
	/** The round was begun the old way (bs.OldWay.Shell 1, for the task's before film): only such a round has no choosing layer, and only in it does he pick for the hero after a while. */
	bool bShellOldRound = false;
	/** A joined client: the server took the stake of the round that runs, and its name for it; its end is told to it
	 *  ("end" with that name). */
	bool bShellRoundPaid = false;
	int32 ShellPaidRound = 0;
	/** The round's player; with no round, the player of this machine. */
	APlayerController* GetShellPlayer() const;
	void HandleShellCup(int32 Slot);
	void HandleShellLeave();

	/** The things of the bag the open "give" objective of this quest at this person would take: their ids and names. */
	void FindGiveOptions(const FBSQuestObjectiveSpec& Objective, TArray<FBSQuestItemStack>& Out) const;

	/** A loot thing used (the treasure's chest): its window opens with what it holds; "Take all" counts the objective. */
	bool OpenLoot(const FBSQuestSpec& Quest, const FBSQuestObjectiveSpec& Objective);

	/** A sale whose thing was put back gives its silver back as well. */
	UFUNCTION()
	void HandleTraded(FName NpcId, FName ItemId, int32 Count, int32 Silver, bool bBought);

	void GetOpenObjectives(const FBSQuestSpec& Quest, const FBSQuestProgress& Progress, TArray<const FBSQuestObjectiveSpec*>& Out) const;
	bool Advance(FName QuestId, FName ObjectiveId, int32 Amount);
	/**
	 * What the hero already carries counts for an objective that asks him to take it from a creature, as soon as that
	 * objective is open: a hero who felled Foreman Brugga before he took The Dark Beacon has the lens in his bag and
	 * need not fell her again (before 30 Nov 2026 only a loot event while the quest was open counted).
	 */
	void CreditCarried(FName QuestId);
	bool StartQuest(const FBSQuestSpec& Quest);
	bool TalkCompletes(const FBSQuestSpec& Quest, const FBSQuestProgress& Progress, FName NpcId) const;
	bool ObjectiveIsPerson(const FBSQuestObjectiveSpec& Objective, FName NpcId) const;
	const FBSQuestSpec* FindTurnIn(FName NpcId) const;
	const FBSQuestSpec* FindOffer(FName NpcId) const;
	const FBSQuestSpec* FindInProgress(FName NpcId) const;
	void OpenDialog(EBSQuestDialogKind Kind, const FBSQuestSpec& Quest, FName NpcId, const FString& Text);
	void AnnounceDialog();
	/** AlreadySaid: a quest whose words the person has said already (online, while the server's answer was on its way). */
	bool OpenNextDialog(FName NpcId, FName AlreadySaid = NAME_None);
	void EndDialog();

	void MakeEntry(const FBSQuestSpec& Quest, FBSQuestLogEntry& Out) const;
	/**
	 * Whether the log shows a step's objectives (board-001): every step that has come, and a later one marked
	 * "shown_from_start"; every step of a quest that is done or ready to hand in. Progress null: none has come but the first.
	 */
	bool IsStepShown(const FBSQuestSpec& Quest, const FBSQuestProgress* Progress, EBSQuestState State, int32 StepIndex) const;
	/** A step whose objectives are all counted, or one for another answer of the quest's choice (quests-002). */
	static bool IsStepPassed(const FBSQuestSpec& Quest, const FBSQuestProgress& Progress, int32 StepIndex);
	/** A step for one answer of the quest's choice ("only_if") while another answer, or none yet, was given. */
	static bool IsStepOffBranch(const FBSQuestSpec& Quest, const FBSQuestProgress* Progress, int32 StepIndex);
	/** Whether the tracker shows a step's objectives: the step at hand, and a later one marked "shown_from_start". */
	bool IsStepTracked(const FBSQuestSpec& Quest, const FBSQuestProgress& Progress, int32 StepIndex) const;
	/** The tracker's line for a quest ready to hand in: "Return to Oswin (Oswin's Stable)". */
	FString ReturnText(const FBSQuestSpec& Quest) const;
	void MakeRewards(const FBSQuestSpec& Quest, FBSQuestRewards& Out) const;
	/** The ending of the answer the hero chose (quests-002), or none. */
	const struct FBSQuestEndingSpec* EndingOf(const FBSQuestSpec& Quest) const;
	/** The thanks of the hand-in: the ending's own, else the quest's. */
	FString CompletionTextOf(const FBSQuestSpec& Quest) const;
	FString RewardLine(const FBSQuestRewards& Rewards) const;
	static FString TrackerText(const FBSQuestObjectiveSpec& Objective, int32 Count);
	/** The tracker's line as the log and the tracker show it: the design's, but "Reach Dawnglade" for a landing he came down short of. */
	FString ObjectiveText(const FBSQuestObjectiveSpec& Objective, int32 Count) const;
	static const TCHAR* StateWord(EBSQuestState State);

	/** The hero's bag and purse (combat's inventory); null until his hero is a unit of combat. */
	UBSInventoryComponent* GetBag() const;
	/** Into the bag; what does not fit waits there for room, and nothing is lost. */
	void GiveItem(FName ItemId, int32 Count, bool bSay);
	bool TakeItem(FName ItemId, int32 Count);
	void GiveSilver(int32 Amount);
	/** What a quest handed out, and with bGathered what it had gathered, is taken from the bag as far as the hero still carries it (the hand-in; a quest given up). */
	void TakeQuestItems(const FBSQuestSpec& Quest, bool bGathered);
	void EarnTitle(FName TitleId);
	void Post(const FString& Text);
	void Toast(const FString& Title, const FString& Line) const;
	void ShowError(const FString& Text) const;
	/** Tests: how many refusals the interface was given (ShowError), and the last one's words. */
	mutable int32 ErrorsShown = 0;
	mutable FString LastErrorShown;
	void Note(const FString& Text) const;
	void Changed();

	// --- BSQuestThings.cpp: things of the world
	void RebuildThings();
	void ClearThings();
	void UpdateThings();
	void UpdateRide();
	/** Where a ride's point is ridden through: the thing's own place, or the middle of the way beside it (bHasPass); Z as the thing's. */
	FVector RidePoint(const FBSQuestThing& Thing) const;
	void UpdateFollowers(float DeltaTime);
	bool SpawnThing(int32 Index);
	bool GroundThing(FBSQuestThing& Thing);
	/**
	 * Puts away the board models the level still has where no board is (FBSQuestData::BoardsGone; task hud-001): hidden
	 * and out of everybody's way. Looked for a few times after the things are placed, then no more.
	 */
	void PutAwayGoneBoards();
	/** The open objective a thing serves now, if any. bOutUsable: F does something with it (not for a post to ride past or a creature being led). */
	const FBSQuestObjectiveSpec* FindObjectiveFor(const FBSQuestThing& Thing, FName& OutQuestId, bool& bOutUsable) const;
	bool IsSpent(const FBSQuestThing& Thing) const;
	/** Where a thing's body is now (its stand-in, or the creature combat made for it). False if it has none. */
	bool ThingBodyAt(const FBSQuestThing& Thing, FVector& OutLocation) const;
	bool IsGateAfterQuest(const FBSQuestThing& Thing) const;
	/** A thing that stands only for a quest (places.json "quest_only"): whether the step at hand of a quest of the hero's asks for it now. */
	bool IsQuestOnlyAsked(FName ObjectId) const;
	/** False for a quest-only thing no step of the hero's asks for now: it is not in the world for him. */
	bool IsThingInWorld(const FBSQuestThing& Thing) const;

	/** F at one of the stable's animals: the hero holds the grass out, it eats, and a moment later its kind is his mount. */
	bool OfferSweetgrass(int32 ThingIndex);
	/** The offer's end: the animal has eaten. */
	void UpdateOffer();
	/** Stands the gate of light at the point a ride has him pass next, and takes it away when there is none. */
	void UpdateGate();
	/** The ring of light on the ground of a landing ring's middle (FBSQuestMark::bMiddle), lying along the ground's slope.
	 *  Null while the ground under any of its eight points is not found: the middle is then not stood, and is asked again. */
	class ABSQuestGate* MakeLandingRing(const FBSQuestThing& Thing, const struct FBSQuestMark& Mark);
	/** Stands the faint gate at the point after the next (bGateAfter), across the way, or takes it away. */
	void UpdateGateAfter(int32 Next, FName QuestId);
	/**
	 * The ride's point before (Direction -1) or after (+1) this thing, as a rider meets them: along an object's posts in
	 * their order, and past the last (or before the first) to the ride objective after (or before) its own in the same
	 * step (the lap's five gates, then its finish). INDEX_NONE where the ride begins or ends. QuestId: the quest that
	 * wants the point, so that the next ride is its own (none: the first quest in the data that rides past the thing).
	 */
	int32 FindRideNeighbour(int32 ThingIndex, int32 Direction, FName QuestId = NAME_None) const;
	/** The mount is his: said, saved, and counted if the quest asks for the choice now. bFed: an animal took the grass from his hand. */
	bool TakeMount(FName MountId, bool bFed);
	/** The line of a mount taken (bFed: it ate the grass from his hand): in single player, and on his client online. */
	void SayMountTaken(FName MountId, bool bFed);
	/** A mount's name as the game shows it ("White Stag"). */
	FString MountName(FName MountId) const;
	/** A guild ledger (the thing a guild objective names): it can be opened with or without the quest. */
	bool IsLedger(const FBSQuestThing& Thing) const;
	bool bGuildLedger = false;
	mutable TSet<FName> LedgerIds;
	mutable int32 LedgerQuests = INDEX_NONE;
	FVector GuildLedgerAt = FVector::ZeroVector;
	/** The wait against guild hopping ends at this time of the world (memory only: a new session or a load starts without it). */
	double GuildRejoinAt = -1.e9;
	float GuildRejoinOverride = -1.f;
	/** After a load: CreditStates for every quest of the log, on a later frame (the hero's identity is restored by then). */
	bool bCreditStatesPending = false;
	/** A board had nothing pinned when the save was read (SyncBoards): its notices are pinned a frame later, for the hero's level. */
	bool bBoardsPending = false;
	/** The hero's guild as WatchGuild saw it last. */
	FString SeenGuild;
	/** CheatHoldCredits: nothing done already is counted while it is on. */
	bool bCreditsHeld = false;
	/** The person whose opening line just counted an objective: her greeting opens no guild book (asked again, it does). */
	FName TalkCountedNpc;
	bool CreatureBelongs(FName CreatureId) const;
	int32 FindThing(FName ObjectId, int32 Point) const;
	/** He uses the thing: the rules at once (UseNow), and his hands go to it (AN, Animation/BSHandWork.h). */
	bool DoUse(int32 Index);
	bool UseNow(int32 Index);

	/**
	 * The thing his hand is on its way to. Its use has counted at the press; it is only shown as it was (a mushroom
	 * stands, a lamp is dark) until the hand is there. Taken: a thing picked up, no longer among Things. At: nothing new
	 * is stood there meanwhile (the chest under the mound).
	 */
	struct FHandsHold
	{
		bool bOn = false;
		FName Id;
		int32 Point = 0;
		FVector At = FVector::ZeroVector;
		TWeakObjectPtr<ABSQuestObject> Taken;
		/** Which use it is (a use within a use has its own). */
		uint32 Serial = 0;
	};
	FHandsHold HandsHold;
	uint32 HandsSerial = 0;
	bool ArmHands(int32 Index);
	bool IsHandOnWayTo(FName ObjectId, int32 Point) const { return HandsHold.bOn && HandsHold.Id == ObjectId && HandsHold.Point == Point; }
	/** A thing that was picked up goes: now, or as his hand is on it. */
	void TakeAway(FBSQuestThing& Thing);
	/** His hand is there, or will not come (for that use: a later one has its own). */
	void HandIsThere(uint32 Serial);
	/** Something goes from his hand to this person's, or back. */
	void HandTo(FName NpcId);

	/** A thing that shows only near (FBSQuestObjectSpec::ShownWithinCm) and the hero is farther: no name, marker or pin. */
	bool IsHiddenByDistance(const FBSQuestThing& Thing) const;
	/** Begins what this quest's open objectives ask to be told; the told piece that is going now for one of them, or none. */
	FName StartOpenScenes(FName QuestId);
	const FBSQuestObjectiveSpec* FindMountObjective(FName* OutQuestId = nullptr) const;
	void OpenMountChoice();
	bool HandleUseKey();
	bool HandleWorldClick(float X, float Y);
	static FName UsedKey(FName ObjectId, int32 Point);
	/** A quest given up: the points its own things recorded as used (the lamps it lit, the brazier) are free again and
	 *  the world they changed changes back, so that the quest taken again can be done again. */
	void ForgetUsedThings(const FBSQuestSpec& Quest);
	/** After a restore: a point used for a quest that is neither in the log nor done is free again, and a quest in the
	 *  log holds no more points of a thing than it has counted (a save of a build before the comb kept the lamps of a
	 *  quest given up). Each point kept is given to its quest. */
	void ReconcileUsedPoints(UBSQuestSession& Session);
	/** A quest handed in, or a point still used, holds this state of the world on. */
	bool IsWorldChangeHeld(FName State) const;
	/** A quest other than Except, in the log or done, that wants this thing (an interact objective on it), or none. */
	FName FindOtherHolder(const UBSQuestSession& Session, FName ObjectId, FName Except) const;
	bool bAbandonAsOldBuild = false;

	// --- BSQuestTestDrive.cpp: a test's hands
	void UpdateTestFight(float DeltaTime);

	/** One creature's tells as the hands see them: its cast now, whether he stood in its reach when the tell began, and his step out of that very cast. */
	struct FTestTell
	{
		FName Ability;
		/** Where its cast stood at the last look (a rush's phase or an ability's: EBSRushPhase). */
		uint8 Phase = 0;
		bool bThreat = false;
		bool bStepped = false;
		double Seen = -1.0;
		double Started = -1.0;
		FVector From = FVector::ZeroVector;
		uint64 Frame = 0;
	};

	struct FTestFight
	{
		bool bRunning = false;
		FName Kind;
		int32 Wanted = 0;
		int32 Killed = 0;
		double Started = 0.0;
		double Deadline = 0.0;
		bool bHasTowards = false;
		FVector2D Towards = FVector2D::ZeroVector;
		TWeakObjectPtr<AActor> Foe;
		bool bResting = false;
		float RestHealth = 0.f;
		double RestStarted = 0.0;
		float RestSeconds = 0.f;
		int32 Sidesteps = 0;
		bool bInTell = false;
		float SideSign = 1.f;
		float LowestHealth = 1.e9f;
		float HealthLost = 0.f;
		float LastHealth = -1.f;
		int32 Swings = 0;
		double FoeSince = 0.0;
		double NextNote = 0.0;
		// ---- at a camp (BSQuestClear)
		bool bClear = false;
		FVector2D Centre = FVector2D::ZeroVector;
		float Radius = 0.f;
		float RestUnder = 0.8f;
		/** 0: he is to live; 1: to die; 2: to die, or to come within 15% of it. bMayDie: 1 or 2. */
		int32 DieMode = 0;
		bool bMayDie = false;
		int32 KillsAtStart = 0;
		/** The quest he fights for (BSQuestClearFor); none: the camp, or the Goal, ends the fight. */
		FName Until;
		/** A leg on which nothing should come at him (a Goal under 0), and whether something did. */
		bool bExpectQuiet = false;
		bool bQuietBroken = false;
		/** His lowest and highest level while the fight ran. */
		int32 LevelLow = 0;
		int32 LevelHigh = 0;
		/** The kinds that came at him; each creature's tells (by its actor). */
		TSet<FName> CameKinds;
		TMap<TWeakObjectPtr<AActor>, FTestTell> Tells;
		/** One that goes home is waited for, not pulled again and again (when he began to wait). */
		double WaitHomeSince = -1.0;
		/** What fell, by name; what each kind of blow cost him ("ab_pick_swing": blows, health). */
		TMap<FString, int32> Fallen;
		TMap<FName, FIntPoint> Hurt;
		/** On his way out of what a tell announces: the way, and until when he keeps to it. */
		FVector DodgeWay = FVector::ZeroVector;
		double DodgeUntil = 0.0;
		bool bDodging = false;
		int32 Dodges = 0;
		int32 EdgesRefused = 0;
		double NextThink = 0.0;
		int32 Pulls = 0;
		int32 Rests = 0;
		int32 MostAtHim = 0;
		double StuckSince = 0.0;
		FVector StuckAt = FVector::ZeroVector;
		/** A person's reaction: he moves this long after he could first have seen what he steps out of. */
		float ReactSeconds = 0.25f;
		double SeenSince = -1.0;
		/** It ends when this many of the camp have fallen (0: when none lives there). */
		int32 Goal = 0;
		int32 FellCount = 0;
		/** Where he stood when he went for the one he pulls: he fights it there, not among its camp. */
		FVector PullFrom = FVector::ZeroVector;
		bool bPulling = false;
		/** His ground is set (PullFrom); until when he walks back to it after a fight; on his way back to it in one. */
		bool bHasGround = false;
		double BackUntil = 0.0;
		bool bGoingBack = false;
		/** Walking at his foe: how far it was when he last came nearer, and when. One he could not come at is left for a while. */
		double HeadwayAt = 0.0;
		float HeadwayFrom = 0.f;
		TWeakObjectPtr<AActor> Shunned;
		double ShunnedUntil = 0.0;
	};
	FTestFight TestFight;

	struct FTestShot
	{
		FString What;
		FString Name;
		bool bTell = true;
		FName Ability;
		float Delay = 0.f;
		/** A blow's picture: when it is due (under zero: the blow has not been seen yet). */
		double DueAt = -1.0;
		bool bTaken = false;
	};
	TArray<FTestShot> TestShots;
	double LastTestShot = -10.0;
	void UpdateTestShots();
	TMap<FName, FIntPoint> WatchedHurt;
	/** Since the watch began, by ability: casts begun with him in reach that came to their blow (X), of them stepped out of (Y). */
	TMap<FName, FIntPoint> WatchedTells;
	bool bHurtWatch = false;
	void UpdateTestClear(float DeltaTime, class ACharacter* Hero, class APlayerController* Controller, class UBSCombatSubsystem* Combat, UBSCombatComponent* Player);
	/** Ground a hero can step onto, Step cm from From along Way: not an edge, not a wall. */
	bool TestGroundAhead(const class ACharacter* Hero, const FVector& Way, float Step) const;

	void UpdateTestWalk(float DeltaTime);
	void UpdateTestWalkXY(float DeltaTime);
	bool bWalkXY = false;
	FVector2D WalkXYTo = FVector2D::ZeroVector;
	float WalkXYStop = 150.f;
	double WalkXYDeadline = 0.0;
	double WalkXYStarted = 0.0;
	FBSTestLegs WalkXYLegs;
	FVector WalkXYFrom = FVector::ZeroVector;
	int32 WalkThing = INDEX_NONE;
	float WalkStop = 200.f;
	double WalkStarted = 0.0;
	FVector WalkFrom = FVector::ZeroVector;
	FVector WalkLast = FVector::ZeroVector;
	FBSTestLegs WalkLegs;

	TArray<FBSQuestThing> Things;
	int32 ThingsSerial = INDEX_NONE;

	// ---- seats (BSQuestSeats.cpp): the sixth chair, the benches and the fountain's ring; F seats the player's hero
public:
	/** The seat the player's hero is on or on his way to (a row of seats.json, or a chair's object id); None while he stands. For the AI players: that spot is taken. */
	FName GetPlayerSeat() const;
	bool IsPlayerSeated() const { return SeatPhase == EBSSeatPhase::Seated; }
	EBSSeatPhase GetPlayerSeatPhase() const { return SeatPhase; }
	/** Online, his own client: the server has been asked for his seat and has not answered yet. */
	bool IsPlayerSeatAwaited() const { return SeatPhase == EBSSeatPhase::Easing && SeatAsk != 0 && !bSeatGranted; }
	/** Somebody is on this seat: the player's hero, or any other body within UBSQuestSettings::SeatTakenRadius of its point (an AI player, a villager). */
	bool IsSeatTaken(FName SeatId) const;
	/** Where a body stands and sits on this seat in this level, and the way it faces. False if there is no such seat here. */
	bool GetSeatPoint(FName SeatId, FVector& OutStand, float& OutYaw);
	/** Every seat of this level as it was read (the chair's point is known once it was grounded): the AI players read their seats from here. */
	const TArray<FBSQuestSeat>& GetSeats() const { return Seats; }
	/** The thing the player's seat is a spot of (bench_3, fountain_seat, ob_sixth_chair); None while he stands. */
	FName GetPlayerSeatThing() const;
	/** The first spot of this thing (fountain_seat, bench_2) that nobody is on; None if all are taken or there is no such thing here. */
	FName FindFreeSeatOn(FName On);
	/** F with no thing of a quest in reach: the nearest free spot of the seat he looks at. True if he goes to sit. */
	bool SitOnNearest();
	/** A test's right click on the seat F would take now, where its middle is on the screen (the world click's own code). */
	bool ClickOfferedSeat();
	/** Any move key: up with the clip; bAtOnce without it (a test, something that moved him). */
	void StandUp(bool bAtOnce);
	/** A test's look at every seat: where, free or taken, and which F would take (LogBrokenSky). */
	void LogSeats();

private:
	void RebuildSeats();
	bool GroundSeat(FBSQuestSeat& Seat);
	int32 FindSeatIndex(FName SeatId) const;
	bool IsSeatIndexTaken(int32 Index) const;
	int32 FindSeat(const ACharacter* Hero) const;
	bool BeginSeat(int32 Index, FName QuestId, FName ObjectiveId);
	void EndSeat(bool bStopClip);
	/** The tale a seat opened waits while the hero is off that seat (The Sixth Chair: standing up pauses the tale). */
	void HoldSeatScene();
	/** This seat's tale waits for the hero to sit down again. */
	bool SeatTaleWaits(int32 Seat) const;
	FName SeatScene;
	FName SeatSceneThing;
	void UpdateSeat(float DeltaTime);
	void OnSeated();
	void CountSeat();

	TArray<FBSQuestSeat> Seats;
	int32 SeatIndex = INDEX_NONE;
	EBSSeatPhase SeatPhase = EBSSeatPhase::None;
	/** The quest and its objective that asked him to sit there: counted when he is seated. */
	FName SeatQuest;
	FName SeatObjective;
	double SeatSince = 0.0;
	float SeatStall = 0.f;
	double SeatNextAsk = 0.0;
	float SeatLeft = 0.f;
	float SeatTotal = 1.f;
	FVector SeatFrom = FVector::ZeroVector;
	/** The mesh's place on the capsule before he sat, and how far it is lifted now to the seat's top. */
	FVector SeatMeshRest = FVector::ZeroVector;
	float SeatLift = 0.f;
	/** Online: the lift he began to rise with (a fight may get him up before he is all the way down). */
	float SeatRiseFrom = 0.f;

	// ---- gliding (BSQuestGlide.cpp): the glider lent and given, the practice glide, the jump from the Leap, the landing
	void UpdateGlide();
	/** Riding (A Mount of Your Own): tells the hero's mount component whether the player may call a mount yet, and which is his.
	 *  Single player; online the server says it (RideRightOf, sent with his hero). */
	void UpdateRiding();
	/** Whether a book's hero may call a mount: his once a mount is chosen, or a quest's unlock lets him (with the quests
	 *  off, or riding needing no quest, always). UpdateRiding's rule, and the server's for each hero it serves. */
	bool MayRideBy(const UBSQuestSession& Session) const;
	/** Tells the people and the AI players by what name the village greets the hero (his title after The Glide Home). */
	void UpdateGreetName();
	FString GreetName;
	double NextGreetName = 0.0;
	/** A creature the hero found or leads died: it is back where it was lost, and its quest is at the step that finds it. */
	void LoseLedCreature(const UBSCombatComponent* Unit);
	void RestartAtStepOf(FName QuestId, FName CreatureId);
	/**
	 * The escorts' ambushes (wolf-001): the next comes out of its lair as the creature that is led nears it (or nears
	 * home), they go for that creature, it waits where it is while they live, and it follows again when they are dead.
	 * A quest that leads nothing any more (home, given up, its creature lost) ends its run: what is out of its lairs goes.
	 */
	void UpdateAmbushes();
	void EndAmbushRun(FName QuestId, const TCHAR* Why);
	/** The camp tag of one ambush. It names the quest, not the hero: in stage one a game runs one hero's quests. When quests
	 *  run on a server for several heroes at once, the tag must carry the quest-holder too, so two escorts of the same
	 *  quest never share or remove each other's wolves. */
	static FName AmbushTag(FName QuestId, FName AmbushId);
	/** An ambush of this quest is out now: the creature it leads is not home until it is over. */
	bool IsAmbushOut(FName QuestId) const;
	/** Where the hero stands, from above (or nowhere when there is none). */
	FVector2D HeroAt2D() const;
	/** The led creature (at LedAt) is near enough this ambush's place, or near enough home, for it to spring. */
	bool IsAmbushTriggered(const FBSQuestAmbushSpec& Ambush, const FBSQuestObjectiveSpec& Objective, const FVector& LedAt) const;
	/** The whole lair of this ambush lies where camps have bodies near the hero (combat's creature radius, less a margin). */
	bool IsAmbushLairInReach(const FBSQuestAmbushSpec& Ambush) const;
	/** The next ambush of this quest that should spring now, or INDEX_NONE. */
	int32 NextAmbushReady(FName QuestId, const FBSQuestObjectiveSpec& Objective, const FVector& LedAt) const;
	TMap<FName, FBSQuestAmbushRun> AmbushRuns;
	/** The run that ended last, for each quest: what the tests read once the creature is home. */
	TMap<FName, FBSQuestAmbushRun> EndedAmbushRuns;

public:
	/** For tests: the led creature's body put at a point; and how it is (alive, following, its health). */
	bool CheatMoveLed(FName CreatureId, const FVector& Where);
	bool CheatLedState(FName CreatureId, bool& bOutAlive, bool& bOutFollowing, float& OutHealth) const;
	/** For tests: how this quest's ambushes go now, else how they went in the run that ended last (null: none yet). */
	const FBSQuestAmbushRun* CheatAmbushRun(FName QuestId, bool& bOutEnded) const
	{
		const FBSQuestAmbushRun* Run = AmbushRuns.Find(QuestId);
		bOutEnded = Run == nullptr;
		return Run ? Run : EndedAmbushRuns.Find(QuestId);
	}
	/** For tests: the quest's escort's ambushes as the design writes them. */
	const TArray<FBSQuestAmbushSpec>* CheatAmbushSpecs(FName QuestId) const;

private:
	/** A test's switch for riding: 1 he may, 0 he may not, -1 as the quests say. */
	int32 RidingOverride = -1;
	/** A giver's quest that waits only for the hero's level, none if there is none (FindNotYet); the level it asks (0: none). */
	const FBSQuestSpec* FindNotYet(FName NpcId) const;
	/**
	 * A step of the world (the paddock's gate, the lap) has the giver's own words in its objective's "say": the giver says
	 * them once, when the step begins or its thing is used, if he is near enough to be heard. Until 30 Nov 2026 only a
	 * talk or deliver objective's words were ever said, and Oswin's two long lines never were.
	 */
	void SayObjectiveLine(const FBSQuestSpec& Quest, const FBSQuestObjectiveSpec& Objective);
	void SayOpenObjectiveLines(FName QuestId);
	/** What a giver says of a quest in progress: the current step's own words if it has them, else the quest's reminder. */
	FString ReminderText(const FBSQuestSpec& Quest) const;
	TSet<FName> SaidObjectiveLines;
	void HandleGlideBegan(ACharacter* Hero, const FVector& Location, FName PlaceId);
	void HandleGlideEnded(const FBSGlideReport& Report);
	/** 0: the quests give him no glider; 1: one is lent for a lesson; 2: it is his. */
	int32 GliderDue() const;
	/** True if a point of this level is inside a place of the design (its circle, widened by Slack). */
	bool InPlace(FName PlaceId, const FVector& LevelPoint, float Slack = 0.f, double* OutDistance = nullptr) const;
	/** How far a point of this level is from a point of the design, across the ground, in the design's centimetres. */
	double DistanceToDesign(const FVector2D& DesignPoint, const FVector& LevelPoint) const;
	/** The open glide objectives of the log, by what they ask: 0 a landing in a place (the practice), 1 a jump from a mark, 2 a landing near a ring. */
	void FindGlideObjectives(int32 Kind, TArray<TPair<FName, const FBSQuestObjectiveSpec*>>& Out) const;
	bool bGlideBound = false;
	/** A hero down in the rift on the glide home is set back on the Leap. */
	void ReturnToLeap(ACharacter* Hero);
	void PutOnLeap(ACharacter* Hero);
	bool bRiftReturning = false;
	double RiftReturnAsked = 0.0;
	/** What the quests last told the hero's wing (GliderDue); -1 before the first look and after a load: the next look says nothing. */
	int32 GliderTold = -1;
	bool bGliderGiven = false;
	TWeakObjectPtr<ACharacter> GliderHero;
	/** He left the wall with the wing open for a practice glide and has not stood on the ground since. */
	bool bPracticeInAir = false;
	/**
	 * The practice landing. While a practice objective is open the hero is watched every frame: when he leaves the
	 * ground, the highest he rises, and where he stands again. A coming down from PracticeLandDrop or more inside the ring
	 * of light counts, wing open, closed or never opened; walking in, a hop, water and death do not.
	 */
	void TrackPracticeFall();
	void PracticeCameDown(ACharacter* Hero, const FVector& At, double Drop, bool bOnGround);
	/** Is a point of this level inside the ring the objective's landing shows (its drawn radius and PracticeRingGrace)?
	 *  The distance from its middle and the farthest that counts, in the level's centimetres; with no ring of light for
	 *  it, the objective's place (its circle and the same grace, in the design's). */
	bool InPracticeRing(const FBSQuestObjectiveSpec& Objective, const FVector& LevelPoint, double& OutDistance, double& OutReach) const;
	/** Is this point on the wall a practice glide begins from (PracticeFromPlaces and PracticeFromSlack)? */
	bool OnPracticeWall(const FVector& LevelPoint, double* OutDistance = nullptr, FName* OutPlace = nullptr) const;
	/** A practice objective is open (looked at with the glide, five times a second). */
	bool bPracticeOpen = false;
	bool bPracticeAirborne = false;
	double PracticeAirTop = 0.0;
	FVector PracticeTakeOff = FVector::ZeroVector;
	FVector PracticeLast = FVector::ZeroVector;
	/** This flight ended with the wing open on the ground (only said in the log). */
	bool bPracticeWingLanded = false;
	TWeakObjectPtr<ACharacter> PracticeHero;
	TWeakObjectPtr<class UBSGlideComponent> PracticeGlide;
	/** He came down short of the landing ring: the way on is on foot or in the saddle. */
	bool bLandedShort = false;
	double NextGlide = 0.0;

	// ---- a test's finger (BSQuestTestDrive.cpp): a key pressed the moment the hero is in the air
	void UpdateTestKey();
	FKey AirKey;
	float AirKeyHeight = 0.f;
	double AirKeyDeadline = 0.0;
	bool bAirKeyWaiting = false;

	// ---- saving (BSQuestSave.cpp)
	/** After the save read or reset the session (or a new level began): the session checked against the design, the world set as the hero left it. Silent. */
	void AfterRestore(UBSQuestSession& Session, bool bFromSave);
	/** The session held to the design: what it no longer has is dropped, every count inside its objective, step and state from
	 *  the counts. Silent. Single player's after a load, and a realm server's for each hero whose record is read. */
	void HoldToDesign(UBSQuestSession& Session);
	/** The world's states the hero's quests and things switched on; with bSwitchOff also those he did not (a new hero). */
	void ApplyWorldStates(bool bSwitchOff);
	/** "Write soon": asked of the save's frame whenever the quests changed. */
	void AskSave(const TCHAR* Why) const;
	int32 SeenRestore = INDEX_NONE;
	bool bWorldStatesPending = false;
	bool bWorldStatesOff = false;
	bool bRestoring = false;
	double NextThings = 0.0;
	double NextHint = 0.0;
	/** PutAwayGoneBoards: how often each model of BoardsGone was looked for (-1: found and put away), and when next. */
	TArray<int32> GoneBoardLooks;
	double NextGoneBoardLook = 0.0;
	int32 GoneBoardsPutAway = 0;

	// ---- a hero's record on a realm server (online piece R; BSQuestRealm.cpp)
	/** The quests' part of the record ("quests"), registered with UBSNetRealm where there is an accounts service; else null. */
	TSharedPtr<class IBSNetHeroSection> RealmPart;
	void RegisterWithRealm();
	/** Nothing is left of the moments he stood here before his record was read: what he led, his glass, his seat, his notices. */
	void EmptyServed(UBSQuestServed& For);
	/** A step that must not be lost (a quest taken, handed in or given up, a guild, a mount, a notice) has his hero written
	 *  within a second; the counts between go with the realm's own rhythm. Looked at in the tick his book changed. */
	void WatchRecord(UBSQuestServed& For);
	uint32 SignOfRecord(const UBSQuestServed& For) const;
	/** A guild's name as the ledger takes it from a founder: 3 to 24 letters and single spaces. */
	static bool IsGuildName(const FString& Name);

public:
	/** A hero's quests as JSON fields, and back: his book, his guild and its wait, the things picked up that are not back yet.
	 *  Read says false when the fields make no book: then his record stays as it is and he is not let in. */
	bool IsServedReady(const AActor* Hero) const;
	bool WriteServed(const AActor* Hero, FJsonObject& Out) const;
	bool ReadServed(AActor* Hero, const FJsonObject& In);
	void StartServed(AActor* Hero);

	/** How many board models of FBSQuestData::BoardsGone the game has put away in this level (for the boards' check). */
	int32 GetGoneBoardsPutAway() const { return GoneBoardsPutAway; }

private:

	/** The gate of light at the one point a ride has him pass next (UBSQuestSettings::bGates), and the thing it stands at. */
	TWeakObjectPtr<class ABSQuestGate> Gate;
	int32 GateThing = INDEX_NONE;
	/** The faint gate at the point after the next one, and its thing. */
	TWeakObjectPtr<class ABSQuestGate> GateAfter;
	int32 GateAfterThing = INDEX_NONE;

	/** The grass is held out to an animal; its kind (OfferMount) is his at OfferDoneAt, if he is still the same hero and took no other mount meanwhile. */
	bool bOffering = false;
	TWeakObjectPtr<UBSQuestSession> OfferSession;
	FName OfferMount;
	double OfferDoneAt = -1.0;
	bool bMountChoice = false;

	UPROPERTY(Transient)
	TObjectPtr<UInputComponent> PlayerInput;

	const UBSQuestSettings* Settings = nullptr;
	mutable FBSQuestData Data;
	FBSQuestDialog Dialog;
	/** The offer a person's last was declined: the next one they give is offered first. */
	TMap<FName, FName> Declined;
	/** Chat lines held back until the person has spoken. */
	TArray<FString> PendingLines;
	bool bDeferChat = false;
	bool bLogEvents = false;
	bool bSeamsBound = false;
	bool bCombatBound = false;
	bool bTradeBound = false;
	TWeakObjectPtr<UBSInventoryComponent> BoundBag;
	/** The poses and the resting the quests' staging last set (UpdateQuestStaging), so that each is set once. */
	TMap<FName, bool> StagedPeople;
	TMap<FName, bool> StagedAnimals;
	/** The quests are taking a thing out of the bag themselves (a delivery, a hand-in, a quest given up). */
	bool bTakingItem = false;
	/** The thing last put back, how many, and when: a sale of it is undone. */
	FName KeptItem;
	int32 KeptCount = 0;
	double KeptAt = -1.e9;
	/** On a dedicated server: whose it was. */
	TWeakObjectPtr<UBSQuestServed> KeptFor;
	TWeakObjectPtr<UBSCombatComponent> BoundPlayer;
	TWeakObjectPtr<APlayerController> HookedController;
	double Now = 0.0;
	double NextMarkers = 0.0;
};
