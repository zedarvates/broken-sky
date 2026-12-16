#pragma once

#include "Net/BSOdycerIsolation.h"
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Styling/SlateBrush.h"
#include "BSLoadingSubsystem.generated.h"

class SBSLoadingScreen;
class SWidget;
class UGameViewportClient;
class UTexture2D;
struct FBSLoadingLook;

/** What "ready" was measured by, at one moment. */
struct FBSLoadingMeasure
{
	bool bWorld = false;
	bool bHero = false;
	/** Assets the engine is still preparing (shaders, textures, meshes): the number its own line "Preparing Shaders (24)" shows. */
	int32 Preparing = 0;
	/** Textures and meshes with a streaming request under way. */
	int32 Streaming = 0;
	/** Sub-levels still being loaded or shown. */
	int32 Levels = 0;
	/** Is there land that can grow grass; how many patches of grass stand; how many are still being built. */
	bool bLand = false;
	int32 GrassPatches = 0;
	int32 GrassBuilding = 0;
	/** Patches the land has let go (destroyed, waiting for the garbage collector): they draw nothing and are not waited for. */
	int32 GrassLetGo = 0;
	/** Seconds since the number of patches last changed, and since somebody last appeared near the hero. */
	float GrassQuiet = 0.f;
	float SpawnQuiet = 0.f;
	bool bGrass = false;
	bool bPeople = false;

	bool IsReady() const { return bWorld && bHero && Preparing == 0 && Streaming == 0 && Levels == 0 && bGrass && bPeople; }
	/** How many of the seven measures are ready, 0 to 1 (the bar under the plate). */
	float Share() const;
	/** Every measure in a line. */
	FString Describe() const;
	/** Only what is not ready, in words. */
	FString DescribeMissing() const;
};

/** One time the screen was up, for the check lines. */
struct FBSLoadingCover
{
	FString Reason;
	FString Still;
	FString Label;
	FString Line;
	int32 LineIndex = INDEX_NONE;
	int32 StillIndex = INDEX_NONE;
	/** Seconds on the clock: from the moment it began to come to the moment it was gone, and how long it was whole. */
	float UpSeconds = 0.f;
	float WholeSeconds = 0.f;
	/** Seconds after it was whole that the world was first ready without a break; below zero: never. */
	float ReadyAfter = -1.f;
	/** True: it lifted because the world was ready. False: the longest wait passed, or a test only showed it. */
	bool bLiftedReady = false;
	bool bTimedOut = false;
	bool bShownOnly = false;
	bool bGone = false;
	/** It lifted because the longest a screen may stay had passed (UBSLoadingSettings::MaxCoverSeconds), and how often the hero was moved under it. */
	bool bCapped = false;
	int32 MovesUnder = 0;
	/** The logo, the rule and the plate's edge: drawn as their pictures, or as the plain stand-ins (a picture not ready yet). */
	FString Pieces;
	bool bPiecesWhole = false;
	/** The logo drawn: the kit's piece (logo_woo_g, logo_woo_a, logo_title), or "letters" when none could be drawn. */
	FString Logo;
	/** Where the bar stood (0 to 1) as a level came in under the screen, after how many seconds of its load, on which
	 *  clock and towards which share (BSLoadingExpect bar.N); below zero: no level came in under it. */
	float BarAtLevel = -1.f;
	float LevelLoadSeconds = 0.f;
	float BarClockSeconds = 0.f;
	float BarLoadShare = 0.f;
	FString NotReady;
	FString Measures;
	int32 MoviePaints = 0;
	int32 GamePaints = 0;
	/** The bar as it was drawn under this screen (FBSLoadingLook::NoteBar), read when the screen is gone. */
	int32 BarPaints = 0;
	int32 BarRises = 0;
	int32 BarFalls = 0;
	int32 BarMovieRises = 0;
	float BarFirst = -1.f;
	float BarLast = -1.f;
	/** The still has the stills' hero in it; and the player's hero was known to be another when the still was chosen. */
	bool bHeroStill = false;
	bool bHeroOther = false;
	/** The place the screen named over its plate, and its region (the last, if the hero was moved again under it); empty: none. */
	FString Place;
	FString Region;
};

/**
 * The loading screen: when it comes, what "ready" is, when it lifts. It lives with the game (not with a level), so
 * it is there before the first level loads and across every level after it.
 *
 * It covers every moment the world is not ready to be seen: from the game's start, across a level's loading (the
 * engine's loading thread draws it then), after Enter the World and Continue, when a dead hero stands again far from
 * where he fell, and when the hero is moved far at once. It lifts when the world has been ready without a break for
 * UBSLoadingSettings::SettleSeconds (FBSLoadingMeasure says what is measured), never sooner than MinSeconds, and
 * after the longest wait anyway, saying in the log what was not ready.
 *
 * A person's game has it; an unattended run (every test) has it only with -BSLoading. The engine's own on-screen
 * lines are switched off here for every run of the game, unless -BSScreenMessages is given.
 */
UCLASS()
class BROKENSKY_API UBSLoadingSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override
	{
		return !BSIsOdycerClient() && Super::ShouldCreateSubsystem(Outer);
	}

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	static UBSLoadingSubsystem* Get(const UObject* WorldContext);

	/**
	 * For a thing that moves the hero far or changes what he sees at once: the screen comes first, Action runs when
	 * the screen is whole, and the screen lifts when the world is ready again. True: Action was taken and will run.
	 * False: there is no loading screen in this run (or Action is being run by it right now): do it yourself, now.
	 */
	static bool CoverThen(const UObject* WorldContext, const FString& Reason, TFunction<void()> Action);

	/** The same on the subsystem. bForce: although the screen is off in this run (a test asks). bAtOnce: no fade in.
	 *  DarkSeconds: the screen goes dark over this long first, and the still and the words come after (fast travel). */
	bool Cover(const FString& Reason, float MaxWaitSeconds, TFunction<void()> Action, bool bForce = false, bool bAtOnce = false, float DarkSeconds = 0.f);

	/** Only show the screen for so many seconds, with a still and a line by number (below zero: the next ones), whatever the world does. */
	void ShowOnly(int32 StillIndex, int32 LineIndex, float Seconds);

	/** While Waiting says true, the screen up now does not lift (the hero counts as not ready), up to its longest wait; the
	 *  hold is forgotten when the screen lifts. Nothing when no screen is up. (travel-001: a trip whose server has not yet
	 *  put the hero where it said.) */
	void HoldWhile(TFunction<bool()> Waiting);

	/** True while the screen hides the world (from the moment it begins to come until it has begun to lift): news that should be seen can wait for it. */
	static bool IsCovering(const UObject* WorldContext);

	/** True from the moment the screen begins to come until it is gone, its fade-out too: what must not begin unseen waits for it. */
	static bool IsShowing(const UObject* WorldContext);

	bool IsEnabled() const { return bEnabled; }
	/** True from the moment it begins to come until it is gone. */
	bool IsUp() const { return Phase != EPhase::Idle; }
	/** True while the screen's guard swallows every key and click before anything else sees it. */
	bool IsInputBlocked() const { return bInputBlocked; }
	/** True while it fades out (its guard is off: keys and clicks reach what lies under it). */
	bool IsLifting() const { return Phase == EPhase::Lifting; }
	/** The seconds of the bar's clock while a level loads (UBSLoadingSettings::BarLoadSeconds, or BarLoadSecondsCooked in a cooked game). */
	float GetBarClockSeconds() const;
	/** For a test's picture of a shown screen: name a place over its plate now (empty: none). */
	void ShowPlace(const FString& Name, const FString& Region);
	bool AreEngineMessagesOff() const { return bMessagesOff; }
	void SetFarMoves(bool bOn) { bFarMoves = bOn; }
	bool GetFarMoves() const { return bFarMoves; }

	const TArray<FBSLoadingCover>& GetCovers() const { return Covers; }
	int32 NumLines() const { return Lines.Num(); }
	int32 NumStills() const { return StillRows.Num(); }
	int32 NumStillsFound() const;
	FBSLoadingMeasure MeasureNow();
	/** Make the look and gather the lines now, if that was not done yet (it is done when the screen first comes). */
	void Prepare() { MakeLook(); }
	void LogState() const;
	void LogLines() const;

	/** Prepare on the game thread when entering the title, release when returning to play. */
	void ShowTitleViews(bool bShow);
	const TArray<FSlateBrush>& GetTitleViews() const { return TitleViews; }

private:
	enum class EPhase : uint8 { Idle, Coming, Up, Lifting };

	struct FLine
	{
		FString Label;
		FString Text;
		/** tip, person, sign, place, creature, class, item. */
		FName Source;
	};

	struct FShot
	{
		FString File;
		double At = 0.0;
		FString What;
	};

	void OnSlatePreTick(float DeltaTime);
	void OnPreLoadMap(const FString& MapName);
	void OnPostLoadMap(UWorld* World);
	void OnPrepareMovie();
	void OnActorSpawned(AActor* Actor);

	void GatherLines();
	void MakeLook();
	void PickLook(int32 StillIndex, int32 LineIndex, FBSLoadingCover& Cover);
	UTexture2D* LoadStill(const FString& Row) const;
	int32 NextFromBag(TArray<int32>& Bag, int32 Count, int32& Last);

	void AttachWidget();
	void DetachWidget();
	void BlockInput(bool bBlock);
	void RunAction();
	void ResetReady(double Now);
	void Lift(double Now, bool bReady);
	void Gone(double Now);
	void WatchHero(double Now, UWorld* World);
	/** Name over the plate the place this point is in, as the place's banner would (bNamePlace); Why goes to the log. */
	void NamePlace(const FVector& Where, const TCHAR* Why);
	/** The same for where the player's hero stands now (nothing without a hero). */
	void NameHeroPlace(const TCHAR* Why);
	void AskShot(const FString& Name, double At, const FString& What);
	void TickShots(double Now);

	bool bEnabled = false;
	bool bMessagesOff = false;
	bool bFarMoves = true;
	bool bRunningAction = false;
	/** This screen takes the hero somewhere (it ran an action, or covers a far move or a fallen hero's standing again): it names where. */
	bool bNamesPlace = false;

	EPhase Phase = EPhase::Idle;
	double ComeAt = 0.0;
	double WholeAt = 0.0;
	double WaitFrom = 0.0;
	double ReadySince = -1.0;
	double FirstReady = -1.0;
	int32 ReadyFrames = 0;
	float MaxWait = 40.f;
	double ShowUntil = -1.0;
	double LiftAt = 0.0;
	double LastMeasureAt = 0.0;
	double LastProgressAt = 0.0;
	/** The clock of the longest a screen may stay: set when it is whole and when its level was loaded, never by a move under it. */
	double CapFrom = 0.0;
	int32 MovesUnder = 0;
	/** Where the bar stood when the world began to be waited for. */
	float BarBase = 0.f;
	FBSLoadingMeasure Last;
	TArray<TFunction<void()>> Actions;
	/** HoldWhile's: the screen waits while any says true. */
	TArray<TFunction<bool()>> Holds;
	bool IsHeld() const;

	// Grass and people: when the count last changed.
	int32 LastGrassPatches = -1;
	double GrassChangedAt = 0.0;
	double LandSince = -1.0;
	double SpawnAt = 0.0;
	TWeakObjectPtr<UWorld> SpawnWorld;
	FDelegateHandle SpawnHandle;

	// The hero's place a frame ago, for a move that was far at once.
	TWeakObjectPtr<APawn> WatchedHero;
	FVector WatchedAt = FVector::ZeroVector;

	TSharedPtr<FBSLoadingLook, ESPMode::ThreadSafe> Look;
	TSharedPtr<SBSLoadingScreen> Widget;
	TWeakObjectPtr<UGameViewportClient> WidgetViewport;
	TSharedPtr<class FBSLoadingInput> Input;
	bool bInputBlocked = false;

	/** The still on the screen and the one before it (a picture being drawn is never let go). */
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> StillTexture;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> StillBefore;

	UPROPERTY(Transient)
	TArray<FSlateBrush> TitleViews;

	TArray<FLine> Lines;
	TArray<FString> StillRows;
	TArray<int32> LineBag;
	TArray<int32> StillBag;
	int32 LastLine = INDEX_NONE;
	int32 LastStill = INDEX_NONE;
	FRandomStream Random;

	TArray<FBSLoadingCover> Covers;

	// Pictures a test asks for with -BSLoadingShots=<prefix>: one of the screen each time it is up, three after it is gone.
	FString ShotPrefix;
	TArray<FShot> Shots;

	FDelegateHandle PreTickHandle;
	FDelegateHandle PreLoadHandle;
	FDelegateHandle PostLoadHandle;
	FDelegateHandle MovieHandle;
	FDelegateHandle CheatHandle;
};
