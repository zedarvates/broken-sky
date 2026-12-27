#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "BSTravelComponent.h"
#include "BSNetHeroSection.h"
#include "BSSaveSection.h"
#include "BSTravelSubsystem.generated.h"

class ACharacter;
class AActor;
class APawn;
class UMaterialInstanceDynamic;
class UStaticMeshComponent;
class UTextureRenderTarget2D;

/**
 * Fast travel from a signpost at each settlement's way in.
 *
 * Eight destinations (Content/BrokenSky/Data/travel.json, written with their layout by Tools/Travel/make_travel.py; the
 * signs are the level's actors tagged "Travel" and the destination's id): Dawnglade, Hewnwood, Rimside Camp, Kestrel
 * Watch, Sheafton, Lamplighters' Camp, Highcrown and Fleecefold.
 *
 * The rules, for the hero they are given (never "the player"):
 *  - A destination unlocks the first time he comes within FoundCm of its sign; Dawnglade is open from the start
 *    ("open" in the data). Highcrown is not: it is the road's end, reached on foot once.
 *  - F at a sign (within ReachCm of its post: "Fast travel") opens the big map with every destination on it; a click on
 *    one he has unlocked travels there (UBSUISubsystem::OpenTravelMap, the map's click).
 *  - Refused while he is dead, in a fight, in the air (falling, jumping, gliding), away from every sign, to a
 *    destination he has not unlocked, to the sign he stands at, or while a trip of his is under way.
 *  - No cooldown and no coin: a trip starts only at a sign of a place he has walked to, and the way between is the
 *    game's own; the loading screen is its only wait.
 *  - The trip: the screen goes dark (UBSTravelSettings::DarkSeconds), the loading screen comes (the game's own, its
 *    stills and lines), he is moved behind it to the destination's arrival point (on the way past its sign, on open
 *    ground clear of everybody) facing into the settlement, and the screen fades out when the world there is ready.
 *  - A mount does not come along: he gets off at once and arrives on foot (his key calls it again). A glide ends.
 *
 * Online (stage 1's rule: the server moves him): the map's click on a joined client covers his screen and, once it is
 * whole, asks the server ("travel.go"); the server checks everything again for the hero whose player asked (unlocked
 * there, alive, out of a fight, at a sign: as if a cheater had sent it), moves him (UBSHeroMovementComponent::ServerPlace),
 * tells his client ("travel.state": arrived with his facing, or refused with why) and every other client the vanishing
 * and the arriving ("travel.flash": a small effect at both places). The server unlocks too, and tells his client
 * ("travel.state": unlocked). What he has unlocked is saved in single player only, as the rest of the save (the section
 * "travel"); a joined hero starts with Dawnglade and unlocks on the way.
 *
 * The signs' names: each board's face is painted at run time with the destination's name in the player's language (a
 * whole text of the string tables, in the interface's display face), and painted again when the language changes.
 */
UCLASS()
class BROKENSKY_API UBSTravelSubsystem : public UTickableWorldSubsystem, public IBSSaveSection, public IBSNetHeroSection
{
	GENERATED_BODY()

public:
	static UBSTravelSubsystem* Get(const UObject* WorldContext);

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;

	/** The destinations (read once a run). */
	static const FBSTravelData& GetData();

	// ------------------------------------------------------------------ what the map's click and the tests call

	/** The trip the map's click asks for, from the sign in his reach. On the player's own machine: checked, then the
	 *  screen goes dark and the loading screen comes; behind it he is moved (where the rules run) or the server is
	 *  asked (a joined client). False: refused (the reason is on the screen and in LastRefusal). */
	bool Travel(APawn* Hero, FName DestinationId);

	/** A test's request straight to the server, without his client's own checks (what a cheater could send). */
	void AskServer(APawn* Hero, FName DestinationId);

	/** Why he may not travel there now (none: he may), and the sign he stands at. Where the rules run this is the rule;
	 *  on a joined client it is what his client knows (the server decides). bTrip: the check of a trip under way (its
	 *  own "busy" does not count, and the reach has the slack of a hero who drifted while the screen came). */
	int32 Fare() const;
	EBSTravelRefusal Evaluate(const APawn* Hero, FName DestinationId, FName* OutFrom = nullptr, bool bTrip = false) const;

	// ------------------------------------------------------------------ what the interface and the tests read

	/** The sign in his reach that F would use (lower score is better: UBSNpcSubsystem::ReachScore); none when no sign of
	 *  the level is in reach. Slack: centimetres more than the data's reach. */
	const FBSTravelDestination* SignInReach(const APawn* Hero, double* OutScore = nullptr, float Slack = 0.f) const;

	/** Has he unlocked it (or is it open from the start)? */
	bool IsUnlocked(const APawn* Hero, FName DestinationId) const;

	/** Does the destination's sign stand in this world (an actor of the level with its tag), on any machine, the
	 *  server's too? A level without the signs (a test's level, a checkout's level before the signs were handed over)
	 *  offers no trip. */
	bool IsSignHere(FName DestinationId) const;
	int32 CountSignsInLevel() const;

	/** Rules (and the tests): unlock it for him; where the rules run for a hero played from afar, his client is told. */
	void Unlock(APawn* Hero, FName DestinationId, const TCHAR* Why);

	/** For the tests: every destination locked again but the open ones (where the rules run, and on his client). */
	void LockAll(APawn* Hero);

	/** The hero's part (made when bMake and there is none). */
	UBSTravelComponent* ComponentOf(APawn* Hero, bool bMake);
	static const UBSTravelComponent* FindComponent(const APawn* Hero);
	/** Whether a trip of his is under way (from the click until he stands at the destination): no sign is offered then. */
	static bool IsTravelling(const APawn* Hero);

	/** Words for the log and the tests. */
	static const TCHAR* RefusalWord(EBSTravelRefusal Refusal);
	/** The red line on the screen for a refusal: a whole text of the string tables (looked up where it is drawn). */
	static FString RefusalText(EBSTravelRefusal Refusal);

	/** One line about the hero: unlocked, the sign in reach, the last trip. */
	FString Describe(const APawn* Hero) const;

	/** How many signs have their name painted now, and the name's picture of one (none: not painted), for the tests. */
	int32 CountNamesPainted() const;
	UTextureRenderTarget2D* NamePicture(FName DestinationId) const;
	/** The words painted on a sign's board now (empty: none), for the tests. */
	FString PaintedWords(FName DestinationId) const;

	/** How many trips this machine has shown the vanishing or arriving of (anybody's), for the tests; of the last one, where
	 *  he vanished and arrived (feet) and which of its two effects played here. */
	int32 CountFlashesShown() const { return FlashesShown; }
	FVector LastFlashFrom = FVector::ZeroVector;
	FVector LastFlashTo = FVector::ZeroVector;
	bool bLastFlashVanished = false;
	bool bLastFlashAppeared = false;

	/** For the tests: a trip brings the loading screen although the run has it switched off (an online test's clients). */
	void SetForceCover(bool bOn) { bForceCover = bOn; }

	/** For the tests: how many names' pictures hold painted letters now (more than a share of their pixels lit). */
	int32 CountNamesInked(float MinShare = 0.01f) const;

	// IBSSaveSection "travel": the destinations unlocked.
	virtual FName GetSaveName() const override { return TEXT("travel"); }
	virtual int32 GetSaveVersion() const override { return 1; }
	virtual void WriteSave(FJsonObject& Out) const override;
	virtual void ReadSave(const FJsonObject& In, int32 SavedVersion) override;
	virtual void ResetSave() override;

	// IBSNetHeroSection "travel": the same of each player's hero, in his record on a realm server.
	virtual FName GetSectionName() const override { return GetSaveName(); }
	virtual int32 GetSectionVersion() const override { return GetSaveVersion(); }
	virtual bool IsReadyFor(const FBSNetHeroRef& Hero) const override;
	virtual bool WriteHero(const FBSNetHeroRef& Hero, FJsonObject& Out) const override;
	virtual bool ReadHero(const FBSNetHeroRef& Hero, const FJsonObject& In, int32 SavedVersion) override;
	virtual void StartHero(const FBSNetHeroRef& Hero) override;

	/** Rules: put him there on his feet, facing so. bOutGotOff: he was on a mount. (The demon's trips use it too,
	 *  demon-001.) */
	bool PlaceHero(ACharacter* Hero, const FVector& Middle, float Yaw, bool& bOutGotOff);
	/** A spot of open ground near the point, with room for him and clear of everybody (his capsule's middle). */
	bool FindSpot(const ACharacter* Hero, const FVector& Point, FVector& OutMiddle) const;

private:
	static void WriteUnlocked(const UBSTravelComponent* Part, FJsonObject& Out);
	static void ReadUnlocked(UBSTravelComponent& Part, const FJsonObject& In);
	/** A realm server: his client hears which destinations are open to him. */
	void TellAll(const APawn* Hero, UBSTravelComponent& Part);

	/** Once for the whole process: the data, the server's handler and the clients' notices. */
	static void RegisterOnce();
	static FBSTravelData& Data();
	static void LoadData();

	/** Rules: move him to the destination (everything is checked again first). True: he stands there. */
	bool Arrive(APawn* Hero, FName DestinationId, const TCHAR* Why);
	/** Refuse him, and tell him why (the red line where he plays; his client, where the rules run for him from afar, with
	 *  the destination asked for, so that his client knows which trip it was). */
	void Refuse(APawn* Hero, UBSTravelComponent* Part, EBSTravelRefusal Refusal, bool bTell, FName DestinationId = NAME_None);
	/** A joined client: the server's word and his place have both come; he faces as it said, the trip is over. */
	void FinishArrival(APawn* Hero, UBSTravelComponent* Part, bool bThere);
	/** The player's own: the trip under way is over (arrived, refused, or given up). */
	void EndTrip(UBSTravelComponent* Part, const TCHAR* How);
	/** The vanishing at From and the arriving at To (feet), seen where a player sits. */
	void ShowFlash(const FVector& From, const FVector& To, const AActor* Hero);
	/** The player's own hero: news of an unlock (a line in the chat, a sound). */
	void ShowUnlocked(const FBSTravelDestination& Destination);

	void TickFound(float DeltaTime);
	void TickTrip();
	void FindSignActors();
	void PaintNames();
	bool PaintName(FName DestinationId, const FString& Words, UTextureRenderTarget2D*& InOut);

	struct FSignLook
	{
		TWeakObjectPtr<UStaticMeshComponent> Mesh;
		TWeakObjectPtr<UMaterialInstanceDynamic> Board;
		FString Painted;
		/** Its model has no name's slot: nothing to paint (said once). */
		bool bNoSlot = false;
	};
	TMap<FName, FSignLook> Looks;
	/** Whether a sign's actor is still to be found or bound again (one went away: a level streamed out and in). */
	bool WantsLooks() const;

	/** The names' pictures, one a sign (kept alive here: the boards' materials only point at them). */
	UPROPERTY(Transient)
	TMap<FName, TObjectPtr<UTextureRenderTarget2D>> Names;

	/** The signs that stand in this world, each with its actor, and when they were last looked for (IsSignHere). */
	mutable TMap<FName, TWeakObjectPtr<const AActor>> SignsHere;
	mutable double SignsHereAt = -1000.0;

	int32 PaintedSerial = -1;
	int32 LookTries = 0;
	float SinceLookTry = 1000.f;
	float SinceFoundCheck = 0.f;
	int32 FlashesShown = 0;
	/** A board was bound, or a name could not be painted: PaintNames runs again. */
	bool bPaintWanted = false;
	bool bForceCover = false;
	/** A refusal told while the loading screen was up (the server's, after the screen came): said when it is gone. */
	FString PendingRefusal;
	bool bSectionRegistered = false;
	/** What the save had for the player's hero before he stood in the world (applied when he does). */
	TSharedPtr<FJsonObject> PendingSave;
};
