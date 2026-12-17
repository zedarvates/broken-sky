// The secret demon's rules (task demon-001): the stones, the trips, the fight's phases, the reward and the save. Its look
// is in BSDemonLook.cpp.

#include "BSDemonSubsystem.h"
#include "Net/BSOdycerIsolation.h"
#include "BSDemonCheats.h"
#include "BSDemonSettings.h"
#include "BSAudioSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSCreature.h"
#include "BSCreatureSubsystem.h"
#include "BSHandWork.h"
#include "BSHeroPawn.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSLoadingSubsystem.h"
#include "BSNet.h"
#include "BSNetRealm.h"
#include "BSNetRequests.h"
#include "BSNetSpots.h"
#include "BSNetTools.h"
#include "BSNpcSubsystem.h"
#include "BSSaveSubsystem.h"
#include "BSText.h"
#include "BSTravelSubsystem.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/App.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	const FName DemonPressKind(TEXT("demon.press"));
	const FName DemonSummonKind(TEXT("demon.summon"));
	const FName DemonBackKind(TEXT("demon.back"));
	const FName DemonChooseKind(TEXT("demon.choose"));
	const FName DemonStateKind(TEXT("demon.state"));
	const FName DemonLitKind(TEXT("demon.lit"));
	const FName DemonRefusedKind(TEXT("demon.refused"));
	const FName DemonTripKind(TEXT("demon.trip"));
	const FName DemonPhaseKind(TEXT("demon.phase"));
	/** A test's word from a client to a server started for tests (Tools/Tests/demon_online_*.txt): what the BSDemon
	 *  cheats do where the rules run. Its first int: 0 the hero's state (stones, rewarded, owed), 1 the demon's health
	 *  (a share, the decimal), 2 he rises now, 3 the fight anew, 4 his blows' mark. */
	const FName DemonTestKind(TEXT("demon.test"));
	/** A player's client to the server: his loading screen is gone and he sees the arena (the demon kneels until then). */
	const FName DemonSeenKind(TEXT("demon.seen"));

	/** demon.trip's first int. */
	const int32 TripArrived = 0;
	const int32 TripRefused = 1;

	APawn* DemonOwnHero(const UWorld* World)
	{
		const APlayerController* Own = World ? World->GetFirstPlayerController() : nullptr;
		APawn* Pawn = (Own && Own->IsLocalController()) ? Own->GetPawn() : nullptr;
		return IBSHeroPawn::CharacterOf(Pawn) ? Pawn : nullptr;
	}

	FVector DemonFeetOf(const APawn* Hero)
	{
		const ACharacter* Body = IBSHeroPawn::CharacterOf(Hero);
		const float Half = (Body && Body->GetCapsuleComponent()) ? Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
		return Hero->GetActorLocation() - FVector(0.0, 0.0, Half);
	}

	bool DemonIsDead(const APawn* Hero)
	{
		const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
		return Combat && Combat->IsDead();
	}

	FVector DemonVector(const FJsonObject& Object, const TCHAR* Field)
	{
		const TArray<TSharedPtr<FJsonValue>>* Values = nullptr;
		if (Object.TryGetArrayField(Field, Values) && Values->Num() >= 2)
		{
			return FVector((*Values)[0]->AsNumber(), (*Values)[1]->AsNumber(), Values->Num() > 2 ? (*Values)[2]->AsNumber() : 0.0);
		}
		return FVector::ZeroVector;
	}

	float DemonNumber(const FJsonObject& Object, const TCHAR* Field, float Default)
	{
		double Number = 0.0;
		return Object.TryGetNumberField(Field, Number) ? static_cast<float>(Number) : Default;
	}
}

// ---------------------------------------------------------------------------------------------- set-up

UBSDemonComponent::UBSDemonComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(false);
}

UBSDemonSubsystem* UBSDemonSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSDemonSubsystem>() : nullptr;
}

bool UBSDemonSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UBSDemonSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UBSCombatSubsystem>();
	Collection.InitializeDependency<UBSCreatureSubsystem>();
	RegisterOnce();
}

void UBSDemonSubsystem::Deinitialize()
{
	ClearDemonLook();
	ForgetGrassBoxes();
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->SetReviveRule(TEXT("demon"), nullptr);
		Combat->SetDashFence(TEXT("demon"), FVector::ZeroVector, 0.f, 0, 0.f, 0.f);
		if (bDiedHooked)
		{
			Combat->OnUnitDied.RemoveDynamic(this, &UBSDemonSubsystem::HandleUnitDied);
			Combat->OnDamage.RemoveDynamic(this, &UBSDemonSubsystem::HandleDamage);
		}
	}
	bDiedHooked = false;
	if (LookAssetsHandle.IsValid())
	{
		LookAssetsHandle->ReleaseHandle();
		LookAssetsHandle.Reset();
	}
	if (bSectionRegistered)
	{
		if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
		{
			Save->UnregisterSection(this);
		}
		bSectionRegistered = false;
	}
	Super::Deinitialize();
}

void UBSDemonSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UBSDemonCheats::RegisterWithCheatManagers();
	if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this); Save && !bSectionRegistered)
	{
		bSectionRegistered = true;
		Save->RegisterSection(this, this, 555);
	}
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		Realm->RegisterSection(this, this, 555);
	}
	if (!GetData().IsValid())
	{
		return;
	}
	if (!IsRunningDedicatedServer())
	{
		const UBSDemonSettings* Settings = UBSDemonSettings::Get();
		TArray<FSoftObjectPath> Paths;
		auto AddPath = [&Paths](const FSoftObjectPath& Path)
		{
			if (Path.IsValid())
			{
				Paths.AddUnique(Path);
			}
		};
		AddPath(Settings->StoneMesh);
		AddPath(Settings->PentagramMaterial);
		AddPath(Settings->FloorStarMask);
		AddPath(Settings->PointFire);
		AddPath(Settings->EmbersMaterial);
		AddPath(Settings->ReadyGlow);
		AddPath(Settings->SummonFlash);
		AddPath(Settings->ArenaMesh);
		AddPath(Settings->RimFire);
		AddPath(Settings->BladeFire);
		AddPath(Settings->HandFire);
		AddPath(Settings->DeathFlame);
		AddPath(Settings->CrackMaterial);
		AddPath(Settings->Portal);
		AddPath(Settings->DeathClip);
		if (Paths.Num() > 0)
		{
			LookAssetsHandle = UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(Paths));
		}
	}
	// Whoever falls in the arena stands up at the wood's pentagram (where the rules run: single player, the server).
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		TWeakObjectPtr<UBSDemonSubsystem> WeakThis(this);
		Combat->SetReviveRule(TEXT("demon"), [WeakThis](const FVector& From, FVector& OutPoint, FString& OutPlaceName, float& OutYaw)
		{
			const UBSDemonSubsystem* Self = WeakThis.Get();
			if (!Self || !Self->IsInArena(From))
			{
				return false;
			}
			const FBSDemonData& D = GetData();
			OutPoint = D.BackStand;
			OutPlaceName = TEXT("the pentagram in the wood (fallen in the demon's arena)");
			OutYaw = D.BackYaw;
			return true;
		});
		if (!bDiedHooked)
		{
			Combat->OnUnitDied.AddDynamic(this, &UBSDemonSubsystem::HandleUnitDied);
			Combat->OnDamage.AddDynamic(this, &UBSDemonSubsystem::HandleDamage);
			bDiedHooked = true;
		}
	}
	PlaceWorld();
}

TStatId UBSDemonSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSDemonSubsystem, STATGROUP_Tickables);
}

FBSDemonData& UBSDemonSubsystem::Data()
{
	static FBSDemonData Read;
	return Read;
}

const FBSDemonData& UBSDemonSubsystem::GetData()
{
	return Data();
}

void UBSDemonSubsystem::LoadData()
{
	FBSDemonData& Out = Data();
	Out = FBSDemonData();
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), UBSCombatSettings::Get()->DataFolder, UBSDemonSettings::Get()->DemonFile));
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Root) || !Root.IsValid())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Demon: nothing read from %s (run python Tools/Demon/make_demon.py)"), *Path);
		return;
	}
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (Root->TryGetArrayField(TEXT("stones"), Items))
	{
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			if (!Item.IsValid() || !Item->TryGetObject(Object))
			{
				continue;
			}
			FBSDemonStone& Stone = Out.Stones.AddDefaulted_GetRef();
			Stone.Id = FName((*Object)->GetStringField(TEXT("id")));
			Stone.Location = DemonVector(**Object, TEXT("cm"));
			Stone.Yaw = DemonNumber(**Object, TEXT("yaw"), 0.f);
			Stone.GroundZ = DemonNumber(**Object, TEXT("ground_z"), static_cast<float>(Stone.Location.Z));
			(*Object)->TryGetStringField(TEXT("near"), Stone.Near);
		}
	}
	Out.StoneReachCm = DemonNumber(*Root, TEXT("stone_reach_cm"), Out.StoneReachCm);
	Out.StoneScale = FMath::Max(DemonNumber(*Root, TEXT("stone_scale"), Out.StoneScale), 0.1f);
	Out.StoneClearCm = DemonNumber(*Root, TEXT("stone_clear_cm"), Out.StoneClearCm);
	const TArray<TSharedPtr<FJsonValue>>* Shape = nullptr;
	if (Root->TryGetArrayField(TEXT("stone_outline_cm"), Shape))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Shape)
		{
			Out.StoneOutlineCm.Add(Each.IsValid() ? static_cast<float>(Each->AsNumber()) : 0.f);
		}
	}
	if (Root->TryGetArrayField(TEXT("stone_foot_cm"), Shape))
	{
		for (const TSharedPtr<FJsonValue>& Each : *Shape)
		{
			const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
			if (Each.IsValid() && Each->TryGetArray(Pair) && Pair->Num() == 2)
			{
				Out.StoneFootCm.Add(FVector2D((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber()));
			}
		}
	}
	const TSharedPtr<FJsonObject>* Section = nullptr;
	if (Root->TryGetObjectField(TEXT("pentagram"), Section))
	{
		Out.Pentagram = DemonVector(**Section, TEXT("cm"));
		Out.PentagramYaw = DemonNumber(**Section, TEXT("yaw"), 0.f);
		Out.PentagramRadiusCm = DemonNumber(**Section, TEXT("radius_cm"), Out.PentagramRadiusCm);
		Out.CentreReachCm = DemonNumber(**Section, TEXT("centre_reach_cm"), Out.CentreReachCm);
		Out.PentagramReachCm = DemonNumber(**Section, TEXT("reach_cm"), Out.PentagramReachCm);
		Out.BackStand = DemonVector(**Section, TEXT("back_cm"));
		Out.BackYaw = DemonNumber(**Section, TEXT("back_yaw"), 0.f);
	}
	if (Root->TryGetObjectField(TEXT("arena"), Section))
	{
		Out.Arena = DemonVector(**Section, TEXT("cm"));
		Out.ArenaRadiusCm = DemonNumber(**Section, TEXT("radius_cm"), Out.ArenaRadiusCm);
		Out.ArenaArrive = DemonVector(**Section, TEXT("arrive_cm"));
		Out.ArenaArriveYaw = DemonNumber(**Section, TEXT("arrive_yaw"), 0.f);
		Out.PortalReachCm = DemonNumber(**Section, TEXT("portal_reach_cm"), Out.PortalReachCm);
	}
	if (Root->TryGetObjectField(TEXT("reward"), Section))
	{
		FString Word;
		Out.Creature = (*Section)->TryGetStringField(TEXT("creature"), Word) ? FName(*Word) : Out.Creature;
		Out.RewardExperience = FMath::RoundToInt32(DemonNumber(**Section, TEXT("experience"), 0.f));
		Out.Necklace = (*Section)->TryGetStringField(TEXT("necklace"), Word) ? FName(*Word) : NAME_None;
		const TSharedPtr<FJsonObject>* Weapons = nullptr;
		if ((*Section)->TryGetObjectField(TEXT("weapons"), Weapons))
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>> Each : (*Weapons)->Values)
			{
				Out.Weapons.Add(FName(*Each.Key), FName(*Each.Value->AsString()));
			}
		}
	}
	const float Edge[2] = {Out.StoneOutlineCm.Num() ? FMath::Min(Out.StoneOutlineCm) : 0.f, Out.StoneOutlineCm.Num() ? FMath::Max(Out.StoneOutlineCm) : 0.f};
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: %d stones (at %.2f times their mesh's size, woken from %.0f to %.0f cm of their middles by the bearing, %d bearings, %d foot points), the pentagram at x=%.0f y=%.0f, the arena at x=%.0f y=%.0f z=%.0f (radius %.0f cm), %d weapons and the necklace %s, %d experience%s"),
		Out.Stones.Num(), Out.StoneScale, Out.StoneReachCm + (Out.StoneScale - 1.f) * Edge[0], Out.StoneReachCm + (Out.StoneScale - 1.f) * Edge[1], Out.StoneOutlineCm.Num(), Out.StoneFootCm.Num(), Out.Pentagram.X, Out.Pentagram.Y, Out.Arena.X, Out.Arena.Y, Out.Arena.Z, Out.ArenaRadiusCm, Out.Weapons.Num(), *Out.Necklace.ToString(), Out.RewardExperience,
		Out.IsValid() ? TEXT("") : TEXT(": NOT VALID, nothing of the demon is placed"));
}

void UBSDemonSubsystem::RegisterOnce()
{
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;
	LoadData();
	// He waits on his knees from the moment his body is made, before any frame of his own brain (the fight lets him go).
	ABSCreature::KindsHeldAtBirth.Add(GetData().Creature);

	// The server: each request is checked again here for the hero whose player asked, as if a cheater had sent it.
	auto Own = [](APlayerController* From, APawn* Hero) -> UBSDemonSubsystem*
	{
		UBSDemonSubsystem* Self = Hero ? UBSDemonSubsystem::Get(Hero) : nullptr;
		return (Self && From && From->GetPawn() == Hero && IBSHeroPawn::CharacterOf(Hero)) ? Self : nullptr;
	};
	FBSNetRequests::Handle(DemonPressKind, [Own](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSDemonSubsystem* Self = Own(From, Hero))
		{
			Self->Press(Hero, Args.Name(0));
		}
	});
	FBSNetRequests::Handle(DemonSummonKind, [Own](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSDemonSubsystem* Self = Own(From, Hero))
		{
			Self->Arrive(Hero, true, TEXT("his client's summoning"));
		}
	});
	FBSNetRequests::Handle(DemonBackKind, [Own](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSDemonSubsystem* Self = Own(From, Hero))
		{
			Self->Arrive(Hero, false, TEXT("his client's way back"));
		}
	});
	FBSNetRequests::Handle(DemonChooseKind, [Own](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		if (UBSDemonSubsystem* Self = Own(From, Hero))
		{
			Self->Choose(Hero, Args.Int(0));
		}
	});
	// A player in the arena sees it (his loading screen is gone): the kneeling demon may rise. Only that is taken from
	// the word: it is heard from a hero who stands in the arena while the demon kneels, and it can only begin the rise
	// that RiseUnseenSeconds would begin anyway. The word names the body that player saw kneeling: one of another fight
	// (a lost fight's, still alive on that machine) is not this fight's sighting.
	FBSNetRequests::Handle(DemonSeenKind, [Own](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSDemonSubsystem* Self = Own(From, Hero);
		const UBSDemonComponent* Part = Self ? Self->FindComponent(Hero) : nullptr;
		if (Self && Part && Part->bInArena && Self->Phase == EBSDemonPhase::Kneeling && Self->IsInArena(Hero->GetActorLocation()))
		{
			if (Args.Actor(0) != nullptr && Args.Actor(0) == Self->DemonBody.Get())
			{
				Self->bKneelSeen = true;
			}
			else
			{
				UE_LOG(LogBrokenSky, Display, TEXT("Demon: a sighting of a body that is not this fight's (%s): not taken"), *GetNameSafe(Args.Actor(0)));
			}
		}
		else
		{
			FBSNetRequests::Refuse(Hero, DemonSeenKind, TEXT("no fight of his where the demon kneels"));
		}
	});
	// (Heard only by a server started for tests, -BSNetTests: on any other one a player cannot set his stones.)
	FBSNetRequests::Handle(DemonTestKind, [Own](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSDemonSubsystem* Self = Own(From, Hero);
		if (!Self || !FBSNetTools::TestsAllowed())
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Demon: a test's word from a player, and this server was not started for tests: not heard"));
			return;
		}
		Self->RunTest(Hero, Args.Int(0), Args.Int(1), Args.Int(2), Args.Int(3), Args.Float(0));
	});

	// His client: his state (stones, rewarded, owed, in the arena).
	FBSNetRequests::HandleNotice(DemonStateKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		APawn* Hero = DemonOwnHero(World);
		UBSDemonSubsystem* Self = UBSDemonSubsystem::Get(World);
		if (UBSDemonComponent* Part = Self ? Self->ComponentOf(Hero, true) : nullptr)
		{
			Part->Stones = static_cast<uint8>(Args.Int(0) & UBSDemonComponent::AllStones);
			Part->bRewarded = Args.Int(1) != 0;
			Part->bOwed = Args.Int(2) != 0;
			Part->bInArena = Args.Int(3) != 0;
			++Part->Serial;
		}
	});
	// His client: the stone he pressed (its runes go dark, its fire lights), and whether all five are.
	FBSNetRequests::HandleNotice(DemonLitKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSDemonSubsystem* Self = UBSDemonSubsystem::Get(World))
		{
			Self->ShowPress(Args.Int(0), Args.Int(1) != 0);
		}
	});
	FBSNetRequests::HandleNotice(DemonRefusedKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSDemonSubsystem* Self = UBSDemonSubsystem::Get(World))
		{
			Self->Refuse(DemonOwnHero(World), static_cast<EBSDemonRefusal>(FMath::Clamp(Args.Int(0), 0, static_cast<int32>(EBSDemonRefusal::NothingOwed))));
		}
	});
	// His client: the server put him where he went (or refused him): the trip is over, the screen may lift.
	FBSNetRequests::HandleNotice(DemonTripKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		UBSDemonSubsystem* Self = UBSDemonSubsystem::Get(World);
		APawn* Hero = DemonOwnHero(World);
		UBSDemonComponent* Part = Self ? Self->ComponentOf(Hero, true) : nullptr;
		if (!Part)
		{
			return;
		}
		if (Args.Int(0) == TripArrived)
		{
			const bool bToArena = Args.Int(1) != 0;
			Part->bInArena = bToArena;
			if (bToArena)
			{
				++Part->Arrivals;
			}
			else
			{
				++Part->Returns;
			}
			if (ACharacter* Body = IBSHeroPawn::CharacterOf(Hero))
			{
				const float Yaw = Args.Float(0);
				if (IBSHeroPawn* Pawn = Cast<IBSHeroPawn>(Body))
				{
					Pawn->SetFacingYaw(Yaw);
				}
				if (AController* Controller = Body->GetController())
				{
					Controller->SetControlRotation(FRotator(Controller->GetControlRotation().Pitch, Yaw, 0.f));
				}
			}
			Self->EndTrip(Part, bToArena ? TEXT("in the arena (the server's word)") : TEXT("back at the pentagram (the server's word)"));
		}
		else
		{
			Self->EndTrip(Part, TEXT("refused by the server"));
			Self->Refuse(Hero, static_cast<EBSDemonRefusal>(FMath::Clamp(Args.Int(1), 0, static_cast<int32>(EBSDemonRefusal::NothingOwed))));
		}
	});
	// Every player: where the fight is (the phase, its seconds, the demon's body).
	FBSNetRequests::HandleNotice(DemonPhaseKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		UBSDemonSubsystem* Self = UBSDemonSubsystem::Get(World);
		if (!Self || FBSNet::RunsWorldRules(World))
		{
			return;
		}
		Self->Phase = static_cast<EBSDemonPhase>(FMath::Clamp(Args.Int(0), 0, static_cast<int32>(EBSDemonPhase::Gone)));
		Self->PhaseStart = World->GetTimeSeconds() - FMath::Max(Args.Float(0), 0.f);
		Self->PhaseStartReal = FPlatformTime::Seconds() - FMath::Max(Args.Float(0), 0.f);
		Self->bPhaseByWallClock = true;
		// (His body as a character: the look needs no more of it, and asks his brain through IBSCombatBrain.)
		if (ACharacter* Body = Cast<ACharacter>(Args.Actor(0)))
		{
			Self->DemonBody = Body;
		}
		else if (Self->Phase == EBSDemonPhase::Absent)
		{
			// The last fight's body is never taken for the next fight's: after a lost fight the server removes it as it
			// says "Absent", but its removal comes on its own channel and can come after the next fight's word.
			if (Self->DemonBody.IsValid())
			{
				Self->EndedBody = Self->DemonBody;
			}
			Self->DemonBody.Reset();
		}
	});
}

// ---------------------------------------------------------------------------------------------- the heroes' parts

UBSDemonComponent* UBSDemonSubsystem::ComponentOf(APawn* Hero, bool bMake)
{
	if (!Hero)
	{
		return nullptr;
	}
	UBSDemonComponent* Part = Hero->FindComponentByClass<UBSDemonComponent>();
	if (!Part && bMake)
	{
		Part = NewObject<UBSDemonComponent>(Hero, TEXT("BSDemon"));
		Part->RegisterComponent();
	}
	return Part;
}

const UBSDemonComponent* UBSDemonSubsystem::FindComponent(const APawn* Hero)
{
	return Hero ? Hero->FindComponentByClass<UBSDemonComponent>() : nullptr;
}

bool UBSDemonSubsystem::IsInArena(const FVector& Where) const
{
	const FBSDemonData& D = GetData();
	// The space the wall and the roof close (PlaceArena: the wall's inner face WallInnerCm from the middle, its foot 4 m
	// under the floor, the roof's top WallHeightCm - 340 cm over it), and no more: a hero on the mountain outside it,
	// beside the wall or over the roof, is not in the arena (TickHeroes: the net under the wall puts him back on its
	// floor when he is in it by the rules and still near; one who is there without the pentagram goes to the pentagram).
	const UBSDemonSettings* Settings = UBSDemonSettings::Get();
	const double Roof = Settings->WallHeightCm - 340.0;
	return D.IsValid() && FVector::DistSquared2D(Where, D.Arena) <= FMath::Square(static_cast<double>(Settings->WallInnerCm)) && Where.Z > D.Arena.Z - 400.0 && Where.Z < D.Arena.Z + Roof;
}

FName UBSDemonSubsystem::WeaponFor(const APawn* Hero) const
{
	const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
	const FName* Weapon = Combat ? GetData().Weapons.Find(Combat->GetClassId()) : nullptr;
	return Weapon ? *Weapon : NAME_None;
}

double FBSDemonData::StoneBearingOf(int32 Index, const FVector& Feet) const
{
	if (!Stones.IsValidIndex(Index))
	{
		return 0.0;
	}
	// From its carved face (+X of its yaw) towards +Y, whatever the yaw's own range.
	const FBSDemonStone& Stone = Stones[Index];
	return FRotator::ClampAxis(FMath::RadiansToDegrees(FMath::Atan2(Feet.Y - Stone.Location.Y, Feet.X - Stone.Location.X)) - static_cast<double>(Stone.Yaw));
}

float FBSDemonData::StoneEdgeAt(double BearingDeg) const
{
	const int32 Count = StoneOutlineCm.Num();
	if (Count < 3)
	{
		return 0.f;
	}
	// Between the two bearings of its outline round it.
	const double At = FRotator::ClampAxis(BearingDeg) * Count / 360.0;
	const int32 Below = FMath::Clamp(FMath::FloorToInt32(At), 0, Count) % Count;
	const float Share = FMath::Clamp(static_cast<float>(At - FMath::FloorToDouble(At)), 0.f, 1.f);
	return FMath::Lerp(StoneOutlineCm[Below], StoneOutlineCm[(Below + 1) % Count], Share);
}

float FBSDemonData::StoneReachAt(double BearingDeg) const
{
	return StoneReachCm + (StoneScale - 1.f) * StoneEdgeAt(BearingDeg);
}

float FBSDemonData::StoneReachTowards(int32 Index, const FVector& Feet) const
{
	return Stones.IsValidIndex(Index) ? StoneReachAt(StoneBearingOf(Index, Feet)) : StoneReachCm;
}

float FBSDemonData::StoneGapTo(int32 Index, const FVector& Feet) const
{
	if (!Stones.IsValidIndex(Index))
	{
		return TNumericLimits<float>::Max();
	}
	const FBSDemonStone& Stone = Stones[Index];
	const FVector2D Off(Feet.X - Stone.Location.X, Feet.Y - Stone.Location.Y);
	if (Off.Size() <= StoneReachTowards(Index, Feet))
	{
		return 0.f;
	}
	// The nearest point of the reach's edge round the stone (720 points: at most 3.4 cm apart on its widest side).
	double Least = TNumericLimits<double>::Max();
	for (int32 Step = 0; Step < 720; ++Step)
	{
		const double Bearing = Step * 0.5;
		const double World = FMath::DegreesToRadians(static_cast<double>(Stone.Yaw) + Bearing);
		const double Reach = StoneReachAt(Bearing);
		Least = FMath::Min(Least, FVector2D::Distance(Off, FVector2D(Reach * FMath::Cos(World), Reach * FMath::Sin(World))));
	}
	return static_cast<float>(Least);
}

// ---------------------------------------------------------------------------------------------- what F does

bool UBSDemonSubsystem::GetReach(const APawn* Hero, FName& OutId, int32& OutPoint, FString& OutWords, double& OutScore) const
{
	const FBSDemonData& D = GetData();
	const UBSDemonComponent* Part = FindComponent(Hero);
	if (!Hero || !D.IsValid() || DemonIsDead(Hero) || (Part && Part->bTripping))
	{
		return false;
	}
	const FVector Feet = DemonFeetOf(Hero);
	const FVector Middle = Hero->GetActorLocation();
	const FVector Forward = Hero->GetActorForwardVector();
	const uint8 Stones = Part ? Part->Stones : 0;
	// A stone whose runes still burn for him: "Press".
	double Best = TNumericLimits<double>::Max();
	for (int32 Index = 0; Index < D.Stones.Num(); ++Index)
	{
		const FBSDemonStone& Stone = D.Stones[Index];
		if ((Stones & (1u << Index)) != 0 || FVector::DistSquared2D(Feet, Stone.Location) > FMath::Square(D.StoneReachTowards(Index, Feet)) || FMath::Abs(Feet.Z - Stone.Location.Z) > 350.0)
		{
			continue;
		}
		const double Score = UBSNpcSubsystem::ReachScore(Middle, Forward, Stone.Location + FVector(0.0, 0.0, 110.0), 0);
		if (Score < Best)
		{
			Best = Score;
			OutId = Stone.Id;
			OutPoint = 0;
			OutWords = BSLOCX("Press", "prompt");
		}
	}
	if (Best < TNumericLimits<double>::Max())
	{
		OutScore = Best;
		return true;
	}
	// The pentagram (quiet for one who has had the reward): "???" in its middle when all is ready, else its question marks.
	const double FromMiddle = FVector::Dist2D(Feet, D.Pentagram);
	if (!(Part && Part->bRewarded) && FromMiddle <= D.PentagramReachCm && FMath::Abs(Feet.Z - D.Pentagram.Z) < 400.0)
	{
		const bool bReady = Part && Part->HasAllStones() && !Part->bOwed;
		OutId = TEXT("pentagram");
		OutPoint = (bReady && FromMiddle <= D.CentreReachCm) ? 2 : 1;
		OutWords = OutPoint == 2 ? FString(BSLOCX("???", "prompt")) : FString(BSLOCX("?", "prompt"));
		OutScore = UBSNpcSubsystem::ReachScore(Middle, Forward, D.Pentagram, 0) - 50.0;
		return true;
	}
	// The way back in the arena's middle, when it is open.
	if (Part && Part->bInArena && IsPortalOpen() && FVector::DistSquared2D(Feet, D.Arena) <= FMath::Square(D.PortalReachCm))
	{
		OutId = TEXT("portal");
		OutPoint = 3;
		OutWords = BSLOCX("Return", "prompt");
		OutScore = UBSNpcSubsystem::ReachScore(Middle, Forward, D.Arena, 0);
		return true;
	}
	return false;
}

void UBSDemonSubsystem::Use(APawn* Hero, FName Id, int32 Point)
{
	// His hand goes where he asks (AN, Animation/BSHandWork.h): to the signs on the floor, or out to the burning way back.
	// (A stone's is Press's own.) Only for what will not be refused.
	const auto Hands = [this, Hero](const TCHAR* Row, const FVector& At)
	{
		if (Hero && Hero == DemonOwnHero(GetWorld()))
		{
			UBSHandWorkSubsystem::Do(IBSHeroPawn::CharacterOf(Hero), Row, FBSHandPlace(At));
		}
	};
	switch (Point)
	{
	case 0:
		Press(Hero, Id);
		break;
	case 1:
		Hands(TEXT("demon_pentagram"), GetData().Pentagram);
		OpenRiddle();
		break;
	case 2:
		if (EvaluateSummon(Hero) == EBSDemonRefusal::None)
		{
			Hands(TEXT("demon_pentagram"), GetData().Pentagram);
		}
		Summon(Hero);
		break;
	case 3:
		// He is taken away as his hand is in the fire: a third of a second after the press (at once when he plays no clip).
		if (EvaluateBack(Hero) == EBSDemonRefusal::None)
		{
			const UBSHandWorkSubsystem* Working = UBSHandWorkSubsystem::Get(this);
			if (Working && Working->IsOnWayTo(TEXT("demon_portal")))
			{
				break;   // (pressed again on the way)
			}
			Hands(TEXT("demon_portal"), GetData().Arena);
			TWeakObjectPtr<UBSDemonSubsystem> Weak(this);
			TWeakObjectPtr<APawn> Who(Hero);
			UBSHandWorkSubsystem::AtContact(this, Hero, [Weak, Who]()
			{
				if (UBSDemonSubsystem* Self = Weak.Get(); Self && Who.IsValid())
				{
					// The press took it: the hand's way does not make it far (he may have moved a little as his hand
					// went, or as he cut the clip short). Dead meanwhile, or the way closed, it says why not.
					const EBSDemonRefusal Now = Self->EvaluateBack(Who.Get());
					if (Now == EBSDemonRefusal::None || Now == EBSDemonRefusal::Far)
					{
						Self->BeginTrip(Who.Get(), false);
					}
					else
					{
						Self->Refuse(Who.Get(), Now);
					}
				}
			});
			break;
		}
		GoBack(Hero);   // (it says why not)
		break;
	default:
		break;
	}
}

// ---------------------------------------------------------------------------------------------- the rules

EBSDemonRefusal UBSDemonSubsystem::EvaluatePress(const APawn* Hero, FName StoneId) const
{
	const FBSDemonData& D = GetData();
	const int32 Index = D.FindStone(StoneId);
	if (!Hero || !IBSHeroPawn::CharacterOf(Hero) || Index == INDEX_NONE)
	{
		return EBSDemonRefusal::NoHero;
	}
	if (DemonIsDead(Hero))
	{
		return EBSDemonRefusal::Dead;
	}
	const UBSDemonComponent* Part = FindComponent(Hero);
	if (Part && (Part->Stones & (1u << Index)) != 0)
	{
		return EBSDemonRefusal::Done;
	}
	// (The server's copy of him lags a little behind his own screen: he may stand up to 150 cm outside the stone's reach
	// there, measured to its nearest edge, so it is the same on every side of the stone, where its reach narrows too.)
	const float Slack = FBSNet::IsServerCopyOfRemote(Hero) ? 150.f : 0.f;
	const FVector Feet = DemonFeetOf(Hero);
	if (D.StoneGapTo(Index, Feet) > Slack || FMath::Abs(Feet.Z - D.Stones[Index].Location.Z) > 350.0 + Slack)
	{
		return EBSDemonRefusal::Far;
	}
	return EBSDemonRefusal::None;
}

EBSDemonRefusal UBSDemonSubsystem::EvaluateSummon(const APawn* Hero) const
{
	const FBSDemonData& D = GetData();
	if (!Hero || !IBSHeroPawn::CharacterOf(Hero) || !D.IsValid())
	{
		return EBSDemonRefusal::NoHero;
	}
	if (DemonIsDead(Hero))
	{
		return EBSDemonRefusal::Dead;
	}
	const UBSDemonComponent* Part = FindComponent(Hero);
	if (Part && Part->bRewarded)
	{
		return EBSDemonRefusal::Rewarded;
	}
	if (!Part || !Part->HasAllStones())
	{
		return EBSDemonRefusal::NotReady;
	}
	if (Part->bOwed)
	{
		return EBSDemonRefusal::Busy;   // (his choice waits: he chooses first)
	}
	if (Phase == EBSDemonPhase::Dying || Phase == EBSDemonPhase::Gone)
	{
		// (He is dead: one who came now would earn nothing, and while he stood in the arena it would not be made
		// ready for the next fight. Gone ends ResetSeconds after the last living hero has left it.)
		return EBSDemonRefusal::Busy;
	}
	const float Slack = FBSNet::IsServerCopyOfRemote(Hero) ? 150.f : 0.f;
	const FVector Feet = DemonFeetOf(Hero);
	if (FVector::Dist2D(Feet, D.Pentagram) > D.CentreReachCm + Slack || FMath::Abs(Feet.Z - D.Pentagram.Z) > 400.0)
	{
		return EBSDemonRefusal::Far;
	}
	return EBSDemonRefusal::None;
}

EBSDemonRefusal UBSDemonSubsystem::EvaluateBack(const APawn* Hero) const
{
	const FBSDemonData& D = GetData();
	if (!Hero || !IBSHeroPawn::CharacterOf(Hero) || !D.IsValid())
	{
		return EBSDemonRefusal::NoHero;
	}
	if (DemonIsDead(Hero))
	{
		return EBSDemonRefusal::Dead;
	}
	const UBSDemonComponent* Part = FindComponent(Hero);
	if (!Part || !Part->bInArena || !IsPortalOpen())
	{
		return EBSDemonRefusal::NotThere;
	}
	const float Slack = FBSNet::IsServerCopyOfRemote(Hero) ? 150.f : 0.f;
	if (FVector::DistSquared2D(DemonFeetOf(Hero), D.Arena) > FMath::Square(D.PortalReachCm + Slack))
	{
		return EBSDemonRefusal::Far;
	}
	return EBSDemonRefusal::None;
}

void UBSDemonSubsystem::Press(APawn* Hero, FName StoneId)
{
	UWorld* World = GetWorld();
	if (!Hero || !World)
	{
		return;
	}
	if (const int32 At = GetData().FindStone(StoneId); At != INDEX_NONE && Hero == DemonOwnHero(World) && EvaluatePress(Hero, StoneId) == EBSDemonRefusal::None)
	{
		UBSHandWorkSubsystem::Do(IBSHeroPawn::CharacterOf(Hero), TEXT("demon_stone"), FBSHandPlace(GetData().Stones[At].Location, GetData().Stones[At].Yaw));
	}
	if (FBSNetRequests::Send(World, DemonPressKind, FBSNetArgs().AddName(StoneId)))
	{
		return;
	}
	if (!FBSNet::RunsWorldRules(World))
	{
		return;
	}
	const EBSDemonRefusal Refusal = EvaluatePress(Hero, StoneId);
	if (Refusal != EBSDemonRefusal::None)
	{
		Refuse(Hero, Refusal);
		if (FBSNet::IsServerCopyOfRemote(Hero))
		{
			FBSNetRequests::NotifyHero(Hero, DemonRefusedKind, FBSNetArgs().AddInt(static_cast<int32>(Refusal)));
		}
		return;
	}
	UBSDemonComponent* Part = ComponentOf(Hero, true);
	const int32 Index = GetData().FindStone(StoneId);
	Part->Stones |= static_cast<uint8>(1u << Index);
	++Part->Presses;
	++Part->Serial;
	Part->LastStone = StoneId;
	const bool bAll = Part->HasAllStones();
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s pressed %s (%s): its runes go dark, the pentagram's fire %d lights; %d of 5%s"), *IBSHeroPawn::NameOf(Hero), *StoneId.ToString(),
		*GetData().Stones[Index].Near, Index + 1, Part->CountStones(), bAll ? TEXT(": all is ready for the summoning") : TEXT(""));
	Lit(Hero, Index, bAll);
	Push(Hero);
	if (Hero == DemonOwnHero(World))
	{
		if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
		{
			Save->RequestSave(TEXT("a demon's stone pressed"));
		}
	}
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		Realm->RequestSave(Cast<APlayerController>(Hero->GetController()), TEXT("a demon's stone pressed"));
	}
}

void UBSDemonSubsystem::Lit(APawn* Hero, int32 StoneIndex, bool bAll)
{
	if (FBSNet::IsServerCopyOfRemote(Hero))
	{
		FBSNetRequests::NotifyHero(Hero, DemonLitKind, FBSNetArgs().AddInt(StoneIndex).AddInt(bAll ? 1 : 0));
	}
	else if (Hero == DemonOwnHero(GetWorld()))
	{
		ShowPress(StoneIndex, bAll);
	}
}

void UBSDemonSubsystem::Push(APawn* Hero)
{
	const UBSDemonComponent* Part = FindComponent(Hero);
	if (Part && FBSNet::IsServerCopyOfRemote(Hero))
	{
		FBSNetRequests::NotifyHero(Hero, DemonStateKind, FBSNetArgs().AddInt(Part->Stones).AddInt(Part->bRewarded ? 1 : 0).AddInt(Part->bOwed ? 1 : 0).AddInt(Part->bInArena ? 1 : 0));
	}
}

void UBSDemonSubsystem::Refuse(APawn* Hero, EBSDemonRefusal Refusal)
{
	UBSDemonComponent* Part = ComponentOf(Hero, true);
	if (Part)
	{
		Part->LastRefusal = static_cast<uint8>(Refusal);
		++Part->RefusalSerial;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s refused: %s"), Hero ? *IBSHeroPawn::NameOf(Hero) : TEXT("nobody"), RefusalWord(Refusal));
	if (Hero && Hero == DemonOwnHero(GetWorld()))
	{
		const FString Words = RefusalText(Refusal);
		UBSUISubsystem* UI = UBSUISubsystem::Get(this);
		if (UI && !Words.IsEmpty())
		{
			UI->ShowError(Words);
			UI->PlaySound(UBSDemonSettings::Get()->RefuseSound);
		}
	}
}

void UBSDemonSubsystem::Summon(APawn* Hero)
{
	const EBSDemonRefusal Refusal = EvaluateSummon(Hero);
	if (Refusal != EBSDemonRefusal::None)
	{
		if (Refusal == EBSDemonRefusal::NotReady)
		{
			OpenRiddle();   // (the pentagram's question marks: it says nothing more)
			return;
		}
		Refuse(Hero, Refusal);   // (rewarded: the pentagram is quiet for him, so the refusal has no words and opens nothing)
		return;
	}
	BeginTrip(Hero, true);
}

void UBSDemonSubsystem::GoBack(APawn* Hero)
{
	const EBSDemonRefusal Refusal = EvaluateBack(Hero);
	if (Refusal != EBSDemonRefusal::None)
	{
		Refuse(Hero, Refusal);
		return;
	}
	BeginTrip(Hero, false);
}

bool UBSDemonSubsystem::BeginTrip(APawn* Hero, bool bToArena)
{
	UWorld* World = GetWorld();
	UBSDemonComponent* Part = ComponentOf(Hero, true);
	if (!World || !Part || Part->bTripping)
	{
		return false;
	}
	const UBSDemonSettings* Settings = UBSDemonSettings::Get();
	Part->bTripping = true;
	Part->bTripToArena = bToArena;
	Part->TripSince = FPlatformTime::Seconds();
	const int32 Trip = ++Part->TripSerial;
	++Part->Serial;
	bRiddleOpen = false;
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s steps %s: the screen goes dark"), *IBSHeroPawn::NameOf(Hero), bToArena ? TEXT("into the pentagram's middle") : TEXT("into the burning pentagram"));
	if (UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(this); Audio && !Settings->SummonEvent.IsNone())
	{
		Audio->PlayEventFrom(bToArena ? Settings->SummonEvent : Settings->PortalEvent, Hero);
	}
	ShowSummonFlash(DemonFeetOf(Hero));
	TWeakObjectPtr<APawn> WeakHero(Hero);
	TWeakObjectPtr<UBSDemonSubsystem> WeakThis(this);
	TWeakObjectPtr<UBSDemonComponent> WeakPart(Part);
	auto Behind = [WeakHero, WeakThis, WeakPart, bToArena, Trip]()
	{
		UBSDemonSubsystem* Self = WeakThis.Get();
		APawn* Traveller = WeakHero.Get();
		UBSDemonComponent* Own = WeakPart.Get();
		if (!Self || !Traveller || !Own || !Own->bTripping || Own->TripSerial != Trip)
		{
			return;
		}
		if (FBSNetRequests::Send(Self->GetWorld(), bToArena ? DemonSummonKind : DemonBackKind, FBSNetArgs()))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: the screen is whole; the server is asked to move %s"), *IBSHeroPawn::NameOf(Traveller));
			return;
		}
		if (FBSNet::RunsWorldRules(Self->GetWorld()))
		{
			Self->Arrive(Traveller, bToArena, TEXT("the press"));
		}
	};
	UBSLoadingSubsystem* Loading = UBSLoadingSubsystem::Get(this);
	const FString Reason = bToArena ? TEXT("the summoning") : TEXT("the way back from the arena");
	if (!Loading || !Loading->Cover(Reason, Settings->TripMaxWaitSeconds, Behind, false, false, Settings->TripDarkSeconds))
	{
		Behind();
	}
	else
	{
		Loading->HoldWhile([WeakPart, WeakThis, Trip, bToArena]()
		{
			const UBSDemonComponent* Own = WeakPart.Get();
			if (Own && Own->bTripping && Own->TripSerial == Trip)
			{
				return true;
			}
			// Into the arena with the demon alive there: the screen also stays until his body has come to this machine and
			// the fight's effects are loaded on it (a joined client gets his body a moment after its own hero's arrival,
			// and loading the effects is one long frame: the player saw the arena stand still for 0.85 s). "Absent" here
			// is the server's word of the fight not yet come: a hero's arrival always begins or finds a phase.
			const UBSDemonSubsystem* Self = WeakThis.Get();
			if (!bToArena || !Own || !Own->bInArena || Own->TripSerial != Trip || !Self)
			{
				return false;
			}
			// (His body: this fight's, alive, with the look made on it; a body of an earlier fight still lying there does
			// not lift the screen. The screen's own longest wait ends a hold that never ends: UBSLoadingSubsystem.)
			const bool bLives = Self->Phase == EBSDemonPhase::Kneeling || Self->Phase == EBSDemonPhase::Rising || Self->Phase == EBSDemonPhase::Fighting;
			return Self->Phase == EBSDemonPhase::Absent || (bLives && !Self->IsFightShownHere());
		});
	}
	return true;
}

bool UBSDemonSubsystem::FindArenaSpot(const ACharacter* Body, const FVector& Point, FVector& OutMiddle) const
{
	// The arena's floor is the demon's own rock, high over the mountain's ground in places, so the fast travel's rule
	// (at most a step over the land: no rooftops) refused every spot on it (the fight test of 6 Dec, "no room"). Here:
	// the floor under the point, then rings a metre apart round it, level enough, with room for him and clear of
	// everybody.
	UWorld* World = GetWorld();
	if (!World || !Body || !Body->GetCapsuleComponent())
	{
		return false;
	}
	const float HalfHeight = Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const float Radius = Body->GetCapsuleComponent()->GetScaledCapsuleRadius();
	const float WalkableZ = Body->GetCharacterMovement() ? Body->GetCharacterMovement()->GetWalkableFloorZ() : 0.7f;
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BSDemonArenaSpot), false, Body);
	for (float Ring = 0.f; Ring <= 600.f; Ring += 100.f)
	{
		const int32 Count = Ring <= 0.f ? 1 : 12;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const float Angle = 2.f * PI * Index / Count;
			const FVector At(Point.X + Ring * FMath::Cos(Angle), Point.Y + Ring * FMath::Sin(Angle), Point.Z);
			FHitResult Floor;
			if (!World->LineTraceSingleByObjectType(Floor, At + FVector(0.0, 0.0, 400.0), At - FVector(0.0, 0.0, 600.0), FCollisionObjectQueryParams(ECC_WorldStatic), Params)
				|| Floor.ImpactNormal.Z < WalkableZ
				|| !UBSSaveSubsystem::HasRoomAt(World, Body, Floor.ImpactPoint, HalfHeight, Radius, Floor.GetComponent()))
			{
				continue;
			}
			const float Round = Radius + 50.f;
			const float Tall = FMath::Max(HalfHeight, Round + 17.f);
			FVector Free;
			if (FBSNetSpots::FreeSpotNear(World, Floor.ImpactPoint + FVector(0.0, 0.0, Tall + 3.0), 0.f, Round, Tall, Free, Body, false))
			{
				OutMiddle = Free - FVector(0.0, 0.0, Tall - HalfHeight - 1.0);
				return true;
			}
		}
	}
	return false;
}

bool UBSDemonSubsystem::Arrive(APawn* Hero, bool bToArena, const TCHAR* Why)
{
	UWorld* World = GetWorld();
	ACharacter* Body = IBSHeroPawn::CharacterOf(Hero);
	UBSDemonComponent* Part = ComponentOf(Hero, true);
	UBSTravelSubsystem* Travel = UBSTravelSubsystem::Get(this);
	if (!World || !Body || !Part || !Travel || !FBSNet::RunsWorldRules(World))
	{
		return false;
	}
	const bool bRemote = FBSNet::IsServerCopyOfRemote(Hero);
	auto Refused = [this, Hero, Part, bRemote, bToArena](EBSDemonRefusal Refusal)
	{
		EndTrip(Part, TEXT("refused"));
		if (bRemote)
		{
			FBSNetRequests::Refuse(Hero, bToArena ? DemonSummonKind : DemonBackKind, RefusalWord(Refusal));
			FBSNetRequests::NotifyHero(Hero, DemonTripKind, FBSNetArgs().AddInt(TripRefused).AddInt(static_cast<int32>(Refusal)));
		}
		else
		{
			Refuse(Hero, Refusal);
		}
		return false;
	};
	const EBSDemonRefusal Refusal = bToArena ? EvaluateSummon(Hero) : EvaluateBack(Hero);
	if (Refusal != EBSDemonRefusal::None)
	{
		return Refused(Refusal);
	}
	const FBSDemonData& D = GetData();
	if (bToArena)
	{
		PlaceArena();   // (its rock is there to stand on before he is put on it)
	}
	const FVector Point = bToArena ? D.ArenaArrive : D.BackStand;
	const float Yaw = bToArena ? D.ArenaArriveYaw : D.BackYaw;
	FVector Middle;
	if (!(bToArena ? FindArenaSpot(Body, Point, Middle) : Travel->FindSpot(Body, Point, Middle)))
	{
		return Refused(EBSDemonRefusal::Room);
	}
	bool bGotOff = false;
	const FVector Was = DemonFeetOf(Hero);
	if (!Travel->PlaceHero(Body, Middle, Yaw, bGotOff))
	{
		return Refused(EBSDemonRefusal::NoHero);
	}
	Part->bInArena = bToArena;
	if (bToArena)
	{
		++Part->Arrivals;
	}
	else
	{
		++Part->Returns;
	}
	++Part->Serial;
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s %s: he stands at x=%.0f y=%.0f z=%.0f facing %.0f, %.0f m from where he was%s (%s)"), *IBSHeroPawn::NameOf(Hero),
		bToArena ? TEXT("is in the demon's arena") : TEXT("is back at the pentagram"), Middle.X, Middle.Y, Middle.Z, Yaw, FVector::Dist(Was, Middle) / 100.0, bGotOff ? TEXT("; off his mount") : TEXT(""), Why);
	Push(Hero);
	if (bRemote)
	{
		FBSNetRequests::NotifyHero(Hero, DemonTripKind, FBSNetArgs().AddInt(TripArrived).AddInt(bToArena ? 1 : 0).AddFloat(Yaw));
		if (APlayerController* Controller = Cast<APlayerController>(Hero->GetController()))
		{
			TellPhase(Controller);
		}
	}
	EndTrip(Part, bToArena ? TEXT("in the arena") : TEXT("back at the pentagram"));
	return true;
}

void UBSDemonSubsystem::EndTrip(UBSDemonComponent* Part, const TCHAR* How)
{
	if (Part && Part->bTripping)
	{
		Part->bTripping = false;
		++Part->Serial;
		UE_LOG(LogBrokenSky, Display, TEXT("Demon: the trip is over (%s) after %.1f s"), How, FPlatformTime::Seconds() - Part->TripSince);
	}
}

bool UBSDemonSubsystem::PutBack(APawn* Hero, const TCHAR* Why)
{
	ACharacter* Body = IBSHeroPawn::CharacterOf(Hero);
	UBSTravelSubsystem* Travel = UBSTravelSubsystem::Get(this);
	UBSDemonComponent* Part = ComponentOf(Hero, true);
	if (!Body || !Travel || !Part)
	{
		return false;
	}
	FVector Middle;
	bool bGotOff = false;
	if (!Travel->FindSpot(Body, GetData().BackStand, Middle) || !Travel->PlaceHero(Body, Middle, GetData().BackYaw, bGotOff))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Demon: %s could not be put back at the pentagram (%s)"), *IBSHeroPawn::NameOf(Hero), Why);
		return false;
	}
	Part->bInArena = false;
	++Part->Serial;
	Push(Hero);
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s is put back at the pentagram: %s"), *IBSHeroPawn::NameOf(Hero), Why);
	return true;
}

bool UBSDemonSubsystem::PutInside(APawn* Hero, const TCHAR* Why)
{
	ACharacter* Body = IBSHeroPawn::CharacterOf(Hero);
	if (!Body || !Body->GetCapsuleComponent() || !FBSNet::RunsWorldRules(GetWorld()))
	{
		return false;
	}
	const FBSDemonData& D = GetData();
	const FVector Was = Body->GetActorLocation();
	// The nearest place inside: on his own bearing from the middle, a body's width and a step inside the wall's face.
	const FVector Out = FVector(Was.X - D.Arena.X, Was.Y - D.Arena.Y, 0.0);
	const double Most = FMath::Max(static_cast<double>(GetWallInnerCm()) - Body->GetCapsuleComponent()->GetScaledCapsuleRadius() - 60.0, 0.0);
	const FVector Point = D.Arena + Out.GetSafeNormal() * FMath::Min(Out.Size(), Most);
	FVector Middle;
	if (!FindArenaSpot(Body, Point, Middle) && !FindArenaSpot(Body, D.ArenaArrive, Middle))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Demon: %s is outside the arena (%s) and no place on its floor has room for him"), *IBSHeroPawn::NameOf(Hero), Why);
		return false;
	}
	Body->SetActorLocation(Middle, false, nullptr, ETeleportType::TeleportPhysics);
	if (UCharacterMovementComponent* Move = Body->GetCharacterMovement())
	{
		Move->StopMovementImmediately();
	}
	++WallNetCount;
	UE_LOG(LogBrokenSky, Warning, TEXT("Demon: the net under the arena's wall: %s was at x=%.0f y=%.0f z=%.0f, %.0f cm from the middle and %.0f cm over the floor (%s): put back on the floor %.0f cm from the middle (%d so far)"),
		*IBSHeroPawn::NameOf(Hero), Was.X, Was.Y, Was.Z, FVector::Dist2D(Was, D.Arena), DemonFeetOf(Hero).Z - D.Arena.Z, Why, FVector::Dist2D(Middle, D.Arena), WallNetCount);
	return true;
}

float UBSDemonSubsystem::GetWallInnerCm()
{
	return UBSDemonSettings::Get()->WallInnerCm;
}

// ---------------------------------------------------------------------------------------------- the reward

bool UBSDemonSubsystem::IsChoiceOpen() const
{
	const UBSDemonComponent* Part = FindComponent(DemonOwnHero(GetWorld()));
	// (Owed from his fall on, the window waits until his death has been seen.)
	const bool bDeathPlays = Phase == EBSDemonPhase::Dying && GetPhaseSeconds() < UBSDemonSettings::Get()->ChooseAtSeconds;
	return Part && Part->bOwed && !Part->bTripping && !bDeathPlays && !UBSLoadingSubsystem::IsShowing(this);
}

void UBSDemonSubsystem::Choose(APawn* Hero, int32 Choice)
{
	UWorld* World = GetWorld();
	if (!Hero || !World)
	{
		return;
	}
	if (FBSNetRequests::Send(World, DemonChooseKind, FBSNetArgs().AddInt(Choice)))
	{
		return;
	}
	if (!FBSNet::RunsWorldRules(World))
	{
		return;
	}
	const UBSDemonComponent* Part = FindComponent(Hero);
	if (!Part || !Part->bOwed || Part->bRewarded || (Choice != 0 && Choice != 1))
	{
		Refuse(Hero, EBSDemonRefusal::NothingOwed);
		if (FBSNet::IsServerCopyOfRemote(Hero))
		{
			FBSNetRequests::NotifyHero(Hero, DemonRefusedKind, FBSNetArgs().AddInt(static_cast<int32>(EBSDemonRefusal::NothingOwed)));
		}
		return;
	}
	Give(Hero, Choice);
}

void UBSDemonSubsystem::Give(APawn* Hero, int32 Choice)
{
	UBSDemonComponent* Part = ComponentOf(Hero, true);
	const FName Item = Choice == 0 ? WeaponFor(Hero) : GetNecklace();
	UBSInventoryComponent* Bag = UBSItemSubsystem::GetInventoryOf(Hero);
	UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
	if (!Part || Item.IsNone() || !Bag || !Combat)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Demon: no reward for %s (item %s, a bag: %s, a combat: %s)"), *IBSHeroPawn::NameOf(Hero), *Item.ToString(), Bag ? TEXT("yes") : TEXT("no"),
			Combat ? TEXT("yes") : TEXT("no"));
		return;
	}
	// (A full bag keeps it waiting: it goes in when there is room, UBSInventoryComponent::AddItem.)
	const int32 Waiting = Bag->AddItem(Item, 1, EBSItemWhy::Loot);
	Part->bOwed = false;
	Part->bRewarded = true;
	Part->LastReward = Item;
	++Part->Serial;
	const int32 Experience = GetData().RewardExperience;
	if (Experience > 0)
	{
		Combat->GiveExperience(Experience, TEXT("the demon"));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s chose %s (%s)%s and has %d experience: the pentagram is quiet for him now"), *IBSHeroPawn::NameOf(Hero),
		Choice == 0 ? TEXT("the demon's weapon") : TEXT("the demon's necklace"), *Item.ToString(), Waiting > 0 ? TEXT(", waiting for room in his bag") : TEXT(""), Experience);
	Push(Hero);
	if (Hero == DemonOwnHero(GetWorld()))
	{
		if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
		{
			Save->RequestSave(TEXT("the demon's reward"));
		}
	}
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		Realm->RequestSave(Cast<APlayerController>(Hero->GetController()), TEXT("the demon's reward"));
	}
}

// ---------------------------------------------------------------------------------------------- every frame

void UBSDemonSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay() || !GetData().IsValid())
	{
		return;
	}
	if (PendingSave.IsValid() && DemonOwnHero(World))
	{
		const TSharedPtr<FJsonObject> Saved = PendingSave;
		PendingSave.Reset();
		ReadSave(*Saved, GetSaveVersion());
	}
	if (!bWorldPlaced)
	{
		PlaceRetryLeft -= DeltaTime;
		if (PlaceRetryLeft <= 0.f)
		{
			PlaceRetryLeft = 1.f;
			PlaceWorld();
		}
	}
	if (FBSNet::RunsWorldRules(World))
	{
		TickHeroes(DeltaTime);
		TickFight(DeltaTime);
		// A long frame of the server's own: its world's time counted at most 0.4 s of it, while its clients count the
		// phase on the clock on the wall (GetPhaseSeconds) and are now ahead of it. The wall's time and the world's are
		// summed from frame to frame, and once the wall is a quarter of a second ahead the phase's seconds are told again.
		// (The wall's time is the frame's own beginning, the same moment the world's frame time is counted to.)
		const double RealNow = FApp::GetCurrentTime();
		const AWorldSettings* Pace = World->GetWorldSettings();
		if (LastTickReal > 0.0)
		{
			WallAhead += (RealNow - LastTickReal) - DeltaTime / FMath::Max(Pace ? Pace->GetEffectiveTimeDilation() : 1.f, 0.01f);
		}
		LastTickReal = RealNow;
		if (World->GetNetMode() == NM_Standalone || Phase == EBSDemonPhase::Absent)
		{
			WallAhead = 0.0;
		}
		else if (WallAhead > 0.25)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: the clock on the wall is %.2f s ahead of this world's since the phase was last told (a long frame here): its seconds are told again"), WallAhead);
			WallAhead = 0.0;
			TellPhase(nullptr);
		}
	}
	else if (Phase != EBSDemonPhase::Kneeling)
	{
		bSeenSent = false;
	}
	else if ((!bSeenSent || SeenSentFor.Get() != DemonBody.Get()) && !UBSLoadingSubsystem::IsShowing(this) && IsFightShownHere())
	{
		// A joined client whose hero stands in the arena before the kneeling demon, its loading screen gone, his body come
		// to this machine (this fight's, alive, on his knees) and the fight's effects loaded on it: it says so once, and
		// the server lets him rise (the player is to see the rise from its start). Without the last two the word went
		// 0.3 s before his body came and one long frame of loading before the player saw anything: he knelt 0.4 s
		// before the player's eyes, not one second. With no word at all the server lets him rise by itself
		// (RiseUnseenSeconds).
		// The word names the body this machine shows; the server takes it only for its own body of this fight (and a word
		// for another body is said again for the one shown next).
		const UBSDemonComponent* Part = FindComponent(DemonOwnHero(World));
		if (Part && Part->bInArena && FBSNetRequests::Send(World, DemonSeenKind, FBSNetArgs().AddActor(DemonBody.Get())))
		{
			bSeenSent = true;
			SeenSentFor = DemonBody;
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: this player sees the arena (his loading screen is gone): the server is told"));
		}
	}
	// A trip whose word never came (a server gone quiet): given up after the screen's longest wait.
	if (UBSDemonComponent* Part = ComponentOf(DemonOwnHero(World), false); Part && Part->bTripping
		&& FPlatformTime::Seconds() - Part->TripSince > UBSDemonSettings::Get()->TripMaxWaitSeconds + 5.0)
	{
		EndTrip(Part, TEXT("no word came: given up"));
	}
	TickLook(DeltaTime);
	if (bMeasuring)
	{
		TickMeasure(DeltaTime);
	}
	if (WallWatch.bOn)
	{
		TickWallWatch();
	}
}

void UBSDemonSubsystem::TickHeroes(float DeltaTime)
{
	HeroLookLeft -= DeltaTime;
	if (HeroLookLeft > 0.f)
	{
		return;
	}
	HeroLookLeft = 0.25f;
	UWorld* World = GetWorld();
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APawn* Hero = It->Get() ? It->Get()->GetPawn() : nullptr;
		if (!Hero || !IBSHeroPawn::CharacterOf(Hero))
		{
			continue;
		}
		UBSDemonComponent* Part = ComponentOf(Hero, true);
		if (Part->bTripping)
		{
			continue;
		}
		const bool bThere = IsInArena(DemonFeetOf(Hero));
		// The net under the wall: one who is in the arena by the rules and is outside its wall or under its floor, yet still
		// near, came there by no way of the game's (the wall stops every body, and a dash stops at it): he is put back on
		// the floor. Far off he has left by another way, below.
		if (Part->bInArena && !bThere && FVector::Dist2D(Hero->GetActorLocation(), GetData().Arena) <= UBSDemonSettings::Get()->WallNetCm
			&& PutInside(Hero, TEXT("he was outside the arena's wall")))
		{
			continue;
		}
		if (Part->bInArena && !bThere)
		{
			// He left by another way (the menu's way to the village, a cheat's move).
			Part->bInArena = false;
			++Part->Serial;
			Push(Hero);
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s is no longer in the arena"), *IBSHeroPawn::NameOf(Hero));
		}
		else if (!Part->bInArena && bThere && !DemonIsDead(Hero))
		{
			// Nobody stands in the arena but through the pentagram (a save read there, a server joined with an old place).
			PutBack(Hero, TEXT("he stood in the arena without coming through the pentagram"));
		}
	}
}

bool UBSDemonSubsystem::AnyHeroInArena(bool bLivingOnly, UBSCombatComponent** OutNearest) const
{
	UWorld* World = GetWorld();
	const ABSCreature* Body = Demon.Get();
	double Best = TNumericLimits<double>::Max();
	bool bAny = false;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APawn* Hero = It->Get() ? It->Get()->GetPawn() : nullptr;
		const UBSDemonComponent* Part = FindComponent(Hero);
		UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
		if (!Part || !Part->bInArena || !Combat || (bLivingOnly && Combat->IsDead()) || !IsInArena(Hero->GetActorLocation()))
		{
			continue;
		}
		bAny = true;
		const double Distance = Body ? FVector::DistSquared(Body->GetActorLocation(), Hero->GetActorLocation()) : 0.0;
		if (OutNearest && Distance < Best)
		{
			Best = Distance;
			*OutNearest = Combat;
		}
	}
	return bAny;
}

void UBSDemonSubsystem::TickFight(float DeltaTime)
{
	const UBSDemonSettings* Settings = UBSDemonSettings::Get();
	const FBSDemonData& D = GetData();
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	if (!Creatures)
	{
		return;
	}
	const bool bLiving = AnyHeroInArena(true);
	if (Phase == EBSDemonPhase::Absent)
	{
		if (bLiving)
		{
			PlaceArena();
			Creatures->RemoveTagged(Settings->CampTag);
			Creatures->AddOnceCamp(D.Creature, D.Arena, 10.f, 1, 0, Settings->CampTag, D.ArenaRadiusCm * 2.f);
			EmptyFor = 0.f;
			KneelClearFor = 0.f;
			KneelSeenFor = 0.f;
			bKneelSeen = false;
			bChoiceOffered = false;
			SetPhase(EBSDemonPhase::Kneeling, TEXT("a hero came into the arena"));
		}
		return;
	}
	// His body, once the camp has made it: on his knees in the middle, facing where the heroes arrive.
	if (!Demon.IsValid())
	{
		TArray<ABSCreature*> Bodies;
		Creatures->GetTaggedBodies(Settings->CampTag, Bodies, false);
		if (Bodies.Num() > 0 && Bodies[0])
		{
			ABSCreature* Body = Bodies[0];
			Demon = Body;
			DemonBody = Body;
			Body->SetScriptHeld(true);
			// When his foe falls he goes for the nearest hero who still stands in the arena, though that one never struck
			// him and stands further off than he would notice by himself (he went home with living heroes before him).
			Body->NextFoeOfScript = [Self = TWeakObjectPtr<UBSDemonSubsystem>(this)]() -> UBSCombatComponent*
			{
				UBSCombatComponent* Nearest = nullptr;
				if (const UBSDemonSubsystem* System = Self.Get())
				{
					System->AnyHeroInArena(true, &Nearest);
				}
				return Nearest;
			};
			if (UBSCombatComponent* Combat = Body->GetCombat())
			{
				Combat->SetUntouchable(true);
			}
			const FVector Toward = D.ArenaArrive - D.Arena;
			Body->SetActorRotation(FRotator(0.f, static_cast<float>(Toward.Rotation().Yaw), 0.f));
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: his body stands in the arena's middle (x=%.0f y=%.0f z=%.0f), on his knees, untouchable"), Body->GetActorLocation().X,
				Body->GetActorLocation().Y, Body->GetActorLocation().Z);
			TellPhase(nullptr);
		}
	}
	ABSCreature* Body = Demon.Get();
	UBSCombatComponent* DemonCombat = Body ? Body->GetCombat() : nullptr;
	const float Seconds = GetPhaseSeconds();
	switch (Phase)
	{
	case EBSDemonPhase::Kneeling:
	{
		// He waits RiseAfterSeconds from the moment a player in the arena sees it, his loading screen gone, so that the
		// player who has come sees him rise. This machine's own player, where it has one and his hero stands in the
		// arena: its own screen. A joined player says when his is gone (demon.seen). With no such word he rises after
		// RiseUnseenSeconds all the same; that wait does not run while this machine's own player in the arena is still
		// behind his screen (single player waits for him however long the loading takes). A host who is not in the arena
		// himself decides nothing by his own screen: his visitor's word does (the judge's read of 7 Dec 2026: the demon
		// rose a second after a visitor's arrival, behind the visitor's loading screen).
		const UBSDemonComponent* Own = (GetWorld() && GetWorld()->GetNetMode() != NM_DedicatedServer) ? FindComponent(DemonOwnHero(GetWorld())) : nullptr;
		const bool bOwnThere = Own && Own->bInArena;
		if (bOwnThere && !UBSLoadingSubsystem::IsShowing(this))
		{
			bKneelSeen = true;
		}
		KneelSeenFor = bKneelSeen ? KneelSeenFor + DeltaTime : 0.f;
		KneelClearFor = (bOwnThere && !bKneelSeen) ? 0.f : KneelClearFor + DeltaTime;
		if (Body && bLiving && (bKneelSeen ? KneelSeenFor >= Settings->RiseAfterSeconds : KneelClearFor >= Settings->RiseUnseenSeconds))
		{
			SetPhase(EBSDemonPhase::Rising, bKneelSeen ? TEXT("a hero stands before him and sees him") : TEXT("a hero stands before him; no word that he is seen"));
		}
		break;
	}
	case EBSDemonPhase::Rising:
		// (The phase's seconds count from the place of his clip he knelt at.)
		if (Body && Seconds + Settings->KneelClipSeconds >= Settings->FightAtSeconds)
		{
			if (DemonCombat)
			{
				DemonCombat->SetUntouchable(false);
			}
			SetPhase(EBSDemonPhase::Fighting, TEXT("his sword is out"));
		}
		break;
	case EBSDemonPhase::Fighting:
		// His sword is out and he can be hurt, but his body is the clip's until he has stood in his stance for a moment:
		// then his brain has it, and he goes for the nearest hero.
		if (Body && Body->IsScriptHeld() && Seconds + Settings->FightAtSeconds >= Settings->ReadyAtSeconds + Settings->ReadyBlendSeconds)
		{
			UBSCombatComponent* Nearest = nullptr;
			AnyHeroInArena(true, &Nearest);
			Body->SetScriptHeld(false);
			if (Nearest)
			{
				Body->EngageNow(Nearest);
			}
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: he has taken his stance and is his own (%.2f s into the fight)"), Seconds);
		}
		break;
	case EBSDemonPhase::Dying:
		if (!bChoiceOffered && Seconds >= Settings->ChooseAtSeconds)
		{
			// (Who is owed was settled at his fall, HandleUnitDied; only the window waits for the death to be seen.)
			bChoiceOffered = true;
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: the choice's windows open (%.1f s after his fall)"), Seconds);
		}
		if (Seconds >= Settings->PortalAtSeconds)
		{
			DyingLength = Seconds;
			SetPhase(EBSDemonPhase::Gone, TEXT("the way back opens"));
		}
		break;
	default:
		break;
	}
	// With no living hero in the arena for a while he is taken away, and kneels whole for the next who comes.
	EmptyFor = bLiving ? 0.f : EmptyFor + DeltaTime;
	if (EmptyFor >= Settings->ResetSeconds)
	{
		ResetFight(TEXT("no living hero in the arena"));
	}
}

void UBSDemonSubsystem::ResetFight(const TCHAR* Why)
{
	if (UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
	{
		Creatures->RemoveTagged(UBSDemonSettings::Get()->CampTag);
	}
	Demon.Reset();
	DemonBody.Reset();
	EmptyFor = 0.f;
	bChoiceOffered = false;
	SetPhase(EBSDemonPhase::Absent, Why);
}

bool UBSDemonSubsystem::SendTest(const UObject* WorldContext, int32 What, int32 A, int32 B, int32 C, float Value)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!FBSNet::IsJoinedClient(World))
	{
		return false;
	}
	FBSNetRequests::Send(World, DemonTestKind, FBSNetArgs().AddInt(What).AddInt(A).AddInt(B).AddInt(C).AddFloat(Value));
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: a test's word to the server (%d: %d %d %d %.2f)"), What, A, B, C, Value);
	return true;
}

void UBSDemonSubsystem::RunTest(APawn* Hero, int32 What, int32 A, int32 B, int32 C, float Value)
{
	if (!FBSNet::RunsWorldRules(GetWorld()))
	{
		return;
	}
	switch (What)
	{
	case 0:
		SetHeroState(Hero, static_cast<uint8>(FMath::Clamp(A, 0, 31)), B != 0, C != 0);
		break;
	case 1:
		SetDemonHealthShare(Value, Hero);
		break;
	case 2:
		RiseNow();
		break;
	case 3:
		ResetFight(TEXT("a test asked"));
		break;
	case 4:
		MarkBlows();
		break;
	case 5:
		// (As UBSCombatComponent throws a body its blow knocks back: up a little and away, landing about Value further off.)
		if (ACharacter* Body = IBSHeroPawn::CharacterOf(Hero))
		{
			const ABSCreature* From = Demon.Get();
			const FVector Origin = (A == 0 && From) ? From->GetActorLocation() : GetData().Arena;
			FVector Away = FVector(Body->GetActorLocation().X - Origin.X, Body->GetActorLocation().Y - Origin.Y, 0.0).GetSafeNormal();
			if (Away.IsNearlyZero())
			{
				Away = Body->GetActorForwardVector().GetSafeNormal2D();
			}
			const float Seconds = FMath::Max(UBSCombatSettings::Get()->KnockbackSeconds, 0.1f);
			Body->LaunchCharacter(Away * (FMath::Max(Value, 0.f) / Seconds) + FVector(0.f, 0.f, 0.5f * 980.f * Seconds), true, true);
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s is thrown %.0f cm %s for a test, from %.0f cm from the arena's middle"), *IBSHeroPawn::NameOf(Hero), Value,
				(A == 0 && From) ? TEXT("away from the demon") : TEXT("straight out from the arena's middle"), FVector::Dist2D(Body->GetActorLocation(), GetData().Arena));
		}
		break;
	case 6:
		// The wall as the machine with the rules has it (an online test: a hero pressed against the wall on his own
		// machine is not pulled back only if the server stops his body at the same place). A 1 begins its watch of every
		// hero's body; A 0 ends it and says what it saw.
		if (A != 0)
		{
			SetWallWatch(true);
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: the arena's wall is watched where the rules run (its face %.0f cm from the middle)"), GetWallInnerCm());
		}
		else
		{
			const FWallWatch Was = WallWatch;
			WallWatch.bOn = false;
			const float Edge = FMath::Max(Was.EdgeCm, Was.OthersEdgeCm);
			const int32 Net = WallNetCount - Was.NetAtStart;
			const bool bPass = Was.Frames > 0 && Edge > 0.f && Edge <= GetWallInnerCm() + 1.f && Net == 0;
			const FString Line = FString::Printf(TEXT("Demon: the arena's wall where the rules run, %d frames: the heroes' edges at most %.1f cm from the middle (the wall's face %.0f), the demon's %.1f; the net caught %d: %s"),
				Was.Frames, Edge, GetWallInnerCm(), Was.DemonEdgeCm, Net, bPass ? TEXT("PASS") : TEXT("FAIL"));
			if (bPass)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
			}
		}
		break;
	default:
		break;
	}
}

bool UBSDemonSubsystem::SetDemonHealthShare(float Share, APawn* By)
{
	ABSCreature* Body = Demon.Get();
	UBSCombatComponent* Combat = Body ? Body->GetCombat() : nullptr;
	if (!Combat || !FBSNet::RunsWorldRules(GetWorld()))
	{
		return false;
	}
	const float Health = FMath::Clamp(Share, 0.f, 1.f) * Combat->GetMaxHealth();
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: his health set to %.2f of it (%.0f of %.0f) for a test"), Share, Health, Combat->GetMaxHealth());
	if (Health <= 0.f)
	{
		Combat->SetUntouchable(false);
		Combat->ApplyDamage(Combat->GetHealth() + 1.f, UBSCombatSubsystem::GetCombatOf(By), TEXT("attack"));
	}
	else
	{
		Combat->SetHealthForTest(Health);
	}
	return true;
}

void UBSDemonSubsystem::RiseNow()
{
	if (FBSNet::RunsWorldRules(GetWorld()) && Phase == EBSDemonPhase::Kneeling && Demon.IsValid())
	{
		SetPhase(EBSDemonPhase::Rising, TEXT("a test asked"));
	}
}

void UBSDemonSubsystem::SetPhase(EBSDemonPhase NewPhase, const TCHAR* Why)
{
	if (NewPhase == Phase)
	{
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s -> %s (%s)"), PhaseWord(Phase), PhaseWord(NewPhase), Why);
	Phase = NewPhase;
	bPhaseByWallClock = false;
	WallAhead = 0.0;
	PhaseStart = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	TellPhase(nullptr);
}

void UBSDemonSubsystem::TellPhase(APlayerController* Only)
{
	UWorld* World = GetWorld();
	if (!World || !FBSNet::RunsWorldRules(World))
	{
		return;
	}
	const FBSNetArgs Args = FBSNetArgs().AddInt(static_cast<int32>(Phase)).AddFloat(GetPhaseSeconds()).AddActor(DemonBody.Get());
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		if (Controller && !Controller->IsLocalController() && (!Only || Only == Controller))
		{
			FBSNetRequests::Notify(Controller, DemonPhaseKind, Args);
		}
	}
}

float UBSDemonSubsystem::GetPhaseSeconds() const
{
	const UWorld* World = GetWorld();
	if (bPhaseByWallClock)
	{
		return static_cast<float>(FPlatformTime::Seconds() - PhaseStartReal);
	}
	return World ? static_cast<float>(World->GetTimeSeconds() - PhaseStart) : 0.f;
}

void UBSDemonSubsystem::HandleUnitDied(UBSCombatComponent* Unit, UBSCombatComponent* Killer)
{
	const ABSCreature* Body = Demon.Get();
	if (!Unit || !Body || Unit != Body->GetCombat() || !FBSNet::RunsWorldRules(GetWorld()))
	{
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: he falls%s%s, %.1f s after his sword was out"), Killer ? TEXT(", struck down by ") : TEXT(""), Killer ? *Killer->GetUnitName() : TEXT(""),
		Phase == EBSDemonPhase::Fighting ? GetPhaseSeconds() : 0.f);
	if (WallWatch.bOn)
	{
		// (A test's watch of the wall and of the camera over a whole fight: its line now, for a test that ends at the kill.)
		UE_LOG(LogBrokenSky, Display, TEXT("Demon: the wall's watch at his fall: %s"), *DescribeWallWatch(WallWatch, WallNetCount));
	}
	SetPhase(EBSDemonPhase::Dying, TEXT("his health is gone"));
	// Who has earned the reward is settled now, and kept (the save holds it): every hero standing alive in the arena
	// at his fall who has not had it, so one who leaves or whose game is saved before the window opens keeps it, and
	// none who dies first or comes after (EvaluateSummon refuses a summoning while he dies) gains it. His client opens
	// the window ChooseAtSeconds after the fall (IsChoiceOpen), when the death has been seen.
	for (FConstPlayerControllerIterator It = GetWorld()->GetPlayerControllerIterator(); It; ++It)
	{
		APawn* Hero = It->Get() ? It->Get()->GetPawn() : nullptr;
		UBSDemonComponent* Part = ComponentOf(Hero, false);
		const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
		if (Part && Part->bInArena && !Part->bRewarded && !Part->bOwed && Combat && !Combat->IsDead() && IsInArena(Hero->GetActorLocation()))
		{
			Part->bOwed = true;
			++Part->Serial;
			Push(Hero);
			if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
			{
				Realm->RequestSave(It->Get(), TEXT("the demon defeated"));
			}
			UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s is owed the demon's reward: his choice's window opens when the death is over"), *IBSHeroPawn::NameOf(Hero));
		}
	}
}

void UBSDemonSubsystem::HandleDamage(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId, bool bKilled)
{
	const ABSCreature* Body = Demon.Get();
	if (!Body || !Source || !Target || Source != Body->GetCombat() || !FBSNet::RunsWorldRules(GetWorld()))
	{
		return;
	}
	FBlow& Blow = Blows.AddDefaulted_GetRef();
	Blow.Skill = SkillId;
	Blow.Amount = Amount;
	Blow.Distance = static_cast<float>(FVector::Dist2D(Body->GetActorLocation(), Target->GetUnitLocation()));
	Blow.Target = Target->GetUnitName();
	Blow.At = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	Blow.Frame = GFrameCounter;
	Blow.bKilled = bKilled;
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: his %s strikes %s for %.0f at %.0f cm from his middle%s"), *SkillId.ToString(), *Blow.Target, Amount, Blow.Distance, bKilled ? TEXT(": he falls") : TEXT(""));
	// (Only after the line: the trim moves every entry, and Blow would name a freed one.)
	if (Blows.Num() > 200)
	{
		Blows.RemoveAt(0);
	}
}

// ---------------------------------------------------------------------------------------------- cheats and tests

void UBSDemonSubsystem::SetHeroState(APawn* Hero, uint8 Stones, bool bRewarded, bool bOwed)
{
	UBSDemonComponent* Part = ComponentOf(Hero, true);
	if (!Part)
	{
		return;
	}
	Part->Stones = Stones & UBSDemonComponent::AllStones;
	Part->bRewarded = bRewarded;
	Part->bOwed = bOwed;
	++Part->Serial;
	Push(Hero);
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: a test set %s: %s"), *IBSHeroPawn::NameOf(Hero), *Describe(Hero));
}

// ---------------------------------------------------------------------------------------------- words

const TCHAR* UBSDemonSubsystem::RefusalWord(EBSDemonRefusal Refusal)
{
	switch (Refusal)
	{
	case EBSDemonRefusal::None: return TEXT("none");
	case EBSDemonRefusal::NoHero: return TEXT("no hero");
	case EBSDemonRefusal::Dead: return TEXT("dead");
	case EBSDemonRefusal::Far: return TEXT("too far");
	case EBSDemonRefusal::Done: return TEXT("pressed already");
	case EBSDemonRefusal::NotReady: return TEXT("not all five stones");
	case EBSDemonRefusal::Rewarded: return TEXT("rewarded already");
	case EBSDemonRefusal::NotThere: return TEXT("not in the arena, or the way back is not open");
	case EBSDemonRefusal::Busy: return TEXT("busy");
	case EBSDemonRefusal::Room: return TEXT("no room");
	case EBSDemonRefusal::NothingOwed: return TEXT("nothing owed");
	}
	return TEXT("?");
}

FString UBSDemonSubsystem::RefusalText(EBSDemonRefusal Refusal)
{
	switch (Refusal)
	{
	case EBSDemonRefusal::Dead: return BSLOC("You cannot do that while dead");
	case EBSDemonRefusal::Far: return BSLOC("You are too far away");
	case EBSDemonRefusal::Room: return BSLOC("There is no room to stand there");
	case EBSDemonRefusal::Busy: return BSLOC("Not now");
	default: return FString();
	}
}

FString UBSDemonSubsystem::OmenText()
{
	return BSLOC("All is ready for the summoning.");
}

const TCHAR* UBSDemonSubsystem::PhaseWord(EBSDemonPhase InPhase)
{
	switch (InPhase)
	{
	case EBSDemonPhase::Absent: return TEXT("absent");
	case EBSDemonPhase::Kneeling: return TEXT("kneeling");
	case EBSDemonPhase::Rising: return TEXT("rising");
	case EBSDemonPhase::Fighting: return TEXT("fighting");
	case EBSDemonPhase::Dying: return TEXT("dying");
	case EBSDemonPhase::Gone: return TEXT("gone");
	}
	return TEXT("?");
}

FString UBSDemonSubsystem::Describe(const APawn* Hero) const
{
	const UBSDemonComponent* Part = FindComponent(Hero);
	const ABSCreature* Body = Demon.Get();
	const UBSCombatComponent* Combat = Body ? Body->GetCombat() : nullptr;
	return FString::Printf(TEXT("stones %d of 5 (mask %d), rewarded %s, owed %s, in the arena %s, tripping %s, arrivals %d, returns %d; the fight: %s for %.1f s, the demon %s"),
		Part ? Part->CountStones() : 0, Part ? Part->Stones : 0, (Part && Part->bRewarded) ? TEXT("yes") : TEXT("no"), (Part && Part->bOwed) ? TEXT("yes") : TEXT("no"),
		(Part && Part->bInArena) ? TEXT("yes") : TEXT("no"), (Part && Part->bTripping) ? TEXT("yes") : TEXT("no"), Part ? Part->Arrivals : 0, Part ? Part->Returns : 0, PhaseWord(Phase),
		GetPhaseSeconds(), Combat ? *FString::Printf(TEXT("%.0f of %.0f health%s"), Combat->GetHealth(), Combat->GetMaxHealth(), Combat->IsDead() ? TEXT(", dead") : TEXT("")) : TEXT("not made"));
}

// ---------------------------------------------------------------------------------------------- the save

void UBSDemonSubsystem::WritePart(const UBSDemonComponent* Part, FJsonObject& Out) const
{
	Out.SetNumberField(TEXT("stones"), Part ? Part->Stones : 0);
	Out.SetBoolField(TEXT("rewarded"), Part && Part->bRewarded);
	Out.SetBoolField(TEXT("owed"), Part && Part->bOwed);
	Out.SetStringField(TEXT("reward"), Part ? Part->LastReward.ToString() : FString());
}

void UBSDemonSubsystem::ReadPart(UBSDemonComponent& Part, const FJsonObject& In)
{
	double Stones = 0.0;
	In.TryGetNumberField(TEXT("stones"), Stones);
	Part.Stones = static_cast<uint8>(FMath::Clamp(FMath::RoundToInt32(Stones), 0, 255)) & UBSDemonComponent::AllStones;
	bool bFlag = false;
	Part.bRewarded = In.TryGetBoolField(TEXT("rewarded"), bFlag) && bFlag;
	bFlag = false;
	Part.bOwed = !Part.bRewarded && In.TryGetBoolField(TEXT("owed"), bFlag) && bFlag;
	FString Reward;
	Part.LastReward = In.TryGetStringField(TEXT("reward"), Reward) ? FName(*Reward) : NAME_None;
	// (Nobody is in the arena after a load: one whose saved place was there is put back at the pentagram, TickHeroes.)
	Part.bInArena = false;
	// A trip under way when the save is read is over: its callback, which looks for this trip's number, moves nobody.
	EndTrip(&Part, TEXT("a save was read"));
	++Part.TripSerial;
	++Part.Serial;
}

void UBSDemonSubsystem::ResetPart(UBSDemonComponent& Part)
{
	Part.Stones = 0;
	Part.bRewarded = false;
	Part.bOwed = false;
	Part.bInArena = false;
	Part.LastReward = NAME_None;
	EndTrip(&Part, TEXT("the save was reset"));
	++Part.TripSerial;
	++Part.Serial;
}

void UBSDemonSubsystem::WriteSave(FJsonObject& Out) const
{
	if (PendingSave.IsValid())
	{
		Out.Values = PendingSave->Values;
		return;
	}
	WritePart(FindComponent(DemonOwnHero(GetWorld())), Out);
}

void UBSDemonSubsystem::ReadSave(const FJsonObject& In, int32 SavedVersion)
{
	APawn* Hero = DemonOwnHero(GetWorld());
	UBSDemonComponent* Part = ComponentOf(Hero, true);
	if (!Part)
	{
		PendingSave = MakeShared<FJsonObject>(In);
		return;
	}
	PendingSave.Reset();
	ReadPart(*Part, In);
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: read from the save: %s"), *Describe(Hero));
}

void UBSDemonSubsystem::ResetSave()
{
	PendingSave.Reset();
	if (UBSDemonComponent* Part = ComponentOf(DemonOwnHero(GetWorld()), true))
	{
		ResetPart(*Part);
	}
}

// ---------------------------------------------------------------------------------------------- each player's hero, on a realm server

bool UBSDemonSubsystem::IsReadyFor(const FBSNetHeroRef& Hero) const
{
	return GetData().IsValid() && Hero.Body != nullptr && UBSCombatSubsystem::GetCombatOf(Hero.Body) != nullptr;
}

bool UBSDemonSubsystem::WriteHero(const FBSNetHeroRef& Hero, FJsonObject& Out) const
{
	const UBSDemonComponent* Part = FindComponent(Hero.Body);
	if (!Part)
	{
		return false;
	}
	WritePart(Part, Out);
	return true;
}

bool UBSDemonSubsystem::ReadHero(const FBSNetHeroRef& Hero, const FJsonObject& In, int32 SavedVersion)
{
	if (SavedVersion != GetSectionVersion())
	{
		return false;
	}
	UBSDemonComponent* Part = ComponentOf(Hero.Body, true);
	if (!Part)
	{
		return false;
	}
	ReadPart(*Part, In);
	Push(Hero.Body);
	UE_LOG(LogBrokenSky, Display, TEXT("Demon: %s as his record has it: %s"), *IBSHeroPawn::NameOf(Hero.Body), *Describe(Hero.Body));
	return true;
}

void UBSDemonSubsystem::StartHero(const FBSNetHeroRef& Hero)
{
	if (UBSDemonComponent* Part = ComponentOf(Hero.Body, true))
	{
		ResetPart(*Part);
		Push(Hero.Body);
	}
}
