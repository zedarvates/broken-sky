#include "BSNetAccount.h"
#include "Net/BSOdycerIsolation.h"
#include "BrokenSky.h"
#include "BSNet.h"
#include "BSNetCall.h"
#include "BSNetLine.h"
#include "BSNetSettings.h"
#include "BSNetPlayerComponent.h"
#include "BSChatSubsystem.h"
#include "BSPlayerState.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/PendingNetGame.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace
{
	/** The server's word, if it is one of ours ("BSJoin:" and a known code): only such a word is kept and written to the log. The
	 *  engine's own texts may hold an address, and with it a ticket. */
	FString WordOf(const FString& Text)
	{
		static const FString Begin = TEXT("BSJoin:");
		return Text.StartsWith(Begin, ESearchCase::CaseSensitive) && FBSNetCall::IsCode(Text.Mid(Begin.Len())) ? Text : FString();
	}
}

UBSNetAccount* UBSNetAccount::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* Game = World ? World->GetGameInstance() : nullptr;
	return Game ? Game->GetSubsystem<UBSNetAccount>() : nullptr;
}

bool UBSNetAccount::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	return Super::ShouldCreateSubsystem(Outer) && !IsRunningDedicatedServer();
}

void UBSNetAccount::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Origin = UBSNetSettings::Get()->AccountsOrigin.TrimStartAndEnd();
	if (Origin.Len() > 1)
	{
		Origin.RemoveFromEnd(TEXT("/"));
	}
	if (GEngine)
	{
		FailureHandle = GEngine->OnNetworkFailure().AddUObject(this, &UBSNetAccount::NoteFailure);
	}
	ConnectingHandle = FNetDelegates::OnPendingNetGameConnectionCreated.AddUObject(this, &UBSNetAccount::NoteConnecting);
	WorldHandle = FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &UBSNetAccount::NoteWorld);
#if !BS_PUBLIC_BUILD
	BeginTest();
#endif
}

void UBSNetAccount::Deinitialize()
{
	bGone = true;
	FTSTicker::RemoveTicker(Ticker);
	if (GEngine)
	{
		GEngine->OnNetworkFailure().Remove(FailureHandle);
	}
	FNetDelegates::OnPendingNetGameConnectionCreated.Remove(ConnectingHandle);
	FCoreUObjectDelegates::PostLoadMapWithWorld.Remove(WorldHandle);
	if (FNetDelegates::OnReceivedNetworkEncryptionAck.IsBoundToObject(this))
	{
		FNetDelegates::OnReceivedNetworkEncryptionAck.Unbind();
	}
	Super::Deinitialize();
}

void UBSNetAccount::Logout()
{
	++SessionGeneration;
	if (IsLoggedIn())
	{
		Ask(TEXT("/logout"), MakeShared<FJsonObject>(), [](const FBSNetAnswer&) {});
	}
	Session.Empty();
	Way = FWayIn();
	Address.Empty();
}

static bool IsAccountOrigin(FString Origin)
{
	const bool bTLS = Origin.RemoveFromStart(TEXT("https://"));
	if (!bTLS && !Origin.RemoveFromStart(TEXT("http://")))
	{
		return false;
	}
	FString Host, Port;
	if (Origin.Split(TEXT(":"), &Host, &Port))
	{
		for (TCHAR C : Port)
		{
			if (C < '0' || C > '9')
			{
				return false;
			}
		}
		if (Port.IsEmpty() || Port.Len() > 5 || FCString::Atoi(*Port) < 1 || FCString::Atoi(*Port) > 65535)
		{
			return false;
		}
	}
	else
	{
		Host = Origin;
	}
	for (TCHAR C : Host)
	{
		if (!FChar::IsAlnum(C) && C != '.' && C != '-')
		{
			return false;
		}
	}
	return !Host.IsEmpty() && (bTLS || Host == TEXT("127.0.0.1"));
}

void UBSNetAccount::ReadNews(const FString& Language, TFunction<void(const FBSNetAnswer&)> Done) const
{
	if (bGone || Origin.IsEmpty() || !IsAccountOrigin(Origin))
	{
		Done(FBSNetAnswer());
		return;
	}
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("language"), Language);
	FBSNetCall::Post(FBSNetCall::GetPort(), TEXT("/news"), Body, MoveTemp(Done), 5.f, Origin, true);
}

void UBSNetAccount::Ask(const TCHAR* Route, const TSharedRef<FJsonObject>& Body, TFunction<void(const FBSNetAnswer&)> Done,
	TFunction<bool()> Current)
{
	if (!Origin.IsEmpty() && !IsAccountOrigin(Origin))
	{
		Done(FBSNetAnswer());
		return;
	}
	const TWeakObjectPtr<UBSNetAccount> Self(this);
	const bool bLogin = FCString::Strcmp(Route, TEXT("/login")) == 0 || FCString::Strcmp(Route, TEXT("/confirm")) == 0;
	if (bLogin)
	{
		Logout();  // An old session must not be sent on another account's login.
	}
	Body->SetStringField(TEXT("session"), Session);
	FBSNetCall::Post(FBSNetCall::GetPort(), Route, Body, [Self, bLogin, Generation = SessionGeneration, With = Session, Done = MoveTemp(Done), Current = MoveTemp(Current)](const FBSNetAnswer& Answer)
	{
		if (UBSNetAccount* This = Self.Get(); This && !This->bGone && This->SessionGeneration == Generation && (!Current || Current()))
		{
			if (bLogin)
			{
				This->Session = Answer.bOk ? Answer.Text(TEXT("session")) : FString();
			}
			if (Answer.Why == TEXT("session_unknown") && With == This->Session)
			{
				This->Session.Reset();   // (the service was brought back from a copy: he logs in again)
			}
			Done(Answer);
		}
	}, Origin.IsEmpty() ? 10.f : 20.f, Origin);
}

void UBSNetAccount::Enter(int64 HeroId, TFunction<void(const FBSNetAnswer&)> Done,
	TFunction<bool()> Current)
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetNumberField(TEXT("hero"), static_cast<double>(HeroId));
	Ask(TEXT("/enter"), Body, [this, Done = MoveTemp(Done), Current](const FBSNetAnswer& Answer)
	{
		const FWayIn With = WayOf(Answer);
		const FString Where = Answer.Text(TEXT("address"));
		Done(Answer);
		if (Answer.bOk && IsLoggedIn() && (!Current || Current()) && !With.Ticket.IsEmpty() && !Where.IsEmpty())
		{
			Address = Where;
			Travel(With);
		}
	}, Current);
}

void UBSNetAccount::NoteSentAway(const FString& Word)
{
	LastWord = WordOf(Word);
	UE_LOG(LogBrokenSky, Display, TEXT("Online: the server sends this player away: %s"), LastWord.IsEmpty() ? TEXT("with words of its own") : *LastWord);
}

UBSNetAccount::FWayIn UBSNetAccount::WayOf(const FBSNetAnswer& Answer)
{
	return { Answer.Text(TEXT("ticket")), Answer.Text(TEXT("line")), Answer.Text(TEXT("line_key")) };
}

void UBSNetAccount::Travel(const FWayIn& With)
{
	LastWord.Reset();
	Way = With;
	if (!Way.Ticket.IsEmpty() && !FBSNetLine::IsName(Way.Line))
	{
		// (The ticket stays here all the same: it is never said on an open line. The realm then says that there is none.)
		UE_LOG(LogBrokenSky, Warning, TEXT("Online: the accounts service gave a ticket and no line: it is older than this game"));
	}
	// The engine's own handler stands here from the game's start, and says no.
	FNetDelegates::OnReceivedNetworkEncryptionAck.BindUObject(this, &UBSNetAccount::NoteLineShut);
	if (APlayerController* Player = GetGameInstance()->GetFirstLocalPlayerController())
	{
		Player->ClientTravel(Way.Line.IsEmpty() ? Address : FString::Printf(TEXT("%s?EncryptionToken=%s"), *Address, *Way.Line), TRAVEL_Absolute);
	}
}

void UBSNetAccount::NoteConnecting(UPendingNetGame* Pending)
{
	if (Pending && !Way.Line.IsEmpty() && Way.Line == Pending->URL.GetOption(TEXT("EncryptionToken="), TEXT("")))
	{
		// (The server's first encrypted packet may overtake its word that the line is encrypted now.)
		Pending->SetEncryptionKey(FBSNetLine::ReadKey(Way.LineKey));
	}
}

void UBSNetAccount::NoteLineShut(const FOnEncryptionKeyResponse& Delegate)
{
	// (The delegate is the pending game's own: of two games in one editor each hears its own.)
	UPendingNetGame* Pending = Cast<UPendingNetGame>(const_cast<UObject*>(Delegate.GetUObject()));
	const bool bHis = Pending && !Way.Line.IsEmpty() && Way.Line == Pending->URL.GetOption(TEXT("EncryptionToken="), TEXT(""));
	const FEncryptionKeyResponse Response = FBSNetLine::ReadKey(bHis ? Way.LineKey : FString());
	Delegate.ExecuteIfBound(Response);
	const UNetConnection* Server = bHis && Pending->NetDriver ? Pending->NetDriver->ServerConnection : nullptr;
	if (Server && Server->GetConnectionState() != USOCK_Closed && Server->IsEncryptionEnabled())
	{
		// From now on all he sends is encrypted, and the login is still to come: now it may have his ticket in it. A server
		// that only says that the line is encrypted, and does not have the key, cannot read it.
		Pending->URL.AddOption(*FString::Printf(TEXT("Ticket=%s"), *Way.Ticket));
		UE_LOG(LogBrokenSky, Display, TEXT("Online: the line to the realm is encrypted"));
	}
}

void UBSNetAccount::NoteWorld(UWorld* World)
{
	UNetDriver* Driver = World && World->GetGameInstance() == GetGameInstance() ? World->GetNetDriver() : nullptr;
	if (UNetConnection* Server = Driver ? Driver->ServerConnection : nullptr; Server && !Way.Ticket.IsEmpty() && !Server->IsEncryptionEnabled())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Online: this server has not encrypted the line: it is not the realm, and is left"));
		LastWord = TEXT("realm_down");
		Server->Close();
	}
	else if (Server && Plan.IsEmpty())
	{
		Way = FWayIn();       // (he is in: the ticket is used, and the line has its key; only a test's plan tries an old one)
	}
}

// ---------------------------------------------------------------------------------------------------------------
// A test's player: from the command line into the realm, and what its plan says.

#if !BS_PUBLIC_BUILD
void UBSNetAccount::BeginTest()
{
	FString File;
	const TCHAR* Line = FCommandLine::Get();
	if (!FParse::Value(Line, TEXT("-BSAccountFile="), File) || File.IsEmpty())
	{
		return;
	}
	Origin.Empty();    // This test key belongs to the local service alone.
	const TSharedPtr<FJsonObject> Caller = FBSNetCall::ReadCallerFile(File);
	FString Words;
	FString Steps = TEXT("join");
	FParse::Value(Line, TEXT("-BSAccountName="), TestName);
	FParse::Value(Line, TEXT("-BSAccountRealm="), Realm);
	FParse::Value(Line, TEXT("-BSAccountPlan="), Steps, false);      // (false: the commas are the value's own)
	FParse::Value(Line, TEXT("-BSAccountHero="), Words, false);
	Words.ParseIntoArray(HeroWords, TEXT(","));
	Steps.ParseIntoArray(Plan, TEXT(","));
	if (!Caller.IsValid() || !Caller->TryGetStringField(TEXT("test_login_key"), Key) || TestName.IsEmpty() || HeroWords.Num() != 4)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Account: the test login needs -BSAccountFile (the service's callers/test-login.json), -BSAccountName and -BSAccountHero=<Name,race,m|f,class>"));
		return;
	}
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UBSNetAccount::Tick), 0.1f);
	Later(1.0, [this]() { LoginTest(); });
}

void UBSNetAccount::Later(double Seconds, TFunction<void()> Do)
{
	NextAt = FPlatformTime::Seconds() + Seconds;
	NextDo = MoveTemp(Do);
}

void UBSNetAccount::LoginTest()
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetStringField(TEXT("kind"), TEXT("test"));
	Body->SetStringField(TEXT("name"), TestName);
	Body->SetStringField(TEXT("key"), Key);
	Ask(TEXT("/login"), Body, [this](const FBSNetAnswer& Answer)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Account: the login of %s: %s"), *TestName, Answer.bOk ? TEXT("well") : Answer.bCame ? *Answer.Why : TEXT("no answer"));
		Answer.bOk ? FindRealm() : Later(2.0, [this]() { LoginTest(); });
	});
}

void UBSNetAccount::FindRealm()
{
	Ask(TEXT("/realms"), MakeShared<FJsonObject>(), [this](const FBSNetAnswer& Answer)
	{
		const TArray<TSharedPtr<FJsonValue>>* Realms = nullptr;
		if (Answer.bOk && Answer.Body->TryGetArrayField(TEXT("realms"), Realms))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Realms)
			{
				const TSharedPtr<FJsonObject>* One = nullptr;
				int32 Id = 0;
				bool bUp = false;
				if (Value.IsValid() && Value->TryGetObject(One) && (*One)->TryGetNumberField(TEXT("id"), Id) && Id == Realm && (*One)->TryGetBoolField(TEXT("up"), bUp) && bUp)
				{
					FindHero();
					return;
				}
			}
		}
		Later(2.0, [this]() { IsLoggedIn() ? FindRealm() : LoginTest(); });   // (not up yet)
	});
}

void UBSNetAccount::FindHero()
{
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetNumberField(TEXT("realm"), Realm);
	Ask(TEXT("/heroes"), Body, [this](const FBSNetAnswer& Answer)
	{
		const TArray<TSharedPtr<FJsonValue>>* Mine = nullptr;
		if (!Answer.bOk || !Answer.Body->TryGetArrayField(TEXT("heroes"), Mine))
		{
			Later(2.0, [this]() { FindRealm(); });
			return;
		}
		for (const TSharedPtr<FJsonValue>& Value : *Mine)
		{
			const TSharedPtr<FJsonObject>* One = nullptr;
			FString Name;
			if (Value.IsValid() && Value->TryGetObject(One) && (*One)->TryGetStringField(TEXT("name"), Name) && Name.Equals(HeroWords[0], ESearchCase::IgnoreCase))
			{
				double Id = 0.0;
				(*One)->TryGetNumberField(TEXT("id"), Id);
				Hero = static_cast<int64>(Id);
				StepPlan();
				return;
			}
		}
		MakeHero();
	});
}

void UBSNetAccount::MakeHero()
{
	const TSharedRef<FJsonObject> Identity = MakeShared<FJsonObject>();
	Identity->SetStringField(TEXT("race"), HeroWords[1]);
	Identity->SetStringField(TEXT("sex"), HeroWords[2] == TEXT("f") ? TEXT("female") : TEXT("male"));
	Identity->SetStringField(TEXT("class"), HeroWords[3]);
	Identity->SetObjectField(TEXT("look"), MakeShared<FJsonObject>());
	const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
	Body->SetNumberField(TEXT("realm"), Realm);
	Body->SetStringField(TEXT("name"), HeroWords[0]);
	Body->SetObjectField(TEXT("identity"), Identity);
	Ask(TEXT("/heroes/create"), Body, [this](const FBSNetAnswer& Answer)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Account: the hero %s is made: %s"), *HeroWords[0], Answer.bOk ? TEXT("well") : Answer.bCame ? *Answer.Why : TEXT("no answer"));
		if (Answer.bOk || Answer.IsToAskAgain())
		{
			Later(0.5, [this]() { FindHero(); });   // (found in the list then, also when the answer was lost)
		}
	});
}

bool UBSNetAccount::IsInRealm() const
{
	const APlayerController* Player = GetGameInstance()->GetFirstLocalPlayerController();
	const ABSPlayerState* State = Player ? Player->GetPlayerState<ABSPlayerState>() : nullptr;
	return Player && Player->GetNetMode() == NM_Client && Player->GetPawn() && State && State->HasHero();
}

void UBSNetAccount::StepPlan()
{
	++Step;
	if (!Plan.IsValidIndex(Step))
	{
		return;
	}
	FString Word = Plan[Step];
	FString Value;
	Plan[Step].Split(TEXT(":"), &Word, &Value);
	Doing = Word;
	DoingUntil = FPlatformTime::Seconds() + 180.0;
	if (Word == TEXT("join"))
	{
		Enter(Hero, [this](const FBSNetAnswer& Answer)
		{
			if (!Answer.bOk)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("Account: no ticket yet: %s"), Answer.bCame ? *Answer.Why : TEXT("no answer"));
				--Step;
				Doing.Reset();
				Later(1.0, [this]() { IsLoggedIn() ? StepPlan() : LoginTest(); });
			}
		});
	}
	else if (Word == TEXT("enter"))
	{
		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetNumberField(TEXT("hero"), static_cast<double>(Hero));
		Ask(TEXT("/enter"), Body, [this](const FBSNetAnswer& Answer) { EndStep(Answer.bOk ? TEXT("a ticket") : Answer.bCame ? Answer.Why : TEXT("no answer")); });
	}
	else if (Word == TEXT("late") || Word == TEXT("elsewhere"))
	{
		// (A ticket lasts 30 s; and it is for the realm of his hero, not for the one at -BSAccountAddress.)
		const bool bLate = Word == TEXT("late");
		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetNumberField(TEXT("hero"), static_cast<double>(Hero));
		Ask(TEXT("/enter"), Body, [this, bLate](const FBSNetAnswer& Answer)
		{
			const FWayIn With = WayOf(Answer);
			Address = Answer.Text(TEXT("address"));
			if (!bLate)
			{
				FParse::Value(FCommandLine::Get(), TEXT("-BSAccountAddress="), Address);
			}
			Later(bLate ? 32.0 : 0.1, [this, With]() { Travel(With); });
		});
	}
	else if (Word == TEXT("open"))
	{
		// (What a changed game would do: the ticket in the address, and no word of a line.)
		const TSharedRef<FJsonObject> Body = MakeShared<FJsonObject>();
		Body->SetNumberField(TEXT("hero"), static_cast<double>(Hero));
		Ask(TEXT("/enter"), Body, [this](const FBSNetAnswer& Answer)
		{
			const FString Where = Address;
			Address = FString::Printf(TEXT("%s?Ticket=%s"), *Answer.Text(TEXT("address")), *Answer.Text(TEXT("ticket")));
			Travel({});
			Address = Where;
		});
	}
	else if (Word == TEXT("thrown"))
	{
		EndStep(FString::Printf(TEXT("%lld packets"), FBSNetLine::CountDropped()));
	}
	else if (Word == TEXT("say"))
	{
		if (UBSChatSubsystem* Chat = GetGameInstance()->GetSubsystem<UBSChatSubsystem>())
		{
			Chat->PostFromPlayer(EBSChatChannel::Say, Value.Replace(TEXT("_"), TEXT(" ")));
		}
		EndStep(TEXT("said"));
	}
	else if (Word == TEXT("bad") || Word == TEXT("none") || Word == TEXT("old"))
	{
		// (The realm's address comes with a ticket; before the first one it is the one the test says.)
		if (Address.IsEmpty())
		{
			FParse::Value(FCommandLine::Get(), TEXT("-BSAccountAddress="), Address);
		}
		const FString Nobodys = FString::ChrN(32, TEXT('a'));
		Travel(Word == TEXT("old") ? FWayIn(Way) : Word == TEXT("bad") ? FWayIn{ Nobodys, Nobodys, Nobodys + Nobodys } : FWayIn());
	}
	else if (Word == TEXT("stay"))
	{
		DoingUntil = FPlatformTime::Seconds() + FMath::Clamp(FCString::Atod(*Value), 0.0, 3600.0);
	}
	else if (Word == TEXT("leave"))
	{
		if (APlayerController* Player = GetGameInstance()->GetFirstLocalPlayerController())
		{
			Player->ClientTravel(TEXT("/Engine/Maps/Entry"), TRAVEL_Absolute);
		}
	}
	else if (Word == TEXT("endserver"))
	{
		APlayerController* Player = GetGameInstance()->GetFirstLocalPlayerController();
		if (UBSNetPlayerComponent* Part = Player ? Player->FindComponentByClass<UBSNetPlayerComponent>() : nullptr)
		{
			Part->ServerTest(TEXT("endserver"), FString());
		}
	}
	else if (Word == TEXT("quit"))
	{
		EndStep(TEXT("the game ends"));
		FPlatformMisc::RequestExit(false, TEXT("UBSNetAccount: the plan's quit"));
	}
	else
	{
		EndStep(TEXT("not a word of a plan"));
	}
}

void UBSNetAccount::EndStep(const FString& What)
{
	UE_LOG(LogBrokenSky, Display, TEXT("Account: plan %d %s: %s"), Step + 1, Plan.IsValidIndex(Step) ? *Plan[Step] : TEXT("?"), *What);
	Doing.Reset();
	Later(1.0, [this]() { StepPlan(); });
}

#endif

void UBSNetAccount::NoteFailure(UWorld* World, UNetDriver* Driver, ENetworkFailure::Type Type, const FString& Text)
{
	const FString Word = WordOf(Text);
	const FString What = Word.IsEmpty() ? FString(ENetworkFailure::ToString(Type)) : Word;
	UE_LOG(LogBrokenSky, Display, TEXT("Online: the way to the server failed or ended: %s"), *What);
	if (!Word.IsEmpty())
	{
		LastWord = Word;
	}
#if !BS_PUBLIC_BUILD
	if (Doing == TEXT("bad") || Doing == TEXT("none") || Doing == TEXT("old") || Doing == TEXT("late") || Doing == TEXT("elsewhere") || Doing == TEXT("open") || Doing == TEXT("join"))
	{
		EndStep(TEXT("refused, ") + What);
	}
	else if (Doing == TEXT("stay") || Doing == TEXT("endserver"))
	{
		EndStep(TEXT("the realm's connection ended, ") + What);
	}
#endif
}

#if !BS_PUBLIC_BUILD
bool UBSNetAccount::Tick(float DeltaTime)
{
	const double Time = FPlatformTime::Seconds();
	if (NextDo && Time >= NextAt)
	{
		const TFunction<void()> Do = MoveTemp(NextDo);
		NextDo = nullptr;
		Do();
	}
	if (Doing == TEXT("stay") && Time >= DoingUntil)
	{
		EndStep(IsInRealm() ? TEXT("still in the realm") : TEXT("not in a realm"));
	}
	else if (!Doing.IsEmpty() && Doing != TEXT("leave") && IsInRealm())
	{
		if (Doing != TEXT("stay") && Doing != TEXT("enter") && Doing != TEXT("endserver"))
		{
			const APlayerController* Player = GetGameInstance()->GetFirstLocalPlayerController();
			const FBSHeroIdentity& Is = Player->GetPlayerState<ABSPlayerState>()->GetHero();
			EndStep(FString::Printf(TEXT("in the realm as %s, %s %s %s"), *Is.Name, *Is.RaceId.ToString(), Is.bFemale ? TEXT("woman") : TEXT("man"), *Is.ClassId.ToString()));
		}
	}
	else if (Doing == TEXT("leave") && GetGameInstance()->GetWorld() && GetGameInstance()->GetWorld()->GetNetMode() == NM_Standalone)
	{
		EndStep(TEXT("out of the realm"));
	}
	else if (!Doing.IsEmpty() && Doing != TEXT("stay") && Time >= DoingUntil)
	{
		EndStep(TEXT("nothing came of it in 180 s"));
	}
	return true;
}
#endif
