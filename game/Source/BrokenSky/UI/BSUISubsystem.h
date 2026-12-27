#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSChatTypes.h"
#include "BSCombatTypes.h"
#include "BSItemTypes.h"
#include "BSMountComponent.h"
#include "BSSaveSection.h"
#include "BSUIBag.h"
#include "BSAccountTitle.h"
#include "BSUIChat.h"
#include "BSUIEmotes.h"
#include "BSUITypes.h"
#include "BSUIQuestGuide.h"
#include "BSUISubsystem.generated.h"

enum class EBSKey : uint8;

struct FStreamableHandle;
class ACharacter;
class ABSNpcCharacter;
class UBSItemSubsystem;
class UBSNpcSubsystem;
class APlayerController;
class FBSUIStyle;
class SBSHudRoot;
class UBSAIPlayerSubsystem;
class UBSChatSubsystem;
class UBSCombatComponent;
class UBSCombatSubsystem;
class UBSInventoryComponent;
class UBSUISettings;
class UInputComponent;
class UBSUISubsystem;

/** The action bar's layout in the save ("actionbar", by ids; BSUIActionBar.cpp). The interface keeps it for the hero. */
class FBSUIBarSaveSection : public IBSSaveSection
{
public:
	explicit FBSUIBarSaveSection(UBSUISubsystem* InOwner) : Owner(InOwner) {}
	virtual FName GetSaveName() const override { return TEXT("actionbar"); }
	virtual int32 GetSaveVersion() const override { return 1; }
	virtual void WriteSave(FJsonObject& Out) const override;
	virtual void ReadSave(const FJsonObject& In, int32 SavedVersion) override;
	virtual void ResetSave() override;

private:
	UBSUISubsystem* Owner = nullptr;
};

/** One name plate to draw this frame. */
struct FBSUIPlate
{
	FBSNameplateInfo Info;
	TWeakObjectPtr<AActor> Actor;
	/** The AI player's id, -1 for anything else. */
	int32 AIPlayerId = -1;
	float Distance = 0.f;
	bool bIsTarget = false;
	/** The unit's number for what is kept about its plate from frame to frame. */
	uint32 Key = 0;
	/** 1 where the camera sees the head, 0 where the world hides it; between the two for NameplateFadeSeconds. */
	float Sight = 1.f;
	bool bHiddenByWorld = false;

	bool IsAnchored() const { return bIsTarget || Info.Relation == EBSUnitRelation::Party; }

	/**
	 * A plate that keeps its place over its unit and is never put away for want of room: the target's, a party
	 * member's, and since 2 Dec 2026 everyone's who carries a quest's marker. The other plates make room for it.
	 * It is hidden only by what hides every plate: the world between it and the camera, and distance.
	 */
	bool IsPinned(bool bPinMarkers = true) const { return IsAnchored() || (bPinMarkers && !Info.Marker.IsNone() && !bServiceSign); }
	/** Its marker is a service's sign the interface gave it (a trader, a trainer, the guild book), not a quest's: it is
	 *  smaller, has no glow, is laid out and put away like any other plate, and takes no place over the plates' budget. */
	bool bServiceSign = false;
	/** The service's sign drawn at full brightness: the trainer of the hero's class with a skill to learn now. */
	bool bServiceBright = false;
	/** A person with a quest's marker who also offers a service: the service's glyph at the start of the line under the name. */
	FName ServiceGlyph;
	/** A person with a service's marker: what it means for the hero, a line under the title when near ("Sells food and drink."). */
	FString ServiceLine;
};

/**
 * A test's count over one unit's name plate, frame by frame (BSUIWatch, BSUIWatchReport): is the name drawn while the
 * world covers its unit, is it missing while the unit stands in plain view, is its quest marker drawn, and how high
 * over the head. "Covered" is asked of the world itself in every frame (the camera's line to the head and to the
 * chest), not of the plates' own look, which takes turns. A change of state is given GraceSeconds before it counts.
 */
struct FBSUIPlateWatch
{
	FString Name;
	bool bOn = false;
	double Since = 0.0;
	float GraceSeconds = 0.6f;
	int32 Frames = 0;
	/** Not among the plates at all (too far), or not in the picture: not counted below. */
	int32 Away = 0;
	int32 Covered = 0;
	int32 CoveredShown = 0;
	int32 Clear = 0;
	int32 ClearMissing = 0;
	/** In plain view and carrying a marker; of those frames, the ones with the marker drawn; the ones with the plate moved up. */
	int32 MarkerDue = 0;
	int32 MarkerDrawn = 0;
	int32 Lifted = 0;
	/** The marker's top over the head's point in the picture, design pixels: least and most. */
	float HeightMin = TNumericLimits<float>::Max();
	float HeightMax = -TNumericLimits<float>::Max();
	bool bWasCovered = false;
	double StateSince = -1000.0;
};

/** The name plates' count, kept by the painter: every frame since Since. */
struct FBSUIPlateCheck
{
	struct FCount
	{
		int32 Drawn = 0;
		/** Drawn off their own place. Since hud-001 no plate moves out of another's way: this stays 0. */
		int32 Lifted = 0;
		/** Not drawn because nearly all of it lies under nearer plates. */
		int32 NoRoom = 0;
		/** Not drawn because a speech bubble or the title lies there. */
		int32 Covered = 0;
		/** Plates drawn almost whole although nearly all of them lies under nearer plates: a name on a name. */
		int32 Pairs = 0;
	};
	double Since = 0.0;
	int32 Frames = 0;
	int32 FewestDrawn = MAX_int32;
	int32 FramesWithPairs = 0;
	int64 Pairs = 0;
	int64 DrawnSum = 0;
	/** How often a plate was drawn faded behind a nearer one (a plate, a frame). */
	int64 FadedSamples = 0;
	FCount Now;
	FCount Most;
	/** What laying out and drawing plates and bubbles took, in seconds, over Paints calls; the longest call. */
	double PaintSeconds = 0.0;
	double PaintWorst = 0.0;
	int32 Paints = 0;
};

/** A dot on the minimap. */
struct FBSUIMinimapDot
{
	FVector2f World = FVector2f::ZeroVector;
	EBSUnitRelation Relation = EBSUnitRelation::Player;
	bool bGuildMate = false;
};

/** A number or a word that rises over a unit and fades. */
struct FBSUIFloatingText
{
	FString Text;
	EBSFloatingText Kind = EBSFloatingText::Dealt;
	TWeakObjectPtr<AActor> Over;
	FVector WorldLocation = FVector::ZeroVector;
	double Start = 0.0;
	/** -1 or 1: the side it drifts to. */
	float Side = 1.f;
	/** Where it starts, in design pixels from the unit's chest on screen: numbers that come together start apart. */
	FVector2f StartOffset = FVector2f::ZeroVector;
};

/** A chat bubble over a speaker's head. */
struct FBSUIBubble
{
	FString Text;
	TWeakObjectPtr<AActor> Speaker;
	FName ColorToken;
	double Start = 0.0;
	float HoldSeconds = 3.f;
	/** False for a speaker with no name plate (the player, by default): the bubble sits lower. */
	bool bOverPlate = true;
};

/** The cast bar's state. */
struct FBSUICast
{
	FString Name;
	double Start = -1000.0;
	float Seconds = 0.f;
	/** 0 casting, 1 finished, 2 interrupted; End is when it stopped. */
	int32 EndKind = 1;
	double End = -1000.0;
	/** How full the bar was when it stopped. */
	float EndFraction = 1.f;
};

/** One member of the player's party, for the frames under the player's own. */
struct FBSUIPartyMember
{
	int32 AIPlayerId = INDEX_NONE;
	/** His place in the party: the frames stand in this order. */
	int32 Order = 0;
	FBSUIUnitState Unit;
	/** His body; none while he is too far to have one (he cannot be made the target then). */
	TWeakObjectPtr<AActor> Body;
	/** Metres from the hero. */
	float Metres = 0.f;
	/** He leads the party (today the player always does: bPlayerLeads). */
	bool bLeader = false;
};

/** One guild in the ledger's window. */
struct FBSUIGuildRow
{
	FName Id;
	FString Name;
	FString Motto;
	FString Emblem;
	int32 Members = 0;
	/** Its tabard's two colours, if the worn pieces know the guild. */
	bool bColours = false;
	FLinearColor Main = FLinearColor::White;
	FLinearColor Trim = FLinearColor::White;
	/** The hero's own. */
	bool bCurrent = false;
};

/** Everything the HUD's widgets draw from, written once a frame by the subsystem. */
struct FBSUIModel
{
	/** Game seconds. Every animation of the interface runs on it. */
	double Now = 0.0;

	bool bHasHero = false;
	FVector HeroLocation = FVector::ZeroVector;
	float HeroYaw = 0.f;
	bool bMounted = false;

	FBSUIUnitState Player;
	TArray<FBSUIStatus> HeroStatuses;
	TArray<FBSUIStatus> TargetStatuses;
	FBSUIUnitState Target;
	/** When the target frame came up. */
	double TargetSince = -1000.0;

	/** Experience towards the next level, 0 to 1. */
	float Experience = 0.f;

	TArray<FBSUIActionSlot> Slots;
	FBSUIActionSlot MountSlot;
	FBSUIActionSlot GliderSlot;

	FBSUICast Cast;

	/** The place the player is in ("Dawnglade Square") and its region ("Dawnglade"); empty when in none. */
	FString PlaceName;
	FString RegionName;

	/** The zone banner: the small line, the big line, when it began. */
	FString BannerSub;
	FString BannerName;
	double BannerStart = -1000.0;

	FString ErrorText;
	/** The last refusal of a trip, and when (UBSUISubsystem::ShowTravelRefusal): the plate of the map of a sign shows it. */
	FString TravelRefusal;
	double TravelRefusalAt = -1000.0;
	double ErrorStart = -1000.0;
	/** When the red line's text was first shown in this run of the same refusal (it comes again within the line's
	 *  two seconds: a key held or pressed again). ErrorLineEnd: when the line is gone. */
	double ErrorFirst = -1000.0;
	double ErrorLineEnd(float MostSeconds) const { return FMath::Min(ErrorStart + 2.0, ErrorFirst + static_cast<double>(MostSeconds)); }

	/** The toast under the top of the screen: an icon, a title, a line; shown for ToastSeconds from ToastStart. */
	FString ToastTitle;
	FString ToastLine;
	FName ToastIcon;
	/** An item's quality token for its icon's edge (loot, bag-001); none for every other toast. */
	FName ToastQuality;
	double ToastStart = -1000.0;
	float ToastSeconds = 0.f;
	/** Where the toast stands off its place on the sheet, in design pixels, so that it lies on no open window's
	 *  title row or close control and not on the target's frame (UpdateToastPlace, each frame). */
	FVector2f ToastShift = FVector2f::ZeroVector;
	/** A loot toast's further rows under its first (polish-002: one kill gave a pelt and meat, and the toast showed only
	 *  the meat): things received within LootToastJoinSeconds of the first, each with its icon and quality. */
	struct FToastRow
	{
		FString Line;
		FName Icon;
		FName Quality;
	};
	TArray<FToastRow> ToastMore;
	/** The toast showing is a loot toast ("You receive"), which later things may join. */
	bool bToastLoot = false;
	/** Design pixels each further row adds to the toast's height. */
	static constexpr float ToastRowHeight = 30.f;
	float ToastHeightMore() const { return ToastRowHeight * static_cast<float>(ToastMore.Num()); }

	TArray<FBSUIPlate> Plates;
	TArray<FBSUIMinimapDot> Dots;
	/** The AI players in the player's party, in the party's order; the frames draw the first four. */
	TArray<FBSUIPartyMember> Party;
	/** There is a party and the player leads it: the laurel is on his own frame. */
	bool bPlayerLeads = false;
	/** The title is up: nothing of the HUD shows and no key reaches the game. */
	bool bTitle = false;
	/** 0 the title, 1 the new hero. */
	int32 TitlePage = 0;
	/** The title's own page is the login until Login is pressed, then the hero list for the rest of this run of the game. */
	bool bTitleLoggedIn = false;
	/** The login's two fields (there is no server: any entry will do) and the one that takes the keys: 0 the account name, 1 the password. */
	FString TitleAccount;
	FString TitlePassword;
	FBSAccountTitle Account;
	int32 TitleField = 1;
	/** The account name is still the default: the first letter typed into it replaces it. */
	bool bTitleAccountUntouched = true;
	/** The login remembers the account name on this machine. */
	bool bRememberAccount = false;
	double TitleChanged = -1000.0;
	FBSUIHeroChoice TitleChoice;
	/** The name is still the one that stood there: the first letter typed replaces it. */
	bool bTitleNameUntouched = true;
	/** What F would do now ("Cut: sweetgrass", "Talk to Hesta Marlow"); empty for nothing in reach. */
	FString PromptText;
	/** When the prompt last changed its words (it comes in with a short fade and a glow), and whether it names
	 *  something the player chose with a click. */
	double PromptSince = -1000.0;
	bool bPromptChosen = false;
	/** Where the prompt was drawn on the last frame, in desktop pixels (empty for none): a click there does what F does. */
	mutable FBox2f PromptAbsolute = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	/** The quest window of a person as it was last drawn, in design pixels (it grows with its words): a test's click
	 *  on the part "quest" is a share of this size, so that the buttons at its foot are found in a window of any size. */
	mutable FVector2f QuestWindowSize = FVector2f::ZeroVector;
	/** The prompt's key: the player's Talk key (F until he changes it), short, in English (the painter looks it up). */
	FString PromptKey;
	/** A hero in the air who could open his glider: the key and the words that stand in the F prompt's place. Empty for none. */
	FString AirPromptKey;
	FString AirPromptText;
	/** One line of first-time help over the action bar: the words, what it is about, when it came and how long it stays. */
	FString HelpText;
	FName HelpId;
	double HelpStart = -1000.0;
	float HelpSeconds = 0.f;
	/** The paddock gate's choice of a mount is open (the quests lane opens and closes it). */
	bool bMountChoice = false;
	double MountChoiceChanged = -1000.0;
	/** A village's notice board is open (the quests lane opens and closes it; board-001). */
	bool bBoardOpen = false;
	double BoardChanged = -1000.0;
	/** A window of the secret demon is open (demon-001): the pentagram's question marks, or the reward's choice. */
	bool bDemonOpen = false;
	double DemonChanged = -1000.0;
	/** quests-002: a thing of the bag that shows pictures is open (the treasure map, FBSItemSpec::Pictures): its id; none when shut. */
	FName PicturesItem;
	double PicturesChanged = -1000.0;
	/** Quest marks for the minimap and the map, gathered a few times a second. */
	TArray<FBSUIMapMark> Marks;
	FBSUIQuestGuide Guide;
	TArray<FBSUIFloatingText> Floating;
	TArray<FBSUIBubble> Bubbles;

	/** The minimap's zoom: centimetres of world to one design pixel. */
	float MinimapCmPerPixel = 60.f;
	int32 MinimapStep = 1;

	/** The windows: open or not, and when each last opened or closed (they come and go in a sixth of a second). */
	bool bBagOpen = false;
	bool bMapOpen = false;
	/** The map was opened at a fast travel sign (travel-001): its destination's id; a click on a destination travels there.
	 *  None: the map as the M key opens it. */
	FName TravelSign;
	bool bCharacterOpen = false;
	bool bLogOpen = false;
	double LogChanged = -1000.0;
	/**
	 * The guild ledger's window (the Bannerhouse; UBSQuestSubsystem::HasGuildLedger): the guilds of the design, the one
	 * chosen, the hero's own guild if he has one, the name typed for a new guild, and what is wrong with it.
	 */
	bool bGuildOpen = false;
	double GuildChanged = -1000.0;
	TArray<FBSUIGuildRow> GuildRows;
	int32 GuildSelected = INDEX_NONE;
	FString GuildCurrent;
	FString GuildName;
	bool bGuildNameFocus = false;
	FString GuildError;
	/** May he join, found or switch now (UBSQuestSubsystem::MayJoinGuild), and if not, why: where the guild quest is to be had, or the wait. */
	bool bGuildMayJoin = false;
	FString GuildGate;
	/** "Leave guild" or "Switch" clicked once and waiting for the second click (0 none, 1 leave, 2 switch), and when. */
	int32 GuildAsk = 0;
	double GuildAskedAt = -1000.0;
	/** What the first click asked about: the guild he was in, and (a switch) the guild chosen. */
	FString GuildAskedFrom;
	FString GuildAskedTo;
	/** When GuildGate and bGuildMayJoin were last asked of the quests. */
	double GuildGateAt = -1000.0;
	/** The hero looks through a spyglass (UBSSpyglassSubsystem): the lens has the picture, the HUD is away. */
	bool bSpyglass = false;
	double SpyglassChanged = -1000.0;
	/** A person's quest window is open (the quests lane opens and closes it; the interface follows). */
	bool bQuestDialog = false;
	double QuestDialogChanged = -1000.0;
	bool bMenuOpen = false;
	bool bSettingsOpen = false;
	/** The settings' open tab: 0 General (the interface, the sound, the game), 1 Graphics. It stays when the window closes and opens. */
	int32 SettingsTab = 0;
	double BagChanged = -1000.0;
	double MapChanged = -1000.0;
	double CharacterChanged = -1000.0;
	/** The menu and the settings share one place on the screen and one moment of opening. */
	double MenuChanged = -1000.0;

	/** A vendor's or a trainer's window is open: whose (the person's design id), which, and when it last opened or closed. */
	FName ShopNpc;
	bool bVendorOpen = false;
	bool bTrainerOpen = false;
	double ShopChanged = -1000.0;
	/** Counts the shop windows opened (a trainer's list scrolls anew at each, even two in one frame). */
	int32 ShopOpenings = 0;
	/** The ware chosen in the vendor's window and how many of it. */
	FName ShopSelected;
	int32 ShopCount = 1;
	/** The right button held on a bag slot at a trader (BSUIActionBar.cpp): which slot, -1 for none, and how full its
	 *  ring is, 0 to 1 over SellHoldSeconds. The ring shows only for a stack of more than one that the trader buys. */
	int32 SellHoldSlot = INDEX_NONE;
	float SellHoldShare = 0.f;

	/** The skills window (key P): open, when it last opened or closed, and the class's skills it lists. */
	bool bSkillsOpen = false;
	double SkillsChanged = -1000.0;
	TArray<FBSUISkillRow> SkillRows;
	/** The atlas (the adventure guide): open, when it last opened or closed, and the page (0 chronicle … 5 the road). */
	bool bAtlasOpen = false;
	double AtlasChanged = -1000.0;
	int32 AtlasPage = 0;
	/** The mail window beside the minimap. There is no post in the world yet: the window says so. */
	bool bMailOpen = false;
	double MailChanged = -1000.0;
	/** A place of the action bar being dragged (-1 none) and the pointer where it is now, in desktop pixels. */
	int32 BarDragFrom = INDEX_NONE;
	FVector2f BarDragAbsolute = FVector2f::ZeroVector;

	/** The interface scale in use, the game picture's size in pixels and the sheet's size at that scale. */
	float Scale = 1.f;
	FVector2f ViewportSize = FVector2f(1920.f, 1080.f);
	FVector2f DesignSize = FVector2f(1920.f, 1080.f);
};

/**
 * The game's interface: the HUD, the chat window, name plates, floating text.
 *
 * A world subsystem, so nothing has to place or spawn it: when a level begins play and the player has a hero,
 * it reads the kit (BSUIStyle), puts one Slate widget tree on the game's picture (SBSHudRoot) and from then on
 * writes a model once a frame that the widgets draw from. No Blueprint, no widget asset.
 *
 * What it reads: the hero's identity and mount, the AI players (name plates, minimap, invites, emotes), the
 * game's chat (BSChatSubsystem::OnMessage) and the design's places. What combat will feed is behind the
 * functions under "For combat": until then they are driven by the test commands (BSUICheats).
 */
UCLASS()
class BROKENSKY_API UBSUISubsystem : public UTickableWorldSubsystem, public IBSSaveSection
{
	GENERATED_BODY()

public:
	static UBSUISubsystem* Get(const UObject* WorldContext);

	// UWorldSubsystem
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	// ------------------------------------------------------------------ for combat (and quests, loot, levels)

	/** The unit in the target frame; null clears it. Any hero, or any actor that implements IBSNameplateUnit. */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void SetTarget(AActor* Unit);

	UFUNCTION(BlueprintPure, Category = "Interface")
	AActor* GetTarget() const { return TargetActor.Get(); }

	/**
	 * F, or a click on the prompt: does what the prompt says. One choice among everything in reach (GatherReach): the
	 * person or thing the player chose with a click; else what a quest wants; else what he faces and stands nearest
	 * to. False if nothing is in reach.
	 */
	bool Interact();

	/** A left click the HUD did not take: on the prompt it does what F does (true), anywhere else nothing (false). */
	bool ClickPrompt();

	/**
	 * A short left click in the world, after the people looked for a person under it. A thing of a quest under it
	 * becomes what F uses. A click that chose nobody and nothing (no person, no unit of combat, no name plate, no
	 * thing) clears the target and the choice: judged in the next frame, when combat has had the same click.
	 */
	void NoteWorldClick(float X, float Y, bool bPerson);

	/** The thing chosen with a click (none: NAME_None), for a test. */
	FName GetChosenThing() const { return ChosenThing; }

	/** A test watches the plate of the unit with this name (spaces as underscores); "none" stops. The count begins again. */
	void WatchPlate(const FString& Name);
	const FBSUIPlateWatch& GetPlateWatch() const { return PlateWatch; }

	/** The cast bar: a named cast of so many seconds begins. */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void StartCast(const FString& Name, float Seconds);

	/** The cast ends now: finished (a short flash) or interrupted (the bar turns red and fades). */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void EndCast(bool bInterrupted);

	/** A number over a unit: damage dealt, a critical hit, damage taken, healing, experience. */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void AddFloatingNumber(AActor* Over, int32 Amount, EBSFloatingText Kind);

	/** A word over a unit: Miss, Dodge, Block. */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void AddFloatingText(AActor* Over, const FString& Text, EBSFloatingText Kind);
	/** What the painter of the numbers counted since the game began: how often a number over the hero lay on a number
	 *  over another unit, and whether numbers of both were ever drawn in one frame. */
	void GetFloatCheck(int32& OutPairs, bool& bOutBothSeen) const;

	/** The red line under the top of the screen: "Not enough focus", for two seconds. */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void ShowError(const FString& Text);
	/** The red line fades out now (its last 0.4 seconds) if it still shows this text: a notice whose reason is gone, such
	 *  as the world's edge when the hero turns back from it (light-009). */
	void HideError(const FString& Text);

	/**
	 * A sound of the interface by its name in the sound lane's data (error, level_up, coins, click, window_open,
	 * window_close): UBSAudioSubsystem plays it. The names in the settings' QuietSounds are not played.
	 */
	void PlaySound(FName Name) const;

	/** The banner in the upper middle: a small line and a big one (a zone discovered, a place entered). */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void ShowBanner(const FString& SubLine, const FString& Name);
	/**
	 * The banner whose big line is Name stays at its full strength for as long as this is called every frame, and fades
	 * as any banner does once it is no longer called (the shell game's "Choose a cup" stands until a cup is chosen:
	 * quests-002-fix-1, 7 Dec 2026). While it is held it keeps the banner's place: another banner that asks to
	 * show waits, the latest of them, and shows once the hold is over and the place is free (the judge's third read:
	 * one banner after another must not hide the held line for the whole of its time). False when Name does not show.
	 */
	bool HoldBanner(const FString& Name);
	/** The hold is over now: the held line's time is done, and the next banner takes its place without waiting. */
	void LetBannerGo();
	/** The big line of the banner that waits for a held one, or "" when none waits. */
	FString GetBannerWaiting() const { return BannerAfterHold.bSet ? BannerAfterHold.Name : FString(); }
	/** A place's title: its region in the small line, its name in the large one; the large one alone when the two
	 *  would read the same. */
	void ShowPlaceBanner(const FString& Region, const FString& Name);
	/** A speech bubble over a unit, for a test (a say in the chat makes the game's own). */
	void AddTestBubble(AActor* Speaker, const FString& Text);
	/** What the painter of the bubbles counted since the game began: bubbles it moved inside the picture's edge (each
	 *  frame counts), and bubbles of a speaker in the picture that were drawn across the edge all the same. */
	void GetBubbleCheck(int32& OutMovedInside, int32& OutAcrossTheEdge) const;
	/** The painter's count of bubbles and the interface's parts (SBSWorldLayer::AvoidFrames): moved aside, drawn on a
	 *  part all the same, left out for want of room; and where the first bubble of the last frame stands. */
	void GetBubbleFrameCheck(int32& OutAside, int32& OutOnFrames, int32& OutNoRoom, int32& OutSide, FName& OutPart) const;

	/** The name plates' count since it was begun: what the painter drew and what it cost, how many plates the world
	 *  hides now and hid at most, how many looks for a head were made, and what the subsystem's part took (seconds, ticks). */
	struct FPlateWork
	{
		int32 HiddenNow = 0;
		int32 HiddenMost = 0;
		int64 Looks = 0;
		double TickSeconds = 0.0;
		double TickWorst = 0.0;
		int32 Ticks = 0;
	};
	FBSUIPlateCheck GetPlateCheck() const;
	const FPlateWork& GetPlateWork() const { return PlateWork; }
	void ResetPlateCheck();
	/** How much of a unit's plate shows (0 to 1) and why not: 0 it shows, 1 a bubble lies over it, 2 the title, 3 no
	 *  room, 4 the world hides its head, 5 it has no plate in the picture, 6 the player's body lies there. */
	void GetPlateShown(const AActor* Unit, float& OutAlpha, int32& OutWhy, FBox2f& OutBox) const;

	/** The quest tracker as it was drawn on the last frame (board-002): the quests it showed, how many of them are a board's
	 *  notices, and how many it folded into "+N more". All -1 before it has drawn. */
	void NoteTrackerDrawn(int32 Quests, int32 Notices, int32 Folded) { TrackerDrawn = FIntVector(Quests, Notices, Folded); }
	FIntVector GetTrackerDrawn() const { return TrackerDrawn; }

	/** Which of two waiting invites /accept answers: 1 the party's, 2 the guild's, 0 none. Word names one ("party",
	 *  "group", "guild"); without a word the older one is answered. */
	static int32 ChooseInvite(bool bParty, double PartyAt, bool bGuild, double GuildAt, const FString& Word);
	/** What the last /accept took: "party", "guild" or nothing; and whether another invite was left waiting. */
	const FString& GetLastAccepted() const { return LastAccepted; }
	bool DidLastAcceptLeaveOne() const { return bLastAcceptLeftOne; }
	/** The title that shows now ("The Lantern Wood"); empty when none does. */
	FString GetBannerShowing() const;
	/**
	 * Where a point is, by the place's banner's rule: the smallest place big enough for a banner that holds it (empty
	 * between them), and its region (outside every place, the nearest place's). False: this level knows no places.
	 */
	bool DescribePlaceAt(const FVector& Where, FString& OutName, FString& OutRegion) const;
	/** Is the level's banner waiting for a person's window to close. */
	bool IsLevelBannerWaiting() const { return HeldLevelBanner.bSet; }
	/** The toast's box on the sheet as it stands now, in design pixels; and the title rows (with the close control) of
	 *  the windows that are open, each with its window's name. */
	FBox2f GetToastBox() const;
	void GatherWindowTitleRows(TArray<TPair<FName, FBox2f>>& Out) const;
	/** The new hero's page: does the body face the camera (within 25 degrees), and how many other bodies stand between
	 *  it and the camera and are drawn. "No hero" leaves both untouched and returns false. */
	bool MeasureTitleStage(float& OutDegreesOff, int32& OutBetweenDrawn, int32& OutBetweenHidden) const;

	/** The toast at the top: small news with an icon (the hero died, later a viewpoint found, a quest finished). */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void ShowToast(const FString& Title, const FString& Line, FName Icon, float Seconds);

	/** A line in the chat window that is not chat: Combat puts it on the Combat tab. ColorToken is a kit colour (chat.loot, chat.error). */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void AddChatLine(const FString& Text, FName ColorToken, bool bCombat);

	/** One slot of the action bar, 0 to 11: icon, key, count, cooldown, state. Combat writes it; the bar draws it. */
	void SetActionSlot(int32 Index, const FBSUIActionSlot& Slot);

	/** Experience towards the next level, 0 to 1 (the thin bar under the action bar). */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void SetExperience(float Fraction) { Model.Experience = FMath::Clamp(Fraction, 0.f, 1.f); }

	/**
	 * What a unit frame shows for an actor. Today: a hero's identity with full bars, or what an IBSNameplateUnit
	 * says. This is the one function to change when combat has health and resource getters.
	 */
	bool ReadUnit(const AActor* Unit, FBSUIUnitState& OutState) const;
	/** Read the two frames together so a status is announced once, even when targeting oneself. */
	void UpdateStatuses(AActor* Hero, AActor* Target);
	void ReadStatuses(AActor* Actor, bool bPlayer, bool bAnnounce, TArray<FBSUIStatus>& Out);

	// ------------------------------------------------------------------ the player's side

	/** The player's interface scale, 0.8 to 1.3; kept in the user's settings. */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void SetInterfaceScale(float NewScale);

	UFUNCTION(BlueprintPure, Category = "Interface")
	float GetInterfaceScale() const;

	/** Show or hide a part: all, player, target, actionbar, mountbar, minimap, chat, cast, banner, error, nameplates, floating, bubbles. */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void SetPartVisible(FName Part, bool bVisible);

	bool IsPartVisible(FName Part) const;

	// ------------------------------------------------------------------ windows, the bag, tooltips

	/** The bag (B) and the map (M). The map hides the HUD while it is open; Escape closes the one on top. */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void SetWindowOpen(FName Window, bool bOpen);

	UFUNCTION(BlueprintPure, Category = "Interface")
	bool IsWindowOpen(FName Window) const;

	/** The settings window's tab: 0 General, 1 Graphics (UBSGraphicsSubsystem). */
	void SetSettingsTab(int32 Tab);

	/** What the character window (C) shows: who the hero is, what he carries, his numbers from combat. */
	void BuildCharacterSheet(FBSUICharacterSheet& Out) const;

	/** The tooltip of an item of the design, wherever it is shown. BuyPrice above 0: a vendor's ware, with what it costs. */
	bool BuildItemTooltipById(FName ItemId, int32 Count, FBSUITooltip& Out, int32 BuyPrice = 0) const;

	/** An item in a line under its name: its kind, then where it is worn or what using it does (the tooltip's own numbers). */
	FString DescribeItemShort(FName ItemId) const;

	/** What using a thing gives this hero now, in one line with the game's own numbers; empty for a thing with no such use (BSUIItemTips.cpp). */
	FString ItemEffectLine(const struct FBSItemSpec& Spec) const;
	/** An elixir's lines, one for each blessing it gives, with its time (bFirstOnly: the first that changes a number). */
	void ElixirLines(const struct FBSItemUseFacts& Facts, TArray<FString>& Out, bool bFirstOnly) const;

	/** The tooltip's section "if you equip it": what changes in his numbers against what he wears now, a gain green and a loss red. */
	void AddItemComparison(const struct FBSItemSpec& Spec, FBSUITooltip& Out) const;

	/** The last section of a tooltip of a thing in the bag: what a right click does with it here and now (sell, equip, open, use), in one form for every item. */
	void AddItemClickHint(FName ItemId, int32 Count, FBSUITooltip& Out) const;

	// ------------------------------------------------------------------ trade and training (BSUITrade.cpp)

	/** The person sells, or teaches the hero's class: a talk with him can open a window of wares or of skills. */
	bool CanTradeWith(FName NpcId) const;

	/** "Browse goods" or "Training": the button a quest's window carries for such a person. */
	FString TradeWords(FName NpcId) const;

	/** Open the vendor's or the trainer's window of this person. False if he neither sells nor teaches the hero's class. */
	bool OpenShop(FName NpcId);

	// ------------------------------------------------------------------ what people offer besides quests (BSUIServices.cpp)

	/** The person's service as the interface shows it (gathered with the marks, four times a second). False: none. */
	bool GetService(FName NpcId, FBSUIService& Out) const;

	/** The same made now, for anyone of the design, in the level or not (the listing, a window that opens). False: none. */
	bool MakeService(FName NpcId, FBSUIService& Out) const;

	/** The legend's words for a service: "A trader", "A trainer", "The guild book"; empty for one the legend leaves out. */
	static FString ServiceLegendWords(FName Service);

	/** One row per person of the design to game/Saved/Rounds/npc_markers.md, and a count to the log (BSServiceList). */
	void WriteServiceList() const;

	/** Close it. By the player (the cross, Escape, Goodbye) the exchange with the person ends too. */
	void CloseShop(bool bByPlayer);

	void SelectWare(FName ItemId);
	void SetWareCount(int32 Count);

	/** Buy from the open vendor; a refusal is the red line. */
	void BuyFromVendor(FName ItemId, int32 Count);

	/** Sell what lies in a bag slot to the open vendor: Count pieces, -1 the whole stack (the item subsystem clamps it
	 *  to the stack; only a finished hold asks for it). A thing that does not stack is asked for twice. Expected: the
	 *  item the hand pressed; if the live bag holds anything else in that slot now, nothing is sold. */
	void SellBagSlot(int32 Slot, int32 Count = 1, FName Expected = NAME_None);

	/** Learn one skill from the open trainer; none learns all he can teach now. */
	void LearnFromTrainer(FName SkillId);

	/** The trainer's row that undoes the level 6 choice, for its silver (task skills-001). ShownBranch: the way the
	 *  button clicked stood for (the window keeps it with the button), so a choice made since is not undone by it. */
	void UndoTrainerChoice(FName ShownBranch = NAME_None);

	/** The line at the vendor window's foot: empty, or "Click again to sell ...". */
	FString GetShopNote() const;

	/** Put on what lies in a bag slot; take off what is worn in a slot (into the first empty bag slot). The answer is the red line. */
	void EquipBagSlot(int32 Slot);
	void UnequipWorn(EBSEquipSlot Slot);

	/** The window (bag, bag32, character, character2) under a point of the desktop; none if there is none. */
	FName WindowAtAbsolute(const FVector2f& Absolute) const;

	/** The slot's word as a player reads it: "Main hand". */
	static FString EquipSlotWords(EBSEquipSlot Slot);
	/** The same in the player's language, for drawing (EquipSlotWords stays English: tests and logs compare it). */
	static FString EquipSlotShown(EBSEquipSlot Slot);

	/** Silver into the purse, with its line in the chat and the sound of coins. */
	void GiveMoney(int32 Silver);

	/** Close a person's quest window as the N key does: an offer is declined, anything else only closes. False if none is open. */
	bool CloseQuestDialog();

	/** quests-002: the window of a thing of the bag that shows pictures (the treasure map); a thing without pictures opens nothing. */
	bool OpenPictures(FName ItemId);
	void ClosePictures();

	// ------------------------------------------------------------------ the title and the new hero (BSUITitle.cpp)

	/** Put the title up or take it down. Up: the HUD hides, the hero stands still, every key is the title's. */
	UFUNCTION(BlueprintCallable, Category = "Interface")
	void ShowTitle(bool bShow);

	void SetTitlePage(int32 Page);

	/** The hero being chosen, shown at once on the body: race and sex change the mesh, the class the gear, the four
	 *  rows the start armour. Another class puts the rows to that class's own set (decision 4); with the same class a
	 *  wrong or empty row only is put right (RepairStartPieces). */
	void PreviewHero(const FBSUIHeroChoice& Choice);

	/** The start armour's rows of the new hero's page, in the choice's order: 0 chest, 1 hands, 2 legs, 3 feet. */
	static EBSEquipSlot StartPiecePlace(int32 Row);
	/** A row of the start armour steps to the piece before (-1) or the next (+1) of those a new hero may choose for its
	 *  place (UBSItemSubsystem::FindBasicPieces, in the sets' order, round), and the body on the stage wears it at once. */
	void StepStartPiece(int32 Row, int32 Step);
	/** The four rows as a class gives them: its own start set in each place (FindStartPieces); the first basic piece
	 *  where it has none there. */
	void ResetStartPieces(FBSUIHeroChoice& Choice) const;
	/** Each row right for its place: a row that holds none of its own place's pieces (FindBasicPieces) gets the class's
	 *  own piece there, or the place's first; the others keep their choice. True when a row changed. */
	bool RepairStartPieces(FBSUIHeroChoice& Choice) const;

	void SetTitleName(const FString& Name);
	void AccountAction(EBSAccountAction Action, int32 Row = INDEX_NONE);
	void AccountJoinFailed()
	{
		if (Model.Account.bJoining) Model.Account.bJoining = Model.Account.bBusy = false;
	}

	/** With no service, the local login continues to accept any name and password. */
	void TitleLogin();
	/** Back from the hero list to the login. */
	void TitleLogout();
	void SetTitleField(int32 Field) { Model.TitleField = FMath::Clamp(Field, 0, 1); }
	void SetRememberAccount(bool bOn);
	void NoteRememberedAccount();
	bool RemembersAccount() const { return Model.bRememberAccount; }
	/** A character typed into the login's field that has the keys, and BackSpace there. */
	void TypeTitleLogin(TCHAR Character);
	void EraseTitleLogin();
	/** A press on the stage: the body turns with the pointer while the button is held (UpdateTitleStage). */
	void BeginStageDrag(float MouseX);
	void MoveStageDrag(float MouseX, bool bRelease);
	/** A body stands on the title's stage now (the hero list and the new hero's page). */
	bool HasStageDouble() const { return StageDouble.IsValid(); }

	/** Make the hero and step into the world at the settings' StartPlace. False with the red line for a name that will not do. */
	bool EnterWorld(const FBSUIHeroChoice& Choice);

	/** Two to fourteen letters. */
	static bool IsValidHeroName(const FString& Name);

	/** The design's classes in its order, and a class in the design's words. */
	const TArray<FName>& GetClassOrder() const { return ClassOrder; }
	bool GetClassWords(FName ClassId, FString& OutName, FString& OutRole, FString& OutDescription, FString& OutWeapon) const;
	bool GetStageSkill(int32 Index, FName& Icon, FString& Label) const;
	void PointAtStageSkill(int32 Index, bool bClick = false);
	int32 GetPlayingStageSkill() const { return StagePlayingSkill; }

	/** The kit's portrait for a race and a sex; none if the kit has no such piece. */
	FName PortraitFor(FName RaceId, bool bFemale) const;

	// ------------------------------------------------------------------ the party (BSUIParty.cpp)

	/** A click on a party frame: the member becomes the target; too far to have a body, the red line says so. */
	void TargetPartyMember(int32 Index);

	/** Ask an AI player into the player's party by name (the chat's /invite); with no name, the target. The answer is a chat line. */
	bool InviteToParty(const FString& Name);

	/** The nearest AI player with a body who is not in the party is asked in (a test). */
	bool InviteNearestToParty();

	// ------------------------------------------------------------------ first-time help (BSUIHelp.cpp)

	/** The settings' tick box: first-time help on or off, kept in the user's settings at once. */
	void SetHelpOn(bool bOn);

	/** One line of help the first time a thing happens, never again for this hero. False if it was shown before, or help is switched off. */
	bool ShowHelp(FName Id, const FString& Text, float Seconds = 9.f);
	bool WasHelpShown(FName Id) const { return HelpSeen.Contains(Id); }
	/** The line that stands now, by what it is about; none for none. */
	FName GetHelpShowing() const;
	bool IsHelpOn() const;
	/** Forget what was shown: every line may come once more (a test, a new hero). */
	void ForgetHelp();
	/** Who stands behind the title: "saved" (the hero under Continue), "new" (the one being made), "down" with no title. */
	FString GetTitleBodyWords() const { return FString(!Model.bTitle ? TEXT("down") : bTitleBodySaved ? TEXT("saved") : TEXT("new")); }

	// ------------------------------------------------------------------ saving (BSUISave.cpp; the frame is UBSSaveSubsystem)

	/** The title's Continue: the saved hero into the world. False if there is none to continue. */
	bool ContinueHero();

	/** Enter the world from the new hero's page: beside a saved hero the first call only asks (true for four seconds), the second replaces him. */
	bool TryEnterWorld();
	bool IsReplaceAsked() const;

	/** The saved hero in a line or two for the title, or why there is none. */
	void GetSavedHeroWords(bool& bOutCanContinue, FString& OutButton, FString& OutLine, FString& OutSecondLine) const;

	// IBSSaveSection: "ui_help", which lines of first-time help this hero has seen (BSUIHelp.cpp). The bag is the inventory's.
	virtual FName GetSaveName() const override { return TEXT("ui_help"); }
	virtual int32 GetSaveVersion() const override { return 1; }
	virtual void WriteSave(FJsonObject& Out) const override;
	virtual void ReadSave(const FJsonObject& In, int32 SavedVersion) override;
	virtual void ResetSave() override;

	/** Leave the game (the menu's last button). */
	void QuitGame();

	void ShowMarket(bool bOpen, const FString& Search = FString());
	bool bMarketOpen = false;
	FString MarketSearch;
	int32 MarketOpening = 0;
	void ToggleBag() { SetWindowOpen(TEXT("bag"), !Model.bBagOpen); }
	void ToggleMap() { SetWindowOpen(TEXT("map"), !Model.bMapOpen); }

	// ---- fast travel (travel-001, BSUITravel.cpp; the rules are UBSTravelSubsystem's)

	/** F at a sign: the big map opens with every destination on it ("Fast travel"); a click on one travels there. */
	void OpenTravelMap(FName SignId);
	/** The map opened at a sign closes (a trip begins, or he walked away). Nothing when the map is not open at a sign. */
	void CloseTravelMap();
	/** A click on a destination of the map opened at a sign: the trip there (refused with a red line when it may not be). */
	bool TravelToMark(const FBSUIMapMark& Mark);
	/** A travel sign's mark (a destination); the map opened at a sign draws these over the rest and a click takes them first. */
	static bool IsTravelMark(const FBSUIMapMark& Mark);
	/** A trip refused: the red line, and the plate of the map of a sign says it too (the line is under the map). */
	void ShowTravelRefusal(const FString& Text);

	/** Closes the window on top; false if none is open. */
	bool CloseTopWindow();

	// ---- the guild ledger's window (BSUIGuild.cpp)
	void SelectGuild(int32 Row);
	/** Sign under the chosen guild's banner. False with the reason in the window's red line. */
	bool JoinGuild();
	/** Found the guild whose name is typed. False with the reason in the red line (3 to 24 letters and spaces; not a guild of the ledger). */
	bool FoundGuild();
	void TypeGuildName(TCHAR Character);
	void EraseGuildName();
	void SetGuildNameFocus(bool bFocus, bool bGiveKeysBack = true);
	/** The hero is in a guild now, by the ledger or an invitation: the quest counts it and an open ledger shows it. */
	void NoteGuildChanged();
	void CloseGuild();
	/** The ledger is open in the quests, the hero lives and stands at it (on its floor). */
	bool IsAtGuildLedger(const class UBSQuestSubsystem* Quests) const;
	/** What is wrong with a new guild's name; empty: nothing. */
	FString GuildNameProblem(const FString& Typed) const;
	/**
	 * Leave the hero's guild. The first click only asks (the button then says what will happen); a second within
	 * UBSQuestSettings::GuildConfirmSeconds leaves: the guild is cleared and saved, the chat says so, and the wait against
	 * hopping begins. A guild he founded closes with him. False while it only asks, or with the reason in the red line.
	 */
	bool LeaveGuild();
	/** Leave the hero's guild for the chosen one, in one confirmed step (asks first, as LeaveGuild does). */
	bool SwitchGuild();
	/** Is a "Leave guild" or "Switch" click waiting for its second (1 leave, 2 switch, 0 none)? */
	int32 GetGuildAsk() const;
	/** Does this person keep the guild book (Yrvane): her window has a button for it. */
	bool OffersGuildBook(FName NpcId) const;
	/** The button of her window: her window closes and the guild book opens where she stands. */
	bool OpenGuildBookFrom(FName NpcId);

	/** The bag the window draws. A stand-in until the combat lane's inventory exists (see BSUIBag.h). */
	FBSUIBag& GetBag() { return Bag; }
	const FBSUIBag& GetBag() const { return Bag; }

	/** Put an item into the bag as loot does: the chat's line, the toast, the red line if the bag is full. */
	void GiveItem(FName ItemId, int32 Count);

	/** The right click on a bag slot: the game's inventory uses, eats or puts on what is there; its answer is the red line. */
	void UseBagSlot(int32 Slot);

	/** A toast that waits its turn behind the one showing (loot that comes in a row); Quality: an item's, for its icon's edge. */
	void QueueToast(const FString& Title, const FString& Line, FName Icon, float Seconds, FName Quality = NAME_None);

	/** Loot's toast, "You receive" (polish-002): a thing received within LootToastJoinSeconds of the loot toast showing, or
	 *  of the last one waiting, joins it as a row of its own, up to LootToastRows rows; else it waits its turn. */
	void QueueLootToast(const FString& Line, FName Icon, FName Quality);

	/** A widget under the pointer offers its tooltip while it is painted; the last offer of a frame is shown. */
	void OfferTooltip(const FBSUITooltip& Tip) const;
	/** The same, standing by a thing (FBSUITooltip::Side and Anchor) whatever the tooltip itself says. */
	void OfferTooltipAt(const FBSUITooltip& Tip, int32 Side, const FBox2f& Anchor) const;

	/** The tooltip to draw now, once the pointer has rested long enough; null for none. */
	const FBSUITooltip* GetTooltip() const;

	/** The title of the tooltip the last frame drew; empty for none (BSUIExpect tooltip). */
	FString GetTooltipShowing() const { return bLastTip ? LastTipTitle : FString(); }
	/** Where the tooltip layer drew the last tooltip, and the picture's size, both in its own pixels (polish-002: the
	 *  test's check that it keeps its margin from the picture's edges). */
	void NoteTooltipDrawn(const FBox2f& Box, const FVector2f& Screen) const { TooltipDrawnBox = Box; TooltipDrawnScreen = Screen; }
	FBox2f GetTooltipDrawnBox() const { return TooltipDrawnBox; }
	FVector2f GetTooltipDrawnScreen() const { return TooltipDrawnScreen; }
	/** How many new looks came onto the stage after waiting for their textures (polish-002); of them, how many with
	 *  their textures in (the others when their time was up); and whether a new look waits hidden now. */
	int32 GetStageNewLooks() const { return StageNewLooks; }
	int32 GetStageNewLooksStreamed() const { return StageNewLooksStreamed; }
	bool IsStageLookWaiting() const { return StageNext.IsValid(); }
	/** The textures a copy of the stage still waits for, with their mips in (for the log). */
	FString DescribeStageCopyWaiting(AActor* Copy) const;
	/** Whether this person's quest window is open now: no bubble over him meanwhile (polish-002). */
	bool IsQuestDialogSpeaker(const AActor* Speaker) const;

	/**
	 * A painter says which of the kit's pieces it drew for a picture that has stand-ins (title_logo, menu_mark; NAME_None:
	 * the name in letters, or no mark); a change is said in the log. GetDrawn: "never" until it was first painted.
	 */
	void NoteDrawn(FName What, FName Piece) const;
	FName GetDrawn(FName What) const;

	/** How many titles with this large line began since the game began, and how many of all began under the loading screen. */
	int32 GetBannerCount(const FString& Name) const { const int32* Found = BannerCounts.Find(Name); return Found ? *Found : 0; }
	int32 GetBannersUnderScreen() const { return BannersUnderScreen; }
	/** How many banners of a place the hero had just left were ended as the loading screen came at once for a far move. */
	int32 GetBannersLeftBehind() const { return BannersLeftBehind; }

	/** How many times the title's page changed since the game began (BSUIExpect titlepagechanges). */
	int32 GetTitlePageChanges() const { return TitlePageChanges; }

	/** The loading screen came at once for a far move nobody announced, to Destination: the destination's own banner
	 *  begun within these seconds is taken back and shown after the screen; a banner of the place he left is ended and
	 *  keeps its count and its wait. */
	void TakeBackPlaceBanner(float WithinSeconds, const FVector& Destination);

	bool BuildSlotTooltip(int32 Index, FBSUITooltip& Out) const;
	/** The tooltip of one of the hero's class skills, by its id: the same text wherever the skill is shown (the action
	 *  bar, the skills window, the trainer's window). False when the hero's class has no such skill. */
	bool BuildSkillTooltip(FName SkillId, FBSUITooltip& Out) const;
	bool BuildItemTooltip(int32 BagSlot, FBSUITooltip& Out) const;
	bool BuildMountTooltip(FBSUITooltip& Out) const;
	/** The glider's icon: its key (the Jump key, while falling) and whether he has one (BSUIKeys.cpp). */
	bool BuildGliderTooltip(FBSUITooltip& Out) const;
	/** The experience bar's: so much of so much to the next level, or the last level (board-001). */
	bool BuildExperienceTooltip(FBSUITooltip& Out) const;
	/** A blessing's of the rune stones (runes-001): what it gives, as his numbers before and with it, and the time left;
	 *  false when his hero has no such blessing now. Its facts are what the tests compare with the game (BSRuneExpect). */
	bool BuildBlessingTooltip(FName Kind, FBSUITooltip& Out) const;

	/** Where the pointer is, in desktop pixels: the mouse, or the place a test put it. */
	FVector2f GetPointerAbsolute() const;

	/** A test's pointer: every hover, tooltip and drag follows it until it is given back. */
	void SetPointerOverride(bool bOn, const FVector2f& Absolute) { bPointerOverride = bOn; PointerOverride = Absolute; }

	// --- BSUIEmotes.cpp: the emote wheel on X and the sword cursor over a foe (point 7)

	/** The wheel is open (X is held). */
	bool IsEmoteWheelOpen() const { return EmoteWheel.bOpen; }
	/** When the wheel last opened: a press on it belongs to that opening only. */
	double GetEmoteWheelOpenedAt() const { return EmoteWheel.OpenedAt; }
	bool OpenEmoteWheel();
	void CloseEmoteWheel(const TCHAR* Why);
	/** The wheel's emotes in order, sector 0 at 12 o'clock. */
	const TArray<FBSEmoteWheelEntry>& GetEmoteWheelEntries() const { return EmoteWheel.Entries; }
	const FBSEmoteWheel& GetEmoteWheel() const { return EmoteWheel; }
	/** The sector under the pointer; INDEX_NONE in the middle, outside the ring or with the wheel shut. */
	int32 GetEmoteWheelHover() const;
	/** The ring's radii in design pixels (BSUISettings, kept inside the picture). */
	void GetEmoteWheelRadii(float& OutInner, float& OutOuter) const;
	/** The wheel's middle (the picture's) in desktop pixels, and the point of a sector's middle (for a test's pointer). */
	FVector2f GetEmoteWheelCentreAbsolute() const;
	bool GetEmoteWheelSectorAbsolute(FName Id, FVector2f& OutAbsolute) const;
	/** A sector chosen (How: "click", "release"): its emote plays and the wheel closes. */
	void ChooseEmoteWheelSector(int32 Index, const TCHAR* How);
	/** The player's hero plays an emote, the chat's /dance and the wheel alike: the chat's line and the AI players'
	 *  answer come with it. False when it is refused (the red line shows). */
	bool PlayPlayerEmote(FName Id);
	/** The name a sector shows for an emote. */
	static FString EmoteDisplayName(FName Id);

	/** The cursor now ("sword", "gauntlet"), what was wanted, and why. */
	const FBSCursorLook& GetCursorLook() const { return CursorLook; }

	/** A name on the map. */
	struct FMapLabel
	{
		FString Text;
		FString Region;
		FVector2f World = FVector2f::ZeroVector;
		float Radius = 0.f;
		/** 2 a region's name, 1 a landmark's in small letters, 0 not written (found by the pointer), 3 written as a
		 *  landmark's only while a quest's open goal is at the place (UBSUISettings::MapNamedGoalPlaces). */
		int32 Rank = 0;
		/** The place's id in the design; none for a region's name. */
		FName Id;
	};
	const TArray<FMapLabel>& GetMapLabels() const { return MapLabels; }

	/** Open the chat's input line, with some text already in it (a slash). */
	void OpenChatInput(const FString& StartText = FString());

	void CloseChatInput();

	/**
	 * What the player typed and sent: plain text goes to the channel in use, a slash command chooses a channel
	 * (/s /z /g /p /w name /r), plays an emote (/wave ...) or answers an invite (/accept, /decline).
	 */
	void SubmitChat(const FString& Typed);

	/** (Online piece M) An emote of the list told in this client's words, by its command word ("wave"): to the one who
	 *  made it ("You wave.", "You wave at Corin."), to the hero he aimed at ("Saelis waves at you."), to the others
	 *  ("Saelis waves."). TargetName, on his own line: whom he aimed at, as his target's frame named them, or empty.
	 *  Empty for a command word this client does not know. */
	FString EmoteLineFor(const FString& Command, bool bOwn, bool bAtYou, const FString& Name, const FString& TargetName) const;

	/**
	 * While a line is typed: "/g " at its start chooses the channel there and then. True if it did, with the
	 * command taken out of the text.
	 */
	bool ConsumeChannelCommand(FString& InOutText);

	/** Show the player's own name over the player's head for this session, whatever the settings say. */
	void SetShowOwnNameplate(bool bShow) { bOwnPlate = bShow; bOwnPlateChosen = true; }

	/** The mount button: get on the default mount, or off. */
	void ToggleMount();

	/**
	 * An action slot is pressed, by its key or by a click (a click uses it on the button's release, so that a drag
	 * never fires it): the slot flashes and what the bar's layout puts there is used, a skill through combat, an item
	 * as a right click in the bag uses it (BSUIActionBar.cpp). Nothing under the title or the spyglass.
	 */
	void PressSlot(int32 Index, bool bByKey);
	/** The key of a place let go (skills-001: in mixed aiming a circle on the ground goes then). */
	void ReleaseSlot(int32 Index);
	/** Gives up a held circle on the ground when the title or a spyglass comes up (each frame). */
	void UpdateHeldKey();
	/**
	 * The game's window gained or lost the keyboard (Slate's application activation). Lost: a circle on the ground held by a
	 * key of the bar is given up, not laid, as its key is let go where the game cannot see it (the judge's read of the
	 * answers, 3 Dec 2026). Public for the test's BSUIAppActive.
	 */
	void HandleAppActive(const bool bActive);

	// ------------------------------------------------------------------ the action bar's layout, the skills window, the sell hold (BSUIActionBar.cpp)

	/** What a place of the bar holds in the layout now (the default layout until the player changes it). */
	FBSUIBarPlace GetBarPlace(int32 Index) const;
	/** Put a skill the hero knows, or an item that can be used, on a place; false with the red line if it will not go. */
	bool PutSkillOnBar(FName SkillId, int32 Index);
	bool PutItemOnBar(FName ItemId, int32 Index);
	/** What may stand on the bar and be used from it: a thing the design has, used from the bag, not worn. A saved
	 *  place whose item no longer is one (gone from the design, or made a thing to wear) shows empty and is not used. */
	bool IsBarItem(FName ItemId) const;
	/** While a cast runs the bar stays as the cast began: nothing is put on it, moved or cleared (true: held). */
	bool IsBarHeldByCast(const TCHAR* What) const;
	/** What the skills window's rows were last made from (UpdateActionBar). */
	uint32 SkillRowsKey = 0;
	/** What lies in a bag slot onto a place of the bar (a drag from the bag). Only usable things go; false with the red line. */
	bool PutBagSlotOnBar(int32 BagSlot, int32 Index);
	/** Move a place onto another: two full places swap. */
	void MoveBarPlace(int32 From, int32 To);
	void ClearBarPlace(int32 Index);
	/** Back to the default layout (each skill in the place its design gives it). */
	void ResetBarLayout();
	/** The place of the bar under a point of the desktop; -1 if the point is not on a place. */
	int32 BarPlaceAtAbsolute(const FVector2f& Absolute) const;
	/** A drag of a place of the bar: begun (not while a cast runs; false then), followed, dropped. */
	bool BeginBarDrag(int32 Index);
	void MoveBarDrag(const FVector2f& Absolute);
	void EndBarDrag(const FVector2f& Absolute);
	void CancelBarDrag();
	/** The layout in a line, for the log and the tests: "1:sk_strike 5:it_minor_mending_draught ...". */
	FString DescribeBarLayout() const;

	/** The skills window (key P). */
	void ToggleSkills() { SetWindowOpen(TEXT("skills"), !Model.bSkillsOpen); }

	/** Open the atlas on a page (0 chronicle, 1 record, 2 standing, 3 trades, 4 talents, 5 the road). A page change while it is open does not play the window again. */
	void OpenAtlas(int32 Page);

	/** The mail window beside the minimap. */
	void SetMailOpen(bool bOpen);

	/** The right button on a bag slot at a trader: pressed (the hold begins; false when no trader's window shows, and
	 *  the press is a plain right click), let go over the same slot or not, or given up. Let go before SellHoldSeconds
	 *  over the same slot sells one piece; held to the end sells the stack once, and the release sells nothing more. */
	bool BeginSellHold(int32 Slot);
	void EndSellHold(bool bOverSameSlot);
	void CancelSellHold();
	bool IsSellHoldActive() const { return SellHold.Slot != INDEX_NONE; }

	/** True once the hero's combat component is found and bound. */
	bool HasCombat() const { return BoundPlayerCombat.IsValid(); }

	/** One step in or out on the minimap. */
	void ZoomMinimap(int32 Steps);

	// ------------------------------------------------------------------ what the widgets and the tests read

	const FBSUIModel& GetModel() const { return Model; }
	FBSUIStyle& GetStyle() const { return *Style; }
	/** The interface's style once it is made and loaded; null before (and on a machine with no interface). */
	const FBSUIStyle* FindStyle() const;
	FBSUIChatModel& GetChat() { return Chat; }
	const UBSUISettings* GetSettings() const { return Settings; }
	bool HasHud() const { return Root.IsValid(); }
	TSharedPtr<SBSHudRoot> GetRoot() const { return Root; }
	APlayerController* GetPlayerController() const;
	/** The player's hero as a character (null if the player has no hero's body). */
	ACharacter* GetHero() const;

	/** The player hero's mount, glide and swim: the bound hero's, found once, or looked up for another body. */
	class UBSMountComponent* GetHeroMount(const AActor* Hero) const;
	class UBSGlideComponent* GetHeroGlide(const AActor* Hero) const;
	class UBSSwimComponent* GetHeroSwim(const AActor* Hero) const;

	/** The world of a point on the zone map picture and back: fractions of the picture, 0 to 1. */
	FVector2f WorldToMapUV(const FVector2f& World, bool bAsHero = true) const;

	/**
	 * The big map's view (task hud-001): the zoom (1 is the whole zone) and the point of the whole picture (0 to 1) at
	 * the middle of the part shown. Everything the map draws, clicks and tests goes through ToShown: a point of the whole
	 * picture (WorldToMapUV) to a share of the picture as it is shown; outside 0 to 1 it is not shown. The minimap does
	 * not use it.
	 */
	struct FMapView
	{
		float Zoom = 1.f;
		FVector2f Centre = FVector2f(0.5f, 0.5f);
		FVector2f ToShown(const FVector2f& UV) const { return (UV - Centre) * Zoom + FVector2f(0.5f, 0.5f); }
		FVector2f ToUV(const FVector2f& Shown) const { return Centre + (Shown - FVector2f(0.5f, 0.5f)) / Zoom; }
	};
	/** The view now: the zoom eased towards the wheel's target, the middle kept inside the picture at every zoom. */
	FMapView GetMapView() const;
	/** WorldToMapUV, then the view: where the open map draws a point of the world, as a share of its picture. */
	FVector2f WorldToMapView(const FVector2f& World, bool bAsHero = true) const;
	/** The wheel over the map: Notches up zoom in towards At (a share of the shown picture), down out. */
	void ZoomMap(float Notches, const FVector2f& At);
	/** A drag over the map: the picture follows the pointer by Moved (shares of the shown picture). */
	void DragMap(const FVector2f& Moved);
	/** Back to the whole zone at once ("Whole map", and whenever the map opens or closes). */
	void ResetMapView();
	/** Zoomed in now, or on the way in: "Whole map" is shown and a drag moves the picture. */
	bool IsMapZoomed() const;
	/** The zoom the wheel asked for (the shown one eases to it). */
	float GetMapZoomTarget() const { return MapZoomTo; }

	/** Where the minimap and the map put the hero: where he stands, or where a test says he stands (BSUIMapAt). */
	FVector2f GetMapHero() const;

	/** Where the minimap draws a mark: its offset from the disc's middle in design pixels and its size (smaller on the rim). False: not drawn. */
	bool GetMinimapMarkOffset(const FBSUIMapMark& Mark, FVector2f& OutOffset, float& OutSize, bool* bOutOnRim = nullptr) const;

	/** The map window's picture: its size in design pixels (win.map's part "map"). */
	FVector2f GetMapPictureSize() const;

	/** The mark nearest a point of the map's picture as shown (design pixels from its top left; zoomed, GetMapView) within Within pixels; INDEX_NONE for none. */
	int32 FindMapMarkAt(const FVector2f& AtPicture, float Within) const;

	/** The note of a quest's mark on the map: the quest's name, the step, the progress. False for a mark of no quest (its own tooltip stays). */
	bool MakeMapNote(const FBSUIMapMark& Mark, FBSUITooltip& OutNote) const;

	/** A click on the map: on a quest's mark its note is pinned there; on the pinned mark again, or anywhere else, it goes. Returns the pinned mark or INDEX_NONE. */
	int32 ClickMap(int32 MarkIndex);
	bool TrackQuest(FName Quest, FName Step = NAME_None, FName Mark = NAME_None);
	void TrackMarker(const FBSUIMapMark& Mark);

	/** The mark whose note is pinned on the open map, or null. */
	const FBSUIMapMark* GetPinnedMapMark() const;

	/** A mark's tooltip on the map: its quests' note (MakeMapNote), else who it is and his trade. Made once for a mark and a
	 *  gathering of the marks (four times a second), so the map's paint builds no string for it. */
	const FBSUITooltip& GetMapTip(const FBSUIMapMark& Mark) const;

	/** The open objectives the marks could not show, one line each ("q_x o2: ... has no place to mark"), for BSUIMarks. */
	const TArray<FString>& GetUnmarkedObjectives() const { return UnmarkedObjectives; }

	/** Called by the root widget every frame with the scale it uses. */
	void ReportScale(float Scale, const FVector2f& ViewportSize, const FVector2f& DesignSize);

	/** Write the HUD's state to LogBrokenSky: scale, every group's rectangle, overlaps, pieces, fonts, units, chat. */
	void LogState() const;

	/** Read the kit again; bPretendMissing draws as if no picture and no font were there. */
	void ReloadStyle(bool bPretendMissing);

	/** A test: draw the minimap (its picture, dots and marks) and the map's arrow as if the hero stood this far (centimetres) from where he stands. */
	void SetDebugMapOffset(const FVector2f& Offset) { DebugMapOffset = Offset; }

	/** Test overrides: the player's health and resource as fractions, -1 gives them back to the game. */
	void SetDebugVitals(float HealthFraction, float ResourceFraction);

	/** Find a unit by name among the name plates of this frame (tests); "nearest" takes the nearest. */
	AActor* FindUnitByName(const FString& Name) const;
	const FBSUIPlate* FindPlateByName(const FString& Name, bool bIncludeHero) const;

	/** The channel names and emote commands the input line knows (for the report). */
	int32 GetEmoteCount() const { return Emotes.Num(); }

private:
	/** NoteTrackerDrawn's numbers. */
	FIntVector TrackerDrawn = FIntVector(-1, -1, -1);
	struct FPlace
	{
		FName Id;
		FString Name;
		FName Region;
		FVector2f Centre = FVector2f::ZeroVector;
		float Radius = 0.f;
	};

	struct FEmote
	{
		FString You;
		FString YouAt;
		/** What the others are told (online piece M): "{name} waves.", and the hero aimed at "{name} waves at you." */
		FString Other;
		FString OtherAtYou;
		FName Animation;
	};

	bool ShouldHaveHud() const;
	void CreateHud();
	void DestroyHud();
	void BindInput(APlayerController* Controller);
	void LoadDesignData();
	void EnsureIdentity(ACharacter* Hero);
	void UpdateHero(ACharacter* Hero);
	void UpdatePlace();
	void UpdatePlates(ACharacter* Hero);
	/** Is each plate's head hidden from the camera by the world? The plates take turns; the answer moves Sight. */
	void UpdatePlateSight(ACharacter* Hero);
	void UpdateDots();
	void UpdateInvites();
	void ExpireTransient();
	void GatherPlaces(TArray<FPlace>& Out) const;

	/**
	 * The one rule for what a point is in (the place's banner, the loading screen's plate and the HUD's region line;
	 * the reviewer's read of wave 1 found the plate and the HUD choosing a nested place's region by two rules): the
	 * smallest place that holds it, the smallest of those big enough for a banner (it names the place), the nearest
	 * place (outside them all), and the region: the banner's place's, else the smallest's, else the nearest's.
	 */
	struct FPlacesAt
	{
		const FPlace* Smallest = nullptr;
		const FPlace* BannerWorthy = nullptr;
		const FPlace* Nearest = nullptr;
		FName Region;
	};
	FPlacesAt FindPlacesAt(const TArray<FPlace>& Places, const FVector2f& Point) const;
	FString RegionDisplayName(FName Region) const;
	FString ClassDisplayName(FName ClassId) const;
	void OnActorSpawned(AActor* Actor);
	void AddLocalError(const FString& Text);
	/** The chat's /wave and the wheel's choice: the hero plays it (RequestPlayerEmote), then the chat's line and the AI
	 *  players' answer. False when it was refused. */
	bool RunEmote(const FEmote& Emote, FName Command);
	/** BSUIEmotes.cpp: the player's hero's emote component is asked; false when it refuses (its red line shows). */
	bool RequestPlayerEmote(FName Id);

	UFUNCTION()
	void HandleChatMessage(const FBSChatMessage& Message);

	UFUNCTION()
	void HandleInvite(int32 AIPlayerId, const FString& Text);

	UFUNCTION()
	void HandleMountState(EBSMountState NewState, FName MountId);

	void OnKeyChat();
	void OnKeySlash();
	void OnKeyEscape();
	void OnKeyBag();
	void OnKeyMap();
	void OnKeyCharacter();
	void OnKeyLog();
	void OnKeyEmoteWheel();
	void OnKeyEmoteWheelUp();

	// --- BSUIEmotes.cpp
	void BuildEmoteWheel();
	/** Each frame: the wheel shuts where it may not be open, a refused emote's red line, and the cursor. */
	void UpdateEmotes();
	void UpdateCursor();
	/** The sword's hardware cursor beside the gauntlet (ApplyCursor asks it). */
	void ApplySwordCursor(class UGameViewportClient* Viewport);
	/** Over a living unit the hero may attack under the pointer (and its name, and why not). */
	bool IsFoeUnderPointer(FString& OutWhy) const;
	/** The test itself, for a pixel of the picture: the click's own rule (SelectAtScreen's ray among pawns, then the near
	 *  miss on the screen), within CursorHoverRange of the camera. */
	bool IsFoeAt(const FVector2f& Pixel, const APlayerController* Controller, const UBSCombatSubsystem* Combat, const UBSCombatComponent* Player, FString& OutWhy) const;
	FBSEmoteWheel EmoteWheel;
	FBSCursorLook CursorLook;
	/** IsFoeUnderPointer's last answer, kept a tenth of a second while the pointer stays on the same pixel. */
	mutable double FoeAskedAt = -1000.0;
	mutable FVector2f FoeAskedPixel = FVector2f(-1.f, -1.f);
	mutable bool bFoeLast = false;
	mutable FString FoeWhyLast;

	// --- BSUIQuests.cpp: the interface's side of quests (Source/BrokenSky/Quests)
	void UpdateQuests();
	void LogQuestState() const;
	UFUNCTION()
	void HandleQuestAccepted(FName QuestId);
	UFUNCTION()
	void HandleQuestObjective(FName QuestId, FName ObjectiveId, int32 Count, int32 Needed);
	UFUNCTION()
	void HandleQuestCompleted(FName QuestId);
	double LastObjectiveSound = -1000.0;
	void GatherQuestMarks(const class UBSQuestSubsystem* Quests);
	/** Every person's service (BSUIServices.cpp): made again with the marks, read by the plates and the windows. */
	void GatherServices();
	/** A service's marker over the head, or its glyph in the name line under a quest's marker, and its line under the title. */
	void AddServiceToPlate(FName PersonId, FBSUIPlate& Plate) const;
	TMap<FName, FBSUIService> Services;
	/** What is in reach of the F key and of a right click: the prompt by the action bar, the hint at the pointer. */
	void GatherReach(const class UBSQuestSubsystem* Quests);
	/** The rune stones the player has found, as marks of the map (runes-001; BSUIRunes.cpp). */
	void GatherRuneMarks();
	/** The fast travel signs as marks of the map: the ones he has reached; on the map opened at a sign every one, those he
	 *  has not reached faded. The map opened at a sign closes when he walks away from it (travel-001; BSUITravel.cpp). */
	void GatherTravelMarks();
	void OfferReachHint();
	struct FReachable
	{
		FVector World = FVector::ZeroVector;
		FString Name;
		bool bPerson = false;
		/** What a right click does there: "Right click to trade". */
		FString Hint;
	};
	TArray<FReachable> Reachables;
	double MarksGatheredAt = -1000.0;
	/** What F does now, as GatherReach chose it: 0 nothing, 1 a person, 2 a thing of a quest, 3 a seat, 4 a rune stone,
	 *  5 a fast travel sign. */
	int32 ChoiceKind = 0;
	FName ChoiceId;
	int32 ChoicePoint = 0;
	/** While the key is pressed: what the prompt named, which GatherReach then puts before everything in reach. */
	int32 KeepKind = 0;
	FName KeepId;
	int32 KeepPoint = 0;
	/** A thing of a quest chosen with a left click: F uses it while it is in reach. A target chosen afterwards, a
	 *  click on nothing or Escape forgets it. */
	FName ChosenThing;
	int32 ChosenPoint = 0;
	/** A click waiting to be judged in the next frame (NoteWorldClick). */
	bool bClickPending = false;
	uint64 ClickFrame = 0;
	/** How long the target has been hidden by the world or out of the plates' reach (a friendly one is let go). */
	double TargetLostSince = -1.0;
	/** The click that chose nobody; a friendly target that is far away or was not seen for some seconds. */
	void UpdateTargetKeeping();
	FBSUIPlateWatch PlateWatch;

	/**
	 * The stance a body's plate hangs over (UBSUISettings::NameplateOverHead, NameplateStanceBand): how high the
	 * body's top stood over the actor's own place when it last settled, what it has been since it left that, and the
	 * glide to a new stance.
	 */
	struct FPlateStance
	{
		double Over = 0.0;
		double Seen = -1000.0;
		double AwaySince = -1.0;
		double AwaySum = 0.0;
		int32 AwayCount = 0;
		double From = 0.0;
		double To = 0.0;
		double MoveStart = -1.0;
	};
	TMap<uint32, FPlateStance> PlateStances;
	/** Every plate of a body hangs one height over that body's top (task hud-001). */
	void HangPlatesOverHeads();
	void UpdatePlateWatch();
	/** The game's own mouse cursor in place of the system's pointer, wherever a pointer shows (the title, the New Hero
	 *  stage, the game): the settings' pictures as a hardware cursor. Asked once for each level; the engine keeps it. */
	void ApplyCursor();
	TWeakObjectPtr<class UBSQuestSubsystem> BoundQuests;
	void UpdateEscapeKey();
	void UpdateGuild(const class UBSQuestSubsystem* Quests);
	/** The secret demon's windows (demon-001, BSUIDemon.cpp). */
	void UpdateDemon();
	void FillGuildRows();
	void AfterGuildJoined(const FString& Line);
	/** The guild book shows the hero's guild anew after a leave (nothing is counted for a quest). */
	void AfterGuildLeft(const FString& Line);
	/** Online: the request has gone to the server, which signs; the book is tidied and waits for its answer. */
	bool AfterGuildAsked();
	/** A recruiter's invitation answered yes (/accept, "yes"): true if the guild book's rules refuse it now (no guild
	 *  quest taken yet, or the wait after a leave), with the reason said in the chat. The invitation lapses as usual. */
	bool GuildInviteRefused();

	// --- BSUICombat.cpp: the bridge to combat (Source/BrokenSky/Combat)
	void BindCombat();
	void UnbindCombat();
	void UpdateFromCombat();
	void AddCombatPlates(const FVector& Origin, float Reach, const AActor* Target);
	bool ReadCombatUnit(const AActor* Unit, const UBSCombatComponent* Combat, FBSUIUnitState& OutState) const;
	EBSUnitRelation RelationOf(const UBSCombatComponent* Unit) const;
	FString SkillNameOf(const UBSCombatComponent* User, FName SkillId) const;
	FString ItemName(FName ItemId) const;
	void LogCombatState() const;
	void LogWindowState() const;

	UFUNCTION()
	void HandleCombatTargetChanged(UBSCombatComponent* Unit, UBSCombatComponent* NewTarget);

	UFUNCTION()
	void HandleCastStarted(UBSCombatComponent* Unit, FName SkillId, float Seconds);

	UFUNCTION()
	void HandleCastEnded(UBSCombatComponent* Unit, FName SkillId, bool bCompleted);

	UFUNCTION()
	void HandleDamage(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId, bool bKilled);

	UFUNCTION()
	void HandleHeal(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId);

	UFUNCTION()
	void HandleUnitDied(UBSCombatComponent* Unit, UBSCombatComponent* Killer);

	UFUNCTION()
	void HandleUnitRevived(UBSCombatComponent* Unit);

	UFUNCTION()
	void HandleExperience(UBSCombatComponent* Unit, int32 Amount, int32 Experience, int32 Level);

	UFUNCTION()
	void HandleLoot(UBSCombatComponent* Unit, FName ItemId, int32 Count);

	// The game's inventory (the combat lane's, agents/reports/INVENTORY.md): the bag here mirrors it (BSUIWindows.cpp).
	void BindInventory();

	UFUNCTION()
	void HandleBagChanged();

	UFUNCTION()
	void HandleBagMoney(int32 Silver, int32 Change);

	UFUNCTION()
	void HandleBagItemAdded(FName ItemId, int32 Count, int32 Slot, EBSItemWhy Why);

	UFUNCTION()
	void HandleBagFull(FName ItemId, int32 Waiting);

	UFUNCTION()
	void HandleSkillRefused(UBSCombatComponent* Unit, FName SkillId, EBSSkillResult Reason);

	// --- BSUITrade.cpp: a vendor's and a trainer's window, opened by talking to the person
	void UpdateTrade();
	void LogTradeState() const;

	UFUNCTION()
	void HandleTalkStarted(FName NpcId, ABSNpcCharacter* Npc);

	UFUNCTION()
	void HandleTraded(FName NpcId, FName ItemId, int32 Count, int32 Silver, bool bBought);

	UFUNCTION()
	void HandleChoiceUndone(FName NpcId, int32 Silver);

	UFUNCTION()
	void HandleSkillLearned(UBSCombatComponent* Unit, FName SkillId, int32 Slot);

	TWeakObjectPtr<UBSNpcSubsystem> BoundPeople;
	TWeakObjectPtr<UBSItemSubsystem> BoundItems;
	TWeakObjectPtr<UBSCombatComponent> BoundLearner;
	/** A talk began with someone who sells or teaches: his trade opens in the next frame, unless the talk was quest business. */
	FName ShopWanted;
	uint64 ShopWantedFrame = 0;
	/** The frame in which a quest last counted an objective: a greeting that counts is quest business and opens no trade. */
	uint64 ObjectiveFrame = 0;
	/** Whose quest talk the open quest window is. */
	FName DialogNpc;
	/** The bag came up with the vendor's window and goes down with it. */
	bool bShopOpenedBag = false;
	/** A sale asked for once (a thing that does not stack): the slot, the item and when. */
	int32 SellAskedSlot = INDEX_NONE;
	FName SellAskedItem;
	double SellAskedAt = -1000.0;
	double LastPurchaseReact = -1000.0;
	/** How many skills waited for a trainer on the last frame: a rise is news. */
	int32 LastTeachable = 0;

	// --- BSUIActionBar.cpp: the action bar's layout and its save, the skills window, the sell hold
	friend class FBSUIBarSaveSection;
	/** Fill the bar's places from the layout, every frame (UpdateFromCombat). */
	void UpdateActionBar(UBSCombatComponent* Player);
	/** The layout a new hero has: each skill of the class in the place its design gives it. */
	void GetDefaultBarLayout(const UBSCombatComponent* Player, FBSUIBarPlace* Out) const;
	void GetDefaultBarLayout(const TArray<FBSSkillView>& Views, FBSUIBarPlace* Out) const;
	/** The player changed the layout: from now on it is his own (the default is copied first), and it is saved. */
	void MakeBarCustom();
	void NoteBarChanged(const TCHAR* Why);
	/** Use the item a place holds as a right click in the bag does; the answer is the red line. */
	void UseBarItem(FName ItemId);
	void UpdateSellHold();
	/** The place whose key holds a circle on the ground in mixed aiming (INDEX_NONE: none), and that skill's slot as it was pressed. */
	int32 HeldBarPlace = INDEX_NONE;
	int32 HeldBarSkillSlot = 0;
	FDelegateHandle AppActiveHandle;
	void RegisterBarSave();
	void UnregisterBarSave();
	void OnKeySkills();
	TSharedPtr<FBSUIBarSaveSection> BarSave;
	/** The layout: twelve places. Until bBarCustom it follows the default every frame. */
	FBSUIBarPlace BarPlaces[12];
	bool bBarCustom = false;
	/** The skills the hero knew on the last frame: one that comes is put on the bar. */
	TSet<FName> BarKnownSkills;
	bool bBarKnownSeen = false;
	/** The hold of the right button on a bag slot at a trader. */
	struct FSellHold
	{
		int32 Slot = INDEX_NONE;
		FName ItemId;
		/** FPlatformTime::Seconds() at the press: a live clock, not the last frame's (a hitch neither shortens nor
		 *  lengthens the hold). */
		double Start = 0.0;
		/** The stack was sold at the hold's end: the release does nothing more. */
		bool bDone = false;
	};
	FSellHold SellHold;
	/** The hold's ring, 0 to 1 by the live clock; 0 for a slot with no ring (one piece, or nothing the trader buys).
	 *  The tick and the release ask the same question, so they cannot disagree on whether the hold was full. */
	float SellHoldShareNow(int32& OutCount) const;

	TSharedPtr<FBSUIStyle> Style;
	TSharedPtr<SBSHudRoot> Root;
	FBSUIModel Model;
	FBSUIChatModel Chat;

	UPROPERTY(Transient)
	TObjectPtr<UInputComponent> InputComponent;

	UPROPERTY(Transient)
	TObjectPtr<const UBSUISettings> Settings;

	TWeakObjectPtr<APlayerController> BoundController;
	TWeakObjectPtr<ACharacter> BoundHero;
	TWeakObjectPtr<class UBSMountComponent> BoundMount;
	TWeakObjectPtr<class UBSGlideComponent> BoundGlide;
	TWeakObjectPtr<class UBSSwimComponent> BoundSwim;
	TWeakObjectPtr<UBSChatSubsystem> BoundChat;
	TWeakObjectPtr<UBSAIPlayerSubsystem> BoundAI;
	TWeakObjectPtr<UBSCombatSubsystem> BoundCombat;
	TWeakObjectPtr<UBSCombatComponent> BoundPlayerCombat;
	TWeakObjectPtr<AActor> TargetActor;
	/** An actor that implements IBSNameplateUnit, found as it spawns, with its interface found once then: the interface
	 *  is read only while the actor is alive, so the plates ask no unit for its class each frame. */
	struct FPlateUnit
	{
		TWeakObjectPtr<AActor> Actor;
		const IBSNameplateUnit* Plated = nullptr;
	};
	TArray<FPlateUnit> Units;
	FDelegateHandle SpawnHandle;

	TSet<FName> HiddenParts;
	TArray<FPlace> DesignPlaces;
	TMap<FName, FString> RegionNames;
	TMap<FName, FString> ClassNames;
	/** A class of the design as the character window tells it. */
	struct FClassInfo
	{
		FString Role;
		FString Weapon;
		FString Armour;
		FString Description;
	};
	TMap<FName, FClassInfo> ClassInfo;
	TArray<FName> ClassOrder;
	void DecideTitleAtStart();
	void UpdateSave();
	void LogSaveState() const;
	double ReplaceAskedAt = -1000.0;
	void LogTitleState() const;
	void UpdateTitleBody();
	void StartAccountTitle();
	void ClearTitleSecrets();
	void AccountPage(EBSAccountPage Page);
	void CallAccount(EBSAccountCall Call);
	void AccountReply(EBSAccountCall Call, const struct FBSNetAnswer& Answer);
	uint64 AccountRequest = 0;
	bool bCheckedLaunchTerms = false;
	void UpdateParty();
	void LogPartyState() const;
	/** The mount the hero chose at the paddock, as the last frame knew it: the first one brings a line of help. */
	FName LastChosenMount;
	/** The demon's window last shown was the reward's choice (demon-001). */
	bool bDemonChoiceShown = false;
	/** bPutBack: the four places as StageSavedLook holds them, any piece or none (UBSInventoryComponent::PutBackWorn);
	 *  otherwise the rows' basic pieces (WearStartChoice). */
	void ApplyTitleBody(const FBSUIHeroChoice& Choice, bool bPutBack = false);
	bool bTitleBodySaved = false;
	/** What the saved hero wore in the four armour places when the hero being made first stood in his body on the
	 *  title: put back when the title's own page shows him again (Back). Empty while the title is down. */
	TArray<FName> StageSavedLook;
	/** On the title of the game's start, what the saved hero's file says he wears in the four armour places (read once
	 *  while the title is up; empty for a save from before the swap). Put back whenever the stage differs from it: the
	 *  hero's inventory is set up after the title first shows him, with his class's set. */
	TArray<FName> StageFileLook;
	bool bStageFileRead = false;
	/** The new hero's page as a stage (BSUITitle.cpp): the body turns to the camera, the camera comes closer, and
	 *  whoever stands between them is not drawn for this player. All of it is given back when the page is left. */
	void UpdateTitleStage();
	bool IsBetweenCameraAndHero(const AActor* Actor, const FVector& CameraAt, const FVector& HeroAt) const;
	bool bTitleStage = false;
	TArray<TWeakObjectPtr<AActor>> StageHidden;
	float StageFacingBefore = 0.f;
	float StagePitchBefore = 0.f;
	bool bStagePitchReturns = false;
	/** The title's own view (BSUITitle.cpp, build 3.1): a camera of its own over the zone's best view (the Long Look's
	 *  rim), drifting slowly behind the login; and the stage for the hero list and the new hero: a copy of the hero's
	 *  body (its meshes only: no collision, no controller, nothing of it is saved) standing on the rim, the camera
	 *  framing it. The hero himself is never moved; the view goes back to him when the title goes down. */
	void UpdateTitleView(float DeltaSeconds);
	void EndTitleView();
	bool FindTitlePlaces();
	void RefreshStageDouble();
	void DestroyStageDouble();
	void HoldStageLeaders(bool bHold);
	void SpawnStageSet();
	void DestroyStageSet();
	TArray<TWeakObjectPtr<AActor>> StageSetActors;
	/** Fires of the set (an effects row at a place, played again and again while the stage stands). */
	TArray<FVector> StageFires;
	TArray<FName> StageFireRows;
	double StageFireNext = 0.0;
	/** How high the dais (when there is one) lifts him. */
	float StageRaise = 0.f;
	TWeakObjectPtr<AActor> TitleCamera;
	TWeakObjectPtr<AActor> StageDouble;
	/** Real piece and its copy for each socket fit on the visible and waiting bodies. */
	TArray<TPair<TWeakObjectPtr<class UMeshComponent>, TWeakObjectPtr<class UMeshComponent>>> StageGear;
	// Only the visible double borrows a pose. An action on the stage never goes to combat.
	void TickStageSkill();
	void StopStageSkill();
	void DrawStageGear(class USkeletalMeshComponent* Body, bool bDraw);
	TWeakObjectPtr<class USkeletalMeshComponent> StageSkillBody;
	TWeakObjectPtr<class UNiagaraComponent> StageSkillEffect;
	int32 StagePointedSkill = INDEX_NONE;
	int32 StagePlayingSkill = INDEX_NONE;
	double StagePlayAt = 0.0;
	double StageStopAt = 0.0;
	bool bStageSkillClick = false;
	TArray<TWeakObjectPtr<UObject>> StageLeaders;
	TArray<uint8> StageLeaderBefore;
	uint32 StageLook = 0;
	/** A new copy for a new look (a race, a sex, a class chosen), hidden until its textures have streamed in, while the
	 *  old one stays on the stage (polish-002: the new clothes were blotchy for a third of a second); its look, and since when. */
	TWeakObjectPtr<AActor> StageNext;
	uint32 StageNextLook = 0;
	double StageNextAt = -1000.0;
	/** The look (by its StageNextAt) whose waiting textures were named in the log. */
	double StageNextNamed = -1.0;
	/** How many new looks came in that way (BSUIExpect stagelooks), and how many with their textures in (stagestreamed). */
	int32 StageNewLooks = 0;
	int32 StageNewLooksStreamed = 0;
	mutable FBox2f TooltipDrawnBox = FBox2f(FVector2f::ZeroVector, FVector2f::ZeroVector);
	mutable FVector2f TooltipDrawnScreen = FVector2f::ZeroVector;
	/** Makes a copy of the hero's body and what hangs from it, standing on the stage (RefreshStageDouble). */
	AActor* SpawnStageCopy(class ACharacter* Hero, TArray<class UMeshComponent*>& Parts, int32& OutBodies, int32& OutPieces);
	/** Takes a copy away; its followers leave their leaders first. */
	void DestroyStageCopy(AActor* Copy);
	/** Every texture a copy's materials use is in at its full size (VirtualTextured counts those the streamer does not
	 *  report on); Waiting counts those still coming. */
	static bool IsStageCopyStreamed(AActor* Copy, int32& OutWaiting, int32& OutTextures, int32& OutVirtual);
	float StageYaw = 0.f;
	bool bStageDragging = false;
	float StageDragX = 0.f;
	double StageDragEnded = -1000.0;
	/** Until then he turns to face the camera (a page opened, a race or a class chosen: the new look is seen from the front). */
	double StageFrontUntil = -1000.0;
	bool bTitleSunSet = false;
	/** 0 not looked for yet, 1 found, -1 this level has no ground there (a test level): the title stays over the hero as before. */
	int32 TitlePlacesFound = 0;
	FVector VistaGround = FVector::ZeroVector;
	FVector StageGround = FVector::ZeroVector;
	FVector StageCameraGround = FVector::ZeroVector;
	double TitleViewClock = 0.0;

	// --- hero-screen-001: the stage's backdrop, its own light and lens, and the sets shown on the new hero
	/** The race's backdrop (UBSUISettings::StageBackdrops) behind the stage, laid out for the camera at rest: its layers
	 *  and the dark wall behind them on one actor; made again when the race changes. */
	void SpawnStageBackdrop(FName Race, const FVector& CameraRest, const FRotator& CameraLook, float FieldOfView, float Aspect);
	void DestroyStageBackdrop();
	/** The stage's own lens: manual exposure, bloom and vignette on the title camera (the zone's sky changes nothing).
	 *  What the lens had before the stage's first frame is kept and given back when the stage goes (bStage false). */
	void ApplyStageLens(class UCameraComponent* Lens, bool bStage);
	TSharedPtr<struct FPostProcessSettings> StageLensBefore;
	float StageLensWeightBefore = 0.f;
	TWeakObjectPtr<class UCameraComponent> StageLensOf;
	/** The picture's shape the backdrop was laid out for (0: none laid out): made again when the window's shape changes. */
	float StageBackdropAspect = 0.f;
	bool bStageBackdropRaised = false;
	/** Whether the backdrop must be laid out (again): none yet, another race, or the window's shape changed. */
	bool IsStageBackdropDue(FName Race, float Aspect) const;
	/** The stage's own lights round his feet (key, two rims, a fill), on lighting channel 1 only, as the dais and his copy. */
	void SpawnStageLights(class UWorld* World, const FVector& Feet);
	/** Where the camera rests and how it looks, for the stage as it stands now. */
	void GetStageCameraRest(FVector& OutAt, FRotator& OutLook, FVector& OutAim) const;
	const struct FBSStageBackdrop* FindStageBackdrop(FName Race) const;
	/** The newest backdrop (hidden while StageBackdropGoing still shows), the race it was asked for, and its row's race. */
	TWeakObjectPtr<AActor> StageBackdrop;
	FName StageBackdropRace;
	FName StageBackdropRow;
	/** The backdrop that shows while the newest one's pictures come in, and when the newest was made (Model.Now). */
	TWeakObjectPtr<AActor> StageBackdropGoing;
	double StageBackdropAt = 0.0;
	/** The row of the backdrop that shows: the lens and the lights take its race. */
	FName StageBackdropShownRow;
	/** Each frame of the stage: the newest backdrop takes the old one's place once its pictures and his new look are in. */
	void UpdateStageBackdropComing();
	/** Whether a new backdrop waits hidden for its pictures, within its time: his new look waits for it too. */
	bool IsStageBackdropComing() const;
	/** Whether a plane of this backdrop still waits for its shaders (the engine draws it with a stand-in meanwhile). */
	static bool IsStageBackdropCompiling(AActor* Backdrop);
	/** The lights (and, through StageBackdropShownRow, the lens) take the newest backdrop's race. */
	void ShowStageBackdropRow();
	// --- hero-screen-002: the mouse parallax
	/** Each frame of the stage: the backdrop's layers slide against the pointer, eased, only after the mouse moved (the
	 *  material's Pointer on each backdrop that is up). */
	void UpdateStageParallax(float DeltaSeconds);
	/** Where the layers are going (the pointer's place, -1 to 1 from the frame's centre) and where they are now. */
	FVector2f StageParallaxAim = FVector2f::ZeroVector;
	FVector2f StageParallaxNow = FVector2f::ZeroVector;
	/** Where the pointer was when the layers last took a new aim (the screen's own pixels); none until it is first seen on
	 *  a visit. Moves smaller than half a pixel add up against it until they count. */
	TOptional<FVector2f> StageParallaxPointer;
	/** The view's post-process materials before the stage switched them off (ApplyStageLens); none while it has not. */
	TOptional<bool> StagePostMaterialsBefore;
	/** How many of the newest backdrop's layers have their pictures bound (DescribeStageStudio). */
	int32 StageBackdropLayersBound = 0;
	/** At the login: every backdrop's pictures are loaded without waiting (held by the handle until the title goes), and
	 *  the race the hero list opens on is held at full size, asked again every 10 s, so the stage's first backdrop draws
	 *  at once. */
	void PrestreamStageBackdrops();
	TSharedPtr<FStreamableHandle> StageBackdropLoad;
	FName StageBackdropHeldRace;
	double StageBackdropHeldAt = 0.0;
	/** The stage's first frames after the login: the picture is held black until its dais and backdrop have been drawn
	 *  (the engine draws a new piece only when its shaders are ready), then comes up; at most 1.5 s. Once a visit. */
	void UpdateStageOpening(class APlayerController* Controller);
	/** The login or the world: a fade still held is taken off, and the next stage opens the same way. */
	void EndStageOpening(class APlayerController* Controller);
	double StageOpenSince = -1.0;
	double StageOpenFadeUntil = 0.0;
	bool bStageOpened = false;
	/** The stage's lights (key, rims, fill): their colours follow the race's backdrop. */
	TArray<TWeakObjectPtr<class ULocalLightComponent>> StageLights;
	/** The set shown on the new hero's page (an index into StageShowcases), and whether the body wears it now. */
	int32 StageShowcase = 0;
	bool bStageShowcaseWorn = false;
	/** The body that wears the set (it is given back its own bag's look, whatever pawn the player has by then). */
	TWeakObjectPtr<class ACharacter> StageShowcaseWearer;
	/** The list for the set and class last asked for (made again only when either changes), the list last put on, what
	 *  the body showed right after (each place's item and the two hands), and what the log last said of it. */
	TArray<FName> StageShowcaseWanted;
	int32 StageShowcaseWantedSet = INDEX_NONE;
	FName StageShowcaseWantedClass;
	TArray<FName> StageShowcaseIds;
	TArray<FName> StageShowcaseBody;
	TArray<FName> StageShowcaseBodyNow;
	TArray<FName> StageShowcaseLogged;
	/** Keeps the body in the shown set while the new hero's page is up: put on again when his race, sex or class or
	 *  the bag changes what he wears (cheap: the worn places and the hands are compared each frame, no text made). */
	void UpdateStageShowcase(class ACharacter* Hero);
	/** The sets on show's textures (and their arms') are kept at full size while the new hero's page is up, so a step
	 *  of the set shows at once: their materials and meshes are asked for once a visit without waiting, a second after
	 *  the page opens (the stage's own loads first), held by the handle until the page is left, and their textures
	 *  (each once) asked for again every 10 s of the machine's clock (each ask holds them for 15 s). */
	void PrestreamStageShowcases();
	/** Every way off the page: the load is called off or let go and the list emptied, so the next visit asks at once. */
	void EndStageShowcasePrestream();
	TSharedPtr<FStreamableHandle> StageShowcasePrestreamLoad;
	TArray<TWeakObjectPtr<class UTexture2D>> StageShowcasePrestreamTextures;
	/** The stage's copy whose own textures were last held at full size (asked again when another copy stands there). */
	TWeakObjectPtr<AActor> StageShowcaseHeldBody;
	double StageShowcasePrestreamAt = 0.0;
	double StageShowcasePageSince = 0.0;
	bool bStageShowcasePrestreamAsked = false;
	bool bStageShowcasePrestreamSaid = false;
	/** The portrait last rested on (HintStageBody), when its body is asked for again, and its mesh's load if it was not in. */
	FName StageHintBody;
	double StageHintAt = 0.0;
	TSharedPtr<FStreamableHandle> StageHintLoad;
	/** The textures the last portrait's body holds at full size (let go when another portrait is rested on). */
	TArray<TWeakObjectPtr<class UTexture2D>> StageHintTextures;
	/** Holds a body's own textures (its mesh's materials') at full size for 15 s; returns how many it held. */
	int32 HoldStageHintBody(const class USkeletalMesh* Body, const FName Key);
	/** The last portrait's load is called off and its textures let go, but for those the stage's bodies wear. */
	void ReleaseStageHint();
	/** The body that wore the set shows its own bag again (the page is left, the world entered): the set gave him
	 *  nothing. A body with no bag is shown bare; a body that is gone needs nothing. */
	void PutStageShowcaseAway();

public:
	/** The new hero's page: the pointer rests on the portrait of this race and sex (SBSTitleLayer). Its body's textures
	 *  are asked for at full size before the click, so the stage's new look, which waits for them, comes in sooner. */
	void HintStageBody(FName RaceId, bool bFemale);
	/** The new hero's page: the set shown on him steps to the one before (-1) or the next (+1), round. */
	void StepStageShowcase(int32 Step);
	/** The shown set's words for the page: its name, its number and how many there are; its chest piece for the icon.
	 *  False when no set is shown (the settings have none). */
	bool GetStageShowcaseWords(FString& OutName, int32& OutNumber, int32& OutCount, FName& OutChest) const;
	/** For tests: the set shown now (its key) and whether the body wears it. */
	FName GetStageShowcaseSet() const;
	bool IsStageShowcaseWorn() const { return bStageShowcaseWorn; }
	/** For tests: the race whose backdrop stands behind the stage now (none: no backdrop). */
	FName GetStageBackdropRace() const { return StageBackdrop.IsValid() ? StageBackdropRace : NAME_None; }
	/** For tests and tuning (BSUIStage): the stage's set, lights and backdrop are made again from the settings. */
	void RebuildStage();
	/** For tests (BSUIBackdropBrightness): the backdrop's planes drawn at this brightness now, nothing made again. How
	 *  many planes took it. */
	int32 SetStageBackdropBrightness(float Brightness);
	/** For the log: the backdrop's layers, the lights, the lens and the shown set, in one line. */
	FString DescribeStageStudio() const;
private:

	// --- a level's banner waits for a person's window
	struct FWaitingBanner
	{
		FString Sub;
		FString Name;
		bool bSet = false;
	};
	FWaitingBanner HeldLevelBanner;
	double PersonWindowSeenAt = -1000.0;
	// --- a banner that is held (HoldBanner) keeps the banner's place: another waits for it
	FString BannerHeld;
	uint64 BannerHeldFrame = 0;
	FWaitingBanner BannerAfterHold;
	bool IsBannerHeld() const;
	void ShowLevelBanner(int32 Level);
	void UpdateBanner();
	void UpdateToastPlace();

	// --- BSUIKeys.cpp: the player's keys as the interface shows them (controls-001)
	void UpdateKeyLabels();
public:
	/** An action's first key as the interface writes it, in English (the painter looks it up); bShort for an icon's corner. "" for none. */
	FString KeyLabel(EBSKey Key, bool bShort = false) const;
private:

	// --- BSUIHelp.cpp: first-time help, the prompt of a hero in the air
	void UpdateAir(ACharacter* Hero);
	void UpdateHelp();
	void LogHelpState() const;
	struct FQueuedHelp
	{
		FName Id;
		FString Text;
		float Seconds = 9.f;
	};
	TArray<FQueuedHelp> HelpQueue;
	TArray<FName> HelpSeen;
	bool bWasGliding = false;
	double GlideClosedAt = -1000.0;
	bool bTitleDecided = false;
	TMap<FString, FEmote> Emotes;
	FBSUIBag Bag;
	TWeakObjectPtr<UBSInventoryComponent> BoundInventory;
	TArray<FMapLabel> MapLabels;

	struct FQueuedToast
	{
		FString Title;
		FString Line;
		FName Icon;
		float Seconds = 2.f;
		FName Quality;
		/** Loot's toast, which things received a moment later join as rows (QueueLootToast), and when it was made. */
		bool bLoot = false;
		double At = -1000.0;
		TArray<FBSUIModel::FToastRow> More;
	};
	TArray<FQueuedToast> ToastQueue;
	/** ShowToast with an item's quality on the icon's edge (loot, bag-001). */
	void ShowToastWithQuality(const FString& Title, const FString& Line, FName Icon, float Seconds, FName Quality);
	/** Shows a toast with its rows, or keeps it waiting behind the death's toast. */
	void ShowToastEntry(const FQueuedToast& Toast);

	mutable FBSUITooltip OfferedTip;
	mutable bool bTipOffered = false;
	/** NoteDrawn's record: what each picture with stand-ins was last drawn as. */
	mutable TMap<FName, FName> DrawnPieces;
	/** ShowBanner's counts: each title by its large line, and how many began while the loading screen showed. */
	TMap<FString, int32> BannerCounts;
	int32 BannersUnderScreen = 0;
	int32 BannersLeftBehind = 0;
	int32 TitlePageChanges = 0;
	/** Where the hero stood at the last look for his place: a jump further than a far move waits a frame for the loading screen. */
	FVector PlaceSeenAt = FVector::ZeroVector;
	bool bPlaceSeen = false;
	mutable FName TipKey;
	mutable double TipSince = 0.0;
	/** The tooltip the last frame drew, for the state report. */
	bool bLastTip = false;
	FString LastTipTitle;
	int32 LastTipLines = 0;
	/** Sounds asked for since the level began, and the last one, for the state report. */
	mutable int32 SoundsAsked = 0;
	mutable int32 SoundsMissing = 0;
	mutable FName LastSound;
	/** Where the machine's pointer was when the game began, and whether it has moved since. */
	mutable bool bPointerSeen = false;
	mutable bool bPointerMoved = false;
	mutable FVector2f PointerAtStart = FVector2f::ZeroVector;
	bool bPointerOverride = false;
	FVector2f PointerOverride = FVector2f::ZeroVector;
	/** Which action slots combat filled last frame, so a slot it no longer fills is emptied. */
	bool bSlotFromCombat[12] = {};
	int32 LastKnownLevel = 0;
	/** True while the interface itself changes combat's target: its own echo is not taken as news. */
	bool bSettingTarget = false;
	/** The cast bar is combat's now: it ends when combat says so, not by its own clock. */
	bool bCastFromCombat = false;
	bool bPlayerWasDead = false;
	/** The death's toast is up and held until the hero stands again: only its line (the countdown) changes, and
	 *  other toasts wait behind it (ShowToast, ExpireTransient). Design point 14, 3 Dec 2026. */
	bool bToastHeld = false;
	/** When the first thing of the loot toast showing was received (its queued toast's At, not when it came up): what
	 *  is received within LootToastJoinSeconds of that joins it (the judge's read of polish-002). */
	double ToastMadeAt = -1000.0;
	FString RevivePlace;

	FName BannerPlace;
	TMap<FName, double> PlaceBannerTimes;
	TSet<FName> DiscoveredPlaces;
	double NextStatusCheck = 0.0;
	TWeakObjectPtr<AActor> StatusHero;
	TWeakObjectPtr<AActor> StatusTarget;
	double NextPlaceCheck = 0.0;
	int32 LastGuildInvite = INDEX_NONE;
	int32 LastPartyInvite = INDEX_NONE;
	/** When each waiting invite was first seen: /accept answers the older. */
	double GuildInviteAt = 0.0;
	double PartyInviteAt = 0.0;
	/** Two invites seen in one frame still have an order: each stamp is later than the one before. */
	double LastInviteStamp = 0.0;
	double StampInvite();
	FString LastAccepted;
	bool bLastAcceptLeftOne = false;
	void AnswerInvite(const FString& Word);

	/** What is kept about a plate's head from tick to tick. */
	struct FPlateSight
	{
		/** What the last look said, since when, and what the plate follows (after NameplateSightHoldSeconds). */
		bool bRaw = false;
		bool bHidden = false;
		double RawSince = 0.0;
		double NextLook = 0.0;
		double Seen = -1000.0;
		float Shown = 1.f;
	};
	TMap<uint32, FPlateSight> PlateSights;
	double PlateSightAt = -1.0;
	FPlateWork PlateWork;
	FVector2f DebugMapOffset = FVector2f::ZeroVector;
	/** The big map's view (GetMapView): the zoom eases from MapZoomFrom to MapZoomTo from MapZoomSince on; meanwhile the
	 *  point MapAnchorUV of the whole picture stays at MapAnchorAt (a share of the shown picture), under the pointer. */
	float MapZoomFrom = 1.f;
	float MapZoomTo = 1.f;
	double MapZoomSince = -1000.0;
	FVector2f MapAnchorUV = FVector2f(0.5f, 0.5f);
	FVector2f MapAnchorAt = FVector2f(0.5f, 0.5f);
	/** The pinned note's mark on the map (FBSUIMapMark::Key), and the quest's step it was pinned for (FBSUIMapNote::What):
	 *  the marks are gathered again four times a second, and the note stays while that mark still carries that step. */
	FName PinnedMapMark;
	FName PinnedQuest;
	FName PinnedWhat;
	/** Counts the gatherings of the marks; the tooltip made for a mark (GetMapTip) with the mark and the gathering it is of. */
	uint32 MarksSerial = 0;
	mutable FBSUITooltip MapTip;
	mutable FName MapTipKey;
	mutable uint32 MapTipSerial = 0;
	/** The open objectives the last gathering could not mark (no person in the level, no place), for BSUIMarks; and the ones warned of once. */
	TArray<FString> UnmarkedObjectives;
	TSet<FName> WarnedUnmarked;
	float DebugHealth = -1.f;
	float DebugResource = -1.f;
	float FloatingSide = 1.f;
	int32 FloatingCount = 0;
	/** The last unit other than the hero that a number rose over, and when: what the hero's own numbers keep clear of. */
	TWeakObjectPtr<AActor> FloatingOther;
	int32 FloatingCountHero = 0;
	int32 FloatingCountOther = 0;
	double FloatingOtherAt = -1000.0;
	bool bOwnPlate = false;
	bool bOwnPlateChosen = false;
	bool bTriedHud = false;
	bool bDesignLoaded = false;
};
