#include "BSReturnSubsystem.h"
#include "Net/BSOdycerIsolation.h"
#include "BSReturnCheats.h"
#include "BSReturnSettings.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSGlideComponent.h"
#include "BSHeroMovementComponent.h"
#include "BSHeroPawn.h"
#include "BSHeroWay.h"
#include "BSLoadingSubsystem.h"
#include "BSMountComponent.h"
#include "BSMoveSubsystem.h"
#include "BSNet.h"
#include "BSNetRealm.h"
#include "BSNetRequests.h"
#include "BSNetSpots.h"
#include "BSSaveSubsystem.h"
#include "BSSwimComponent.h"
#include "BSText.h"
#include "BSUISubsystem.h"
#include "BSWaterTypes.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	const FName AskKind(TEXT("hero.return"));
	const FName StateKind(TEXT("hero.return_state"));

	/** What a "hero.return_state" notice tells his client (its first whole number). */
	enum ENotice : int32 { NoticeStarted = 1, NoticeEnded = 2, NoticeRefused = 3, NoticeRests = 4 /* as his record has it: nothing is shown */ };

	/** The cast bar's words while he waits. */
	const TCHAR* const WaitWords = BSLOC("Returning to the village");

	float HalfHeightOf(const ACharacter* Hero)
	{
		return Hero && Hero->GetCapsuleComponent() ? Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
	}

	float RadiusOf(const ACharacter* Hero)
	{
		return Hero && Hero->GetCapsuleComponent() ? Hero->GetCapsuleComponent()->GetScaledCapsuleRadius() : 35.f;
	}

	FVector FeetOf(const ACharacter* Hero)
	{
		return Hero->GetActorLocation() - FVector(0.0, 0.0, HalfHeightOf(Hero));
	}

	/** The places of these kinds in the design's places.json (the hamlets), as safe places: their point is the hamlet's
	 *  middle, and the spot is looked for on open ground round it. Read once a run. */
	const TArray<FBSSafePlace>& ExtraPlaces()
	{
		static TArray<FBSSafePlace> List;
		static bool bRead = false;
		if (bRead)
		{
			return List;
		}
		bRead = true;
		const TArray<FName>& Kinds = UBSReturnSettings::Get()->ExtraPlaceKinds;
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), UBSCombatSettings::Get()->DataFolder, UBSCombatSettings::Get()->PlacesFile));
		FString Text;
		TSharedPtr<FJsonObject> Root;
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (Kinds.Num() == 0 || !FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Root) || !Root.IsValid()
			|| !Root->TryGetArrayField(TEXT("places"), Items))
		{
			return List;
		}
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Point = nullptr;
			FString Kind;
			FString Id;
			if (!Item.IsValid() || !Item->TryGetObject(Object) || !Object || !(*Object)->TryGetStringField(TEXT("kind"), Kind) || !Kinds.Contains(FName(*Kind))
				|| !(*Object)->TryGetStringField(TEXT("id"), Id) || !(*Object)->TryGetArrayField(TEXT("cm"), Point) || Point->Num() < 2)
			{
				continue;
			}
			FBSSafePlace Place;
			Place.Id = FName(*Id);
			(*Object)->TryGetStringField(TEXT("name"), Place.Name);
			Place.Pos = FVector((*Point)[0]->AsNumber(), (*Point)[1]->AsNumber(), 0.0);
			List.Add(Place);
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Return: %d places of the kinds %s read from %s as villages to return to"), List.Num(),
			*FString::JoinBy(Kinds, TEXT(", "), [](const FName& Name) { return Name.ToString(); }), *Path);
		return List;
	}

	/** The places a hero returns to: the revive rule's safe places (inns, camps, squares, from the combat's data) and
	 *  the hamlets (ExtraPlaces). */
	const TArray<FBSSafePlace>* SafePlacesOf(const UObject* WorldContext)
	{
		UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(WorldContext);
		if (!Combat)
		{
			return nullptr;
		}
		static TArray<FBSSafePlace> Joined;
		const TArray<FBSSafePlace>& Safe = Combat->GetData().SafePlaces;
		const TArray<FBSSafePlace>& Extra = ExtraPlaces();
		if (Joined.Num() != Safe.Num() + Extra.Num() || (Safe.Num() > 0 && Joined[0].Id != Safe[0].Id))
		{
			Joined = Safe;
			for (const FBSSafePlace& Place : Extra)
			{
				if (!Joined.ContainsByPredicate([&Place](const FBSSafePlace& Other) { return Other.Id == Place.Id; }))
				{
					Joined.Add(Place);
				}
			}
		}
		return &Joined;
	}
}

const TArray<FBSSafePlace>* UBSReturnSubsystem::GetPlaces() const
{
	return SafePlacesOf(this);
}

// ---------------------------------------------------------------------------------------------- set-up

UBSReturnComponent::UBSReturnComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(false);
}

float UBSReturnComponent::GetCooldownLeft() const
{
	const UWorld* World = GetWorld();
	return (World && CooldownUntil > 0.0) ? FMath::Max(static_cast<float>(CooldownUntil - World->GetTimeSeconds()), 0.f) : 0.f;
}

UBSReturnSubsystem* UBSReturnSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSReturnSubsystem>() : nullptr;
}

bool UBSReturnSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UBSReturnSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UBSCombatSubsystem>();
	RegisterOnce();
}

void UBSReturnSubsystem::Deinitialize()
{
	SetSaveSectionRegistered(false);
	Super::Deinitialize();
}

void UBSReturnSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UBSReturnCheats::RegisterWithCheatManagers();
	SetSaveSectionRegistered(true);
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		Realm->RegisterSection(this, this, 520);
	}
}

void UBSReturnSubsystem::SetSaveSectionRegistered(bool bOn)
{
	UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	if (!Save || bOn == bSectionRegistered)
	{
		return;
	}
	bSectionRegistered = bOn;
	if (bOn)
	{
		Save->RegisterSection(this, this, 520);
	}
	else
	{
		Save->UnregisterSection(this);
	}
}

TStatId UBSReturnSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSReturnSubsystem, STATGROUP_Tickables);
}

double UBSReturnSubsystem::Now() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetTimeSeconds() : 0.0;
}

TArray<FBSReturnTrap>& UBSReturnSubsystem::Traps()
{
	static TArray<FBSReturnTrap> List;
	return List;
}

void UBSReturnSubsystem::LoadTraps()
{
	TArray<FBSReturnTrap>& List = Traps();
	List.Reset();
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), UBSCombatSettings::Get()->DataFolder, UBSReturnSettings::Get()->TrapsFile));
	FString Text;
	TSharedPtr<FJsonObject> Root;
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Root) || !Root.IsValid()
		|| !Root->TryGetArrayField(TEXT("traps"), Items))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Return: no traps read from %s: no place counts as a trap (run python Tools/AIPlayers/sync_data.py)"), *Path);
		return;
	}
	for (const TSharedPtr<FJsonValue>& Item : *Items)
	{
		const TSharedPtr<FJsonObject>* Object = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Centre = nullptr;
		FString Id;
		double Radius = 0.0;
		double Below = 0.0;
		if (!Item.IsValid() || !Item->TryGetObject(Object) || !Object || !(*Object)->TryGetStringField(TEXT("id"), Id) || !(*Object)->TryGetArrayField(TEXT("centre"), Centre)
			|| Centre->Num() < 2 || !(*Object)->TryGetNumberField(TEXT("radius"), Radius) || !(*Object)->TryGetNumberField(TEXT("below"), Below) || Radius <= 0.0)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Return: a trap in %s lacks its id, centre, radius or below, and is left out"), *Path);
			continue;
		}
		FBSReturnTrap Trap;
		Trap.Id = FName(*Id);
		(*Object)->TryGetStringField(TEXT("name"), Trap.Name);
		Trap.Centre = FVector2D((*Centre)[0]->AsNumber(), (*Centre)[1]->AsNumber());
		Trap.Radius = static_cast<float>(Radius);
		Trap.Below = static_cast<float>(Below);
		List.Add(Trap);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Return: %d known traps read from %s"), List.Num(), *Path);
}

void UBSReturnSubsystem::RegisterOnce()
{
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;
	LoadTraps();

	// The server: a player asks for his own hero (1) or ends his wait (0). Everything is checked here again, for the hero
	// whose player asked, as if a cheater had sent it.
	FBSNetRequests::Handle(AskKind, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSReturnSubsystem* Return = Hero ? UBSReturnSubsystem::Get(Hero) : nullptr;
		if (!Return || !IBSHeroPawn::CharacterOf(Hero) || !From || From->GetPawn() != Hero)
		{
			return;
		}
		if (Args.Int(0, 1) == 0)
		{
			Return->CancelReturn(Hero);
			FBSNetRequests::NoteDone();   // (no wait to end: nothing to say)
		}
		else
		{
			Return->AskReturn(Hero);
		}
	});

	// His client: what the server decided, for the interface (the bar, the red line, the row's cooldown).
	FBSNetRequests::HandleNotice(StateKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		const APlayerController* Own = World ? World->GetFirstPlayerController() : nullptr;
		ACharacter* Hero = Own ? IBSHeroPawn::CharacterOf(Own->GetPawn()) : nullptr;
		UBSReturnSubsystem* Return = UBSReturnSubsystem::Get(World);
		UBSReturnComponent* Part = Return ? Return->ComponentOf(Hero, true) : nullptr;
		if (!Part)
		{
			return;
		}
		const double Time = World->GetTimeSeconds();
		switch (Args.Int(0))
		{
		case NoticeStarted:
			Part->bWaiting = true;
			Part->WaitStarted = Time;
			Part->WaitSeconds = FMath::Clamp(Args.Float(0), 0.f, 60.f);
			++Part->StartSerial;
			break;
		case NoticeEnded:
		{
			Part->bWaiting = false;
			Part->LastEnd = static_cast<EBSReturnEnd>(FMath::Clamp(Args.Int(1), 0, static_cast<int32>(EBSReturnEnd::NoPlace)));
			++Part->EndSerial;
			if (Part->LastEnd == EBSReturnEnd::Arrived)
			{
				Part->CooldownUntil = Time + FMath::Clamp(Args.Float(0), 0.f, 3600.f);
				// The mount is led by his own client: he gets off here, and his client tells the server.
				UBSMountComponent* Mount = Hero->FindComponentByClass<UBSMountComponent>();
				if (Args.Int(2) != 0 && Mount && Mount->HasMount())
				{
					Mount->DismountAtOnce();
				}
				// The glide is his client's too: one who waited in the air stands in the village with his wing closed.
				if (UBSGlideComponent* Glide = Hero->FindComponentByClass<UBSGlideComponent>(); Glide && Glide->IsGliding())
				{
					Glide->EndGlide();
				}
				const float Yaw = FMath::IsFinite(Args.Float(1)) ? FRotator::NormalizeAxis(Args.Float(1)) : Hero->GetActorRotation().Yaw;
				if (IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero))
				{
					Body->SetFacingYaw(Yaw);
				}
				if (AController* Controller = Hero->GetController())
				{
					Controller->SetControlRotation(FRotator(Controller->GetControlRotation().Pitch, Yaw, 0.f));
				}
			}
			break;
		}
		case NoticeRefused:
			Part->LastRefusal = static_cast<EBSReturnRefusal>(FMath::Clamp(Args.Int(1), 0, static_cast<int32>(EBSReturnRefusal::Cooldown)));
			++Part->RefusalSerial;
			if (Part->LastRefusal == EBSReturnRefusal::Cooldown)
			{
				Part->CooldownUntil = Time + FMath::Clamp(Args.Float(0), 0.f, 3600.f);
			}
			break;
		case NoticeRests:
			Part->CooldownUntil = Time + FMath::Clamp(Args.Float(0), 0.f, 3600.f);
			break;
		default:
			break;
		}
	});
}

// ---------------------------------------------------------------------------------------------- the heroes' parts

UBSReturnComponent* UBSReturnSubsystem::ComponentOf(APawn* Hero, bool bMake)
{
	if (!Hero)
	{
		return nullptr;
	}
	UBSReturnComponent* Part = Hero->FindComponentByClass<UBSReturnComponent>();
	if (!Part && bMake)
	{
		Part = NewObject<UBSReturnComponent>(Hero, TEXT("BSReturn"));
		Part->RegisterComponent();
	}
	return Part;
}

const UBSReturnComponent* UBSReturnSubsystem::FindComponent(const APawn* Hero)
{
	return Hero ? Hero->FindComponentByClass<UBSReturnComponent>() : nullptr;
}

// ---------------------------------------------------------------------------------------------- every frame

void UBSReturnSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay())
	{
		return;
	}
	// Where the rules run, every player's hero (single player: the one; the server: everyone who joined). On a joined
	// client, the player's own hero: what the stuck rules watch, for the row in his menu.
	const bool bRules = FBSNet::RunsWorldRules(World);
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* Controller = It->Get();
		ACharacter* Hero = Controller ? IBSHeroPawn::CharacterOf(Controller->GetPawn()) : nullptr;
		if (!Hero || (!bRules && !Controller->IsLocalController()))
		{
			continue;
		}
		TickHero(Hero, ComponentOf(Hero, true), DeltaTime, bRules);
	}
	if (FBSNet::HasLocalPlayer(World))
	{
		ShowOwn(DeltaTime);
	}
}

void UBSReturnSubsystem::TickHero(ACharacter* Hero, UBSReturnComponent* Part, float DeltaTime, bool bRules)
{
	UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
	if (!Part || !Move)
	{
		return;
	}
	const UBSReturnSettings* Settings = UBSReturnSettings::Get();
	const UBSGlideComponent* Glide = Hero->FindComponentByClass<UBSGlideComponent>();
	const bool bFalling = Move->IsFalling();
	const bool bGlides = Glide && Glide->IsGliding();
	if (Move->IsMovingOnGround())
	{
		Part->bHasStood = true;
	}
	Part->FallingSeconds = (bFalling && !bGlides) ? Part->FallingSeconds + DeltaTime : 0.f;

	// Nothing at all under a faller: under the world, or past the land's edge. Looked at on the fall's first frame,
	// then five times a second.
	auto NothingUnder = [this, Hero]()
	{
		const FVector Feet = FeetOf(Hero);
		FHitResult Hit;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(BSReturnUnder), false, Hero);
		return !GetWorld()->LineTraceSingleByObjectType(Hit, Feet, Feet - FVector(0.0, 0.0, 200000.0), FCollisionObjectQueryParams(ECC_WorldStatic), Params);
	};
	if (bFalling)
	{
		Part->SinceUnderCheck += DeltaTime;
		if (Part->SinceUnderCheck >= 0.2f)
		{
			Part->SinceUnderCheck = 0.f;
			Part->bNothingUnder = NothingUnder();
		}
		Part->NothingUnderSeconds = Part->bNothingUnder ? Part->NothingUnderSeconds + DeltaTime : 0.f;
	}
	else
	{
		Part->bNothingUnder = false;
		Part->NothingUnderSeconds = 0.f;
		Part->SinceUnderCheck = 0.2f;
	}
	if (!bRules)
	{
		return;
	}
	if (Part->bTellAll && UBSHeroWaySubsystem::HearsOfHero(Cast<APlayerController>(Hero->GetController()), Hero))
	{
		Part->bTellAll = false;
		FBSNetRequests::NotifyHero(Hero, StateKind, FBSNetArgs().AddInt(NoticeRests).AddFloat(Part->GetCooldownLeft()));
	}

	// The villages he finds on his way. (On a realm server not before his record is read: they are his from then on.)
	// (Only standing or walking there: one who falls past a camp far under the world has not found it.)
	Part->SinceFoundCheck += DeltaTime;
	if (Part->SinceFoundCheck >= 0.5f && Move->IsMovingOnGround() && (Part->bRead || !UBSNetRealm::Get(this)))
	{
		Part->SinceFoundCheck = 0.f;
		if (const TArray<FBSSafePlace>* Places = SafePlacesOf(this))
		{
			const FVector At = Hero->GetActorLocation();
			for (const FBSSafePlace& Place : *Places)
			{
				const FVector Point = Place.bHasStand ? Place.Stand : Place.Pos;
				if (!Part->Found.Contains(Place.Id) && FVector::DistSquared2D(Point, At) <= FMath::Square(static_cast<double>(Settings->FoundReach)))
				{
					Part->Found.Add(Place.Id);
					UBSHeroWaySubsystem::Keep(Hero, TEXT("a village found"));
					UE_LOG(LogBrokenSky, Display, TEXT("Return: %s has found %s (%s): a village to return to"), *IBSHeroPawn::NameOf(Hero), *Place.Name, *Place.Id.ToString());
				}
			}
		}
	}

	// Fallen under the world: caught at once (not while the loading screen waits for the world, nor before he first stood).
	// One who glides steers and may turn back over the land: he is left longer. One who folds his wing out there falls
	// as any other does from that moment: his fall's hold is counted from the glide's end (FallingSeconds), not from
	// the moment he left the land.
	const float UnderHold = bGlides ? FMath::Max(Settings->UnderWorldGlideSeconds, Settings->UnderWorldSeconds) : Settings->UnderWorldSeconds;
	const float UnderFor = bGlides ? Part->NothingUnderSeconds : FMath::Min(Part->NothingUnderSeconds, Part->FallingSeconds);
	const bool bRescueDue = Part->bHasStood && UnderFor >= UnderHold && Now() >= Part->NextRescueAt && !UBSLoadingSubsystem::IsShowing(this);
	if (bRescueDue && !NothingUnder())
	{
		// The last look is up to a fifth of a second old, and by now he is over something again: he is left.
		Part->bNothingUnder = false;
		Part->NothingUnderSeconds = 0.f;
		Part->SinceUnderCheck = 0.f;
	}
	else if (bRescueDue)
	{
		// (A wait he is in is ended by PutAtVillage itself, and only when he was moved.)
		const FVector From = Hero->GetActorLocation();
		if (PutAtVillage(Hero, From, FString::Printf(TEXT("he fell with nothing under him for %.1f s (under the world, or past the land's edge)"), UnderFor)))
		{
			++Part->Rescues;
			Part->NothingUnderSeconds = 0.f;
			Part->bNothingUnder = false;
		}
		else
		{
			// He could not be moved: it is tried again in half a second, not after another whole hold. The counts stay
			// (the next try says how long he has really fallen).
			Part->NextRescueAt = Now() + 0.5;
		}
	}

	// Loaded in a trap: put at the village after a short while, unless something (a quest's own return) took him out.
	if (Part->bTrapWatch && !UBSLoadingSubsystem::IsShowing(this))
	{
		const FVector Feet = FeetOf(Hero);
		if (!FindTrap(Feet))
		{
			Part->bTrapWatch = false;
			UE_LOG(LogBrokenSky, Display, TEXT("Return: %s, loaded in a trap, is out of it by other means (at x=%.0f y=%.0f z=%.0f): he stays where he is"),
				*IBSHeroPawn::NameOf(Hero), Feet.X, Feet.Y, Feet.Z);
		}
		else
		{
			Part->TrapWatchSeconds += DeltaTime;
			if (Part->TrapWatchSeconds >= Settings->TrapLoadHoldSeconds)
			{
				Part->bTrapWatch = false;
				PutAtVillage(Hero, Feet, Part->TrapWatchWhy);
			}
		}
	}

	// The wait.
	if (Part->bWaiting)
	{
		const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
		if (Combat && Combat->IsDead())
		{
			EndFor(Hero, Part, EBSReturnEnd::Died);
		}
		else if (Combat && Combat->GetHealth() < Part->LastHealth - 0.01f)
		{
			EndFor(Hero, Part, EBSReturnEnd::Damage);
		}
		else if (Combat && Combat->IsInCombat())
		{
			EndFor(Hero, Part, EBSReturnEnd::Fight);
		}
		else if (Combat && Combat->IsCasting())
		{
			EndFor(Hero, Part, EBSReturnEnd::Cast);
		}
		else
		{
			Part->LastHealth = Combat ? Combat->GetHealth() : 0.f;
			if (Now() >= Part->WaitStarted + Part->WaitSeconds)
			{
				EndFor(Hero, Part, EBSReturnEnd::Arrived);
			}
		}
	}
}

// ---------------------------------------------------------------------------------------------- the rules

void UBSReturnSubsystem::AskReturn(APawn* Hero)
{
	// A joined client asks the server, which plays the rule below for his hero and tells him (hero.return_state).
	if (FBSNetRequests::Send(GetWorld(), AskKind, FBSNetArgs().AddInt(1)))
	{
		return;
	}
	if (ACharacter* Character = IBSHeroPawn::CharacterOf(Hero))
	{
		StartFor(Character);
	}
}

void UBSReturnSubsystem::CancelReturn(APawn* Hero)
{
	if (FBSNetRequests::Send(GetWorld(), AskKind, FBSNetArgs().AddInt(0)))
	{
		return;
	}
	ACharacter* Character = IBSHeroPawn::CharacterOf(Hero);
	UBSReturnComponent* Part = ComponentOf(Character, false);
	if (Character && Part && Part->bWaiting)
	{
		EndFor(Character, Part, EBSReturnEnd::Cancelled);
	}
}

void UBSReturnSubsystem::StartFor(ACharacter* Hero)
{
	UBSReturnComponent* Part = ComponentOf(Hero, true);
	if (!Part)
	{
		return;
	}
	float Left = 0.f;
	EBSReturnStuck Stuck = EBSReturnStuck::None;
	const EBSReturnRefusal Refusal = Evaluate(Hero, &Left, &Stuck);
	if (Refusal != EBSReturnRefusal::None)
	{
		Refuse(Hero, Part, Refusal, Left);
		return;
	}
	const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
	Part->bWaiting = true;
	Part->WaitStarted = Now();
	Part->WaitSeconds = UBSReturnSettings::Get()->WaitSeconds;
	Part->LastHealth = Combat ? Combat->GetHealth() : 0.f;
	++Part->StartSerial;
	UE_LOG(LogBrokenSky, Display, TEXT("Return: %s waits %.1f s to return to the village (stuck: %s; cooldown left %.0f s%s)"), *IBSHeroPawn::NameOf(Hero), Part->WaitSeconds,
		StuckWord(Stuck), Left, (Left > 0.f && Stuck != EBSReturnStuck::None) ? TEXT(", waived: he is stuck") : TEXT(""));
	FBSNetRequests::NotifyHero(Hero, StateKind, FBSNetArgs().AddInt(NoticeStarted).AddFloat(Part->WaitSeconds));
	if (Part->WaitSeconds <= 0.f)
	{
		EndFor(Hero, Part, EBSReturnEnd::Arrived);
	}
}

void UBSReturnSubsystem::Refuse(ACharacter* Hero, UBSReturnComponent* Part, EBSReturnRefusal Refusal, float CooldownLeft)
{
	Part->LastRefusal = Refusal;
	++Part->RefusalSerial;
	UE_LOG(LogBrokenSky, Display, TEXT("Return: %s may not return to the village now: %s%s"), *IBSHeroPawn::NameOf(Hero), RefusalWord(Refusal),
		Refusal == EBSReturnRefusal::Cooldown ? *FString::Printf(TEXT(" (%.0f s left)"), CooldownLeft) : TEXT(""));
	FBSNetRequests::NotifyHero(Hero, StateKind, FBSNetArgs().AddInt(NoticeRefused).AddInt(static_cast<int32>(Refusal)).AddFloat(CooldownLeft));
}

void UBSReturnSubsystem::EndFor(ACharacter* Hero, UBSReturnComponent* Part, EBSReturnEnd End)
{
	Part->bWaiting = false;
	bool bGotOff = false;
	float Yaw = Hero->GetActorRotation().Yaw;
	// The button's rest is waived only for one who is stuck. One who began his wait stuck and is out of it at its end
	// (he swam to the bank) while the button still rests is refused, as he would be if he asked now.
	const float RestLeft = Part->GetCooldownLeft();
	const bool bRests = End == EBSReturnEnd::Arrived && RestLeft > 0.f && StuckOf(Hero) == EBSReturnStuck::None;
	if (bRests)
	{
		End = EBSReturnEnd::Cancelled;
	}
	if (End == EBSReturnEnd::Arrived)
	{
		FName Place;
		FVector Middle;
		FString Name;
		const FVector From = Hero->GetActorLocation();
		if (ChooseVillage(Hero, From, Place, Middle, Yaw, &Name) && PlaceHero(Hero, Middle, Yaw, bGotOff))
		{
			Part->LastPlace = Place;
			Part->CooldownUntil = Now() + UBSReturnSettings::Get()->CooldownSeconds;
			UE_LOG(LogBrokenSky, Display, TEXT("Return: %s returned to the village: %s (%s) at x=%.0f y=%.0f z=%.0f yaw=%.0f, %.0f m from where he waited%s; the button rests %.0f s"),
				*IBSHeroPawn::NameOf(Hero), *Name, *Place.ToString(), Middle.X, Middle.Y, Middle.Z, Yaw, FVector::Dist2D(From, Middle) / 100.0, bGotOff ? TEXT(", off his mount") : TEXT(""),
				UBSReturnSettings::Get()->CooldownSeconds);
			if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
			{
				Save->RequestSave(TEXT("returned to the village"));
			}
			UBSHeroWaySubsystem::Keep(Hero, TEXT("returned to the village"));
		}
		else
		{
			End = EBSReturnEnd::NoPlace;
		}
	}
	Part->LastEnd = End;
	++Part->EndSerial;
	if (End != EBSReturnEnd::Arrived)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Return: %s's wait to return to the village ended: %s"), *IBSHeroPawn::NameOf(Hero), EndWord(End));
	}
	FBSNetRequests::NotifyHero(Hero, StateKind, FBSNetArgs().AddInt(NoticeEnded).AddInt(static_cast<int32>(End)).AddInt(bGotOff ? 1 : 0)
		.AddFloat(UBSReturnSettings::Get()->CooldownSeconds).AddFloat(Yaw));
	if (bRests)
	{
		Refuse(Hero, Part, EBSReturnRefusal::Cooldown, RestLeft);
	}
}

bool UBSReturnSubsystem::PlaceHero(ACharacter* Hero, const FVector& Middle, float Yaw, bool& bOutGotOff)
{
	UBSMountComponent* Mount = Hero->FindComponentByClass<UBSMountComponent>();
	bOutGotOff = Mount && Mount->HasMount();
	if (FBSNet::IsServerCopyOfRemote(Hero))
	{
		// His own client leads the mount and the glide (it gets off and closes its wing when told, hero.return_state);
		// the server moves him and its movement check starts again from there; the engine's correction puts him there on
		// his machine. A hero with no such movement cannot be moved, and has not arrived.
		UBSHeroMovementComponent* Moved = Hero->FindComponentByClass<UBSHeroMovementComponent>();
		if (!Moved)
		{
			bOutGotOff = false;
			UE_LOG(LogBrokenSky, Warning, TEXT("Return: %s cannot be moved by the server (no hero's movement on his pawn)"), *IBSHeroPawn::NameOf(Hero));
			return false;
		}
		Moved->ServerPlace(Middle, Yaw);
		// ServerPlace leaves a pawn it has no say over where it is: he has arrived only if he stands there now, within
		// 5 cm of the spot.
		if (!(FVector::DistSquared(Hero->GetActorLocation(), Middle) <= 25.0))
		{
			bOutGotOff = false;
			UE_LOG(LogBrokenSky, Warning, TEXT("Return: %s was not moved by the server: he stands %.0f cm from the place he was to be put at"), *IBSHeroPawn::NameOf(Hero),
				FVector::Dist(Hero->GetActorLocation(), Middle));
			return false;
		}
		return true;
	}
	// The move first, and nothing else until he stands there: one who was not moved keeps his mount, his wing, his
	// facing and the camera as they were.
	Hero->SetActorLocation(Middle, false, nullptr, ETeleportType::TeleportPhysics);
	if (!(FVector::DistSquared(Hero->GetActorLocation(), Middle) <= 25.0))
	{
		bOutGotOff = false;
		UE_LOG(LogBrokenSky, Warning, TEXT("Return: %s was not moved: he stands %.0f cm from the place he was to be put at"), *IBSHeroPawn::NameOf(Hero), FVector::Dist(Hero->GetActorLocation(), Middle));
		return false;
	}
	if (bOutGotOff)
	{
		Mount->DismountAtOnce();
	}
	if (UBSGlideComponent* Glide = Hero->FindComponentByClass<UBSGlideComponent>(); Glide && Glide->IsGliding())
	{
		Glide->EndGlide();
	}
	// On his feet at the spot, facing as he is told.
	Hero->SetActorLocationAndRotation(Middle, FRotator(0.f, Yaw, 0.f), false, nullptr, ETeleportType::TeleportPhysics);
	Hero->GetCharacterMovement()->StopMovementImmediately();
	// The hero turns to the facing he is told (as the revive and the save do), and the camera looks the same way.
	if (IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero))
	{
		Body->SetFacingYaw(Yaw);
	}
	if (AController* Controller = Hero->GetController())
	{
		Controller->SetControlRotation(FRotator(Controller->GetControlRotation().Pitch, Yaw, 0.f));
	}
	return true;
}

void UBSReturnSubsystem::WatchLoadedInTrap(ACharacter* Hero, const FString& Why)
{
	if (UBSReturnComponent* Part = Hero ? ComponentOf(Hero, true) : nullptr)
	{
		Part->bTrapWatch = true;
		Part->TrapWatchSeconds = 0.f;
		Part->TrapWatchWhy = Why;
		UE_LOG(LogBrokenSky, Display, TEXT("Return: %s is loaded in a trap (%s): put at the village in %.1f s unless he is out of it by then"),
			*IBSHeroPawn::NameOf(Hero), *Why, UBSReturnSettings::Get()->TrapLoadHoldSeconds);
	}
}

bool UBSReturnSubsystem::PutAtVillage(ACharacter* Hero, const FVector& From, const FString& Why)
{
	if (!Hero)
	{
		return false;
	}
	UBSReturnComponent* Part = ComponentOf(Hero, true);
	FName Place;
	FVector Middle;
	float Yaw = Hero->GetActorRotation().Yaw;
	FString Name;
	bool bGotOff = false;
	if (!ChooseVillage(Hero, From, Place, Middle, Yaw, &Name))
	{
		// No village has room (a level without the zone's places): where a fallen hero would stand again.
		const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
		if (!Combat)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Return: %s should be put at a village (%s), and no place has room"), *IBSHeroPawn::NameOf(Hero), *Why);
			return false;
		}
		const FVector Ground = Combat->FindRevivePoint(From, Name);
		Middle = Ground + FVector(0.0, 0.0, HalfHeightOf(Hero) + 3.0);
	}
	if (!PlaceHero(Hero, Middle, Yaw, bGotOff))
	{
		// Nothing was done: a wait he is in goes on, and ends by its own rules.
		return false;
	}
	if (Part && Part->bWaiting)
	{
		// He is at the village by another way than his wait: the wait is over (his client hears "arrived" below).
		Part->bWaiting = false;
		Part->LastEnd = EBSReturnEnd::Cancelled;
		++Part->EndSerial;
	}
	if (Part)
	{
		Part->LastPlace = Place;
		Part->NothingUnderSeconds = 0.f;
		Part->FallingSeconds = 0.f;
		Part->bTrapWatch = false;
	}
	// His client is told as at a wait's end, with no rest for the button.
	FBSNetRequests::NotifyHero(Hero, StateKind, FBSNetArgs().AddInt(NoticeEnded).AddInt(static_cast<int32>(EBSReturnEnd::Arrived)).AddInt(bGotOff ? 1 : 0)
		.AddFloat(Part ? Part->GetCooldownLeft() : 0.f).AddFloat(Yaw));
	UE_LOG(LogBrokenSky, Display, TEXT("Return: %s is put at the village, %s (%s), at x=%.0f y=%.0f z=%.0f: %s (he was at x=%.0f y=%.0f z=%.0f)"), *IBSHeroPawn::NameOf(Hero), *Name,
		Place.IsNone() ? TEXT("where a fallen hero stands again") : *Place.ToString(), Middle.X, Middle.Y, Middle.Z, *Why, From.X, From.Y, From.Z);
	return true;
}

// ---------------------------------------------------------------------------------------------- what may he do, where would he go

EBSReturnRefusal UBSReturnSubsystem::Evaluate(const APawn* Hero, float* OutCooldownLeft, EBSReturnStuck* OutStuck) const
{
	if (OutCooldownLeft)
	{
		*OutCooldownLeft = 0.f;
	}
	if (OutStuck)
	{
		*OutStuck = EBSReturnStuck::None;
	}
	if (!IBSHeroPawn::CharacterOf(Hero))
	{
		return EBSReturnRefusal::NoHero;
	}
	const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
	const UBSReturnComponent* Part = FindComponent(Hero);
	const EBSReturnStuck Stuck = StuckOf(Hero);
	const float Left = Part ? Part->GetCooldownLeft() : 0.f;
	if (OutCooldownLeft)
	{
		*OutCooldownLeft = Left;
	}
	if (OutStuck)
	{
		*OutStuck = Stuck;
	}
	if (Combat && Combat->IsDead())
	{
		return EBSReturnRefusal::Dead;
	}
	if (Combat && Combat->IsInCombat())
	{
		return EBSReturnRefusal::Fight;
	}
	if (Part && Part->bWaiting)
	{
		return EBSReturnRefusal::Waiting;
	}
	return (Left > 0.f && Stuck == EBSReturnStuck::None) ? EBSReturnRefusal::Cooldown : EBSReturnRefusal::None;
}

const FBSReturnTrap* UBSReturnSubsystem::FindTrap(const FVector& Feet) const
{
	for (const FBSReturnTrap& Trap : Traps())
	{
		if (Feet.Z < Trap.Below && FVector2D::DistSquared(FVector2D(Feet.X, Feet.Y), Trap.Centre) <= FMath::Square(static_cast<double>(Trap.Radius)))
		{
			return &Trap;
		}
	}
	return nullptr;
}

EBSReturnStuck UBSReturnSubsystem::StuckOf(const APawn* Hero) const
{
	const ACharacter* Character = IBSHeroPawn::CharacterOf(Hero);
	const UCharacterMovementComponent* Move = Character ? Character->GetCharacterMovement() : nullptr;
	const UWorld* World = GetWorld();
	if (!Move || !World)
	{
		return EBSReturnStuck::None;
	}
	const UBSReturnSettings* Settings = UBSReturnSettings::Get();
	const UBSReturnComponent* Part = FindComponent(Hero);
	const FVector Feet = FeetOf(Character);
	if (FindTrap(Feet))
	{
		return EBSReturnStuck::Trap;
	}
	if (Part && Part->bNothingUnder && Part->NothingUnderSeconds > 0.f)
	{
		return EBSReturnStuck::UnderWorld;
	}
	// Deep water: his own swim says so where it runs (single player, his own client); the water's level over his feet
	// everywhere (the server does not run the swim).
	const UBSSwimComponent* Swim = Character->FindComponentByClass<UBSSwimComponent>();
	if (Swim && Swim->IsSwimming())
	{
		return EBSReturnStuck::Water;
	}
	FBSWaterSample Water;
	const UBSMoveSubsystem* Waters = UBSMoveSubsystem::Get(World);
	if (Waters && Waters->WaterAt(Feet, Water) && Water.bWater && Water.SurfaceZ - Feet.Z >= Settings->StuckWaterDepth)
	{
		return EBSReturnStuck::Water;
	}
	if (Part && Part->FallingSeconds >= Settings->StuckFallSeconds)
	{
		return EBSReturnStuck::Falling;
	}
	if (Move->IsMovingOnGround())
	{
		// What is under his feet now, looked at here (the movement's own floor is stale right after a teleport): nothing
		// within 60 cm, or a slope steeper than he can stand on.
		FHitResult Under;
		FCollisionQueryParams Params(SCENE_QUERY_STAT(BSReturnFloor), false, Character);
		const bool bFlatUnder = World->LineTraceSingleByObjectType(Under, Feet + FVector(0.0, 0.0, 30.0), Feet - FVector(0.0, 0.0, 60.0), FCollisionObjectQueryParams(ECC_WorldStatic), Params)
			&& Under.ImpactNormal.Z >= Move->GetWalkableFloorZ() - 0.05f;
		// One trace down the middle can fall in a crack or on an edge: the movement's own floor decides then.
		if (!bFlatUnder && !Move->CurrentFloor.IsWalkableFloor())
		{
			return EBSReturnStuck::NoGround;
		}
		if (!UBSSaveSubsystem::HasRoomAt(World, Character, Feet, HalfHeightOf(Character), RadiusOf(Character), Under.bBlockingHit ? Under.GetComponent() : Move->CurrentFloor.HitResult.GetComponent()))
		{
			return EBSReturnStuck::NoRoom;
		}
	}
	else if (Move->MovementMode == MOVE_None)
	{
		// Held with no way of moving at all, alive (a dead hero is refused before this is asked).
		return EBSReturnStuck::NoGround;
	}
	return EBSReturnStuck::None;
}

bool UBSReturnSubsystem::PlacePoint(FName PlaceId, FVector& OutPoint, FString* OutName) const
{
	if (const TArray<FBSSafePlace>* Places = SafePlacesOf(this))
	{
		for (const FBSSafePlace& Place : *Places)
		{
			if (Place.Id == PlaceId)
			{
				OutPoint = Place.bHasStand ? Place.Stand : Place.Pos;
				if (OutName)
				{
					*OutName = Place.Name;
				}
				return true;
			}
		}
	}
	return false;
}

bool UBSReturnSubsystem::FindSpot(const ACharacter* Hero, const FVector& Point, FVector& OutMiddle) const
{
	UWorld* World = GetWorld();
	const UBSReturnSettings* Settings = UBSReturnSettings::Get();
	const float HalfHeight = HalfHeightOf(Hero);
	const float Radius = RadiusOf(Hero);
	// Ground to stand on, on rings round the place's point (the point first, then every 2 m out to SpotSearch, twelve
	// points a ring): the first thing under the sky there, flat enough, with room for his body, no deep water, and
	// lying on the land (the Landscape) or at most a step over it: a square's paving or a court's stones, never a
	// roof, a gate's top or a tree. (The save's FindOpenGroundNear wants bare land and finds none on a paved square.)
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BSReturnSpot), false, Hero);
	const FCollisionObjectQueryParams Static(ECC_WorldStatic);
	const UBSMoveSubsystem* Waters = UBSMoveSubsystem::Get(World);
	const float WalkableZ = Hero && Hero->GetCharacterMovement() ? Hero->GetCharacterMovement()->GetWalkableFloorZ() : 0.7f;
	FString Last = TEXT("nothing at all under its point");
	for (float Ring = 0.f; Ring <= Settings->SpotSearch; Ring += 200.f)
	{
		const int32 Count = Ring <= 0.f ? 1 : 12;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const float Angle = 2.f * PI * Index / Count;
			const FVector2D At(Point.X + Ring * FMath::Cos(Angle), Point.Y + Ring * FMath::Sin(Angle));
			FHitResult Top;
			if (!World->LineTraceSingleByObjectType(Top, FVector(At.X, At.Y, 100000.0), FVector(At.X, At.Y, -100000.0), Static, Params))
			{
				continue;
			}
			FVector Land;
			bool bLand = false;
			bool bOpenLand = false;
			if (Top.ImpactNormal.Z < WalkableZ)
			{
				Last = TEXT("too steep");
				continue;
			}
			if (UBSSaveSubsystem::FindLandAt(World, Hero, At, HalfHeight, Radius, Land, bLand, bOpenLand) && bLand && Top.ImpactPoint.Z - Land.Z > 150.0)
			{
				Last = FString::Printf(TEXT("the first thing there stands %.1f m over the land (a roof, a tree)"), (Top.ImpactPoint.Z - Land.Z) / 100.0);
				continue;
			}
			if (Waters && Waters->DepthAt(Top.ImpactPoint) > 20.f)
			{
				Last = TEXT("water");
				continue;
			}
			if (!UBSSaveSubsystem::HasRoomAt(World, Hero, Top.ImpactPoint, HalfHeight, Radius, Top.GetComponent()))
			{
				Last = TEXT("no room for his body");
				continue;
			}
			// Clear of everybody, a little wider than his own body (FreeSpotNear: the same capsule against people and the
			// level). The wider capsule is made at least as tall as it is round (FreeSpotNear adds 12 cm round): a capsule
			// rounder than it is tall is a ball, and a ball that wide sinks into the ground it stands on.
			const float Round = Radius + Settings->CrowdRoom;
			const float Tall = FMath::Max(HalfHeight, Round + 12.f + 5.f);
			const FVector Middle = Top.ImpactPoint + FVector(0.0, 0.0, Tall + 3.0);
			FVector Free;
			if (FBSNetSpots::FreeSpotNear(World, Middle, 0.f, Round, Tall, Free, Hero, false))
			{
				OutMiddle = Free - FVector(0.0, 0.0, Tall - HalfHeight - 1.0);
				return true;
			}
			Last = TEXT("somebody stands there");
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Return: no spot round x=%.0f y=%.0f (the last refused: %s)"), Point.X, Point.Y, *Last);
	return false;
}

bool UBSReturnSubsystem::ChooseVillage(const ACharacter* Hero, const FVector& From, FName& OutPlace, FVector& OutMiddle, float& OutYaw, FString* OutName) const
{
	const TArray<FBSSafePlace>* Places = SafePlacesOf(this);
	if (!Hero || !Places)
	{
		return false;
	}
	const FName Default = UBSReturnSettings::Get()->DefaultPlace;
	const UBSReturnComponent* Part = FindComponent(Hero);
	TArray<const FBSSafePlace*> Order;
	for (const FBSSafePlace& Place : *Places)
	{
		if (Place.Id == Default || (Part && Part->Found.Contains(Place.Id)))
		{
			Order.Add(&Place);
		}
	}
	auto PointOf = [](const FBSSafePlace& Place) { return Place.bHasStand ? Place.Stand : Place.Pos; };
	Order.Sort([&From, &PointOf](const FBSSafePlace& A, const FBSSafePlace& B) { return FVector::DistSquared2D(PointOf(A), From) < FVector::DistSquared2D(PointOf(B), From); });
	for (const FBSSafePlace* Place : Order)
	{
		if (FindSpot(Hero, PointOf(*Place), OutMiddle))
		{
			OutPlace = Place->Id;
			if (Place->bHasStand)
			{
				OutYaw = Place->StandYaw;
			}
			if (OutName)
			{
				*OutName = Place->Name;
			}
			return true;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Return: %s has no open ground with room within %.0f m: the next village"), *Place->Name, UBSReturnSettings::Get()->SpotSearch / 100.f);
	}
	return false;
}

// ---------------------------------------------------------------------------------------------- words

FString UBSReturnSubsystem::ReasonText(EBSReturnRefusal Refusal, float CooldownLeft)
{
	switch (Refusal)
	{
	case EBSReturnRefusal::Fight:
		return BSLOC("Not during a fight");
	case EBSReturnRefusal::Dead:
		return BSLOC("Not while dead");
	case EBSReturnRefusal::Waiting:
		return WaitWords;
	case EBSReturnRefusal::Cooldown:
	{
		const int32 Seconds = FMath::Max(FMath::CeilToInt(CooldownLeft), 1);
		return Seconds >= 60 ? BSFMT("Ready in {Minutes} min {Seconds} s", { TEXT("Minutes"), Seconds / 60 }, { TEXT("Seconds"), Seconds % 60 })
			: BSFMT("Ready in {Seconds} s", { TEXT("Seconds"), Seconds });
	}
	default:
		return FString();
	}
}

const TCHAR* UBSReturnSubsystem::RefusalWord(EBSReturnRefusal Refusal)
{
	switch (Refusal)
	{
	case EBSReturnRefusal::None: return TEXT("none");
	case EBSReturnRefusal::NoHero: return TEXT("nohero");
	case EBSReturnRefusal::Dead: return TEXT("dead");
	case EBSReturnRefusal::Fight: return TEXT("fight");
	case EBSReturnRefusal::Waiting: return TEXT("waiting");
	case EBSReturnRefusal::Cooldown: return TEXT("cooldown");
	}
	return TEXT("?");
}

const TCHAR* UBSReturnSubsystem::StuckWord(EBSReturnStuck Stuck)
{
	switch (Stuck)
	{
	case EBSReturnStuck::None: return TEXT("none");
	case EBSReturnStuck::Water: return TEXT("water");
	case EBSReturnStuck::Trap: return TEXT("trap");
	case EBSReturnStuck::NoGround: return TEXT("noground");
	case EBSReturnStuck::NoRoom: return TEXT("noroom");
	case EBSReturnStuck::Falling: return TEXT("falling");
	case EBSReturnStuck::UnderWorld: return TEXT("underworld");
	}
	return TEXT("?");
}

const TCHAR* UBSReturnSubsystem::EndWord(EBSReturnEnd End)
{
	switch (End)
	{
	case EBSReturnEnd::None: return TEXT("none");
	case EBSReturnEnd::Arrived: return TEXT("arrived");
	case EBSReturnEnd::Damage: return TEXT("damage");
	case EBSReturnEnd::Fight: return TEXT("fight");
	case EBSReturnEnd::Cast: return TEXT("cast");
	case EBSReturnEnd::Died: return TEXT("died");
	case EBSReturnEnd::Cancelled: return TEXT("cancelled");
	case EBSReturnEnd::NoPlace: return TEXT("noplace");
	}
	return TEXT("?");
}

FString UBSReturnSubsystem::Describe(APawn* Hero) const
{
	const ACharacter* Character = IBSHeroPawn::CharacterOf(Hero);
	if (!Character)
	{
		return TEXT("no hero");
	}
	float Left = 0.f;
	EBSReturnStuck Stuck = EBSReturnStuck::None;
	const EBSReturnRefusal Refusal = Evaluate(Hero, &Left, &Stuck);
	const UBSReturnComponent* Part = FindComponent(Hero);
	const FVector Feet = FeetOf(Character);
	const FBSReturnTrap* Trap = FindTrap(Feet);
	TArray<FString> Found;
	if (Part)
	{
		for (const FName& Id : Part->Found)
		{
			Found.Add(Id.ToString());
		}
		Found.Sort();
	}
	FName Place;
	FVector Middle = FVector::ZeroVector;
	float Yaw = Character->GetActorRotation().Yaw;
	FString Name;
	const bool bPlace = ChooseVillage(Character, Character->GetActorLocation(), Place, Middle, Yaw, &Name);
	FVector Point = FVector::ZeroVector;
	const bool bPoint = bPlace && PlacePoint(Place, Point);
	return FString::Printf(TEXT("%s, feet at x=%.0f y=%.0f z=%.0f: %s (cooldown left %.0f s); stuck %s%s; waiting %s; last end %s; last refusal %s; rescues %d; found [%s] (and %s always); would go to %s at x=%.0f y=%.0f z=%.0f yaw=%.0f, %.1f m from its point"),
		*IBSHeroPawn::NameOf(Hero), Feet.X, Feet.Y, Feet.Z, Refusal == EBSReturnRefusal::None ? TEXT("may return") : *FString::Printf(TEXT("refused: %s"), RefusalWord(Refusal)), Left,
		StuckWord(Stuck), Trap ? *FString::Printf(TEXT(" (%s)"), *Trap->Id.ToString()) : TEXT(""), (Part && Part->bWaiting) ? TEXT("yes") : TEXT("no"),
		Part ? EndWord(Part->LastEnd) : TEXT("none"), Part ? RefusalWord(Part->LastRefusal) : TEXT("none"), Part ? Part->Rescues : 0, *FString::Join(Found, TEXT(", ")),
		*UBSReturnSettings::Get()->DefaultPlace.ToString(), bPlace ? *FString::Printf(TEXT("%s (%s)"), *Name, *Place.ToString()) : TEXT("no village with room"), Middle.X, Middle.Y, Middle.Z, Yaw,
		bPoint ? FVector::Dist2D(Point, Middle) / 100.0 : 0.0);
}

// ---------------------------------------------------------------------------------------------- the player's own screen

void UBSReturnSubsystem::ShowOwn(float DeltaTime)
{
	UBSUISubsystem* Interface = UBSUISubsystem::Get(this);
	ACharacter* Hero = Interface ? Interface->GetHero() : nullptr;
	UBSReturnComponent* Part = ComponentOf(Hero, Hero != nullptr);
	if (!Part)
	{
		return;
	}
	if (ShownPart.Get() != Part)
	{
		// Another hero (a new body, a new level): what his part did before is not shown again.
		ShownPart = Part;
		ShownStart = Part->StartSerial;
		ShownEnd = Part->EndSerial;
		ShownRefusal = Part->RefusalSerial;
		bBarOurs = false;
	}
	const FBSUICast& Bar = Interface->GetModel().Cast;
	if (Part->StartSerial != ShownStart)
	{
		ShownStart = Part->StartSerial;
		Interface->StartCast(WaitWords, Part->WaitSeconds);
		BarStart = Interface->GetModel().Cast.Start;
		bBarOurs = true;
	}
	if (Part->EndSerial != ShownEnd)
	{
		ShownEnd = Part->EndSerial;
		if (bBarOurs && Bar.EndKind == 0 && Bar.Start == BarStart)
		{
			Interface->EndCast(Part->LastEnd != EBSReturnEnd::Arrived);
		}
		bBarOurs = false;
		if (Part->LastEnd == EBSReturnEnd::Damage || Part->LastEnd == EBSReturnEnd::Fight || Part->LastEnd == EBSReturnEnd::Cast || Part->LastEnd == EBSReturnEnd::Died)
		{
			Interface->ShowError(BSLOC("The return to the village was broken."));
		}
		else if (Part->LastEnd == EBSReturnEnd::NoPlace)
		{
			Interface->ShowError(BSLOC("There is no free place in the village now."));
		}
	}
	if (Part->RefusalSerial != ShownRefusal)
	{
		ShownRefusal = Part->RefusalSerial;
		if (Part->LastRefusal == EBSReturnRefusal::Fight)
		{
			Interface->ShowError(BSLOC("You cannot return to the village during a fight."));
		}
		else if (Part->LastRefusal == EBSReturnRefusal::Cooldown)
		{
			Interface->ShowError(BSLOC("You cannot return to the village yet."));
		}
		else if (Part->LastRefusal == EBSReturnRefusal::Dead)
		{
			Interface->ShowError(BSLOC("Not while dead"));
		}
		Interface->PlaySound(TEXT("error"));
	}
	// Escape (or another cast) took the bar while he waits: his wait ends with it. (A bar that ran out by itself is no
	// such end: on a joined client the server's word that he arrived may come a moment after it.)
	if (Part->bWaiting && bBarOurs && (Bar.Start != BarStart || Bar.EndKind == 2))
	{
		bBarOurs = false;
		CancelReturn(Hero);
	}
}

// ---------------------------------------------------------------------------------------------- the save (single player)

void UBSReturnSubsystem::WriteSave(FJsonObject& Out) const
{
	// The save is single player's alone (UBSSaveSubsystem::HasSlot): its hero is the one player's.
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	WritePart(FindComponent(Controller ? Controller->GetPawn() : nullptr), Out);
}

void UBSReturnSubsystem::WritePart(const UBSReturnComponent* Part, FJsonObject& Out)
{
	TArray<TSharedPtr<FJsonValue>> Found;
	if (Part)
	{
		TArray<FName> Ids = Part->Found.Array();
		Ids.Sort([](const FName& A, const FName& B) { return A.LexicalLess(B); });
		for (const FName& Id : Ids)
		{
			Found.Add(MakeShared<FJsonValueString>(Id.ToString()));
		}
	}
	Out.SetArrayField(TEXT("found"), Found);
	Out.SetNumberField(TEXT("cooldown_left"), Part ? FMath::RoundToDouble(Part->GetCooldownLeft()) : 0.0);
}

void UBSReturnSubsystem::ReadSave(const FJsonObject& In, int32 SavedVersion)
{
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (UBSReturnComponent* Part = ComponentOf(Controller ? Controller->GetPawn() : nullptr, true))
	{
		ReadPart(*Part, In);
	}
}

void UBSReturnSubsystem::ReadPart(UBSReturnComponent& Part, const FJsonObject& In) const
{
	Part.Found.Reset();
	const TArray<TSharedPtr<FJsonValue>>* Found = nullptr;
	if (In.TryGetArrayField(TEXT("found"), Found))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Found)
		{
			FString Id;
			if (Each.IsValid() && Each->TryGetString(Id) && Id.Len() < NAME_SIZE && !FName(*Id, FNAME_Find).IsNone())   // (a word the game does not know is no village, and is not made a name of it)
			{
				Part.Found.Add(FName(*Id, FNAME_Find));
			}
		}
	}
	double Left = 0.0;
	In.TryGetNumberField(TEXT("cooldown_left"), Left);
	Left = FMath::IsFinite(Left) ? FMath::Clamp(Left, 0.0, static_cast<double>(UBSReturnSettings::Get()->CooldownSeconds)) : 0.0;
	Part.CooldownUntil = Left > 0.0 ? Now() + Left : 0.0;
	Part.bWaiting = false;
}

void UBSReturnSubsystem::ResetSave()
{
	// A new hero, or a save from before the way back (it has no section): Dawnglade only, the button ready.
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (UBSReturnComponent* Part = ComponentOf(Controller ? Controller->GetPawn() : nullptr, true))
	{
		ResetPart(*Part);
	}
}

void UBSReturnSubsystem::ResetPart(UBSReturnComponent& Part)
{
	Part.Found.Reset();
	Part.CooldownUntil = 0.0;
	Part.bWaiting = false;
}

// ---------------------------------------------------------------------------------------------- each player's hero, on a realm server

bool UBSReturnSubsystem::IsReadyFor(const FBSNetHeroRef& Hero) const
{
	return true;   // (his part is made where it is read into)
}

bool UBSReturnSubsystem::WriteHero(const FBSNetHeroRef& Hero, FJsonObject& Out) const
{
	const UBSReturnComponent* Part = FindComponent(Hero.Body);
	WritePart(Part, Out);
	return Part != nullptr;
}

bool UBSReturnSubsystem::ReadHero(const FBSNetHeroRef& Hero, const FJsonObject& In, int32 SavedVersion)
{
	UBSReturnComponent* Part = ComponentOf(Hero.Body, true);
	if (!Part)
	{
		return false;
	}
	ReadPart(*Part, In);
	Part->bRead = true;
	Part->bTellAll = true;
	UE_LOG(LogBrokenSky, Display, TEXT("Return: %s as his record has it: %s"), *IBSHeroPawn::NameOf(Hero.Body), *Describe(Hero.Body));
	return true;
}

void UBSReturnSubsystem::StartHero(const FBSNetHeroRef& Hero)
{
	if (UBSReturnComponent* Part = ComponentOf(Hero.Body, true))
	{
		ResetPart(*Part);
		Part->bRead = true;
		Part->bTellAll = true;
	}
}
