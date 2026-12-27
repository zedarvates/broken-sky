#include "BSQuestSubsystem.h"
#include "BSGameState.h"
#include "BSWorldRuleMath.h"
#include "Net/BSOdycerIsolation.h"
#include "BSChatSubsystem.h"
#include "BSAIPlayerSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSCreatureSubsystem.h"
#include "BSHeroCharacter.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSMountComponent.h"
#include "BSNet.h"
#include "BSNetCensus.h"
#include "BSNetRequests.h"
#include "BSNetTools.h"
#include "BSNpcCharacter.h"
#include "BSNpcSubsystem.h"
#include "BSQuestCheats.h"
#include "BSShellCheats.h"
#include "BSQuestSettings.h"
#include "BSGameSettings.h"
#include "BSStableSubsystem.h"
#include "BSText.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "Components/InputComponent.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "BSKeyMap.h"

namespace
{
	const FName QuestTalk(TEXT("talk"));
	const FName QuestDeliver(TEXT("deliver"));
	const FName QuestKill(TEXT("kill"));
	const FName QuestCollect(TEXT("collect"));
	const FName QuestListen(TEXT("listen"));
	const FName QuestKindNpc(TEXT("npc"));
	const FName QuestKindRole(TEXT("npc_role"));
	const FName QuestKindCreature(TEXT("creature"));
	const FName QuestRoleTrainer(TEXT("class_trainer"));
	/** quests-002: a thing of the bag handed to a person in their window (something that heals, to the wounded man). */
	const FName QuestGive(TEXT("give"));
	const FName QuestChoose(TEXT("choose"));

	/** (online piece K) What the server gave a hero, for an online test to read with BSNetRequests: the total of all
	 *  players, and in a game started for tests his own (<What>_<his name>) too. On a server only. */
	void CountGiven(const UObject* WorldContext, const TCHAR* What, const AActor* Hero, int32 Amount)
	{
		const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
		if (FBSNet::IsSinglePlayer(World) || FBSNet::IsJoinedClient(World) || Amount <= 0)
		{
			return;
		}
		FBSNetRequests::Count(What, Amount);
		const FString Name = FBSNetTools::TestsAllowed() ? FBSNetRequests::HeroCountName(Hero) : FString();
		if (!Name.IsEmpty())
		{
			FBSNetRequests::Count(*(FString(What) + TEXT("_") + Name), Amount);
		}
	}
}

void UBSQuestSession::Reset()
{
	Progress.Reset();
	AcceptOrder.Reset();
	Titles.Reset();
	Unlocks.Reset();
	UsedPoints.Reset();
	UsedPointQuests.Reset();
	ChosenMount = NAME_None;
	Boards.Reset();
	Tallies.Reset();
}

UBSQuestSubsystem* UBSQuestSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSQuestSubsystem>() : nullptr;
}

bool UBSQuestSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UBSQuestSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSQuestSubsystem, STATGROUP_Tickables);
}

void UBSQuestSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	Settings = UBSQuestSettings::Get();
	bLogEvents = Settings->bLogEvents;
	UBSQuestCheats::RegisterWithCheatManagers();
	// (online piece K) The experience a hand-in paid, which a test may ask for before any was paid.
	FBSNetRequests::MayCountForHero({ TEXT("quest.experience_given") });
	// (online piece V) The quest books of the players here: none in an empty realm.
	FBSNetCensus::Add(TEXT("quests.books"), [](const UWorld& World) { const UBSQuestSubsystem* Mine = Get(&World); return Mine ? Mine->ServedHeroes.Num() : 0; });
	FBSNetCensus::Add(TEXT("quests.heroes"), [](const UWorld& World) { const UBSQuestSubsystem* Mine = Get(&World); return Mine ? Mine->ServedIndex.Num() : 0; });
	FBSNetCensus::Add(TEXT("quests.sights"), [](const UWorld& World) { const UBSQuestSubsystem* Mine = Get(&World); return Mine ? Mine->AskedSights.Num() : 0; });
	// The shell game's test commands from the level's start, not only once its table stands: BSOldWay, the game's own
	// word on a bs.OldWay switch, is asked by a capture far from the table too (the dog's lead).
	UBSShellCheats::RegisterWithCheatManagers();
	RegisterWithRealm();
}

bool UBSQuestSubsystem::EnsureData() const
{
	if (!Data.OwnBoardQuests)
	{
		// Online (online-h): while a server's rules act for a hero, a board's quest is his own, filled from his notice.
		Data.OwnBoardQuests = [this]() -> const TArray<FBSQuestSpec>* { return Served && Served->BoardQuests.Num() > 0 ? &Served->BoardQuests : nullptr; };
	}
	if (!Data.bLoaded)
	{
		FString Error;
		if (Data.Load(Error))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Quests: read %s"), *Data.Summary);
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("Quests: %s (run python Tools/AIPlayers/sync_data.py)"), *Error);
		}
	}
	return Data.Quests.Num() > 0;
}

UBSQuestSession* UBSQuestSubsystem::GetSession() const
{
	if (Served)
	{
		return Served->Book;   // online, the hero a server's rules act for
	}
	const UWorld* World = GetWorld();
	if (FBSNet::IsDedicatedServer(World))
	{
		return nullptr;   // it has no player of its own
	}
	if (FBSNet::IsJoinedClient(World))
	{
		return JoinedBook;   // the server's, as this client was told it: none before its first word
	}
	UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UBSQuestSession>() : nullptr;
}

UBSNpcSubsystem* UBSQuestSubsystem::GetPeople() const
{
	return UBSNpcSubsystem::Get(this);
}

UBSCombatComponent* UBSQuestSubsystem::GetPlayerCombat() const
{
	if (Served)
	{
		return Served->Unit.Get();
	}
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	return Combat ? Combat->GetPlayerCombat() : nullptr;
}

int32 UBSQuestSubsystem::PlayerLevel() const
{
	if (const UBSCombatComponent* Player = GetPlayerCombat())
	{
		return Player->GetLevel();
	}
	if (Served)
	{
		return 1;   // (never another player's)
	}
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const ACharacter* Hero = Controller ? IBSHeroPawn::CharacterOf(Controller->GetPawn()) : nullptr;
	return Hero ? FMath::Max(Cast<IBSHeroPawn>(Hero)->GetIdentity().Level, 1) : 1;
}

FName UBSQuestSubsystem::PlayerClass() const
{
	if (const UBSCombatComponent* Player = GetPlayerCombat())
	{
		return Player->GetClassId();
	}
	if (Served)
	{
		return NAME_None;
	}
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const ACharacter* Hero = Controller ? IBSHeroPawn::CharacterOf(Controller->GetPawn()) : nullptr;
	return Hero ? Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId : NAME_None;
}

FString UBSQuestSubsystem::NpcName(FName NpcId) const
{
	FBSNpcSpec Spec;
	const UBSNpcSubsystem* People = GetPeople();
	return People && People->GetNpcSpec(NpcId, Spec) ? Spec.Name : NpcId.ToString();
}

void UBSQuestSubsystem::Note(const FString& Text) const
{
	if (bLogEvents)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Quests %.2f: %s"), Now, *Text);
	}
}

void UBSQuestSubsystem::Post(const FString& Text)
{
	if (bDeferChat)
	{
		PendingLines.Add(Text);
		return;
	}
	if (UBSChatSubsystem* Chat = UBSChatSubsystem::Get(this))
	{
		Chat->PostSystem(Text);
	}
}

void UBSQuestSubsystem::Toast(const FString& Title, const FString& Line) const
{
	if (Settings->ToastSeconds <= 0.f)
	{
		return;
	}
	if (UBSUISubsystem* Interface = UBSUISubsystem::Get(this))
	{
		Interface->ShowToast(Title, Line, Settings->ToastIcon, Settings->ToastSeconds);
	}
}

void UBSQuestSubsystem::ShowError(const FString& Text) const
{
	if (UBSUISubsystem* Interface = UBSUISubsystem::Get(this))
	{
		Interface->ShowError(Text);
		++ErrorsShown;           // (tests: what reached the interface)
		LastErrorShown = Text;
	}
	Note(FString::Printf(TEXT("refused: %s"), *Text));
}

void UBSQuestSubsystem::Changed()
{
	if (Served)
	{
		Served->bChanged = true;   // his client is sent it; nothing is drawn or saved here
		Served->bRecordLook = true;   // (a realm server: WatchRecord looks whether it is a step to write at once)
		return;
	}
	NextMarkers = 0.0;
	if (UBSNpcSubsystem* People = GetPeople())
	{
		People->RefreshMarkers();
	}
	OnQuestLogChanged.Broadcast();
	if (!bRestoring && !FBSNet::IsJoinedClient(GetWorld()))
	{
		AskSave(TEXT("the quests changed"));
	}
}

const TCHAR* UBSQuestSubsystem::StateWord(EBSQuestState State)
{
	switch (State)
	{
	case EBSQuestState::Unavailable: return TEXT("unavailable");
	case EBSQuestState::Available: return TEXT("available");
	case EBSQuestState::Active: return TEXT("active");
	case EBSQuestState::ReadyToTurnIn: return TEXT("ready to hand in");
	case EBSQuestState::Done: return TEXT("done");
	default: return TEXT("?");
	}
}

// ------------------------------------------------------------------------------------------------ state

EBSQuestState UBSQuestSubsystem::GetQuestState(FName QuestId) const
{
	const UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = EnsureData() ? Data.Find(QuestId) : nullptr;
	if (!Quest || !Session)
	{
		return EBSQuestState::Unavailable;
	}
	if (const FBSQuestProgress* Progress = Session->Progress.Find(QuestId))
	{
		return Progress->State;
	}
	if (!FBSNet::IsSinglePlayer(GetWorld()) && !WorksOnline(*Quest))
	{
		return EBSQuestState::Unavailable;   // not online yet: nobody offers it there
	}
	for (const FName& Before : Quest->PrerequisiteQuests)
	{
		const FBSQuestProgress* Other = Session->Progress.Find(Before);
		if (!Other || Other->State != EBSQuestState::Done)
		{
			return EBSQuestState::Unavailable;
		}
	}
	return Quest->MinLevel > PlayerLevel() ? EBSQuestState::Unavailable : EBSQuestState::Available;
}

int32 UBSQuestSubsystem::GetActiveCount() const
{
	const UBSQuestSession* Session = GetSession();
	return Session ? Session->AcceptOrder.Num() : 0;
}

int32 UBSQuestSubsystem::GetCompletedCount() const
{
	int32 Count = 0;
	if (const UBSQuestSession* Session = GetSession())
	{
		for (const TPair<FName, FBSQuestProgress>& Pair : Session->Progress)
		{
			Count += Pair.Value.State == EBSQuestState::Done ? 1 : 0;
		}
	}
	return Count;
}

void UBSQuestSubsystem::GetOpenObjectives(const FBSQuestSpec& Quest, const FBSQuestProgress& Progress, TArray<const FBSQuestObjectiveSpec*>& Out) const
{
	Out.Reset();
	if (Progress.State != EBSQuestState::Active || !Quest.Steps.IsValidIndex(Progress.Step))
	{
		return;
	}
	const FBSQuestStepSpec& Step = Quest.Steps[Progress.Step];
	for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
	{
		if (Progress.Counts.FindRef(Objective.Id) < Objective.Count)
		{
			Out.Add(&Objective);
			if (!Step.bAnyOrder)
			{
				break;   // top to bottom: only the next one
			}
		}
	}
}

FString UBSQuestSubsystem::TrackerText(const FBSQuestObjectiveSpec& Objective, int32 Count)
{
	if (Objective.Tracker.Contains(TEXT("{n}")))
	{
		// "{total}" is how many it asks: a board's notice asks a count of its own (5 to 10 boars), its line cannot write it.
		return FBSText::Tr(Objective.Tracker).Replace(TEXT("{n}"), *FString::FromInt(Count)).Replace(TEXT("{total}"), *FString::FromInt(Objective.Count));
	}
	return Objective.Count > 1 ? BSFMT("{Objective}: {Count}/{Needed}", { TEXT("Objective"), Objective.Tracker }, { TEXT("Count"), Count }, { TEXT("Needed"), Objective.Count })
		: Objective.Tracker;
}

bool UBSQuestSubsystem::Advance(FName QuestId, FName ObjectiveId, int32 Amount)
{
	UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	FBSQuestProgress* Progress = Session ? Session->Progress.Find(QuestId) : nullptr;
	const FBSQuestObjectiveSpec* Objective = Quest ? Data.FindObjective(*Quest, ObjectiveId) : nullptr;
	if (!Progress || !Objective || Progress->State != EBSQuestState::Active || Amount <= 0)
	{
		return false;
	}
	int32& Count = Progress->Counts.FindOrAdd(ObjectiveId);
	if (Count >= Objective->Count)
	{
		return false;
	}
	Count = FMath::Min(Count + Amount, Objective->Count);
	const int32 NewCount = Count;
	Progress->ChangedAt.Add(ObjectiveId, static_cast<float>(Now));
	const bool bDone = NewCount >= Objective->Count;
	Note(FString::Printf(TEXT("%s %s: %d of %d%s"), *QuestId.ToString(), *ObjectiveId.ToString(), NewCount, Objective->Count, bDone ? TEXT(" (done)") : TEXT("")));
	Tell(EBSQuestWord::Counted, QuestId, ObjectiveId, NewCount);

	// A step whose objectives are all met gives way to the next; past the last the quest is ready.
	const int32 StepBefore = Progress->Step;
	while (Quest->Steps.IsValidIndex(Progress->Step) && IsStepPassed(*Quest, *Progress, Progress->Step))
	{
		++Progress->Step;
	}
	if (Progress->Step >= Quest->Steps.Num())
	{
		Progress->State = EBSQuestState::ReadyToTurnIn;
		Note(FString::Printf(TEXT("%s is ready to hand in to %s"), *QuestId.ToString(), *Quest->TurnIn.ToString()));
		Tell(EBSQuestWord::Ready, QuestId);
	}
	else if (Progress->Step != StepBefore)
	{
		CreditCarried(QuestId);   // the new step may ask for what he already carries
		CreditStates(QuestId);   // ...or for what he has done already (a guild, a mount, the chair he sits in)
		Tell(EBSQuestWord::StepOpened, QuestId);   // and its giver may have words for it (Oswin, when the lap begins)
	}
	Changed();
	return true;
}

void UBSQuestSubsystem::CreditCarried(FName QuestId)
{
	const UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	const FBSQuestProgress* Progress = Session ? Session->Progress.Find(QuestId) : nullptr;
	if (!Quest || !Progress)
	{
		return;
	}
	TArray<const FBSQuestObjectiveSpec*> Open;
	GetOpenObjectives(*Quest, *Progress, Open);
	for (const FBSQuestObjectiveSpec* Objective : Open)
	{
		if (Objective->Type != QuestCollect || Objective->TargetKind != QuestKindCreature || Objective->Item.IsNone())
		{
			continue;
		}
		const int32 Counted = Progress->Counts.FindRef(Objective->Id);
		const int32 Carried = FMath::Min(GetItemCount(Objective->Item), Objective->Count);
		if (Carried > Counted)
		{
			Note(FString::Printf(TEXT("%s %s: he carries %d of %s already, they count"), *QuestId.ToString(), *Objective->Id.ToString(), Carried, *Objective->Item.ToString()));
			// The counts have changed under this pass and the step may have moved on: look again from the start, but
			// only if something was counted (a refused count must not come round again).
			if (Advance(QuestId, Objective->Id, Carried - Counted))
			{
				CreditCarried(QuestId);
			}
			return;
		}
		// He does not carry it: whoever does must be there to be met. One he felled before the quest is due again soon,
		// as many as the objective still asks for.
		if (Settings->WantedCreatureBackSeconds > 0.f && !Objective->TargetId.IsNone())
		{
			if (UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
			{
				Creatures->HurryBack(Objective->TargetId, Settings->WantedCreatureBackSeconds, Objective->Count - Counted);
			}
		}
	}
}

bool UBSQuestSubsystem::StartQuest(const FBSQuestSpec& Quest)
{
	UBSQuestSession* Session = GetSession();
	if (!Session || Session->Progress.Contains(Quest.Id))
	{
		return false;
	}
	if (Session->AcceptOrder.Num() >= Settings->MaxActiveQuests)
	{
		Tell(EBSQuestWord::LogFull);
		return false;
	}
	Session->Progress.Add(Quest.Id, FBSQuestProgress());
	Session->AcceptOrder.Add(Quest.Id);
	Note(FString::Printf(TEXT("accepted %s (%s)"), *Quest.Id.ToString(), *Quest.Title));
	Tell(EBSQuestWord::Accepted, Quest.Id);
	for (const FBSQuestItemSpec& Item : Quest.AcceptItems)
	{
		GiveItem(Item.Item, Item.Count, true);
	}
	Tell(EBSQuestWord::AcceptedShown, Quest.Id);
	CreditCarried(Quest.Id);
	// What he has done already and the first step asks for counts now (task items-001: a hero in a guild who takes A
	// Banner to Stand Under has its step at once).
	CreditStates(Quest.Id);
	Changed();
	return true;
}

// ------------------------------------------------------------------------------------------------ items, silver, titles

UBSInventoryComponent* UBSQuestSubsystem::GetBag() const
{
	if (Served)
	{
		return Served->Bag.Get();
	}
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	return Items ? Items->GetPlayerInventory() : nullptr;
}

int32 UBSQuestSubsystem::GetItemCount(FName ItemId) const
{
	const UBSInventoryComponent* Bag = GetBag();
	return Bag ? Bag->CountOf(ItemId) : 0;
}

int32 UBSQuestSubsystem::GetSilver() const
{
	const UBSInventoryComponent* Bag = GetBag();
	return Bag ? Bag->GetMoney() : 0;
}

void UBSQuestSubsystem::GetTitles(TArray<FString>& OutTitles) const
{
	OutTitles.Reset();
	const UBSQuestSession* Session = GetSession();
	if (!Session)
	{
		return;
	}
	const UBSChatSubsystem* Chat = UBSChatSubsystem::Get(this);
	const FString Name = Chat ? Chat->GetPlayerIdentity().Name : FString();
	for (const FName& TitleId : Session->Titles)
	{
		if (const FBSQuestTitleSpec* Title = Data.Titles.Find(TitleId))
		{
			OutTitles.Add(Title->ShownAs.Replace(TEXT("{name}"), *Name));
		}
	}
}

FString UBSQuestSubsystem::GetTitledName(const FString& Name) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session || Name.IsEmpty())
	{
		return Name;
	}
	for (int32 Index = Session->Titles.Num() - 1; Index >= 0; --Index)
	{
		const FBSQuestTitleSpec* Title = Data.Titles.Find(Session->Titles[Index]);
		if (Title && Title->ShownAs.Contains(TEXT("{name}")))
		{
			return FBSText::Tr(Title->ShownAs).Replace(TEXT("{name}"), *Name);
		}
	}
	return Name;
}

void UBSQuestSubsystem::UpdateGreetName()
{
	if (Now < NextGreetName)
	{
		return;
	}
	NextGreetName = Now + 1.0;
	UBSNpcSubsystem* People = GetPeople();
	const UBSQuestSession* Session = GetSession();
	const UBSChatSubsystem* Chat = UBSChatSubsystem::Get(this);
	if (!People || !Session || !Chat || !EnsureData())
	{
		return;
	}
	// The design (The Glide Home): villagers and AI players in the square greet the player by the title.
	FString Wanted;
	const FString Name = Chat->GetPlayerIdentity().Name;
	if (!Name.IsEmpty() && !Settings->TitleGreetState.IsNone() && People->HasWorldState(Settings->TitleGreetState))
	{
		for (const FBSQuestSpec& Quest : Data.Quests)
		{
			const FBSQuestTitleSpec* Title = Quest.WorldChange == Settings->TitleGreetState && Session->Titles.Contains(Quest.TitleId) ? Data.Titles.Find(Quest.TitleId) : nullptr;
			if (Title)
			{
				Wanted = Title->ShownAs.Replace(TEXT("{name}"), *Name);
				break;
			}
		}
	}
	// Each of the two is told until it has the name of now (the AI players' subsystem may come later than the people).
	UBSAIPlayerSubsystem* AI = UBSAIPlayerSubsystem::Get(this);
	const bool bPeopleDue = People->GetPlayerGreetName() != Wanted;
	const bool bAIDue = AI && AI->GetPlayerGreetName() != Wanted;
	if (!bPeopleDue && !bAIDue)
	{
		return;
	}
	// Taking the title away needs no place; giving it needs the square's.
	FVector Around = FVector::ZeroVector;
	FString PlaceName;
	if (!Wanted.IsEmpty() && !People->GetPlaceLocation(Settings->TitleGreetPlace, Around, PlaceName))
	{
		return;   // the people are not in the level yet: asked again in a second
	}
	if (bPeopleDue)
	{
		People->SetPlayerGreetName(Wanted, Around, Settings->TitleGreetRadius);
	}
	if (bAIDue)
	{
		AI->SetPlayerGreetName(Wanted, Around, Settings->TitleGreetRadius);
	}
	GreetName = Wanted;
	Note(FString::Printf(TEXT("within %.0f m of %s the hero is greeted as '%s'"), Settings->TitleGreetRadius / 100.f, PlaceName.IsEmpty() ? TEXT("the square") : *PlaceName, Wanted.IsEmpty() ? TEXT("(his own name)") : *Wanted));
}

void UBSQuestSubsystem::GiveItem(FName ItemId, int32 Count, bool bSay)
{
	if (ItemId.IsNone() || Count <= 0)
	{
		return;
	}
	UBSInventoryComponent* Bag = GetBag();
	if (!Bag)
	{
		// Not in play: the player's hero is a unit of combat, with his inventory, from his first frame.
		UE_LOG(LogBrokenSky, Error, TEXT("Quests: %d x %s not given: the hero has no inventory (combat has not made him a unit)"), Count, *ItemId.ToString());
		return;
	}
	// The quests' own line first, so that the inventory's "Your bag is full: ... waits until there is room" follows it.
	if (bSay)
	{
		Tell(EBSQuestWord::Received, NAME_None, ItemId, Count);
	}
	// What does not fit into the slots waits in the inventory and goes in by itself when there is room; the inventory
	// says so (OnBagFull: the interface's red line and its line in the chat).
	const int32 Waiting = Bag->AddItem(ItemId, Count, EBSItemWhy::Quest);
	Note(FString::Printf(TEXT("the hero receives %d x %s (now %d%s)"), Count, *ItemId.ToString(), Bag->CountOf(ItemId),
		Waiting > 0 ? *FString::Printf(TEXT("; the bag is full, %d of them wait for room"), Waiting) : TEXT("")));
}

bool UBSQuestSubsystem::TakeItem(FName ItemId, int32 Count)
{
	UBSInventoryComponent* Bag = GetBag();
	if (!Bag || Count <= 0 || Bag->CountOf(ItemId) < Count)
	{
		return false;
	}
	// The quests' own hand: the guard below leaves it alone.
	bTakingItem = true;
	const int32 Taken = Bag->RemoveItem(ItemId, Count);
	bTakingItem = false;
	Note(FString::Printf(TEXT("the hero hands over %d x %s (now %d)"), Taken, *ItemId.ToString(), Bag->CountOf(ItemId)));
	return Taken == Count;
}

int32 UBSQuestSubsystem::GetItemNeeded(FName ItemId) const
{
	// What the quests of the log count on: a thing still to deliver (as many as are still to hand over), a thing an
	// open use needs (one: the taper lights six lamps), and what was gathered for a quest (as many as it counted).
	static const FName KindObject(TEXT("object"));
	static const FName TypeInteract(TEXT("interact"));
	const UBSQuestSession* Session = GetSession();
	if (ItemId.IsNone() || !Session || !EnsureData())
	{
		return 0;
	}
	int32 Needed = 0;
	for (const FName& QuestId : Session->AcceptOrder)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (!Quest || !Progress)
		{
			continue;
		}
		int32 Deliver = 0, Use = 0, Gathered = 0;
		for (const FBSQuestStepSpec& Step : Quest->Steps)
		{
			for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
			{
				const int32 Count = FMath::Min(Progress->Counts.FindRef(Objective.Id), Objective.Count);
				if (Objective.Type == QuestCollect)
				{
					const FBSQuestObjectSpec* Object = Objective.TargetKind == KindObject ? Data.Objects.Find(Objective.TargetId) : nullptr;
					if ((Object && !Object->Gives.IsNone() ? Object->Gives : Objective.Item) == ItemId)
					{
						Gathered += Count;
					}
				}
				else if (Objective.Item == ItemId && Count < Objective.Count)
				{
					if (Objective.Type == QuestDeliver)
					{
						Deliver += Objective.Count - Count;
					}
					else if (Objective.Type == TypeInteract)
					{
						Use = 1;
					}
				}
			}
		}
		Needed += FMath::Max3(Deliver, Use, Gathered);
	}
	return Needed;
}

void UBSQuestSubsystem::HandleBagItemRemoved(FName ItemId, int32 Count)
{
	KeptCount = 0;   // (what is put back below is this removal's; another hero's sale on a server never finds it)
	// The bag lets a thing be thrown away, and a vendor takes whatever has a price; a thing a quest of the log still
	// needs stays all the same. The inventory has no way to refuse yet (INVENTORY.md), so what left is put back at once.
	UBSInventoryComponent* Bag = GetBag();
	if (bTakingItem || bRestoring || !Bag || Count <= 0)
	{
		return;
	}
	const int32 Missing = GetItemNeeded(ItemId) - Bag->CountOf(ItemId);
	if (Missing <= 0)
	{
		return;
	}
	const int32 Back = FMath::Min(Missing, Count);
	KeptItem = ItemId;
	KeptCount = Back;
	KeptAt = Now;
	KeptFor = Served;
	Bag->AddItem(ItemId, Back, EBSItemWhy::Other);
	Note(FString::Printf(TEXT("%d x %s left the bag by another hand while a quest of the log needs it: %d put back (now %d, needed %d)"), Count, *ItemId.ToString(), Back,
		Bag->CountOf(ItemId), GetItemNeeded(ItemId)));
	Tell(EBSQuestWord::Kept, NAME_None, ItemId, Back);
}

void UBSQuestSubsystem::HandleTraded(FName NpcId, FName ItemId, int32 Count, int32 Silver, bool bBought)
{
	// The sale of a thing that was put back is undone: its silver goes back to the vendor.
	if (bBought || ItemId != KeptItem || KeptCount <= 0 || Now - KeptAt > 0.5 || Count <= 0)
	{
		return;
	}
	TGuardValue<UBSQuestServed*> Serving(Served, KeptFor.Get());   // (on a server: whose sale it was)
	const int32 Refund = static_cast<int32>(static_cast<int64>(Silver) * FMath::Min(KeptCount, Count) / Count);
	KeptCount = 0;
	UBSInventoryComponent* Bag = GetBag();
	if (Bag && Refund > 0 && Bag->AddMoney(-Refund))
	{
		Note(FString::Printf(TEXT("the sale of %s to %s is undone: %d silver go back"), *ItemId.ToString(), *NpcId.ToString(), Refund));
	}
}

bool UBSQuestSubsystem::PurseTakes(int32 Silver) const
{
	const UBSInventoryComponent* Bag = GetBag();
	return !Bag || Silver <= 0 || ABSGameState::PurseAllows(this, Bag->GetMoney(), int64(Bag->GetMoney()) + Silver);
}

void UBSQuestSubsystem::GiveSilver(int32 Amount)
{
	if (Amount <= 0)
	{
		return;
	}
	UBSInventoryComponent* Bag = GetBag();
	if (!Bag)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Quests: %d silver not given: the hero has no inventory (combat has not made him a unit)"), Amount);
		return;
	}
	if (!Bag->AddMoney(Amount))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Quests: %d silver not given: the purse takes no more"), Amount);
		return;
	}
	Note(FString::Printf(TEXT("the hero receives %d silver (the purse holds %d)"), Amount, Bag->GetMoney()));
	Tell(EBSQuestWord::Silver, NAME_None, NAME_None, Amount);
}

void UBSQuestSubsystem::TakeQuestItems(const FBSQuestSpec& Quest, bool bGathered)
{
	// What the quest handed out and was not used up (a taper, a letter, a frame), and what was gathered for it (five
	// shards, four bundles): as many as the quest's own, and no more than he still carries.
	static const FName KindObject(TEXT("object"));
	TMap<FName, int32> Own;
	for (const FBSQuestItemSpec& Item : Quest.AcceptItems)
	{
		Own.FindOrAdd(Item.Item) += Item.Count;
	}
	// What it handed out and was delivered already is not its own any more (board-002: two notices may each carry a parcel
	// of the same kind; the one delivered first must not take the other's at its hand-in).
	const UBSQuestSession* Session = GetSession();
	const FBSQuestProgress* Progress = Session ? Session->Progress.Find(Quest.Id) : nullptr;
	for (const FBSQuestStepSpec& Step : Quest.Steps)
	{
		for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
		{
			int32* Handed = Progress && Objective.Type == QuestDeliver && !Objective.Item.IsNone() ? Own.Find(Objective.Item) : nullptr;
			if (Handed)
			{
				*Handed = FMath::Max(0, *Handed - FMath::Min(Progress->Counts.FindRef(Objective.Id), Objective.Count));
			}
		}
	}
	for (const FBSQuestStepSpec& Step : Quest.Steps)
	{
		for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
		{
			if (!Objective.Gives.IsNone())
			{
				Own.FindOrAdd(Objective.Gives) += 1;
			}
			if (bGathered && Objective.Type == QuestCollect)
			{
				const FBSQuestObjectSpec* Object = Objective.TargetKind == KindObject ? Data.Objects.Find(Objective.TargetId) : nullptr;
				const FName Item = Object && !Object->Gives.IsNone() ? Object->Gives : Objective.Item;
				if (!Item.IsNone())
				{
					int32& Count = Own.FindOrAdd(Item);
					Count = FMath::Max(Count, Objective.Count);
				}
			}
		}
	}
	for (const TPair<FName, int32>& Pair : Own)
	{
		const int32 Left = FMath::Min(GetItemCount(Pair.Key), Pair.Value);
		if (Left > 0)
		{
			TakeItem(Pair.Key, Left);
		}
	}
}

void UBSQuestSubsystem::EarnTitle(FName TitleId)
{
	UBSQuestSession* Session = GetSession();
	const FBSQuestTitleSpec* Title = Data.Titles.Find(TitleId);
	if (!Session || !Title || Session->Titles.Contains(TitleId))
	{
		return;
	}
	Session->Titles.Add(TitleId);
	Note(FString::Printf(TEXT("title %s earned"), *TitleId.ToString()));
	Tell(EBSQuestWord::Title, NAME_None, TitleId);
}

// ------------------------------------------------------------------------------------------------ what the log and the window read

bool UBSQuestSubsystem::GivesToPlayer(FName ItemId) const
{
	// A thing made for one class (a weapon, weapons-001) is given only to a hero of that class; while his class is not
	// known, to nobody (the Dark Beacon would give all five).
	const FBSQuestItemInfo* Info = Data.Items.Find(ItemId);
	const FName Class = PlayerClass();
	return !Info || Info->ForClass.IsNone() || (!Class.IsNone() && Info->ForClass == Class);
}

const TArray<FBSQuestItemSpec>& UBSQuestSubsystem::RewardItemsOf(const FBSQuestSpec& Quest)
{
	// (Until the swap of the heroes, armour-swap-001, a quest could give other items with new heroes on.)
	return Quest.RewardItems;
}

void UBSQuestSubsystem::MakeRewards(const FBSQuestSpec& Quest, FBSQuestRewards& Out) const
{
	Out = FBSQuestRewards();
	Out.Experience = Quest.Experience;
	// The ending of the answer chosen (quests-002): its rewards in place of the quest's own, and a tally paid back.
	const FBSQuestEndingSpec* Ending = EndingOf(Quest);
	const bool bEnding = Ending && Ending->bHasRewards;
	if (bEnding)
	{
		Out.Experience = Ending->Experience;
	}
	// Return what the hero paid in full, even when world rewards are disabled.
	const int32 Refund = bEnding && !Ending->Refund.IsNone() ? GetTally(Ending->Refund) : 0;
	Out.Silver = BSWorldRuleMath::Reward(bEnding ? Ending->Silver : Quest.Silver, ABSGameState::Rule(this, TEXT("gold_percent"), 100), Refund);
	for (const FBSQuestItemSpec& Item : bEnding ? Ending->RewardItems : RewardItemsOf(Quest))
	{
		if (!GivesToPlayer(Item.Item))
		{
			continue;
		}
		FBSQuestItemStack Stack;
		Stack.ItemId = Item.Item;
		Stack.Name = Data.ItemName(Item.Item);
		Stack.Count = Item.Count;
		Out.Items.Add(Stack);
	}
	const FName Class = PlayerClass();
	for (int32 Index = 0; Index < Quest.ChooseOne.Num(); ++Index)
	{
		if (!GivesToPlayer(Quest.ChooseOne[Index]))
		{
			continue;
		}
		FBSQuestItemStack Stack;
		Stack.ItemId = Quest.ChooseOne[Index];
		Stack.Name = Data.ItemName(Stack.ItemId);
		Out.ChooseOne.Add(Stack);
		const FBSQuestItemInfo* Info = Data.Items.Find(Stack.ItemId);
		if (Info && !Class.IsNone() && Info->ForClass == Class)
		{
			Out.SuggestedChoice = Out.ChooseOne.Num() - 1;
		}
	}
	// One left to choose from is no choice: it is given.
	if (Out.ChooseOne.Num() == 1)
	{
		Out.Items.Add(Out.ChooseOne[0]);
		Out.ChooseOne.Reset();
		Out.SuggestedChoice = 0;
	}
	if (const FBSQuestTitleSpec* Title = Data.Titles.Find(Quest.TitleId))
	{
		Out.Title = Title->Name;
	}
}

FString UBSQuestSubsystem::RewardLine(const FBSQuestRewards& Rewards) const
{
	// Each part is a phrase of its own, the list is joined, and the sentence around it is one pattern.
	TArray<FString> Parts;
	if (Rewards.Experience > 0) { Parts.Add(BSFMT("{Experience} experience", { TEXT("Experience"), Rewards.Experience })); }
	if (Rewards.Silver > 0) { Parts.Add(BSFMT("{Silver} silver", { TEXT("Silver"), Rewards.Silver })); }
	for (const FBSQuestItemStack& Item : Rewards.Items)
	{
		Parts.Add(Item.Count > 1 ? BSFMT("{Item} x{Count}", { TEXT("Item"), Item.Name }, { TEXT("Count"), Item.Count }) : FBSText::Tr(Item.Name));
	}
	if (!Rewards.Title.IsEmpty()) { Parts.Add(BSFMT("the title {Title}", { TEXT("Title"), Rewards.Title })); }
	const FString Given = FString::Join(Parts, TEXT(", "));
	if (Rewards.ChooseOne.Num() > 0)
	{
		TArray<FString> Choices;
		for (int32 Index = 0; Index < Rewards.ChooseOne.Num(); ++Index)
		{
			Choices.Add(Index == Rewards.SuggestedChoice
				? BSFMT("{Number} {Item} (yours)", { TEXT("Number"), Index + 1 }, { TEXT("Item"), Rewards.ChooseOne[Index].Name })
				: BSFMT("{Number} {Item}", { TEXT("Number"), Index + 1 }, { TEXT("Item"), Rewards.ChooseOne[Index].Name }));
		}
		const FString Chosen = FString::Join(Choices, TEXT(", "));
		return Parts.Num() > 0
			? BSFMT("Rewards: {Rewards}; and one of: {Choices}.", FBSArg::Plain(TEXT("Rewards"), Given), FBSArg::Plain(TEXT("Choices"), Chosen))
			: BSFMT("Rewards: thanks; and one of: {Choices}.", FBSArg::Plain(TEXT("Choices"), Chosen));
	}
	return Parts.Num() > 0 ? BSFMT("Rewards: {Rewards}.", FBSArg::Plain(TEXT("Rewards"), Given)) : FString(BSLOC("Rewards: thanks."));
}

void UBSQuestSubsystem::MakeEntry(const FBSQuestSpec& Quest, FBSQuestLogEntry& Out) const
{
	const UBSQuestSession* Session = GetSession();
	const UBSNpcSubsystem* People = GetPeople();
	const FBSQuestProgress* Progress = Session ? Session->Progress.Find(Quest.Id) : nullptr;
	Out = FBSQuestLogEntry();
	Out.Id = Quest.Id;
	Out.Title = Quest.Title;
	Out.Level = Quest.Level;
	Out.Region = Quest.Region;
	Out.Order = Quest.Order;
	Out.State = GetQuestState(Quest.Id);
	Out.Text = Quest.LogText;
	Out.GiverNpc = Quest.Giver;
	Out.GiverName = NpcName(Quest.Giver);
	if (Quest.Giver.IsNone())
	{
		// A board's notice has nobody who gave it: the board it was taken from stands in the giver's place (board-001).
		if (const FBSBoardSpec* Board = Data.FindBoardOfQuest(Quest.Id))
		{
			Out.GiverName = FBSText::Tr(Board->Name);
		}
	}
	Out.TurnInNpc = Quest.TurnIn;
	Out.TurnInName = NpcName(Quest.TurnIn);
	MakeRewards(Quest, Out.Rewards);
	Out.CurrentStep = Out.State == EBSQuestState::Done || Out.State == EBSQuestState::ReadyToTurnIn ? FMath::Max(Quest.Steps.Num() - 1, 0)
		: Progress ? FMath::Clamp(Progress->Step, 0, FMath::Max(Quest.Steps.Num() - 1, 0)) : 0;

	TArray<const FBSQuestObjectiveSpec*> Open;
	if (Progress)
	{
		GetOpenObjectives(Quest, *Progress, Open);
	}
	for (int32 StepIndex = 0; StepIndex < Quest.Steps.Num(); ++StepIndex)
	{
		const FBSQuestStepSpec& Step = Quest.Steps[StepIndex];
		const bool bStepShown = IsStepShown(Quest, Out.State == EBSQuestState::Done ? nullptr : Progress, Out.State, StepIndex);
		for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
		{
			FBSQuestObjectiveView View;
			View.Id = Objective.Id;
			View.Type = Objective.Type;
			View.Needed = Objective.Count;
			View.Count = Out.State == EBSQuestState::Done ? Objective.Count : (Progress ? Progress->Counts.FindRef(Objective.Id) : 0);
			View.Text = ObjectiveText(Objective, View.Count);
			View.bDone = View.Count >= View.Needed;
			View.bCurrent = Open.Contains(&Objective);
			View.bShown = bStepShown;
			View.Step = StepIndex;
			View.bBuilt = Data.IsBuilt(Objective);
			View.bArea = Objective.bArea;
			View.Where = Objective.Where;
			if (People && !Objective.Where.IsNone())
			{
				View.bHasWhereLocation = People->GetPlaceLocation(Objective.Where, View.WhereLocation, View.WhereName);
			}
			Out.Objectives.Add(MoveTemp(View));
		}
	}
}

void UBSQuestSubsystem::GetQuestLog(TArray<FBSQuestLogEntry>& OutEntries) const
{
	OutEntries.Reset();
	const UBSQuestSession* Session = GetSession();
	if (!Session || !EnsureData())
	{
		return;
	}
	for (const FName& QuestId : Session->AcceptOrder)
	{
		if (const FBSQuestSpec* Quest = Data.Find(QuestId))
		{
			FBSQuestLogEntry& Entry = OutEntries.AddDefaulted_GetRef();
			MakeEntry(*Quest, Entry);
			// The log lists what the tracker shows: the steps that have come and those shown from the start, not a step
			// still to come (board-001, the screenshot 30: the log had Oswin's basket and the tracker did not).
			Entry.Objectives.RemoveAll([](const FBSQuestObjectiveView& View) { return !View.bShown; });
		}
	}
}

bool UBSQuestSubsystem::IsStepShown(const FBSQuestSpec& Quest, const FBSQuestProgress* Progress, EBSQuestState State, int32 StepIndex) const
{
	if (!Quest.Steps.IsValidIndex(StepIndex))
	{
		return false;
	}
	if (IsStepOffBranch(Quest, Progress ? Progress : (GetSession() ? GetSession()->Progress.Find(Quest.Id) : nullptr), StepIndex))
	{
		return false;   // for another answer of the quest's choice (quests-002)
	}
	if (bOldShownRule || State == EBSQuestState::Done || State == EBSQuestState::ReadyToTurnIn)
	{
		return true;   // before board-001 the log listed every step; a quest done or ready has had every step
	}
	const int32 Current = Progress ? Progress->Step : 0;
	return StepIndex <= Current || Quest.Steps[StepIndex].bShownEarly;
}

bool UBSQuestSubsystem::IsStepTracked(const FBSQuestSpec& Quest, const FBSQuestProgress& Progress, int32 StepIndex) const
{
	if (Progress.State != EBSQuestState::Active || !Quest.Steps.IsValidIndex(StepIndex))
	{
		return false;
	}
	// The step at hand, and a later one that shows from the start; a step done is the log's history only.
	return StepIndex == Progress.Step || (!bOldShownRule && StepIndex > Progress.Step && Quest.Steps[StepIndex].bShownEarly);
}

FString UBSQuestSubsystem::ReturnText(const FBSQuestSpec& Quest) const
{
	// Whom, and where they stand (board-001: every line says where to go). The place is the person's own of npcs.json.
	FBSNpcSpec Spec;
	FVector Unused;
	FString PlaceName;
	const UBSNpcSubsystem* People = GetPeople();
	if (People && People->GetNpcSpec(Quest.TurnIn, Spec) && !Spec.PlaceId.IsNone() && People->GetPlaceLocation(Spec.PlaceId, Unused, PlaceName)
		&& !PlaceName.IsEmpty())
	{
		return BSFMT("Return to {Npc} ({Place})", FBSArg::Plain(TEXT("Npc"), NpcName(Quest.TurnIn)), { TEXT("Place"), PlaceName });
	}
	return BSFMT("Return to {Npc}", { TEXT("Npc"), NpcName(Quest.TurnIn) });
}

void UBSQuestSubsystem::GetAllQuests(TArray<FBSQuestLogEntry>& OutEntries) const
{
	OutEntries.Reset();
	if (EnsureData())
	{
		for (const FBSQuestSpec& Quest : Data.Quests)
		{
			MakeEntry(Quest, OutEntries.AddDefaulted_GetRef());
		}
	}
}

bool UBSQuestSubsystem::GetQuest(FName QuestId, FBSQuestLogEntry& OutEntry) const
{
	const FBSQuestSpec* Quest = EnsureData() ? Data.Find(QuestId) : nullptr;
	if (!Quest)
	{
		return false;
	}
	MakeEntry(*Quest, OutEntry);
	return true;
}

void UBSQuestSubsystem::GetTrackerLines(TArray<FBSQuestTrackerLine>& OutLines) const
{
	OutLines.Reset();
	const UBSQuestSession* Session = GetSession();
	if (!Session || !EnsureData())
	{
		return;
	}
	for (const FName& QuestId : Session->AcceptOrder)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (!Quest || !Progress)
		{
			continue;
		}
		FBSQuestTrackerLine Title;
		Title.QuestId = QuestId;
		Title.Text = Quest->Title;
		Title.bIsTitle = true;
		Title.bDone = Progress->State == EBSQuestState::ReadyToTurnIn;
		OutLines.Add(Title);
		if (Progress->State == EBSQuestState::ReadyToTurnIn)
		{
			FBSQuestTrackerLine Return;
			Return.QuestId = QuestId;
			Return.Text = ReturnText(*Quest);
			OutLines.Add(Return);
			continue;
		}
		// The step being worked on: all of its objectives, the met ones marked; and any later step that shows from the
		// start (board-001), so that what can be seen to at once is all there.
		for (int32 StepIndex = Progress->Step; StepIndex < Quest->Steps.Num(); ++StepIndex)
		{
			if (!IsStepTracked(*Quest, *Progress, StepIndex))
			{
				continue;
			}
			for (const FBSQuestObjectiveSpec& Objective : Quest->Steps[StepIndex].Objectives)
			{
				FBSQuestTrackerLine Line;
				Line.QuestId = QuestId;
				Line.ObjectiveId = Objective.Id;
				const int32 Count = Progress->Counts.FindRef(Objective.Id);
				Line.Text = ObjectiveText(Objective, Count);
				Line.bDone = Count >= Objective.Count;
				if (const float* ChangedAt = Progress->ChangedAt.Find(Objective.Id))
				{
					Line.ChangedAt = *ChangedAt;
				}
				OutLines.Add(Line);
			}
		}
	}
}

// ------------------------------------------------------------------------------------------------ people

bool UBSQuestSubsystem::ObjectiveIsPerson(const FBSQuestObjectiveSpec& Objective, FName NpcId) const
{
	if (Objective.Type != QuestTalk && Objective.Type != QuestDeliver)
	{
		return false;
	}
	if (Objective.TargetKind == QuestKindNpc)
	{
		return Objective.TargetId == NpcId;
	}
	if (Objective.TargetKind == QuestKindRole && Objective.TargetId == QuestRoleTrainer)
	{
		// The trainer of the player's own class.
		FBSNpcSpec Spec;
		const UBSNpcSubsystem* People = GetPeople();
		const FName Class = PlayerClass();
		return People && People->GetNpcSpec(NpcId, Spec) && !Spec.Teaches.IsNone() && Spec.Teaches == Class;
	}
	return false;
}

bool UBSQuestSubsystem::TalkCompletes(const FBSQuestSpec& Quest, const FBSQuestProgress& Progress, FName NpcId) const
{
	// True if talking to this person now would meet everything that is left.
	if (Progress.State != EBSQuestState::Active || Progress.Step != Quest.Steps.Num() - 1)
	{
		return false;
	}
	for (const FBSQuestObjectiveSpec& Objective : Quest.Steps[Progress.Step].Objectives)
	{
		if (Progress.Counts.FindRef(Objective.Id) >= Objective.Count)
		{
			continue;
		}
		if (!ObjectiveIsPerson(Objective, NpcId) || Objective.Count - Progress.Counts.FindRef(Objective.Id) > 1)
		{
			return false;
		}
		if (Objective.Type == QuestDeliver && !Objective.Item.IsNone() && GetItemCount(Objective.Item) < 1)
		{
			return false;
		}
	}
	return true;
}

const FBSQuestSpec* UBSQuestSubsystem::FindTurnIn(FName NpcId) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session)
	{
		return nullptr;
	}
	for (const FName& QuestId : Session->AcceptOrder)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (Quest && Progress && Quest->TurnIn == NpcId && Progress->State == EBSQuestState::ReadyToTurnIn)
		{
			return Quest;
		}
	}
	return nullptr;
}

const FBSQuestSpec* UBSQuestSubsystem::FindOffer(FName NpcId) const
{
	const FBSQuestSpec* First = nullptr;
	const FName Skipped = Declined.FindRef(NpcId);
	for (const FBSQuestSpec& Quest : Data.Quests)
	{
		if (Quest.Giver != NpcId || GetQuestState(Quest.Id) != EBSQuestState::Available)
		{
			continue;
		}
		if (Quest.Id != Skipped)
		{
			return &Quest;   // the lowest in the design's order, the one just declined aside
		}
		First = &Quest;
	}
	return First;
}

const FBSQuestSpec* UBSQuestSubsystem::FindInProgress(FName NpcId) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session)
	{
		return nullptr;
	}
	for (const FName& QuestId : Session->AcceptOrder)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		// The reminder is the giver's own line: only the giver says it; a board's notice has no giver, and the person it
		// sends the hero to says it (board-001).
		if (Quest && Progress && Progress->State == EBSQuestState::Active && (Quest->Giver == NpcId || (Quest->Giver.IsNone() && IsBoardQuest(QuestId) && Quest->TurnIn == NpcId)))
		{
			return Quest;
		}
	}
	return nullptr;
}

FName UBSQuestSubsystem::GetNpcMarker(FName NpcId) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session || !Settings || !Settings->bEnabled || !EnsureData())
	{
		return NAME_None;
	}
	bool bInProgress = false;
	for (const FName& QuestId : Session->AcceptOrder)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (!Quest || !Progress || Quest->TurnIn != NpcId)
		{
			continue;
		}
		if (Progress->State == EBSQuestState::ReadyToTurnIn || TalkCompletes(*Quest, *Progress, NpcId))
		{
			return Settings->MarkerTurnIn;
		}
		bInProgress = true;
	}
	// Somebody an open step asks for now (take supper to Tobin, greet Hobrek, hear Jhaveth's tale): the step's own
	// marker, before a quest he may also have to offer. It goes when the step is done (Changed() asks again).
	if (IsNpcNeededByStep(NpcId))
	{
		return Settings->MarkerStep;
	}
	for (const FBSQuestSpec& Quest : Data.Quests)
	{
		if (Quest.Giver == NpcId && GetQuestState(Quest.Id) == EBSQuestState::Available)
		{
			return Settings->MarkerAvailable;
		}
	}
	if (!bInProgress && FindNotYet(NpcId))
	{
		return Settings->MarkerNotYet;   // work for him here, at a level he has not reached yet
	}
	return bInProgress ? Settings->MarkerInactive : FName();
}

const FBSQuestEndingSpec* UBSQuestSubsystem::EndingOf(const FBSQuestSpec& Quest) const
{
	const UBSQuestSession* Session = GetSession();
	const FBSQuestProgress* Progress = Session ? Session->Progress.Find(Quest.Id) : nullptr;
	return Progress && !Progress->Chosen.IsNone() ? Quest.Endings.Find(Progress->Chosen) : nullptr;
}

FString UBSQuestSubsystem::CompletionTextOf(const FBSQuestSpec& Quest) const
{
	const FBSQuestEndingSpec* Ending = EndingOf(Quest);
	return Ending && !Ending->CompletionText.IsEmpty() ? Ending->CompletionText : Quest.CompletionText;
}

bool UBSQuestSubsystem::IsNpcNeededByStep(FName NpcId) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session || !Settings || !Settings->bEnabled || !EnsureData())
	{
		return false;
	}
	const UBSNpcSubsystem* People = GetPeople();
	// Every person's plate asks this in the same frame: the open objectives are gathered once a frame for all of them.
	if (Served || NeededFrame != GFrameCounter)   // (a server's heroes each have their own)
	{
		NeededFrame = GFrameCounter;
		NeededOpen.Reset();
		for (const FName& QuestId : Session->AcceptOrder)
		{
			const FBSQuestSpec* Quest = Data.Find(QuestId);
			const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
			if (Quest && Progress && Progress->State == EBSQuestState::Active)
			{
				TArray<const FBSQuestObjectiveSpec*> Open;
				GetOpenObjectives(*Quest, *Progress, Open);
				NeededOpen.Append(Open);
			}
		}
	}
	{
		for (const FBSQuestObjectiveSpec* Objective : NeededOpen)
		{
			if (ObjectiveIsPerson(*Objective, NpcId))
			{
				return true;
			}
			// A choice asked with this person (quests-002: the swindler's plea, once he is caught).
			if (Objective->Type == QuestChoose && Objective->TargetKind == QuestKindNpc && Objective->TargetId == NpcId)
			{
				return true;
			}
			// A told piece is asked of its teller: the one who speaks its first line.
			if (Objective->Type == QuestListen && People)
			{
				const FBSNpcTalk* Scene = People->GetData().Scenes.Find(Objective->TargetId);
				if (Scene && Scene->Lines.Num() > 0 && Scene->Lines[0].Speaker == NpcId)
				{
					return true;
				}
			}
		}
	}
	return false;
}

int32 UBSQuestSubsystem::IsNpcWanted(FName NpcId) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session || !Settings || !Settings->bEnabled || !EnsureData())
	{
		return 0;
	}
	for (const FName& QuestId : Session->AcceptOrder)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (!Quest || !Progress)
		{
			continue;
		}
		if (Quest->TurnIn == NpcId && (Progress->State == EBSQuestState::ReadyToTurnIn || TalkCompletes(*Quest, *Progress, NpcId)))
		{
			return 2;
		}
		if (Progress->State != EBSQuestState::Active)
		{
			continue;
		}
		TArray<const FBSQuestObjectiveSpec*> Open;
		GetOpenObjectives(*Quest, *Progress, Open);
		for (const FBSQuestObjectiveSpec* Objective : Open)
		{
			if (ObjectiveIsPerson(*Objective, NpcId))
			{
				return 2;   // the tracker asks for him: "Greet Hobrek at the Sixth Chair"
			}
		}
	}
	for (const FBSQuestSpec& Quest : Data.Quests)
	{
		if (Quest.Giver == NpcId && GetQuestState(Quest.Id) == EBSQuestState::Available)
		{
			return 1;   // a quest to offer: after anyone an accepted quest asks for
		}
	}
	return 0;
}

const FBSQuestSpec* UBSQuestSubsystem::FindNotYet(FName NpcId) const
{
	// Every quest before it done, only the level missing: the giver lets him know. (Until 30 Nov 2026 a hero of level 2
	// who had done the three quests before A Mount of Your Own found Oswin with no mark and nothing to say of it.)
	const int32 Level = PlayerLevel();
	for (const FBSQuestSpec& Quest : Data.Quests)
	{
		if (Quest.Giver != NpcId || Quest.MinLevel <= Level || GetQuestState(Quest.Id) != EBSQuestState::Unavailable
			|| (!FBSNet::IsSinglePlayer(GetWorld()) && !WorksOnline(Quest)))
		{
			continue;
		}
		bool bAllDone = true;
		for (const FName& Before : Quest.PrerequisiteQuests)
		{
			bAllDone &= GetQuestState(Before) == EBSQuestState::Done;
		}
		if (bAllDone)
		{
			return &Quest;
		}
	}
	return nullptr;
}

int32 UBSQuestSubsystem::GetNotYetLevel(FName NpcId) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session || !Settings || !Settings->bEnabled || !EnsureData())
	{
		return 0;
	}
	const FBSQuestSpec* Later = FindNotYet(NpcId);
	return Later ? Later->MinLevel : 0;
}

void UBSQuestSubsystem::UpdateRiding()
{
	const UBSQuestSession* Session = GetSession();
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	UBSMountComponent* Mount = Pawn ? Pawn->FindComponentByClass<UBSMountComponent>() : nullptr;   // a component, no Cast
	if (!Mount || !Session || !Settings)
	{
		return;
	}
	// His once a mount is chosen at the gate (the lap is ridden before the hand-in), or by a quest's unlock (a save
	// from before the choice was kept, a test's BSQuestDone).
	const bool bMay = RidingOverride >= 0 ? RidingOverride == 1 : MayRideBy(*Session);
	if (bMay != Mount->MayPlayerRide() || Mount->GetChosenOwnMount() != Session->ChosenMount || Mount->GetNotYetText() != Settings->NoMountYetText)
	{
		Mount->SetPlayerRiding(bMay, Session->ChosenMount, Settings->NoMountYetText);
	}
}

bool UBSQuestSubsystem::MayRideBy(const UBSQuestSession& Session) const
{
	const UBSQuestSettings* Rules = UBSQuestSettings::Get();
	return !Rules || !Rules->bEnabled || !Rules->bRidingNeedsQuest || !Session.ChosenMount.IsNone() || Session.Unlocks.Contains(Rules->RidingUnlock);
}

void UBSQuestSubsystem::SayObjectiveLine(const FBSQuestSpec& Quest, const FBSQuestObjectiveSpec& Objective)
{
	UBSNpcSubsystem* People = GetPeople();
	const FName Key(*(Quest.Id.ToString() + TEXT(".") + Objective.Id.ToString()));
	if (Objective.Say.IsEmpty() || Objective.Type == QuestTalk || Objective.Type == QuestDeliver || SaidObjectiveLines.Contains(Key) || !People)
	{
		return;
	}
	// Said once, and only if he hears it: a line said to nobody is still to be said.
	if (People->SayInParts(Quest.Giver, Objective.Say, EBSNpcLineKind::Quest))
	{
		SaidObjectiveLines.Add(Key);
		Note(FString::Printf(TEXT("%s %s: %s says the step's own words"), *Quest.Id.ToString(), *Objective.Id.ToString(), *Quest.Giver.ToString()));
	}
}

void UBSQuestSubsystem::SayOpenObjectiveLines(FName QuestId)
{
	const UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	const FBSQuestProgress* Progress = Session ? Session->Progress.Find(QuestId) : nullptr;
	if (!Quest || !Progress)
	{
		return;
	}
	TArray<const FBSQuestObjectiveSpec*> Open;
	GetOpenObjectives(*Quest, *Progress, Open);
	// (Words for a thing that is used are said when it is used: Oswin's for the paddock at the gate, not at the meadow's
	// last bundle if he happens to stand in earshot there. Words for a step that only begins, the lap, are said now.)
	static const FName ChooseMount(TEXT("choose_mount"));
	static const FName Interact(TEXT("interact"));
	for (const FBSQuestObjectiveSpec* Objective : Open)
	{
		if (Objective->Type != ChooseMount && Objective->Type != Interact)
		{
			SayObjectiveLine(*Quest, *Objective);
		}
	}
}

FString UBSQuestSubsystem::ReminderText(const FBSQuestSpec& Quest) const
{
	// Past the first step, a step of the world with words of its own: those are what its giver has to say now (Oswin
	// at the gate and at the lap, not "Sweetgrass, four bundles" again).
	const UBSQuestSession* Session = GetSession();
	const FBSQuestProgress* Progress = Session ? Session->Progress.Find(Quest.Id) : nullptr;
	if (Progress && Progress->Step > 0 && Quest.Steps.IsValidIndex(Progress->Step))
	{
		for (const FBSQuestObjectiveSpec& Objective : Quest.Steps[Progress->Step].Objectives)
		{
			if (!Objective.Say.IsEmpty() && Objective.Type != QuestTalk && Objective.Type != QuestDeliver && Progress->Counts.FindRef(Objective.Id) < Objective.Count)
			{
				return Objective.Say;
			}
		}
	}
	return Quest.ProgressText;
}

// ------------------------------------------------------------------------------------------------ the offer and the turn-in

bool UBSQuestSubsystem::GetDialog(FBSQuestDialog& OutDialog) const
{
	OutDialog = Dialog;
	return Dialog.Kind != EBSQuestDialogKind::None;
}

void UBSQuestSubsystem::OpenDialog(EBSQuestDialogKind Kind, const FBSQuestSpec& Quest, FName NpcId, const FString& Text)
{
	FBSQuestLogEntry Entry;
	MakeEntry(Quest, Entry);
	Dialog = FBSQuestDialog();
	Dialog.Kind = Kind;
	Dialog.QuestId = Quest.Id;
	Dialog.NpcId = NpcId;
	Dialog.NpcName = NpcName(NpcId);
	Dialog.Title = Quest.Title;
	Dialog.Level = Quest.Level;
	Dialog.Text = Text;
	Dialog.Objectives = Entry.Objectives;
	// The offer shows the whole quest (what the hero says yes to); a reminder shows what the log shows (board-001).
	if (Kind == EBSQuestDialogKind::Progress)
	{
		Dialog.Objectives.RemoveAll([](const FBSQuestObjectiveView& View) { return !View.bShown; });
	}
	else if (Kind == EBSQuestDialogKind::Offer && Quest.bOfferShowsFirstStep)
	{
		Dialog.Objectives.RemoveAll([](const FBSQuestObjectiveView& View) { return View.Step > 0; });
	}
	Dialog.Rewards = Entry.Rewards;
	// A person who asks for a thing of the bag (a "give" objective, quests-002): the window shows what would do. In an
	// offer, the first step's; in a reminder, the open one's.
	if (Kind == EBSQuestDialogKind::Offer || Kind == EBSQuestDialogKind::Progress)
	{
		const UBSQuestSession* Session = GetSession();
		const FBSQuestProgress* Progress = Session ? Session->Progress.Find(Quest.Id) : nullptr;
		TArray<const FBSQuestObjectiveSpec*> Asked;
		if (Kind == EBSQuestDialogKind::Offer && Quest.Steps.Num() > 0)
		{
			for (const FBSQuestObjectiveSpec& Objective : Quest.Steps[0].Objectives)
			{
				Asked.Add(&Objective);
			}
		}
		else if (Progress)
		{
			GetOpenObjectives(Quest, *Progress, Asked);
		}
		for (const FBSQuestObjectiveSpec* Objective : Asked)
		{
			if (Objective->Type == QuestGive && Objective->TargetKind == QuestKindNpc && Objective->TargetId == NpcId)
			{
				Dialog.bGives = true;
				Dialog.GiveObjective = Objective->Id;
				FindGiveOptions(*Objective, Dialog.GiveOptions);
				break;
			}
		}
	}
	// The quest's own person while its step asks for the choice of a mount: he offers it himself.
	if (Kind == EBSQuestDialogKind::Progress)
	{
		FName MountQuest;
		const FBSQuestObjectiveSpec* Objective = FindMountObjective(&MountQuest);
		const UBSQuestSession* Session = GetSession();
		const FBSQuestProgress* Progress = Objective && MountQuest == Quest.Id && Session ? Session->Progress.Find(MountQuest) : nullptr;
		if (Progress)
		{
			TArray<const FBSQuestObjectiveSpec*> Open;
			GetOpenObjectives(Quest, *Progress, Open);
			Dialog.bMountChoice = Open.Contains(Objective);
		}
	}
}

void UBSQuestSubsystem::AnnounceDialog()
{
	if (Dialog.Kind == EBSQuestDialogKind::None)
	{
		return;
	}
	const TCHAR* Kind = Dialog.Kind == EBSQuestDialogKind::Offer ? TEXT("offer") : (Dialog.Kind == EBSQuestDialogKind::TurnIn ? TEXT("turn-in") : TEXT("reminder"));
	Note(FString::Printf(TEXT("%s of %s (%s) by %s"), Kind, *Dialog.QuestId.ToString(), *Dialog.Title, *Dialog.NpcId.ToString()));
	if (Settings->bChatDialog)
	{
		if (Dialog.Kind == EBSQuestDialogKind::Offer)
		{
			Post(BSFMT("Quest offered: {Quest} (level {Level})", { TEXT("Quest"), Dialog.Title }, { TEXT("Level"), Dialog.Level }));
			for (const FBSQuestObjectiveView& Objective : Dialog.Objectives)
			{
				Post(FString::Printf(TEXT("  - %s"), *Objective.Text));
			}
			Post(FString(TEXT("  ")) + RewardLine(Dialog.Rewards));
			Post(BSFMT("  Press {Yes} to accept, {No} to decline.", UBSKeyMap::Arg(this, TEXT("Yes"), EBSKey::QuestAccept), UBSKeyMap::Arg(this, TEXT("No"), EBSKey::QuestDecline)));
		}
		else if (Dialog.Kind == EBSQuestDialogKind::TurnIn)
		{
			Post(BSFMT("Quest to hand in: {Quest}", { TEXT("Quest"), Dialog.Title }));
			Post(FString(TEXT("  ")) + RewardLine(Dialog.Rewards));
			Post(Dialog.Rewards.ChooseOne.Num() > 0
				? BSFMT("  Press {Yes} to hand it in and take {Item}, or type BSQuestComplete and a number in the console; {No} to keep it for later.",
					{ TEXT("Item"), Dialog.Rewards.ChooseOne[Dialog.Rewards.SuggestedChoice].Name }, UBSKeyMap::Arg(this, TEXT("Yes"), EBSKey::QuestAccept), UBSKeyMap::Arg(this, TEXT("No"), EBSKey::QuestDecline))
				: BSFMT("  Press {Yes} to hand it in, {No} to keep it for later.", UBSKeyMap::Arg(this, TEXT("Yes"), EBSKey::QuestAccept), UBSKeyMap::Arg(this, TEXT("No"), EBSKey::QuestDecline)));
		}
	}
	OnDialogOpened.Broadcast(Dialog);
}

void UBSQuestSubsystem::EndDialog()
{
	if (Dialog.Kind != EBSQuestDialogKind::None)
	{
		Dialog = FBSQuestDialog();
		OnDialogClosed.Broadcast();
	}
}

void UBSQuestSubsystem::CloseDialog()
{
	EndDialog();
}

bool UBSQuestSubsystem::OpenNextDialog(FName NpcId, FName AlreadySaid)
{
	UBSNpcSubsystem* People = GetPeople();
	if (!People || People->GetTalkNpcId() != NpcId)
	{
		return false;
	}
	// Still talking to them: something else to hand in first, then what they offer next.
	if (const FBSQuestSpec* Ready = FindTurnIn(NpcId))
	{
		OpenDialog(EBSQuestDialogKind::TurnIn, *Ready, NpcId, CompletionTextOf(*Ready));
	}
	else if (const FBSQuestSpec* Offer = FindOffer(NpcId))
	{
		OpenDialog(EBSQuestDialogKind::Offer, *Offer, NpcId, Offer->OfferText);
	}
	else
	{
		return false;
	}
	if (AlreadySaid.IsNone() || Dialog.QuestId != AlreadySaid)
	{
		People->Say(NpcId, Dialog.Text, EBSNpcLineKind::Quest);
	}
	AnnounceDialog();
	return true;
}

bool UBSQuestSubsystem::AcceptOffer()
{
	const FBSQuestSpec* Quest = Dialog.Kind == EBSQuestDialogKind::Offer ? Data.Find(Dialog.QuestId) : nullptr;
	if (!Quest)
	{
		Note(TEXT("accept: no offer is open"));
		return false;
	}
	if (GetQuestState(Quest->Id) != EBSQuestState::Available)
	{
		return false;
	}
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		// Online the server takes it into his book and tells this window (ShowServerBook).
		if (GetActiveCount() >= Settings->MaxActiveQuests)
		{
			Tell(EBSQuestWord::LogFull);
			return false;
		}
		FBSNetRequests::Send(GetWorld(), TEXT("quest.accept"), FBSNetArgs().AddName(Quest->Id).AddName(Dialog.NpcId));
	}
	else if (!StartQuest(*Quest))
	{
		return false;
	}
	Declined.Remove(Dialog.NpcId);
	EndDialog();
	return true;
}

bool UBSQuestSubsystem::DeclineOffer()
{
	if (Dialog.Kind != EBSQuestDialogKind::Offer)
	{
		Note(TEXT("decline: no offer is open"));
		return false;
	}
	Declined.Add(Dialog.NpcId, Dialog.QuestId);
	Note(FString::Printf(TEXT("declined %s"), *Dialog.QuestId.ToString()));
	Post(BSFMT("You decline: {Quest}.", { TEXT("Quest"), Dialog.Title }));
	EndDialog();
	return true;
}

void UBSQuestSubsystem::FindGiveOptions(const FBSQuestObjectiveSpec& Objective, TArray<FBSQuestItemStack>& Out) const
{
	Out.Reset();
	for (const TPair<FName, FBSQuestItemInfo>& Item : Data.Items)
	{
		const bool bWould = Objective.bHeals ? Item.Value.bHeals : (!Objective.Item.IsNone() && Item.Key == Objective.Item);
		const int32 Held = bWould ? GetItemCount(Item.Key) : 0;
		if (Held > 0)
		{
			FBSQuestItemStack& Stack = Out.AddDefaulted_GetRef();
			Stack.ItemId = Item.Key;
			Stack.Name = Data.ItemName(Item.Key);
			Stack.Count = Held;
		}
	}
	Out.Sort([](const FBSQuestItemStack& A, const FBSQuestItemStack& B) { return A.Name < B.Name; });
}

bool UBSQuestSubsystem::GiveFromDialog(FName ItemId)
{
	const FBSQuestSpec* Quest = Dialog.bGives ? Data.Find(Dialog.QuestId) : nullptr;
	const FBSQuestObjectiveSpec* Objective = Quest ? Data.FindObjective(*Quest, Dialog.GiveObjective) : nullptr;
	if (!Objective)
	{
		Note(TEXT("give: the window asks for nothing"));
		return false;
	}
	TArray<FBSQuestItemStack> Options;
	FindGiveOptions(*Objective, Options);
	if (ItemId.IsNone() && Options.Num() > 0)
	{
		ItemId = Options[0].ItemId;
	}
	const FName NpcId = Dialog.NpcId;
	if (FBSNet::IsJoinedClient(GetWorld()) && Options.ContainsByPredicate([ItemId](const FBSQuestItemStack& Stack) { return Stack.ItemId == ItemId; }))
	{
		// Online the server takes it and tells this window; his thanks open with its answer (HearAnswer).
		if (!FBSNetRequests::Send(GetWorld(), TEXT("quest.give"), FBSNetArgs().AddName(Quest->Id).AddName(NpcId).AddName(ItemId).AddInt(LastAsk + 1)))
		{
			return false;   // (not sent: the window stays, and nothing is said to be given)
		}
		AskedNpc = NpcId;
		AskedNo = ++LastAsk;
		bAskedSaid = false;
		AskedThanked = NAME_None;
		Declined.Remove(NpcId);
		EndDialog();
		HandTo(NpcId);
		return true;
	}
	if (!GiveTo(*Quest, *Objective, NpcId, ItemId))
	{
		return false;
	}
	HandTo(NpcId);
	// His thanks and the hand-in, if he is still talked to.
	OpenNextDialog(NpcId);
	return true;
}

bool UBSQuestSubsystem::GiveTo(const FBSQuestSpec& InQuest, const FBSQuestObjectiveSpec& InObjective, FName NpcId, FName ItemId)
{
	const FBSQuestSpec* Quest = &InQuest;
	const FBSQuestObjectiveSpec* Objective = &InObjective;
	TArray<FBSQuestItemStack> Options;
	FindGiveOptions(*Objective, Options);
	if (!Options.ContainsByPredicate([ItemId](const FBSQuestItemStack& Stack) { return Stack.ItemId == ItemId; }))
	{
		Tell(EBSQuestWord::NothingToGive, Quest->Id, Objective->Id);
		Note(FString::Printf(TEXT("give: %s is not among what %s would take"), *ItemId.ToString(), *NpcId.ToString()));
		return false;
	}
	if (Served ? GetQuestState(Quest->Id) == EBSQuestState::Available : Dialog.Kind == EBSQuestDialogKind::Offer)
	{
		// Given in the offer's window: the quest is taken with it.
		if (GetQuestState(Quest->Id) != EBSQuestState::Available || !StartQuest(*Quest))
		{
			return false;
		}
		Declined.Remove(NpcId);
	}
	// The objective is still open now (the judge's read: a window left open after the thing was given would take a
	// second one): the quest is under way, the objective is of its current step and not yet met.
	const UBSQuestSession* Session = GetSession();
	const FBSQuestProgress* Progress = Session ? Session->Progress.Find(Quest->Id) : nullptr;
	const bool bOpen = Progress && Progress->State == EBSQuestState::Active && Quest->Steps.IsValidIndex(Progress->Step)
		&& Quest->Steps[Progress->Step].Objectives.ContainsByPredicate([Objective](const FBSQuestObjectiveSpec& Each) { return Each.Id == Objective->Id; })
		&& Progress->Counts.FindRef(Objective->Id) < Objective->Count;
	if (!bOpen)
	{
		Note(FString::Printf(TEXT("give: %s %s wants nothing more"), *Quest->Id.ToString(), *Objective->Id.ToString()));
		EndDialog();
		return false;
	}
	if (!TakeItem(ItemId, 1))
	{
		return false;
	}
	Note(FString::Printf(TEXT("%s %s: %s given to %s"), *Quest->Id.ToString(), *Objective->Id.ToString(), *ItemId.ToString(), *NpcId.ToString()));
	Tell(EBSQuestWord::Gave, Quest->Id, ItemId, PlaceOfObjective(*Quest, Objective->Id));
	EndDialog();
	Advance(Quest->Id, Objective->Id, 1);
	return true;
}

bool UBSQuestSubsystem::OpenLoot(const FBSQuestSpec& Quest, const FBSQuestObjectiveSpec& Objective)
{
	EndDialog();
	OpenDialog(EBSQuestDialogKind::TurnIn, Quest, NAME_None, Quest.CompletionText);
	Dialog.bLoot = true;
	Dialog.LootObjective = Objective.Id;
	LootAsk = 0;   // (a window opened anew may ask: an answer that never came holds nothing back)
	if (const FBSQuestObjectSpec* Object = Data.Objects.Find(Objective.TargetId))
	{
		Dialog.NpcName = FBSQuestData::ShownName(Object->DataName, Object->Name);
	}
	// What it holds, all of it: the weapon made for the hero's class among the rest (no choice to make).
	if (Dialog.Rewards.ChooseOne.IsValidIndex(Dialog.Rewards.SuggestedChoice))
	{
		Dialog.Rewards.Items.Add(Dialog.Rewards.ChooseOne[Dialog.Rewards.SuggestedChoice]);
	}
	Dialog.Rewards.ChooseOne.Reset();
	Dialog.Rewards.SuggestedChoice = 0;
	Note(FString::Printf(TEXT("%s %s: the loot of %s opens (%d things)"), *Quest.Id.ToString(), *Objective.Id.ToString(), *Objective.TargetId.ToString(), Dialog.Rewards.Items.Num()));
	AnnounceDialog();
	// Use the very same take-all request and purse checks as the manual button.
	if (ABSGameState::Rule(this, TEXT("auto_loot"), 0)) CompleteTurnIn(0);
	return true;
}

void UBSQuestSubsystem::HandleBagItemUsed(FName ItemId, int32 Slot)
{
	const FBSQuestItemInfo* Info = Settings && Settings->bEnabled && EnsureData() ? Data.Items.Find(ItemId) : nullptr;
	const FBSQuestSpec* Quest = Info && !Info->StartsQuest.IsNone() ? Data.Find(Info->StartsQuest) : nullptr;
	if (!Quest)
	{
		return;
	}
	const EBSQuestState State = GetQuestState(Quest->Id);
	if (State == EBSQuestState::Available)
	{
		Note(FString::Printf(TEXT("%s is opened: it starts %s"), *ItemId.ToString(), *Quest->Id.ToString()));
		StartQuest(*Quest);
	}
	else
	{
		Note(FString::Printf(TEXT("%s is opened: %s is %s already"), *ItemId.ToString(), *Quest->Id.ToString(), *UEnum::GetValueAsString(State)));
	}
}

void UBSQuestSubsystem::UpdateQuestStaging()
{
	UBSNpcSubsystem* People = GetPeople();
	UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	static const FName Lie(TEXT("lie"));
	static const FName Stand(TEXT("stand"));
	for (const FBSQuestSpec& Quest : Data.Quests)
	{
		if (Quest.LiesUntilReady.Num() == 0 && Quest.RestsOnceTaken.Num() == 0)
		{
			continue;
		}
		const EBSQuestState State = GetQuestState(Quest.Id);
		const bool bHelped = State == EBSQuestState::ReadyToTurnIn || State == EBSQuestState::Done;
		const bool bTaken = bHelped || State == EBSQuestState::Active;
		for (const FName& NpcId : Quest.LiesUntilReady)
		{
			const FName Want = bHelped ? NAME_None : Lie;
			if (People && People->GetPose(NpcId) != Want)
			{
				People->SetPose(NpcId, bHelped ? Stand : Lie);
			}
		}
		for (const FName& AnimalId : Quest.RestsOnceTaken)
		{
			if (Stable)
			{
				Stable->SetResting(AnimalId, bTaken);
			}
		}
	}
}

bool UBSQuestSubsystem::CompleteTurnIn(int32 Choice)
{
	UBSQuestSession* Session = GetSession();
	// A thing's loot (the treasure's chest, quests-002): taking all is its objective, and the quest ends with it.
	if (Dialog.bLoot && Dialog.Kind == EBSQuestDialogKind::TurnIn && Session)
	{
		const FBSQuestProgress* Before = Session->Progress.Find(Dialog.QuestId);
		if (FBSNet::IsJoinedClient(GetWorld()))
		{
			// Online the server counts and pays it. The window stays until its answer: the book's news that the quest
			// is done closes it, and a refusal (a full purse) leaves it to press again, as in single player.
			if (!Before || LootAsk != 0 || !FBSNetRequests::Send(GetWorld(), TEXT("quest.loot"), FBSNetArgs().AddName(Dialog.QuestId).AddInt(LastAsk + 1)))
			{
				return false;   // (asked already and not answered, or not sent: the window stays as it is)
			}
			LootAsk = ++LastAsk;
			LootAskAt = Now;   // (an answer that never comes holds the window back for a few seconds only: TickJoined)
			return true;
		}
		if (Before && Before->State == EBSQuestState::Active && !PurseTakes(Dialog.Rewards.Silver))
		{
			// Nothing is counted, and the chest stays to be opened.
			Tell(EBSQuestWord::PurseFull, Dialog.QuestId);
			return false;
		}
		if (Before && Before->State == EBSQuestState::Active)
		{
			const FBSQuestDialog Loot = Dialog;
			Advance(Loot.QuestId, Loot.LootObjective, 1);
			Dialog = Loot;
		}
	}
	const FBSQuestSpec* Quest = Dialog.Kind == EBSQuestDialogKind::TurnIn ? Data.Find(Dialog.QuestId) : nullptr;
	const FBSQuestProgress* Progress = Quest && Session ? Session->Progress.Find(Quest->Id) : nullptr;
	if (!Progress || Progress->State != EBSQuestState::ReadyToTurnIn)
	{
		Note(TEXT("hand in: no turn-in is open"));
		return false;
	}
	const FName NpcId = Dialog.NpcId;
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		// Online the server pays it and tells this window; what the person has next opens with its answer (HearAnswer).
		FBSQuestRewards Rewards;
		MakeRewards(*Quest, Rewards);
		const int32 Chosen = Choice < 0 ? Rewards.SuggestedChoice : Choice;
		if (Rewards.ChooseOne.Num() > 0 && !Rewards.ChooseOne.IsValidIndex(Chosen))
		{
			Tell(EBSQuestWord::ChooseOne, Quest->Id, NAME_None, Rewards.ChooseOne.Num());
			return false;
		}
		const FName Reward = Rewards.ChooseOne.IsValidIndex(Chosen) ? Rewards.ChooseOne[Chosen].ItemId : NAME_None;
		if (!FBSNetRequests::Send(GetWorld(), TEXT("quest.turnin"), FBSNetArgs().AddName(Quest->Id).AddName(NpcId).AddName(Reward).AddInt(LastAsk + 1)))
		{
			return false;   // (not sent: the window stays)
		}
		AskedNpc = NpcId;
		AskedNo = ++LastAsk;
		bAskedSaid = false;
		AskedThanked = NAME_None;
		EndDialog();
		return true;
	}
	if (!PayTurnIn(*Quest, NpcId, Choice, Dialog.bLoot))
	{
		return false;
	}
	EndDialog();
	Changed();
	OpenNextDialog(NpcId);
	return true;
}

bool UBSQuestSubsystem::PayTurnIn(const FBSQuestSpec& InQuest, FName NpcId, int32 Choice, bool bLoot)
{
	const FBSQuestSpec* Quest = &InQuest;
	UBSQuestSession* Session = GetSession();
	FBSQuestProgress* Progress = Session ? Session->Progress.Find(Quest->Id) : nullptr;
	if (!Progress || Progress->State != EBSQuestState::ReadyToTurnIn)
	{
		return false;
	}
	FBSQuestRewards Rewards;
	MakeRewards(*Quest, Rewards);
	if (Rewards.ChooseOne.Num() > 0)
	{
		// A thing's loot holds the weapon made for the hero's class (OpenLoot): no other choice is taken.
		if (Choice < 0 || bLoot)
		{
			Choice = Rewards.SuggestedChoice;
		}
		if (!Rewards.ChooseOne.IsValidIndex(Choice))
		{
			Tell(EBSQuestWord::ChooseOne, Quest->Id, NAME_None, Rewards.ChooseOne.Num());
			return false;
		}
	}
	// Before anything is taken or given: a purse that cannot take its silver leaves the quest ready.
	if (!PurseTakes(Rewards.Silver))
	{
		Tell(EBSQuestWord::PurseFull, Quest->Id);
		return false;
	}
	// A board's notice (board-001): what the hero had before its reward, for the test that checks the reward.
	const bool bBoard = IsBoardQuest(Quest->Id);
	if (bBoard)
	{
		LastBoardPaid = FBSBoardPaid();
		LastBoardPaid.QuestId = Quest->Id;
		LastBoardPaid.Reporter = Quest->TurnIn;
		if (const FBSBoardSpec* Board = Data.FindBoardOfQuest(Quest->Id))
		{
			const FBSBoardState* State = Session->Boards.Find(Board->Id);
			const int32 Place = Board->PlaceOfQuest(Quest->Id);
			if (State && State->Offers.IsValidIndex(Place))
			{
				const FBSBoardNotice& Taken = State->Offers[Place];
				LastBoardPaid.Task = Taken.Task;
				LastBoardPaid.OfferedExperience = Taken.Experience;
				LastBoardPaid.OfferedSilver = Taken.Silver;
				LastBoardPaid.OfferedAccessory = Taken.Accessory;
				const FBSBoardTaskSpec* Task = Data.FindBoardTask(*Board, Taken.Task);
				LastBoardPaid.Kind = Task ? Task->Kind : NAME_None;
			}
		}
		if (const UBSCombatComponent* Player = GetPlayerCombat())
		{
			LastBoardPaid.QuestFactor = Player->GetQuestExperienceFactor();
		}
		LastBoardPaid.Experience = Rewards.Experience;
		LastBoardPaid.Silver = Rewards.Silver;
		LastBoardPaid.Accessory = Rewards.Items.Num() > 0 ? Rewards.Items[0].ItemId : NAME_None;
		LastBoardPaid.TotalBefore = TotalExperience();
		LastBoardPaid.SilverBefore = PurseSilver();
		LastBoardPaid.AccessoriesBefore = BagAccessories();
	}
	Progress->State = EBSQuestState::Done;
	Session->AcceptOrder.Remove(Quest->Id);
	Note(FString::Printf(TEXT("handed in %s (%s) to %s"), *Quest->Id.ToString(), *Quest->Title, *NpcId.ToString()));
	Tell(EBSQuestWord::Completed, Quest->Id);

	// What the quest handed out and was not used up goes back (a taper, a letter), and what was gathered for it is handed over.
	TakeQuestItems(*Quest, true);
	// The rewards: silver into the purse, things into the bag. A full bag loses nothing: what does not fit waits there.
	if (Rewards.Experience > 0)
	{
		if (UBSCombatComponent* Player = GetPlayerCombat())
		{
			const int32 LevelBefore = Player->GetLevel();
			// An accessory's "experience from quests" (acc-001) adds its share; the quest's own number is the design's.
			const int32 Given = Player->GiveExperience(FMath::RoundToInt32(Rewards.Experience * Player->GetQuestExperienceFactor()), FString(), UBSCombatComponent::EExperienceSource::Quest);
			CountGiven(this, TEXT("quest.experience_given"), Player->GetOwner(), Given);
			Note(FString::Printf(TEXT("%d experience given through combat (the quest's %d, worn gear x%.2f): level %d to %d, %d of %d to the next"), Given,
				Rewards.Experience, Player->GetQuestExperienceFactor(), LevelBefore, Player->GetLevel(), Player->GetExperience(), Player->GetExperienceForNextLevel()));
		}
		else
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Quests: %d experience of %s not given: the player has no combat component"), Rewards.Experience, *Quest->Id.ToString());
		}
	}
	GiveSilver(Rewards.Silver);
	for (const FBSQuestItemStack& Item : Rewards.Items)
	{
		GiveItem(Item.ItemId, Item.Count, true);
	}
	if (Rewards.ChooseOne.IsValidIndex(Choice))
	{
		GiveItem(Rewards.ChooseOne[Choice].ItemId, 1, true);
	}
	EarnTitle(Quest->TitleId);
	for (const FString& Unlock : Quest->Unlocks)
	{
		Session->Unlocks.AddUnique(Unlock);
	}
	if (!Quest->WorldChange.IsNone() && !Served)   // (online each player sees his own quests' changes: no server's)
	{
		if (UBSNpcSubsystem* People = GetPeople())
		{
			People->SetWorldState(Quest->WorldChange, true);   // its opposite (beacon_dark, lamb_missing) goes off with it
		}
	}
	// Every quest of Dawnglade done: its own title.
	static const FName Dawnglade(TEXT("dawnglade"));
	static const FName OfDawnglade(TEXT("t_of_dawnglade"));
	bool bAllOfDawnglade = Quest->Region == Dawnglade;
	for (const FBSQuestSpec& Other : Data.Quests)
	{
		bAllOfDawnglade &= Other.Region != Dawnglade || GetQuestState(Other.Id) == EBSQuestState::Done;
	}
	if (bAllOfDawnglade)
	{
		EarnTitle(OfDawnglade);
	}

	// A board's notice is off the board before anybody hears of the hand-in (a save asked for then finds it handed in).
	if (bBoard)
	{
		LastBoardPaid.TotalAfter = TotalExperience();
		LastBoardPaid.SilverAfter = PurseSilver();
		LastBoardPaid.AccessoriesAfter = BagAccessories();
		Note(FString::Printf(TEXT("board notice %s paid: %d experience (all levels %lld to %lld), %d silver (%lld to %lld)%s%s"), *LastBoardPaid.Task.ToString(),
			LastBoardPaid.Experience, LastBoardPaid.TotalBefore, LastBoardPaid.TotalAfter, LastBoardPaid.Silver, LastBoardPaid.SilverBefore, LastBoardPaid.SilverAfter,
			LastBoardPaid.Accessory.IsNone() ? TEXT("") : TEXT(", "), LastBoardPaid.Accessory.IsNone() ? TEXT("") : *LastBoardPaid.Accessory.ToString()));
		BoardHandedIn(*Quest);
	}
	Tell(EBSQuestWord::CompletedShown, Quest->Id);
	return true;
}

bool UBSQuestSubsystem::AbandonQuest(FName QuestId)
{
	UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = EnsureData() ? Data.Find(QuestId) : nullptr;
	const FBSQuestProgress* Progress = Quest && Session ? Session->Progress.Find(QuestId) : nullptr;
	if (!Progress || Progress->State == EBSQuestState::Done)
	{
		return false;
	}
	if (FBSNetRequests::Send(GetWorld(), TEXT("quest.abandon"), FBSNetArgs().AddName(QuestId)))
	{
		if (Dialog.QuestId == QuestId)
		{
			EndDialog();
		}
		return true;   // online: the log changes with the server's word
	}
	TakeQuestItems(*Quest, true);
	if (!bAbandonAsOldBuild)
	{
		ForgetUsedThings(*Quest);
	}
	Session->Progress.Remove(QuestId);
	Session->AcceptOrder.Remove(QuestId);
	if (IsBoardQuest(QuestId))
	{
		BoardGivenUp(QuestId);
	}
	if (Dialog.QuestId == QuestId)
	{
		EndDialog();
	}
	Note(FString::Printf(TEXT("abandoned %s"), *QuestId.ToString()));
	Tell(EBSQuestWord::Abandoned, QuestId);
	Changed();
	return true;
}

bool UBSQuestSubsystem::AbandonQuestAsOldBuild(FName QuestId)
{
	UBSQuestSession* Session = GetSession();
	if (!Session)
	{
		return false;
	}
	Session->UsedPointQuests.Reset();
	Note(TEXT("as a build before 22 Nov 2026: which quest used each point is forgotten"));
	if (QuestId.IsNone())
	{
		return true;
	}
	bAbandonAsOldBuild = true;
	const bool bGivenUp = AbandonQuest(QuestId);
	bAbandonAsOldBuild = false;
	return bGivenUp;
}

// ------------------------------------------------------------------------------------------------ what happens in the world

bool UBSQuestSubsystem::HandleOpeningLine(FName NpcId, FString& OutText)
{
	UBSQuestSession* Session = GetSession();
	UBSNpcSubsystem* People = GetPeople();
	if (!Settings->bEnabled || !Session || !People || !EnsureData())
	{
		return false;
	}
	EndDialog();
	TalkCountedNpc = NAME_None;
	// What the quests write into the chat now waits until the person has spoken (HandleTalkStarted).
	bDeferChat = true;
	PendingLines.Reset();
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		// (online-a-001: the swindler's talk, his table and his plea open from this player's own book.)
		bool bOpened = false;
		if (OpenSwindleOnline(NpcId, OutText, bOpened))
		{
			return bOpened;
		}
		return OpenTalkOnline(NpcId, OutText);
	}
	// The swindler in Highcrown (BSQuestSwindle.cpp): his table's round, or no breath for talk.
	if (HandleSwindlerTalk(NpcId, OutText))
	{
		return !OutText.IsEmpty();
	}

	// Objectives met by talking to this person, or by bringing them something.
	FString Said;
	CountTalk(NpcId, Said);

	// A choice the quest asks of the hero with this person (quests-002: the swindler's plea, the game's first choice).
	if (Said.IsEmpty() && OpenObjectiveChoice(NpcId, OutText))
	{
		return !OutText.IsEmpty();
	}
	if (const FBSQuestSpec* Ready = FindTurnIn(NpcId))
	{
		const FString Thanks = CompletionTextOf(*Ready);
		OpenDialog(EBSQuestDialogKind::TurnIn, *Ready, NpcId, Thanks);
		OutText = Thanks;
		return !OutText.IsEmpty();
	}
	if (!Said.IsEmpty())
	{
		OutText = Said;
		TalkCountedNpc = NpcId;   // her line was the step's (a greeting counted): no guild book after it this time
		return true;
	}
	return OpenWithBook(NpcId, OutText);
}

bool UBSQuestSubsystem::OpenWithBook(FName NpcId, FString& OutText)
{
	if (const FBSQuestSpec* Offer = FindOffer(NpcId))
	{
		OpenDialog(EBSQuestDialogKind::Offer, *Offer, NpcId, Offer->OfferText);
		OutText = Offer->OfferText;
		return !OutText.IsEmpty();
	}
	if (const FBSQuestSpec* Waiting = FindInProgress(NpcId))
	{
		const FString Reminder = ReminderText(*Waiting);
		OpenDialog(EBSQuestDialogKind::Progress, *Waiting, NpcId, Reminder);
		OutText = Reminder;
		return !OutText.IsEmpty();
	}
	if (const FBSQuestSpec* Later = FindNotYet(NpcId))
	{
		// No window: there is nothing to accept yet. He says it, and the chat keeps what it was about.
		OutText = FBSText::Tr(!Later->NotYetText.IsEmpty() ? Later->NotYetText : Settings->NotYetText).Replace(TEXT("{level}"), *FString::FromInt(Later->MinLevel));
		Post(BSFMT("{Npc} has a quest for you at level {Level}: {Quest}.", { TEXT("Npc"), NpcName(NpcId) }, { TEXT("Level"), Later->MinLevel }, { TEXT("Quest"), Later->Title }));
		Note(FString::Printf(TEXT("%s: %s waits for level %d (the hero is level %d)"), *NpcId.ToString(), *Later->Id.ToString(), Later->MinLevel, PlayerLevel()));
		return !OutText.IsEmpty();
	}
	return false;
}

bool UBSQuestSubsystem::CountTalk(FName NpcId, FString& OutSaid)
{
	UBSQuestSession* Session = GetSession();
	UBSNpcSubsystem* People = GetPeople();
	if (!Session || !People)
	{
		return false;
	}
	bool bCounted = false;
	/** Something went from hand to hand with it (AN). */
	bool bHands = false;
	FString& Said = OutSaid;
	const TArray<FName> Order = Session->AcceptOrder;
	for (const FName& QuestId : Order)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (!Quest || !Progress)
		{
			continue;
		}
		TArray<const FBSQuestObjectiveSpec*> Open;
		GetOpenObjectives(*Quest, *Progress, Open);
		for (const FBSQuestObjectiveSpec* Objective : Open)
		{
			if (Objective->Type == QuestListen)
			{
				// A told piece begins when its teller is asked. (Online none is told yet: a server's people say nothing.)
				const FBSNpcTalk* Scene = Served ? nullptr : People->GetData().Scenes.Find(Objective->TargetId);
				// It takes the floor from two people chatting nearby; asked again while it is told, the teller goes on.
				if (Scene && Scene->Lines.Num() > 0 && Scene->Lines[0].Speaker == NpcId && People->GetSequenceId() != Objective->TargetId)
				{
					const bool bBegan = People->PlayScene(Objective->TargetId);
					Note(FString::Printf(TEXT("%s %s: %s is asked for %s: %s"), *QuestId.ToString(), *Objective->Id.ToString(), *NpcId.ToString(), *Objective->TargetId.ToString(),
						bBegan ? TEXT("it begins") : TEXT("it cannot be told now")));
				}
				continue;
			}
			if (!ObjectiveIsPerson(*Objective, NpcId))
			{
				continue;
			}
			if (Objective->Type == QuestDeliver && !Objective->Item.IsNone() && !TakeItem(Objective->Item, 1))
			{
				Tell(EBSQuestWord::NotCarried, QuestId, Objective->Item);
				continue;
			}
			if (!Objective->Gives.IsNone())
			{
				GiveItem(Objective->Gives, 1, true);
			}
			bHands |= !Objective->Gives.IsNone() || (Objective->Type == QuestDeliver && !Objective->Item.IsNone());
			if (Said.IsEmpty())
			{
				Said = Objective->Say;
			}
			bCounted |= Advance(QuestId, Objective->Id, 1);
		}
	}
	if (bHands)
	{
		HandTo(NpcId);
	}
	return bCounted;
}

void UBSQuestSubsystem::HandleTalkStarted(FName NpcId, ABSNpcCharacter* Npc)
{
	bDeferChat = false;
	const TArray<FString> Lines = MoveTemp(PendingLines);
	PendingLines.Reset();
	for (const FString& Line : Lines)
	{
		Post(Line);
	}
	if (Dialog.Kind != EBSQuestDialogKind::None && Dialog.NpcId == NpcId)
	{
		AnnounceDialog();
	}
	// The keeper of the guild book (Yrvane) with no quest business now: after her greeting the book opens, as a trader's
	// wares do. With a quest to give, to remind of or to hand in, her window offers the book with a button of its own
	// (SBSHudQuests.cpp); a talk that counted a step ("Know Your Neighbours") opens nothing, and asked again it does.
	// (Online too, once the guild book is open there: online-a-001.)
	else if (Dialog.Kind == EBSQuestDialogKind::None && TalkCountedNpc != NpcId && Npc && (FBSNet::IsSinglePlayer(GetWorld()) || IsKindOpen(TEXT("guild"))) && OffersGuildBook(NpcId))
	{
		OpenGuildBookAt(Npc->GetActorLocation());
	}
	TalkCountedNpc = NAME_None;
}

void UBSQuestSubsystem::HandleTalkEnded(FName NpcId)
{
	bDeferChat = false;
	if (bShellRound)
	{
		EndShellRound(true);   // Escape at the swindler's table: the hero walks away, the stake stays on it
	}
	if (Dialog.Kind != EBSQuestDialogKind::None)
	{
		Note(FString::Printf(TEXT("the exchange with %s ended: the window closes"), *NpcId.ToString()));
		EndDialog();
	}
}

void UBSQuestSubsystem::HandleUnitDied(UBSCombatComponent* Unit, UBSCombatComponent* Killer)
{
	if (FBSNet::IsDedicatedServer(GetWorld()))
	{
		// A led creature is one player's own, whoever killed it.
		for (const TObjectPtr<UBSQuestServed>& Each : ServedHeroes)
		{
			TGuardValue<UBSQuestServed*> Serving(Served, Each.Get());
			if (Each)
			{
				LoseLedCreature(Unit);
			}
		}
		// In the book of the hero whose kill it is (combat's word: who struck it first), whoever is served just now.
		if (UBSQuestServed* For = ServedFor(Killer))
		{
			TGuardValue<UBSQuestServed*> Serving(Served, For);
			CountDeath(Unit, Killer);
		}
		return;
	}
	if (Settings && Settings->bEnabled)
	{
		LoseLedCreature(Unit);   // whoever killed it: the lamb among the Driftstones
	}
	CountDeath(Unit, Killer);
}

void UBSQuestSubsystem::HandleKillShared(const FBSKillShare& Share)
{
	// Online, in the book of a member of the kill's owner's party who shared it (the rule of 3 Dec 2026: each
	// gets the kill for his quests), the way the owner's own count goes in his (HandleUnitDied), and so with the drops a
	// quest of his asks of such a kill. The owner's is counted there already.
	if (Share.bOwner || !FBSNet::IsDedicatedServer(GetWorld()))
	{
		return;
	}
	if (UBSQuestServed* For = ServedFor(Share.Member))
	{
		TGuardValue<UBSQuestServed*> Serving(Served, For);
		CountDeath(Share.Unit, Share.Member);
	}
}

void UBSQuestSubsystem::CountDeath(UBSCombatComponent* Unit, UBSCombatComponent* Killer)
{
	UBSQuestSession* Session = GetSession();
	if (!Unit || !Killer || !Session || Killer != GetPlayerCombat() || !Settings->bEnabled)
	{
		return;
	}
	const FName CreatureId = Unit->GetCreatureId();
	if (CreatureId.IsNone())
	{
		return;
	}
	const TArray<FName> Order = Session->AcceptOrder;
	for (const FName& QuestId : Order)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (!Quest || !Progress)
		{
			continue;
		}
		TArray<const FBSQuestObjectiveSpec*> Open;
		GetOpenObjectives(*Quest, *Progress, Open);
		for (const FBSQuestObjectiveSpec* Objective : Open)
		{
			if (Objective->Type == QuestKill && (Objective->TargetId == CreatureId || Objective->AlsoCounts.Contains(CreatureId)))
			{
				Advance(QuestId, Objective->Id, 1);
			}
		}
	}
	NoteQuestDrops(Killer, CreatureId);
}

void UBSQuestSubsystem::HandleLoot(UBSCombatComponent* Unit, FName ItemId, int32 Count)
{
	UBSQuestSession* Session = GetSession();
	if (!Session || !Settings->bEnabled || Unit != GetPlayerCombat())
	{
		return;
	}
	if (!bGivingQuestDrops)
	{
		// The kill's own loot brought it: the quest's drop of the same item is not given again (BSQuestDrops.cpp). Only the
		// last kill's, and only in its frame: its loot follows its death in the same call; an earlier kill's drop stays
		// owed, and the same item given later in another way (a trade, a reward) strikes nothing off.
		const int32 Kill = QuestDropKill;
		const uint64 Frame = GFrameCounter;
		QuestDropsDue.RemoveAll([Unit, ItemId, Kill, Frame](const FQuestDropDue& Due)
		{
			return Due.Kill == Kill && Due.Frame == Frame && Due.Killer.Get() == Unit && Due.Item == ItemId;
		});
	}
	const TArray<FName> Order = Session->AcceptOrder;
	for (const FName& QuestId : Order)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (!Quest || !Progress)
		{
			continue;
		}
		TArray<const FBSQuestObjectiveSpec*> Open;
		GetOpenObjectives(*Quest, *Progress, Open);
		for (const FBSQuestObjectiveSpec* Objective : Open)
		{
			if (Objective->Type == QuestCollect && Objective->TargetKind == QuestKindCreature && Objective->Item == ItemId)
			{
				// The thing itself is in the bag already: the inventory takes a kill's loot by the same event (the
				// beacon's lens is carried from there and set into the brazier later).
				Advance(QuestId, Objective->Id, Count);
			}
		}
	}
}

void UBSQuestSubsystem::HandleSceneFinished(FName SceneId, bool bCompleted)
{
	if (SceneId == SeatScene)
	{
		// Told to its end or broken off (he walked out of earshot): no seat holds it any more.
		SeatScene = NAME_None;
		SeatSceneThing = NAME_None;
	}
	UBSQuestSession* Session = GetSession();
	if (!bCompleted || !Session)
	{
		return;
	}
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		// Online the server counts it (online-a-001): it is asked, and asked again while it says he has not sat through it.
		HeardTale = SceneId;
		NextHeardAsk = 0.0;
		HeardAsks = 0;
		HeardFirstAsk = 0;
		HeardLastAsk = 0;
		return;
	}
	const TArray<FName> Order = Session->AcceptOrder;
	for (const FName& QuestId : Order)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (!Quest || !Progress)
		{
			continue;
		}
		TArray<const FBSQuestObjectiveSpec*> Open;
		GetOpenObjectives(*Quest, *Progress, Open);
		for (const FBSQuestObjectiveSpec* Objective : Open)
		{
			if (Objective->Type == QuestListen && Objective->TargetId == SceneId)
			{
				Advance(QuestId, Objective->Id, 1);
			}
		}
	}
}

// ------------------------------------------------------------------------------------------------ keys

void UBSQuestSubsystem::HookInput(APlayerController* Controller)
{
	HookedController = Controller;
	// The player's own keys (UBSKeyMap: Y and N until he changes them).
	PlayerInput = NewObject<UEnhancedInputComponent>(Controller, TEXT("BSQuestInput"));
	PlayerInput->bBlockInput = false;
	UBSKeyMap::Bind(this, PlayerInput, EBSKey::QuestAccept, ETriggerEvent::Started, this, &UBSQuestSubsystem::OnYesKey);
	UBSKeyMap::Bind(this, PlayerInput, EBSKey::QuestDecline, ETriggerEvent::Started, this, &UBSQuestSubsystem::OnNoKey);
	Controller->PushInputComponent(PlayerInput);
}

void UBSQuestSubsystem::OnYesKey()
{
	if (bMountChoice)
	{
		// The first mount the stable has.
		TArray<FBSQuestMountChoice> Choices;
		GetMountChoices(Choices);
		for (int32 Index = 0; Index < Choices.Num(); ++Index)
		{
			if (Choices[Index].bInStable)
			{
				ChooseMount(Index);
				return;
			}
		}
		return;
	}
	if (Dialog.Kind == EBSQuestDialogKind::Offer)
	{
		AcceptOffer();
	}
	else if (Dialog.Kind == EBSQuestDialogKind::TurnIn)
	{
		CompleteTurnIn(-1);
	}
	else if (Dialog.bMountChoice)
	{
		OpenMountChoiceFromDialog();
	}
}

void UBSQuestSubsystem::OnNoKey()
{
	if (bMountChoice)
	{
		CloseMountChoice();
		return;
	}
	if (bGuildLedger)
	{
		CloseGuildLedger();
		return;
	}
	if (Dialog.Kind == EBSQuestDialogKind::Offer)
	{
		DeclineOffer();
	}
	else if (Dialog.Kind != EBSQuestDialogKind::None)
	{
		Note(TEXT("the window is closed; the quest waits"));
		EndDialog();
	}
}

// ------------------------------------------------------------------------------------------------ every frame

void UBSQuestSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (!Settings)
	{
		Settings = UBSQuestSettings::Get();
	}
	Now = World->GetTimeSeconds();
	if (!Settings->bEnabled)
	{
		return;
	}
	// Online (BSQuestOnline.cpp): a server runs the rules for each hero in his own book, as his requests, kills and loot
	// come; a client joined to it shows the book the server sends. Nothing below runs there: no session is restored, and
	// the things of the world, the glides, the mounts, the boards and the swindler are not online yet.
	if (!FBSNet::RunsLocalPlayerRules(World))
	{
		if (FBSNet::IsDedicatedServer(World))
		{
			TickServer(DeltaTime);
			TickServerKinds(DeltaTime);   // the seats, the glides, the mount, the boards, the guild book, the swindler (online-a-001)
		}
		else if (FBSNet::IsJoinedClient(World))
		{
			TickJoined();
			TickJoinedKinds(DeltaTime);
		}
		return;
	}

	// The save read or reset the session, or this is a new level's first frame: the world is put right, once.
	if (UBSQuestSession* Session = GetSession())
	{
		// (A frame after the restore, when the hero's identity is his saved one: an old save in a guild with A Banner to
		// Stand Under in the log has its step counted now, and so has every other deed done already; task items-001.)
		const APlayerController* First = World->GetFirstPlayerController();
		if (bCreditStatesPending && Session->RestoreSerial == SeenRestore && First && First->GetPawn())
		{
			bCreditStatesPending = false;
			const TArray<FName> Order = Session->AcceptOrder;
			for (const FName& QuestId : Order)
			{
				CreditStates(QuestId);
			}
		}
		if (!bCreditStatesPending)
		{
			WatchGuild();   // a guild that came after that frame (a save's identity read later) counts too
		}
		if (bBoardsPending && Session->RestoreSerial == SeenRestore && GetPlayerCombat())
		{
			bBoardsPending = false;
			SyncBoards();
		}
		if (Session->RestoreSerial != SeenRestore)
		{
			const bool bFromSave = Session->RestoreSerial > 0;
			SeenRestore = Session->RestoreSerial;
			// The swindler (quests-002): a round stops, and everyone is put where the read quest says, at once.
			EndShellRound(true);
			SwindleShown = -1;
			SwindleArriving = -1;
			bRestoring = true;
			AfterRestore(*Session, bFromSave);
			bRestoring = false;
		}
	}
	if (bWorldStatesPending && GetPeople())
	{
		bWorldStatesPending = false;
		ApplyWorldStates(bWorldStatesOff);
	}
	GiveQuestDrops();

	// The seams into the people and into combat, once each is there.
	UBSNpcSubsystem* People = GetPeople();
	if (!bSeamsBound && People)
	{
		bSeamsBound = true;
		People->OpeningLine.BindUObject(this, &UBSQuestSubsystem::HandleOpeningLine);
		People->MarkerQuery.BindUObject(this, &UBSQuestSubsystem::GetNpcMarker);
		People->WantedQuery.BindUObject(this, &UBSQuestSubsystem::IsNpcWanted);
		People->OnTalkStarted.AddDynamic(this, &UBSQuestSubsystem::HandleTalkStarted);
		People->OnTalkEnded.AddDynamic(this, &UBSQuestSubsystem::HandleTalkEnded);
		People->OnSceneFinished.AddUObject(this, &UBSQuestSubsystem::HandleSceneFinished);
		People->KeyOverride.BindUObject(this, &UBSQuestSubsystem::HandleUseKey);
		People->WorldClick.BindUObject(this, &UBSQuestSubsystem::HandleWorldClick);
	}
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	if (!bCombatBound && Combat)
	{
		bCombatBound = true;
		Combat->OnUnitDied.AddDynamic(this, &UBSQuestSubsystem::HandleUnitDied);
	}
	UBSCombatComponent* Player = Combat ? Combat->GetPlayerCombat() : nullptr;
	if (Player && BoundPlayer.Get() != Player)
	{
		if (UBSCombatComponent* Old = BoundPlayer.Get())
		{
			Old->OnLootReceived.RemoveDynamic(this, &UBSQuestSubsystem::HandleLoot);
		}
		Player->OnLootReceived.AddDynamic(this, &UBSQuestSubsystem::HandleLoot);
		BoundPlayer = Player;
	}
	// The bag: a thing a quest needs that leaves it by another hand is put back.
	if (UBSItemSubsystem* Items = UBSItemSubsystem::Get(this))
	{
		if (!bTradeBound)
		{
			bTradeBound = true;
			Items->OnTraded.AddDynamic(this, &UBSQuestSubsystem::HandleTraded);
		}
		UBSInventoryComponent* Bag = Items->GetPlayerInventory();
		if (Bag && BoundBag.Get() != Bag)
		{
			if (UBSInventoryComponent* Old = BoundBag.Get())
			{
				Old->OnItemRemoved.RemoveDynamic(this, &UBSQuestSubsystem::HandleBagItemRemoved);
				Old->OnItemUsed.RemoveDynamic(this, &UBSQuestSubsystem::HandleBagItemUsed);
			}
			Bag->OnItemRemoved.AddDynamic(this, &UBSQuestSubsystem::HandleBagItemRemoved);
			Bag->OnItemUsed.AddDynamic(this, &UBSQuestSubsystem::HandleBagItemUsed);
			BoundBag = Bag;
		}
	}
	APlayerController* Controller = World->GetFirstPlayerController();
	if (Controller && HookedController.Get() != Controller)
	{
		HookInput(Controller);
	}

	// The things of the world: placed with the people, bodies near the player, posts ridden past, a lamb that follows.
	if (People && People->IsRunning())
	{
		if (ThingsSerial != People->GetFrameSerial())
		{
			RebuildThings();
		}
		if (Now >= NextThings)
		{
			NextThings = Now + 0.25;
			PutAwayGoneBoards();
			UpdateThings();
			// (With the things, four times a second, and at once when a post is passed: NextThings is set back then.)
			UpdateGate();
		}
		UpdateRide();
		UpdateOffer();
		UpdateFollowers(DeltaTime);
		UpdateAmbushes();   // (wolf-001: an escort's ambushes, after the led creature has moved)
		UpdateSeat(DeltaTime);
	}
	else if (Things.Num() > 0)
	{
		ClearThings();
		RebuildSeats();
	}

	// Gliding: the glider lent for the lesson and given at its end, the practice glide, the jump and the landing.
	UpdateGlide();
	UpdateRiding();
	UpdateGreetName();
	UpdateSwindle(DeltaTime);

	UpdateTestFight(DeltaTime);
	UpdateTestWalk(DeltaTime);
	UpdateTestKey();
	UpdateTestShots();
	UpdateTestWalkXY(DeltaTime);

	// Markers: a level gained opens a quest without any event of ours.
	if (People && People->IsRunning() && Now >= NextMarkers)
	{
		NextMarkers = Now + Settings->MarkerSeconds;
		People->RefreshMarkers();
		UpdateQuestStaging();
	}
}

// ------------------------------------------------------------------------------------------------ tests

bool UBSQuestSubsystem::CheatCount(FName QuestId, FName ObjectiveId, int32 Amount)
{
	return EnsureData() && Advance(QuestId, ObjectiveId, Amount);
}

bool UBSQuestSubsystem::CheatFinish(FName QuestId)
{
	UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = EnsureData() ? Data.Find(QuestId) : nullptr;
	if (!Quest || !Session || !Session->Progress.Contains(QuestId))
	{
		return false;
	}
	bool bAny = false;
	for (const FBSQuestStepSpec& Step : Quest->Steps)
	{
		for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
		{
			bAny |= Advance(QuestId, Objective.Id, Objective.Count);
		}
	}
	return bAny;
}

void UBSQuestSubsystem::PrepareRecordingBook(const TArray<FName>& Done)
{
	UBSQuestSession* Session = GetSession();
	if (!Session || !EnsureData() || GetWorld()->GetNetMode() != NM_Standalone)
	{
		return;
	}
	// RestoreSerial also stops a round at the cups, rebuilds the markers, and switches off
	// changes that belong to a later chapter (including the beacon) on a backwards jump.
	TGuardValue<bool> Quiet(bRestoring, true);
	CheatReset();
	for (const FName Id : Done)
	{
		const FBSQuestSpec* Quest = Data.Find(Id);
		if (!Quest)
		{
			continue;
		}
		FBSQuestProgress& Entry = Session->Progress.FindOrAdd(Id);
		Entry.State = EBSQuestState::Done;
		Entry.Step = Quest->Steps.Num();
		FBSQuestRewards Pay;
		MakeRewards(*Quest, Pay);
		// This purse belongs to a character restored at this chapter. Don't replay each silver message.
		if (UBSInventoryComponent* Bag = GetBag())
		{
			Bag->AddMoney(Pay.Silver);
		}
		// Keep the permanent unlocks and unique keepsakes. A chapter wears its own kit.
		// Giving every spare from the earlier levels fills even the expanded bag before the wing arrives.
		for (const FBSQuestItemStack& Item : Pay.Items)
		{
			if (Item.ItemId == TEXT("it_oswins_whistle") || Item.ItemId == TEXT("it_sailcloth_glider")
				|| Item.ItemId == TEXT("it_guild_emblem") || Item.ItemId == TEXT("it_dreamers_draught"))
			{
				GiveItem(Item.ItemId, Item.Count, false);
			}
		}
		if (!Quest->TitleId.IsNone())
		{
			Session->Titles.AddUnique(Quest->TitleId);
		}
		for (const FString& Unlock : Quest->Unlocks)
		{
			Session->Unlocks.AddUnique(Unlock);
		}
	}
	if (Session->Unlocks.Contains(Settings->RidingUnlock))
	{
		Session->ChosenMount = TEXT("RidingHorse");
	}
	if (!Data.Quests.ContainsByPredicate([&Done](const FBSQuestSpec& Q)
		{ return Q.Region == TEXT("dawnglade") && !Done.Contains(Q.Id); }))
	{
		Session->Titles.AddUnique(TEXT("t_of_dawnglade"));
	}
	++Session->RestoreSerial;
	UpdateRiding();
	Changed();
}

bool UBSQuestSubsystem::CheatMarkDone(FName QuestId)
{
	UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = EnsureData() ? Data.Find(QuestId) : nullptr;
	if (!Quest || !Session)
	{
		return false;
	}
	FBSQuestProgress& Progress = Session->Progress.FindOrAdd(QuestId);
	Progress.State = EBSQuestState::Done;
	Progress.Step = Quest->Steps.Num();
	Session->AcceptOrder.Remove(QuestId);
	// No reward, but what the quest unlocks is the hero's state from here on (gliding: the quests after it need the wing).
	for (const FString& Unlock : Quest->Unlocks)
	{
		Session->Unlocks.AddUnique(Unlock);
	}
	Note(FString::Printf(TEXT("%s counts as handed in by the test command"), *QuestId.ToString()));
	Changed();
	return true;
}

bool UBSQuestSubsystem::CheatStart(FName QuestId)
{
	const FBSQuestSpec* Quest = EnsureData() ? Data.Find(QuestId) : nullptr;
	return Quest && StartQuest(*Quest);
}

bool UBSQuestSubsystem::CheatShowDialog(FName QuestId, int32 Which)
{
	const FBSQuestSpec* Quest = EnsureData() ? Data.Find(QuestId) : nullptr;
	if (Which <= 0)
	{
		EndDialog();
		return true;
	}
	if (!Quest)
	{
		return false;
	}
	if (Which == 1)
	{
		OpenDialog(EBSQuestDialogKind::Offer, *Quest, Quest->Giver, Quest->OfferText);
	}
	else if (Which == 2)
	{
		OpenDialog(EBSQuestDialogKind::Progress, *Quest, Quest->TurnIn, ReminderText(*Quest));
	}
	else
	{
		OpenDialog(EBSQuestDialogKind::TurnIn, *Quest, Quest->TurnIn, CompletionTextOf(*Quest));
	}
	return true;
}

void UBSQuestSubsystem::CheatReset()
{
	if (UBSQuestSession* Session = GetSession())
	{
		Session->Reset();
	}
	// The boards are pinned again at once, as for a new hero: their "!" does not wait for the board to be opened.
	SyncBoards();
	Declined.Reset();
	EndDialog();
	CloseMountChoice();
	CloseGuildLedger();
	// A tale that waited for the hero in its chair is not kept for a log that is empty again.
	if (UBSNpcSubsystem* People = GetPeople(); People && !SeatScene.IsNone() && People->GetSequenceId() == SeatScene)
	{
		People->StopSequence();
	}
	SeatScene = NAME_None;
	SeatSceneThing = NAME_None;
	bRiftReturning = false;
	ThingsSerial = INDEX_NONE;   // the things are placed again, untouched
	GuildRejoinAt = -1.e9;   // a log that is empty again waits for no guild
	Changed();
}

void UBSQuestSubsystem::LogStatus(bool bEveryQuest) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session || !EnsureData())
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSQuestStatus: no quests (the data was not read)"));
		return;
	}
	int32 ByState[5] = {};
	TArray<FBSQuestLogEntry> All;
	GetAllQuests(All);
	for (const FBSQuestLogEntry& Entry : All)
	{
		++ByState[static_cast<int32>(Entry.State)];
	}
	// What he carries is the inventory's to tell (BSBag); here only the things of the quest kind, by name.
	static const FName KindQuest(TEXT("quest"));
	FString Held;
	for (const TPair<FName, FBSQuestItemInfo>& Item : Data.Items)
	{
		const int32 Count = Item.Value.Kind == KindQuest ? GetItemCount(Item.Key) : 0;
		if (Count > 0)
		{
			Held += FString::Printf(TEXT("%s%s x%d"), Held.IsEmpty() ? TEXT("") : TEXT(", "), *Item.Value.Name, Count);
		}
	}
	TArray<FString> Titles;
	GetTitles(Titles);
	const UBSCombatComponent* Player = GetPlayerCombat();
	UE_LOG(LogBrokenSky, Display, TEXT("BSQuestStatus: %d quests: %d done, %d ready to hand in, %d active, %d available, %d unavailable | hero level %d %s, experience %d of %d | silver in the purse %d | quest items in the bag: %s | titles: %s | window: %s"),
		All.Num(), ByState[4], ByState[3], ByState[2], ByState[1], ByState[0], PlayerLevel(), *PlayerClass().ToString(),
		Player ? Player->GetExperience() : 0, Player ? Player->GetExperienceForNextLevel() : 0, GetSilver(), Held.IsEmpty() ? TEXT("none") : *Held,
		Titles.Num() > 0 ? *FString::Join(Titles, TEXT("; ")) : TEXT("none"),
		Dialog.Kind == EBSQuestDialogKind::None ? TEXT("closed") : *FString::Printf(TEXT("%s of %s by %s"),
			Dialog.Kind == EBSQuestDialogKind::Offer ? TEXT("offer") : (Dialog.Kind == EBSQuestDialogKind::TurnIn ? TEXT("turn-in") : TEXT("reminder")), *Dialog.QuestId.ToString(), *Dialog.NpcId.ToString()));
	for (const FBSQuestLogEntry& Entry : All)
	{
		if (!bEveryQuest && Entry.State == EBSQuestState::Unavailable)
		{
			continue;
		}
		FString Objectives;
		for (const FBSQuestObjectiveView& Objective : Entry.Objectives)
		{
			Objectives += FString::Printf(TEXT(" | %s %s %d/%d%s%s"), *Objective.Id.ToString(), *Objective.Type.ToString(), Objective.Count, Objective.Needed,
				Objective.bCurrent ? TEXT(" open") : TEXT(""), Objective.bBuilt ? TEXT("") : TEXT(" (by test command only)"));
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSQuestStatus   %2d %s | %s | %s | %s to %s%s"), Entry.Order, *Entry.Id.ToString(), *Entry.Title, StateWord(Entry.State),
			*Entry.GiverNpc.ToString(), *Entry.TurnInNpc.ToString(), *Objectives);
	}
	TArray<FBSQuestTrackerLine> Lines;
	GetTrackerLines(Lines);
	for (const FBSQuestTrackerLine& Line : Lines)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSQuestTracker %s%s%s"), Line.bIsTitle ? TEXT("") : TEXT("    "), *Line.Text, Line.bDone ? TEXT("  [done]") : TEXT(""));
	}
}
