#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSDemonComponent.h"
#include "BSDemonTypes.h"
#include "BSNetHeroSection.h"
#include "BSSaveSection.h"
#include "BSDemonSubsystem.generated.h"

class ABSCreature;
class AActor;
class ACharacter;
class APawn;
class UBSCombatComponent;
class UDecalComponent;
class USkeletalMeshComponent;
class UMaterialInstanceDynamic;
class UAnimMontage;
class UNiagaraComponent;
class UNiagaraSystem;
class UStaticMeshComponent;
struct FStreamableHandle;

/**
 * the secret quest (task demon-001): five red stones, a pentagram in a wood, a demon in an arena on the mountain. No
 * quest log, marker, map pin or tracker: nothing of it is anywhere but in the world.
 *
 *  - The stones (demon.json "stones", Tools/Demon/make_demon.py) stand far apart over the zone, a person's height, with
 *    a glowing red rune pattern. F at one says "Press"; pressed, its runes go dark and stay dark, for him alone. Any
 *    order, any time. Each lights a fire on one point of the pentagram (the stones' order is the points').
 *  - The fifth: a red notice, "All is ready for the summoning.", and the pentagram glows.
 *  - The pentagram, painted on the ground deep in a wood: F at it opens a window of question marks only. Ready, a hero
 *    who stands in its middle is offered "???": the screen goes dark, the loading screen, and he stands in the arena.
 *  - The arena (made by this subsystem, in every world, on every machine: the level is lane light's and the arena is
 *    not in it) is a level round place half way up the zone's highest mountain, reached only through the pentagram: an
 *    invisible wall stands right along its edge, the whole circle (UBSDemonSettings::WallInnerCm; it stops bodies
 *    only: no camera, spell, arrow or line of sight), and nobody walks, jumps, rides, leaps or is thrown off it.
 *    Dark, red, burning; fire all round its edge, pentagram marks on its floor.
 *  - The demon (cr_demon, the model and clips) kneels in its middle with his sword on his back until a hero has come;
 *    then he rises, roars and draws, untouchable and doing nothing until the sword is out. The blade burns from the
 *    draw to his death. He fights with the creatures' brain: his sword (two chops, his attack), the fireball (a thrown
 *    projectile that can miss) and the stomp (6 m round him, the camera shakes, lava cracks that fade over 5 s).
 *    He is one and a half times his model's size (8 Dec 2026: the creature's look row, Scale 1.5).
 *  - His death: flames wrap his body and he dissolves into embers, gone before his face would reach the ground; the
 *    sword he throws away lands burning, burns on, then burns out and fades. The way back opens in the middle (a
 *    burning pentagram with a column of red fire): F there and the screen takes him back to the wood's pentagram.
 *  - The reward: each hero who was in the arena at his death and has not had it chooses, in a window, the demon's
 *    weapon for his class or the demon's necklace, and gets a lot of experience. Once per hero: the pentagram is quiet
 *    for him after that.
 *  - A hero who falls in the arena stands up at the wood's pentagram; his stones stay dark and he may go again at once.
 *    With no living hero in the arena for ResetSeconds the demon is taken away and kneels anew, whole, for the next.
 *
 * Online (stage 1's rule: the server decides): every press, both trips, the fight, the stomp's area, the fireball's hit
 * and the choice are the server's; a joined client sends "demon.press", "demon.summon", "demon.back" and "demon.choose"
 * and is told its hero's state ("demon.state"), the pressed stone ("demon.lit"), a refusal ("demon.refused"), his trip's
 * end ("demon.trip"), and every player where the fight is ("demon.phase"). Each hero's stones are his own: anyone whose
 * five are dark may come into the arena, also while a fight goes on there, and fights beside whoever is in it; one whose
 * stones are not all dark is never let in (the pentagram shows him its question marks).
 */
UCLASS()
class BROKENSKY_API UBSDemonSubsystem : public UTickableWorldSubsystem, public IBSSaveSection, public IBSNetHeroSection
{
	GENERATED_BODY()

public:
	static UBSDemonSubsystem* Get(const UObject* WorldContext);

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	static const FBSDemonData& GetData();

	// ------------------------------------------------------------------ what the key, the windows and the tests call

	/** What F would do for him here: Point 0 a stone (Id its id), 1 the pentagram's question marks, 2 the summoning, 3
	 *  the way back; the prompt's words and the reach's score (UBSNpcSubsystem::ReachScore). False: nothing here. */
	bool GetReach(const APawn* Hero, FName& OutId, int32& OutPoint, FString& OutWords, double& OutScore) const;

	/** F (UBSUISubsystem::Interact, kind 6). */
	void Use(APawn* Hero, FName Id, int32 Point);

	/** The rules' four requests; on a joined client each goes to the server. */
	void Press(APawn* Hero, FName StoneId);
	void Summon(APawn* Hero);
	void GoBack(APawn* Hero);
	/** 0: the demon's weapon for his class; 1: the demon's necklace. */
	void Choose(APawn* Hero, int32 Choice);

	EBSDemonRefusal EvaluatePress(const APawn* Hero, FName StoneId) const;
	EBSDemonRefusal EvaluateSummon(const APawn* Hero) const;
	EBSDemonRefusal EvaluateBack(const APawn* Hero) const;

	// ------------------------------------------------------------------ what the interface reads (the player's own hero)

	bool IsRiddleOpen() const { return bRiddleOpen; }
	void OpenRiddle();
	void CloseRiddle();
	/** The choice's window: his hero is owed the reward and is not on a trip. */
	bool IsChoiceOpen() const;
	/** The demon's weapon for this hero's class, and the necklace. */
	FName WeaponFor(const APawn* Hero) const;
	FName GetNecklace() const { return GetData().Necklace; }
	/** The red notice (the fifth stone): when it began on this machine's clock (FPlatformTime), and its words. */
	double GetOmenStart() const { return OmenStart; }
	static FString OmenText();
	/** The red line for a refusal (empty for none). */
	static FString RefusalText(EBSDemonRefusal Refusal);
	static const TCHAR* RefusalWord(EBSDemonRefusal Refusal);

	// ------------------------------------------------------------------ the fight, and what the tests read

	EBSDemonPhase GetPhase() const { return Phase; }
	static const TCHAR* PhaseWord(EBSDemonPhase InPhase);
	/** Seconds since the phase began (this machine's clock since it heard of it). */
	float GetPhaseSeconds() const;
	/** Where the rules run: how many seconds his last death lasted by the phase's own clock when the way back opened
	 *  (PortalAtSeconds and the frame that crossed it; -1 before any). A test's (BSDemonExpect dyinglength). */
	float GetDyingLength() const { return DyingLength; }
	/** His creature, where the rules run; his body, on every machine (none while he is absent). */
	ABSCreature* GetDemon() const { return Demon.Get(); }
	ACharacter* GetDemonBody() const { return DemonBody.Get(); }
	/** Is this point in the arena (inside its ring, near its floor)? */
	bool IsInArena(const FVector& Where) const;
	bool IsPortalOpen() const { return Phase == EBSDemonPhase::Gone; }
	/** The look now, on this machine: the body's dissolve (0 whole, 1 gone), the sword's, the blade's fire, the fireball
	 *  in the hand, the cracks on the ground and the first one's glow, the fires on the pentagram for the player's hero. */
	float GetBodyDissolve() const { return BodyDissolve; }
	float GetSwordDissolve() const { return SwordDissolve; }
	bool IsBladeBurning() const;
	bool IsHandFireShown() const;
	int32 CountCracks() const { return Cracks.Num(); }
	/** A test's: how many rings of fire and sets of cracks his stomps have made on this machine since the world began. */
	int32 CountStompRings() const { return StompRingsMade; }
	int32 CountStompCracks() const { return StompCracksMade; }
	/** A test's: his death's flames that burn on his body now. */
	int32 CountDeathFlames() const;
	/** A test's (7 Dec 2026: no tall fires on the beaten arena's small pentagram): how many of the demon's effects
	 *  burn within the way back's pentagram besides the way back's own, plus the parts of the way back's effect that
	 *  are a fire in its middle (the old "Base" and "Rise"). OutWhat names them and lists the effect's parts. */
	int32 CountPortalFires(FString& OutWhat) const;
	/** A test's (7 Dec 2026: one big pentagram over the arena's floor, a small one in each of the five spaces
	 *  between its star's points and one in its middle, the way back's place): how many of the floor's pentagrams are
	 *  shown here now. OutInSpaces: how many of the five spaces hold one of the small ones, read from the decals as placed
	 *  (their distance from the big one's middle, their direction against the big star's points, their own first point
	 *  turned out); two in one space count once. bOutBig, bOutMiddle: the big one and the middle one are shown, the middle one
	 *  in the big one's middle. bOutOwnLook: every one shown draws with its own instance of the material at the glow the
	 *  settings give it, and its own paint (FloorStarGlow and FloorStarPaint and its own picture for the big one,
	 *  FloorGlow and FloorPaint for the small ones), read back from the decal as it draws, not from the settings. OutMade:
	 *  how many of the seven decals were made and are there, shown or not. bOutPortal: the way back's own decal is there
	 *  and shown, in the floor's middle. OutWhat says where each lies, and what the big one draws with. */
	int32 CountFloorPentagrams(int32& OutInSpaces, bool& bOutBig, bool& bOutMiddle, bool& bOutOwnLook, int32& OutMade, bool& bOutPortal, FString& OutWhat) const;
	/** The floor's fade at his death as this machine showed it, read back from each of the six decals as it draws after
	 *  each change (not what was asked of it), for a test (BSDemonExpect floorfade): the seconds into his death at which
	 *  the big one began to fade and was gone; the first and the last of the five small ones to begin, and the first and
	 *  the last to be gone (-1: not yet); the largest step of any of the six from one frame to the next in frames of a
	 *  tenth of a second or less, and how many frames that was; the frames that were longer, and how much of the fade's
	 *  time they held unseen (a test's picture holds the game for a long frame: the fade goes on by the clock meanwhile).
	 *  Cleared when the floor is shown whole for the next fight; a floor made again after his death keeps it. */
	struct FFloorFade
	{
		float BigFrom = -1.f;
		float BigTo = -1.f;
		float SmallFrom = -1.f;
		float SmallFromLast = -1.f;
		float SmallToFirst = -1.f;
		float SmallTo = -1.f;
		int32 SmallBegun = 0;
		int32 SmallGone = 0;
		float Step = 0.f;
		int32 Frames = 0;
		int32 ShortFrames = 0;
		int32 LongFrames = 0;
		float LongSeconds = 0.f;
		bool IsSeen() const { return BigTo >= 0.f && SmallGone == 5; }
	};
	const FFloorFade& GetFloorFade() const { return FloorFade; }
	/** A test's (BSDemonFloorLook), to measure the floor in the same frames: Look "bare" hides all seven; "try" shows all
	 *  seven at Paint and Glow; "mask" shows their paint alone in pure green (where their lines lie in the picture);
	 *  "own" gives them back their own look. Size "old" puts them back at what they were in the films of 7 Dec 18:10 UTC
	 *  (the big one's picture with its wide lines, the small ones 4.3 m and the middle one 4.5 m round), "new" at
	 *  today's. Says what it did. */
	FString TryFloorLook(const FString& Look, const FString& Size, float Paint, float Glow);
	/** A test's: the floor made again, as a machine that comes to the arena later makes it (MakeFloor). */
	void MakeFloorAgain() { MakeFloor(); }
	float GetNewestCrackGlow() const;
	int32 CountPointFires() const;
	/** The star's point Index (0 to 4) on the ground, and where its fire stands (false while it has none). */
	bool GetStarPoint(int32 Index, FVector& OutTip, FVector& OutFire) const;
	/** For a test: the five fires, and the embers under them, shown or hidden on this machine (BSDemonFiresShown); how many fires there are. */
	int32 ShowPointFires(bool bShown, bool bEmbers);
	bool IsReadyGlowShown() const;
	bool IsBodyShown() const;
	/** The dying demon has burnt so far that nothing of his body is left to see (his name goes, and his flames go out). */
	bool IsBodyBurntAway() const;
	/** The stone's runes for the player's hero (1 lit, 0 dark), and how many of the world's pieces stand (stones,
	 *  pentagram, arena) on this machine. */
	float RuneGlowOf(int32 StoneIndex) const;
	int32 CountPlaced() const;
	/** How many boxes keep the landscape's grass out of the pentagram's glade on this machine (3 where it is seen). */
	int32 GetGrassBoxes() const { return GrassBoxOwners.Num(); }
	/** What stands in the way within RadiusCm of At (flat), on this machine: the zone's instanced trees, bushes and rocks
	 *  (each foot widened by its footprint, at most 1.5 m) and anything else solid 0.6 to 4 m over the ground; the
	 *  landscape's grass, the demon's own pieces and the pawns are not counted. OutWhat names the first six; OutNearestCm
	 *  is the nearest thing's gap (-1 when there is none within 20 m); OutOver names the tall meshes (trees) whose crowns
	 *  reach over the radius, for the log only. For the test that nothing stands through the
	 *  stones or the pentagram (BSDemonExpect clear). */
	int32 CountInTheWay(const FVector& At, float RadiusCm, FString& OutWhat, float& OutNearestCm, FString* OutOver = nullptr) const;
	/** How a stone sits in the ground on this machine (demon-stones-001: three times bigger): the widest point of its
	 *  foot on each of its bearings (demon.json stone_foot_cm, at its scale and turn) against the landscape straight over
	 *  or under it. OutLeastBuriedCm: how far the least buried of them lies under the landscape (below 0: that edge of
	 *  the stone stands over the ground, a gap under it); OutBearingDeg: that point's bearing from its carved face;
	 *  OutScale: the scale its mesh stands at. False when the stone is not placed here, the data has no foot, or the
	 *  landscape under any point is not found (not loaded): nothing is measured then (BSDemonExpect seated). */
	bool MeasureStoneSeat(int32 StoneIndex, float& OutLeastBuriedCm, float& OutBearingDeg, FVector& OutScale) const;
	/** Whether a stone's collision stands where its mesh is: a level line from 3 m (times its scale) out on a bearing
	 *  from its carved face, OverGroundCm over the landscape at its middle (a hero's height), towards its middle, traced
	 *  against the stone alone, once against its collision (OutCollisionCm: how far from its middle it meets it) and
	 *  once against its drawn triangles (OutMeshCm); OutBlocksHeroes: its collision answers queries and blocks a hero's
	 *  channel (a hero's moves are swept queries). False when the stone is not placed here, no landscape is found or a
	 *  line meets nothing. */
	bool ProbeStoneCollision(int32 StoneIndex, float BearingDeg, float OverGroundCm, float& OutCollisionCm, float& OutMeshCm, bool& OutBlocksHeroes) const;
	/** What of the world stands over the arena's floor on this machine: a trace down every 1.5 m within its radius, from
	 *  80 m over the floor, against every static thing and the landscape but the arena's own rock; a point whose first hit
	 *  is more than 25 cm over the floor counts. OutHighestCm is the highest such hit over the floor; OutWhat names what
	 *  was hit (BSDemonExpect arenaclear). Returns the points counted, or -1 when the arena is not placed here. */
	int32 ArenaInTheWay(int32& OutPoints, float& OutHighestCm, FString& OutWhat) const;
	/** The ground as the world has it now round (X, Y), for make_demon.py's choice of the arena (Design goal: on the highest
	 *  mountain): a square grid HalfM metres each way at StepM steps, each point the top of the first solid thing a trace
	 *  from 3 km up meets (the landscape, rocks, trees; not pawns, not the demon's own pieces). Writes
	 *  Saved/Demon/ground/<Name>.json and returns its path (empty on failure). Stand there first: only what has streamed
	 *  in is there to meet. */
	FString SurveyGround(const FString& Name, double X, double Y, float HalfM, float StepM) const;

	/** The hero's part (made when bMake and there is none). */
	UBSDemonComponent* ComponentOf(APawn* Hero, bool bMake);
	static const UBSDemonComponent* FindComponent(const APawn* Hero);

	/** Cheats and tests, where the rules run: his stones (a bit each) and reward set as asked; the fight begun anew. */
	void SetHeroState(APawn* Hero, uint8 Stones, bool bRewarded, bool bOwed);
	void ResetFight(const TCHAR* Why);
	/** A test's: the demon rises now (no wait for the first hero's screen). */
	void RiseNow();
	/** A test's: his health set to this share of the whole (0 kills him, the hero By his killer). False: no demon here. */
	bool SetDemonHealthShare(float Share, APawn* By);

	/** On a joined client: a test's word to the server (demon.test; What as RunTest), heard there only when it was
	 *  started for tests. False where the rules run here (the cheat does it itself). */
	static bool SendTest(const UObject* WorldContext, int32 What, int32 A = 0, int32 B = 0, int32 C = 0, float Value = 0.f);
	/** Where the rules run: 0 the hero's state (A stones, B rewarded, C owed), 1 the demon's health (Value a share), 2 he
	 *  rises now, 3 the fight anew, 4 his blows' mark, 5 the hero thrown Value cm as a blow's knockback throws a body
	 *  (UBSCombatComponent's own launch: away from the demon; A 1: straight out from the arena's middle), 6 the wall's
	 *  watch on this machine (A 1 begins it; A 0 ends it with its line, PASS or FAIL). */
	void RunTest(APawn* Hero, int32 What, int32 A, int32 B, int32 C, float Value);

	/** Every blow of his on a hero since the last mark (where the rules run): the ability (attack, ab_demon_fireball,
	 *  ab_demon_stomp), the damage, whom, how far from his middle the hero's middle stood. */
	struct FBlow
	{
		FName Skill;
		float Amount = 0.f;
		float Distance = 0.f;
		FString Target;
		/** When it landed: the world's game clock and the engine's frame. */
		double At = 0.0;
		uint64 Frame = 0;
		/** It struck its target down. */
		bool bKilled = false;
	};
	const TArray<FBlow>& GetBlows() const { return Blows; }
	void MarkBlows() { Blows.Reset(); }

	/**
	 * A test's measure of what the player sees of the fight on this machine (BSDemonMeasure, demon-001-fix-1): nothing is
	 * measured until a test turns it on. Times are the world's game clock, frames the engine's frame counter, lengths
	 * centimetres. Under zero: not seen yet.
	 */
	struct FMeasure
	{
		// ---- The start on the arena: this machine's loading screen began to lift and was gone while he knelt; his first
		// move after it (his head 6 cm from where it was: his rise has begun); the phases as this machine heard of them.
		double LiftAt = -1.0;
		double SeenAt = -1.0;
		double FirstMoveAt = -1.0;
		double RiseAt = -1.0;
		double FightAt = -1.0;
		// ---- Held until he is ready: how far his body went over the floor from his rise to the end of his Awakening clip,
		// how much of the clip was left when he took his first step (under zero: he took none in it), and when his body
		// first went 2 cm from where he knelt.
		float HeldMoveCm = 0.f;
		float ClipLeftAtStep = -1.f;
		double FirstStepAt = -1.0;
		// ---- The newest stomp: its wind-up began; his right toe came down to the floor again (within 1 cm of where it
		// then stays); the ring of fire began to show; his blow landed on a hero (where the rules run); the cracks came; he
		// was free again. How far the ring's middle was from the ground under his right foot, and how high his toe still
		// was over its rest when the ring began.
		int32 Stomps = 0;
		/** In the newest stomp: the rings of fire, the sets of cracks and the camera's shakes this machine made, and the
		 *  blows it dealt to heroes (where the rules run). One of each; a hero out of its reach takes none. */
		int32 StompRings = 0;
		int32 StompCracks = 0;
		int32 StompShakes = 0;
		int32 StompHits = 0;
		double TellAt = -1.0;
		double ContactAt = -1.0;
		double RingAt = -1.0;
		double BlowAt = -1.0;
		double CrackAt = -1.0;
		double FreeAt = -1.0;
		uint64 ContactFrame = 0;
		uint64 RingFrame = 0;
		uint64 BlowFrame = 0;
		uint64 CrackFrame = 0;
		float RingOffCm = -1.f;
		float ToeAtRingCm = -1.f;
		/** How long the frame was in which the wind-up was first seen, and the frame of the contact (a blow lands on the
		 *  first frame after its moment: on a busy machine that is a long frame later). */
		float TellFrameSeconds = 0.f;
		float ContactFrameSeconds = 0.f;
		// ---- The thrown sword, from the moment it lies (UBSDemonSettings::SwordLiesAtSeconds after his fall) until it has
		// faded: the furthest its guard or its tip went from where it lay, its largest step in one frame, the whole way it
		// went (a shake adds up here), and the same for the guard inside his body's own frame (the clip alone) and for
		// his body's frame in the world (what moves the whole of him).
		bool bSwordLies = false;
		bool bSwordDone = false;
		float SwordMoveCm = 0.f;
		float SwordStepCm = 0.f;
		float SwordPathCm = 0.f;
		/** The furthest the blade went as it is drawn (its bone carries it), and the furthest its two marks went. */
		float SwordDrawnCm = 0.f;
		float SwordMarksCm = 0.f;
		float SwordInBodyCm = 0.f;
		float BodyFrameCm = 0.f;
		// ---- His feet, in the fight: each walk from his first step to 0.3 s after his last. A foot that stands on the
		// floor (its toe within 1.5 cm of its rest height) should not move over it: what it moves is added up. The last
		// walk's length and slide, the worst walk's slide, and how far his body went while a clip played on him whole
		// (an attack, the stomp, the fireball, the Awakening's end).
		int32 Walks = 0;
		float WalkCm = 0.f;
		float SlideCm = 0.f;
		float WorstSlideCm = 0.f;
		float InClipCm = 0.f;
		// ---- His body as it is drawn while he walks, against where it was drawn under his capsule while he stood
		// before his first step (where his look puts it): how far off that height, how far off that turn, at the most in
		// any walk measured. A joined client's engine moves the drawn body about its capsule while it glides.
		float DrawnOffCm = 0.f;
		float DrawnOffDeg = 0.f;
		// ---- His standing feet's hold in the walks measured (IBSActionAnimator::SetStandingFeet): the furthest a foot
		// was shown from its clip's place, and how often one was let go because its leg would not reach (a slide).
		float FeetHeldOffCm = 0.f;
		int32 FeetLetGo = 0;
	};
	void SetMeasuring(bool bOn);
	bool IsMeasuring() const { return bMeasuring; }
	const FMeasure& GetMeasure() const { return Measure; }
	FString DescribeMeasure() const;

	/**
	 * A test's watch of the arena's wall on this machine: from the moment it is turned on, on
	 * every frame, how far this machine's own hero and every other body it has in the arena came. Lengths are cm, flat
	 * distances from the arena's middle; heights over its floor.
	 */
	struct FWallWatch
	{
		bool bOn = false;
		int32 Frames = 0;
		/** The own hero's body: the furthest its capsule's edge came from the middle, and its middle. */
		float EdgeCm = 0.f;
		float MiddleCm = 0.f;
		/** His feet: the lowest and the highest over the floor. */
		float LowestCm = 0.f;
		float HighestCm = 0.f;
		/** The frames in which his edge was within 5 cm of the wall's face (he pressed on it), and the largest step
		 *  his middle took back towards the arena's middle from one such frame to the next (a hero pressed against a
		 *  wall that the server does not have, or has elsewhere, is pulled back by it: rubber-banding). */
		int32 PressFrames = 0;
		float BackStepCm = 0.f;
		/** The frames in which his feet were not in the arena's space (IsInArena). */
		int32 OutFrames = 0;
		/** Every other hero this machine has within the net's reach of the arena: the furthest edge among them. */
		float OthersEdgeCm = 0.f;
		/** The demon's body: the furthest its capsule's edge came. */
		float DemonEdgeCm = 0.f;
		/** The net's count when the watch began (CountWallNet). */
		int32 NetAtStart = 0;
		/** The own hero's camera: the nearest and the furthest it stood from his body (a wall that stopped the camera
		 *  would pull it in when he backs up to it). */
		float CameraNearCm = 0.f;
		float CameraFarCm = 0.f;
		/** The own hero's camera against the demon's body (his footprint on the ground, from his feet to his capsule's
		 *  top): the nearest it came to it, 0 when it was inside him; CameraDemonFrames: the frames it was measured in
		 *  (he was there) and CameraInDemonFrames: those in which it was inside him. */
		float CameraDemonCm = 0.f;
		int32 CameraDemonFrames = 0;
		int32 CameraInDemonFrames = 0;
		/** What the next frame is held against. */
		float LastMiddleCm = -1.f;
		bool bLastPressed = false;
	};
	void SetWallWatch(bool bOn);
	const FWallWatch& GetWallWatch() const { return WallWatch; }
	/** What a watch saw, in one line (BSDemonWall 0's line; written by itself too when he falls while a watch runs, so
	 *  a test that ends at the kill has it). */
	static FString DescribeWallWatch(const FWallWatch& Watch, int32 NetNow);
	/** An ended watch put back as it was, so that the checks can still read it (BSDemonWall 0). */
	void KeepWallWatch(const FWallWatch& Ended) { WallWatch = Ended; }
	/** How often the net under the wall has put a hero back on the arena's floor since the world began (where the rules
	 *  run; a test expects none: the wall itself holds everybody). */
	int32 CountWallNet() const { return WallNetCount; }
	/** The wall's inner face, cm from the arena's middle (UBSDemonSettings::WallInnerCm). */
	static float GetWallInnerCm();

	/** One line about the hero and the fight. */
	FString Describe(const APawn* Hero) const;

	// IBSSaveSection "demon": the stones pressed, the reward had or owed (single player).
	virtual FName GetSaveName() const override { return TEXT("demon"); }
	virtual int32 GetSaveVersion() const override { return 1; }
	virtual void WriteSave(FJsonObject& Out) const override;
	virtual void ReadSave(const FJsonObject& In, int32 SavedVersion) override;
	virtual void ResetSave() override;

	// IBSNetHeroSection "demon": the same of each player's hero, in his record on a realm server.
	virtual FName GetSectionName() const override { return GetSaveName(); }
	virtual int32 GetSectionVersion() const override { return GetSaveVersion(); }
	virtual bool IsReadyFor(const FBSNetHeroRef& Hero) const override;
	virtual bool WriteHero(const FBSNetHeroRef& Hero, FJsonObject& Out) const override;
	virtual bool ReadHero(const FBSNetHeroRef& Hero, const FJsonObject& In, int32 SavedVersion) override;
	virtual void StartHero(const FBSNetHeroRef& Hero) override;

private:
	void WritePart(const UBSDemonComponent* Part, FJsonObject& Out) const;
	void ReadPart(UBSDemonComponent& Part, const FJsonObject& In);
	void ResetPart(UBSDemonComponent& Part);
	static void RegisterOnce();
	static FBSDemonData& Data();
	static void LoadData();

	// ---- the rules
	void Refuse(APawn* Hero, EBSDemonRefusal Refusal);
	/** His client is told his state (where the rules run for a hero played from afar). */
	void Push(APawn* Hero);
	void Lit(APawn* Hero, int32 StoneIndex, bool bAll);
	/** The player's own: the screen, then the request (or the move, where the rules run). */
	bool BeginTrip(APawn* Hero, bool bToArena);
	/** Rules: put him in the arena or back at the pentagram (everything checked again). */
	bool Arrive(APawn* Hero, bool bToArena, const TCHAR* Why);
	/** A spot on the arena's floor near the point with room for him (his capsule's middle). */
	bool FindArenaSpot(const ACharacter* Body, const FVector& Point, FVector& OutMiddle) const;
	void EndTrip(UBSDemonComponent* Part, const TCHAR* How);
	/** Rules: put him at the pentagram's stand (a fall in the arena, one found there without right). */
	bool PutBack(APawn* Hero, const TCHAR* Why);
	/** Rules, the net under the arena's wall: a hero who is in the arena by the rules and was found outside its wall or
	 *  under its floor is put on its floor again, at the nearest place inside with room for him. */
	bool PutInside(APawn* Hero, const TCHAR* Why);
	void Give(APawn* Hero, int32 Choice);
	void TickHeroes(float DeltaTime);

	// ---- the fight (where the rules run)
	void TickFight(float DeltaTime);
	void SetPhase(EBSDemonPhase NewPhase, const TCHAR* Why);
	void TellPhase(APlayerController* Only);
	bool AnyHeroInArena(bool bLivingOnly, UBSCombatComponent** OutNearest = nullptr) const;
	UFUNCTION()
	void HandleUnitDied(UBSCombatComponent* Unit, UBSCombatComponent* Killer);
	UFUNCTION()
	void HandleDamage(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId, bool bKilled);
	TArray<FBlow> Blows;

	// ---- the look (on every machine with a player; the arena's rock and wall on every machine)
	void PlaceWorld();
	void PlaceArena();
	void TickLook(float DeltaTime);
	void TickDemonLook(float DeltaTime);
	void ClearDemonLook();
	/** The arena floor's pentagrams made (again) on this machine: the big one, the five in its spaces, the middle one, each with its own instance of the pentagram's material; then shown as the phase wants them
	 *  (TickFloor). Made when the arena is placed; a test makes them again as a machine that comes later would. */
	void MakeFloor();
	/** The floor at his death: from the server's moment of it the big one fades over FloorFadeSeconds,
	 *  the five small ones FloorSmallFadeDelaySeconds later; then both are hidden, and the middle one stays. Read from
	 *  the phase and its seconds, which every machine has from the server: a machine that comes later shows only the
	 *  middle, and the next fight has the whole floor again. */
	void TickFloor();
	/** One of the floor's pentagrams at Share of its own paint and glow (hidden at 0). */
	void ShowFloorMark(int32 Index, float Share);
	/** His mesh's own setting of when it poses, given back (TickDemonLook sets it to every frame while he lives). */
	void RestorePosing();
	/** This machine shows the living demon of this fight: his body is here and alive, the look was made on it (the
	 *  fight's effects loaded, or tried), and while he kneels his kneeling pose was asked for. The arrival's loading
	 *  screen and a client's word that its player sees the arena wait for it. */
	bool IsFightShownHere() const;
	/** His kneel's own clip is held at the kneel here (TickDemonLook's montage, active and paused at KneelClipSeconds). */
	bool IsKneelHeld() const;
	void ShowPress(int32 StoneIndex, bool bAll);
	void ShowPressNow(int32 StoneIndex, bool bAll);
	/** The stones his hand is on its way to (bits): pressed already, their runes still burn till it is there (AN). */
	uint8 HandOnWay = 0;
	void ShowSummonFlash(const FVector& At);
	void SpawnCrack(const FVector& At, float Yaw);
	/** The low plants over the pentagram's paint taken out of this world (the level is not changed); how many. */
	void KeepGrassOut();
	void ForgetGrassBoxes();
	UNiagaraComponent* SpawnFx(const FSoftObjectPath& Path, const FVector& At, const FRotator& Facing, bool bAutoDestroy);
	UNiagaraComponent* AttachFx(const FSoftObjectPath& Path, FName Bone, const FVector& Offset, const FRotator& Turn);

	struct FStoneLook
	{
		TWeakObjectPtr<AActor> Actor;
		TWeakObjectPtr<UMaterialInstanceDynamic> Runes;
		float Shown = -1.f;
	};
	TArray<FStoneLook> StoneLooks;
	TWeakObjectPtr<AActor> PentagramActor;
	TWeakObjectPtr<UMaterialInstanceDynamic> PentagramGlow;
	TArray<TWeakObjectPtr<UNiagaraComponent>> PointFires;
	/** The bed of embers under each point's fire: a decal on the ground, lit and faded with its fire. */
	struct FEmberBed
	{
		TWeakObjectPtr<UDecalComponent> Decal;
		TWeakObjectPtr<UMaterialInstanceDynamic> Glow;
		float Shown = 0.f;
	};
	TArray<FEmberBed> EmberBeds;
	/** A test has hidden the embers (ShowPointFires). */
	bool bEmbersHidden = false;
	TWeakObjectPtr<UNiagaraComponent> ReadyGlowFx;
	float ReadyGlowShown = -1.f;
	TArray<TWeakObjectPtr<AActor>> ArenaActors;
	TWeakObjectPtr<UNiagaraComponent> RimFireFx;
	/** The way back has been put in the arena's middle on this machine (once, even when its system failed to load). */
	bool bPortalShown = false;
	/** The owners of the boxes that keep the grass out of the pentagram's glade (KeepGrassOut). */
	TArray<FWeakObjectPtr> GrassBoxOwners;
	bool bWorldPlaced = false;
	bool bArenaPlaced = false;
	float PlaceRetryLeft = 0.f;

	// ---- the demon: his creature where the rules run, his body on every machine (the look)
	TWeakObjectPtr<ABSCreature> Demon;
	TWeakObjectPtr<ACharacter> DemonBody;
	/** A client: the body it knew when the server said "Absent" (the last fight's). A search for the next fight's body
	 *  never takes it: a lost fight's body is removed as the server says "Absent", but its removal comes on its own
	 *  channel and can come after the word of the next fight. */
	TWeakObjectPtr<ACharacter> EndedBody;
	TWeakObjectPtr<UMaterialInstanceDynamic> BodyMaterial;
	TWeakObjectPtr<UMaterialInstanceDynamic> SwordMaterial;
	/** The fight's effects (the fireball in his hand, his death's flames, the way back, the cracks' material), loaded
	 *  when his body first shows on this machine, behind the arrival's loading screen, and kept: loaded at their first
	 *  use they stopped the game for a fifth of a second at his first fireball. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> FightLookAssets;
	/** Their loading has been tried on this machine (once: none found is not tried again every frame). */
	bool bFightLookTried = false;
	TWeakObjectPtr<UNiagaraComponent> BladeFx;
	TWeakObjectPtr<UNiagaraComponent> HandFx;
	TArray<TWeakObjectPtr<UNiagaraComponent>> DeathFx;
	/** His death's flames have been lit on this machine, or their time was over when it first saw his death (once a
	 *  death: a body with none of their bones is not asked again every frame). */
	bool bDeathFlamesTried = false;
	TWeakObjectPtr<UNiagaraComponent> PortalFx;
	TWeakObjectPtr<UDecalComponent> PortalDecal;
	/** The small pentagram in the floor's middle (PlaceArena): the way back's place, hidden while the way back burns on it. */
	TWeakObjectPtr<UDecalComponent> FloorMiddle;
	/** The floor's pentagrams, each in its own slot: 0 the big one, 1 to 5 the five in its spaces, 6 the middle one (a
	 *  slot stays empty when its decal could not be made; a test reads them). */
	static constexpr int32 FloorMarkCount = 7;
	TArray<TWeakObjectPtr<UDecalComponent>> FloorMarks;
	/** How much of the big one and of the five small ones the phase asked this machine to show at the last change (1
	 *  whole, 0 faded; -1 not yet), and how much each of the six drew with after it, read back from its decal
	 *  (FloorMarkDrawn; -1 not yet). */
	float FloorBigShown = -1.f;
	float FloorSmallShown = -1.f;
	float FloorDrawn[6] = {-1.f, -1.f, -1.f, -1.f, -1.f, -1.f};
	void ForgetFloorDrawn() { for (float& Each : FloorDrawn) { Each = -1.f; } }
	/** How much of its own look one of the floor's pentagrams draws with now, read from its decal: its paint over the
	 *  paint it has whole (its glow when it has no paint), 0 when it is hidden or not there or has neither, 1 when it
	 *  draws with the shared material (it has no instance of its own). */
	float FloorMarkDrawn(int32 Index) const;
	FFloorFade FloorFade;
	/** The machine's clock at the floor's last tick (a frame's length for the fade's record). */
	double FloorClock = 0.0;
	/** A test shows the floor with another look to measure it (TryFloorLook): the fade leaves it alone meanwhile. */
	bool bFloorTried = false;
	/** The body this machine's look was made on (its materials, its flames, the pin on its sword), and whether the
	 *  look has hidden it (his sword burnt out). A new body, or the same one alive again, gets a look from nothing. */
	TWeakObjectPtr<ACharacter> LookBody;
	bool bLookBodyHid = false;
	/** His Attack clip as this machine plays it: the montage, how far it was a frame ago and the next swing to sound. */
	TWeakObjectPtr<UAnimMontage> SwingMontage;
	float SwingLastPosition = 0.f;
	int32 SwingNext = 0;
	struct FCrack
	{
		TWeakObjectPtr<UDecalComponent> Decal;
		TWeakObjectPtr<UMaterialInstanceDynamic> Glow;
		double Born = 0.0;
	};
	TArray<FCrack> Cracks;
	float BodyDissolve = 0.f;
	float SwordDissolve = 0.f;
	/** The phase as this machine shows it (the look follows Phase), the ability it last saw him do and its phase. */
	EBSDemonPhase ShownPhase = EBSDemonPhase::Absent;
	FName SeenAbility;
	uint8 SeenAbilityPhase = 0;
	double SeenTellAt = 0.0;
	bool bRoared = false;
	bool bDrawn = false;
	/** His blade's fire has been put out on this machine (after his death). */
	bool bBladeOut = false;
	/** A client: when it next looks for his body among its characters (TickLook). */
	double NextBodySearch = 0.0;
	bool bKneelShown = false;
	/** When the kneel was asked for on this body (the world's time): a sighting waits for its blend to be drawn. */
	double KneelShownAt = 0.0;
	uint64 KneelShownFrame = 0;
	/** The time and the number of poses his mesh has ticked since the kneel was asked for (TickDemonLook). */
	float KneelPoseSeconds = 0.f;
	int32 KneelPoses = 0;
	/** The mesh the look makes pose on every frame while he lives, and its own setting before. */
	TWeakObjectPtr<USkeletalMeshComponent> PosedMesh;
	/** The Awakening's montage the kneel was shown with (IsKneelHeld). */
	TWeakObjectPtr<UAnimMontage> KneelMontage;
	uint8 PoseOptionBefore = 0;   // (an EVisibilityBasedAnimTickOption)
	bool bPosesSkippedBefore = false;   // (the saving of FBSAnimCost: fewer poses far off and out of view)
	/** The word of a stomp's blow has come (his count of blows went up for the stomp), when, and its ring is not made yet. */
	bool bStompWord = false;
	double StompWordAt = 0.0;
	/** His stomp's count of blows as far as this machine has taken it (IBSCombatBrain::GetAbilityBlows), once his kind is
	 *  known here: behind the count while a word waits for its ring (two steps at once are one word, the newest). */
	uint8 SeenBlows = 0;
	bool bSeenBlowsKnown = false;
	/** How many rings of fire, sets of cracks and shakes of the camera his stomps have made on this machine (a test
	 *  counts them: one of each a stomp, none for a stomp that never landed). */
	int32 StompRingsMade = 0;
	int32 StompCracksMade = 0;
	int32 StompShakesMade = 0;
	/** The thrown sword: where his Death clip's last frame has it in his mesh's space (looked up once), and whether it is
	 *  held there now (IBSActionAnimator::PinBone). */
	FTransform SwordPlace = FTransform::Identity;
	bool bSwordPlaceTried = false;
	bool bSwordPlaceKnown = false;
	bool bSwordPinned = false;

	// ---- the wall: the net's count, and a test's watch (BSDemonMeasure.cpp)
	int32 WallNetCount = 0;
	FWallWatch WallWatch;
	void TickWallWatch();

	// ---- a test's measure (BSDemonMeasure.cpp)
	void TickMeasure(float DeltaTime);
	bool bMeasuring = false;
	FMeasure Measure;
	/** What the measure remembers from frame to frame. */
	struct FMeasureWork
	{
		bool bLoadingWasUp = false;
		FVector KneelHead = FVector::ZeroVector;
		bool bKneelKnown = false;
		FVector HeldAt = FVector::ZeroVector;
		bool bHeldKnown = false;
		bool bAwakeningSeen = false;
		EBSDemonPhase LastPhase = EBSDemonPhase::Absent;
		// the stomp
		bool bInStomp = false;
		float ToeRest = 0.f;
		float ToeTop = 0.f;
		/** His right toe's height over his mesh's floor on each frame of the stomp, and when: the contact is worked out
		 *  from it when the stomp is over (the floor his foot lands on is known only then). */
		struct FToe { double At = 0.0; uint64 Frame = 0; float Up = 0.f; float Clip = -1.f; float Delta = 0.f; };
		TArray<FToe> Toe;
		float ToeAtRingUp = -1.f;
		int32 RingSerial = 0;
		int32 CracksSeen = 0;
		int32 BlowsSeen = 0;
		int32 RingsBefore = 0;
		int32 CracksBefore = 0;
		int32 ShakesBefore = 0;
		// the sword
		FVector GuardAt = FVector::ZeroVector;
		FVector TipAt = FVector::ZeroVector;
		FVector GuardLast = FVector::ZeroVector;
		FVector TipLast = FVector::ZeroVector;
		FVector DrawnGuardAt = FVector::ZeroVector;
		FVector DrawnTipAt = FVector::ZeroVector;
		FVector DrawnGuardLast = FVector::ZeroVector;
		FVector DrawnTipLast = FVector::ZeroVector;
		FVector GuardInBody = FVector::ZeroVector;
		FTransform BodyFrame = FTransform::Identity;
		// the feet
		bool bWalking = false;
		float StillFor = 0.f;
		int32 StillFrames = 0;
		float WalkCm = 0.f;
		float SlideCm = 0.f;
		int32 PlantedFrames = 0;
		int32 PosedFrames = 0;
		bool bMeshRestKnown = false;
		bool bMeshRestMissing = false;
		float MeshRestZ = 0.f;
		float MeshRestYaw = 0.f;
		float OffCm = 0.f;
		float OffDeg = 0.f;
		float HeldOffCm = 0.f;
		int32 LetGoAtStart = 0;
		FVector RootLast = FVector::ZeroVector;
		bool bRootKnown = false;
		FVector ToeLast[2] = {FVector::ZeroVector, FVector::ZeroVector};
		bool bToeDown[2] = {false, false};
	};
	FMeasureWork Work;

	// ---- the fight's state
	EBSDemonPhase Phase = EBSDemonPhase::Absent;
	/** When the phase began on this world's game clock (UWorld::GetTimeSeconds): his clips run on it, also in slow
	 *  motion and through a long frame, and so do the look's times (the dissolve, the sword, the cracks). */
	double PhaseStart = 0.0;
	/** A joined client counts the phase's seconds by the clock on the wall, from the server's word of them. The world's
	 *  time counts at most 0.4 s of a frame (UWorld::Tick), so a client that stood still for longer (its own loading as
	 *  it came into the arena, a test's picture) was behind the server's clock for the rest of the phase, and everything
	 *  it shows by that clock with it. Where the rules run the world's time is the clock (a pause stops it). */
	double PhaseStartReal = 0.0;
	bool bPhaseByWallClock = false;
	float DyingLength = -1.f;
	/** Where the rules run: the clock on the wall at its last tick, and how far it has gone ahead of the world's time
	 *  since the phase was last told (a long frame of its own: the phase is told again). */
	double LastTickReal = 0.0;
	double WallAhead = 0.0;
	float EmptyFor = 0.f;
	/** Kneeling, where the rules run: whether a player in the arena sees it (this machine's own, its loading screen gone;
	 *  a joined one by his word, demon.seen) and for how long (he rises RiseAfterSeconds after it); and how long he has
	 *  knelt with no such word (he rises after RiseUnseenSeconds all the same; not counted while this machine's own
	 *  player, in the arena, still waits behind his screen). On a client: whether it has said so in this kneeling. */
	float KneelClearFor = 0.f;
	float KneelSeenFor = 0.f;
	bool bKneelSeen = false;
	bool bSeenSent = false;

	/** Background preload of the demon's look assets so runtime spawns avoid Game Thread IO hitches. */
	TSharedPtr<FStreamableHandle> LookAssetsHandle;
	/** The body that word named. */
	TWeakObjectPtr<ACharacter> SeenSentFor;
	bool bChoiceOffered = false;
	bool bDiedHooked = false;
	float HeroLookLeft = 0.f;

	// ---- the player's own
	bool bRiddleOpen = false;
	double OmenStart = -1000.0;
	bool bSectionRegistered = false;
	TSharedPtr<FJsonObject> PendingSave;
};
