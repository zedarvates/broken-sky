#include "BSCreatureSubsystem.h"
#include "BSGameState.h"
#include "BSWorldRuleMath.h"
#include "Math/RandomStream.h"
#include "Misc/DateTime.h"
#include "BSNetRealm.h"
#include "Net/BSOdycerIsolation.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSCreature.h"
#include "BSMoveSubsystem.h"
#include "BSNet.h"
#include "BSUISettings.h"
#include "BSUISubsystem.h"
#include "BSText.h"
#include "GameFramework/PlayerController.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Animation/AnimInstance.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "GameFramework/PlayerController.h"

UBSCreatureSubsystem* UBSCreatureSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSCreatureSubsystem>() : nullptr;
}

bool UBSCreatureSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UBSCreatureSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	// Online (stage 3): the server keeps the camps and the bodies, and each client draws the bodies it is sent, so
	// both load the looks.

	// Every look's assets now, and kept: a body made in the middle of play loads nothing (a mesh loaded then is a long frame).
	const double Began = FPlatformTime::Seconds();
	HeldLooks.Reset();
	int32 Missing = 0;
	auto Hold = [this, &Missing](UObject* Loaded, const FName Kind, const TCHAR* What, const FString& Path)
	{
		if (Loaded)
		{
			HeldLooks.AddUnique(Loaded);
		}
		else
		{
			++Missing;
			UE_LOG(LogBrokenSky, Error, TEXT("Creatures: %s names a %s that does not load: %s"), *Kind.ToString(), What, *Path);
		}
	};
	for (const FBSCreatureLook& Row : UBSCombatSettings::Get()->CreatureLooks)
	{
		if (!Row.Mesh.IsNull())
		{
			Hold(Cast<USkeletalMesh>(Row.Mesh.TryLoad()), Row.Id, TEXT("mesh"), Row.Mesh.ToString());
		}
		for (const FSoftObjectPath& Coat : Row.Coats)
		{
			Hold(Cast<UMaterialInterface>(Coat.TryLoad()), Row.Id, TEXT("coat"), Coat.ToString());
		}
		if (!Row.AnimClass.IsNull())
		{
			UClass* AnimClass = Row.AnimClass.TryLoadClass<UAnimInstance>();
			if (!AnimClass && !Row.StandInAnimClass.IsNull())
			{
				// Its own Blueprint is still to be built: the stand-in is what its bodies will wear.
				UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %s has no animation class '%s' yet, the stand-in is used"), *Row.Id.ToString(), *Row.AnimClass.ToString());
				Hold(Row.StandInAnimClass.TryLoadClass<UAnimInstance>(), Row.Id, TEXT("stand-in animation class"), Row.StandInAnimClass.ToString());
			}
			else
			{
				Hold(AnimClass, Row.Id, TEXT("animation class"), Row.AnimClass.ToString());
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %d looks, %d assets loaded and held in %.0f ms before play, %d missing"), UBSCombatSettings::Get()->CreatureLooks.Num(), HeldLooks.Num(),
		(FPlatformTime::Seconds() - Began) * 1000.0, Missing);
}

TStatId UBSCreatureSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSCreatureSubsystem, STATGROUP_Tickables);
}

bool UBSCreatureSubsystem::TraceGround(const FVector& At, FVector& OutGround, FVector* OutNormal) const
{
	const UWorld* World = GetWorld();
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("BSCreatureGround"), false);
	if (World && World->LineTraceSingleByObjectType(Hit, FVector(At.X, At.Y, 100000.0), FVector(At.X, At.Y, -100000.0), FCollisionObjectQueryParams(ECC_WorldStatic), Params))
	{
		OutGround = Hit.ImpactPoint;
		if (OutNormal)
		{
			*OutNormal = Hit.ImpactNormal;
		}
		return true;
	}
	return false;
}

FVector UBSCreatureSubsystem::PickHome(const FBSCreatureCampState& Camp) const
{
	// Somewhere in the camp and not in deep water: a few steps from the others, or, for those that attack on sight,
	// far enough from them for a rest between two pulls. Where the camp has no room for that, as far as it has.
	const UBSMoveSubsystem* Water = UBSMoveSubsystem::Get(this);
	const float Deep = UBSCombatSettings::Get()->CreatureDeepWater;
	float Apart = Camp.Spacing > 0.f ? Camp.Spacing : FMath::Min(400.f, Camp.Radius * 0.5f);
	FVector Best = Camp.Centre;
	for (int32 Try = 0; Try < 60; ++Try)
	{
		if (Try > 0 && Try % 12 == 0)
		{
			Apart *= 0.75f;
		}
		const float Angle = FMath::FRandRange(0.f, 2.f * PI);
		const float Out = Camp.Radius * FMath::Sqrt(FMath::FRand());
		Best = Camp.Centre + FVector(FMath::Cos(Angle) * Out, FMath::Sin(Angle) * Out, 0.f);
		if (Water && Deep > 0.f && Water->IsDeepAt(Best, Deep))
		{
			continue;
		}
		bool bFree = true;
		for (const FBSCreatureSlot& Slot : Camp.Slots)
		{
			bFree &= FVector::DistSquared2D(Slot.Home, Best) > FMath::Square(Apart);
		}
		if (bFree)
		{
			break;
		}
	}
	return Best;
}

FVector UBSCreatureSubsystem::HomeFor(const FBSCreatureCampState& Camp, int32 SlotIndex) const
{
	if (Camp.Slots.Num() == 1 && Camp.Radius <= 100.f)
	{
		return Camp.Centre;
	}
	const int32 Mate = Camp.Slots.IsValidIndex(SlotIndex) ? Camp.Slots[SlotIndex].Mate : INDEX_NONE;
	if (Camp.bPairs && Camp.Slots.IsValidIndex(Mate) && !Camp.Slots[Mate].bDead)
	{
		// Beside its mate, inside the camp.
		const float Angle = FMath::FRandRange(0.f, 2.f * PI);
		const FVector Beside = Camp.Slots[Mate].Home + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.f) * UBSCombatSettings::Get()->PairGap * FMath::FRandRange(0.85f, 1.25f);
		return Camp.Centre + (Beside - Camp.Centre).GetClampedToMaxSize2D(Camp.Radius);
	}
	return PickHome(Camp);
}

bool UBSCreatureSubsystem::CheckHome(const FBSCreatureCampState& Camp, const FVector& Home, FVector& OutGround, const TCHAR*& OutWhy) const
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	FVector Normal = FVector::UpVector;
	if (!TraceGround(Home, OutGround, &Normal))
	{
		OutWhy = TEXT("a place with no ground");
		return false;
	}
	if (Normal.Z < FMath::Cos(FMath::DegreesToRadians(Settings->HomeMaxSlope)))
	{
		OutWhy = TEXT("steep ground");
		return false;
	}
	const UBSMoveSubsystem* Water = UBSMoveSubsystem::Get(this);
	if (Water && Settings->CreatureDeepWater > 0.f && Water->IsDeepAt(OutGround, Settings->CreatureDeepWater))
	{
		OutWhy = TEXT("deep water");
		return false;
	}
	FVector Middle;
	if (Settings->HomeHeightShare > 0.f && TraceGround(Camp.Centre, Middle) && FMath::Abs(OutGround.Z - Middle.Z) > Settings->HomeHeightShare * Camp.Radius + Settings->HomeHeightSlack)
	{
		OutWhy = TEXT("a drop or a height");
		return false;
	}
	return true;
}

int32 UBSCreatureSubsystem::AddCamp(FName CreatureId, const FVector& Centre, float Radius, int32 Count, FName Place, int32 Level)
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	if (!Combat || !Combat->GetData().FindCreature(CreatureId))
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Creatures: no kind '%s' in creatures.json"), *CreatureId.ToString());
		return INDEX_NONE;
	}
	if (!bBoundDeaths)
	{
		bBoundDeaths = true;
		Combat->OnUnitDied.AddDynamic(this, &UBSCreatureSubsystem::HandleUnitDied);
	}
	FBSCreatureCampState Camp;
	Camp.CreatureId = CreatureId;
	Camp.Place = Place;
	Camp.Centre = Centre;
	Camp.Radius = Radius;
	Camp.Level = FMath::Max(Level, 0);
	const FBSCreatureSpec* Kind = Combat->GetData().FindCreature(CreatureId);
	Camp.bHerd = Kind->bHerd;
	Camp.bPairs = Kind->bPairs && Count > 1;
	// Those that attack on sight live far enough apart for a rest between two pulls.
	const bool bOnSight = Kind->bHasAttack && Kind->AggroRadius > 0.f && (Kind->Behaviour == EBSCreatureBehaviour::Hostile || Kind->Behaviour == EBSCreatureBehaviour::Territorial);
	Camp.Spacing = bOnSight ? UBSCombatSettings::Get()->HomeSpacingFactor * Kind->AggroRadius : 0.f;
	if (const UWorld* World = GetWorld())
	{
		const UBSCombatSettings* Settings = UBSCombatSettings::Get();
		Camp.NextHerdRun = World->GetTimeSeconds() + FMath::FRandRange(Settings->HerdRunMinSeconds, FMath::Max(Settings->HerdRunMaxSeconds, Settings->HerdRunMinSeconds));
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FBSCreatureSlot Slot;
		// Pairs: the second of each two lives beside the first.
		Slot.Mate = !Camp.bPairs ? INDEX_NONE : (Index % 2 == 1) ? Index - 1 : (Index + 1 < Count ? Index + 1 : INDEX_NONE);
		Camp.Slots.Add(Slot);
		Camp.Slots[Index].Home = (Camp.bPairs && Index % 2 == 1) ? HomeFor(Camp, Index) : (Count == 1 && Radius <= 100.f) ? Centre : PickHome(Camp);
	}
	NextLook = 0.0;
	return Camps.Add(Camp);
}

int32 UBSCreatureSubsystem::StartDesignCamps()
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	if (!Combat)
	{
		return 0;
	}
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	int32 Made = 0;
	int32 Creatures = 0;
	for (const TPair<FName, FBSCreatureSpec>& Pair : Combat->GetData().Creatures)
	{
		if (Settings->CampCreatures.Num() > 0 && !Settings->CampCreatures.Contains(Pair.Key))
		{
			continue;
		}
		for (const FBSCreatureCamp& Camp : Pair.Value.Camps)
		{
			// Keep unique and authored elite encounters intact, including quest bosses.
			const bool bOrdinary = Pair.Value.bHasAttack && !Pair.Value.bNamed && Pair.Value.Rank == EBSCreatureRank::Normal;
			const int32 Count = bOrdinary ? BSWorldRuleMath::Reward(Camp.Count, ABSGameState::Rule(this, TEXT("density"), 100)) : Camp.Count;
			if (Count > 0 && AddCamp(Pair.Key, Camp.Centre, Camp.Radius, Count, Camp.Place, Camp.Level) != INDEX_NONE)
			{
				++Made;
				Creatures += Count;
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %d camps of the design with %d creatures (bodies only within %.0f m of the player)"), Made, Creatures, Settings->CreatureRadius / 100.f);
	return Made;
}

void UBSCreatureSubsystem::ClearAll()
{
	for (FBSCreatureCampState& Camp : Camps)
	{
		for (FBSCreatureSlot& Slot : Camp.Slots)
		{
			if (ABSCreature* Body = Slot.Body.Get())
			{
				Body->Destroy();
			}
		}
	}
	Camps.Reset();
}

int32 UBSCreatureSubsystem::AddOnceCamp(FName CreatureId, const FVector& Centre, float Radius, int32 Count, int32 Level, FName Tag, float LeashAtLeast, APawn* OnlyFor,
	AController* OnlyForPlayer)
{
	const int32 Index = AddCamp(CreatureId, Centre, Radius, Count, NAME_None, Level);
	if (Camps.IsValidIndex(Index))
	{
		FBSCreatureCampState& Camp = Camps[Index];
		Camp.bOnce = true;
		Camp.Tag = Tag;
		Camp.LeashAtLeast = FMath::Max(LeashAtLeast, 0.f);
		Camp.OnlyFor = OnlyFor;
		// (The player named, or whoever has that hero now: a body made later is his, whoever has the hero by then.)
		Camp.OnlyForPlayer = OnlyForPlayer ? OnlyForPlayer : (OnlyFor ? OnlyFor->GetController() : nullptr);
		Camp.bOnlyForOne = OnlyFor != nullptr;
		Camp.bPairs = false;
		Camp.Spacing = 0.f;   // they come out together
		UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %d of %s (level %d) for %s at x=%.0f y=%.0f, once"), Count, *CreatureId.ToString(),
			Level > 0 ? Level : 0, *Tag.ToString(), Centre.X, Centre.Y);
	}
	return Index;
}

void UBSCreatureSubsystem::GetTaggedBodies(FName Tag, TArray<ABSCreature*>& OutBodies, bool bLivingOnly) const
{
	OutBodies.Reset();
	for (const FBSCreatureCampState& Camp : Camps)
	{
		if (Tag.IsNone() || Camp.Tag != Tag)
		{
			continue;
		}
		for (const FBSCreatureSlot& Slot : Camp.Slots)
		{
			if (ABSCreature* Body = Slot.Body.Get(); Body && (!bLivingOnly || !Slot.bDead))
			{
				OutBodies.Add(Body);
			}
		}
	}
}

int32 UBSCreatureSubsystem::CountTaggedAlive(FName Tag) const
{
	int32 Count = 0;
	for (const FBSCreatureCampState& Camp : Camps)
	{
		if (!Tag.IsNone() && Camp.Tag == Tag)
		{
			for (const FBSCreatureSlot& Slot : Camp.Slots)
			{
				Count += Slot.bDead ? 0 : 1;
			}
		}
	}
	return Count;
}

bool UBSCreatureSubsystem::HasTagged(FName Tag) const
{
	return !Tag.IsNone() && Camps.ContainsByPredicate([Tag](const FBSCreatureCampState& Camp) { return Camp.Tag == Tag; });
}

int32 UBSCreatureSubsystem::RemoveTagged(FName Tag)
{
	if (Tag.IsNone())
	{
		return 0;
	}
	for (FBSCreatureCampState& Camp : Camps)
	{
		if (Camp.Tag != Tag)
		{
			continue;
		}
		for (FBSCreatureSlot& Slot : Camp.Slots)
		{
			if (ABSCreature* Body = Slot.Body.Get())
			{
				Body->Destroy();
			}
			Slot.Body = nullptr;
		}
	}
	return Camps.RemoveAll([Tag](const FBSCreatureCampState& Camp) { return Camp.Tag == Tag; });
}

const FBSCreatureCampState* UBSCreatureSubsystem::FindCampOf(const ABSCreature* Body) const
{
	for (const FBSCreatureCampState& Camp : Camps)
	{
		for (const FBSCreatureSlot& Slot : Camp.Slots)
		{
			if (Body && Slot.Body.Get() == Body)
			{
				return &Camp;
			}
		}
	}
	return nullptr;
}

void UBSCreatureSubsystem::GetCampMates(const ABSCreature* Body, TArray<ABSCreature*>& OutMates) const
{
	OutMates.Reset();
	if (const FBSCreatureCampState* Camp = FindCampOf(Body))
	{
		for (const FBSCreatureSlot& Slot : Camp->Slots)
		{
			ABSCreature* Other = Slot.Body.Get();
			if (Other && Other != Body && !Slot.bDead)
			{
				OutMates.Add(Other);
			}
		}
	}
}

void UBSCreatureSubsystem::GetCreaturesNear(FVector Origin, float Radius, TArray<ABSCreature*>& OutCreatures) const
{
	OutCreatures.Reset();
	if (!FBSNet::RunsWorldRules(GetWorld()))
	{
		// Online, on a client: no camps here; the living bodies the server sent.
		for (TActorIterator<ABSCreature> It(GetWorld()); It; ++It)
		{
			ABSCreature* Body = *It;
			if (Body->GetCombat() && !Body->GetCombat()->IsDead() && !Body->GetCreatureId().IsNone()
				&& FVector::DistSquared(Body->GetActorLocation(), Origin) <= FMath::Square(static_cast<double>(Radius)))
			{
				OutCreatures.Add(Body);
			}
		}
	}
	for (const FBSCreatureCampState& Camp : Camps)
	{
		for (const FBSCreatureSlot& Slot : Camp.Slots)
		{
			ABSCreature* Body = Slot.Body.Get();
			if (Body && !Slot.bDead && FVector::DistSquared(Body->GetActorLocation(), Origin) <= FMath::Square(static_cast<double>(Radius)))
			{
				OutCreatures.Add(Body);
			}
		}
	}
	OutCreatures.Sort([Origin](const ABSCreature& A, const ABSCreature& B) { return FVector::DistSquared(A.GetActorLocation(), Origin) < FVector::DistSquared(B.GetActorLocation(), Origin); });
}

ABSCreature* UBSCreatureSubsystem::FindNearestOfKind(FName CreatureId, FVector Origin, float Radius) const
{
	ABSCreature* Best = nullptr;
	double BestSquared = FMath::Square(static_cast<double>(Radius));
	for (const FBSCreatureCampState& Camp : Camps)
	{
		if (!CreatureId.IsNone() && Camp.CreatureId != CreatureId)
		{
			continue;
		}
		for (const FBSCreatureSlot& Slot : Camp.Slots)
		{
			ABSCreature* Body = Slot.Body.Get();
			const double Squared = (Body && !Slot.bDead) ? FVector::DistSquared2D(Body->GetActorLocation(), Origin) : BestSquared;
			if (Squared < BestSquared)
			{
				BestSquared = Squared;
				Best = Body;
			}
		}
	}
	return Best;
}

bool UBSCreatureSubsystem::SpawnBody(FBSCreatureCampState& Camp, FBSCreatureSlot& Slot)
{
	UWorld* World = GetWorld();
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const FBSCreatureSpec* Spec = Combat ? Combat->GetData().FindCreature(Camp.CreatureId) : nullptr;
	if (!World || !Spec)
	{
		return false;
	}
	if (Camp.bOnlyForOne && (!Camp.OnlyFor.IsValid() || !Camp.OnlyForPlayer.IsValid() || Camp.OnlyFor->GetController() != Camp.OnlyForPlayer.Get()))
	{
		// Its hero has left, or is not that player's at this moment: nobody would have it, and nobody else may (what
		// made the camp takes it away).
		return false;
	}
	// Its home, looked at on the ground the first time: off deep water, steep faces and drops, and beside its mate.
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const int32 Index = static_cast<int32>(&Slot - Camp.Slots.GetData());
	FVector Ground = Slot.Home;
	const TCHAR* Why = TEXT("");
	if (!Slot.bPlaced && Camp.bPairs && Camp.Slots.IsValidIndex(Slot.Mate) && Camp.Slots[Slot.Mate].bPlaced && !Camp.Slots[Slot.Mate].bDead
		&& FVector::DistSquared2D(Slot.Home, Camp.Slots[Slot.Mate].Home) > FMath::Square(2.0 * Settings->PairGap))
	{
		Slot.Home = HomeFor(Camp, Index);   // its mate was moved: it goes with it
	}
	bool bFit = CheckHome(Camp, Slot.Home, Ground, Why);
	if (!Slot.bPlaced && !bFit)
	{
		++Camp.Moved;
		Camp.MovedWhy = Why;
		for (int32 Try = 0; !bFit && Try < 16; ++Try)
		{
			Slot.Home = HomeFor(Camp, Index);
			bFit = CheckHome(Camp, Slot.Home, Ground, Why);
		}
		Camp.Unfit += bFit ? 0 : 1;
	}
	if (!bFit && !TraceGround(Slot.Home, Ground))
	{
		Slot.RetryAt = World->GetTimeSeconds() + 5.0;
		return false;   // no ground there on this level
	}
	if (!Slot.bPlaced)
	{
		Slot.bPlaced = true;
		Camp.LowZ = Camp.Placed == 0 ? static_cast<float>(Ground.Z) : FMath::Min(Camp.LowZ, static_cast<float>(Ground.Z));
		Camp.HighZ = Camp.Placed == 0 ? static_cast<float>(Ground.Z) : FMath::Max(Camp.HighZ, static_cast<float>(Ground.Z));
		++Camp.Placed;
	}
	Slot.Home = Ground;
	const double Began = FPlatformTime::Seconds();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ABSCreature* Body = World->SpawnActor<ABSCreature>(ABSCreature::StaticClass(), Ground + FVector(0.f, 0.f, 200.f), FRotator(0.f, FMath::FRandRange(-180.f, 180.f), 0.f), Params);
	if (!Body)
	{
		return false;
	}
	// At the camp's own level (a pack of the far meadows, a quest's ambush), and an ambush runs out further than its leash.
	FBSCreatureSpec Made = Spec->AtLevel(Camp.Level);
	// Leave private quests, named creatures and harmless wildlife out of the random pool.
	const bool bPublic = !Camp.bOnce && !Camp.bOnlyForOne;
	if (bPublic && !Made.bNamed && Made.Rank == EBSCreatureRank::Normal && Made.bHasAttack && Made.bAttackable
		&& (Made.Behaviour == EBSCreatureBehaviour::Hostile || Made.Behaviour == EBSCreatureBehaviour::Territorial))
	{
		const int32 Chance = ABSGameState::Rule(this, TEXT("elite_spawn"), 0);
		// Streaming the same slot out and in must not reroll its rank. Death changes RespawnAt.
		FRandomStream SpawnRoll(static_cast<int32>(HashCombine(GetTypeHash(Camp.Centre), HashCombine(GetTypeHash(Index), GetTypeHash(Slot.RespawnAt)))));
		if (Chance > 0 && SpawnRoll.RandRange(1, 100) <= Chance)
		{
			Made.Rank = EBSCreatureRank::Elite;
			if (ABSGameState::Rule(this, TEXT("random_variants"), 0))
			{
				const int32 Roll = SpawnRoll.RandRange(1, 100);
				Made.Rank = Roll <= 50 ? EBSCreatureRank::Veteran : Roll <= 80 ? EBSCreatureRank::Elite
					: Roll <= 90 ? EBSCreatureRank::Champion : Roll <= 99 ? EBSCreatureRank::Rare : EBSCreatureRank::Boss;
			}
		}
	}
	// Below quorum Cragback remains the usual quest elite. Never stack both population bonuses.
	const bool bCandidate = bPublic && Made.Id == TEXT("cr_cragback") && ABSGameState::Rule(this, TEXT("wb_enabled"), 0);
	const bool bScaleElite = Made.Rank != EBSCreatureRank::Normal && ABSGameState::Rule(this, TEXT("elite_scaling"), 0);
	const bool bScaleNormal = Made.Rank == EBSCreatureRank::Normal && Made.bHasAttack && ABSGameState::Rule(this, TEXT("difficulty_scaling"), 0);
	if (bCandidate || bScaleElite || bScaleNormal)
	{
		int32 Participants = 0;
		for (auto It = World->GetPlayerControllerIterator(); It; ++It)
		{
			const APawn* Pawn = It->Get() ? It->Get()->GetPawn() : nullptr;
			if (Pawn && FVector::DistSquared2D(Pawn->GetActorLocation(), Ground) <= FMath::Square(10000.0)) ++Participants;
		}
		if (bCandidate && Participants >= ABSGameState::Rule(this, TEXT("wb_players"), 5))
		{
			Made.Rank = EBSCreatureRank::WorldBoss;
		}
		if (Made.Rank == EBSCreatureRank::WorldBoss ? ABSGameState::Rule(this, TEXT("wb_scaling"), 0) != 0 : bScaleElite || bScaleNormal)
		{
			Made.Health *= BSWorldRuleMath::PopulationScale(Participants);
		}
	}
	Made.AggroRadius *= ABSGameState::Rule(this, TEXT("aggro"), 100) / 100.f;
	Made.Leash = FMath::Max(Made.Leash * (ABSGameState::Rule(this, TEXT("chase"), 100) / 100.f), Camp.LeashAtLeast);
	Body->InitCreature(Made, Ground, Camp.Radius);
	if (Camp.bOnlyForOne)
	{
		// In the frame it is made, before it is first sent: no other client ever has it, not for a moment.
		Body->SetQuestHero(Camp.OnlyFor.Get(), Camp.OnlyForPlayer.Get(), false);
	}
	Body->SetCamp(Camp.Centre, Camp.Radius);
	Body->SetActorLocation(Ground + FVector(0.f, 0.f, Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 3.f), false, nullptr, ETeleportType::TeleportPhysics);
	Slot.Body = Body;
	if (Camp.Slots.IsValidIndex(Slot.Mate))
	{
		if (ABSCreature* Other = Camp.Slots[Slot.Mate].Body.Get())
		{
			Body->SetMate(Other);
			Other->SetMate(Body);
		}
	}
	++BodiesMade;
	WorstBodyMs = FMath::Max(WorstBodyMs, static_cast<float>((FPlatformTime::Seconds() - Began) * 1000.0));
	return true;
}

void UBSCreatureSubsystem::GatherHerd(const FBSCreatureCampState& Camp, TArray<ABSCreature*>& OutHerd, FVector& OutMiddle, TArray<FVector>& OutPlaces) const
{
	OutHerd.Reset();
	OutPlaces.Reset();
	OutMiddle = FVector::ZeroVector;
	for (const FBSCreatureSlot& Slot : Camp.Slots)
	{
		ABSCreature* Body = Slot.Body.Get();
		if (Body && !Slot.bDead && Body->CanRun() && Body->GetState() != EBSCreatureState::Run)
		{
			OutHerd.Add(Body);
			OutMiddle += Body->GetActorLocation();
		}
	}
	if (OutHerd.Num() == 0)
	{
		return;
	}
	OutMiddle /= OutHerd.Num();
	double Widest = 0.0;
	for (const ABSCreature* Body : OutHerd)
	{
		Widest = FMath::Max(Widest, FVector::Dist2D(Body->GetActorLocation(), OutMiddle));
	}
	// Drawn in as a whole, not each cut off at the edge: two that stand in a line stay two.
	const double Share = Widest > UBSCombatSettings::Get()->HerdSpread ? UBSCombatSettings::Get()->HerdSpread / Widest : 1.0;
	for (const ABSCreature* Body : OutHerd)
	{
		const FVector Off = (Body->GetActorLocation() - OutMiddle) * Share;
		OutPlaces.Add(FVector(Off.X, Off.Y, 0.0));
	}
	// Drawn in, two may have come too near each other: they are moved apart, a few times over.
	const double Gap = UBSCombatSettings::Get()->HerdGap;
	for (int32 Pass = 0; Pass < 8 && Gap > 0.0; ++Pass)
	{
		for (int32 First = 0; First < OutPlaces.Num(); ++First)
		{
			for (int32 Second = First + 1; Second < OutPlaces.Num(); ++Second)
			{
				const FVector Between = OutPlaces[Second] - OutPlaces[First];
				const double Apart = Between.Size2D();
				if (Apart < Gap)
				{
					const FVector Way = Apart > 1.0 ? Between / Apart : FVector(FMath::Cos(2.4 * First), FMath::Sin(2.4 * First), 0.0);
					OutPlaces[First] -= Way * (Gap - Apart) * 0.5;
					OutPlaces[Second] += Way * (Gap - Apart) * 0.5;
				}
			}
		}
	}
}

int32 UBSCreatureSubsystem::AlarmCamp(const ABSCreature* Struck, const FVector& Threat)
{
	int32 Running = 0;
	for (FBSCreatureCampState& Camp : Camps)
	{
		if (!Camp.Slots.ContainsByPredicate([Struck](const FBSCreatureSlot& Slot) { return Slot.Body.Get() == Struck; }))
		{
			continue;
		}
		// Those already running from something keep their way; those on the herd's loop break off it.
		for (FBSCreatureSlot& Slot : Camp.Slots)
		{
			ABSCreature* Body = Slot.Body.Get();
			if (Body && !Slot.bDead)
			{
				if (Body->IsFleeing())
				{
					++Running;
				}
				else if (Body->GetState() == EBSCreatureState::Run)
				{
					Running += Body->RunFrom(Threat) ? 1 : 0;
				}
			}
		}
		TArray<ABSCreature*> Herd;
		TArray<FVector> Places;
		FVector Middle;
		GatherHerd(Camp, Herd, Middle, Places);
		for (int32 Index = 0; Index < Herd.Num(); ++Index)
		{
			Running += Herd[Index]->RunFrom(Threat, Places[Index]) ? 1 : 0;
		}
		if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
		{
			Combat->Note(FString::Printf(TEXT("%s: the herd runs, %d of them"), *Camp.CreatureId.ToString(), Running));
		}
		break;
	}
	return Running;
}

int32 UBSCreatureSubsystem::StartHerdRun(FBSCreatureCampState& Camp)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	TArray<ABSCreature*> Herd;
	TArray<FVector> Places;
	FVector Middle;
	GatherHerd(Camp, Herd, Middle, Places);
	if (Herd.Num() == 0)
	{
		return 0;
	}

	// A ring round the camp's middle, entered where the herd stands, run once round, left where it was entered.
	const float Ring = Camp.Radius * Settings->HerdLoopShare;
	const FVector Out = Middle - Camp.Centre;
	const float Start = Out.SizeSquared2D() > 1.0 ? FMath::Atan2(static_cast<float>(Out.Y), static_cast<float>(Out.X)) : FMath::FRandRange(0.f, 2.f * PI);
	const float Way = FMath::RandBool() ? 1.f : -1.f;
	const int32 Steps = 10;
	TArray<FVector> Loop;
	for (int32 Step = 0; Step <= Steps; ++Step)
	{
		const float Angle = Start + Way * 2.f * PI * Step / Steps;
		Loop.Add(Camp.Centre + FVector(FMath::Cos(Angle) * Ring, FMath::Sin(Angle) * Ring, 0.f));
	}

	int32 Running = 0;
	for (int32 Index = 0; Index < Herd.Num(); ++Index)
	{
		// Each keeps its place beside the others all the way round.
		TArray<FVector> Points;
		for (const FVector& Point : Loop)
		{
			Points.Add(Camp.Centre + (Point + Places[Index] - Camp.Centre).GetClampedToMaxSize2D(Camp.Radius));   // never out of the camp
		}
		Running += Herd[Index]->RunAlong(Points) ? 1 : 0;
	}
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->Note(FString::Printf(TEXT("%s: the herd gallops a loop of %.0f m round its camp, %d of them"), *Camp.CreatureId.ToString(), 2.f * PI * Ring / 100.f, Running));
	}
	return Running;
}

int32 UBSCreatureSubsystem::StartHerdRuns()
{
	int32 Herds = 0;
	for (FBSCreatureCampState& Camp : Camps)
	{
		if (Camp.bHerd && StartHerdRun(Camp) > 0)
		{
			++Herds;
		}
	}
	return Herds;
}

void UBSCreatureSubsystem::HandleUnitDied(UBSCombatComponent* Unit, UBSCombatComponent* Killer)
{
	const UWorld* World = GetWorld();
	const FBSCreatureSpec* Spec = Unit ? Unit->GetCreatureSpec() : nullptr;
	if (!World || !Spec)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	for (FBSCreatureCampState& Camp : Camps)
	{
		for (FBSCreatureSlot& Slot : Camp.Slots)
		{
			if (Slot.Body.IsValid() && Slot.Body->GetCombat() == Unit)
			{
				Slot.bDead = true;
				// (One made once for a quest never comes back: its corpse lies the usual time, then the camp is gone.)
				float RespawnDelay = Spec->RespawnSeconds * (ABSGameState::Rule(this, TEXT("spawn"), 100) / 100.f);
				if (Spec->Rank == EBSCreatureRank::WorldBoss && !Camp.bOnce)
				{
					const int32 Interval = FMath::Max(1, ABSGameState::Rule(this, TEXT("wb_respawn"), 180)) * 60;
					RespawnDelay = static_cast<float>(Interval);
					if (ABSGameState::Rule(this, TEXT("wb_schedule"), 0))
					{
						// Align the next return to a UTC interval. A fixed schedule overrides jitter.
						RespawnDelay -= static_cast<float>(FDateTime::UtcNow().ToUnixTimestamp() % Interval);
					}
					else if (ABSGameState::Rule(this, TEXT("wb_random"), 0)) RespawnDelay *= FMath::FRandRange(0.9f, 1.1f);
					Slot.bBossNoticePending = ABSGameState::Rule(this, TEXT("wb_announce"), 10) > 0;
				}
				Slot.RespawnAt = Camp.bOnce ? TNumericLimits<double>::Max() : Now + RespawnDelay;
				Slot.CorpseUntil = Now + (Camp.bOnce ? UBSCombatSettings::Get()->CorpseSeconds : FMath::Min(UBSCombatSettings::Get()->CorpseSeconds, RespawnDelay));
				return;
			}
		}
	}
}

#if !BS_PUBLIC_BUILD // piece L: no test words in a public build
static TAutoConsoleVariable<float> CVarBSCreatureCost(TEXT("bs.CreatureCost"), 0.f,
	TEXT("Every so many seconds the log says what the creatures that only walk cost (a server; online piece OO). 0: never. Tests only."), ECVF_Cheat);

static void LogCreatureCost()
{
	static double Since = 0.0;
	static uint64 SinceFrame = 0;
	const double Now = FPlatformTime::Seconds();
	const float Every = CVarBSCreatureCost.GetValueOnGameThread();
	if (Every <= 0.f || Now - Since < Every)
	{
		return;
	}
	const uint64 Frames = GFrameCounter - SinceFrame;
	if (Since > 0.0 && Frames > 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSCreatureCost: seconds=%.0f server_ticks=%llu walk_ticks=%lld us_each=%.1f ms_a_tick=%.3f"), Now - Since, Frames, ABSCreature::StepTicks,
			ABSCreature::StepTicks > 0 ? ABSCreature::StepSeconds * 1.e6 / ABSCreature::StepTicks : 0.0, ABSCreature::StepSeconds * 1.e3 / Frames);
	}
	Since = Now;
	SinceFrame = GFrameCounter;
	ABSCreature::StepSeconds = 0.0;
	ABSCreature::StepTicks = 0;
}
#endif

void UBSCreatureSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
#if !BS_PUBLIC_BUILD
	LogCreatureCost();
#endif
	const UWorld* World = GetWorld();
	if (!World || !FBSNet::RunsWorldRules(World))
	{
		return;   // online, on a client: the server's bodies come to it (ABSCreature::OnRep_NetKind)
	}
	// Where the players' heroes stand: bodies are made and kept near any of them (one in single player; online, every
	// player on the server).
	TArray<FVector, TInlineAllocator<8>> Eyes;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* Controller = It->Get();
		if (const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr)
		{
			Eyes.Add(Pawn->GetActorLocation());
		}
	}
	if (Eyes.Num() == 0)
	{
		return;
	}
	auto NearestSquared = [&Eyes](const FVector& At)
	{
		double Best = TNumericLimits<double>::Max();
		for (const FVector& Eye : Eyes)
		{
			Best = FMath::Min(Best, FVector::DistSquared2D(At, Eye));
		}
		return Best;
	};
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();

	// On the zone the design's camps are there when play begins.
	if (!bStartChecked)
	{
		bStartChecked = true;
		const FString MapName = World->GetMapName();
		for (const FString& Word : Settings->CampMaps)
		{
			if (!Word.IsEmpty() && MapName.Contains(Word))
			{
				StartDesignCamps();
				break;
			}
		}
	}

	const double Now = World->GetTimeSeconds();
	if (Now < NextLook || Camps.Num() == 0)
	{
		return;
	}
	NextLook = Now + 0.25;
	const double Near = FMath::Square(static_cast<double>(Settings->CreatureRadius));
	const double Far = Near * FMath::Square(static_cast<double>(Settings->CreatureRadiusSlack));
	// Bodies that are wanted, with how far their homes are: made after the look, the nearest first.
	struct FWanted
	{
		double DistanceSquared = 0.0;
		int32 Camp = INDEX_NONE;
		int32 Slot = INDEX_NONE;
	};
	TArray<FWanted> Wanted;
	// Where the heroes stand, once for the whole look (the creatures' tiers).
	TArray<FVector> Heroes;
	const UBSCombatSubsystem* CombatSystem = UBSCombatSubsystem::Get(this);
	const bool HeroesKnown = CombatSystem != nullptr;
	if (CombatSystem)
	{
		CombatSystem->GetHeroPositions(Heroes);
	}

	for (FBSCreatureCampState& Camp : Camps)
	{
		// A camp wholly out of reach has nothing to do but count its timers.
		const bool bCampNear = NearestSquared(Camp.Centre) <= FMath::Square(static_cast<double>(Settings->CreatureRadius * Settings->CreatureRadiusSlack + Camp.Radius));
		if (Camp.bHerd && Now >= Camp.NextHerdRun)
		{
			Camp.NextHerdRun = Now + FMath::FRandRange(Settings->HerdRunMinSeconds, FMath::Max(Settings->HerdRunMaxSeconds, Settings->HerdRunMinSeconds));
			if (bCampNear)
			{
				StartHerdRun(Camp);
			}
		}
		for (FBSCreatureSlot& Slot : Camp.Slots)
		{
			ABSCreature* Body = Slot.Body.Get();
			if (Slot.bDead)
			{
				if (Body && Now >= Slot.CorpseUntil)
				{
					Body->Destroy();   // the corpse is taken away
					Slot.Body = nullptr;
				}
				if (Slot.bBossNoticePending && Slot.RespawnAt - Now <= ABSGameState::Rule(this, TEXT("wb_announce"), 10) * 60.0)
				{
					Slot.bBossNoticePending = false;
					if (ABSGameState::Rule(this, TEXT("wb_enabled"), 0) && ABSGameState::Rule(this, TEXT("wb_announce"), 10) > 0)
						if (auto* Realm = UBSNetRealm::Get(this)) Realm->Announce(TEXT("Cragback returns soon at the Grounded Rock."));
				}
				if (Now >= Slot.RespawnAt)
				{
					// A new one, somewhere else in the camp.
					if (ABSCreature* Corpse = Slot.Body.Get())
					{
						Corpse->Destroy();
					}
					Slot.Body = nullptr;
					Slot.bDead = false;
					Slot.bPlaced = false;
					Slot.Home = HomeFor(Camp, static_cast<int32>(&Slot - Camp.Slots.GetData()));
					if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
					{
						Combat->Note(FString::Printf(TEXT("%s: a new one is due in its camp"), *Camp.CreatureId.ToString()));
					}
				}
				continue;
			}
			if (!Body)
			{
				if (bCampNear && Now >= Slot.RetryAt)
				{
					const double HomeSquared = NearestSquared(Slot.Home);
					if (HomeSquared <= Near)
					{
						Wanted.Add({ HomeSquared, static_cast<int32>(&Camp - Camps.GetData()), static_cast<int32>(&Slot - Camp.Slots.GetData()) });
					}
				}
			}
			else if (NearestSquared(Body->GetActorLocation()) > Far && !Body->GetCombat()->IsInCombat() && !Body->GetFollowed())
			{
				Body->Destroy();   // out of sight: back to a count
				Slot.Body = nullptr;
			}
			else
			{
				Body->UpdateTier(HeroesKnown ? &Heroes : nullptr, Eyes);
			}
		}
	}

	// The nearest first. Far out one body a look is enough, and nobody sees it come. Close to the player (he came back
	// to life here, his saved place is here, a test put him here) the camp is whole within a look or two: before
	// 30 Nov 2026 the bodies came one each quarter second in the camps' own order, and Foreman Brugga, the last of
	// the Crag's eleven, was not in the level for the first seconds.
	if (Wanted.Num() > 0)
	{
		Wanted.Sort([](const FWanted& A, const FWanted& B) { return A.DistanceSquared < B.DistanceSquared; });
		const double Close = FMath::Square(static_cast<double>(Settings->CreatureNearRadius));
		int32 Budget = FMath::Max(Settings->CreatureSpawnsPerFrame, 1);
		int32 CloseBudget = FMath::Max(Settings->CreatureNearSpawns, 1);
		for (const FWanted& Want : Wanted)
		{
			const bool bClose = Want.DistanceSquared <= Close;
			int32& Left = bClose ? CloseBudget : Budget;
			if (Left <= 0)
			{
				if (!bClose)
				{
					break;   // sorted: every one after this is as far or farther
				}
				continue;
			}
			--Left;
			SpawnBody(Camps[Want.Camp], Camps[Want.Camp].Slots[Want.Slot]);
		}
	}

	// Wolves howl while the sun stands low (wolf-001).
	TickHowls(Now);

	// A camp made once for a quest is gone when its last one is dead and its last corpse has been taken away.
	Camps.RemoveAll([](const FBSCreatureCampState& Camp)
	{
		return Camp.bOnce && !Camp.Slots.ContainsByPredicate([](const FBSCreatureSlot& Slot) { return !Slot.bDead || Slot.Body.IsValid(); });
	});
}

float UBSCreatureSubsystem::GetSunDegrees(double Now)
{
	if (Now < NextSunLook)
	{
		return SunDegrees;
	}
	NextSunLook = Now + 5.0;
	SunDegrees = 90.f;
	for (TActorIterator<ADirectionalLight> It(GetWorld()); It; ++It)
	{
		// (As the light's own code finds it: the light used as the atmosphere's sun. Its pitch is minus the sun's height.)
		const UDirectionalLightComponent* Light = It->FindComponentByClass<UDirectionalLightComponent>();
		if (Light && Light->IsUsedAsAtmosphereSunLight())
		{
			SunDegrees = -FRotator::NormalizeAxis(Light->GetComponentRotation().Pitch);
			break;
		}
	}
	return SunDegrees;
}

void UBSCreatureSubsystem::TickHowls(double Now)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	if (!Combat)
	{
		return;
	}
	bool bLow = false;
	bool bLooked = false;
	for (FBSCreatureCampState& Camp : Camps)
	{
		const FBSCreatureSpec* Kind = Combat->GetData().FindCreature(Camp.CreatureId);
		if (!Kind || !Kind->bHowls || Camp.bOnce)
		{
			continue;
		}
		if (!bLooked)
		{
			bLooked = true;
			bLow = GetSunDegrees(Now) < Settings->HowlSunBelow;
		}
		if (!bLow)
		{
			Camp.NextHowl = 0.0;   // by day nothing is due; the first howl comes a little after the sun goes down
			continue;
		}
		if (Camp.NextHowl <= 0.0)
		{
			Camp.NextHowl = Now + FMath::FRandRange(5.0, 25.0);
			continue;
		}
		if (Now < Camp.NextHowl)
		{
			continue;
		}
		Camp.NextHowl = Now + FMath::FRandRange(Settings->HowlMinSeconds, FMath::Max(Settings->HowlMaxSeconds, Settings->HowlMinSeconds));
		// Those of the camp at peace with a body: one begins, the others answer one after another.
		TArray<ABSCreature*> Peace;
		for (const FBSCreatureSlot& Slot : Camp.Slots)
		{
			ABSCreature* Body = Slot.Body.Get();
			const EBSCreatureState State = Body && !Slot.bDead ? Body->GetState() : EBSCreatureState::Dead;
			if (State == EBSCreatureState::Idle || State == EBSCreatureState::Stroll || State == EBSCreatureState::Watch)
			{
				Peace.Add(Body);
			}
		}
		if (Peace.Num() == 0)
		{
			continue;
		}
		const int32 First = FMath::RandRange(0, Peace.Num() - 1);
		float Delay = 0.f;
		for (int32 Index = 0; Index < Peace.Num(); ++Index)
		{
			Peace[(First + Index) % Peace.Num()]->AskHowl(Delay);
			Delay += FMath::FRandRange(1.0f, 2.2f);
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %d of %s howl at x=%.0f y=%.0f (the sun %.1f degrees up)"), Peace.Num(), *Camp.CreatureId.ToString(), Camp.Centre.X, Camp.Centre.Y, SunDegrees);
	}
}

int32 UBSCreatureSubsystem::HurryBack(FName CreatureId, float Seconds, int32 Most)
{
	const UWorld* World = GetWorld();
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	const FBSCreatureSpec* Spec = Combat ? Combat->GetData().FindCreature(CreatureId) : nullptr;
	if (!World || !Spec || Most <= 0)
	{
		return 0;
	}
	const double Now = World->GetTimeSeconds();
	if (const double* Last = HurriedAt.Find(CreatureId); Last && Now - *Last < Spec->RespawnSeconds)
	{
		return 0;   // hurried once already in its own time: now it comes when it comes
	}
	const double Latest = Now + FMath::Max(Seconds, 0.f);
	int32 Hurried = 0;
	for (FBSCreatureCampState& Camp : Camps)
	{
		if (Camp.CreatureId != CreatureId)
		{
			continue;
		}
		for (FBSCreatureSlot& Slot : Camp.Slots)
		{
			if (Slot.bDead && Slot.RespawnAt > Latest && Hurried < Most)
			{
				Slot.RespawnAt = Latest;
				Slot.CorpseUntil = FMath::Min(Slot.CorpseUntil, Latest);
				++Hurried;
			}
		}
	}
	if (Hurried > 0)
	{
		HurriedAt.Add(CreatureId, Now);
		UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %s is wanted by a quest: %d dead of them are due again within %.0f s"), *CreatureId.ToString(), Hurried, Seconds);
	}
	return Hurried;
}

void UBSCreatureSubsystem::SetSaving(bool bOn)
{
	ABSCreature::bSaving = bOn;
	for (FBSCreatureCampState& Camp : Camps)
	{
		for (FBSCreatureSlot& Slot : Camp.Slots)
		{
			if (ABSCreature* Body = Slot.Body.Get())
			{
				Body->ApplySaving();
			}
		}
	}
}

void UBSCreatureSubsystem::LogStatus() const
{
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	int32 Alive = 0;
	int32 Dead = 0;
	int32 Bodies = 0;
	int32 Still = 0;
	int32 Tiers[3] = { 0, 0, 0 };
	for (const FBSCreatureCampState& Camp : Camps)
	{
		for (const FBSCreatureSlot& Slot : Camp.Slots)
		{
			Alive += Slot.bDead ? 0 : 1;
			Dead += Slot.bDead ? 1 : 0;
			Bodies += Slot.Body.IsValid() ? 1 : 0;
			Still += (Slot.Body.IsValid() && Slot.Body->IsStandingStill()) ? 1 : 0;
			if (Slot.Body.IsValid())
			{
				Tiers[FMath::Clamp(Slot.Body->GetTier(), 0, 2)]++;
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSCreatures: %d camps, %d alive, %d dead and waiting, %d bodies in the level | bodies_made=%d worst_body_ms=%.2f | brain_us_per_body_tick=%.2f over %lld ticks | saving=%d standing_still=%d | awake=%d slow=%d asleep=%d"),
		Camps.Num(), Alive, Dead, Bodies, BodiesMade, WorstBodyMs, ABSCreature::BrainTicks > 0 ? ABSCreature::BrainSeconds * 1.e6 / ABSCreature::BrainTicks : 0.0, ABSCreature::BrainTicks, ABSCreature::bSaving ? 1 : 0, Still,
		Tiers[0], Tiers[1], Tiers[2]);
	// The brains' time is counted from one status line to the next.
	ABSCreature::BrainSeconds = 0.0;
	ABSCreature::BrainTicks = 0;
	for (const FBSCreatureCampState& Camp : Camps)
	{
		for (const FBSCreatureSlot& Slot : Camp.Slots)
		{
			const ABSCreature* Body = Slot.Body.Get();
			if (Slot.bDead)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSCreatures   %s: dead, %s, back in %.0f s"), *Camp.CreatureId.ToString(), Body ? TEXT("its body lies there") : TEXT("its body is gone"), Slot.RespawnAt - Now);
			}
			else if (Body)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSCreatures   %s | %s, stance %s, %s | x=%.0f y=%.0f, %.0f cm from home, %.0f cm/s"), *UBSCombatSubsystem::Describe(Body->GetCombat()),
					ABSCreature::StateWord(Body->GetState()), *Body->GetStance().ToString(), *Body->DescribeBody(), Body->GetActorLocation().X, Body->GetActorLocation().Y,
					FVector::Dist2D(Body->GetActorLocation(), Body->GetHome()), Body->GetVelocity().Size2D());
			}
		}
	}
}

void UBSCreatureSubsystem::LogGrounds() const
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	UE_LOG(LogBrokenSky, Display, TEXT("BSCombatGrounds: %d camps"), Camps.Num());
	for (const FBSCreatureCampState& Camp : Camps)
	{
		int32 Bodies = 0;
		int32 Dead = 0;
		for (const FBSCreatureSlot& Slot : Camp.Slots)
		{
			Bodies += (Slot.Body.IsValid() && !Slot.bDead) ? 1 : 0;
			Dead += Slot.bDead ? 1 : 0;
		}
		const FBSCreatureSpec* Kind = Combat ? Combat->GetData().FindCreature(Camp.CreatureId) : nullptr;
		UE_LOG(LogBrokenSky, Display, TEXT("BSCombatGrounds   %s (level %d) at %s, x=%.0f y=%.0f, %.0f m round: %d live there%s, %d with a body now, %d dead; %d homes looked at on the ground%s%s%s"),
			*Camp.CreatureId.ToString(), Kind ? Kind->Level : 0, Camp.Place.IsNone() ? TEXT("a test's place") : *Camp.Place.ToString(), Camp.Centre.X, Camp.Centre.Y, Camp.Radius / 100.f, Camp.Slots.Num(),
			Camp.bPairs ? TEXT(" in pairs") : TEXT(""), Bodies, Dead, Camp.Placed,
			Camp.Placed > 0 ? *FString::Printf(TEXT(", ground from %.0f to %.0f cm"), Camp.LowZ, Camp.HighZ) : TEXT(""),
			Camp.Moved > 0 ? *FString::Printf(TEXT(", %d moved off %s (%d found no better place)"), Camp.Moved, *Camp.MovedWhy, Camp.Unfit) : TEXT(""),
			Camp.Spacing > 0.f ? *FString::Printf(TEXT(", %.0f m apart where there is room"), Camp.Spacing / 100.f) : TEXT(""));
	}
}

int32 UBSCreatureSubsystem::EngageAll(FName CreatureId, const FVector& Origin, float Radius, UBSCombatComponent* Target)
{
	TArray<ABSCreature*> Round;
	GetCreaturesNear(Origin, Radius, Round);
	int32 Called = 0;
	for (ABSCreature* Body : Round)
	{
		if (Target && (CreatureId.IsNone() || Body->GetCreatureId() == CreatureId))
		{
			Body->EngageNow(Target);
			++Called;
		}
	}
	return Called;
}

// ------------------------------------------------------------------------------------------------ a follower's news

FString UBSCreatureSubsystem::FollowerLine(const FString& Name, EBSFollowWay Way)
{
	switch (Way)
	{
	case EBSFollowWay::Lost: return BSFMT("{Name} has fallen behind and stopped. Go back for it.", { TEXT("Name"), Name });
	case EBSFollowWay::WaitsForRider: return BSFMT("{Name} will not follow a rider. Lead it on foot.", { TEXT("Name"), Name });
	default: return BSFMT("{Name} is with you again.", { TEXT("Name"), Name });
	}
}

void UBSCreatureSubsystem::NoteFollower(const ABSCreature* Creature, const UBSCombatComponent* Leader, EBSFollowWay Way, float Distance)
{
	if (!Creature || !Creature->GetCombat())
	{
		return;
	}
	const FString Name = Creature->GetCombat()->GetUnitName();
	const FString Line = FollowerLine(Name, Way);
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const bool bPlayers = Controller && Leader && Leader->GetOwner() && Leader->GetOwner() == Controller->GetPawn();
	UE_LOG(LogBrokenSky, Display, TEXT("Creatures: a follower's news, %.0f cm from %s%s: %s"), Distance, Leader ? *Leader->GetUnitName() : TEXT("nobody"), bPlayers ? TEXT(" (on the screen)") : TEXT(""), *Line);
	OnFollowerNews.Broadcast(Creature, Leader, Way);
	if (bPlayers)
	{
		ShowFollowerNews(Creature->GetCreatureId(), Name, Way);
	}
}

void UBSCreatureSubsystem::ShowFollowerNews(FName CreatureId, const FString& Name, EBSFollowWay Way)
{
	if (UBSUISubsystem* Interface = UBSUISubsystem::Get(this))
	{
		if (Way == EBSFollowWay::With)
		{
			// Its icon by its kind (the interface's settings, CreatureIcons): the lamb's own picture. A creature with
			// none shows no icon and no empty frame, and the log says so.
			const FName* Icon = UBSUISettings::Get()->CreatureIcons.Find(CreatureId);
			Interface->ShowToast(Name, BSLOC("is with you again"), Icon ? *Icon : FName(NAME_None), 3.f);
		}
		else
		{
			Interface->ShowError(FollowerLine(Name, Way));
		}
	}
}
