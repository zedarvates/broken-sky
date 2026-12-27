#include "BSCombatSubsystem.h"
#include "BSNetRealm.h"
#include "BSGameState.h"
#include "BSWorldRuleMath.h"
#include "BSDuelRules.h"
#include "Net/BSOdycerIsolation.h"
#include "BSAIPlayerSubsystem.h"
#include "BSCombatCheats.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSGameSettings.h"
#include "BSHeroCharacter.h"
#include "BSItemSubsystem.h"
#include "BSNet.h"
#include "BSNetCombat.h"
#include "BSNetCensus.h"
#include "BSNetRequests.h"
#include "BSNetTools.h"
#include "BSNpcSubsystem.h"
#include "BSPartyQuestion.h"
#include "BSProjectile.h"
#include "BSQuestSubsystem.h"
#include "BrokenSky.h"
#include "Algo/Count.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "BSKeyMap.h"

// The old way, for the before-and-after test only (Tools/Tests/combat_click*.txt): 1 brings back the left click of before
// task combat-001's last point, so one build shows the fault and the mend. 0 in every game.
static TAutoConsoleVariable<int32> CVarBSOldWayClick(TEXT("bs.OldWay.Click"), 0,
	TEXT("1: a left click on another creature in a fight leaves the plain attack on (it goes to the new target), and a click on a thing of a quest keeps the foe, as before task combat-001. Tests only."), ECVF_Cheat);

UBSCombatSubsystem* UBSCombatSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSCombatSubsystem>() : nullptr;
}

bool UBSCombatSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UBSCombatSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSCombatSubsystem, STATGROUP_Tickables);
}

void UBSCombatSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	bDebugDraw = UBSCombatSettings::Get()->bDebugDraw;
#if !UE_BUILD_SHIPPING
	// (A server has no console to say BSCombatLog on: a test starts it with -BSCombatLog, and reads whose kill gave what.)
	bLogEvents = FParse::Param(FCommandLine::Get(), TEXT("BSCombatLog"));
#endif
	Random.Initialize(16112026);
	if (FBSNet::IsJoinedClient(&InWorld))
	{
		OnGroundEffect.AddUniqueDynamic(this, &UBSCombatSubsystem::ShowCircle);
	}
	UBSCombatCheats::RegisterWithCheatManagers();
	GetData();
	// (online piece K) The health an accessory gave back on a kill, which a test may ask for before any was given.
	FBSNetRequests::MayCountForHero({ TEXT("combat.kill_heal_given"), TEXT("combat.kills") });
	// (online piece V) What this still keeps of units that are gone, for a long run's count of an empty realm.
	FBSNetCensus::Add(TEXT("combat.gone_units"), [](const UWorld& World)
	{
		const UBSCombatSubsystem* Mine = Get(&World);
		return Mine ? static_cast<int32>(Algo::CountIf(Mine->Units, [](const TWeakObjectPtr<UBSCombatComponent>& Unit) { return !Unit.IsValid(); })) : 0;
	});
	FBSNetCensus::Add(TEXT("combat.gone_beats"), [](const UWorld& World)
	{
		int32 Gone = 0;
		if (const UBSCombatSubsystem* Mine = Get(&World))
		{
			for (const auto& Beat : Mine->GroundBeats)
			{
				Gone += Beat.Key.Key.IsValid() ? 0 : 1;
			}
		}
		return Gone;
	});
}

FBSCombatData& UBSCombatSubsystem::GetData()
{
	if (!Data.bLoaded)
	{
		Data.Load();
	}
	return Data;
}

void UBSCombatSubsystem::Note(const FString& Text) const
{
	if (bLogEvents)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Combat %.2f: %s"), GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0, *Text);
	}
}

// ------------------------------------------------------------------------------------------------ units

UBSCombatComponent* UBSCombatSubsystem::GetCombatOf(const AActor* Actor)
{
	return Actor ? Actor->FindComponentByClass<UBSCombatComponent>() : nullptr;
}

UBSCombatComponent* UBSCombatSubsystem::MakeHeroUnit(AActor* Hero, FName ClassId, int32 Level, const FString& Name)
{
	if (!Hero)
	{
		return nullptr;
	}
	UBSCombatComponent* Unit = Hero->FindComponentByClass<UBSCombatComponent>();
	if (!Unit)
	{
		Unit = NewObject<UBSCombatComponent>(Hero, TEXT("Combat"));
		Unit->RegisterComponent();
	}
	Unit->SetupHero(ClassId, Level, Name);
	return Unit;
}

void UBSCombatSubsystem::GiveUpUnit(UBSCombatComponent& Unit)
{
	const FName Away = MakeUniqueObjectName(Unit.GetOuter(), Unit.GetClass(), TEXT("CombatGivenUp"));
	Unit.Rename(*Away.ToString(), nullptr, REN_DontCreateRedirectors | REN_NonTransactional | REN_DoNotDirty);
	Unit.DestroyComponent();
}

void UBSCombatSubsystem::Register(UBSCombatComponent* Unit)
{
	Units.AddUnique(Unit);
}

void UBSCombatSubsystem::Unregister(UBSCombatComponent* Unit)
{
	if (auto* Net = GetWorld() ? GetWorld()->GetSubsystem<UBSNetCombatSubsystem>() : nullptr)
		Net->TakeLootPriority(Unit);
	Units.Remove(Unit);
}

void UBSCombatSubsystem::GetUnits(TArray<UBSCombatComponent*>& OutUnits) const
{
	OutUnits.Reset();
	for (const TWeakObjectPtr<UBSCombatComponent>& Unit : Units)
	{
		if (Unit.IsValid())
		{
			OutUnits.Add(Unit.Get());
		}
	}
}

void UBSCombatSubsystem::GetHostilesNear(const UBSCombatComponent* Unit, float Radius, TArray<UBSCombatComponent*>& OutUnits) const
{
	OutUnits.Reset();
	if (!Unit)
	{
		return;
	}
	// Each distance is worked out once (a footprint's gap is not cheap), then sorted by it.
	TArray<TPair<float, UBSCombatComponent*>, TInlineAllocator<32>> Found;
	for (const TWeakObjectPtr<UBSCombatComponent>& Other : Units)
	{
		if (Other.IsValid() && !Other->IsDead() && Unit->IsHostileTo(Other.Get()))
		{
			const float Distance = Unit->GetDistanceTo(Other.Get());
			if (Distance <= Radius)
			{
				Found.Add(TPair<float, UBSCombatComponent*>(Distance, Other.Get()));
			}
		}
	}
	Found.Sort([](const TPair<float, UBSCombatComponent*>& A, const TPair<float, UBSCombatComponent*>& B) { return A.Key < B.Key; });
	for (const TPair<float, UBSCombatComponent*>& Pair : Found)
	{
		OutUnits.Add(Pair.Value);
	}
}

bool UBSCombatSubsystem::IsHostileHeroNear(const UBSCombatComponent* Unit, float Radius) const
{
	if (!Unit)
	{
		return false;
	}
	for (const TWeakObjectPtr<UBSCombatComponent>& Other : Units)
	{
		const UBSCombatComponent* Hero = Other.Get();
		if (Hero && Hero->GetFaction() == EBSFaction::Heroes && !Hero->IsDead() && Unit->IsHostileTo(Hero) && Unit->GetDistanceTo(Hero) <= Radius)
		{
			return true;
		}
	}
	return false;
}

void UBSCombatSubsystem::GetHeroPositions(TArray<FVector>& OutPositions) const
{
	OutPositions.Reset();
	for (const TWeakObjectPtr<UBSCombatComponent>& Other : Units)
	{
		const UBSCombatComponent* Unit = Other.Get();
		const AActor* Owner = Unit ? Unit->GetOwner() : nullptr;
		if (Owner && Unit->GetFaction() == EBSFaction::Heroes && !Unit->IsDead())
		{
			OutPositions.Add(Owner->GetActorLocation());
		}
	}
}

FString UBSCombatSubsystem::Describe(const UBSCombatComponent* Unit)
{
	if (!Unit)
	{
		return TEXT("nobody");
	}
	const UBSCombatComponent* Aimed = Unit->GetTarget();
	return FString::Printf(TEXT("%s (level %d %s) %.0f/%.0f%s%s%s%s%s, target %s"), *Unit->GetUnitName(), Unit->GetLevel(),
		Unit->GetCreatureId().IsNone() ? *Unit->GetClassId().ToString() : *Unit->GetCreatureId().ToString(), Unit->GetHealth(), Unit->GetMaxHealth(),
		Unit->IsDead() ? TEXT(" dead") : TEXT(""), Unit->IsInCombat() ? TEXT(" in combat") : TEXT(""), Unit->IsCasting() ? TEXT(" casting") : TEXT(""),
		Unit->IsStunned() ? TEXT(" stunned") : (Unit->IsRooted() ? TEXT(" rooted") : TEXT("")), Unit->GetSpeedShare() < 1.f ? TEXT(" slowed") : TEXT(""),
		Aimed ? *Aimed->GetUnitName() : TEXT("none"));
}

// ------------------------------------------------------------------------------------------------ the player

void UBSCombatSubsystem::HookPlayer()
{
	UWorld* World = GetWorld();
	APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	if (!Pawn)
	{
		return;
	}
	if (!PlayerCombat.IsValid() || PlayerCombat->GetOwner() != Pawn)
	{
		const UBSCombatSettings* Settings = UBSCombatSettings::Get();
		const IBSHeroPawn* HeroBody = Cast<IBSHeroPawn>(Pawn);
		const FBSHeroIdentity* Hero = HeroBody ? &HeroBody->GetIdentity() : nullptr;
		const FName ClassId = (Hero && !Hero->ClassId.IsNone()) ? Hero->ClassId : Settings->DefaultClass;
		const FString Name = (Hero && !Hero->Name.IsEmpty()) ? Hero->Name : FString(TEXT("Hero"));
		UBSCombatComponent* Unit = MakeHeroUnit(Pawn, ClassId, Hero ? Hero->Level : 1, Name);
		Unit->SetIsPlayer(true);
		PlayerCombat = Unit;
		if (!bHasPlayerStart)
		{
			bHasPlayerStart = true;
			PlayerStart = Pawn->GetActorLocation();
			if (const ACharacter* Body = Cast<ACharacter>(Pawn))
			{
				PlayerStart.Z -= Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
			}
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Combat: the player is %s"), *Describe(Unit));
		OnPlayerReady.Broadcast(Unit);
	}
	// The player's new targets, for a left click in a fight (OnClickReleased).
	if (TargetsHeardOf.Get() != PlayerCombat.Get())
	{
		if (UBSCombatComponent* Old = TargetsHeardOf.Get())
		{
			Old->OnTargetChanged.RemoveDynamic(this, &UBSCombatSubsystem::HandlePlayerTargetChanged);
		}
		TargetsHeardOf = PlayerCombat;
		if (UBSCombatComponent* Unit = PlayerCombat.Get())
		{
			Unit->OnTargetChanged.AddUniqueDynamic(this, &UBSCombatSubsystem::HandlePlayerTargetChanged);
		}
	}

	// What the player does that is no fighting ends his plain attack (the people and the quests say when).
	// (Each by itself: a world with no people still has its quests' things, and the other way round.)
	if (!bHookedTalk)
	{
		if (UBSNpcSubsystem* People = UBSNpcSubsystem::Get(this))
		{
			bHookedTalk = true;
			People->OnTalkStarted.AddUniqueDynamic(this, &UBSCombatSubsystem::HandleTalkStarted);
		}
	}
	if (!bHookedThings)
	{
		if (UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(this))
		{
			bHookedThings = true;
			Quests->OnThingUsed.AddUniqueDynamic(this, &UBSCombatSubsystem::HandleThingUsed);
		}
	}

	if (HookedController.Get() != Controller)
	{
		HookedController = Controller;
		// Keys of our own on top of the controller's, taking nothing away from it.
		// Next target is the player's own key (UBSKeyMap, Tab until he changes it); Escape and the left click stay fixed.
		PlayerInput = NewObject<UEnhancedInputComponent>(Controller, TEXT("BSCombatInput"));
		PlayerInput->bBlockInput = false;
		UBSKeyMap::Bind(this, PlayerInput, EBSKey::TargetNext, ETriggerEvent::Started, this, &UBSCombatSubsystem::OnTabKey);
		PlayerInput->BindKey(EKeys::Escape, IE_Pressed, this, &UBSCombatSubsystem::OnEscapeKey).bConsumeInput = false;
		PlayerInput->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &UBSCombatSubsystem::OnClickPressed).bConsumeInput = false;
		PlayerInput->BindKey(EKeys::LeftMouseButton, IE_Released, this, &UBSCombatSubsystem::OnClickReleased).bConsumeInput = false;
		// The keys 1 to 0 are no longer combat's for the player (3 Dec 2026): the interface's action bar has a layout
		// of its own (skills and items in any place) and uses what a key's place holds (UBSUISubsystem::PressSlot,
		// which calls PressPlayerSlot with the skill's own slot, and ReleaseSlot, which calls ReleasePlayerSlot: in mixed
		// aiming a circle on the ground goes when its key is let go). OnSlotKey stays for anything that calls it by hand.
		Controller->PushInputComponent(PlayerInput);
	}
}

void UBSCombatSubsystem::HandleTalkStarted(FName NpcId, ABSNpcCharacter* Npc)
{
	if (UBSCombatComponent* Player = PlayerCombat.Get())
	{
		Player->EndAutoAttackFor(TEXT("he talks to somebody"));
		FightClickFoe.Reset();
		PressFoe.Reset();
	}
}

void UBSCombatSubsystem::HandleThingUsed(FName ObjectId, int32 Point)
{
	if (UBSCombatComponent* Player = PlayerCombat.Get())
	{
		Player->EndAutoAttackFor(TEXT("he uses a thing"));
		FightClickFoe.Reset();
		PressFoe.Reset();
	}
}

void UBSCombatSubsystem::OnTabKey()
{
	const APlayerController* Controller = HookedController.Get();
	const bool bShift = Controller && (Controller->IsInputKeyDown(EKeys::LeftShift) || Controller->IsInputKeyDown(EKeys::RightShift));
	TabTarget(bShift);
}

void UBSCombatSubsystem::OnEscapeKey()
{
	EscapePressed();
}

void UBSCombatSubsystem::OnSlotKey(FKey Key)
{
	static const FKey SlotKeys[] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine, EKeys::Zero };
	for (int32 Index = 0; Index < 10; ++Index)
	{
		if (SlotKeys[Index] == Key)
		{
			PressPlayerSlot(Index + 1);
			return;
		}
	}
}

void UBSCombatSubsystem::OnSlotKeyUp(FKey Key)
{
	static const FKey SlotKeys[] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine, EKeys::Zero };
	for (int32 Index = 0; Index < 10; ++Index)
	{
		if (SlotKeys[Index] == Key)
		{
			ReleasePlayerSlot(Index + 1);
			return;
		}
	}
}

bool UBSCombatSubsystem::PressPlayerSlot(int32 Slot)
{
	// Mixed aiming, stage 2: the key of a circle on the ground shows the circle where it would fall while it is held,
	// and the skill goes when it is let go (design/skill_trees.md, step 7).
	FBSSkillSpec Skill;
	UBSCombatComponent* Player = PlayerCombat.Get();
	if (IsMixedAim() && Player && Player->GetSkillInSlot(Slot, Skill) && Skill.Target == EBSSkillTarget::Ground)
	{
		if (Player->HeldDrawSlot() > 0)
		{
			Player->ReleaseDraw();
		}
		HeldGroundSlot = Slot;
		return true;
	}
	const EBSSkillResult Result = UsePlayerSkill(Slot);
	return Result == EBSSkillResult::Started && Player && HeldGroundSlot == 0 && Player->HoldDraw();
}

int32 UBSCombatSubsystem::GetHeldPlayerSlot() const
{
	const UBSCombatComponent* Player = PlayerCombat.Get();
	return HeldGroundSlot > 0 || !Player ? HeldGroundSlot : Player->HeldDrawSlot();
}

void UBSCombatSubsystem::ReleasePlayerSlot(int32 Slot)
{
	UBSCombatComponent* Player = PlayerCombat.Get();
	if (Player && Slot > 0 && Player->HeldDrawSlot() == Slot)
	{
		Player->ReleaseDraw();
		return;
	}
	if (Slot > 0 && HeldGroundSlot == Slot)
	{
		HeldGroundSlot = 0;
		UsePlayerSkill(Slot);
	}
}

void UBSCombatSubsystem::CancelHeldPlayerSlot()
{
	if (UBSCombatComponent* Player = PlayerCombat.Get(); Player && Player->HeldDrawSlot() > 0)
	{
		Player->CancelCast();
	}
	if (HeldGroundSlot > 0)
	{
		Note(FString::Printf(TEXT("the held key of slot %d is let go unused: its ring is taken away"), HeldGroundSlot));
		HeldGroundSlot = 0;
	}
}

void UBSCombatSubsystem::OnClickPressed()
{
	bClickHeld = true;
	ClickMoved = 0.f;
	ClickTime = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	float X = 0.f;
	float Y = 0.f;
	const APlayerController* Controller = HookedController.Get();
	bHasClickAt = Controller && Controller->GetMousePosition(X, Y);
	ClickAt = FVector2D(X, Y);
	// The foe he fights as the button goes down: what a click in a fight is judged against (OnClickReleased).
	// (A click still to be judged keeps the foe it was judged against: two quick clicks are judged against the first's.)
	const UBSCombatComponent* Player = PlayerCombat.Get();
	PressFoe = FightClickFoe.IsValid() ? FightClickFoe.Get() : ((Player && Player->IsAutoAttacking()) ? Player->GetTarget() : nullptr);
}

void UBSCombatSubsystem::OnClickReleased()
{
	if (!bClickHeld)
	{
		return;
	}
	bClickHeld = false;
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const double Held = (GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0) - ClickTime;
	// A click, not a drag: short, and the pointer stayed where it was.
	if (bHasClickAt && Held <= Settings->ClickSeconds && ClickMoved <= Settings->ClickPixels)
	{
		// A click on the interface's own (the prompt over the action bar) chooses nobody who stands behind it.
		const FVector2f At(ClickAt);
		if (NoClickBox.Max.X > NoClickBox.Min.X && At.X >= NoClickBox.Min.X && At.X < NoClickBox.Max.X && At.Y >= NoClickBox.Min.Y && At.Y < NoClickBox.Max.Y)
		{
			return;
		}
		LastClickFrame = GFrameCounter;

		// A click in a fight. The click is heard by combat, the people, the interface and the camera,
		// in an order nobody promises, and what it chose is known two frames on (JudgeFightClick):
		//   - the foe itself (its body, or its name plate): nothing changes, the fight goes on;
		//   - somebody else (a creature, a person, a name plate): he is the target now, and the plain attack on the old
		//     foe is over; the new one is attacked only the way he always was, by a right click or a skill. Until the
		//     judgement no swing begins (HandlePlayerTargetChanged holds it);
		//   - nobody and nothing (the ground, a wall, a house, the sky): the interface lets the target go in the next
		//     frame (UBSUISubsystem::NoteWorldClick), and the plain attack ends with it (UBSCombatComponent::SetTarget);
		//   - a thing of a quest: the interface makes it what F uses and keeps the target, so the foe is let go here (a
		//     name plate of the foe that stands over a thing is taken for the thing: the plate is the interface's to know).
		// A press taken by a window, the action bar or the target frame never reaches the game; a drag (the camera, or
		// steering with the right button) is no click. A cast pressed by a key goes on to its own end on the foe it was
		// aimed at; one the plain attack began ends with the attack.
		UBSCombatComponent* Player = PlayerCombat.Get();
		UBSCombatComponent* Foe = PressFoe.Get();
		PressFoe.Reset();
		const bool bFight = Player && Foe && CVarBSOldWayClick.GetValueOnGameThread() == 0;
		if (bFight)
		{
			BeginFightClick(Player, Foe);
		}

		bLastClickTook = SelectAtScreen(static_cast<float>(ClickAt.X), static_cast<float>(ClickAt.Y));

		FName ThingId;
		int32 Point = 0;
		const UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(this);
		bFightClickThing = bFight && (bFightClickThing || (!bLastClickTook && Quests && Quests->FindThingAtScreen(static_cast<float>(ClickAt.X), static_cast<float>(ClickAt.Y), ThingId, Point)));
	}
}

void UBSCombatSubsystem::BeginFightClick(UBSCombatComponent* Player, UBSCombatComponent* Foe)
{
	const bool bPending = FightClickFoe.IsValid();
	FightClickFoe = Foe;
	FightClickFrame = GFrameCounter;
	FightClickOrders = bPending ? FightClickOrders : Player->GetAttackOrders();
	// (A handler that heard the click first may have chosen another already.)
	bFightClickChose = (bPending && bFightClickChose) || Player->GetTarget() != Foe;
	bFightClickThing = bPending && bFightClickThing;
	Player->HoldAutoAttack(FightClickFrame + 2, bPending);
}

bool UBSCombatSubsystem::BeginFightClickForTest(bool bOnThing)
{
	// The foe as OnClickPressed takes it: a click still to be judged keeps its own, else the one he attacks now.
	UBSCombatComponent* Player = PlayerCombat.Get();
	UBSCombatComponent* Foe = FightClickFoe.IsValid() ? FightClickFoe.Get() : ((Player && Player->IsAutoAttacking()) ? Player->GetTarget() : nullptr);
	if (!Player || !Foe || CVarBSOldWayClick.GetValueOnGameThread() != 0)
	{
		return false;
	}
	LastClickFrame = GFrameCounter;
	bLastClickTook = false;
	BeginFightClick(Player, Foe);
	bFightClickThing = bFightClickThing || bOnThing;
	return true;
}

void UBSCombatSubsystem::HandlePlayerTargetChanged(UBSCombatComponent* Unit, UBSCombatComponent* NewTarget)
{
	// Within a click's own frames, while he fought: the click chose somebody else. No swing begins until the judgement.
	const UBSCombatComponent* Foe = FightClickFoe.Get();
	if (!Foe || NewTarget == Foe || !Unit || Unit != PlayerCombat.Get() || GFrameCounter > FightClickFrame + 1)
	{
		return;
	}
	bFightClickChose = true;
	Unit->HoldAutoAttack(FightClickFrame + 2, true);
}

void UBSCombatSubsystem::JudgeFightClick()
{
	UBSCombatComponent* Foe = FightClickFoe.Get();
	if (!Foe || GFrameCounter <= FightClickFrame + 1)
	{
		return;
	}
	FightClickFoe.Reset();
	UBSCombatComponent* Player = PlayerCombat.Get();
	if (!Player)
	{
		return;
	}
	// Online, on a client, the server counts the orders (a skill it started, an attack it switched on, which it may
	// refuse): the judgement goes there whatever this machine counted (UBSCombatComponent::EndAutoAttackForClick).
	if (!Player->AsksServer() && Player->GetAttackOrders() != FightClickOrders)
	{
		// An attack ordered after the click (a right click, a skill) is the player's newest word: it stays.
	}
	else if (Player->GetTarget() != Foe)
	{
		// Somebody else, or nobody: the attack on the old foe is over (a cast it began with it).
		Player->EndAutoAttackForClick(false);
	}
	else if (bFightClickChose)
	{
		// Another body was chosen first and the foe again after it: the click was on the foe's name plate, which stood
		// over that body (FBSPlayCamera::TickPlate). The fight goes on.
		if (!Player->IsAutoAttacking() && !Player->IsDead() && !Foe->IsDead())
		{
			Player->SetAutoAttack(true);
		}
		Note(FString::Printf(TEXT("Click: %s was chosen again in the same click (its name plate): the fight goes on"), *Foe->GetUnitName()));
	}
	else if (bFightClickThing)
	{
		const FString Name = Foe->GetUnitName();
		Player->EndAutoAttackForClick(true);
		Note(FString::Printf(TEXT("Click on a thing of a quest in a fight: %s is let go"), *Name));
	}
	Player->HoldAutoAttack(0);
	bFightClickChose = false;
	bFightClickThing = false;
}

bool UBSCombatSubsystem::TabTarget(bool bBackwards)
{
	UBSCombatComponent* Player = PlayerCombat.Get();
	const APlayerController* Controller = HookedController.Get();
	if (!Player || !Controller || Player->IsDead())
	{
		return false;
	}
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	TArray<UBSCombatComponent*> Near;
	GetHostilesNear(Player, Settings->TabRange, Near);

	// In front: within the cone round where the camera looks.
	const FVector Forward = FRotator(0.f, Controller->GetControlRotation().Yaw, 0.f).Vector();
	const float MinCosine = FMath::Cos(FMath::DegreesToRadians(Settings->TabHalfAngle));
	TArray<UBSCombatComponent*> InFront;
	for (UBSCombatComponent* Unit : Near)
	{
		const FVector To = (Unit->GetUnitLocation() - Player->GetUnitLocation()).GetSafeNormal2D();
		if (To.IsNearlyZero() || FVector::DotProduct(Forward, To) >= MinCosine)
		{
			InFront.Add(Unit);
		}
	}
	if (InFront.Num() == 0)
	{
		Note(TEXT("Tab: nothing hostile in front"));
		return false;
	}
	const int32 Current = InFront.Find(Player->GetTarget());
	const int32 Next = Current == INDEX_NONE ? 0 : (Current + (bBackwards ? InFront.Num() - 1 : 1)) % InFront.Num();
	Player->SetTarget(InFront[Next]);
	Note(FString::Printf(TEXT("Tab: target %s, %d in front"), *InFront[Next]->GetUnitName(), InFront.Num()));
	return true;
}

bool UBSCombatSubsystem::SelectAtScreen(float X, float Y)
{
	UBSCombatComponent* Player = PlayerCombat.Get();
	if (!Player || !HookedController.IsValid() || !GetWorld())
	{
		return false;
	}
	UBSCombatComponent* Found = UnitAtScreen(X, Y);
	if (!Found)
	{
		Note(FString::Printf(TEXT("Click at %.0f %.0f: nobody there"), X, Y));
		return false;
	}
	Player->SetTarget(Found);
	Note(FString::Printf(TEXT("Click at %.0f %.0f: target %s"), X, Y, *Found->GetUnitName()));
	return true;
}

UBSCombatComponent* UBSCombatSubsystem::UnitAtScreen(float X, float Y) const
{
	const UBSCombatComponent* Player = PlayerCombat.Get();
	const APlayerController* Controller = HookedController.Get();
	const UWorld* World = GetWorld();
	if (!Player || !Controller || !World)
	{
		return nullptr;
	}
	UBSCombatComponent* Found = nullptr;

	// What the click's ray passes through first, the player's own body aside.
	FVector Origin;
	FVector Direction;
	if (Controller->DeprojectScreenPositionToWorld(X, Y, Origin, Direction))
	{
		TArray<FHitResult> Hits;
		FCollisionQueryParams Params(TEXT("BSCombatClick"), false, Player->GetOwner());
		World->LineTraceMultiByObjectType(Hits, Origin, Origin + Direction * 20000.0, FCollisionObjectQueryParams(ECC_Pawn), Params);
		Hits.Sort([](const FHitResult& A, const FHitResult& B) { return A.Distance < B.Distance; });
		for (const FHitResult& Hit : Hits)
		{
			UBSCombatComponent* Unit = GetCombatOf(Hit.GetActor());
			if (Unit && Unit != Player)
			{
				Found = Unit;
				break;
			}
		}
	}
	// A near miss counts, and so does a body that lies dead and has no capsule to hit.
	if (!Found)
	{
		double Best = FMath::Square(48.0);
		for (const TWeakObjectPtr<UBSCombatComponent>& Unit : Units)
		{
			FVector2D At;
			if (Unit.IsValid() && Unit.Get() != Player && Controller->ProjectWorldLocationToScreen(Unit->GetUnitLocation(), At))
			{
				const double Distance = FVector2D::DistSquared(At, FVector2D(X, Y));
				if (Distance < Best)
				{
					Best = Distance;
					Found = Unit.Get();
				}
			}
		}
	}
	return Found;
}

void UBSCombatSubsystem::EscapePressed()
{
	if (UBSCombatComponent* Player = PlayerCombat.Get())
	{
		if (Player->IsCasting())
		{
			Player->CancelCast();
		}
		else if (!Player->AskEscape())   // (online: a cast of his request may run on the server, not shown here yet)
		{
			Player->SetAutoAttack(false);
			Player->ClearTarget();
			Note(TEXT("Escape: no target"));
		}
	}
}

void UBSCombatSubsystem::ClearPlayerTarget()
{
	if (UBSCombatComponent* Player = PlayerCombat.Get())
	{
		Player->SetAutoAttack(false);
		Player->ClearTarget();
	}
}

EBSSkillResult UBSCombatSubsystem::UsePlayerSkill(int32 Slot)
{
	UBSCombatComponent* Player = PlayerCombat.Get();
	if (!Player)
	{
		return EBSSkillResult::NoSuchSkill;
	}
	if (IsMixedAim())
	{
		const FString Found = AimPlayerSkill(Slot);
		if (!Found.IsEmpty())
		{
			Note(FString::Printf(TEXT("Mixed aim, slot %d: %s"), Slot, *Found));
		}
	}
	LastPlayerSkillResult = Player->UseSkill(Slot);
	++PlayerSkillUses;
	return LastPlayerSkillResult;
}

void UBSCombatSubsystem::ClearGroundEffectsForTest(const UBSCombatComponent* Source)
{
	GroundEffects.RemoveAll([Source](const FGroundEffect& Effect) { return Effect.Source.Get() == Source; });
}

bool UBSCombatSubsystem::PressSlotKeyForTest(int32 Slot, bool bDown, EBSSkillResult& OutResult)
{
	if (Slot < 1 || Slot > 10)
	{
		return false;
	}
	const int32 Before = PlayerSkillUses;
	// As the bar's key does on a bar the player has not changed (UBSUISubsystem::PressSlot and ReleaseSlot: the place of
	// a key holds the skill of that slot).
	if (bDown)
	{
		PressPlayerSlot(Slot);
	}
	else
	{
		ReleasePlayerSlot(Slot);
	}
	OutResult = LastPlayerSkillResult;
	return PlayerSkillUses != Before;
}

// ------------------------------------------------------------------------------------------------ mixed aiming

bool UBSCombatSubsystem::IsMixedAim()
{
	return UBSCombatUserSettings::Get()->bMixedAim;
}

void UBSCombatSubsystem::SetMixedAim(bool bMixed)
{
	UBSCombatUserSettings::Get()->bMixedAim = bMixed;
	UBSCombatUserSettings::Get()->SaveConfig();
}

bool UBSCombatSubsystem::PointerOverWorld(FVector2D& OutAt) const
{
	if (TestPointer.IsSet())
	{
		// A test's pointer; one at a negative X is a pointer that is not over the world (on the interface, or hidden).
		OutAt = TestPointer.GetValue();
		return OutAt.X >= 0.0;
	}
	const APlayerController* Controller = HookedController.Get();
	float X = 0.f;
	float Y = 0.f;
	// The game hides the pointer while a button turns the camera; then the order falls through to the next step.
	if (!Controller || !Controller->bShowMouseCursor || !Controller->GetMousePosition(X, Y))
	{
		return false;
	}
	if (NoClickBox.Max.X > NoClickBox.Min.X && X >= NoClickBox.Min.X && X < NoClickBox.Max.X && Y >= NoClickBox.Min.Y && Y < NoClickBox.Max.Y)
	{
		return false;
	}
	OutAt = FVector2D(X, Y);
	return true;
}

bool UBSCombatSubsystem::GroundAtScreen(float X, float Y, FVector& OutPoint) const
{
	const APlayerController* Controller = HookedController.Get();
	const UWorld* World = GetWorld();
	const UBSCombatComponent* Player = PlayerCombat.Get();
	FVector Origin;
	FVector Direction;
	if (!Controller || !World || !Controller->DeprojectScreenPositionToWorld(X, Y, Origin, Direction))
	{
		return false;
	}
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("BSCombatAimGround"), false, Player ? Player->GetOwner() : nullptr);
	if (World->LineTraceSingleByObjectType(Hit, Origin, Origin + Direction * 20000.0, FCollisionObjectQueryParams(ECC_WorldStatic), Params))
	{
		OutPoint = Hit.ImpactPoint;
		return true;
	}
	return false;
}

UBSCombatComponent* UBSCombatSubsystem::FindSoftTarget(const FBSSkillSpec& Skill) const
{
	const UBSCombatComponent* Player = PlayerCombat.Get();
	const AActor* Owner = Player ? Player->GetOwner() : nullptr;
	if (!Owner)
	{
		return nullptr;
	}
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const FVector Facing = Owner->GetActorForwardVector().GetSafeNormal2D();
	// Those it could take, and their angles; then of those within the tie's few degrees of the smallest angle, the nearest
	// (the judge's second read, 3 Dec 2026: the tie is measured from the smallest, not from whichever came first).
	struct FCandidate
	{
		UBSCombatComponent* Unit;
		float Angle;
		float Distance;
	};
	TArray<FCandidate, TInlineAllocator<8>> Candidates;
	float Smallest = TNumericLimits<float>::Max();
	for (const TWeakObjectPtr<UBSCombatComponent>& Each : Units)
	{
		UBSCombatComponent* Unit = Each.Get();
		if (!Unit || Unit == Player)
		{
			continue;
		}
		// The angle first, then the reach and the sight (a trace), only for those in front.
		const FVector To = (Unit->GetUnitLocation() - Player->GetUnitLocation()).GetSafeNormal2D();
		const float Angle = To.IsNearlyZero() ? 0.f : FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(FVector::DotProduct(Facing, To)), -1.f, 1.f)));
		if (Angle > Settings->SoftTargetHalfAngle || !Player->CouldAimAt(Skill, Unit))
		{
			continue;
		}
		Candidates.Add({ Unit, Angle, Player->GetDistanceTo(Unit) });
		Smallest = FMath::Min(Smallest, Angle);
	}
	UBSCombatComponent* Best = nullptr;
	float BestDistance = 0.f;
	for (const FCandidate& Candidate : Candidates)
	{
		if (Candidate.Angle <= Smallest + Settings->SoftTargetTieDegrees && (!Best || Candidate.Distance < BestDistance))
		{
			Best = Candidate.Unit;
			BestDistance = Candidate.Distance;
		}
	}
	return Best;
}

FString UBSCombatSubsystem::AimPlayerSkill(int32 Slot)
{
	UBSCombatComponent* Player = PlayerCombat.Get();
	const AActor* Owner = Player ? Player->GetOwner() : nullptr;
	FBSSkillSpec Skill;
	if (!Owner || !Player->GetSkillInSlot(Slot, Skill))
	{
		return FString();
	}
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const FVector Facing = Owner->GetActorForwardVector().GetSafeNormal2D();
	auto WithinHelp = [&](const UBSCombatComponent* Unit)
	{
		const FVector To = (Unit->GetUnitLocation() - Player->GetUnitLocation()).GetSafeNormal2D();
		return To.IsNearlyZero() || FVector::DotProduct(Facing, To) >= FMath::Cos(FMath::DegreesToRadians(Settings->AimHelpHalfAngle));
	};
	FVector2D Pointer;
	const bool bPointer = PointerOverWorld(Pointer);
	UBSCombatComponent* Under = bPointer ? UnitAtScreen(static_cast<float>(Pointer.X), static_cast<float>(Pointer.Y)) : nullptr;
	UBSCombatComponent* Chosen = Player->GetTarget();
	FBSSkillAim Aim;
	FString Found;
	switch (Skill.Target)
	{
	case EBSSkillTarget::Enemy:
	{
		// 1. A target the player chose always wins; one the game picked, only while this skill can be used on it.
		if (Chosen && (!Player->IsTargetPicked() || Player->CouldAimAt(Skill, Chosen)))
		{
			break;
		}
		// 2. The enemy under the pointer. 3. The soft target.
		UBSCombatComponent* Unit = (Under && Player->CouldAimAt(Skill, Under) && WithinHelp(Under)) ? Under : nullptr;
		const TCHAR* How = TEXT("under the pointer");
		if (!Unit)
		{
			Unit = FindSoftTarget(Skill);
			How = TEXT("the soft target");
		}
		if (Unit)
		{
			Player->PickTarget(Unit);
			Found = FString::Printf(TEXT("%s picks %s, %s"), *Skill.Name, *Unit->GetUnitName(), How);
			break;
		}
		// None: a blow swings anyway, a dash goes ahead (a picked target that will not do is let go first); the rest are refused.
		if ((Skill.NoTarget == EBSNoTarget::FreeSwing && Skill.CastTime <= 0.f) || Skill.NoTarget == EBSNoTarget::Ahead)
		{
			if (Chosen)
			{
				Player->ClearTarget();
			}
			Aim.bFreeSwing = Skill.NoTarget == EBSNoTarget::FreeSwing;
			Aim.bAhead = Skill.NoTarget == EBSNoTarget::Ahead;
			Found = FString::Printf(TEXT("%s finds nobody: %s"), *Skill.Name, Aim.bFreeSwing ? TEXT("a free swing") : TEXT("straight ahead"));
		}
		break;
	}
	case EBSSkillTarget::AllyOrSelf:
		// The chosen friend in reach comes first (CheckSkill); then the friend under the pointer; then the hero.
		if (Under && Under != Player && !Under->IsDead() && !Player->IsHostileTo(Under) && Under->GetFaction() == Player->GetFaction())
		{
			Aim.Unit = Under;
			Found = FString::Printf(TEXT("%s: %s under the pointer"), *Skill.Name, *Under->GetUnitName());
		}
		break;
	case EBSSkillTarget::Cone:
	case EBSSkillTarget::Line:
	{
		// Along the facing; the chosen foe, else the one under the pointer, turns it within the help angle.
		UBSCombatComponent* Foe = (Chosen && Player->IsHostileTo(Chosen)) ? Chosen : (Under && Player->IsHostileTo(Under) ? Under : nullptr);
		if (Foe && WithinHelp(Foe))
		{
			Aim.Unit = Foe;
			Found = FString::Printf(TEXT("%s turns to %s"), *Skill.Name, *Foe->GetUnitName());
		}
		break;
	}
	case EBSSkillTarget::Ground:
		// 1. Under the target in reach (UseSkill keeps it so). 2. The mouse's ground point, pulled in to the reach and
		// seen from the hero. 3. A point ahead, or the hero's own feet.
		Aim.bHasPoint = FindGroundAim(Skill, Aim.Point, &Found);
		break;
	default:
		break;
	}
	Player->SetNextAim(Aim);
	return Found;
}

bool UBSCombatSubsystem::FindGroundAim(const FBSSkillSpec& Skill, FVector& OutPoint, FString* OutHow) const
{
	const UBSCombatComponent* Player = PlayerCombat.Get();
	const AActor* Owner = Player ? Player->GetOwner() : nullptr;
	const UWorld* World = GetWorld();
	if (!Owner || !World)
	{
		return false;
	}
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const FVector Feet = Player->GetUnitLocation();
	const FVector Facing = Owner->GetActorForwardVector().GetSafeNormal2D();
	// Each place in its order must be ground and must be seen from the hero (the judge's read, 3 Dec 2026): a place that
	// is not falls through to the next, and the last is his feet (the callers' own).
	auto Seen = [&](const FVector& At)
	{
		return IsGroundSeenFrom(*Player, At);
	};
	FVector2D Pointer;
	FVector Point;
	if (PointerOverWorld(Pointer) && GroundAtScreen(static_cast<float>(Pointer.X), static_cast<float>(Pointer.Y), Point))
	{
		const FVector Flat = FVector(Point.X - Feet.X, Point.Y - Feet.Y, 0.0);
		bool bGround = true;
		if (Flat.Size() > Skill.Range && Skill.Range > 0.f)
		{
			Point = Feet + Flat.GetSafeNormal() * Skill.Range;
			bGround = TraceGround(Point, Point);
		}
		if (bGround && Seen(Point))
		{
			OutPoint = Point;
			if (OutHow)
			{
				*OutHow = FString::Printf(TEXT("%s at the pointer's ground, %.0f cm away"), *Skill.Name, FVector::Dist2D(Feet, Point));
			}
			return true;
		}
	}
	if (Skill.NoTarget == EBSNoTarget::Ahead)
	{
		FVector Ahead = Feet + Facing * FMath::Min(Settings->AheadDistance, Skill.Range > 0.f ? Skill.Range : Settings->AheadDistance);
		if (TraceGround(Ahead, Ahead) && Seen(Ahead))
		{
			OutPoint = Ahead;
			if (OutHow)
			{
				*OutHow = FString::Printf(TEXT("%s ahead"), *Skill.Name);
			}
			return true;
		}
	}
	return false;
}

bool UBSCombatSubsystem::IsGroundSeenFrom(const UBSCombatComponent& Unit, const FVector& At) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	FCollisionQueryParams Params(TEXT("BSCombatAimSight"), false, Unit.GetOwner());
	FHitResult Hit;
	return !World->LineTraceSingleByChannel(Hit, Unit.GetUnitLocation() + FVector(0.0, 0.0, 60.0), At + FVector(0.0, 0.0, 50.0), ECC_Visibility, Params);
}

bool UBSCombatSubsystem::GetHeldGroundAim(FVector& OutPoint, float& OutRadius) const
{
	const UBSCombatComponent* Player = PlayerCombat.Get();
	FBSSkillSpec Skill;
	if (HeldGroundSlot <= 0 || !IsMixedAim() || !Player || Player->IsDead() || !Player->GetSkillInSlot(HeldGroundSlot, Skill))
	{
		return false;
	}
	OutRadius = Skill.Radius;
	// As UseSkill will have it: under the chosen target in reach; else the pointer's ground or ahead; else his feet.
	const UBSCombatComponent* Chosen = Player->GetTarget();
	if (Chosen && !Chosen->IsDead() && (Skill.Range <= 0.f || Player->GetDistanceTo(Chosen) <= Skill.Range))
	{
		OutPoint = Chosen->GetUnitLocation();
		return true;
	}
	if (!FindGroundAim(Skill, OutPoint))
	{
		OutPoint = Player->GetUnitLocation();
	}
	return true;
}

UBSCombatComponent* UBSCombatSubsystem::GetShownSoftTarget() const
{
	const UBSCombatComponent* Player = PlayerCombat.Get();
	FBSSkillSpec First;
	if (!IsMixedAim() || !Player || Player->IsDead() || Player->GetTarget() || !Player->GetSkillInSlot(1, First))
	{
		return nullptr;
	}
	// The ring is drawn every frame; the scan behind it is made at most ten times a second.
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	if (Now < ShownSoftTargetAt || Now - ShownSoftTargetAt >= 0.1)
	{
		ShownSoftTarget = FindSoftTarget(First);
		ShownSoftTargetAt = Now;
	}
	UBSCombatComponent* Shown = ShownSoftTarget.Get();
	return (Shown && !Shown->IsDead()) ? Shown : nullptr;
}

// ------------------------------------------------------------------------------------------------ hits, deaths, coming back

void UBSCombatSubsystem::LaunchProjectile(UBSCombatComponent* Source, const FBSPendingHit& Hit, float Speed)
{
	UWorld* World = GetWorld();
	UBSCombatComponent* Target = Hit.Target.Get();
	if (!World || !Source || !Target)
	{
		return;
	}
	const FVector From = Source->GetUnitLocation() + FVector(0.f, 0.f, 30.f);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ABSProjectile* Projectile = World->SpawnActor<ABSProjectile>(ABSProjectile::StaticClass(), From, (Target->GetUnitLocation() - From).Rotation(), Params);
	if (!Projectile)
	{
		Source->LandHit(Hit);
		return;
	}
	Projectile->Launch(Source, Hit, Speed);
	if (Source && Source->IsPlayer() && Hit.Skill.Id == TEXT("sk_drawn_shot"))
	{
		Note(FString::Printf(TEXT("Drawn Shot launched, base %.2f to %.2f"), Hit.Skill.DamageMin, Hit.Skill.DamageMax));
	}
	OnProjectileLaunched.Broadcast(Source, Target, Hit.Skill.Id, Projectile);
	FBSShotFlight Shot;
	Shot.Source = Source;
	Shot.Target = Target;
	Shot.SkillId = Hit.Skill.Id;
	Shot.Speed = Speed;
	Shot.From = From;
	OnShotLaunched.Broadcast(Shot);
}

void UBSCombatSubsystem::LaunchAimed(UBSCombatComponent* Source, UBSCombatComponent* Meant, FName SkillId, const FVector& From, const FVector& Aim, float Speed, float Range, float Factor)
{
	UWorld* World = GetWorld();
	if (!World || !Source)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ABSProjectile* Projectile = World->SpawnActor<ABSProjectile>(ABSProjectile::StaticClass(), From, (Aim - From).Rotation(), Params))
	{
		Projectile->LaunchAimed(Source, Meant, SkillId, Aim, Speed, Range, Factor);
		OnProjectileLaunched.Broadcast(Source, Meant, SkillId, Projectile);
		FBSShotFlight Shot;
		Shot.Source = Source;
		Shot.Target = Meant;
		Shot.SkillId = SkillId;
		Shot.Speed = Speed;
		Shot.bAimed = true;
		Shot.From = From;
		Shot.Aim = Aim;
		Shot.Range = Range;
		OnShotLaunched.Broadcast(Shot);
	}
}

void UBSCombatSubsystem::NoteDeath(UBSCombatComponent* Unit, UBSCombatComponent* Killer)
{
	if (Unit && Unit->GetFaction() == EBSFaction::Heroes && FBSNet::RunsWorldRules(GetWorld()))
		ABSGameState::ApplyGearWear(Unit);
	UBSDuelRules::ResolveKill(Killer, Unit);
	auto* NetCombat = GetWorld()->GetSubsystem<UBSNetCombatSubsystem>();
	const bool bOwnerPriority = NetCombat && NetCombat->TakeLootPriority(Unit);
	Note(FString::Printf(TEXT("%s dies%s%s"), *Unit->GetUnitName(), Killer ? TEXT(", killed by ") : TEXT(""), Killer ? *Killer->GetUnitName() : TEXT("")));
	// Online a creature is the kill of the hero who struck it first (the rule of 3 Dec 2026, the classic way),
	// not of whoever lands the last blow, and stays his while the fight lasts, though he died in it. Single player stays
	// as it was.
	UBSCombatComponent* Tagged = nullptr;
	if (!FBSNet::IsSinglePlayer(GetWorld()) && Unit->GetCreatureSpec())
	{
		Tagged = Unit->GetTagger();
		if (Tagged && Tagged != Killer)
		{
			Note(FString::Printf(TEXT("%s struck %s first: the kill is his"), *Tagged->GetUnitName(), *Unit->GetUnitName()));
			Killer = Tagged;
		}
	}
	// One who fights for another's party (an AI player in the player's party) kills for it: the kill, its experience,
	// its loot and its count in a quest are the party leader's.
	// (Online only an AI player who fills a place fights for another; asked by his unit too, which says so to its end.)
	if (Killer && !FBSNet::IsSinglePlayer(GetWorld()) && (Killer->GetCreditTo() || FBSPartyQuestion::IsFiller(GetWorld(), Killer->GetOwner())))
	{
		// Online he fills a place in real players' party (piece Z, 13 Dec 2026): the kill is the one's of them who is there
		// for it, alive and within the party's KillShareRadius, in the party's order (its leader first). With none of
		// them there it is nobody's: no experience, no loot, no count in a quest for one who is far away.
		TArray<AActor*> There;
		FBSPartyQuestion::MembersNear(GetWorld(), Killer->GetOwner(), Unit->GetUnitLocation(), FBSPartyQuestion::KillShareRadius(), There);
		UBSCombatComponent* For = nullptr;
		for (const AActor* Hero : There)
		{
			UBSCombatComponent* Member = GetCombatOf(Hero);
			if (Member && !Member->IsDead())
			{
				For = Member;
				break;
			}
		}
		Note(FString::Printf(TEXT("%s fills a place in a party: the kill is %s"), *Killer->GetUnitName(), For ? *(For->GetUnitName() + TEXT("'s")) : TEXT("nobody's, no player of it is there")));
		Killer = For;
	}
	else if (Killer && Killer->GetCreditTo() && Unit != Killer->GetCreditTo())
	{
		Note(FString::Printf(TEXT("%s fights for %s: the kill is %s's"), *Killer->GetUnitName(), *Killer->GetCreditTo()->GetUnitName(), *Killer->GetCreditTo()->GetUnitName()));
		Killer = Killer->GetCreditTo();
	}
	OnUnitDied.Broadcast(Unit, Killer);
	if (Killer && Killer->IsPlayer())
	{
		++PlayerKills;
		if (!Unit->GetCreatureId().IsNone())
		{
			++PlayerKillsByKind.FindOrAdd(Unit->GetCreatureId());
		}
	}

	// A hero who kills a creature gets its experience and what it carried. Online the hero whose tag it bore gets them
	// though he died in the fight (only he: not one the kill passed to).
	const bool bByTag = Tagged && Killer == Tagged;
	const FBSCreatureSpec* Creature = Unit->GetCreatureSpec();
	if (Creature && Killer && !Killer->GetCreatureSpec() && (!Killer->IsDead() || bByTag))
	{
		// Online the kill is its owner's party's too (the rule of 3 Dec 2026, and its rule of 9 Dec 2026;
		// Party/BSPartySubsystem.h): the members alive within the party's KillShareRadius of it, its owner among them
		// only so, share its experience equally at the share for the owner's level, and each counts it for his quests
		// (OnKillShared); its loot goes to one of them in turn, in the party's order. When none of them is there (its
		// owner alone, or dead with nobody of his near), the kill is its owner's alone, as single player's always is.
		TArray<UBSCombatComponent*, TInlineAllocator<FBSPartyRules::MostMembers>> Takers;
		TArray<AActor*> Near;
		if (!FBSNet::IsSinglePlayer(GetWorld()))
		{
			FBSPartyQuestion::MembersNear(GetWorld(), Killer->GetOwner(), Unit->GetUnitLocation(), FBSPartyQuestion::KillShareRadius(), Near);
			for (AActor* Hero : Near)
			{
				UBSCombatComponent* Member = GetCombatOf(Hero);
				if (Member && !Member->IsDead() && !Member->GetCreatureSpec())
				{
					Takers.Add(Member);
				}
			}
		}
		const bool bShared = Takers.Num() > 1 || (Takers.Num() == 1 && Takers[0] != Killer);
		if (Takers.Num() == 0)
		{
			Takers.Add(Killer);
		}
		// What a kill teaches: the creature's own number (its size and danger, creatures.json "xp"), more for one above
		// the killer's level and less, down to nothing, for one below (board-001: FBSCombatData::KillExperienceShare);
		// a worn thing may add to it (a quest's reward is changed only by "experience from quests"). Shared, each has an
		// equal part of it, normally by the owner's level, rounded down (a split makes no experience), and his own worn things
		// add to his part.
		// In synced groups use the highest present level for the kill and help lower levels catch up.
		const bool bShareXP = ABSGameState::Rule(this, TEXT("share_xp"), 1) != 0;
		const bool bSplit = bShareXP && Takers.Num() > 1;
		const bool bSync = bSplit && ABSGameState::Rule(this, TEXT("sync_group"), 0);
		int32 RewardLevel = Killer->GetLevel();
		if (bSync)
		{
			RewardLevel = 1;
			for (const UBSCombatComponent* Member : Takers) RewardLevel = FMath::Max(RewardLevel, Member->GetLevel());
		}
		float Share = Data.KillExperienceShare(Unit->GetLevel(), RewardLevel);
		if (Unit->GetLevel() < RewardLevel)
			Share *= 1.f - ABSGameState::Rule(this, TEXT("lower_penalty"), 0) / 100.f;
		const float EliteScale = Creature->RuleScale(this, EBSCreatureStat::Experience);
		const float Part = static_cast<float>(Creature->Experience) * Share * EliteScale / (bShareXP ? static_cast<float>(Takers.Num()) : 1.f);
		// (Rounded down only when it is split: one taker, the owner or a member alone, has it whole, rounded as always.)
		const float Catchup = bSync ? ABSGameState::Rule(this, TEXT("catchup"), 50) / 100.f : 0.f;
		auto PartFor = [bSplit, Part, RewardLevel, Catchup](const UBSCombatComponent* Member)
		{
			const float Worth = Part * Member->GetKillExperienceFactor() * (Member->GetLevel() < RewardLevel ? 1.f + Catchup : 1.f);
			if (Worth >= static_cast<float>(MAX_int32)) return MAX_int32;
			return bSplit ? FMath::FloorToInt32(Worth + 0.001f) : FMath::RoundToInt32(Worth);
		};
		const bool bKillerTakes = Takers.Contains(Killer);
		const int32 KillerLevel = Killer->GetLevel();
		const int32 Gained = bKillerTakes ? Killer->GiveExperience(PartFor(Killer), Creature->Name, UBSCombatComponent::EExperienceSource::Combat) : 0;
		if (Creature->Experience > 0)
		{
			Note(FString::Printf(TEXT("%s (level %d) killed by %s (level %d): %d x %.2f%s x %.2f before world rules, %d experience granted"), *Unit->GetUnitName(), Unit->GetLevel(),
				*Killer->GetUnitName(), KillerLevel, Creature->Experience, Share,
				bShared ? *FString::Printf(TEXT(" / %d (shared)"), Takers.Num()) : TEXT(""), Killer->GetKillExperienceFactor(), Gained));
		}
		if (Killer->IsPlayer())
		{
			const int32 Count = LastKillExperience.Count + 1;
			LastKillExperience = { Unit->GetCreatureId(), Unit->GetLevel(), KillerLevel, Creature->Experience, Share, Killer->GetKillExperienceFactor(), Gained, Count };
		}
		// An accessory's "health back on a kill" (acc-001): a share of his greatest health, as a heal of his own.
		static const FName KillHealSkill(TEXT("kill_heal"));
		// (online piece K) On a server, for an online test (BSNetRequests): the creatures each hero killed, so that a test
		// knows the kill happened before it reads what the kill gave back.
		const UWorld* World = GetWorld();
		const bool bServerCounts = !FBSNet::IsSinglePlayer(World) && !FBSNet::IsJoinedClient(World);
		if (bServerCounts)
		{
			FBSNetRequests::CountFor(TEXT("combat.kills"), Killer->GetOwner());
		}
		const float KillHeal = Killer->GetKillHeal();
		if (KillHeal > 0.f)
		{
			const float HealthBefore = Killer->GetHealth();
			Killer->ApplyHeal(KillHeal, Killer, KillHealSkill);
			// (online piece K) Counted on a server for an online test (BSNetRequests): the health it gave back (what the
			// heal moved, whole points), in all and, in a game started for tests, under his name.
			if (bServerCounts)
			{
				// (Any health it moved counts at least 1, so that a stray heal of a fraction never reads as none.)
				const float Moved = Killer->GetHealth() - HealthBefore;
				const int32 Given = Moved > 0.f ? FMath::Max(FMath::RoundToInt32(Moved), 1) : 0;
				FBSNetRequests::Count(TEXT("combat.kill_heal_given"), Given);
				const FString Name = FBSNetTools::TestsAllowed() ? FBSNetRequests::HeroCountName(Killer->GetOwner()) : FString();
				if (!Name.IsEmpty())
				{
					FBSNetRequests::Count(*(FString(TEXT("combat.kill_heal_given_")) + Name), Given);
				}
			}
		}
		if (Creature->Rank == EBSCreatureRank::WorldBoss && ABSGameState::Rule(this, TEXT("wb_ranking"), 0))
		{
			const FString Scores = Unit->BossRanking();
			if (!Scores.IsEmpty())
			{
				const FString Result = Creature->Name + Scores;
				Note(Result);
				if (auto* Realm = UBSNetRealm::Get(this)) Realm->Announce(Result);
			}
		}
		// Mode 1 defers the party rotation only while the original tag has priority and its owner is present.
		const int32 LootMode = ABSGameState::Rule(this, TEXT("loot_mode"), 0);
		const bool bBossLoot = Creature->Rank == EBSCreatureRank::WorldBoss && ABSGameState::Rule(this, TEXT("wb_personal"), 0);
		const bool bPersonal = bBossLoot || LootMode == 2;
		const int32 MinimumShare = bBossLoot ? ABSGameState::Rule(this, TEXT("wb_share"), 1) : 0;
		UBSCombatComponent* Looter = bKillerTakes ? Killer : Takers[0];
		if (!bPersonal && !(LootMode == 1 && bOwnerPriority && bKillerTakes) && !FBSNet::IsSinglePlayer(GetWorld()))
		{
			// (In a party the turn goes on with every kill of his party's, one he takes alone too, near or far; with no
			// party the answer is the owner.)
			TArray<AActor*> Heroes;
			for (const UBSCombatComponent* Member : Takers)
			{
				Heroes.Add(Member->GetOwner());
			}
			Looter = Takers[FBSPartyQuestion::PickLooter(GetWorld(), Killer->GetOwner(), Heroes)];
		}
		TArray<UBSCombatComponent*, TInlineAllocator<FBSPartyRules::MostMembers>> Looters;
		for (UBSCombatComponent* Member : Takers)
		{
			if (bPersonal ? Unit->HasBossShare(Member, MinimumShare) : Member == Looter)
			{
				Looters.Add(Member);
			}
		}
		if (bShared)
		{
			for (UBSCombatComponent* Member : Takers)
			{
				int32 Got = Gained;
				if (Member != Killer)
				{
					Got = bShareXP ? Member->GiveExperience(PartFor(Member), Creature->Name, UBSCombatComponent::EExperienceSource::Combat) : 0;
					Note(FString::Printf(TEXT("%s shares the kill of %s: %d experience"), *Member->GetUnitName(), *Unit->GetUnitName(), Got));
				}
				FBSKillShare Each;
				Each.Unit = Unit;
				Each.Member = Member;
				Each.bOwner = Member == Killer;
				Each.Experience = Got;
				Each.bLoot = Looters.Contains(Member);
				OnKillShared.Broadcast(Each);
			}
		}
		for (UBSCombatComponent* Recipient : Looters)
		{
			RollDrops(*Creature, [this, Recipient](FName Item, int32 Count)
			{
				Note(FString::Printf(TEXT("%s receives %d x %s"), *Recipient->GetUnitName(), Count, *Item.ToString()));
				TGuardValue<bool> Giving(bGivingLoot, true);
				Recipient->OnLootReceived.Broadcast(Recipient, Item, Count);
			}, Recipient);
		}
	}
	if (Unit == PlayerCombat.Get())
	{
		PlayerDeadSeconds = 0.f;
	}
}

void UBSCombatSubsystem::RollDrops(const FBSCreatureSpec& Creature, TFunctionRef<void(FName Item, int32 Count)> Give, UBSCombatComponent* Recipient)
{
	const int32 Daily = ABSGameState::Rule(this, TEXT("reward_limit"), 0);
	const int32 Lock = Creature.Rank == EBSCreatureRank::WorldBoss ? ABSGameState::Rule(this, TEXT("wb_lock"), 0) : 0;
	const bool bFarm = ABSGameState::Rule(this, TEXT("farm_limit"), 0) != 0;
	const bool bPity = ABSGameState::Rule(this, TEXT("pity"), 0) != 0;
	bool bOptional = true;
	int32* Misses = nullptr;
	if (Recipient && (Daily || Lock || bFarm || bPity))
	{
		auto* State = GetWorld()->GetGameState<ABSGameState>();
		int64 Id = 0;
		auto* History = State ? State->LootHistoryFor(Recipient, Id) : nullptr;
		const int64 UTC = FDateTime::UtcNow().ToUnixTimestamp();
		bOptional = History && (!Daily || History->Rolls < Daily) && (!Lock || UTC - History->LastBoss >= int64(Lock) * 3600);
		if (bOptional && bFarm)
		{
			const double Now = GetWorld()->GetTimeSeconds();
			if (History->Species != Creature.Id || Now - History->Started >= 60.)
			{
				History->Species = Creature.Id;
				History->Started = Now;
				History->Repeat = 0;
			}
			bOptional = ++History->Repeat <= 10;
		}
		if (bOptional && (Daily || Lock))
		{
			auto Next = *History;
			if (Daily) ++Next.Rolls;
			if (Lock) Next.LastBoss = UTC;
			bOptional = State->SaveLootHistory(Id, Next);
			if (bOptional) *History = Next;
		}
		if (bOptional && bPity) Misses = &Recipient->OptionalDropMisses;
	}
	static const FName Silver(TEXT("silver"));
	const float LootScale = (Recipient ? ABSGameState::EffectiveRule(Recipient, TEXT("loot_percent"), 100) : ABSGameState::Rule(this, TEXT("loot_percent"), 100)) / 100.f * Creature.RuleScale(this, EBSCreatureStat::Loot);
	const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	for (const FBSDropSpec& Drop : Creature.Drops)
	{
		// Guaranteed drops can be required to complete a quest. Coin has its own amount rule.
		const bool bCoin = Drop.Item == Silver;
		if (!bOptional && (bCoin || Drop.Chance < 1.f)) continue;
		float Chance = Drop.Chance;
		if (!bCoin && Chance < 1.f)
		{
			const FBSItemSpec* Item = Items ? Items->FindItem(Drop.Item) : nullptr;
			// The UI groups tiers 0 and 1 together. Keep separate rates for basic goods and tier-one gear.
			const int32 Tier = Item ? Item->Tier : 0;
			const TCHAR* Key = Tier >= 4 ? TEXT("drop_legendary") : Tier == 3 ? TEXT("drop_epic")
				: Tier == 2 ? TEXT("drop_rare") : Tier == 1 ? TEXT("drop_uncommon") : TEXT("drop_common");
			Chance = FMath::Min(1.f, Chance * LootScale * (ABSGameState::Rule(this, Key, 100) / 100.f));
		}
		if (Chance <= 0.f) continue;
		const bool bProtect = Misses && !bCoin && Chance < 1.f;
		const bool bWon = (bProtect && *Misses >= 19) || Random.FRand() <= Chance;
		if (bProtect) *Misses = bWon ? 0 : *Misses + 1;
		if (bWon)
		{
			const int32 Rolled = Random.RandRange(Drop.CountMin, FMath::Max(Drop.CountMax, Drop.CountMin));
			const int32 Count = bCoin ? BSWorldRuleMath::Reward(Rolled, ABSGameState::Rule(this, TEXT("gold_percent"), 100)) : Rolled;
			if (Count > 0)
			{
				Give(Drop.Item, Count);
			}
		}
	}
}

bool UBSCombatSubsystem::TraceGround(const FVector& At, FVector& OutGround) const
{
	const UWorld* World = GetWorld();
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("BSCombatGround"), false);
	if (World && World->LineTraceSingleByObjectType(Hit, FVector(At.X, At.Y, 100000.0), FVector(At.X, At.Y, -100000.0), FCollisionObjectQueryParams(ECC_WorldStatic), Params))
	{
		OutGround = Hit.ImpactPoint;
		return true;
	}
	return false;
}

void UBSCombatSubsystem::AddGroundEffect(UBSCombatComponent* Source, const FBSSkillSpec& Skill, const FVector& Location, float Delay)
{
	FGroundEffect Effect;
	Effect.Source = Source;
	Effect.Skill = Skill;
	Effect.Location = Location;
	Effect.Left = Skill.BuffSeconds;
	// The circle heals with his healing and singes with his damage, each with its own factor: the worn things' percents
	// on damage and on healing (items-001) are both read here.
	Effect.DamagePower = Source ? Source->GetDamageFactor() : 1.f;
	Effect.HealPower = Source ? Source->GetHealFactor() : 1.f;
	// Let the first healing beat answer the plant. The following seven keep their one-second spacing.
	if (Skill.Id == TEXT("sk_quiet_ground"))
	{
		Effect.NextBeat = .2f;
	}
	Effect.UntilImpact = Delay;
	GroundEffects.Add(Effect);
	if (Delay > 0.f)
	{
		return;
	}
	Note(FString::Printf(TEXT("%s lays %s at x=%.0f y=%.0f: %.0f cm round, %.0f s"), Source ? *Source->GetUnitName() : TEXT("something"), *Skill.Name, Location.X, Location.Y, Skill.Radius, Skill.BuffSeconds));
	OnGroundEffect.Broadcast(Source, Skill.Id, Location, Skill.Radius, Skill.BuffSeconds);
}

void UBSCombatSubsystem::NoteMiss(UBSCombatComponent* Source, UBSCombatComponent* Target, FName SkillId, EBSMissKind Kind)
{
	Note(FString::Printf(TEXT("%s's %s %s %s"), Source ? *Source->GetUnitName() : TEXT("something"), *SkillId.ToString(), Kind == EBSMissKind::Evade ? TEXT("is evaded by") : TEXT("misses"),
		Target ? *Target->GetUnitName() : TEXT("everyone")));
	OnMiss.Broadcast(Source, Target, SkillId, Kind);
}

bool UBSCombatSubsystem::ReleasePlayer()
{
	UBSCombatComponent* Player = PlayerCombat.Get();
	if (!Player || !Player->IsDead())
	{
		return false;
	}
	// Online, on a client: the server stands him up (UBSNetUnitComponent::StandUp) and tells this machine where.
	if (FBSNetRequests::Send(GetWorld(), TEXT("combat.release"), FBSNetArgs()))
	{
		return true;
	}
	FString PlaceName;
	TOptional<float> Facing;
	const FVector Where = FindRevivePoint(Player->GetUnitLocation(), PlaceName, &Facing);
	Player->ClearTarget();
	Player->Revive(Where, UBSCombatSettings::Get()->ReviveHealthShare);
	ACharacter* Hero = IBSHeroPawn::CharacterOf(Player->GetOwner());
	if (Facing.IsSet() && Hero)
	{
		// He faces what the place is for (the inn's porch), and the camera looks the same way from behind him.
		Hero->SetActorRotation(FRotator(0.f, Facing.GetValue(), 0.f));
		Cast<IBSHeroPawn>(Hero)->SetFacingYaw(Facing.GetValue());
		if (AController* Controller = Hero->GetController())
		{
			FRotator Look = Controller->GetControlRotation();
			Look.Yaw = Facing.GetValue();
			Controller->SetControlRotation(Look);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Combat: %s stands again at %s (x=%.0f y=%.0f, facing %.0f) with %.0f of %.0f health, %.1f s after dying"),
		*Player->GetUnitName(), *PlaceName, Where.X, Where.Y, Hero ? Hero->GetActorRotation().Yaw : 0.0, Player->GetHealth(), Player->GetMaxHealth(), PlayerDeadSeconds);
	return true;
}

float UBSCombatSubsystem::GetPlayerReviveLeft() const
{
	const UBSCombatComponent* Player = PlayerCombat.Get();
	// A client counts the time as its copy of the unit does: the server's count is the one that stands him up.
	const float DeadFor = (Player && FBSNet::IsJoinedClient(GetWorld())) ? Player->GetSecondsDead() : PlayerDeadSeconds;
	return (Player && Player->IsDead()) ? FMath::Max(Player->GetReviveDelay() - DeadFor, 0.f) : 0.f;
}

FVector UBSCombatSubsystem::FindRevivePoint(const FVector& From, FString& OutPlaceName, TOptional<float>* OutYaw) const
{
	// The nearest safe place of the design that has ground under it on this level. A place that names where a fallen
	// hero stands (the Sixth Chair: before its porch, not the design's point behind the inn on the mill stream, the
	// first play of 22 Nov 2026) gives that, wherever it has ground. Else, where AI players run, their routes know where
	// each place is here (the zone's own point, or its stand-in on a test level); else the design's point.
	for (const TPair<FName, FBSReviveRule>& Rule : ReviveRules)
	{
		FVector Point;
		FString Place;
		float Yaw = 0.f;
		if (Rule.Value && Rule.Value(From, Point, Place, Yaw))
		{
			OutPlaceName = Place;
			if (OutYaw)
			{
				*OutYaw = Yaw;
			}
			return Point;
		}
	}
	const UBSAIPlayerSubsystem* Crowd = UBSAIPlayerSubsystem::Get(this);
	FVector Best = PlayerStart;
	double BestDistance = TNumericLimits<double>::Max();
	OutPlaceName = TEXT("where the hero began (no safe place of the design has ground on this level)");
	if (OutYaw)
	{
		OutYaw->Reset();
	}
	for (const FBSSafePlace& Place : Data.SafePlaces)
	{
		FVector At = Place.Pos;
		FVector Known;
		FVector Ground;
		const bool bStand = Place.bHasStand && TraceGround(Place.Stand, Ground);
		if (bStand)
		{
			At = Place.Stand;
		}
		else if (Crowd && Crowd->IsRunning() && Crowd->FindPlaceLocation(Place.Id, Known))
		{
			At = Known;
		}
		const double Distance = FVector::DistSquared2D(At, From);
		if (Distance < BestDistance && TraceGround(At, Ground))
		{
			BestDistance = Distance;
			Best = Ground;
			OutPlaceName = Place.Name;
			if (OutYaw)
			{
				*OutYaw = bStand ? TOptional<float>(Place.StandYaw) : TOptional<float>();
			}
		}
	}
	return Best;
}

void UBSCombatSubsystem::SetReviveRule(FName Owner, FBSReviveRule Rule)
{
	if (Rule)
	{
		ReviveRules.Add(Owner, MoveTemp(Rule));
	}
	else
	{
		ReviveRules.Remove(Owner);
	}
}

void UBSCombatSubsystem::SetDashFence(FName Owner, const FVector& Center, float FaceCm, int32 Faces, float BottomZ, float TopZ)
{
	if (FaceCm > 0.f && Faces >= 3)
	{
		FDashFence& Fence = DashFences.FindOrAdd(Owner);
		Fence.Center = Center;
		Fence.FaceCm = FaceCm;
		Fence.Faces = Faces;
		Fence.BottomZ = BottomZ;
		Fence.TopZ = TopZ;
	}
	else
	{
		DashFences.Remove(Owner);
	}
}

bool UBSCombatSubsystem::CrossesDashFence(const FVector& From, const FVector& To, float Radius, float HalfHeight, double& OutRoom) const
{
	const FVector2D Way(To.X - From.X, To.Y - From.Y);
	const double Length = Way.Size();
	OutRoom = Length;
	if (Length < UE_KINDA_SMALL_NUMBER)
	{
		return false;
	}
	const FVector2D Along = Way / Length;
	bool bCrosses = false;
	for (const TPair<FName, FDashFence>& Each : DashFences)
	{
		const FDashFence& Fence = Each.Value;
		// Only a body whose height meets the wall's anywhere on this step (its capsule, not its middle alone).
		if (FMath::Min(From.Z, To.Z) - HalfHeight > Fence.TopZ || FMath::Max(From.Z, To.Z) + HalfHeight < Fence.BottomZ)
		{
			continue;
		}
		const FVector2D Start(From.X - Fence.Center.X, From.Y - Fence.Center.Y);
		// How far out along each face's normal his middle may come: his side 1 cm short of the face. The way's room is
		// the least over the faces it goes toward, so it ends at the same place whether it is taken in one step or many.
		const double Most = Fence.FaceCm - Radius - 1.0;
		double Room = Length;
		bool bInside = true;
		for (int32 Index = 0; Index < Fence.Faces; ++Index)
		{
			const double Angle = 2.0 * UE_DOUBLE_PI * Index / Fence.Faces;
			const FVector2D Out(FMath::Cos(Angle), FMath::Sin(Angle));
			const double Now = FVector2D::DotProduct(Start, Out);
			if (Now >= Fence.FaceCm)
			{
				bInside = false;   // (his middle is past this face: a body outside the ring is none of this fence's)
				break;
			}
			const double Toward = FVector2D::DotProduct(Along, Out);
			if (Toward > UE_KINDA_SMALL_NUMBER)
			{
				Room = FMath::Min(Room, FMath::Max((Most - Now) / Toward, 0.0));
			}
		}
		if (bInside && Room < Length)
		{
			OutRoom = FMath::Min(OutRoom, Room);
			bCrosses = true;
		}
	}
	return bCrosses;
}

// ------------------------------------------------------------------------------------------------ every frame

void UBSCombatSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	for (int32 Index = ShownCircles.Num() - 1; Index >= 0; --Index)
	{
		FGroundEffect& Shown = ShownCircles[Index];
		Shown.Left -= DeltaTime;
		if (Shown.Left <= 0.f || !Shown.Source.IsValid())
		{
			ShownCircles.RemoveAtSwap(Index);
		}
	}
	// Online (stage 3, task online-003): the player's hero, his keys and his target are where he sits (single player,
	// a client); the rules run where the world is kept (single player, the dedicated server). On a client every unit
	// shows what the server sends (UBSNetUnitComponent), and what the player's own unit asks goes there.
	const UWorld* World = GetWorld();
	if (FBSNet::HasLocalPlayer(World))
	{
		HookPlayer();
		// (A left click's end of the fight is judged where the player sits. Online, on a client, the judgement's orders
		// go to the server: the hold, the end of the attack, its letting go (UBSCombatComponent's EAsk::Attack).)
		JudgeFightClick();

		// A held left button that moves is a drag: the camera's, not a click.
		if (bClickHeld)
		{
			if (APlayerController* Controller = HookedController.Get())
			{
				float X = 0.f;
				float Y = 0.f;
				Controller->GetInputMouseDelta(X, Y);
				ClickMoved += FMath::Abs(X) + FMath::Abs(Y);
			}
		}
	}
	if (!FBSNet::RunsWorldRules(World))
	{
		return;
	}

	Bot.Tick(*this, DeltaTime);
	Series.Tick(*this, DeltaTime);

	// Circles on the ground: a beat a second for those inside. A beat heals and hurts, and what hears of it may lay a new
	// circle or end a unit; so each beat works on a copy of the circle and of the list of units, and the circle is found
	// again by its index afterwards (circles are only removed in this loop) (the judge's second read, 3 Dec 2026).
	const double BeatNow = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	for (int32 Index = GroundEffects.Num() - 1; Index >= 0; --Index)
	{
		float Elapsed = DeltaTime;
		if (GroundEffects[Index].UntilImpact > 0.f)
		{
			FGroundEffect& Waiting = GroundEffects[Index];
			Waiting.UntilImpact -= DeltaTime;
			if (Waiting.UntilImpact > 0.f && Waiting.Source.IsValid())
			{
				continue;
			}
			if (Waiting.Source.IsValid())
			{
				Elapsed = -Waiting.UntilImpact;
				// This is when the falling shard reaches the ground. Give listeners a stable copy across the broadcast.
				const FGroundEffect Ready = Waiting;
				OnGroundEffect.Broadcast(Ready.Source.Get(), Ready.Skill.Id, Ready.Location, Ready.Skill.Radius, FMath::Max(0.f, Ready.Left - Elapsed));
			}
		}
		GroundEffects[Index].Left -= Elapsed;
		GroundEffects[Index].NextBeat -= Elapsed;
		UBSCombatComponent* Source = GroundEffects[Index].Source.Get();
		if (Source && GroundEffects[Index].NextBeat <= 0.f)
		{
			GroundEffects[Index].NextBeat += 1.f;
			const FGroundEffect Beat = GroundEffects[Index];
			const TArray<TWeakObjectPtr<UBSCombatComponent>> Inside = Units;
			for (const TWeakObjectPtr<UBSCombatComponent>& Other : Inside)
			{
				UBSCombatComponent* Unit = Other.Get();
				if (!Unit || Unit->IsDead() || !Beat.Source.IsValid() || FVector::DistSquared2D(Unit->GetUnitLocation(), Beat.Location) > FMath::Square(static_cast<double>(Beat.Skill.Radius)))
				{
					continue;
				}
				// What this beat would do to him; a beat that would do nothing does not count as his beat, so it cannot
				// keep another caster's circle of the same skill from him.
				const bool bFriend = Unit->GetFaction() == Source->GetFaction() && !Source->IsHostileTo(Unit);
				const float Heal = FMath::RoundToFloat(Beat.Skill.HealPerSecond * Beat.HealPower);
				const float Hurt = FMath::RoundToFloat(Beat.Skill.DamagePerSecond * Beat.DamagePower * Source->GetDamageBuffMultiplier());
				const bool bHeals = bFriend && Heal >= 1.f && Unit->GetHealth() < Unit->GetMaxHealth();
				// Enemies are singed, and slowed by a circle that slows (Slow Ground) while they stand in it; a creature
				// that minds its own business is left alone until it is in a fight.
				const bool bHurts = !bFriend && Source->IsHostileTo(Unit) && (Unit->GetFaction() != EBSFaction::Neutral || Unit->IsInCombat())
					&& (Hurt >= 1.f || Beat.Skill.Slow > 0.f);
				if (!bHeals && !bHurts)
				{
					continue;
				}
				// A unit inside two circles of the same skill (and the same kind: a burning of chips is not a Falling
				// Shard's other circle) takes the beats of one of them (design/skill_trees.json, "stacking").
				const TPair<TWeakObjectPtr<UBSCombatComponent>, FName> Key(Unit, FName(*FString::Printf(TEXT("%s.%s"), *Beat.Skill.Id.ToString(), Beat.Skill.LingerSeconds > 0.f ? TEXT("chips") : TEXT("ground"))));
				if (const double* Last = GroundBeats.Find(Key))
				{
					if (BeatNow - *Last < 0.9)
					{
						continue;
					}
				}
				GroundBeats.Add(Key, BeatNow);
				if (bHeals)
				{
					Unit->ApplyHeal(Heal, Source, Beat.Skill.Id);
				}
				else
				{
					if (Hurt >= 1.f)
					{
						Unit->ApplyDamage(Hurt, Source, Beat.Skill.Id);
					}
					// Found again after the blow: what heard of it may have ended him (the judge's third read).
					UBSCombatComponent* Still = Other.Get();
					if (Beat.Skill.Slow > 0.f && Still && !Still->IsDead())
					{
						Still->ApplySlowFor(Beat.Skill.Slow, 1.2f, Beat.Skill.Id);
					}
				}
			}
		}
		if (!GroundEffects.IsValidIndex(Index))
		{
			continue;
		}
		const FGroundEffect& Effect = GroundEffects[Index];
		if (bDebugDraw && GetWorld())
		{
			DrawDebugCircle(GetWorld(), Effect.Location + FVector(0.f, 0.f, 8.f), Effect.Skill.Radius, 48, FColor(150, 230, 140), false, -1.f, 0, 4.f, FVector(1.f, 0.f, 0.f), FVector(0.f, 1.f, 0.f), false);
		}
		if (Effect.Left <= 0.f || !Effect.Source.IsValid())
		{
			GroundEffects.RemoveAt(Index);
		}
	}
	// A beat older than two seconds no longer keeps anything from anybody, and a unit that is gone has none. They are
	// kept to their two seconds even when the last circle is gone.
	for (auto It = GroundBeats.CreateIterator(); It; ++It)
	{
		if (!It.Key().Key.IsValid() || BeatNow - It.Value() > 2.0 || BeatNow < It.Value())
		{
			It.RemoveCurrent();
		}
	}

	// The player lies dead for a while, then stands again at the nearest safe place.
	if (UBSCombatComponent* Player = PlayerCombat.Get())
	{
		if (Player->IsDead())
		{
			PlayerDeadSeconds += DeltaTime;
			if (PlayerDeadSeconds >= Player->GetReviveDelay())
			{
				ReleasePlayer();
			}
		}
	}

	if (bDebugDraw)
	{
		DrawDebug();
	}
}

void UBSCombatSubsystem::DrawDebug()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const UBSCombatComponent* Player = PlayerCombat.Get();
	const UBSCombatComponent* Aimed = Player ? Player->GetTarget() : nullptr;
	if (Aimed && Aimed->GetOwner())
	{
		// A ring under the target: red for something to fight, green for a friend.
		const ACharacter* Body = Cast<ACharacter>(Aimed->GetOwner());
		const float HalfHeight = Body ? Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
		const float Radius = (Body ? Body->GetCapsuleComponent()->GetScaledCapsuleRadius() : 40.f) + 25.f;
		DrawDebugCircle(World, Aimed->GetUnitLocation() - FVector(0.f, 0.f, HalfHeight - 6.f), Radius, 32,
			Player->IsHostileTo(Aimed) ? FColor(230, 60, 40) : FColor(70, 200, 90), false, -1.f, 0, 5.f, FVector(1.f, 0.f, 0.f), FVector(0.f, 1.f, 0.f), false);
	}
	const double Now = World->GetTimeSeconds();
	if (Now < NextLabels)
	{
		return;
	}
	NextLabels = Now + 0.25;
	for (const TWeakObjectPtr<UBSCombatComponent>& Unit : Units)
	{
		if (!Unit.IsValid() || !Unit->GetOwner())
		{
			continue;
		}
		const ACharacter* Body = Cast<ACharacter>(Unit->GetOwner());
		const float HalfHeight = Body ? Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
		FString Label = FString::Printf(TEXT("%s  %d\n%.0f / %.0f"), *Unit->GetUnitName(), Unit->GetLevel(), Unit->GetHealth(), Unit->GetMaxHealth());
		if (Unit->IsDead()) { Label += TEXT("  dead"); }
		else if (Unit->IsCasting()) { Label += FString::Printf(TEXT("  %s %.0f%%"), *Unit->GetCastSkillName(), Unit->GetCastShare() * 100.f); }
		else if (Unit->IsStunned()) { Label += TEXT("  stunned"); }
		else if (Unit->IsRooted()) { Label += TEXT("  rooted"); }
		else if (Unit->IsInCombat()) { Label += TEXT("  in combat"); }
		const FColor Colour = Unit->IsDead() ? FColor(150, 150, 150) : (Unit.Get() == Player ? FColor(120, 220, 255) : (Player && Player->IsHostileTo(Unit.Get()) ? FColor(255, 120, 90) : FColor(140, 230, 140)));
		DrawDebugString(World, FVector(0.f, 0.f, HalfHeight + 70.f), Label, Unit->GetOwner(), Colour, 0.3f, true, 1.1f);
	}
}
