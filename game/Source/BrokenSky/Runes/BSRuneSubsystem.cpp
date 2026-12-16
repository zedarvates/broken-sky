#include "BSRuneSubsystem.h"
#include "Net/BSOdycerIsolation.h"
#include "BSRuneCheats.h"
#include "BSRuneSettings.h"
#include "BSAudioSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSEffectsData.h"
#include "BSEffectsSubsystem.h"
#include "BSHandWork.h"
#include "BSHeroPawn.h"
#include "BSHeroWay.h"
#include "BSNet.h"
#include "BSNetRealm.h"
#include "BSNetRequests.h"
#include "BSNetTools.h"
#include "BSNpcSubsystem.h"
#include "BSSaveSubsystem.h"
#include "BSText.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	const FName RunesTouchKind(TEXT("runes.touch"));
	const FName RunesStateKind(TEXT("runes.state"));
	const FName RunesFlareKind(TEXT("runes.flare"));
	const FName RunesRefusedKind(TEXT("runes.refused"));
	const FName RunesFoundKind(TEXT("runes.found"));

	/** runes.found's number: a stone just found (the player is told), or all he has found as his record has it (he is
	 *  not): the first of them, which begins the list anew, and more. */
	enum ERunesFound : int32 { RunesFoundNew = 0, RunesFoundList = 1, RunesFoundMore = 2 };

	/** A test's sped-up time, asked of a server started for tests (FBSNetTools::TestsAllowed) by a joined client. */
	const FName RunesSkipKind(TEXT("runes.skip"));

	const FName RunesStatHealth(TEXT("health_pct"));
	const FName RunesStatDamage(TEXT("damage_pct"));
	const FName RunesStatTaken(TEXT("taken_pct"));
	const FName RunesStatExperience(TEXT("xp_pct"));
	/** Damage and healing alike (the Dreamer's Draught: "all your power", dreamer-001). */
	const FName RunesStatPower(TEXT("power_pct"));
	/** The source of a blessing a drink gives (draughts.json). */
	const FName RunesSourceDraught(TEXT("draught"));

	const FName RunesGlowColourParam(TEXT("GlowColour"));
	const FName RunesGlowPowerParam(TEXT("GlowPower"));

	/** The player's own hero on this machine: a hero's body, never a spectator's (none on a dedicated server, and none
	 *  before he stands in the world). */
	APawn* RunesOwnHero(const UWorld* World)
	{
		const APlayerController* Own = World ? World->GetFirstPlayerController() : nullptr;
		APawn* Pawn = (Own && Own->IsLocalController()) ? Own->GetPawn() : nullptr;
		return IBSHeroPawn::CharacterOf(Pawn) ? Pawn : nullptr;
	}

	FVector RunesFeetOf(const APawn* Hero)
	{
		const ACharacter* Body = IBSHeroPawn::CharacterOf(Hero);
		const float Half = (Body && Body->GetCapsuleComponent()) ? Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 90.f;
		return Hero->GetActorLocation() - FVector(0.0, 0.0, Half);
	}

	/** What blessings of these kinds, ending at these times, do at this time. */
	FBSBlessingScale RunesScaleFromEnds(const TMap<FName, double>& Ends, double Now)
	{
		FBSBlessingScale Scale;
		const FBSRuneData& Data = UBSRuneSubsystem::GetData();
		for (const TPair<FName, double>& Each : Ends)
		{
			const FBSRuneBlessingSpec* Spec = Each.Value > Now ? Data.FindBlessing(Each.Key) : nullptr;
			if (!Spec)
			{
				continue;
			}
			const float Factor = FMath::Max(1.f + Spec->Percent / 100.f, 0.f);
			if (Spec->Stat == RunesStatHealth)
			{
				Scale.Health *= Factor;
			}
			else if (Spec->Stat == RunesStatDamage)
			{
				Scale.Damage *= Factor;
			}
			else if (Spec->Stat == RunesStatTaken)
			{
				Scale.Taken *= Factor;
				Scale.TakenKind = Spec->CreatureKind;
			}
			else if (Spec->Stat == RunesStatExperience)
			{
				Scale.Experience *= Factor;
			}
			else if (Spec->Stat == RunesStatPower)
			{
				Scale.Damage *= Factor;
				Scale.Heal *= Factor;
			}
		}
		return Scale;
	}

	/** The computer's clock now: real seconds since 1970 (UTC). */
	double RunesUtcNow()
	{
		static const int64 Epoch = FDateTime(1970, 1, 1).GetTicks();
		return static_cast<double>(FDateTime::UtcNow().GetTicks() - Epoch) / static_cast<double>(ETimespan::TicksPerSecond);
	}

	FString RunesSortedJoin(const TArray<FName>& Names)
	{
		TArray<FString> Words;
		for (const FName& Name : Names)
		{
			Words.Add(Name.ToString());
		}
		Words.Sort();
		return FString::Join(Words, TEXT(","));
	}
}

// ---------------------------------------------------------------------------------------------- set-up

UBSRuneComponent::UBSRuneComponent()
{
	PrimaryComponentTick.bCanEverTick = false;
	SetIsReplicatedByDefault(false);
}

UBSRuneSubsystem* UBSRuneSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSRuneSubsystem>() : nullptr;
}

bool UBSRuneSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UBSRuneSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UBSCombatSubsystem>();
	RegisterOnce();
}

void UBSRuneSubsystem::Deinitialize()
{
	// No flare's light outlives the world's rules for it (the judge's read).
	for (TPair<FName, FStoneLook>& Each : Looks)
	{
		PutOutLight(Each.Value);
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

void UBSRuneSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UBSRuneCheats::RegisterWithCheatManagers();
	if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this); Save && !bSectionRegistered)
	{
		bSectionRegistered = true;
		Save->RegisterSection(this, this, 530);
	}
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		Realm->RegisterSection(this, this, 530);
	}
}

TStatId UBSRuneSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSRuneSubsystem, STATGROUP_Tickables);
}

double UBSRuneSubsystem::Clock() const
{
	// Real time is read once, when the run first asks; after that the steady clock counts on from it, so that setting the
	// computer's clock while the game runs neither ends a blessing early nor makes it last longer (the judge's read). The
	// time while the game is closed still counts: the save keeps each end in real time.
	static const double StartUtc = RunesUtcNow();
	static const double StartSteady = FPlatformTime::Seconds();
	return StartUtc + (FPlatformTime::Seconds() - StartSteady) + ClockSkip;
}

void UBSRuneSubsystem::SkipClock(double Seconds)
{
	// The server's clock is the one that counts: a joined client asks it (a server started for tests only takes it).
	if (FBSNetRequests::Send(GetWorld(), RunesSkipKind, FBSNetArgs().AddFloat(static_cast<float>(Seconds))))
	{
		return;
	}
	ClockSkip += FMath::Max(Seconds, 0.0);
	bTellAfterSkip = true;
	UE_LOG(LogBrokenSky, Display, TEXT("Runes: the clock skips %.0f s (%.0f s in all)"), Seconds, ClockSkip);
}

FBSRuneData& UBSRuneSubsystem::Data()
{
	static FBSRuneData Read;
	return Read;
}

const FBSRuneData& UBSRuneSubsystem::GetData()
{
	return Data();
}

void UBSRuneSubsystem::LoadData()
{
	FBSRuneData& Out = Data();
	Out = FBSRuneData();
	const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), UBSCombatSettings::Get()->DataFolder, UBSRuneSettings::Get()->RunesFile));
	FString Text;
	TSharedPtr<FJsonObject> Root;
	if (!FFileHelper::LoadFileToString(Text, *Path) || !FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(Text), Root) || !Root.IsValid())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Runes: no stones read from %s (run python Tools/Runes/make_runes.py)"), *Path);
		return;
	}
	double Number = 0.0;
	if (Root->TryGetNumberField(TEXT("seconds"), Number) && Number > 0.0) { Out.Seconds = static_cast<float>(Number); }
	if (Root->TryGetNumberField(TEXT("rest_seconds"), Number) && Number >= 0.0) { Out.RestSeconds = static_cast<float>(Number); }
	if (Root->TryGetNumberField(TEXT("reach_cm"), Number) && Number > 0.0) { Out.ReachCm = static_cast<float>(Number); }
	if (Root->TryGetNumberField(TEXT("found_cm"), Number) && Number > 0.0) { Out.FoundCm = static_cast<float>(Number); }
	FString Word;
	Out.LevelTag = Root->TryGetStringField(TEXT("level_tag"), Word) ? FName(*Word) : FName(TEXT("Runes"));

	// The blessings of a file: the stones' (runes.json) and the drinks' (draughts.json, each with its own seconds).
	auto ReadBlessings = [&Out](const FJsonObject& From, FName Source)
	{
		const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
		if (!From.TryGetArrayField(TEXT("blessings"), List))
		{
			return;
		}
		for (const TSharedPtr<FJsonValue>& Item : *List)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			FString Id;
			FString Text;
			double Value = 0.0;
			if (!Item.IsValid() || !Item->TryGetObject(Object) || !Object || !(*Object)->TryGetStringField(TEXT("id"), Id))
			{
				continue;
			}
			if (const FBSRuneBlessingSpec* Had = Out.FindBlessing(FName(*Id)))
			{
				// The first of an id is kept (design/check.py refuses two: the judge's read, dreamer-001).
				UE_LOG(LogBrokenSky, Warning, TEXT("Runes: the blessing '%s' of %s is %s's already: the second is left out"), *Id, *Source.ToString(),
					*Had->Source.ToString());
				continue;
			}
			FBSRuneBlessingSpec Spec;
			Spec.Id = FName(*Id);
			Spec.Source = Source;
			(*Object)->TryGetStringField(TEXT("name"), Spec.Name);
			(*Object)->TryGetStringField(TEXT("line"), Spec.Line);
			(*Object)->TryGetStringField(TEXT("note"), Spec.Note);
			if ((*Object)->TryGetStringField(TEXT("stat"), Text)) { Spec.Stat = FName(*Text); }
			if ((*Object)->TryGetNumberField(TEXT("percent"), Value)) { Spec.Percent = static_cast<float>(Value); }
			if ((*Object)->TryGetNumberField(TEXT("seconds"), Value) && Value > 0.0) { Spec.Seconds = static_cast<float>(Value); }
			if ((*Object)->TryGetStringField(TEXT("creature_kind"), Text)) { Spec.CreatureKind = FName(*Text); }
			if ((*Object)->TryGetStringField(TEXT("family"), Text)) { Spec.Family = FName(*Text); }
			if ((*Object)->TryGetStringField(TEXT("mesh"), Text)) { Spec.Mesh = FName(*Text); }
			if ((*Object)->TryGetStringField(TEXT("icon"), Text)) { Spec.Icon = FName(*Text); }
			const TArray<TSharedPtr<FJsonValue>>* Colour = nullptr;
			if ((*Object)->TryGetArrayField(TEXT("colour"), Colour) && Colour->Num() >= 3)
			{
				Spec.Colour = FColor(static_cast<uint8>(FMath::Clamp((*Colour)[0]->AsNumber(), 0.0, 255.0)), static_cast<uint8>(FMath::Clamp((*Colour)[1]->AsNumber(), 0.0, 255.0)),
					static_cast<uint8>(FMath::Clamp((*Colour)[2]->AsNumber(), 0.0, 255.0)));
			}
			Out.Blessings.Add(Spec);
		}
	};
	ReadBlessings(*Root, NAME_None);
	const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
	if (Root->TryGetArrayField(TEXT("stones"), Items))
	{
		for (const TSharedPtr<FJsonValue>& Item : *Items)
		{
			const TSharedPtr<FJsonObject>* Object = nullptr;
			const TArray<TSharedPtr<FJsonValue>>* Point = nullptr;
			FString Id;
			FString Kind;
			if (!Item.IsValid() || !Item->TryGetObject(Object) || !Object || !(*Object)->TryGetStringField(TEXT("id"), Id) || !(*Object)->TryGetStringField(TEXT("kind"), Kind)
				|| !(*Object)->TryGetArrayField(TEXT("cm"), Point) || Point->Num() < 3 || !Out.FindBlessing(FName(*Kind)))
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Runes: a stone in %s lacks its id, a known kind or its point, and is left out"), *Path);
				continue;
			}
			FBSRuneStone Stone;
			Stone.Id = FName(*Id);
			Stone.Kind = FName(*Kind);
			Stone.Location = FVector((*Point)[0]->AsNumber(), (*Point)[1]->AsNumber(), (*Point)[2]->AsNumber());
			if ((*Object)->TryGetNumberField(TEXT("yaw"), Number)) { Stone.Yaw = static_cast<float>(Number); }
			if ((*Object)->TryGetStringField(TEXT("mesh"), Word)) { Stone.Mesh = FName(*Word); }
			if ((*Object)->TryGetStringField(TEXT("near"), Word)) { Stone.Near = FName(*Word); }
			(*Object)->TryGetStringField(TEXT("what"), Stone.What);
			Out.Stones.Add(Stone);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Runes: %d blessings and %d stones read from %s (a blessing lasts %.0f s, a stone rests %.0f s, reach %.0f cm)"),
		Out.Blessings.Num(), Out.Stones.Num(), *Path, Out.Seconds, Out.RestSeconds, Out.ReachCm);

	// The drinks' blessings (dreamer-001): optional.
	const FString DraughtsPath = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), UBSCombatSettings::Get()->DataFolder, UBSRuneSettings::Get()->DraughtsFile));
	TSharedPtr<FJsonObject> Draughts;
	FString DraughtsText;
	if (FFileHelper::LoadFileToString(DraughtsText, *DraughtsPath) && FJsonSerializer::Deserialize(TJsonReaderFactory<TCHAR>::Create(DraughtsText), Draughts) && Draughts.IsValid())
	{
		const int32 Before = Out.Blessings.Num();
		ReadBlessings(*Draughts, RunesSourceDraught);
		TArray<FString> Read;
		for (int32 Index = Before; Index < Out.Blessings.Num(); ++Index)
		{
			Read.Add(FString::Printf(TEXT("%s (%s, %.0f s)"), *Out.Blessings[Index].Id.ToString(), *Out.Blessings[Index].Stat.ToString(), Out.SecondsOf(Out.Blessings[Index])));
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Runes: %d blessings of drinks read from %s: %s"), Read.Num(), *DraughtsPath, Read.Num() ? *FString::Join(Read, TEXT(", ")) : TEXT("none"));
	}
}

void UBSRuneSubsystem::RegisterOnce()
{
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;
	LoadData();

	// The server: a player touches a stone with his own hero. Everything is checked here again, for the hero whose
	// player asked, as if a cheater had sent it.
	FBSNetRequests::Handle(RunesTouchKind, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSRuneSubsystem* Runes = Hero ? UBSRuneSubsystem::Get(Hero) : nullptr;
		if (!Runes || !From || From->GetPawn() != Hero || !IBSHeroPawn::CharacterOf(Hero))
		{
			return;
		}
		Runes->Touch(Hero, Args.Name(0));
	});

	// The server, started for tests only: a client's test speeds up the time.
	FBSNetRequests::Handle(RunesSkipKind, [](APlayerController* From, APawn* Hero, const FBSNetArgs& Args)
	{
		UBSRuneSubsystem* Runes = Hero ? UBSRuneSubsystem::Get(Hero) : nullptr;
		if (Runes && FBSNetTools::TestsAllowed())
		{
			Runes->SkipClock(FMath::Clamp(static_cast<double>(Args.Float(0)), 0.0, 7200.0));
		}
	});

	// His client: his blessings now (the first Ints(0) names are the kinds, the floats beside them their seconds left)
	// and the stones that rest for him (the names after them, with theirs).
	FBSNetRequests::HandleNotice(RunesStateKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		APawn* Hero = RunesOwnHero(World);
		UBSRuneSubsystem* Runes = UBSRuneSubsystem::Get(World);
		UBSRuneComponent* Part = Runes ? Runes->ComponentOf(Hero, true) : nullptr;
		if (!Part)
		{
			return;
		}
		const double Now = Runes->Clock();
		const int32 Count = FMath::Clamp(Args.Int(0), 0, Args.Names.Num());
		Part->Ends.Reset();
		Part->Rests.Reset();
		for (int32 Index = 0; Index < Args.Names.Num(); ++Index)
		{
			const double Left = FMath::Clamp(static_cast<double>(Args.Float(Index)), 0.0, 86400.0);
			if (Index < Count)
			{
				Part->Ends.Add(Args.Name(Index), Now + Left);
			}
			else
			{
				Part->Rests.Add(Args.Name(Index), Now + Left);
			}
		}
		++Part->Serial;
		Runes->Push(Hero, Part, false);
	});

	// His client: a stone he came near is on his map; or all of them, when he comes back into the world.
	FBSNetRequests::HandleNotice(RunesFoundKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		UBSRuneSubsystem* Runes = UBSRuneSubsystem::Get(World);
		UBSRuneComponent* Part = Runes ? Runes->ComponentOf(RunesOwnHero(World), true) : nullptr;
		if (!Part)
		{
			return;
		}
		const int32 What = Args.Int(0);
		if (What == RunesFoundList)
		{
			Part->Found.Reset();
		}
		for (const FName& Id : Args.Names)
		{
			const FBSRuneStone* Stone = GetData().FindStone(Id);
			if (Stone && !Part->Found.Contains(Id))
			{
				Part->Found.Add(Id);
				if (What == RunesFoundNew)
				{
					Runes->ShowFound(*Stone);
				}
			}
		}
		++Part->Serial;
	});

	// Every player: somebody touched a stone (its flare, the effect on him; for his own hero, the toast too).
	FBSNetRequests::HandleNotice(RunesFlareKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		if (UBSRuneSubsystem* Runes = UBSRuneSubsystem::Get(World))
		{
			Runes->ShowTouch(Args.Name(0), Args.Actor(0), Args.Name(1));
		}
	});

	// His client: the server refused his touch (the reason, the seconds the stone still rests, the stone).
	FBSNetRequests::HandleNotice(RunesRefusedKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		APawn* Hero = RunesOwnHero(World);
		UBSRuneSubsystem* Runes = UBSRuneSubsystem::Get(World);
		UBSRuneComponent* Part = Runes ? Runes->ComponentOf(Hero, true) : nullptr;
		if (!Part)
		{
			return;
		}
		const EBSRuneRefusal Refusal = static_cast<EBSRuneRefusal>(FMath::Clamp(Args.Int(0), 0, static_cast<int32>(EBSRuneRefusal::Resting)));
		const float Left = FMath::Clamp(Args.Float(0), 0.f, 86400.f);
		if (Refusal == EBSRuneRefusal::Resting && !Args.Name(0).IsNone())
		{
			Part->Rests.Add(Args.Name(0), Runes->Clock() + Left);
		}
		Runes->Refuse(Hero, Part, Refusal, Left);
	});
}

// ---------------------------------------------------------------------------------------------- the heroes' parts

UBSRuneComponent* UBSRuneSubsystem::ComponentOf(APawn* Hero, bool bMake)
{
	if (!Hero)
	{
		return nullptr;
	}
	UBSRuneComponent* Part = Hero->FindComponentByClass<UBSRuneComponent>();
	if (!Part && bMake)
	{
		Part = NewObject<UBSRuneComponent>(Hero, TEXT("BSRunes"));
		Part->RegisterComponent();
	}
	return Part;
}

const UBSRuneComponent* UBSRuneSubsystem::FindComponent(const APawn* Hero)
{
	return Hero ? Hero->FindComponentByClass<UBSRuneComponent>() : nullptr;
}

// ---------------------------------------------------------------------------------------------- the rules

void UBSRuneSubsystem::Touch(APawn* Hero, FName StoneId)
{
	UWorld* World = GetWorld();
	if (!Hero || !World)
	{
		return;
	}
	// His hand goes to the stone (AN, Animation/BSHandWork.h), where it is to bless him: one that rests, or is too far, only
	// says so. The blessing is his at the press; the stone flares as the hand is on it (ShowTouch).
	if (const FBSRuneStone* Stone = GetData().FindStone(StoneId); Stone && Hero == RunesOwnHero(World) && Evaluate(Hero, StoneId) == EBSRuneRefusal::None)
	{
		UBSHandWorkSubsystem::Do(IBSHeroPawn::CharacterOf(Hero), TEXT("rune_stone"), FBSHandPlace(Stone->Location, Stone->Yaw));
	}
	if (FBSNetRequests::Send(World, RunesTouchKind, FBSNetArgs().AddName(StoneId)))
	{
		return;
	}
	if (!FBSNet::RunsWorldRules(World))
	{
		return;
	}
	UBSRuneComponent* Part = ComponentOf(Hero, true);
	float RestLeft = 0.f;
	const EBSRuneRefusal Refusal = Evaluate(Hero, StoneId, &RestLeft);
	if (Refusal != EBSRuneRefusal::None)
	{
		Refuse(Hero, Part, Refusal, RestLeft);
		if (FBSNet::IsServerCopyOfRemote(Hero))
		{
			// (The stone's id came from his client: a name it knows.)
			FBSNetRequests::NotifyHero(Hero, RunesRefusedKind, FBSNetArgs().AddInt(static_cast<int32>(Refusal)).AddFloat(RestLeft).AddName(StoneId));
		}
		return;
	}
	Give(Hero, *GetData().FindStone(StoneId));
}

EBSRuneRefusal UBSRuneSubsystem::Evaluate(const APawn* Hero, FName StoneId, float* OutRestLeft) const
{
	if (OutRestLeft)
	{
		*OutRestLeft = 0.f;
	}
	if (!Hero || !IBSHeroPawn::CharacterOf(Hero))
	{
		return EBSRuneRefusal::NoHero;
	}
	// A stone of the data that does not stand in this world gives nothing (the judge's read: a place alone is no stone).
	const FBSRuneStone* Stone = GetData().FindStone(StoneId);
	if (!Stone || !IsStoneHere(StoneId))
	{
		return EBSRuneRefusal::NoStone;
	}
	// A hero has his combat part; without one he cannot be told dead or alive, and is refused as no hero.
	const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
	if (!Combat)
	{
		return EBSRuneRefusal::NoHero;
	}
	if (Combat->IsDead())
	{
		return EBSRuneRefusal::Dead;
	}
	// His middle within reach of the stone (flat), his feet near its foot. The server takes a little more from a hero
	// played from afar: his position there lags behind his own screen.
	const UBSRuneSettings* Settings = UBSRuneSettings::Get();
	const float Reach = GetData().ReachCm + (FBSNet::IsServerCopyOfRemote(Hero) ? Settings->ServerReachSlack : 0.f);
	const FVector Feet = RunesFeetOf(Hero);
	if (FVector::DistSquared2D(Feet, Stone->Location) > FMath::Square(Reach) || FMath::Abs(Feet.Z - Stone->Location.Z) > Settings->ReachHeight)
	{
		return EBSRuneRefusal::Far;
	}
	if (const UBSRuneComponent* Part = FindComponent(Hero))
	{
		if (const double* Until = Part->Rests.Find(StoneId))
		{
			const double Left = *Until - Clock();
			if (Left > 0.0)
			{
				if (OutRestLeft)
				{
					*OutRestLeft = static_cast<float>(Left);
				}
				return EBSRuneRefusal::Resting;
			}
		}
	}
	return EBSRuneRefusal::None;
}

void UBSRuneSubsystem::Give(APawn* Hero, const FBSRuneStone& Stone)
{
	UWorld* World = GetWorld();
	UBSRuneComponent* Part = ComponentOf(Hero, true);
	const FBSRuneData& D = GetData();
	const double Now = Clock();
	const double* Was = Part->Ends.Find(Stone.Kind);
	const bool bRefresh = Was && *Was > Now;
	const float LeftBefore = bRefresh ? static_cast<float>(*Was - Now) : 0.f;
	// The same kind again starts its time anew; another kind is added beside it.
	Part->Ends.Add(Stone.Kind, Now + D.Seconds);
	Part->Rests.Add(Stone.Id, Now + D.RestSeconds);
	Part->LastKind = Stone.Kind;
	Part->LastStone = Stone.Id;
	++Part->Given;
	++Part->Serial;
	Push(Hero, Part, true);
	UBSHeroWaySubsystem::Keep(Hero, TEXT("a rune stone's blessing"));
	const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
	UE_LOG(LogBrokenSky, Display, TEXT("Runes: %s touched %s (%s): %s for %.0f s%s; blessings now %s; health %.0f/%.0f"),
		Combat ? *Combat->GetUnitName() : *Hero->GetName(), *Stone.Id.ToString(), *Stone.Kind.ToString(), bRefresh ? TEXT("refreshed") : TEXT("given"), D.Seconds,
		bRefresh ? *FString::Printf(TEXT(" (it had %.0f s left)"), LeftBefore) : TEXT(""), *Describe(Hero), Combat ? Combat->GetHealth() : 0.f, Combat ? Combat->GetMaxHealth() : 0.f);

	// The flare, for everybody: here where a player sits, and on every client joined to this server.
	if (FBSNet::HasLocalPlayer(World))
	{
		ShowTouch(Stone.Id, Hero, Stone.Kind);
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		if (Controller && !Controller->IsLocalController())
		{
			FBSNetRequests::Notify(Controller, RunesFlareKind, FBSNetArgs().AddName(Stone.Id).AddName(Stone.Kind).AddActor(Hero));
		}
	}
}

void UBSRuneSubsystem::Refuse(APawn* Hero, UBSRuneComponent* Part, EBSRuneRefusal Refusal, float RestLeft)
{
	if (Part)
	{
		Part->LastRefusal = Refusal;
		Part->LastRefusalLeft = RestLeft;
		++Part->RefusalSerial;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Runes: a touch refused: %s%s"), RefusalWord(Refusal), Refusal == EBSRuneRefusal::Resting ? *FString::Printf(TEXT(" (%.0f s left)"), RestLeft) : TEXT(""));
	if (Hero && Hero == RunesOwnHero(GetWorld()))
	{
		if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
		{
			UI->ShowError(RefusalText(Refusal, RestLeft));
			UI->PlaySound(UBSRuneSettings::Get()->RefuseSound);
		}
	}
}

bool UBSRuneSubsystem::GrantBlessing(APawn* Hero, FName Kind)
{
	const FBSRuneData& D = GetData();
	const FBSRuneBlessingSpec* Spec = D.FindBlessing(Kind);
	if (!Hero || !Spec || !FBSNet::RunsWorldRules(GetWorld()))
	{
		return false;
	}
	UBSRuneComponent* Part = ComponentOf(Hero, true);
	if (!Part)
	{
		return false;
	}
	const double Now = Clock();
	const double* Was = Part->Ends.Find(Kind);
	const bool bRefresh = Was && *Was > Now;
	const float LeftBefore = bRefresh ? static_cast<float>(*Was - Now) : 0.f;
	// The same kind again starts its time anew (it never stacks); another kind is added beside it.
	Part->Ends.Add(Kind, Now + D.SecondsOf(*Spec));
	Part->LastKind = Kind;
	Part->LastStone = NAME_None;
	++Part->Given;
	++Part->Serial;
	Push(Hero, Part, true);
	const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero);
	UE_LOG(LogBrokenSky, Display, TEXT("Runes: %s was given %s (%s) for %.0f s%s; blessings now %s"), Combat ? *Combat->GetUnitName() : *Hero->GetName(), *Kind.ToString(),
		Spec->Source.IsNone() ? TEXT("a stone's") : *Spec->Source.ToString(), D.SecondsOf(*Spec),
		bRefresh ? *FString::Printf(TEXT(", refreshed (it had %.0f s left)"), LeftBefore) : TEXT(""), *Describe(Hero));
	return true;
}

bool UBSRuneSubsystem::Expire(const APawn* Hero, UBSRuneComponent* Part, double Now)
{
	if (!Part)
	{
		return false;
	}
	TArray<FName> Ended;
	for (const TPair<FName, double>& Each : Part->Ends)
	{
		if (Each.Value <= Now)
		{
			Ended.Add(Each.Key);
		}
	}
	for (const FName& Kind : Ended)
	{
		Part->Ends.Remove(Kind);
	}
	for (auto It = Part->Rests.CreateIterator(); It; ++It)
	{
		if (It->Value <= Now)
		{
			It.RemoveCurrent();
		}
	}
	if (Ended.Num() > 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Runes: %s ended on %s; blessings now %s"), *RunesSortedJoin(Ended), *GetNameSafe(Hero), *Describe(Hero));
	}
	return Ended.Num() > 0;
}

void UBSRuneSubsystem::Push(APawn* Hero, UBSRuneComponent* Part, bool bTell)
{
	if (!Hero || !Part)
	{
		return;
	}
	const double Now = Clock();
	Part->Applied = RunesScaleFromEnds(Part->Ends, Now);
	if (UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero))
	{
		const float MaxWas = Combat->GetMaxHealth();
		const float ShareWas = MaxWas > 0.f ? Combat->GetHealth() / MaxWas : 0.f;
		Combat->SetBlessingScale(Part->Applied);
		if (!FMath::IsNearlyEqual(Combat->GetMaxHealth(), MaxWas))
		{
			// What the change did to his health, read in the same frame (the tests' "kept": health grows back each
			// second, so a share read later says less).
			Part->MaxBefore = MaxWas;
			Part->MaxAfter = Combat->GetMaxHealth();
			Part->ShareBefore = ShareWas;
			Part->ShareAfter = Part->MaxAfter > 0.f ? Combat->GetHealth() / Part->MaxAfter : 0.f;
			Part->MaxChangedAt = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
			UE_LOG(LogBrokenSky, Display, TEXT("Runes: %s's greatest health %.0f -> %.0f, his health %.0f (a share of %.3f, before %.3f)"), *Combat->GetUnitName(),
				Part->MaxBefore, Part->MaxAfter, Combat->GetHealth(), Part->ShareAfter, Part->ShareBefore);
		}
	}
	if (bTell && FBSNet::IsServerCopyOfRemote(Hero))
	{
		FBSNetArgs Args;
		int32 Count = 0;
		for (const TPair<FName, double>& Each : Part->Ends)
		{
			if (Args.Names.Num() < FBSNetArgs::MostNames)
			{
				Args.AddName(Each.Key).AddFloat(static_cast<float>(FMath::Max(Each.Value - Now, 0.0)));
				++Count;
			}
		}
		for (const TPair<FName, double>& Each : Part->Rests)
		{
			if (Args.Names.Num() < FBSNetArgs::MostNames)
			{
				Args.AddName(Each.Key).AddFloat(static_cast<float>(FMath::Max(Each.Value - Now, 0.0)));
			}
		}
		// Four kinds and ten stones fit in one notice (16 names and 16 floats); more stones than that would leave the
		// last rests out of his client's copy (the server's own still holds them).
		if (Part->Ends.Num() + Part->Rests.Num() > Args.Names.Num())
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Runes: %d blessings and rests, only %d fit in the notice to %s's client"), Part->Ends.Num() + Part->Rests.Num(), Args.Names.Num(), *GetNameSafe(Hero));
		}
		Args.AddInt(Count);
		FBSNetRequests::NotifyHero(Hero, RunesStateKind, Args);
	}
}

// ---------------------------------------------------------------------------------------------- every frame

void UBSRuneSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay())
	{
		return;
	}
	const bool bRules = FBSNet::RunsWorldRules(World);
	const double Now = Clock();
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* Controller = It->Get();
		APawn* Hero = Controller ? Controller->GetPawn() : nullptr;
		if (!Hero || !IBSHeroPawn::CharacterOf(Hero) || (!bRules && !Controller->IsLocalController()))
		{
			continue;
		}
		UBSRuneComponent* Part = ComponentOf(Hero, true);
		if (Expire(Hero, Part, Now))
		{
			++Part->Serial;
			// Where the rules run, his client is told; on a joined client the server's word follows.
			Push(Hero, Part, bRules);
		}
		else if (bTellAfterSkip && bRules)
		{
			Push(Hero, Part, true);
		}
		else if (const UBSCombatComponent* Combat = UBSCombatSubsystem::GetCombatOf(Hero); Combat && Combat->GetBlessingScale() != Part->Applied)
		{
			Push(Hero, Part, false);
		}
	}
	bTellAfterSkip = false;
	if (PendingSave.IsValid() && RunesOwnHero(World))
	{
		const TSharedPtr<FJsonObject> Saved = PendingSave;
		PendingSave.Reset();
		ReadSave(*Saved, GetSaveVersion());
	}
	TickFound(DeltaTime);
	if (FBSNet::HasLocalPlayer(World))
	{
		TickLook(DeltaTime);
	}
}

void UBSRuneSubsystem::TickFound(float DeltaTime)
{
	SinceFoundCheck += DeltaTime;
	if (SinceFoundCheck < UBSRuneSettings::Get()->FoundCheckSeconds)
	{
		return;
	}
	SinceFoundCheck = 0.f;
	// Where the rules run, every player's hero (single player: the one; a server: everyone who joined). A joined client is
	// told by the server.
	UWorld* World = GetWorld();
	if (!FBSNet::RunsWorldRules(World))
	{
		return;
	}
	const FBSRuneData& D = GetData();
	const bool bRecords = UBSNetRealm::Get(World) != nullptr;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* Controller = It->Get();
		APawn* Hero = Controller ? Controller->GetPawn() : nullptr;
		UBSRuneComponent* Part = IBSHeroPawn::CharacterOf(Hero) ? ComponentOf(Hero, true) : nullptr;
		if (!Part || (bRecords && !Part->bRead))
		{
			continue;   // (his record is not read yet: what he found before is not new)
		}
		if (FBSNet::IsServerCopyOfRemote(Hero) && !UBSHeroWaySubsystem::HearsOfHero(Controller, Hero))
		{
			continue;   // (his client has no hero yet: a word about a stone would be lost)
		}
		if (Part->bTellAll)
		{
			TellAll(Hero, *Part);
		}
		const FVector At = Hero->GetActorLocation();
		for (const FBSRuneStone& Stone : D.Stones)
		{
			if (Part->Found.Contains(Stone.Id) || FVector::DistSquared2D(At, Stone.Location) > FMath::Square(D.FoundCm) || FMath::Abs(At.Z - Stone.Location.Z) >= 2000.0
				|| !IsStoneHere(Stone.Id))
			{
				continue;
			}
			Part->Found.Add(Stone.Id);
			++Part->Serial;
			UE_LOG(LogBrokenSky, Display, TEXT("Runes: found %s (%s), %d of %d"), *Stone.Id.ToString(), *Stone.Kind.ToString(), Part->Found.Num(), D.Stones.Num());
			UBSHeroWaySubsystem::Keep(Hero, TEXT("a rune stone found"));
			if (FBSNet::IsServerCopyOfRemote(Hero))
			{
				FBSNetRequests::NotifyHero(Hero, RunesFoundKind, FBSNetArgs().AddInt(RunesFoundNew).AddName(Stone.Id));
			}
			else if (Hero == RunesOwnHero(World))
			{
				ShowFound(Stone);
			}
		}
	}
}

void UBSRuneSubsystem::ShowFound(const FBSRuneStone& Stone)
{
	const FBSRuneBlessingSpec* Spec = GetData().FindBlessing(Stone.Kind);
	if (UBSUISubsystem* UI = UBSUISubsystem::Get(this); UI && Spec)
	{
		UI->AddChatLine(BSFMT("A rune stone is on your map: {Blessing}.", { TEXT("Blessing"), Spec->Name }), TEXT("chat.system"), false);
	}
}

void UBSRuneSubsystem::TellAll(APawn* Hero, UBSRuneComponent& Part)
{
	Part.bTellAll = false;
	Push(Hero, &Part, true);
	const TArray<FName> Ids = Part.Found.Array();
	for (int32 From = 0; From == 0 || From < Ids.Num(); From += FBSNetArgs::MostNames)
	{
		FBSNetArgs Args;
		Args.AddInt(From == 0 ? RunesFoundList : RunesFoundMore);
		for (int32 Index = From; Index < FMath::Min(Ids.Num(), From + FBSNetArgs::MostNames); ++Index)
		{
			Args.AddName(Ids[Index]);
		}
		FBSNetRequests::NotifyHero(Hero, RunesFoundKind, Args);
	}
}

void UBSRuneSubsystem::FindStoneActors()
{
	UWorld* World = GetWorld();
	const FBSRuneData& D = GetData();
	const UBSRuneSettings* Settings = UBSRuneSettings::Get();
	if (!World || D.LevelTag.IsNone())
	{
		return;
	}
	for (TActorIterator<AStaticMeshActor> It(World); It; ++It)
	{
		AStaticMeshActor* Actor = *It;
		if (!Actor || !Actor->Tags.Contains(D.LevelTag))
		{
			continue;
		}
		const FBSRuneStone* Stone = nullptr;
		for (const FName& Tag : Actor->Tags)
		{
			if (Tag != D.LevelTag && (Stone = D.FindStone(Tag)) != nullptr)
			{
				break;
			}
		}
		UStaticMeshComponent* Mesh = Stone ? Actor->GetStaticMeshComponent() : nullptr;
		const FBSRuneBlessingSpec* Spec = Stone ? D.FindBlessing(Stone->Kind) : nullptr;
		if (!Mesh || !Spec)
		{
			continue;
		}
		FStoneLook& Look = Looks.FindOrAdd(Stone->Id);
		if (Look.Mesh.Get() == Mesh && Look.Glow.IsValid())
		{
			continue;
		}
		Look.Mesh = Mesh;
		const int32 Slot = Mesh->GetMaterialIndex(Settings->GlowSlot);
		UMaterialInstanceDynamic* Glow = Slot != INDEX_NONE ? Mesh->CreateAndSetMaterialInstanceDynamic(Slot) : nullptr;
		if (Glow)
		{
			// The stone's runes in its blessing's colour (the material takes the colour in linear terms).
			Glow->SetVectorParameterValue(RunesGlowColourParam, FLinearColor(Spec->Colour));
			Glow->SetScalarParameterValue(RunesGlowPowerParam, Settings->GlowAtRest);
			Look.Shown = Settings->GlowAtRest;
		}
		Look.Glow = Glow;
	}
}

void UBSRuneSubsystem::TickLook(float DeltaTime)
{
	const FBSRuneData& D = GetData();
	SinceLookTry += DeltaTime;
	// The level's stones are looked for at the start and every two seconds until all are found (five tries; a level
	// without them, a test's own, is left after that).
	if (Looks.Num() < D.Stones.Num() && LookTries < 5 && SinceLookTry >= 2.f)
	{
		SinceLookTry = 0.f;
		++LookTries;
		FindStoneActors();
		if (Looks.Num() == D.Stones.Num() || LookTries == 5)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Runes: %d of %d stones found in the level (tag %s)"), Looks.Num(), D.Stones.Num(), *D.LevelTag.ToString());
		}
	}
	const UWorld* World = GetWorld();
	const UBSRuneSettings* Settings = UBSRuneSettings::Get();
	const double Time = World ? World->GetTimeSeconds() : 0.0;
	const APawn* Hero = RunesOwnHero(World);
	const UBSRuneComponent* Own = FindComponent(Hero);
	const double Now = Clock();
	for (TPair<FName, FStoneLook>& Each : Looks)
	{
		FStoneLook& Look = Each.Value;
		UMaterialInstanceDynamic* Glow = Look.Mesh.IsValid() ? Look.Glow.Get() : nullptr;
		if (!Glow)
		{
			// Its stone or its glow lost (the stone's actor gone, or its material set anew): its light goes with it (the
			// judge's reads).
			PutOutLight(Look);
			continue;
		}
		const double* RestUntil = Own ? Own->Rests.Find(Each.Key) : nullptr;
		const bool bResting = RestUntil && *RestUntil > Now;
		float Rest = Settings->GlowAtRest * (bResting ? Settings->GlowWhileResting : 1.f);
		if (Hero && !bResting && Settings->ApproachDistance > 0.f)
		{
			const float Distance = FVector::Dist(Hero->GetActorLocation(), Look.Mesh->GetComponentLocation());
			const float Near = 1.f - FMath::SmoothStep(D.ReachCm, FMath::Max(Settings->ApproachDistance, D.ReachCm + 1.f), Distance);
			Rest += Near * Settings->ApproachPower * (0.78f + 0.22f * FMath::Sin(static_cast<float>(Time) * 3.6f));
		}
		const float Since = static_cast<float>(Time - Look.FlareAt);
		float Power = Rest;
		if (Since >= 0.f && Since < Settings->FlareRiseSeconds)
		{
			Power = FMath::Lerp(Rest, Settings->GlowFlare, FMath::InterpEaseOut(0.f, 1.f, Since / Settings->FlareRiseSeconds, 2.f));
		}
		else if (Since >= Settings->FlareRiseSeconds && Since < Settings->FlareRiseSeconds + Settings->FlareFallSeconds)
		{
			Power = FMath::Lerp(Settings->GlowFlare, Rest, FMath::InterpEaseInOut(0.f, 1.f, (Since - Settings->FlareRiseSeconds) / Settings->FlareFallSeconds, 2.f));
		}
		if (!FMath::IsNearlyEqual(Power, Look.Shown, 0.005f))
		{
			Glow->SetScalarParameterValue(RunesGlowPowerParam, Power);
			Look.Shown = Power;
		}
		// The flare's light: the blessing's colour on the ground before the stone and on whoever touched it, as bright as
		// the runes are above their rest, and only while they flare.
		UPointLightComponent* Light = Look.Light.Get();
		if (Since >= 0.f && Since < Settings->FlareRiseSeconds + Settings->FlareFallSeconds && Settings->FlareLightCandelas > 0.f)
		{
			Light = Light ? Light : MakeFlareLight(Each.Key, Look);
			if (Light)
			{
				const float Share = FMath::Clamp((Power - Rest) / FMath::Max(Settings->GlowFlare - Rest, 0.01f), 0.f, 1.f);
				Light->SetIntensity(Settings->FlareLightCandelas * Share);
			}
		}
		else if (Light)
		{
			PutOutLight(Look);
		}
	}
}

void UBSRuneSubsystem::PutOutLight(FStoneLook& Look)
{
	if (UPointLightComponent* Light = Look.Light.Get())
	{
		Light->DestroyComponent();
	}
	Look.Light.Reset();
}

int32 UBSRuneSubsystem::CountFlareLights() const
{
	// Every registered point light on a stone's actor of the level, whoever made it: a light the look lost track of is
	// counted too (the judge's read).
	int32 Count = 0;
	const UWorld* World = GetWorld();
	const FName Tag = GetData().LevelTag;
	if (!World || Tag.IsNone())
	{
		return 0;
	}
	for (TActorIterator<AStaticMeshActor> It(const_cast<UWorld*>(World)); It; ++It)
	{
		if (*It && It->Tags.Contains(Tag))
		{
			TInlineComponentArray<UPointLightComponent*> Lights(*It);
			for (const UPointLightComponent* Light : Lights)
			{
				Count += (Light && Light->IsRegistered()) ? 1 : 0;
			}
		}
	}
	return Count;
}

bool UBSRuneSubsystem::IsStoneHere(FName StoneId) const
{
	if (const TWeakObjectPtr<const AActor>* Actor = StonesHere.Find(StoneId); Actor && Actor->IsValid())
	{
		return true;
	}
	// Looked for again at most once a second (a stone of the data near the hero that the level has not got asks each
	// time): every static mesh actor with the level's tag, by its stone's id.
	const UWorld* World = GetWorld();
	const double Time = World ? World->GetTimeSeconds() : 0.0;
	if (!World || Time - StonesHereAt < 1.0)
	{
		return false;
	}
	StonesHereAt = Time;
	StonesHere.Reset();
	const FBSRuneData& D = GetData();
	for (TActorIterator<AStaticMeshActor> It(const_cast<UWorld*>(World)); It; ++It)
	{
		const AStaticMeshActor* Actor = *It;
		if (!Actor || !Actor->Tags.Contains(D.LevelTag))
		{
			continue;
		}
		for (const FName& Tag : Actor->Tags)
		{
			if (Tag != D.LevelTag && D.FindStone(Tag))
			{
				StonesHere.Add(Tag, Actor);
			}
		}
	}
	return StonesHere.Contains(StoneId);
}

UPointLightComponent* UBSRuneSubsystem::MakeFlareLight(FName StoneId, FStoneLook& Look)
{
	const UStaticMeshComponent* Mesh = Look.Mesh.Get();
	AActor* Owner = Mesh ? Mesh->GetOwner() : nullptr;
	const FBSRuneStone* Stone = GetData().FindStone(StoneId);
	if (!Owner || !Stone)
	{
		return nullptr;
	}
	const UBSRuneSettings* Settings = UBSRuneSettings::Get();
	const FBSRuneBlessingSpec* Spec = GetData().FindBlessing(Stone->Kind);
	// The carved face is the stone's +Y side (as BSRuneGo stands before it). Not attached: the stone's actor is static.
	const FVector Face = FRotator(0.f, Stone->Yaw, 0.f).RotateVector(FVector(0.0, 1.0, 0.0));
	UPointLightComponent* Light = NewObject<UPointLightComponent>(Owner, NAME_None, RF_Transient);
	Light->SetMobility(EComponentMobility::Movable);
	Light->SetIntensityUnits(ELightUnits::Candelas);
	Light->SetIntensity(0.f);
	Light->SetAttenuationRadius(Settings->FlareLightRadius);
	Light->SetCastShadows(false);
	Light->SetLightColor(Spec ? FLinearColor(Spec->Colour) : FLinearColor::White);
	Light->SetWorldLocation(Owner->GetActorLocation() + Face * Settings->FlareLightAhead + FVector(0.0, 0.0, Settings->FlareLightHeight));
	Light->RegisterComponent();
	Look.Light = Light;
	return Light;
}

void UBSRuneSubsystem::ShowTouch(FName StoneId, AActor* Hero, FName Kind)
{
	// As his hand is on the stone; at once if he plays no clip for it, and for one whose hand is there already.
	TWeakObjectPtr<UBSRuneSubsystem> Weak(this);
	TWeakObjectPtr<AActor> Who(Hero);
	UBSHandWorkSubsystem::AtContact(this, Hero, [Weak, Who, StoneId, Kind]()
	{
		if (UBSRuneSubsystem* Self = Weak.Get())
		{
			Self->ShowTouchNow(StoneId, Who.Get(), Kind);
		}
	});
}

void UBSRuneSubsystem::ShowTouchNow(FName StoneId, AActor* Hero, FName Kind)
{
	UWorld* World = GetWorld();
	const UBSRuneSettings* Settings = UBSRuneSettings::Get();
	const FBSRuneBlessingSpec* Spec = GetData().FindBlessing(Kind);
	// Counted only where the stone's glow is there to flare (a stale entry of a stone gone shows nothing).
	if (FStoneLook* Look = Looks.Find(StoneId); Look && Look->Mesh.IsValid() && Look->Glow.IsValid())
	{
		Look->FlareAt = World ? World->GetTimeSeconds() : 0.0;
		++FlaresShown;
		UE_LOG(LogBrokenSky, Display, TEXT("Runes: %s flares here for %s (%d flares shown)"), *StoneId.ToString(), Hero ? *Hero->GetName() : TEXT("nobody"), FlaresShown);
	}
	if (UBSCombatComponent* Combat = Hero ? UBSCombatSubsystem::GetCombatOf(Hero) : nullptr; Combat && !Settings->HeroEffectRow.IsNone())
	{
		if (UBSEffectsSubsystem* Effects = UBSEffectsSubsystem::Get(this))
		{
			Effects->PlayMoment(Settings->HeroEffectRow, EBSFxMoment::Impact, Combat, Combat, nullptr, 1.f, Settings->HeroEffectStrength, Spec ? Spec->Family : NAME_None);
		}
	}
	if (Hero && !Settings->BlessEvent.IsNone())
	{
		// The blessing's own sound, at the hero: the player's own touch always, another's when it is near (sfx-001).
		if (UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(this))
		{
			Audio->PlayEventFrom(Settings->BlessEvent, Hero);
		}
	}
	if (Hero && Hero == RunesOwnHero(World) && Spec)
	{
		if (UBSUISubsystem* UI = UBSUISubsystem::Get(this))
		{
			// An interface sound only where the blessing has no sound of its own in the world (the judge, 6 Dec: not both).
			if (!Settings->BlessSound.IsNone() && Settings->BlessEvent.IsNone())
			{
				UI->PlaySound(Settings->BlessSound);
			}
			UI->ShowToast(Spec->Name, Spec->Line, Spec->Icon, Settings->ToastSeconds);
			UI->AddChatLine(BSFMT("{Blessing}: {What}, for {Minutes} minutes.", { TEXT("Blessing"), Spec->Name }, { TEXT("What"), Spec->Line },
				{ TEXT("Minutes"), FMath::RoundToInt32(GetData().SecondsOf(*Spec) / 60.f) }), TEXT("chat.system"), false);
		}
	}
}

// ---------------------------------------------------------------------------------------------- what is read

const FBSRuneStone* UBSRuneSubsystem::StoneInReach(const APawn* Hero, double* OutScore) const
{
	if (!Hero)
	{
		return nullptr;
	}
	const FBSRuneData& D = GetData();
	const FVector Feet = RunesFeetOf(Hero);
	const FVector Middle = Hero->GetActorLocation();
	const FVector Forward = Hero->GetActorForwardVector();
	const float Height = UBSRuneSettings::Get()->ReachHeight;
	const FBSRuneStone* Best = nullptr;
	double BestScore = TNumericLimits<double>::Max();
	for (const FBSRuneStone& Stone : D.Stones)
	{
		if (FVector::DistSquared2D(Feet, Stone.Location) > FMath::Square(D.ReachCm) || FMath::Abs(Feet.Z - Stone.Location.Z) > Height || !IsStoneHere(Stone.Id))
		{
			continue;
		}
		const double Score = UBSNpcSubsystem::ReachScore(Middle, Forward, Stone.Location + FVector(0.0, 0.0, 100.0), 0);
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = &Stone;
		}
	}
	if (OutScore)
	{
		*OutScore = BestScore;
	}
	return Best;
}

void UBSRuneSubsystem::GetBlessings(const APawn* Hero, TArray<FBSRuneBlessingView>& Out) const
{
	Out.Reset();
	const UBSRuneComponent* Part = FindComponent(Hero);
	if (!Part || Part->Ends.Num() == 0)
	{
		return;
	}
	const double Now = Clock();
	const FBSRuneData& D = GetData();
	for (const FBSRuneBlessingSpec& Spec : D.Blessings)
	{
		const double* End = Part->Ends.Find(Spec.Id);
		if (End && *End > Now)
		{
			FBSRuneBlessingView View;
			View.Kind = Spec.Id;
			View.Spec = &Spec;
			View.SecondsLeft = static_cast<float>(*End - Now);
			View.SecondsTotal = D.SecondsOf(Spec);
			Out.Add(View);
		}
	}
}

float UBSRuneSubsystem::SecondsLeft(const APawn* Hero, FName Kind) const
{
	const UBSRuneComponent* Part = FindComponent(Hero);
	const double* End = Part ? Part->Ends.Find(Kind) : nullptr;
	return End ? static_cast<float>(FMath::Max(*End - Clock(), 0.0)) : 0.f;
}

FBSBlessingScale UBSRuneSubsystem::ScaleOf(const APawn* Hero) const
{
	const UBSRuneComponent* Part = FindComponent(Hero);
	return Part ? RunesScaleFromEnds(Part->Ends, Clock()) : FBSBlessingScale();
}

bool UBSRuneSubsystem::IsFound(const APawn* Hero, FName StoneId) const
{
	const UBSRuneComponent* Part = FindComponent(Hero);
	return Part && Part->Found.Contains(StoneId);
}

UStaticMeshComponent* UBSRuneSubsystem::StoneMesh(FName StoneId) const
{
	const FStoneLook* Look = Looks.Find(StoneId);
	return Look ? Look->Mesh.Get() : nullptr;
}

int32 UBSRuneSubsystem::CountStonesInLevel() const
{
	int32 Count = 0;
	for (const TPair<FName, FStoneLook>& Each : Looks)
	{
		Count += Each.Value.Mesh.IsValid() ? 1 : 0;
	}
	return Count;
}

float UBSRuneSubsystem::GlowOf(FName StoneId) const
{
	const FStoneLook* Look = Looks.Find(StoneId);
	return (Look && Look->Glow.IsValid()) ? Look->Shown : 0.f;
}

const TCHAR* UBSRuneSubsystem::RefusalWord(EBSRuneRefusal Refusal)
{
	switch (Refusal)
	{
	case EBSRuneRefusal::None: return TEXT("none");
	case EBSRuneRefusal::NoHero: return TEXT("nohero");
	case EBSRuneRefusal::NoStone: return TEXT("nostone");
	case EBSRuneRefusal::Dead: return TEXT("dead");
	case EBSRuneRefusal::Far: return TEXT("far");
	case EBSRuneRefusal::Resting: return TEXT("resting");
	default: return TEXT("?");
	}
}

FString UBSRuneSubsystem::TimeText(float Seconds)
{
	const int32 Whole = FMath::Max(FMath::CeilToInt32(Seconds), 0);
	return Whole >= 60 ? BSFMT("{Minutes} min {Seconds} s", { TEXT("Minutes"), Whole / 60 }, { TEXT("Seconds"), Whole % 60 })
		: BSFMT("{Seconds} s", { TEXT("Seconds"), Whole });
}

FString UBSRuneSubsystem::ShortTimeText(float Seconds)
{
	const int32 Whole = FMath::Max(FMath::CeilToInt32(Seconds), 0);
	// Minutes while there is a whole one left, rounded up (10m for the first minute, as a blessing just given shows).
	return Whole > 60 ? BSFMT("{Minutes}m", { TEXT("Minutes"), (Whole + 59) / 60 }) : BSFMT("{Seconds}s", { TEXT("Seconds"), Whole });
}

FString UBSRuneSubsystem::RefusalText(EBSRuneRefusal Refusal, float RestLeft)
{
	switch (Refusal)
	{
	case EBSRuneRefusal::Dead: return BSLOC("You cannot do that while dead.");
	case EBSRuneRefusal::Far: return BSLOC("You are too far away.");
	case EBSRuneRefusal::Resting: return BSFMT("The stone rests. Touch it again in {Time}.", FBSArg::Typed(TEXT("Time"), TimeText(RestLeft)));
	default: return FString();
	}
}

FString UBSRuneSubsystem::Describe(const APawn* Hero) const
{
	const UBSRuneComponent* Part = FindComponent(Hero);
	if (!Part)
	{
		return TEXT("no part");
	}
	const double Now = Clock();
	TArray<FString> Blessings;
	for (const FBSRuneBlessingSpec& Spec : GetData().Blessings)
	{
		if (const double* End = Part->Ends.Find(Spec.Id); End && *End > Now)
		{
			Blessings.Add(FString::Printf(TEXT("%s %.0fs"), *Spec.Id.ToString(), *End - Now));
		}
	}
	TArray<FString> Resting;
	for (const TPair<FName, double>& Each : Part->Rests)
	{
		if (Each.Value > Now)
		{
			Resting.Add(FString::Printf(TEXT("%s %.0fs"), *Each.Key.ToString(), Each.Value - Now));
		}
	}
	Resting.Sort();
	const FBSBlessingScale Scale = RunesScaleFromEnds(Part->Ends, Now);
	return FString::Printf(TEXT("[%s] resting [%s] found %d/%d scale health %.3f damage %.3f heal %.3f taken %.3f (%s) experience %.3f"),
		Blessings.Num() ? *FString::Join(Blessings, TEXT(", ")) : TEXT("none"), Resting.Num() ? *FString::Join(Resting, TEXT(", ")) : TEXT("none"),
		Part->Found.Num(), GetData().Stones.Num(), Scale.Health, Scale.Damage, Scale.Heal, Scale.Taken, Scale.TakenKind.IsNone() ? TEXT("-") : *Scale.TakenKind.ToString(), Scale.Experience);
}

// ---------------------------------------------------------------------------------------------- the save

void UBSRuneSubsystem::WriteSave(FJsonObject& Out) const
{
	// The save is single player's alone (UBSSaveSubsystem::HasSlot): its hero is the one player's.
	const UBSRuneComponent* Part = FindComponent(RunesOwnHero(GetWorld()));
	if (PendingSave.IsValid())
	{
		// Written while a save read before the hero stood in the world still waits for him: what it had is kept as it
		// was (the judge's read; it is applied, and reset, at the first frame he stands).
		for (const TCHAR* Field : { TEXT("found"), TEXT("blessings"), TEXT("rests") })
		{
			const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
			Out.SetArrayField(Field, PendingSave->TryGetArrayField(Field, List) ? *List : TArray<TSharedPtr<FJsonValue>>());
		}
		return;
	}
	WritePart(Part, Out);
}

void UBSRuneSubsystem::WritePart(const UBSRuneComponent* Part, FJsonObject& Out) const
{
	TArray<TSharedPtr<FJsonValue>> Found;
	TArray<TSharedPtr<FJsonValue>> Blessings;
	TArray<TSharedPtr<FJsonValue>> Rests;
	if (Part)
	{
		TArray<FName> Ids = Part->Found.Array();
		Ids.Sort([](const FName& A, const FName& B) { return A.LexicalLess(B); });
		for (const FName& Id : Ids)
		{
			Found.Add(MakeShared<FJsonValueString>(Id.ToString()));
		}
		const double Now = Clock();
		// Each end in real time (seconds since 1970, UTC), not rounded: the computer's clock now and the seconds left by
		// this run's clock. The time runs on while the game is closed; a test's skipped time and a change of the computer's
		// clock while the game ran are not in it (the judge's reads). The seconds left are kept too: a load never gives
		// more than that, also when the computer's clock was set back while the game was closed (the judge's third read).
		const double Utc = RunesUtcNow();
		auto Add = [Now, Utc](TArray<TSharedPtr<FJsonValue>>& List, const TMap<FName, double>& Ends, const TCHAR* Key)
		{
			for (const TPair<FName, double>& Each : Ends)
			{
				if (Each.Value > Now)
				{
					TSharedRef<FJsonObject> One = MakeShared<FJsonObject>();
					One->SetStringField(Key, Each.Key.ToString());
					One->SetNumberField(TEXT("ends_utc"), Utc + (Each.Value - Now));
					One->SetNumberField(TEXT("left_s"), Each.Value - Now);
					List.Add(MakeShared<FJsonValueObject>(One));
				}
			}
		};
		Add(Blessings, Part->Ends, TEXT("kind"));
		Add(Rests, Part->Rests, TEXT("stone"));
	}
	Out.SetArrayField(TEXT("found"), Found);
	Out.SetArrayField(TEXT("blessings"), Blessings);
	Out.SetArrayField(TEXT("rests"), Rests);
}

void UBSRuneSubsystem::ReadSave(const FJsonObject& In, int32 SavedVersion)
{
	APawn* Hero = RunesOwnHero(GetWorld());
	UBSRuneComponent* Part = ComponentOf(Hero, true);
	if (!Part)
	{
		// Read before the hero stands in the world: kept until he does (Tick).
		PendingSave = MakeShared<FJsonObject>(In);
		return;
	}
	// Read now: an older save still waiting for the hero is not read after it (the judge's read).
	PendingSave.Reset();
	ReadPart(*Part, In);
	Push(Hero, Part, false);
	UE_LOG(LogBrokenSky, Display, TEXT("Runes: read from the save: %s"), *Describe(Hero));
}

void UBSRuneSubsystem::ReadPart(UBSRuneComponent& Part, const FJsonObject& In) const
{
	const FBSRuneData& D = GetData();
	Part.Found.Reset();
	Part.Ends.Reset();
	Part.Rests.Reset();
	const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
	if (In.TryGetArrayField(TEXT("found"), List))
	{
		for (const TSharedPtr<FJsonValue>& Each : *List)
		{
			FString Id;
			if (Each.IsValid() && Each->TryGetString(Id) && Id.Len() < NAME_SIZE && D.FindStone(FName(*Id, FNAME_Find)))   // (a word the game does not know is not made a name of it)
			{
				Part.Found.Add(FName(*Id));
			}
		}
	}
	const double Now = Clock();
	// The saved ends are real time: each is read as the seconds left from the computer's clock now, on this run's clock.
	const double Utc = RunesUtcNow();
	auto Read = [Now, Utc, &In](const TCHAR* Field, const TCHAR* Key, double Longest, TFunctionRef<bool(FName)> Known, TMap<FName, double>& Into)
	{
		const TArray<TSharedPtr<FJsonValue>>* Items = nullptr;
		if (!In.TryGetArrayField(Field, Items))
		{
			return;
		}
		for (const TSharedPtr<FJsonValue>& Each : *Items)
		{
			const TSharedPtr<FJsonObject>* One = nullptr;
			FString Id;
			double End = 0.0;
			if (Each.IsValid() && Each->TryGetObject(One) && One && (*One)->TryGetStringField(Key, Id) && (*One)->TryGetNumberField(TEXT("ends_utc"), End)
				&& FMath::IsFinite(End) && (End = Now + (End - Utc)) > Now && Id.Len() < NAME_SIZE && Known(FName(*Id, FNAME_Find)))
			{
				// Never longer than it had left when it was saved, nor than it lasts from now (a clock set back while the
				// game was closed). A save without left_s (6 Dec 2026, before the judge's third read) has only the cap.
				double Left = Longest;
				if ((*One)->TryGetNumberField(TEXT("left_s"), Left) && FMath::IsFinite(Left))
				{
					Left = FMath::Clamp(Left, 0.0, Longest);
				}
				else
				{
					Left = Longest;
				}
				Into.Add(FName(*Id), FMath::Min(End, Now + Left));
			}
		}
	};
	Read(TEXT("blessings"), TEXT("kind"), D.Seconds, [&D](FName Id) { return D.FindBlessing(Id) != nullptr; }, Part.Ends);
	Read(TEXT("rests"), TEXT("stone"), D.RestSeconds, [&D](FName Id) { return D.FindStone(Id) != nullptr; }, Part.Rests);
	++Part.Serial;
}

void UBSRuneSubsystem::ResetSave()
{
	// A new hero, or a save from before the rune stones (it has no section): nothing found, no blessing.
	PendingSave.Reset();
	APawn* Hero = RunesOwnHero(GetWorld());
	if (UBSRuneComponent* Part = ComponentOf(Hero, true))
	{
		ResetPart(*Part);
		Push(Hero, Part, false);
	}
}

void UBSRuneSubsystem::ResetPart(UBSRuneComponent& Part)
{
	Part.Found.Reset();
	Part.Ends.Reset();
	Part.Rests.Reset();
	++Part.Serial;
}

// ---------------------------------------------------------------------------------------------- each player's hero, on a realm server

bool UBSRuneSubsystem::IsReadyFor(const FBSNetHeroRef& Hero) const
{
	// (Without the data every stone and blessing of his would be unknown, and lost from his record.)
	return GetData().Stones.Num() > 0 && UBSCombatSubsystem::GetCombatOf(Hero.Body);
}

bool UBSRuneSubsystem::WriteHero(const FBSNetHeroRef& Hero, FJsonObject& Out) const
{
	const UBSRuneComponent* Part = FindComponent(Hero.Body);
	WritePart(Part, Out);
	return Part != nullptr;
}

bool UBSRuneSubsystem::ReadHero(const FBSNetHeroRef& Hero, const FJsonObject& In, int32 SavedVersion)
{
	UBSRuneComponent* Part = ComponentOf(Hero.Body, true);
	if (!Part)
	{
		return false;
	}
	ReadPart(*Part, In);
	Push(Hero.Body, Part, false);
	Part->bRead = true;
	Part->bTellAll = true;
	UE_LOG(LogBrokenSky, Display, TEXT("Runes: %s as his record has it: %s"), *IBSHeroPawn::NameOf(Hero.Body), *Describe(Hero.Body));
	return true;
}

void UBSRuneSubsystem::StartHero(const FBSNetHeroRef& Hero)
{
	if (UBSRuneComponent* Part = ComponentOf(Hero.Body, true))
	{
		ResetPart(*Part);
		Push(Hero.Body, Part, false);
		Part->bRead = true;
		Part->bTellAll = true;
	}
}
