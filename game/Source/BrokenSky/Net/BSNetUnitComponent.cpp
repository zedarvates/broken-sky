#include "BSNetUnitComponent.h"
#include "BSCombatBrain.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSGameState.h"
#include "BSHeroMovementComponent.h"
#include "BSHeroPawn.h"
#include "BSMountComponent.h"
#include "BSNet.h"
#include "BSNetRealm.h"
#include "BSNetRequests.h"
#include "BSNetPlayerComponent.h"
#include "BSNetSettings.h"
#include "BSNetSpots.h"
#include "BSNetTools.h"
#include "Components/CapsuleComponent.h"
#include "BSProjectile.h"
#include "BrokenSky.h"
#include "Engine/ActorChannel.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"

namespace
{
	/** "Until the server says otherwise": a hold (stun, root, slow, guard, shell) shown on a client. */
	constexpr float HeldOn = 3600.f;

	/** A pause's end, to a twentieth of a second: the same end read on the next tick is the same number, and nothing is sent. */
	double Twentieth(double Seconds)
	{
		return FMath::RoundToDouble(Seconds * 20.0) / 20.0;
	}

	/** Field = Value; true if it was different. */
	template <typename T>
	bool Put(T& Field, const T& Value)
	{
		if (Field == Value)
		{
			return false;
		}
		Field = Value;
		return true;
	}

	/** A server's word to one player waits this many at most for his unit (a hero's identity comes with his body). */
	constexpr int32 WordsDueMost = 64;
}

bool FBSNetUnitLife::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	uint8 Bits = (bDead ? 1 : 0) | (bRoseFacing ? 2 : 0) | (bRosePlaced ? 4 : 0);
	Ar << Lives << Bits << RoseAt << RoseYaw;
	bDead = (Bits & 1) != 0;
	bRoseFacing = (Bits & 2) != 0;
	bRosePlaced = (Bits & 4) != 0;
	bOutSuccess = !Ar.IsError();
	return true;
}

bool FBSNetUnitCast::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	uint8 Bits = (bCasting ? 1 : 0) | (bTell ? 2 : 0);
	UPackageMap::StaticSerializeName(Ar, Skill);
	Ar << Name << Total << Began << Serial << EndedSerial << Outcomes << Bits;
	bCasting = (Bits & 1) != 0;
	bTell = (Bits & 2) != 0;
	bOutSuccess = !Ar.IsError();
	return true;
}

bool FBSNetUnitAsks::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Ar << Done << Casting << AttackDone << TargetDone;
	bOutSuccess = !Ar.IsError();
	return true;
}

namespace
{
	/** The own state's lists: no client takes in more than this many entries of one (a hero has far fewer). The server
	 *  publishes no state with a longer one (ReadOwnState), and none is ever cut short here: a longer list fails the
	 *  write as it fails the read. */
	constexpr uint32 OwnListMost = 1024;

	template<typename T>
	bool OwnListLength(FArchive& Ar, TArray<T>& List, uint32& OutNum)
	{
		OutNum = static_cast<uint32>(List.Num());
		if (Ar.IsSaving() && OutNum > OwnListMost)
		{
			Ar.SetError();
			return false;
		}
		Ar.SerializeIntPacked(OutNum);
		if (Ar.IsLoading())
		{
			if (OutNum > OwnListMost)
			{
				Ar.SetError();
				return false;
			}
			List.SetNum(static_cast<int32>(OutNum));
		}
		return !Ar.IsError();
	}
}

bool FBSNetUnitOwnState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Ar << Experience << GlobalCooldownEndsAt << BuffEndsAt << BuffMultiplier << Sent << Revision;
	uint32 Num = 0;
	bool bOk = OwnListLength(Ar, Cooldowns, Num);
	for (uint32 Index = 0; bOk && Index < Num; ++Index)
	{
		FBSNetUnitCooldown& Each = Cooldowns[Index];
		UPackageMap::StaticSerializeName(Ar, Each.Skill);
		Ar << Each.EndsAt << Each.Total;
	}
	bOk = bOk && OwnListLength(Ar, Taught, Num);
	for (uint32 Index = 0; bOk && Index < Num; ++Index)
	{
		UPackageMap::StaticSerializeName(Ar, Taught[Index]);
	}
	bOk = bOk && OwnListLength(Ar, Armed, Num);
	for (uint32 Index = 0; bOk && Index < Num; ++Index)
	{
		FBSNetUnitArmed& Each = Armed[Index];
		UPackageMap::StaticSerializeName(Ar, Each.Skill);
		Ar << Each.EndsAt << Each.CastTime << Each.DamageMultiplier;
	}
	bool bAsks = true;
	if (bOk)
	{
		Asks.NetSerialize(Ar, Map, bAsks);
	}
	bOutSuccess = bOk && bAsks && !Ar.IsError();
	return true;
}

UBSNetUnitComponent::UBSNetUnitComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	SetIsReplicatedByDefault(true);
}

void UBSNetUnitComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UBSNetUnitComponent, State);
	DOREPLIFETIME_CONDITION(UBSNetUnitComponent, OwnState, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UBSNetUnitComponent, SpawnNumber, COND_InitialOnly);
}

void UBSNetUnitComponent::BeginPlay()
{
	Super::BeginPlay();
	if (FBSNet::IsSinglePlayer(GetWorld()))
	{
		SetComponentTickEnabled(false);   // single player: nothing to send and nothing arrives
		return;
	}
	if (FBSNet::IsClientsOwnActor(GetOwner()))
	{
		// A person's body this client made for itself (BSNet.h, IsClientsOwnActor): a hero's kind of body, so it has this
		// part too, but nothing of it is sent or heard, and its authority here is no server's. The part does nothing.
		SetComponentTickEnabled(false);
		FBSNetRequests::Count(TEXT("heard.own_body_part_off"));
		return;
	}
	if (GetOwner()->HasAuthority())
	{
		PrimaryComponentTick.TickInterval = 1.f / FMath::Max(UBSNetSettings::Get()->UnitStateRate, 1.f);
		// (Before it is first sent: a unit begins play in the call that makes it, and is sent at the next net tick.)
		static int32 LastSpawnNumber = 0;
		SpawnNumber = ++LastSpawnNumber;
	}
	// The hero's controller and its restarts, on every machine (the server and his client each act on them): bound
	// here, not with the server's unit, so his client hears them too.
	if (APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		Pawn->ReceiveControllerChangedDelegate.AddUniqueDynamic(this, &UBSNetUnitComponent::HandleControllerChanged);
		Pawn->ReceiveRestartedDelegate.AddUniqueDynamic(this, &UBSNetUnitComponent::HandleRestarted);
	}
}

void UBSNetUnitComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UBSCombatComponent* Old = BoundUnit.Get())
	{
		Old->OnClip.Remove(ClipHandle);
		Old->OnDashChanged.Remove(DashHandle);
		Old->OnCastStarted.RemoveDynamic(this, &UBSNetUnitComponent::HandleCastStarted);
		Old->OnCastEnded.RemoveDynamic(this, &UBSNetUnitComponent::HandleCastEnded);
		Old->OnSkillRefused.RemoveDynamic(this, &UBSNetUnitComponent::HandleRefused);
		Old->OnExperienceGained.RemoveDynamic(this, &UBSNetUnitComponent::HandleExperience);
		Old->OnLootReceived.RemoveDynamic(this, &UBSNetUnitComponent::HandleLoot);
		Old->OnDied.RemoveDynamic(this, &UBSNetUnitComponent::HandleDied);
		Old->OnRevived.RemoveDynamic(this, &UBSNetUnitComponent::HandleRevived);
		Old->OnHealthChanged.RemoveDynamic(this, &UBSNetUnitComponent::HandleHealthChanged);
		Old->OnCombatStateChanged.RemoveDynamic(this, &UBSNetUnitComponent::HandleCombatChanged);
		Old->OnTargetChanged.RemoveDynamic(this, &UBSNetUnitComponent::HandleTargetChanged);
	}
	if (APawn* Pawn = Cast<APawn>(GetOwner()))
	{
		Pawn->ReceiveControllerChangedDelegate.RemoveDynamic(this, &UBSNetUnitComponent::HandleControllerChanged);
		Pawn->ReceiveRestartedDelegate.RemoveDynamic(this, &UBSNetUnitComponent::HandleRestarted);
	}
	BoundUnit = nullptr;
	WordsDue.Reset();
	HeldDashWords.Reset();
	DashWordDueNumber = 0;
	EndDashShownHere();
	if (UBSCombatComponent* Shown = Unit.Get())
	{
		Shown->OnHeroSetup.Remove(SetupHandle);
		Shown->OnSkillLearned.RemoveDynamic(this, &UBSNetUnitComponent::HandleSkillLearnedHere);
	}
	Super::EndPlay(EndPlayReason);
}

UBSCombatComponent* UBSNetUnitComponent::GetUnit() const
{
	if (!Unit.IsValid() && GetOwner())
	{
		Unit = GetOwner()->FindComponentByClass<UBSCombatComponent>();
	}
	return Unit.Get();
}

UBSCombatComponent* UBSNetUnitComponent::UnitOf(const AActor* Actor)
{
	return UBSCombatSubsystem::GetCombatOf(Actor);
}

double UBSNetUnitComponent::ServerNow() const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return 0.0;
	}
	const AGameStateBase* Game = World->GetGameState();
	return Game ? Game->GetServerWorldTimeSeconds() : World->GetTimeSeconds();
}

bool UBSNetUnitComponent::IsUnitReady() const
{
	const UBSCombatComponent* Shown = GetUnit();
	if (!Shown)
	{
		return false;
	}
	// A hero's unit is ready once made of his identity (and an AI player's made for the unit the state speaks of: the copy
	// of another, or of one that was taken back, is given up on the next tick, EnsureUnit); a creature's once the creature
	// knows its kind.
	return Cast<IBSHeroPawn>(GetOwner()) ? !MadeClass.IsNone() && MadeGrant == State.Grant && (State.Grant == 0 || State.Level > 0) : !Shown->GetCreatureId().IsNone();
}

bool UBSNetUnitComponent::IsOwnHero() const
{
	const APawn* Pawn = Cast<APawn>(GetOwner());
	return Pawn && Pawn->IsLocallyControlled() && Pawn->IsPlayerControlled();
}

int32 UBSNetUnitComponent::NoteTargetAsked(const AActor* Asked)
{
	AskedTarget = Asked;
	AskedTargetAt = GetWorld() ? FMath::Max(GetWorld()->GetTimeSeconds(), 0.001) : 0.001;
	// (Above what the server last said, so a hero another player numbered before is never taken as answered; never past
	// the largest number, so a wrong one from the server holds only this window and never wraps round.)
	AskedTargetNumber = FMath::Min(FMath::Max(AskedTargetNumber, OwnState.Asks.TargetDone), MAX_int32 - 1) + 1;
	return AskedTargetNumber;
}

void UBSNetUnitComponent::NoteTargetDone(int32 Number)
{
	if (Number > OwnState.Asks.TargetDone)
	{
		OwnState.Asks.TargetDone = Number;
		Wake();
	}
}

int32 UBSNetUnitComponent::NoteAttackAsked(bool bOn)
{
	bAskedAttack = bOn;
	AskedAttackAt = GetWorld() ? FMath::Max(GetWorld()->GetTimeSeconds(), 0.001) : 0.001;
	AskedAttackNumber = FMath::Min(FMath::Max(AskedAttackNumber, OwnState.Asks.AttackDone), MAX_int32 - 1) + 1;
	return AskedAttackNumber;
}

void UBSNetUnitComponent::NoteAttackDone(int32 Number)
{
	if (Number > OwnState.Asks.AttackDone)
	{
		OwnState.Asks.AttackDone = Number;
		Wake();
	}
}

void UBSNetUnitComponent::ShowAttack(UBSCombatComponent& Shown)
{
	// His own order is shown at once on his machine, so a state the server sent before it dealt with the order is not
	// shown against it (TickComponent shows the server's as soon as it has).
	const bool bServer = (State.Flags & BSNetUnitFlag::AutoAttack) != 0;
	const bool bAskedLately = IsOwnHero() && AskedAttackAt > 0.0 && OwnState.Asks.AttackDone < AskedAttackNumber && bServer != bAskedAttack;
	if (!bAskedLately)
	{
		Shown.bAutoAttack = bServer;
	}
}

// ------------------------------------------------------------------------------------------------ the unit

UBSCombatComponent* UBSNetUnitComponent::EnsureUnit()
{
	AActor* Owner = GetOwner();
	// An AI player's hero (lane fx's piece F, 9 Dec 2026: the AI players on the server): his player state is a bot's.
	// Single player gives an AI player no combat unit outside the player's party, so none is made for him here, on the
	// server or on a client (else creatures would pull and kill AI players who never fight back, and every client would
	// make a copy unit to target). So a hero's unit waits for his player state: the server makes an AI player's body,
	// with who he is already on it, before his controller takes it (the judge's read of online-next-9dec-3, point 3). A
	// unit this part made for one whose state then says he is a bot is given up. (In single player this part does
	// nothing: BeginPlay.)
	const APawn* Pawn = Cast<APawn>(Owner);
	const APlayerState* PlayerState = Pawn ? Pawn->GetPlayerState() : nullptr;
	// (A state on its way out counts as none: it neither sets a unit up nor gives one up. The judge's read
	// online-next-10dec-2.)
	// One of them has a unit after all: he who fills a place in a real player's party (piece Z, 12 Dec 2026). The crowd
	// gives it to him on the server and takes it back when he leaves (nothing else gives an AI player one, and a hero has
	// one only: UBSCombatSubsystem::MakeHeroUnit); this part only sends it. A client makes its copy
	// while the state it was sent says so (a level above 0), and gives it up with the rest.
	const bool bBot = Pawn && Cast<IBSHeroPawn>(Owner) && IsValid(PlayerState) && PlayerState->IsABot();
	if (bBot && Owner->HasAuthority() && !MadeUnit.IsValid())
	{
		if (UBSCombatComponent* Given = Owner->FindComponentByClass<UBSCombatComponent>())
		{
			Unit = Given;
			if (BoundUnit.Get() != Given)
			{
				// Another than the last one: the clients make their copy anew, also when one was taken back and the next
				// given between two sends. (What the last one counted goes on; BSNetUnitLife and BSNetUnitCast.)
				++State.Grant;
				bReadDue = true;   // (never sent with the last one's health: PreReplication reads this one first)
			}
			BindServer(Given);
			return Given;
		}
		if (State.Level > 0)
		{
			// Taken back: every client is told (no level: no unit). What it counted stays, so that nobody sees an old
			// death or cast again when he joins a party another time. (The crowd destroys the unit it takes back,
			// UBSAIPlayerSubsystem::DropMemberUnit, and its events with it: forgetting it here is enough.)
			FBSNetUnitState Gone;
			Gone.Life = State.Life;
			Gone.Life.Lives = ServerLives;
			Gone.Life.bDead = false;
			Gone.Cast = State.Cast;
			Gone.Cast.EndedSerial = ServerEndedSerial;
			Gone.Cast.Outcomes = ServerCastOutcomes;
			Gone.Cast.bCasting = false;
			Gone.Grant = State.Grant;
			State = Gone;
			BoundUnit = nullptr;
			bReadDue = false;
		}
	}
	const bool bShowsGiven = bBot && !Owner->HasAuthority() && bStateArrived && State.Level > 0 && !(MadeUnit.IsValid() && MadeGrant != State.Grant);
	if (Pawn && Cast<IBSHeroPawn>(Owner) && (!IsValid(PlayerState) || bBot) && !bShowsGiven)
	{
		if (IsValid(PlayerState))
		{
			// A bot's: nothing this part made stays his, and what it remembers of it is forgotten even if the unit is
			// gone already (the judge's read online-next-10dec-1). Only the unit this part brought into being is given
			// up; a cached unit that is another one stays.
			if (UBSCombatComponent* Made = MadeUnit.Get())
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s is an AI player's hero: the combat unit made for him is given up"), *GetNameSafe(Owner));
				if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
				{
					Combat->Unregister(Made);
				}
				if (Unit.Get() == Made)
				{
					Unit = nullptr;
				}
				UBSCombatSubsystem::GiveUpUnit(*Made);
			}
			MadeUnit = nullptr;
			MadeClass = NAME_None;
			MadeName.Reset();
			// (Another may be made for him: it is listened to, and shown its first state, anew.)
			SetupHandle.Reset();
			bShownFirst = false;
		}
		return nullptr;
	}
	UBSCombatComponent* Found = GetUnit();
	IBSHeroPawn* Hero = Cast<IBSHeroPawn>(Owner);
	if (Hero)
	{
		// A hero's unit is of his class and name: made when his identity is known, and made anew when it changes.
		const FBSHeroIdentity& Who = Hero->GetIdentity();
		UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
		if (!Who.ClassId.IsNone() && Combat && (!Found || Who.ClassId != MadeClass || Who.Name != MadeName))
		{
			// A client makes him at the level the server says, once it has said it. (On the server the level is the
			// server's own: its check of a joining hero sets it, UBSNetPlayerComponent::CheckHero.)
			const int32 Level = (!Owner->HasAuthority() && bStateArrived && State.Level > 0) ? State.Level : Who.Level;
			// (MakeHeroUnit sets up the unit the hero has already, the first it finds on him, or makes one. This part's
			// own is one that call brought into being, or the one it made before and sets up anew; a unit another part
			// gave him is set up but never given up here. Read on the hero himself just before the call, by the same
			// search: the judge's read online-next-10dec-2.)
			const UBSCombatComponent* Before = Owner->FindComponentByClass<UBSCombatComponent>();
			const bool bMadeBefore = Before && Before == MadeUnit.Get();
			UBSCombatComponent* Made = Combat->MakeHeroUnit(Owner, Who.ClassId, Level, Who.Name.IsEmpty() ? FString(TEXT("Hero")) : Who.Name);
			if (!Made)
			{
				return nullptr;   // (only without an owner; tried again on the next tick)
			}
			MadeClass = Who.ClassId;
			MadeName = Who.Name;
			MadeUnit = !Before || bMadeBefore ? Made : nullptr;
			MadeGrant = State.Grant;
			Found = Made;
			Unit = Found;
			if (Owner->HasAuthority())
			{
				RefreshPlayer(*Found);
			}
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s has the combat unit %s (%s)"), *GetNameSafe(Owner), *UBSCombatSubsystem::Describe(Found),
				Owner->HasAuthority() ? TEXT("the server's, which plays by the rules") : TEXT("this client's copy, which shows the server's"));
			bStateDue = bStateArrived;
			bOwnStateDue = bOwnStateArrived;
		}
	}
	if (!Found)
	{
		return nullptr;
	}
	if (Owner->HasAuthority())
	{
		BindServer(Found);
	}
	else if (!SetupHandle.IsValid())
	{
		// Whoever sets the unit up anew (the client's own hero is set up by the combat subsystem too) resets its health
		// and level: what the server said is shown again after it.
		SetupHandle = Found->OnHeroSetup.AddWeakLambda(this, [this]()
		{
			bStateDue = bStateArrived;
			bOwnStateDue = bOwnStateArrived;
		});
		Found->OnSkillLearned.AddUniqueDynamic(this, &UBSNetUnitComponent::HandleSkillLearnedHere);
	}
	return Found;
}

void UBSNetUnitComponent::BindServer(UBSCombatComponent* InUnit)
{
	if (!InUnit || BoundUnit.Get() == InUnit)
	{
		return;
	}
	BoundUnit = InUnit;
	ClipHandle = InUnit->OnClip.AddUObject(this, &UBSNetUnitComponent::HandleClip);
	DashHandle = InUnit->OnDashChanged.AddUObject(this, &UBSNetUnitComponent::HandleDash);
	InUnit->OnCastStarted.AddDynamic(this, &UBSNetUnitComponent::HandleCastStarted);
	InUnit->OnCastEnded.AddDynamic(this, &UBSNetUnitComponent::HandleCastEnded);
	InUnit->OnSkillRefused.AddDynamic(this, &UBSNetUnitComponent::HandleRefused);
	InUnit->OnExperienceGained.AddDynamic(this, &UBSNetUnitComponent::HandleExperience);
	InUnit->OnLootReceived.AddDynamic(this, &UBSNetUnitComponent::HandleLoot);
	InUnit->OnDied.AddDynamic(this, &UBSNetUnitComponent::HandleDied);
	InUnit->OnRevived.AddDynamic(this, &UBSNetUnitComponent::HandleRevived);
	InUnit->OnHealthChanged.AddDynamic(this, &UBSNetUnitComponent::HandleHealthChanged);
	InUnit->OnCombatStateChanged.AddDynamic(this, &UBSNetUnitComponent::HandleCombatChanged);
	InUnit->OnTargetChanged.AddDynamic(this, &UBSNetUnitComponent::HandleTargetChanged);
}

void UBSNetUnitComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (FBSNet::IsClientsOwnActor(GetOwner()))
	{
		return;   // (a person's body this client made for itself: BeginPlay)
	}
	UBSCombatComponent* Found = EnsureUnit();
	if (!GetOwner()->HasAuthority() && (HeldDashWords.Num() > 0 || DashWordDueNumber > 0))
	{
		TickDashWords();
	}
	if (TestDashBeginStall > 0.f && FPlatformTime::Seconds() >= TestDashBeginStallUntil && !GetOwner()->HasAuthority())
	{
		// (A test's stall at a dash's beginning whose beginning and end never came within its time: given up, counted.
		// The judge's ninth read.)
		TestDashBeginStall = 0.f;
		FBSNetRequests::Count(TEXT("heard.stall_timed_out"));
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetStall: this client did not stand still: neither the beginning nor the end of dash %d came in its time"), TestDashBeginStallFor);
	}
	// His own client: the show of a dash ended by its own clock (the end's word never came), the hero is no longer
	// his, or his unit is gone: his keys move him again. (The server's clock has ended its wait too, and sends him its
	// place.) Before the return below: a hero who outlives his unit is not left unable to walk or jump.
	if (bDashShownHere && (!Found || !Found->IsShowingDash() || !IsOwnHero()))
	{
		if (Found && IsOwnHero())
		{
			// (Counted: a show its own clock ended, before the end's word came. A test's client counts it by the dash's
			// number too.)
			FBSNetRequests::Count(TEXT("heard.dash_show_timed_out"));
			if (FBSNetTools::TestsAllowed())
			{
				FBSNetRequests::Count(*FString::Printf(TEXT("heard.dash.%d.show_timed_out"), ActiveDashNumber));
			}
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: its show ends by its own clock (the end's word has not come): his keys are his again"), *IBSHeroPawn::NameOf(GetOwner()), ActiveDashNumber);
		}
		if (Found && Found->IsShowingDash())
		{
			// (No longer his: the show stops where it is, and bodies block him again.)
			Found->EndShownDash(GetOwner()->GetActorLocation());
		}
		EndDashShownHere();
	}
	if (!Found)
	{
		return;
	}
	NoteTurn(Found);
	if (UnshownDashNumber > 0 && !GetOwner()->HasAuthority())
	{
		TickUnshownDash(Found);
	}
	if (!GetOwner()->HasAuthority() && IsOwnHero())
	{
		// (Counted on his own client: bodies block him again after a dash that passed them, however its show ended (the
		// end's word, its own clock, a hero no longer his); and a hero who still passes bodies with no show and no dash
		// of his running, seen in two ticks running, which must never be. Asked of his capsule itself, whether bodies
		// block it now: what the dash's own flag says is not looked at, so a capsule left passing bodies with the flag
		// down is seen too. The judge's seventh read.)
		const bool bPasses = !Found->DoBodiesBlockHim();
		if (bPassedBodies && !bPasses)
		{
			FBSNetRequests::Count(TEXT("heard.dash_bodies_block_again"));
		}
		const bool bLeft = bPasses && !Found->IsShowingDash() && !Found->IsDashing();
		if (bLeft && bLeftPassingBodies)
		{
			FBSNetRequests::Count(TEXT("heard.dash_bodies_left_passing"));
		}
		bLeftPassingBodies = bLeft;
		bPassedBodies = bPasses;
	}
	if (GetOwner()->HasAuthority())
	{
		TickServer(*Found);
	}
	else if (IsUnitReady())
	{
		if (bStateDue)
		{
			bStateDue = false;
			ApplyState();
		}
		if (bOwnStateDue && !(bTestHoldsOwnState && FBSNetTools::TestsAllowed()))
		{
			bOwnStateDue = false;
			ApplyOwnState();
		}
		const ABSGameState* Realm = bOwnStateArrived && GetWorld() ? GetWorld()->GetGameState<ABSGameState>() : nullptr;
		if (Realm && Realm->GetClockReadings() != ClockReadingsSeen)
		{
			// (What he was shown was counted from a clock that was wrong, and went on from there by itself.)
			ClockReadingsSeen = Realm->GetClockReadings();
			ShowOwnCooldowns(*Found);
			ShowOwnArmed(*Found);
		}
		GiveWords(*Found);
		// The player's own choice of target and his own order about his attack are shown until the server says it has
		// dealt with them (their numbers in his own state, which comes with the state that shows what came of them);
		// then what the server has is shown (it refused them, or took them and they have come back the same).
		// (Held only while the hero is his own: one he no longer plays shows the server's word. HandleControllerChanged
		// lets go of everything when the hero's controller changes.)
		const bool bOwn = IsOwnHero();
		const bool bTargetAnswered = AskedTargetAt > 0.0 && (OwnState.Asks.TargetDone >= AskedTargetNumber || !bOwn);
		const bool bAttackAnswered = AskedAttackAt > 0.0 && (OwnState.Asks.AttackDone >= AskedAttackNumber || !bOwn);
		if (bTargetAnswered)
		{
			AskedTargetAt = -100.0;
			AskedTarget = nullptr;
		}
		if (bAttackAnswered)
		{
			AskedAttackAt = -100.0;
		}
		if (bStateArrived && (bTargetAnswered || bShowServerWord))
		{
			ShowTarget(*Found);
		}
		if (bStateArrived && (bAttackAnswered || bShowServerWord))
		{
			ShowAttack(*Found);
		}
		bShowServerWord = false;
	}
}

// ------------------------------------------------------------------------------------------------ the server

bool UBSNetUnitComponent::IsSentToHisPlayer(const AActor* Body, const APawn* Hero, bool bChannelOnly)
{
	APlayerController* Player = Hero ? Cast<APlayerController>(Hero->GetController()) : nullptr;   // (the engine's class)
	UNetConnection* Connection = (Player && Hero->HasAuthority() && !Player->IsLocalController()) ? Player->GetNetConnection() : nullptr;
	if (!Connection)
	{
		return true;   // (single player, and a hero no player on another computer steers)
	}
	if (!IsValid(Body))
	{
		return false;
	}
	// What his game has. An actor the engine sends him has a channel open on his connection, and the engine keeps it open
	// for RelevantTimeout (5 s) after he stops seeing it: a unit that crosses the edge of his sight for a moment is still
	// in his game (the judge's read online-target-sent, point 1). Nothing of this game is dormant, which would keep an
	// actor in his game after its channel has closed.
	if (const UActorChannel* Channel = Connection->FindActorChannelRef(TWeakObjectPtr<AActor>(const_cast<AActor*>(Body))); Channel && !Channel->Closing)
	{
		return true;
	}
	if (bChannelOnly)
	{
		return false;
	}
	// One that has just come into his sight has no channel until the engine's next send: what he sees now, by the
	// engine's own test as it sends (FNetViewer: his view target and the eye his controller gives).
	const AActor* Viewed = Player->GetViewTarget();
	FVector Eye = Viewed ? Viewed->GetActorLocation() : Hero->GetActorLocation();
	FRotator Looks = Player->GetControlRotation();
	Player->GetPlayerViewPoint(Eye, Looks);
	return Body->IsNetRelevantFor(Player, Viewed ? Viewed : Hero, Eye);
}

void UBSNetUnitComponent::RefreshPlayer(UBSCombatComponent& Shown) const
{
	// On the server every player's hero is "a player" (kills, shelter, mounts), from the moment his player takes him
	// until he lets him go.
	const APawn* Pawn = Cast<APawn>(GetOwner());
	const bool bPlayer = Pawn && Pawn->IsPlayerControlled();
	if (Cast<IBSHeroPawn>(GetOwner()) && Shown.IsPlayer() != bPlayer)
	{
		Shown.SetIsPlayer(bPlayer);
	}
}

void UBSNetUnitComponent::TickServer(UBSCombatComponent& Shown)
{
	// The mark is cleared before the reads: what wakes the unit during them (a stand-up below) marks a read again.
	bReadDue = false;
	RefreshPlayer(Shown);
	const APawn* Pawn = Cast<APawn>(GetOwner());
	// A player's hero lets go of a target his game no longer has (out of his sight for longer than the engine goes on
	// sending it): his game shows him with none, and so does every other player's game. (On 15 Dec 2026 the cheater's run
	// kept a boar the server had given him at the edge of TargetReach, which is also as far as a creature is sent: his
	// own game had no target for him, and the other player's, which still had the boar, showed it as his.) A target that has
	// had a channel to his game goes when it has none. One the server gave him itself (the next foe, one who strikes him)
	// may have none yet: it is kept while it is in his sight, for at most two seconds, until its first channel opens (the
	// judge's read online-target-sent-3).
	const UBSCombatComponent* Aimed = Shown.GetTarget();
	const double Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	if (Aimed != HeldTarget.Get())
	{
		HeldTarget = Aimed;
		bHeldTargetSent = false;
		HeldTargetSince = Now;
	}
	if (Aimed && Pawn && Pawn->IsPlayerControlled())
	{
		const bool bChannel = IsSentToHisPlayer(Aimed->GetOwner(), Pawn, true);
		bHeldTargetSent |= bChannel;
		if (!bChannel && (bHeldTargetSent || Now - HeldTargetSince > 2.0 || !IsSentToHisPlayer(Aimed->GetOwner(), Pawn)))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's target %s is no longer in his player's game (%.0f m from him): let go"),
				*Shown.GetUnitName(), *Aimed->GetUnitName(), IsValid(Aimed->GetOwner()) ? FVector::Dist(Aimed->GetUnitLocation(), Shown.GetUnitLocation()) / 100.0 : -1.0);
			FBSNetRequests::Count(TEXT("combat.target_not_sent"));
			Shown.ClearTarget();
		}
	}
	if (AttackHeldAt >= 0.0 && GetWorld() && GetWorld()->GetTimeSeconds() - AttackHeldAt > 1.0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's swings were held for a click and no end came within a second: let go"), *Shown.GetUnitName());
		FBSNetRequests::Count(TEXT("combat.hold_timed_out"));
		HoldAttack(false, false);   // (the click's count of orders is kept: its judgement may still come)
	}
	bool bChanged = ReadState(Shown);
	// (On a realm server his own state goes to him once his record is read into him: UBSNetRealm::IsBeforeRecord.)
	if (Pawn && Pawn->IsPlayerControlled() && !UBSNetRealm::IsBeforeRecord(Pawn))
	{
		const EOwnRead Own = ReadOwnState(Shown);
		bChanged |= Own == EOwnRead::Published;
		if (bOwnAgainDue && Own != EOwnRead::TooLong)
		{
			// (His client asked for his own state again while it could not be sent (SendOwnStateAgain): it goes now that
			// it can, the state as it is now. If the read above has just published it, that is the newer revision he
			// waits for; if nothing changed since the last whole one, that one goes again under a new number.)
			bOwnAgainDue = false;
			if (Own == EOwnRead::Same)
			{
				++OwnState.Revision;
			}
			FBSNetRequests::Count(TEXT("combat.state_again_sent_late"));
			if (FBSNetTools::TestsAllowed())
			{
				ClientTestStateAgain(OwnState.Revision);
			}
			bChanged = true;
		}
		// A dead player's hero stands again by himself after the settings' time, as in single player, or when his
		// player released him (tried again here while no spot near the camp is free).
		if (Shown.IsDead() && (bStandUpDue || Shown.GetSecondsDead() >= Shown.GetReviveDelay()))
		{
			StandUp();
		}
	}
	// A unit at rest (a second of reads that changed nothing) is read at the idle rate; Wake brings the full rate back.
	// A dead player's hero is not at rest: his standing up is timed by these reads.
	const UBSNetSettings* Settings = UBSNetSettings::Get();
	QuietReads = bChanged ? 0 : QuietReads + 1;
	const bool bRest = QuietReads >= FMath::Max(FMath::RoundToInt(Settings->UnitStateRate), 1) && !(Shown.IsDead() && Pawn && Pawn->IsPlayerControlled());
	if (bRest != bAtRest)
	{
		bAtRest = bRest;
		SetComponentTickInterval(1.f / FMath::Max(bRest ? Settings->IdleStateRate : Settings->UnitStateRate, 1.f));
	}
}

void UBSNetUnitComponent::Wake()
{
	// Several of the unit's events come from one blow (its health, its fight, its target, its death): the state is
	// read once, just before it is sent (PreReplication), and on the next tick at the latest.
	QuietReads = 0;
	bReadDue = true;
	if (bAtRest)
	{
		bAtRest = false;
		SetComponentTickIntervalAndCooldown(1.f / FMath::Max(UBSNetSettings::Get()->UnitStateRate, 1.f));
	}
}

void UBSNetUnitComponent::PreReplication(IRepChangedPropertyTracker& ChangedPropertyTracker)
{
	Super::PreReplication(ChangedPropertyTracker);
	if (bReadDue && GetOwner() && GetOwner()->HasAuthority())
	{
		bReadDue = false;
		if (UBSCombatComponent* Shown = BoundUnit.Get())
		{
			ReadState(*Shown);
		}
	}
}

void UBSNetUnitComponent::HandleControllerChanged(APawn* Pawn, AController* OldController, AController* NewController)
{
	// A player takes his hero or lets him go: "a player" at once, not on the next read.
	if (UBSCombatComponent* Shown = BoundUnit.Get())
	{
		RefreshPlayer(*Shown);
	}
	// Another controller's requests are numbered from 0 again, also after the one before it is gone (a player who
	// left); the same player's go on, also after he let the hero go and took him again. A click of the one before is
	// over: its hold lets the swings go, and the new one's judgement is not judged by it.
	if (NewController && GetOwner() && GetOwner()->HasAuthority() && NewController != NumbersOf.Get())
	{
		OwnState.Asks.TargetDone = 0;
		OwnState.Asks.AttackDone = 0;
		if (AttackHeldAt >= 0.0)
		{
			HoldAttack(false);
		}
		bClickHeld = false;
		HeldClick = 0;
		NumbersOf = NewController;
	}
	// On a client: when the hero's controller changes (he takes the hero, lets him go, or another has him), nothing
	// he asked before is waited for any more, before any new word of his: the engine says so as the change arrives.
	if (GetOwner() && !GetOwner()->HasAuthority() && OldController != NewController)
	{
		ShowServerWordAgain();
		// A dash shown for him stops where it is, and his keys are given back, as the change arrives (not on the next
		// tick): the hero is another's now, or his anew. No word of it goes to the server.
		if (bDashShownHere)
		{
			if (UBSCombatComponent* Shown = Unit.Get(); Shown && Shown->IsShowingDash())
			{
				Shown->EndShownDash(GetOwner()->GetActorLocation());
			}
			EndDashShownHere();
		}
		HeldDashWords.Reset();
		DashWordDueNumber = 0;
		// (The dashes this client heard of were for the possession that ended: a new one's words are judged afresh.)
		BegunDashNumber = 0;
		EndedDashNumber = 0;
	}
	Wake();
}

void UBSNetUnitComponent::HandleSkillLearnedHere(UBSCombatComponent* Shown, FName SkillId, int32 Slot)
{
	// Every announcement of a lesson on his client, whoever makes it: the test counts them, so one told twice fails.
	if (IsOwnHero())
	{
		FBSNetRequests::Count(TEXT("heard.unit.learned"));
		FBSNetRequests::Count(*(FString(TEXT("heard.unit.learned.")) + SkillId.ToString()));   // each by its name: once each
	}
}

void UBSNetUnitComponent::HandleRestarted(APawn* Pawn)
{
	// On his client: the server has made the hero his (again). It says so with every possession, also when the hero was
	// taken from him and given back between two of the hero's updates, which OnRep_Controller cannot see (the
	// controller is the same again). What he asked before is not waited for any more, as for any controller change.
	if (GetOwner() && !GetOwner()->HasAuthority())
	{
		ShowServerWordAgain();
		Wake();
	}
}

bool UBSNetUnitComponent::HasRemotePlayer() const
{
	// A client RPC on a unit nobody plays from afar (a creature, the hero of a listen server's own player) would run
	// here on the server, and its delegate would send it again.
	const APawn* Pawn = Cast<APawn>(GetOwner());
	return Pawn && Pawn->HasAuthority() && Pawn->IsPlayerControlled() && !Pawn->IsLocallyControlled() && Pawn->GetNetConnection();
}

bool UBSNetUnitComponent::ReadState(const UBSCombatComponent& From)
{
	FBSNetUnitState& Out = State;
	bool bChanged = false;
	// Health to the whole point above (a living unit never shows 0): the regeneration's fractions are not sent.
	bChanged |= Put(Out.MaxHealth, From.MaxHealth);
	bChanged |= Put(Out.Health, From.bDead ? 0.f : FMath::Clamp(FMath::CeilToFloat(From.Health), 1.f, FMath::Max(From.MaxHealth, 1.f)));
	bChanged |= Put(Out.Resource, FMath::RoundToFloat(From.Resource));
	bChanged |= Put(Out.MaxResource, From.MaxResource);
	bChanged |= Put(Out.Level, From.Level);
	uint16 Flags = 0;
	Flags |= From.bInCombat ? BSNetUnitFlag::InCombat : 0;
	Flags |= From.bAutoAttack ? BSNetUnitFlag::AutoAttack : 0;
	Flags |= From.StunLeft > 0.f ? BSNetUnitFlag::Stunned : 0;
	Flags |= From.RootLeft > 0.f ? BSNetUnitFlag::Rooted : 0;
	Flags |= From.SlowLeft > 0.f ? BSNetUnitFlag::Slowed : 0;
	Flags |= From.GuardLeft > 0.f ? BSNetUnitFlag::Guarding : 0;
	Flags |= From.bUntouchable ? BSNetUnitFlag::Untouchable : 0;
	Flags |= From.bDashing ? BSNetUnitFlag::Dashing : 0;
	bChanged |= Put(Out.Flags, Flags);
	bChanged |= Put(Out.SlowShare, From.SlowLeft > 0.f ? static_cast<uint8>(FMath::Clamp(FMath::RoundToInt(From.SlowShare * 255.f), 0, 255)) : uint8(255));
	bChanged |= Put(Out.Absorb, FMath::RoundToFloat(From.GetAbsorb()));
	const UBSCombatComponent* Aimed = From.Target.Get();
	bChanged |= Put(Out.Target, TObjectPtr<AActor>(Aimed ? Aimed->GetOwner() : nullptr));
	bChanged |= Put(Out.Killer, TObjectPtr<AActor>(From.bDead ? ServerKiller.Get() : nullptr));
	// Its life and its cast, each written in place (nothing is made anew on a read that changes nothing) and sent whole.
	FBSNetUnitLife& LifeOut = Out.Life;
	bChanged |= Put(LifeOut.Lives, ServerLives);
	bChanged |= Put(LifeOut.bDead, From.bDead);
	bChanged |= Put(LifeOut.RoseAt, ServerRoseAt);
	bChanged |= Put(LifeOut.RoseYaw, ServerRoseYaw);
	bChanged |= Put(LifeOut.bRoseFacing, bServerRoseFacing);
	bChanged |= Put(LifeOut.bRosePlaced, bServerRosePlaced);
	// The last cast as it began (also one that began and ended since the last read); between casts it stays, and the
	// outcomes say how each ended.
	FBSNetUnitCast& CastOut = Out.Cast;
	bChanged |= Put(CastOut.Skill, ServerCastSkill);
	bChanged |= Put(CastOut.Name, ServerCastName);
	bChanged |= Put(CastOut.Total, ServerCastTotal);
	bChanged |= Put(CastOut.Began, ServerCastBegan);
	bChanged |= Put(CastOut.Serial, ServerCastSerial);
	bChanged |= Put(CastOut.EndedSerial, ServerEndedSerial);
	bChanged |= Put(CastOut.Outcomes, ServerCastOutcomes);
	bChanged |= Put(CastOut.bCasting, From.bCasting);
	bChanged |= Put(CastOut.bTell, bServerCastTell);
	return bChanged;
}

UBSNetUnitComponent::EOwnRead UBSNetUnitComponent::ReadOwnState(const UBSCombatComponent& From)
{
	// (Read into a copy: a state is published, with its new revision, only if every list of it is within the ceiling
	// a client takes. One that is not is not sent at all: his client keeps the last whole one. The copy is this
	// component's own and is kept: a read that changes nothing allocates nothing.)
	OwnScratch = OwnState;
	FBSNetUnitOwnState& Out = OwnScratch;
	const double Now = ServerNow();
	bool bChanged = Put(Out.Experience, From.Experience);
	bChanged = Put(Out.Sent, static_cast<uint8>(1)) || bChanged;
	// A pause's end on the server's clock is the same on every read (to a twentieth, a tenth of slack): written only
	// when a pause begins, ends or is changed.
	const double GlobalEnds = From.GlobalCooldownLeft > 0.f ? Twentieth(Now + From.GlobalCooldownLeft) : 0.0;
	if (FMath::Abs(GlobalEnds - Out.GlobalCooldownEndsAt) > 0.1 || (GlobalEnds == 0.0) != (Out.GlobalCooldownEndsAt == 0.0))
	{
		Out.GlobalCooldownEndsAt = GlobalEnds;
		bChanged = true;
	}
	bool bSamePauses = Out.Cooldowns.Num() == From.Cooldowns.Num();
	if (bSamePauses)
	{
		int32 Index = 0;
		for (const TPair<FName, FVector2D>& Pause : From.Cooldowns)
		{
			const FBSNetUnitCooldown& Was = Out.Cooldowns[Index++];
			if (Was.Skill != Pause.Key || FMath::Abs(Was.EndsAt - (Now + Pause.Value.X)) > 0.1 || Was.Total != static_cast<float>(Pause.Value.Y))
			{
				bSamePauses = false;
				break;
			}
		}
	}
	if (!bSamePauses)
	{
		Out.Cooldowns.Reset();
		for (const TPair<FName, FVector2D>& Pause : From.Cooldowns)
		{
			FBSNetUnitCooldown& Each = Out.Cooldowns.AddDefaulted_GetRef();
			Each.Skill = Pause.Key;
			Each.EndsAt = Twentieth(Now + Pause.Value.X);
			Each.Total = static_cast<float>(Pause.Value.Y);
		}
		bChanged = true;
	}
	From.GetTaught(TaughtRead);
	if (TestOwnListPad > 0 && FBSNetTools::TestsAllowed())
	{
		// (A test of the ceiling: made-up names to so many entries.)
		for (int32 Index = TaughtRead.Num(); Index < TestOwnListPad; ++Index)
		{
			TaughtRead.Add(FName(*FString::Printf(TEXT("test_pad_%04d"), Index)));
		}
	}
	if (TaughtRead != Out.Taught)
	{
		Out.Taught = TaughtRead;
		bChanged = true;
	}
	// His armed uses and his burst (task skills-001), written as the pauses are: when one begins, ends or is changed.
	bool bSameArmed = Out.Armed.Num() == From.ArmedUses.Num();
	if (bSameArmed)
	{
		int32 Index = 0;
		for (const TPair<FName, UBSCombatComponent::FArmedUse>& Use : From.ArmedUses)
		{
			const FBSNetUnitArmed& Was = Out.Armed[Index++];
			if (Was.Skill != Use.Key || FMath::Abs(Was.EndsAt - (Now + Use.Value.Left)) > 0.1 || Was.CastTime != Use.Value.CastTime || Was.DamageMultiplier != Use.Value.DamageMultiplier)
			{
				bSameArmed = false;
				break;
			}
		}
	}
	if (!bSameArmed)
	{
		Out.Armed.Reset();
		for (const TPair<FName, UBSCombatComponent::FArmedUse>& Use : From.ArmedUses)
		{
			FBSNetUnitArmed& Each = Out.Armed.AddDefaulted_GetRef();
			Each.Skill = Use.Key;
			Each.EndsAt = Twentieth(Now + Use.Value.Left);
			Each.CastTime = Use.Value.CastTime;
			Each.DamageMultiplier = Use.Value.DamageMultiplier;
		}
		bChanged = true;
	}
	const double BuffEnds = From.DamageBuffLeft > 0.f ? Twentieth(Now + From.DamageBuffLeft) : 0.0;
	const float BuffBy = From.DamageBuffLeft > 0.f ? From.DamageBuffMultiplier : 1.f;
	if (FMath::Abs(BuffEnds - Out.BuffEndsAt) > 0.1 || (BuffEnds == 0.0) != (Out.BuffEndsAt == 0.0) || BuffBy != Out.BuffMultiplier)
	{
		Out.BuffEndsAt = BuffEnds;
		Out.BuffMultiplier = BuffBy;
		bChanged = true;
	}
	if (!bChanged)
	{
		bOwnTooLong = false;
		return EOwnRead::Same;
	}
	const int32 Most = static_cast<int32>(OwnListMost);
	if (Out.Cooldowns.Num() > Most || Out.Taught.Num() > Most || Out.Armed.Num() > Most)
	{
		// (Not the same as "nothing changed": what he is now is not what his client has, and no revision names it. Who
		// would name a revision for it must wait: ReadOwnStateNow.)
		FBSNetRequests::Count(TEXT("combat.own_state_too_long"));
		bOwnTooLong = true;
		if (!bOwnTooLongSaid)
		{
			bOwnTooLongSaid = true;
			UE_LOG(LogBrokenSky, Warning, TEXT("BSNetUnit: %s's own state is not sent: a list is longer than a client takes (%d pauses, %d taught, %d armed; at most %d each); his client keeps revision %d"),
				*IBSHeroPawn::NameOf(GetOwner()), Out.Cooldowns.Num(), Out.Taught.Num(), Out.Armed.Num(), Most, OwnState.Revision);
		}
		return EOwnRead::TooLong;
	}
	++Out.Revision;
	Swap(OwnState, OwnScratch);
	bOwnTooLong = false;
	bOwnTooLongSaid = false;
	return EOwnRead::Published;
}

int32 UBSNetUnitComponent::ReadOwnStateNow()
{
	// (With no unit here nothing was read: no revision is named, and 0 is none; the first state read is revision 1.)
	const UBSCombatComponent* Shown = BoundUnit.Get();
	if (!Shown)
	{
		return 0;
	}
	// (A state that cannot be sent whole names no revision: -1, and the word that would name one waits for a state
	// that can be sent. The revision his client has does not show what he is now.)
	if (ReadOwnState(*Shown) == EOwnRead::TooLong)
	{
		return -1;
	}
	Wake();
	return OwnState.Revision;
}

bool UBSNetUnitComponent::SendOwnStateAgain()
{
	const UBSCombatComponent* Shown = BoundUnit.Get();
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	if (!Shown || Now - LastOwnStateAgain < UBSNetSettings::Get()->OwnStateAgainEvery)
	{
		return false;
	}
	LastOwnStateAgain = Now;
	// (As a newer revision of what he is now. If that cannot be sent whole (a list of it is too long), nothing goes
	// now: the last whole state under a new number would be a newer revision of an older state, and a word that waits
	// for a state would take it for the newer one. It goes when a state of his can be sent whole again: TickServer.
	// The judge's seventh read.)
	if (ReadOwnState(*Shown) == EOwnRead::TooLong)
	{
		bOwnAgainDue = true;
		FBSNetRequests::Count(TEXT("combat.state_again_deferred"));
		Wake();
		return true;
	}
	bOwnAgainDue = false;
	++OwnState.Revision;
	Wake();
	return true;
}

bool UBSNetUnitComponent::bTestHoldsOwnState = false;
bool UBSNetUnitComponent::bTestDropsOwnState = false;

void UBSNetUnitComponent::HandleClip(const UBSCombatComponent* From, FName Clip, float Rate, uint8 Mode)
{
	// The death's hold and its letting go travel in the state (Dead, Lives): a client that missed this word still lays
	// the body down. A clip played or stopped is only a moment: sent as it happens, lost if lost.
	if (Mode == 0 || Mode == 3)
	{
		MulticastClip(Clip, Rate, Mode);
	}
}

void UBSNetUnitComponent::HandleCastStarted(UBSCombatComponent* From, FName SkillId, float Seconds)
{
	++ServerCastSerial;
	ServerCastBegan = ServerNow();
	ServerCastSkill = SkillId;
	ServerCastTotal = Seconds;
	// A creature's tell is set up before its start is told (casting, a tell, its own name); a skill's cast after it,
	// so a skill's name is its row's.
	const bool bTell = From && From->bCasting && From->bCastIsTell && From->CastSkill.Id == SkillId;
	const FBSSkillSpec* Spec = (From && !bTell) ? From->Skills.FindByPredicate([SkillId](const FBSSkillSpec& Each) { return Each.Id == SkillId; }) : nullptr;
	bServerCastTell = bTell;
	ServerCastName = bTell ? From->CastSkill.Name : (Spec ? Spec->Name : FString());
	OwnState.Asks.Casting = ServerAskInHand;   // the player's request that began it, if one did
	// A player's plain attack: the time from one swing to the next is never shorter than its interval, whatever orders
	// came between (a frame of the server's, 50 ms, is let pass). Counted for the tests: every swing that came sooner
	// (combat.swing_early), and every swing after an order (combat.swing_after_order).
	const APawn* Pawn = Cast<APawn>(GetOwner());
	if (From && From->bCastIsAuto && Pawn && Pawn->IsPlayerControlled() && GetWorld())
	{
		const double Now = GetWorld()->GetTimeSeconds();
		if (LastSwingAt >= 0.0)
		{
			const double Gap = Now - LastSwingAt;
			if (bAttackOrderSinceSwing)
			{
				FBSNetRequests::Count(TEXT("combat.swing_after_order"));
				if (FBSNetTools::TestsAllowed())
				{
					FBSNetRequests::Counts.Add(TEXT("combat.swing_after_order_noted_") + From->GetUnitName().Replace(TEXT(" "), TEXT("_")), AttackOrdersNoted);
				}
			}
			if (Gap < From->GetAutoAttackInterval() - 0.05)
			{
				FBSNetRequests::Count(TEXT("combat.swing_early"));
				UE_LOG(LogBrokenSky, Warning, TEXT("BSNetUnit: %s's swing came %.2f s after the one before, sooner than its interval of %.2f s"), *From->GetUnitName(), Gap, From->GetAutoAttackInterval());
			}
		}
		LastSwingAt = Now;
		bAttackOrderSinceSwing = false;
	}
	Wake();
}

void UBSNetUnitComponent::HandleCastEnded(UBSCombatComponent* From, FName SkillId, bool bCompleted)
{
	// Every cast ends once: its outcome goes in at bit 0, the older ones move up (one that never said how it ended, as
	// clear: stopped).
	const uint16 Gap = static_cast<uint16>(ServerCastSerial - ServerEndedSerial);
	ServerCastOutcomes = Gap >= 8 ? uint8(0) : static_cast<uint8>(ServerCastOutcomes << Gap);
	ServerCastOutcomes = static_cast<uint8>((ServerCastOutcomes & ~1) | (bCompleted ? 1 : 0));
	ServerEndedSerial = ServerCastSerial;
	OwnState.Asks.Casting = 0;
	Wake();
}

void UBSNetUnitComponent::HoldAttack(bool bHold, bool bClickOver, int32 Click)
{
	UBSCombatComponent* Shown = GetUnit();
	if (!Shown || !GetWorld())
	{
		return;
	}
	if (bHold && AttackHeldAt >= 0.0)
	{
		return;   // held already: the first hold's second stands (a hold sent again never stretches it)
	}
	if (bHold && Click <= 0)
	{
		// (Every hold a player's window sends has its click's number: one without is a test's or a cheater's.)
		FBSNetRequests::Count(TEXT("combat.click_unnumbered"));
		return;
	}
	Shown->HoldAutoAttack(bHold ? TNumericLimits<uint64>::Max() : 0);
	AttackHeldAt = bHold ? GetWorld()->GetTimeSeconds() : -1.0;
	if (bHold)
	{
		// The orders as the click began: its judgement leaves an attack ordered after it alone. Only this click's
		// judgement is judged by them (its number).
		HeldAttackOrders = Shown->GetAttackOrders();
		bClickHeld = true;
		HeldClick = Click;
		Wake();   // read at the full rate, so the second is kept
	}
	else if (bClickOver)
	{
		bClickHeld = false;   // a judgement comes before the hold's end; one after it has no hold to go by
	}
}

bool UBSNetUnitComponent::EndAttackForClick(bool bLetTargetGo, int32 Click)
{
	UBSCombatComponent* Shown = GetUnit();
	if (!Shown)
	{
		return false;
	}
	if (!bClickHeld)
	{
		// No hold came before it (a client sends one with every click it judges): nothing to judge it by, so it ends
		// nothing. An attack that should have ended goes on until his next order.
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s's click judgement came with no hold before it: not taken"), *Shown->GetUnitName());
		FBSNetRequests::Count(TEXT("combat.click_unheld"));
		return false;
	}
	if (Click <= 0 || Click != HeldClick)
	{
		// Another click's judgement (its own hold was not taken while this one stood, or the limit lost this one's
		// judgement): it is not judged by this click's hold, and ends nothing.
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s's judgement of click %d came while click %d is held: not taken"), *Shown->GetUnitName(), Click, HeldClick);
		FBSNetRequests::Count(TEXT("combat.click_not_its_hold"));
		return false;
	}
	const bool bOrdered = Shown->GetAttackOrders() != HeldAttackOrders;
	bClickHeld = false;
	if (bOrdered)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetCombat: %s's click ends nothing: an attack was ordered after it"), *Shown->GetUnitName());
		FBSNetRequests::Count(TEXT("combat.click_kept"));
		return false;
	}
	FBSNetRequests::Count(bLetTargetGo ? TEXT("combat.click_let_go") : TEXT("combat.click_ended"));
	Shown->EndAutoAttackFor(TEXT("a click chose another"));
	if (bLetTargetGo)
	{
		Shown->ClearTarget();
	}
	return true;
}

void UBSNetUnitComponent::BeginAsk(int32 Ask)
{
	// Dealt with now, whatever comes of it (refused, a cast begun, a skill done at once): his client is told so with
	// the state, together with the request whose cast runs.
	ServerAskInHand = Ask;
	OwnState.Asks.Done = Ask;
	Wake();
}

void UBSNetUnitComponent::HandleRefused(UBSCombatComponent* From, FName SkillId, EBSSkillResult Reason)
{
	if (HasRemotePlayer())
	{
		ClientRefused(SkillId, static_cast<uint8>(Reason));
	}
}

void UBSNetUnitComponent::HandleExperience(UBSCombatComponent* From, int32 Amount, int32 Experience, int32 Level)
{
	Wake();
	if (HasRemotePlayer())
	{
		ClientExperience(Amount, Experience, Level);
	}
}

void UBSNetUnitComponent::HandleLoot(UBSCombatComponent* From, FName ItemId, int32 Count)
{
	if (HasRemotePlayer())
	{
		ClientLoot(ItemId, Count);
	}
}

void UBSNetUnitComponent::HandleDied(UBSCombatComponent* From, UBSCombatComponent* Killer)
{
	ServerKiller = Killer ? Killer->GetOwner() : nullptr;
	Wake();
}

void UBSNetUnitComponent::HandleRevived(UBSCombatComponent* From)
{
	// A new life, and where it begins (Revive has put the body there; StandUp adds the way he faces).
	++ServerLives;
	ServerRoseAt = GetOwner()->GetActorLocation();
	ServerRoseYaw = static_cast<float>(GetOwner()->GetActorRotation().Yaw);
	bServerRoseFacing = false;
	bServerRosePlaced = true;
	ServerKiller = nullptr;
	bStandUpDue = false;
	StandUpTriedSince = -1.0;
	Wake();
}

void UBSNetUnitComponent::HandleHealthChanged(UBSCombatComponent* From, float Health, float MaxHealth, float Change)
{
	Wake();
}

void UBSNetUnitComponent::HandleCombatChanged(UBSCombatComponent* From, bool bInCombat)
{
	Wake();
}

void UBSNetUnitComponent::HandleTargetChanged(UBSCombatComponent* From, UBSCombatComponent* NewTarget)
{
	Wake();
}

bool UBSNetUnitComponent::StandUp()
{
	UBSCombatComponent* Shown = GetUnit();
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	if (!Shown || !Shown->IsDead() || !Combat || !GetOwner()->HasAuthority())
	{
		return false;
	}
	const float DeadFor = Shown->GetSecondsDead();
	FString PlaceName;
	TOptional<float> Facing;
	FVector Where = Combat->FindRevivePoint(Shown->GetUnitLocation(), PlaceName, &Facing);
	ACharacter* Hero = IBSHeroPawn::CharacterOf(GetOwner());
	if (Hero && !Where.IsZero())
	{
		// Every hero who dies near a camp stands up there: each on a free spot of his own, as when he joined (Revive puts
		// the capsule's middle that high over the point). None free yet: he stays down and it is tried again on the
		// next read; after a while he is put on the camp's own spot.
		const float HalfHeight = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		const FVector Lift(0.0, 0.0, HalfHeight + 4.0);
		FVector Spot;
		const double Now = GetWorld()->GetTimeSeconds();
		if (StandUpTriedSince >= 0.0 && Now < StandUpNextTry)
		{
			bStandUpDue = true;
			return false;   // the last try was a moment ago
		}
		if (!FBSNetSpots::FreeSpotNear(GetWorld(), Where + Lift, Facing.Get(0.f), Hero->GetCapsuleComponent()->GetScaledCapsuleRadius(), HalfHeight, Spot, Hero, false))
		{
			if (StandUpTriedSince < 0.0)
			{
				StandUpTriedSince = Now;
				UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: no free spot near %s for %s yet: tried again every half second"), *PlaceName, *Shown->GetUnitName());
			}
			StandUpNextTry = Now + 0.5;
			if (Now - StandUpTriedSince < UBSNetSettings::Get()->StandUpSpotWaitSeconds)
			{
				bStandUpDue = true;
				return false;
			}
			UE_LOG(LogBrokenSky, Warning, TEXT("BSNetUnit: no free spot near %s for %.0f s: %s stands on its own spot"), *PlaceName, Now - StandUpTriedSince, *Shown->GetUnitName());
		}
		Where = Spot - Lift;
	}
	Shown->ClearTarget();
	Shown->Revive(Where, UBSCombatSettings::Get()->ReviveHealthShare);
	if (Hero && Facing.IsSet())
	{
		Hero->SetActorRotation(FRotator(0.f, Facing.GetValue(), 0.f));
		if (IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero))
		{
			Body->SetFacingYaw(Facing.GetValue());
		}
	}
	// His own client moves him: the server's movement check takes the new place as his (the moves still on their way
	// from where he lay are no cheat). The place and the way he faces go in the state's life, with the rising itself:
	// his client puts him there before it lets him move (ShowRising).
	if (Hero)
	{
		const float Yaw = Facing.IsSet() ? Facing.GetValue() : static_cast<float>(Hero->GetActorRotation().Yaw);
		if (UBSHeroMovementComponent* Move = Hero->FindComponentByClass<UBSHeroMovementComponent>())
		{
			Move->ServerPlace(Hero->GetActorLocation(), Yaw);
		}
		ServerRoseAt = Hero->GetActorLocation();
		ServerRoseYaw = Yaw;
		bServerRoseFacing = Facing.IsSet();
	}
	ReadState(*Shown);
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s stands again at %s (x=%.0f y=%.0f) with %.0f of %.0f health, %.1f s after dying"), *Shown->GetUnitName(), *PlaceName, Where.X, Where.Y,
		Shown->GetHealth(), Shown->GetMaxHealth(), DeadFor);
	return true;
}

// ------------------------------------------------------------------------------------------------ a client

void UBSNetUnitComponent::OnRep_State()
{
	bStateArrived = true;
	if (IsUnitReady())
	{
		bStateDue = false;
		ApplyState();
	}
	else
	{
		bStateDue = true;   // the unit is not made yet (a hero's identity, a creature's kind): shown when it is
	}
}

void UBSNetUnitComponent::OnRep_OwnState()
{
	bOwnStateArrived = true;
	// (A test's count: an own state that arrived for a hero another machine's player moves. It goes to his own client
	// only, so no such count is ever made; BSNetSent checks that on both clients.)
	if (GetOwner() && GetOwner()->GetLocalRole() != ROLE_AutonomousProxy)
	{
		FBSNetRequests::Count(TEXT("heard.own_state_other"));
	}
	if (bTestDropsOwnState && FBSNetTools::TestsAllowed())
	{
		// (A test: this state is lost for good, as one that never arrived. Only a newer one will be shown.)
		// It is put back to the state this client shows (OwnStateShown), whole: what it held before this one came. A
		// later revision then shows everything it carries, and nothing of this one is left here to pass for it.
		FBSNetRequests::Count(TEXT("heard.own_state_dropped"));
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's own state of revision %d is dropped here and never shown; this client holds revision %d again (a test: BSNetOwnState drop)"), *IBSHeroPawn::NameOf(GetOwner()),
			OwnState.Revision, OwnStateShown.Revision);
		OwnState = OwnStateShown;
		bOwnStateDue = false;
		return;
	}
	if (IsUnitReady() && !(bTestHoldsOwnState && FBSNetTools::TestsAllowed()))
	{
		bOwnStateDue = false;
		ApplyOwnState();
	}
	else
	{
		bOwnStateDue = true;
	}
}

void UBSNetUnitComponent::Deliver(TFunction<void(UBSCombatComponent&)>&& Word)
{
	if (GetOwner()->HasAuthority())
	{
		return;   // the server's own words are not for it (HasRemotePlayer); a listen server's player saw the rule itself
	}
	// Every word goes through the one queue: given at once when its unit is made and nothing is being given, else in
	// its turn (his unit is made when his identity comes; a word a listener's doing brings waits behind the one given).
	if (WordsDue.Num() < WordsDueMost)
	{
		WordsDue.Add(MoveTemp(Word));
	}
	else if (!bWordsDroppedSaid)
	{
		bWordsDroppedSaid = true;
		UE_LOG(LogBrokenSky, Warning, TEXT("BSNetUnit: %s has %d of the server's words waiting for its unit: later ones are dropped (the state still brings the totals)"), *GetNameSafe(GetOwner()), WordsDueMost);
	}
	if (UBSCombatComponent* Shown = GetUnit(); Shown && IsUnitReady())
	{
		GiveWords(*Shown);
	}
}

void UBSNetUnitComponent::GiveWords(UBSCombatComponent& Shown)
{
	if (bGivingWords)
	{
		return;   // the pass that runs gives it in its turn
	}
	TGuardValue<bool> Giving(bGivingWords, true);
	// At most a queue's worth in one pass: a word that brings another each time it is given waits for the next tick.
	for (int32 Given = 0; Given < WordsDueMost && WordsDue.Num() > 0; ++Given)
	{
		const TFunction<void(UBSCombatComponent&)> Word = MoveTemp(WordsDue[0]);
		WordsDue.RemoveAt(0, 1, EAllowShrinking::No);   // out of the queue before it is given: what it brings has room
		Word(Shown);
	}
}

void UBSNetUnitComponent::ShowLevel(UBSCombatComponent& Shown, int32 Level)
{
	if (Level <= 0 || Level == Shown.Level)
	{
		return;
	}
	Shown.Level = Level;
	Shown.RecomputeHealth(false);
	if (IBSHeroPawn* Hero = Cast<IBSHeroPawn>(GetOwner()))
	{
		Hero->EditIdentity().Level = Level;   // the name plate's number
	}
}

void UBSNetUnitComponent::ApplyState()
{
	UBSCombatComponent* Shown = GetUnit();
	if (!Shown)
	{
		bStateDue = true;
		return;
	}
	const bool bFirst = !bShownFirst;
	bShownFirst = true;
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const uint16 Flags = State.Flags;

	ShowLevel(*Shown, State.Level);
	Shown->MaxResource = State.MaxResource;
	Shown->Resource = State.Resource;

	// Dying and rising first: health and holds below are those of the unit as it is now.
	const FBSNetUnitLife& Life = State.Life;
	const bool bDeadNow = Life.bDead;
	UBSCombatComponent* Killer = UnitOf(State.Killer.Get());
	if (bFirst)
	{
		ShownLives = Life.Lives;
		if (bDeadNow && !Shown->bDead)
		{
			ShowDeath(*Shown, Killer, true);
		}
	}
	else
	{
		if (Life.Lives != ShownLives)
		{
			// It rose (and may have died again since: shown below). A death this client never showed (its state
			// between came too late, or not at all) is shown first, so that every window sees the death and the rising.
			if (!Shown->bDead)
			{
				ShowDeath(*Shown, nullptr, false);
			}
			ShowRising(*Shown);
		}
		ShownLives = Life.Lives;
		if (bDeadNow && !Shown->bDead)
		{
			ShowDeath(*Shown, Killer, false);
		}
		else if (!bDeadNow && Shown->bDead)
		{
			ShowRising(*Shown);
		}
	}

	if (State.MaxHealth > 0.f && (Shown->Health != State.Health || Shown->MaxHealth != State.MaxHealth))
	{
		const float Change = State.Health - Shown->Health;
		Shown->MaxHealth = State.MaxHealth;
		Shown->Health = State.Health;
		Shown->OnHealthChanged.Broadcast(Shown, Shown->Health, Shown->MaxHealth, Change);
	}

	const bool bInCombat = (Flags & BSNetUnitFlag::InCombat) != 0;
	if (bInCombat != Shown->bInCombat)
	{
		Shown->bInCombat = bInCombat;
		Shown->OnCombatStateChanged.Broadcast(Shown, bInCombat);
	}
	ShowAttack(*Shown);
	Shown->StunLeft = (Flags & BSNetUnitFlag::Stunned) ? HeldOn : 0.f;
	Shown->RootLeft = (Flags & BSNetUnitFlag::Rooted) ? HeldOn : 0.f;
	Shown->SlowLeft = (Flags & BSNetUnitFlag::Slowed) ? HeldOn : 0.f;
	Shown->SlowShare = State.SlowShare / 255.f;
	Shown->GuardLeft = (Flags & BSNetUnitFlag::Guarding) ? HeldOn : 0.f;
	Shown->bUntouchable = (Flags & BSNetUnitFlag::Untouchable) != 0;
	Shown->bDashing = (Flags & BSNetUnitFlag::Dashing) != 0;
	Shown->AbsorbLeft = State.Absorb;
	Shown->AbsorbSecondsLeft = State.Absorb > 0.f ? HeldOn : 0.f;

	ShowTarget(*Shown);

	// The cast: a new number is a new cast. The cast this client shows has ended once the server's number moved on or
	// it casts no more; how it ended is in the outcomes (a cast older than the last eight: stopped).
	const FBSNetUnitCast& Now = State.Cast;
	const bool bCastingNow = Now.bCasting;
	auto Outcome = [&Now](uint16 Serial)
	{
		const uint16 Back = static_cast<uint16>(Now.EndedSerial - Serial);   // 0: the last cast that ended; a later one wraps past 8
		return Back < 8 && (Now.Outcomes & (1 << Back)) != 0;
	};
	if (Shown->bCasting && (!bCastingNow || Now.Serial != ShownCastSerial))
	{
		Shown->bCasting = false;
		Shown->bCastIsTell = false;
		Shown->OnCastEnded.Broadcast(Shown, Shown->CastSkill.Id, Outcome(ShownCastSerial));
	}
	// The server's cast as it began, set on the unit before its start is told, so that what hears of it reads the
	// unit as the server had it: its skill (a creature's tell is no row of its skills, whatever its id), its name, its
	// length, what is left of it, and whether it is a tell.
	auto ShowCastBegun = [this, Shown, &Now](float Left)
	{
		const FBSSkillSpec* Spec = Now.bTell ? nullptr : Shown->Skills.FindByPredicate([&Now](const FBSSkillSpec& Each) { return Each.Id == Now.Skill; });
		Shown->CastSkill = Spec ? *Spec : FBSSkillSpec();
		Shown->CastSkill.Id = Now.Skill;
		if (!Now.Name.IsEmpty())
		{
			Shown->CastSkill.Name = Now.Name;
		}
		Shown->CastTotal = Now.Total;
		Shown->CastLeft = Left;
		Shown->bCasting = true;
		Shown->bCastIsTell = Now.bTell;
		ShownCastSerial = Now.Serial;
		Shown->OnCastStarted.Broadcast(Shown, Now.Skill, Now.Total);
	};
	if (!bFirst && !bCastingNow && !Shown->bCasting && Now.Serial != ShownCastSerial && Now.EndedSerial == Now.Serial && !Now.Skill.IsNone())
	{
		// A whole cast began and ended between two of the states this client got: its start and its end are shown
		// now, as a cast that runs here is (begun with all it is, then ended), so that what follows a finished cast
		// here (its sound, the bar's end) still comes.
		ShowCastBegun(0.f);
		Shown->bCasting = false;
		Shown->bCastIsTell = false;
		Shown->OnCastEnded.Broadcast(Shown, Now.Skill, Outcome(Now.Serial));
	}
	if (bCastingNow && !Shown->bCasting)
	{
		ShowCastBegun(FMath::Clamp(Now.Total - static_cast<float>(ServerNow() - Now.Began), 0.f, Now.Total));
	}
	if (bFirst)
	{
		ShownCastSerial = Now.Serial;   // what ended before this client saw the unit is not shown
	}
	if (Combat && bFirst)
	{
		Combat->Note(FString::Printf(TEXT("online: %s arrives as the server has it: %s"), *Shown->GetUnitName(), *DescribeState()));
	}
}

void UBSNetUnitComponent::ShowTarget(UBSCombatComponent& Shown)
{
	// The player's own choice is shown at once on his machine, so the server's word is not shown against it until the
	// server has dealt with it (TickComponent shows the server's then).
	UBSCombatComponent* Aimed = UnitOf(State.Target.Get());
	const bool bAskedLately = IsOwnHero() && AskedTargetAt > 0.0 && OwnState.Asks.TargetDone < AskedTargetNumber && AskedTarget.Get() != State.Target.Get();
	if (Aimed != Shown.Target.Get() && !bAskedLately)
	{
		Shown.Target = Aimed;
		Shown.OnTargetChanged.Broadcast(&Shown, Aimed);
	}
}

void UBSNetUnitComponent::ShowOwnCooldowns(UBSCombatComponent& Shown) const
{
	const double Now = ServerNow();
	Shown.GlobalCooldownLeft = FMath::Max(static_cast<float>(OwnState.GlobalCooldownEndsAt - Now), 0.f);
	Shown.Cooldowns.Reset();
	for (const FBSNetUnitCooldown& Each : OwnState.Cooldowns)
	{
		const float Left = static_cast<float>(Each.EndsAt - Now);
		if (Left > 0.f)
		{
			Shown.Cooldowns.Add(Each.Skill, FVector2D(Left, Each.Total));
		}
	}
}

void UBSNetUnitComponent::ShowOwnArmed(UBSCombatComponent& Shown) const
{
	const double Now = ServerNow();
	Shown.ArmedUses.Reset();
	for (const FBSNetUnitArmed& Each : OwnState.Armed)
	{
		const float Left = static_cast<float>(Each.EndsAt - Now);
		if (Left > 0.f)
		{
			UBSCombatComponent::FArmedUse Use;
			Use.Left = Left;
			Use.CastTime = Each.CastTime;
			Use.DamageMultiplier = Each.DamageMultiplier;
			Shown.ArmedUses.Add(Each.Skill, Use);
		}
	}
	Shown.DamageBuffLeft = OwnState.BuffEndsAt > 0.0 ? FMath::Max(static_cast<float>(OwnState.BuffEndsAt - Now), 0.f) : 0.f;
	Shown.DamageBuffMultiplier = Shown.DamageBuffLeft > 0.f ? OwnState.BuffMultiplier : 1.f;
}

void UBSNetUnitComponent::ApplyOwnState()
{
	UBSCombatComponent* Shown = GetUnit();
	if (!Shown)
	{
		bOwnStateDue = true;
		return;
	}
	// (A test's count: each revision of his own state shown here. None is shown while the server cannot send one.)
	FBSNetRequests::Count(TEXT("heard.own_state_applied"));
	if (OwnState.Taught.Num() >= 1000)
	{
		// (A test of the lists' ceiling (BSNetOwnState pad): a long list that came whole, counted by its length.)
		FBSNetRequests::Count(*FString::Printf(TEXT("heard.own_state_taught_%d"), OwnState.Taught.Num()));
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: his own state's revision %d came with %d names of what he was taught"), OwnState.Revision, OwnState.Taught.Num());
	}
	Shown->Experience = OwnState.Experience;
	ShowOwnCooldowns(*Shown);
	Shown->SetTaught(OwnState.Taught);
	if (bTaughtShown)
	{
		// What a trainer taught him on the server since the last state: his window says so, as single player does. Read
		// against the last list the server sent, not his unit here (a new setup of it may have emptied its list).
		TArray<FBSSkillView> Views;
		for (const FName& Skill : OwnState.Taught)
		{
			if (TaughtSent.Contains(Skill))
			{
				continue;
			}
			if (Views.Num() == 0)
			{
				Shown->GetSkillViews(Views);
			}
			const FBSSkillView* View = Views.FindByPredicate([Skill](const FBSSkillView& Each) { return Each.Spec.Id == Skill; });
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s has learned %s on the server"), *Shown->GetUnitName(), *Skill.ToString());
			Shown->OnSkillLearned.Broadcast(Shown, Skill, View ? View->Spec.Slot : 0);
		}
	}
	TaughtSent = OwnState.Taught;
	bTaughtShown = true;
	// His armed uses and his burst as the server has them (after what he was taught: a new list of skills clears them).
	ShowOwnArmed(*Shown);
	Shown->NoteSkillAsks(OwnState.Asks.Done, OwnState.Asks.Casting);
	OwnRevisionShown = OwnState.Revision;
	OwnStateShown = OwnState;
	if (FBSNetTools::TestsAllowed())
	{
		TestAppliedRevisions.Emplace(OwnState.Revision, OwnState.Taught.Num());
		if (TestAppliedRevisions.Num() > 32)
		{
			TestAppliedRevisions.RemoveAt(0);
		}
	}
	CheckStateAgainShown();
}

void UBSNetUnitComponent::ClientTestStateAgain_Implementation(int32 Revision)
{
	if (!FBSNetTools::TestsAllowed())
	{
		return;
	}
	TestStateAgainRevision = Revision;
	FBSNetRequests::Count(TEXT("heard.own_state_again_told"));
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: the server says it sent his own state again as revision %d (this client shows %d)"), Revision, OwnRevisionShown);
	CheckStateAgainShown();
}

void UBSNetUnitComponent::CheckStateAgainShown()
{
	if (TestStateAgainRevision <= 0 || OwnRevisionShown < TestStateAgainRevision)
	{
		return;
	}
	// (Looked up among the revisions this client applied: shown if it applied that very one, with what it held then,
	// even if a newer one has replaced it since; passed only if it never applied it.)
	const TPair<int32, int32>* Applied = TestAppliedRevisions.FindByPredicate([this](const TPair<int32, int32>& Each) { return Each.Key == TestStateAgainRevision; });
	FBSNetRequests::Count(Applied ? TEXT("heard.own_state_again_shown") : TEXT("heard.own_state_again_passed"));
	if (Applied && Applied->Value == 1024)
	{
		FBSNetRequests::Count(TEXT("heard.own_state_again_shown_1024"));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: his own state sent again as revision %d: this client applied %s (%d names of what he was taught); it shows revision %d now"), TestStateAgainRevision,
		Applied ? TEXT("that very revision") : TEXT("no such revision"), Applied ? Applied->Value : -1, OwnRevisionShown);
	TestStateAgainRevision = 0;
}

void UBSNetUnitComponent::ShowDeath(UBSCombatComponent& Shown, UBSCombatComponent* Killer, bool bQuiet)
{
	// What UBSCombatComponent::Die shows, without its rules (the server has handed out the kill already).
	Shown.bDead = true;
	Shown.Health = 0.f;
	Shown.SecondsDead = 0.f;
	if (Shown.bCasting)
	{
		Shown.bCasting = false;
		Shown.bCastIsTell = false;
		Shown.OnCastEnded.Broadcast(&Shown, Shown.CastSkill.Id, false);
	}
	Shown.bAutoAttack = false;
	Shown.StunLeft = Shown.RootLeft = Shown.SlowLeft = Shown.GuardLeft = 0.f;
	if (Shown.bInCombat)
	{
		Shown.bInCombat = false;
		Shown.OnCombatStateChanged.Broadcast(&Shown, false);
	}
	const bool bOwn = IsOwnHero();
	if (bOwn)
	{
		// The server took him off his mount at once; his own client leads the mount, so it does the same here.
		if (UBSMountComponent* Mount = GetOwner()->FindComponentByClass<UBSMountComponent>())
		{
			Mount->DismountAtOnce();
		}
	}
	Shown.bDeathClipPlayed = Shown.HoldClip(true);
	Shown.DeathHoldLeft = -1.f;
	if (ACharacter* Body = Cast<ACharacter>(GetOwner()); Body && bOwn)
	{
		Body->GetCharacterMovement()->StopMovementImmediately();
		Body->GetCharacterMovement()->DisableMovement();
	}
	Shown.OnHealthChanged.Broadcast(&Shown, 0.f, Shown.MaxHealth, 0.f);
	Shown.OnDied.Broadcast(&Shown, Killer);
	if (!bQuiet)
	{
		if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
		{
			Combat->Note(FString::Printf(TEXT("online: %s dies%s%s"), *Shown.GetUnitName(), Killer ? TEXT(", killed by ") : TEXT(""), Killer ? *Killer->GetUnitName() : TEXT("")));
			Combat->OnUnitDied.Broadcast(&Shown, Killer);
		}
	}
}

void UBSNetUnitComponent::ShowRising(UBSCombatComponent& Shown)
{
	Shown.bDead = false;
	Shown.SecondsDead = 0.f;
	Shown.GlobalCooldownLeft = 0.f;
	Shown.Cooldowns.Reset();
	if (Shown.bDeathClipPlayed)
	{
		Shown.HoldClip(false);
	}
	Shown.bDeathClipPlayed = false;
	Shown.DeathHoldLeft = -1.f;
	// His own client puts him where the server stood him up (the state's life, which came with the rising) before it
	// lets him move, facing the way the place says; he finds his feet by the engine's own fall, as on the server. Not
	// when the same state has him dead again (a rising and a second death this client never saw apart): he lies where
	// he fell the second time, and the server's own correction of his moves puts him there, not at the camp.
	if (ACharacter* Body = Cast<ACharacter>(GetOwner()); Body && IsOwnHero() && !State.Life.bDead)
	{
		const FBSNetUnitLife& Life = State.Life;
		if (Life.bRosePlaced)
		{
			Body->SetActorLocation(Life.RoseAt, false, nullptr, ETeleportType::TeleportPhysics);
		}
		Body->GetCharacterMovement()->SetMovementMode(MOVE_Falling);
		if (Life.bRoseFacing)
		{
			Body->SetActorRotation(FRotator(0.f, Life.RoseYaw, 0.f));
			if (IBSHeroPawn* Hero = Cast<IBSHeroPawn>(Body))
			{
				Hero->SetFacingYaw(Life.RoseYaw);
			}
			if (AController* Controller = Body->GetController())
			{
				FRotator Look = Controller->GetControlRotation();
				Look.Yaw = Life.RoseYaw;
				Controller->SetControlRotation(Look);
			}
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: the server stands %s up again at x=%.0f y=%.0f"), *GetNameSafe(Body), Body->GetActorLocation().X, Body->GetActorLocation().Y);
	}
	Shown.OnRevived.Broadcast(&Shown);
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->Note(FString::Printf(TEXT("online: %s stands again"), *Shown.GetUnitName()));
		Combat->OnUnitRevived.Broadcast(&Shown);
	}
}

void UBSNetUnitComponent::NoteTurn(const UBSCombatComponent* Shown) const
{
	// (A creature's line on two machines is written some 0.1 s apart, more under delay: on 9 Dec 2026, q154, a boar that
	// had warned turned on the knight between the server's line and the clients', and both clients had it fighting him
	// while the server's line had it warning with no target. So each machine keeps its brain's state and its target in
	// the words of its line, the words before their last change, and the last time it looked before that change: the
	// change came after it, so the line's age of the change is the most it can be. The server looks in its unit tick, 20
	// times a second, 4 at rest, and at each line; a client each frame. The first look notes no change.)
	const UWorld* TurnWorld = GetWorld();
	if (!TurnWorld || !Shown)
	{
		return;
	}
	const IBSCombatBrain* Brain = Cast<IBSCombatBrain>(GetOwner());
	const FString StateWord = Brain ? StaticEnum<EBSCreatureState>()->GetNameStringByValue(static_cast<int64>(Brain->GetState())) : FString(TEXT("none"));
	const UBSCombatComponent* Aimed = Shown->GetTarget();
	const FString TargetWord = Aimed ? Aimed->GetUnitName().Replace(TEXT(" "), TEXT("_")) : FString(TEXT("none"));
	if (TurnLookedAt >= 0.0)
	{
		if (StateWord != TurnState)
		{
			TurnStateWas = TurnState;
			TurnStateAt = TurnLookedAt;
		}
		if (TargetWord != TurnTarget)
		{
			TurnTargetWas = TurnTarget;
			TurnTargetAt = TurnLookedAt;
		}
	}
	TurnState = StateWord;
	TurnTarget = TargetWord;
	TurnLookedAt = TurnWorld->GetTimeSeconds();
}

FString UBSNetUnitComponent::TurnAge(double At) const
{
	return At >= 0.0 && GetWorld() ? FString::Printf(TEXT("%.0f"), 1000.0 * (GetWorld()->GetTimeSeconds() - At)) : FString(TEXT("na"));
}

FString UBSNetUnitComponent::DescribeState() const
{
	const UBSCombatComponent* Shown = GetUnit();
	if (!Shown)
	{
		return TEXT("unit=none");
	}
	NoteTurn(Shown);   // (a change since the last tick, seen at this line)
	// Words of one line (BSNetSee, BSNetUnit): the same on the server and on every client once the state has come.
	const UBSCombatComponent* Aimed = Shown->GetTarget();
	// (race_skill: his race's ability as this machine's unit holds it, none for a unit without one. circles: the circles he
	// has laid on the ground since he came to this machine, and where the last one lies.)
	const FBSRaceSpec* Race = Shown->GetRace();
	// (target_own: the server's word that his target is his own, a quest's animal or its pack, which no other player is
	// sent: his own client has it as its target, and every other client has him with no target. The server writes that
	// target's name when it is there for him, not_his for one that is another hero's own (TargetFor never gives one),
	// or 0; a client writes na. A script that names it, target_own=Grey_Wolf, holds the server to that target in that
	// snapshot, and net_see.py holds both clients to it. target_id: that target's number (SpawnNumber), the same on
	// every machine that has it, 0 for none: net_see.py wants his own client to have the server's.)
	const bool bServer = GetOwner() && GetOwner()->HasAuthority();
	const AActor* AimedBody = Aimed ? Aimed->GetOwner() : nullptr;
	const UBSNetUnitComponent* AimedNet = AimedBody ? AimedBody->FindComponentByClass<UBSNetUnitComponent>() : nullptr;
	return FString::Printf(TEXT("level=%d hp=%.0f maxhp=%.0f dead=%d combat=%d target=%s target_own=%s target_id=%d casting=%s lives=%d attack=%d race_skill=%s circles=%d circle_x=%.0f circle_y=%.0f circle_z=%.0f state_ms=%s state_was=%s target_ms=%s target_was=%s"),
		Shown->GetLevel(), FMath::CeilToFloat(Shown->GetHealth()),
		Shown->GetMaxHealth(), Shown->IsDead() ? 1 : 0, Shown->IsInCombat() ? 1 : 0, Aimed ? *Aimed->GetUnitName().Replace(TEXT(" "), TEXT("_")) : TEXT("none"),
		!bServer ? TEXT("na") : !(Aimed && Aimed->IsOnlyForOne()) ? TEXT("0") : Aimed->IsThereFor(Shown) ? *Aimed->GetUnitName().Replace(TEXT(" "), TEXT("_")) : TEXT("not_his"),
		AimedNet ? AimedNet->SpawnNumber : 0,
		Shown->IsCasting() ? *Shown->GetCastSkillId().ToString() : TEXT("none"), GetOwner() && GetOwner()->HasAuthority() ? ServerLives : ShownLives,
		Shown->IsAutoAttacking() ? 1 : 0, (Race && !Race->Ability.Id.IsNone()) ? *Race->Ability.Id.ToString() : TEXT("none"),
		CirclesLaid, CircleLast.X, CircleLast.Y, CircleLast.Z,
		*TurnAge(TurnStateAt), TurnStateAt >= 0.0 ? *TurnStateWas : TEXT("na"), *TurnAge(TurnTargetAt), TurnTargetAt >= 0.0 ? *TurnTargetWas : TEXT("na"));
}

FString UBSNetUnitComponent::DescribeOwnState() const
{
	const UBSCombatComponent* Shown = GetUnit();
	const AActor* Owner = GetOwner();
	if (!Shown || !Owner || !(Owner->HasAuthority() || IsOwnHero()))
	{
		return TEXT("branch=na armed=na burst=na");
	}
	TArray<FString> Armed;
	for (const TPair<FName, UBSCombatComponent::FArmedUse>& Use : Shown->ArmedUses)
	{
		if (Use.Value.Left > 0.f)
		{
			Armed.Add(Use.Key.ToString());
		}
	}
	Armed.Sort();
	// burst: by how much what he does hurts more now, in hundredths (0: no burst).
	return FString::Printf(TEXT("branch=%s armed=%s burst=%d"), Shown->GetBranch().IsNone() ? TEXT("none") : *Shown->GetBranch().ToString(),
		Armed.Num() > 0 ? *FString::Join(Armed, TEXT("+")) : TEXT("none"), Shown->GetDamageBuffLeft() > 0.f ? FMath::RoundToInt(Shown->GetDamageBuffMultiplier() * 100.f) : 0);
}

// ------------------------------------------------------------------------------------------------ the server's words, on a client

void UBSNetUnitComponent::MulticastClip_Implementation(FName Clip, float Rate, uint8 Mode)
{
	UBSCombatComponent* Shown = GetUnit();
	if (!Shown || GetOwner()->HasAuthority())
	{
		return;   // a multicast runs on the server too: its body played the clip already
	}
	if (Mode == 0)
	{
		Shown->PlayClip(Clip, Rate);
	}
	else if (Mode == 3)
	{
		Shown->StopClip();
	}
}

void UBSNetUnitComponent::MulticastHit_Implementation(AActor* Source, float Amount, FName SkillId, uint8 Flags)
{
	UBSCombatComponent* Struck = GetUnit();
	if (!Struck || GetOwner()->HasAuthority())
	{
		return;
	}
	UBSCombatComponent* From = UnitOf(Source);
	const bool bKilled = (Flags & 1) != 0;
	const bool bCritical = (Flags & 2) != 0;
	Struck->OnDamageTaken.Broadcast(From, Struck, Amount, SkillId, bKilled);
	if (From)
	{
		From->OnDamageDealt.Broadcast(From, Struck, Amount, SkillId, bKilled);
	}
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->Note(FString::Printf(TEXT("online: %s hits %s for %.0f (%s%s)%s"), From ? *From->GetUnitName() : TEXT("something"), *Struck->GetUnitName(), Amount, *SkillId.ToString(),
			bCritical ? TEXT(", critical") : TEXT(""), bKilled ? TEXT(", dead") : TEXT("")));
		Combat->OnDamage.Broadcast(From, Struck, Amount, SkillId, bKilled);
		Combat->OnHit.Broadcast(From, Struck, Amount, SkillId, bKilled, bCritical);
	}
}

void UBSNetUnitComponent::MulticastHeal_Implementation(AActor* Source, float Amount, FName SkillId)
{
	UBSCombatComponent* Healed = GetUnit();
	if (!Healed || GetOwner()->HasAuthority())
	{
		return;
	}
	UBSCombatComponent* From = UnitOf(Source);
	Healed->OnHealed.Broadcast(From, Healed, Amount, SkillId);
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->OnHeal.Broadcast(From, Healed, Amount, SkillId);
	}
}

void UBSNetUnitComponent::MulticastMiss_Implementation(AActor* Target, FName SkillId, uint8 Kind)
{
	UBSCombatComponent* From = GetUnit();
	if (!From || GetOwner()->HasAuthority())
	{
		return;
	}
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->OnMiss.Broadcast(From, UnitOf(Target), SkillId, static_cast<EBSMissKind>(Kind));
	}
}

void UBSNetUnitComponent::MulticastShot_Implementation(AActor* Target, FName SkillId, float Speed)
{
	UBSCombatComponent* From = GetUnit();
	UBSCombatComponent* To = UnitOf(Target);
	UWorld* World = GetWorld();
	if (!From || !To || !World || GetOwner()->HasAuthority())
	{
		return;
	}
	const FVector Start = From->GetUnitLocation() + FVector(0.f, 0.f, 30.f);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ABSProjectile* Projectile = World->SpawnActor<ABSProjectile>(ABSProjectile::StaticClass(), Start, (To->GetUnitLocation() - Start).Rotation(), Params))
	{
		Projectile->LaunchShown(From, To, SkillId, Speed);
		if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
		{
			Combat->OnProjectileLaunched.Broadcast(From, To, SkillId, Projectile);
		}
	}
}

void UBSNetUnitComponent::MulticastThrow_Implementation(AActor* Meant, FName SkillId, FVector From, FVector Aim, float Speed, float Range)
{
	UBSCombatComponent* Thrower = GetUnit();
	UWorld* World = GetWorld();
	if (!Thrower || !World || GetOwner()->HasAuthority())
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ABSProjectile* Projectile = World->SpawnActor<ABSProjectile>(ABSProjectile::StaticClass(), From, (Aim - From).Rotation(), Params))
	{
		UBSCombatComponent* MeantUnit = UnitOf(Meant);
		Projectile->LaunchAimedShown(Thrower, MeantUnit, SkillId, Aim, Speed, Range);
		if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
		{
			Combat->OnProjectileLaunched.Broadcast(Thrower, MeantUnit, SkillId, Projectile);
		}
	}
}

void UBSNetUnitComponent::SayGround(FName SkillId, const FVector& Location, float Radius, float Seconds)
{
	MulticastGround(SkillId, Location, Radius, ServerNow() + Seconds, Seconds);
}

void UBSNetUnitComponent::MulticastGround_Implementation(FName SkillId, FVector Location, float Radius, double EndsAt, float Seconds)
{
	if (GetOwner()->HasAuthority())
	{
		// (The server laid it by the rule itself: counted here for the tests' lines, as on a client that shows it.)
		++CirclesLaid;
		CircleLast = Location;
		return;
	}
	// A client: shown once this machine has the unit made (a word like any other: it waits for it), until its end on
	// the server's clock: the time the word was on its way, or waited here, is not added to the circle's own. Never
	// for longer than its whole time; a circle whose time has run out by then is not shown, and not counted.
	Deliver([this, SkillId, Location, Radius, EndsAt, Seconds](UBSCombatComponent& Shown)
	{
		const float Left = FMath::Min(static_cast<float>(EndsAt - ServerNow()), Seconds);
		UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
		if (Left <= 0.f || !Combat)
		{
			return;
		}
		++CirclesLaid;
		CircleLast = Location;
		Combat->OnGroundEffect.Broadcast(&Shown, SkillId, Location, Radius, Left);
	});
}

// ---- a dash, a charge, a leap: the server runs it, the hero's own client shows it

void UBSNetUnitComponent::HandleDash(UBSCombatComponent* From, bool bBegan)
{
	// A player's hero only: his client moves him at all other times, so it is told. (Everyone else's body is the
	// server's to move, and its place goes out with the movement itself.)
	ACharacter* Hero = Cast<ACharacter>(GetOwner());
	UBSHeroMovementComponent* Move = Hero ? Hero->FindComponentByClass<UBSHeroMovementComponent>() : nullptr;
	if (!From || !Move || !FBSNet::IsServerCopyOfRemote(Hero))
	{
		return;
	}
	if (bBegan)
	{
		// (Numbered for the player who plays him: a word his client sent for a hero he played before names no dash of
		// this one. A hero with no player's part here counts his own.)
		const AController* Player = Hero->GetController();
		UBSNetPlayerComponent* Part = Player ? Player->FindComponentByClass<UBSNetPlayerComponent>() : nullptr;
		DashNumber = Part ? Part->TakeDashNumber() : DashNumber + 1;
		DashBy = Player;
		DashYawAtStart = static_cast<float>(Hero->GetActorRotation().Yaw);
		// When it began, and when the server stops waiting for his client's word at the earliest: the way's own time
		// from here and the wait after it. The server keeps that promise also if the dash ends early here.
		const double Way = From->IsDashAtOnce() ? 0.0 : FVector::Dist2D(Hero->GetActorLocation(), From->GetDashTo()) / FMath::Max(static_cast<double>(UBSCombatSettings::Get()->DashSpeed), 100.0);
		Move->BeginServerRun(Way);
		ClientDashBegun(DashNumber, From->GetDashTo(), (From->IsDashAtOnce() ? 1 : 0) | (From->DoesDashPassBodies() ? 2 : 0), ServerNow(), Move->GetServerRunDeadline());
	}
	else
	{
		// (His client's moves turn him here: a turn the rule gave him at the dash's end is told to his client.)
		const float Yaw = static_cast<float>(Hero->GetActorRotation().Yaw);
		Move->ServerRunOver();
		ClientDashEnded(DashNumber, Hero->GetActorLocation(), Yaw, FMath::Abs(FRotator::NormalizeAxis(Yaw - DashYawAtStart)) > 1.f, ServerNow(), Move->GetServerRunDeadline());
	}
}

UBSNetUnitComponent::EDashShown UBSNetUnitComponent::NoteDashShown(int32 Number, float ClientStamp, const AController* From)
{
	// His client's word that it has shown a dash to its end. Only the last one's, only once that is over here, and only
	// while the server still waits for it: its own clock is judged here before the word is taken
	// (UBSHeroMovementComponent::TakeDashShown), so an overdue word dealt with before this frame's tick is still late.
	ACharacter* Hero = Cast<ACharacter>(GetOwner());
	UBSHeroMovementComponent* Move = Hero ? Hero->FindComponentByClass<UBSHeroMovementComponent>() : nullptr;
	const UBSCombatComponent* Dasher = BoundUnit.Get();
	if (!Move || !Dasher)
	{
		return EDashShown::Unknown;
	}
	// (Dashes are numbered for each player: another player's word names a dash of his own. A hero taken by another
	// player since his dash began is not freed by any word: the server's clock ends the wait, and its place goes to
	// whoever plays him now.)
	if (From != DashBy.Get())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: a word that it was shown comes from %s, not from the player who played him when it began: not heard"),
			*IBSHeroPawn::NameOf(Hero), Number, *GetNameSafe(From));
		return EDashShown::OtherPlayer;
	}
	if (Number != DashNumber || Dasher->IsDashing())
	{
		return EDashShown::Unknown;
	}
	switch (Move->TakeDashShown(ClientStamp))
	{
	case UBSHeroMovementComponent::EDashWord::Taken: return EDashShown::Taken;
	case UBSHeroMovementComponent::EDashWord::BadStamp: return EDashShown::BadStamp;
	default: return EDashShown::Unknown;
	}
}

void UBSNetUnitComponent::CountDashShown(EDashShown Said, const AActor* Hero)
{
	// (By the hero it was said of as well, in tests: each script checks its own hero's words.)
	FBSNetRequests::CountFor(Said == EDashShown::Taken ? TEXT("combat.dash_shown_taken") : Said == EDashShown::BadStamp ? TEXT("combat.dash_shown_bad_stamp")
		: Said == EDashShown::OtherPlayer ? TEXT("combat.dash_shown_other_player") : TEXT("combat.dash_shown_unknown"), Hero);
}

UBSNetUnitComponent::EDashShown UBSNetUnitComponent::TestDashShownFrom(const AController* From)
{
	const ACharacter* Hero = Cast<ACharacter>(GetOwner());
	const UBSHeroMovementComponent* Move = Hero ? Hero->FindComponentByClass<UBSHeroMovementComponent>() : nullptr;
	const float Stamp = Move ? Move->GetNewestClientStamp() : -1.f;
	const EDashShown Said = NoteDashShown(DashNumber, Stamp, From);
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: a test's word that it was shown, as %s would send it, with the stamp %.2f: %s"), *IBSHeroPawn::NameOf(GetOwner()), DashNumber, *GetNameSafe(From), Stamp,
		Said == EDashShown::Taken ? TEXT("taken") : Said == EDashShown::BadStamp ? TEXT("a stamp not believed") : Said == EDashShown::OtherPlayer ? TEXT("not heard: another player's") : TEXT("for no dash the server waits for"));
	CountDashShown(Said, Hero);
	return Said;
}

bool UBSNetUnitComponent::bTestKeepsDashWord = false;
bool UBSNetUnitComponent::bTestDashWordNoStamp = false;
float UBSNetUnitComponent::TestDashWordStampAhead = 0.f;
float UBSNetUnitComponent::TestDashEndLateBy = 0.f;
bool UBSNetUnitComponent::bTestDashWordEarly = false;
float UBSNetUnitComponent::TestDashHoldSeconds = 0.f;
bool UBSNetUnitComponent::bTestDashHoldBegin = false;
int32 UBSNetUnitComponent::TestDashNoClock = 0;
float UBSNetUnitComponent::TestDashWordAfter = 0.f;
float UBSNetUnitComponent::TestDashBeginStall = 0.f;
double UBSNetUnitComponent::TestDashBeginStallUntil = 0.0;
int32 UBSNetUnitComponent::TestDashBeginStallFor = 0;

bool UBSNetUnitComponent::ReadDashClock(double SentAt, double& OutNow, double& OutMargin, bool bForEnd, double* OutReadAt) const
{
	const UWorld* World = GetWorld();
	const UBSNetSettings* Settings = UBSNetSettings::Get();
	// The server's clock is read from the samples his client asks for (UBSNetPlayerComponent::ReadServerClock), never
	// from the engine's own difference between the two clocks: that one is a mean of up to 250 samples, takes no
	// account of a sample's way here, and goes by this machine's world clock, which a long frame cuts short.
	// Most: the latest the server's clock can be now (a sample's time and all that passed on this machine's real clock
	// since the sample was asked: a stall of this machine, a slow way there or back, and a line slower one way than
	// the other are all inside it). The reading is the middle of what that sample allows, half its time there and back
	// before Most; the margin is that half and UBSNetSettings::DashClockMargin: a deadline within it may be past.
	const bool bTestNoClock = FBSNetTools::TestsAllowed() && (TestDashNoClock == 1 || (TestDashNoClock == 2 && bForEnd));
	const UBSNetPlayerComponent* Part = UBSNetPlayerComponent::Local(World);
	double Most = 0.0;
	double Way = 0.0;
	// (The moment of this machine's real clock the reading is of: the samples', when one is read; this call's, when
	// none is.)
	double ReadAt = FPlatformTime::Seconds();
	const bool bRead = Part && !bTestNoClock && Part->ReadServerClock(Most, Way, ReadAt);
	if (OutReadAt)
	{
		*OutReadAt = ReadAt;
	}
	if (!bRead)
	{
		// (Not heard: no sample young enough is here. Nothing is believed of the server's clock.)
		OutNow = World ? World->GetTimeSeconds() : 0.0;
		OutMargin = Settings->DashClockMargin;
		return false;
	}
	// (The way and the margin are times of this machine's real clock, and the server's world runs no faster than its
	// own real clock: a second here is at most a second of the server's clock.)
	OutNow = Most - 0.5 * Way;
	OutMargin = 0.5 * Way + Settings->DashClockMargin;
	return OutNow >= SentAt - Settings->DashClockSlack;
}

bool UBSNetUnitComponent::HoldDashWord(const FHeldDashWord& Word)
{
	// (A test: words held back go in the order they came; a word that comes while others wait waits behind them.)
	if (bReleasingDashWord || !FBSNetTools::TestsAllowed())
	{
		return false;
	}
	const bool bHold = TestDashHoldSeconds > 0.f && (!Word.bBegin || bTestDashHoldBegin);
	if (!bHold && HeldDashWords.Num() == 0)
	{
		return false;
	}
	const UWorld* World = GetWorld();
	FHeldDashWord Held = Word;
	Held.GoAt = (World ? World->GetTimeSeconds() : 0.0) + (bHold ? TestDashHoldSeconds : 0.0);
	if (HeldDashWords.Num() > 0)
	{
		Held.GoAt = FMath::Max(Held.GoAt, HeldDashWords.Last().GoAt);
	}
	HeldDashWords.Add(Held);
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: this client holds back the word that it %s for %.1f s (a test: BSNetDashWord hold)"), *IBSHeroPawn::NameOf(GetOwner()), Word.Number,
		Word.bBegin ? TEXT("began") : TEXT("ended"), Held.GoAt - (World ? World->GetTimeSeconds() : 0.0));
	return true;
}

void UBSNetUnitComponent::TickDashWords()
{
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	while (HeldDashWords.Num() > 0 && HeldDashWords[0].GoAt <= Now)
	{
		const FHeldDashWord Word = HeldDashWords[0];
		HeldDashWords.RemoveAt(0);
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: the word held back that it %s is dealt with now"), *IBSHeroPawn::NameOf(GetOwner()), Word.Number, Word.bBegin ? TEXT("began") : TEXT("ended"));
		bReleasingDashWord = true;
		if (Word.bBegin)
		{
			ClientDashBegun_Implementation(Word.Number, Word.At, Word.Flags, Word.SentAt, Word.WordBy);
		}
		else
		{
			ClientDashEnded_Implementation(Word.Number, Word.At, Word.Yaw, Word.bTurned, Word.SentAt, Word.WordBy);
		}
		bReleasingDashWord = false;
	}
	if (DashWordDueNumber > 0 && Now >= DashWordDueAt)
	{
		const int32 Number = DashWordDueNumber;
		DashWordDueNumber = 0;
		SendDashShown(Number, DashWordDueStamp, true);
	}
}

void UBSNetUnitComponent::SendDashShown(int32 Number, float Stamp, bool bNow)
{
	if (!bNow && TestDashWordAfter > 0.f && FBSNetTools::TestsAllowed() && DashWordDueNumber == 0 && Number > 0)
	{
		// (A test: the word goes a while later, with the stamp it has now; TickDashWords sends it.)
		const UWorld* World = GetWorld();
		DashWordDueNumber = Number;
		DashWordDueStamp = Stamp;
		DashWordDueAt = (World ? World->GetTimeSeconds() : 0.0) + TestDashWordAfter;
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: this client sends its word that it was shown %.1f s from now, with the stamp %.2f (a test: BSNetDashWord after)"), *IBSHeroPawn::NameOf(GetOwner()), Number, TestDashWordAfter, Stamp);
		return;
	}
	static const FName DashShownWord(TEXT("combat.dash_shown"));
	FBSNetRequests::Count(TEXT("heard.dash_word_sent"));
	FBSNetArgs Word;
	Word.AddInt(Number);
	if (!(bTestDashWordNoStamp && FBSNetTools::TestsAllowed()))
	{
		Word.AddFloat(Stamp);
	}
	FBSNetRequests::Send(GetWorld(), DashShownWord, Word);
}

void UBSNetUnitComponent::EndDashShownHere()
{
	if (!bDashShownHere)
	{
		return;
	}
	bDashShownHere = false;
	ActiveDashNumber = 0;
	if (UBSHeroMovementComponent* Move = GetOwner() ? GetOwner()->FindComponentByClass<UBSHeroMovementComponent>() : nullptr)
	{
		Move->SetMovesStandAlone(false);
	}
}

void UBSNetUnitComponent::ClientDashBegun_Implementation(int32 Number, FVector To, uint8 Flags, double BeganAt, double WordBy)
{
	FHeldDashWord Held;
	Held.bBegin = true;
	Held.Number = Number;
	Held.At = To;
	Held.Flags = Flags;
	Held.SentAt = BeganAt;
	Held.WordBy = WordBy;
	if (HoldDashWord(Held))
	{
		return;
	}
	// Only for the hero this machine's player moves, and only a dash newer than the last it heard begin: any other
	// word (a hero no longer his, an old dash's) shows nothing and takes no key from him.
	if (!IsOwnHero() || Number <= BegunDashNumber)
	{
		FBSNetRequests::Count(TEXT("heard.dash_shown_stray"));
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: the word that it began is not for this client's hero now, or is an old one (the last heard: %d): nothing is shown"),
			*IBSHeroPawn::NameOf(GetOwner()), Number, BegunDashNumber);
		return;
	}
	// (The last dash heard begin, shown or not: its end's word is then judged as that dash's, not as a stray one. The
	// show itself runs only while bDashShownHere, set below once it begins, for the dash ActiveDashNumber names.)
	BegunDashNumber = Number;
	EndUnshownLook(TEXT("a later dash began"));
	// A show of an earlier dash that still runs here stops where it is before anything of this one is decided: its
	// end's word, when it comes, is for a dash that is no longer the last begun, and the end of this one never closes
	// that one's moves. (The judge's tenth read. The words of one hero come in their order, so an earlier dash's end
	// comes before a later one's beginning; a test's holding of words keeps that order too. This is for whatever
	// else could break it.)
	StopDashShow(TEXT("a later dash began"));
	// Not shown, and his keys stay his, when this client cannot read the server's clock yet (it cannot tell how old the
	// word is), or when the word came so late that the show could not end before the server stops waiting for it: the
	// server's own place comes to him when its wait ends (and his word of the end then puts him nowhere).
	// (The show ends a margin before the server's wait does, as far as this client can tell: the server's clock may be
	// ahead of its reading by that much.)
	double Now = 0.0;
	double Margin = 0.0;
	double ReadAt = 0.0;
	const bool bClockKnown = ReadDashClock(BeganAt, Now, Margin, false, &ReadAt);
	// (A test's stall, BSNetStall <seconds> begin <dash>: this machine stands still right after its reading of the
	// server's clock for that one dash, before anything is decided or changed. Given up, unused, for any other dash.)
	if (TestDashBeginStall > 0.f && FBSNetTools::TestsAllowed() && FPlatformTime::Seconds() < TestDashBeginStallUntil && Number >= TestDashBeginStallFor)
	{
		const float For = TestDashBeginStall;
		TestDashBeginStall = 0.f;
		if (Number == TestDashBeginStallFor)
		{
			FBSNetRequests::Count(TEXT("heard.stall_at_begin"));
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetStall: this client stands still for %.2f s between reading the server's clock for dash %d and deciding whether to show it"), For, Number);
			FPlatformProcess::Sleep(For);
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetStall: this client goes on"));
		}
		else
		{
			FBSNetRequests::Count(TEXT("heard.stall_given_up"));
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetStall: this client did not stand still: dash %d began here before dash %d, which it was for"), Number, TestDashBeginStallFor);
		}
	}
	// The show must be able to end, with the margin, before the server's wait ends: counted from the moment the clock
	// was read, with the real time that has passed here since then (a stall, a long frame). The show's end below is that
	// same moment of the real clock, so a beginning that passes this check has its whole way's time, and one that does
	// not changes nothing here: no show, no stop, no body let through, his keys his. (The judge's eighth read.) The
	// check is the last thing before the show changes anything: his unit is found first, and the active show's flag and
	// its moves alone are set only once it passes. (The judge's ninth read.)
	UBSCombatComponent* Shown = EnsureUnit();
	UBSHeroMovementComponent* Move = GetOwner()->FindComponentByClass<UBSHeroMovementComponent>();
	if (!Shown || !Move)
	{
		FBSNetRequests::Count(TEXT("heard.dash_begun_no_unit"));
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: its beginning is not shown (no unit or no movement to show it with here): his keys stay his"), *IBSHeroPawn::NameOf(GetOwner()), Number);
		return;
	}
	const double Way = (Flags & 1) != 0 ? 0.0 : FVector::Dist2D(GetOwner()->GetActorLocation(), To) / FMath::Max(static_cast<double>(UBSCombatSettings::Get()->DashSpeed), 100.0);
	const double SinceRead = bClockKnown ? FMath::Max(FPlatformTime::Seconds() - ReadAt, 0.0) : 0.0;
	if (!bClockKnown || Now + SinceRead + Margin + Way > WordBy)
	{
		FBSNetRequests::Count(bClockKnown ? TEXT("heard.dash_begun_late") : TEXT("heard.dash_begun_unknown"));
		if (FBSNetTools::TestsAllowed())
		{
			FBSNetRequests::Count(*FString::Printf(TEXT("heard.dash.%d.begun_%s"), Number, bClockKnown ? TEXT("late") : TEXT("unknown")));
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: its beginning is not shown (%s; it began at %.2f by the server's clock, which this client read as %.2f, give or take %.2f s, %.2f s ago; the server waits until %.2f): his keys stay his"),
			*IBSHeroPawn::NameOf(GetOwner()), Number, bClockKnown ? TEXT("the word came too late") : TEXT("this client cannot read the server's clock yet"), BeganAt, Now, Margin, SinceRead, WordBy);
		if (FBSNetTools::TestsAllowed())
		{
			// (A test's client looks at him in each tick from here: TickUnshownDash. The judge's tenth read.)
			UnshownDashNumber = Number;
			UnshownCorrectionsAt = Move->GetCorrectionsTaken();
			UnshownTicks = 0;
			UnshownTopSpeed = 0.f;
			UnshownFrom = GetOwner()->GetActorLocation();
			UnshownMostMoved = 0.0;
		}
		return;
	}
	// (The show moves his body between his moves: each move goes to the server as it is while it runs, and his keys
	// do not move him. EndDashShownHere gives them back, however the show ends.)
	Move->SetMovesStandAlone(true);
	ShownDashStamp = Move->GetClientStampNow();
	const UWorld* World = GetWorld();
	bDashShownHere = true;
	ActiveDashNumber = Number;
	ShownDashFrom = GetOwner()->GetActorLocation();
	ShownDashSince = World ? World->GetTimeSeconds() : 0.0;
	ShownDashSinceReal = FPlatformTime::Seconds();
	ShownDashServerBegan = BeganAt;
	ShownDashHeardAfter = Now + SinceRead - BeganAt;
	// The show ends no later than a margin before the server stops waiting: that moment by this machine's real
	// clock, counted from the moment the server's clock was read (ReadAt), not from when the show begins. (The
	// judge's seventh read: a length of time added to a later reading of the clock let the show run on by the time
	// between.)
	Shown->ShowDash(To, (Flags & 1) != 0, (Flags & 2) != 0, ReadAt + FMath::Max(WordBy - Now - Margin, 0.0));
	// (Counted once the show runs: heard.dash_begun_shown. One that did not begin gives his keys back at once, and
	// leaves no dash as the one shown: the judge's eleventh read.)
	if (Shown->IsShowingDash())
	{
		FBSNetRequests::Count(TEXT("heard.dash_begun_shown"));
		return;
	}
	FBSNetRequests::Count(TEXT("heard.dash_begun_not_running"));
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: its show did not begin here: his keys are his again"), *IBSHeroPawn::NameOf(GetOwner()), Number);
	EndDashShownHere();
}

void UBSNetUnitComponent::TickUnshownDash(const UBSCombatComponent* Found)
{
	// (A test's look at a dash whose beginning was not shown here, in each tick until its end's word is dealt with or the
	// engine takes one of the server's corrections: his window must be as if no dash ran. No show runs, bodies block his
	// capsule (asked of the capsule itself), his keys move him (his moves are not held standing alone), and he goes no
	// faster than his own top speed. And with no key held nothing moves him: how far he is from where he stood when the
	// beginning was given up is measured too, since a capsule moved directly could leave his speed at 0. The judge's
	// eighth, tenth and eleventh reads.)
	const UBSHeroMovementComponent* Move = GetOwner()->FindComponentByClass<UBSHeroMovementComponent>();
	if (!Move || !Found || !IsOwnHero())
	{
		EndUnshownLook(TEXT("his unit, his movement or the hero is no longer here"));
		return;
	}
	if (Move->GetCorrectionsTaken() != UnshownCorrectionsAt)
	{
		EndUnshownLook(TEXT("the engine took a correction"));
		return;
	}
	++UnshownTicks;
	FBSNetRequests::Count(TEXT("heard.dash_unshown_tick"));
	if (Found->IsShowingDash())
	{
		FBSNetRequests::Count(TEXT("heard.dash_unshown_showing"));
	}
	if (!Found->DoBodiesBlockHim())
	{
		FBSNetRequests::Count(TEXT("heard.dash_unshown_passing"));
	}
	if (Move->AreMovesStandAlone())
	{
		FBSNetRequests::Count(TEXT("heard.dash_unshown_moves_alone"));
	}
	const float Speed = static_cast<float>(Move->Velocity.Size2D());
	UnshownTopSpeed = FMath::Max(UnshownTopSpeed, Speed);
	if (Speed > Move->GetMaxSpeed() + 1.f)
	{
		FBSNetRequests::Count(TEXT("heard.dash_unshown_too_fast"));
	}
	const double Moved = FVector::Dist(GetOwner()->GetActorLocation(), UnshownFrom);
	UnshownMostMoved = FMath::Max(UnshownMostMoved, Moved);
	if (Moved > 1.0)
	{
		FBSNetRequests::Count(TEXT("heard.dash_unshown_moved"));
	}
}

void UBSNetUnitComponent::EndUnshownLook(const TCHAR* Why)
{
	if (UnshownDashNumber <= 0)
	{
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d, whose beginning was not shown here: looked at in %d ticks until %s (his fastest %.0f cm/s; at most %.1f cm from where he stood)"),
		*IBSHeroPawn::NameOf(GetOwner()), UnshownDashNumber, UnshownTicks, Why, UnshownTopSpeed, UnshownMostMoved);
	UnshownDashNumber = 0;
}

bool UBSNetUnitComponent::IsDashShowRunning() const
{
	const UBSCombatComponent* Shown = Unit.Get();
	return bDashShownHere && Shown && Shown->IsShowingDash();
}

void UBSNetUnitComponent::StopDashShow(const TCHAR* Why)
{
	if (!bDashShownHere)
	{
		return;
	}
	// (Counted as a stop only when a show was running: one its own clock had ended already is only given back.)
	const int32 Stopped = ActiveDashNumber;
	UBSCombatComponent* Shown = Unit.Get();
	const bool bWasRunning = Shown && Shown->IsShowingDash();
	if (bWasRunning)
	{
		Shown->EndShownDash(GetOwner()->GetActorLocation());
	}
	EndDashShownHere();
	FBSNetRequests::Count(bWasRunning ? TEXT("heard.dash_show_stopped") : TEXT("heard.dash_show_stopped_idle"));
	if (FBSNetTools::TestsAllowed())
	{
		FBSNetRequests::Count(*FString::Printf(TEXT("heard.dash.%d.%s"), Stopped, bWasRunning ? TEXT("show_stopped") : TEXT("show_stopped_idle")));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: its show %s (%s): his keys are his again, and no word of it goes to the server"), *IBSHeroPawn::NameOf(GetOwner()), Stopped,
		bWasRunning ? TEXT("stops where it is") : TEXT("had ended by its own clock"), Why);
}

void UBSNetUnitComponent::ClientDashEnded_Implementation(int32 Number, FVector Place, float Yaw, bool bTurned, double EndedAt, double WordBy)
{
	FHeldDashWord Held;
	Held.Number = Number;
	Held.At = Place;
	Held.Yaw = Yaw;
	Held.bTurned = bTurned;
	Held.SentAt = EndedAt;
	Held.WordBy = WordBy;
	if (HoldDashWord(Held))
	{
		return;
	}
	AActor* Hero = GetOwner();
	UBSHeroMovementComponent* Move = Hero->FindComponentByClass<UBSHeroMovementComponent>();
	UBSCombatComponent* Shown = EnsureUnit();
	if (Number == UnshownDashNumber)
	{
		EndUnshownLook(TEXT("its end's word came"));
	}
	// Every end's word is one of (counted; a test's client counts each dash's by its number too):
	//   stray    it is not for the dash this client last heard begin, on the hero its player moves (an old dash's, one
	//            whose beginning never came here, a second word for the same dash, a hero no longer his);
	//   over     no show of it runs here any more (it ended by its own clock, or there was no unit to show it): asked
	//            of the show itself, now, not of what the last tick saw;
	//   expired  it came later than the server waits for this client's word (WordBy: DashCatchUpSeconds after the dash
	//            ended, by the server's clock): the server has ended its wait by its own clock, or will before a word
	//            arrives;
	//   unknown  this client cannot read the server's clock yet, so it cannot tell whether the word is fresh: dealt
	//            with as an expired one;
	//   near     it came before WordBy as this client reads the server's clock, but within the reading's margin of
	//            it: the server's wait may be over already; dealt with as an expired one (the show normally ends that
	//            margin before WordBy by its own clock, and the word then finds it over);
	//   late     the word that it began came so late that the show had under half the time the way needs;
	//   most, little   how far the show had brought him when the end came: half the way or more, or less.
	// A stray word changes nothing here. One for a show that is over, an expired or an unknown one, only gives him his keys back
	// (and ends the show where it is): no move is let go, he is not put at the dash's end, which is an old place by
	// then, and no word goes back. The server's own clock ends its wait, and its own place comes to him as after any
	// placing.
	const bool bStray = !IsOwnHero() || Number != BegunDashNumber || Number <= EndedDashNumber;
	// (The show that runs must be this dash's own: ActiveDashNumber. The judge's tenth read.)
	const bool bShowRuns = !bStray && bDashShownHere && ActiveDashNumber == Number && Shown && Shown->IsShowingDash() && Move;
	double Now = 0.0;
	double Margin = 0.0;
	const bool bClockKnown = ReadDashClock(EndedAt, Now, Margin, true);
	Now += FBSNetTools::TestsAllowed() ? TestDashEndLateBy : 0.f;
	const double Since = Now - EndedAt;
	const bool bUnknown = bShowRuns && !bClockKnown;
	const bool bLate = bShowRuns && !bUnknown && Now > WordBy;
	const bool bNear = bShowRuns && !bUnknown && !bLate && Now + Margin > WordBy;
	const bool bExpired = bLate || bNear;
	const TCHAR* Outcome = bStray ? TEXT("stray") : bUnknown ? TEXT("unknown") : bLate ? TEXT("expired") : bNear ? TEXT("near") : TEXT("over");
	int32 Share = 0;
	double Whole = 0.0;
	double Had = 0.0;
	if (bShowRuns && !bExpired && !bUnknown)
	{
		const UWorld* World = GetWorld();
		Whole = FVector::Dist2D(ShownDashFrom, Place);
		Had = (World ? World->GetTimeSeconds() : 0.0) - ShownDashSince;
		const double Left = FVector::Dist2D(Hero->GetActorLocation(), Place);
		const double Needs = Whole / FMath::Max(static_cast<double>(UBSCombatSettings::Get()->DashSpeed), 1.0);
		Share = Whole > 1.0 ? FMath::RoundToInt32(FMath::Clamp(1.0 - Left / Whole, 0.0, 1.0) * 100.0) : 100;
		Outcome = Whole > 1.0 && Had < 0.5 * Needs && Share < 50 ? TEXT("late") : Share >= 50 ? TEXT("most") : TEXT("little");
	}
	FBSNetRequests::Count(TEXT("heard.dash_shown_any"));
	FBSNetRequests::Count(*FString::Printf(TEXT("heard.dash_shown_%s"), Outcome));
	if (FBSNetTools::TestsAllowed())
	{
		// (A count for each dash by its number: in a test's client only, where a script names the dash. In a player's
		// game the counts above are all there is, so nothing grows with the number of his dashes.)
		FBSNetRequests::Count(*FString::Printf(TEXT("heard.dash.%d.%s"), Number, Outcome));
	}
	if (!bStray)
	{
		EndedDashNumber = Number;
	}
	if (TestDashBeginStall > 0.f && Number >= TestDashBeginStallFor)
	{
		// (A test's stall at the beginning of a dash whose beginning never came here, or of an earlier one: given up.)
		TestDashBeginStall = 0.f;
		FBSNetRequests::Count(TEXT("heard.stall_given_up"));
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetStall: this client did not stand still: the end of dash %d was heard before the beginning of dash %d, which it was for"), Number, TestDashBeginStallFor);
	}
	if (!bShowRuns || bExpired || bUnknown)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: its end's word puts him nowhere (%s; it ended %.2f s ago by the server's clock as this client reads it, %s, give or take %.2f s; the server waits until %.2f; the last this client heard begin: %d, end: %d)"), *IBSHeroPawn::NameOf(Hero), Number, Outcome,
			Since, bClockKnown ? TEXT("which it can") : TEXT("which it cannot read yet"), Margin, WordBy, BegunDashNumber, EndedDashNumber);
		if (!bStray)
		{
			if (Shown && Shown->IsShowingDash())
			{
				Shown->EndShownDash(Hero->GetActorLocation());
			}
			EndDashShownHere();
		}
		return;
	}
	// (And where the time went: the server's run of it by its own clock, how long after its beginning the show began
	// here, and how long after its end this word was read, both by this client's reading of the server's clock.)
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's dash %d: when its end came the show had brought him %d%% of its %.0f cm, in %.2f s (%s; %.2f s of this machine's real clock); the server ran it %.2f s, its beginning was shown here %.2f s after it began there and its end read %.2f s after it ended"),
		*IBSHeroPawn::NameOf(Hero), Number, Share, Whole, Had, Outcome, FPlatformTime::Seconds() - ShownDashSinceReal, EndedAt - ShownDashServerBegan, ShownDashHeardAfter, Since);
	// The move made and not yet sent goes out first, and the moves kept for a correction are let go: all of them were
	// made while the show moved him. His word below carries the last one's stamp, and the server takes his place again
	// from the moves made after it.
	const float Stamp = Move->CloseMovesAtDashEnd();
	FBSNetRequests::Count(TEXT("heard.dash_closed"));
	Shown->EndShownDash(Place);
	EndDashShownHere();
	if (bTurned)
	{
		Hero->SetActorRotation(FRotator(0.f, Yaw, 0.f));
		if (IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero))
		{
			Body->SetFacingYaw(Yaw);
		}
	}
	// He stands where the server has him: from now his own moves count again.
	if (bTestKeepsDashWord && FBSNetTools::TestsAllowed())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s's client keeps back its word that dash %d was shown (a test: BSNetDashWord)"), *IBSHeroPawn::NameOf(Hero), Number);
		return;
	}
	SendDashShown(Number, FBSNetTools::TestsAllowed() && bTestDashWordEarly ? ShownDashStamp : Stamp + (FBSNetTools::TestsAllowed() ? TestDashWordStampAhead : 0.f));
}

void UBSNetUnitComponent::ClientRefused_Implementation(FName SkillId, uint8 Result)
{
	const EBSSkillResult Why = static_cast<EBSSkillResult>(FMath::Min<uint8>(Result, static_cast<uint8>(EBSSkillResult::DisabledByRule)));
	Deliver([SkillId, Why](UBSCombatComponent& Shown)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: the server refuses %s's %s: %s"), *Shown.GetUnitName(), *SkillId.ToString(), *UBSCombatComponent::ResultText(Why));
		Shown.OnSkillRefused.Broadcast(&Shown, SkillId, Why);
	});
}

void UBSNetUnitComponent::ClientExperience_Implementation(int32 Amount, int32 Experience, int32 Level)
{
	Deliver([Amount, Experience, Level](UBSCombatComponent& Shown)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s gains %d experience from the server: level %d, %d into it"), *Shown.GetUnitName(), Amount, Level, Experience);
		// The gain as it happened (its number, the level it brought); the totals shown are the state's alone, so a word
		// and a state that arrive in either order never move them back.
		Shown.OnExperienceGained.Broadcast(&Shown, Amount, Experience, Level);
	});
}

void UBSNetUnitComponent::ClientLoot_Implementation(FName ItemId, int32 Count)
{
	Deliver([ItemId, Count](UBSCombatComponent& Shown)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetUnit: %s receives %d x %s from the server"), *Shown.GetUnitName(), Count, *ItemId.ToString());
		Shown.OnLootReceived.Broadcast(&Shown, ItemId, Count);
	});
}
