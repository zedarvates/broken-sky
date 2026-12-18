#include "BSFarTrees.h"
#include "BrokenSky.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Crc.h"
#include "TimerManager.h"
#include "UObject/UObjectIterator.h"

namespace
{
	const FName FoliageActor(TEXT("InstancedFoliageActor"));

	/** How many of a component's trees a stamp looks at, and which: the first, the last and those spread evenly between. */
	const int32 StampSamples = 8;

	int32 SampleIndex(int32 Sample, int32 Samples, int32 Count)
	{
		return Samples > 1 ? static_cast<int32>((static_cast<int64>(Sample) * (Count - 1)) / (Samples - 1)) : 0;
	}
}

ABSFarTrees::ABSFarTrees()
{
	// Every frame, but little: a few dozen numbers compared (Follow). Also while the game is paused: the settings
	// window may be open then, and the trees behind it must follow what it sets. The slow look has its own timer.
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	// Throttle cull-distance polling to 5 Hz instead of every frame (Mission M10 CPU budget).
	PrimaryActorTick.TickInterval = 0.2f;
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Root->SetMobility(EComponentMobility::Static);
	SetRootComponent(Root);
	MeshNameStarts.Add(TEXT("SM_Tree_"));
	bNetLoadOnClient = true;
	bReplicates = false;
	SetCanBeDamaged(false);
}

void ABSFarTrees::BeginPlay()
{
	Super::BeginPlay();
	UWorld* World = GetWorld();
	// A dedicated server draws nothing, and where a tree stands and blocks is the foliage's alone.
	if (!World || !World->IsGameWorld() || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	// The slow look runs for every such actor: one that rests takes the work over when the one that works is gone.
	World->GetTimerManager().SetTimer(LookTimer, FTimerDelegate::CreateWeakLambda(this, [this]() { LookThrough(); }), FMath::Max(CheckSeconds, 0.1f), true);
	LookThrough();
	if (bWorking)
	{
		Follow();
		UE_LOG(LogBrokenSky, Display, TEXT("BSFarTrees: %s"), *Describe());
	}
}

void ABSFarTrees::EndPlay(const EEndPlayReason::Type Reason)
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(LookTimer);
	}
	if (bWorking)
	{
		FWorldDelegates::LevelAddedToWorld.Remove(LevelAddedHandle);
		FWorldDelegates::LevelRemovedFromWorld.Remove(LevelRemovedHandle);
		FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.Remove(InstancesHandle);
	}
	for (FBSFarTreeKind& Kind : Kinds)
	{
		DropCopy(Kind);
	}
	Kinds.Reset();
	bWorking = false;
	Super::EndPlay(Reason);
}

void ABSFarTrees::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bWorking)
	{
		Follow();
	}
}

ABSFarTrees* ABSFarTrees::Find(const UWorld* World)
{
	ABSFarTrees* First = nullptr;
	if (World)
	{
		for (TActorIterator<ABSFarTrees> It(World); It; ++It)
		{
			if (It->bWorking)
			{
				return *It;
			}
			First = First ? First : *It;
		}
	}
	return First;
}

bool ABSFarTrees::TryToWork()
{
	if (bWorking)
	{
		return true;
	}
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	// Two of these would each copy every tree. Whichever works already keeps the work, in whatever order the world
	// hands its actors out; this one rests and asks again at every slow look, so that it takes over when that one goes.
	for (TActorIterator<ABSFarTrees> It(World); It; ++It)
	{
		if (*It != this && It->bWorking)
		{
			if (!bSaidResting)
			{
				bSaidResting = true;
				UE_LOG(LogBrokenSky, Warning, TEXT("BSFarTrees: %s rests: %s draws this world's far trees already, and only one may"), *GetName(), *It->GetName());
			}
			return false;
		}
	}
	bWorking = true;
	LevelAddedHandle = FWorldDelegates::LevelAddedToWorld.AddUObject(this, &ABSFarTrees::OnLevelChanged);
	LevelRemovedHandle = FWorldDelegates::LevelRemovedFromWorld.AddUObject(this, &ABSFarTrees::OnLevelChanged);
	InstancesHandle = FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.AddUObject(this, &ABSFarTrees::OnInstancesChanged);
	SetActorTickEnabled(true);
	return true;
}

bool ABSFarTrees::IsTreeMesh(const UHierarchicalInstancedStaticMeshComponent* Component) const
{
	const AActor* Holder = Component ? Component->GetOwner() : nullptr;
	const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
	if (!Holder || !Mesh || Holder->GetClass()->GetFName() != FoliageActor)
	{
		return false;
	}
	// (Asked for every known component in every frame: a mesh's answer is kept by its name.)
	const FName Key = Mesh->GetFName();
	if (const bool* Known = TreeNames.Find(Key))
	{
		return *Known;
	}
	bool bTree = false;
	const FString Name = Key.ToString();
	for (const FString& Start : MeshNameStarts)
	{
		if (!Start.IsEmpty() && Name.StartsWith(Start, ESearchCase::CaseSensitive))
		{
			bTree = true;
			break;
		}
	}
	TreeNames.Add(Key, bTree);
	return bTree;
}

bool ABSFarTrees::IsTree(const UHierarchicalInstancedStaticMeshComponent* Component) const
{
	return Component && Component->GetWorld() == GetWorld() && Component->IsRegistered() && IsTreeMesh(Component);
}

bool ABSFarTrees::Wanted(const UHierarchicalInstancedStaticMeshComponent* Near) const
{
	// A copy is wanted where the level's trees end before the copies do. No end (Epic): the trees are drawn all the way.
	const int32 End = Near->InstanceEndCullDistance;
	return End > 0 && End < EndCm && Near->GetInstanceCount() > 0;
}

uint32 ABSFarTrees::StampOf(const UHierarchicalInstancedStaticMeshComponent* Near) const
{
	// What a copy is made from, in one number: how many trees, which mesh, the seeds of the per-instance random
	// number, the materials laid over the mesh's own, and where eight of the trees stand, how they are turned and
	// how big they are (the first, the last and six between).
	const int32 Count = Near->GetInstanceCount();
	uint32 Stamp = HashCombine(GetTypeHash(Count), GetTypeHash(Near->GetStaticMesh()));
	Stamp = HashCombine(Stamp, GetTypeHash(Near->InstancingRandomSeed));
	for (const FInstancedStaticMeshRandomSeed& Seed : Near->AdditionalRandomSeeds)
	{
		Stamp = HashCombine(Stamp, HashCombine(GetTypeHash(Seed.StartInstanceIndex), GetTypeHash(Seed.RandomSeed)));
	}
	for (int32 Slot = 0; Slot < Near->GetNumOverrideMaterials(); ++Slot)
	{
		Stamp = HashCombine(Stamp, GetTypeHash(Near->OverrideMaterials[Slot].Get()));
	}
	const int32 Samples = FMath::Min(Count, StampSamples);
	for (int32 Sample = 0; Sample < Samples; ++Sample)
	{
		FTransform Transform = FTransform::Identity;
		if (Near->GetInstanceTransform(SampleIndex(Sample, Samples, Count), Transform, /*bWorldSpace*/ true))
		{
			const FQuat Turn = Transform.GetRotation();
			Stamp = HashCombine(Stamp, GetTypeHash(Transform.GetLocation()));
			Stamp = HashCombine(Stamp, FCrc::MemCrc32(&Turn, sizeof(Turn)));
			Stamp = HashCombine(Stamp, GetTypeHash(Transform.GetScale3D()));
		}
	}
	return Stamp;
}

bool ABSFarTrees::SameSamples(const UHierarchicalInstancedStaticMeshComponent* Near, const UInstancedStaticMeshComponent* Far) const
{
	// The copy's own trees against the foliage's, at the places a stamp looks at: read from both components.
	const int32 Count = Near->GetInstanceCount();
	if (Far->GetInstanceCount() != Count)
	{
		return false;
	}
	const int32 Samples = FMath::Min(Count, StampSamples);
	for (int32 Sample = 0; Sample < Samples; ++Sample)
	{
		const int32 Index = SampleIndex(Sample, Samples, Count);
		FTransform Theirs = FTransform::Identity;
		FTransform Ours = FTransform::Identity;
		if (!Near->GetInstanceTransform(Index, Theirs, /*bWorldSpace*/ true) || !Far->GetInstanceTransform(Index, Ours, /*bWorldSpace*/ true)
			|| !Theirs.Equals(Ours, 0.05))
		{
			return false;
		}
	}
	return true;
}

void ABSFarTrees::DropCopy(FBSFarTreeKind& Kind)
{
	if (Kind.Far)
	{
		Kind.Far->DestroyComponent();
		Kind.Far = nullptr;
	}
	Kind.Stamp = 0;
	Kind.bChanged = false;
}

UInstancedStaticMeshComponent* ABSFarTrees::MakeCopy(UHierarchicalInstancedStaticMeshComponent* Near, int32 StartCm)
{
	const int32 Count = Near->GetInstanceCount();
	TArray<FTransform> Transforms;
	Transforms.Reserve(Count);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		// Every tree in the component's own order: the per-instance random number goes by the order. A tree that
		// cannot be read would stand at the world's middle: no copy is made then (the caller tries again later).
		FTransform Transform = FTransform::Identity;
		if (!Near->GetInstanceTransform(Index, Transform, /*bWorldSpace*/ true))
		{
			return nullptr;
		}
		Transforms.Add(Transform);
	}
	UInstancedStaticMeshComponent* Far = NewObject<UInstancedStaticMeshComponent>(this, NAME_None, RF_Transient);
	Far->SetMobility(EComponentMobility::Static);
	Far->SetStaticMesh(Near->GetStaticMesh());
	for (int32 Slot = 0; Slot < Near->GetNumOverrideMaterials(); ++Slot)
	{
		if (UMaterialInterface* Material = Near->OverrideMaterials[Slot])
		{
			Far->SetMaterial(Slot, Material);
		}
	}
	// Simpler than the tree it stands for: no collision, no shadow, no sway, no part of the lit scene's fields.
	Far->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Far->SetGenerateOverlapEvents(false);
	Far->SetCanEverAffectNavigation(false);
	Far->SetCastShadow(false);
	Far->bAffectDistanceFieldLighting = false;
	Far->bAffectDynamicIndirectLighting = false;
	Far->bVisibleInRayTracing = false;
	Far->bReceivesDecals = false;
	Far->bEvaluateWorldPositionOffset = false;
	// The tree's own tint and shape: the same seeds over the same order give every tree the same random number.
	Far->InstancingRandomSeed = Near->InstancingRandomSeed;
	Far->AdditionalRandomSeeds = Near->AdditionalRandomSeeds;
	// From where the level's tree ends, to farther than any view (no fade between: start and end of the fade are one).
	Far->InstanceMinDrawDistance = StartCm;
	Far->InstanceStartCullDistance = EndCm;
	Far->InstanceEndCullDistance = EndCm;
	Far->SetupAttachment(GetRootComponent());
	Far->RegisterComponent();
	Far->AddInstances(Transforms, /*bShouldReturnIndices*/ false, /*bWorldSpace*/ true, /*bUpdateNavigation*/ false);
	return Far;
}

void ABSFarTrees::LookThrough()
{
	if (!TryToWork())
	{
		return;
	}
	for (TObjectIterator<UHierarchicalInstancedStaticMeshComponent> It; It; ++It)
	{
		UHierarchicalInstancedStaticMeshComponent* Near = *It;
		if (IsTree(Near) && !Kinds.ContainsByPredicate([Near](const FBSFarTreeKind& Kind) { return Kind.Near.Get() == Near; }))
		{
			Kinds.AddDefaulted_GetRef().Near = Near;
		}
	}
	for (FBSFarTreeKind& Kind : Kinds)
	{
		// A copy that could not be made is tried again now; a known component's trees against what its copy was made from.
		Kind.bFailed = false;
		const UHierarchicalInstancedStaticMeshComponent* Near = Kind.Near.Get();
		if (Near && Kind.Far && StampOf(Near) != Kind.Stamp)
		{
			Kind.bChanged = true;
		}
	}
}

int32 ABSFarTrees::Follow()
{
	int32 Changed = 0;
	int32 Made = 0;
	int32 MadeTrees = 0;
	int32 Copies = 0;
	int32 Nearest = 0;
	int32 Farthest = 0;
	const double Began = FPlatformTime::Seconds();
	for (int32 Index = Kinds.Num() - 1; Index >= 0; --Index)
	{
		FBSFarTreeKind& Kind = Kinds[Index];
		UHierarchicalInstancedStaticMeshComponent* Near = Kind.Near.Get();
		// Gone for good (its level left, it was destroyed): its copy and its entry go with it.
		if (!Near || Near->GetWorld() != GetWorld())
		{
			Changed += Kind.Far ? 1 : 0;
			DropCopy(Kind);
			Kinds.RemoveAtSwap(Index);
			continue;
		}
		// Away for a while (unregistered, to be registered again): nothing of it is drawn, so nothing of the copy; the
		// entry stays, and the copy comes back in the frame the component does.
		if (!Near->IsRegistered())
		{
			Changed += Kind.Far ? 1 : 0;
			DropCopy(Kind);
			continue;
		}
		// Registered and no longer a tree's (another mesh was put on it): the copy and the entry go.
		if (!IsTreeMesh(Near))
		{
			Changed += Kind.Far ? 1 : 0;
			DropCopy(Kind);
			Kinds.RemoveAtSwap(Index);
			continue;
		}
		if (!Wanted(Near))
		{
			Changed += Kind.Far ? 1 : 0;
			DropCopy(Kind);
			continue;
		}
		const int32 End = Near->InstanceEndCullDistance;
		// The copy is no longer what it should be: unregistered behind this actor's back, or the foliage changed under
		// it (trees added, taken away or moved, another mesh, seed or material). It is made again.
		if (Kind.Far && (!Kind.Far->IsRegistered() || Kind.bChanged || Kind.Far->GetInstanceCount() != Near->GetInstanceCount()
			|| Kind.Far->GetStaticMesh() != Near->GetStaticMesh()))
		{
			DropCopy(Kind);
			++Changed;
		}
		if (!Kind.Far)
		{
			// (One that failed waits for the slow look or for the trees to change: reading every tree again in every
			// frame for one tree that cannot be read would cost the game thread for nothing.)
			if (Kind.bFailed)
			{
				continue;
			}
			Kind.Far = MakeCopy(Near, End);
			Kind.bChanged = false;
			if (!Kind.Far)
			{
				Kind.bFailed = true;
				continue;
			}
			Kind.Stamp = StampOf(Near);
			++Changed;
			++Made;
			MadeTrees += Kind.Far->GetInstanceCount();
		}
		else if (Kind.Far->InstanceMinDrawDistance != End)
		{
			Kind.Far->InstanceMinDrawDistance = End;
			Kind.Far->MarkRenderStateDirty();
			++Changed;
		}
		++Copies;
		Nearest = Copies == 1 ? End : FMath::Min(Nearest, End);
		Farthest = FMath::Max(Farthest, End);
	}
	if (Changed > 0)
	{
		// (Only what this look counted itself: the whole world is not looked through again in the frame of a switch.)
		UE_LOG(LogBrokenSky, Display, TEXT("BSFarTrees: followed in %.1f ms: %d changes, %d copies made with %d trees; now %d copies of %d known kinds, drawn from %d cm%s"),
			(FPlatformTime::Seconds() - Began) * 1000.0, Changed, Made, MadeTrees, Copies, Kinds.Num(), Nearest,
			Nearest == Farthest ? TEXT("") : *FString::Printf(TEXT(" to %d cm by kind"), Farthest));
	}
	return Changed;
}

void ABSFarTrees::OnLevelChanged(ULevel* Level, UWorld* World)
{
	if (bWorking && World == GetWorld())
	{
		LookThrough();
		Follow();
	}
}

void ABSFarTrees::OnInstancesChanged(UInstancedStaticMeshComponent* Component, TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates)
{
	// (Told by the engine for every instanced component of the game, this actor's own copies among them. Only on the
	// game thread is the list of kinds touched; a change told from elsewhere is found by the slow look's stamp.)
	if (!bWorking || !Component || !IsInGameThread())
	{
		return;
	}
	for (FBSFarTreeKind& Kind : Kinds)
	{
		if (Kind.Near.Get() == Component)
		{
			Kind.bChanged = true;
			Kind.bFailed = false;
			return;
		}
	}
}

void ABSFarTrees::Count(int32& OutKinds, int32& OutTrees, int32& OutCopies, int32& OutCopied, int32& OutNearestStart, int32& OutFarthestStart, int32& OutWrong) const
{
	OutKinds = OutTrees = OutCopies = OutCopied = OutNearestStart = OutFarthestStart = OutWrong = 0;
	// Read from the world itself, not from what this actor believes: every tree component of the level's foliage.
	for (TObjectIterator<UHierarchicalInstancedStaticMeshComponent> It; It; ++It)
	{
		const UHierarchicalInstancedStaticMeshComponent* Near = *It;
		if (!IsTree(Near))
		{
			continue;
		}
		++OutKinds;
		OutTrees += Near->GetInstanceCount();
		const FBSFarTreeKind* Kind = Kinds.FindByPredicate([Near](const FBSFarTreeKind& Each) { return Each.Near.Get() == Near; });
		const UInstancedStaticMeshComponent* Far = Kind ? Kind->Far.Get() : nullptr;
		const bool bHas = Far && Far->IsRegistered();
		if (Wanted(Near))
		{
			if (!bHas || Kind->bChanged || Kind->bFailed || Far->InstanceMinDrawDistance != Near->InstanceEndCullDistance
				|| Far->GetStaticMesh() != Near->GetStaticMesh() || Kind->Stamp != StampOf(Near) || !SameSamples(Near, Far))
			{
				++OutWrong;
			}
		}
		else if (Far)
		{
			++OutWrong;
		}
	}
	for (const FBSFarTreeKind& Kind : Kinds)
	{
		if (Kind.Far && Kind.Far->IsRegistered())
		{
			++OutCopies;
			OutCopied += Kind.Far->GetInstanceCount();
			const int32 Start = Kind.Far->InstanceMinDrawDistance;
			OutNearestStart = OutCopies == 1 ? Start : FMath::Min(OutNearestStart, Start);
			OutFarthestStart = FMath::Max(OutFarthestStart, Start);
		}
		// A copy whose foliage component is gone, unregistered or no longer a tree's is wrong too (the loop above did not meet it).
		if (Kind.Far && !IsTree(Kind.Near.Get()))
		{
			++OutWrong;
		}
	}
}

FString ABSFarTrees::Describe() const
{
	int32 AllKinds, Trees, Copies, Copied, Nearest, Farthest, Wrong;
	Count(AllKinds, Trees, Copies, Copied, Nearest, Farthest, Wrong);
	const FString Odd = FString::Printf(TEXT("%s%s"), Wrong > 0 ? *FString::Printf(TEXT("; %d kinds are NOT as they should be"), Wrong) : TEXT(""),
		bWorking ? TEXT("") : TEXT("; this actor rests (another one works, or this is a server)"));
	if (Copies == 0)
	{
		return FString::Printf(TEXT("%d kinds of tree with %d trees in the level's foliage; no far copies%s"), AllKinds, Trees, *Odd);
	}
	return FString::Printf(TEXT("%d kinds of tree with %d trees in the level's foliage; %d kinds have a far copy (%d trees), drawn from %d cm%s%s"),
		AllKinds, Trees, Copies, Copied, Nearest, Nearest == Farthest ? TEXT("") : *FString::Printf(TEXT(" to %d cm by kind"), Farthest), *Odd);
}
