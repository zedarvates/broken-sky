#include "BSNetRealm.h"
#include "DevTools/BSDevSubsystem.h"
#include "BSGameState.h"
#include "Net/BSOdycerIsolation.h"
#include "BrokenSky.h"
#include "BSAIPlayerData.h"
#include "BSAIPlayerSettings.h"
#include "BSAIPlayerSubsystem.h"
#include "BSNetCall.h"
#include "BSNetChat.h"
#include "BSNetGuild.h"
#include "BSNetPlayerComponent.h"
#include "BSNetLine.h"
#include "BSNetRequests.h"
#include "BSNetSettings.h"
#include "BSPlayerState.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/NetworkDelegates.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameSession.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/NetworkVersion.h"
#include "Misc/Parse.h"
#include "Net/DataChannel.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

const TCHAR* const UBSNetRealm::DoorWord = TEXT("BSJoin:");

namespace
{
	constexpr double BeatSeconds = 5.0;
	/** A connection that has said nothing for so long is let go, if its player asks to come in again (a game sends something with every frame). */
	constexpr double SilentSeconds = 5.0;
	/** A player who was let in has this long to load the world and log in; his hero is let go at once when his connection is gone. */
	constexpr double LoginSeconds = 180.0;
	/** His hero's parts (his body, his unit, his bag) must be there this long after his login, or he is sent away and his
	 *  record stays as it was. */
	constexpr double LoadSeconds = 30.0;
	/** A server that ends waits this long for its last saves to be taken. */
	constexpr double EndSeconds = 20.0;
	/** More tickets asked for at once than this are no players' (the realm holds 32). */
	constexpr int32 MostAsks = 64;
	/** The service takes a body of 8 MB: a hero's record is some ten thousand letters, and one of this many is a fault. */
	constexpr int32 MostRecord = 2000000;

	/** A part's key in the record. Always in small letters: a packaged program does not keep how each name is written, it gives
	 *  back the first writing of it anywhere in the program ("Quests"). */
	FString PartWord(const IBSNetHeroSection& Section)
	{
		return Section.GetSectionName().ToString().ToLower();
	}

	/** (FString's own == leaves capitals out of account; a ticket's count.) */
	bool IsSameTicket(const FString& One, const FString& Other)
	{
		return One.Equals(Other, ESearchCase::CaseSensitive);
	}

	/** A ticket is one of the service's own: letters, digits, - and _ (a client writes the address himself). */
	bool IsTicket(const FString& Text)
	{
		if (Text.Len() < 16 || Text.Len() > 64)
		{
			return false;
		}
		for (const TCHAR Sign : Text)
		{
			if (Sign >= 128 || (!FChar::IsAlnum(Sign) && Sign != TEXT('-') && Sign != TEXT('_')))
			{
				return false;
			}
		}
		return true;
	}

	const TCHAR* WhyOf(const FBSNetAnswer& Answer)
	{
		return Answer.bCame ? *Answer.Why : TEXT("the service does not answer");
	}
}

UBSNetRealm* UBSNetRealm::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSNetRealm>() : nullptr;
}

bool UBSNetRealm::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	const UWorld* World = Cast<UWorld>(Outer);
	// (The switch with no file after it counts too: such a server lets nobody in, and never takes players without a record.)
	return Super::ShouldCreateSubsystem(Outer) && World && World->IsGameWorld() && IsRunningDedicatedServer() && FCString::Stristr(FCommandLine::Get(), TEXT("-BSRealmFile"));
}

TStatId UBSNetRealm::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSNetRealm, STATGROUP_Tickables);
}

double UBSNetRealm::Now()
{
	return FPlatformTime::Seconds();   // the service's times are real ones: not the world's, which a test may slow
}

FString UBSNetRealm::FRecord::Text() const
{
	FString Out;
	FJsonSerializer::Serialize(Sections.ToSharedRef(), TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out));
	return Out;
}

bool UBSNetRealm::FRecord::IsSame(const FRecord& Other) const
{
	return Level == Other.Level && Place.Equals(Other.Place, ESearchCase::CaseSensitive) && (Sections == Other.Sections || Text().Equals(Other.Text(), ESearchCase::CaseSensitive));
}

void UBSNetRealm::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	FBSNetRequests::MayCount({ TEXT("realm.let_in"), TEXT("realm.saved"), TEXT("realm.left"), TEXT("realm.save_again"), TEXT("realm.save_waits"), TEXT("realm.sent_away"), TEXT("realm.silent_let_go"),
		TEXT("realm.door_no_ticket"), TEXT("realm.door_ticket_used"), TEXT("realm.door_ticket_unknown"), TEXT("realm.door_ticket_old"), TEXT("realm.door_realm_down"),
		TEXT("realm.door_wrong_realm"), TEXT("realm.door_open_line") });
	FString File;
	FParse::Value(FCommandLine::Get(), TEXT("-BSRealmFile="), File);
	FParse::Value(FCommandLine::Get(), TEXT("-BSRealmStopFile="), StopFile);
	FParse::Value(FCommandLine::Get(), TEXT("-BSRealmRestartFile="), RestartFile);
	FParse::Value(FCommandLine::Get(), TEXT("-BSRealmStateFile="), StateFile);
	AnsweredAt = Now();
	TeardownHandle = FWorldDelegates::OnWorldBeginTearDown.AddUObject(this, &UBSNetRealm::NoteTeardown);
	const TSharedPtr<FJsonObject> Caller = FBSNetCall::ReadCallerFile(File);
	if (!Caller.IsValid() || !Caller->TryGetNumberField(TEXT("realm"), Realm) || !Caller->TryGetStringField(TEXT("key"), Key))
	{
		// Told to be a realm of the service and not able to: it lets nobody in, rather than play on with no record.
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: the caller's file of this realm cannot be read (-BSRealmFile=): nobody is let in"));
		bOver = true;
		return;
	}
	Port = FBSNetCall::GetPort();
	// This process of the realm: the time it started (milliseconds since 1970) and a random part. The program's start, not the
	// world's: of two processes the one started later is the realm's, however long each took to load the zone.
	static FString OfThisProcess;
	if (OfThisProcess.IsEmpty())
	{
		const FDateTime Start = FDateTime::UtcNow() - FTimespan::FromSeconds(FPlatformTime::Seconds() - GStartTime);
		OfThisProcess = FString::Printf(TEXT("%013lld-%s"), (Start - FDateTime(1970, 1, 1)).GetTicks() / ETimespan::TicksPerMillisecond, *FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower().Left(16));
	}
	Instance = OfThisProcess;
	OwnSection.Realm = this;
	RegisterSection(this, &OwnSection, 0);
	FNetDelegates::OnReceivedNetworkEncryptionToken.BindUObject(this, &UBSNetRealm::GiveLineKey);
	UE_LOG(LogBrokenSky, Display, TEXT("Realm: this server is realm %d of the accounts service at 127.0.0.1:%d"), Realm, Port);
}

void UBSNetRealm::Deinitialize()
{
	FWorldDelegates::OnWorldBeginTearDown.Remove(TeardownHandle);
	if (FNetDelegates::OnReceivedNetworkEncryptionToken.IsBoundToObject(this))
	{
		FNetDelegates::OnReceivedNetworkEncryptionToken.Unbind();
	}
	Super::Deinitialize();
}

void UBSNetRealm::RegisterSection(UObject* Owner, IBSNetHeroSection* Section, int32 Order)
{
	if (!Owner || !Section)
	{
		return;
	}
	const FName Name = Section->GetSectionName();
	const FString Word = PartWord(*Section);
	if (Heroes.Num() > 0)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: the part '%s' of a hero's record came after the first hero: it is left out"), *Word);
		return;
	}
	bool bWordGood = !Name.IsNone() && Word.Len() <= 32 && Word.Len() > 0 && Word[0] >= TEXT('a') && Word[0] <= TEXT('z');
	for (const TCHAR Sign : Word)
	{
		bWordGood = bWordGood && ((Sign >= TEXT('a') && Sign <= TEXT('z')) || (Sign >= TEXT('0') && Sign <= TEXT('9')) || Sign == TEXT('_'));
	}
	Parts.RemoveAll([](const FSection& Part) { return !Part.Owner.IsValid(); });
	if (!bWordGood || Section->GetSectionVersion() < 1 || Parts.Num() >= 32)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: the part '%s' of a hero's record is left out (a name of small letters, digits and _; a version from 1; 32 parts at most)"), *Word);
		return;
	}
	if (Parts.ContainsByPredicate([Name](const FSection& Part) { return Part.Section->GetSectionName() == Name; }))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: two parts of a hero's record have the name '%s'; the second is left out"), *Word);
		return;
	}
	Parts.Add({ Owner, Section, Order });
	Parts.StableSort([](const FSection& A, const FSection& B) { return A.Order < B.Order; });
}

TSharedRef<FJsonObject> UBSNetRealm::Call() const
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetNumberField(TEXT("realm"), Realm);
	Body->SetStringField(TEXT("key"), Key);
	Body->SetStringField(TEXT("instance"), Instance);
	return Body;
}

void UBSNetRealm::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	const double Time = Now();
	if (!StateFile.IsEmpty())
	{
		TickState(Time);
	}
	if (!bEnding && !bOver && RestartAt > 0) TickRestart(Time);
	if (!bEnding && !StopFile.IsEmpty() && Time >= NextStopLook)
	{
		NextStopLook = Time + 1.0;
		LookForStop();
	}
	if (bOver)
	{
		if (EndAt > 0.0 && Time >= EndAt)
		{
			EndAt = 0.0;
			FPlatformMisc::RequestExit(false, TEXT("UBSNetRealm: the realm was taken from this process, or never began, and it was asked to end"));
		}
		return;
	}
	if (Instance.IsEmpty())
	{
		return;
	}
	WatchTheDoor(Time);
	PumpOperations();
	if (!bReady && !bHelloOnWay && Time >= NextHello)
	{
		SayHello();
	}
	if (bReady && Time >= NextBeat)
	{
		NextBeat = Time + BeatSeconds;
		SendBeat();
	}
	if (bEnding && EndAt > 0.0 && Time >= EndAt)
	{
		// Not before every hero is written, however long the service is away: nobody plays here any more, so waiting costs
		// nothing. (Whoever will not wait ends the process: server/realms.py stop --now.)
		if (Heroes.Num() == 0 && Asks.Num() == 0 && Operations.IsEmpty())
		{
			EndAt = 0.0;
			FPlatformMisc::RequestExit(false, TEXT("UBSNetRealm: the realm was asked to end"));
		}
		else if (Time >= NextStopLook)
		{
			NextStopLook = Time + 10.0;
			UE_LOG(LogBrokenSky, Warning, TEXT("Realm: this server ends when %d hero(es) are written and %d ticket(s) answered"), Heroes.Num(), Asks.Num());
		}
	}
	for (const FAskPtr& Ask : TArray<FAskPtr>(Asks))
	{
		if (Ask->NextTry > 0.0 && Time >= Ask->NextTry)
		{
			AskTicket(Ask);
		}
	}
	for (const FHeroPtr& Hero : TArray<FHeroPtr>(Heroes))
	{
		if (Heroes.Contains(Hero))
		{
			TickHero(Hero);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------
// The realm itself: its hello, its beat, and its end.

void UBSNetRealm::SayHello()
{
	// Where another program has the port the engine listens on the next free one, and nobody would look for the realm there
	// (a server nobody wrote down, whose launcher died, has it still). It ends before it takes the realm from anybody.
	int32 Wanted = 0;
	UNetDriver* Driver = GetWorld()->GetNetDriver();
	const FString Listens = Driver ? Driver->LowLevelGetNetworkNumber() : FString();   // (the address it has: "127.0.0.1:7777")
	int32 Colon = INDEX_NONE;
	const int32 Has = Listens.FindLastChar(TEXT(':'), Colon) ? FCString::Atoi(*Listens.Mid(Colon + 1)) : 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("-port="), Wanted) && Wanted > 0 && Has > 0 && Wanted != Has)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: another program has port %d (this server listens on %d, where nobody looks for realm %d): it ends"), Wanted, Has, Realm);
		bOver = true;
		EndAt = Now();
		return;
	}
	FString Name = TEXT("Local");
	FParse::Value(FCommandLine::Get(), TEXT("-BSRealm="), Name);
	// The address a player opens: the one this server was told of, else this machine and its port.
	FString Address;
	if (!FParse::Value(FCommandLine::Get(), TEXT("-BSRealmAddress="), Address))
	{
		Address = FString::Printf(TEXT("127.0.0.1:%d"), GetWorld()->URL.Port);
	}
	const TSharedRef<FJsonObject> Body = Call();
	Body->SetStringField(TEXT("name"), Name.Left(64));
	Body->SetStringField(TEXT("address"), Address.Left(128));
	Body->SetNumberField(TEXT("limit"), FMath::Clamp(UBSNetSettings::Get()->RealmLimit, 1, 200));
	Body->SetStringField(TEXT("build"), FString::Printf(TEXT("%u"), FNetworkVersion::GetLocalNetworkVersion()));
	// The names its AI players go by: a player's hero cannot take one of them.
	TArray<TSharedPtr<FJsonValue>> Names;
	const UBSAIPlayerSettings* Crowd = UBSAIPlayerSettings::Get();
	if (Crowd && Crowd->bOnServer)
	{
		FBSAIPlayerData Data;
		FString Error;
		if (BSAIPlayerDataIO::LoadRoster(BSAIPlayerDataIO::DataPath(Crowd->RosterFile), Data, Error))
		{
			for (const FBSAIRosterEntry& Entry : Data.Roster)
			{
				if (!Entry.Identity.Name.IsEmpty() && Entry.Identity.Name.Len() <= 64 && Names.Num() < 2000)
				{
					Names.Add(MakeShared<FJsonValueString>(Entry.Identity.Name));
				}
			}
		}
	}
	const int32 NameCount = Names.Num();
	Body->SetArrayField(TEXT("ai_names"), Names);
	bHelloOnWay = true;
	const TWeakObjectPtr<UBSNetRealm> Self(this);
	FBSNetCall::Post(Port, TEXT("/realm/hello"), Body, [Self, NameCount](const FBSNetAnswer& Answer)
	{
		UBSNetRealm* This = Self.Get();
		if (!This || This->bOver)
		{
			return;
		}
		This->bHelloOnWay = false;
		This->NextHello = Now() + BeatSeconds;
		if (Answer.bOk)
		{
			This->LastVisit = FMath::Max(This->LastVisit, Answer.Int(TEXT("visits")));
			This->bReady = true;
			if (UBSDevSubsystem* Dev = UBSDevSubsystem::Get(This)) Dev->StartRealmAddons(This->Realm);
			This->AnsweredAt = Now();
			This->NextBeat = Now() + BeatSeconds;
			const TArray<TSharedPtr<FJsonValue>>* Clash = nullptr;
			const int32 Both = Answer.Body->TryGetArrayField(TEXT("clash"), Clash) ? Clash->Num() : 0;
			TArray<FString> Players;   // (a hero made before the AI player of his name: a new build's roster may bring one)
			for (int32 Index = 0; Index < Both; ++Index)
			{
				Players.Add((*Clash)[Index]->AsString());
			}
			if (UBSAIPlayerSubsystem* TheCrowd = Both > 0 ? UBSAIPlayerSubsystem::Get(This) : nullptr)
			{
				TheCrowd->LeaveNamesTo(Players);
			}
			UE_LOG(LogBrokenSky, Display, TEXT("Realm: the accounts service knows realm %d now: players may come in (%d names of AI players kept from them, %d of those are a player's already)"), This->Realm, NameCount, Both);
			return;
		}
		if (!This->HandleRealmRefusal(Answer))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Realm: no hello yet (%s): said again in %.0f s"), WhyOf(Answer), BeatSeconds);
		}
	});
}

void UBSNetRealm::SendBeat()
{
	const TSharedRef<FJsonObject> Body = Call();
	TArray<TSharedPtr<FJsonValue>> Ids;
	for (const FHeroPtr& Hero : Heroes)
	{
		Ids.Add(MakeShared<FJsonValueNumber>(static_cast<double>(Hero->Id)));
	}
	Body->SetArrayField(TEXT("heroes"), Ids);
	// The highest visit up to which every answer is here: none past the last one known when a ticket still unanswered was
	// first asked for (its hero may be in by now, and this realm does not know of him).
	int64 UpTo = LastVisit;
	for (const FAskPtr& Ask : Asks)
	{
		UpTo = FMath::Min(UpTo, Ask->VisitsThen);
	}
	Body->SetNumberField(TEXT("upto"), static_cast<double>(UpTo));
	const TWeakObjectPtr<UBSNetRealm> Self(this);
	FBSNetCall::Post(Port, TEXT("/realm/beat"), Body, [Self](const FBSNetAnswer& Answer)
	{
		UBSNetRealm* This = Self.Get();
		if (This)
		{
			This->bAway = !Answer.bCame || Answer.Why == TEXT("unavailable");
			This->AnsweredAt = This->bAway ? This->AnsweredAt : Now();
		}
		if (This && !This->bOver && !Answer.bOk && !This->HandleRealmRefusal(Answer))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Realm: a beat was not taken (%s)"), WhyOf(Answer));
		}
		if (This && !This->bOver && !This->bEnding && Answer.bOk)
		{
			This->LetSilentGo(Answer);
		}
	}, static_cast<float>(BeatSeconds));
}

void UBSNetRealm::LetSilentGo(const FBSNetAnswer& Answer)
{
	const TArray<TSharedPtr<FJsonValue>>* Back = nullptr;
	if (!Answer.Body.IsValid() || !Answer.Body->TryGetArrayField(TEXT("back"), Back))
	{
		return;
	}
	for (const TSharedPtr<FJsonValue>& Each : *Back)
	{
		// (The visit he asked in, not only his name: an answer that was long on its way closes no later visit of his.)
		const TSharedPtr<FJsonObject>* About = nullptr;
		int64 Id = 0;
		int64 Visit = 0;
		const FHeroPtr* Found = Each.IsValid() && Each->TryGetObject(About) && (*About)->TryGetNumberField(TEXT("hero"), Id) && (*About)->TryGetNumberField(TEXT("visit"), Visit)
			? Heroes.FindByPredicate([Id, Visit](const FHeroPtr& Hero) { return Hero->Id == Id && Hero->Visit == Visit; }) : nullptr;
		const FHeroPtr Hero = Found ? *Found : nullptr;
		APlayerController* Player = Hero.IsValid() && !Hero->bLeaving ? Hero->Player.Get() : nullptr;
		bool bBanned = false;
		if (Hero && (*About)->TryGetBoolField(TEXT("banned"), bBanned) && bBanned)
		{
			if (Player) SendAway(Player, TEXT("realm_banned"));
			else Hero->bLeaving = true;
			continue;
		}
		const UNetConnection* Line = Player ? Player->GetNetConnection() : nullptr;
		const double Silent = Line && Line->Driver ? Line->Driver->GetElapsedTime() - Line->LastReceiveTime : 0.0;
		if (Silent < SilentSeconds)
		{
			continue;   // (he plays: the second entry stays refused)
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Realm: %s's player asks to come in again, and his connection has said nothing for %.1f s: it is closed now"), *Hero->Identity.Name, Silent);
		FBSNetRequests::Count(TEXT("realm.silent_let_go"));
		SendAway(Player, TEXT("not_here"));
	}
}

bool UBSNetRealm::HandleRealmRefusal(const FBSNetAnswer& Answer)
{
	if (Answer.Why == TEXT("realm_refused") || Answer.Why == TEXT("realm_replaced"))
	{
		EndRealm(Answer.Why);
		return true;
	}
	if (Answer.Why == TEXT("realm_unknown"))
	{
		// The service has not heard this process's hello: it is said again.
		if (bReady)
		{
			bReady = false;
			NextHello = 0.0;
			UE_LOG(LogBrokenSky, Warning, TEXT("Realm: the accounts service does not know realm %d any more: hello is said again"), Realm);
		}
		return true;
	}
	return false;
}

void UBSNetRealm::EndRealm(const FString& Why)
{
	if (bOver)
	{
		return;
	}
	bOver = true;
	bTaken = true;
	bReady = false;
	EndAt = Now() + 2.0;   // (the players' last word is on its way)
	UE_LOG(LogBrokenSky, Error, TEXT("Realm: the service took realm %d from this process (%s): every player is sent away, nothing more is written, and the process ends"), Realm, *Why);
	const TArray<FAskPtr> Asked = MoveTemp(Asks);
	const TArray<FHeroPtr> Had = MoveTemp(Heroes);
	Asks.Reset();
	Heroes.Reset();
	for (const FAskPtr& Ask : Asked)
	{
		Ask->OnComplete.ExecuteIfBound(FString(DoorWord) + TEXT("realm_down"));
	}
	for (const FHeroPtr& Hero : Had)
	{
		SendAway(Hero->Player.Get(), TEXT("realm_down"));
	}
}

void UBSNetRealm::LookForStop()
{
	FString Words;
	if (!IFileManager::Get().FileExists(*StopFile) || !FFileHelper::LoadFileToString(Words, *StopFile))
	{
		return;
	}
	// "stop", or nothing in it: now. "stop 1765607400": at that second since 1970, and until then the players are told how
	// long is left. Anything else is no word this server knows: it goes on.
	TArray<FString> Said;
	Words.ParseIntoArrayWS(Said);
	const bool bThen = Said.Num() == 2;
	bool bKnown = Said.Num() <= 2 && (Said.IsEmpty() || Said[0].Equals(TEXT("stop"), ESearchCase::CaseSensitive)) && (!bThen || Said[1].Len() <= 12);
	for (int32 Index = 0; bKnown && bThen && Index < Said[1].Len(); ++Index)
	{
		bKnown = FChar::IsDigit(Said[1][Index]);
	}
	if (!bKnown)
	{
		if (!StopFileWrong.Equals(Words, ESearchCase::CaseSensitive))   // (each wrong file is said once)
		{
			StopFileWrong = Words;
			UE_LOG(LogBrokenSky, Error, TEXT("Realm: the stop file says neither \"stop\" nor \"stop <seconds since 1970>\": this server goes on"));
		}
		return;
	}
	const int64 Left = (bThen ? FCString::Atoi64(*Said[1]) : 0) - FDateTime::UtcNow().ToUnixTimestamp();
	if (Left <= 0)
	{
		CloseRealm();
		return;
	}
	if (!bEndTold)
	{
		bEndTold = true;
		UE_LOG(LogBrokenSky, Display, TEXT("Realm: this server is to end in %lld s: its players are told"), Left);
	}
	// Each hero hears it at once (or when he comes in), and again each time the time left falls to the next of these.
	int32 Step = MAX_int32;
	for (const int32 Each : { 3600, 1800, 600, 300, 120, 60, 30, 10 })
	{
		Step = Left <= Each ? Each : Step;
	}
	for (const FHeroPtr& Hero : Heroes)
	{
		if (Hero->bLoaded && !Hero->bLeaving && Hero->Player.IsValid() && (Hero->ToldOfEnd == 0 || Hero->ToldOfEnd > Step))
		{
			Hero->ToldOfEnd = Step;
			FBSNetChat::TellOfEnd(Hero->Player.Get(), static_cast<int32>(FMath::Min<int64>(Left, MAX_int32)));
		}
	}
}

bool UBSNetRealm::Announce(const FString& Words)
{
	if (!bReady || bEnding || bOver || Words.IsEmpty()) return false;
	int32 Sent = 0;
	for (const FHeroPtr& Hero : Heroes)
	{
		if (!Hero->bLoaded || Hero->bLeaving || !Hero->Player.IsValid()) continue;
		FBSNetRequests::Notify(Hero->Player.Get(), TEXT("chat.realm_notice"), FBSNetArgs().SetText(Words));
		++Sent;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("RealmNotice recipients=%d chars=%d"), Sent, Words.Len());
	return Sent > 0;
}

bool UBSNetRealm::MaintenanceBlocks(const FHeroPtr& Hero) const
{
	return !MaintenanceGrants.IsEmpty() && !MaintenanceGrants.Contains(FString::Printf(TEXT("%d:%lld"), Realm, Hero->Id));
}

bool UBSNetRealm::SetMaintenance(bool bEnable, const TSet<FString>& Grants)
{
	if (bEnding || bOver || !bReady || bEnable == !MaintenanceGrants.IsEmpty() || Grants.IsEmpty()) return false;
	if (bEnable) MaintenanceGrants = Grants;
	else MaintenanceGrants.Reset();
	Announce(bEnable ? TEXT("Maintenance: new player connections are paused.") : TEXT("Maintenance ended. Players can join again."));
	return true;
}

bool UBSNetRealm::ScheduleRestart(int32 Seconds)
{
	if (!bReady || bEnding || bOver || RestartFile.IsEmpty() || bEndTold) return false;
	if (Seconds == 0 && RestartAt > 0)
	{
		RestartAt = 0;
		Announce(TEXT("Scheduled restart cancelled."));
		return true;
	}
	if (RestartAt > 0 || (Seconds != 30 && Seconds != 300 && Seconds != 900)) return false;
	RestartAt = Now() + Seconds;
	LastRestartNotice = Seconds;
	Announce(FString::Printf(TEXT("Server restart in %d s. Your hero will be saved."), Seconds));
	return true;
}

void UBSNetRealm::TickRestart(double Time)
{
	if (bEndTold) { RestartAt = 0; return; }
	const int32 Left = FMath::CeilToInt(RestartAt - Time);
	if (Left <= 0)
	{
		bRestartDue = true;
		RestartAt = 0;
		CloseRealm();
		return;
	}
	for (int32 Step : { 300, 60, 30, 10, 5 })
	{
		if (Left <= Step && LastRestartNotice > Step)
		{
			LastRestartNotice = Left;
			Announce(FString::Printf(TEXT("Server restart in %d s. Your hero will be saved."), Left));
			break;
		}
	}
}

bool UBSNetRealm::SaveOnlineHeroes()
{
	if (ManualLeft || bEnding || bOver || !bReady || bAway) return false;
	ManualTotal = ManualFailed = 0;
	for (const FHeroPtr& Hero : Heroes)
	{
		if (!Hero->bLoaded || Hero->bLeaving || !Hero->Player.IsValid()) continue;
		Hero->bManualQueued = Hero->bSaveWanted = true;
		++ManualTotal;
	}
	ManualLeft = ManualTotal;
	UE_LOG(LogBrokenSky, Display, TEXT("RealmSave requested=%d"), ManualTotal);
	return ManualTotal > 0;
}

void UBSNetRealm::FinishManualSave(const FHeroPtr& Hero, bool bSuccess)
{
	if (!Hero->bManualSent && !Hero->bManualQueued) return;
	Hero->bManualSent = Hero->bManualQueued = false;
	if (!bSuccess) ++ManualFailed;
	UE_LOG(LogBrokenSky, Display, TEXT("RealmSave hero=%lld record=%lld confirmed=%d"), Hero->Id, Hero->Version, bSuccess);
	if (--ManualLeft == 0)
	{
		LastManualSave = FString::Printf(TEXT("%d/%d  %s UTC"), ManualTotal - ManualFailed, ManualTotal, *FDateTime::UtcNow().ToString(TEXT("%H:%M:%S")));
		UE_LOG(LogBrokenSky, Display, TEXT("RealmSave finished=%d failed=%d"), ManualTotal, ManualFailed);
	}
}

FString UBSNetRealm::ServerStatus() const
{
	const FString Save = ManualLeft ? FString::Printf(TEXT("%d pending"), ManualLeft) : LastManualSave;
	const FString Restart = RestartFile.IsEmpty() ? TEXT("Unavailable") : RestartAt > 0 ?
		FString::Printf(TEXT("%d s"), static_cast<int32>(FMath::CeilToInt(RestartAt - Now()))) : TEXT("Idle");
	return FString::Printf(TEXT("OPS %s|%s|%s"), MaintenanceGrants.IsEmpty() ? TEXT("Open") : TEXT("Maintenance"), *Restart, *Save);
}

void UBSNetRealm::CloseRealm()
{
	// Asked to end (server/realms.py stop): nobody new comes in, every player is told and written, and then the process ends.
	bEnding = true;
	EndAt = Now() + 2.0;   // (the players' last word is on its way)
	UE_LOG(LogBrokenSky, Display, TEXT("Realm: this server was asked to end: %d player(s) are sent away and written"), Heroes.Num());
	for (const FHeroPtr& Hero : TArray<FHeroPtr>(Heroes))
	{
		if (Hero->bBound)
		{
			SendAway(Hero->Player.Get(), TEXT("realm_down"));
		}
		else
		{
			Hero->bLeaving = true;   // (let in and still on his way: his login finds the door shut, his record goes back as it came)
		}
	}
}

void UBSNetRealm::LetGo(const FHeroPtr& Hero)
{
	FinishManualSave(Hero, false);
	if (Heroes.Remove(Hero) > 0 && bEnding && Hero->bBehind)
	{
		++Behind;
	}
}

void UBSNetRealm::SendAway(APlayerController* Player, const TCHAR* Code)
{
	AGameModeBase* Mode = GetWorld() ? GetWorld()->GetAuthGameMode() : nullptr;
	if (Player && Mode && Mode->GameSession)
	{
		PlayerLeaves(Player);   // (the engine takes his body away before it tells him)
		FBSNetRequests::Count(TEXT("realm.sent_away"));
		Mode->GameSession->KickPlayer(Player, FText::AsCultureInvariant(FString(DoorWord) + Code));
	}
}

void UBSNetRealm::NoteTeardown(UWorld* World)
{
	if (World != GetWorld() || bOver || Instance.IsEmpty())
	{
		if (World == GetWorld())
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Realm: this server ends; %s"), bTaken ? TEXT("the realm is another process's") : TEXT("no hero was its own"));
		}
		return;
	}
	// The server ends in good order: nobody new comes in, and every hero is written for the last time while his body still
	// stands.
	bEnding = true;
	for (const FHeroPtr& Hero : TArray<FHeroPtr>(Heroes))
	{
		if (Hero->bBound && !Hero->bLeaving)
		{
			PlayerLeaves(Hero->Player.Get());
		}
		Hero->bLeaving = true;
	}
	// (More than once: a save was on its way for some, and their leave goes after its answer; an answer was lost and the same
	// goes again; a ticket's answer came only now, and its hero is let go. Until all are written, or the service has not
	// answered for this long.)
	for (const double Until = Now() + EndSeconds; (Heroes.Num() > 0 || Asks.Num() > 0 || !Operations.IsEmpty()) && !bOver && Now() < Until;)
	{
		for (const FHeroPtr& Hero : TArray<FHeroPtr>(Heroes))
		{
			Hero->bLeaving = true;
			if (!Hero->bInFlight)
			{
				SendRecord(Hero);
			}
		}
		for (const FAskPtr& Ask : TArray<FAskPtr>(Asks))
		{
			if (Ask->NextTry > 0.0)
			{
				AskTicket(Ask);
			}
		}
		PumpOperations();
		FBSNetCall::Flush();
		if (Heroes.Num() > 0 || Asks.Num() > 0 || !Operations.IsEmpty())
		{
			FPlatformProcess::Sleep(0.2f);
		}
	}
	if (bTaken)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: the server ends; the realm was taken from it while its heroes were being written"));
	}
	else if (Heroes.Num() > 0 || Asks.Num() > 0 || !Operations.IsEmpty() || Behind > 0)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: the server ends with %d hero(es) not written for the last time, %d written as they were before, %d ticket(s) not answered"),
			Heroes.Num(), Behind, Asks.Num());
	}
	else
	{
		if (bRestartDue && !RestartFile.IsEmpty() && (StopFile.IsEmpty() || !IFileManager::Get().FileExists(*StopFile)))
		{
			if (!FFileHelper::SaveStringToFile(TEXT("restart"), *RestartFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
				{ UE_LOG(LogBrokenSky, Error, TEXT("Realm: could not signal the restart supervisor")); }
			else UE_LOG(LogBrokenSky, Display, TEXT("RealmRestart drained and signalled"));
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Realm: this server ends; every hero is written"));   // (server/realms.py looks for this line)
	}
	bOver = true;
}

// ---------------------------------------------------------------------------------------------------------------
// The door: the line and its key, a ticket, its answer, and the login that takes it.

void UBSNetRealm::GiveLineKey(const FString& Line, const FOnEncryptionKeyResponse& Delegate)
{
	// (The delegate is the connection's own; a refused one never hears it, and is closed with one of our words.)
	const TWeakObjectPtr<UNetConnection> His(Cast<UNetConnection>(const_cast<UObject*>(Delegate.GetUObject())));
	const auto Refuse = [His](const FString& Why)
	{
		FBSNetRequests::Count(*FString::Printf(TEXT("realm.door_%s"), *Why));
		UE_LOG(LogBrokenSky, Display, TEXT("Realm: a player is not let in (%s), by the name of his line"), *Why);
		if (UNetConnection* Connection = His.Get(); Connection && Connection->GetConnectionState() != USOCK_Closed)
		{
			FString Word = FString(DoorWord) + Why;
			FNetControlMessage<NMT_Failure>::Send(Connection, Word);
			Connection->FlushNet(true);
			Connection->Close();
		}
	};
	if (bOver || bEnding || !bReady || bAway || LinesAsked >= MostAsks)
	{
		Refuse(TEXT("realm_down"));
		return;
	}
	if (!FBSNetLine::IsName(Line))
	{
		Refuse(TEXT("ticket_unknown"));
		return;
	}
	const double Time = Now();
	Lines.RemoveAll([Time](const FLine& One) { return Time - One.At > 120.0; });
	if (Lines.ContainsByPredicate([&Line, &His](const FLine& One) { return One.Name == Line || One.Connection == His; }))
	{
		Refuse(TEXT("ticket_used"));
		return;
	}
	Lines.Add({ Line, His, Time });
	++LinesAsked;
	const TSharedRef<FJsonObject> Body = Call();
	Body->SetStringField(TEXT("line"), Line);
	const TWeakObjectPtr<UBSNetRealm> Self(this);
	FBSNetCall::Post(Port, TEXT("/realm/line"), Body, [Self, Delegate, Refuse, Line, His](const FBSNetAnswer& Answer)
	{
		UBSNetRealm* This = Self.Get();
		if (!This || This->bOver)
		{
			return;
		}
		--This->LinesAsked;
		const FEncryptionKeyResponse Response = FBSNetLine::ReadKey(Answer.Text(TEXT("line_key")));
		if (Answer.bOk && Response.Response == EEncryptionResponse::Success)
		{
			// (Closed meanwhile: the name is used up, and nobody is there to hear.)
			if (His.IsValid() && His->GetConnectionState() != USOCK_Closed)
			{
				Delegate.ExecuteIfBound(Response);
			}
			return;
		}
		This->Lines.RemoveAll([&Line](const FLine& One) { return One.Name == Line; });
		Refuse(Answer.Why.StartsWith(TEXT("ticket_")) || Answer.Why == TEXT("wrong_realm") ? Answer.Why : FString(TEXT("realm_down")));
		This->HandleRealmRefusal(Answer);
	});
}

void UBSNetRealm::WatchTheDoor(double Time)
{
	const UNetDriver* Driver = GetWorld()->GetNetDriver();
	if (!Driver)
	{
		return;
	}
	const UBSNetSettings* Set = UBSNetSettings::Get();
	TArray<UNetConnection*> Waiting;
	for (UNetConnection* Connection : Driver->ClientConnections)
	{
		// (RequestURL comes with the login. From then on the ticket decides.)
		if (Connection && Connection->GetConnectionState() == USOCK_Open && Connection->ClientLoginState == EClientLoginState::LoggingIn && Connection->RequestURL.IsEmpty())
		{
			Waiting.Add(Connection);
		}
	}
	// The newest first: a true game is through in a moment, so whoever fills the door closes only his own.
	Waiting.Sort([](const UNetConnection& A, const UNetConnection& B) { return A.GetConnectTime() > B.GetConnectTime(); });
	TMap<FString, int32> From;
	int32 Kept = 0;
	for (UNetConnection* Connection : Waiting)
	{
		int32& OfHis = From.FindOrAdd(Connection->LowLevelGetRemoteAddress(false));
		if (Kept >= Set->DoorMost || OfHis >= Set->DoorPerAddress || Driver->GetElapsedTime() - Connection->GetConnectTime() > Set->DoorSeconds)
		{
			Connection->Close();
			++DoorClosed;
			continue;
		}
		++OfHis;
		++Kept;
	}
	if (DoorClosed > DoorTold && Time >= DoorToldAt + 10.0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Realm: %d connection(s) never said who they are, and were closed (%d since the start)"), DoorClosed - DoorTold, DoorClosed);
		DoorTold = DoorClosed;
		DoorToldAt = Time;
	}
}

bool UBSNetRealm::IsLineShut(const FString& Ticket) const
{
	const UNetDriver* Driver = GetWorld()->GetNetDriver();
	const auto Shows = [&Ticket](const UNetConnection* Connection)
	{
		int32 Mark = INDEX_NONE;
		return Connection && Connection->GetConnectionState() != USOCK_Closed && Connection->RequestURL.FindChar(TEXT('?'), Mark)
			&& IsSameTicket(UGameplayStatics::ParseOption(Connection->RequestURL.Mid(Mark), TEXT("Ticket")), Ticket);
	};
	return Driver && Driver->ClientConnections.ContainsByPredicate(Shows)
		&& !Driver->ClientConnections.ContainsByPredicate([&Shows](const UNetConnection* Connection) { return Shows(Connection) && !Connection->IsEncryptionEnabled(); });
}

void UBSNetRealm::Admit(const FString& Options, const FString& Peer, const AGameModeBase::FOnPreLoginCompleteDelegate& OnComplete)
{
	const FString Ticket = UGameplayStatics::ParseOption(Options, TEXT("Ticket"));
	const auto IsSame = [&Ticket](const auto& Other) { return IsSameTicket(Other->Ticket, Ticket); };
	const bool bOpenLine = IsTicket(Ticket) && !IsLineShut(Ticket);
	if (bOpenLine)
	{
		// (No game of ours says its ticket on such a line. It is not asked for: whoever read it on the way has a ticket nobody used.)
		FBSNetRequests::Count(TEXT("realm.door_open_line"));
		UE_LOG(LogBrokenSky, Warning, TEXT("Realm: a ticket came on a line that is not encrypted"));
	}
	const TCHAR* Refusal = bOver || bEnding || !bReady || bAway || Asks.Num() >= MostAsks ? TEXT("realm_down") : !IsTicket(Ticket) || bOpenLine ? TEXT("no_ticket")
		: Heroes.ContainsByPredicate(IsSame) || Asks.ContainsByPredicate(IsSame) ? TEXT("ticket_used") : nullptr;
	if (Refusal)
	{
		FBSNetRequests::Count(*FString::Printf(TEXT("realm.door_%s"), Refusal));
		UE_LOG(LogBrokenSky, Display, TEXT("Realm: a player is not let in (%s)"), Refusal);
		OnComplete.ExecuteIfBound(FString(DoorWord) + Refusal);
		return;
	}
	const FAskPtr Ask = MakeShared<FAsk>();
	Ask->Ticket = Ticket;
	Ask->Peer = Peer;
	Ask->VisitsThen = LastVisit;
	Ask->OnComplete = OnComplete;
	Asks.Add(Ask);
	AskTicket(Ask);
}

void UBSNetRealm::AskTicket(const FAskPtr& Ask)
{
	Ask->NextTry = 0.0;
	const TSharedRef<FJsonObject> Body = Call();
	Body->SetStringField(TEXT("ticket"), Ask->Ticket);
	// The engine supplies the transport address. Never accept a peer from travel options.
	Body->SetStringField(TEXT("peer"), Ask->Peer);
	TArray<FString> Entries;
	FPlatformMisc::GetEnvironmentVariable(TEXT("BS_REALM_ADMINS")).ParseIntoArray(Entries, TEXT(","), true);
	TArray<TSharedPtr<FJsonValue>> Exempt;
	for (const FString& Entry : Entries)
	{
		const FString Grant = Entry.TrimStartAndEnd();
		const FString Prefix = FString::Printf(TEXT("%d:"), Realm);
		const int64 Id = FCString::Atoi64(*Grant.Mid(Prefix.Len()));
		if (Id > 0 && Grant == Prefix + LexToString(Id)) Exempt.Add(MakeShared<FJsonValueNumber>(double(Id)));
	}
	Body->SetArrayField(TEXT("ip_exempt"), Exempt);
	const TWeakObjectPtr<UBSNetRealm> Self(this);
	FBSNetCall::Post(Port, TEXT("/realm/ticket"), Body, [Self, Ask](const FBSNetAnswer& Answer)
	{
		if (UBSNetRealm* This = Self.Get(); This && !This->bOver)
		{
			This->TakeTicket(Ask, Answer);
		}
	});
}

void UBSNetRealm::TakeTicket(const FAskPtr& Ask, const FBSNetAnswer& Answer)
{
	if (Answer.IsToAskAgain() || Answer.Why == TEXT("realm_unknown"))
	{
		// The answer may be lost and the hero let in all the same: the same ticket is asked for until there is an answer
		// (the contract: only then can this realm's beats cover his visit).
		HandleRealmRefusal(Answer);
		Ask->NextTry = Now() + 1.0;
		return;
	}
	Asks.Remove(Ask);
	FString Refusal = Answer.bOk ? TakeAdmission(Ask, Answer) : Answer.Why.IsEmpty() ? FString(TEXT("realm_down")) : Answer.Why;
	if (Refusal.IsEmpty() && (bEnding || MaintenanceBlocks(Heroes.Last())))
	{
		Heroes.Last()->bLeaving = true;   // (let in by the service while this server ends: let go again at once)
		Refusal = bEnding ? TEXT("realm_down") : TEXT("maintenance");
	}
	if (!Refusal.IsEmpty())
	{
		// (The code is the service's own word, one of the contract's: a fixed set.)
		FBSNetRequests::Count(*FString::Printf(TEXT("realm.door_%s"), *Refusal));
		UE_LOG(LogBrokenSky, Display, TEXT("Realm: a player is not let in (%s)"), *Refusal);
		Refusal = FString(DoorWord) + Refusal;
	}
	Ask->OnComplete.ExecuteIfBound(Refusal);
	if (!Answer.bOk)
	{
		HandleRealmRefusal(Answer);
	}
}

FString UBSNetRealm::TakeAdmission(const FAskPtr& Ask, const FBSNetAnswer& Answer)
{
	const int64 Visit = Answer.Int(TEXT("visit"));
	LastVisit = FMath::Max(LastVisit, Visit);
	if (Heroes.ContainsByPredicate([Visit](const FHeroPtr& Other) { return Other->Visit == Visit; }))
	{
		return TEXT("ticket_used");   // (a visit is acted on once)
	}
	const TSharedPtr<FJsonObject>* About = nullptr;
	const TSharedPtr<FJsonObject>* Record = nullptr;
	const TSharedPtr<FJsonObject>* Identity = nullptr;
	double Id = 0.0;
	double Version = 0.0;
	const FHeroPtr Hero = MakeShared<FHero>();
	const TSharedPtr<FJsonObject>* Sections = nullptr;
	if (!Answer.Body->TryGetObjectField(TEXT("hero"), About) || !(*About)->TryGetNumberField(TEXT("id"), Id) || !(*About)->TryGetStringField(TEXT("name"), Hero->Identity.Name)
		|| !(*About)->TryGetObjectField(TEXT("identity"), Identity) || !Answer.Body->TryGetObjectField(TEXT("record"), Record) || !(*Record)->TryGetNumberField(TEXT("version"), Version)
		|| !(*Record)->TryGetObjectField(TEXT("sections"), Sections))
	{
		// (He is in no beat's list, so the service frees him by itself.)
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: an admission of the service cannot be read"));
		return TEXT("hero_refused");
	}
	Hero->Id = static_cast<int64>(Id);
	Hero->AccountId = Answer.Int(TEXT("account"));
	Hero->Grade = Answer.Int(TEXT("grade"));
	Hero->Visit = Visit;
	Hero->Version = static_cast<int64>(Version);
	Hero->Ticket = Ask->Ticket;
	Hero->Since = Now();
	FString Race, Sex, Class;
	(*Identity)->TryGetStringField(TEXT("race"), Race);
	(*Identity)->TryGetStringField(TEXT("sex"), Sex);
	(*Identity)->TryGetStringField(TEXT("class"), Class);
	Hero->Identity.RaceId = FName(*Race.Left(64));
	Hero->Identity.bFemale = Sex == TEXT("female");
	Hero->Identity.ClassId = FName(*Class.Left(64));
	const TSharedPtr<FJsonObject>* Look = nullptr;
	const TArray<TSharedPtr<FJsonValue>>* Pieces = nullptr;
	if ((*Identity)->TryGetObjectField(TEXT("look"), Look) && (*Look)->TryGetArrayField(TEXT("pieces"), Pieces))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Pieces)
		{
			FString Piece;
			if (Hero->StartPieces.Num() < 4 && Value.IsValid() && Value->TryGetString(Piece))
			{
				Hero->StartPieces.Add(FName(*Piece.Left(64)));
			}
		}
	}
	Hero->Is.Sections = *Sections;
	double Level = 1.0;
	(*Record)->TryGetNumberField(TEXT("level"), Level);
	Hero->Is.Level = FMath::Clamp(static_cast<int32>(Level), 1, 1000);
	(*Record)->TryGetStringField(TEXT("place"), Hero->Is.Place);
	Hero->Taken = Hero->Is;
	Heroes.Add(Hero);
	FBSNetRequests::Count(TEXT("realm.let_in"));
	UE_LOG(LogBrokenSky, Display, TEXT("Realm: %s is let in (visit %lld, record %lld, %d sections)"), *Hero->Identity.Name, Hero->Visit, Hero->Version, Hero->Is.Sections->Values.Num());
	return FString();
}

FString UBSNetRealm::Bind(APlayerController* Player, const FString& Options)
{
	const FString Ticket = UGameplayStatics::ParseOption(Options, TEXT("Ticket"));
	const FHeroPtr* Found = Ticket.IsEmpty() ? nullptr : Heroes.FindByPredicate([&Ticket](const FHeroPtr& Hero) { return !Hero->bBound && !Hero->bLeaving && IsSameTicket(Hero->Ticket, Ticket); });
	if (!Player || !Found || bEnding)
	{
		return FString(DoorWord) + (bOver || bEnding ? TEXT("realm_down") : TEXT("ticket_used"));
	}
	if (MaintenanceBlocks(*Found))
	{
		(*Found)->bLeaving = true;
		return FString(DoorWord) + TEXT("maintenance");
	}
	(*Found)->Player = Player;
	(*Found)->bBound = true;
	(*Found)->Since = Now();
	return FString();
}

UBSNetRealm::FHeroPtr UBSNetRealm::FindHero(const APlayerController* Player) const
{
	const FHeroPtr* Found = Player ? Heroes.FindByPredicate([Player](const FHeroPtr& Hero) { return Hero->bBound && !Hero->bLeaving && Hero->Player.Get() == Player; }) : nullptr;
	return Found ? *Found : nullptr;
}

bool UBSNetRealm::IsOnHisWay(const FHero& Hero) const
{
	const UNetDriver* Driver = GetWorld()->GetNetDriver();
	return Driver && Driver->ClientConnections.ContainsByPredicate([&Hero](const UNetConnection* Connection)
	{
		int32 Mark = INDEX_NONE;
		return Connection && Connection->GetConnectionState() != USOCK_Closed && Connection->RequestURL.FindChar(TEXT('?'), Mark)
			&& IsSameTicket(UGameplayStatics::ParseOption(Connection->RequestURL.Mid(Mark), TEXT("Ticket")), Hero.Ticket);
	});
}

// ---------------------------------------------------------------------------------------------------------------
// A hero's record: read in, written, and written for the last time.

bool UBSNetRealm::FindParts(const FHero& Hero, FBSNetHeroRef& Out) const
{
	Out.Player = Hero.Player.Get();
	Out.State = Out.Player ? Out.Player->GetPlayerState<ABSPlayerState>() : nullptr;
	Out.Body = Out.Player ? Out.Player->GetCharacter() : nullptr;
	return Out.Player && Out.State && Out.Body;
}

void UBSNetRealm::TickHero(const FHeroPtr& Hero)
{
	const double Time = Now();
	if (Hero->bInFlight || Time < Hero->NextTry)
	{
		return;
	}
	if (Hero->bLeaving)
	{
		SendRecord(Hero);
		return;
	}
	if (!Hero->bBound || !Hero->Player.IsValid())
	{
		// Let in, and still loading the world: his connection is there. Else he never came (his program ended on the way),
		// or went without a word: his record goes back as it is, and he is free for his next entry at once.
		if (Hero->bBound || !IsOnHisWay(*Hero) || Time - Hero->Since > LoginSeconds)
		{
			Hero->bLeaving = true;
			UE_LOG(LogBrokenSky, Display, TEXT("Realm: %s was let in and is not here: let go"), *Hero->Identity.Name);
		}
		return;
	}
	const TCHAR* Waits = nullptr;
	FName WaitsFor;
	FBSNetHeroRef Ref;
	if (!FindParts(*Hero, Ref))
	{
		Waits = TEXT("no body yet");
	}
	else if (!Ref.State->HasHero())
	{
		// Who he is comes from his record, whatever his client asks for.
		UBSNetPlayerComponent* Part = Ref.Player->FindComponentByClass<UBSNetPlayerComponent>();
		FString WhyNot;
		if (!Part || !Part->TakeRecordHero(Hero->Identity, Hero->StartPieces, WhyNot))
		{
			UE_LOG(LogBrokenSky, Error, TEXT("Realm: the hero %s of the record cannot be played here (%s): his player is sent away, his record stays as it was"), *Hero->Identity.Name, *WhyNot);
			SendAway(Ref.Player, TEXT("hero_refused"));
		}
		return;   // (his unit and his bag are made from it: read into from the next frame on)
	}
	else if (!Hero->bLoaded)
	{
		for (const FSection& Part : Parts)
		{
			if (!Waits && Part.Owner.IsValid() && !Part.Section->IsReadyFor(Ref))
			{
				Waits = TEXT("not ready to read");
				WaitsFor = Part.Section->GetSectionName();
			}
		}
		if (!Waits && Parts.ContainsByPredicate([](const FSection& Part) { return !Part.Owner.IsValid(); }))
		{
			Waits = TEXT("a system that reads it is gone");
		}
		if (!Waits)
		{
			if (!LoadHero(Hero, Ref))
			{
				SendAway(Hero->Player.Get(), TEXT("hero_refused"));
			}
			return;
		}
	}
	if (Waits)
	{
		if (!Hero->bLoaded && Time - Hero->Since > LoadSeconds)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("Realm: the record of %s cannot be read into his hero (%s %s): his player is sent away, his record stays as it was"), *Hero->Identity.Name, Waits, *WaitsFor.ToString().ToLower());
			SendAway(Hero->Player.Get(), TEXT("hero_refused"));
		}
		return;
	}
	if (Hero->Sent.IsSet())
	{
		SendRecord(Hero);   // (no answer came to it: it goes again as it is)
		return;
	}
	if (Hero->bSaveWanted || Time >= Hero->NextSave)
	{
		Hero->NextTry = Time + 1.0;   // (asked for many times within a second, written once)
		if (GatherHero(*Hero, Ref))
		{
			Hero->bSaveWanted = false;
			const int32 OverrideSeconds = ABSGameState::Rule(this, TEXT("save_interval"), 0);
			Hero->NextSave = Time + (OverrideSeconds > 0 ? float(OverrideSeconds) : FMath::Max(UBSNetSettings::Get()->RealmSaveSeconds, 1.f));
			// An explicit save must receive its own acknowledgement, even for an unchanged hero.
			Hero->bManualSent = Hero->bManualQueued;
			Hero->bManualQueued = false;
			if (Hero->bManualSent || !Hero->Is.IsSame(Hero->Taken))
			{
				SendRecord(Hero);
			}
			else
			{
				Hero->SettledAt = Time;
			}
		}
	}
}

bool UBSNetRealm::LoadHero(const FHeroPtr& Hero, const FBSNetHeroRef& Ref)
{
	// Looked at whole before anything is put into his hero: one part that cannot be read keeps him out.
	TArray<TPair<const FJsonObject*, int32>> Datas;
	for (const FSection& Part : Parts)
	{
		const FString Name = PartWord(*Part.Section);
		const TSharedPtr<FJsonObject>* Section = nullptr;
		const TSharedPtr<FJsonObject>* Data = nullptr;
		double Version = 0.0;
		if (!Hero->Is.Sections->HasField(Name))
		{
			Datas.Add({ nullptr, 0 });
		}
		else if (Hero->Is.Sections->TryGetObjectField(Name, Section) && (*Section)->TryGetNumberField(TEXT("version"), Version) && (*Section)->TryGetObjectField(TEXT("data"), Data)
			&& Version >= 1.0 && Version <= Part.Section->GetSectionVersion() && Version == FMath::FloorToDouble(Version))
		{
			Datas.Add({ Data->Get(), static_cast<int32>(Version) });
		}
		else
		{
			FBSNetRequests::Count(TEXT("realm.unread"));
			UE_LOG(LogBrokenSky, Error, TEXT("Realm: the part '%s' (version %.1f, this server reads up to %d) of the record of %s cannot be read: he is not let play, his record stays as it was"),
				*Name, Version, Part.Section->GetSectionVersion(), *Hero->Identity.Name);
			return false;
		}
	}
	int32 Read = 0;
	int32 Begun = 0;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		if (!Datas[Index].Key)
		{
			Parts[Index].Section->StartHero(Ref);
			++Begun;
		}
		else if (Parts[Index].Section->ReadHero(Ref, *Datas[Index].Key, Datas[Index].Value))
		{
			++Read;
		}
		else
		{
			FBSNetRequests::Count(TEXT("realm.unread"));
			UE_LOG(LogBrokenSky, Error, TEXT("Realm: no hero can be made of the part '%s' of the record of %s: he is not let play, his record stays as it was"), *PartWord(*Parts[Index].Section), *Hero->Identity.Name);
			return false;
		}
	}
	Hero->bLoaded = true;
	if (auto* GS = GetWorld()->GetGameState<ABSGameState>()) GS->RestVisit(Hero->Id, true);
	if (UBSGuildSubsystem* Guild = UBSGuildSubsystem::Get(this))
	{
		Guild->Restore(Ref.Player);
	}
	Hero->SettledAt = Now();
	Hero->bSaveWanted = true;   // (his first record, or what a newer game adds to it, is written at once)
	FBSNetRequests::Count(TEXT("realm.hero_read"));
	UE_LOG(LogBrokenSky, Display, TEXT("Realm: the record of %s is read: %d sections read, %d begun anew; he is here for the %d. time, after %.0f s of play"), *Hero->Identity.Name, Read, Begun, Hero->Entries, Hero->SecondsBefore);
	return true;
}

bool UBSNetRealm::GatherHero(FHero& Hero, const FBSNetHeroRef& Ref)
{
	// A section no system here knows (a system that is off) is kept as it came.
	FRecord Fresh = Hero.Is;
	Fresh.Sections = MakeShared<FJsonObject>();
	Fresh.Sections->Values = Hero.Is.Sections->Values;
	for (const FSection& Part : Parts)
	{
		const TSharedRef<FJsonObject> Data = MakeShared<FJsonObject>();
		if (!Part.Owner.IsValid() || !Part.Section->WriteHero(Ref, *Data))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Realm: a part of %s cannot be said now%s%s: his record stays what it was a moment before"), *Hero.Identity.Name,
				Part.Owner.IsValid() ? TEXT(", ") : TEXT(" (its system is gone)"), Part.Owner.IsValid() ? *PartWord(*Part.Section) : TEXT(""));
			return false;
		}
		const TSharedRef<FJsonObject> Section = MakeShared<FJsonObject>();
		Section->SetNumberField(TEXT("version"), Part.Section->GetSectionVersion());
		Section->SetObjectField(TEXT("data"), Data);
		Fresh.Sections->SetObjectField(PartWord(*Part.Section), Section);
		Part.Section->WriteListed(Ref, Fresh.Level, Fresh.Place);
	}
	Fresh.Level = FMath::Clamp(Fresh.Level, 1, 1000);
	Fresh.Place = Fresh.Place.Left(128);
	Hero.Is = Fresh;
	return true;
}

int64 UBSNetRealm::LoadedAccountId(const APlayerController* Player) const
{
	const FHeroPtr Hero = FindHero(Player);
	return Hero && Hero->bLoaded ? Hero->AccountId : 0;
}

int64 UBSNetRealm::LoadedHeroId(const APlayerController* Player) const
{
	const FHeroPtr Hero = FindHero(Player);
	return Hero && Hero->bLoaded ? Hero->Id : 0;
}

int32 UBSNetRealm::StaffGrade(const APlayerController* Player, const TSet<FString>& Grants) const
{
	if (!bReady || bAway || bEnding || bOver || bTaken || Realm <= 0) return 0;
	const FHeroPtr Hero = FindHero(Player);
	if (!Hero || !Hero->bLoaded || Hero->Visit <= 0) return 0;
	if (CanInspectPlugins(Player, Grants)) return 6;
	return Hero->Grade >= 1 && Hero->Grade <= 6 ? Hero->Grade : 0;
}

void UBSNetRealm::UpdateGrade(int64 Account, int32 Grade)
{
	for (const FHeroPtr& Hero : Heroes)
		if (Hero->AccountId == Account) Hero->Grade = Grade;
}

void UBSNetRealm::AccountRequest(APlayerController* Player, const TSet<FString>& Grants, const FString& Command,
	int32 Target, const FString& Words, TFunction<void(const FBSNetAnswer&)> Done)
{
	const FHeroPtr Actor = FindHero(Player);
	if (!Actor || !StaffGrade(Player, Grants) || Operations.Num() >= 32)
	{
		Done(FBSNetAnswer());
		return;
	}
	auto Body = Call();
	const FString Prefix = FString::Printf(TEXT("%d:"), Realm);
	const FString Grant = Prefix + LexToString(Actor->Id);
	TArray<FString> Readers, Masters;
	FPlatformMisc::GetEnvironmentVariable(TEXT("BS_ACCOUNT_READERS")).ParseIntoArray(Readers, TEXT(","), true);
	FPlatformMisc::GetEnvironmentVariable(TEXT("BS_ACCOUNT_GMS")).ParseIntoArray(Masters, TEXT(","), true);
	Body->SetStringField(TEXT("role"), Readers.Contains(Grant) ? TEXT("read") : Masters.Contains(Grant) ? TEXT("gm") : TEXT("admin"));
	TArray<TSharedPtr<FJsonValue>> Staff;
	for (const FString& Entry : Grants)
	{
		const int64 Id = FCString::Atoi64(*Entry.Mid(Prefix.Len()));
		if (Id > 0 && Entry == Prefix + LexToString(Id)) Staff.Add(MakeShared<FJsonValueNumber>(double(Id)));
	}
	Body->SetArrayField(TEXT("staff"), Staff);
	Body->SetNumberField(TEXT("actor"), double(Actor->Id));
	Body->SetNumberField(TEXT("visit"), double(Actor->Visit));
	Body->SetNumberField(TEXT("target"), Target);
	Body->SetStringField(TEXT("command"), Command);
	FString Input = Words;
	if (Command == TEXT("ippreview"))
	{
		Input.Reset();
		for (auto It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* Other = It->Get();
			if (!Other || LoadedAccountId(Other) != Target || !Other->GetNetConnection()) continue;
			const FString Remote = Other->GetNetConnection()->LowLevelGetRemoteAddress(false);
			if (!Input.IsEmpty() && Input != Remote) { Input.Reset(); break; }
			Input = Remote;
		}
	}
	Body->SetStringField(TEXT("words"), Input);
	Body->SetStringField(TEXT("operation"), FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower());
	Operations.Add(FOperation{ TEXT("/realm/moderation"), Body, MoveTemp(Done) });
}

void UBSNetRealm::GuildRequest(const TCHAR* Action, const TSharedRef<FJsonObject>& Fields, TFunction<void(const FBSNetAnswer&)> Done)
{
	auto Body = Call();
	Body->Values.Append(Fields->Values);
	if (FCString::Strcmp(Action, TEXT("info")) != 0)
	{
		Body->SetStringField(TEXT("operation"), FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower());
	}
	Operations.Add(FOperation{ FString(TEXT("/realm/guild/")) + Action, Body, MoveTemp(Done) });
}

void UBSNetRealm::PumpOperations()
{
	if (bOperationPending || Operations.IsEmpty() || bOver || !bReady || Now() < RetryOperationAt) return;
	bOperationPending = true;
	const TWeakObjectPtr<UBSNetRealm> Weak(this);
	FBSNetCall::Post(Port, *Operations[0].Route, Operations[0].Body.ToSharedRef(), [Weak](const FBSNetAnswer& Answer)
	{
		auto* Self = Weak.Get();
		if (!Self || Self->bOver) return;
		Self->bOperationPending = false;
		if (Answer.IsToAskAgain() || Self->HandleRealmRefusal(Answer))
		{
			Self->RetryOperationAt = Now() + 1.;
			return;
		}
		auto Done = MoveTemp(Self->Operations[0].Done);
		Self->Operations.RemoveAt(0);
		Done(Answer);
	});
}

bool UBSNetRealm::SaveTrade(APlayerController* A, APlayerController* B, TFunction<void(bool)> Done)
{
	const FHeroPtr Left = FindHero(A), Right = FindHero(B);
	if (!bReady || bEnding || bOver || !Left || !Right || Left == Right) return false;
	FBSNetHeroRef RefA, RefB;
	for (const FHeroPtr& Hero : { Left, Right })
	{
		if (!Hero->bLoaded || Hero->bInFlight || Hero->Sent.IsSet()) return false;
	}
	if (!FindParts(*Left, RefA) || !FindParts(*Right, RefB)) return false;
	const FRecord OldA = Left->Is, OldB = Right->Is;
	if (!GatherHero(*Left, RefA) || !GatherHero(*Right, RefB) ||
		Left->Is.Text().Len() > MostRecord || Right->Is.Text().Len() > MostRecord)
	{
		Left->Is = OldA;
		Right->Is = OldB;
		return false;
	}
	const FString Operation = FGuid::NewGuid().ToString(EGuidFormats::Digits).ToLower();
	auto Body = Call();
	Body->SetStringField(TEXT("operation"), Operation);
	TArray<TSharedPtr<FJsonValue>> Records;
	for (const FHeroPtr& Hero : { Left, Right })
	{
		// TickHero, PlayerLeaves and NoteTeardown must not send either half independently.
		Hero->bInFlight = true;
		Hero->Sent = Hero->Is;
		auto Row = MakeShared<FJsonObject>();
		Row->SetNumberField(TEXT("hero"), double(Hero->Id));
		Row->SetNumberField(TEXT("visit"), double(Hero->Visit));
		Row->SetNumberField(TEXT("version"), double(Hero->Version));
		Row->SetObjectField(TEXT("sections"), Hero->Is.Sections);
		Row->SetNumberField(TEXT("level"), Hero->Is.Level);
		Row->SetStringField(TEXT("place"), Hero->Is.Place);
		Records.Add(MakeShared<FJsonValueObject>(Row));
	}
	Body->SetArrayField(TEXT("records"), Records);
	Operations.Add(FOperation{ TEXT("/realm/trade"), Body,
		[this, Left, Right, Operation, Done = MoveTemp(Done)](const FBSNetAnswer& Answer)
	{
		const TArray<TSharedPtr<FJsonValue>>* Versions = nullptr;
		int64 VA = 0, VB = 0;
		const bool bCommitted = Answer.bOk && Answer.Text(TEXT("operation")) == Operation &&
			Answer.Body->TryGetArrayField(TEXT("versions"), Versions) && Versions->Num() == 2 &&
			(*Versions)[0]->TryGetNumber(VA) && VA == Left->Version + 1 &&
			(*Versions)[1]->TryGetNumber(VB) && VB == Right->Version + 1;
		for (const FHeroPtr& Hero : { Left, Right })
		{
			if (bCommitted)
			{
				++Hero->Version;
				Hero->Taken = Hero->Sent.GetValue();
				Hero->SettledAt = Now();
				Hero->bSaveWanted = true;
			}
			else
			{
				// Never write speculative inventory after a conflict. Re-admit both from durable records.
				LetGo(Hero);
			}
			Hero->bInFlight = false;
			Hero->Sent.Reset();
		}
		Done(bCommitted);
		if (!bCommitted)
		{
			SendAway(Left->Player.Get(), TEXT("hero_refused"));
			SendAway(Right->Player.Get(), TEXT("hero_refused"));
		}
	}});
	return true;
}

void UBSNetRealm::RequestSave(const APlayerController* Player, const TCHAR* Why)
{
	if (const FHeroPtr Hero = FindHero(Player))
	{
		Hero->bSaveWanted = true;
		UE_LOG(LogBrokenSky, Verbose, TEXT("Realm: %s is to be written (%s)"), *Hero->Identity.Name, Why);
	}
}

bool UBSNetRealm::IsBeforeRecord(const APawn* Body)
{
	const UBSNetRealm* Realm = Get(Body);
	return Realm && Realm->IsArriving(Cast<APlayerController>(Body->GetController()));
}

bool UBSNetRealm::IsArriving(const APlayerController* Player) const
{
	const FHeroPtr Hero = FindHero(Player);
	return Hero.IsValid() && !Hero->bLoaded;
}

void UBSNetRealm::PlayerLeaves(APlayerController* Player)
{
	const FHeroPtr Hero = bOver ? nullptr : FindHero(Player);
	if (!Hero.IsValid())
	{
		return;
	}
	FBSNetHeroRef Ref;
	if (Hero->bLoaded && (!FindParts(*Hero, Ref) || !GatherHero(*Hero, Ref)))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: %s leaves and cannot be said whole any more: what was taken down of him last goes into his record"), *Hero->Identity.Name);
		Hero->bBehind = true;
	}
	if (Hero->bLoaded && !Hero->bLeaving)
		if (auto* GS = GetWorld()->GetGameState<ABSGameState>()) GS->RestVisit(Hero->Id, false);
	// (Not read yet: his record goes back as it came. No body any more: as it was last gathered.)
	Hero->bLeaving = true;
	Hero->NextTry = 0.0;
	if (!Hero->bInFlight)
	{
		SendRecord(Hero);
	}
}

void UBSNetRealm::SendRecord(const FHeroPtr& Hero)
{
	if (!Hero->Sent.IsSet())
	{
		if (Hero->Is.Text().Len() > MostRecord)
		{
			FinishManualSave(Hero, false);
			UE_LOG(LogBrokenSky, Error, TEXT("Realm: the record of %s is longer than the service takes: what it took last stays"), *Hero->Identity.Name);
			Hero->Is = Hero->Taken;
			Hero->bBehind |= Hero->bLeaving;
		}
		Hero->Sent = Hero->Is;
		Hero->bSentLeave = Hero->bLeaving;
		Hero->bLeaveUnheard = false;
	}
	const FRecord& Sent = Hero->Sent.GetValue();
	const TSharedRef<FJsonObject> Body = Call();
	Body->SetNumberField(TEXT("hero"), static_cast<double>(Hero->Id));
	Body->SetNumberField(TEXT("visit"), static_cast<double>(Hero->Visit));
	Body->SetNumberField(TEXT("version"), static_cast<double>(Hero->Version));
	Body->SetObjectField(TEXT("sections"), Sent.Sections);
	Body->SetNumberField(TEXT("level"), Sent.Level);
	Body->SetStringField(TEXT("place"), Sent.Place);
	Hero->bInFlight = true;
	const TWeakObjectPtr<UBSNetRealm> Self(this);
	FBSNetCall::Post(Port, Hero->bSentLeave ? TEXT("/realm/leave") : TEXT("/realm/save"), Body, [Self, Hero](const FBSNetAnswer& Answer)
	{
		if (UBSNetRealm* This = Self.Get(); This && !This->bOver)
		{
			This->TakeSaved(Hero, Answer);
		}
	});
}

void UBSNetRealm::TakeSaved(const FHeroPtr& Hero, const FBSNetAnswer& Answer)
{
	Hero->bInFlight = false;
	if (Answer.bOk || Answer.Why == TEXT("version_old"))
	{
		// Taken now; or taken before, when the answer was lost: his record of this visit is then one further on than the number
		// sent, and nothing but this very text was sent on it. (No other process can write this visit.)
		Hero->Version = Answer.Int(TEXT("version"), Hero->Version);
		Hero->Taken = Hero->Sent.GetValue();
		if (Hero->bManualSent) FinishManualSave(Hero, true);
		Hero->Sent.Reset();
		Hero->SettledAt = Now();
		if (!Answer.bOk)
		{
			FBSNetRequests::Count(TEXT("realm.save_again"));
			return;   // (a leave was not done with it: it goes now)
		}
		FBSNetRequests::Count(Hero->bSentLeave ? TEXT("realm.left") : TEXT("realm.saved"));
		UE_LOG(LogBrokenSky, Display, TEXT("Realm: %s is written%s (record %lld, level %d, visit %lld)"), *Hero->Identity.Name, Hero->bSentLeave ? TEXT(" for the last time and let go") : TEXT(""), Hero->Version, Hero->Taken.Level, Hero->Visit);
		if (Hero->bSentLeave)
		{
			LetGo(Hero);
		}
		return;
	}
	Hero->NextTry = Now() + 2.0;
	if (HandleRealmRefusal(Answer))
	{
		return;
	}
	if (Answer.Why == TEXT("not_here") || Answer.Why == TEXT("hero_unknown"))
	{
		// For a leave it is done: the leave whose answer was lost went in. For a save he is this realm's no more: nothing
		// he does here could be kept, so he does not stay.
		Hero->bBehind |= !Hero->bSentLeave || !Hero->bLeaveUnheard;
		LetGo(Hero);
		if (!Hero->bLeaving)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("Realm: the service no longer has %s in this realm (%s): his player is sent away"), *Hero->Identity.Name, *Answer.Why);
			SendAway(Hero->Player.Get(), TEXT("not_here"));
		}
		return;
	}
	if (Answer.Why == TEXT("bad_request"))
	{
		if (Hero->bManualSent) FinishManualSave(Hero, false);
		// The service does not take what one of our parts wrote, so it is not what it has. The record stays what it took last:
		// he plays on and is tried again with what he has later; one who leaves goes out with that, not shut out of his hero.
		UE_LOG(LogBrokenSky, Error, TEXT("Realm: the service does not take the record of %s: what it took last stays"), *Hero->Identity.Name);
		FBSNetRequests::Count(TEXT("realm.save_refused"));
		const bool bLastResort = Hero->bSentLeave && Hero->Sent->IsSame(Hero->Taken);
		if (Hero->bSentLeave)
		{
			Hero->bBehind |= !bLastResort;
			Hero->Is = Hero->Taken;   // (only when the leave itself is refused: what he left with has its own try)
		}
		Hero->Sent.Reset();
		Hero->NextTry = Hero->bLeaving ? 0.0 : Now() + 30.0;
		if (bLastResort)
		{
			LetGo(Hero);   // (not even that: in no beat's list any more, the service frees him by itself)
		}
		return;
	}
	Hero->bLeaveUnheard |= Hero->bSentLeave && !Answer.bCame;
	FBSNetRequests::Count(TEXT("realm.save_waits"));
	UE_LOG(LogBrokenSky, Warning, TEXT("Realm: %s was not written (%s): again in 2 s"), *Hero->Identity.Name, WhyOf(Answer));
}

// ---------------------------------------------------------------------------------------------------------------
// The realm's own section.

bool UBSNetRealm::FHeroSection::WriteHero(const FBSNetHeroRef& Ref, FJsonObject& Out) const
{
	const FHeroPtr Hero = Realm->FindHero(Ref.Player);
	if (!Hero.IsValid())
	{
		return false;
	}
	Out.SetNumberField(TEXT("entries"), Hero->Entries);
	Out.SetNumberField(TEXT("seconds"), FMath::FloorToDouble(Hero->SecondsBefore + FMath::Max(Now() - Hero->Since, 0.0)));
	return true;
}

bool UBSNetRealm::FHeroSection::ReadHero(const FBSNetHeroRef& Ref, const FJsonObject& In, int32 SavedVersion)
{
	const FHeroPtr Hero = Realm->FindHero(Ref.Player);
	if (Hero.IsValid())
	{
		// (Neither is worth keeping him out for: a missing one counts as 0.)
		double Entries = 0.0;
		double Seconds = 0.0;
		In.TryGetNumberField(TEXT("entries"), Entries);
		In.TryGetNumberField(TEXT("seconds"), Seconds);
		Hero->Entries = static_cast<int32>(FMath::Clamp(FMath::IsFinite(Entries) ? Entries : 0.0, 0.0, 1.0e9)) + 1;
		Hero->SecondsBefore = FMath::IsFinite(Seconds) ? FMath::Clamp(Seconds, 0.0, 1.0e12) : 0.0;
	}
	return Hero.IsValid();
}

void UBSNetRealm::FHeroSection::StartHero(const FBSNetHeroRef& Ref)
{
	if (const FHeroPtr Hero = Realm->FindHero(Ref.Player))
	{
		Hero->Entries = 1;
		Hero->SecondsBefore = 0.0;
	}
}
