#pragma once

#include "Net/BSOdycerIsolation.h"
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "BSSaveSection.h"
#include "BSSaveSubsystem.generated.h"

class ACharacter;

/** What the title needs to know of a slot without loading it into the world. */
struct FBSSaveSummary
{
	/** The slot has a file. */
	bool bExists = false;
	/** The file is a hero this game can continue. */
	bool bReadable = false;
	/** Why not, in words for the title ("the file is damaged"); empty when readable or absent. */
	FString Problem;
	FString Name;
	FName RaceId;
	bool bFemale = false;
	FName ClassId;
	int32 Level = 1;
	/** The place's name as the HUD showed it ("The Barley Field"). */
	FString Place;
	/** The level's package name. */
	FString LevelName;
	double SecondsPlayed = 0.0;
	FString SavedUtc;
};

/**
 * Saving: the frame (agents/reports/SAVE.md). One hero in one file in one of the engine's save slots; the frame
 * owns the file, the moments of writing and the hero's own section (who he is, where he stands, time played);
 * every other system registers an IBSSaveSection and writes and reads its own part.
 *
 * A game instance subsystem: it lives across a change of level. An unattended run has no slot and neither reads
 * nor writes, unless it names one (-BSSaveSlot=Test_x).
 */
UCLASS()
class BROKENSKY_API UBSSaveSubsystem : public UGameInstanceSubsystem, public IBSSaveSection
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override
	{
		return !BSIsOdycerClient() && Super::ShouldCreateSubsystem(Outer);
	}

	static UBSSaveSubsystem* Get(const UObject* WorldContext);

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// ------------------------------------------------------------------ for the systems that have something to save

	/** Order: lowest is read first (hero 0, combat 100, mounts 200, glide 250, quests 300, later systems 500 and up). */
	void RegisterSection(UObject* Owner, IBSSaveSection* Section, int32 Order);
	void UnregisterSection(IBSSaveSection* Section);

	/** Write soon (within a second). Cheap; call it whenever something worth keeping happened. Nothing happens without a slot. */
	void RequestSave(const FString& Why);

	/** True while sections are being read or reset: handlers that cannot be kept quiet look here. */
	bool IsLoading() const { return bLoading; }

	// ------------------------------------------------------------------ for the title and the menu

	/** The slot in use; empty for none (an unattended run). */
	const FString& GetSlot() const { return Slot; }
	/** A slot to read and write. Never online (stage 1): on a client joined to a server the hero is the server's to
	 *  keep, and a server has no player of its own; the single-player save is neither read nor written there. */
	bool HasSlot() const;
	void SetSlot(const FString& NewSlot);

	/** Who waits in the slot. Read from the file once and kept until the file changes. */
	const FBSSaveSummary& GetSummary();

	/** One section of the slot's file as it is on the disk now (its "data"), for the title, which shows the saved hero
	 *  before Continue reads him. False when the file cannot be read or has no such section. */
	bool ReadSectionOfSlot(FName Name, TSharedPtr<FJsonObject>& OutData) const;

	/** Write now. False without a slot or a hero. */
	bool SaveNow(const FString& Why);
	/** Recording states are discarded on Continue or New Hero. The slot remains readable. */
	void BeginRehearsal() { bRehearsing = true; bRequested = false; }
	bool IsRehearsing() const { return bRehearsing; }
	/** Read-only copies for the recording panel. Never switch the slot the player saves into. */
	void ListRecordingHeroes(TArray<TPair<FString, FBSSaveSummary>>& Out) const;
	bool RehearseHero(const FString& Name, TFunctionRef<bool()> BeginSwitch);

	/** Read the slot and make the hero in the world the saved one (travelling to his level first if it is another). False if there is nothing readable. */
	bool Continue();

	/** A new hero is about to be made: every section is reset. */
	void BeginNewHero();

	/** The hero is in the world and playing (the title is down). Nothing is saved and no time counts while he is not. */
	void SetInWorld(bool bNowInWorld);
	bool IsInWorld() const { return bInWorld; }

	/** The place's name for the summary, from the HUD. */
	void NotePlace(const FString& PlaceName) { CurrentPlace = PlaceName; }

	/**
	 * Called once the level has a hero: decides the slot's use for this start (-BSContinue). True if the hero is
	 * being continued, so the title must not come up.
	 */
	bool HandleStart(UWorld* World);

	/** A hero was continued or made in this run of the game: a level opened afterwards does not show the title again. */
	bool HasHeroThisRun() const { return bHeroThisRun; }

	double GetSecondsPlayed() const { return SecondsPlayed; }

	// ------------------------------------------------------------------ ground to stand on (a new hero's first step uses it too)

	/**
	 * The land itself (the Landscape's surface) under a point, and whether it is open ground there: nothing stands
	 * over it, it is flat enough to stand on and a hero's body has room. False if nothing at all is under the
	 * point. On a level without land OutGround is the top surface, bOutLand is false and it is never called open.
	 * OutOver, if asked for, names what stands over the land there ("FoliageInstancedStaticMeshComponent of ...").
	 */
	static bool FindLandAt(const UWorld* World, const AActor* Ignore, const FVector2D& At, float HalfHeight, float Radius, FVector& OutGround, bool& bOutLand, bool& bOutOpen, FString* OutOver = nullptr);

	/**
	 * Open ground at a point, or the nearest on rings around it out to MaxAway centimetres (twelve points a ring).
	 * With none, the land at the point itself (bOutOpen false). False if there is nothing under the point.
	 */
	static bool FindOpenGroundNear(const UWorld* World, const AActor* Ignore, const FVector2D& At, float HalfHeight, float Radius, float MaxAway, FVector& OutGround, float& OutAway, bool& bOutOpen);

	/** A hero's body has room on a ground point: no static thing that stops a hero fills it (the floor itself aside). */
	static bool HasRoomAt(const UWorld* World, const AActor* Ignore, const FVector& Ground, float HalfHeight, float Radius, const UPrimitiveComponent* Floor = nullptr);

	// ------------------------------------------------------------------ for tests

	/** The file's contents in words, one log line a section. */
	void Dump();
	bool Wipe();
	bool Damage();
	void SetNote(const FString& Key, const FString& Text) { Notes.Add(Key, Text); }
	const FString* FindNote(const FString& Key) const { return Notes.Find(Key); }
	/** The file last read or written has a section of this name. */
	bool FileHasSection(FName Name) const;
	/** Write now as if the hero's feet stood at this point (BSReturnSaveAt: a save inside rock, under the world, in a trap). */
	bool SaveNowAt(const FVector& Feet, const FString& Why);
	/** Every registered section as its system would write it now, by name, but those named (BSReturnRemember). */
	FString DescribeSections(const TSet<FString>& Skip) const;
	static bool IsTestSlot(const FString& Name) { return Name.StartsWith(TEXT("Test")); }

	// IBSSaveSection: the dummy section "test", which exists to prove the frame (BSSaveNote).
	virtual FName GetSaveName() const override { return TEXT("test"); }
	virtual int32 GetSaveVersion() const override { return 1; }
	virtual void WriteSave(FJsonObject& Out) const override;
	virtual void ReadSave(const FJsonObject& In, int32 SavedVersion) override;
	virtual void ResetSave() override { Notes.Reset(); }

private:
	struct FEntry
	{
		TWeakObjectPtr<UObject> Owner;
		IBSSaveSection* Section = nullptr;
		int32 Order = 0;
	};

	bool Tick(float DeltaSeconds);
	ACharacter* FindHero(UWorld*& OutWorld) const;
	void Apply(UWorld* World, ACharacter* Hero);
	void ApplyOne(const FEntry& Entry);
	void WriteHero(const ACharacter* Hero, FJsonObject& Out, FBSSaveSummary& OutSummary) const;
	void ReadHero(UWorld* World, ACharacter* Hero, const FJsonObject& In);
	bool ReadFile(TSharedPtr<FJsonObject>& OutBody, FBSSaveSummary& OutSummary, TArray<uint8>* OutRaw = nullptr,
		const FString* OtherSlot = nullptr) const;
	bool IsRecordingSlot(const FString& Name) const;
	bool OnWindowClose();
	static FString LevelNameOf(const UWorld* World);

	TArray<FEntry> Entries;
	FString Slot;
	bool bSlotDecided = false;
	bool bStartHandled = false;
	bool bContinueFlag = false;

	/** The body last read or written: what a section that registers late is given. */
	TSharedPtr<FJsonObject> Loaded;
	FBSSaveSummary Summary;
	bool bSummaryFresh = false;

	bool bLoading = false;
	bool bInWorld = true;
	bool bHeroThisRun = false;
	/** A load waits for the hero of the level it travelled to. */
	bool bPendingApply = false;
	/** A load was applied in this run: a section registering later gets its part at once. */
	bool bApplied = false;

	bool bRehearsing = false;
	bool bRequested = false;
	FString RequestedWhy;
	double RequestedAt = 0.0;
	double LastWrite = 0.0;
	double Clock = 0.0;
	double SecondsPlayed = 0.0;
	float HeroSeconds = 0.f;
	FString CurrentPlace;

	/** A test's place for the next write (SaveNowAt). */
	TOptional<FVector> TestFeet;
	/** The saved place cannot be stood on and has no ground near (inside rock, under the world): once every
	 *  section is read (the villages he has found among them), he is put at the village (UBSReturnSubsystem). */
	bool bVillagePending = false;
	/** The saved place lies in a known trap: he stands there and the way back watches him (WatchLoadedInTrap). */
	bool bTrapWatch = false;
	FVector VillageFrom = FVector::ZeroVector;
	FString VillageWhy;

	/** The last ground the hero stood on (his feet), for a save made in the air. */
	FVector LastGround = FVector::ZeroVector;
	float LastGroundYaw = 0.f;
	bool bHasLastGround = false;
	TWeakObjectPtr<UWorld> GroundWorld;

	TMap<FString, FString> Notes;
	FTSTicker::FDelegateHandle TickHandle;
	bool bWindowCloseBound = false;
};
