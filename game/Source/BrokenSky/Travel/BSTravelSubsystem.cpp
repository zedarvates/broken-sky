#include "BSTravelSubsystem.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSGameState.h"
#include "Net/BSOdycerIsolation.h"
#include "BSTravelCheats.h"
#include "BSTravelSettings.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSEffectsSubsystem.h"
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
#include "BSNpcSubsystem.h"
#include "BSSaveSubsystem.h"
#include "BSText.h"
#include "BSUIStyle.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/TextureRenderTarget2D.h"
#include "TextureResource.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/SlateRenderer.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Slate/WidgetRenderer.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	const FName TravelGoKind(TEXT("travel.go"));
	const FName TravelStateKind(TEXT("travel.state"));
	const FName TravelFlashKind(TEXT("travel.flash"));

	/** travel.state's first number. */
	enum ETravelNotice : int32
	{
		TravelArrived = 0,
		TravelRefused = 1,
		TravelUnlocked = 2,
		/** All he has unlocked, as his record has it: nothing is said to the player. The second number is 1 for the first of
		 *  them, which begins the list anew. */
		TravelListed = 3,
	};

	/** The player's own hero on this machine: a hero's body, never a spectator's (none on a dedicated server, and none
	 *  before he stands in the world). */
	APawn* TravelOwnHero(const UWorld* World)
	{
		const APlayerController* Own = World ? World->GetFirstPlayerController() : nullptr;
		APawn* Pawn = (Own && Own->IsLocalController()) ? Own->GetPawn() : nullptr;
		return IBSHeroPawn::CharacterOf(Pawn) ? Pawn : nullptr;
	}

	float TravelHalfHeight(const ACharacter* Hero)
	{
		return Hero && Hero->GetCapsuleComponent() ? Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
	}

	float TravelRadius(const ACharacter* Hero)
	{
		return Hero && Hero->GetCapsuleComponent() ? Hero->GetCapsuleComponent()->GetScaledCapsuleRadius() : 40.f;
	}

	FVector TravelFeetOf(const APawn* Hero)
	{
		return Hero->GetActorLocation() - FVector(0.0, 0.0, TravelHalfHeight(IBSHeroPawn::CharacterOf(Hero)));
	}

	FVector TravelVector(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field)
	{
		const TArray<TSharedPtr<FJsonValue>>* Point = nullptr;
		if (Object.IsValid() && Object->TryGetArrayField(Field, Point) && Point && Point->Num() >= 3)
		{
			return FVector((*Point)[0]->AsNumber(), (*Point)[1]->AsNumber(), (*Point)[2]->AsNumber());
		}
		return FVector::ZeroVector;
	}

	/** In the air: falling or jumping (his movement), or gliding. */
	bool TravelInAir(const APawn* Hero)
	{
		const ACharacter* Body = IBSHeroPawn::CharacterOf(Hero);
		if (const UBSGlideComponent* Glide = Body ? Body->FindComponentByClass<UBSGlideComponent>() : nullptr; Glide && Glide->IsGliding())
		{
			return true;
		}
		const UCharacterMovementComponent* Move = Body ? Body->GetCharacterMovement() : nullptr;
		return Move && Move->IsFalling();
	}
}

// ---------------------------------------------------------------------------------------------- set-up

UBSTravelComponent::UBSTravelComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(false);
}

UBSTravelSubsystem* UBSTravelSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSTravelSubsystem>() : nullptr;
}

bool UBSTravelSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UBSTravelSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UBSCombatSubsystem>();
	RegisterOnce();
}

void UBSTravelSubsystem::Deinitialize()
{
	if (bSectionRegistered)
	{
		if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
		{
			Save->UnregisterSection(this);
		}
		bSectionRegistered = false;
	}
	Looks.Reset();
	Names.Reset();
	Super::Deinitialize();
}

void UBSTravelSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UBSTravelCheats::RegisterWithCheatManagers();
	if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this); Save && !bSectionRegistered)
	{
		bSectionRegistered = true;
		Save->RegisterSection(this, this, 540);
	}
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		Realm->RegisterSection(this, this, 540);
	}
}

TStatId UBSTravelSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSTravelSubsystem, STATGROUP_Tickables);
}

FBSTravelData& UBSTravelSubsystem::Data()
{
	static FBSTravelData Read;
	return Read;
}

const FBSTravelData& UBSTravelSubsystem::GetData()
{
	return Data();
}

void UBSTravelSubsystem::LoadData()
{
	FBSTravelData& Out = Data();
	Out = FBSTravelData();
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), UBSCombatSettings::Get()->DataFolder, UBSTravelSettings::Get()->TravelFile));
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Root) || !Root.IsValid())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Travel: no destinations read from %s (run python Tools/Travel/make_travel.py)"), *Path);
		return;
	}
	double Number = 0.0;
	if (Root->TryGetNumberField(TEXT("reach_cm"), Number) && Number > 0.0) { Out.ReachCm = static_cast<float>(Number); }
	if (Root->TryGetNumberField(TEXT("found_cm"), Number) && Number > 0.0) { Out.FoundCm = static_cast<float>(Number); }
	FString Word;
	Out.LevelTag = Root->TryGetStringField(TEXT("level_tag"), Word) ? FName(*Word) : FName(TEXT("Travel"));
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (Root->TryGetArrayField(TEXT("destinations"), Items))
	{
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FString Id;
			FString Name;
			if (!Item.IsValid() || !Item->TryGetObject(Object) || !Object || !(*Object)->TryGetStringField(TEXT("id"), Id) || !(*Object)->TryGetStringField(TEXT("name"), Name)
				|| !(*Object)->HasField(TEXT("sign")) || !(*Object)->HasField(TEXT("arrive")))
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Travel: a destination in %s lacks its id, its name, its sign or its arrival, and is left out"), *Path);
				continue;
			}
			FBSTravelDestination Destination;
			Destination.Id = FName(*Id);
			Destination.Name = Name;
			if ((*Object)->TryGetStringField(TEXT("place"), Word)) { Destination.Place = FName(*Word); }
			if ((*Object)->TryGetStringField(TEXT("region"), Word)) { Destination.Region = FName(*Word); }
			if ((*Object)->TryGetStringField(TEXT("way"), Word)) { Destination.Way = FName(*Word); }
			(*Object)->TryGetBoolField(TEXT("open"), Destination.bOpen);
			Destination.Sign = TravelVector(*Object, TEXT("sign"));
			Destination.Arrive = TravelVector(*Object, TEXT("arrive"));
			if ((*Object)->TryGetNumberField(TEXT("sign_yaw"), Number)) { Destination.SignYaw = static_cast<float>(Number); }
			if ((*Object)->TryGetNumberField(TEXT("arrive_yaw"), Number)) { Destination.ArriveYaw = static_cast<float>(Number); }
			(*Object)->TryGetStringField(TEXT("what"), Destination.What);
			Out.Destinations.Add(Destination);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Travel: %d destinations read from %s (reach %.0f cm, unlocked within %.0f cm)"), Out.Destinations.Num(), *Path, Out.ReachCm, Out.FoundCm);
}

void UBSTravelSubsystem::RegisterOnce()
{
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;
	LoadData();

	// The server: a player's hero travels (his client covered his screen first). Everything is checked here again, for
	// the hero whose player asked, as if a cheater had sent it.
	FBSNetRequests::Handle(TravelGoKind, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSTravelSubsystem* Travel = Hero ? UBSTravelSubsystem::Get(Hero) : nullptr;
		if (!Travel || !From || From->GetPawn() != Hero || !IBSHeroPawn::CharacterOf(Hero))
		{
			return;
		}
		Travel->Arrive(Hero, Args.Name(0), TEXT("asked by his client"));
	});

	// His client: what the server decided (arrived, with his facing and whether he got off a mount; refused, with why;
	// a destination unlocked).
	FBSNetRequests::HandleNotice(TravelStateKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		APawn* Hero = TravelOwnHero(World);
		UBSTravelSubsystem* Travel = UBSTravelSubsystem::Get(World);
		UBSTravelComponent* Part = Travel ? Travel->ComponentOf(Hero, true) : nullptr;
		if (!Part)
		{
			return;
		}
		switch (Args.Int(0, -1))
		{
		case TravelArrived:
		{
			const FName To = Args.Name(0);
			if (Part->bTravelling && Part->Going != To)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Travel: the server's word of an arrival at %s is not for the trip under way (to %s): left alone"), *To.ToString(), *Part->Going.ToString());
				break;
			}
			ACharacter* Body = IBSHeroPawn::CharacterOf(Hero);
			// The mount and the glide are led by his own client: he gets off here (his client tells the server), and his
			// wing closes. He arrives on foot whatever the server's copy of him thought of his mount.
			UBSMountComponent* Mount = Body ? Body->FindComponentByClass<UBSMountComponent>() : nullptr;
			const bool bHadMount = Mount && Mount->HasMount();
			if (bHadMount)
			{
				Mount->DismountAtOnce();
			}
			if (UBSGlideComponent* Glide = Body ? Body->FindComponentByClass<UBSGlideComponent>() : nullptr; Glide && Glide->IsGliding())
			{
				Glide->EndGlide();
			}
			Part->LastTo = To;
			Part->LastArrivedYaw = FMath::IsFinite(Args.Float(0)) ? FRotator::NormalizeAxis(Args.Float(0)) : Hero->GetActorRotation().Yaw;
			Part->bLastGotOff = Args.Int(1) != 0 || bHadMount;
			// The trip is over when he stands where the server put him (TickTrip): the word may come before the server's
			// correction of his place, and the loading screen waits for it (its hold, set in Travel).
			Part->bAwaitPlace = true;
			Part->AwaitAt = FVector(Args.Float(1), Args.Float(2), Args.Float(3));
			Part->AwaitSince = FPlatformTime::Seconds();
			if (!Part->bTravelling)
			{
				// A word that came after his client had given up: he is moved all the same.
				Part->bTravelling = true;
				Part->Going = To;
				Part->TravelSince = Part->AwaitSince;
			}
			Travel->TickTrip();
			break;
		}
		case TravelRefused:
		{
			const EBSTravelRefusal Refusal = static_cast<EBSTravelRefusal>(FMath::Clamp(Args.Int(1), 0, static_cast<int32>(EBSTravelRefusal::Fare)));
			const FName Asked = Args.Name(0);
			if (!Part->bTravelling || (!Asked.IsNone() && Part->Going != Asked))
			{
				// A late word of an older trip (his client gave up on it, or another is under way): only logged.
				UE_LOG(LogBrokenSky, Warning, TEXT("Travel: the server refused a trip to %s that is not under way (%s): left alone"), *Asked.ToString(), RefusalWord(Refusal));
				break;
			}
			Travel->Refuse(Hero, Part, Refusal, false);
			Travel->EndTrip(Part, TEXT("refused by the server"));
			break;
		}
		case TravelUnlocked:
		{
			const FBSTravelDestination* Destination = GetData().Find(Args.Name(0));
			if (Destination && !Part->Unlocked.Contains(Destination->Id))
			{
				Part->Unlocked.Add(Destination->Id);
				++Part->Serial;
				Travel->ShowUnlocked(*Destination);
			}
			break;
		}
		case TravelListed:
		{
			if (Args.Int(1) == 1)
			{
				Part->Unlocked.Reset();
			}
			for (const FName& Id : Args.Names)
			{
				if (GetData().Find(Id))
				{
					Part->Unlocked.Add(Id);
				}
			}
			++Part->Serial;
			break;
		}
		default:
			break;
		}
	});

	// Every other player: somebody travelled (the vanishing at his old place, the arriving at the new; feet).
	FBSNetRequests::HandleNotice(TravelFlashKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSTravelSubsystem* Travel = UBSTravelSubsystem::Get(World))
		{
			Travel->ShowFlash(FVector(Args.Float(0), Args.Float(1), Args.Float(2)), FVector(Args.Float(3), Args.Float(4), Args.Float(5)), Args.Actor(0));
		}
	});
}

// ---------------------------------------------------------------------------------------------- the heroes' parts

UBSTravelComponent* UBSTravelSubsystem::ComponentOf(APawn* Hero, bool bMake)
{
	if (!Hero)
	{
		return nullptr;
	}
	UBSTravelComponent* Part = Hero->FindComponentByClass<UBSTravelComponent>();
	if (!Part && bMake)
	{
		Part = NewObject<UBSTravelComponent>(Hero, TEXT("BSTravel"));
		Part->RegisterComponent();
	}
	return Part;
}

const UBSTravelComponent* UBSTravelSubsystem::FindComponent(const APawn* Hero)
{
	return Hero ? Hero->FindComponentByClass<UBSTravelComponent>() : nullptr;
}

bool UBSTravelSubsystem::IsTravelling(const APawn* Hero)
{
	const UBSTravelComponent* Part = FindComponent(Hero);
	return Part && Part->bTravelling;
}

// ---------------------------------------------------------------------------------------------- the rules

bool UBSTravelSubsystem::Travel(APawn* Hero, FName DestinationId)
{
	UWorld* World = GetWorld();
	UBSTravelComponent* Part = ComponentOf(Hero, true);
	if (!World || !Part)
	{
		return false;
	}
	FName From;
	const EBSTravelRefusal Refusal = Evaluate(Hero, DestinationId, &From);
	if (Refusal != EBSTravelRefusal::None)
	{
		Refuse(Hero, Part, Refusal, false);
		return false;
	}
	const FBSTravelDestination* Destination = GetData().Find(DestinationId);
	const UBSTravelSettings* Settings = UBSTravelSettings::Get();
	Part->bTravelling = true;
	Part->bAwaitPlace = false;
	Part->Going = DestinationId;
	Part->TravelSince = FPlatformTime::Seconds();
	Part->LastFrom = From;
	const int32 Trip = ++Part->TripSerial;
	UE_LOG(LogBrokenSky, Display, TEXT("Travel: %s travels from %s to %s (%s): the screen goes dark"), *IBSHeroPawn::NameOf(Hero), *From.ToString(), *DestinationId.ToString(),
		*Destination->Name);
	if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
	{
		UI->CloseTravelMap();
		UI->PlaySound(Settings->TravelSound);
	}
	// Behind the screen, once it is whole: he is moved here where the rules run; a joined client asks the server.
	TWeakObjectPtr<APawn> WeakHero(Hero);
	TWeakObjectPtr<UBSTravelSubsystem> WeakThis(this);
	TWeakObjectPtr<UBSTravelComponent> WeakPart(Part);
	auto Behind = [WeakHero, WeakThis, WeakPart, DestinationId, Trip]()
	{
		UBSTravelSubsystem* Self = WeakThis.Get();
		APawn* Traveller = WeakHero.Get();
		const UBSTravelComponent* Own = WeakPart.Get();
		if (!Self || !Traveller)
		{
			return;
		}
		// Only for this trip, still under way (a screen whose action comes after the trip was given up sends nothing).
		if (!Own || !Own->bTravelling || Own->TripSerial != Trip || Own->Going != DestinationId)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Travel: the screen is whole, but the trip to %s is over already: nothing is asked"), *DestinationId.ToString());
			return;
		}
		if (FBSNetRequests::Send(Self->GetWorld(), TravelGoKind, FBSNetArgs().AddName(DestinationId)))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Travel: the screen is whole; the server is asked to move %s to %s"), *IBSHeroPawn::NameOf(Traveller), *DestinationId.ToString());
			return;
		}
		if (FBSNet::RunsWorldRules(Self->GetWorld()))
		{
			Self->Arrive(Traveller, DestinationId, TEXT("the map's click"));
		}
	};
	UBSLoadingSubsystem* Loading = UBSLoadingSubsystem::Get(this);
	const FString Reason = FString::Printf(TEXT("fast travel to %s"), *Destination->Name);
	if (!Loading || !Loading->Cover(Reason, Settings->MaxWaitSeconds, Behind, bForceCover, false, Settings->DarkSeconds))
	{
		// No loading screen in this run (a test without -BSLoading): the move happens at once.
		Behind();
	}
	else
	{
		// The screen stays while this trip is under way: on a joined client until the server's word and his new place
		// have both come (or the screen's longest wait is over).
		Loading->HoldWhile([WeakPart, Trip]()
		{
			const UBSTravelComponent* Own = WeakPart.Get();
			return Own && Own->bTravelling && Own->TripSerial == Trip;
		});
	}
	return true;
}

void UBSTravelSubsystem::AskServer(APawn* Hero, FName DestinationId)
{
	if (FBSNetRequests::Send(GetWorld(), TravelGoKind, FBSNetArgs().AddName(DestinationId)))
	{
		if (UBSTravelComponent* Part = ComponentOf(Hero, true))
		{
			Part->bTravelling = true;
			Part->bAwaitPlace = false;
			Part->Going = DestinationId;
			Part->TravelSince = FPlatformTime::Seconds();
			++Part->TripSerial;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Travel: the server is asked straight to move %s to %s"), *IBSHeroPawn::NameOf(Hero), *DestinationId.ToString());
		return;
	}
	// Where the rules run the request is the rule itself.
	if (FBSNet::RunsWorldRules(GetWorld()))
	{
		Arrive(Hero, DestinationId, TEXT("asked straight"));
	}
}

int32 UBSTravelSubsystem::Fare() const
{
	// Ten silver at 100%. Round a fractional coin up once per trip.
	return (ABSGameState::Rule(this, TEXT("travel"), 0) + 9) / 10;
}

EBSTravelRefusal UBSTravelSubsystem::Evaluate(const APawn* Hero, FName DestinationId, FName* OutFrom, bool bTrip) const
{
	if (OutFrom)
	{
		*OutFrom = NAME_None;
	}
	if (!Hero || !IBSHeroPawn::CharacterOf(Hero))
	{
		return EBSTravelRefusal::NoHero;
	}
	if (!ABSGameState::Rule(this, TEXT("teleport"), 1)) return EBSTravelRefusal::Busy;
	const FBSTravelDestination* Destination = GetData().Find(DestinationId);
	if (!Destination || !IsSignHere(DestinationId))
	{
		return EBSTravelRefusal::NoSign;
	}
	const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
	if (!Combat)
	{
		return EBSTravelRefusal::NoHero;
	}
	if (Combat->IsDead())
	{
		return EBSTravelRefusal::Dead;
	}
	if (Combat->IsInCombat())
	{
		return EBSTravelRefusal::Fight;
	}
	const UBSTravelComponent* Part = FindComponent(Hero);
	// A trip under way refuses another; the move of that trip itself is not refused by it (where the rules run for the
	// player who sits there: Travel set it, Arrive moves him). The server's copy of a hero played from afar has no trip
	// of its own: his client's word is the request.
	if (Part && Part->bTravelling && !(bTrip && Part->Going == DestinationId))
	{
		return EBSTravelRefusal::Busy;
	}
	// The sign he stands at: the server takes a little more from a hero played from afar (his position there lags behind
	// his own screen; his keys are held while the screen comes); where he sits, a trip under way a little more (he may
	// have slid on while the screen came).
	const UBSTravelSettings* Settings = UBSTravelSettings::Get();
	const float Slack = FBSNet::IsServerCopyOfRemote(Hero) ? Settings->ServerReachSlack : (bTrip ? Settings->LeaveSlack : 0.f);
	const FBSTravelDestination* At = SignInReach(Hero, nullptr, Slack);
	if (!At)
	{
		return EBSTravelRefusal::Far;
	}
	if (OutFrom)
	{
		*OutFrom = At->Id;
	}
	if (TravelInAir(Hero))
	{
		return EBSTravelRefusal::Air;
	}
	if (At->Id == DestinationId)
	{
		return EBSTravelRefusal::Here;
	}
	if (!IsUnlocked(Hero, DestinationId))
	{
		return EBSTravelRefusal::Locked;
	}
	if (const int32 Price = Fare(); Price > 0)
	{
		const auto* Bag = UBSItemSubsystem::GetInventoryOf(Hero);
		if (!Bag || !Bag->CanAfford(Price)) return EBSTravelRefusal::Fare;
	}
	return EBSTravelRefusal::None;
}

bool UBSTravelSubsystem::Arrive(APawn* Hero, FName DestinationId, const TCHAR* Why)
{
	UWorld* World = GetWorld();
	ACharacter* Body = IBSHeroPawn::CharacterOf(Hero);
	UBSTravelComponent* Part = ComponentOf(Hero, true);
	if (!World || !Body || !Part || !FBSNet::RunsWorldRules(World))
	{
		return false;
	}
	const bool bRemote = FBSNet::IsServerCopyOfRemote(Hero);
	FName From;
	const EBSTravelRefusal Refusal = Evaluate(Hero, DestinationId, &From, true);
	if (Refusal != EBSTravelRefusal::None)
	{
		Refuse(Hero, Part, Refusal, bRemote, DestinationId);
		EndTrip(Part, TEXT("refused"));
		return false;
	}
	const FBSTravelDestination& Destination = *GetData().Find(DestinationId);
	const FVector Was = TravelFeetOf(Hero);
	FVector Middle;
	if (!FindSpot(Body, Destination.Arrive, Middle))
	{
		// Nobody can stand there now (a crowd round the sign, within ArriveSearchCm): he is not moved into anybody.
		UE_LOG(LogBrokenSky, Warning, TEXT("Travel: no open spot within %.0f cm of %s's arrival: the trip is refused"), UBSTravelSettings::Get()->ArriveSearchCm, *DestinationId.ToString());
		Refuse(Hero, Part, EBSTravelRefusal::Room, bRemote, DestinationId);
		EndTrip(Part, TEXT("refused: no room"));
		return false;
	}
	const int32 Price = Fare();
	auto* Bag = UBSItemSubsystem::GetInventoryOf(Hero);
	if (Price && (!Bag || !Bag->AddMoney(-Price)))
	{
		Refuse(Hero, Part, EBSTravelRefusal::Fare, bRemote, DestinationId);
		EndTrip(Part, TEXT("unpaid"));
		return false;
	}
	bool bGotOff = false;
	if (!PlaceHero(Body, Middle, Destination.ArriveYaw, bGotOff))
	{
		if (Price) Bag->AddMoney(Price);
		Refuse(Hero, Part, EBSTravelRefusal::NoHero, bRemote, DestinationId);
		EndTrip(Part, TEXT("not moved"));
		return false;
	}
	const FVector Now = TravelFeetOf(Hero);
	Part->LastFrom = From;
	Part->LastTo = DestinationId;
	Part->LastArrivedAt = Now;
	Part->LastArrivedYaw = Destination.ArriveYaw;
	Part->bLastGotOff = bGotOff;
	++Part->Arrivals;
	++Part->Serial;
	UE_LOG(LogBrokenSky, Display, TEXT("Travel: %s travelled from %s to %s (%s): he stands at x=%.0f y=%.0f z=%.0f facing %.0f, %.0f m from where he was%s (%s)"),
		*IBSHeroPawn::NameOf(Hero), *From.ToString(), *DestinationId.ToString(), *Destination.Name, Now.X, Now.Y, Now.Z, Destination.ArriveYaw, FVector::Dist(Was, Now) / 100.0,
		bGotOff ? TEXT("; off his mount") : TEXT(""), Why);
	if (bRemote)
	{
		FBSNetRequests::NotifyHero(Hero, TravelStateKind, FBSNetArgs().AddInt(TravelArrived).AddInt(bGotOff ? 1 : 0).AddFloat(Destination.ArriveYaw).AddName(DestinationId)
			.AddFloat(Now.X).AddFloat(Now.Y).AddFloat(Now.Z));
	}
	EndTrip(Part, TEXT("arrived"));
	// Everybody else sees him vanish and arrive: here where a player sits (not his own screen, which the loading screen
	// covers), and on every client joined to this server but his.
	const APawn* Own = TravelOwnHero(World);
	if (FBSNet::HasLocalPlayer(World) && Own != Hero)
	{
		ShowFlash(Was, Now, Hero);
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		if (Controller && !Controller->IsLocalController() && Controller->GetPawn() != Hero)
		{
			FBSNetRequests::Notify(Controller, TravelFlashKind, FBSNetArgs().AddFloat(Was.X).AddFloat(Was.Y).AddFloat(Was.Z).AddFloat(Now.X).AddFloat(Now.Y).AddFloat(Now.Z).AddActor(Hero));
		}
	}
	return true;
}

bool UBSTravelSubsystem::PlaceHero(ACharacter* Hero, const FVector& Middle, float Yaw, bool& bOutGotOff)
{
	UBSMountComponent* Mount = Hero->FindComponentByClass<UBSMountComponent>();
	bOutGotOff = Mount && Mount->HasMount();
	if (FBSNet::IsServerCopyOfRemote(Hero))
	{
		// His own client leads the mount and the glide (it gets off and closes its wing when told, travel.state); the
		// server moves him (stage 1's rule), and the engine's correction puts him there on his machine.
		UBSHeroMovementComponent* Moved = Hero->FindComponentByClass<UBSHeroMovementComponent>();
		if (!Moved)
		{
			bOutGotOff = false;
			UE_LOG(LogBrokenSky, Warning, TEXT("Travel: %s cannot be moved by the server (no hero's movement on his pawn)"), *IBSHeroPawn::NameOf(Hero));
			return false;
		}
		Moved->ServerPlace(Middle, Yaw);
		if (!(FVector::DistSquared(Hero->GetActorLocation(), Middle) <= 25.0))
		{
			bOutGotOff = false;
			UE_LOG(LogBrokenSky, Warning, TEXT("Travel: %s was not moved by the server: he stands %.0f cm from his arrival"), *IBSHeroPawn::NameOf(Hero),
				FVector::Dist(Hero->GetActorLocation(), Middle));
			return false;
		}
		return true;
	}
	Hero->SetActorLocation(Middle, false, nullptr, ETeleportType::TeleportPhysics);
	if (!(FVector::DistSquared(Hero->GetActorLocation(), Middle) <= 25.0))
	{
		bOutGotOff = false;
		UE_LOG(LogBrokenSky, Warning, TEXT("Travel: %s was not moved: he stands %.0f cm from his arrival"), *IBSHeroPawn::NameOf(Hero), FVector::Dist(Hero->GetActorLocation(), Middle));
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
	Hero->SetActorLocationAndRotation(Middle, FRotator(0.f, Yaw, 0.f), false, nullptr, ETeleportType::TeleportPhysics);
	Hero->GetCharacterMovement()->StopMovementImmediately();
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

bool UBSTravelSubsystem::FindSpot(const ACharacter* Hero, const FVector& Point, FVector& OutMiddle) const
{
	// Ground to stand on, on rings round the arrival point (the point first, then every metre out): the first thing under
	// the sky there, flat enough, with room for his body, no deep water, at most a step over the land, clear of everybody
	// (the return's rule, UBSReturnSubsystem::FindSpot).
	UWorld* World = GetWorld();
	const float HalfHeight = TravelHalfHeight(Hero);
	const float Radius = TravelRadius(Hero);
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BSTravelSpot), false, Hero);
	const FCollisionObjectQueryParams Static(ECC_WorldStatic);
	const UBSMoveSubsystem* Waters = UBSMoveSubsystem::Get(World);
	const float WalkableZ = Hero && Hero->GetCharacterMovement() ? Hero->GetCharacterMovement()->GetWalkableFloorZ() : 0.7f;
	const float Search = UBSTravelSettings::Get()->ArriveSearchCm;
	for (float Ring = 0.f; Ring <= Search; Ring += 100.f)
	{
		const int32 Count = Ring <= 0.f ? 1 : 12;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const float Angle = 2.f * PI * Index / Count;
			const FVector2D At(Point.X + Ring * FMath::Cos(Angle), Point.Y + Ring * FMath::Sin(Angle));
			FHitResult Top;
			if (!World->LineTraceSingleByObjectType(Top, FVector(At.X, At.Y, Point.Z + 5000.0), FVector(At.X, At.Y, Point.Z - 5000.0), Static, Params))
			{
				continue;
			}
			if (Top.ImpactNormal.Z < WalkableZ)
			{
				continue;
			}
			FVector Land;
			bool bLand = false;
			bool bOpenLand = false;
			if (UBSSaveSubsystem::FindLandAt(World, Hero, At, HalfHeight, Radius, Land, bLand, bOpenLand) && bLand && Top.ImpactPoint.Z - Land.Z > 150.0)
			{
				continue;
			}
			if (Waters && Waters->DepthAt(Top.ImpactPoint) > 20.f)
			{
				continue;
			}
			if (!UBSSaveSubsystem::HasRoomAt(World, Hero, Top.ImpactPoint, HalfHeight, Radius, Top.GetComponent()))
			{
				continue;
			}
			const float Round = Radius + 50.f;
			const float Tall = FMath::Max(HalfHeight, Round + 12.f + 5.f);
			FVector Free;
			if (FBSNetSpots::FreeSpotNear(World, Top.ImpactPoint + FVector(0.0, 0.0, Tall + 3.0), 0.f, Round, Tall, Free, Hero, false))
			{
				OutMiddle = Free - FVector(0.0, 0.0, Tall - HalfHeight - 1.0);
				return true;
			}
		}
	}
	return false;
}

void UBSTravelSubsystem::Refuse(APawn* Hero, UBSTravelComponent* Part, EBSTravelRefusal Refusal, bool bTell, FName DestinationId)
{
	if (Part)
	{
		Part->LastRefusal = Refusal;
		++Part->RefusalSerial;
		++Part->Serial;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Travel: a trip of %s refused: %s"), Hero ? *IBSHeroPawn::NameOf(Hero) : TEXT("nobody"), RefusalWord(Refusal));
	if (bTell && Hero)
	{
		FBSNetRequests::NotifyHero(Hero, TravelStateKind, FBSNetArgs().AddInt(TravelRefused).AddInt(static_cast<int32>(Refusal)).AddName(DestinationId));
	}
	if (Hero && Hero == TravelOwnHero(GetWorld()))
	{
		if (UBSLoadingSubsystem::IsShowing(this))
		{
			// Under the loading screen nobody would read it: said when the screen is gone (Tick).
			PendingRefusal = RefusalText(Refusal);
		}
		else if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
		{
			UI->ShowTravelRefusal(RefusalText(Refusal));
			UI->PlaySound(UBSTravelSettings::Get()->RefuseSound);
		}
	}
}

void UBSTravelSubsystem::FinishArrival(APawn* Hero, UBSTravelComponent* Part, bool bThere)
{
	// His body turned at once, as where the rules run (PlaceHero): the facing alone would turn it at its walking turn
	// rate. His client has his yaw and sends it with his next move.
	const float Yaw = Part->LastArrivedYaw;
	Hero->SetActorRotation(FRotator(0.f, Yaw, 0.f));
	if (IBSHeroPawn* Facing = Cast<IBSHeroPawn>(Hero))
	{
		Facing->SetFacingYaw(Yaw);
	}
	if (AController* Controller = Hero->GetController())
	{
		Controller->SetControlRotation(FRotator(Controller->GetControlRotation().Pitch, Yaw, 0.f));
	}
	Part->bAwaitPlace = false;
	Part->LastArrivedAt = TravelFeetOf(Hero);
	++Part->Arrivals;
	++Part->Serial;
	if (!bThere)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Travel: the server said %s arrived at x=%.0f y=%.0f, and %.1f s later he stands %.0f cm from it"), *IBSHeroPawn::NameOf(Hero),
			Part->AwaitAt.X, Part->AwaitAt.Y, FPlatformTime::Seconds() - Part->AwaitSince, FVector::Dist2D(Part->LastArrivedAt, Part->AwaitAt));
	}
	EndTrip(Part, bThere ? TEXT("arrived (the server moved him)") : TEXT("arrived by the server's word; his place did not follow in time"));
}

void UBSTravelSubsystem::EndTrip(UBSTravelComponent* Part, const TCHAR* How)
{
	if (Part && Part->bTravelling)
	{
		Part->bTravelling = false;
		UE_LOG(LogBrokenSky, Display, TEXT("Travel: the trip to %s is over: %s"), *Part->Going.ToString(), How);
	}
}

void UBSTravelSubsystem::Unlock(APawn* Hero, FName DestinationId, const TCHAR* Why)
{
	UBSTravelComponent* Part = ComponentOf(Hero, true);
	const FBSTravelDestination* Destination = GetData().Find(DestinationId);
	if (!Part || !Destination || Part->Unlocked.Contains(DestinationId))
	{
		return;
	}
	Part->Unlocked.Add(DestinationId);
	++Part->Serial;
	UE_LOG(LogBrokenSky, Display, TEXT("Travel: %s unlocked %s (%s): %s; %d of %d"), *IBSHeroPawn::NameOf(Hero), *DestinationId.ToString(), *Destination->Name, Why, Part->Unlocked.Num(),
		GetData().Destinations.Num());
	UBSHeroWaySubsystem::Keep(Hero, TEXT("a travel sign reached"));
	if (FBSNet::IsServerCopyOfRemote(Hero))
	{
		FBSNetRequests::NotifyHero(Hero, TravelStateKind, FBSNetArgs().AddInt(TravelUnlocked).AddName(DestinationId));
	}
	else if (Hero == TravelOwnHero(GetWorld()) && !Destination->bOpen)
	{
		ShowUnlocked(*Destination);
	}
}

void UBSTravelSubsystem::LockAll(APawn* Hero)
{
	if (UBSTravelComponent* Part = ComponentOf(Hero, true))
	{
		Part->Unlocked.Reset();
		++Part->Serial;
	}
}

void UBSTravelSubsystem::ShowUnlocked(const FBSTravelDestination& Destination)
{
	if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
	{
		UI->AddChatLine(BSFMT("Fast travel: {Place} is on your map now.", { TEXT("Place"), Destination.Name }), TEXT("chat.system"), false);
		UI->PlaySound(UBSTravelSettings::Get()->UnlockSound);
	}
}

void UBSTravelSubsystem::ShowFlash(const FVector& From, const FVector& To, const AActor* Hero)
{
	const UBSTravelSettings* Settings = UBSTravelSettings::Get();
	UBSEffectsSubsystem* Effects = UBSEffectsSubsystem::Get(this);
	// Each effect plays where it is near enough to this machine's camera (the effects' own rule: a far one is not drawn).
	// Counted as shown (for the tests) when one of them played; the last one's places and which played are kept.
	const bool bVanished = Effects && !Settings->VanishEffectRow.IsNone() && Effects->PlayAt(Settings->VanishEffectRow, From, Settings->EffectStrength);
	const bool bAppeared = Effects && !Settings->AppearEffectRow.IsNone() && Effects->PlayAt(Settings->AppearEffectRow, To, Settings->EffectStrength);
	if (bVanished || bAppeared)
	{
		++FlashesShown;
		LastFlashFrom = From;
		LastFlashTo = To;
		bLastFlashVanished = bVanished;
		bLastFlashAppeared = bAppeared;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Travel: %s vanishes at x=%.0f y=%.0f (effect %s) and arrives at x=%.0f y=%.0f (effect %s); %d trips shown here"),
		Hero ? *IBSHeroPawn::NameOf(Hero) : TEXT("somebody"), From.X, From.Y, bVanished ? TEXT("played") : TEXT("NOT played"), To.X, To.Y, bAppeared ? TEXT("played") : TEXT("NOT played"),
		FlashesShown);
}

// ---------------------------------------------------------------------------------------------- every frame

void UBSTravelSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay())
	{
		return;
	}
	if (PendingSave.IsValid() && TravelOwnHero(World))
	{
		const TSharedPtr<FJsonObject> Saved = PendingSave;
		PendingSave.Reset();
		ReadSave(*Saved, GetSaveVersion());
	}
	TickFound(DeltaTime);
	if (FBSNet::HasLocalPlayer(World))
	{
		TickTrip();
		if (!PendingRefusal.IsEmpty() && !UBSLoadingSubsystem::IsShowing(this))
		{
			if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
			{
				UI->ShowTravelRefusal(PendingRefusal);
				UI->PlaySound(UBSTravelSettings::Get()->RefuseSound);
			}
			PendingRefusal.Reset();
		}
		// The boards' names, where the world is drawn: the signs' actors are looked for once a second while one is
		// missing or went away (two minutes after each such change), and every name is painted again when a board is
		// bound or the language changes.
		SinceLookTry += DeltaTime;
		for (auto It = Looks.CreateIterator(); It; ++It)
		{
			if (!It->Value.Mesh.IsValid())
			{
				// Its actor went away (streamed out, or made again): looked for anew, for another two minutes.
				It.RemoveCurrent();
				LookTries = 0;
			}
		}
		if (SinceLookTry >= 1.f && LookTries < 120 && WantsLooks())
		{
			SinceLookTry = 0.f;
			++LookTries;
			FindSignActors();
		}
		if (PaintedSerial != FBSText::Serial() || bPaintWanted)
		{
			PaintNames();
		}
	}
}

void UBSTravelSubsystem::TickFound(float DeltaTime)
{
	SinceFoundCheck += DeltaTime;
	if (SinceFoundCheck < UBSTravelSettings::Get()->FoundCheckSeconds)
	{
		return;
	}
	SinceFoundCheck = 0.f;
	UWorld* World = GetWorld();
	// Where the rules run, every player's hero (single player: the one; the server: everyone who joined). A joined
	// client is told by the server.
	if (!FBSNet::RunsWorldRules(World))
	{
		return;
	}
	const FBSTravelData& D = GetData();
	const bool bRecords = UBSNetRealm::Get(World) != nullptr;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* Controller = It->Get();
		APawn* Hero = Controller ? Controller->GetPawn() : nullptr;
		UBSTravelComponent* Part = IBSHeroPawn::CharacterOf(Hero) ? ComponentOf(Hero, true) : nullptr;
		if (!Part || (bRecords && !Part->bRead))
		{
			continue;   // (his record is not read yet: what he unlocked before is not new)
		}
		if (FBSNet::IsServerCopyOfRemote(Hero) && !UBSHeroWaySubsystem::HearsOfHero(Controller, Hero))
		{
			continue;   // (his client has no hero yet: a word about a sign would be lost)
		}
		if (Part->bTellAll)
		{
			TellAll(Hero, *Part);
		}
		const FVector Feet = TravelFeetOf(Hero);
		for (const FBSTravelDestination& Destination : D.Destinations)
		{
			if (!Destination.bOpen && !Part->Unlocked.Contains(Destination.Id) && FVector::DistSquared(Feet, Destination.Sign) <= FMath::Square(D.FoundCm)
				&& IsSignHere(Destination.Id))
			{
				Unlock(Hero, Destination.Id, TEXT("he came to its sign"));
			}
		}
	}
}

void UBSTravelSubsystem::TickTrip()
{
	// The player's own trip that nobody finished: a joined client whose server never answered, or a screen that never
	// ran its action. Given up after the screen's longest wait and the server's answer's.
	UWorld* World = GetWorld();
	APawn* Hero = TravelOwnHero(World);
	UBSTravelComponent* Part = ComponentOf(Hero, false);
	if (!Part || !Part->bTravelling)
	{
		return;
	}
	const UBSTravelSettings* Settings = UBSTravelSettings::Get();
	const double Now = FPlatformTime::Seconds();
	if (Part->bAwaitPlace)
	{
		// The server's word has come: the trip is over when he stands where it put him (within 3 m across).
		const bool bThere = FVector::DistSquared2D(TravelFeetOf(Hero), Part->AwaitAt) <= FMath::Square(300.0);
		if (bThere || Now - Part->AwaitSince > Settings->AnswerSeconds)
		{
			FinishArrival(Hero, Part, bThere);
		}
		return;
	}
	if (Now - Part->TravelSince > Settings->MaxWaitSeconds + Settings->AnswerSeconds)
	{
		EndTrip(Part, TEXT("given up: no answer"));
	}
}

// ---------------------------------------------------------------------------------------------- the signs in the level

bool UBSTravelSubsystem::IsSignHere(FName DestinationId) const
{
	if (const TWeakObjectPtr<const AActor>* Actor = SignsHere.Find(DestinationId); Actor && Actor->IsValid())
	{
		return true;
	}
	// Looked for again at most once a second: every static mesh actor with the level's tag, by its destination's id.
	const UWorld* World = GetWorld();
	const double Time = World ? World->GetTimeSeconds() : 0.0;
	if (!World || Time - SignsHereAt < 1.0)
	{
		return false;
	}
	SignsHereAt = Time;
	SignsHere.Reset();
	const FBSTravelData& D = GetData();
	for (TActorIterator<AStaticMeshActor> It(const_cast<UWorld*>(World)); It; ++It)
	{
		const AStaticMeshActor* Actor = *It;
		if (!Actor || !Actor->Tags.Contains(D.LevelTag))
		{
			continue;
		}
		for (const FName& Tag : Actor->Tags)
		{
			if (Tag != D.LevelTag && D.Find(Tag))
			{
				SignsHere.Add(Tag, Actor);
			}
		}
	}
	return SignsHere.Contains(DestinationId);
}

int32 UBSTravelSubsystem::CountSignsInLevel() const
{
	int32 Count = 0;
	SignsHereAt = -1000.0;
	for (const FBSTravelDestination& Destination : GetData().Destinations)
	{
		Count += IsSignHere(Destination.Id) ? 1 : 0;
	}
	return Count;
}

void UBSTravelSubsystem::FindSignActors()
{
	UWorld* World = GetWorld();
	const FBSTravelData& D = GetData();
	const UBSTravelSettings* Settings = UBSTravelSettings::Get();
	if (!World || D.LevelTag.IsNone())
	{
		return;
	}
	UMaterialInterface* Parent = nullptr;
	for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
	{
		AStaticMeshActor* Actor = *It;
		if (!Actor || !Actor->Tags.Contains(D.LevelTag))
		{
			continue;
		}
		const FBSTravelDestination* Destination = nullptr;
		for (const FName& Tag : Actor->Tags)
		{
			if (Tag != D.LevelTag && (Destination = D.Find(Tag)) != nullptr)
			{
				break;
			}
		}
		UStaticMeshComponent* Mesh = Destination ? Actor->GetStaticMeshComponent() : nullptr;
		if (!Mesh)
		{
			continue;
		}
		FSignLook& Look = Looks.FindOrAdd(Destination->Id);
		if (Look.Mesh.Get() == Mesh && (Look.Board.IsValid() || Look.bNoSlot))
		{
			continue;
		}
		Look.Mesh = Mesh;
		Look.Board.Reset();
		Look.Painted.Reset();
		const int32 Slot = Mesh->GetMaterialIndex(Settings->NameSlot);
		Look.bNoSlot = Slot == INDEX_NONE;
		if (Look.bNoSlot)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Travel: the sign of %s has no slot %s: its name is not painted"), *Destination->Id.ToString(), *Settings->NameSlot.ToString());
			continue;
		}
		// The board's own material when it is the name's (as imported); otherwise the configured one.
		UMaterialInterface* Current = Mesh->GetMaterial(Slot);
		if (!Parent)
		{
			Parent = Cast<UMaterialInterface>(Settings->NameMaterial.TryLoad());
		}
		UMaterialInterface* Base = (Current && Parent && Current->GetMaterial() == Parent->GetMaterial()) ? Current : Parent;
		Look.Board = Base ? Mesh->CreateDynamicMaterialInstance(Slot, Base) : nullptr;
		bPaintWanted = bPaintWanted || Look.Board.IsValid();
	}
}

bool UBSTravelSubsystem::WantsLooks() const
{
	for (const FBSTravelDestination& Destination : GetData().Destinations)
	{
		const FSignLook* Look = Looks.Find(Destination.Id);
		if (!Look || !Look->Mesh.IsValid() || (!Look->bNoSlot && !Look->Board.IsValid()))
		{
			return true;
		}
	}
	return false;
}

void UBSTravelSubsystem::PaintNames()
{
	UWorld* World = GetWorld();
	if (!World || IsRunningDedicatedServer() || !FSlateApplication::IsInitialized() || !FBSNet::ShowsWorld(World))
	{
		return;
	}
	const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
	if (!UI || !UI->FindStyle())
	{
		return;     // the interface's faces are not there yet: tried again next frame
	}
	const UBSTravelSettings* Settings = UBSTravelSettings::Get();
	bool bFailed = false;
	for (TPair<FName, FSignLook>& Each : Looks)
	{
		const FBSTravelDestination* Destination = GetData().Find(Each.Key);
		UMaterialInstanceDynamic* Board = Each.Value.Board.Get();
		if (!Destination || !Board)
		{
			continue;
		}
		const FString Words = FBSText::Tr(Destination->Name);
		TObjectPtr<UTextureRenderTarget2D>& Held = Names.FindOrAdd(Each.Key);
		UTextureRenderTarget2D* Target = Held.Get();
		if (Each.Value.Painted == Words && Target)
		{
			continue;
		}
		if (PaintName(Each.Key, Words, Target))
		{
			Held = Target;
			Board->SetTextureParameterValue(Settings->NameParameter, Target);
			Each.Value.Painted = Words;
		}
		else
		{
			bFailed = true;
		}
	}
	PaintedSerial = FBSText::Serial();
	bPaintWanted = bFailed;
}

bool UBSTravelSubsystem::PaintName(FName DestinationId, const FString& Words, UTextureRenderTarget2D*& InOut)
{
	const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
	const FBSUIStyle* Style = UI ? UI->FindStyle() : nullptr;
	if (!Style || !FSlateApplication::IsInitialized())
	{
		return false;
	}
	const UBSTravelSettings* Settings = UBSTravelSettings::Get();
	const FIntPoint Size(FMath::Max(Settings->NameSize.X, 64), FMath::Max(Settings->NameSize.Y, 32));
	if (!InOut)
	{
		InOut = NewObject<UTextureRenderTarget2D>(this, *FString::Printf(TEXT("RT_TravelName_%s"), *DestinationId.ToString()), RF_Transient);
		InOut->RenderTargetFormat = RTF_RGBA8;
		InOut->ClearColor = FLinearColor::Transparent;
		InOut->bAutoGenerateMips = false;
		InOut->InitAutoFormat(Size.X, Size.Y);
		InOut->UpdateResourceImmediate(true);
	}
	// The interface's display face, sized so that the name fills its share of the board's height, and smaller where a
	// long name (another language's) would be wider than its share of the width: never cut.
	const FBSUITypeStyle& Type = Style->Type(Settings->NameType);
	FSlateFontInfo Font = Type.Font;
	const FString Shown = Type.bUpper ? FBSText::Upper(Words) : Words;
	Font.Size = 100.f;
	Font.OutlineSettings = FFontOutlineSettings();
	const TSharedRef<FSlateFontMeasure> Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
	const FVector2D Measured = Measure->Measure(Shown, Font, 1.f);
	const float ByHeight = Measured.Y > 1.0 ? 100.f * (Size.Y * Settings->NameHeightShare) / static_cast<float>(Measured.Y) : 40.f;
	const float ByWidth = Measured.X > 1.0 ? 100.f * (Size.X * Settings->NameWidthShare) / static_cast<float>(Measured.X) : ByHeight;
	Font.Size = FMath::Clamp(FMath::Min(ByHeight, ByWidth), 6.f, 400.f);
	TSharedRef<SWidget> Widget = SNew(SBox)
		.WidthOverride(static_cast<float>(Size.X))
		.HeightOverride(static_cast<float>(Size.Y))
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Text(FText::FromString(Shown))
			.Font(Font)
			.ColorAndOpacity(FSlateColor(FLinearColor::White))
			.Justification(ETextJustify::Center)
		];
	FWidgetRenderer* Renderer = new FWidgetRenderer(true, true);
	Renderer->DrawWidget(InOut, Widget, FVector2D(Size.X, Size.Y), 0.f);
	BeginCleanup(Renderer);
	UE_LOG(LogBrokenSky, Display, TEXT("Travel: the sign of %s is painted '%s' (%.0f pt; measured %.0f x %.0f at 100 pt)"), *DestinationId.ToString(), *Shown, Font.Size, Measured.X, Measured.Y);
	return true;
}

int32 UBSTravelSubsystem::CountNamesPainted() const
{
	int32 Count = 0;
	for (const TPair<FName, FSignLook>& Each : Looks)
	{
		Count += (Each.Value.Board.IsValid() && !Each.Value.Painted.IsEmpty() && Names.Contains(Each.Key)) ? 1 : 0;
	}
	return Count;
}

int32 UBSTravelSubsystem::CountNamesInked(float MinShare) const
{
	// The pictures read back from the card (a test's check: it waits for the card).
	int32 Count = 0;
	for (const TPair<FName, TObjectPtr<UTextureRenderTarget2D>>& Each : Names)
	{
		UTextureRenderTarget2D* Target = Each.Value.Get();
		FTextureRenderTargetResource* Resource = Target ? Target->GameThread_GetRenderTargetResource() : nullptr;
		TArray<FColor> Pixels;
		if (!Resource || !Resource->ReadPixels(Pixels) || Pixels.Num() == 0)
		{
			continue;
		}
		int32 Lit = 0;
		for (const FColor& Pixel : Pixels)
		{
			Lit += Pixel.R > 128 ? 1 : 0;
		}
		const float Share = static_cast<float>(Lit) / static_cast<float>(Pixels.Num());
		Count += Share >= MinShare ? 1 : 0;
		UE_LOG(LogBrokenSky, Display, TEXT("Travel: the name's picture of %s (%dx%d): %.1f%% of its pixels lit"), *Each.Key.ToString(), Target->SizeX, Target->SizeY, Share * 100.f);
	}
	return Count;
}

UTextureRenderTarget2D* UBSTravelSubsystem::NamePicture(FName DestinationId) const
{
	const TObjectPtr<UTextureRenderTarget2D>* Found = Names.Find(DestinationId);
	return Found ? Found->Get() : nullptr;
}

FString UBSTravelSubsystem::PaintedWords(FName DestinationId) const
{
	const FSignLook* Look = Looks.Find(DestinationId);
	return Look ? Look->Painted : FString();
}

// ---------------------------------------------------------------------------------------------- what is read

const FBSTravelDestination* UBSTravelSubsystem::SignInReach(const APawn* Hero, double* OutScore, float Slack) const
{
	if (!Hero)
	{
		return nullptr;
	}
	const FBSTravelData& D = GetData();
	const FVector Feet = TravelFeetOf(Hero);
	const FVector Middle = Hero->GetActorLocation();
	const FVector Forward = Hero->GetActorForwardVector();
	const float Height = UBSTravelSettings::Get()->ReachHeight;
	const float Reach = D.ReachCm + FMath::Max(Slack, 0.f);
	const FBSTravelDestination* Best = nullptr;
	double BestScore = TNumericLimits<double>::Max();
	for (const FBSTravelDestination& Destination : D.Destinations)
	{
		if (FVector::DistSquared2D(Feet, Destination.Sign) > FMath::Square(Reach) || FMath::Abs(Feet.Z - Destination.Sign.Z) > Height || !IsSignHere(Destination.Id))
		{
			continue;
		}
		// Scored at the board's middle (the arm points at the way: the board hangs 0.9 m out, 2.2 m up).
		const FVector Board = Destination.Sign + FRotator(0.f, Destination.SignYaw, 0.f).RotateVector(FVector(0.0, 93.0, 0.0)) + FVector(0.0, 0.0, 150.0);
		const double Score = UBSNpcSubsystem::ReachScore(Middle, Forward, Board, 0);
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = &Destination;
		}
	}
	if (OutScore)
	{
		*OutScore = BestScore;
	}
	return Best;
}

bool UBSTravelSubsystem::IsUnlocked(const APawn* Hero, FName DestinationId) const
{
	const FBSTravelDestination* Destination = GetData().Find(DestinationId);
	if (!Destination)
	{
		return false;
	}
	if (Destination->bOpen)
	{
		return true;
	}
	const UBSTravelComponent* Part = FindComponent(Hero);
	return Part && Part->Unlocked.Contains(DestinationId);
}

const TCHAR* UBSTravelSubsystem::RefusalWord(EBSTravelRefusal Refusal)
{
	switch (Refusal)
	{
	case EBSTravelRefusal::None: return TEXT("none");
	case EBSTravelRefusal::NoHero: return TEXT("nohero");
	case EBSTravelRefusal::NoSign: return TEXT("nosign");
	case EBSTravelRefusal::Dead: return TEXT("dead");
	case EBSTravelRefusal::Fight: return TEXT("fight");
	case EBSTravelRefusal::Far: return TEXT("far");
	case EBSTravelRefusal::Locked: return TEXT("locked");
	case EBSTravelRefusal::Here: return TEXT("here");
	case EBSTravelRefusal::Busy: return TEXT("busy");
	case EBSTravelRefusal::Air: return TEXT("air");
	case EBSTravelRefusal::Room: return TEXT("room");
	case EBSTravelRefusal::Fare: return TEXT("fare");
	}
	return TEXT("unknown");
}

FString UBSTravelSubsystem::RefusalText(EBSTravelRefusal Refusal)
{
	switch (Refusal)
	{
	case EBSTravelRefusal::Dead: return BSLOC("You cannot travel while you are dead.");
	case EBSTravelRefusal::Fight: return BSLOC("You cannot travel during a fight.");
	case EBSTravelRefusal::Far: return BSLOC("Fast travel starts at a signpost.");
	case EBSTravelRefusal::Locked: return BSLOC("You have not been there yet. Reach its signpost first.");
	case EBSTravelRefusal::Here: return BSLOC("You are already here.");
	case EBSTravelRefusal::Busy: return BSLOC("You are already travelling.");
	case EBSTravelRefusal::Fare: return BSLOC("Not enough silver to travel.");
	case EBSTravelRefusal::Air: return BSLOC("Land first.");
	case EBSTravelRefusal::NoSign:
	case EBSTravelRefusal::NoHero:
	case EBSTravelRefusal::Room:
	case EBSTravelRefusal::None:
		break;
	}
	return BSLOC("You cannot travel there.");
}

FString UBSTravelSubsystem::Describe(const APawn* Hero) const
{
	const UBSTravelComponent* Part = FindComponent(Hero);
	TArray<FString> Open;
	for (const FBSTravelDestination& Destination : GetData().Destinations)
	{
		if (IsUnlocked(Hero, Destination.Id))
		{
			Open.Add(Destination.Id.ToString());
		}
	}
	const FBSTravelDestination* At = SignInReach(Hero);
	return FString::Printf(TEXT("unlocked %d of %d (%s); at the sign of %s; travelling %d (%s); arrivals %d, the last %s to %s; refusals %d, the last %s"), Open.Num(),
		GetData().Destinations.Num(), *FString::Join(Open, TEXT(", ")), At ? *At->Id.ToString() : TEXT("none"), Part && Part->bTravelling ? 1 : 0,
		Part ? *Part->Going.ToString() : TEXT("none"), Part ? Part->Arrivals : 0, Part ? *Part->LastFrom.ToString() : TEXT("none"), Part ? *Part->LastTo.ToString() : TEXT("none"),
		Part ? Part->RefusalSerial : 0, Part ? RefusalWord(Part->LastRefusal) : TEXT("none"));
}

// ---------------------------------------------------------------------------------------------- the save

void UBSTravelSubsystem::WriteSave(FJsonObject& Out) const
{
	// The save is single player's alone (UBSSaveSubsystem::HasSlot): its hero is the one player's.
	if (PendingSave.IsValid())
	{
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		Out.SetArrayField(TEXT("unlocked"), PendingSave->TryGetArrayField(TEXT("unlocked"), List) ? *List : TArray<TSharedPtr<FJsonValue>>());
		return;
	}
	WriteUnlocked(FindComponent(TravelOwnHero(GetWorld())), Out);
}

void UBSTravelSubsystem::WriteUnlocked(const UBSTravelComponent* Part, FJsonObject& Out)
{
	TArray<TSharedPtr<FJsonValue>> Unlocked;
	if (Part)
	{
		TArray<FName> Ids = Part->Unlocked.Array();
		Ids.Sort([](const FName& A, const FName& B) { return A.LexicalLess(B); });
		for (const FName& Id : Ids)
		{
			Unlocked.Add(MakeShared<FJsonValueString>(Id.ToString()));
		}
	}
	Out.SetArrayField(TEXT("unlocked"), Unlocked);
}

void UBSTravelSubsystem::ReadSave(const FJsonObject& In, int32 SavedVersion)
{
	APawn* Hero = TravelOwnHero(GetWorld());
	UBSTravelComponent* Part = ComponentOf(Hero, true);
	if (!Part)
	{
		// Read before the hero stands in the world: kept until he does (Tick).
		PendingSave = MakeShared<FJsonObject>(In);
		return;
	}
	PendingSave.Reset();
	ReadUnlocked(*Part, In);
	UE_LOG(LogBrokenSky, Display, TEXT("Travel: read from the save: %s"), *Describe(Hero));
}

void UBSTravelSubsystem::ReadUnlocked(UBSTravelComponent& Part, const FJsonObject& In)
{
	Part.Unlocked.Reset();
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (In.TryGetArrayField(TEXT("unlocked"), List))
	{
		for (const TSharedPtr<FJsonValue>& Each : *List)
		{
			FString Id;
			if (Each.IsValid() && Each->TryGetString(Id) && Id.Len() < NAME_SIZE && GetData().Find(FName(*Id, FNAME_Find)))   // (a word the game does not know is not made a name of it)
			{
				Part.Unlocked.Add(FName(*Id));
			}
		}
	}
	++Part.Serial;
}

void UBSTravelSubsystem::ResetSave()
{
	// A new hero, or a save from before fast travel (it has no section): only the destinations open from the start.
	PendingSave.Reset();
	if (UBSTravelComponent* Part = ComponentOf(TravelOwnHero(GetWorld()), true))
	{
		Part->Unlocked.Reset();
		++Part->Serial;
	}
}

// ---------------------------------------------------------------------------------------------- each player's hero, on a realm server

bool UBSTravelSubsystem::IsReadyFor(const FBSNetHeroRef& Hero) const
{
	// (Without the data every sign of his would be unknown, and lost from his record.)
	return GetData().Destinations.Num() > 0;
}

bool UBSTravelSubsystem::WriteHero(const FBSNetHeroRef& Hero, FJsonObject& Out) const
{
	const UBSTravelComponent* Part = FindComponent(Hero.Body);
	WriteUnlocked(Part, Out);
	return Part != nullptr;
}

bool UBSTravelSubsystem::ReadHero(const FBSNetHeroRef& Hero, const FJsonObject& In, int32 SavedVersion)
{
	UBSTravelComponent* Part = ComponentOf(Hero.Body, true);
	if (!Part)
	{
		return false;
	}
	ReadUnlocked(*Part, In);
	Part->bRead = true;
	Part->bTellAll = true;
	UE_LOG(LogBrokenSky, Display, TEXT("Travel: %s as his record has it: %s"), *IBSHeroPawn::NameOf(Hero.Body), *Describe(Hero.Body));
	return true;
}

void UBSTravelSubsystem::StartHero(const FBSNetHeroRef& Hero)
{
	if (UBSTravelComponent* Part = ComponentOf(Hero.Body, true))
	{
		LockAll(Hero.Body);
		Part->bRead = true;
		Part->bTellAll = true;
	}
}

void UBSTravelSubsystem::TellAll(const APawn* Hero, UBSTravelComponent& Part)
{
	Part.bTellAll = false;
	const TArray<FName> Ids = Part.Unlocked.Array();
	for (int32 From = 0; From == 0 || From < Ids.Num(); From += FBSNetArgs::MostNames)
	{
		FBSNetArgs Args;
		Args.AddInt(TravelListed).AddInt(From == 0 ? 1 : 0);
		for (int32 Index = From; Index < FMath::Min(Ids.Num(), From + FBSNetArgs::MostNames); ++Index)
		{
			Args.AddName(Ids[Index]);
		}
		FBSNetRequests::NotifyHero(Hero, TravelStateKind, Args);
	}
}
