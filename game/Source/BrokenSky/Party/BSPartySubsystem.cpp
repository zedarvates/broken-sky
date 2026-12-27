#include "BSPartySubsystem.h"
#include "BSGameState.h"
#include "Net/BSOdycerIsolation.h"
#include "BSAIPlayerSettings.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSNet.h"
#include "BSNetCensus.h"
#include "BSNetPartyComponent.h"
#include "BSNetRequests.h"
#include "BSNetTools.h"
#include "BSPartySettings.h"
#include "BSPlayerKeys.h"
#include "BSPlayerState.h"
#include "BSUIPartyLines.h"
#include "BrokenSky.h"
#include "Containers/Ticker.h"
#include "Engine/World.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "HAL/IConsoleManager.h"

// A named namespace, not an anonymous one: in a unity build the anonymous namespaces of several files are one (gotcha 233).
namespace BSPartyLocal
{
	const FName KindInvite(TEXT("party.invite"));
	const FName KindAnswer(TEXT("party.answer"));
	const FName KindLeave(TEXT("party.leave"));
	const FName KindJoin(TEXT("party.join"));
	const FName KindRemove(TEXT("party.remove"));
	const FName NoticeRefused(TEXT("party.refused"));
	const FName NoticeNews(TEXT("party.news"));

	/** The longest name a request or a notice may carry (a hero's name is far shorter). */
	constexpr int32 MostNameCharacters = 64;

	/** Exactly so many whole numbers, and nothing else. */
	bool OnlyInts(const FBSNetArgs& Args, int32 Count)
	{
		return Args.Ints.Num() == Count && Args.Names.Num() == 0 && Args.Floats.Num() == 0 && Args.Actors.Num() == 0 && Args.Text.IsEmpty();
	}

	/** A request about somebody: its number (above 0), and either one body (OutName is empty) or a name: never both, nothing
	 *  else. */
	bool NamesOne(const FBSNetArgs& Args, FString& OutName)
	{
		OutName = Args.Text.TrimStartAndEnd();
		const bool bByBody = Args.Actors.Num() == 1 && Args.Text.IsEmpty();
		const bool bByName = Args.Actors.Num() == 0 && !OutName.IsEmpty() && Args.Text.Len() <= MostNameCharacters;
		return Args.Ints.Num() == 1 && Args.Int(0) > 0 && Args.Names.Num() == 0 && Args.Floats.Num() == 0 && (bByBody || bByName);
	}

	/** At most this many in a party here: the rule's, or a test server's lower number (UBSPartySettings). */
	int32 MostHere()
	{
		const int32 ForTests = UBSPartySettings::Get()->MostMembersForTests;
		return FBSNetTools::TestsAllowed() && ForTests >= 2 && ForTests < FBSPartyRules::MostOnline ? ForTests : FBSPartyRules::MostOnline;
	}

	/** This client's own player's state. */
	const ABSPlayerState* OwnState(const UWorld* World)
	{
		const APlayerController* Own = FBSNet::IsJoinedClient(World) ? World->GetFirstPlayerController() : nullptr;
		return Own ? Own->GetPlayerState<ABSPlayerState>() : nullptr;
	}

	/** This client's word of the hero of that name (its spaces as _), or null: he has not been sent here. */
	const ABSPlayerState* StateNamed(const UWorld* World, const FString& Name)
	{
		const AGameStateBase* Game = World ? World->GetGameState() : nullptr;
		for (const APlayerState* Each : Game ? Game->PlayerArray : TArray<TObjectPtr<APlayerState>>())
		{
			const ABSPlayerState* State = Cast<ABSPlayerState>(Each);   // Cast kept: the game state's list is the engine's; this is the online code's own player state
			if (State && State->HasHero() && State->GetHero().Name.Replace(TEXT(" "), TEXT("_")).Equals(Name))
			{
				return State;
			}
		}
		return nullptr;
	}

	void CommandRulesCheck(const TArray<FString>& Args, UWorld* World)
	{
		FString Why;
		if (FBSPartyBook::SelfCheck(Why))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSPartyRulesCheck: yes (six in a party and a seventh refused, the leader passing, a lapse, one gone, the requests to be let in, one put out, the refusals)"));
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSPartyRulesCheck: NO: %s"), *Why);
		}
	}
#if !BS_PUBLIC_BUILD // piece L: no test words in a public build
	FAutoConsoleCommandWithWorldAndArgs GBSPartyRulesCheck(TEXT("BSPartyRulesCheck"),
		TEXT("BSPartyRulesCheck: the parties' rules played with stand-in players (tests): one line, yes or NO."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandRulesCheck));
#endif

	/** What BSPartyExpect reads of this client's party now. */
	FString ReadLocal(UWorld* World, const FString& What, const FString& Value)
	{
		const FBSNetPartyState* Party = UBSPartySubsystem::LocalParty(World);
		if (What == TEXT("members"))
		{
			return FString::FromInt(Party ? Party->Members.Num() : 0);
		}
		if (What == TEXT("leader"))
		{
			return Party ? Party->Members[0].Name.Replace(TEXT(" "), TEXT("_")) : FString(TEXT("none"));
		}
		if (What == TEXT("member"))
		{
			const bool bIn = Party && Party->Members.ContainsByPredicate([&Value](const FBSNetPartyMember& Each) { return Each.Name.Replace(TEXT(" "), TEXT("_")).Equals(Value); });
			return bIn ? Value : FString(TEXT("none"));
		}
		if (What == TEXT("invite"))
		{
			const UBSPartySubsystem* Parties = UBSPartySubsystem::Get(World);
			return Parties && Parties->HasInviteWaiting() ? Parties->GetInviteFrom().Replace(TEXT(" "), TEXT("_")) : FString(TEXT("none"));
		}
		if (What == TEXT("calls") || What == TEXT("call"))
		{
			const UBSPartySubsystem* Parties = UBSPartySubsystem::Get(World);
			const TArray<FBSNetPartyCall> Calls = Parties ? Parties->GetCalls() : TArray<FBSNetPartyCall>();
			if (What == TEXT("calls"))
			{
				// (The server's own word, not what this client hides because it has answered it.)
				const UBSNetPartyComponent* Part = UBSNetPartyComponent::Local(World);
				return FString::FromInt(Part ? Part->GetState().Calls.Num() : 0);
			}
			return Calls.Num() == 0 ? FString(TEXT("none")) : FString::Printf(TEXT("%s:%s"), Calls[0].bAsksToJoin ? TEXT("join") : TEXT("invite"), *Calls[0].Name.Replace(TEXT(" "), TEXT("_")));
		}
		// The rest are about one hero: "<name>:<what is wanted of him>".
		TArray<FString> Words;
		Value.ParseIntoArray(Words, TEXT(":"));
		const FString Name = Words.Num() > 0 ? Words[0] : FString();
		const ABSPlayerState* State = StateNamed(World, Name);
		const FBSNetPartyMember* Member = Party ? Party->Members.FindByPredicate([&Name](const FBSNetPartyMember& Each) { return Each.Name.Replace(TEXT(" "), TEXT("_")).Equals(Name); }) : nullptr;
		if (What == TEXT("part"))
		{
			const EBSPartyPart Part = State ? State->GetGroupPart() : EBSPartyPart::None;
			return Name + (!State ? TEXT(":unknown") : Part == EBSPartyPart::LeadsFillers ? TEXT(":leader_of_ai") : Part == EBSPartyPart::Leader ? TEXT(":leader") : Part == EBSPartyPart::Member ? TEXT(":member") : TEXT(":none"));
		}
		if (What == TEXT("menu"))
		{
			const FBSPartyMenu Menu = Member ? UBSPartySubsystem::MenuOf(World, *Member) : UBSPartySubsystem::MenuOf(World, State ? State->GetPawn() : nullptr);
			TArray<FString> Offers;
			if (Menu.bMine) { Offers.Add(TEXT("mine")); }
			if (Menu.bMayInvite) { Offers.Add(TEXT("invite")); }
			if (Menu.bMayAskToJoin) { Offers.Add(TEXT("join")); }
			if (Menu.bMayRemove) { Offers.Add(TEXT("remove")); }
			return Name + TEXT(":") + (Offers.Num() > 0 ? FString::Join(Offers, TEXT("+")) : Menu.bPlayer ? FString(TEXT("nothing")) : FString(TEXT("no_player")));
		}
		if (What == TEXT("place") && (Words.Num() == 4 || (Words.Num() == 5 && Words[4] == TEXT("far"))))
		{
			if (Words.Num() == 5 && Member && Member->Player && Member->Player->GetPawn())
			{
				return Name + TEXT(":his_body_is_here");
			}
			FVector Place;
			if (!Member || !UBSPartySubsystem::WhereIs(*Member, Place))
			{
				return Name + TEXT(":nowhere");
			}
			const bool bNear = FVector2D::Distance(FVector2D(Place), FVector2D(FCString::Atod(*Words[1]), FCString::Atod(*Words[2]))) <= FCString::Atod(*Words[3]);
			return bNear ? Value : FString::Printf(TEXT("%s:%.0f:%.0f"), *Name, Place.X, Place.Y);
		}
		return FString();
	}

	/** BSPartyExpect <what> <value> [seconds]: this client's party as the server sent it. Waits up to 8 s (or so many) for it to
	 *  hold (the server's word may be on its way), holding the script meanwhile; then yes, or a NO.
	 *    members <how many> | leader <name> | member <name> | invite <who asks, or none>
	 *    calls <how many wait for his answer, the server says> | call <invite:name or join:name, what his window shows, or none>
	 *    part <name>:<none, member, leader or leader_of_ai>   what every client knows of him
	 *    menu <name>:<mine+invite+join+remove>     what a menu on him offers here ("nothing"; "no_player": no hero of that name)
	 *    place <name>:<x>:<y>:<within cm>[:far]    where a member stands, wherever he is (far: with no body of his here) */
	void CommandExpect(const TArray<FString>& Args, UWorld* World)
	{
		static const TSet<FString> Known = { TEXT("members"), TEXT("leader"), TEXT("member"), TEXT("invite"), TEXT("calls"), TEXT("call"), TEXT("part"), TEXT("menu"), TEXT("place") };
		if (Args.Num() < 2 || Args.Num() > 3 || !Known.Contains(Args[0]) || !FBSNet::IsJoinedClient(World))
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSPartyExpect: want <members|leader|member|invite|calls|call|part|menu|place> <value> [seconds], on a client joined to a server"));
			return;
		}
		const FString What = Args[0];
		const FString Value = Args[1];
		TWeakObjectPtr<UWorld> Weak(World);
		const double Until = FPlatformTime::Seconds() + (Args.Num() == 3 ? FMath::Clamp(FCString::Atod(*Args[2]), 0.0, 8.0) : 8.0);
		TSharedRef<bool> bDone = MakeShared<bool>(false);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Weak, What, Value, Until, bDone](float)
		{
			UWorld* Now = Weak.Get();
			const FString Is = Now ? ReadLocal(Now, What, Value) : FString(TEXT("no world"));
			if (Is == Value)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSPartyExpect %s %s: yes"), *What, *Value);
			}
			else if (FPlatformTime::Seconds() < Until && Now)
			{
				return true;
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSPartyExpect %s %s: NO, it is %s"), *What, *Value, *Is);
			}
			*bDone = true;
			return false;
		}));
		if (IBSPlayerKeys* Keys = Cast<IBSPlayerKeys>(World->GetFirstPlayerController()))
		{
			Keys->HoldTestUntil([bDone]() { return *bDone; }, 0.f, 10.f, FString::Printf(TEXT("BSPartyExpect %s %s"), *What, *Value));
		}
	}
#if !BS_PUBLIC_BUILD // piece L: no test words in a public build
	FAutoConsoleCommandWithWorldAndArgs GBSPartyExpect(TEXT("BSPartyExpect"),
		TEXT("BSPartyExpect <members|leader|member|invite|calls|call|part|menu|place> <value>: this client's party as the server sent it (tests)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandExpect));

	/** BSPartyDo <what> ...: what the interface asks for him, with no window (tests).
	 *    invite <name> | join <name>   by his body here, as the menu on him does; by his name if he has none here
	 *    remove <name>                 a member
	 *    answer <yes or no>            the first that waits
	 *    leave */
	void CommandDo(const TArray<FString>& Args, UWorld* World)
	{
		UBSPartySubsystem* Parties = FBSNet::IsJoinedClient(World) ? UBSPartySubsystem::Get(World) : nullptr;
		const FString What = Args.Num() > 0 ? Args[0] : FString();
		const FString Name = Args.Num() > 1 ? Args[1] : FString();
		bool bDid = false;
		if (Parties && (What == TEXT("invite") || What == TEXT("join")) && !Name.IsEmpty())
		{
			const ABSPlayerState* State = StateNamed(World, Name);
			AActor* Body = State ? State->GetPawn() : nullptr;
			const FString Said = Body ? FString() : Name.Replace(TEXT("_"), TEXT(" "));
			if (What == TEXT("join"))
			{
				Parties->SendJoin(Body, Said);
			}
			else
			{
				Parties->SendInvite(Body, Said);
			}
			bDid = true;
		}
		else if (Parties && What == TEXT("remove"))
		{
			const FBSNetPartyState* Party = UBSPartySubsystem::LocalParty(World);
			const FBSNetPartyMember* Member = Party ? Party->Members.FindByPredicate([&Name](const FBSNetPartyMember& Each) { return Each.Name.Replace(TEXT(" "), TEXT("_")).Equals(Name); }) : nullptr;
			if (Member)
			{
				Parties->SendRemove(*Member);
				bDid = true;
			}
		}
		else if (Parties && What == TEXT("answer") && (Name == TEXT("yes") || Name == TEXT("no")))
		{
			const TArray<FBSNetPartyCall> Calls = Parties->GetCalls();
			bDid = Calls.Num() > 0 && Parties->SendAnswer(Calls[0].Number, Name == TEXT("yes"));
		}
		else if (Parties && What == TEXT("leave"))
		{
			Parties->SendLeave();
			bDid = true;
		}
		if (bDid)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSPartyDo %s: sent"), *FString::Join(Args, TEXT(" ")));
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSPartyDo %s: NO, nothing to send (want invite or join <name> | remove <a member> | answer yes or no | leave, on a client joined to a server)"), *FString::Join(Args, TEXT(" ")));
		}
	}
	FAutoConsoleCommandWithWorldAndArgs GBSPartyDo(TEXT("BSPartyDo"), TEXT("BSPartyDo <invite|join|remove> <name> | answer <yes|no> | leave: the party's requests as the interface sends them (tests)."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&CommandDo));
#endif
}

UBSPartySubsystem* UBSPartySubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSPartySubsystem>() : nullptr;
}

bool UBSPartySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UBSPartySubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSPartySubsystem, STATGROUP_Tickables);
}

void UBSPartySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	RegisterOnce();
	FBSPartyQuestion::SetAnswers(GetWorld(), this);
}

void UBSPartySubsystem::Deinitialize()
{
	FBSPartyQuestion::SetAnswers(GetWorld(), nullptr);
	if (UBSCombatSubsystem* Combat = bKillsBound ? UBSCombatSubsystem::Get(this) : nullptr)
	{
		Combat->OnKillShared.RemoveAll(this);
	}
	Super::Deinitialize();
}

void UBSPartySubsystem::RegisterOnce()
{
	// (online piece V) What this keeps for its players: with nobody in the realm, nothing. Kept by a long run's server only.
	FBSNetCensus::Add(TEXT("party.players"), [](const UWorld& World) { const UBSPartySubsystem* Mine = Get(&World); return Mine ? Mine->Players.Num() : 0; });
	FBSNetCensus::Add(TEXT("party.parties"), [](const UWorld& World) { const UBSPartySubsystem* Mine = Get(&World); return Mine ? Mine->Book.GetParties().Num() : 0; });
	FBSNetCensus::Add(TEXT("party.invites"), [](const UWorld& World) { const UBSPartySubsystem* Mine = Get(&World); return Mine ? Mine->Book.GetInvites().Num() : 0; });
	FBSNetCensus::Add(TEXT("party.left"), [](const UWorld& World) { const UBSPartySubsystem* Mine = Get(&World); return Mine ? Mine->Left.Num() : 0; });
	FBSNetCensus::Add(TEXT("party.credits"), [](const UWorld& World) { const UBSPartySubsystem* Mine = Get(&World); return Mine ? Mine->Credits.Num() : 0; });
	FBSNetCensus::Add(TEXT("party.fill_clock"), [](const UWorld& World) { const UBSPartySubsystem* Mine = Get(&World); return Mine ? Mine->FillClock.Num() : 0; });
	using namespace BSPartyLocal;
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;

	for (int32 Each = 1; Each <= static_cast<int32>(EBSPartyRefusal::Last); ++Each)
	{
		const FString Word = FBSPartyWords::Refusal(static_cast<EBSPartyRefusal>(Each));
		FBSNetRequests::MayCountForHero({ *(TEXT("party.refused_") + Word) });
		FBSNetRequests::MayCount({ *(TEXT("heard.party.refused_") + Word) });
	}
	for (int32 Each = 1; Each <= static_cast<int32>(EBSPartyNews::Last); ++Each)
	{
		const FString Word = FBSPartyWords::News(static_cast<EBSPartyNews>(Each));
		FBSNetRequests::MayCountForHero({ *(TEXT("party.") + Word) });
		FBSNetRequests::MayCount({ *(TEXT("heard.party.") + Word) });
	}
	FBSNetRequests::MayCountForHero({ TEXT("party.invite_taken"), TEXT("party.join_taken"), TEXT("party.remove_taken"), TEXT("party.accepted"), TEXT("party.declined_asked"), TEXT("party.left_asked"),
		TEXT("party.kill_shared"), TEXT("party.kill_owned"), TEXT("party.kill_xp"), TEXT("party.loot_turn"), TEXT("party.filler_taken") });
	FBSNetRequests::MayCount({ TEXT("party.gone"), TEXT("heard.party.bad_notice") });

	// ---------------------------------------------------------------- the server

	FBSNetRequests::Handle(KindInvite, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSPartySubsystem* Parties = UBSPartySubsystem::Get(From))
		{
			Parties->HandleInvite(From, Hero, Args);
		}
	});
	FBSNetRequests::Handle(KindAnswer, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSPartySubsystem* Parties = UBSPartySubsystem::Get(From))
		{
			Parties->HandleAnswer(From, Hero, Args);
		}
	});
	FBSNetRequests::Handle(KindLeave, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSPartySubsystem* Parties = UBSPartySubsystem::Get(From))
		{
			Parties->HandleLeave(From, Hero, Args);
		}
	});
	FBSNetRequests::Handle(KindJoin, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSPartySubsystem* Parties = UBSPartySubsystem::Get(From))
		{
			Parties->HandleJoin(From, Hero, Args);
		}
	});
	FBSNetRequests::Handle(KindRemove, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSPartySubsystem* Parties = UBSPartySubsystem::Get(From))
		{
			Parties->HandleRemove(From, Hero, Args);
		}
	});

	// ---------------------------------------------------------------- a client

	FBSNetRequests::HandleNotice(NoticeRefused, [](UWorld* World, const FBSNetArgs& Args)
	{
		// Exactly its number, the refusal's, whether it is of his own party, which request, and a name or none, as sent.
		const int32 Why = Args.Int(1, -1);
		const int32 Ask = Args.Int(3, -1);
		if (Args.Ints.Num() != 4 || Why < 1 || Why > static_cast<int32>(EBSPartyRefusal::Last) || Ask < 1 || Ask > static_cast<int32>(EBSPartyAsk::Last) || Args.Names.Num() > 0 || Args.Floats.Num() > 0
			|| Args.Actors.Num() > 0 || Args.Text.Len() > MostNameCharacters)
		{
			FBSNetRequests::Count(TEXT("heard.party.bad_notice"));
			UE_LOG(LogBrokenSky, Warning, TEXT("Parties: a refusal from the server that cannot be read: %s"), *Args.Describe());
			return;
		}
		const EBSPartyRefusal Refusal = static_cast<EBSPartyRefusal>(Why);
		FBSNetRequests::Count(*FString::Printf(TEXT("heard.party.refused_%s"), FBSPartyWords::Refusal(Refusal)));
		UE_LOG(LogBrokenSky, Display, TEXT("Parties: the server refused request %d (%s)"), Args.Int(0), FBSPartyWords::Refusal(Refusal));
		FBSUIPartyLines::ShowRefusal(World, Why, Ask, Args.Int(2) != 0, Args.Text);
		UBSPartySubsystem* Parties = static_cast<EBSPartyAsk>(Ask) == EBSPartyAsk::Answer ? UBSPartySubsystem::Get(World) : nullptr;
		if (Parties)
		{
			Parties->ClientAnswerRefused(Refusal, Args.Int(0));
		}
	});
	FBSNetRequests::HandleNotice(NoticeNews, [](UWorld* World, const FBSNetArgs& Args)
	{
		// Exactly what, the number of his request it answers (0: none of his), the number of what he is asked (Invited,
		// Asked), and a name (a question always names who asks, and is never the answer to a request of his).
		const int32 What = Args.Int(0, -1);
		const bool bInvited = static_cast<EBSPartyNews>(What) == EBSPartyNews::Invited || static_cast<EBSPartyNews>(What) == EBSPartyNews::Asked;
		if (Args.Ints.Num() != 3 || What < 1 || What > static_cast<int32>(EBSPartyNews::Last) || Args.Int(1) < 0 || Args.Int(2) < 0
			|| bInvited != (Args.Int(2) > 0) || (bInvited && (Args.Int(1) != 0 || Args.Text.IsEmpty())) || Args.Names.Num() > 0 || Args.Floats.Num() > 0
			|| Args.Actors.Num() > 0 || Args.Text.Len() > MostNameCharacters)
		{
			FBSNetRequests::Count(TEXT("heard.party.bad_notice"));
			UE_LOG(LogBrokenSky, Warning, TEXT("Parties: news from the server that cannot be read: %s"), *Args.Describe());
			return;
		}
		if (UBSPartySubsystem* Parties = UBSPartySubsystem::Get(World))
		{
			Parties->ClientHeard(static_cast<EBSPartyNews>(What), Args.Text, Args.Int(1));
		}
	});
}

// ------------------------------------------------------------------------------------------------ the server

void UBSPartySubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || !FBSNet::IsDedicatedServer(World))
	{
		return;
	}
	if (!bKillsBound)
	{
		if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
		{
			Combat->OnKillShared.AddUObject(this, &UBSPartySubsystem::HandleKillShared);
			bKillsBound = true;
		}
	}
	Settle();
	SettleFillers();
	const double Now = FPlatformTime::Seconds();
	const double Every = FMath::Max(static_cast<double>(UBSPartySettings::Get()->FrameSendSeconds), 0.05);
	if (FramesAt < 0.0 || Now - FramesAt >= Every)
	{
		FramesAt = Now;
		SendFrames();
	}
}

FBSPartyBook::FKey UBSPartySubsystem::KeyOf(const APlayerController* Controller)
{
	if (!Controller)
	{
		return 0;
	}
	if (const FBSPartyBook::FKey Known = FindKey(Controller))
	{
		return Known;
	}
	const FBSPartyBook::FKey Made = NextKey++;
	Players.Add(Made).Controller = const_cast<APlayerController*>(Controller);
	NameIs(Made, HeroName(Controller));
	return Made;
}

void UBSPartySubsystem::NameIs(FBSPartyBook::FKey Key, const FString& Name)
{
	FPlayer* Player = Players.Find(Key);
	if (!Player || Name.IsEmpty())
	{
		return;
	}
	Player->Name = Name;
	// (Also when the name is not new: the one who left may have been missed only after this one came.)
	TPair<FBSPartyBook::FKey, double> Was(0, 0.0);
	if (Left.RemoveAndCopyValue(Name, Was))
	{
		Book.Carry(Was.Key, Key);
	}
}

FBSPartyBook::FKey UBSPartySubsystem::FindKey(const AActor* Of) const
{
	if (!Of)
	{
		return 0;
	}
	for (const TPair<FBSPartyBook::FKey, FPlayer>& Pair : Players)
	{
		const APlayerController* Controller = Pair.Value.Controller.Get();
		if (Controller && (Controller == Of || Controller->GetPawn() == Of))
		{
			return Pair.Key;
		}
	}
	// (An AI player who fills a party: his hero's key while he does.)
	const APawn* Body = Cast<APawn>(Of);
	const APlayerState* State = Body ? Body->GetPlayerState() : nullptr;
	const IBSPartyFillers* Fillers = (State && State->IsABot()) ? FBSPartyQuestion::GetFillers(GetWorld()) : nullptr;
	const int32 Filler = Fillers ? Fillers->FindFiller(Of, FString()) : INDEX_NONE;
	return (Filler != INDEX_NONE && Book.PartyWith(FillerKey(Filler))) ? FillerKey(Filler) : 0;
}

APlayerController* UBSPartySubsystem::ControllerOf(FBSPartyBook::FKey Key) const
{
	const FPlayer* Player = Players.Find(Key);
	return Player ? Player->Controller.Get() : nullptr;
}

FString UBSPartySubsystem::NameOf(FBSPartyBook::FKey Key) const
{
	if (Key < 0)
	{
		FBSFillerState Filler;
		const IBSPartyFillers* Fillers = FBSPartyQuestion::GetFillers(GetWorld());
		return Fillers && Fillers->DescribeFiller(FillerOf(Key), Filler) ? Filler.Name : FString();
	}
	const FPlayer* Player = Players.Find(Key);
	return Player ? Player->Name : FString();
}

FString UBSPartySubsystem::HeroName(const APlayerController* Controller)
{
	const ABSPlayerState* State = Controller ? Controller->GetPlayerState<ABSPlayerState>() : nullptr;
	return State && State->HasHero() ? State->GetHero().Name : FString();
}

APlayerController* UBSPartySubsystem::PlayerOfHero(const AActor* Hero) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		if (Controller && Hero && Controller->GetPawn() == Hero)
		{
			return Controller;
		}
	}
	return nullptr;
}

APlayerController* UBSPartySubsystem::PlayerNamed(const FString& Name) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return nullptr;
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		if (Controller && Controller->GetPawn() && HeroName(Controller).Equals(Name, ESearchCase::IgnoreCase))
		{
			return Controller;
		}
	}
	return nullptr;
}

bool UBSPartySubsystem::TakeCredit(const APlayerController* From)
{
	const UBSPartySettings* Settings = UBSPartySettings::Get();
	const double Burst = static_cast<double>(FMath::Max(Settings->PartyRequestBurst, 1));
	// (A settings file is not held to the editor's limits: a rate that is not a number, or below 0.05, is not used.)
	const double Rate = FMath::IsFinite(Settings->PartyRequestsPerSecond) ? FMath::Max(static_cast<double>(Settings->PartyRequestsPerSecond), 0.05) : 1.0;
	FCredit& Credit = Credits.FindOrAdd(KeyOf(From));
	const double Now = FPlatformTime::Seconds();
	Credit.Credit = Credit.Credit < 0.0 ? Burst : FMath::Clamp(Credit.Credit + FMath::Max(Now - Credit.At, 0.0) * Rate, 0.0, Burst);
	Credit.At = Now;
	if (Credit.Credit < 1.0)
	{
		return false;
	}
	Credit.Credit -= 1.0;
	return true;
}

void UBSPartySubsystem::Refuse(APlayerController* To, const APawn* Hero, EBSPartyAsk Ask, int32 Number, EBSPartyRefusal Why, FBSPartyBook::FKey About)
{
	using namespace BSPartyLocal;
	FBSNetRequests::CountFor(*FString::Printf(TEXT("party.refused_%s"), FBSPartyWords::Refusal(Why)), Hero);
	const FBSPartyBook::FKey Mine = FindKey(To);
	const bool bYours = About && Mine && Book.AreTogether(Mine, About);
	// (A name the server does not know is never said back: "no such hero is here", and nothing more.)
	const FString Name = Why == EBSPartyRefusal::NoSuchHero ? FString() : NameOf(About);
	UE_LOG(LogBrokenSky, Display, TEXT("Parties: %s's request %d refused (%s%s%s)"), *HeroName(To), Number, FBSPartyWords::Refusal(Why), Name.IsEmpty() ? TEXT("") : TEXT(": "), *Name);
	FBSNetRequests::Notify(To, NoticeRefused, FBSNetArgs().AddInt(Number).AddInt(static_cast<int32>(Why)).AddInt(bYours ? 1 : 0).AddInt(static_cast<int32>(Ask))
		.SetText(Name.Left(MostNameCharacters)));
}

void UBSPartySubsystem::Settle()
{
	ForgetGone();
	TArray<FBSPartyBook::FNews> News;
	Book.Lapse(FPlatformTime::Seconds(), FMath::Max(static_cast<double>(UBSAIPlayerSettings::Get()->InviteLapseSeconds), 1.0), News);
	Tell(News);
}

void UBSPartySubsystem::Tell(const TArray<FBSPartyBook::FNews>& News, FBSPartyBook::FKey Asker, int32 Number)
{
	using namespace BSPartyLocal;
	for (const FBSPartyBook::FNews& Each : News)
	{
		const TCHAR* Word = FBSPartyWords::News(Each.What);
		APlayerController* To = ControllerOf(Each.To);
		const FString About = NameOf(Each.About);
		UE_LOG(LogBrokenSky, Display, TEXT("Parties: %s is told %s (%s)%s"), *NameOf(Each.To), Word, *About, To ? TEXT("") : TEXT(": gone, not sent"));
		if (!To)
		{
			continue;
		}
		FBSNetRequests::CountFor(*FString::Printf(TEXT("party.%s"), Word), To->GetPawn());
		FBSNetRequests::Notify(To, NoticeNews, FBSNetArgs().AddInt(static_cast<int32>(Each.What)).AddInt(Asker && Each.To == Asker ? Number : 0)
			.AddInt(Each.What == EBSPartyNews::Invited || Each.What == EBSPartyNews::Asked ? Each.Invite : 0).SetText(About.Left(MostNameCharacters)));
	}
	if (News.Num() > 0)
	{
		FramesAt = -1.0;   // who is in which party may have changed: the frames go at the next tick
	}
}

void UBSPartySubsystem::ForgetGone()
{
	TArray<FBSPartyBook::FKey> Gone;
	for (const TPair<FBSPartyBook::FKey, FPlayer>& Pair : Players)
	{
		if (!Pair.Value.Controller.IsValid())
		{
			Gone.Add(Pair.Key);
		}
	}
	for (const FBSPartyBook::FKey Key : Gone)
	{
		// His player left the server: out of his party, and his invites with him; the others are told (his name is
		// still known here until they have been).
		TArray<FBSPartyBook::FNews> News;
		Book.Gone(Key, News);
		UE_LOG(LogBrokenSky, Display, TEXT("Parties: %s's player has left the server"), *NameOf(Key));
		FBSNetRequests::Count(TEXT("party.gone"));
		Tell(News);
		Left.Add(NameOf(Key), TPair<FBSPartyBook::FKey, double>(Key, FPlatformTime::Seconds()));
		Players.Remove(Key);
		Credits.Remove(Key);
	}
	for (const TPair<FBSPartyBook::FKey, FPlayer>& Pair : Players)
	{
		NameIs(Pair.Key, HeroName(Pair.Value.Controller.Get()));
	}
	for (auto It = Left.CreateIterator(); It; ++It)
	{
		if (FPlatformTime::Seconds() - It.Value().Value > FMath::Max(Book.AgainSeconds, 1.0))
		{
			It.RemoveCurrent();
		}
	}
}

FBSNetPartyMember UBSPartySubsystem::FrameOf(FBSPartyBook::FKey Key) const
{
	FBSNetPartyMember Each;
	FBSFillerState Filler;
	const IBSPartyFillers* Crowd = Key < 0 ? FBSPartyQuestion::GetFillers(GetWorld()) : nullptr;
	if (Crowd && Crowd->DescribeFiller(FillerOf(Key), Filler))
	{
		Each.Player = Filler.State;
		Each.Name = Filler.Name;
		Each.RaceId = Filler.RaceId;
		Each.ClassId = Filler.ClassId;
		Each.bFemale = Filler.bFemale;
		Each.Level = Filler.Level;
		Each.Health = Filler.Health;
		Each.MaxHealth = Filler.MaxHealth;
		Each.bDead = Filler.bDead;
		Each.bFiller = true;
		Each.bHere = true;   // (the crowd knows where he walks, with a body or without)
		Each.Place = Filler.Place;
		return Each;
	}
	Each.Name = NameOf(Key);
	if (const APlayerController* Controller = ControllerOf(Key))
	{
		Each.Player = Controller->PlayerState;
		if (const ABSPlayerState* State = Controller->GetPlayerState<ABSPlayerState>(); State && State->HasHero())
		{
			Each.RaceId = State->GetHero().RaceId;
			Each.ClassId = State->GetHero().ClassId;
			Each.bFemale = State->GetHero().bFemale;
		}
		if (const APawn* Body = Controller->GetPawn())
		{
			Each.bHere = true;
			Each.Place = Body->GetActorLocation();
			if (const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Body))
			{
				Each.Level = Unit->GetLevel();
				Each.Health = Unit->GetHealth();
				Each.MaxHealth = Unit->GetMaxHealth();
				Each.bDead = Unit->IsDead();
			}
		}
	}
	return Each;
}

void UBSPartySubsystem::TellParts()
{
	TMap<ABSPlayerState*, EBSPartyPart> Now;
	for (const FBSPartyBook::FParty& Party : Book.GetParties())
	{
		for (const FBSPartyBook::FKey Member : Party.Members)
		{
			const APlayerController* Controller = ControllerOf(Member);
			if (ABSPlayerState* State = Controller ? Controller->GetPlayerState<ABSPlayerState>() : nullptr)
			{
				const EBSPartyPart Part = Book.PartOf(Member);
				Now.Add(State, Part == EBSPartyPart::Leader && Party.Members.Num() == 1 ? EBSPartyPart::LeadsFillers : Part);
			}
		}
		const IBSPartyFillers* Crowd = Party.Fillers.Num() > 0 ? FBSPartyQuestion::GetFillers(GetWorld()) : nullptr;
		for (const FBSPartyBook::FKey Member : Party.Fillers)
		{
			FBSFillerState Filler;
			if (ABSPlayerState* State = Crowd && Crowd->DescribeFiller(FillerOf(Member), Filler) ? Cast<ABSPlayerState>(Filler.State) : nullptr)   // Cast kept: as above
			{
				Now.Add(State, EBSPartyPart::Member);
			}
		}
	}
	for (const TWeakObjectPtr<ABSPlayerState>& Was : Marked)
	{
		if (ABSPlayerState* State = Was.Get(); State && !Now.Contains(State))
		{
			State->SetGroupPart(EBSPartyPart::None);
		}
	}
	Marked.Reset();
	for (const TPair<ABSPlayerState*, EBSPartyPart>& Pair : Now)
	{
		Pair.Key->SetGroupPart(Pair.Value);
		Marked.Add(Pair.Key);
	}
}

void UBSPartySubsystem::SendFrames()
{
	UWorld* World = GetWorld();
	TellParts();
	TMap<int32, FBSNetPartyState> Made;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		const FBSPartyBook::FKey Key = FindKey(Controller);
		const FBSPartyBook::FParty* Party = Key ? Book.PartyOf(Key) : nullptr;
		FBSNetPartyState His;
		for (const FBSPartyBook::FInvite& Waiting : Key ? Book.WaitingFor(Key) : TArray<FBSPartyBook::FInvite>())
		{
			const FBSNetPartyMember Asks = FrameOf(Waiting.From);
			FBSNetPartyCall& Call = His.Calls.AddDefaulted_GetRef();
			Call.Number = Waiting.Id;
			Call.bAsksToJoin = Waiting.bJoin;
			Call.Name = Asks.Name;
			Call.RaceId = Asks.RaceId;
			Call.ClassId = Asks.ClassId;
			Call.bFemale = Asks.bFemale;
			Call.Level = Asks.Level;
		}
		// A part of his controller from his first party, or the first question to him, on; one who had neither is sent
		// nothing.
		UBSNetPartyComponent* Part = Party || His.Calls.Num() > 0 ? UBSNetPartyComponent::Ensure(Controller) : UBSNetPartyComponent::Of(Controller);
		if (!Part)
		{
			continue;
		}
		if (!Party)
		{
			Part->SetState(His);
			continue;
		}
		FBSNetPartyState* State = Made.Find(Party->Id);
		if (!State)
		{
			State = &Made.Add(Party->Id);
			State->Party = Party->Id;
			for (const FBSPartyBook::FKey Member : Party->Members)
			{
				State->Members.Add(FrameOf(Member));
			}
			for (const FBSPartyBook::FKey Member : Party->Fillers)
			{
				State->Members.Add(FrameOf(Member));
			}
		}
		His.Party = State->Party;
		His.Members = State->Members;
		Part->SetState(His);
	}
}

void UBSPartySubsystem::SettleFillers()
{
	IBSPartyFillers* Crowd = FBSPartyQuestion::GetFillers(GetWorld());
	TArray<FBSPartyBook::FNews> News;
	TArray<FBSPartyBook::FKey> Gone;
	for (const FBSPartyBook::FParty& Party : Book.GetParties())
	{
		for (const FBSPartyBook::FKey Filler : Party.Fillers)
		{
			if (!Crowd || !Crowd->StaysHere(FillerOf(Filler)))
			{
				Gone.Add(Filler);
			}
		}
	}
	for (const FBSPartyBook::FKey Filler : Gone)
	{
		Book.RemoveFiller(Filler, News);
	}
	const UBSPartySettings* Settings = UBSPartySettings::Get();
	if (Crowd && Settings->bFillByItself)
	{
		// One at a time, where at least two players are together and a place has been left for a while. (Players alone are in
		// no party: nothing is filled for them unless they ask.)
		const double Now = FPlatformTime::Seconds();
		TakeSettings();
		TArray<FBSPartyBook::FKey> Leaders;
		TMap<int32, TPair<int32, double>> Clock;
		for (const FBSPartyBook::FParty& Party : Book.GetParties())
		{
			const TPair<int32, double>* Was = FillClock.Find(Party.Id);
			// (From the last player who came or went, also when one took another's place between two looks; a filler who came
			// a moment ago does not hold the next.)
			const double Since = (Was && Was->Key == Party.Changes) ? Was->Value : Now;
			Clock.Add(Party.Id, TPair<int32, double>(Party.Changes, Since));
			if (Party.Num() < Book.Most && Now - Since >= FMath::Max(static_cast<double>(Settings->FillAfterSeconds), 0.0))
			{
				Leaders.Add(Party.Members[0]);
			}
		}
		FillClock = MoveTemp(Clock);
		for (const FBSPartyBook::FKey Leader : Leaders)
		{
			const APlayerController* Controller = ControllerOf(Leader);
			const int32 Filler = Controller && Controller->GetPawn() ? Crowd->PickFiller(Controller->GetPawn()) : INDEX_NONE;
			TArray<FBSPartyBook::FNews> Comes;
			// (Not the one the leader has just put out.)
			if (Filler != INDEX_NONE && Book.MayAsk(FillerKey(Filler), Leader) && Book.AddFiller(Leader, FillerKey(Filler), Comes) == EBSPartyRefusal::None && JoinsAtOnce(Filler))
			{
				FBSNetRequests::CountFor(TEXT("party.filler_taken"), Controller->GetPawn());
				News.Append(Comes);
			}
		}
	}
	Tell(News);
	TellCrowd();
}

bool UBSPartySubsystem::JoinsAtOnce(int32 Filler)
{
	TellCrowd();
	const IBSPartyFillers* Crowd = FBSPartyQuestion::GetFillers(GetWorld());
	const FBSPartyBook::FParty* Party = Book.PartyWith(FillerKey(Filler));
	if (Crowd && Party && Crowd->Fills(Filler, Party->Id))
	{
		return true;
	}
	TArray<FBSPartyBook::FNews> Unsaid;
	Book.RemoveFiller(FillerKey(Filler), Unsaid);
	TellCrowd();
	return false;
}

void UBSPartySubsystem::TellCrowd()
{
	IBSPartyFillers* Crowd = FBSPartyQuestion::GetFillers(GetWorld());
	// The crowd hears of every party with fillers, each tick it is so (its players' heroes change: a death, a leader who
	// goes), and once when there are none any more.
	TArray<FBSFilledParty> Filled;
	for (const FBSPartyBook::FParty& Party : Book.GetParties())
	{
		if (Party.Fillers.Num() == 0)
		{
			continue;
		}
		FBSFilledParty& Each = Filled.AddDefaulted_GetRef();
		Each.Id = Party.Id;
		for (const FBSPartyBook::FKey Member : Party.Members)
		{
			const APlayerController* Controller = ControllerOf(Member);
			Each.Heroes.Add(Controller ? Controller->GetPawn() : nullptr);
		}
		for (const FBSPartyBook::FKey Filler : Party.Fillers)
		{
			Each.Fillers.Add(FillerOf(Filler));
		}
	}
	if (Crowd && (Filled.Num() > 0 || bFillersTold))
	{
		bFillersTold = !Crowd->SetParties(Filled) || Filled.Num() > 0;   // (not heard: told again on the next tick, an empty list too)
	}
}

void UBSPartySubsystem::TakeSettings()
{
	const float Again = UBSPartySettings::Get()->AskAgainSeconds;
	Book.Most = FMath::Min(BSPartyLocal::MostHere(), ABSGameState::Rule(this, TEXT("party"), FBSPartyRules::MostOnline));
	Book.AgainSeconds = FMath::IsFinite(Again) ? FMath::Max(static_cast<double>(Again), 0.0) : 0.0;
}

void UBSPartySubsystem::HandleInvite(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	using namespace BSPartyLocal;
	const int32 Number = Args.Int(0, 0);
	// (The credit first: one with no hero may not ask without end either.)
	if (!TakeCredit(From))
	{
		Refuse(From, Hero, EBSPartyAsk::Invite, Number, EBSPartyRefusal::Fast);
		return;
	}
	if (!Hero)
	{
		Refuse(From, Hero, EBSPartyAsk::Invite, Number, EBSPartyRefusal::NoHero);
		return;
	}
	// Its number (above 0), and either one body (his target) or a name: never both, nothing else. A body or a name
	// anywhere in the realm: an invite by name reaches any hero there, as the classic games' do.
	FString Name;
	if (!NamesOne(Args, Name))
	{
		Refuse(From, Hero, EBSPartyAsk::Invite, Number, EBSPartyRefusal::Form);
		return;
	}
	const bool bByHero = Name.IsEmpty();
	APlayerController* To = bByHero ? PlayerOfHero(Args.Actor(0)) : PlayerNamed(Name);
	const IBSPartyFillers* Crowd = To ? nullptr : FBSPartyQuestion::GetFillers(GetWorld());
	const int32 Filler = Crowd ? Crowd->FindFiller(bByHero ? Args.Actor(0) : nullptr, Name) : INDEX_NONE;
	if (Filler != INDEX_NONE)
	{
		// An AI player fills a place that is left, at once. (One on his way out of the realm is as good as gone.)
		Settle();
		const FBSPartyBook::FKey Asks = KeyOf(From);
		TArray<FBSPartyBook::FNews> Comes;
		TakeSettings();
		const bool bHas = Book.PartyWith(FillerKey(Filler)) != nullptr;
		EBSPartyRefusal Not = (bHas || Crowd->MayFill(Filler)) ? Book.AddFiller(Asks, FillerKey(Filler), Comes) : EBSPartyRefusal::NoSuchHero;
		if (Not == EBSPartyRefusal::None && !JoinsAtOnce(Filler))
		{
			Not = EBSPartyRefusal::NoSuchHero;
		}
		if (Not != EBSPartyRefusal::None)
		{
			Refuse(From, Hero, EBSPartyAsk::Invite, Number, Not, FillerKey(Filler));
			return;
		}
		FBSNetRequests::CountFor(TEXT("party.filler_taken"), Hero);
		Tell(Comes, Asks, Number);
		return;
	}
	if (!To || !To->GetPawn() || HeroName(To).IsEmpty())
	{
		Refuse(From, Hero, EBSPartyAsk::Invite, Number, EBSPartyRefusal::NoSuchHero);
		return;
	}
	Settle();
	const FBSPartyBook::FKey Mine = KeyOf(From);
	const FBSPartyBook::FKey His = KeyOf(To);
	TArray<FBSPartyBook::FNews> News;
	TakeSettings();
	const EBSPartyRefusal Why = Book.Invite(Mine, His, FPlatformTime::Seconds(), News);
	if (Why != EBSPartyRefusal::None)
	{
		Refuse(From, Hero, EBSPartyAsk::Invite, Number, Why, His);
		return;
	}
	FBSNetRequests::CountFor(TEXT("party.invite_taken"), Hero);
	TellCrowd();   // (the two may be together at once, where the one asked had asked him: see HandleAnswer)
	Tell(News, Mine, Number);
}

void UBSPartySubsystem::HandleJoin(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	using namespace BSPartyLocal;
	const int32 Number = Args.Int(0, 0);
	if (!TakeCredit(From))
	{
		Refuse(From, Hero, EBSPartyAsk::Join, Number, EBSPartyRefusal::Fast);
		return;
	}
	if (!Hero)
	{
		Refuse(From, Hero, EBSPartyAsk::Join, Number, EBSPartyRefusal::NoHero);
		return;
	}
	FString Name;
	if (!NamesOne(Args, Name))
	{
		Refuse(From, Hero, EBSPartyAsk::Join, Number, EBSPartyRefusal::Form);
		return;
	}
	const APlayerController* To = Name.IsEmpty() ? PlayerOfHero(Args.Actor(0)) : PlayerNamed(Name);
	if (!To || !To->GetPawn() || HeroName(To).IsEmpty())
	{
		// (An AI player leads no player's party.)
		const IBSPartyFillers* Crowd = FBSPartyQuestion::GetFillers(GetWorld());
		const bool bFiller = Crowd && Crowd->FindFiller(Name.IsEmpty() ? Args.Actor(0) : nullptr, Name) != INDEX_NONE;
		Refuse(From, Hero, EBSPartyAsk::Join, Number, bFiller ? EBSPartyRefusal::LeadsNone : EBSPartyRefusal::NoSuchHero);
		return;
	}
	Settle();
	const FBSPartyBook::FKey Mine = KeyOf(From);
	const FBSPartyBook::FKey His = KeyOf(To);
	TArray<FBSPartyBook::FNews> News;
	TakeSettings();
	const EBSPartyRefusal Why = Book.Join(Mine, His, FPlatformTime::Seconds(), News);
	if (Why != EBSPartyRefusal::None)
	{
		Refuse(From, Hero, EBSPartyAsk::Join, Number, Why, His);
		return;
	}
	FBSNetRequests::CountFor(TEXT("party.join_taken"), Hero);
	TellCrowd();
	Tell(News, Mine, Number);
}

void UBSPartySubsystem::HandleRemove(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	using namespace BSPartyLocal;
	const int32 Number = Args.Int(0, 0);
	// (One with no hero may put one out as well, as he may leave.)
	if (!TakeCredit(From))
	{
		Refuse(From, Hero, EBSPartyAsk::Remove, Number, EBSPartyRefusal::Fast);
		return;
	}
	FString Name;
	if (!NamesOne(Args, Name))
	{
		Refuse(From, Hero, EBSPartyAsk::Remove, Number, EBSPartyRefusal::Form);
		return;
	}
	Settle();
	const FBSPartyBook::FKey Leader = KeyOf(From);
	// Whom he means, among his own party alone: anybody else is "not of your party", whoever he is.
	FBSPartyBook::FKey Who = 0;
	if (const FBSPartyBook::FParty* Party = Book.PartyOf(Leader))
	{
		TArray<FBSPartyBook::FKey> All = Party->Members;
		All.Append(Party->Fillers);
		const AActor* Meant = Args.Actor(0);
		for (const FBSPartyBook::FKey Each : All)
		{
			const FBSNetPartyMember Is = FrameOf(Each);
			if (Name.IsEmpty() ? (Meant && Is.Player && (Meant == Is.Player.Get() || Meant == Is.Player->GetPawn())) : Is.Name.Equals(Name, ESearchCase::IgnoreCase))
			{
				Who = Each;
				break;
			}
		}
	}
	TArray<FBSPartyBook::FNews> News;
	TakeSettings();
	const EBSPartyRefusal Why = Book.PutOut(Leader, Who, FPlatformTime::Seconds(), News);
	if (Why != EBSPartyRefusal::None)
	{
		Refuse(From, Hero, EBSPartyAsk::Remove, Number, Why, Who);
		return;
	}
	FBSNetRequests::CountFor(TEXT("party.remove_taken"), Hero);
	TellCrowd();   // (at once, as when one leaves)
	Tell(News, Leader, Number);
}

void UBSPartySubsystem::HandleAnswer(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	using namespace BSPartyLocal;
	const int32 Number = Args.Int(0, 0);
	if (!TakeCredit(From))
	{
		Refuse(From, Hero, EBSPartyAsk::Answer, Number, EBSPartyRefusal::Fast);
		return;
	}
	if (!Hero)
	{
		Refuse(From, Hero, EBSPartyAsk::Answer, Number, EBSPartyRefusal::NoHero);
		return;
	}
	// Its number, yes or no, and the number of the invite, or of the request to be let in, that it answers (the server's).
	const int32 Yes = Args.Int(1, -1);
	const int32 Answered = Args.Int(2, 0);
	if (!OnlyInts(Args, 3) || Number <= 0 || (Yes != 0 && Yes != 1) || Answered <= 0)
	{
		Refuse(From, Hero, EBSPartyAsk::Answer, Number, EBSPartyRefusal::Form);
		return;
	}
	// (A player who has left, and an invite whose time is up, are out before the answer is judged.)
	Settle();
	const FBSPartyBook::FKey Who = KeyOf(From);
	FBSPartyBook::FKey Asker = 0;
	for (const FBSPartyBook::FInvite& Waiting : Book.WaitingFor(Who))
	{
		Asker = Waiting.Id == Answered ? Waiting.From : Asker;
	}
	TArray<FBSPartyBook::FNews> News;
	TakeSettings();
	const EBSPartyRefusal Why = Book.Answer(Who, Yes == 1, News, Answered, FPlatformTime::Seconds());
	if (Why != EBSPartyRefusal::None)
	{
		Refuse(From, Hero, EBSPartyAsk::Answer, Number, Why, Asker);
	}
	else
	{
		FBSNetRequests::CountFor(Yes == 1 ? TEXT("party.accepted") : TEXT("party.declined_asked"), Hero);
		TellCrowd();   // (at once: an AI player who gave his place to him strikes no further blow for the party)
	}
	Tell(News, Who, Number);
}

void UBSPartySubsystem::HandleLeave(APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
{
	using namespace BSPartyLocal;
	const int32 Number = Args.Int(0, 0);
	// (One with no hero may leave as well: nothing of his hero's is asked.)
	if (!TakeCredit(From))
	{
		Refuse(From, Hero, EBSPartyAsk::Leave, Number, EBSPartyRefusal::Fast);
		return;
	}
	if (!OnlyInts(Args, 1) || Number <= 0)
	{
		Refuse(From, Hero, EBSPartyAsk::Leave, Number, EBSPartyRefusal::Form);
		return;
	}
	Settle();
	TArray<FBSPartyBook::FNews> News;
	const FBSPartyBook::FKey Who = KeyOf(From);
	const EBSPartyRefusal Why = Book.Leave(Who, News);
	if (Why != EBSPartyRefusal::None)
	{
		Refuse(From, Hero, EBSPartyAsk::Leave, Number, Why);
		return;
	}
	FBSNetRequests::CountFor(TEXT("party.left_asked"), Hero);
	TellCrowd();   // (the same: another leads now, or the party is no more)
	Tell(News, Who, Number);
}

void UBSPartySubsystem::HandleKillShared(const FBSKillShare& Share)
{
	const AActor* Hero = Share.Member ? Share.Member->GetOwner() : nullptr;
	FBSNetRequests::CountFor(TEXT("party.kill_shared"), Hero);
	if (Share.bOwner)
	{
		FBSNetRequests::CountFor(TEXT("party.kill_owned"), Hero);
	}
	if (Share.bLoot)
	{
		FBSNetRequests::CountFor(TEXT("party.loot_turn"), Hero);
	}
	// The experience his share gave him, as a sum (for his hero too in a test).
	FBSNetRequests::Count(TEXT("party.kill_xp"), Share.Experience);
	const FString Name = FBSNetTools::TestsAllowed() ? FBSNetRequests::HeroCountName(Hero) : FString();
	if (!Name.IsEmpty())
	{
		FBSNetRequests::Count(*(FString(TEXT("party.kill_xp_")) + Name), Share.Experience);
	}
}

bool UBSPartySubsystem::AreTogether(const AActor* A, const AActor* B) const
{
	const FBSPartyBook::FKey KeyA = FindKey(A);
	const FBSPartyBook::FKey KeyB = KeyA ? FindKey(B) : 0;
	return KeyA && KeyB && Book.AreTogether(KeyA, KeyB);
}

void UBSPartySubsystem::MembersNear(const AActor* Of, const FVector& Where, float Radius, TArray<AActor*>& OutHeroes) const
{
	const FBSPartyBook::FParty* Party = Book.PartyWith(FindKey(Of));   // (a filler's party too: its players)
	for (const FBSPartyBook::FKey Member : Party ? Party->Members : TArray<FBSPartyBook::FKey>())
	{
		const APlayerController* Controller = ControllerOf(Member);
		APawn* Body = Controller ? Controller->GetPawn() : nullptr;
		if (Body && FVector::Dist(Body->GetActorLocation(), Where) <= Radius)
		{
			OutHeroes.Add(Body);
		}
	}
}

bool UBSPartySubsystem::IsFiller(const AActor* Hero) const
{
	const APawn* Body = Cast<APawn>(Hero);
	const APlayerState* State = Body ? Body->GetPlayerState() : nullptr;
	const IBSPartyFillers* Crowd = (State && State->IsABot()) ? FBSPartyQuestion::GetFillers(GetWorld()) : nullptr;
	return Crowd && Crowd->FindFiller(Hero, FString()) != INDEX_NONE;
}

int32 UBSPartySubsystem::PickLooter(const AActor* Of, const TArray<AActor*>& Takers)
{
	TArray<FBSPartyBook::FKey> Keys;
	for (const AActor* Hero : Takers)
	{
		Keys.Add(FindKey(Hero));
	}
	const FBSPartyBook::FKey Looter = Book.PickLooter(FindKey(Of), Keys);
	return FMath::Max(Keys.IndexOfByKey(Looter), 0);
}

FString UBSPartySubsystem::Describe(const AActor* Of) const
{
	const FBSPartyBook::FParty* Party = Book.PartyOf(FindKey(Of));
	if (!Party)
	{
		return TEXT("none");
	}
	TArray<FString> Names;
	for (const FBSPartyBook::FKey Member : Party->Members)
	{
		Names.Add(NameOf(Member));
	}
	for (const FBSPartyBook::FKey Filler : Party->Fillers)
	{
		Names.Add(NameOf(Filler) + TEXT(" (an AI player)"));
	}
	return FString::Printf(TEXT("party %d: %s (the first leads)"), Party->Id, *FString::Join(Names, TEXT(", ")));
}

// ------------------------------------------------------------------------------------------------ a client

const FBSNetPartyState* UBSPartySubsystem::LocalParty(const UWorld* World)
{
	const UBSNetPartyComponent* Part = UBSNetPartyComponent::Local(World);
	return Part && Part->GetState().Party != 0 && Part->GetState().Members.Num() >= 2 ? &Part->GetState() : nullptr;
}

void UBSPartySubsystem::SendAbout(const FName& Kind, AActor* Who, const FString& Name)
{
	FBSNetArgs Args;
	Args.AddInt(++RequestNumber);
	if (Who)
	{
		Args.AddActor(Who);
	}
	else
	{
		Args.SetText(Name);
	}
	FBSNetRequests::Send(GetWorld(), Kind, Args);
}

void UBSPartySubsystem::SendInvite(AActor* Hero, const FString& Name)
{
	SendAbout(BSPartyLocal::KindInvite, Hero, Name);
}

void UBSPartySubsystem::SendJoin(AActor* Hero, const FString& Name)
{
	SendAbout(BSPartyLocal::KindJoin, Hero, Name);
}

void UBSPartySubsystem::SendRemove(const FBSNetPartyMember& Member)
{
	SendAbout(BSPartyLocal::KindRemove, Member.Player, Member.Name);
}

TArray<FBSNetPartyCall> UBSPartySubsystem::GetCalls() const
{
	const UBSNetPartyComponent* Part = UBSNetPartyComponent::Local(GetWorld());
	TArray<FBSNetPartyCall> Calls = Part ? Part->GetState().Calls : TArray<FBSNetPartyCall>();
	Calls.RemoveAll([this](const FBSNetPartyCall& Each) { return IsAnswered(Each.Number); });
	return Calls;
}

bool UBSPartySubsystem::IsAnswered(int32 CallNumber) const
{
	// (An answer hides what it answered until that has gone from the server's word, so that the window does not come back
	// for a moment. If it still waits there after a few seconds with no word on the answer, the answer was lost: it is his
	// to answer again.)
	const FAnswered* Sent = AnswersGiven.Find(CallNumber);
	return Sent && (Sent->bHeard || FPlatformTime::Seconds() - Sent->At < 5.0);
}

FString UBSPartySubsystem::GetInviteFrom() const
{
	const TArray<FBSNetPartyCall> Calls = GetCalls();
	const FBSNetPartyCall* Invite = Calls.FindByPredicate([](const FBSNetPartyCall& Each) { return !Each.bAsksToJoin; });
	return Invite ? Invite->Name : FString();
}

bool UBSPartySubsystem::SendAnswer(int32 CallNumber, bool bAccept)
{
	if (!GetCalls().ContainsByPredicate([CallNumber](const FBSNetPartyCall& Each) { return Each.Number == CallNumber; }))
	{
		return false;
	}
	const UBSNetPartyComponent* Part = UBSNetPartyComponent::Local(GetWorld());
	for (auto It = AnswersGiven.CreateIterator(); It; ++It)
	{
		const int32 Named = It.Key();
		if (!Part || !Part->GetState().Calls.ContainsByPredicate([Named](const FBSNetPartyCall& Each) { return Each.Number == Named; }))
		{
			It.RemoveCurrent();   // (gone from the server's word)
		}
	}
	FAnswered Sent;
	Sent.Request = ++RequestNumber;
	Sent.At = FPlatformTime::Seconds();
	AnswersGiven.Add(CallNumber, Sent);
	FBSNetRequests::Send(GetWorld(), BSPartyLocal::KindAnswer, FBSNetArgs().AddInt(RequestNumber).AddInt(bAccept ? 1 : 0).AddInt(CallNumber));
	return true;
}

bool UBSPartySubsystem::SendAnswer(bool bAccept)
{
	const TArray<FBSNetPartyCall> Calls = GetCalls();
	const FBSNetPartyCall* Invite = Calls.FindByPredicate([](const FBSNetPartyCall& Each) { return !Each.bAsksToJoin; });
	return Invite && SendAnswer(Invite->Number, bAccept);
}

bool UBSPartySubsystem::IsSelf(const UWorld* World, const FBSNetPartyMember& Member)
{
	const ABSPlayerState* Mine = BSPartyLocal::OwnState(World);
	return Mine && (Member.Player ? Member.Player.Get() == Mine : (Mine->HasHero() && Member.Name == Mine->GetHero().Name));
}

bool UBSPartySubsystem::LeadsHere(const UWorld* World)
{
	const FBSNetPartyState* Party = LocalParty(World);
	return Party && IsSelf(World, Party->Members[0]);
}

FBSPartyMenu UBSPartySubsystem::MenuOf(const UWorld* World, const FBSNetPartyMember& Member)
{
	FBSPartyMenu Menu;
	Menu.bPlayer = true;
	Menu.bMine = true;
	Menu.bMayRemove = LeadsHere(World) && !IsSelf(World, Member);
	return Menu;
}

FBSPartyMenu UBSPartySubsystem::MenuOf(const UWorld* World, const AActor* Hero)
{
	FBSPartyMenu Menu;
	const APawn* Body = Cast<APawn>(Hero);
	const ABSPlayerState* His = Body ? Body->GetPlayerState<ABSPlayerState>() : nullptr;
	const ABSPlayerState* Mine = BSPartyLocal::OwnState(World);
	if (!His || !His->HasHero() || !Mine || His == Mine)
	{
		return Menu;
	}
	Menu.bPlayer = true;
	const FBSNetPartyState* Party = LocalParty(World);
	int32 Taken = 0;
	for (const FBSNetPartyMember& Each : Party ? Party->Members : TArray<FBSNetPartyMember>())
	{
		if (Each.Player.Get() == His)
		{
			return MenuOf(World, Each);
		}
		Taken += Each.bFiller ? 0 : 1;
	}
	// (An AI player takes a place that is left; a player takes an AI player's. With nobody but AI players beside him this
	// player may ask another leader, and leaves them behind. One who leads AI players only could be asked either way: this
	// player asks to join him, or invites him where he has players with him himself. So one of the two is offered, never both.)
	const EBSPartyPart Part = His->GetGroupPart();
	const int32 InHisWay = Party && His->IsABot() ? Party->Members.Num() : Taken;
	const bool bWithPlayers = Taken > 1;
	Menu.bMayAskToJoin = !bWithPlayers && (Part == EBSPartyPart::Leader || Part == EBSPartyPart::LeadsFillers);
	Menu.bMayInvite = (Part == EBSPartyPart::None || (Part == EBSPartyPart::LeadsFillers && bWithPlayers)) && (!Party || LeadsHere(World)) && InHisWay < FBSPartyRules::MostOnline;
	return Menu;
}

bool UBSPartySubsystem::WhereIs(const FBSNetPartyMember& Member, FVector& OutPlace)
{
	// (His body, where this window has one, moves more smoothly than the server's word of four times a second. Whether he is
	// in the world at all is the server's to say.)
	const APawn* Body = Member.Player ? Member.Player->GetPawn() : nullptr;
	OutPlace = Body ? Body->GetActorLocation() : FVector(Member.Place);
	return Member.bHere;
}

void UBSPartySubsystem::SendLeave()
{
	FBSNetRequests::Send(GetWorld(), BSPartyLocal::KindLeave, FBSNetArgs().AddInt(++RequestNumber));
}

void UBSPartySubsystem::ClientHeard(EBSPartyNews What, const FString& About, int32 Number)
{
	FBSNetRequests::Count(*FString::Printf(TEXT("heard.party.%s"), FBSPartyWords::News(What)));
	UE_LOG(LogBrokenSky, Display, TEXT("Parties: told %s (%s)%s"), FBSPartyWords::News(What), *About, Number > 0 ? *FString::Printf(TEXT(", the answer to request %d"), Number) : TEXT(""));
	// (What waits for his answer comes with the party's own state, UBSNetPartyComponent: the news is for the chat's line, and
	// says that an answer of his was taken.)
	for (TPair<int32, FAnswered>& Each : AnswersGiven)
	{
		Each.Value.bHeard = Each.Value.bHeard || (Number > 0 && Each.Value.Request == Number);
	}
	FBSUIPartyLines::ShowNews(GetWorld(), static_cast<int32>(What), About);
}

void UBSPartySubsystem::ClientAnswerRefused(EBSPartyRefusal Why, int32 Number)
{
	// Too fast, or not sent whole: it still waits on the server, and he may answer again. Anything else: the server has
	// nothing of that number for him now (it lapsed, was taken, or the party cannot take him), and its next word says so.
	const bool bStillHis = Why == EBSPartyRefusal::Fast || Why == EBSPartyRefusal::Form || Why == EBSPartyRefusal::NoHero;
	for (auto It = AnswersGiven.CreateIterator(); It; ++It)
	{
		if (It.Value().Request != Number)
		{
			continue;
		}
		if (bStillHis)
		{
			It.RemoveCurrent();
		}
		else
		{
			It.Value().bHeard = true;
		}
	}
}
