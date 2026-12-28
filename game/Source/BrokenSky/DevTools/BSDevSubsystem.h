#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineTypes.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSRealmAddons.h"
#include "BSDevSubsystem.generated.h"

class ACharacter;
class APlayerController;
class APostProcessVolume;
class SBSDevPanel;
class SWidget;
class UBSCombatComponent;
class UBSMountComponent;
class UInputComponent;

/** How a place's ground is found. */
enum class EBSDevGround : uint8
{
	/** The game's own rule for a new hero's first step: open land at the point or on rings round it. */
	Land,
	/** The first walkable top under the height hint (a bridge's deck, a wall, a terrace). */
	Top,
	/** Exactly the height given (the actor's height, as BSTeleport takes it). */
	Exact
};

/** One place of the Places page (dev_panel.json "places"). */
struct FBSDevPlace
{
	FName Id;
	FString Name;
	FString Group;
	FString About;
	FVector2D At = FVector2D::ZeroVector;
	float Z = 0.f;
	EBSDevGround Ground = EBSDevGround::Land;
	bool bLook = false;
	FVector Look = FVector::ZeroVector;
	float Yaw = 0.f;
	float Pitch = -10.f;
	/** Instead of a teleport: a line of the game's own (a quest's thing, BSQuestGoto). */
	FString Line;
	/** For such a line, the thing he must then stand beside (BSQuestGoto's object, point and distance). */
	FName NearThing;
	int32 NearPoint = 1;
	float NearCm = 0.f;
	/** And the side he looks from (BSQuestGoto's yaw): the move runs these checked values, never the data's text. */
	float NearYaw = 0.f;
};

/** One light of the Time page (dev_panel.json "times"): BSPhotoSun's numbers. */
struct FBSDevTime
{
	FName Id;
	FString Name;
	FString About;
	float Elevation = 22.f;
	float TravelYaw = -22.5f;
	FLinearColor Colour = FLinearColor::Black;
	float Lux = 0.f;
	float Bias = 0.f;
};

/** One stop of the tour (dev_panel.json "tour"). */
struct FBSDevTourStop
{
	FString Title;
	FString Key;
	FString Look;
	float Minutes = 1.f;
	TArray<FString> Lines;
};

/** A quest as the panel needs it (quests.json). */
struct FBSDevQuestObjective
{
	FName Id;
	FString Type;
	FString TargetKind;
	FName TargetId;
	int32 Count = 1;
	FName Where;
	FName Item;
};

struct FBSDevQuest
{
	FName Id;
	FString Title;
	FString Region;
	int32 Level = 1;
	int32 MinLevel = 0;
	TArray<FName> Before;
	FName Giver;
	FName TurnIn;
	TArray<TArray<FBSDevQuestObjective>> Steps;
};

struct FBSDevButton
{
	FString Label;
	FString Line;
	int32 RealmValue = 0; // For realm buttons Line is a local action key, never a command to execute.
	bool bOn = false;
	bool bEnabled = true;
	FName ItemId;
	int32 PieceCount = 0;
};

struct FBSDevKit
{
	FName Key;
	FString Label;
	TArray<FName> Pieces;
};

/** One row of a page: a label (with a note) and buttons at its right, or buttons alone across the width. */
struct FBSDevRow
{
	FString Label;
	FString Note;
	/** Two lines of text (the tour's stops). */
	bool bTall = false;
	TArray<FBSDevButton> Buttons;
};

struct FBSDevSection
{
	FString Title;
	FString Note;
	TArray<TPair<FString, FString>> Facts; // Read-only values before the actions.
	TArray<FBSDevRow> Rows;
	int32 Columns = 3; // Buttons on a line for rows without a label.
	TArray<int32> LevelCosts;
};

/**
 * The admin panel (D043): everything a person needs to see the whole game in minutes, for build 3 and its video.
 * A world subsystem: F1 (UBSDevSettings::OpenKey) or `BSDevPanel 1` opens a window of the interface's kit at the
 * picture's left; its buttons send console lines, `BSDev <words>` (Run) and the game's own test commands with every
 * argument written out (a packaged game fills in no default), so a test does exactly what a click does.
 *
 * Written here: the teleport (the game's open-ground rule, facing the view, the hero held still until the place has
 * loaded, under the loading screen when it is on), god mode (health kept full), flight, speed on foot, the play
 * camera's exposure for the time of day, the sets of gear and the bag, a quest's key step, the tour and the checks
 * (BSDevExpect). Every other button sends a command another system already has.
 */
UCLASS()
class BROKENSKY_API UBSDevSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UBSDevSubsystem* Get(const UObject* WorldContext);
	void StartRealmAddons(int32 RealmId);
	bool IsRealmAdmin(const APlayerController* Player) const;
	bool HasRealmPanelAccess() const;
	bool IsServerToolsOpen() const { return bServerTools; }
	bool IsPlayerSearchActive() const;
	void PlayerSearchChar(TCHAR Ch);
	void EndPlayerSearch();
	bool IsStoryScene() const { return bRecordingHero && bStoryScene; }

	// UWorldSubsystem
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

	// FTickableGameObject
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	// ------------------------------------------------------------------ the panel

	/** Piece L (12 Dec 2026): whether this game has the panel at all: its setting bEnabled, and never in a public build
	 * (BS_PUBLIC_BUILD), whatever the settings say. Every way into the panel asks this, not the setting. */
	static bool IsPanelAllowed();

	/** Opens or closes the panel; Why (the key, its X, a command) goes into the log line and into the checks' answers. */
	void OnOpenKey();
	void SetPanelOpen(bool bOpen, const FString& Why = TEXT("a call without a reason"));
	bool IsPanelOpen() const { return bPanelOpen; }
	/** The panel's last opening or closing: why, how long ago and in which frame ("" before the first). */
	FString DescribeLastChange() const;
	/**
	 * A key or a press of the panel's that Windows itself holds down (a person at the desktop, another program's
	 * input) rather than one the game made (a test's BSUIKey, BSDevClick, BSCamPress). In an unattended test run
	 * (-unattended with -BSTest=) the panel leaves such input alone and says so: the check build's proof of 22 Nov was
	 * broken by one close nobody in the test asked for (`devtools_all`, 17:05:55, frame 722).
	 */
	bool IsFromDesktop(const FKey& Key) const;
	bool IsGuardingDesktop() const;
	/** Says why a desktop key or press is left alone; true if it is (the caller then does nothing). */
	bool LeaveDesktopAlone(const FKey& Key, const FString& What);
	/** Why a click on the window's X closed it: the test's own click, the desktop's, or another the game made. */
	FString ClickWhy(const FString& What) const;
	bool IsTestClick() const { return bTestClick; }
	void SetPage(int32 InPage);
	int32 GetPage() const { return Page; }
	static int32 NumPages();
	static FString PageName(int32 InPage);
	/** A page by its number or the start of its name; INDEX_NONE for none. */
	static int32 PageByWord(const FString& Word);
	/** What a page shows now (states read fresh: a quest's state, a switch that is on). */
	void BuildPage(int32 InPage, TArray<FBSDevSection>& Out) const;
	/** A button pressed on the panel, by the mouse or a test's click: its line goes to the console. */
	void Press(const FBSDevButton& Button);
	/** The line under the buttons: the last answer, and whether it was a refusal. */
	const FString& GetAnswer() const { return Answer; }
	bool IsAnswerBad() const { return bAnswerBad; }
	/** While a teleport waits for its place or the queue runs: what it is doing, else empty. */
	FString DescribeBusy() const;
	bool IsBusy() const { return Hold.bActive || bCoverPending || bWaitFoot || Queue.Num() > 0 || WaitLeft > 0.f; }
	/** The interface subsystem's scale (screen pixels a design pixel) and the window's size in design pixels. */
	float GetDesignScale() const;
	FVector2f GetWindowSize() const;

	// ------------------------------------------------------------------ the console (BSDevCheats)

	/** `BSDev <line>`: one action; false with the answer said if a word is not known. */
	bool Run(const FString& Line);
	/** `BSDevExpect <what> ...`: a test's check, `yes` in the log or an Error line. */
	void Expect(const FString& Line);
	/** `BSDevClick <words>`: a click through Slate on the button (or the page's tab) with these words. */
	bool Click(const FString& Words);
	void LogStatus() const;
	/** The panel says which item a click activated (the check of BSDevClick). */
	void NoteActivated(const FString& Label) { ++Activated; LastActivated = Label; }

	const TArray<FBSDevPlace>& GetPlaces() const { return Places; }
	const TArray<FBSDevTourStop>& GetTour() const { return Tour; }
	const TArray<FBSDevTime>& GetTimes() const { return Times; }

private:
	void BuildRulePage(TArray<FBSDevSection>& Out) const;
	void PressRule(const FBSDevButton& Button);
	int32 RuleGroup = 0;
	int32 DraftRevision = 0;
	TArray<int32> RuleDraft;
	TSet<int32> RuleStars;
	FString RuleQuery;
	bool bRuleSearch = false;
	void RegisterRealmAdmin();
	void TickRealmAdmin();
	void RequestRealmPanel();
	void PressRealmButton(const FBSDevButton& Button);
	void BuildRealmPage(int32 InPage, TArray<FBSDevSection>& Out) const;
	void ServeRealmAction(APlayerController* From, APawn* Pawn, const struct FBSNetArgs& Args);
	void ReceiveRealmPanel(const struct FBSNetArgs& Args);
	FBSRealmAddons RealmAddons;
	struct FAddonDraft
	{
		int32 Slot, Revision, First, Second;
	};
	TOptional<FAddonDraft> AddonDraft;
	void SendRealmAddon(int32 Slot, int32 Revision, int32 Change, int32 First, int32 Second);
	bool SetRealmAddon(int32 Index, bool bEnabled);
	int32 RealmAddonState() const;
	TSet<FString> RealmAdmins;
	FString GradeDraft;
	bool bGradeEditor = false;
	TMap<TWeakObjectPtr<APlayerController>, FTransform> StaffReturns;
	TSet<TWeakObjectPtr<APlayerController>> StaffJail;
	TArray<int32> RealmStats;
	TArray<FString> RealmDetails;
	TArray<FString> RealmAudit;
	TArray<FString> RealmJournalView;
	FString PlayerQuery;
	FString NoticeDraft;
	bool bServerTools = false;
	bool bAccountView = false;
	bool bFirewallView = false;
	FString RuleAddress;
	int32 RemoveIpId = 0;
	TArray<FString> AccountRows;
	FString AccountFilter = TEXT("all");
	FString AccountSearch;
	FString PendingSanction;
	FString SanctionReason = TEXT("Rules");
	int32 SanctionMinutes = 15;
	int32 AccountSerial = 0;
	int32 SelectedAccount = 0;
	int32 AccountPage = 0;
	int32 PendingRestartSeconds = 0;
	double ConfirmRestartUntil = 0;
	int32 ProfileHandle = INDEX_NONE;
	bool bEditingPlayerQuery = false;
	bool bShowJournal = false;
	void AuditIntervention(APlayerController* From, int32 Op, int64 TargetId, const TCHAR* Outcome);
	double RealmOpenUntil = 0;
	double RealmAccessUntil = 0;
	double RealmRefreshAt = 0;
	bool bOpeningFromServer = false;
	int32 RealmSequence = 0;
	int32 RealmOpenRequest = 0;
	struct FRealmCooldown
	{
		double Action = 0;
		double Refresh = 0;
		int32 NextTarget = 0;
		TMap<TWeakObjectPtr<APlayerController>, int32> Targets;
	};
	TMap<TWeakObjectPtr<APlayerController>, FRealmCooldown> RealmNextAction;

	struct FHold
	{
		bool bActive = false;
		/** The request it belongs to, and the body it holds (a later request or another body cancels it). */
		int32 Id = 0;
		TWeakObjectPtr<ACharacter> Pawn;
		FBSDevPlace Place;
		double Began = 0.0;
		double NextTry = 0.0;
		FVector From = FVector::ZeroVector;
		FVector Ground = FVector::ZeroVector;
		bool bGround = false;
		float Away = 0.f;
		bool bOpen = false;
		int32 Tries = 0;
		/** How he moved before (walking, swimming, falling): a hold given up gives it back with the place he left. */
		TEnumAsByte<EMovementMode> FromMode = MOVE_Walking;
		uint8 FromCustomMode = 0;
		/** That flight was the panel's: given back as flight only while the panel's flight is still on. */
		bool bFromPanelFlight = false;
	};

	void LoadData();
	void LoadQuests();
	void Bind();
	void OnEscapeKey();
	void SetEscapeBound(bool bBound);
	void EnsureWidget();
	void Say(const FString& Text, bool bBad = false);
	void Console(const FString& Line);
	void RunQueued(const FString& Line);
	void Enqueue(const TArray<FString>& Lines);

	APlayerController* GetController() const;
	ACharacter* GetHero() const;
	const FBSDevPlace* FindPlace(FName Id) const;
	const FBSDevQuest* FindQuest(FName Id) const;
	/** A place of places.json by its id (pl_...), as a teleport to open land there. */
	bool MakeDesignPlace(FName PlaceId, FBSDevPlace& Out) const;

	// The teleport.
	void Teleport(const FBSDevPlace& Place);
	void BeginHold(const FBSDevPlace& Place);
	bool FindGround(const FBSDevPlace& Place, FVector& OutGround, float& OutAway, bool& bOutOpen, const ACharacter* ForHero = nullptr) const;
	void TickHold();
	void FinishHold(bool bReady, const FString& Why);
	/** A teleport given up: the held body walks again, a loading screen's late call finds no request. */
	void CancelHold(const FString& Why);
	void BeginHoldFor(const FBSDevPlace& Place, int32 Id, TWeakObjectPtr<ACharacter> Requested);
	void FaceView(const FBSDevPlace& Place, const FVector& Feet);

	// The actions written here.
	void SetGod(bool bOn);
	void SetFly(bool bOn);
	/** Endless stamina (devpanel-001): the game's stamina is a mount's gallop charge; while this is on, the hero's own
	 *  mount component spends none. */
	void SetStamina(bool bOn);
	/** The endless flag on exactly one mount component: the player's hero's own, while the switch is on. */
	void SyncStamina(ACharacter* Hero);
	void SetSpeed(float Factor);
	void TickCheats(float DeltaTime);
	/** The cheats' saved values belong to one body: give them back to the old one, take the new one's. */
	void SyncCheatPawn(ACharacter* Hero);
	/** God mode's flag on exactly one unit: the player's hero's own, while god mode is on. */
	void SyncGod(ACharacter* Hero);
	/** The run speed and the flight's numbers the panel set, given back only if nobody has changed them since. */
	void ApplySpeed(ACharacter* Hero);
	void GiveBackSpeed(ACharacter* Body);
	void GiveBackFlight(ACharacter* Body);
	/** On foot and not getting on or off. */
	bool IsOnFoot(const ACharacter* Hero) const;
	/** Lines that change the body or the mount run once he is on foot: now (true), or after getting off (false). */
	bool RunOnFoot(const TArray<FString>& Lines);
	/** The wait for his feet is over: the lines after it run, or (another body, no feet in time) are not done. */
	void EndFootWait(bool bOk, const FString& Why);
	/** The change Op was asked for the body that is the player's hero now, and he is alive (else Why says what is not so). */
	bool IsFootOpHero(int32 Op, FString& Why) const;
	void SetTime(const FBSDevTime* Time);
	void SetPlayExposure(float Bias);
	void GiveGear(FName ClassId);
	void FillBag();
	bool QuestAction(FName QuestId, const FString& What);
	FString GoLineFor(const FBSDevQuestObjective& Objective) const;
	bool RunTour(int32 Number);
	void ResetAll();

	// What the panel's pages hold.
	TArray<FBSDevPlace> Places;
	TArray<FBSDevTime> Times;
	TArray<FBSDevTourStop> Tour;
	TMap<FName, TArray<FName>> GearSets;
	TArray<TPair<FName, int32>> BagFill;
	/** Things of the bag put to use as they come (a bag that adds slots). */
	TArray<FName> BagUse;
	int32 BagSilver = 0;
	TArray<TPair<FName, FString>> Bosses;
	TArray<FBSDevQuest> Quests;
	TMap<FName, FString> CreatureNames;
	TArray<FName> CreatureOrder;
	TMap<FName, FBSDevPlace> DesignPlaces;
	TMap<FName, FString> RegionNames;
	FString TourIntro;
	FString NightNote;
	bool bDataLoaded = false;

	// The panel and the keys.
	bool bPanelOpen = false;
	int32 Page = 0;
	void RefreshTickets();
	FBSDevSection RecentTickets;
	FString Answer;
	bool bAnswerBad = false;
	TSharedPtr<SWidget> Root;
	TSharedPtr<SBSDevPanel> Panel;
	UPROPERTY()
	TObjectPtr<UInputComponent> InputComponent;
	TWeakObjectPtr<APlayerController> BoundController;
	bool bEscapeBound = false;
	/** The last opening or closing: why, when (platform seconds) and the frame. */
	FString LastChangeWhy;
	double LastChangeTime = 0.0;
	uint64 LastChangeFrame = 0;
	/** While BSDevClick sends its own press and release. */
	bool bTestClick = false;
	/** Keys and presses from the desktop that reached the panel in this run, and those left alone. */
	int32 DesktopSeen = 0;
	int32 DesktopLeft = 0;

	// The queue of lines (a quest's step, a tour's stop) and the teleport's hold.
	TArray<FString> Queue;
	/** While a queued line runs: where what it queues goes (before the lines after it); INDEX_NONE at the end. */
	int32 InsertAt = INDEX_NONE;
	float WaitLeft = 0.f;
	FHold Hold;
	/** The loading screen has the move and runs it once it covers the picture. */
	bool bCoverPending = false;
	double CoverAsked = 0.0;
	FString PendingName;
	FName LastPlace;
	FVector LastFeet = FVector::ZeroVector;
	/** The point the last place asked for, and how far from it his ground may be (open land is looked for round it). */
	FVector2D LastTarget = FVector2D::ZeroVector;
	float LastTargetCm = 0.f;
	int32 NextHoldId = 0;
	int32 PendingId = 0;
	/** The body the loading screen's move was asked for: another body gives the move up at once. */
	TWeakObjectPtr<ACharacter> PendingPawn;
	/** The queue waits until he is on foot (after a BSDismount), at most this long. */
	bool bWaitFoot = false;
	double WaitFootSince = 0.0;
	TWeakObjectPtr<ACharacter> WaitFootPawn;
	/** The wait sent its own BSDismount (he was in the saddle once getting on was over). */
	bool bWaitFootOff = false;
	/** Each change that waits for his feet, with the body it was asked for (BSDev waitfoot <op>, BSDev afterfoot <op> ...). */
	int32 NextFootOp = 0;
	int32 WaitFootOp = 0;
	TArray<TPair<int32, TWeakObjectPtr<ACharacter>>> FootOps;
	/** The change whose wait ended with that body on its feet: only its lines (BSDev afterfoot <op>) run, none by default. */
	int32 FootOkOp = 0;
	/** The checks and the clicks of this run, for a test's last line (BSDevExpect total). */
	int32 ExpectsRun = 0;
	int32 Activated = 0;
	FString LastActivated;
	// Only in the live recording world. Restore exactly the light we found on the first press.
	FRotator OriginalSun = FRotator::ZeroRotator;
	float OriginalLux = 0.f;
	FLinearColor OriginalColour = FLinearColor::White;
	float OriginalSky = 0.f;
	bool PrepareHero(int32 Level, bool bWeapons, bool bPaddock);
	bool BeginRecording();
	void RefreshGear();
	bool GiveRecordingKit(FName Key);
	TArray<FBSDevKit> GearKits;
	int32 WearableCount = 0;
	void RefreshRoster();
	bool SwitchHero(const FString& Action, const FString& Value);
	TArray<TPair<FString, FString>> Roster;
	void ClearExtras();
	bool RecordingAction(const TArray<FString>& Words);
	TArray<FName> FeaturedPlaces;

	// The switches.
	bool bGod = false;
	bool bFly = false;
	bool bStamina = false;
	/** The mount component endless stamina is on for now. */
	TWeakObjectPtr<UBSMountComponent> StaminaMount;
	float Speed = 1.f;
	TWeakObjectPtr<ACharacter> CheatPawn;
	float BaseRunSpeed = -1.f;
	float BaseFlyBraking = -1.f;
	float BaseMaxFlySpeed = -1.f;
	/** What the panel set on the cheats' body (and so may give back): its run speed, its flight. */
	bool bSpeedApplied = false;
	float AppliedRunSpeed = 0.f;
	bool bFlightApplied = false;
	float AppliedFlyBraking = 0.f;
	float AppliedMaxFlySpeed = 0.f;
	/** The panel itself put him into flight: only then does switching it off take him down. */
	bool bFlightStarted = false;
	/** The body the panel last gave a run speed back to, and that speed (BSDevExpect speed 1 checks it). */
	TWeakObjectPtr<ACharacter> GivenBackPawn;
	float GivenBackRunSpeed = -1.f;
	/** The unit god mode is on for now, and whether the panel set its flag (a flag the game had set stays when god mode goes). */
	TWeakObjectPtr<UBSCombatComponent> GodUnit;
	bool bGodSetFlag = false;
	FName TimeId;
	bool bRecordingHero = false;
	bool bStoryScene = false;
	UPROPERTY()
	TObjectPtr<APostProcessVolume> ExposureVolume;
};
