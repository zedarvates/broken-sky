#pragma once

#include "CoreMinimal.h"
#include "BSUITypes.h"

enum class EBSAccountPage : uint8 { Local, Login, Register, Confirm, Forgot, Reset, Realms, Heroes, Servers, Retry };
enum class EBSAccountAction : uint8 { Submit, Register, Forgot, Resend, Back, Solo, Refresh, Choose, NewHero, Move, Servers, ConnectServer, Terms, Accept, Decline };
enum class EBSAccountCall : uint8 { Login, Register, Confirm, RequestReset, Reset, Resend, Realms, Heroes, Name, Create, Enter, Terms, Accept };

struct FBSRealmRow
{
	int32 Id = 0;
	FString Name;
	int32 Players = 0;
	int32 Limit = 0;
	int32 Mine = 0;
	bool bUp = false;
};

struct FBSServerRow
{
	FString Id;
	FString Name;
	FString Host = TEXT("127.0.0.1");
	int32 GamePort = 7777;
	int32 LoginPort = 8080;
	int32 QueryPort = 27015;
	FString Kind = TEXT("local");
	FString AccountsUrl;
	bool bOdycerLogin = false;
};

struct FBSAccountHero
{
	int64 Id = 0;
	FBSUIHeroChoice Choice;
	int32 Level = 1;
	bool bOnline = false;
};

/** Only the current title's view. UBSNetAccount owns the session across travel. */
struct FBSAccountTitle
{
	EBSAccountPage Page = EBSAccountPage::Local;
	FString Code;
	FString Notice;
	bool bError = false;
	bool bBusy = false;
	bool bJoining = false;
	bool bReadingTerms = false;
	bool bTermsRequired = false;
	bool bLaunchTerms = false;
	/** One explicit click for the next login attempt only. Never restored from disk. */
	FString PendingTerms;
	FString TermsRevision;
	FString TermsEdition;
	FString TermsText;
	FBSUIHeroChoice DefaultChoice;
	bool bChecking = false;
	bool bFree = false;
	double CheckAt = 0.;
	double RetryAt = 0.;
	TArray<FBSRealmRow> Realms;
	TArray<FBSAccountHero> Heroes;
	int32 Realm = INDEX_NONE;
	int32 Selected = INDEX_NONE;
	int32 Most = 0;

	// Manual server connect (local / Hostinger VPS / custom).
	// Account name only; password is intentionally cleared when changing page.
	FString ServerReturnAccount;
	bool bServerReturnAccountUntouched = false;
	TArray<FBSServerRow> Servers;
	int32 Server = INDEX_NONE;
	FString ServerHost = TEXT("127.0.0.1");
	int32 ServerPort = 7777;
	int32 ServerLoginPort = 8080;
	int32 ServerQueryPort = 27015;

	bool Active() const { return Page != EBSAccountPage::Local; }
	bool HasCode() const { return Page == EBSAccountPage::Confirm || Page == EBSAccountPage::Reset; }
	bool TwoFields() const { return Page == EBSAccountPage::Login || Page == EBSAccountPage::Register || Page == EBSAccountPage::Reset || Page == EBSAccountPage::Servers; }
	bool IsList() const { return Page == EBSAccountPage::Heroes || Page == EBSAccountPage::Realms || Page == EBSAccountPage::Servers; }
	int32 FirstVisible() const
	{
		if (Page == EBSAccountPage::Servers) return FMath::Max(0, Server - 7);
		const bool bRealms = Page == EBSAccountPage::Realms;
		return FMath::Max(0, (bRealms ? Realm : Selected) - (bRealms ? 9 : 7));
	}
	bool CanCreate() const { return Heroes.Num() < Most; }
	FString Message(double Now) const;
};
