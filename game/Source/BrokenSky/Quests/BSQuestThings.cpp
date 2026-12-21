// The things of the world a quest names: sky shards and sweetgrass to gather, the sixth chair, the guild ledger,
// the spyglass, the brazier and the lamps to use, the paddock gate where a mount is chosen, the lap's posts to
// ride past, the lost lamb to find and lead. One piece of code for each kind, driven by the design's data
// (places.json "objects", creatures.json, the objectives of quests.json). Part of UBSQuestSubsystem.

#include "BSQuestSubsystem.h"
#include "Engine/World.h"
#include "BSAIPlayerData.h"
#include "BSActionAnimator.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSCreature.h"
#include "BSCreatureSubsystem.h"
#include "BSGameSettings.h"
#include "BSHandWork.h"
#include "BSHeroCharacter.h"
#include "BSMountComponent.h"
#include "BSNpcCharacter.h"
#include "BSNpcSubsystem.h"
#include "BSQuestGate.h"
#include "BSQuestObject.h"
#include "BSQuestSettings.h"
#include "BSSpyglass.h"
#include "BSStableAnimal.h"
#include "BSStableSettings.h"
#include "BSStableSubsystem.h"
#include "BSText.h"
#include "BrokenSky.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/PlayerController.h"
#include "UObject/UObjectIterator.h"
#include "BSKeyMap.h"
#include "BSNet.h"
#include "BSNetBag.h"
#include "BSNetRequests.h"

namespace
{
	const FName ThingCollect(TEXT("collect"));
	const FName ThingInteract(TEXT("interact"));
	const FName ThingGuild(TEXT("guild"));
	const FName ThingChooseMount(TEXT("choose_mount"));
	const FName ThingRide(TEXT("ride"));
	const FName ThingEscort(TEXT("escort"));
	const FName ThingListen(TEXT("listen"));
	/** A thing that is one of the stable's animals to choose from: not an object of the design's data, its body is the stable's. */
	const FName ThingPaddockMount(TEXT("ob_paddock_mount"));

	ACharacter* ThingHero(const UWorld* World)
	{
		const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
		return Controller ? IBSHeroPawn::CharacterOf(Controller->GetPawn()) : nullptr;
	}

	/** "mount_war_boar" as "War Boar". */
	FString ThingPretty(const FString& Id)
	{
		FString Plain = Id;
		Plain.RemoveFromStart(TEXT("mount_"));
		FString Out;
		bool bUpper = true;
		for (const TCHAR Char : Plain)
		{
			if (Char == TEXT('_'))
			{
				Out.AppendChar(TEXT(' '));
				bUpper = true;
				continue;
			}
			Out.AppendChar(bUpper ? FChar::ToUpper(Char) : Char);
			bUpper = false;
		}
		return Out;
	}
}

FName UBSQuestSubsystem::UsedKey(FName ObjectId, int32 Point)
{
	return FName(*FString::Printf(TEXT("%s#%d"), *ObjectId.ToString(), Point));
}

void UBSQuestSubsystem::ForgetUsedThings(const FBSQuestSpec& Quest)
{
	// Found in the comb (22 Nov 2026): Lamps on the Skysteps given up after two lamps kept those two lit and used, so the
	// quest taken again could count four of its six and never be done; a beacon lit and given up went on burning.
	UBSQuestSession* Session = GetSession();
	if (!Session)
	{
		return;
	}
	UBSNpcSubsystem* People = GetPeople();
	for (const FBSQuestStepSpec& Step : Quest.Steps)
	{
		for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
		{
			const FBSQuestObjectSpec* Object = Objective.Type == ThingInteract ? Data.Objects.Find(Objective.TargetId) : nullptr;
			if (!Object)
			{
				continue;
			}
			// Only what this quest itself used (the reviewer, 22 Nov 2026): a point used for another quest stays used; one
			// whose quest is not known (a save of an older build, before its restore) stays with a quest that wants it.
			const FName Other = FindOtherHolder(*Session, Objective.TargetId, Quest.Id);
			int32 Forgotten = 0;
			int32 Kept = 0;
			for (int32 Point = 0; Point < FMath::Max(Object->Points.Num(), 1); ++Point)
			{
				const FName Key = UsedKey(Objective.TargetId, Point);
				if (!Session->UsedPoints.Contains(Key))
				{
					continue;
				}
				const FName Owner = Session->UsedPointQuests.FindRef(Key);
				if (Owner.IsNone() ? !Other.IsNone() : Owner != Quest.Id)
				{
					++Kept;
					continue;
				}
				Session->UsedPoints.Remove(Key);
				Session->UsedPointQuests.Remove(Key);
				++Forgotten;
			}
			if (Forgotten == 0)
			{
				continue;
			}
			// (Online each player sees his own quests' changes, on his own machine: never a server's. ShowServerBook.)
			const bool bUndo = !Object->WorldChange.IsNone() && People && !Served && !IsWorldChangeHeld(Object->WorldChange);
			if (bUndo)
			{
				People->SetWorldState(Object->WorldChange, false);   // its opposite (beacon_dark) comes back with it
			}
			Note(FString::Printf(TEXT("%s given up: %d of %s's points are free again%s%s"), *Quest.Id.ToString(), Forgotten, *Objective.TargetId.ToString(),
				Kept > 0 ? *FString::Printf(TEXT(", %d used for another quest stay used"), Kept) : TEXT(""),
				bUndo ? *FString::Printf(TEXT(", and %s is undone"), *Object->WorldChange.ToString())
					: Object->WorldChange.IsNone() ? TEXT("") : *FString::Printf(TEXT(", and %s stays: something else holds it"), *Object->WorldChange.ToString())));
		}
	}
	NextThings = 0.0;
}

FName UBSQuestSubsystem::FindOtherHolder(const UBSQuestSession& Session, FName ObjectId, FName Except) const
{
	for (const FBSQuestSpec& Quest : Data.Quests)
	{
		if (Quest.Id == Except || !Session.Progress.Contains(Quest.Id))
		{
			continue;   // giving a quest up removes its progress: a quest with progress is in the log or done
		}
		for (const FBSQuestStepSpec& Step : Quest.Steps)
		{
			for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
			{
				if (Objective.TargetId == ObjectId)
				{
					return Quest.Id;
				}
			}
		}
	}
	return NAME_None;
}

bool UBSQuestSubsystem::IsWorldChangeHeld(FName State) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session || State.IsNone())
	{
		return false;
	}
	for (const FBSQuestSpec& Quest : Data.Quests)
	{
		const FBSQuestProgress* Progress = Quest.WorldChange == State ? Session->Progress.Find(Quest.Id) : nullptr;
		if (Progress && Progress->State == EBSQuestState::Done)
		{
			return true;
		}
	}
	for (const TPair<FName, FBSQuestObjectSpec>& Object : Data.Objects)
	{
		if (Object.Value.WorldChange != State)
		{
			continue;
		}
		for (int32 Point = 0; Point < FMath::Max(Object.Value.Points.Num(), 1); ++Point)
		{
			if (Session->UsedPoints.Contains(UsedKey(Object.Key, Point)))
			{
				return true;
			}
		}
	}
	return false;
}

bool UBSQuestSubsystem::IsPointUsed(FName ObjectId, int32 Point) const
{
	const UBSQuestSession* Session = GetSession();
	return Session && Session->UsedPoints.Contains(UsedKey(ObjectId, Point - 1));
}

void UBSQuestSubsystem::ReconcileUsedPoints(UBSQuestSession& Session)
{
	// Found by the reviewer (22 Nov 2026): a save written before the comb's mend (2aece47b) can hold the lamps a quest
	// given up had lit, so that the quest taken again could count four of six, or the brazier it lit, so that the beacon
	// burned for a quest not done. A point kept goes to the quest that wants its thing: first the one it was used for,
	// then any in the log or done.
	TArray<FString> Freed;
	int32 Given = 0;
	for (auto It = Session.UsedPoints.CreateIterator(); It; ++It)
	{
		FString ObjectWord;
		FString PointWord;
		if (!It->ToString().Split(TEXT("#"), &ObjectWord, &PointWord, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
		{
			continue;
		}
		const FName Owner = Session.UsedPointQuests.FindRef(*It);
		if (!Owner.IsNone() && Session.Progress.Contains(Owner))
		{
			continue;
		}
		const FName Holder = FindOtherHolder(Session, FName(*ObjectWord), NAME_None);
		if (Holder.IsNone())
		{
			Freed.Add(It->ToString());
			Session.UsedPointQuests.Remove(*It);
			It.RemoveCurrent();
			continue;
		}
		Session.UsedPointQuests.Add(*It, Holder);
		++Given;
	}
	// A quest in the log holds no more points of a thing than it has counted (given up and taken again in an older build:
	// the lamps of the first time stayed lit). Which of them goes dark does not matter: each lamp counts once.
	for (const TPair<FName, FBSQuestProgress>& Entry : Session.Progress)
	{
		const FBSQuestSpec* Quest = Data.Find(Entry.Key);
		if (!Quest || Entry.Value.State == EBSQuestState::Done)
		{
			continue;
		}
		for (const FBSQuestStepSpec& Step : Quest->Steps)
		{
			for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
			{
				const FBSQuestObjectSpec* Object = Objective.Type == ThingInteract ? Data.Objects.Find(Objective.TargetId) : nullptr;
				if (!Object)
				{
					continue;
				}
				int32 Extra = -Entry.Value.Counts.FindRef(Objective.Id);
				for (int32 Point = 0; Point < FMath::Max(Object->Points.Num(), 1); ++Point)
				{
					const FName Key = UsedKey(Objective.TargetId, Point);
					Extra += Session.UsedPoints.Contains(Key) && Session.UsedPointQuests.FindRef(Key) == Quest->Id ? 1 : 0;
				}
				for (int32 Point = FMath::Max(Object->Points.Num(), 1) - 1; Point >= 0 && Extra > 0; --Point)
				{
					const FName Key = UsedKey(Objective.TargetId, Point);
					if (Session.UsedPoints.Contains(Key) && Session.UsedPointQuests.FindRef(Key) == Quest->Id)
					{
						Session.UsedPoints.Remove(Key);
						Session.UsedPointQuests.Remove(Key);
						Freed.Add(Key.ToString());
						--Extra;
					}
				}
			}
		}
	}
	if (Freed.Num() > 0 || Given > 0)
	{
		Note(FString::Printf(TEXT("the restore: %d used points given to the quest that holds them; %d free again, used for no quest in the log or done: %s"),
			Given, Freed.Num(), Freed.Num() > 0 ? *FString::Join(Freed, TEXT(", ")) : TEXT("none")));
	}
}

int32 UBSQuestSubsystem::FindThing(FName ObjectId, int32 Point) const
{
	for (int32 Index = 0; Index < Things.Num(); ++Index)
	{
		if (Things[Index].Id == ObjectId && Things[Index].Point == Point)
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

bool UBSQuestSubsystem::ThingBodyAt(const FBSQuestThing& Thing, FVector& OutLocation) const
{
	if (const ABSQuestObject* Actor = Thing.Actor.Get())
	{
		OutLocation = Actor->GetActorLocation();
		return true;
	}
	if (const ABSCreature* Creature = Thing.Creature.Get())
	{
		OutLocation = Creature->GetActorLocation();
		return true;
	}
	return false;
}

// ------------------------------------------------------------------------------------------------ placing

void UBSQuestSubsystem::ClearThings()
{
	// (The gate of light stands at a thing by its number: it is stood again after the things are.)
	if (ABSQuestGate* Old = Gate.Get())
	{
		Old->Destroy();
	}
	Gate = nullptr;
	GateThing = INDEX_NONE;
	if (ABSQuestGate* Old = GateAfter.Get())
	{
		Old->Destroy();
	}
	GateAfter = nullptr;
	GateAfterThing = INDEX_NONE;
	for (FBSQuestThing& Thing : Things)
	{
		if (ABSQuestObject* Actor = Thing.Actor.Get())
		{
			Actor->Destroy();
		}
	}
	Things.Reset();
	CloseMountChoice();
}

void UBSQuestSubsystem::RebuildThings()
{
	const UBSNpcSubsystem* People = GetPeople();
	ClearThings();
	if (!People || !EnsureData())
	{
		return;
	}
	ThingsSerial = People->GetFrameSerial();
	// People who were started again (a test's frame, a new level) begin with the world's states as the design has them:
	// what this hero changed is switched on again.
	bWorldStatesPending = true;

	auto Place = [People](FBSQuestThing& Thing)
	{
		const FVector2D At = People->DesignToLevel(Thing.DesignPos);
		Thing.Pos = FVector(At.X, At.Y, 0.0);
	};
	for (const TPair<FName, FBSQuestObjectSpec>& Pair : Data.Objects)
	{
		const FBSQuestObjectSpec& Object = Pair.Value;
		// A glide's rings, the mark to jump from and the ring to land in are no bodies to use (BSQuestGlide.cpp counts the
		// glide itself): each has a mark seen from afar instead, banner poles where the settings stand them.
		if (Object.Kind == TEXT("jump") || Object.Kind == TEXT("glide through") || Object.Kind == TEXT("land"))
		{
			for (int32 Row = 0; Row < Settings->Marks.Num(); ++Row)
			{
				const FBSQuestMark& Mark = Settings->Marks[Row];
				if (Mark.Object != Object.Id)
				{
					continue;
				}
				// Its point: a place of the design's (its middle), or the settings' own.
				FVector2D MarkAt = Mark.At;
				if (!Mark.Place.IsNone())
				{
					const FBSNpcPlace* OnPlace = People->GetData().Places.Find(Mark.Place);
					if (!OnPlace)
					{
						UE_LOG(LogBrokenSky, Warning, TEXT("Quests: the mark %s stands on the place %s, which the design does not have: it is not stood"), *Mark.Name, *Mark.Place.ToString());
						continue;
					}
					MarkAt = OnPlace->Pos;
				}
				const int32 Poles = FMath::Max(1, Mark.Ring);
				// A ring with a middle: the middle is point 0 (its name, marker and ring of light), the poles 1 and on.
				const bool bMiddle = Mark.bMiddle && Mark.Ring > 0;
				if (bMiddle)
				{
					FBSQuestThing Middle;
					Middle.Id = Object.Id;
					Middle.Point = 0;
					Middle.Mark = Row;
					Middle.DesignPos = MarkAt;
					Middle.Yaw = Mark.Yaw;
					Place(Middle);
					Things.Add(Middle);
				}
				for (int32 Pole = 0; Pole < Poles; ++Pole)
				{
					FBSQuestThing Thing;
					Thing.Id = Object.Id;
					Thing.Point = Pole + (bMiddle ? 1 : 0);
					Thing.Mark = Row;
					Thing.DesignPos = MarkAt;
					Thing.Yaw = Mark.Yaw;
					if (Mark.Ring > 0)
					{
						const float Angle = 45.f + 360.f * static_cast<float>(Pole) / static_cast<float>(Poles);
						Thing.DesignPos += FVector2D(FMath::Cos(FMath::DegreesToRadians(Angle)), FMath::Sin(FMath::DegreesToRadians(Angle))) * Mark.RingRadius;
						Thing.Yaw = Angle + 180.f;
					}
					Thing.bHasHeight = Mark.Height != 0.f;
					Thing.Height = Mark.Height;
					Place(Thing);
					Things.Add(Thing);
				}
			}
			continue;
		}
		for (int32 Point = 0; Point < Object.Points.Num(); ++Point)
		{
			FBSQuestThing Thing;
			Thing.Id = Object.Id;
			Thing.Point = Point;
			Thing.DesignPos = Object.Points[Point];
			// A ride's post that stands beside its way: its gate stands across the way at the data's "pass_cm" (lap-001).
			if (Object.Passes.IsValidIndex(Point) && Object.Passes[Point].IsSet())
			{
				Thing.bHasPass = true;
				Thing.DesignPass = Object.Passes[Point].GetValue();
			}
			for (const FBSQuestPointMove& Move : Settings->PointMoves)
			{
				if (Move.Object == Object.Id && Move.Point == Point + 1)
				{
					Thing.DesignPos = Move.To;
					Thing.bHasPass = !Move.PassAt.IsZero();
					Thing.DesignPass = Move.PassAt;
				}
			}
			// The level's layout may stand a thing somewhere else (the chair at the inn's door until the inn has an inside).
			if (Point == 0)
			{
				// (The way beside it was measured for where the move put it: a layout's spot has none.)
				if (People->GetSpot(Object.Id, Thing.DesignPos, Thing.Yaw, Thing.bHasHeight, Thing.Height))
				{
					Thing.bHasPass = false;
				}
			}
			Place(Thing);
			Things.Add(Thing);
		}
	}
	for (const TPair<FName, FBSQuestCreatureSpec>& Pair : Data.Creatures)
	{
		FBSQuestThing Thing;
		Thing.Id = Pair.Key;
		Thing.bCreature = true;
		Thing.DesignPos = Pair.Value.Spawn;
		Place(Thing);
		Things.Add(Thing);
	}
	// The stable's animals a hero may choose: each stands for its own row of the mount choice. Their bodies are the stable's.
	if (const UBSStableSubsystem* Stable = FindMountObjective() ? UBSStableSubsystem::Get(this) : nullptr)
	{
		int32 Point = 0;
		for (int32 Animal = 0; Animal < Stable->GetAnimalCount(); ++Animal)
		{
			FBSStableAnimalView View;
			if (Stable->GetAnimal(Animal, View) && View.bChoice)
			{
				FBSQuestThing Thing;
				Thing.Id = ThingPaddockMount;
				Thing.Point = Point++;
				Thing.Animal = Animal;
				Thing.Pos = View.Feet;
				Thing.bGrounded = View.bThere;
				Things.Add(Thing);
			}
		}
	}
	// Animals that are quest objects (the granny's pigs, quests-002): the n-th animal of an object's rows is its n-th point.
	if (const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this))
	{
		TMap<FName, int32> Seen;
		for (int32 Animal = 0; Animal < Stable->GetAnimalCount(); ++Animal)
		{
			FBSStableAnimalView View;
			if (!Stable->GetAnimal(Animal, View) || View.Thing.IsNone())
			{
				continue;
			}
			const int32 Point = Seen.FindOrAdd(View.Thing)++;
			FBSQuestThing* Bound = Things.FindByPredicate([&View, Point](const FBSQuestThing& Thing) { return Thing.Id == View.Thing && Thing.Point == Point; });
			if (!Bound)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Quests: the animal %s is the object %s's point %d, which the design has not"), *View.Id.ToString(), *View.Thing.ToString(), Point + 1);
				continue;
			}
			Bound->Animal = Animal;
			if (View.bThere)
			{
				Bound->Pos = View.Feet;
				Bound->bGrounded = true;
			}
		}
	}
	Things.StableSort([](const FBSQuestThing& A, const FBSQuestThing& B) { return A.Id.ToString() < B.Id.ToString() || (A.Id == B.Id && A.Point < B.Point); });
	UE_LOG(LogBrokenSky, Display, TEXT("Quests: %d things of %d kinds placed in the level (%d creatures to find and lead among them); a body within %.0f m of the player"),
		Things.Num(), Data.Objects.Num() + Data.Creatures.Num(), Data.Creatures.Num(), Settings->ThingRadius / 100.f);
	NextThings = 0.0;
	RebuildSeats();   // (online too, online-a-001: a server knows each seat's point, and a client seats its own hero)
}

bool UBSQuestSubsystem::FindModelNear(FName MeshName, const FVector2D& At, float Reach, FBox& OutBox, UPrimitiveComponent*& OutComponent, int32* OutInstance) const
{
	// The level's models are looked through once for each board, when a hero first comes near it: by the mesh's own
	// name, since a board's model need not have collision (a trace would miss it) and may be one of many instances in
	// one component.
	const UWorld* World = GetWorld();
	double Best = FMath::Square(static_cast<double>(Reach));
	bool bFound = false;
	for (TObjectIterator<UStaticMeshComponent> It; It && World; ++It)
	{
		UStaticMeshComponent* Component = *It;
		const UStaticMesh* Mesh = Component->GetWorld() == World && Component->IsRegistered() ? Component->GetStaticMesh() : nullptr;
		if (!Mesh || Mesh->GetFName() != MeshName)
		{
			continue;
		}
		const FBox Own = Mesh->GetBoundingBox();
		auto Try = [&](const FTransform& ToWorld, int32 Instance)
		{
			const FBox Box = Own.TransformBy(ToWorld);
			const FVector Middle = Box.GetCenter();
			const double Distance = FVector2D::DistSquared(FVector2D(Middle.X, Middle.Y), At);
			if (Distance < Best)
			{
				Best = Distance;
				OutBox = Box;
				OutComponent = Component;
				if (OutInstance)
				{
					*OutInstance = Instance;
				}
				bFound = true;
			}
		};
		if (const UInstancedStaticMeshComponent* Many = Cast<UInstancedStaticMeshComponent>(Component))
		{
			for (int32 Instance = 0; Instance < Many->GetInstanceCount(); ++Instance)
			{
				FTransform ToWorld;
				if (Many->GetInstanceTransform(Instance, ToWorld, true))
				{
					Try(ToWorld, Instance);
				}
			}
		}
		else if (Component->IsVisible())
		{
			Try(Component->GetComponentTransform(), INDEX_NONE);
		}
	}
	return bFound;
}

void UBSQuestSubsystem::PutAwayGoneBoards()
{
	// Dawnglade keeps one board, the square's (task hud-001; 4 Dec 2026). The second one's model still stands in
	// the level by the Bannerhouse, and the level is its builder's to change: until it loses the model the game puts
	// it away, so that the player sees no board with no name and no notices, and walks through where it stood.
	// A level that is whole at its start has the model at the first look; the few looks after it are for parts that
	// come a moment later. A model the level no longer has is looked for those few times and then no more.
	const int32 MostLooks = 5;
	if (GoneBoardLooks.Num() != Data.BoardsGone.Num())
	{
		GoneBoardLooks.Init(0, Data.BoardsGone.Num());
		NextGoneBoardLook = 0.0;
	}
	const UBSNpcSubsystem* People = GetPeople();
	const UWorld* World = GetWorld();
	if (Data.BoardsGone.IsEmpty() || Now < NextGoneBoardLook || !People || !World)
	{
		return;
	}
	NextGoneBoardLook = Now + 2.0;
	for (int32 Index = 0; Index < Data.BoardsGone.Num(); ++Index)
	{
		int32& Looks = GoneBoardLooks[Index];
		if (Looks < 0 || Looks >= MostLooks)
		{
			continue;
		}
		++Looks;
		const FBSBoardGoneSpec& Gone = Data.BoardsGone[Index];
		const FVector2D At = People->DesignToLevel(Gone.At);
		UStaticMeshComponent* Found = nullptr;
		int32 FoundInstance = INDEX_NONE;
		FVector FoundAt = FVector::ZeroVector;
		double Best = FMath::Square(static_cast<double>(Gone.Reach));
		for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
		{
			UStaticMeshComponent* Component = *It;
			const UStaticMesh* Mesh = Component->GetWorld() == World && Component->IsRegistered() ? Component->GetStaticMesh() : nullptr;
			if (!Mesh || Mesh->GetFName() != Gone.Model)
			{
				continue;
			}
			const FBox Own = Mesh->GetBoundingBox();
			auto Try = [&](const FTransform& ToWorld, int32 Instance)
			{
				const FVector Middle = Own.TransformBy(ToWorld).GetCenter();
				const double Distance = FVector2D::DistSquared(FVector2D(Middle.X, Middle.Y), At);
				if (Distance < Best)
				{
					Best = Distance;
					Found = Component;
					FoundInstance = Instance;
					FoundAt = Middle;
				}
			};
			if (const UInstancedStaticMeshComponent* Many = Cast<UInstancedStaticMeshComponent>(Component))
			{
				for (int32 Instance = 0; Instance < Many->GetInstanceCount(); ++Instance)
				{
					FTransform ToWorld;
					if (Many->GetInstanceTransform(Instance, ToWorld, true))
					{
						Try(ToWorld, Instance);
					}
				}
			}
			else if (Component->IsVisible() || Component->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
			{
				Try(Component->GetComponentTransform(), INDEX_NONE);
			}
		}
		if (!Found)
		{
			if (Looks >= MostLooks)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("Quests: no model %s stands within %.0f cm of x=%.0f y=%.0f (board.json, removed): the level has lost it, or it is another level"),
					*Gone.Model.ToString(), Gone.Reach, At.X, At.Y);
			}
			continue;
		}
		bool bAway = true;
		FString Held = TEXT("a component of its own");
		if (UInstancedStaticMeshComponent* Many = Cast<UInstancedStaticMeshComponent>(Found))
		{
			// One component holds every model of the mesh: this one is taken out of it.
			Held = FString::Printf(TEXT("one of %d instances of its component, the others stay"), Many->GetInstanceCount());
			bAway = Many->RemoveInstance(FoundInstance);
		}
		else
		{
			Found->SetVisibility(false, true);
			Found->SetHiddenInGame(true, true);
			Found->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
		if (bAway)
		{
			Looks = -1;
			++GoneBoardsPutAway;
			UE_LOG(LogBrokenSky, Display, TEXT("Quests: the board's model %s at x=%.0f y=%.0f (%s) is put away while the game runs: the village has no board there any more (board.json, removed)"),
				*Gone.Model.ToString(), FoundAt.X, FoundAt.Y, *Held);
		}
	}
}

bool UBSQuestSubsystem::GroundThing(FBSQuestThing& Thing)
{
	if (Thing.bGrounded)
	{
		return true;
	}
	// A village's notice board is a model of the level: the thing stands where that model stands, at its middle
	// (task hud-001). Until then it stood at the design's point, and two things went wrong. In Dawnglade the point is
	// the model's own: the look for the ground from above met the board's roof, nobody "could stand beside" a point
	// 2.6 m up, and the thing was moved 100 cm aside to level ground, its name and "!" with it (Design goal: over the board's
	// post). In Highcrown the name was over the board's middle, and the sight look from the camera to it ended in the
	// board's own model: from the front, from behind and from one side the name and the "!" were not drawn.
	// -BSBoardsOld: a test's switch for the rule of before, to list the boards before and after (hud_board_markers).
	static const bool bOldRule = FParse::Param(FCommandLine::Get(), TEXT("BSBoardsOld"));
	const FBSBoardSpec* Board = bOldRule ? nullptr : Data.FindBoardOfObject(Thing.Id);
	// So is a thing whose row of ObjectMeshes names a model of the level as its body (the paddock's own gate,
	// paddock-fence-001): it stands at that model where the level has it near, and shows no mesh of its own.
	const FBSQuestObjectMesh* LevelRow = Board || Thing.bCreature || Thing.Mark != INDEX_NONE ? nullptr
		: Settings->ObjectMeshes.FindByPredicate([&Thing](const FBSQuestObjectMesh& Row) { return Row.Object == Thing.Id && !Row.LevelModel.IsNone(); });
	const FName ModelName = Board ? Board->Model : LevelRow ? LevelRow->LevelModel : FName();
	const float ModelReach = Board ? Settings->BoardModelReach : LevelRow ? LevelRow->LevelReach : 0.f;
	const TCHAR* ModelWord = Board ? TEXT("board") : TEXT("thing");
	if (LevelRow && !Thing.bModelWanted)
	{
		Thing.bModelWanted = true;
		Thing.ModelFrom = FVector2D(Thing.Pos.X, Thing.Pos.Y);
	}
	UPrimitiveComponent* Model = nullptr;
	FBox ModelBox(ForceInit);
	int32 ModelInstance = INDEX_NONE;
	if (!ModelName.IsNone() && FindModelNear(ModelName, FVector2D(Thing.Pos.X, Thing.Pos.Y), ModelReach, ModelBox, Model, &ModelInstance))
	{
		const FVector Middle = ModelBox.GetCenter();
		const double Apart = FVector2D::Distance(FVector2D(Middle.X, Middle.Y), FVector2D(Thing.Pos.X, Thing.Pos.Y));
		// The ground at its foot: the highest surface under its middle that is not the board itself and not above
		// its own foot (a board's posts may stand a little in the ground).
		double Foot = ModelBox.Min.Z;
		if (const UWorld* World = GetWorld())
		{
			TArray<FHitResult> Hits;
			FCollisionQueryParams Params(TEXT("BSQuestBoardFoot"), false);
			Params.AddIgnoredComponent(Model);
			World->LineTraceMultiByObjectType(Hits, FVector(Middle.X, Middle.Y, ModelBox.Max.Z + 50.0), FVector(Middle.X, Middle.Y, ModelBox.Min.Z - 400.0), FCollisionObjectQueryParams(ECC_WorldStatic), Params);
			double Highest = -UE_BIG_NUMBER;
			for (const FHitResult& Hit : Hits)
			{
				if (Hit.ImpactPoint.Z <= ModelBox.Min.Z + 80.0)
				{
					Highest = FMath::Max(Highest, Hit.ImpactPoint.Z);
				}
			}
			if (Highest > -UE_BIG_NUMBER)
			{
				Foot = Highest;
			}
		}
		if (Apart > 25.0 || LevelRow)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Quests: the %s %s #%d: its model %s stands %.0f cm from the design's point (x=%.0f y=%.0f), at x=%.0f y=%.0f: the thing stands at the model (%s)"),
				ModelWord, *Thing.Id.ToString(), Thing.Point + 1, *ModelName.ToString(), Apart, Thing.Pos.X, Thing.Pos.Y, Middle.X, Middle.Y,
				ModelInstance == INDEX_NONE ? TEXT("a component of its own") : *FString::Printf(TEXT("instance %d of a component of many"), ModelInstance));
		}
		Thing.MovedBy = Apart > 25.0 ? static_cast<float>(Apart) : 0.f;
		Thing.Pos = FVector(Middle.X, Middle.Y, Foot);
		Thing.Model = Model;
		Thing.ModelInstance = ModelInstance;
		Thing.ModelBox = ModelBox;
		Thing.bHasModel = true;
		Thing.bGrounded = true;
		return true;
	}
	if (Board && !Board->Model.IsNone() && !Thing.bNoGround)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Quests: the board %s #%d has no model %s within %.0f m of x=%.0f y=%.0f in this level: its name stands at the design's point"),
			*Thing.Id.ToString(), Thing.Point + 1, *Board->Model.ToString(), Settings->BoardModelReach / 100.f, Thing.Pos.X, Thing.Pos.Y);
	}
	if (LevelRow && !Thing.bNoGround)
	{
		// (A test level has no village: there the thing keeps the mesh of its row. In the zone this line is a fault.)
		UE_LOG(LogBrokenSky, Display, TEXT("Quests: the thing %s #%d has no model %s within %.0f m of x=%.0f y=%.0f in this level: it shows a mesh of its own at the design's point"),
			*Thing.Id.ToString(), Thing.Point + 1, *ModelName.ToString(), ModelReach / 100.f, Thing.Pos.X, Thing.Pos.Y);
	}
	const UBSNpcSubsystem* People = GetPeople();
	FVector Ground;
	if (!People || !People->FindGroundAt(FVector2D(Thing.Pos.X, Thing.Pos.Y), Ground, Thing.bHasHeight ? &Thing.Height : nullptr))
	{
		if (!Thing.bNoGround)
		{
			Thing.bNoGround = true;
			UE_LOG(LogBrokenSky, Warning, TEXT("Quests: no ground under %s #%d at x=%.0f y=%.0f on this level: it is not there"), *Thing.Id.ToString(), Thing.Point + 1, Thing.Pos.X, Thing.Pos.Y);
		}
		return false;
	}
	Thing.Pos.Z = Ground.Z;
	Thing.bGrounded = true;
	Thing.bNoGround = false;
	// A thing is for a hero to walk up to. Where the design's point fell on a rock face or over a drop (the built
	// ground differs from the drawn map by metres), it stands on the nearest level ground instead.
	FVector Beside;
	float Yaw = 0.f;
	if (!Thing.bCreature && Thing.Mark == INDEX_NONE && !Thing.bHasHeight && Settings->StandSearchRadius > 0.f && !FindStandBeside(Thing.Pos, 140.f, 0.f, Beside, Yaw))
	{
		FVector Level;
		if (FindLevelGroundNear(Thing.Pos, Settings->StandSearchRadius, Level))
		{
			Thing.MovedBy = static_cast<float>(FVector::Dist(Level, Thing.Pos));
			UE_LOG(LogBrokenSky, Warning, TEXT("Quests: nobody could stand beside %s #%d at x=%.0f y=%.0f z=%.0f (too steep, or a drop): it stands %.0f cm away on level ground at x=%.0f y=%.0f z=%.0f. The design's point wants moving."),
				*Thing.Id.ToString(), Thing.Point + 1, Thing.Pos.X, Thing.Pos.Y, Thing.Pos.Z, Thing.MovedBy, Level.X, Level.Y, Level.Z);
			Thing.Pos = Level;
		}
		else
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Quests: nobody can stand beside %s #%d at x=%.0f y=%.0f z=%.0f, and there is no level ground within %.0f cm of it: it stays, out of reach"),
				*Thing.Id.ToString(), Thing.Point + 1, Thing.Pos.X, Thing.Pos.Y, Thing.Pos.Z, Settings->StandSearchRadius);
		}
	}
	return true;
}

bool UBSQuestSubsystem::CreatureBelongs(FName CreatureId) const
{
	// A creature to find and lead is in the world only while its quest is in the log.
	const UBSQuestSession* Session = GetSession();
	if (!Session)
	{
		return false;
	}
	for (const FName& QuestId : Session->AcceptOrder)
	{
		if (const FBSQuestSpec* Quest = Data.Find(QuestId))
		{
			for (const FBSQuestStepSpec& Step : Quest->Steps)
			{
				for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
				{
					if (Objective.TargetId == CreatureId)
					{
						return true;
					}
				}
			}
		}
	}
	return false;
}

bool UBSQuestSubsystem::SpawnThing(int32 Index)
{
	UWorld* World = GetWorld();
	FBSQuestThing& Thing = Things[Index];
	if (Thing.bModelWanted)
	{
		// (The judge's reads of paddock-fence-001.) A thing whose body is a model of the level: each time its body is
		// made, the level is looked through again from the thing's own point, whatever the last look found. So a model
		// that came after the first look is found, one that is gone is no longer stood at, and a kept pointer or an
		// instance's number never outlives a change of its component. It shows the mesh of its row only while the
		// level has no such model. (A body that stands is not made anew while the hero stays near: the village's
		// fence is part of the zone's one level and does not come or go in play. A board keeps its place and its
		// name, as before.)
		if (Thing.bHasModel && !Thing.Model.IsValid())
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Quests: the thing %s #%d: its model of the level is gone; it is looked for again from x=%.0f y=%.0f"),
				*Thing.Id.ToString(), Thing.Point + 1, Thing.ModelFrom.X, Thing.ModelFrom.Y);
		}
		Thing.Pos = FVector(Thing.ModelFrom.X, Thing.ModelFrom.Y, Thing.Pos.Z);
		Thing.Model = nullptr;
		Thing.ModelInstance = INDEX_NONE;
		Thing.ModelBox = FBox(ForceInit);
		Thing.bHasModel = false;
		Thing.bGrounded = false;
		Thing.MovedBy = 0.f;
	}
	if (!World || !GroundThing(Thing))
	{
		return false;
	}
	// The middle of a landing ring (lap-001) stands with its ring of light or not at all: the ring is made first. Without
	// it (the ground under one of its points is not found at this look) nothing is stood and the thing is asked again at
	// the next look, so a name never hangs over a bare meadow.
	const bool bRingMiddle = Settings->Marks.IsValidIndex(Thing.Mark) && Settings->Marks[Thing.Mark].bMiddle && Thing.Point == 0;
	ABSQuestGate* LandingRing = bRingMiddle ? MakeLandingRing(Thing, Settings->Marks[Thing.Mark]) : nullptr;
	if (bRingMiddle && !LandingRing)
	{
		return false;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ABSQuestObject* Actor = World->SpawnActor<ABSQuestObject>(ABSQuestObject::StaticClass(), Thing.Pos, FRotator(0.f, Thing.Yaw, 0.f), Params);
	if (!Actor)
	{
		if (LandingRing)
		{
			LandingRing->Destroy();
		}
		return false;
	}
	FString Name;
	FString DataName;
	if (const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id))
	{
		Name = Object->Name;
		DataName = Object->DataName;
	}
	else if (const FBSQuestCreatureSpec* Creature = Data.Creatures.Find(Thing.Id))
	{
		Name = Creature->Name;
	}
	if (const FBSBoardSpec* Board = Data.FindBoardOfObject(Thing.Id))
	{
		// A village's notice board stands in the level already (the village's own model): the thing is its name over it,
		// its "!" and the place F is pressed at.
		// Over the middle of its roof, where the level's model is known; else as high as a board is.
		Actor->SetupNamed(Thing.Id, Index, Board->Name, Thing.bHasModel ? static_cast<float>(Thing.ModelBox.Max.Z - Thing.Pos.Z) + Settings->BoardMarkerOverRoof : Settings->BoardPlateHeight);
		Actor->SetModel(Thing.Model.Get());
		Actor->SetNameAbove(Thing.bHasModel ? Settings->BoardMarkerOverRoof : 0.f);
		Thing.Actor = Actor;
		return true;
	}
	if (Thing.bHasModel)
	{
		// A thing whose body is a model of the level (the paddock's own gate, paddock-fence-001; its row's LevelModel):
		// no mesh of its own. It is its name over that model, its marker and the place F is pressed at.
		Actor->SetupNamed(Thing.Id, Index, Name, static_cast<float>(Thing.ModelBox.Max.Z - Thing.Pos.Z) + ABSQuestObject::NameOverTop);
		Actor->SetDataName(DataName);
		Actor->SetModel(Thing.Model.Get());
		Actor->SetNameAbove(ABSQuestObject::NameOverTop);
		Thing.Actor = Actor;
		Note(FString::Printf(TEXT("%s #%d is a model of the level, at x=%.0f y=%.0f z=%.0f: it shows no mesh of its own"), *Thing.Id.ToString(), Thing.Point + 1, Thing.Pos.X, Thing.Pos.Y, Thing.Pos.Z));
		return true;
	}
	if (Thing.Animal != INDEX_NONE)
	{
		// The stable's animal is the body: the thing is only its name over it and the place F is pressed at.
		FBSStableAnimalView View;
		const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
		if (Stable)
		{
			Stable->GetAnimal(Thing.Animal, View);
		}
		const FBSQuestObjectSpec* Object = Thing.Id == ThingPaddockMount ? nullptr : Data.Objects.Find(Thing.Id);
		Actor->SetupNamed(Thing.Id, Index, Object ? FBSQuestData::ShownName(Object->DataName, Object->Name) : MountName(View.Mount), View.NameHeight);
		Actor->SetBodyOf(Stable ? Stable->GetBody(Thing.Animal) : nullptr);
		Thing.Actor = Actor;
		return true;
	}
	if (bRingMiddle)
	{
		// The middle of a landing ring (lap-001): its name and the step's marker, seen from afar, and its ring of light.
		const FBSQuestMark& Mark = Settings->Marks[Thing.Mark];
		Actor->SetupNamed(Thing.Id, Index, Mark.Name, Settings->MiddleNameHeight);
		Actor->NameVisibleDistance = Settings->MarkerFar;
		Actor->MarkerVisibleDistance = Settings->MarkerFar;
		Actor->SetCompanion(LandingRing);
		Thing.Actor = Actor;
		Note(FString::Printf(TEXT("the landing %s (%s) stands at x=%.0f y=%.0f z=%.0f, a ring of %.0f m across"), *Mark.Name, *Thing.Id.ToString(), Thing.Pos.X, Thing.Pos.Y, Thing.Pos.Z, Mark.RingRadius * 2.f / 100.f));
		return true;
	}
	if (Settings->Marks.IsValidIndex(Thing.Mark))
	{
		const FBSQuestMark& Mark = Settings->Marks[Thing.Mark];
		UStaticMesh* Pole = Cast<UStaticMesh>(Settings->MarkPole.TryLoad());
		UStaticMesh* Banner = Cast<UStaticMesh>(Settings->MarkBanner.TryLoad());
		if (!Pole || !Banner)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Quests: the mark's %s cannot be loaded (%s): %s"), Pole ? TEXT("banner") : TEXT("pole"),
				*(Pole ? Settings->MarkBanner : Settings->MarkPole).ToString(), Pole ? TEXT("the pole stands bare") : TEXT("a plain post is shown"));
		}
		Actor->SetupMark(Thing.Id, Index, Mark.Name, Pole, Banner, Settings->MarkBannerOffset, Mark.Scale);
		Actor->NameVisibleDistance = Settings->MarkNameDistance;
		Thing.Actor = Actor;
		Note(FString::Printf(TEXT("the mark %s (%s) #%d stands at x=%.0f y=%.0f z=%.0f, %.1f times the village's pole"), *Mark.Name, *Thing.Id.ToString(), Thing.Point + 1, Thing.Pos.X, Thing.Pos.Y, Thing.Pos.Z, Mark.Scale));
		return true;
	}
	UStaticMesh* OwnMesh = nullptr;
	UStaticMesh* SpentMesh = nullptr;
	float OwnScale = 1.f;
	float OwnYaw = 0.f;
	FSoftObjectPath OwnEffect;
	for (const FBSQuestObjectMesh& Row : Settings->ObjectMeshes)
	{
		if (Row.Object == Thing.Id)
		{
			OwnMesh = Cast<UStaticMesh>(Row.Mesh.TryLoad());
			OwnScale = Row.Scale;
			OwnYaw = Row.Yaw;
			OwnEffect = Row.Effect;
			SpentMesh = Row.SpentMesh.IsNull() ? nullptr : Cast<UStaticMesh>(Row.SpentMesh.TryLoad());
			if (!Row.SpentMesh.IsNull() && !SpentMesh)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Quests: the spent mesh %s for %s cannot be loaded: it keeps its mesh when used"), *Row.SpentMesh.ToString(), *Thing.Id.ToString());
			}
			if (!OwnMesh)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Quests: the mesh %s for %s cannot be loaded: the plain stand-in is shown"), *Row.Mesh.ToString(), *Thing.Id.ToString());
			}
			break;
		}
	}
	Actor->Setup(Thing.Id, Index, Name, FBSQuestObjectLook::For(Thing.Id), OwnMesh, OwnScale, OwnYaw);
	Actor->SetDataName(DataName);
	Actor->SetSpentMesh(SpentMesh);
	Actor->SetOwnEffect(OwnEffect);
	Thing.Actor = Actor;
	return true;
}

// ------------------------------------------------------------------------------------------------ what a thing is for, now

const FBSQuestObjectiveSpec* UBSQuestSubsystem::FindObjectiveFor(const FBSQuestThing& Thing, FName& OutQuestId, bool& bOutUsable) const
{
	bOutUsable = false;
	const UBSQuestSession* Session = GetSession();
	if (!Session)
	{
		return nullptr;
	}
	if (Thing.Animal != INDEX_NONE && Thing.Id == ThingPaddockMount)
	{
		// One of the stable's animals to choose from: wanted while a quest of the log asks for the choice of a mount, and
		// never while the grass is already held out to one of them. (An animal that is an object of the design, the
		// granny's pigs of quests-002, is wanted as any object is, below.)
		FName MountQuest;
		const FBSQuestObjectiveSpec* Objective = FindMountObjective(&MountQuest);
		const FBSQuestSpec* Quest = Objective ? Data.Find(MountQuest) : nullptr;
		const FBSQuestProgress* Progress = Quest && Session->AcceptOrder.Contains(MountQuest) ? Session->Progress.Find(MountQuest) : nullptr;
		if (!Progress)
		{
			return nullptr;
		}
		TArray<const FBSQuestObjectiveSpec*> Open;
		GetOpenObjectives(*Quest, *Progress, Open);
		if (!Open.Contains(Objective))
		{
			return nullptr;
		}
		OutQuestId = MountQuest;
		bOutUsable = !bOffering;
		return Objective;
	}
	for (const FName& QuestId : Session->AcceptOrder)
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
			if (Objective->TargetId != Thing.Id)
			{
				continue;
			}
			if (Thing.Mark != INDEX_NONE)
			{
				// A mark is looked at and flown from or to; F does nothing with it.
				OutQuestId = QuestId;
				return Objective;
			}
			const int32 Count = Progress->Counts.FindRef(Objective->Id);
			if (Objective->Type == ThingRide)
			{
				// The posts in their order: only the next one is wanted.
				const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id);
				if (Object && Object->bOrdered && Thing.Point != Count)
				{
					continue;
				}
				OutQuestId = QuestId;
				return Objective;
			}
			if (Objective->Type == ThingEscort)
			{
				// Found before but not with him (a hero who was saved while leading it comes back without it): F calls it again.
				bOutUsable = !Thing.bFollowing && !Thing.bDelivered;
				OutQuestId = QuestId;
				return Objective;
			}
			if (Objective->Type == ThingCollect)
			{
				if (Now < Thing.GoneUntil)
				{
					continue;
				}
			}
			else if (Objective->Type == ThingInteract)
			{
				// One of several, each used once (a lamp): not this one again.
				const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id);
				if (Object && Object->Points.Num() > 1 && Session->UsedPoints.Contains(UsedKey(Thing.Id, Thing.Point)))
				{
					continue;
				}
			}
			else if (Objective->Type != ThingGuild && Objective->Type != ThingChooseMount)
			{
				continue;
			}
			OutQuestId = QuestId;
			bOutUsable = true;
			return Objective;
		}
	}
	return nullptr;
}

const FBSQuestObjectiveSpec* UBSQuestSubsystem::FindMountObjective(FName* OutQuestId) const
{
	for (const FBSQuestSpec& Quest : Data.Quests)
	{
		for (const FBSQuestStepSpec& Step : Quest.Steps)
		{
			for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
			{
				if (Objective.Type == ThingChooseMount)
				{
					if (OutQuestId)
					{
						*OutQuestId = Quest.Id;
					}
					return &Objective;
				}
			}
		}
	}
	return nullptr;
}

bool UBSQuestSubsystem::IsQuestOnlyAsked(FName ObjectId) const
{
	const UBSQuestSession* Session = GetSession();
	if (!Session)
	{
		return false;
	}
	// Only an objective still open wants it: not one met while others of its step go on, nor one whose turn has not come.
	TArray<const FBSQuestObjectiveSpec*> Open;
	for (const FName& QuestId : Session->AcceptOrder)
	{
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		if (!Progress || !Quest)
		{
			continue;
		}
		GetOpenObjectives(*Quest, *Progress, Open);
		if (Open.ContainsByPredicate([ObjectId](const FBSQuestObjectiveSpec* Objective) { return Objective->TargetId == ObjectId; }))
		{
			return true;
		}
	}
	return false;
}

bool UBSQuestSubsystem::IsThingInWorld(const FBSQuestThing& Thing) const
{
	const FBSQuestObjectSpec* Object = Thing.bCreature ? nullptr : Data.Objects.Find(Thing.Id);
	// A mark that stands only while its objective is open (First Wind's landing ring, lap-001), for this hero alone.
	if (Object && Settings->Marks.IsValidIndex(Thing.Mark) && Settings->Marks[Thing.Mark].bWhileOpen)
	{
		return IsQuestOnlyAsked(Thing.Id);
	}
	return !Object || !Object->bQuestOnly || IsQuestOnlyAsked(Thing.Id);
}

bool UBSQuestSubsystem::IsGateAfterQuest(const FBSQuestThing& Thing) const
{
	if (FBSNet::IsJoinedClient(GetWorld()) && !IsKindOpen(TEXT("mount")))
	{
		return false;   // (the choice of a mount is shut online until its test has passed: online-a-001)
	}
	// After the quest the paddock gate changes the mount, as often as the player likes.
	FName QuestId;
	const FBSQuestObjectiveSpec* Objective = FindMountObjective(&QuestId);
	if (!Objective || GetQuestState(QuestId) != EBSQuestState::Done)
	{
		return false;
	}
	if (Thing.Animal != INDEX_NONE && Thing.Id == ThingPaddockMount)
	{
		// ...and so does each animal of the paddock, but the one whose kind he rides already.
		FBSStableAnimalView View;
		const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
		return !bOffering && Stable && Stable->GetAnimal(Thing.Animal, View) && View.Mount != GetChosenMount();
	}
	return Objective->TargetId == Thing.Id;
}

bool UBSQuestSubsystem::IsLedger(const FBSQuestThing& Thing) const
{
	// (Online each of the two is there once its kind is open: the guilds' book, the boards. Online-a-001.)
	const bool bJoined = FBSNet::IsJoinedClient(GetWorld());
	if (bJoined && !IsKindOpen(TEXT("guild")) && !IsKindOpen(TEXT("board")))
	{
		return false;
	}
	// The ledgers are found once (the things ask for every one of them on every look).
	if (LedgerQuests != Data.Quests.Num())
	{
		LedgerQuests = Data.Quests.Num();
		LedgerIds.Reset();
		for (const FBSQuestSpec& Quest : Data.Quests)
		{
			for (const FBSQuestStepSpec& Step : Quest.Steps)
			{
				for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
				{
					if (Objective.Type == ThingGuild)
					{
						LedgerIds.Add(Objective.TargetId);
					}
				}
			}
		}
	}
	// A village's notice board is read at any time as well (board-001).
	const bool bBoard = Data.FindBoardOfObject(Thing.Id) != nullptr;
	if (bJoined)
	{
		return bBoard ? IsKindOpen(TEXT("board")) : (IsKindOpen(TEXT("guild")) && LedgerIds.Contains(Thing.Id));
	}
	return LedgerIds.Contains(Thing.Id) || bBoard;
}

void UBSQuestSubsystem::NoteGuildJoined()
{
	UBSQuestSession* Session = GetSession();
	if (!Session || FBSNet::IsJoinedClient(GetWorld()))
	{
		return;   // (online the server counts it in his book: ServeGuild)
	}
	const TArray<FName> Order = Session->AcceptOrder;
	for (const FName& QuestId : Order)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		if (!Quest || !Progress || Progress->State != EBSQuestState::Active)
		{
			continue;
		}
		TArray<const FBSQuestObjectiveSpec*> Open;
		GetOpenObjectives(*Quest, *Progress, Open);
		for (const FBSQuestObjectiveSpec* Objective : Open)
		{
			if (Objective->Type == ThingGuild)
			{
				Note(FString::Printf(TEXT("%s %s: the hero is in a guild now"), *QuestId.ToString(), *Objective->Id.ToString()));
				Advance(QuestId, Objective->Id, 1);
				break;   // the open list is of before the count
			}
		}
	}
}

bool UBSQuestSubsystem::IsSpent(const FBSQuestThing& Thing) const
{
	const UBSQuestSession* Session = GetSession();
	const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id);
	if (!Session || !Object)
	{
		return false;
	}
	if (Session->UsedPoints.Contains(UsedKey(Thing.Id, Thing.Point)))
	{
		return true;   // a lamp lit, the lens set
	}
	if (Object->bOrdered)
	{
		// A post passed on this lap.
		for (const FName& QuestId : Session->AcceptOrder)
		{
			const FBSQuestSpec* Quest = Data.Find(QuestId);
			const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
			if (!Quest || !Progress)
			{
				continue;
			}
			for (const FBSQuestStepSpec& Step : Quest->Steps)
			{
				for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
				{
					if (Objective.TargetId == Thing.Id && Objective.Type == ThingRide)
					{
						return Thing.Point < Progress->Counts.FindRef(Objective.Id);
					}
				}
			}
		}
	}
	return false;
}

void UBSQuestSubsystem::UpdateThings()
{
	const ACharacter* Hero = ThingHero(GetWorld());
	if (!Hero)
	{
		return;
	}
	const FVector Eye = Hero->GetActorLocation();
	int32 Budget = 4;
	// (Online the server may have found the ground a client missed while it was loading: the client looks again.)
	const bool bJoined = FBSNet::IsJoinedClient(GetWorld());
	// A board's window closes when he walks off from the board (as a person's does).
	if (IsBoardOpen() && !OpenBoardAt.IsZero() && FVector::DistSquared2D(OpenBoardAt, Eye) > FMath::Square(Settings->BoardWindowRange))
	{
		CloseBoard();
	}
	for (int32 Index = 0; Index < Things.Num(); ++Index)
	{
		FBSQuestThing& Thing = Things[Index];
		// A mark is there to be seen from afar.
		// ...and so is a fire: a thing that burns (the beacon, once lit) is in the level as far as its fire is seen.
		const FBSQuestFire* Fire = Thing.Mark == INDEX_NONE ? Settings->FindFire(Thing.Id) : nullptr;
		// What his hand is on its way to is shown as it was until the hand is there (AN).
		const bool bOnWay = IsHandOnWayTo(Thing.Id, Thing.Point);
		const bool bBurns = Fire && IsSpent(Thing) && !bOnWay;
		const double Near = Thing.Mark != INDEX_NONE ? Settings->MarkRadius : bBurns ? FMath::Max(Settings->ThingRadius, Fire->SeenFrom) : Settings->ThingRadius;
		bool bAnimalThere = true;
		if (Thing.Animal != INDEX_NONE)
		{
			// It is where the stable's animal stands, and there only while that body is.
			FBSStableAnimalView View;
			const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
			bAnimalThere = Stable && Stable->GetAnimal(Thing.Animal, View) && View.bThere;
			if (bAnimalThere)
			{
				Thing.Pos = View.Feet;
				Thing.bGrounded = true;
				if (ABSQuestObject* Named = Thing.Actor.Get())
				{
					Named->SetBodyOf(Stable->GetBody(Thing.Animal));   // (its body may have been made anew)
				}
			}
		}
		Thing.PlayerDistance = static_cast<float>(FVector::Dist2D(Thing.Pos, Eye));
		// A thing that stands only for a quest's step is gone for good while no step of his asks for it (board-001).
		const bool bInWorld = IsThingInWorld(Thing);
		bool bShouldBe = bInWorld && bAnimalThere && Thing.PlayerDistance <= Near && (!Thing.bNoGround || bJoined) && Now >= Thing.GoneUntil;
		if (Thing.bCreature)
		{
			const bool bBelongs = CreatureBelongs(Thing.Id);
			if (!bBelongs && !Thing.Creature.IsValid() && !Thing.bCampAdded && (Thing.bFollowing || Thing.bDelivered || Thing.bGrounded))
			{
				// Its quest is over or given up: it is back where it was lost, for the next time.
				const UBSNpcSubsystem* People = GetPeople();
				const FVector2D At = People ? People->DesignToLevel(Thing.DesignPos) : FVector2D(Thing.Pos.X, Thing.Pos.Y);
				Thing.Pos = FVector(At.X, At.Y, 0.0);
				Thing.bFollowing = false;
				Thing.bDelivered = false;
				Thing.bGrounded = false;
			}
			bShouldBe &= bBelongs;
			if (!bBelongs)
			{
				Thing.bFollowing = false;
				Thing.bDelivered = false;
			}

			// Where combat knows the kind, the body is combat's: a creature with its own mesh and clips, made once as a
			// camp of one where the design loses it, and found again afterwards wherever it was left.
			UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
			UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
			if (Combat && Creatures && Combat->GetData().FindCreature(Thing.Id))
			{
				bShouldBe = false;
				if (bJoined)
				{
					FindOwnLed(Thing, Hero);   // (the server makes his animal's body, and only it leads it)
				}
				else if (ABSCreature* Body = Thing.Creature.Get())
				{
					Thing.Pos = Body->GetActorLocation();
					Thing.bGrounded = true;
					Thing.PlayerDistance = static_cast<float>(FVector::Dist2D(Thing.Pos, Eye));
					if (!bBelongs && Body->GetFollowed())
					{
						Body->StopFollowing();
					}
				}
				else if (bBelongs && Thing.PlayerDistance <= Near)
				{
					Thing.Creature = Creatures->FindNearestOfKind(Thing.Id, Thing.Pos, 20000.f);
					if (!Thing.Creature.IsValid() && !Thing.bCampAdded && GroundThing(Thing))
					{
						Thing.bCampAdded = true;
						Creatures->AddCamp(Thing.Id, Thing.Pos, 50.f, 1);
						Note(FString::Printf(TEXT("%s: combat is asked for its body at x=%.0f y=%.0f"), *Thing.Id.ToString(), Thing.Pos.X, Thing.Pos.Y));
					}
				}
			}
		}
		ABSQuestObject* Actor = Thing.Actor.Get();
		if (!Actor && bShouldBe && Budget > 0 && !(HandsHold.bOn && FVector::DistSquared2D(Thing.Pos, HandsHold.At) < FMath::Square(150.0)))
		{
			--Budget;
			SpawnThing(Index);
			Actor = Thing.Actor.Get();
		}
		else if (Actor && !bOnWay && (!bShouldBe && (Thing.PlayerDistance > Near * 1.25 || Now < Thing.GoneUntil || Thing.bCreature || !bInWorld)))
		{
			Actor->Destroy();
			Thing.Actor = nullptr;
			Actor = nullptr;
		}
		if (Actor)
		{
			FName QuestId;
			bool bUsable = false;
			// A ring of poles has one name, over its first.
			const FBSQuestObjectiveSpec* Wanting = FindObjectiveFor(Thing, QuestId, bUsable);
			// A thing that is found by looking (the treasure's mound, quests-002: "within 5 m a marker"): no name and no
			// marker over it while the hero is farther.
			if (Wanting && IsHiddenByDistance(Thing))
			{
				Wanting = nullptr;
				bUsable = false;
			}
			const bool bWanted = (Wanting != nullptr && (Thing.Mark == INDEX_NONE || Thing.Point == 0)) || (Thing.bCreature && !Thing.bDelivered);
			Actor->SetState(bWanted || IsGateAfterQuest(Thing) || IsLedger(Thing), Thing.Mark == INDEX_NONE && IsSpent(Thing) && !bOnWay);
			// What an open step needs of it now: a thing to gather glows, so that it stands out of the
			// ordinary grass and stones; a thing to use carries the step's marker over it, as a person does. Neither for
			// a thing no step asks for (the ledger outside its quest, the gate after its quest), and none once it is spent.
			// The next post of a lap carries it too, though it is ridden past and not used (board-001).
			// So does the middle of a landing ring while its glide is open (lap-001, First Wind's landing).
			const bool bMiddle = Settings->Marks.IsValidIndex(Thing.Mark) && Settings->Marks[Thing.Mark].bMiddle && Thing.Point == 0;
			const bool bStep = Wanting != nullptr && (((bUsable || Wanting->Type == ThingRide) && Thing.Mark == INDEX_NONE) || bMiddle) && !IsSpent(Thing);
			const bool bGather = bStep && Wanting->Type == ThingCollect;
			if (const FBSBoardSpec* Board = Data.FindBoardOfObject(Thing.Id))
			{
				// A board with a notice he may take carries the "!" of a quest to have, as a person with one does (board-001).
				Actor->SetNeed(false, BoardHasNoticeFor(Board->Id) ? Settings->MarkerAvailable : FName(), Settings->WantedEffect);
			}
			else
			{
				Actor->SetNeed(bGather, bStep && !bGather ? Settings->MarkerStep : FName(), Settings->WantedEffect);
			}
			if (Fire)
			{
				Actor->SetFire(*Fire, bBurns);
			}
		}
	}
}

namespace
{
	/**
	 * The word a thing's prompt begins with, in the player's language. The settings name one of these words in English
	 * for a thing (ThingUses); they stand here as marked texts so that the texts' tools find them, each with the
	 * context "prompt" ("Light" is also a group of the graphics settings, "Open" a state). A word that is not listed
	 * is shown as it is.
	 */
	FString PromptVerb(const FString& English)
	{
		if (English == TEXT("Read")) { return BSLOCX("Read", "prompt"); }
		if (English == TEXT("Sit in")) { return BSLOCX("Sit in", "prompt"); }
		if (English == TEXT("Pick up")) { return BSLOCX("Pick up", "prompt"); }
		if (English == TEXT("Pick")) { return BSLOCX("Pick", "prompt"); }
		if (English == TEXT("Cut")) { return BSLOCX("Cut", "prompt"); }
		if (English == TEXT("Open")) { return BSLOCX("Open", "prompt"); }
		if (English == TEXT("Look through")) { return BSLOCX("Look through", "prompt"); }
		if (English == TEXT("Light")) { return BSLOCX("Light", "prompt"); }
		if (English == TEXT("Lead home")) { return BSLOCX("Lead home", "prompt"); }
		if (English == TEXT("Gather")) { return BSLOCX("Gather", "prompt"); }
		if (English == TEXT("Use")) { return BSLOCX("Use", "prompt"); }
		// quests-002: the granny's croft, the treasure
		if (English == TEXT("Dig up")) { return BSLOCX("Dig up", "prompt"); }
		if (English == TEXT("Pick")) { return BSLOCX("Pick", "prompt"); }
		if (English == TEXT("Pull")) { return BSLOCX("Pull", "prompt"); }
		if (English == TEXT("Take")) { return BSLOCX("Take", "prompt"); }
		if (English == TEXT("Feed")) { return BSLOCX("Feed", "prompt"); }
		if (English == TEXT("Wash")) { return BSLOCX("Wash", "prompt"); }
		// Whole prompts (FBSQuestThingUse::Prompt)
		if (English == TEXT("Dig up the treasure")) { return BSLOCX("Dig up the treasure", "prompt"); }
		return English;
	}
}

void UBSQuestSubsystem::GetThings(TArray<FBSQuestThingView>& OutThings) const
{
	OutThings.Reset(Things.Num());
	const ACharacter* Hero = ThingHero(GetWorld());
	for (const FBSQuestThing& Thing : Things)
	{
		if ((Thing.bCreature && !CreatureBelongs(Thing.Id)) || !IsThingInWorld(Thing))
		{
			continue;
		}
		FBSQuestThingView View;
		View.ObjectId = Thing.Id;
		View.Point = Thing.Point;
		if (const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id))
		{
			View.Name = FBSQuestData::ShownName(Object->DataName, Object->Name);
		}
		else if (const FBSQuestCreatureSpec* Creature = Data.Creatures.Find(Thing.Id))
		{
			View.Name = Creature->Name;
		}
		View.Location = Thing.Pos;
		FName QuestId;
		const FBSQuestObjectiveSpec* Wanting = FindObjectiveFor(Thing, QuestId, View.bUsable);
		if (Wanting && IsHiddenByDistance(Thing))
		{
			// Found by looking (the treasure's mound): no pin on the maps, no name over it, until the hero is near.
			Wanting = nullptr;
			View.bUsable = false;
		}
		View.bWanted = Wanting != nullptr;
		if (Wanting)
		{
			View.WantedQuest = QuestId;
			View.WantedObjective = Wanting->Id;
		}
		FBSStableAnimalView Animal;
		if (Thing.Animal != INDEX_NONE)
		{
			// An animal is there only while its body is.
			const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
			if (!Stable || !Stable->GetAnimal(Thing.Animal, Animal) || !Animal.bThere)
			{
				continue;
			}
		}
		if (Thing.Animal != INDEX_NONE && Thing.Id == ThingPaddockMount)
		{
			// One of the stable's animals: its kind's name over it; F offers it the grass (the quest's step), or takes it
			// (afterwards). Its prompt is those whole words ("Offer sweetgrass"), not a word before its name.
			View.Name = MountName(Animal.Mount);
			View.Prompt = View.bWanted ? UBSStableSettings::Get()->OfferPrompt : UBSStableSettings::Get()->TakePrompt;
		}
		else
		{
			// The prompt's word, in the player's language: the thing's own (the settings' ThingUses), else what its
			// objective asks, else "Use".
			for (const FBSQuestThingUse& Use : Settings->ThingUses)
			{
				if (Use.Object == Thing.Id && !Use.Verb.IsEmpty())
				{
					View.Verb = PromptVerb(Use.Verb);
					if (!Use.Prompt.IsEmpty() && View.bWanted)
					{
						View.Prompt = PromptVerb(Use.Prompt);
					}
					break;
				}
			}
			if (View.Verb.IsEmpty())
			{
				const FName Kind = Wanting ? Wanting->Type : NAME_None;
				View.Verb = PromptVerb(Kind == ThingCollect ? TEXT("Gather") : Kind == ThingGuild ? TEXT("Read") : Kind == ThingChooseMount ? TEXT("Open") : Kind == ThingEscort ? TEXT("Lead home") : TEXT("Use"));
			}
		}
		if (Settings->Marks.IsValidIndex(Thing.Mark))
		{
			// A mark is a goal of its own on the map only where its row says so (FBSQuestMark::bGoal; none does now): the
			// Leap, the Landing Green and Fledgling Green have their place's pin already.
			const FBSQuestMark& Mark = Settings->Marks[Thing.Mark];
			View.Name = Mark.Name;
			View.bWanted &= Mark.bGoal && Thing.Point == 0;
			OutThings.Add(MoveTemp(View));
			continue;
		}
		View.bUsable |= IsGateAfterQuest(Thing) || IsLedger(Thing);
		if (const FBSBoardSpec* Board = Data.FindBoardOfObject(Thing.Id))
		{
			View.Board = Board->Id;
			View.bBoardNotice = BoardHasNoticeFor(Board->Id);
			View.Name = FBSText::Tr(Board->Name);
		}
		View.bSpent = IsSpent(Thing) || Now < Thing.GoneUntil;
		FVector Body;
		View.bInReach = View.bUsable && Hero && ThingBodyAt(Thing, Body) && (IsInUseReach(Body, Hero, Thing.Id) || IsUsedFromBelow(Thing.Id, Body, Hero));
		OutThings.Add(MoveTemp(View));
	}
	// The seat F would sit him on now, if any: no quest wants it, its prompt is "Sit".
	const int32 Seat = FindSeat(Hero);
	if (Seats.IsValidIndex(Seat))
	{
		FBSQuestThingView View;
		View.ObjectId = Seats[Seat].Id;
		View.Name = SeatTaleWaits(Seat) ? Settings->SitTalePrompt : Settings->SitPrompt;
		View.Location = Seats[Seat].Middle;
		View.bUsable = true;
		View.bInReach = true;
		View.bSeat = true;
		OutThings.Add(MoveTemp(View));
	}
}

int32 UBSQuestSubsystem::GetMarkBodies(FName ObjectId, FVector& OutFirst, bool& bOutNamed, bool& bOutGoal) const
{
	int32 Bodies = 0;
	bOutNamed = false;
	bOutGoal = false;
	OutFirst = FVector::ZeroVector;
	// The thing's first row of marks: its first pole is the one told of.
	const int32 FirstRow = Settings->Marks.IndexOfByPredicate([ObjectId](const FBSQuestMark& Mark) { return Mark.Object == ObjectId; });
	for (const FBSQuestThing& Thing : Things)
	{
		if (Thing.Id != ObjectId || !Settings->Marks.IsValidIndex(Thing.Mark))
		{
			continue;
		}
		const ABSQuestObject* Actor = Thing.Actor.Get();
		if (!Actor)
		{
			continue;
		}
		++Bodies;
		// The first pole of the first row tells (a thing may have more rows: First Wind's ring has the Practice Step's
		// pole and Fledgling Green's ring of four with a middle, lap-001), also when that pole is the only one away.
		if (Thing.Point == 0 && Thing.Mark == FirstRow)
		{
			OutFirst = Actor->GetActorLocation();
			bOutNamed = Actor->IsUsable();
			FName QuestId;
			bool bUsable = false;
			bOutGoal = Settings->Marks[Thing.Mark].bGoal && FindObjectiveFor(Thing, QuestId, bUsable) != nullptr;
		}
	}
	return Bodies;
}

bool UBSQuestSubsystem::GetThingLocation(FName ObjectId, int32 Point, FVector& OutLocation)
{
	const int32 Index = FindThing(ObjectId, Point);
	if (!Things.IsValidIndex(Index))
	{
		return false;
	}
	if (const ABSCreature* Body = Things[Index].Creature.Get())
	{
		// Its feet: a creature's place is its capsule's middle.
		OutLocation = Body->GetActorLocation() - FVector(0.0, 0.0, Body->GetSimpleCollisionHalfHeight());
		return true;
	}
	if (!GroundThing(Things[Index]))
	{
		return false;
	}
	OutLocation = Things[Index].Pos;
	return true;
}

// ------------------------------------------------------------------------------------------------ using

float UBSQuestSubsystem::UseRangeOf(FName ObjectId) const
{
	if (!ObjectId.IsNone())
	{
		for (const FBSQuestThingUse& Use : Settings->ThingUses)
		{
			if (Use.Object == ObjectId && Use.Range > 0.f)
			{
				return Use.Range;
			}
		}
	}
	return Settings->UseRange;
}

bool UBSQuestSubsystem::IsInUseReach(const FVector& At, const AActor* Hero, FName ObjectId) const
{
	if (!Hero)
	{
		return false;
	}
	const FVector Feet = Hero->GetActorLocation() - FVector(0.0, 0.0, Hero->GetSimpleCollisionHalfHeight());
	return FVector::Dist2D(At, Feet) <= UseRangeOf(ObjectId) && FMath::Abs(At.Z - Feet.Z) <= Settings->UseHeight;
}

bool UBSQuestSubsystem::FindThingAtScreen(float X, float Y, FName& OutObjectId, int32& OutPoint) const
{
	const APlayerController* Controller = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!Controller || !Settings->bEnabled)
	{
		return false;
	}
	int32 Best = INDEX_NONE;
	double BestPixels = FMath::Square(static_cast<double>(Settings->ClickPixels));
	FVector BestWhere = FVector::ZeroVector;
	for (int32 Index = 0; Index < Things.Num(); ++Index)
	{
		FVector Where;
		FVector2D At;
		FName QuestId;
		bool bUsable = false;
		FindObjectiveFor(Things[Index], QuestId, bUsable);
		if ((!bUsable && !IsGateAfterQuest(Things[Index]) && !IsLedger(Things[Index])) || Settings->Marks.IsValidIndex(Things[Index].Mark)
			|| !ThingBodyAt(Things[Index], Where) || !Controller->ProjectWorldLocationToScreen(Where + FVector(0.0, 0.0, 50.0), At))
		{
			continue;
		}
		const double Pixels = FVector2D::DistSquared(At, FVector2D(X, Y));
		if (Pixels < BestPixels)
		{
			BestPixels = Pixels;
			Best = Index;
			BestWhere = Where;
		}
	}
	if (Best == INDEX_NONE)
	{
		return false;
	}
	// Only what the player can see is chosen by a click: a thing behind a house or a hill is not under the pointer for
	// him (the judge's read of 2 Dec 2026: a click on apparently empty ground chose a hidden thing and kept the target).
	if (Controller->PlayerCameraManager)
	{
		FCollisionQueryParams Params(SCENE_QUERY_STAT(BSQuestThingClick), false);
		Params.AddIgnoredActor(Things[Best].Actor.Get());
		Params.AddIgnoredActor(Things[Best].Creature.Get());
		Params.AddIgnoredActor(Controller->GetPawn());
		const FVector Eye = Controller->PlayerCameraManager->GetCameraLocation();
		const FCollisionObjectQueryParams Still(ECC_WorldStatic);
		// A thing that is a model of the level is not hidden by that model itself (the paddock's gate has a box of
		// collision, and the look ends in it; paddock-fence-001). Only a hit on that very model is its own: a
		// component of its own is the model whole (its collision may reach past its mesh's box); where the model is
		// one of many instances of its component, the hit must be on that instance (another of them hides it as
		// anything else does).
		const UPrimitiveComponent* OwnModel = Things[Best].bHasModel ? Things[Best].Model.Get() : nullptr;
		const int32 OwnInstance = Things[Best].ModelInstance;
		auto Hidden = [&](const FVector& To)
		{
			FHitResult Hit;
			return GetWorld()->LineTraceSingleByObjectType(Hit, Eye, To, Still, Params)
				&& !(OwnModel && Hit.GetComponent() == OwnModel && (OwnInstance == INDEX_NONE || Hit.Item == OwnInstance));
		};
		if (Hidden(BestWhere + FVector(0.0, 0.0, 50.0)) && Hidden(BestWhere + FVector(0.0, 0.0, 15.0)))
		{
			return false;
		}
	}
	OutObjectId = Things[Best].Id;
	OutPoint = Things[Best].Point;
	return true;
}

bool UBSQuestSubsystem::IsHiddenByDistance(const FBSQuestThing& Thing) const
{
	const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id);
	if (!Object || Object->ShownWithinCm <= 0.f)
	{
		return false;
	}
	const ACharacter* Hero = ThingHero(GetWorld());
	return !Hero || FVector::Dist2D(Hero->GetActorLocation(), Thing.Pos) > Object->ShownWithinCm;
}

bool UBSQuestSubsystem::UseThing(FName ObjectId, int32 Point)
{
	const ACharacter* Hero = ThingHero(GetWorld());
	const int32 Index = FindThing(ObjectId, Point);
	FVector At;
	if (!Hero || !Settings->bEnabled || !Things.IsValidIndex(Index) || !ThingBodyAt(Things[Index], At))
	{
		return false;
	}
	FName QuestId;
	bool bUsable = false;
	FindObjectiveFor(Things[Index], QuestId, bUsable);
	if ((!bUsable && !IsGateAfterQuest(Things[Index]) && !IsLedger(Things[Index])) || (!IsInUseReach(At, Hero, ObjectId) && !IsUsedFromBelow(ObjectId, At, Hero)))
	{
		return false;
	}
	return DoUse(Index);
}

bool UBSQuestSubsystem::IsUsedFromBelow(FName ObjectId, const FVector& At, const AActor* Hero) const
{
	if (!Hero || !Settings->UsedFromBelow.Contains(ObjectId))
	{
		return false;
	}
	const FVector Feet = Hero->GetActorLocation() - FVector(0.0, 0.0, Hero->GetSimpleCollisionHalfHeight());
	return At.Z - Feet.Z > Settings->UseHeight && FVector::Dist2D(At, Feet) <= Settings->UseFromBelowRange;
}

bool UBSQuestSubsystem::HandleUseKey()
{
	return UseNearest();
}

bool UBSQuestSubsystem::HandleWorldClick(float X, float Y)
{
	if (bShellRound)
	{
		// The swindler's cups (BSQuestSwindle.cpp). The old way's round only: there a click on the world is the one way
		// to a cup. A round with the choosing (quests-002-fix-1) hears its own layer and keys alone: a press that
		// reaches the world during it (the layer let it through to a menu over the table, and no control of the menu
		// was under it) is the round's as well, and chooses nothing.
		return bShellOldRound ? PickShellAtScreen(X, Y) : true;
	}
	return UseAtScreen(X, Y);
}

bool UBSQuestSubsystem::UseNearest()
{
	const ACharacter* Hero = ThingHero(GetWorld());
	if (!Hero || !Settings->bEnabled)
	{
		return false;
	}
	const FVector Eye = Hero->GetActorLocation();
	int32 Best = INDEX_NONE;
	double BestDistance = TNumericLimits<double>::Max();
	for (int32 Index = 0; Index < Things.Num(); ++Index)
	{
		const FBSQuestThing& Thing = Things[Index];
		FVector At;
		if (!ThingBodyAt(Thing, At))
		{
			continue;
		}
		FName QuestId;
		bool bUsable = false;
		FindObjectiveFor(Thing, QuestId, bUsable);
		// (One used from beneath counts as at the edge of F's reach: a thing beside him comes first.)
		const bool bBelow = IsUsedFromBelow(Thing.Id, At, Hero);
		const double Distance = bBelow ? FMath::Min(FVector::Dist2D(At, Eye), static_cast<double>(UseRangeOf(Thing.Id))) : FVector::Dist2D(At, Eye);
		if ((bUsable || IsGateAfterQuest(Thing) || IsLedger(Thing)) && Distance <= BestDistance && (bBelow || IsInUseReach(At, Hero, Thing.Id)))
		{
			BestDistance = Distance;
			Best = Index;
		}
	}
	if (Best == INDEX_NONE)
	{
		// No thing of a quest: a seat he looks at, if one is in reach and free.
		return SitOnNearest();
	}
	// The thing has the key, whether it could be used or said why not (no lens, no guild), as the interface's prompt over
	// the action bar says ("F: The Sixth Chair"). Until the comb (22 Nov 2026) a person who stood nearer than the thing
	// kept the key: since the village's round of that day the inn's people stand at its door beside the sixth chair, and
	// the prompt named the chair while F talked to Nell Oakes, 60 cm away; Yrvane beside her ledger did the same on the
	// test level. A person is still talked to with a right click, or with F once no quest wants the thing.
	DoUse(Best);
	return true;
}

bool UBSQuestSubsystem::UseAtScreen(float X, float Y)
{
	const ACharacter* Hero = ThingHero(GetWorld());
	const APlayerController* Controller = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!Hero || !Controller || !Settings->bEnabled)
	{
		return false;
	}
	int32 Best = INDEX_NONE;
	double BestPixels = FMath::Square(static_cast<double>(Settings->ClickPixels));
	for (int32 Index = 0; Index < Things.Num(); ++Index)
	{
		FVector Where;
		FVector2D At;
		if (!ThingBodyAt(Things[Index], Where) || !Controller->ProjectWorldLocationToScreen(Where + FVector(0.0, 0.0, 50.0), At))
		{
			continue;
		}
		const double Pixels = FVector2D::DistSquared(At, FVector2D(X, Y));
		if (Pixels < BestPixels)
		{
			BestPixels = Pixels;
			Best = Index;
		}
	}
	if (Best == INDEX_NONE)
	{
		// No thing under the click: the seat F would take, if the click is on it.
		const int32 Seat = FindSeat(Hero);
		FVector2D At;
		if (Seats.IsValidIndex(Seat) && Controller->ProjectWorldLocationToScreen(Seats[Seat].Middle + FVector(0.0, 0.0, 50.0), At)
			&& FVector2D::DistSquared(At, FVector2D(X, Y)) < FMath::Square(static_cast<double>(Settings->ClickPixels)))
		{
			return BeginSeat(Seat, NAME_None, NAME_None);
		}
		return false;
	}
	FName QuestId;
	bool bUsable = false;
	FindObjectiveFor(Things[Best], QuestId, bUsable);
	if (!bUsable && !IsGateAfterQuest(Things[Best]) && !IsLedger(Things[Best]))
	{
		return false;   // a post to ride past, a lamb that follows already: a click does nothing with it
	}
	FVector BestAt;
	ThingBodyAt(Things[Best], BestAt);
	if (!IsInUseReach(BestAt, Hero, Things[Best].Id) && !IsUsedFromBelow(Things[Best].Id, BestAt, Hero))
	{
		ShowError(BSLOC("You are too far away"));
		return true;
	}
	DoUse(Best);
	return true;
}

bool UBSQuestSubsystem::UseThingByName(FName ObjectId, int32 Point)
{
	const ACharacter* Hero = ThingHero(GetWorld());
	const int32 Index = FindThing(ObjectId, Point);
	FVector At;
	if (!Hero || !Things.IsValidIndex(Index) || !ThingBodyAt(Things[Index], At))
	{
		return false;
	}
	FName QuestId;
	bool bUsable = false;
	FindObjectiveFor(Things[Index], QuestId, bUsable);
	if (!bUsable && !IsGateAfterQuest(Things[Index]) && !IsLedger(Things[Index]))
	{
		Note(FString::Printf(TEXT("%s #%d: no quest of the log wants it now"), *ObjectId.ToString(), Point + 1));
		return false;
	}
	if (FVector::Dist2D(At, Hero->GetActorLocation()) > UseRangeOf(ObjectId))
	{
		ShowError(BSLOC("You are too far away"));
		return false;
	}
	return DoUse(Index);
}

FName UBSQuestSubsystem::StartOpenScenes(FName QuestId)
{
	// What was just done may open a told piece (sitting down in the sixth chair): its teller begins without being asked.
	UBSQuestSession* Session = GetSession();
	UBSNpcSubsystem* People = GetPeople();
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	const FBSQuestProgress* Progress = Session ? Session->Progress.Find(QuestId) : nullptr;
	// (On a server a told piece is everybody's: none begins for one player's quest. The quests that have one are not
	// online yet, WorksOnline.)
	if (!Quest || !Progress || !People || Served)
	{
		return NAME_None;
	}
	FName Told;
	TArray<const FBSQuestObjectiveSpec*> Open;
	GetOpenObjectives(*Quest, *Progress, Open);
	for (const FBSQuestObjectiveSpec* Objective : Open)
	{
		if (Objective->Type == ThingListen && People->GetSequenceId() == Objective->TargetId)
		{
			Told = Objective->TargetId;   // it is being told already (or waits for him)
		}
		else if (Objective->Type == ThingListen)
		{
			const bool bBegan = People->PlayScene(Objective->TargetId);
			Note(FString::Printf(TEXT("%s %s: %s %s"), *QuestId.ToString(), *Objective->Id.ToString(), *Objective->TargetId.ToString(),
				bBegan ? TEXT("begins by itself") : TEXT("cannot begin: its teller is not near (ask them)")));
			if (bBegan)
			{
				Told = Objective->TargetId;
			}
		}
	}
	return Told;
}

bool UBSQuestSubsystem::OpenGlass(FBSQuestThing& Thing, FName QuestId, FName ObjectiveId)
{
	UBSSpyglassSubsystem* Glass = UBSSpyglassSubsystem::Get(this);
	FVector At = Thing.Pos;
	ThingBodyAt(Thing, At);
	if (!Glass || !Glass->Open(QuestId, ObjectiveId, At))
	{
		return false;
	}
	++GlassOpening;   // (a sight's answer is for the opening it was asked in: an older one's changes nothing in this lens)
	AskedSights.Reset();
	Note(FString::Printf(TEXT("%s: the hero looks through it"), *Thing.Id.ToString()));
	OnThingUsed.Broadcast(Thing.Id, Thing.Point);
	return true;
}

bool UBSQuestSubsystem::ArmHands(int32 Index)
{
	UBSHandWorkSubsystem* Hands = UBSHandWorkSubsystem::Get(this);
	ACharacter* Hero = ThingHero(GetWorld());
	if (!Hands || !Hero || Served || !Things.IsValidIndex(Index) || !UBSHandWorkSubsystem::FindRow(Things[Index].Id))
	{
		return false;   // (the seats have clips of their own: BSQuestSeats.cpp)
	}
	const FBSQuestThing& Thing = Things[Index];
	FHandsHold Hold;
	Hold.bOn = true;
	Hold.Id = Thing.Id;
	Hold.Point = Thing.Point;
	Hold.At = Thing.Pos;
	FBSHandPlace Place(Thing.Pos, Thing.Yaw);
	if (const ABSCreature* Creature = Thing.Creature.Get())
	{
		Place.Foot = FTransform(Creature->GetActorRotation(), Creature->GetActorLocation() - FVector(0.0, 0.0, Creature->GetSimpleCollisionHalfHeight()));
		Place.Body = Creature->GetMesh();
	}
	else if (Thing.Animal != INDEX_NONE)
	{
		const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
		const ABSStableAnimal* Animal = Stable ? Stable->GetBody(Thing.Animal) : nullptr;
		Place.Body = Animal ? Animal->GetMesh() : nullptr;
	}
	else if (const ABSQuestObject* Actor = Thing.Actor.Get())
	{
		Place.Foot = Actor->GetBodyPlace();
	}
	// (What the hand was on its way to until now is done with: Arm ends that work first, and what waited for it runs.
	// The list of the things is not looked at again here.)
	if (!Hands->Arm(Hero, Hold.Id, Place))
	{
		return false;
	}
	if (ABSQuestObject* Left = HandsHold.Taken.Get())
	{
		Left->Destroy();   // (the use before this one: its hand will not come now)
	}
	Hold.Serial = ++HandsSerial;
	HandsHold = Hold;
	return true;
}

void UBSQuestSubsystem::TakeAway(FBSQuestThing& Thing)
{
	if (ABSQuestObject* Actor = Thing.Actor.Get())
	{
		if (IsHandOnWayTo(Thing.Id, Thing.Point))
		{
			// It is his already; it stands, with no name and no glow, till his hand is on it.
			Actor->SetState(false, Actor->IsSpent());
			Actor->SetNeed(false, NAME_None, Settings->WantedEffect);
			HandsHold.Taken = Actor;
		}
		else
		{
			Actor->Destroy();
		}
		Thing.Actor = nullptr;
	}
}

void UBSQuestSubsystem::HandIsThere(uint32 Serial)
{
	if (Serial != HandsHold.Serial)
	{
		return;   // (another use's hold now: this one's thing went with it)
	}
	if (ABSQuestObject* Taken = HandsHold.Taken.Get())
	{
		Taken->Destroy();
	}
	HandsHold = FHandsHold();
	NextThings = 0.0;
}

void UBSQuestSubsystem::HandTo(FName NpcId)
{
	ACharacter* Hero = ThingHero(GetWorld());
	const UBSNpcSubsystem* People = GetPeople();
	const ABSNpcCharacter* Person = People ? People->FindNpc(NpcId) : nullptr;
	if (Hero && Person && !Served)
	{
		UBSHandWorkSubsystem::Do(Hero, TEXT("person"), FBSHandPlace(Person->GetActorLocation()));
	}
}

bool UBSQuestSubsystem::DoUse(int32 Index)
{
	// Since 14 Dec 2026 his hands do what he does. Where the thing
	// stands is asked before the use, which may take it away; the use itself is as it ever was, and at the press.
	UBSHandWorkSubsystem* Hands = UBSHandWorkSubsystem::Get(this);
	const FName Id = Things.IsValidIndex(Index) ? Things[Index].Id : NAME_None;
	const int32 Point = Things.IsValidIndex(Index) ? Things[Index].Point : 0;
	const bool bHands = ArmHands(Index);
	if (!Things.IsValidIndex(Index) || Things[Index].Id != Id || Things[Index].Point != Point)
	{
		Index = FindThing(Id, Point);   // (what waited for his hand before changed the list, armed or not)
	}
	const uint32 Serial = bHands ? HandsHold.Serial : 0;
	const bool bDone = UseNow(Index);
	if (bHands && bDone)
	{
		TWeakObjectPtr<UBSQuestSubsystem> Weak(this);
		Hands->Go([Weak, Serial]()
		{
			if (UBSQuestSubsystem* Self = Weak.Get())
			{
				Self->HandIsThere(Serial);
			}
		});
	}
	else if (bHands)
	{
		Hands->Disarm();
		HandIsThere(Serial);
	}
	return bDone;
}

bool UBSQuestSubsystem::UseNow(int32 Index)
{
	UBSQuestSession* Session = GetSession();
	UBSNpcSubsystem* People = GetPeople();
	if (!Session || !Things.IsValidIndex(Index))
	{
		return false;
	}
	FBSQuestThing& Thing = Things[Index];
	FName QuestId;
	bool bUsable = false;
	const FBSQuestObjectiveSpec* Objective = FindObjectiveFor(Thing, QuestId, bUsable);
	if (Thing.Animal != INDEX_NONE && Thing.Id == ThingPaddockMount)
	{
		// One of the stable's animals: the grass is offered to it (the quest's step), or it is taken (afterwards).
		return ((Objective && bUsable) || IsGateAfterQuest(Thing)) && OfferSweetgrass(Index);
	}
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		// (online-a-001: a seat, the guild's book, a mount's choice and a board have requests of their own.)
		bool bKindDone = false;
		if (UseKindOnline(Index, Objective, bUsable, QuestId, bKindDone))
		{
			return bKindDone;
		}
		// (A chest's window opens here, below: the server is asked when he takes all. A glass is asked for as any thing
		// is, and opens with the server's answer, HearUse: what he finds in it counts from that opening.)
		const FBSQuestObjectSpec* Opens = Data.Objects.Find(Thing.Id);
		if (!Objective || !bUsable || !(Opens && Opens->bLoot))
		{
			return Objective && bUsable && AskUse(Thing, *Objective);
		}
	}
	if (!Objective || !bUsable)
	{
		if (IsGateAfterQuest(Thing))
		{
			OpenMountChoice();
			return true;
		}
		if (const FBSBoardSpec* Board = Data.FindBoardOfObject(Thing.Id))
		{
			// A village's notice board: its window, three notices to take one of (board-001).
			OpenBoard(Board->Id, Thing.Pos);
			return true;
		}
		if (IsLedger(Thing))
		{
			// With no quest that asks for it: the ledger is read and signed all the same.
			GuildLedgerAt = Thing.Pos;
			bGuildLedger = true;
			return true;
		}
		return false;
	}
	const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id);
	const FName ObjectiveId = Objective->Id;
	const FName Type = Objective->Type;

	// A chest to loot (quests-002, the treasure): its window opens with what it holds; taking all counts.
	if (Object && Object->bLoot)
	{
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		if (Quest && OpenLoot(*Quest, *Objective))
		{
			OnThingUsed.Broadcast(Thing.Id, Thing.Point);
			return true;
		}
		return false;
	}

	if (Type == ThingChooseMount)
	{
		// Oswin's words for the paddock ("Six in the paddock and all six are curious..."), once, as the window opens.
		if (const FBSQuestSpec* Quest = Data.Find(QuestId))
		{
			SayObjectiveLine(*Quest, *Objective);
		}
		OpenMountChoice();
		return true;
	}
	if (Type == ThingGuild)
	{
		// The ledger's window (the interface's): the guilds of the design to sign under, or a guild of his own to found.
		// Until 30 Nov 2026 the ledger only refused a hero with no guild, and the one way into a guild was an AI
		// recruiter's whisper. A hero who comes to it in a guild already (asked in on the road) is counted at once.
		// The window is open before anything is counted: what listens to the count may make the things anew.
		const FName ThingId = Thing.Id;
		const int32 ThingPoint = Thing.Point;
		GuildLedgerAt = Thing.Pos;
		bGuildLedger = true;
		const ACharacter* Hero = ThingHero(GetWorld());
		if (Hero && !Cast<IBSHeroPawn>(Hero)->GetIdentity().Guild.IsEmpty())
		{
			Note(FString::Printf(TEXT("%s: the hero stands under the banner of %s"), *ThingId.ToString(), *Cast<IBSHeroPawn>(Hero)->GetIdentity().Guild));
			Advance(QuestId, ObjectiveId, 1);
			OnThingUsed.Broadcast(ThingId, ThingPoint);
		}
		return true;
	}
	if (Type == ThingCollect)
	{
		return CountGathered(Thing, QuestId, *Objective);
	}

	// To sit in: he goes and sits down, and it counts when he is seated (BSQuestSeats.cpp).
	if (Object && Object->Kind == TEXT("sit") && Settings->bSeats)
	{
		const FName SeatId = Thing.Point == 0 ? Thing.Id : FName(*FString::Printf(TEXT("%s_%d"), *Thing.Id.ToString(), Thing.Point + 1));
		const int32 Seat = FindSeatIndex(SeatId);
		if (Seats.IsValidIndex(Seat))
		{
			return BeginSeat(Seat, QuestId, ObjectiveId);
		}
	}

	// A glass to look through (Ilyra's spyglass): the camera goes into it, and each sight counts when the player holds
	// it in the middle of the lens (BSSpyglass.h). Until 30 Nov 2026 each press of F printed the next sight's line.
	if (Objective->SightList.Num() > 0)
	{
		return OpenGlass(Thing, QuestId, ObjectiveId);
	}

	// To use: a thing, or a creature that is found.
	if (Thing.bCreature)
	{
		return UseLed(Thing, QuestId, *Objective);
	}
	return CountUsed(Thing, QuestId, *Objective);
}

bool UBSQuestSubsystem::UseLed(FBSQuestThing& Thing, FName QuestId, const FBSQuestObjectiveSpec& Objective)
{
	if (ABSCreature* Body = Thing.Creature.Get())
	{
		// Combat's own lamb walks after the hero's unit, and eats where it stands when he rides or is far ahead.
		const FBSQuestCreatureSpec* Creature = Data.Creatures.Find(Thing.Id);
		if (!Body->FollowUnit(GetPlayerCombat(), Settings->FollowDistance, Settings->FollowLoseDistance, Creature ? Creature->RunSpeed : 0.f))
		{
			Tell(EBSQuestWord::LedWontCome, QuestId, Thing.Id);
			return false;
		}
	}
	Thing.bFollowing = true;
	if (Objective.Type == ThingEscort)
	{
		Note(FString::Printf(TEXT("%s is called again: it follows the hero"), *Thing.Id.ToString()));
		OnThingUsed.Broadcast(Thing.Id, Thing.Point);
		return true;
	}
	Note(FString::Printf(TEXT("%s is found: it follows the hero"), *Thing.Id.ToString()));
	const FName ThingId = Thing.Id;
	const int32 ThingPoint = Thing.Point;
	Advance(QuestId, Objective.Id, 1);
	OnThingUsed.Broadcast(ThingId, ThingPoint);
	return true;
}

double UBSQuestSubsystem::RespawnSecondsOf(FName ObjectId) const
{
	const FBSQuestObjectSpec* Object = Data.Objects.Find(ObjectId);
	return FMath::Max(Object ? Object->RespawnSeconds : 0.f, Settings->MinRespawnSeconds);
}

bool UBSQuestSubsystem::CountGathered(FBSQuestThing& Thing, FName QuestId, const FBSQuestObjectiveSpec& Objective)
{
	const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id);
	const FName Item = Object && !Object->Gives.IsNone() ? Object->Gives : Objective.Item;
	const FName ObjectiveId = Objective.Id;
	const FName ThingId = Thing.Id;   // (what listens to the count may make the things anew)
	const int32 ThingPoint = Thing.Point;
	Thing.GoneUntil = Now + RespawnSecondsOf(Thing.Id);
	// It is his at the press, and gone from the world as his hand is on it. He is never held: any key ends the clip, and the thing is gone with it. A hero with no
	// clip to play (on a mount, at a run) has it gone at once, as it was. A_Hero_Gather stays in the project, unused.
	TakeAway(Thing);
	Note(FString::Printf(TEXT("%s #%d picked up; back in %.0f s"), *Thing.Id.ToString(), Thing.Point + 1, Thing.GoneUntil - Now));
	GiveItem(Item, 1, true);
	Advance(QuestId, ObjectiveId, 1);
	OnThingUsed.Broadcast(ThingId, ThingPoint);
	return true;
}

bool UBSQuestSubsystem::CountUsed(FBSQuestThing& Thing, FName QuestId, const FBSQuestObjectiveSpec& Objective)
{
	UBSQuestSession* Session = GetSession();
	UBSNpcSubsystem* People = GetPeople();
	const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id);
	const FName ObjectiveId = Objective.Id;
	const FName ThingId = Thing.Id;
	const int32 ThingPoint = Thing.Point;
	if (!Session)
	{
		return false;
	}
	if (!Objective.Item.IsNone())
	{
		if (GetItemCount(Objective.Item) < 1)
		{
			Tell(EBSQuestWord::NeedItem, NAME_None, Objective.Item);
			return false;
		}
		// Used up, unless a later objective of the quest still asks for it (the taper goes on to the bridge's guard).
		bool bNeededLater = false;
		if (const FBSQuestSpec* Quest = Data.Find(QuestId))
		{
			bool bPast = false;
			for (const FBSQuestStepSpec& Step : Quest->Steps)
			{
				for (const FBSQuestObjectiveSpec& Other : Step.Objectives)
				{
					bNeededLater |= bPast && Other.Item == Objective.Item;
					bPast |= Other.Id == ObjectiveId;
				}
			}
		}
		const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
		const bool bLastUse = Progress && Progress->Counts.FindRef(ObjectiveId) + 1 >= Objective.Count;
		// "item_each": one is used up at each use (a portion of feed for each pig, quests-002).
		if ((Objective.bItemEach || (!bNeededLater && bLastUse)) && !TakeItem(Objective.Item, 1))
		{
			// Nothing is counted for a use whose thing could not be given (the judge's read of quests-002).
			Tell(EBSQuestWord::NeedItem, NAME_None, Objective.Item);
			return false;
		}
	}
	if (Thing.Animal != INDEX_NONE && !Served)   // (online it eats on his own client: HearUse)
	{
		// An animal that is the object (the granny's pigs): it eats at the press, and his hand comes to it with the feed.
		UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
		ACharacter* Hero = ThingHero(GetWorld());
		if (Stable && Hero)
		{
			Stable->Feed(Thing.Animal, Hero);
		}
	}
	if (Object && (Object->Points.Num() > 1 || !Object->WorldChange.IsNone()))
	{
		const FName Key = UsedKey(Thing.Id, Thing.Point);
		Session->UsedPoints.Add(Key);
		Session->UsedPointQuests.Add(Key, QuestId);
	}
	if (Object && !Object->WorldChange.IsNone() && People && !Served)
	{
		People->SetWorldState(Object->WorldChange, true);   // its opposite (beacon_dark) goes off with it
	}
	Note(FString::Printf(TEXT("%s #%d used"), *Thing.Id.ToString(), Thing.Point + 1));
	if (const FBSQuestFire* Fire = Settings->FindFire(Thing.Id))
	{
		// The moment: the fire's stand-in catches at the next look at the things (this frame's), and the chat says it.
		if (!Fire->Line.IsEmpty() && !Served)   // (online his own client says it: HearUse)
		{
			Post(Fire->Line);
		}
		Note(FString::Printf(TEXT("%s burns: its fire's stand-in is lit and is in the level within %.0f m of the player"), *Thing.Id.ToString(), Fire->SeenFrom / 100.f));
	}
	Advance(QuestId, ObjectiveId, 1);
	OnThingUsed.Broadcast(ThingId, ThingPoint);
	StartOpenScenes(QuestId);
	NextThings = 0.0;
	return true;
}

// ------------------------------------------------------------------------------------------------ the gate of light

void UBSQuestSubsystem::UpdateGate()
{
	UWorld* World = GetWorld();
	const ACharacter* Hero = ThingHero(World);
	// The one point a ride has him pass next (of posts in their order only the next is wanted).
	int32 Next = INDEX_NONE;
	FName NextQuest;
	if (Settings->bGates && Hero && World)
	{
		for (int32 Index = 0; Index < Things.Num(); ++Index)
		{
			const FBSQuestThing& Thing = Things[Index];
			if (Thing.bCreature || Thing.Mark != INDEX_NONE || Thing.Animal != INDEX_NONE || Thing.bNoGround)
			{
				continue;
			}
			FName QuestId;
			bool bUsable = false;
			const FBSQuestObjectiveSpec* Objective = FindObjectiveFor(Thing, QuestId, bUsable);
			if (Objective && Objective->Type == ThingRide && FVector::Dist2D(Thing.Pos, Hero->GetActorLocation()) <= Settings->GateSeenFrom)
			{
				Next = Index;
				NextQuest = QuestId;
				break;
			}
		}
	}
	UpdateGateAfter(Next, NextQuest);
	if (Next == GateThing && (Next == INDEX_NONE || Gate.IsValid()))
	{
		return;
	}
	if (ABSQuestGate* Old = Gate.Get())
	{
		Old->Destroy();
	}
	Gate = nullptr;
	GateThing = INDEX_NONE;
	if (Next == INDEX_NONE || !GroundThing(Things[Next]))
	{
		return;
	}
	const FBSQuestThing& Thing = Things[Next];
	// Across the way. The way through a point runs from the point before it to the point after it; at the first it
	// runs on to the second, at the last it comes from the one before (and for a single point, from where he is). The
	// ride goes on past an object's last post to the next ride of its step (the lap's finish, lap-001).
	const int32 Before = FindRideNeighbour(Next, -1, NextQuest);
	const int32 After = FindRideNeighbour(Next, 1, NextQuest);
	// The gate stands where the point is ridden through: at the thing, or in the middle of the way beside it (a post on
	// the verge), on the ground there.
	FVector At = RidePoint(Thing);
	if (Thing.bHasPass)
	{
		const UBSNpcSubsystem* People = GetPeople();
		FVector AtGround;
		if (!People || !People->FindGroundAt(FVector2D(At.X, At.Y), AtGround))
		{
			return;   // no ground found there at this look: asked again at the next (no gate at the post's own height meanwhile)
		}
		At.Z = AtGround.Z;
	}
	const FVector From = Things.IsValidIndex(Before) ? RidePoint(Things[Before]) : (Things.IsValidIndex(After) ? At : Hero->GetActorLocation());
	const FVector To = Things.IsValidIndex(After) ? RidePoint(Things[After]) : At;
	const FVector Way = FVector(To.X - From.X, To.Y - From.Y, 0.0);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ABSQuestGate* Made = World->SpawnActor<ABSQuestGate>(ABSQuestGate::StaticClass(), At, FRotator(0.f, Way.IsNearlyZero() ? Thing.Yaw : static_cast<float>(Way.Rotation().Yaw), 0.f), Params);
	if (!Made)
	{
		return;
	}
	FBSQuestGateLook Look = Settings->Gate;
	// As wide as the pass counts, so that riding through it is what counts.
	Look.Width = FMath::Min(Look.Width, Settings->RideRadius * 2.f);
	Made->Setup(Look, false);
	Gate = Made;
	GateThing = Next;
	Note(FString::Printf(TEXT("the gate of light stands at %s #%d, x=%.0f y=%.0f z=%.0f (%.0f cm from the thing), across the way from x=%.0f y=%.0f"), *Thing.Id.ToString(), Thing.Point + 1, At.X, At.Y, At.Z,
		FVector::Dist2D(At, Thing.Pos), From.X, From.Y));
}

FVector UBSQuestSubsystem::RidePoint(const FBSQuestThing& Thing) const
{
	const UBSNpcSubsystem* People = GetPeople();
	if (!Thing.bHasPass || !People)
	{
		return Thing.Pos;
	}
	const FVector2D At = People->DesignToLevel(Thing.DesignPass);
	return FVector(At.X, At.Y, Thing.Pos.Z);
}

ABSQuestGate* UBSQuestSubsystem::MakeLandingRing(const FBSQuestThing& Thing, const FBSQuestMark& Mark)
{
	UWorld* World = GetWorld();
	const UBSNpcSubsystem* People = GetPeople();
	if (!World || !People || Mark.RingRadius <= 0.f)
	{
		return nullptr;
	}
	// The ground under the ring: its slope from eight points on it, and how far the ground rises over that plane, so
	// that the ring lies along the meadow and nowhere sinks into it.
	const double Radius = Mark.RingRadius;
	TArray<FVector> Around;
	for (int32 Index = 0; Index < 8; ++Index)
	{
		const double Angle = 2.0 * PI * Index / 8.0;
		FVector Ground;
		const FVector2D At(Thing.Pos.X + Radius * FMath::Cos(Angle), Thing.Pos.Y + Radius * FMath::Sin(Angle));
		if (People->FindGroundAt(At, Ground))
		{
			Around.Add(Ground);
		}
	}
	if (Around.Num() < 8)
	{
		return nullptr;   // not all of its ground is found at this look: asked again at the next, never laid level into a slope
	}
	FVector Middle = Thing.Pos;
	FVector Up = FVector::UpVector;
	{
		const double SlopeX = (Around[0].Z - Around[4].Z) / (2.0 * Radius);
		const double SlopeY = (Around[2].Z - Around[6].Z) / (2.0 * Radius);
		Up = FVector(-SlopeX, -SlopeY, 1.0).GetSafeNormal();
		double Mean = 0.0;
		for (const FVector& Point : Around)
		{
			Mean += Point.Z;
		}
		Middle.Z = Mean / 8.0;
		double Over = 0.0;
		for (const FVector& Point : Around)
		{
			const double Plane = Middle.Z + SlopeX * (Point.X - Middle.X) + SlopeY * (Point.Y - Middle.Y);
			Over = FMath::Max(Over, Point.Z - Plane);
		}
		Middle.Z += Over;
	}
	Middle.Z += Settings->LandingRing.Tube * 0.6f;
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// The gate's ring stands across its own X: laid with X up it lies on the ground.
	ABSQuestGate* Ring = World->SpawnActor<ABSQuestGate>(ABSQuestGate::StaticClass(), Middle, FRotationMatrix::MakeFromX(Up).Rotator(), Params);
	if (!Ring)
	{
		return nullptr;
	}
	FBSQuestGateLook Look = Settings->LandingRing;
	Look.Width = Mark.RingRadius * 2.f;
	Look.RingRise = 0.f;
	Ring->Setup(Look, true);
	return Ring;
}

int32 UBSQuestSubsystem::FindRideNeighbour(int32 ThingIndex, int32 Direction, FName QuestId) const
{
	if (!Things.IsValidIndex(ThingIndex) || Direction == 0)
	{
		return INDEX_NONE;
	}
	const FBSQuestThing& Thing = Things[ThingIndex];
	const FBSQuestObjectSpec* Object = Data.Objects.Find(Thing.Id);
	if (!Object)
	{
		return INDEX_NONE;
	}
	// Along the object's own posts first.
	const int32 Along = FindThing(Thing.Id, Thing.Point + Direction);
	if (Along != INDEX_NONE && Object->bOrdered)
	{
		return Along;
	}
	if (Object->Points.Num() > 1 && !Object->bOrdered)
	{
		return Along;   // a thing of several in no order: its next of the data, as before
	}
	// Past its end: the ride objective beside its own in the same step, one after the other (not a step in any order).
	// In the quest that wants the point, where the caller knows it: two quests may ride past the same posts.
	for (const FBSQuestSpec& Quest : Data.Quests)
	{
		if (!QuestId.IsNone() && Quest.Id != QuestId)
		{
			continue;
		}
		for (const FBSQuestStepSpec& Step : Quest.Steps)
		{
			for (int32 Index = 0; Index < Step.Objectives.Num(); ++Index)
			{
				const FBSQuestObjectiveSpec& Objective = Step.Objectives[Index];
				if (Objective.TargetId != Thing.Id || Objective.Type != ThingRide)
				{
					continue;
				}
				const int32 Other = Index + Direction;
				if (Step.bAnyOrder || !Step.Objectives.IsValidIndex(Other) || Step.Objectives[Other].Type != ThingRide)
				{
					return INDEX_NONE;
				}
				const FBSQuestObjectSpec* OtherObject = Data.Objects.Find(Step.Objectives[Other].TargetId);
				if (!OtherObject || OtherObject->Points.Num() == 0)
				{
					return INDEX_NONE;
				}
				return FindThing(OtherObject->Id, Direction > 0 ? 0 : OtherObject->Points.Num() - 1);
			}
		}
	}
	return INDEX_NONE;
}

void UBSQuestSubsystem::UpdateGateAfter(int32 Next, FName QuestId)
{
	// The point after the next one: a faint gate, so that the ride's way reads at a glance (lap-001).
	const int32 After = (Settings->bGateAfter && Next != INDEX_NONE) ? FindRideNeighbour(Next, 1, QuestId) : INDEX_NONE;
	if (After == GateAfterThing && (After == INDEX_NONE || GateAfter.IsValid()))
	{
		return;
	}
	if (ABSQuestGate* Old = GateAfter.Get())
	{
		Old->Destroy();
	}
	GateAfter = nullptr;
	GateAfterThing = INDEX_NONE;
	UWorld* World = GetWorld();
	if (After == INDEX_NONE || !World || !GroundThing(Things[After]))
	{
		return;
	}
	const FBSQuestThing& Thing = Things[After];
	FVector At = RidePoint(Thing);
	if (Thing.bHasPass)
	{
		const UBSNpcSubsystem* People = GetPeople();
		FVector AtGround;
		if (!People || !People->FindGroundAt(FVector2D(At.X, At.Y), AtGround))
		{
			return;
		}
		At.Z = AtGround.Z;
	}
	// Across the way from the next point to the one after this.
	const int32 Beyond = FindRideNeighbour(After, 1, QuestId);
	const FVector From = RidePoint(Things[Next]);
	const FVector To = Things.IsValidIndex(Beyond) ? RidePoint(Things[Beyond]) : At;
	const FVector Way = FVector(To.X - From.X, To.Y - From.Y, 0.0);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ABSQuestGate* Made = World->SpawnActor<ABSQuestGate>(ABSQuestGate::StaticClass(), At, FRotator(0.f, Way.IsNearlyZero() ? Thing.Yaw : static_cast<float>(Way.Rotation().Yaw), 0.f), Params);
	if (!Made)
	{
		return;
	}
	FBSQuestGateLook Look = Settings->GateAfter;
	Look.Width = FMath::Min(Look.Width, Settings->RideRadius * 2.f);
	Made->Setup(Look, false);
	GateAfter = Made;
	GateAfterThing = After;
	Note(FString::Printf(TEXT("the faint gate after the next stands at %s #%d, x=%.0f y=%.0f z=%.0f"), *Thing.Id.ToString(), Thing.Point + 1, At.X, At.Y, At.Z));
}

bool UBSQuestSubsystem::GetGateAfter(FName& OutObject, int32& OutPoint, bool& bOutShown, FString& OutWhat) const
{
	const ABSQuestGate* Standing = GateAfter.Get();
	if (!Standing || !Things.IsValidIndex(GateAfterThing))
	{
		return false;
	}
	OutObject = Things[GateAfterThing].Id;
	OutPoint = Things[GateAfterThing].Point;
	bOutShown = Standing->IsShown(OutWhat);
	return true;
}

bool UBSQuestSubsystem::GetGate(FName& OutObject, int32& OutPoint, bool& bOutShown, FString& OutWhat) const
{
	const ABSQuestGate* Standing = Gate.Get();
	if (!Standing || !Things.IsValidIndex(GateThing))
	{
		return false;
	}
	OutObject = Things[GateThing].Id;
	OutPoint = Things[GateThing].Point;
	bOutShown = Standing->IsShown(OutWhat);
	return true;
}

// ------------------------------------------------------------------------------------------------ riding past, leading

void UBSQuestSubsystem::UpdateRide()
{
	const UBSQuestSession* Session = GetSession();
	const ACharacter* Hero = ThingHero(GetWorld());
	if (!Session || !Hero || Session->AcceptOrder.Num() == 0)
	{
		return;
	}
	const FVector Eye = Hero->GetActorLocation();
	for (int32 Index = 0; Index < Things.Num(); ++Index)
	{
		const FBSQuestThing& Thing = Things[Index];
		// Within the design's 6 m of the thing, or of the middle of its gate of light where that stands beside it: riding
		// through any part of the gate counts.
		const double Reach = FMath::Square(static_cast<double>(Settings->RideRadius));
		if (Thing.bCreature || (FVector::DistSquared2D(Thing.Pos, Eye) > Reach && (!Thing.bHasPass || FVector::DistSquared2D(RidePoint(Thing), Eye) > Reach)))
		{
			continue;
		}
		FName QuestId;
		bool bUsable = false;
		const FBSQuestObjectiveSpec* Objective = FindObjectiveFor(Thing, QuestId, bUsable);
		if (!Objective || Objective->Type != ThingRide)
		{
			continue;
		}
		if (!Hero->FindComponentByClass<UBSMountComponent>()->HasMount())
		{
			if (Now >= NextHint)
			{
				NextHint = Now + 15.0;
				Post(BSFMT("The lap is ridden: call your mount ({Key}) and ride through the gate again.", UBSKeyMap::Arg(this, TEXT("Key"), EBSKey::Mount)));
			}
			continue;
		}
		Note(FString::Printf(TEXT("%s #%d passed in the saddle, %.0f cm from it%s"), *Thing.Id.ToString(), Thing.Point + 1, FVector::Dist2D(Thing.Pos, Eye),
			Thing.bHasPass ? *FString::Printf(TEXT(" and %.0f cm from the middle of its gate of light"), FVector::Dist2D(RidePoint(Thing), Eye)) : TEXT("")));
		const FName PassedId = Thing.Id;
		const int32 PassedPoint = Thing.Point;
		if (GateThing == Index)
		{
			// Its gate flares and is gone; the next point's is lit at the next look at the things.
			if (ABSQuestGate* Passed = Gate.Get())
			{
				Passed->Burst();
			}
			Gate = nullptr;
			GateThing = INDEX_NONE;
		}
		Advance(QuestId, Objective->Id, 1);
		// (What listens may make the things anew: nothing of this thing is read after it.)
		OnThingUsed.Broadcast(PassedId, PassedPoint);
		NextThings = 0.0;
		return;   // one post a frame: the count has moved on
	}
}

void UBSQuestSubsystem::LoseLedCreature(const UBSCombatComponent* Unit)
{
	// The design (Home Before Dark): "If it dies it reappears at the wood and the step restarts." Its body is a camp of
	// one where the design loses it, so combat brings another there by itself; the quests go back to the finding.
	const UBSNpcSubsystem* People = GetPeople();
	if (!Unit || !People || Unit->GetCreatureId().IsNone())
	{
		return;
	}
	for (FBSQuestThing& Thing : LedThings())
	{
		const ABSCreature* Body = Thing.Creature.Get();
		if (!Thing.bCreature || !Body || Body->GetCombat() != Unit)
		{
			continue;
		}
		const bool bWasLed = Thing.bFollowing && !Thing.bDelivered;
		const FName ThingId = Thing.Id;
		Thing.Creature = nullptr;
		if (Thing.bDelivered)
		{
			// Brought home already: it stays counted, where it was brought.
			Note(FString::Printf(TEXT("%s died where it was brought home: nothing of its quest changes"), *ThingId.ToString()));
			return;
		}
		const FVector2D At = People->DesignToLevel(Thing.DesignPos);
		Thing.Pos = FVector(At.X, At.Y, 0.0);
		Thing.bGrounded = false;
		Thing.bFollowing = false;
		Note(FString::Printf(TEXT("%s died%s: it comes again where the design loses it, x=%.0f y=%.0f"), *ThingId.ToString(), bWasLed ? TEXT(" while it was led") : TEXT(" before it was found"), At.X, At.Y));
		if (bWasLed)
		{
			const TArray<FName> Order = GetSession() ? GetSession()->AcceptOrder : TArray<FName>();
			for (const FName& QuestId : Order)
			{
				RestartAtStepOf(QuestId, ThingId);
			}
		}
		NextThings = 0.0;
		return;
	}
}

bool UBSQuestSubsystem::CheatMoveLed(FName CreatureId, const FVector& Where)
{
	for (FBSQuestThing& Thing : LedThings())
	{
		ABSCreature* Body = Thing.bCreature && Thing.Id == CreatureId ? Thing.Creature.Get() : nullptr;
		if (Body && Body->GetCombat() && !Body->GetCombat()->IsDead())
		{
			Body->SetActorLocation(Where + FVector(0.0, 0.0, 60.0), false, nullptr, ETeleportType::TeleportPhysics);
			Thing.Pos = Where;
			return true;
		}
	}
	return false;
}

bool UBSQuestSubsystem::CheatLedState(FName CreatureId, bool& bOutAlive, bool& bOutFollowing, float& OutHealth) const
{
	bOutAlive = false;
	bOutFollowing = false;
	OutHealth = 0.f;
	for (const FBSQuestThing& Thing : LedThings())
	{
		if (!Thing.bCreature || Thing.Id != CreatureId)
		{
			continue;
		}
		const ABSCreature* Body = Thing.Creature.Get();
		bOutAlive = Body && Body->GetCombat() && !Body->GetCombat()->IsDead();
		bOutFollowing = Thing.bFollowing;
		OutHealth = bOutAlive ? Body->GetCombat()->GetHealth() : 0.f;
		return true;
	}
	return false;   // the quests know no such creature
}

void UBSQuestSubsystem::RestartAtStepOf(FName QuestId, FName CreatureId)
{
	UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	FBSQuestProgress* Progress = Session ? Session->Progress.Find(QuestId) : nullptr;
	if (!Quest || !Progress || Progress->State != EBSQuestState::Active)
	{
		return;
	}
	// The first step that asks for this creature (the finding), if the quest is past it.
	int32 First = INDEX_NONE;
	for (int32 Step = 0; Step < Quest->Steps.Num() && First == INDEX_NONE; ++Step)
	{
		if (Quest->Steps[Step].Objectives.ContainsByPredicate([CreatureId](const FBSQuestObjectiveSpec& Objective) { return Objective.TargetId == CreatureId; }))
		{
			First = Step;
		}
	}
	// Only a quest that is leading it now: the step it is at asks for this creature, after the step that found it.
	const bool bLeadsNow = Quest->Steps.IsValidIndex(Progress->Step)
		&& Quest->Steps[Progress->Step].Objectives.ContainsByPredicate([CreatureId](const FBSQuestObjectiveSpec& Objective) { return Objective.TargetId == CreatureId; });
	if (First == INDEX_NONE || Progress->Step <= First || !bLeadsNow)
	{
		return;
	}
	for (int32 Step = First; Step < Quest->Steps.Num(); ++Step)
	{
		for (const FBSQuestObjectiveSpec& Objective : Quest->Steps[Step].Objectives)
		{
			Progress->Counts.Remove(Objective.Id);
			Progress->ChangedAt.Remove(Objective.Id);
		}
	}
	Progress->Step = First;
	Note(FString::Printf(TEXT("%s: %s died while it was led: the quest is at step %d again"), *QuestId.ToString(), *CreatureId.ToString(), First + 1));
	Tell(EBSQuestWord::LedLost, QuestId, CreatureId);
	Changed();
}

void UBSQuestSubsystem::ShowLedLost(FName QuestId, FName CreatureId)
{
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	const int32 First = Quest ? Quest->Steps.IndexOfByPredicate([CreatureId](const FBSQuestStepSpec& Step)
	{
		return Step.Objectives.ContainsByPredicate([CreatureId](const FBSQuestObjectiveSpec& Objective) { return Objective.TargetId == CreatureId; });
	}) : INDEX_NONE;
	if (First == INDEX_NONE)
	{
		return;
	}
	const FBSQuestCreatureSpec* Creature = Data.Creatures.Find(CreatureId);
	const FString Name = Creature ? Creature->Name : CreatureId.ToString();
	// Where it is to be found again: the place of the step's own objective ("Low Wood Edge").
	FString Place = BSLOC("where you found it");
	for (const FBSQuestObjectiveSpec& Objective : Quest->Steps[First].Objectives)
	{
		FVector At;
		FString PlaceName;
		const UBSNpcSubsystem* People = GetPeople();
		if (Objective.TargetId == CreatureId && People && People->GetPlaceLocation(Objective.Where, At, PlaceName) && !PlaceName.IsEmpty())
		{
			Place = PlaceName;
		}
	}
	// The settings' words in the player's language, the creature's and the place's names put in (they are the data's).
	const FString NameShown = FBSText::Tr(Name);
	const FString PlaceShown = FBSText::Tr(Place);
	Post(FBSText::Tr(Settings->LedLostText).Replace(TEXT("{name}"), *NameShown).Replace(TEXT("{place}"), *PlaceShown));
	Toast(FBSText::Tr(Settings->LedLostHead).Replace(TEXT("{name}"), *NameShown), FBSText::Tr(Settings->LedLostLine).Replace(TEXT("{name}"), *NameShown).Replace(TEXT("{place}"), *PlaceShown));
}

void UBSQuestSubsystem::UpdateFollowers(float DeltaTime)
{
	const ACharacter* Hero = LeadHero();
	const UBSNpcSubsystem* People = GetPeople();
	double& HintAt = Served ? Served->NextHint : NextHint;
	if (!Hero || !People)
	{
		return;
	}
	for (FBSQuestThing& Thing : LedThings())
	{
		if (!Thing.bCreature || !Thing.bFollowing || Thing.bDelivered)
		{
			continue;
		}
		FName QuestId;
		bool bUsable = false;
		const FBSQuestObjectiveSpec* Objective = FindObjectiveFor(Thing, QuestId, bUsable);
		const FBSQuestCreatureSpec* Creature = Data.Creatures.Find(Thing.Id);
		if (!Objective || Objective->Type != ThingEscort || !Creature)
		{
			continue;
		}
		const FVector Eye = Hero->GetActorLocation();
		ABSCreature* Body = Thing.Creature.Get();
		if (Body)
		{
			Thing.Pos = Body->GetActorLocation();
		}
		const FVector2D To(Eye.X - Thing.Pos.X, Eye.Y - Thing.Pos.Y);
		const double Distance = To.Size();
		const bool bRiding = Hero->FindComponentByClass<UBSMountComponent>()->HasMount();
		if (bRiding || Distance > Settings->FollowLoseDistance)
		{
			// It stops to eat: the design's word for a hero who rides off or runs too far ahead.
			if (Now >= HintAt)
			{
				HintAt = Now + 15.0;
				Tell(EBSQuestWord::LedStopped, QuestId, Thing.Id, bRiding ? 1 : 0);
			}
		}
		else if (!Body && !Served && Distance > Settings->FollowDistance)
		{
			const float Speed = Distance > Settings->FollowRunDistance ? Creature->RunSpeed : Creature->WalkSpeed;
			const double Step = FMath::Min(static_cast<double>(Speed * DeltaTime), Distance - Settings->FollowDistance);
			const FVector2D Direction = To / Distance;
			FVector Ground;
			const FVector2D Next(Thing.Pos.X + Direction.X * Step, Thing.Pos.Y + Direction.Y * Step);
			const float Floor = static_cast<float>(Thing.Pos.Z);
			if (People->FindGroundAt(Next, Ground, &Floor))
			{
				Thing.Pos = Ground;
				Thing.Yaw = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(Direction.Y, Direction.X)));
				if (ABSQuestObject* Actor = Thing.Actor.Get())
				{
					Actor->SetActorLocationAndRotation(Thing.Pos, FRotator(0.f, Thing.Yaw, 0.f));
				}
			}
		}

		// Home: inside the place it is led to; not while an ambush of its quest is out, nor while one is due and comes out
		// in this look (wolf-001: keep them off it first).
		const FBSNpcPlace* Home = People->GetData().Places.Find(Objective->Where);
		if (Home && !IsAmbushOut(QuestId) && (Objective->Ambushes.Num() == 0 || NextAmbushReady(QuestId, *Objective, Thing.Pos) == INDEX_NONE))
		{
			const FVector2D Middle = People->DesignToLevel(Home->Pos);
			const double Scale = FVector2D::Distance(People->DesignToLevel(Home->Pos + FVector2D(1000.0, 0.0)), Middle) / 1000.0;
			const double Whole = static_cast<double>(Home->Radius) * Scale;
			const double Radius = FMath::Max(Settings->EscortArriveRadius > 0.f ? FMath::Min(Whole, static_cast<double>(Settings->EscortArriveRadius)) : Whole, 250.0);
			if (FVector2D::Distance(FVector2D(Thing.Pos.X, Thing.Pos.Y), Middle) <= Radius)
			{
				Thing.bDelivered = true;
				Thing.DeliveredFor = QuestId;
				Thing.bFollowing = false;
				if (Body)
				{
					Body->StopFollowing();   // it lives here now
				}
				Note(FString::Printf(TEXT("%s is home at %s, %.0f cm from its middle"), *Thing.Id.ToString(), *Objective->Where.ToString(), FVector2D::Distance(FVector2D(Thing.Pos.X, Thing.Pos.Y), Middle)));
				Advance(QuestId, Objective->Id, 1);
				NextThings = 0.0;
			}
		}
	}
}

// ------------------------------------------------------------------------------------------------ an escort's ambushes

FName UBSQuestSubsystem::AmbushTag(FName QuestId, FName AmbushId)
{
	return FName(*FString::Printf(TEXT("%s.%s"), *QuestId.ToString(), *AmbushId.ToString()));
}

bool UBSQuestSubsystem::IsAmbushOut(FName QuestId) const
{
	const FBSQuestAmbushRun* Run = LedRuns().Find(QuestId);
	return Run && Run->Live != INDEX_NONE;
}

const ACharacter* UBSQuestSubsystem::LeadHero() const
{
	return Served ? Cast<ACharacter>(Served->Hero.Get()) : ThingHero(GetWorld());
}

FVector2D UBSQuestSubsystem::HeroAt2D() const
{
	const ACharacter* Hero = LeadHero();
	return Hero ? FVector2D(Hero->GetActorLocation().X, Hero->GetActorLocation().Y) : FVector2D::ZeroVector;
}

bool UBSQuestSubsystem::IsAmbushTriggered(const FBSQuestAmbushSpec& Ambush, const FBSQuestObjectiveSpec& Objective, const FVector& LedAt) const
{
	const UBSNpcSubsystem* People = GetPeople();
	if (!People)
	{
		return false;
	}
	// The design's distances, on the test level's floor too: the zone fitted onto it is smaller.
	const FVector2D Lair = People->DesignToLevel(Ambush.Lair);
	const double Scale = FVector2D::Distance(People->DesignToLevel(Ambush.Lair + FVector2D(1000.0, 0.0)), Lair) / 1000.0;
	const FVector2D At(LedAt.X, LedAt.Y);
	if (Ambush.NearLair > 0.f && FVector2D::Distance(At, Lair) <= Ambush.NearLair * Scale)
	{
		return true;
	}
	const FBSNpcPlace* Home = People->GetData().Places.Find(Objective.Where);
	return Home && Ambush.NearHome > 0.f && FVector2D::Distance(At, People->DesignToLevel(Home->Pos)) <= Ambush.NearHome * Scale;
}

bool UBSQuestSubsystem::IsAmbushLairInReach(const FBSQuestAmbushSpec& Ambush) const
{
	const UBSNpcSubsystem* People = GetPeople();
	if (!People)
	{
		return false;
	}
	const FVector2D Lair = People->DesignToLevel(Ambush.Lair);
	const double Scale = FVector2D::Distance(People->DesignToLevel(Ambush.Lair + FVector2D(1000.0, 0.0)), Lair) / 1000.0;
	const double Reach = UBSCombatSettings::Get()->CreatureRadius - Settings->AmbushReachMargin - Ambush.LairRadius * Scale;
	return FVector2D::Distance(HeroAt2D(), Lair) <= Reach;
}

int32 UBSQuestSubsystem::NextAmbushReady(FName QuestId, const FBSQuestObjectiveSpec& Objective, const FVector& LedAt) const
{
	const FBSQuestAmbushRun* Run = LedRuns().Find(QuestId);
	if (Run && Run->Live != INDEX_NONE)
	{
		return INDEX_NONE;
	}
	for (int32 Index = Run ? Run->Next : 0; Index < Objective.Ambushes.Num(); ++Index)
	{
		if (IsAmbushTriggered(Objective.Ambushes[Index], Objective, LedAt) && IsAmbushLairInReach(Objective.Ambushes[Index]))
		{
			return Index;
		}
	}
	return INDEX_NONE;
}

const TArray<FBSQuestAmbushSpec>* UBSQuestSubsystem::CheatAmbushSpecs(FName QuestId) const
{
	if (const FBSQuestSpec* Quest = Data.Find(QuestId))
	{
		for (const FBSQuestStepSpec& Step : Quest->Steps)
		{
			for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
			{
				if (Objective.Ambushes.Num() > 0)
				{
					return &Objective.Ambushes;
				}
			}
		}
	}
	return nullptr;
}

void UBSQuestSubsystem::EndAmbushRun(FName QuestId, const TCHAR* Why)
{
	FBSQuestAmbushRun* Run = LedRuns().Find(QuestId);
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	const TArray<FBSQuestAmbushSpec>* Ambushes = CheatAmbushSpecs(QuestId);
	if (!Run)
	{
		return;
	}
	int32 Taken = 0;
	if (Creatures && Ambushes)
	{
		for (const FBSQuestAmbushSpec& Ambush : *Ambushes)
		{
			Taken += Creatures->CountTaggedAlive(TagOf(QuestId, Ambush.Id));
			Creatures->RemoveTagged(TagOf(QuestId, Ambush.Id));
		}
	}
	Note(FString::Printf(TEXT("%s: the ambushes end (%s): %d of %d came out, %d still alive taken away; the creature led was at %.0f%% of its health at its lowest"),
		*QuestId.ToString(), Why, Run->Sprung, Ambushes ? Ambushes->Num() : 0, Taken, Run->LowestShare * 100.f));
	FBSQuestAmbushRun Ended = *Run;
	Ended.TakenAlive = Taken;
	Ended.Live = INDEX_NONE;
	Ended.Seen.Reset();
	Ended.StraysSeen.Reset();
	EndedAmbushRuns.Add(QuestId, MoveTemp(Ended));
	LedRuns().Remove(QuestId);
}

void UBSQuestSubsystem::UpdateAmbushes()
{
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	const UBSNpcSubsystem* People = GetPeople();
	if (!Creatures || !People)
	{
		return;
	}
	TArray<FName, TInlineAllocator<4>> Leading;
	for (FBSQuestThing& Thing : LedThings())
	{
		if (!Thing.bCreature || !Thing.bFollowing || Thing.bDelivered)
		{
			continue;
		}
		FName QuestId;
		bool bUsable = false;
		const FBSQuestObjectiveSpec* Objective = FindObjectiveFor(Thing, QuestId, bUsable);
		ABSCreature* Body = Thing.Creature.Get();
		UBSCombatComponent* Led = Body ? Body->GetCombat() : nullptr;
		if (!Objective || Objective->Type != ThingEscort || Objective->Ambushes.Num() == 0 || QuestId.IsNone() || !Led || Led->IsDead())
		{
			continue;
		}
		Leading.AddUnique(QuestId);
		FBSQuestAmbushRun& Run = LedRuns().FindOrAdd(QuestId);
		const FVector Here = Body->GetActorLocation();
		Run.LowestShare = FMath::Min(Run.LowestShare, Led->GetHealthShare());

		// No creature of the ambushes' kinds comes near it but those of its ambushes (the wild packs live far from here):
		// counted once a second, for the tests.
		TArray<ABSCreature*> Near;
		if (Now >= Run.NextStrayCount)
		{
			Run.NextStrayCount = Now + Settings->AmbushStrayCountSeconds;
			Creatures->GetCreaturesNear(Here, 15000.f, Near);
		}
		for (ABSCreature* Other : Near)
		{
			const bool bKind = Objective->Ambushes.ContainsByPredicate([Other](const FBSQuestAmbushSpec& Ambush) { return Ambush.Creature == Other->GetCreatureId(); });
			const FBSCreatureCampState* Camp = bKind ? Creatures->FindCampOf(Other) : nullptr;
			const bool bOurs = Camp && Objective->Ambushes.ContainsByPredicate([this, Camp, QuestId](const FBSQuestAmbushSpec& Ambush) { return Camp->Tag == TagOf(QuestId, Ambush.Id); });
			if (bKind && !bOurs && !Run.StraysSeen.Contains(Other))
			{
				Run.StraysSeen.Add(Other);
				++Run.Strays;
				Note(FString::Printf(TEXT("%s: a %s that is none of its ambushes' is within 150 m of %s, at x=%.0f y=%.0f"), *QuestId.ToString(), *Other->GetCreatureId().ToString(),
					*Thing.Id.ToString(), Other->GetActorLocation().X, Other->GetActorLocation().Y));
			}
		}

		// After an ambush the led creature follows again; one that could not at that moment (still shying, or turning
		// back into its ground) is asked again each look until it does.
		const FBSQuestCreatureSpec* Kind = Data.Creatures.Find(Thing.Id);
		if (Run.bResume && !Objective->Ambushes.IsValidIndex(Run.Live))
		{
			if (Body->GetFollowed() != nullptr || Body->FollowUnit(GetPlayerCombat(), Settings->FollowDistance, Settings->FollowLoseDistance, Kind ? Kind->RunSpeed : 0.f))
			{
				Run.bResume = false;
				Note(FString::Printf(TEXT("%s: %s follows again"), *QuestId.ToString(), *Thing.Id.ToString()));
			}
		}

		if (Objective->Ambushes.IsValidIndex(Run.Live))
		{
			const FBSQuestAmbushSpec& Ambush = Objective->Ambushes[Run.Live];
			const FName Tag = TagOf(QuestId, Ambush.Id);
			const FVector2D Lair = People->DesignToLevel(Ambush.Lair);
			TArray<ABSCreature*> Pack;
			Creatures->GetTaggedBodies(Tag, Pack);
			// No body of it has stood in the world for this long (its lair gave none, or what was left of it went back and
			// out of reach): it ends, and the led creature goes on. Its slots alone would count as alive for ever.
			if (Pack.Num() > 0)
			{
				Run.LastBodyAt = Now;
			}
			const bool bEmpty = Pack.Num() == 0 && Now - Run.LastBodyAt >= Settings->AmbushEmptySeconds;
			if (bEmpty || Creatures->CountTaggedAlive(Tag) == 0)
			{
				if (bEmpty)
				{
					Creatures->RemoveTagged(Tag);
					++Run.Empty;
				}
				Run.Live = INDEX_NONE;
				const bool bWasHeld = Run.bHolding;
				Run.bHolding = false;
				const bool bFollows = Body->GetFollowed() != nullptr
					|| Body->FollowUnit(GetPlayerCombat(), Settings->FollowDistance, Settings->FollowLoseDistance, Kind ? Kind->RunSpeed : 0.f);
				Run.bResume = !bFollows;
				Note(FString::Printf(TEXT("%s: ambush %s is over%s: %s %s, at %.0f%% of its health (its lowest so far %.0f%%)"), *QuestId.ToString(), *Ambush.Id.ToString(),
					bEmpty ? (Run.Seen.Num() == 0 ? TEXT(" (none of it came out: its lair gave no body)") : TEXT(" (what was left of it is out of reach)")) : TEXT(""), *Thing.Id.ToString(),
					bFollows ? (bWasHeld ? TEXT("follows again") : TEXT("follows on")) : TEXT("cannot follow yet (asked again each look)"), Led->GetHealthShare() * 100.f, Run.LowestShare * 100.f));
				NextThings = 0.0;
				continue;
			}
			double Nearest = TNumericLimits<double>::Max();
			for (ABSCreature* Each : Pack)
			{
				if (!Run.Seen.Contains(Each))
				{
					// Where its body first stands: inside its lair, and nowhere else. It is out for the creature that is
					// led, whatever it noticed in the moment it was made (the hero is often nearer).
					Run.Seen.Add(Each);
					++Run.Born;
					const float Out = static_cast<float>(FVector2D::Distance(FVector2D(Each->GetActorLocation().X, Each->GetActorLocation().Y), Lair));
					Run.FarthestBirth = FMath::Max(Run.FarthestBirth, Out);
					Note(FString::Printf(TEXT("%s: ambush %s: a %s (level %d) comes out at x=%.0f y=%.0f, %.0f cm from its lair's middle"), *QuestId.ToString(), *Ambush.Id.ToString(),
						*Each->GetCreatureId().ToString(), Each->GetCombat() ? Each->GetCombat()->GetLevel() : 0, Each->GetActorLocation().X, Each->GetActorLocation().Y, Out));
					Each->EngageNow(Led);
				}
				Nearest = FMath::Min(Nearest, FVector::Dist2D(Each->GetActorLocation(), Here));
				// They are out for the creature that is led: one at peace goes for it (one that fights the hero fights on:
				// he struck it).
				const EBSCreatureState State = Each->GetState();
				if (State != EBSCreatureState::Fight && State != EBSCreatureState::Dead && State != EBSCreatureState::Return)
				{
					Each->EngageNow(Led);
				}
			}
			if (!Run.bHolding && Nearest <= Settings->AmbushHoldDistance)
			{
				Run.bHolding = true;
				Note(FString::Printf(TEXT("%s: ambush %s is at %s: it stops and waits at x=%.0f y=%.0f until they are dead"), *QuestId.ToString(), *Ambush.Id.ToString(), *Thing.Id.ToString(), Here.X, Here.Y));
			}
			if (Run.bHolding)
			{
				// It waits where it is, and shies inside a little ground round that spot (not back to the wood it came from).
				if (Body->GetFollowed())
				{
					Body->StopFollowing();
					Body->SetCamp(Here, Settings->AmbushShyRadius);
				}
			}
			continue;
		}

		if (!Objective->Ambushes.IsValidIndex(Run.Next))
		{
			continue;   // all of them came
		}
		// The next one that is due and can come out now. One comes out only where its creatures can stand in the world at
		// once (its lair inside the ground where camps have bodies round the hero): a hero who took another way meets it
		// when he comes that near, and one he went by, out of reach, while a later one is due and near, is passed by.
		const int32 Pick = NextAmbushReady(QuestId, *Objective, Here);
		if (Pick == INDEX_NONE)
		{
			const FBSQuestAmbushSpec& Waiting = Objective->Ambushes[Run.Next];
			if (!Run.bWaitSaid && IsAmbushTriggered(Waiting, *Objective, Here))
			{
				Run.bWaitSaid = true;
				Note(FString::Printf(TEXT("%s: ambush %s is due, but its lair is %.0f cm from the hero, beyond where camps have bodies: it waits until he is nearer"),
					*QuestId.ToString(), *Waiting.Id.ToString(), FVector2D::Distance(HeroAt2D(), People->DesignToLevel(Waiting.Lair))));
			}
			continue;
		}
		for (; Run.Next < Pick; ++Run.Next)
		{
			++Run.Passed;
			Note(FString::Printf(TEXT("%s: ambush %s is passed by: the hero went by its lair out of reach, and %s is due"), *QuestId.ToString(),
				*Objective->Ambushes[Run.Next].Id.ToString(), *Objective->Ambushes[Pick].Id.ToString()));
		}
		const FBSQuestAmbushSpec& Ambush = Objective->Ambushes[Run.Next];
		const FVector2D Lair = People->DesignToLevel(Ambush.Lair);
		const double ToLair = FVector2D::Distance(FVector2D(Here.X, Here.Y), Lair);
		double ToHome = TNumericLimits<double>::Max();
		if (const FBSNpcPlace* Home = People->GetData().Places.Find(Objective->Where))
		{
			ToHome = FVector2D::Distance(FVector2D(Here.X, Here.Y), People->DesignToLevel(Home->Pos));
		}
		const double Scale = FVector2D::Distance(People->DesignToLevel(Ambush.Lair + FVector2D(1000.0, 0.0)), Lair) / 1000.0;
		const bool bNearLair = Ambush.NearLair > 0.f && ToLair <= Ambush.NearLair * Scale;
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const int32 Level = Ambush.Level > 0 ? Ambush.Level : (Quest ? Quest->Level : 0);
		const FName Tag = TagOf(QuestId, Ambush.Id);
		FVector Centre(Lair.X, Lair.Y, Here.Z);
		FVector Ground;
		const float Floor = static_cast<float>(Here.Z);
		if (People->FindGroundAt(Lair, Ground, &Floor))
		{
			Centre = Ground;
		}
		Creatures->RemoveTagged(Tag);   // (nothing of it should be left: a run begins its ambushes from the first)
		const float Leash = static_cast<float>(ToLair) + Settings->AmbushLeashSlack;
		// (Online the pack is his own, as the animal it comes for: only his client has either.)
		if (Creatures->AddOnceCamp(Ambush.Creature, Centre, Ambush.LairRadius, Ambush.Count, Level, Tag, Leash, Served ? Cast<APawn>(Served->Hero.Get()) : nullptr,
			Served ? Served->Player.Get() : nullptr) == INDEX_NONE)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Quests: %s: ambush %s: combat knows no creature %s, so it does not come"), *QuestId.ToString(), *Ambush.Id.ToString(), *Ambush.Creature.ToString());
			++Run.Next;
			continue;
		}
		Run.Live = Run.Next++;
		++Run.Sprung;
		Run.Seen.Reset();
		Run.LastBodyAt = Now;
		Run.bWaitSaid = false;
		Note(FString::Printf(TEXT("%s: ambush %s (%d of %d) springs: %d of %s at level %d from x=%.0f y=%.0f; %s is %.0f cm from the lair and %.0f cm from home (%s)"), *QuestId.ToString(),
			*Ambush.Id.ToString(), Run.Live + 1, Objective->Ambushes.Num(), Ambush.Count, *Ambush.Creature.ToString(), Level, Centre.X, Centre.Y, *Thing.Id.ToString(), ToLair, ToHome,
			bNearLair ? TEXT("near the lair") : TEXT("near home")));
		if (!Ambush.Say.IsEmpty())
		{
			Tell(EBSQuestWord::AmbushSaid, QuestId, Ambush.Id);
		}
		NextThings = 0.0;
	}
	// A quest that leads nothing now (home, given up, its creature lost and the step begun again): its run ends.
	TArray<FName> Ended;
	for (const TPair<FName, FBSQuestAmbushRun>& Pair : LedRuns())
	{
		if (!Leading.Contains(Pair.Key))
		{
			Ended.Add(Pair.Key);
		}
	}
	for (const FName& QuestId : Ended)
	{
		EndAmbushRun(QuestId, TEXT("it leads nothing now"));
	}
}

// ------------------------------------------------------------------------------------------------ the choice of a mount

FName UBSQuestSubsystem::GetChosenMount() const
{
	const UBSQuestSession* Session = GetSession();
	return Session ? Session->ChosenMount : FName();
}

void UBSQuestSubsystem::GetMountChoices(TArray<FBSQuestMountChoice>& OutChoices) const
{
	OutChoices.Reset();
	const FBSQuestObjectiveSpec* Objective = EnsureData() ? FindMountObjective() : nullptr;
	if (!Objective)
	{
		return;
	}
	const UBSGameSettings* Game = UBSGameSettings::Get();
	const FName Current = GetChosenMount();
	for (const FName& DesignId : Objective->Choices)
	{
		FBSQuestMountChoice Choice;
		Choice.DesignId = DesignId;
		Choice.MountId = BSAIPlayerDataIO::MountIdFromDesign(DesignId.ToString());
		const FBSMountSpec* Spec = Game->FindMount(Choice.MountId);
		Choice.bInStable = Spec != nullptr;
		Choice.Name = Spec && !Spec->DisplayName.IsEmpty() ? Spec->DisplayName.ToString() : ThingPretty(DesignId.ToString());
		Choice.bCurrent = !Current.IsNone() && Current == Choice.MountId;
		OutChoices.Add(MoveTemp(Choice));
	}
}

void UBSQuestSubsystem::OpenMountChoice()
{
	TArray<FBSQuestMountChoice> Choices;
	GetMountChoices(Choices);
	if (Choices.Num() == 0)
	{
		return;
	}
	bMountChoice = true;
	TArray<FString> Words;
	FString First;
	for (int32 Index = 0; Index < Choices.Num(); ++Index)
	{
		Words.Add(Choices[Index].bCurrent ? BSFMT("{Number} {Mount} (yours)", { TEXT("Number"), Index + 1 }, { TEXT("Mount"), Choices[Index].Name })
			: Choices[Index].bInStable ? BSFMT("{Number} {Mount}", { TEXT("Number"), Index + 1 }, { TEXT("Mount"), Choices[Index].Name })
			: BSFMT("{Number} {Mount} (not in the stable yet)", { TEXT("Number"), Index + 1 }, { TEXT("Mount"), Choices[Index].Name }));
		if (First.IsEmpty() && Choices[Index].bInStable)
		{
			First = Choices[Index].Name;
		}
	}
	Note(FString::Printf(TEXT("the choice of a mount is open: %s"), *FString::Join(Words, TEXT(", "))));
	if (Settings->bChatDialog)
	{
		Post(BSFMT("Choose your mount: {Mounts}.", FBSArg::Plain(TEXT("Mounts"), FString::Join(Words, TEXT(", ")))));
		Post(First.IsEmpty() ? BSFMT("  Press {Yes} for the first, or type BSQuestChoose and a number in the console; {No} to leave it.", UBSKeyMap::Arg(this, TEXT("Yes"), EBSKey::QuestAccept), UBSKeyMap::Arg(this, TEXT("No"), EBSKey::QuestDecline))
			: BSFMT("  Press {Yes} for the {Mount}, or type BSQuestChoose and a number in the console; {No} to leave it.", { TEXT("Mount"), First }, UBSKeyMap::Arg(this, TEXT("Yes"), EBSKey::QuestAccept), UBSKeyMap::Arg(this, TEXT("No"), EBSKey::QuestDecline)));
	}
	OnMountChoiceOpened.Broadcast();
}

void UBSQuestSubsystem::CloseMountChoice()
{
	if (bMountChoice)
	{
		bMountChoice = false;
		OnMountChoiceClosed.Broadcast();
	}
}

bool UBSQuestSubsystem::ChooseMount(int32 Index)
{
	UBSQuestSession* Session = GetSession();
	TArray<FBSQuestMountChoice> Choices;
	GetMountChoices(Choices);
	if (!bMountChoice || !Session)
	{
		Note(TEXT("choose a mount: no choice is open"));
		return false;
	}
	if (!Choices.IsValidIndex(Index))
	{
		ShowError(BSFMT("Choose a mount: 1 to {Count}", { TEXT("Count"), Choices.Num() }));
		return false;
	}
	if (!Choices[Index].bInStable)
	{
		ShowError(BSFMT("The {Mount} is not in the stable yet", { TEXT("Mount"), Choices[Index].Name }));
		return false;
	}
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		// Online the server makes the choice (ServeMount): its word says the line, and his own state brings the mount.
		CloseMountChoice();
		return AskMount(TEXT("choose"), Choices[Index].MountId);
	}
	return TakeMount(Choices[Index].MountId, false);
}

FString UBSQuestSubsystem::MountName(FName MountId) const
{
	const FBSMountSpec* Spec = UBSGameSettings::Get()->FindMount(MountId);
	return Spec && !Spec->DisplayName.IsEmpty() ? Spec->DisplayName.ToString() : MountId.ToString();
}

bool UBSQuestSubsystem::TakeMount(FName MountId, bool bFed)
{
	UBSQuestSession* Session = GetSession();
	if (!Session || MountId.IsNone())
	{
		return false;
	}
	// (A mount taken ends an offer of grass that still waited: the later choice is the one that counts.)
	if (Served)
	{
		Served->Kinds.bOffering = false;
		Served->Kinds.OfferMount = NAME_None;
	}
	else
	{
		bOffering = false;
		OfferMount = NAME_None;
		OfferSession = nullptr;
	}
	const FString Name = MountName(MountId);
	Session->ChosenMount = MountId;
	Note(FString::Printf(TEXT("the hero chooses %s (%s)%s"), *Name, *MountId.ToString(), bFed ? TEXT(": it took the grass from his hand") : TEXT("")));
	if (Served)
	{
		// (Online: his client says it, SayKind; the mount comes to it with his own state.)
		Tell(EBSQuestWord::Said, TEXT("mount.taken"), MountId, bFed ? 1 : 0);
	}
	else
	{
		SayMountTaken(MountId, bFed);
	}
	CloseMountChoice();

	// If the quest asks for the choice now, it is made (before anyone is told and before the save is asked for: the
	// mount and the step go together).
	FName QuestId;
	const FBSQuestObjectiveSpec* Objective = FindMountObjective(&QuestId);
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	const FBSQuestProgress* Progress = Session->Progress.Find(QuestId);
	if (Objective && Quest && Progress)
	{
		TArray<const FBSQuestObjectiveSpec*> Open;
		GetOpenObjectives(*Quest, *Progress, Open);
		if (Open.Contains(Objective))
		{
			if (bFed)
			{
				// The grass that was cut for it is eaten.
				TakeQuestItems(*Quest, true);
			}
			Advance(QuestId, Objective->Id, 1);
		}
	}
	if (!Served)
	{
		OnMountChosen.Broadcast(MountId);
		AskSave(TEXT("a mount chosen"));
	}
	return true;
}

void UBSQuestSubsystem::SayMountTaken(FName MountId, bool bFed)
{
	const FString Name = MountName(MountId);
	Post(bFed ? BSFMT("The {Mount} takes the sweetgrass from your hand. It is yours. Press {Key} to call it.", { TEXT("Mount"), Name }, UBSKeyMap::Arg(this, TEXT("Key"), EBSKey::Mount))
		: BSFMT("The {Mount} is yours. Press {Key} to call it.", { TEXT("Mount"), Name }, UBSKeyMap::Arg(this, TEXT("Key"), EBSKey::Mount)));
}

bool UBSQuestSubsystem::OfferSweetgrass(int32 ThingIndex)
{
	UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	const UBSStableSettings* StableSettings = UBSStableSettings::Get();
	FBSStableAnimalView View;
	if (!Stable || !GetSession() || bOffering || !Things.IsValidIndex(ThingIndex) || !Stable->GetAnimal(Things[ThingIndex].Animal, View) || !View.bThere)
	{
		return false;
	}
	FName QuestId;
	bool bUsable = false;
	const bool bStep = FindObjectiveFor(Things[ThingIndex], QuestId, bUsable) != nullptr && bUsable;
	if (!bStep)
	{
		if (!IsGateAfterQuest(Things[ThingIndex]))
		{
			return false;   // neither the open step nor afterwards: there is nothing to feed it for
		}
		// After the quest: nothing is fed, the animal's kind is his mount from now on.
		Note(FString::Printf(TEXT("%s #%d: the hero takes it in place of his mount"), *Things[ThingIndex].Id.ToString(), Things[ThingIndex].Point + 1));
		OnThingUsed.Broadcast(Things[ThingIndex].Id, Things[ThingIndex].Point);
		return FBSNet::IsJoinedClient(GetWorld()) ? AskMount(TEXT("take"), View.Id) : TakeMount(View.Mount, false);
	}
	// (Online the server holds the grass out for him, ServeMount, and the mount is his when it has eaten: his client
	// shows the animal eat.)
	if (FBSNet::IsJoinedClient(GetWorld()) && !AskMount(TEXT("feed"), View.Id))
	{
		return false;
	}
	// (The list of the six, if it is open, is put by: he has chosen by walking up to one.)
	CloseMountChoice();
	// He turns to it; it turns its head to him, lowers it and eats. A moment later it is his. He holds his hand out to it; that clip turns him itself.
	ACharacter* Hero = ThingHero(GetWorld());
	const UBSHandWorkSubsystem* Hands = UBSHandWorkSubsystem::Get(this);
	if (Hero && !(Hands && Hands->IsArmed()))
	{
		const UBSMountComponent* Riding = Hero->FindComponentByClass<UBSMountComponent>();
		if (!Riding || !Riding->HasMount())
		{
			const FVector To = View.Feet - Hero->GetActorLocation();
			Hero->SetActorRotation(FRotator(0.f, static_cast<float>(To.Rotation().Yaw), 0.f));
		}
	}
	Stable->Feed(Things[ThingIndex].Animal, Hero);
	bOffering = true;
	OfferSession = GetSession();
	OfferMount = View.Mount;
	OfferDoneAt = Now + StableSettings->OfferSeconds;
	Note(FString::Printf(TEXT("%s #%d (%s): the hero offers it the sweetgrass"), *Things[ThingIndex].Id.ToString(), Things[ThingIndex].Point + 1, *View.Mount.ToString()));
	OnThingUsed.Broadcast(Things[ThingIndex].Id, Things[ThingIndex].Point);
	NextThings = 0.0;
	return true;
}

void UBSQuestSubsystem::UpdateOffer()
{
	if (bOffering && Now >= OfferDoneAt)
	{
		const FName Mount = OfferMount;
		// (Only for the hero the grass was offered by: a hero made anew meanwhile has another session.)
		const bool bSame = OfferSession.Get() == GetSession();
		bOffering = false;
		OfferMount = NAME_None;
		OfferSession = nullptr;
		// (And only while the step the grass was offered for is still open: a quest given up in the moments the animal
		// eats gives no mount; the judge's second read, finding 4.)
		bool bStepOpen = false;
		FName QuestId;
		const FBSQuestObjectiveSpec* Objective = FindMountObjective(&QuestId);
		const FBSQuestSpec* Quest = Data.Find(QuestId);
		const FBSQuestProgress* Progress = GetSession() ? GetSession()->Progress.Find(QuestId) : nullptr;
		if (Objective && Quest && Progress)
		{
			TArray<const FBSQuestObjectiveSpec*> Open;
			GetOpenObjectives(*Quest, *Progress, Open);
			bStepOpen = Open.Contains(Objective);
		}
		if (bSame && bStepOpen)
		{
			TakeMount(Mount, true);
		}
		NextThings = 0.0;
	}
}

bool UBSQuestSubsystem::OpenMountChoiceFromDialog()
{
	if (!Dialog.bMountChoice)
	{
		return false;
	}
	// (With nothing to choose from the reminder stays as it is.)
	TArray<FBSQuestMountChoice> Choices;
	GetMountChoices(Choices);
	if (Choices.Num() == 0)
	{
		return false;
	}
	Note(FString::Printf(TEXT("%s offers the choice of a mount: his window closes and the choice opens"), *Dialog.NpcId.ToString()));
	EndDialog();
	OpenMountChoice();
	return bMountChoice;
}

// ------------------------------------------------------------------------------------------------ the mount online

bool UBSQuestSubsystem::ServeMount(UBSQuestServed& For, FName Verb, FName What, FString& OutWhy)
{
	// (online-a-001, lane light) The choice of a mount, made by the server in his own book: at the paddock's gate, from
	// the quest's own person's window (paddock-fence-001), or by the grass held out to an animal of the paddock, by the
	// single-player rules (ChooseMount, OfferSweetgrass).
	TGuardValue<UBSQuestServed*> Serving(Served, &For);
	// (The counts a test may ask for before anything counted them: which rule gave a choice, paddock-fence-001.)
	FBSNetRequests::MayCountForHero({ TEXT("quest.mount_at_gate"), TEXT("quest.mount_at_gate_model"), TEXT("quest.mount_at_person") });
	const ACharacter* Hero = IBSHeroPawn::CharacterOf(For.Hero.Get());
	UBSQuestSession* Book = GetSession();
	const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	if (!Hero || !Book || !Stable || !For.Unit.IsValid() || !EnsureData() || !IsKindOpen(TEXT("mount")))
	{
		OutWhy = TEXT("NoThing");
		return false;
	}
	if (For.Unit->IsDead())
	{
		OutWhy = TEXT("Dead");
		return false;
	}
	// The step that asks for the choice is open in his book; or the quest is done, and then the gate and the animals
	// change his mount as often as he likes.
	FName QuestId;
	const FBSQuestObjectiveSpec* Objective = FindMountObjective(&QuestId);
	const FBSQuestSpec* Quest = Objective ? Data.Find(QuestId) : nullptr;
	const FBSQuestProgress* Progress = Quest && Book->AcceptOrder.Contains(QuestId) ? Book->Progress.Find(QuestId) : nullptr;
	bool bStep = false;
	if (Progress)
	{
		TArray<const FBSQuestObjectiveSpec*> Open;
		GetOpenObjectives(*Quest, *Progress, Open);
		bStep = Open.Contains(Objective);
	}
	const bool bAfter = Objective && GetQuestState(QuestId) == EBSQuestState::Done;
	if (!bStep && !bAfter)
	{
		OutWhy = TEXT("NotWanted");
		return false;
	}
	if (For.Kinds.bOffering)
	{
		OutWhy = TEXT("Busy");   // (the grass is held out already: the animal eats)
		return false;
	}
	// Where he stands, by the server's place of him, with the slack of a request (BSQuestOnline.cpp's UseSlack).
	const FVector Feet = Hero->GetActorLocation() - FVector(0.0, 0.0, Hero->GetSimpleCollisionHalfHeight());
	constexpr double Slack = 200.0;
	if (Verb == TEXT("choose"))
	{
		// At the paddock's gate: a mount of its list that the stable has.
		TArray<FBSQuestMountChoice> Choices;
		GetMountChoices(Choices);
		const FBSQuestMountChoice* Choice = Choices.FindByPredicate([What](const FBSQuestMountChoice& Each) { return Each.MountId == What; });
		if (!Choice || !Choice->bInStable)
		{
			OutWhy = TEXT("NotInStable");
			return false;
		}
		bool bAtGate = false;
		bool bGateIsModel = false;
		for (FBSQuestThing& Thing : Things)
		{
			if (!Thing.bCreature && Thing.Mark == INDEX_NONE && Thing.Id == Objective->TargetId && GroundThing(Thing)
				&& FVector::Dist2D(Thing.Pos, Feet) <= UseRangeOf(Thing.Id) + Slack && FMath::Abs(Thing.Pos.Z - Feet.Z) <= Settings->UseHeight + Slack)
			{
				bAtGate = true;
				bGateIsModel |= Thing.bHasModel;
			}
		}
		// ...or beside the quest's own person while its step is open: his window offers the same list ("Choose your
		// mount"; 2 Dec 2026). Until paddock-fence-001 (11 Dec 2026) the gate's leaf stood 3.9 m from Oswin, so the
		// gate's reach held most heroes at his window too; the gate is now the paddock's own, 19 m from him. The check
		// is the server's own for every exchange with a person (the talk that opens his window, the accept, the
		// turn-in: FBSNetBag::CheckPerson), so the list's choice is given exactly where the window that offers it is.
		// After the quest his window offers no list, and only the gate and the animals change the mount.
		bool bAtPerson = false;
		if (bStep && !bAtGate)
		{
			for (const FName& Person : { Quest->Giver, Quest->TurnIn })
			{
				bAtPerson |= !Person.IsNone() && FBSNetBag::CheckPerson(Hero, Person, EBSItemResult::Empty) == EBSItemResult::Done;
			}
		}
		if (!bAtGate && !bAtPerson)
		{
			OutWhy = TEXT("TooFar");
			return false;
		}
		if (!TakeMount(What, false))
		{
			OutWhy = TEXT("NoThing");
			return false;
		}
		FBSNetRequests::CountFor(TEXT("quest.mount_chosen"), For.Hero.Get());
		// (For the tests: which rule gave it, and whether the server's own gate stands at its model of the level.)
		FBSNetRequests::CountFor(bAtGate ? TEXT("quest.mount_at_gate") : TEXT("quest.mount_at_person"), For.Hero.Get());
		if (bAtGate && bGateIsModel)
		{
			FBSNetRequests::CountFor(TEXT("quest.mount_at_gate_model"), For.Hero.Get());
		}
		return true;
	}
	if (Verb != TEXT("feed") && Verb != TEXT("take"))
	{
		OutWhy = TEXT("NoThing");
		return false;
	}
	// An animal of the paddock (What: its row of the stable), one of the choice, and he stands beside it.
	FBSStableAnimalView View;
	if (!Stable->GetAnimal(Stable->FindAnimal(What), View) || !View.bChoice || View.Mount.IsNone())
	{
		OutWhy = TEXT("NoThing");
		return false;
	}
	if (!MayFeedAnimal(For, What, bStep ? QuestId : NAME_None, OutWhy))
	{
		return false;
	}
	if (!bStep)
	{
		// After the quest nothing is fed: the animal's kind is his mount from now (but the kind he rides already).
		if (View.Mount == Book->ChosenMount)
		{
			OutWhy = TEXT("NotWanted");
			return false;
		}
		if (!TakeMount(View.Mount, false))
		{
			OutWhy = TEXT("NoThing");
			return false;
		}
		FBSNetRequests::CountFor(TEXT("quest.mount_chosen"), For.Hero.Get());
		return true;
	}
	// The step: the grass is held out, and the mount is his when the animal has eaten (WatchOffer).
	For.Kinds.bOffering = true;
	For.Kinds.OfferMount = View.Mount;
	For.Kinds.OfferAnimal = What;
	For.Kinds.OfferQuest = QuestId;
	For.Kinds.OfferObjective = Objective->Id;
	For.Kinds.OfferDoneAt = Now + UBSStableSettings::Get()->OfferSeconds;
	Note(FString::Printf(TEXT("%s (%s): the hero offers it the sweetgrass"), *What.ToString(), *View.Mount.ToString()));
	FBSNetRequests::CountFor(TEXT("quest.mount_fed"), For.Hero.Get());
	return true;
}

void UBSQuestSubsystem::WatchOffer(UBSQuestServed& For)
{
	if (!For.Kinds.bOffering || Now < For.Kinds.OfferDoneAt)
	{
		return;
	}
	TGuardValue<UBSQuestServed*> Serving(Served, &For);
	const FName Mount = For.Kinds.OfferMount;
	const FName Animal = For.Kinds.OfferAnimal;
	const FName QuestId = For.Kinds.OfferQuest;
	const FName ObjectiveId = For.Kinds.OfferObjective;
	For.Kinds.bOffering = false;
	For.Kinds.OfferMount = NAME_None;
	For.Kinds.OfferAnimal = NAME_None;
	For.Kinds.OfferQuest = NAME_None;
	For.Kinds.OfferObjective = NAME_None;
	// Only while the very step the grass was held out for is still open (a quest given up while the animal eats gives no
	// mount), and only for one still alive beside the animal with the grass in his bag (the judge's reads of online-a-001,
	// 9 Dec). Not given: his client is told, and lets the offer go.
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	const FBSQuestObjectiveSpec* Objective = Quest ? Data.FindObjective(*Quest, ObjectiveId) : nullptr;
	const FBSQuestProgress* Progress = Objective && For.Book && For.Book->AcceptOrder.Contains(QuestId) ? For.Book->Progress.Find(QuestId) : nullptr;
	TArray<const FBSQuestObjectiveSpec*> Open;
	if (Progress)
	{
		GetOpenObjectives(*Quest, *Progress, Open);
	}
	FString Why = TEXT("NotWanted");
	if (!Open.Contains(Objective) || !MayFeedAnimal(For, Animal, QuestId, Why) || !TakeMount(Mount, true))
	{
		Note(FString::Printf(TEXT("%s: the grass held out to %s is not eaten (%s)"), *GetNameSafe(For.Hero.Get()), *Animal.ToString(), *Why));
		Tell(EBSQuestWord::Said, TEXT("mount.uneaten"), Animal);
	}
}

bool UBSQuestSubsystem::MayFeedAnimal(const UBSQuestServed& For, FName Animal, FName QuestId, FString& OutWhy) const
{
	const ACharacter* Hero = IBSHeroPawn::CharacterOf(For.Hero.Get());
	const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	FBSStableAnimalView View;
	if (!Hero || !Stable || !Stable->GetAnimal(Stable->FindAnimal(Animal), View) || !View.bChoice || View.Mount.IsNone())
	{
		OutWhy = TEXT("NoThing");
		return false;
	}
	if (!For.Unit.IsValid() || For.Unit->IsDead())
	{
		OutWhy = TEXT("Dead");
		return false;
	}
	// Beside it by the server's place of him, with the slack of a request (BSQuestOnline.cpp's UseSlack): its reach on
	// the ground, and the height an F key reaches. (An animal with no body here, as on a server, has only its design
	// point, with no height: the ground there is its height. No ground found there: refused, since no height is known.)
	const FVector Feet = Hero->GetActorLocation() - FVector(0.0, 0.0, Hero->GetSimpleCollisionHalfHeight());
	constexpr double Slack = 200.0;
	double AnimalZ = View.Feet.Z;
	bool bHeight = View.bThere;
	if (!bHeight)
	{
		const UBSNpcSubsystem* People = GetPeople();
		FVector Ground = FVector::ZeroVector;
		if (People && People->FindGroundAt(FVector2D(View.Feet), Ground))
		{
			AnimalZ = Ground.Z;
			bHeight = true;
		}
	}
	if (FVector::Dist2D(View.Feet, Feet) > UseRangeOf(ThingPaddockMount) + Slack || !bHeight || FMath::Abs(AnimalZ - Feet.Z) > Settings->UseHeight + Slack)
	{
		OutWhy = TEXT("TooFar");
		return false;
	}
	// The grass the quest had him gather (its steps that collect), still in his bag: it is eaten when the mount is his.
	const FBSQuestSpec* Quest = QuestId.IsNone() ? nullptr : Data.Find(QuestId);
	for (const FBSQuestStepSpec& Step : Quest ? Quest->Steps : TArray<FBSQuestStepSpec>())
	{
		for (const FBSQuestObjectiveSpec& Objective : Step.Objectives)
		{
			const FBSQuestObjectSpec* Object = Objective.Type == ThingCollect ? Data.Objects.Find(Objective.TargetId) : nullptr;
			const FName Item = Object && !Object->Gives.IsNone() ? Object->Gives : (Objective.Type == ThingCollect ? Objective.Item : NAME_None);
			if (!Item.IsNone() && GetItemCount(Item) < Objective.Count)
			{
				OutWhy = TEXT("NoGrass");
				return false;
			}
		}
	}
	return true;
}

void UBSQuestSubsystem::WatchRide(UBSQuestServed& For)
{
	// The posts of the lap, ridden past in the saddle: as UpdateRide in single player, by the server's place of him and
	// whether he sits on a mount there (UBSNetHeroComponent::ServerMount).
	const ACharacter* Hero = IBSHeroPawn::CharacterOf(For.Hero.Get());
	if (!Hero || !For.Book || For.Book->AcceptOrder.Num() == 0 || !IsKindOpen(TEXT("mount")))
	{
		return;
	}
	const UBSMountComponent* Riding = Hero->FindComponentByClass<UBSMountComponent>();
	const FVector At = Hero->GetActorLocation();
	const double Reach = FMath::Square(static_cast<double>(Settings->RideRadius));
	for (int32 Index = 0; Index < Things.Num(); ++Index)
	{
		FBSQuestThing& Thing = Things[Index];
		if (Thing.bCreature || (FVector::DistSquared2D(Thing.Pos, At) > Reach && (!Thing.bHasPass || FVector::DistSquared2D(RidePoint(Thing), At) > Reach)))
		{
			continue;
		}
		// Online also no higher or lower than the design's 6 m from the post's foot: a rider passes it on the ground. (Its
		// foot is found the first time a rider comes within its reach: until then a thing's height is the design's 0. The
		// first run after the judge's first read counted only the post a request had found the foot of.)
		if (!GroundThing(Thing) || FMath::Abs(Thing.Pos.Z - At.Z) > Settings->RideRadius)
		{
			continue;
		}
		// Only the next post of the lap is wanted (FindObjectiveFor: the post whose number is the count): one ridden again,
		// or one ahead of its turn, is none. (Its bUsable is single player's F key, which a post has not.)
		FName QuestId;
		bool bUsable = false;
		const FBSQuestObjectiveSpec* Objective = FindObjectiveFor(Thing, QuestId, bUsable);
		if (!Objective || Objective->Type != ThingRide)
		{
			continue;
		}
		if (!Riding || !Riding->HasMount())
		{
			if (Now >= For.NextHint)
			{
				For.NextHint = Now + 15.0;
				Tell(EBSQuestWord::Said, TEXT("mount.ride"));
			}
			continue;
		}
		Note(FString::Printf(TEXT("%s #%d passed in the saddle, %.0f cm from it"), *Thing.Id.ToString(), Thing.Point + 1, FVector::Dist2D(Thing.Pos, At)));
		if (Advance(QuestId, Objective->Id, 1))
		{
			FBSNetRequests::CountFor(TEXT("quest.mount_ride"), For.Hero.Get());
		}
		return;   // one a look: the count has moved on
	}
}

// ------------------------------------------------------------------------------------------------ tests

void UBSQuestSubsystem::LogThings(bool bEveryThing) const
{
	int32 Bodies = 0;
	int32 Wanted = 0;
	int32 NoGround = 0;
	for (const FBSQuestThing& Thing : Things)
	{
		FName QuestId;
		bool bUsable = false;
		Bodies += Thing.Actor.IsValid() || Thing.Creature.IsValid() ? 1 : 0;
		Wanted += FindObjectiveFor(Thing, QuestId, bUsable) ? 1 : 0;
		NoGround += Thing.bNoGround ? 1 : 0;
	}
	const UBSQuestSession* Session = GetSession();
	UE_LOG(LogBrokenSky, Display, TEXT("BSQuestObjects: %d things in the level, %d with a body now, %d wanted by a quest of the log, %d with no ground; used for good: %d; the hero's mount: %s; the choice of a mount is %s"),
		Things.Num(), Bodies, Wanted, NoGround, Session ? Session->UsedPoints.Num() : 0, GetChosenMount().IsNone() ? TEXT("none chosen") : *GetChosenMount().ToString(),
		bMountChoice ? TEXT("open") : TEXT("closed"));
	for (const FBSQuestThing& Thing : Things)
	{
		FName QuestId;
		bool bUsable = false;
		const FBSQuestObjectiveSpec* Objective = FindObjectiveFor(Thing, QuestId, bUsable);
		const ABSQuestObject* Actor = Thing.Actor.Get();
		if (!bEveryThing && !Actor && !Objective)
		{
			continue;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSQuestObjects   %s #%d | x=%.0f y=%.0f z=%.0f | %.0f cm from the hero | %s | %s%s%s%s%s"), *Thing.Id.ToString(), Thing.Point + 1,
			Thing.Pos.X, Thing.Pos.Y, Thing.Pos.Z, Thing.PlayerDistance,
			Thing.Creature.IsValid() ? TEXT("combat's own creature") : Actor ? (Actor->IsModelOfLevel() ? TEXT("a model of the level") : Actor->HasOwnMesh() ? TEXT("a body with its own mesh") : TEXT("a body (plain stand-in)")) : (Thing.bNoGround ? TEXT("NO GROUND there") : (Now < Thing.GoneUntil ? TEXT("picked up") : TEXT("no body"))),
			Objective ? *FString::Printf(TEXT("wanted by %s %s (%s)"), *QuestId.ToString(), *Objective->Id.ToString(), *Objective->Type.ToString()) : TEXT("no quest wants it"),
			bUsable ? TEXT(", F uses it") : TEXT(""), IsSpent(Thing) ? TEXT(", spent") : TEXT(""), Thing.bFollowing ? TEXT(", following") : TEXT(""), Thing.bDelivered ? TEXT(", home") : TEXT(""));
		if (Thing.MovedBy > 0.f)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSQuestObjects     MOVED %.0f cm from the design's point, where nobody could stand beside it"), Thing.MovedBy);
		}
	}
}

// ------------------------------------------------------------------------------------------------ a spyglass's sights

namespace
{
	FName SightKey(FName ObjectiveId, FName SightId)
	{
		return FName(*(ObjectiveId.ToString() + TEXT(".") + SightId.ToString()));
	}
}

bool UBSQuestSubsystem::GetSights(FName QuestId, FName ObjectiveId, TArray<FBSQuestSight>& Out)
{
	Out.Reset();
	UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	FBSQuestProgress* Progress = Session ? Session->Progress.Find(QuestId) : nullptr;
	const FBSQuestObjectiveSpec* Objective = Quest ? Data.FindObjective(*Quest, ObjectiveId) : nullptr;
	if (!Progress || !Objective || Progress->State != EBSQuestState::Active)
	{
		return false;
	}
	// A save from before the glass was a view has a count and no sights: the first so many were seen.
	int32 Known = 0;
	for (const FBSQuestSight& Sight : Objective->SightList)
	{
		Known += Progress->Sights.Contains(SightKey(ObjectiveId, Sight.Id)) ? 1 : 0;
	}
	const int32 Counted = Progress->Counts.FindRef(ObjectiveId);
	for (int32 Index = 0; Known < Counted && Index < Objective->SightList.Num(); ++Index)
	{
		const FName Key = SightKey(ObjectiveId, Objective->SightList[Index].Id);
		if (!Progress->Sights.Contains(Key))
		{
			Progress->Sights.Add(Key);
			++Known;
		}
	}
	// And the other way: more sights known than counted (a count lost on the way) is counted up to them.
	if (Known > Counted && !FBSNet::IsJoinedClient(GetWorld()))
	{
		Advance(QuestId, ObjectiveId, Known - Counted);
	}
	Out = Objective->SightList;
	return Out.Num() > 0;
}

bool UBSQuestSubsystem::IsSightFound(FName QuestId, FName ObjectiveId, FName SightId) const
{
	const UBSQuestSession* Session = GetSession();
	const FBSQuestProgress* Progress = Session ? Session->Progress.Find(QuestId) : nullptr;
	return Progress && Progress->Sights.Contains(SightKey(ObjectiveId, SightId));
}

bool UBSQuestSubsystem::CountSight(FName QuestId, FName ObjectiveId, FName SightId)
{
	UBSQuestSession* Session = GetSession();
	const FBSQuestSpec* Quest = Data.Find(QuestId);
	FBSQuestProgress* Progress = Session ? Session->Progress.Find(QuestId) : nullptr;
	const FBSQuestObjectiveSpec* Objective = Quest ? Data.FindObjective(*Quest, ObjectiveId) : nullptr;
	if (!Progress || !Objective || Progress->State != EBSQuestState::Active)
	{
		return false;
	}
	const FBSQuestSight* Sight = Objective->SightList.FindByPredicate([SightId](const FBSQuestSight& One) { return One.Id == SightId; });
	if (!Sight)
	{
		return false;
	}
	const FName Key = SightKey(ObjectiveId, SightId);
	if (Progress->Sights.Contains(Key))
	{
		return true;   // seen before: nothing more to count
	}
	TArray<const FBSQuestObjectiveSpec*> Open;
	GetOpenObjectives(*Quest, *Progress, Open);
	if (!Open.Contains(Objective))
	{
		return false;
	}
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		// (Its number comes back with the answer: a sight the server does not count is shown as not found again, HearAnswer.)
		if (!FBSNetRequests::Send(GetWorld(), TEXT("quest.sight"), FBSNetArgs().AddName(QuestId).AddName(ObjectiveId).AddName(SightId).AddInt(LastAsk + 1)))
		{
			return false;
		}
		FAskedSight Asked;
		Asked.Quest = QuestId;
		Asked.Objective = ObjectiveId;
		Asked.Sight = SightId;
		Asked.At = Now;
		Asked.Opening = GlassOpening;
		AskedSights.Add(++LastAsk, Asked);
		return true;
	}
	Progress->Sights.Add(Key);
	Note(FString::Printf(TEXT("%s %s: the sight '%s' is seen through the glass"), *QuestId.ToString(), *ObjectiveId.ToString(), *SightId.ToString()));
	Tell(EBSQuestWord::Sight, QuestId, SightId);
	Advance(QuestId, ObjectiveId, 1);
	StartOpenScenes(QuestId);
	return true;
}
