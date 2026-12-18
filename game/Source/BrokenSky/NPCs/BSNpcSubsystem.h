#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSNpcData.h"
#include "BSNpcTypes.h"
#include "BSRouteGraph.h"
#include "BSTestLegs.h"
#include "BSNpcSubsystem.generated.h"

struct FStreamableHandle;

class ACharacter;
class ABSNpcCharacter;
class APlayerController;
class UBSNpcSettings;
class UInputComponent;

/** One body of the people: who it is, where it stands in this level, whether it has a body now. */
struct FBSNpcPerson
{
	int32 Spec = INDEX_NONE;
	/** 0 for a person; 0, 1, 2 ... for the bodies of a role with several (two gate guards). */
	int32 Copy = 0;
	FName RaceId;
	bool bFemale = false;

	/** Where the design (or the level's layout) stands them, zone centimetres. */
	FVector2D DesignPos = FVector2D::ZeroVector;
	/** Where they stand in this level; Z is the ground once it has been found. */
	FVector Pos = FVector::ZeroVector;
	/** Where the start stood them in this level (their post, after stepping aside): a rider's patrol takes him off it in
	 *  single player; nothing else moves anyone (online they all stay at it: the test word BSNetPeople reads it). */
	FVector2D StartPos = FVector2D::ZeroVector;
	float SpotYaw = 0.f;
	bool bHasHeight = false;
	float Height = 0.f;
	bool bGrounded = false;
	/** No ground was found under them on this level: they get no body. */
	bool bNoGround = false;

	TWeakObjectPtr<ABSNpcCharacter> Body;
	float PlayerDistance = 1.e9f;

	bool bHasBarks = false;
	bool bHasCries = false;
	double NextBark = 0.0;
	double NextCry = 0.0;
	/** (dreamer-001) When the clip over the pose next plays (npcs.json "now_and_then"), and when the one that plays
	 *  hands back to the pose (-1: none plays). */
	double NextNowAndThen = 0.0;
	double NowAndThenBack = -1.0;
	/** How often it has played by itself since the body came: with his line, and when his clock came round (a test's
	 *  asking counts in neither). */
	int32 NowAndThenByLine = 0;
	int32 NowAndThenByClock = 0;

	/** Turned to the player (kept until the player is a quarter further out than where it began). */
	bool bFacingPlayer = false;

	/** A rider of a patrol: the way there and back, where on it he is (cm), which way he goes (1 out, -1 back), a rest at its end. */
	FBSRoutePath Patrol;
	bool bPatrols = false;
	double PatrolAt = 0.0;
	int32 PatrolWay = 1;
	double PatrolRestUntil = -1.e9;
	double NextPatrolAsk = 0.0;
	/** His lane: so far beside the way's own line (the same side both ways). */
	float PatrolBeside = 0.f;
	/** How many times he has reached an end of his way; how often the way was asked for; when the mount is next called. */
	int32 PatrolTurns = 0;
	int32 PatrolAsks = 0;
	double NextMountTry = 0.0;
	/** How often his mount was called and did not come, and since when no ground was found under his next step (-1: found). */
	int32 PatrolMountTries = 0;
	/** Online: the time of the server's clock his place in this window is of (-1: not set yet). It is everybody's but
	 *  while he waits for this window's player, and a while after (BSNpcPatrolOnline.cpp). */
	double PatrolClock = -1.0;
	/** Online, for the tests: he waits here; he had a body at the last tick; how often he was set elsewhere with one. */
	bool bPatrolWaits = false;
	bool bPatrolSeen = false;
	int32 PatrolJumps = 0;
	double PatrolNoGroundSince = -1.0;
	/** Turned to someone else until this time (the other voice of a talk). */
	double FacePointUntil = -1.e9;
	FVector FacePoint = FVector::ZeroVector;
	double LastGreeted = -1.e9;

	/** How they are found now (FBSNpcSpec::Pose, or what a quest made it): none, sit_seat, sit, lie. What the body shows, and when it is next looked at. */
	FName Pose;
	FName PoseShown;
	double PoseCheckAt = 0.0;
	/** The loop of the pose "held" (quests-002: the swindler panting after his run). */
	FName HeldClip;

	/**
	 * (quests-002) A way a quest sends them along (the swindler's flight, the watchman's walk): its level points, how far
	 * along it they are (cm) of how long, how fast, the way they face at its end, and when they set off (after getting
	 * up from a seat). The end is their place from then on.
	 */
	TArray<FVector2D> GoWay;
	double GoAt = 0.0;
	double GoLength = 0.0;
	float GoSpeed = 0.f;
	float GoEndYaw = 0.f;
	double GoStartAt = 0.0;
	bool bGoing = false;
	/** Not to be talked to (quests-002: the swindler who took his winnings and went back to his table). */
	bool bNoTalk = false;
	/** Says none of their barks (quests-002: the swindler away from his table, and back at it after he paid). */
	bool bNoBarks = false;
};

/**
 * The people of the zone: everyone in design/npcs.json, standing at their place, turning to the player when he
 * comes near, saying their prepared lines (design/lines.json) and talking with the player.
 *
 *   Right click on a person   talk to them (a click; holding the button still steers)
 *   F                         talk to the person in the target frame, else to the nearest one in reach
 *   Left click on a person    put them in the target frame
 *   Escape                    ends the exchange
 *
 * Only people near the player have bodies (BSNpcSettings::BodyRadius); the rest are points that are counted.
 * On the zone everyone stands at their own place when play begins. On any other level nobody is there until
 * StartPeople is called (BSNpcStart): the people asked for are then fitted onto the floor, their places drawn
 * together as far as it takes.
 *
 * No model runs in the game: every line was written in advance. The quests (Source/BrokenSky/Quests) hook in
 * through OpeningLine, MarkerQuery and the delegates; the interface reads the getters and binds the delegates.
 */
UCLASS()
class BROKENSKY_API UBSNpcSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UBSNpcSubsystem* Get(const UObject* WorldContext);

	/** On a client joined to a server: true until the bodies its people wear, asked for in the background
	 *  (AskForBodies), have all come, or while that ask is still to be made. A test waits for it (BSNetPeopleWait). */
	bool AreBodiesComing() const;

	// UWorldSubsystem
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	// ------------------------------------------------------------------ bringing the people in

	/**
	 * Bring people into the level: everyone (none or "all"), a region (dawnglade, riftway, skysteps, highcrown) or
	 * one place (pl_the_yard). On the zone they stand at their own places; anywhere else they are fitted onto the
	 * floor round BSNpcSettings::TestCentre. Starts over if people are there already. Returns how many came.
	 */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	int32 StartPeople(FName Filter = NAME_None);

	/** The same with the fit named: the design's point DesignOrigin goes to LevelOrigin, distances times Scale. */
	int32 StartPeopleFramed(FName Filter, const FVector2D& DesignOrigin, const FVector2D& LevelOrigin, float Scale);

	/** Everyone goes. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	void ClearPeople();

	UFUNCTION(BlueprintPure, Category = "NPC")
	bool IsRunning() const { return bRunning; }

	// ------------------------------------------------------------------ what others read

	/** A person of the design by id, whether in the level or not. */
	UFUNCTION(BlueprintPure, Category = "NPC")
	bool GetNpcSpec(FName NpcId, FBSNpcSpec& OutSpec) const;

	/**
	 * Does the person offer this service (BSNpcServices.cpp)? trader: they sell (npcs.json "sells"); trainer: they teach
	 * a class ("teaches"); any other word: their "service" names it (guild: the guild book). False for nobody of that id.
	 */
	UFUNCTION(BlueprintPure, Category = "NPC")
	bool HasService(FName NpcId, FName Service) const;

	/** Every service of the person in that order: trainer, trader, then their "service" list. Empty for none. */
	void GetServices(FName NpcId, TArray<FName>& OutServices) const;

	/** The person's body, or null while they are too far to have one (the nearest body of a role with several). */
	UFUNCTION(BlueprintPure, Category = "NPC")
	ABSNpcCharacter* FindNpc(FName NpcId) const;

	/** Where the person stands in this level, body or not. False if they are not in the level. */
	UFUNCTION(BlueprintPure, Category = "NPC")
	bool GetNpcLocation(FName NpcId, FVector& OutLocation) const;

	/** How far Origin is from the nearest place where this person stands (any of their bodies; flat), body or not.
	 *  False if they are not in the level. Online the server checks a trade or a lesson by it (task online-003). */
	bool GetFlatDistanceTo(FName NpcId, const FVector& Origin, double& OutDistance) const;

	/** A place of the design (pl_barley_field): its name, and where its middle is in this level (Z is 0). False if the design has no such place. */
	UFUNCTION(BlueprintPure, Category = "NPC")
	bool GetPlaceLocation(FName PlaceId, FVector& OutLocation, FString& OutName) const;

	/**
	 * How a person is found now (FBSNpcSpec::Pose): none or stand (on their feet), sit_seat, sit, lie. The body shows the
	 * change at once (sits down, gets up). False for nobody of that id. Quests use it (the wounded man gets to his feet).
	 */
	bool SetPose(FName NpcId, FName Pose);

	/** The pose the person is in now; none while they stand. */
	FName GetPose(FName NpcId) const;
	/** The person (by their place in GetPeople) is known, and neither their own row nor a quest has them sit, lie or be held
	 *  in a pose. */
	bool IsOnFeet(int32 PersonIndex) const;

	/**
	 * (quests-002) Send a person along a way of level points at Speed (cm/s): one who sits gets up first, and at the end
	 * they face EndYaw; that end is their place from then on. bAtOnce: they are put at the end now (a save restored).
	 * False for nobody of that id or a way of no points.
	 */
	bool SendPerson(FName NpcId, const TArray<FVector2D>& Way, float Speed, float EndYaw, bool bAtOnce);

	/** True while a person is on a way SendPerson gave them. */
	bool IsPersonGoing(FName NpcId) const;

	/** A loop the body holds for now (pose "held": the swindler panting); none: they stand as before. */
	bool SetHeldClip(FName NpcId, FName Clip);

	/** One of the heroes' clips, played once over what the body does (a shrug, a point). False with no body or clip. */
	bool PlayClip(FName NpcId, FName Clip);

	/** Turn a person to a point for so long (the watchman and the swindler, each to the other). */
	bool FacePointFor(FName NpcId, const FVector& Point, float Seconds);

	/** Whether the player may talk to this person (quests-002: the swindler back at his table will not). */
	void SetTalkable(FName NpcId, bool bTalkable);
	bool IsTalkable(FName NpcId) const;

	/** Whether this person says their barks (quests-002: the swindler calls for players only at his table). */
	void SetBarks(FName NpcId, bool bBarks);

	/** Everyone in the level as points, with their markers: for the map and the minimap. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	void GetPeoplePoints(TArray<FBSNpcPoint>& OutPoints) const;

	/** The people with bodies within Radius of Origin, nearest first. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	void GetPeopleNear(FVector Origin, float Radius, TArray<ABSNpcCharacter*>& OutPeople) const;

	UFUNCTION(BlueprintPure, Category = "NPC")
	int32 GetPeopleCount() const { return People.Num(); }

	UFUNCTION(BlueprintPure, Category = "NPC")
	int32 GetBodyCount() const;

	// ------------------------------------------------------------------ talking with the player

	/**
	 * The player talks to a person: they turn, say their opening line (a quest's, else a greeting) and the
	 * exchange is open until the player walks away, talks to someone else or presses Escape.
	 * False with the red line if they are too far, or the player is dead.
	 */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool TalkTo(ABSNpcCharacter* Npc);

	/** The F key: the person in the target frame if in reach, else the nearest person in reach. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool TalkToNearest();

	/** The exchange ends; with bSayFarewell the person says goodbye if it lasted long enough. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	void EndTalk(bool bSayFarewell = false);

	UFUNCTION(BlueprintPure, Category = "NPC")
	bool IsTalking() const { return TalkPerson != INDEX_NONE; }

	/** Who the player is talking with: the id, or none. */
	UFUNCTION(BlueprintPure, Category = "NPC")
	FName GetTalkNpcId() const;

	UFUNCTION(BlueprintPure, Category = "NPC")
	ABSNpcCharacter* GetTalkNpc() const;

	/** A right click at a point of the screen, in pixels: talk to the person there. False if nobody is there. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool InteractAtScreen(float X, float Y);

	/** A left click at a point of the screen: the person there goes into the target frame. False if nobody is there. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool SelectAtScreen(float X, float Y);

	/** The person whose body covers a point of the screen (the nearest to the camera), or null. */
	ABSNpcCharacter* FindNpcAtScreen(float X, float Y) const;

	// ------------------------------------------------------------------ speaking

	/**
	 * A person says these words aloud: in the chat as say, as a bubble over the head, heard only near.
	 * {player} is filled in. False if they are not in the level or nobody heard. The quests use it for an
	 * objective's "say", an offer, a reminder and thanks.
	 */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool Say(FName NpcId, const FString& Text, EBSNpcLineKind Kind = EBSNpcLineKind::Quest);
	/**
	 * Long words in parts that each fit a speech bubble (whole sentences, up to BubblePartChars a part), said one after
	 * another as a talk of one voice; a new call replaces the one that runs. Short words, or a person with no body near:
	 * Say. False if the player cannot hear him.
	 */
	bool SayInParts(FName NpcId, const FString& Text, EBSNpcLineKind Kind = EBSNpcLineKind::Quest);

	/** A person says one of their prepared lines of a kind (a greeting, a bark, a react to Trigger). False if they have none that fits. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool SayLine(FName NpcId, EBSNpcLineKind Kind, FName Trigger = NAME_None);

	/** Why a clip over a pose plays (dreamer-001): a test asked, his clock came round, or he said his line. */
	enum class ENowAndThenWhy : uint8
	{
		Asked,
		Clock,
		Line,
	};
	/** (dreamer-001) A person who lies plays his clip over the pose now, as he does now and then (npcs.json
	 *  "now_and_then"); the pose comes back at its end. False if he has no such clip, no body, is talked to, or it plays
	 *  already. */
	bool PlayNowAndThenAt(int32 PersonIndex, ENowAndThenWhy Why);
	/** True while that clip plays over his pose. */
	bool IsNowAndThenPlaying(int32 PersonIndex) const { return People.IsValidIndex(PersonIndex) && People[PersonIndex].NowAndThenBack >= 0.0; }
	/** How often it has played by itself for this reason since his body came (a test asks; Asked counts nothing). */
	int32 GetNowAndThenCount(int32 PersonIndex, ENowAndThenWhy Why) const
	{
		return !People.IsValidIndex(PersonIndex) ? 0
			: Why == ENowAndThenWhy::Line ? People[PersonIndex].NowAndThenByLine
			: Why == ENowAndThenWhy::Clock ? People[PersonIndex].NowAndThenByClock : 0;
	}

	/** Something happened (purchase, mount_changed, glider_overhead, ...): the nearest person in earshot who has a line for it says it. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool React(FName Trigger);

	/** Two people talk to each other now (lines.json "talks"); none picks one whose speakers are both in earshot. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool PlayTalk(FName TalkId = NAME_None);

	/** A told piece is spoken line by line (lines.json "scenes": sc_sixth_chair_tale). OnSceneFinished says how it ended. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool PlayScene(FName SceneId);

	/** Stop what is being told or talked. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	void StopSequence();

	/** What is being told waits (the listener stood up from the sixth chair) or goes on from the line it stopped at.
	 *  A piece that waits is broken off when the listener walks out of its teller's earshot. False if nothing is told. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	bool HoldSequence(bool bHold);

	UFUNCTION(BlueprintPure, Category = "NPC")
	bool IsSequenceHeld() const { return Sequence.Lines.Num() > 0 && Sequence.bHeld; }

	UFUNCTION(BlueprintPure, Category = "NPC")
	bool IsSequenceRunning() const { return Sequence.Lines.Num() > 0; }

	/** The talk or the told piece being spoken now (tk_market_scales, sc_sixth_chair_tale), or none. */
	UFUNCTION(BlueprintPure, Category = "NPC")
	FName GetSequenceId() const { return Sequence.Lines.Num() > 0 ? Sequence.Id : FName(); }

	// ------------------------------------------------------------------ the world's state (lines are written for it)

	/** beacon_dark, beacon_lit, lamb_missing, lamb_home, player_flew_home, hero_arrives: a line with "when" is said only
	 *  while its state holds. A state with an opposite (OppositeStates) sets that one to the other value. */
	UFUNCTION(BlueprintCallable, Category = "NPC")
	void SetWorldState(FName State, bool bOn);

	UFUNCTION(BlueprintPure, Category = "NPC")
	bool HasWorldState(FName State) const { return WorldStates.Contains(State); }
	/** A state and the one it turns off (beacon_lit and beacon_dark, lamb_home and lamb_missing): the settings'. */
	const TMap<FName, FName>& GetOppositeStates() const;

	// ------------------------------------------------------------------ events

	/** The player opened an exchange with a person. */
	UPROPERTY(BlueprintAssignable, Category = "NPC")
	FBSNpcTalkStarted OnTalkStarted;

	/** The exchange ended (walked away, Escape, someone else). */
	UPROPERTY(BlueprintAssignable, Category = "NPC")
	FBSNpcTalkEnded OnTalkEnded;

	/** A person said something the player heard. Npc may be null (out of sight). */
	UPROPERTY(BlueprintAssignable, Category = "NPC")
	FBSNpcSpoke OnNpcSpoke;

	/** A scene was told to its end (true) or broken off (false). */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FBSNpcSceneFinished, FName /*SceneId*/, bool /*bCompleted*/);
	FBSNpcSceneFinished OnSceneFinished;

	/** The quests' seams: the line a person opens with instead of a greeting, and the marker over their head. */
	FBSNpcOpeningLine OpeningLine;
	FBSNpcMarkerQuery MarkerQuery;
	/** From now on the people within Radius of a point greet the player by this name before their own greeting (his
	 *  name with a title: the design has the village greet him by the title after The Glide Home). Empty: no more. */
	void SetPlayerGreetName(const FString& Name, const FVector& Around, float Radius);
	const FString& GetPlayerGreetName() const { return PlayerGreetName; }

	/** The quests' seam: a quest of the log wants this person talked to now. Such a one takes the talk key before a nearer neighbour. */
	FBSNpcWantedQuery WantedQuery;

	/** Whom the talk key would talk to now, among people: the person in the target frame if in reach, else the one he
	 *  faces and stands nearest to, one a quest wants counting as nearer (ReachScore). Null if nobody is in reach. */
	/** What the F key does (the key's own handler and the tests' commands call this): the interface's one choice among
	 *  everything in reach. True if something was in reach. */
	bool PressTalkKey();

	ABSNpcCharacter* PickTalkPerson() const;
	/** The same choice with what it rests on: how much a quest wants the person (0 to 2), the reach score (ReachScore:
	 *  smaller is nearer and more in front), and whether it is the one in the target frame. */
	ABSNpcCharacter* PickTalkPersonRated(int32& OutWanted, double& OutScore, bool& bOutTarget) const;
	bool GetTalkChoiceRated(FName& OutId, FString& OutName, FVector& OutLocation, int32& OutWanted, double& OutScore, bool& bOutTarget) const;
	/** How near and how much in front a point is for a hero at From who faces Forward, what a quest wants counting as
	 *  nearer (Wanted 2: an open step's; 1: a quest to offer): the one number by which the interface chooses among
	 *  people, things and seats in reach. Smaller wins. */
	static double ReachScore(const FVector& From, const FVector& Forward, const FVector& At, int32 Wanted = 0);
	/** The same choice by name, for the prompt; false if nobody is in reach. */
	bool GetTalkChoice(FName& OutId, FString& OutName) const;

	/** The quests' seams for things in the world: the talk key before a person takes it, and a right click that met no person. */
	FBSNpcKeyOverride KeyOverride;
	FBSNpcWorldClick WorldClick;

	/** A point of the design (zone centimetres) in this level: itself on the zone, fitted onto the floor of a test level. */
	FVector2D DesignToLevel(const FVector2D& DesignPoint) const;

	/** Counts up every time the people are brought in or the fit changes: what is placed by DesignToLevel must be placed again. */
	int32 GetFrameSerial() const { return FrameSerial; }


	/**
	 * The ground to stand on at a point of this level, by the people's rule: the top surface, unless there is free
	 * standing room under it within a roof's height; with FloorHeight, the surface nearest to that height. False if there is none.
	 */
	bool FindGroundAt(const FVector2D& LevelPoint, FVector& OutGround, const float* FloorHeight = nullptr) const;

	/** Where the design or the level's layout stands something by id (a person, or a thing the layout placed): the design's point, the yaw and the floor's height if given. */
	bool GetSpot(FName Id, FVector2D& OutDesignPoint, float& OutYaw, bool& bOutHasHeight, float& OutHeight) const;

	/** Ask every body for its marker again (the quests call it when a quest's state changes). */
	void RefreshMarkers();

	// ------------------------------------------------------------------ tests (BSNpcCheats calls these)

	void SetLogEvents(bool bOn) { bLogEvents = bOn; }
	void LogStatus(bool bEveryone) const;

	/** Every rider of a patrol on a line: where on his way he is, which way he goes, how many ends he has reached. With ExpectTurns over 0, an error line unless every rider has reached so many ends. */
	void LogPatrols(int32 ExpectTurns) const;
	/** Online: what this machine shows of the patrols' riders. */
	struct FRidersHere
	{
		int32 Off = 0;      // more than 1.5 m from where the clock has them
		int32 Seen = 0;     // with a body here, in the saddle
		int32 Held = 0;     // waiting here, for this window's player or a mount
		int32 Jumps = 0;    // how often one was set elsewhere before a player's eyes, in the whole run (never)
	};
	/** Online: every rider's place here in words, and the four counts. */
	FString DescribeRiders(FRidersHere& Out) const;
	/** Online: where that rider will be in so many seconds, and which way he looks then. */
	bool FindRider(FName NpcId, int32 Copy, float AheadSeconds, FVector& OutAt, FVector& OutHeading, bool& bOutRests) const;
	/** The rule of the riders' places over two rounds of each: pace, facing, rests, and the same again after a round (tests). */
	bool CheckPatrolRule(FString& OutWhat) const;

	/** Put the player's hero Distance cm in front of a person, facing them. */
	bool PutPlayerAt(FName NpcId, float Distance);

	/** Walk the player's hero to a person and stop StopDistance cm short; the log says when he is there. */
	bool WalkPlayerTo(FName NpcId, float StopDistance);

	const FBSNpcData& GetData() const { return Data; }
	const TArray<FBSNpcPerson>& GetPeople() const { return People; }
	int32 FindPersonByWord(const FString& Word) const;

private:
	struct FSequence
	{
		FName Id;
		bool bScene = false;
		TArray<FBSNpcTalkLine> Lines;
		int32 Next = 0;
		double NextTime = 0.0;
		bool bHeld = false;
		double HeldLeft = 0.0;   // how long the next line was still away when the piece was held
	};

	struct FWalk
	{
		int32 Person = INDEX_NONE;
		float StopDistance = 250.f;
		double Started = 0.0;
		FVector From = FVector::ZeroVector;
		FBSTestLegs Legs;
	};

	bool EnsureData();
	ACharacter* GetPlayerHero() const;
	APlayerController* GetController() const;
	bool IsZoneLevel() const;
	void HookInput(APlayerController* Controller);
	void OnTalkKey();
	void OnEscapeKey();
	void OnLeftPressed();
	void OnLeftReleased();
	void OnRightPressed();
	void OnRightReleased();

	void UpdateBodies(const FVector& Eye);
	bool SpawnBody(int32 PersonIndex);
	/** The body shows the person's pose (Pose): at once for a new body, else sitting down or getting up. */
	void ShowPose(FBSNpcPerson& Person, bool bAtOnce);
	/** A person's pose for good, the things beside him and the effect over him (npcs.json pose, props, aura; dreamer-001). */
	void DressPose(ABSNpcCharacter* Body, const struct FBSNpcSpec& Spec) const;
	/** After a person has said a line: the one his clip now and then goes with (with_line) plays it too. */
	void AfterLine(int32 PersonIndex, const FBSNpcLine& Line);
	void ReleaseBody(FBSNpcPerson& Person);
	bool FindGround(const FBSNpcPerson& Person, FVector& OutGround) const;
	void UpdateFacing(ACharacter* Hero, float DeltaTime);
	void UpdateTalk(ACharacter* Hero);
	void UpdateSpeech(ACharacter* Hero);
	void UpdateSequence();
	void UpdateWalk(ACharacter* Hero, float DeltaTime);
	/** The riders of a patrol go on along their stretch of road and back (bodies or points alike). */
	void UpdatePatrols(float DeltaTime);

	// ---- the patrols online (BSNpcPatrolOnline.cpp): where a rider is follows from the server's clock alone.
	void UpdatePatrolsOnline(float DeltaTime);
	/** Once, when the people have started: the riders' roads, from the AI players' files. */
	void FindPatrolRoads();
	bool PatrolClock(double& OutClock) const;
	/** How far Origin is from the road this rider keeps to (flat). What a server takes for his distance: he waits for the
	 *  player he talks to in that player's window only, and here he has ridden on, so a notice handed in to him after a
	 *  minute's talk would be refused as too far. Every place of his road is taken. */
	double FlatDistanceToPatrol(const FBSNpcPerson& Person, const FVector& Origin) const;
	double PatrolClockSeen = 0.0;   // (the clock the riders were last moved by)
	/** Where the rider is at a time of the clock, and which way he looks. False for one with no road. */
	bool PatrolPlaceAt(const FBSNpcPerson& Person, double Clock, FVector& OutAt, FVector& OutHeading, bool& bOutRests) const;
	bool bPatrolRoadsAsked = false;
	/** The people a quest sent along a way go on along it (SendPerson; BSNpcGoing.cpp). */
	void UpdateGoing(float DeltaTime);
	/** The index of the person of this id (their first body), or INDEX_NONE. */
	int32 FindPersonIndex(FName NpcId) const;

	int32 FindPerson(FName NpcId, const FVector* Near = nullptr) const;
	bool SayAs(int32 PersonIndex, const FString& Text, EBSNpcLineKind Kind);
	const FBSNpcLine* PickLine(const FBSNpcPerson& Person, EBSNpcLineKind Kind, FName Trigger);
	bool LineFits(const FBSNpcLine& Line, EBSNpcLineKind Kind, FName Trigger) const;
	bool FillText(const FString& Raw, FString& Out) const;
	bool StartSequence(const FBSNpcTalk& Talk, bool bScene);
	bool InEarshot(const FBSNpcPerson& Person) const;
	FVector PersonLocation(const FBSNpcPerson& Person) const;
	void ShowError(const FString& Text) const;
	void Note(const FString& Text) const;

	UPROPERTY(Transient)
	TObjectPtr<UInputComponent> PlayerInput;

	const UBSNpcSettings* Settings = nullptr;

	/** True while the loading screen holds the people's unasked lines back (UpdateSpeech). */
	bool bSpeechHeld = false;
	FBSNpcData Data;
	TArray<FBSNpcPerson> People;
	FRandomStream Random;

	bool bRunning = false;
	bool bAutoStartChecked = false;

	/** On a client joined to a server: the bodies the people wear, asked for once in the background when they first
	 *  stand (AskForBodies), and held while this world lasts. An ask that is not taken is made again 5 s later. */
	TSharedPtr<FStreamableHandle> BodiesAsked;
	bool bBodiesAsked = false;
	double NextBodiesAsk = 0.0;
	int32 BodiesTries = 0;
	/** True when the bodies were asked for (or there are none to ask for). */
	bool AskForBodies();
	bool bLogEvents = false;
	double Now = 0.0;
	double NextLook = 0.0;

	// The fit of the design's places onto this level.
	FVector2D FrameDesignOrigin = FVector2D::ZeroVector;
	FVector2D FrameLevelOrigin = FVector2D::ZeroVector;
	float FrameScale = 1.f;
	FName StartedFilter;
	int32 FrameSerial = 0;

	// The player.
	TWeakObjectPtr<APlayerController> HookedController;
	bool bHasPlayer = false;
	FVector PlayerPos = FVector::ZeroVector;

	// The exchange.
	int32 TalkPerson = INDEX_NONE;
	double TalkStarted = 0.0;

	// Clicks: a press that is short and does not move.
	bool bLeftHeld = false;
	bool bRightHeld = false;
	double LeftTime = 0.0;
	double RightTime = 0.0;
	float LeftMoved = 0.f;
	float RightMoved = 0.f;
	FVector2D LeftAt = FVector2D::ZeroVector;
	FVector2D RightAt = FVector2D::ZeroVector;
	bool bLeftHasAt = false;
	bool bRightHasAt = false;
	double LastLeftClickTime = -100.0;
	FVector2D LastLeftClickAt = FVector2D::ZeroVector;

	// Speech.
	TSet<FName> WorldStates;
	double HeroArrivesUntil = -1.e9;
	/** Lines already said, by who says them and of what kind: none comes again before the rest were used. */
	TMap<FString, TArray<FName>> UsedLines;
	FSequence Sequence;

	FString PlayerGreetName;
	FVector PlayerGreetAround = FVector::ZeroVector;
	float PlayerGreetRadius = 0.f;
	double NextTalk = 0.0;
	mutable TArray<FString> LastLines;

	FWalk Walk;

	// Counters for the status line.
	int32 BodiesSpawned = 0;
	int32 BodiesRemoved = 0;
	int32 LinesSpoken = 0;
	int32 LinesUnheard = 0;
	int32 Exchanges = 0;
};
