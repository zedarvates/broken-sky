#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/NetworkDelegates.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "BSNetAccount.generated.h"

struct FBSNetAnswer;

/**
 * A player's side of the accounts service (online, stage 5; server/CONTRACT.md, "Calls from the game"): his session, the
 * calls that carry it, and the way into a realm with a ticket. The title screen's windows (piece D) use Ask and Enter
 * after login or confirmation. A development test starts a game with
 *
 *   -BSAccountFile=<callers/test-login.json> -BSAccountName=<login> -BSAccountHero=<Name,race,m|f,class> [-BSAccountRealm=1]
 *   [-BSAccountPlan=join,stay:20,leave,old,join,stay:10,quit]
 *
 * and the hero is made if the account has none of that name. The plan's words, one after the other: join (ask for a ticket
 * and go in), enter (only ask for a ticket), bad, none, old (go to the realm with a ticket nobody gave, with no ticket,
 * with the last one again), late (with a good one after 32 s, when it has ended), elsewhere (with a good one to another realm's server, the one at
 * -BSAccountAddress), open (with a good one said at once on a line that is not encrypted), say:<words> (aloud), thrown (how many packets this game threw away, BSNetLine.h), stay:<seconds>, leave, endserver (a test's word: the server ends in good order), quit. Each writes one line "Account: plan <n> <word>: <what came>".
 * There is nothing of the test login in a public build. A session, a ticket and a key are never written to the log.
 */
UCLASS()
class BROKENSKY_API UBSNetAccount : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static UBSNetAccount* Get(const UObject* WorldContext);

	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** Empty means the ordinary local title. A bad address must never fall back to a different service. */
	bool HasService() const { return !Origin.IsEmpty(); }
	/** Public bulletin. Never attaches a session or changes the account state. */
	void ReadNews(const FString& Language, TFunction<void(const FBSNetAnswer&)> Done) const;
	void Logout();
	bool IsLoggedIn() const { return !Session.IsEmpty(); }

	/** One call of the contract with this player's session in it ("/realms", "/heroes", "/name", "/heroes/create"). A "/login"
	 *  that goes well gives the session, which is kept here. */
	void Ask(const TCHAR* Route, const TSharedRef<FJsonObject>& Body, TFunction<void(const FBSNetAnswer&)> Done,
	TFunction<bool()> Current = {});

	/** Asks for a ticket for this hero and opens the realm with it. Done hears the service's answer, before the way begins;
	 *  what the realm itself refuses comes as the engine's network failure, its text "BSJoin:<code>". */
	void Enter(int64 HeroId, TFunction<void(const FBSNetAnswer&)> Done,
	TFunction<bool()> Current = {});

	/** The server's last word to this player before his connection ended: "BSJoin:<code>" from a realm's door or when it
	 *  sends him away (server/CONTRACT.md's codes, and hero_refused, not_here, no_ticket, realm_down). The engine itself
	 *  then only says that the connection closed. Empty when the server said nothing. TakeLastWord gives it once. */
	void NoteSentAway(const FString& Word);
	FString TakeLastWord() { return MoveTemp(LastWord); }

private:
	bool Tick(float DeltaTime);
	void BeginTest();
	void LoginTest();
	void FindRealm();
	void FindHero();
	void MakeHero();
	void StepPlan();
	void EndStep(const FString& What);
	/** In a while, on the game's thread: the plan's own waiting. */
	void Later(double Seconds, TFunction<void()> Do);
	/** Goes to the realm's server; the way in is what the service gave (its ticket, the line's name and key), or nothing. */
	struct FWayIn
	{
		FString Ticket;
		FString Line;
		FString LineKey;
	};
	static FWayIn WayOf(const FBSNetAnswer& Answer);
	void Travel(const FWayIn& With);
	/** The line's key is there from the connection's first moment; the ticket is said only once the server has shown that it
	 *  has the key too (BSNetLine.h). */
	void NoteConnecting(class UPendingNetGame* Pending);
	void NoteLineShut(const FOnEncryptionKeyResponse& Delegate);
	/** A world is there. One of a server that never showed that it has the key is no realm of ours, whatever it says: he leaves it. */
	void NoteWorld(UWorld* World);
	/** This game's hero stands in a realm's world, by the server's word. */
	bool IsInRealm() const;
	void NoteFailure(UWorld* World, class UNetDriver* Driver, ENetworkFailure::Type Type, const FString& Text);

	FString Origin;
	uint32 SessionGeneration = 0;
	FString Session;
	FWayIn Way;                         // the one he goes in with, or went last
	FDelegateHandle ConnectingHandle;
	FDelegateHandle WorldHandle;
	FString LastWord;
	bool bGone = false;                 // the game ends: an answer that comes now is nobody's
	FString Address;
	int64 Hero = 0;

	// ---- the test's plan
	FString TestName;
	FString Key;
	TArray<FString> HeroWords;
	int32 Realm = 1;
	TArray<FString> Plan;
	int32 Step = INDEX_NONE;
	FString Doing;                      // the word that waits: join, bad, none, old, stay, leave
	double DoingUntil = 0.0;
	double NextAt = 0.0;
	TFunction<void()> NextDo;
	FTSTicker::FDelegateHandle Ticker;
	FDelegateHandle FailureHandle;
};
