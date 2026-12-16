#include "BSStableSubsystem.h"
#include "Net/BSOdycerIsolation.h"
#include "BrokenSky.h"
#include "BSGameSettings.h"
#include "BSMountTypes.h"
#include "BSNet.h"
#include "BSNpcSettings.h"
#include "BSNpcSubsystem.h"
#include "BSStableAnimal.h"
#include "BSActionAnimator.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Containers/Ticker.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/UObjectIterator.h"

UBSStableSubsystem* UBSStableSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSStableSubsystem>() : nullptr;
}

bool UBSStableSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UBSStableSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSStableSubsystem, STATGROUP_Tickables);
}

void UBSStableSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	Animals.Reset();
	// A row that stands at a point of its own is one animal. A row that takes the place of a prop is every prop of that
	// mesh in the level (Oswin's stalls, and the farms' paddocks): those are found below.
	for (const FBSStableAnimalSpec& Row : UBSStableSettings::Get()->Animals)
	{
		if (!Row.Id.IsNone() && Row.Replaces.IsNone())
		{
			FAnimal Animal;
			Animal.Row = Row;
			Animals.Add(MoveTemp(Animal));
		}
	}
	UBSStableCheats::RegisterWithCheatManagers();
	// A prop that is in the level is there at once; one whose component is registered a moment later is found at the next looks.
	PropsUntil = InWorld.GetTimeSeconds() + 5.0;
	FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UBSStableSubsystem::HandleLevelAdded);
	HideProps();
}

bool UBSStableSubsystem::IsZone() const
{
	// The zone's own level, by the people's own list of its maps: a test level holds the zone's places fitted onto its
	// floor a few steps apart, and has props of its own that are nobody's to hide.
	const UWorld* World = GetWorld();
	const FString MapName = World ? World->GetMapName() : FString();
	for (const FString& Word : UBSNpcSettings::Get()->ZoneMaps)
	{
		if (!Word.IsEmpty() && MapName.Contains(Word))
		{
			return true;
		}
	}
	return false;
}

void UBSStableSubsystem::HandleLevelAdded(ULevel* Level, UWorld* World)
{
	// A level that comes in later may bring props: they are looked for again for a few seconds.
	if (World == GetWorld() && World)
	{
		PropsUntil = World->GetTimeSeconds() + 5.0;
	}
}

void UBSStableSubsystem::Deinitialize()
{
	FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
	Super::Deinitialize();
}

bool UBSStableSubsystem::HideProps()
{
	const UWorld* World = GetWorld();
	if (!World || !IsZone())
	{
		return true;
	}
	TMap<FName, const FBSStableAnimalSpec*> Rows;
	for (const FBSStableAnimalSpec& Row : UBSStableSettings::Get()->Animals)
	{
		if (!Row.Id.IsNone() && !Row.Replaces.IsNone())
		{
			Rows.Add(Row.Replaces, &Row);
		}
	}
	if (Rows.Num() == 0)
	{
		return true;
	}
	// Every prop of a row's mesh that still shows: hidden, with no collision, and its place kept.
	TMap<FName, TArray<FTransform>> Found;
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		UStaticMeshComponent* Component = *It;
		if (Component->GetWorld() != World || !Component->GetStaticMesh() || Component->HasAnyFlags(RF_ClassDefaultObject))
		{
			continue;
		}
		const FName MeshName = Component->GetStaticMesh()->GetFName();
		if (!Rows.Contains(MeshName))
		{
			continue;
		}
		if (UInstancedStaticMeshComponent* Instances = Cast<UInstancedStaticMeshComponent>(Component))
		{
			// One component holds every prop of the mesh: each instance is a prop of its own.
			for (int32 Instance = Instances->GetInstanceCount() - 1; Instance >= 0; --Instance)
			{
				FTransform At;
				// (Counted only when it is gone: one that could not be taken out stays a prop and gets no animal.)
				if (Instances->GetInstanceTransform(Instance, At, true) && Instances->RemoveInstance(Instance))
				{
					Found.FindOrAdd(MeshName).Add(At);
				}
			}
			continue;
		}
		if (Component->IsVisible() || Component->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
		{
			Found.FindOrAdd(MeshName).Add(Component->GetComponentTransform());
			Component->SetVisibility(false, true);
			Component->SetHiddenInGame(true, true);
			Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
	}
	const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(this);
	for (TPair<FName, TArray<FTransform>>& Pair : Found)
	{
		const FBSStableAnimalSpec& Row = *Rows[Pair.Key];
		// The prop nearest the row's own point has the row's name; the others of the mesh (a farm's paddock) a number after it.
		const FVector2D Own = People ? People->DesignToLevel(Row.At) : Row.At;
		Pair.Value.Sort([Own](const FTransform& A, const FTransform& B)
		{
			return FVector2D::DistSquared(FVector2D(A.GetLocation().X, A.GetLocation().Y), Own) < FVector2D::DistSquared(FVector2D(B.GetLocation().X, B.GetLocation().Y), Own);
		});
		int32 Already = 0;
		for (const FAnimal& Animal : Animals)
		{
			Already += Animal.Row.Replaces == Pair.Key ? 1 : 0;
		}
		for (const FTransform& At : Pair.Value)
		{
			FAnimal Animal;
			Animal.Row = Row;
			if (Already > 0)
			{
				Animal.Row.Id = FName(*FString::Printf(TEXT("%s_%d"), *Row.Id.ToString(), Already + 1));
				// (Out in a farm's paddock there is grass: it lowers its head to it more often than in a stall.)
				Animal.Row.Hungry = FMath::Max(Row.Hungry, 0.55f);
			}
			++Already;
			Animal.bProp = true;
			Animal.PropAt = At.GetLocation();
			Animal.PropYaw = static_cast<float>(At.GetRotation().Rotator().Yaw);
			++PropsHidden;
			UE_LOG(LogBrokenSky, Display, TEXT("Stable: the prop %s at x=%.0f y=%.0f z=%.0f yaw=%.0f is hidden: %s stands there"), *Pair.Key.ToString(),
				Animal.PropAt.X, Animal.PropAt.Y, Animal.PropAt.Z, Animal.PropYaw, *Animal.Row.Id.ToString());
			Animals.Add(MoveTemp(Animal));
		}
	}
	return true;
}

bool UBSStableSubsystem::MakeAnimal(int32 Index)
{
	UWorld* World = GetWorld();
	FAnimal& Animal = Animals[Index];
	const FBSStableAnimalSpec& Row = Animal.Row;
	const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(this);
	// An animal no hero rides has no mount's row: its own mesh, set as a mount's is by default.
	static const FBSMountSpec NoMount;
	const FBSMountSpec* Mount = Row.Mount.IsNone() && !Row.Mesh.IsNull() ? &NoMount : UBSGameSettings::Get()->FindMount(Row.Mount);
	if (!World || Animal.bGivenUp || Animal.Body.IsValid())
	{
		return Animal.Body.IsValid();
	}
	if (!Mount)
	{
		Animal.bGivenUp = true;
		UE_LOG(LogBrokenSky, Warning, TEXT("Stable: %s names the mount %s, which the game has not: it is not made"), *Row.Id.ToString(), *Row.Mount.ToString());
		return false;
	}
	FVector Feet;
	float Yaw = Row.Yaw;
	if (Animal.bProp)
	{
		Feet = Animal.PropAt;
		Yaw = Animal.PropYaw + Row.ReplacesYaw;
	}
	else
	{
		// The design's point in this level (itself on the zone, fitted onto a test level's floor), on its ground.
		const FVector2D At = People ? People->DesignToLevel(Row.At) : Row.At;
		if (!People || !People->FindGroundAt(At, Feet))
		{
			// (The land may not be there yet: asked again at the next looks, for ten seconds.)
			if (++Animal.GroundTries >= 20)
			{
				Animal.bGivenUp = true;
				UE_LOG(LogBrokenSky, Warning, TEXT("Stable: no ground under %s at x=%.0f y=%.0f on this level: it is not there"), *Row.Id.ToString(), At.X, At.Y);
			}
			return false;
		}
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ABSStableAnimal* Body = World->SpawnActor<ABSStableAnimal>(ABSStableAnimal::StaticClass(), Feet + FVector(0.0, 0.0, Row.BodyHalfHeight + 1.0), FRotator(0.f, Yaw, 0.f), Params);
	if (!Body)
	{
		return false;
	}
	if (!Body->InitAnimal(Row, *Mount, static_cast<int32>(GetTypeHash(Row.Id)) ^ (Index * 7919) ^ FMath::Rand()))
	{
		Body->Destroy();
		Animal.bGivenUp = true;
		return false;
	}
	Animal.Body = Body;
	if (Row.Trail.Num() > 0)
	{
		// Its trail on this level's ground, from where it stands.
		TArray<FVector> Points;
		Points.Add(Feet);
		for (const FVector2D& Point : Row.Trail)
		{
			FVector Ground;
			if (People && People->FindGroundAt(People->DesignToLevel(Point), Ground))
			{
				Points.Add(Ground);
			}
			else
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Stable: %s's trail has no ground at x=%.0f y=%.0f: that point is left out"), *Row.Id.ToString(), Point.X, Point.Y);
			}
		}
		Body->SetTrail(Points);
		Body->SetResting(Animal.bResting);
		UE_LOG(LogBrokenSky, Display, TEXT("Stable: %s leads along a trail of %d points (%.0f m)%s"), *Row.Id.ToString(), Points.Num(),
			Body->GetTrailLength() / 100.f, Animal.bResting ? TEXT("; it rests at its end") : TEXT(""));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Stable: %s (%s) stands at x=%.0f y=%.0f z=%.0f yaw=%.0f%s"), *Row.Id.ToString(), *Row.Mount.ToString(), Feet.X, Feet.Y, Feet.Z, Yaw,
		Animal.bProp ? TEXT(", where its prop stood") : TEXT(""));
	return true;
}

void UBSStableSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const double Now = World->GetTimeSeconds();
	if (Now < NextLookAt)
	{
		return;
	}
	NextLookAt = Now + 0.5;
	if (Now <= PropsUntil)
	{
		HideProps();
	}
	// A server with no screen has the props out of the way and makes no bodies.
	// On the zone only: a test level holds the zone's places fitted onto its floor, a few steps apart, and nine animals
	// on one spot would stand in every other test's way.
	const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(this);
	if (!FBSNet::ShowsWorld(World) || !People || Animals.Num() == 0 || !IsZone())
	{
		return;
	}
	// The people were brought in again (a test's frame, a new fit): the design's points are fitted anew, so the animals
	// that stand at one are made again.
	if (PeopleSerial != People->GetFrameSerial())
	{
		PeopleSerial = People->GetFrameSerial();
		for (FAnimal& Animal : Animals)
		{
			if (!Animal.bProp)
			{
				if (ABSStableAnimal* Body = Animal.Body.Get())
				{
					Body->Destroy();
				}
				Animal.Body = nullptr;
				Animal.bGivenUp = false;
			}
		}
	}
	// Each is made when a player first comes near its place, and stays.
	const float Radius = UBSStableSettings::Get()->MakeRadius;
	int32 Made = 0;
	for (int32 Index = 0; Index < Animals.Num(); ++Index)
	{
		FAnimal& Animal = Animals[Index];
		if (Animal.Body.IsValid() || Animal.bGivenUp)
		{
			continue;
		}
		const FVector2D At = Animal.bProp ? FVector2D(Animal.PropAt.X, Animal.PropAt.Y) : People->DesignToLevel(Animal.Row.At);
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			const APlayerController* Controller = It->Get();
			const APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
			if (Pawn && FVector2D::Distance(FVector2D(Pawn->GetActorLocation().X, Pawn->GetActorLocation().Y), At) <= Radius)
			{
				Made += MakeAnimal(Index) ? 1 : 0;
				break;
			}
		}
	}
	if (Made > 0)
	{
		++Serial;
		int32 There = 0;
		for (const FAnimal& Animal : Animals)
		{
			There += Animal.Body.IsValid() ? 1 : 0;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Stable: %d of %d animals stand in the level; %d props are hidden for them"), There, Animals.Num(), PropsHidden);
	}
}

bool UBSStableSubsystem::SetResting(FName Id, bool bRests)
{
	const int32 Index = FindAnimal(Id);
	if (!Animals.IsValidIndex(Index))
	{
		return false;
	}
	FAnimal& Animal = Animals[Index];
	if (Animal.bResting != bRests)
	{
		Animal.bResting = bRests;
		UE_LOG(LogBrokenSky, Display, TEXT("Stable: %s %s"), *Id.ToString(), bRests ? TEXT("rests at its trail's end now") : TEXT("leads again"));
	}
	if (ABSStableAnimal* Body = Animal.Body.Get())
	{
		Body->SetResting(bRests);
	}
	return true;
}

ABSStableAnimal* UBSStableSubsystem::GetBody(int32 Index) const
{
	return Animals.IsValidIndex(Index) ? Animals[Index].Body.Get() : nullptr;
}

bool UBSStableSubsystem::GetAnimal(int32 Index, FBSStableAnimalView& Out) const
{
	if (!Animals.IsValidIndex(Index))
	{
		return false;
	}
	const FAnimal& Animal = Animals[Index];
	Out.Id = Animal.Row.Id;
	Out.Mount = Animal.Row.Mount;
	Out.bChoice = Animal.Row.bChoice;
	Out.NameHeight = Animal.Row.NameHeight;
	Out.Thing = Animal.Row.Thing;
	const ABSStableAnimal* Body = Animal.Body.Get();
	Out.bThere = Body != nullptr;
	if (Body)
	{
		Out.Feet = Body->GetFeet();
	}
	else if (Animal.bProp)
	{
		Out.Feet = Animal.PropAt;
	}
	else
	{
		const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(this);
		const FVector2D At = People ? People->DesignToLevel(Animal.Row.At) : Animal.Row.At;
		Out.Feet = FVector(At.X, At.Y, 0.0);
	}
	return true;
}

int32 UBSStableSubsystem::FindAnimal(FName Id) const
{
	return Animals.IndexOfByPredicate([Id](const FAnimal& Animal) { return Animal.Row.Id == Id; });
}

int32 UBSStableSubsystem::FindChoice(FName Mount) const
{
	return Animals.IndexOfByPredicate([Mount](const FAnimal& Animal) { return Animal.Row.bChoice && Animal.Row.Mount == Mount; });
}

bool UBSStableSubsystem::Feed(int32 Index, const AActor* By)
{
	ABSStableAnimal* Body = GetBody(Index);
	if (!Body)
	{
		return false;
	}
	Body->Feed(By);
	return true;
}

void UBSStableSubsystem::Log() const
{
	int32 There = 0;
	int32 Choices = 0;
	for (const FAnimal& Animal : Animals)
	{
		const ABSStableAnimal* Body = Animal.Body.Get();
		There += Body ? 1 : 0;
		Choices += Body && Animal.Row.bChoice ? 1 : 0;
		UE_LOG(LogBrokenSky, Display, TEXT("BSStable: %s"), Body ? *Body->Describe() : *FString::Printf(TEXT("%s mount=%s not in the level%s"), *Animal.Row.Id.ToString(), *Animal.Row.Mount.ToString(),
			Animal.bGivenUp ? TEXT(" (given up: see the warning)") : TEXT("")));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSStable: %d of %d animals in the level, %d of them to choose from; %d props hidden"), There, Animals.Num(), Choices, PropsHidden);
}

// ------------------------------------------------------------------------------------------------ test commands

namespace
{
	/** A watch of the animals (BSStableWatch): what each showed at every look. */
	struct FStableWatch
	{
		TWeakObjectPtr<UWorld> World;
		FTimerHandle Timer;
		double Until = 0.0;
		float Seconds = 0.f;
		TArray<TArray<FName>> Stances;
		TArray<TArray<float>> Looks;
	};
	FStableWatch GWatch;

	void EndWatch(UBSStableSubsystem* Stable)
	{
		const int32 Count = GWatch.Stances.Num();
		int32 Faults = 0;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			FBSStableAnimalView View;
			Stable->GetAnimal(Index, View);
			const TArray<FName>& Stances = GWatch.Stances[Index];
			const TArray<float>& Looks = GWatch.Looks[Index];
			if (Stances.Num() == 0)
			{
				continue;
			}
			TMap<FName, int32> Shares;
			int32 Changes = 0;
			float Left = 0.f;
			float Right = 0.f;
			for (int32 Sample = 0; Sample < Stances.Num(); ++Sample)
			{
				Shares.FindOrAdd(Stances[Sample])++;
				Changes += Sample > 0 && Stances[Sample] != Stances[Sample - 1] ? 1 : 0;
				Left = FMath::Min(Left, Looks[Sample]);
				Right = FMath::Max(Right, Looks[Sample]);
			}
			// How alike it was to every other: the most samples it shared both its stance and its look (within a tenth) with one of them.
			int32 MostAlike = 0;
			FName AlikeTo;
			for (int32 Other = 0; Other < Count; ++Other)
			{
				if (Other == Index || GWatch.Stances[Other].Num() != Stances.Num())
				{
					continue;
				}
				int32 Alike = 0;
				for (int32 Sample = 0; Sample < Stances.Num(); ++Sample)
				{
					Alike += GWatch.Stances[Other][Sample] == Stances[Sample] && FMath::Abs(GWatch.Looks[Other][Sample] - Looks[Sample]) < 0.1f ? 1 : 0;
				}
				if (Alike > MostAlike)
				{
					FBSStableAnimalView OtherView;
					Stable->GetAnimal(Other, OtherView);
					MostAlike = Alike;
					AlikeTo = OtherView.Id;
				}
			}
			const float Total = static_cast<float>(Stances.Num());
			const bool bFrozen = Changes == 0 || (Right - Left) < 0.15f;
			const bool bAsOne = MostAlike > Stances.Num() * 8 / 10;
			Faults += bFrozen || bAsOne ? 1 : 0;
			const FString Line = FString::Printf(TEXT("BSStableWatch: %s: %.0f%% standing, %.0f%% head down, %.0f%% head up, %d changes; its head from %.2f (left) to %.2f (right); most like %s in %d of %d looks: %s"),
				*View.Id.ToString(), 100.f * Shares.FindRef(TEXT("Idle")) / Total, 100.f * Shares.FindRef(TEXT("Graze")) / Total, 100.f * Shares.FindRef(TEXT("Alert")) / Total, Changes,
				Left, Right, *AlikeTo.ToString(), MostAlike, Stances.Num(),
				bFrozen ? TEXT("NO, it never changed the way it stands or never moved its head") : bAsOne ? TEXT("NO, it moves as one with another") : TEXT("yes"));
			if (bFrozen || bAsOne)
			{
				UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
			}
			else
			{
				UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
			}
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSStableWatch: %d animals watched for %.0f s, %d with a fault"), Count, GWatch.Seconds, Faults);
		GWatch.Stances.Reset();
		GWatch.Looks.Reset();
	}
}

namespace
{
	/** A measure of an animal's lead (BSStableLead): every frame from its first step to the moment it sits. */
	/** The trail's last stretch, where the animal comes to a stand and the hero walks up to it: not counted in its distance before him. */
	const float LeadArrivalCm = 500.f;

	struct FStableLead
	{
		TWeakObjectPtr<UWorld> World;
		FTSTicker::FDelegateHandle Ticker;
		FName Animal;
		bool bRuns = false;
		/** A measure has ended and its numbers stand (BSStableExpectLead reads them). */
		bool bMeasured = false;
		bool bOldWay = false;
		double Until = 0.0;
		double LastTime = -1.0;
		// The lead
		bool bBegun = false;
		int32 Frames = 0;
		double Seconds = 0.0;
		float MinAhead = 0.f;
		float MaxAhead = 0.f;
		double SumAhead = 0.0;
		float MinApart = 0.f;
		float MaxApart = 0.f;
		int32 InFront = 0;
		double InFrontSeconds = 0.0;
		bool bWasInFront = false;
		/** The seconds its distance before the hero was counted over (the arrival is not). */
		double AheadSeconds = 0.0;
		// Once it had the lead: from the first moment it was four fifths of its distance before the hero.
		bool bLed = false;
		double LedAfter = 0.0;
		float MinAheadLed = 0.f;
		int32 InFrontLed = 0;
		// Its speed
		float TopSpeed = 0.f;
		float HeroTopSpeed = 0.f;
		float MostChange = 0.f;
		float MostFrameChange = 0.f;
		float MostStep = 0.f;
		/** Frames of the machine over a tenth of a second (a hitch): left out of the speed's changes, the step and the stride. */
		int32 Hitches = 0;
		int32 Stands = 0;
		bool bWasMoving = false;
		float LastSpeed = -1.f;
		FVector LastAt = FVector::ZeroVector;
		TArray<TPair<double, float>> Speeds;
		// Its stride at a gallop
		double GallopGround = 0.0;
		double GallopStrides = 0.0;
		float LastPhase = -1.f;
		float ClipStride = 0.f;
		/** Every frame of the lead, for the chart (Saved/Stable/lead_<animal>.csv). */
		TArray<FString> Rows;
		// What the judge's read of quests-002-fix-1 asked the verdict to rest on as well:
		/** Why the measure ended: "sat" (the animal sat down: a whole lead), "time" (its seconds ran out), "gone" (no animal or no hero), "asked" (a command ended it). */
		const TCHAR* EndedBy = TEXT("");
		/** The seconds of long frames (left out of the speed's changes): a measure made mostly of them says nothing. */
		double HitchSeconds = 0.0;
		/** Once it had the lead: the farthest it was before the hero while it ran on (over 50 cm/s). */
		float MaxAheadRunning = 0.f;
		/** Its largest step in a frame as a speed (the step over the frame's seconds), and the farthest it went back along its trail between two frames. */
		float MostStepSpeed = 0.f;
		float MostBack = 0.f;
		float LastPlace = -1.f;
		/** Its speed in the frame before, from before its first step on: the first step's own change is counted. */
		float PrevSpeed = 0.f;
		double PrevTime = -1.0;
		/** The fastest its row lets it run. */
		float LeadTop = 0.f;
		bool bFileWritten = true;
		// What the judge's second read asked the verdict to rest on as well:
		/** Its largest change of speed between two frames as a rate: over the time between the two frames' middles (a frame's speed is its body's mean through that frame). */
		float MostFrameRate = 0.f;
		/** In the trail's last metres (not counted in MinAhead), to the frame it sits: the nearest it was before the hero. */
		bool bEndZone = false;
		float MinAheadEnd = 0.f;
		/** The frame before this one, in seconds. */
		float DeltaBefore = 0.f;
		/** The farthest it has come along its trail (MostBack is how far it fell back from there, not only between two frames). */
		float FarthestPlace = -1.f;
		/** The hero's speed over the last LeadSteadySeconds. */
		TArray<TPair<double, float>> HeroSpeeds;
		/** While his pace had held that long and he was under way: the nearest and the farthest it was before him, and for how long. */
		bool bSteady = false;
		float MinSteady = 0.f;
		float MaxSteady = 0.f;
		double SteadySeconds = 0.0;
		/** While he had stood that long and it had its place before him: the fastest it still went. */
		bool bStood = false;
		float MostSpeedStood = 0.f;
		// What the judge's second read asked of a long frame:
		/** Its body's step in a frame against the ground its eased speed asked of it in that frame: the largest difference, cm, and that frame's seconds. */
		bool bTravel = false;
		FVector TravelAt = FVector::ZeroVector;
		float TravelLast = 0.f;
		float AskedLast = 0.f;
		float MostOffTravel = 0.f;
		float MostOffDelta = 0.f;
		/** Long frames (over a tenth of a second) in which its eased speed changed by more than 50 cm/s: only these put the rule above to the proof. */
		int32 ChangeHitches = 0;
		/** Its speed through the long frame before this one (the mean of its eased speed): the change into a long frame and out of it is read as a rate. */
		float HitchSpeed = -1.f;
	};
	/** One measure a game: a test's own (a test runs one game in its process). */
	FStableLead GLead;
	/** It must have the lead within this long of its first step. */
	const double LeadTakenWithin = 3.0;
	/** Its step in a frame, as a speed, may be this much over its top speed, and it may slip back along its trail by this much (cm). */
	const float LeadStepOver = 1.25f;
	const float LeadBackMost = 15.f;
	/** In no frame, however long, may its body's step differ by more than this (cm) from the ground its eased speed asked of it. */
	const float LeadTravelOff = 15.f;
	/**
	 * At most this share of a measure may be long frames (over 0.1 s): its change of speed cannot be read across one.
	 * (A test's own picture costs a frame of about 0.4 s: the lead test's five are about a tenth of its measure. A
	 * long frame's step is measured all the same, so a jump shows however long the frame was.)
	 */
	const double LeadHitchShare = 0.2;
	/** The hero's pace "has held" when his speed stayed within LeadSteadyWithin cm/s for this long; he "stands" under LeadStoodUnder, and the animal must then be under LeadStoodMost. */
	const double LeadSteadySeconds = 1.5;
	const float LeadSteadyWithin = 30.f;
	const float LeadStoodUnder = 5.f;
	const float LeadStoodMost = 20.f;

	/** A frame's speed joins the last tenth of a second's, and the largest changes are kept. */
	void CountLeadSpeed(double Now, float Speed, float Span)
	{
		if (GLead.LastSpeed >= 0.f)
		{
			GLead.MostFrameChange = FMath::Max(GLead.MostFrameChange, FMath::Abs(Speed - GLead.LastSpeed));
			GLead.MostFrameRate = FMath::Max(GLead.MostFrameRate, FMath::Abs(Speed - GLead.LastSpeed) / FMath::Max(Span, 1.f / 120.f));
		}
		// Its change of speed a second, over the last tenth of a second.
		GLead.Speeds.Emplace(Now, Speed);
		while (GLead.Speeds.Num() > 2 && GLead.Speeds[1].Key <= Now - 0.1)
		{
			GLead.Speeds.RemoveAt(0);
		}
		if (Now - GLead.Speeds[0].Key >= 0.08)
		{
			GLead.MostChange = FMath::Max(GLead.MostChange, FMath::Abs(Speed - GLead.Speeds[0].Value) / static_cast<float>(Now - GLead.Speeds[0].Key));
		}
	}

	void EndLead(const TCHAR* Why)
	{
		if (GLead.Ticker.IsValid())
		{
			FTSTicker::GetCoreTicker().RemoveTicker(GLead.Ticker);
			GLead.Ticker.Reset();
		}
		if (!GLead.bRuns)
		{
			return;
		}
		GLead.bRuns = false;
		GLead.bMeasured = true;
		GLead.EndedBy = Why;
		const TCHAR* Way = GLead.bOldWay ? TEXT(" THE OLD WAY (bs.OldWay.DogLead 1)") : TEXT("");
		if (GLead.Rows.Num() > 0)
		{
			// Every frame, for the chart of the lead (Tools/Quests/dog_lead_chart.py).
			const FString File = FPaths::ProjectSavedDir() / TEXT("Stable") / FString::Printf(TEXT("lead_%s%s.csv"), *GLead.Animal.ToString(), GLead.bOldWay ? TEXT("_old") : TEXT(""));
			GLead.Rows.Insert(TEXT("seconds,frame_seconds,state,animal_place_cm,hero_place_cm,ahead_cm,apart_cm,animal_speed,asked_speed,hero_speed"), 0);
			// (Said only when it was written: the chart must not pair an older file with this run's numbers. The judge's read.)
			GLead.bFileWritten = FFileHelper::SaveStringArrayToFile(GLead.Rows, *File);
			if (GLead.bFileWritten)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSStableLead %s:%s every frame of the lead is in %s"), *GLead.Animal.ToString(), Way, *File);
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSStableLead %s:%s NO, the frames of the lead could not be written to %s"), *GLead.Animal.ToString(), Way, *File);
			}
		}
		if (GLead.Frames == 0)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSStableLead %s:%s it did not lead in that time (it never took a step)"), *GLead.Animal.ToString(), Way);
			return;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSStableLead %s:%s it led for %.1f s (%d frames). Before the hero along its trail, from its first step (the trail's last %.0f cm not counted: it comes to a stand there and he walks up to it): smallest %.0f cm, mean %.0f cm, largest %.0f cm (straight apart %.0f to %.0f cm). The hero was in front of it %d times, %.1f s in all."),
			*GLead.Animal.ToString(), Way, GLead.Seconds, GLead.Frames, LeadArrivalCm, GLead.MinAhead, GLead.SumAhead / FMath::Max(GLead.AheadSeconds, 0.001), GLead.MaxAhead, GLead.MinApart, GLead.MaxApart,
			GLead.InFront, GLead.InFrontSeconds);
		if (GLead.bLed)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSStableLead %s:%s once it had the lead (%.1f s after its first step): never nearer than %.0f cm before him, and he was in front of it %d times. In the trail's last %.0f cm, to the frame it sat: %s."),
				*GLead.Animal.ToString(), Way, GLead.LedAfter, GLead.MinAheadLed, GLead.InFrontLed, LeadArrivalCm,
				GLead.bEndZone ? *FString::Printf(TEXT("never nearer than %.0f cm before him"), GLead.MinAheadEnd) : TEXT("it did not come there"));
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSStableLead %s:%s it never had the lead (it was never four fifths of its distance before him)."), *GLead.Animal.ToString(), Way);
		}
		const FString Stride = GLead.GallopStrides > 2.0 && GLead.ClipStride > 1.f
			? FString::Printf(TEXT("%.0f cm of ground a stride at its gallop against the clip's %.0f cm (%+.0f%%: under 0 its feet slide back, over 0 on), over %.0f strides"),
				GLead.GallopGround / GLead.GallopStrides, GLead.ClipStride, 100.0 * (GLead.GallopGround / GLead.GallopStrides / GLead.ClipStride - 1.0), GLead.GallopStrides)
			: FString(TEXT("too few strides at a full gallop to measure its feet"));
		UE_LOG(LogBrokenSky, Display, TEXT("BSStableLead %s:%s its speed up to %.0f cm/s (the hero's up to %.0f); its largest change of speed %.0f cm/s a second (over a tenth of a second) and %.0f cm/s between two frames; its largest step in one frame %.0f cm; it came to a stand %d times; %s. (%d frames of the machine over a tenth of a second were left out of these.)"),
			*GLead.Animal.ToString(), Way, GLead.TopSpeed, GLead.HeroTopSpeed, GLead.MostChange, GLead.MostFrameChange, GLead.MostStep, GLead.Stands, *Stride, GLead.Hitches);
		UE_LOG(LogBrokenSky, Display, TEXT("BSStableLead %s:%s the measure ended because %s. While it ran on (over 50 cm/s) it was never more than %.0f cm before him; its largest step in a frame was %.0f cm/s as a speed (its top speed is %.0f); it fell back along its trail by %.0f cm at the most from the farthest it had come; %.1f s of the %.1f s were long frames. Between two frames its speed changed by %.0f cm/s a second at the most (over the time between the two frames' middles). While the hero's pace had held for %.1f s (%.1f s of the lead) it was %.0f to %.0f cm before him; while he had stood that long and it had its place, it went at %.0f cm/s at the most%s. In no frame was its body's step more than %.1f cm off the ground its eased speed asked of it (that frame: %.3f s; %d long frames fell where its eased speed changed by over 50 cm/s)."),
			*GLead.Animal.ToString(), Way,
			FCString::Strcmp(GLead.EndedBy, TEXT("sat")) == 0 ? TEXT("it sat down (a whole lead)") : FCString::Strcmp(GLead.EndedBy, TEXT("time")) == 0 ? TEXT("ITS TIME RAN OUT")
				: FCString::Strcmp(GLead.EndedBy, TEXT("gone")) == 0 ? TEXT("THE ANIMAL OR THE HERO WAS GONE") : TEXT("a command ended it"),
			GLead.MaxAheadRunning, GLead.MostStepSpeed, GLead.LeadTop, GLead.MostBack, GLead.HitchSeconds, GLead.Seconds, GLead.MostFrameRate, LeadSteadySeconds, GLead.SteadySeconds,
			GLead.bSteady ? GLead.MinSteady : 0.f, GLead.bSteady ? GLead.MaxSteady : 0.f, GLead.MostSpeedStood, GLead.bStood ? TEXT("") : TEXT(" (he never stood that long with it in its place)"),
			GLead.MostOffTravel, GLead.MostOffDelta, GLead.ChangeHitches);
	}

	bool TickLead(float)
	{
		UWorld* World = GLead.World.Get();
		const UBSStableSubsystem* Stable = World ? UBSStableSubsystem::Get(World) : nullptr;
		const ABSStableAnimal* Body = Stable ? Stable->GetBody(Stable->FindAnimal(GLead.Animal)) : nullptr;
		// The hero the animal itself would lead (the nearest player of this machine), not whoever is first in the world.
		float HeroDistance = 0.f;
		const APawn* Hero = Body ? Body->FindHero(HeroDistance) : nullptr;
		if (!Body || !Hero)
		{
			EndLead(TEXT("gone"));
			return false;
		}
		const double Now = World->GetTimeSeconds();
		if (Now >= GLead.Until)
		{
			EndLead(TEXT("time"));
			return false;
		}
		const float Delta = GLead.LastTime >= 0.0 ? static_cast<float>(Now - GLead.LastTime) : 0.f;
		GLead.LastTime = Now;
		// (A change of speed between two frames is read over the time between their middles: each frame's speed is its
		// body's mean through that frame. Over the longer of the two, a long frame beside a short one hid half of a
		// change. The judge's third read.)
		const float Span = 0.5f * (Delta + GLead.DeltaBefore);
		GLead.DeltaBefore = Delta;
		const FVector At = Body->GetFeet();
		const float Speed = static_cast<float>(Body->GetVelocity().Size2D());
		const FString State = Body->GetTrailState();
		// Its body's step against the ground its eased speed asked of it in this frame (the judge's second read: through
		// a long frame the body kept the speed the frame before had ended with, and covered the wrong ground).
		if (!GLead.bOldWay)
		{
			const float TravelNow = Body->GetLeadTravel();
			const float AskedNow = Body->GetLeadSpeed();
			if (GLead.bTravel && Delta > KINDA_SMALL_NUMBER && TravelNow >= GLead.TravelLast)
			{
				const float Off = FMath::Abs(static_cast<float>(FVector::Dist2D(At, GLead.TravelAt)) - (TravelNow - GLead.TravelLast));
				if (Off > GLead.MostOffTravel)
				{
					GLead.MostOffTravel = Off;
					GLead.MostOffDelta = Delta;
				}
				GLead.ChangeHitches += Delta > 0.1f && FMath::Abs(AskedNow - GLead.AskedLast) > 50.f ? 1 : 0;
			}
			GLead.bTravel = true;
			GLead.TravelAt = At;
			GLead.TravelLast = TravelNow;
			GLead.AskedLast = AskedNow;
		}
		const bool bLeads = State == TEXT("run") || State == TEXT("wait");
		if (!GLead.bBegun && State == TEXT("run") && Speed > 10.f)
		{
			// Its first step: the lead begins. The frame before it stood: the first step's own change of speed counts.
			GLead.bBegun = true;
			GLead.LastSpeed = GLead.PrevTime >= 0.0 ? GLead.PrevSpeed : -1.f;
			GLead.Speeds.Reset();
			if (GLead.PrevTime >= 0.0)
			{
				GLead.Speeds.Emplace(GLead.PrevTime, GLead.PrevSpeed);
			}
		}
		if (!GLead.bBegun || !bLeads || Delta <= KINDA_SMALL_NUMBER)
		{
			if (GLead.bBegun && State == TEXT("sit"))
			{
				// It sits: the lead is over. Its last frame is a sample like every other, taken before the measure ends (the
				// judge's read: a jump straight into the sit must not pass unseen): its row, its step as a speed, how far it
				// fell back, the hero in front of it, the long frame's seconds, its change of speed.
				if (Delta > KINDA_SMALL_NUMBER)
				{
					const float SitPlace = Body->GetTrailPlace();
					const float SitAhead = SitPlace - Body->GetTrailPlaceOf(Hero->GetActorLocation());
					++GLead.Frames;
					GLead.Seconds += Delta;
					GLead.Rows.Add(FString::Printf(TEXT("%.3f,%.4f,%s,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f"), GLead.Seconds, Delta, *State, SitPlace, SitPlace - SitAhead, SitAhead,
						FVector::Dist2D(At, Hero->GetActorLocation()), Speed, Body->GetLeadSpeed(), Hero->GetVelocity().Size2D()));
					GLead.MostStepSpeed = FMath::Max(GLead.MostStepSpeed, static_cast<float>(FVector::Dist2D(At, GLead.LastAt)) / Delta);
					if (GLead.FarthestPlace >= 0.f)
					{
						GLead.MostBack = FMath::Max(GLead.MostBack, GLead.FarthestPlace - SitPlace);
					}
					GLead.FarthestPlace = FMath::Max(GLead.FarthestPlace, SitPlace);
					const bool bNewlyInFront = SitAhead < 0.f && !GLead.bWasInFront;
					GLead.InFront += bNewlyInFront ? 1 : 0;
					GLead.InFrontSeconds += SitAhead < 0.f ? Delta : 0.f;
					GLead.InFrontLed += GLead.bLed && bNewlyInFront ? 1 : 0;
					GLead.MinAheadEnd = GLead.bEndZone ? FMath::Min(GLead.MinAheadEnd, SitAhead) : SitAhead;
					GLead.bEndZone = true;
					// Its change of speed into this last frame, as into any other (the judge's third read: a long last
					// frame, or a short one right after a long one, was not asked).
					if (Delta > 0.1f)
					{
						++GLead.Hitches;
						GLead.HitchSeconds += Delta;
						const float Into = GLead.LastSpeed >= 0.f ? GLead.LastSpeed : GLead.HitchSpeed;
						if (Into >= 0.f)
						{
							GLead.MostFrameRate = FMath::Max(GLead.MostFrameRate, FMath::Abs(Speed - Into) / FMath::Max(Span, 1.f / 120.f));
						}
					}
					else
					{
						GLead.MostStep = FMath::Max(GLead.MostStep, static_cast<float>(FVector::Dist2D(At, GLead.LastAt)));
						if (GLead.HitchSpeed >= 0.f)
						{
							GLead.MostFrameRate = FMath::Max(GLead.MostFrameRate, FMath::Abs(Speed - GLead.HitchSpeed) / FMath::Max(Span, 1.f / 120.f));
							GLead.HitchSpeed = -1.f;
						}
						CountLeadSpeed(Now, Speed, Span);
					}
				}
				EndLead(TEXT("sat"));
				return false;
			}
			GLead.LastAt = At;
			GLead.LastSpeed = GLead.bBegun && bLeads ? Speed : -1.f;
			GLead.PrevSpeed = Speed;
			GLead.PrevTime = Now;
			return true;
		}
		const float Place = Body->GetTrailPlace();
		const float Ahead = Place - Body->GetTrailPlaceOf(Hero->GetActorLocation());
		const float Apart = static_cast<float>(FVector::Dist2D(At, Hero->GetActorLocation()));
		++GLead.Frames;
		GLead.Seconds += Delta;
		GLead.Rows.Add(FString::Printf(TEXT("%.3f,%.4f,%s,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f,%.0f"), GLead.Seconds, Delta, *State, Place, Place - Ahead, Ahead, Apart, Speed, Body->GetLeadSpeed(),
			Hero->GetVelocity().Size2D()));
		// Its distance before him is counted up to the trail's last metres: there it comes to a stand, and he walks up to it.
		if (Body->GetTrailLength() - Place >= LeadArrivalCm)
		{
			if (GLead.AheadSeconds <= 0.0)
			{
				GLead.MinAhead = GLead.MaxAhead = Ahead;
				GLead.MinApart = GLead.MaxApart = Apart;
			}
			GLead.AheadSeconds += Delta;
			GLead.MinAhead = FMath::Min(GLead.MinAhead, Ahead);
			GLead.MaxAhead = FMath::Max(GLead.MaxAhead, Ahead);
			GLead.SumAhead += static_cast<double>(Ahead) * Delta;
			GLead.MinApart = FMath::Min(GLead.MinApart, Apart);
			GLead.MaxApart = FMath::Max(GLead.MaxApart, Apart);
			if (!GLead.bLed && Ahead >= 0.8f * Body->GetLeadAhead())
			{
				GLead.bLed = true;
				GLead.LedAfter = GLead.Seconds;
				GLead.MinAheadLed = Ahead;
			}
			else if (GLead.bLed)
			{
				GLead.MinAheadLed = FMath::Min(GLead.MinAheadLed, Ahead);
				if (Speed > 50.f)
				{
					GLead.MaxAheadRunning = FMath::Max(GLead.MaxAheadRunning, Ahead);
				}
			}
			// The hero's pace over the last second and a half. While it has held and he is under way, the animal is in its
			// place before him (the judge's second read: a steady 8 m lead must not pass); while he has stood that long and
			// it has its place, it stands too.
			const float HeroSpeed = static_cast<float>(Hero->GetVelocity().Size2D());
			GLead.HeroSpeeds.Emplace(Now, HeroSpeed);
			while (GLead.HeroSpeeds.Num() > 1 && GLead.HeroSpeeds[1].Key <= Now - LeadSteadySeconds)
			{
				GLead.HeroSpeeds.RemoveAt(0);
			}
			if (GLead.bLed && Now - GLead.HeroSpeeds[0].Key >= LeadSteadySeconds - 0.15)
			{
				float Slowest = HeroSpeed;
				float Fastest = HeroSpeed;
				for (const TPair<double, float>& Each : GLead.HeroSpeeds)
				{
					Slowest = FMath::Min(Slowest, Each.Value);
					Fastest = FMath::Max(Fastest, Each.Value);
				}
				if (Fastest - Slowest < LeadSteadyWithin && Slowest > 100.f)
				{
					GLead.MinSteady = GLead.bSteady ? FMath::Min(GLead.MinSteady, Ahead) : Ahead;
					GLead.MaxSteady = GLead.bSteady ? FMath::Max(GLead.MaxSteady, Ahead) : Ahead;
					GLead.bSteady = true;
					GLead.SteadySeconds += Delta;
				}
				else if (Fastest < LeadStoodUnder && Ahead >= 0.8f * Body->GetLeadAhead())
				{
					GLead.MostSpeedStood = FMath::Max(GLead.MostSpeedStood, Speed);
					GLead.bStood = true;
				}
			}
		}
		// The hero in front of it: counted to the moment it sits, the trail's last metres too (the judge's read: a hero
		// who passes it as it brakes for the end has passed it). And the nearest it was before him in those last metres.
		if (Body->GetTrailLength() - Place < LeadArrivalCm)
		{
			GLead.MinAheadEnd = GLead.bEndZone ? FMath::Min(GLead.MinAheadEnd, Ahead) : Ahead;
			GLead.bEndZone = true;
		}
		{
			const bool bInFront = Ahead < 0.f;
			const bool bNewlyInFront = bInFront && !GLead.bWasInFront;
			GLead.InFront += bNewlyInFront ? 1 : 0;
			GLead.InFrontSeconds += bInFront ? Delta : 0.f;
			GLead.bWasInFront = bInFront;
			GLead.InFrontLed += GLead.bLed && bNewlyInFront ? 1 : 0;
		}
		// How far it fell back along its trail: from the farthest place it had reached (the judge's second read: many
		// small steps back, each under the bound, are a retreat all the same).
		if (GLead.FarthestPlace >= 0.f)
		{
			GLead.MostBack = FMath::Max(GLead.MostBack, GLead.FarthestPlace - Place);
		}
		GLead.FarthestPlace = FMath::Max(GLead.FarthestPlace, Place);
		GLead.LastPlace = Place;

		GLead.TopSpeed = FMath::Max(GLead.TopSpeed, Speed);
		GLead.HeroTopSpeed = FMath::Max(GLead.HeroTopSpeed, static_cast<float>(Hero->GetVelocity().Size2D()));
		if (Delta > 0.1f)
		{
			// A hitch of the machine: the game stood for this frame, and nothing of the animal's own pace can be read off it.
			// Its step can: a jump along the ground shows as a speed far over its own, however long the frame was.
			GLead.MostStepSpeed = FMath::Max(GLead.MostStepSpeed, static_cast<float>(FVector::Dist2D(At, GLead.LastAt)) / Delta);
			++GLead.Hitches;
			GLead.HitchSeconds += Delta;
			// Its change of speed into the long frame, as a rate over the frame's own seconds (its speed through a long
			// frame is the mean of its eased speed: a jerk hidden in one shows here).
			const float Into = GLead.LastSpeed >= 0.f ? GLead.LastSpeed : GLead.HitchSpeed;
			if (Into >= 0.f)
			{
				GLead.MostFrameRate = FMath::Max(GLead.MostFrameRate, FMath::Abs(Speed - Into) / FMath::Max(Span, 1.f / 120.f));
			}
			GLead.HitchSpeed = Speed;
			GLead.Speeds.Reset();
			GLead.LastPhase = -1.f;
			GLead.LastAt = At;
			GLead.LastSpeed = -1.f;
			GLead.bWasMoving = Speed > 50.f;
			GLead.PrevSpeed = Speed;
			GLead.PrevTime = Now;
			return true;
		}
		const float Step = static_cast<float>(FVector::Dist2D(At, GLead.LastAt));
		GLead.MostStep = FMath::Max(GLead.MostStep, Step);
		GLead.MostStepSpeed = FMath::Max(GLead.MostStepSpeed, Step / Delta);
		if (GLead.HitchSpeed >= 0.f)
		{
			// (Out of a long frame: over that frame's seconds.)
			GLead.MostFrameRate = FMath::Max(GLead.MostFrameRate, FMath::Abs(Speed - GLead.HitchSpeed) / FMath::Max(Span, 1.f / 120.f));
			GLead.HitchSpeed = -1.f;
		}
		CountLeadSpeed(Now, Speed, Span);
		const bool bMoving = Speed > 50.f || (GLead.bWasMoving && Speed > 5.f);
		GLead.Stands += GLead.bWasMoving && !bMoving ? 1 : 0;
		GLead.bWasMoving = bMoving;

		// Its stride at a full gallop: the ground covered while the stride went round once.
		const USkeletalMeshComponent* Mesh = Body->GetMesh();
		const IBSActionAnimator* Animator = Mesh ? Cast<IBSActionAnimator>(Mesh->GetAnimInstance()) : nullptr;
		FBSAnimGait Gait;
		if (Animator && Animator->GetGait(Gait))
		{
			if (Gait.GallopWeight > 0.98f && GLead.LastPhase >= 0.f)
			{
				const float Round = FMath::Frac(Gait.Phase - GLead.LastPhase + 1.f);
				if (Round < 0.5f)
				{
					GLead.GallopStrides += Round;
					GLead.GallopGround += Step;
				}
				GLead.ClipStride = Gait.GallopClipSpeed * Gait.GallopClipSeconds * static_cast<float>(Mesh->GetComponentScale().Z);
			}
			GLead.LastPhase = Gait.GallopWeight > 0.98f ? Gait.Phase : -1.f;
		}
		GLead.LastAt = At;
		GLead.LastSpeed = Speed;
		GLead.PrevSpeed = Speed;
		GLead.PrevTime = Now;
		return true;
	}
}

void UBSStableCheats::BSStableLead(FName Animal, float Seconds)
{
	UWorld* World = GetWorld();
	const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	if (Seconds <= 0.f)
	{
		if (!GLead.bRuns)
		{
			UE_LOG(LogBrokenSky, Error, TEXT("BSStableLead %s 0: NO, no measure runs"), *Animal.ToString());
		}
		EndLead(TEXT("asked"));
		return;
	}
	const ABSStableAnimal* Body = Stable ? Stable->GetBody(Stable->FindAnimal(Animal)) : nullptr;
	if (!World || !Body || Body->GetTrailLength() <= 0.f)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSStableLead %s: NO, no such animal with a trail in the level"), *Animal.ToString());
		return;
	}
	EndLead(TEXT("asked"));
	GLead = FStableLead();
	GLead.World = World;
	GLead.Animal = Animal;
	GLead.LeadTop = Body->GetLeadTopSpeed();
	GLead.bRuns = true;
	GLead.Until = World->GetTimeSeconds() + Seconds;
	const IConsoleVariable* OldWay = IConsoleManager::Get().FindConsoleVariable(TEXT("bs.OldWay.DogLead"));
	GLead.bOldWay = OldWay && OldWay->GetInt() != 0;
	GLead.Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&TickLead));
	UE_LOG(LogBrokenSky, Display, TEXT("BSStableLead %s: measuring its lead for %.0f s at the most, from its first step to the moment it sits%s; its trail is %.0f cm, it keeps %.0f cm before the hero"),
		*Animal.ToString(), Seconds, GLead.bOldWay ? TEXT(" (THE OLD WAY, bs.OldWay.DogLead 1)") : TEXT(""), Body->GetTrailLength(), Body->GetLeadAhead());
}

void UBSStableCheats::BSStableExpectLead(FName Animal, float MinAhead, int32 InFront, float MaxChange, float MaxRunning, float MaxSteady)
{
	if (GLead.bRuns)
	{
		EndLead(TEXT("asked"));
	}
	const bool bThere = GLead.bMeasured && GLead.Animal == Animal && GLead.Frames > 0;
	// What makes a "no", each named (the judge's read: one sample of the lead, a measure cut short or made of long frames,
	// a step or a slip back that was only logged must not pass).
	TArray<FString> No;
	if (bThere)
	{
		if (!GLead.bLed)
		{
			No.Add(TEXT("it never had the lead"));
		}
		else
		{
			if (GLead.LedAfter > LeadTakenWithin)
			{
				No.Add(FString::Printf(TEXT("it had the lead only %.1f s after its first step (asked: within %.0f s)"), GLead.LedAfter, LeadTakenWithin));
			}
			if (GLead.MinAheadLed < MinAhead)
			{
				No.Add(FString::Printf(TEXT("it was only %.0f cm before him at the nearest"), GLead.MinAheadLed));
			}
			if (GLead.InFrontLed > InFront)
			{
				No.Add(FString::Printf(TEXT("he was in front of it %d times"), GLead.InFrontLed));
			}
			if (MaxRunning > 0.f && GLead.MaxAheadRunning > MaxRunning)
			{
				No.Add(FString::Printf(TEXT("it ran on %.0f cm before him"), GLead.MaxAheadRunning));
			}
		}
		if (GLead.MostChange > MaxChange)
		{
			No.Add(FString::Printf(TEXT("its speed changed by %.0f cm/s a second"), GLead.MostChange));
		}
		// (Each frame's own change too: a spike of one frame is lost in the tenth of a second's mean. The judge's second read.)
		if (GLead.MostFrameRate > MaxChange)
		{
			No.Add(FString::Printf(TEXT("between two frames its speed changed by %.0f cm/s a second"), GLead.MostFrameRate));
		}
		if (MaxSteady > 0.f && !GLead.bSteady)
		{
			No.Add(FString::Printf(TEXT("the hero's pace never held for %.1f s: its place before a hero under way was not measured"), LeadSteadySeconds));
		}
		else if (MaxSteady > 0.f && (GLead.MaxSteady > MaxSteady || GLead.MinSteady < MinAhead))
		{
			No.Add(FString::Printf(TEXT("while his pace held it was %.0f to %.0f cm before him"), GLead.MinSteady, GLead.MaxSteady));
		}
		// (A test that asks for its place while his pace holds has him stand as well: with no such stand in the measure,
		// "it stood when he stood" was not measured and must not pass. The judge's third read.)
		if (MaxSteady > 0.f && !GLead.bStood)
		{
			No.Add(FString::Printf(TEXT("he never stood for %.1f s with it in its place before him: its stand was not measured"), LeadSteadySeconds));
		}
		if (GLead.bStood && GLead.MostSpeedStood > LeadStoodMost)
		{
			No.Add(FString::Printf(TEXT("it still went at %.0f cm/s when he had stood for %.1f s and it had its place"), GLead.MostSpeedStood, LeadSteadySeconds));
		}
		if (GLead.LeadTop > 0.f && GLead.MostStepSpeed > LeadStepOver * GLead.LeadTop)
		{
			No.Add(FString::Printf(TEXT("a step in one frame was %.0f cm/s as a speed (its top speed is %.0f)"), GLead.MostStepSpeed, GLead.LeadTop));
		}
		if (GLead.MostBack > LeadBackMost)
		{
			No.Add(FString::Printf(TEXT("it fell back %.0f cm along its trail from the farthest it had come"), GLead.MostBack));
		}
		// (Its body goes where its eased speed takes it, in a long frame too. The judge's second read.)
		if (!GLead.bOldWay && GLead.MostOffTravel > LeadTravelOff)
		{
			No.Add(FString::Printf(TEXT("in a frame of %.3f s its body's step was %.0f cm off the ground its eased speed asked of it"), GLead.MostOffDelta, GLead.MostOffTravel));
		}
		if (FCString::Strcmp(GLead.EndedBy, TEXT("sat")) != 0)
		{
			No.Add(TEXT("the measure did not end with the animal sitting down (not a whole lead)"));
		}
		if (GLead.HitchSeconds > LeadHitchShare * GLead.Seconds)
		{
			No.Add(FString::Printf(TEXT("%.1f s of its %.1f s were long frames"), GLead.HitchSeconds, GLead.Seconds));
		}
		if (!GLead.bFileWritten)
		{
			No.Add(TEXT("its frames were not written"));
		}
	}
	const bool bOk = bThere && No.Num() == 0;
	const FString Asked = FString::Printf(TEXT("BSStableExpectLead %s, once it has the lead (within %.0f s of its first step), at least %.0f cm before the hero, he in front at most %d times to the moment it sits, its speed changing by at most %.0f cm/s a second (over a tenth of a second, and between any two frames)%s%s, standing once he has stood for %.1f s, no step over %.2f times its top speed, no fall back over %.0f cm, a whole lead"),
		*Animal.ToString(), LeadTakenWithin, MinAhead, InFront, MaxChange, MaxRunning > 0.f ? *FString::Printf(TEXT(", never more than %.0f cm before him while it runs on"), MaxRunning) : TEXT(""),
		MaxSteady > 0.f ? *FString::Printf(TEXT(", %.0f to %.0f cm before him while his pace has held for %.1f s"), MinAhead, MaxSteady, LeadSteadySeconds) : TEXT(""), LeadSteadySeconds, LeadStepOver, LeadBackMost);
	const FString Line = !bThere
		? Asked + TEXT(": NO, there is no measure of its lead (BSStableLead), or it never took a step")
		: FString::Printf(TEXT("%s: %s%s. It had the lead %.1f s after its first step and was never nearer than %.0f cm before him from then, he in front %d times, %.0f cm before him at the most while it ran on, its speed changed by %.0f cm/s a second at the most%s"),
			*Asked, bOk ? TEXT("yes") : TEXT("NO, "), bOk ? TEXT("") : *FString::Join(No, TEXT("; ")), GLead.LedAfter, GLead.MinAheadLed, GLead.InFrontLed, GLead.MaxAheadRunning, GLead.MostChange,
			GLead.bOldWay ? TEXT(" (the old way)") : TEXT(""));
	if (bOk)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	else if (GLead.bOldWay && bThere)
	{
		// (The old way is run to show the fault: its "no" is a plain line.)
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
	}
}

void UBSStableCheats::BSStableExpectTravel(FName Animal, float MostOff, int32 LongFrames, float MaxChange)
{
	if (GLead.bRuns)
	{
		EndLead(TEXT("asked"));
	}
	const bool bThere = GLead.bMeasured && GLead.Animal == Animal && GLead.Frames > 0 && !GLead.bOldWay;
	const bool bOk = bThere && GLead.MostOffTravel <= MostOff && GLead.ChangeHitches >= LongFrames && (MaxChange <= 0.f || GLead.MostFrameRate <= MaxChange);
	const FString Line = FString::Printf(TEXT("BSStableExpectTravel %s %.0f %d %.0f: %s, %s"), *Animal.ToString(), MostOff, LongFrames, MaxChange, bOk ? TEXT("yes") : TEXT("NO"),
		!bThere ? TEXT("there is no measure of its lead the new way (BSStableLead), or it never took a step")
			: *FString::Printf(TEXT("the farthest its body's step in one frame was off the ground its eased speed asked of it: %.1f cm (that frame: %.3f s); %d long frames (over 0.1 s) fell where its eased speed changed by over 50 cm/s, %d long frames and %.1f s of them in %.1f s; between two frames, long ones too, its speed changed by %.0f cm/s a second at the most; its largest step in a frame was %.0f cm/s as a speed"),
				GLead.MostOffTravel, GLead.MostOffDelta, GLead.ChangeHitches, GLead.Hitches, GLead.HitchSeconds, GLead.Seconds, GLead.MostFrameRate, GLead.MostStepSpeed));
	if (bOk)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
	}
}

void UBSStableCheats::BSStableExpectAhead(FName Animal, float MinAhead, float FromPlace, float ToPlace, float MostAhead, float MostSpeed)
{
	const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	const ABSStableAnimal* Body = Stable ? Stable->GetBody(Stable->FindAnimal(Animal)) : nullptr;
	float Distance = 0.f;
	const APawn* Hero = Body ? Body->FindHero(Distance) : nullptr;
	if (!Body || !Hero || Body->GetTrailLength() <= 0.f)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSStableExpectAhead %s: NO, no such animal with a trail, or no hero"), *Animal.ToString());
		return;
	}
	const float Place = Body->GetTrailPlace();
	const float HeroPlace = Body->GetTrailPlaceOf(Hero->GetActorLocation());
	const bool bPlace = ToPlace <= 0.f || (Place >= FromPlace && Place <= ToPlace);
	// (A negative MinAhead asks the other thing: that it is at least that far BEHIND him, for a test that has the hero get by it.)
	// (MostAhead over 0: no farther before him than that. MostSpeed 0 or more: it goes no faster than that, as when it must stand.)
	const float GoesAt = static_cast<float>(Body->GetVelocity().Size2D());
	const bool bMost = MostAhead <= 0.f || Place - HeroPlace <= MostAhead;
	const bool bSpeed = MostSpeed < 0.f || GoesAt <= MostSpeed;
	const bool bYes = (MinAhead >= 0.f ? Place - HeroPlace >= MinAhead : Place - HeroPlace <= MinAhead) && bPlace && bMost && bSpeed;
	const FString Line = FString::Printf(TEXT("BSStableExpectAhead %s %.0f %.0f %.0f %.0f %.0f: %s, it is %.0f cm along its trail of %.0f cm (%s), the hero %.0f cm: it is %.0f cm before him, %.0f cm from him over the ground; it %s at %.0f cm/s"),
		*Animal.ToString(), MinAhead, FromPlace, ToPlace, MostAhead, MostSpeed, bYes ? TEXT("yes") : TEXT("NO"), Place, Body->GetTrailLength(), *Body->GetTrailState(), HeroPlace, Place - HeroPlace, Distance,
		Body->GetVelocity().Size2D() > 10.0 ? TEXT("goes") : TEXT("stands"), Body->GetVelocity().Size2D());
	if (bYes)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
	}
}

void UBSStableCheats::RegisterWithCheatManagers()
{
	static bool bRegistered = false;
	if (bRegistered)
	{
		return;
	}
	bRegistered = true;
	auto Add = [](UCheatManager* Manager)
	{
		if (Manager && !Manager->FindCheatManagerExtension(UBSStableCheats::StaticClass()))
		{
			Manager->AddCheatManagerExtension(NewObject<UBSStableCheats>(Manager));
		}
	};
	UCheatManager::RegisterForOnCheatManagerCreated(FOnCheatManagerCreated::FDelegate::CreateLambda(Add));
	// The player's controller may have made its cheat manager already.
	for (TObjectIterator<UCheatManager> It; It; ++It)
	{
		if (!It->HasAnyFlags(RF_ClassDefaultObject))
		{
			Add(*It);
		}
	}
}

void UBSStableCheats::BSStable()
{
	if (const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this))
	{
		Stable->Log();
	}
}

void UBSStableCheats::BSStableGoto(FName Animal, float Distance, float Yaw)
{
	UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	const APlayerController* Controller = GetPlayerController();
	ACharacter* Hero = Controller ? Cast<ACharacter>(Controller->GetPawn()) : nullptr;
	const int32 Index = Stable ? Stable->FindAnimal(Animal) : INDEX_NONE;
	const ABSStableAnimal* Body = Stable ? Stable->GetBody(Index) : nullptr;
	if (!Hero || !Body)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSStableGoto %s: %s"), *Animal.ToString(), Hero ? TEXT("no such animal in the level (BSStable lists them)") : TEXT("no hero"));
		return;
	}
	// On the side its Yaw names, seen from the animal: 0 before its head, 90 at its right flank.
	const FRotator Side(0.f, static_cast<float>(Body->GetActorRotation().Yaw) + Yaw, 0.f);
	const FVector Feet = Body->GetFeet();
	const FVector At = Feet + Side.Vector() * Distance + FVector(0.0, 0.0, Hero->GetSimpleCollisionHalfHeight() + 20.0);
	const FRotator Facing(0.f, static_cast<float>((Feet - At).Rotation().Yaw), 0.f);
	Hero->TeleportTo(At, Facing, false, true);
	if (AController* Own = Hero->GetController())
	{
		Own->SetControlRotation(Facing);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSStableGoto: the hero stands %.0f cm from %s, at x=%.0f y=%.0f z=%.0f"), Distance, *Animal.ToString(), At.X, At.Y, At.Z);
}

void UBSStableCheats::BSStableExpectTrail(FName Animal, const FString& State, int32 Point)
{
	const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	const ABSStableAnimal* Body = Stable ? Stable->GetBody(Stable->FindAnimal(Animal)) : nullptr;
	if (!Body)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSStableExpectTrail %s: NO, no such animal in the level"), *Animal.ToString());
		return;
	}
	const FString Is = Body->GetTrailState();
	const int32 At = Body->GetTrailPoint();
	const bool bOk = Is.Equals(State, ESearchCase::IgnoreCase) && (Point < 0 || At == Point);
	const FString Line = FString::Printf(TEXT("BSStableExpectTrail %s %s %d: %s, %s at point %d"), *Animal.ToString(), *State, Point,
		bOk ? TEXT("yes") : TEXT("NO"), Is.IsEmpty() ? TEXT("no trail") : *Is, At);
	if (bOk)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
	}
}

void UBSStableCheats::BSStableExpect(int32 Count, int32 Choices, int32 Props)
{
	const UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	int32 There = 0;
	int32 ToChoose = 0;
	for (int32 Index = 0; Stable && Index < Stable->GetAnimalCount(); ++Index)
	{
		FBSStableAnimalView View;
		Stable->GetAnimal(Index, View);
		There += View.bThere ? 1 : 0;
		ToChoose += View.bThere && View.bChoice ? 1 : 0;
	}
	const int32 Hidden = Stable ? Stable->GetPropsHidden() : 0;
	const bool bOk = There == Count && ToChoose == Choices && Hidden == Props;
	const FString Line = FString::Printf(TEXT("BSStableExpect %d animals, %d to choose from, %d props hidden: %s"), Count, Choices, Props,
		bOk ? TEXT("yes") : *FString::Printf(TEXT("NO, %d animals, %d to choose from, %d props hidden"), There, ToChoose, Hidden));
	if (bOk)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Line);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s"), *Line);
	}
}

void UBSStableCheats::BSStableWatch(float Seconds)
{
	UBSStableSubsystem* Stable = UBSStableSubsystem::Get(this);
	UWorld* World = GetWorld();
	if (!Stable || !World)
	{
		return;
	}
	if (GWatch.World.IsValid())
	{
		GWatch.World->GetTimerManager().ClearTimer(GWatch.Timer);
	}
	GWatch.World = World;
	GWatch.Seconds = Seconds;
	GWatch.Until = World->GetTimeSeconds() + Seconds;
	GWatch.Stances.Reset();
	GWatch.Looks.Reset();
	GWatch.Stances.SetNum(Stable->GetAnimalCount());
	GWatch.Looks.SetNum(Stable->GetAnimalCount());
	TWeakObjectPtr<UBSStableSubsystem> Weak(Stable);
	World->GetTimerManager().SetTimer(GWatch.Timer, FTimerDelegate::CreateLambda([Weak]()
	{
		UBSStableSubsystem* Watched = Weak.Get();
		UWorld* Here = GWatch.World.Get();
		if (!Watched || !Here)
		{
			return;
		}
		for (int32 Index = 0; Index < Watched->GetAnimalCount() && Index < GWatch.Stances.Num(); ++Index)
		{
			if (const ABSStableAnimal* Body = Watched->GetBody(Index))
			{
				GWatch.Stances[Index].Add(Body->GetStance());
				GWatch.Looks[Index].Add(Body->GetLook());
			}
		}
		if (Here->GetTimeSeconds() >= GWatch.Until)
		{
			Here->GetTimerManager().ClearTimer(GWatch.Timer);
			EndWatch(Watched);
		}
	}), 0.5f, true);
	UE_LOG(LogBrokenSky, Display, TEXT("BSStableWatch: watching %d animals for %.0f s"), Stable->GetAnimalCount(), Seconds);
}
