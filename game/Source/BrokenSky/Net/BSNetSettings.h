#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "BSNetSettings.generated.h"

/**
 * The online game's tuning (stage 1: two heroes in one world). Text in Config/DefaultGame.ini,
 * [/Script/BrokenSky.BSNetSettings]. Distances are centimetres, speeds centimetres a second, times seconds.
 *
 * The client moves its own hero and the server checks every move it reports (BSHeroMovementComponent). These are
 * the limits of that check, the smoothing of another player's hero on a client, and where a joining hero is put.
 * Nothing here is read in single player.
 */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "The Broken Sky: online"))
class BROKENSKY_API UBSNetSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	static const UBSNetSettings* Get() { return GetDefault<UBSNetSettings>(); }

	/** Title screen only. A blank origin keeps local play. HTTP is for loopback tests only. */
	UPROPERTY(EditAnywhere, Config, Category = "Accounts")
	FString AccountsOrigin;

	/** Use an existing Ultimate Odycer identity via the configured accounts service. */
	UPROPERTY(EditAnywhere, Config, Category = "Accounts")
	bool bOdycerLogin = false;

	// ---------------------------------------------------------------- the server's check of a reported move

	/** The top speed of the hero's state (on foot, mount, gallop, glide, swim) times this is what his budget of way
	 *  fills at. A little over 1: two machines' clocks never run quite alike. A changed client gains this share and no more. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "1", ClampMax = "2"))
	float SpeedTolerance = 1.02f;

	/** Way he has not used is kept for this many seconds of his top speed: a burst after late or lost packets stays legal. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.1", Units = "s"))
	float BurstSeconds = 1.25f;

	/** A gap with no moves at all longer than BurstSeconds is given its whole length, up to this, in one step: the hero
	 *  is taken where his client has him, and nobody is corrected for a connection that stood still. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.5", Units = "s"))
	float LongGapSeconds = 5.f;

	/** A constant on top: getting on a mount sets the hero a step aside at once. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float StepSlack = 120.f;

	/** On foot, on a mount and in a fall the server runs his moves itself. The place he reports may be from where
	 *  that run ended by his top speed for this long and for the time of the moves that never came (read from the
	 *  moves' own time stamps), and RunApartSlack: what lost moves explain, and no more. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.02", Units = "s"))
	float RunApartSeconds = 0.1f;

	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float RunApartSlack = 140.f;

	/** After the server set his place itself (a placing, or a dash's hold the clock ended), nothing he reports is taken
	 *  until his client has taken that place: a report further than this from the server's own run of the move (and,
	 *  in a move his client runs, than the move's own way) is refused and the place sent again. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "1", Units = "cm"))
	float PlaceTakenRadius = 10.f;

	/** In a move his client runs, the move's own way from such a place is counted for no more of the move's time than
	 *  this (one move's most; the moves of a bunch add up between two checks). */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.05", ClampMax = "1", Units = "s"))
	float PlaceMoveSecondsMost = 0.25f;

	/** A move his client made before it could have heard of such a place is from the old one, however late it comes (a
	 *  long frame of his client held it back past the quiet moment: q149, 8 Dec 2026). While the server waits for his
	 *  client to take the place, a refused move stamped no more than this after the newest move the server had from him
	 *  then is set right without a count, as in the quiet moment. (A long frame adds little to his stamps: a client's
	 *  move is at most an eighth of a second, and the engine's frame at most 0.4 s.) */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", ClampMax = "5", Units = "s"))
	float PlaceStampSlack = 1.f;

	/** From ground to ground he rises or sinks by a walkable slope's share of his way, a step, and this. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float StepRiseSlack = 15.f;

	/** Stairs he takes step by step may be steeper than a slope he can walk: the share of the way is at least this. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.5", ClampMax = "6"))
	float StairsRisePerWay = 2.f;

	/** Where his place on the ground is further than this from the server's own run, the ground between the two is
	 *  looked for at steps of this length: a way over a gap is no way on foot. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "20", Units = "cm"))
	float SupportStep = 50.f;

	/** On foot: a report this near to the end of the server's own run of his moves, in every direction, is that end: the
	 *  server keeps its own place for him and looks neither for the ground there nor for a wall between the two (cm; 0: it
	 *  always looks; piece NN). */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", ClampMax = "5", Units = "cm"))
	float RunAgreesCm = 1.f;

	/** A dedicated server takes off a hero's body what hangs there only to be looked at: the camera, its arm, the stand-in
	 *  shapes (read as he comes into the world; piece NN). */
	UPROPERTY(EditAnywhere, Config, Category = "Move check")
	bool bServerDropsUnseen = true;

	/** Afloat he sinks and rises no faster than this; and down through the air no faster than the level's own top
	 *  speed of a fall, with DropSlack kept in hand on top of a burst's worth. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "50", Units = "cm/s"))
	float SwimDropSpeed = 300.f;

	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float DropSlack = 200.f;

	/** Moves that come in one bunch after a gap (lost packets, a hitch of the server) were made over that gap: the
	 *  air's curve is read that much later for them, up to this. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "s"))
	float LateCeilingSeconds = 1.f;

	/** A dash, a charge or a leap is run by the server (UBSHeroMovementComponent::BeginServerRun). After it ended the
	 *  server waits this long for his client's word that it has shown it to its end; then it sends him its place. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.2", Units = "s"))
	float DashCatchUpSeconds = 1.5f;

	/** His client's word that it has shown a dash carries the stamp of its last move before it stood at the end. The
	 *  server believes a stamp no further ahead of the newest move it has from him than this (his moves and his word
	 *  travel apart, and some moves are lost). A stamp beyond it, behind the dash's beginning, or none at all, ends the
	 *  wait as the clock does: with the server's place sent to him. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.1", Units = "s"))
	float DashStampAheadMost = 2.f;

	/** A client reads the server's clock a word's way behind it. The words that a dash began and ended carry the
	 *  server's time: a client whose reading is further behind that time than this has not heard the server's clock
	 *  (it reads its own), and neither shows the dash nor lets its moves go by those words. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.1", Units = "s"))
	float DashClockSlack = 1.f;

	/** A client reads the server's clock from samples it asks for (UBSNetPlayerComponent::ServerAskClock): the latest
	 *  the server's clock can be is a sample's time plus all that passed on this machine's real clock since it asked.
	 *  The middle of what the sample allows is half its time there and back before that. A client takes a deadline as
	 *  passed when it lies within half that time and this margin of its reading: a dash's show ends that much before
	 *  the server's wait does, and an end's word that comes so near the wait's end lets no move go. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "s"))
	float DashClockMargin = 0.25f;

	/** How often a player's own client asks the server's clock (an unreliable word each way; a lost one is a sample
	 *  fewer). */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.05", Units = "s"))
	float ClockAskSeconds = 0.5f;

	/** A sample of the server's clock is used this long after it was asked, no longer: two machines' real clocks drift
	 *  apart a little, and a later sample says more. With none so young a client cannot read the server's clock, and
	 *  deals with a dash's words as one that has not heard it. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "1", Units = "s"))
	float ClockWindowSeconds = 10.f;

	/** A client that waited in vain for its hero's own state may ask for it again (combat.state_again). The server
	 *  sends it at most this often to one hero; a request before that is counted and does nothing. */
	UPROPERTY(EditAnywhere, Config, Category = "Requests", meta = (ClampMin = "0.1", Units = "s"))
	float OwnStateAgainEvery = 1.f;

	/** No dash lasts this long: a run of the server's that has not ended by then is over for the move check. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "1", Units = "s"))
	float DashMostSeconds = 6.f;

	/** A hero in the air whose client has sent no move for this long falls on by the server's own physics. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.3", Units = "s"))
	float SilentSeconds = 1.f;

	/** In the air (no wing): the highest he may be over where he left the ground is a jump's own curve plus this, with
	 *  the curve read up to AirClockSlack late. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float AirSlack = 90.f;

	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "s"))
	float AirClockSlack = 0.3f;

	/** A long frame of his client in the air: its engine ran at most an eighth of a second of that frame's move while the
	 *  real time went on, so his fall stood still for the rest. How far his client is behind (the server's time of his
	 *  moves in this time in the air, less the seconds his client ran of them) moves the air's record on, so his fall is
	 *  read as his client ran it: up to this much in one time in the air. Beyond it his moves are refused and counted, as
	 *  before (the fall after a long frame, 8 Dec 2026). */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "s"))
	float AirLostCredit = 1.f;

	/** The speed up a hero may leave the ground with at least (a launch off an edge), whatever his jump is. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm/s"))
	float MinLaunchSpeed = 650.f;

	/** Under the wing he comes down by at least this, after the first half second, and may be GlideSlack over that line. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm/s"))
	float GlideMinSink = 30.f;

	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float GlideSlack = 150.f;

	/** The speed up the server takes at most from a gliding client's moves (a flare lifts him for a moment). */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm/s"))
	float GlideRiseSpeed = 250.f;

	/** A glide the server holds ends there by itself when it has had him on the ground or afloat for this long. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0.2", Units = "s"))
	float GlideGroundSeconds = 1.5f;

	/** A mount asked for while the server still has him in the air waits this long for his landing to arrive. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "s"))
	float MountWaitSeconds = 1.f;

	/** Afloat his feet are no higher than this over the water's surface (he goes afloat a frame's fall over it). */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float SwimSlack = 160.f;

	/** Afloat the bed lies his swim line under the surface, as his own swim asks before he goes afloat, less this;
	 *  and his feet are no deeper under the surface than his swim line and SwimDeepSlack (nobody dives in this game). */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float SwimBedSlack = 45.f;

	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float SwimDeepSlack = 150.f;

	/** The wall check sweeps a capsule this much narrower than the hero's, and cut off below by his step height: a
	 *  kerb or a stair he may step on is no wall. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "cm"))
	float WallSweepInset = 4.f;

	/** A refused move is logged (BSNetGuard), at most one line in this many seconds for each hero. */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "s"))
	float RefusalLogSeconds = 0.5f;

	/**
	 * The server keeps its own count of a gallop's charge. A gallop is allowed when that count is at least the client's
	 * floor (BSMountSettings.GallopChargeFloor) less what this many seconds of draining or filling make (the faster of the
	 * two rates). The server counts each gallop from the moment the client's word reaches it: when the word that it
	 * ended travels longer than the word that it began, or a frame falls differently, the server's count is that much
	 * lower than the honest client's, and a gallop begun right at the floor must not be refused for it. At 10 s for
	 * both rates, 0.5 s is 5 percent of the bar: the server takes a gallop from 5 percent where the client begins at 10.
	 * Never under half the floor, however long this is set: an empty bar is never a gallop.
	 */
	UPROPERTY(EditAnywhere, Config, Category = "Move check", meta = (ClampMin = "0", Units = "s"))
	float GallopLagSeconds = 0.5f;

	// ---------------------------------------------------------------- the server's check of a swing or a skill
	// (Chosen in task combat-001, 3 Dec 2026, for the stage that puts combat on the server; FBSNetSkill reads them.
	// Until then nothing in play does: combat runs in single player only, where the hero's own machine decides.)

	/**
	 * A client asks for a swing or a skill where it sees its hero and its foe; the server judges the ask on its own
	 * places. The two differ: the foe has moved on for the ask's way there, for the way its place took to the client
	 * and for the smoothing of it there, and the hero's last moves may still be on their way. So the server gives the
	 * skill's reach this much room in any case...
	 */
	UPROPERTY(EditAnywhere, Config, Category = "Skill check", meta = (ClampMin = "0", Units = "cm"))
	float SkillReachSlack = 60.f;

	/** ...and what the hero and the foe cover at the speeds the server has them at in this time. Two who stand get
	 *  the slack alone; a hero who runs round a foe that follows him gets the most. */
	UPROPERTY(EditAnywhere, Config, Category = "Skill check", meta = (ClampMin = "0", Units = "s"))
	float SkillLeewaySeconds = 0.2f;

	/**
	 * A circle's middle a client sends with a skill (mixed aiming) is laid on the ground the server finds straight
	 * under it. The search begins this little above the place sent, so a place on the ground finds its own ground,
	 * and a place deeper than this inside a rock or a wall begins inside it and finds none...
	 */
	UPROPERTY(EditAnywhere, Config, Category = "Skill check", meta = (ClampMin = "1", Units = "cm"))
	float AimGroundAbove = 5.f;

	/** ...and goes this far down (his pointer may lie on a wall's face: the circle lies at its foot). The skill's reach
	 *  and the sight from the hero are judged at the ground found, never at the place sent. */
	UPROPERTY(EditAnywhere, Config, Category = "Skill check", meta = (ClampMin = "1", Units = "cm"))
	float AimGroundBelow = 2000.f;

	/** The half angle the server asks of a player's hero towards his foe. 180: none, as his own machine asks none
	 *  (UBSCombatSettings::PlayerFacingHalfAngle): a hero who runs round his foe is never refused for where he looks. */
	UPROPERTY(EditAnywhere, Config, Category = "Skill check", meta = (ClampMin = "0", ClampMax = "180"))
	float SkillFacingHalfAngle = 180.f;

	/** A skill asked for this much before its cooldown is over by the server's clock is still taken (task skills-001):
	 *  the ask left the client when the client's clock said ready. Earlier than that it is refused. */
	UPROPERTY(EditAnywhere, Config, Category = "Skill check", meta = (ClampMin = "0", Units = "s"))
	float SkillCooldownSlack = 0.15f;

	// ---------------------------------------------------------------- another player's hero on a client

	/** The whole hero (capsule, body, mount, wing) is eased to the place the server sends in about this long. */
	UPROPERTY(EditAnywhere, Config, Category = "Other heroes", meta = (ClampMin = "0.01", Units = "s"))
	float ProxySmoothSeconds = 0.1f;

	/** Further off than this he is set there at once. */
	UPROPERTY(EditAnywhere, Config, Category = "Other heroes", meta = (ClampMin = "0", Units = "cm"))
	float ProxySnapDistance = 400.f;

	/** A hero is sent to the clients whose own hero is within this distance. */
	UPROPERTY(EditAnywhere, Config, Category = "Other heroes", meta = (ClampMin = "1000", Units = "cm"))
	float HeroSeenDistance = 30000.f;

	/** The wing's bank, dive and flare of a gliding hero go to the server this often. */
	UPROPERTY(EditAnywhere, Config, Category = "Other heroes", meta = (ClampMin = "1", ClampMax = "60"))
	float GlidePoseRate = 15.f;

	// ---------------------------------------------------------------- joining

	/** A joining hero stands on the first free spot of rings round the player start: spots this far apart. */
	UPROPERTY(EditAnywhere, Config, Category = "Joining", meta = (ClampMin = "80", Units = "cm"))
	float SpawnSpacing = 170.f;

	/** Rings of spots: six hold 127 heroes (1, then 6 more with each ring), more than the session's 100 players. */
	UPROPERTY(EditAnywhere, Config, Category = "Joining", meta = (ClampMin = "1", ClampMax = "12"))
	int32 SpawnRings = 6;

	/** A hero's name: this many letters at least and at most. */
	UPROPERTY(EditAnywhere, Config, Category = "Joining", meta = (ClampMin = "1"))
	int32 NameMinLength = 2;

	UPROPERTY(EditAnywhere, Config, Category = "Joining", meta = (ClampMin = "1"))
	int32 NameMaxLength = 16;

	// ---------------------------------------------------------------- the shared world (stage 3)

	/** The server takes at most this many requests a second from one player (FBSNetRequests), with twice that in hand. */
	UPROPERTY(EditAnywhere, Config, Category = "Shared world", meta = (ClampMin = "1"))
	float RequestsPerSecond = 30.f;

	/** The calls a client makes on a part of his hero that go by no request (a mount, a gallop, a wing): at most this many
	 *  a second from one player, with twice that in hand (FBSNetRequests::TakeCall). A player makes one or two. */
	UPROPERTY(EditAnywhere, Config, Category = "Shared world", meta = (ClampMin = "1"))
	float CallsPerSecond = 10.f;

	/** A server sends a player what is near his hero and near his camera, and his client says where his camera is. Further
	 *  than this from his hero it is not believed: a changed game would see any place of the zone from anywhere. */
	UPROPERTY(EditAnywhere, Config, Category = "Shared world", meta = (ClampMin = "1000", Units = "cm"))
	float CameraReach = 10000.f;

	/** A player may choose a unit as his target only within this distance of his hero (a click or Tab on his screen). */
	UPROPERTY(EditAnywhere, Config, Category = "Shared world", meta = (ClampMin = "100", Units = "cm"))
	float TargetReach = 15000.f;

	/** The server reads each unit's state (health, cast, target) this often a second, to send what changed. */
	UPROPERTY(EditAnywhere, Config, Category = "Shared world", meta = (ClampMin = "5", ClampMax = "60"))
	float UnitStateRate = 20.f;

	/** ... and this often while it is at rest (nothing of its state changed for a second). A blow, a heal, a target, a
	 *  fight begun or ended brings the full rate back at once. */
	UPROPERTY(EditAnywhere, Config, Category = "Shared world", meta = (ClampMin = "1", ClampMax = "60"))
	float IdleStateRate = 4.f;

	/** A dead hero stands up on a free spot near the camp; while none is free the server tries again every frame, and
	 *  after this long puts him on the camp's own spot. */
	UPROPERTY(EditAnywhere, Config, Category = "Shared world", meta = (ClampMin = "0", Units = "s"))
	float StandUpSpotWaitSeconds = 5.f;

	/** A trade or a lesson is taken when the hero stands this near a place of the person (flat, middle to middle): the
	 *  trade window's own reach (1.5 times the people's TalkRange, 450 cm), with room for what he covers in the delay. */
	UPROPERTY(EditAnywhere, Config, Category = "Shared world", meta = (ClampMin = "100", Units = "cm"))
	float PersonReach = 1000.f;

	/** A line of Say or Zone chat is refused when its text is longer than this many characters (as sent, before
	 *  anything is taken out of it; a character past U+FFFF, two halves in the text, counts as one). At most 480: the
	 *  line the server sends on, the speaker's name and the words, must fit the 2048 bytes a notice carries; a
	 *  character can take four bytes (one past U+FFFF), and 480 such with a name of up to 128 bytes fill it. The
	 *  server refuses a line that would not fit, whatever this says. */
	UPROPERTY(EditAnywhere, Config, Category = "Chat", meta = (ClampMin = "1", ClampMax = "480"))
	int32 ChatMostCharacters = 255;

	/** A player's chat: this many lines at once, then ChatLinesPerSecond; a line over it is refused and he is told. */
	UPROPERTY(EditAnywhere, Config, Category = "Chat", meta = (ClampMin = "1"))
	int32 ChatBurstLines = 6;

	UPROPERTY(EditAnywhere, Config, Category = "Chat", meta = (ClampMin = "0.05"))
	float ChatLinesPerSecond = 1.f;

	/** How many players a realm holds, as the accounts service shows it (aligned with GameSession.MaxPlayers). */
	UPROPERTY(EditAnywhere, Config, Category = "Realm", meta = (ClampMin = "1", ClampMax = "200"))
	int32 RealmLimit = 100;

	/** The realm's door: a connection that has not said its login after so long is closed (a game does it in a second or two; the
	 *  engine would wait InitialConnectTimeout, four minutes, with the memory of a whole connection). */
	UPROPERTY(EditAnywhere, Config, Category = "Realm", meta = (ClampMin = "5", Units = "s"))
	float DoorSeconds = 60.f;

	/** ... and so many of them may wait at once, from one address and from all together: of more, the ones that wait longest go. */
	UPROPERTY(EditAnywhere, Config, Category = "Realm", meta = (ClampMin = "1"))
	int32 DoorPerAddress = 8;

	UPROPERTY(EditAnywhere, Config, Category = "Realm", meta = (ClampMin = "1"))
	int32 DoorMost = 64;

	/** A player's hero is written to his record this often while he plays (and at once after a step that must not be
	 *  lost, and when he leaves): the most he can lose when the server's machine stops. */
	UPROPERTY(EditAnywhere, Config, Category = "Realm", meta = (ClampMin = "1", Units = "s"))
	float RealmSaveSeconds = 30.f;

	/** A test's check on a client (BSNetSee, BSNetUnit) waits at least this long after the server's word, for the state
	 *  that left the server with it. */
	UPROPERTY(EditAnywhere, Config, Category = "Tests", meta = (ClampMin = "0", Units = "s"))
	float SeeLeastSeconds = 0.1f;

	/** ... and at most this long for its copy to show what the script expects; then it writes what it has. */
	UPROPERTY(EditAnywhere, Config, Category = "Tests", meta = (ClampMin = "0.1", Units = "s"))
	float SeeSettleSeconds = 1.5f;

	virtual FName GetCategoryName() const override { return TEXT("Game"); }
};
