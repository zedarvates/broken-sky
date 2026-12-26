#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

/** What came back from the accounts service for one call (server/CONTRACT.md, "The form of every call"). */
struct FBSNetAnswer
{
	/** The service answered this very call (its `ask` came back). False: no answer, or one that cannot be read; the call may
	 *  have been done all the same. */
	bool bCame = false;
	bool bOk = false;
	/** The code of a refusal ("ticket_old"); empty when it is well or nothing came. */
	FString Why;
	TSharedPtr<FJsonObject> Body;

	/** Refused for a moment, or not answered: the same call may be sent again. */
	bool IsToAskAgain() const { return !bCame || Why == TEXT("unavailable") || Why == TEXT("too_fast"); }
	int64 Int(const TCHAR* Field, int64 Else = 0) const;
	FString Text(const TCHAR* Field) const;
};

/**
 * One call to the accounts service, loopback unless the title supplies an origin (online, stage 5, 12 Dec 2026): HTTP POST to 127.0.0.1, a JSON
 * body and a JSON answer. The answer comes on the game's thread, later, exactly once. What a call holds (a key, a ticket,
 * a session) is never written to the log.
 */
class BROKENSKY_API FBSNetCall
{
public:
	/** Is this one of the words a refusal may have: the contract's codes, and the realm server's own (no_ticket, hero_refused)?
	 *  Only such a word is kept, shown or written to the log: any other text may hold what nobody should read there. */
	static bool IsCode(const FString& Word);
	static void Post(int32 Port, const TCHAR* Route, const TSharedRef<FJsonObject>& Body, TFunction<void(const FBSNetAnswer&)> Done, float TimeoutSeconds = 10.f, const FString& Origin = FString(), bool bRequireHttpSuccess = false);
	/** Waits a few seconds for the calls on their way: before the program ends. */
	static void Flush();
	/** A caller's file of the service ({"realm", "key"}, or {"test_login_key"} for the test login), read once; null when it cannot be. */
	static TSharedPtr<FJsonObject> ReadCallerFile(const FString& Path);
	/** The service's port: -BSAccountsPort=, else 7700. */
	static int32 GetPort();
};
