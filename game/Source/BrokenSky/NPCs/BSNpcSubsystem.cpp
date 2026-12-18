#include "BSNpcSubsystem.h"
#include "Net/BSOdycerIsolation.h"
#include "BSAIPlayerSubsystem.h"
#include "BSActionAnimator.h"
#include "BSAIPlayerSettings.h"
#include "BSMountComponent.h"
#include "BSGlideComponent.h"
#include "BSChatSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSGameSettings.h"
#include "BSHeroCharacter.h"
#include "BSItemSubsystem.h"
#include "BSLoadingSubsystem.h"
#include "BSNet.h"
#include "BSNpcCharacter.h"
#include "BSNpcCheats.h"
#include "BSNpcSettings.h"
#include "BSActionAnimator.h"
#include "BSText.h"
#include "BSUIGroupPanel.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Components/InputComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "BSKeyMap.h"

namespace
{
	// The poses a person may be found in (FBSNpcSpec::Pose) and the hero clips that show them (quests-002).
	const FName PoseSitSeat(TEXT("sit_seat"));
	const FName PoseSit(TEXT("sit"));
	const FName PoseLie(TEXT("lie"));
	/** A loop a quest has the body hold for now (FBSNpcPerson::HeldClip; quests-002: the swindler panting). */
	const FName PoseHeld(TEXT("held"));
	const FName ClipPoseSitSeat(TEXT("SitSeat"));
	const FName ClipPoseSitSeatUp(TEXT("SitSeatUp"));
	const FName ClipPoseSit(TEXT("Sit"));
	const FName ClipPoseSitDown(TEXT("SitDown"));
	const FName ClipPoseSitUp(TEXT("SitUp"));
	/** (dreamer-001) A clip over a pose hands back to the pose this long before its end, and the pose blends in over
	 *  NowAndThenPoseBlend: shorter, so that a late frame (up to the difference) still finds the clip playing and never
	 *  its blend out to the body under the slot (the judge's read of 6 Dec). The clip's last second brings the hand down
	 *  to the pose, so the pose takes over from frames that are nearly its own. */
	constexpr double NowAndThenHandBack = 0.5;
	constexpr float NowAndThenPoseBlend = 0.35f;
}

UBSNpcSubsystem* UBSNpcSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSNpcSubsystem>() : nullptr;
}

bool UBSNpcSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UBSNpcSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSNpcSubsystem, STATGROUP_Tickables);
}

void UBSNpcSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	Settings = UBSNpcSettings::Get();
	bLogEvents = Settings->bLogEvents;
	Random.Initialize(16112026 + 7);
	UBSNpcCheats::RegisterWithCheatManagers();
}

void UBSNpcSubsystem::Deinitialize()
{
	People.Reset();
	bRunning = false;
	Super::Deinitialize();
}

void UBSNpcSubsystem::Note(const FString& Text) const
{
	if (bLogEvents)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("People %.2f: %s"), Now, *Text);
	}
}

void UBSNpcSubsystem::ShowError(const FString& Text) const
{
	if (UBSUISubsystem* Interface = UBSUISubsystem::Get(this))
	{
		Interface->ShowError(Text);
	}
	Note(FString::Printf(TEXT("refused: %s"), *Text));
}

bool UBSNpcSubsystem::EnsureData()
{
	if (!Settings)
	{
		Settings = UBSNpcSettings::Get();
	}
	if (!Data.bLoaded)
	{
		FString Error;
		if (Data.Load(Error))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("People: read %s"), *Data.Summary);
		}
		else
		{
			UE_LOG(LogBrokenSky, Error, TEXT("People: %s (run python Tools/Quests/sync_data.py)"), *Error);
		}
	}
	return Data.Npcs.Num() > 0;
}

APlayerController* UBSNpcSubsystem::GetController() const
{
	const UWorld* World = GetWorld();
	return World ? World->GetFirstPlayerController() : nullptr;
}

ACharacter* UBSNpcSubsystem::GetPlayerHero() const
{
	const APlayerController* Controller = GetController();
	return Controller ? IBSHeroPawn::CharacterOf(Controller->GetPawn()) : nullptr;
}

bool UBSNpcSubsystem::IsZoneLevel() const
{
	const UWorld* World = GetWorld();
	if (!World || !Settings)
	{
		return false;
	}
	const FString MapName = World->GetMapName();
	for (const FString& Word : Settings->ZoneMaps)
	{
		if (!Word.IsEmpty() && MapName.Contains(Word))
		{
			return true;
		}
	}
	return false;
}

// ------------------------------------------------------------------------------------------------ bringing the people in

int32 UBSNpcSubsystem::StartPeople(FName Filter)
{
	if (!EnsureData())
	{
		return 0;
	}
	if (IsZoneLevel())
	{
		return StartPeopleFramed(Filter, FVector2D::ZeroVector, FVector2D::ZeroVector, 1.f);
	}
	// Anywhere else: the people asked for are fitted onto the floor, their places drawn together as far as it takes.
	// A negative scale asks StartPeopleFramed to work the fit out from who comes.
	return StartPeopleFramed(Filter, FVector2D::ZeroVector, Settings->TestCentre, -1.f);
}

int32 UBSNpcSubsystem::StartPeopleFramed(FName Filter, const FVector2D& DesignOrigin, const FVector2D& LevelOrigin, float Scale)
{
	if (!EnsureData())
	{
		return 0;
	}
	ClearPeople();

	const FString FilterWord = Filter.ToString().ToLower();
	const bool bEveryone = Filter.IsNone() || FilterWord == TEXT("all") || FilterWord == TEXT("zone");
	static const TCHAR* Races[] = { TEXT("light_elf"), TEXT("human"), TEXT("orc"), TEXT("dark_elf"), TEXT("draconid") };

	for (int32 SpecIndex = 0; SpecIndex < Data.Npcs.Num(); ++SpecIndex)
	{
		const FBSNpcSpec& Spec = Data.Npcs[SpecIndex];
		const FBSNpcPlace* Place = Data.Places.Find(Spec.PlaceId);
		if (!bEveryone && Spec.PlaceId != Filter && Spec.Id != Filter && (!Place || Place->Region != Filter))
		{
			continue;
		}
		const FBSNpcSpot* Spot = Data.Spots.Find(Spec.Id);
		for (int32 Copy = 0; Copy < Spec.Count; ++Copy)
		{
			FBSNpcPerson Person;
			Person.Spec = SpecIndex;
			Person.Copy = Copy;
			// A role anyone fills: a stable rule from the id, the same in every game. The id's checksum chooses the first
			// body's people and sex; the next bodies go on round the five peoples, a woman and a man in turn.
			const uint32 IdSum = FCrc::StrCrc32(*Spec.Id.ToString().ToLower());
			Person.RaceId = Spec.RaceId == TEXT("any") || Spec.RaceId.IsNone() ? FName(Races[(IdSum + Copy) % UE_ARRAY_COUNT(Races)]) : Spec.RaceId;
			Person.bFemale = Spec.Sex == TEXT("female") || (Spec.Sex != TEXT("male") && ((IdSum >> 8) + Copy) % 2 == 0);

			Person.DesignPos = Spec.DesignPos;
			Person.SpotYaw = 0.f;
			bool bHasYaw = false;
			// (A test's before, -BSAIBefore: a role that rides a patrol now stands as the design's one point put it.)
			const bool bAsBefore = FBSAIBefore::Is() && Spec.PatrolBetween.Num() > 0;
			if (bAsBefore)
			{
				if (Copy > 0)
				{
					Person.DesignPos = Spec.DesignPos + FVector2D((Copy % 2) * 170.0, (Copy / 2) * 320.0);
				}
				bHasYaw = true;
			}
			else if (Copy == 0 && Spot)
			{
				Person.DesignPos = Spot->Pos;
				Person.SpotYaw = Spot->Yaw;
				bHasYaw = Spot->bHasYaw;
				Person.bHasHeight = Spot->bHasHeight;
				Person.Height = Spot->Height;
			}
			else if (Copy > 0 && Data.SpotsAlso.Contains(Spec.Id) && Data.SpotsAlso[Spec.Id].IsValidIndex(Copy - 1))
			{
				// The layout placed this further body too.
				const FBSNpcSpot& Also = Data.SpotsAlso[Spec.Id][Copy - 1];
				Person.DesignPos = Also.Pos;
				Person.SpotYaw = Also.Yaw;
				bHasYaw = Also.bHasYaw;
				Person.bHasHeight = Also.bHasHeight;
				Person.Height = Also.Height;
			}
			else if (Copy > 0)
			{
				// The design's other places first; past those, in pairs beside the first.
				Person.DesignPos = Spec.AlsoAt.IsValidIndex(Copy - 1) ? Spec.AlsoAt[Copy - 1]
					: Spec.DesignPos + FVector2D((Copy % 2) * 170.0, (Copy / 2) * 320.0);
			}
			if (!bHasYaw)
			{
				// No facing in the data: towards the middle of their place, or south if they stand on it.
				const FVector2D To = Place ? Place->Pos - Person.DesignPos : FVector2D::ZeroVector;
				Person.SpotYaw = To.SizeSquared() > FMath::Square(60.0) ? static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(To.Y, To.X))) : 90.f;
			}
			Person.Pose = Spec.Pose;
			Person.PoseShown = NAME_None;
			Person.bHasBarks = false;
			Person.bHasCries = false;
			if (const TArray<FBSNpcLine>* Own = Data.LinesByNpc.Find(Spec.Id))
			{
				for (const FBSNpcLine& Line : *Own)
				{
					Person.bHasBarks |= Line.Kind == EBSNpcLineKind::Bark;
					Person.bHasCries |= Line.Kind == EBSNpcLineKind::Cry;
				}
			}
			People.Add(MoveTemp(Person));
		}
	}
	if (People.Num() == 0)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("People: nobody matches '%s' (all, a region such as dawnglade, a place such as pl_the_yard, or a person's id)"), *Filter.ToString());
		return 0;
	}

	// The fit.
	FrameDesignOrigin = DesignOrigin;
	FrameLevelOrigin = LevelOrigin;
	FrameScale = Scale;
	if (Scale <= 0.f)
	{
		FBox2D Bounds(ForceInit);
		for (const FBSNpcPerson& Person : People)
		{
			Bounds += Person.DesignPos;
		}
		const FVector2D Half = Bounds.GetExtent();
		FrameDesignOrigin = Bounds.GetCenter();
		FrameScale = FMath::Min(1.f, Settings->TestHalfExtent / FMath::Max(static_cast<float>(FMath::Max(Half.X, Half.Y)), 1.f));
	}
	for (FBSNpcPerson& Person : People)
	{
		const FVector2D At = FrameLevelOrigin + (Person.DesignPos - FrameDesignOrigin) * FrameScale;
		Person.Pos = FVector(At.X, At.Y, 0.0);
	}

	// Nobody stands inside anybody: the later one steps aside.
	int32 Moved = 0;
	const double Spacing = Settings->MinSpacing;
	for (int32 Pass = 0; Pass < 6 && Spacing > 0.0; ++Pass)
	{
		bool bAny = false;
		for (int32 A = 0; A < People.Num(); ++A)
		{
			for (int32 B = A + 1; B < People.Num(); ++B)
			{
				FVector2D Apart(People[B].Pos.X - People[A].Pos.X, People[B].Pos.Y - People[A].Pos.Y);
				const double Distance = Apart.Size();
				if (Distance >= Spacing)
				{
					continue;
				}
				// Standing on the very same point: aside along the line they face across.
				const FVector2D Direction = Distance > 1.0 ? Apart / Distance
					: FVector2D(FMath::Cos(FMath::DegreesToRadians(People[A].SpotYaw + 90.f)), FMath::Sin(FMath::DegreesToRadians(People[A].SpotYaw + 90.f)));
				const FVector2D Step = Direction * (Spacing - Distance + 1.0);
				People[B].Pos.X += Step.X;
				People[B].Pos.Y += Step.Y;
				bAny = true;
				if (Pass == 0)
				{
					++Moved;
				}
			}
		}
		if (!bAny)
		{
			break;
		}
	}
	for (FBSNpcPerson& Person : People)
	{
		Person.StartPos = FVector2D(Person.Pos.X, Person.Pos.Y);
	}

	bRunning = true;
	bPatrolRoadsAsked = false;
	++FrameSerial;
	StartedFilter = Filter;
	const UWorld* World = GetWorld();
	Now = World ? World->GetTimeSeconds() : 0.0;
	NextLook = 0.0;
	NextTalk = Now + Random.FRandRange(18.f, 40.f);
	WorldStates.Reset();
	for (const FName& State : Settings->StartStates)
	{
		WorldStates.Add(State);
	}
	static const FName HeroArrives(TEXT("hero_arrives"));
	WorldStates.Add(HeroArrives);
	HeroArrivesUntil = Now + Settings->HeroArrivesSeconds;

	UE_LOG(LogBrokenSky, Display, TEXT("People: %d bodies of '%s' are in %s; the design's point x=%.0f y=%.0f is at x=%.0f y=%.0f here, distances times %.3f; %d stepped aside to keep %.0f cm apart; a body within %.0f m of the player"),
		People.Num(), bEveryone ? TEXT("all") : *Filter.ToString(), IsZoneLevel() ? TEXT("the zone, at their own places") : TEXT("a test level, fitted onto its floor"),
		FrameDesignOrigin.X, FrameDesignOrigin.Y, FrameLevelOrigin.X, FrameLevelOrigin.Y, FrameScale, Moved, Settings->MinSpacing, Settings->BodyRadius / 100.f);
	return People.Num();
}

void UBSNpcSubsystem::ClearPeople()
{
	if (TalkPerson != INDEX_NONE)
	{
		EndTalk(false);
	}
	StopSequence();
	for (FBSNpcPerson& Person : People)
	{
		ReleaseBody(Person);
	}
	People.Reset();
	UsedLines.Reset();
	Walk.Person = INDEX_NONE;
	StartedFilter = NAME_None;
	++FrameSerial;
	bRunning = false;
}

int32 UBSNpcSubsystem::GetBodyCount() const
{
	int32 Count = 0;
	for (const FBSNpcPerson& Person : People)
	{
		Count += Person.Body.IsValid() ? 1 : 0;
	}
	return Count;
}

// ------------------------------------------------------------------------------------------------ bodies

bool UBSNpcSubsystem::FindGround(const FBSNpcPerson& Person, FVector& OutGround) const
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	TArray<FHitResult> Hits;
	FCollisionQueryParams Params(TEXT("BSNpcGround"), false);
	const FCollisionObjectQueryParams Statics(ECC_WorldStatic);
	World->LineTraceMultiByObjectType(Hits, FVector(Person.Pos.X, Person.Pos.Y, 100000.0), FVector(Person.Pos.X, Person.Pos.Y, -100000.0), Statics, Params);
	if (Hits.Num() == 0)
	{
		return false;
	}
	// From the top down.
	Hits.Sort([](const FHitResult& A, const FHitResult& B) { return A.ImpactPoint.Z > B.ImpactPoint.Z; });

	// The layout named the floor's height: the surface nearest to it.
	if (Person.bHasHeight)
	{
		int32 Best = 0;
		for (int32 Index = 1; Index < Hits.Num(); ++Index)
		{
			if (FMath::Abs(Hits[Index].ImpactPoint.Z - Person.Height) < FMath::Abs(Hits[Best].ImpactPoint.Z - Person.Height))
			{
				Best = Index;
			}
		}
		OutGround = Hits[Best].ImpactPoint;
		return true;
	}

	// Else the top surface, unless there is free standing room under it within a roof's height: a person stands
	// under an awning or an eave, not on it, and never inside a wall or far below the world.
	const float HalfHeight = 92.f;
	const float Radius = 30.f;
	const float RoofHeight = 650.f;
	const float StandRoom = FMath::Max(Settings->Headroom, 2.f * HalfHeight);
	int32 Chosen = 0;
	for (int32 Index = 1; Index < Hits.Num(); ++Index)
	{
		const FHitResult& Lower = Hits[Index];
		const double Drop = Hits[Chosen].ImpactPoint.Z - Lower.ImpactPoint.Z;
		if (Drop > RoofHeight)
		{
			break;
		}
		if (Drop < StandRoom || Lower.ImpactNormal.Z < 0.6)
		{
			continue;
		}
		const FVector Middle = Lower.ImpactPoint + FVector(0.0, 0.0, HalfHeight + 8.0);
		if (!World->OverlapAnyTestByObjectType(Middle, FQuat::Identity, Statics, FCollisionShape::MakeCapsule(Radius, HalfHeight), Params))
		{
			Chosen = Index;
		}
	}
	OutGround = Hits[Chosen].ImpactPoint;
	return true;
}

bool UBSNpcSubsystem::SpawnBody(int32 PersonIndex)
{
	UWorld* World = GetWorld();
	FBSNpcPerson& Person = People[PersonIndex];
	if (!World || Person.bNoGround)
	{
		return false;
	}
	const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
	if (!Person.bGrounded)
	{
		FVector Ground;
		if (!FindGround(Person, Ground))
		{
			Person.bNoGround = true;
			UE_LOG(LogBrokenSky, Warning, TEXT("People: no ground under %s (%s) at x=%.0f y=%.0f on this level: no body"), *Spec.Name, *Spec.Id.ToString(), Person.Pos.X, Person.Pos.Y);
			return false;
		}
		Person.Pos.Z = Ground.Z;
		Person.bGrounded = true;
	}

	const float HalfHeight = ABSNpcCharacter::StaticClass()->GetDefaultObject<ABSNpcCharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const FTransform Where(FRotator(0.f, Person.SpotYaw, 0.f), Person.Pos + FVector(0.0, 0.0, HalfHeight + 1.0));
	ABSNpcCharacter* Body = World->SpawnActorDeferred<ABSNpcCharacter>(ABSNpcCharacter::StaticClass(), Where, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Body)
	{
		return false;
	}
	Body->InitNpc(Spec, PersonIndex, Person.RaceId, Person.bFemale);
	Body->TurnSmoothing = Settings->TurnRate;
	// A body of their own, if the hero lane made one; a role with several bodies may have one for its women and one for its men.
	if (const FBSNpcBody* Own = Data.FindBody(Spec.Id, Person.bFemale, Person.RaceId))
	{
		Body->SetOwnBody(Own->Mesh, Own->Scale);
	}
	Body->FinishSpawning(Where);
	// Whoever teaches gliding carries a folded wing: her back is free for it (the glide's own call, MOVE.md).
	if (Spec.Services.ContainsByPredicate([](const FString& Service) { return Service.Contains(TEXT("gliding")); }))
	{
		if (UBSGlideComponent* Glide = Body->GetGlideComponent())
		{
			Glide->SetGliderCarried(true);
		}
	}
	if (MarkerQuery.IsBound())
	{
		Body->SetMarker(MarkerQuery.Execute(Spec.Id));
	}
	DressPose(Body, Spec);
	Person.Body = Body;
	Person.bFacingPlayer = false;
	Person.PoseShown = NAME_None;
	Person.PoseCheckAt = 0.0;
	ShowPose(Person, true);
	++BodiesSpawned;

	// When they next speak unasked. A line written for the world's state right now (the gate's call to a hero who
	// has just arrived) comes at once.
	bool bUrgent = false;
	if (const TArray<FBSNpcLine>* Own = Data.LinesByNpc.Find(Spec.Id))
	{
		const TArray<FName>* Used = UsedLines.Find(Spec.Id.ToString() + TEXT("|bark|None"));
		for (const FBSNpcLine& Line : *Own)
		{
			bUrgent |= Line.Kind == EBSNpcLineKind::Bark && !Line.When.IsNone() && WorldStates.Contains(Line.When) && !(Used && Used->Contains(Line.Id));
		}
	}
	Person.NextBark = Now + (bUrgent ? 2.0 : Random.FRandRange(Settings->FirstBarkSeconds.X, Settings->FirstBarkSeconds.Y));
	Person.NextCry = Now + Random.FRandRange(Settings->FirstBarkSeconds.X, Settings->FirstBarkSeconds.Y);
	Person.NextNowAndThen = Now + Random.FRandRange(Spec.NowAndThenSeconds.X, Spec.NowAndThenSeconds.Y);
	Person.NowAndThenBack = -1.0;
	Person.NowAndThenByLine = 0;
	Person.NowAndThenByClock = 0;
	return true;
}

bool UBSNpcSubsystem::AreBodiesComing() const
{
	return !bBodiesAsked || (BodiesAsked.IsValid() && !BodiesAsked->HasLoadCompleted());
}

bool UBSNpcSubsystem::AskForBodies()
{
	// (Online, task online-003.) The editor's program stops the game for a moment at each first body of a kind it makes,
	// until the mesh is ready. A client joined to a server moves its own hero at most 0.125 s a frame (the engine's
	// MaxMoveDeltaTime), so each such stop during play moved him that much less than his clock: the two-heroes test's
	// rides ended metres short, among trees, and his glide met a wall that was not there (runs h81w to h84w,
	// 6 Dec 2026). So every body the people of this level wear, the body of each one's race and sex and their own
	// where they have one (a person's body is given the first in its BeginPlay, and their own takes its place: both
	// are loaded), is asked for once when they first stand, in the background, and held while this world lasts, so
	// that a body made again later does not wait again. A body made before its mesh has come (those near him at once)
	// still waits for it, as before; one that cannot be loaded is loaded, or not, when its body is made, as before.
	// (-BSNoBodyAsk: none asked for, as before; a test's measure of what the ask holds, with nothing else changed.)
	if (FParse::Param(FCommandLine::Get(), TEXT("BSNoBodyAsk")))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("People: this client asks for no bodies in the background (-BSNoBodyAsk); each loads when its body is made"));
		return true;
	}
	const UBSGameSettings* Game = UBSGameSettings::Get();
	TArray<FSoftObjectPath> Paths;
	for (const FBSNpcPerson& Person : People)
	{
		const FBSHeroBody* Body = Game ? Game->FindPersonBody(Person.RaceId, Person.bFemale) : nullptr;
		if (Body && Body->Mesh.IsValid())
		{
			Paths.AddUnique(Body->Mesh);
		}
		if (Data.Npcs.IsValidIndex(Person.Spec))
		{
			const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
			const FBSNpcBody* Own = Data.FindBody(Spec.Id, Person.bFemale, Person.RaceId);
			if (Own && Own->Mesh.IsValid())
			{
				Paths.AddUnique(Own->Mesh);
			}
			if (Spec.Skin.IsValid())
			{
				Paths.AddUnique(Spec.Skin);
			}
			for (const FBSNpcProp& Prop : Spec.Props)
			{
				if (Prop.Mesh.IsValid())
				{
					Paths.AddUnique(Prop.Mesh);
				}
			}
			if (Spec.Aura.IsValid())
			{
				Paths.AddUnique(Spec.Aura);
			}
		}
	}
	if (Paths.Num() == 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("People: this client has no bodies of its people to ask for"));
		return true;
	}
	const double AskedAt = FPlatformTime::Seconds();
	// (When they have come: how many, in how long, and how much they hold, read from the paths themselves.)
	BodiesAsked = UAssetManager::GetStreamableManager().RequestAsyncLoad(Paths, FStreamableDelegate::CreateWeakLambda(this, [Paths, AskedAt]()
	{
		int32 Came = 0;
		uint64 Bytes = 0;
		for (const FSoftObjectPath& Path : Paths)
		{
			if (UObject* Mesh = Path.ResolveObject())
			{
				++Came;
				Bytes += Mesh->GetResourceSizeBytes(EResourceSizeMode::EstimatedTotal);
			}
		}
		UE_LOG(LogBrokenSky, Display, TEXT("People: %d of the %d bodies this client asked for came in %.1f s; held while this world lasts, %.0f MB by the engine's estimate"),
			Came, Paths.Num(), FPlatformTime::Seconds() - AskedAt, static_cast<double>(Bytes) / (1024.0 * 1024.0));
	}));
	if (!BodiesAsked.IsValid())
	{
		// (Three tries at most; then each body loads when it is made, as before.)
		if (++BodiesTries >= 3)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("People: this client's ask for the %d bodies its people wear was not taken, %d times: each loads when its body is made"), Paths.Num(), BodiesTries);
			return true;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("People: this client's ask for the %d bodies its people wear was not taken; it asks again in 5 s (try %d of 3)"), Paths.Num(), BodiesTries);
		return false;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("People: this client asks for the %d bodies its people wear, in the background"), Paths.Num());
	return true;
}

void UBSNpcSubsystem::DressPose(ABSNpcCharacter* Body, const FBSNpcSpec& Spec) const
{
	// (dreamer-001) A person who lies for good: the clip at once, the things beside him and the effect over him, all made
	// with the body and gone with it. Everything is in the body's space from its feet.
	if (!Body || (Spec.PoseClip.IsNone() && Spec.Props.Num() == 0 && Spec.Aura.IsNull() && Spec.Skin.IsNull()))
	{
		return;
	}
	// Their clothes made over (the dreamer's rags): only on the body of their own the material is made for.
	if (!Spec.Skin.IsNull() && Body->GetMesh())
	{
		UMaterialInterface* Skin = Body->WearsOwnBody() ? TSoftObjectPtr<UMaterialInterface>(Spec.Skin).LoadSynchronous() : nullptr;
		if (Skin)
		{
			Body->GetMesh()->SetMaterial(0, Skin);
		}
		else
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("People: %s's skin %s is %s"), *Spec.Id.ToString(), *Spec.Skin.ToString(),
				Body->WearsOwnBody() ? TEXT("not there") : TEXT("for a body of their own, which they do not wear"));
		}
	}
	const float HalfHeight = Body->GetCapsuleComponent() ? Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 92.f;
	USceneComponent* Root = Body->GetRootComponent();
	if (!Spec.PoseClip.IsNone())
	{
		IBSActionAnimator* Anim = Body->GetMesh() ? Cast<IBSActionAnimator>(Body->GetMesh()->GetAnimInstance()) : nullptr;
		const float Seconds = Anim ? Anim->PlayAction(Spec.PoseClip, 1.f, 0.f, 0.3f, 0) : 0.f;
		if (Seconds <= 0.f)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("People: %s has no clip %s to lie in"), *Spec.Id.ToString(), *Spec.PoseClip.ToString());
		}
	}
	int32 Laid = 0;
	for (const FBSNpcProp& Prop : Spec.Props)
	{
		UStaticMesh* Mesh = TSoftObjectPtr<UStaticMesh>(Prop.Mesh).LoadSynchronous();
		if (!Mesh || !Root)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("People: %s's thing %s is not there"), *Spec.Id.ToString(), *Prop.Mesh.ToString());
			continue;
		}
		UStaticMeshComponent* Thing = NewObject<UStaticMeshComponent>(Body, *FString::Printf(TEXT("Prop%d"), Laid));
		Thing->SetStaticMesh(Mesh);
		Thing->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Thing->SetCanEverAffectNavigation(false);
		Thing->SetupAttachment(Root);
		Thing->SetRelativeLocation(Prop.At - FVector(0.0, 0.0, HalfHeight));
		Thing->SetRelativeRotation(Prop.Turn);
		Thing->SetRelativeScale3D(Prop.Scale);
		Thing->RegisterComponent();
		++Laid;
	}
	// (an effect is only seen: a dedicated server, which draws nothing, plays none)
	if (!Spec.Aura.IsNull() && Root && !IsRunningDedicatedServer())
	{
		UNiagaraSystem* System = TSoftObjectPtr<UNiagaraSystem>(Spec.Aura).LoadSynchronous();
		UNiagaraComponent* Effect = System ? UNiagaraFunctionLibrary::SpawnSystemAttached(System, Root, NAME_None, Spec.AuraAt - FVector(0.0, 0.0, HalfHeight),
			FRotator::ZeroRotator, EAttachLocation::KeepRelativeOffset, false) : nullptr;
		if (Effect)
		{
			Effect->SetVariableFloat(FName(TEXT("User.Alpha")), 1.f);
			Effect->SetVariableFloat(FName(TEXT("User.Strength")), 1.f);
		}
		else
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("People: %s's effect %s is not there"), *Spec.Id.ToString(), *Spec.Aura.ToString());
		}
	}
}

bool UBSNpcSubsystem::PlayNowAndThenAt(int32 PersonIndex, ENowAndThenWhy Why)
{
	if (!People.IsValidIndex(PersonIndex) || !Data.Npcs.IsValidIndex(People[PersonIndex].Spec))
	{
		return false;
	}
	FBSNpcPerson& Person = People[PersonIndex];
	const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
	// Never while he is talked to, and never over itself (his line, his clock and a test all come here; the judge's read
	// of 6 Dec): his clock is left as it is, so it comes round again as soon as he may.
	if (Spec.NowAndThen.IsNone() || Spec.PoseClip.IsNone() || PersonIndex == TalkPerson || Person.NowAndThenBack >= 0.0)
	{
		return false;
	}
	// The next one counts from this one's start; one that cannot play (no body, no clip) leaves his clock as it was, or,
	// when his clock had come round, tries again a few seconds on (the judge's read of 6 Dec).
	ABSNpcCharacter* Body = Person.Body.Get();
	IBSActionAnimator* Anim = Body && Body->GetMesh() ? Cast<IBSActionAnimator>(Body->GetMesh()->GetAnimInstance()) : nullptr;
	const float Seconds = Anim ? Anim->PlayAction(Spec.NowAndThen, 1.f, 0.25f, 0.3f, 1) : 0.f;
	if (Seconds <= 0.f)
	{
		if (Anim)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("People: %s has no clip %s to play now and then"), *Spec.Id.ToString(), *Spec.NowAndThen.ToString());
		}
		Person.NextNowAndThen = FMath::Max(Person.NextNowAndThen, Now + 5.0);
		return false;
	}
	Person.NextNowAndThen = Now + Random.FRandRange(Spec.NowAndThenSeconds.X, Spec.NowAndThenSeconds.Y);
	// The pose is played again (UpdateFacing) NowAndThenHandBack before the clip's end, while the clip still brings the
	// hand down to it, and blends in over less than that: a frame that comes late still finds the clip playing, and its
	// own blend out (to the man standing under the slot) never begins.
	Person.NowAndThenBack = Now + FMath::Max(static_cast<double>(Seconds) - NowAndThenHandBack, 0.1);
	Person.NowAndThenByLine += Why == ENowAndThenWhy::Line ? 1 : 0;
	Person.NowAndThenByClock += Why == ENowAndThenWhy::Clock ? 1 : 0;
	if (bLogEvents)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("People %.2f: %s plays %s (%s), %.2f s; the next in %.0f s"), Now, *Spec.Name,
			*Spec.NowAndThen.ToString(), Why == ENowAndThenWhy::Line ? TEXT("with his line") : Why == ENowAndThenWhy::Clock ? TEXT("its time") : TEXT("asked"),
			Seconds, Person.NextNowAndThen - Now);
	}
	return true;
}

void UBSNpcSubsystem::AfterLine(int32 PersonIndex, const FBSNpcLine& Line)
{
	if (People.IsValidIndex(PersonIndex) && Data.Npcs.IsValidIndex(People[PersonIndex].Spec)
		&& !Line.Id.IsNone() && Line.Id == Data.Npcs[People[PersonIndex].Spec].NowAndThenLine)
	{
		PlayNowAndThenAt(PersonIndex, ENowAndThenWhy::Line);
	}
}

void UBSNpcSubsystem::ReleaseBody(FBSNpcPerson& Person)
{
	if (ABSNpcCharacter* Body = Person.Body.Get())
	{
		Body->Destroy();
		++BodiesRemoved;
	}
	Person.Body = nullptr;
	Person.bFacingPlayer = false;
}

void UBSNpcSubsystem::UpdateBodies(const FVector& Eye)
{
	const double Near = Settings->BodyRadius;
	const double Far = Near * FMath::Max(Settings->BodyRadiusSlack, 1.f);
	int32 Budget = FMath::Max(Settings->SpawnsPerLook, 1);
	for (int32 Index = 0; Index < People.Num(); ++Index)
	{
		FBSNpcPerson& Person = People[Index];
		const double Distance = FVector::Dist2D(Person.Pos, Eye);
		Person.PlayerDistance = static_cast<float>(Distance);
		if (!Person.Body.IsValid())
		{
			if (Distance <= Near && Budget > 0 && !Person.bNoGround)
			{
				--Budget;
				SpawnBody(Index);
			}
		}
		else if (Distance > Far && Index != TalkPerson)
		{
			ReleaseBody(Person);   // out of sight: back to a point
		}
	}
}

FVector UBSNpcSubsystem::PersonLocation(const FBSNpcPerson& Person) const
{
	if (const ABSNpcCharacter* Body = Person.Body.Get())
	{
		return Body->GetActorLocation();
	}
	return Person.Pos + FVector(0.0, 0.0, 92.0);
}

bool UBSNpcSubsystem::InEarshot(const FBSNpcPerson& Person) const
{
	return bHasPlayer && Person.Body.IsValid() && Person.PlayerDistance <= Settings->EarshotRadius;
}

// ------------------------------------------------------------------------------------------------ what others read

int32 UBSNpcSubsystem::FindPerson(FName NpcId, const FVector* Near) const
{
	int32 Best = INDEX_NONE;
	double BestDistance = TNumericLimits<double>::Max();
	for (int32 Index = 0; Index < People.Num(); ++Index)
	{
		const FBSNpcPerson& Person = People[Index];
		if (Data.Npcs[Person.Spec].Id != NpcId)
		{
			continue;
		}
		// Of a role with several bodies: one with a body first, then the nearest.
		const double Distance = (Near ? FVector::DistSquared2D(Person.Pos, *Near) : static_cast<double>(Person.Copy)) + (Person.Body.IsValid() ? 0.0 : 1.e12);
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = Index;
		}
	}
	return Best;
}

int32 UBSNpcSubsystem::FindPersonByWord(const FString& Word) const
{
	const FString Wanted = Word.TrimStartAndEnd();
	if (Wanted.IsEmpty() || Wanted.Equals(TEXT("nearest"), ESearchCase::IgnoreCase))
	{
		int32 Best = INDEX_NONE;
		for (int32 Index = 0; Index < People.Num(); ++Index)
		{
			if (Best == INDEX_NONE || People[Index].PlayerDistance < People[Best].PlayerDistance)
			{
				Best = Index;
			}
		}
		return Best;
	}
	const FName AsId(*Wanted.ToLower());
	int32 Found = FindPerson(AsId, bHasPlayer ? &PlayerPos : nullptr);
	if (Found == INDEX_NONE)
	{
		// "maera" for npc_maera, or the start of a name.
		Found = FindPerson(FName(*(FString(TEXT("npc_")) + Wanted.ToLower())), bHasPlayer ? &PlayerPos : nullptr);
	}
	for (int32 Index = 0; Found == INDEX_NONE && Index < People.Num(); ++Index)
	{
		if (Data.Npcs[People[Index].Spec].Name.StartsWith(Wanted, ESearchCase::IgnoreCase))
		{
			Found = Index;
		}
	}
	return Found;
}

bool UBSNpcSubsystem::GetNpcSpec(FName NpcId, FBSNpcSpec& OutSpec) const
{
	const_cast<UBSNpcSubsystem*>(this)->EnsureData();
	if (const FBSNpcSpec* Spec = Data.FindNpc(NpcId))
	{
		OutSpec = *Spec;
		return true;
	}
	return false;
}

ABSNpcCharacter* UBSNpcSubsystem::FindNpc(FName NpcId) const
{
	const int32 Index = FindPerson(NpcId, bHasPlayer ? &PlayerPos : nullptr);
	return People.IsValidIndex(Index) ? People[Index].Body.Get() : nullptr;
}

bool UBSNpcSubsystem::GetNpcLocation(FName NpcId, FVector& OutLocation) const
{
	const int32 Index = FindPerson(NpcId, bHasPlayer ? &PlayerPos : nullptr);
	if (!People.IsValidIndex(Index))
	{
		return false;
	}
	OutLocation = PersonLocation(People[Index]);
	return true;
}

bool UBSNpcSubsystem::GetFlatDistanceTo(FName NpcId, const FVector& Origin, double& OutDistance) const
{
	bool bFound = false;
	OutDistance = TNumericLimits<double>::Max();
	for (const FBSNpcPerson& Person : People)
	{
		if (!Data.Npcs.IsValidIndex(Person.Spec) || Data.Npcs[Person.Spec].Id != NpcId)
		{
			continue;
		}
		const ABSNpcCharacter* Body = Person.Body.Get();
		OutDistance = FMath::Min(OutDistance, FVector::Dist2D(Body ? Body->GetActorLocation() : Person.Pos, Origin));
		if (!Body && Person.bPatrols && GetWorld() && GetWorld()->GetNetMode() == NM_DedicatedServer)
		{
			OutDistance = FMath::Min(OutDistance, FlatDistanceToPatrol(Person, Origin));
		}
		bFound = true;
	}
	return bFound;
}

FVector2D UBSNpcSubsystem::DesignToLevel(const FVector2D& DesignPoint) const
{
	const float Scale = FrameScale > 0.f ? FrameScale : 1.f;
	return FrameLevelOrigin + (DesignPoint - FrameDesignOrigin) * Scale;
}

bool UBSNpcSubsystem::FindGroundAt(const FVector2D& LevelPoint, FVector& OutGround, const float* FloorHeight) const
{
	FBSNpcPerson Probe;
	Probe.Pos = FVector(LevelPoint.X, LevelPoint.Y, 0.0);
	Probe.bHasHeight = FloorHeight != nullptr;
	Probe.Height = FloorHeight ? *FloorHeight : 0.f;
	return Settings && FindGround(Probe, OutGround);
}

bool UBSNpcSubsystem::GetSpot(FName Id, FVector2D& OutDesignPoint, float& OutYaw, bool& bOutHasHeight, float& OutHeight) const
{
	const_cast<UBSNpcSubsystem*>(this)->EnsureData();
	if (const FBSNpcSpot* Spot = Data.Spots.Find(Id))
	{
		OutDesignPoint = Spot->Pos;
		OutYaw = Spot->Yaw;
		bOutHasHeight = Spot->bHasHeight;
		OutHeight = Spot->Height;
		return true;
	}
	return false;
}

bool UBSNpcSubsystem::GetPlaceLocation(FName PlaceId, FVector& OutLocation, FString& OutName) const
{
	const_cast<UBSNpcSubsystem*>(this)->EnsureData();
	const FBSNpcPlace* Place = Data.Places.Find(PlaceId);
	if (!Place)
	{
		return false;
	}
	// The same fit as the people's: the place itself on the zone, drawn onto the floor of a test level.
	const float Scale = FrameScale > 0.f ? FrameScale : 1.f;
	const FVector2D At = FrameLevelOrigin + (Place->Pos - FrameDesignOrigin) * Scale;
	OutLocation = FVector(At.X, At.Y, 0.0);
	OutName = Place->Name;
	return true;
}

void UBSNpcSubsystem::GetPeoplePoints(TArray<FBSNpcPoint>& OutPoints) const
{
	OutPoints.Reset(People.Num());
	for (const FBSNpcPerson& Person : People)
	{
		const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
		FBSNpcPoint Point;
		Point.Id = Spec.Id;
		Point.Name = Spec.Name;
		Point.Title = Spec.Title;
		Point.Location = Person.Pos;
		Point.Body = Person.Body.Get();
		Point.Marker = Point.Body ? Point.Body->GetMarker() : (MarkerQuery.IsBound() ? MarkerQuery.Execute(Spec.Id) : NAME_None);
		OutPoints.Add(MoveTemp(Point));
	}
}

void UBSNpcSubsystem::GetPeopleNear(FVector Origin, float Radius, TArray<ABSNpcCharacter*>& OutPeople) const
{
	OutPeople.Reset();
	for (const FBSNpcPerson& Person : People)
	{
		ABSNpcCharacter* Body = Person.Body.Get();
		if (Body && FVector::DistSquared(Body->GetActorLocation(), Origin) <= FMath::Square(static_cast<double>(Radius)))
		{
			OutPeople.Add(Body);
		}
	}
	OutPeople.Sort([Origin](const ABSNpcCharacter& A, const ABSNpcCharacter& B) { return FVector::DistSquared(A.GetActorLocation(), Origin) < FVector::DistSquared(B.GetActorLocation(), Origin); });
}

void UBSNpcSubsystem::RefreshMarkers()
{
	for (const FBSNpcPerson& Person : People)
	{
		if (ABSNpcCharacter* Body = Person.Body.Get())
		{
			Body->SetMarker(MarkerQuery.IsBound() ? MarkerQuery.Execute(Body->GetNpcId()) : NAME_None);
		}
	}
}

// ------------------------------------------------------------------------------------------------ speaking

void UBSNpcSubsystem::SetPlayerGreetName(const FString& Name, const FVector& Around, float Radius)
{
	PlayerGreetName = Name;
	PlayerGreetAround = Around;
	PlayerGreetRadius = Radius;
	Note(FString::Printf(TEXT("within %.0f m of x=%.0f y=%.0f the player is greeted as '%s'"), Radius / 100.f, Around.X, Around.Y, Name.IsEmpty() ? TEXT("(no title)") : *Name));
}

bool UBSNpcSubsystem::FillText(const FString& Raw, FString& Out) const
{
	Out = Raw;
	if (!Out.Contains(TEXT("{")))
	{
		return true;
	}
	// A line with a placeholder is looked up whole, in the player's language, before it is filled.
	Out = FBSText::Tr(Raw);
	const ACharacter* Hero = GetPlayerHero();
	const FString PlayerName = Hero && !Cast<IBSHeroPawn>(Hero)->GetIdentity().Name.IsEmpty() ? Cast<IBSHeroPawn>(Hero)->GetIdentity().Name : FBSText::Tr(BSLOC("friend"));
	Out = Out.Replace(TEXT("{player}"), *PlayerName);
	// A placeholder nobody here can fill: the line is not for a person of the world.
	return !Out.Contains(TEXT("{"));
}

bool UBSNpcSubsystem::LineFits(const FBSNpcLine& Line, EBSNpcLineKind Kind, FName Trigger) const
{
	if (Line.Kind != Kind || Line.Trigger != Trigger)
	{
		return false;
	}
	return Line.When.IsNone() || WorldStates.Contains(Line.When);
}

const FBSNpcLine* UBSNpcSubsystem::PickLine(const FBSNpcPerson& Person, EBSNpcLineKind Kind, FName Trigger)
{
	const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];

	// Their own lines first; then their role's; then their people's.
	TArray<const FBSNpcLine*> Fitting;
	FString Source;
	auto Gather = [&](const TArray<FBSNpcLine>* Lines, const FString& Key)
	{
		if (!Lines || Fitting.Num() > 0)
		{
			return;
		}
		for (const FBSNpcLine& Line : *Lines)
		{
			FString Filled;
			if (LineFits(Line, Kind, Trigger) && FillText(Line.Text, Filled))
			{
				Fitting.Add(&Line);
			}
		}
		if (Fitting.Num() > 0)
		{
			Source = Key;
		}
	};
	Gather(Data.LinesByNpc.Find(Spec.Id), Spec.Id.ToString());
	for (const FName& RoleWord : Spec.RoleWords)
	{
		Gather(Data.LinesByRole.Find(RoleWord), RoleWord.ToString());
	}
	Gather(Data.LinesByRace.Find(Person.RaceId), Person.RaceId.ToString());
	if (Fitting.Num() == 0)
	{
		return nullptr;
	}

	// None comes again before the rest were used; a line written for the world's state right now goes first.
	TArray<FName>& Used = UsedLines.FindOrAdd(FString::Printf(TEXT("%s|%s|%s"), *Source, FBSNpcData::KindWord(Kind), *Trigger.ToString()));
	TArray<const FBSNpcLine*> Fresh;
	TArray<const FBSNpcLine*> FreshForNow;
	for (const FBSNpcLine* Line : Fitting)
	{
		if (!Used.Contains(Line->Id))
		{
			Fresh.Add(Line);
			if (!Line->When.IsNone())
			{
				FreshForNow.Add(Line);
			}
		}
	}
	const FBSNpcLine* Chosen = nullptr;
	if (FreshForNow.Num() > 0)
	{
		Chosen = FreshForNow[Random.RandRange(0, FreshForNow.Num() - 1)];
	}
	else if (Fresh.Num() > 0)
	{
		Chosen = Fresh[Random.RandRange(0, Fresh.Num() - 1)];
	}
	else
	{
		// The deck is through: start again, not with the line said last.
		const FName Last = Used.Num() > 0 ? Used.Last() : NAME_None;
		Used.Reset();
		TArray<const FBSNpcLine*> NotLast;
		for (const FBSNpcLine* Line : Fitting)
		{
			if (Line->Id != Last)
			{
				NotLast.Add(Line);
			}
		}
		const TArray<const FBSNpcLine*>& Pool = NotLast.Num() > 0 ? NotLast : Fitting;
		Chosen = Pool[Random.RandRange(0, Pool.Num() - 1)];
	}
	Used.Add(Chosen->Id);
	return Chosen;
}

bool UBSNpcSubsystem::SayAs(int32 PersonIndex, const FString& Text, EBSNpcLineKind Kind)
{
	if (!People.IsValidIndex(PersonIndex))
	{
		return false;
	}
	FBSNpcPerson& Person = People[PersonIndex];
	const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
	FString Words;
	if (!FillText(Text, Words) || Words.IsEmpty())
	{
		return false;
	}
	FBSHeroIdentity Speaker;
	Speaker.Name = Spec.Name;
	Speaker.RaceId = Person.RaceId;
	Speaker.bFemale = Person.bFemale;
	Speaker.Level = 0;
	const FVector Where = PersonLocation(Person);
	UBSChatSubsystem* Chat = UBSChatSubsystem::Get(this);
	const bool bHeard = Chat && Chat->PostFrom(Speaker, EBSChatChannel::Say, Words, &Where);
	if (bHeard)
	{
		++LinesSpoken;
	}
	else
	{
		++LinesUnheard;
	}
	const FString Record = FString::Printf(TEXT("%s (%s%s): %s"), *Spec.Name, FBSNpcData::KindWord(Kind), bHeard ? TEXT("") : TEXT(", out of earshot"), *Words);
	LastLines.Add(Record);
	if (LastLines.Num() > 8)
	{
		LastLines.RemoveAt(0);
	}
	Note(Record);
	if (bHeard)
	{
		OnNpcSpoke.Broadcast(Spec.Id, Person.Body.Get(), Words, Kind);
	}
	return bHeard;
}

bool UBSNpcSubsystem::Say(FName NpcId, const FString& Text, EBSNpcLineKind Kind)
{
	return SayAs(FindPerson(NpcId, bHasPlayer ? &PlayerPos : nullptr), Text, Kind);
}

bool UBSNpcSubsystem::SayLine(FName NpcId, EBSNpcLineKind Kind, FName Trigger)
{
	const int32 Index = FindPerson(NpcId, bHasPlayer ? &PlayerPos : nullptr);
	if (!People.IsValidIndex(Index))
	{
		return false;
	}
	const FBSNpcLine* Line = PickLine(People[Index], Kind, Trigger);
	if (!Line || !SayAs(Index, Line->Text, Kind))
	{
		return false;
	}
	AfterLine(Index, *Line);
	return true;
}

bool UBSNpcSubsystem::React(FName Trigger)
{
	// The nearest person in earshot who has something to say about it.
	TArray<int32> Order;
	for (int32 Index = 0; Index < People.Num(); ++Index)
	{
		if (InEarshot(People[Index]))
		{
			Order.Add(Index);
		}
	}
	Order.Sort([this](int32 A, int32 B) { return People[A].PlayerDistance < People[B].PlayerDistance; });
	for (const int32 Index : Order)
	{
		if (const FBSNpcLine* Line = PickLine(People[Index], EBSNpcLineKind::React, Trigger))
		{
			return SayAs(Index, Line->Text, EBSNpcLineKind::React);
		}
	}
	Note(FString::Printf(TEXT("react %s: nobody in earshot has a line for it"), *Trigger.ToString()));
	return false;
}

bool UBSNpcSubsystem::StartSequence(const FBSNpcTalk& Talk, bool bScene)
{
	StopSequence();
	// Every voice must be here and near enough to hear.
	for (const FBSNpcTalkLine& Line : Talk.Lines)
	{
		const int32 Index = FindPerson(Line.Speaker, bHasPlayer ? &PlayerPos : nullptr);
		if (!People.IsValidIndex(Index) || !InEarshot(People[Index]))
		{
			Note(FString::Printf(TEXT("%s: %s is not in earshot"), *Talk.Id.ToString(), *Line.Speaker.ToString()));
			return false;
		}
	}
	Sequence.Id = Talk.Id;
	Sequence.bScene = bScene;
	Sequence.Lines = Talk.Lines;
	Sequence.Next = 0;
	Sequence.NextTime = Now + 0.4;
	Note(FString::Printf(TEXT("%s %s begins: %d lines"), bScene ? TEXT("scene") : TEXT("talk"), *Talk.Id.ToString(), Talk.Lines.Num()));
	return true;
}

bool UBSNpcSubsystem::SayInParts(FName NpcId, const FString& Text, EBSNpcLineKind Kind)
{
	const int32 Index = FindPerson(NpcId, bHasPlayer ? &PlayerPos : nullptr);
	if (!People.IsValidIndex(Index) || !InEarshot(People[Index]) || Text.Len() <= Settings->BubblePartChars)
	{
		return Say(NpcId, Text, Kind);
	}
	FBSNpcTalk Talk;
	Talk.Id = FName(*(FString(TEXT("say_")) + NpcId.ToString()));
	// A told piece that is being told (Old Jhaveth's tale) is not broken into: these words wait, and whoever asked for
	// them asks again (false: not said).
	if (Sequence.Lines.Num() > 0 && Sequence.bScene)
	{
		Note(FString::Printf(TEXT("%s: %s is being told, the words wait"), *Talk.Id.ToString(), *Sequence.Id.ToString()));
		return false;
	}
	FString Part;
	// The words are looked up whole before they are cut into parts (a part is no text the translation knows).
	FString Rest = FBSText::Tr(Text);
	while (!Rest.IsEmpty())
	{
		// The next sentence: up to and with its full stop, question mark or exclamation mark.
		int32 Cut = INDEX_NONE;
		for (int32 At = 0; At + 1 < Rest.Len() && Cut == INDEX_NONE; ++At)
		{
			if ((Rest[At] == TEXT('.') || Rest[At] == TEXT('?') || Rest[At] == TEXT('!')) && Rest[At + 1] == TEXT(' '))
			{
				Cut = At + 1;
			}
		}
		// A sentence longer than a part (or words with no full stop) is cut at the last space inside the limit.
		if ((Cut == INDEX_NONE ? Rest.Len() : Cut) > Settings->BubblePartChars)
		{
			int32 Space = INDEX_NONE;
			for (int32 At = FMath::Min(Settings->BubblePartChars, Rest.Len() - 1); At > 0 && Space == INDEX_NONE; --At)
			{
				if (Rest[At] == TEXT(' '))
				{
					Space = At;
				}
			}
			Cut = Space != INDEX_NONE ? Space : FMath::Min(Settings->BubblePartChars, Rest.Len());
		}
		const FString Sentence = Cut == INDEX_NONE ? Rest : Rest.Left(Cut);
		Rest = Cut == INDEX_NONE ? FString() : Rest.Mid(Cut).TrimStart();
		if (!Part.IsEmpty() && Part.Len() + 1 + Sentence.Len() > Settings->BubblePartChars)
		{
			FBSNpcTalkLine Line;
			Line.Speaker = NpcId;
			Line.Text = Part;
			Talk.Lines.Add(Line);
			Part.Reset();
		}
		Part = Part.IsEmpty() ? Sentence : Part + TEXT(" ") + Sentence;
	}
	if (!Part.IsEmpty())
	{
		FBSNpcTalkLine Line;
		Line.Speaker = NpcId;
		Line.Text = Part;
		Talk.Lines.Add(Line);
	}
	// His own words still being said (Oswin's for the paddock when the lap begins): the new ones follow them.
	if (Sequence.Lines.Num() > 0 && Sequence.Id == Talk.Id && Sequence.Next < Sequence.Lines.Num())
	{
		Sequence.Lines.Append(Talk.Lines);
		Note(FString::Printf(TEXT("%s: %d more lines follow the %d still to say"), *Talk.Id.ToString(), Talk.Lines.Num(), Sequence.Lines.Num() - Talk.Lines.Num() - Sequence.Next));
		return true;
	}
	return StartSequence(Talk, false);
}

bool UBSNpcSubsystem::PlayTalk(FName TalkId)
{
	if (!bRunning)
	{
		return false;
	}
	TArray<int32> Fitting;
	for (int32 Index = 0; Index < Data.Talks.Num(); ++Index)
	{
		const FBSNpcTalk& Talk = Data.Talks[Index];
		if (!TalkId.IsNone())
		{
			if (Talk.Id == TalkId)
			{
				Fitting.Add(Index);
			}
			continue;
		}
		if ((!Talk.When.IsNone() && !WorldStates.Contains(Talk.When)) || Now - Talk.LastPlayed < Settings->TalkAgainSeconds)
		{
			continue;
		}
		bool bAllHere = true;
		for (const FBSNpcTalkLine& Line : Talk.Lines)
		{
			const int32 Speaker = FindPerson(Line.Speaker, bHasPlayer ? &PlayerPos : nullptr);
			bAllHere &= People.IsValidIndex(Speaker) && InEarshot(People[Speaker]) && Speaker != TalkPerson;
		}
		if (bAllHere)
		{
			Fitting.Add(Index);
		}
	}
	if (Fitting.Num() == 0)
	{
		return false;
	}
	FBSNpcTalk& Talk = Data.Talks[Fitting[Random.RandRange(0, Fitting.Num() - 1)]];
	if (!StartSequence(Talk, false))
	{
		return false;
	}
	Talk.LastPlayed = Now;
	return true;
}

bool UBSNpcSubsystem::PlayScene(FName SceneId)
{
	const FBSNpcTalk* Scene = bRunning ? Data.Scenes.Find(SceneId) : nullptr;
	return Scene && StartSequence(*Scene, true);
}

void UBSNpcSubsystem::StopSequence()
{
	if (Sequence.Lines.Num() == 0)
	{
		return;
	}
	const FName Id = Sequence.Id;
	const bool bScene = Sequence.bScene;
	const bool bCompleted = Sequence.Next >= Sequence.Lines.Num();
	Sequence = FSequence();
	Note(FString::Printf(TEXT("%s %s %s"), bScene ? TEXT("scene") : TEXT("talk"), *Id.ToString(), bCompleted ? TEXT("is over") : TEXT("is broken off")));
	if (bScene)
	{
		OnSceneFinished.Broadcast(Id, bCompleted);
	}
}

bool UBSNpcSubsystem::HoldSequence(bool bHold)
{
	if (Sequence.Lines.Num() == 0)
	{
		return false;
	}
	if (Sequence.bHeld != bHold)
	{
		Sequence.bHeld = bHold;
		if (bHold)
		{
			Sequence.HeldLeft = FMath::Max(Sequence.NextTime - Now, 0.0);
		}
		else
		{
			// A breath before the teller goes on, and never less than the line had left.
			Sequence.NextTime = Now + FMath::Max(Sequence.HeldLeft, static_cast<double>(Settings->SequenceResumeSeconds));
		}
		Note(FString::Printf(TEXT("%s %s %s at line %d of %d"), Sequence.bScene ? TEXT("scene") : TEXT("talk"), *Sequence.Id.ToString(), bHold ? TEXT("waits") : TEXT("goes on"),
			Sequence.Next, Sequence.Lines.Num()));
	}
	return true;
}

void UBSNpcSubsystem::UpdateSequence()
{
	if (Sequence.Lines.Num() == 0)
	{
		return;
	}
	if (Sequence.bHeld)
	{
		// A piece that waits is not kept for one who left: out of its teller's earshot it is broken off.
		// (Held during its last line, the teller is that line's: the piece ends in the usual way once it goes on.)
		const int32 Line = FMath::Min(Sequence.Next, Sequence.Lines.Num() - 1);
		const int32 Teller = FindPerson(Sequence.Lines[Line].Speaker, bHasPlayer ? &PlayerPos : nullptr);
		if (!People.IsValidIndex(Teller) || !InEarshot(People[Teller]))
		{
			StopSequence();
		}
		return;
	}
	if (Now < Sequence.NextTime)
	{
		return;
	}
	if (Sequence.Next >= Sequence.Lines.Num())
	{
		StopSequence();
		return;
	}
	const FBSNpcTalkLine& Line = Sequence.Lines[Sequence.Next];
	const int32 Speaker = FindPerson(Line.Speaker, bHasPlayer ? &PlayerPos : nullptr);
	if (!People.IsValidIndex(Speaker) || !InEarshot(People[Speaker]))
	{
		StopSequence();   // the player walked out of earshot
		return;
	}
	const float Gap = Settings->LineGapBase + Settings->LineGapPerCharacter * Line.Text.Len();

	// The two voices of a talk turn to each other while it lasts, if they stand near enough for that to make sense.
	if (!Sequence.bScene)
	{
		for (const FBSNpcTalkLine& Other : Sequence.Lines)
		{
			const int32 Listener = Other.Speaker != Line.Speaker ? FindPerson(Other.Speaker, bHasPlayer ? &PlayerPos : nullptr) : INDEX_NONE;
			if (People.IsValidIndex(Listener) && FVector::Dist2D(People[Listener].Pos, People[Speaker].Pos) <= 1500.0)
			{
				People[Speaker].FacePoint = PersonLocation(People[Listener]);
				People[Speaker].FacePointUntil = Now + Gap + 1.5;
				People[Listener].FacePoint = PersonLocation(People[Speaker]);
				People[Listener].FacePointUntil = Now + Gap + 1.5;
				break;
			}
		}
	}
	SayAs(Speaker, Line.Text, Sequence.bScene ? EBSNpcLineKind::Scene : EBSNpcLineKind::Talk);
	++Sequence.Next;
	Sequence.NextTime = Now + Gap;
}

void UBSNpcSubsystem::UpdateSpeech(ACharacter* Hero)
{
	static const FName HeroArrives(TEXT("hero_arrives"));
	if (Now > HeroArrivesUntil && WorldStates.Contains(HeroArrives))
	{
		WorldStates.Remove(HeroArrives);
	}
	if (!Hero)
	{
		return;
	}

	// Nobody speaks unasked behind the loading screen (22 Nov 2026, the first minutes played in one piece: the gate's
	// call to a hero who has just arrived was spoken six seconds before the screen lifted, and its bubble was gone a
	// second after it). Whoever is due speaks a moment after the world shows.
	if (UBSLoadingSubsystem::IsCovering(this))
	{
		const double After = Now + Settings->AfterLoadingSeconds;
		for (FBSNpcPerson& Person : People)
		{
			Person.NextBark = FMath::Max(Person.NextBark, After);
			Person.NextCry = FMath::Max(Person.NextCry, After);
		}
		NextTalk = FMath::Max(NextTalk, After);
		if (!bSpeechHeld)
		{
			bSpeechHeld = true;
			UE_LOG(LogBrokenSky, Display, TEXT("People %.2f: the loading screen is up: nobody calls out until %.1f s after it lifts"), Now, Settings->AfterLoadingSeconds);
		}
		return;
	}
	if (bSpeechHeld)
	{
		bSpeechHeld = false;
		UE_LOG(LogBrokenSky, Display, TEXT("People %.2f: the loading screen lifts: the people speak again"), Now);
	}

	// Barks and cries: each person in earshot by their own clock.
	for (int32 Index = 0; Index < People.Num(); ++Index)
	{
		FBSNpcPerson& Person = People[Index];
		if (!Person.Body.IsValid() || Index == TalkPerson || !(Person.bHasBarks || Person.bHasCries))
		{
			continue;
		}
		if (Person.bHasBarks && !Person.bNoBarks && Now >= Person.NextBark)
		{
			Person.NextBark = Now + Random.FRandRange(Settings->BarkSeconds.X, Settings->BarkSeconds.Y);
			if (InEarshot(Person))
			{
				if (const FBSNpcLine* Line = PickLine(Person, EBSNpcLineKind::Bark, NAME_None))
				{
					if (SayAs(Index, Line->Text, EBSNpcLineKind::Bark))
					{
						AfterLine(Index, *Line);
					}
				}
			}
		}
		if (Person.bHasCries && Now >= Person.NextCry)
		{
			Person.NextCry = Now + Random.FRandRange(Settings->CrySeconds.X, Settings->CrySeconds.Y);
			if (InEarshot(Person))
			{
				if (const FBSNpcLine* Line = PickLine(Person, EBSNpcLineKind::Cry, NAME_None))
				{
					SayAs(Index, Line->Text, EBSNpcLineKind::Cry);
				}
			}
		}
	}

	// Two people talk to each other now and then.
	if (Now >= NextTalk && Sequence.Lines.Num() == 0)
	{
		const bool bStarted = PlayTalk(NAME_None);
		NextTalk = Now + (bStarted ? Random.FRandRange(Settings->TalkGapSeconds.X, Settings->TalkGapSeconds.Y) : 10.0);
	}
	UpdateSequence();
}

void UBSNpcSubsystem::SetWorldState(FName State, bool bOn)
{
	if (bOn)
	{
		WorldStates.Add(State);
	}
	else
	{
		WorldStates.Remove(State);
	}
	Note(FString::Printf(TEXT("the world's state %s is %s"), *State.ToString(), bOn ? TEXT("on") : TEXT("off")));
	// Its opposite: the beacon lit is not dark, the lamb home is not missing.
	const FName* Opposite = Settings ? Settings->OppositeStates.Find(State) : nullptr;
	if (Opposite && !Opposite->IsNone() && *Opposite != State && WorldStates.Contains(*Opposite) == bOn)
	{
		SetWorldState(*Opposite, !bOn);
	}
}

const TMap<FName, FName>& UBSNpcSubsystem::GetOppositeStates() const
{
	static const TMap<FName, FName> None;
	return Settings ? Settings->OppositeStates : None;
}

// ------------------------------------------------------------------------------------------------ talking with the player

FName UBSNpcSubsystem::GetTalkNpcId() const
{
	return People.IsValidIndex(TalkPerson) ? Data.Npcs[People[TalkPerson].Spec].Id : NAME_None;
}

ABSNpcCharacter* UBSNpcSubsystem::GetTalkNpc() const
{
	return People.IsValidIndex(TalkPerson) ? People[TalkPerson].Body.Get() : nullptr;
}

bool UBSNpcSubsystem::TalkTo(ABSNpcCharacter* Npc)
{
	const ACharacter* Hero = GetPlayerHero();
	if (!Npc || !Hero || !People.IsValidIndex(Npc->GetPersonIndex()) || People[Npc->GetPersonIndex()].Body.Get() != Npc)
	{
		return false;
	}
	const int32 Index = Npc->GetPersonIndex();
	FBSNpcPerson& Person = People[Index];
	const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
	if (Person.bNoTalk)
	{
		// (quests-002) The swindler who paid the hero off and went back to his cups: he will not look up, and says so.
		Note(FString::Printf(TEXT("%s will not be talked to"), *Spec.Name));
		SayLine(Spec.Id, EBSNpcLineKind::React, FName(TEXT("no_talk")));
		return false;
	}

	if (const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		const UBSCombatComponent* Player = Combat->GetPlayerCombat();
		if (Player && Player->IsDead())
		{
			ShowError(BSLOC("You are dead"));
			return false;
		}
	}
	const double Distance = FVector::Dist2D(Hero->GetActorLocation(), Npc->GetActorLocation());
	if (Distance > Settings->TalkRange)
	{
		ShowError(BSLOC("You are too far away"));
		Note(FString::Printf(TEXT("%s is %.0f cm away, the reach is %.0f"), *Spec.Name, Distance, Settings->TalkRange));
		return false;
	}

	if (TalkPerson != INDEX_NONE && TalkPerson != Index)
	{
		EndTalk(false);
	}
	const bool bAgain = TalkPerson == Index;
	TalkPerson = Index;
	if (!bAgain)
	{
		TalkStarted = Now;
		++Exchanges;
	}
	Person.bFacingPlayer = true;
	if (UBSUISubsystem* Interface = UBSUISubsystem::Get(this))
	{
		Interface->SetTarget(Npc);
	}
	Note(FString::Printf(TEXT("the player talks to %s (%s), %.0f cm away"), *Spec.Name, *Spec.Id.ToString(), Distance));

	// What they open with: a quest's words if the quests have any for the player, else a greeting; a trainer of
	// another class says so. Asked again at once, they do not greet twice.
	FString Opening;
	if (OpeningLine.IsBound() && OpeningLine.Execute(Spec.Id, Opening) && !Opening.IsEmpty())
	{
		SayAs(Index, Opening, EBSNpcLineKind::Quest);
	}
	else if (Now - Person.LastGreeted >= Settings->GreetAgainSeconds)
	{
		const FBSNpcLine* Line = nullptr;
		EBSNpcLineKind Kind = EBSNpcLineKind::Greeting;
		if (!Spec.Teaches.IsNone() && !Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId.IsNone() && Cast<IBSHeroPawn>(Hero)->GetIdentity().ClassId != Spec.Teaches)
		{
			Kind = EBSNpcLineKind::TrainerOtherClass;
			Line = PickLine(Person, Kind, NAME_None);
		}
		else if (!Spec.Teaches.IsNone())
		{
			// His own trainer, with nothing to teach him now and a lesson waiting for a later level, says so
			// (lines.json trainer_nothing_new; task items-001). With everything learned he greets him as anyone does.
			const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
			TArray<FBSTrainerOffer> Offers;
			if (Items && Items->GetTrainerOffers(Spec.Id, Offers) == EBSItemResult::Done
				&& !Offers.ContainsByPredicate([](const FBSTrainerOffer& Offer) { return Offer.State == EBSTrainState::CanLearn; })
				&& Offers.ContainsByPredicate([](const FBSTrainerOffer& Offer) { return Offer.State == EBSTrainState::LevelTooLow; }))
			{
				Kind = EBSNpcLineKind::TrainerNothingNew;
				Line = PickLine(Person, Kind, NAME_None);
			}
		}
		if (!Line)
		{
			Kind = EBSNpcLineKind::Greeting;
			Line = PickLine(Person, Kind, NAME_None);
		}
		if (Line)
		{
			// In the square after the flight home: by his title first ("Saelis the Windborne! ...").
			const bool bTitled = Kind == EBSNpcLineKind::Greeting && !PlayerGreetName.IsEmpty() && FVector::DistSquared2D(Person.Pos, PlayerGreetAround) <= FMath::Square(PlayerGreetRadius);
			// The line goes in looked up whole; a {player} in it is filled by SayAs.
			SayAs(Index, bTitled ? FBSText::Fmt(*Settings->TitledGreetFormat, { FBSArg::Plain(TEXT("player"), PlayerGreetName), { TEXT("line"), Line->Text } }) : Line->Text, Kind);
		}
	}
	Person.LastGreeted = Now;
	OnTalkStarted.Broadcast(Spec.Id, Npc);
	return true;
}

bool UBSNpcSubsystem::TalkToNearest()
{
	ABSNpcCharacter* Best = PickTalkPerson();
	if (!Best)
	{
		Note(TEXT("the talk key: nobody in reach"));
		return false;
	}
	return TalkTo(Best);
}

ABSNpcCharacter* UBSNpcSubsystem::PickTalkPerson() const
{
	int32 Wanted = 0;
	double Score = 0.0;
	bool bTarget = false;
	return PickTalkPersonRated(Wanted, Score, bTarget);
}

double UBSNpcSubsystem::ReachScore(const FVector& From, const FVector& Forward, const FVector& At, int32 Wanted)
{
	// One number for "which of the things in reach does he mean": how far it is, made larger the more he would have
	// to turn to face it. Straight ahead it is the distance; at his side five times it; behind him nine times. So the
	// person he stands before keeps the key while a book lies beside them, and turning to the book gives it the key.
	// What a quest wants counts as nearer (an open step's person or thing as less than half as far, somebody with a
	// quest to offer as seven tenths): at the inn's door, where four people and a chair stand within a metre of each
	// other and facing cannot tell them apart, the one the tracker asks for has the key. It does not beat what he
	// plainly faces: with the book straight ahead and Yrvane at his side, the book has it.
	const FVector To = At - From;
	const double Distance = FMath::Max(To.Size2D(), 50.0);
	const double Facing = FVector::DotProduct(To.GetSafeNormal2D(), Forward.GetSafeNormal2D());
	return Distance * (1.0 + 4.0 * (1.0 - Facing)) * (Wanted >= 2 ? 0.45 : Wanted == 1 ? 0.7 : 1.0);
}

ABSNpcCharacter* UBSNpcSubsystem::PickTalkPersonRated(int32& OutWanted, double& OutScore, bool& bOutTarget) const
{
	OutWanted = 0;
	OutScore = 0.0;
	bOutTarget = false;
	const ACharacter* Hero = GetPlayerHero();
	if (!Hero || !bRunning)
	{
		return nullptr;
	}
	// First the person in the target frame, if in reach (one left in the frame at the other end of the village does not
	// keep the key). Then one a quest of the log wants, before a nearer neighbour: at the inn's door four people stand in
	// reach, and until 30 Nov 2026 the key and its prompt went to Nell Oakes while the tracker asked for Hobrek. One asked
	// for by an accepted quest comes before one who only has a quest to offer. Among equals: the nearest, and one the
	// hero faces counts as a little nearer.
	const UBSUISubsystem* Interface = UBSUISubsystem::Get(this);
	const AActor* Aimed = Interface ? Interface->GetTarget() : nullptr;
	ABSNpcCharacter* Best = nullptr;
	double BestScore = TNumericLimits<double>::Max();
	int32 BestWanted = 0;
	const FVector Forward = Hero->GetActorForwardVector();
	for (const FBSNpcPerson& Person : People)
	{
		ABSNpcCharacter* Body = Person.Body.Get();
		if (!Body || Person.bNoTalk)
		{
			continue;
		}
		const FVector To = Body->GetActorLocation() - Hero->GetActorLocation();
		const double Distance = To.Size2D();
		if (Distance > Settings->TalkRange)
		{
			continue;
		}
		const int32 Wanted = WantedQuery.IsBound() ? WantedQuery.Execute(Data.Npcs[Person.Spec].Id) : 0;
		const double Score = ReachScore(Hero->GetActorLocation(), Forward, Body->GetActorLocation(), Wanted);
		if (Body == Aimed)
		{
			OutWanted = Wanted;
			OutScore = Score;
			bOutTarget = true;
			return Body;
		}
		if (Score < BestScore)
		{
			BestScore = Score;
			Best = Body;
			BestWanted = Wanted;
		}
	}
	OutWanted = BestWanted;
	OutScore = BestScore;
	return Best;
}

bool UBSNpcSubsystem::GetTalkChoiceRated(FName& OutId, FString& OutName, FVector& OutLocation, int32& OutWanted, double& OutScore, bool& bOutTarget) const
{
	const ABSNpcCharacter* Choice = PickTalkPersonRated(OutWanted, OutScore, bOutTarget);
	if (!Choice)
	{
		return false;
	}
	OutId = Choice->GetNpcId();
	OutName = Choice->GetNpcName();
	OutLocation = Choice->GetActorLocation();
	return true;
}

bool UBSNpcSubsystem::GetTalkChoice(FName& OutId, FString& OutName) const
{
	const ABSNpcCharacter* Choice = PickTalkPerson();
	for (const FBSNpcPerson& Person : People)
	{
		if (Choice && Person.Body.Get() == Choice)
		{
			OutId = Data.Npcs[Person.Spec].Id;
			OutName = Data.Npcs[Person.Spec].Name;
			return true;
		}
	}
	return false;
}

void UBSNpcSubsystem::EndTalk(bool bSayFarewell)
{
	if (!People.IsValidIndex(TalkPerson))
	{
		TalkPerson = INDEX_NONE;
		return;
	}
	const int32 Index = TalkPerson;
	const FBSNpcSpec& Spec = Data.Npcs[People[Index].Spec];
	TalkPerson = INDEX_NONE;
	Note(FString::Printf(TEXT("the exchange with %s ends after %.1f s"), *Spec.Name, Now - TalkStarted));
	const ACharacter* Hero = GetPlayerHero();
	const bool bHears = Hero && People[Index].Body.IsValid()
		&& FVector::Dist2D(Hero->GetActorLocation(), People[Index].Body->GetActorLocation()) <= Settings->EarshotRadius;
	if (bSayFarewell && bHears && Now - TalkStarted >= Settings->FarewellAfterSeconds)
	{
		if (const FBSNpcLine* Line = PickLine(People[Index], EBSNpcLineKind::Farewell, NAME_None))
		{
			SayAs(Index, Line->Text, EBSNpcLineKind::Farewell);
		}
	}
	OnTalkEnded.Broadcast(Spec.Id);
}

void UBSNpcSubsystem::UpdateTalk(ACharacter* Hero)
{
	if (TalkPerson == INDEX_NONE)
	{
		return;
	}
	const ABSNpcCharacter* Body = People.IsValidIndex(TalkPerson) ? People[TalkPerson].Body.Get() : nullptr;
	if (!Hero || !Body)
	{
		EndTalk(false);
		return;
	}
	if (FVector::Dist2D(Hero->GetActorLocation(), Body->GetActorLocation()) > Settings->TalkLeaveRange)
	{
		EndTalk(true);   // walked away: they call a goodbye after him
	}
}

ABSNpcCharacter* UBSNpcSubsystem::FindNpcAtScreen(float X, float Y) const
{
	const APlayerController* Controller = GetController();
	if (!Controller || !Controller->PlayerCameraManager)
	{
		return nullptr;
	}
	const FVector Eye = Controller->PlayerCameraManager->GetCameraLocation();
	const FVector Right = Controller->PlayerCameraManager->GetCameraRotation().RotateVector(FVector::RightVector);
	const float Slack = Settings->ClickSlackPixels;
	ABSNpcCharacter* Best = nullptr;
	double BestDistance = TNumericLimits<double>::Max();
	for (const FBSNpcPerson& Person : People)
	{
		ABSNpcCharacter* Body = Person.Body.Get();
		if (!Body)
		{
			continue;
		}
		const UCapsuleComponent* Capsule = Body->GetCapsuleComponent();
		const double HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
		const FVector Middle = Body->GetActorLocation();
		FVector2D Feet;
		FVector2D Head;
		FVector2D Side;
		// The body as a box on the screen, from the feet to a little over the head.
		if (!Controller->ProjectWorldLocationToScreen(Middle - FVector(0.0, 0.0, HalfHeight), Feet)
			|| !Controller->ProjectWorldLocationToScreen(Middle + FVector(0.0, 0.0, HalfHeight + 12.0), Head)
			|| !Controller->ProjectWorldLocationToScreen(Middle + Right * Capsule->GetScaledCapsuleRadius(), Side))
		{
			continue;
		}
		FVector2D Centre;
		Controller->ProjectWorldLocationToScreen(Middle, Centre);
		const double HalfWidth = FMath::Abs(Side.X - Centre.X) + Slack;
		if (X < FMath::Min(Feet.X, Head.X) - HalfWidth || X > FMath::Max(Feet.X, Head.X) + HalfWidth || Y < Head.Y - Slack || Y > Feet.Y + Slack)
		{
			continue;
		}
		const double Distance = FVector::DistSquared(Middle, Eye);
		if (Distance < BestDistance)
		{
			BestDistance = Distance;
			Best = Body;
		}
	}
	return Best;
}

bool UBSNpcSubsystem::InteractAtScreen(float X, float Y)
{
	ABSNpcCharacter* Npc = FindNpcAtScreen(X, Y);
	if (!Npc)
	{
		Note(FString::Printf(TEXT("right click at %.0f %.0f: nobody there"), X, Y));
		return false;
	}
	Note(FString::Printf(TEXT("right click at %.0f %.0f: %s"), X, Y, *Npc->GetNpcName()));
	return TalkTo(Npc);
}

bool UBSNpcSubsystem::SelectAtScreen(float X, float Y)
{
	ABSNpcCharacter* Npc = FindNpcAtScreen(X, Y);
	if (!Npc)
	{
		return false;
	}
	// A creature in front of the person keeps the click: combat's own trace has taken it already.
	if (const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		const UBSCombatComponent* Player = Combat->GetPlayerCombat();
		const UBSCombatComponent* Aimed = Player ? Player->GetTarget() : nullptr;
		const APlayerController* Controller = GetController();
		FVector2D At;
		if (Aimed && Controller && Controller->PlayerCameraManager && Controller->ProjectWorldLocationToScreen(Aimed->GetUnitLocation(), At)
			&& FVector2D::DistSquared(At, FVector2D(X, Y)) < FMath::Square(48.0)
			&& FVector::DistSquared(Aimed->GetUnitLocation(), Controller->PlayerCameraManager->GetCameraLocation()) < FVector::DistSquared(Npc->GetActorLocation(), Controller->PlayerCameraManager->GetCameraLocation()))
		{
			return false;
		}
	}
	if (UBSUISubsystem* Interface = UBSUISubsystem::Get(this))
	{
		Interface->SetTarget(Npc);
	}
	Note(FString::Printf(TEXT("left click at %.0f %.0f: %s is the target"), X, Y, *Npc->GetNpcName()));
	return true;
}

// ------------------------------------------------------------------------------------------------ keys and clicks

void UBSNpcSubsystem::HookInput(APlayerController* Controller)
{
	HookedController = Controller;
	// Keys of our own on top of the controller's, taking nothing away from it or from combat.
	// Talk is the player's own key (UBSKeyMap, F until he changes it); Escape and the mouse's clicks stay fixed.
	PlayerInput = NewObject<UEnhancedInputComponent>(Controller, TEXT("BSNpcInput"));
	PlayerInput->bBlockInput = false;
	UBSKeyMap::Bind(this, PlayerInput, EBSKey::Interact, ETriggerEvent::Started, this, &UBSNpcSubsystem::OnTalkKey);
	PlayerInput->BindKey(EKeys::Escape, IE_Pressed, this, &UBSNpcSubsystem::OnEscapeKey).bConsumeInput = false;
	PlayerInput->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &UBSNpcSubsystem::OnLeftPressed).bConsumeInput = false;
	PlayerInput->BindKey(EKeys::LeftMouseButton, IE_Released, this, &UBSNpcSubsystem::OnLeftReleased).bConsumeInput = false;
	PlayerInput->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &UBSNpcSubsystem::OnRightPressed).bConsumeInput = false;
	PlayerInput->BindKey(EKeys::RightMouseButton, IE_Released, this, &UBSNpcSubsystem::OnRightReleased).bConsumeInput = false;
	Controller->PushInputComponent(PlayerInput);
}

void UBSNpcSubsystem::OnTalkKey()
{
	PressTalkKey();
}

bool UBSNpcSubsystem::PressTalkKey()
{
	// The interface chooses among everything in reach by one rule (the one he clicked, then what a quest wants,
	// then what he faces and stands nearest to: people, things of a quest and seats together) and its prompt names
	// the choice: the key does what the prompt says. Until then a thing in reach took the key from
	// any person, whoever was in the target frame, and at the Bannerhouse's door F opened the ledger while he stood
	// before Yrvane.
	if (UBSUISubsystem* Interface = UBSUISubsystem::Get(this))
	{
		return Interface->Interact();
	}
	// With no interface: the old order, a thing first, then the nearest person.
	if (KeyOverride.IsBound() && KeyOverride.Execute())
	{
		return true;
	}
	return TalkToNearest();
}

void UBSNpcSubsystem::OnEscapeKey()
{
	if (TalkPerson != INDEX_NONE)
	{
		EndTalk(false);
	}
}

void UBSNpcSubsystem::OnLeftPressed()
{
	bLeftHeld = true;
	LeftMoved = 0.f;
	LeftTime = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	float X = 0.f;
	float Y = 0.f;
	const APlayerController* Controller = HookedController.Get();
	bLeftHasAt = Controller && Controller->GetMousePosition(X, Y);
	LeftAt = FVector2D(X, Y);
}

void UBSNpcSubsystem::OnLeftReleased()
{
	if (!bLeftHeld)
	{
		return;
	}
	bLeftHeld = false;
	const double ClickNow = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	const double Held = ClickNow - LeftTime;
	if (bRunning && bLeftHasAt && Held <= Settings->ClickSeconds && LeftMoved <= Settings->ClickPixels)
	{
		UBSUISubsystem* Interface = UBSUISubsystem::Get(this);
		// A click on the prompt over the action bar does what F does, and chooses nobody.
		if (Interface && Interface->ClickPrompt())
		{
			return;
		}
		const bool bDoubleClick = (ClickNow - LastLeftClickTime) <= 0.45 && FVector2D::Distance(LeftAt, LastLeftClickAt) <= Settings->ClickPixels + 4.f;
		LastLeftClickTime = ClickNow;
		LastLeftClickAt = LeftAt;

		// WoW-style: left double-click on an NPC interacts (same as F / right-click talk).
		if (bDoubleClick && InteractAtScreen(static_cast<float>(LeftAt.X), static_cast<float>(LeftAt.Y)))
		{
			return;
		}

		const bool bPerson = SelectAtScreen(static_cast<float>(LeftAt.X), static_cast<float>(LeftAt.Y));
		// The rest of a click is the interface's: a thing under it becomes what F uses; nothing under it (no person,
		// no creature, no name plate, no thing) clears the target and the choice.
		if (Interface)
		{
			Interface->NoteWorldClick(static_cast<float>(LeftAt.X), static_cast<float>(LeftAt.Y), bPerson);
		}
	}
}

void UBSNpcSubsystem::OnRightPressed()
{
	bRightHeld = true;
	RightMoved = 0.f;
	RightTime = GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0;
	float X = 0.f;
	float Y = 0.f;
	const APlayerController* Controller = HookedController.Get();
	bRightHasAt = Controller && Controller->GetMousePosition(X, Y);
	RightAt = FVector2D(X, Y);
	// Another player's figure may have walked on when the button is let go: who was under it counts from now.
	UBSUIGroupPanel* Group = bRightHasAt ? UBSUIGroupPanel::Get(this) : nullptr;
	if (Group)
	{
		Group->NotePress(RightAt);
	}
}

void UBSNpcSubsystem::OnRightReleased()
{
	if (!bRightHeld)
	{
		return;
	}
	bRightHeld = false;
	const double Held = (GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0) - RightTime;
	if (bRightHasAt && Held <= Settings->ClickSeconds && RightMoved <= Settings->ClickPixels)
	{
		// On another player online: the menu with what can be asked of him.
		UBSUIGroupPanel* Group = UBSUIGroupPanel::Get(this);
		if (Group && Group->ClickWorld(RightAt))
		{
			return;
		}
		if (!InteractAtScreen(static_cast<float>(RightAt.X), static_cast<float>(RightAt.Y)) && WorldClick.IsBound())
		{
			WorldClick.Execute(static_cast<float>(RightAt.X), static_cast<float>(RightAt.Y));
		}
	}
}

// ------------------------------------------------------------------------------------------------ noticing the player

void UBSNpcSubsystem::UpdateFacing(ACharacter* Hero, float DeltaTime)
{
	const FVector PlayerHead = Hero ? Hero->GetActorLocation() + FVector(0.0, 0.0, 60.0) : FVector::ZeroVector;
	for (int32 Index = 0; Index < People.Num(); ++Index)
	{
		FBSNpcPerson& Person = People[Index];
		ABSNpcCharacter* Body = Person.Body.Get();
		if (!Body)
		{
			continue;
		}
		const double Distance = Hero ? FVector::Dist2D(Body->GetActorLocation(), Hero->GetActorLocation()) : 1.e9;
		Person.PlayerDistance = static_cast<float>(Distance);

		// The body: to the player in an exchange; to the other voice of a talk; to a player who has come near; else as it stood.
		const bool bTalking = Index == TalkPerson;
		if (const FBSNpcSpec& Spec = Data.Npcs[Person.Spec]; !Spec.PoseClip.IsNone())
		{
			// One who lies for good (dreamer-001) neither turns nor looks round; his clip plays on (again, should
			// anything have ended it). Now and then another plays over it (the dreamer waves at nothing), never while
			// he is talked to, and the pose comes back over its last frames, which are the pose's own: were the pose
			// played only after the clip had ended, the body under the slot (a man standing) would show between.
			Person.bFacingPlayer = false;
			Body->ClearLookAt();
			IBSActionAnimator* Anim = Body->GetMesh() ? Cast<IBSActionAnimator>(Body->GetMesh()->GetAnimInstance()) : nullptr;
			if (Anim && Person.NowAndThenBack >= 0.0)
			{
				// Back to the pose at its time, at once when he is talked to, or when something ended the clip.
				// The wave counts as over only once the pose plays again (tried each frame until it does).
				if ((Now >= Person.NowAndThenBack || bTalking || !Anim->IsActionPlaying(Spec.NowAndThen))
					&& Anim->PlayAction(Spec.PoseClip, 1.f, NowAndThenPoseBlend, 0.3f, 0) > 0.f)
				{
					Person.NowAndThenBack = -1.0;
					if (bLogEvents)
					{
						UE_LOG(LogBrokenSky, Display, TEXT("People %.2f: %s lies as before (%s)"), Now, *Spec.Name, *Spec.PoseClip.ToString());
					}
				}
			}
			else if (Anim && !Spec.NowAndThen.IsNone() && !bTalking && Now >= Person.NextNowAndThen)
			{
				PlayNowAndThenAt(Index, ENowAndThenWhy::Clock);
			}
			else if (Anim && !Anim->IsActionPlaying(Spec.PoseClip))
			{
				Anim->PlayAction(Spec.PoseClip, 1.f, 0.2f, 0.3f, 0);
			}
			continue;
		}
		if (Person.bGoing)
		{
			// On a way a quest sent him along (quests-002): he looks where he goes, talked to or not (UpdateGoing turns him).
			Person.bFacingPlayer = false;
			Body->ClearLookAt();
			continue;
		}
		if (Person.bPatrols && !bTalking)
		{
			// A rider on his patrol looks where he rides (UpdatePatrols turns him).
			Person.bFacingPlayer = false;
			Body->ClearLookAt();
			continue;
		}
		if (bTalking || Distance <= Settings->FaceRadius)
		{
			Person.bFacingPlayer = true;
		}
		else if (Distance > Settings->FaceRadius * 1.25f)
		{
			Person.bFacingPlayer = false;
		}
		if (!Person.Pose.IsNone() || !Person.PoseShown.IsNone())
		{
			// One who sits or lies keeps the way the spot faces; one who sits looks at the player with the head.
			ShowPose(Person, false);
			if (FMath::Abs(FRotator::NormalizeAxis(Person.SpotYaw - Body->GetFacingYaw())) > 1.f)
			{
				Body->SetFacingYaw(Person.SpotYaw);
			}
			if (Hero && Person.Pose != PoseLie && (bTalking || Distance <= Settings->LookRadius))
			{
				Body->SetLookAt(PlayerHead);
			}
			else
			{
				Body->ClearLookAt();
			}
			continue;
		}
		float Wanted = Person.SpotYaw;
		bool bAtSomeone = false;
		if (Hero && (bTalking || (Person.bFacingPlayer && Now >= Person.FacePointUntil)))
		{
			Wanted = static_cast<float>((Hero->GetActorLocation() - Body->GetActorLocation()).Rotation().Yaw);
			bAtSomeone = true;
		}
		else if (Now < Person.FacePointUntil)
		{
			Wanted = static_cast<float>((Person.FacePoint - Body->GetActorLocation()).Rotation().Yaw);
			bAtSomeone = true;
		}
		const float Off = FMath::Abs(FRotator::NormalizeAxis(Wanted - Body->GetFacingYaw()));
		if (Off > (bAtSomeone ? Settings->TurnDeadZone : 1.f))
		{
			Body->SetFacingYaw(Wanted);
		}
		Body->WakeIfTurning();

		// The head.
		if (Hero && (bTalking || Distance <= Settings->LookRadius))
		{
			Body->SetLookAt(PlayerHead);
		}
		else
		{
			Body->ClearLookAt();
		}
	}
}

// ------------------------------------------------------------------------------------------------ a patrol's riders

void UBSNpcSubsystem::UpdatePatrols(float DeltaTime)
{
	const UWorld* World = GetWorld();
	const UBSAIPlayerSubsystem* Routes = nullptr;
	for (int32 Index = 0; Index < People.Num(); ++Index)
	{
		FBSNpcPerson& Person = People[Index];
		const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
		if (Spec.PatrolBetween.Num() < 2 || Person.Copy < Spec.PatrolFromCopy || FBSAIBefore::Is())
		{
			continue;
		}
		const int32 Rider = Person.Copy - Spec.PatrolFromCopy;
		if (!Person.bPatrols)
		{
			// The way is the routes' own road between the stretch's two ends, asked for until the routes are read: every
			// three seconds at first, every half minute after ten tries.
			if (Now < Person.NextPatrolAsk)
			{
				continue;
			}
			Person.NextPatrolAsk = Now + (++Person.PatrolAsks > 10 ? 30.0 : 3.0);
			Routes = Routes ? Routes : UBSAIPlayerSubsystem::Get(this);
			const FVector2D A = DesignToLevel(Spec.PatrolBetween[0]);
			const FVector2D B = DesignToLevel(Spec.PatrolBetween.Last());
			if (!Routes || !Routes->FindRoadPath(FVector(A.X, A.Y, Person.Pos.Z), FVector(B.X, B.Y, Person.Pos.Z), Person.Patrol) || Person.Patrol.Length < 1000.f)
			{
				continue;
			}
			// In pairs: the first pair sets out from the near end, the second from the far end. Each rider has his own
			// place on the way: the second of a pair begins a few steps behind the first, on the lane's other side, and
			// each turns and rests at the way's ends by himself, so that the pair comes back in the same order.
			const bool bFarPair = (Rider / 2) % 2 == 1;
			const double Behind = Rider % 2 == 1 ? static_cast<double>(Settings->PatrolPair.X) : 0.0;
			Person.bPatrols = true;
			Person.PatrolWay = bFarPair ? -1 : 1;
			Person.PatrolAt = bFarPair ? static_cast<double>(Person.Patrol.Length) - 1.0 : 1.0;
			// (Until the first rider is a pair's length out, the second waits at the end.)
			Person.PatrolRestUntil = Now + Behind / FMath::Max(Settings->PatrolSpeed, 1.f);
			Person.PatrolBeside = (Rider % 2 == 1 ? 0.5f : -0.5f) * static_cast<float>(Settings->PatrolPair.Y);
			Person.PatrolTurns = 0;
			UE_LOG(LogBrokenSky, Display, TEXT("People: %s #%d rides a patrol of %.0f m, from x=%.0f y=%.0f to x=%.0f y=%.0f and back%s"), *Spec.Name, Person.Copy + 1, Person.Patrol.Length / 100.f, A.X, A.Y, B.X, B.Y,
				Spec.PatrolMount.IsNone() ? TEXT(", on foot") : *FString::Printf(TEXT(", on a %s"), *Spec.PatrolMount.ToString()));
		}

		// A pair reins in together while one of them is talked to; each rests a while at each end of the way.
		bool bPairTalks = Index == TalkPerson;
		if (People.IsValidIndex(TalkPerson) && People[TalkPerson].Spec == Person.Spec && People[TalkPerson].Copy >= Spec.PatrolFromCopy)
		{
			bPairTalks |= (People[TalkPerson].Copy - Spec.PatrolFromCopy) / 2 == Rider / 2;
		}
		// One with a body whose mount is not under him yet holds where he is (he does not slide along on foot at a
		// rider's pace); the mount is asked for below, once a second.
		ABSNpcCharacter* Body = Person.Body.Get();
		UBSMountComponent* Mount = Body ? Body->GetMountComponent() : nullptr;
		const bool bNoMountYet = Body && !Spec.PatrolMount.IsNone() && (!Mount || !Mount->HasMount());
		const bool bStands = bPairTalks || bNoMountYet || Now < Person.PatrolRestUntil;
		const float Speed = bStands ? 0.f : Settings->PatrolSpeed;
		const double Length = Person.Patrol.Length;
		// The step is only tried here: it counts once the ground under it is known (below).
		double NewAt = Person.PatrolAt;
		int32 NewWay = Person.PatrolWay;
		bool bTurns = false;
		if (!bStands)
		{
			NewAt += Person.PatrolWay * Speed * DeltaTime;
			// The way's end is reached (only one who rides reaches it): he turns round and rests.
			if (NewAt >= Length || NewAt <= 0.0)
			{
				NewAt = FMath::Clamp(NewAt, 0.0, Length);
				NewWay = -Person.PatrolWay;
				bTurns = true;
			}
		}
		auto TakeStep = [&Person, NewAt, NewWay, bTurns, this]()
		{
			Person.PatrolAt = NewAt;
			if (bTurns)
			{
				Person.PatrolWay = NewWay;
				Person.PatrolRestUntil = Now + Settings->PatrolRestSeconds;
				++Person.PatrolTurns;
			}
		};
		FVector At;
		FVector Dir;
		float HalfWidth = 0.f;
		bool bRide = false;
		Person.Patrol.Sample(static_cast<float>(FMath::Clamp(NewAt, 0.0, Length)), At, Dir, HalfWidth, bRide);
		// His lane: to one side of the way's own line (the same side both ways, so he does not cross over when he
		// turns), never wider than the way.
		const FVector Across(-Dir.Y, Dir.X, 0.0);
		const float Room = FMath::Max(HalfWidth - 90.f, 0.f);
		At += Across * static_cast<double>(FMath::Clamp(Person.PatrolBeside, -Room, Room));
		const FVector Heading = Dir * static_cast<double>(NewWay);

		if (!Body || !World)
		{
			// A point on the road: its height is found when it next has a body.
			TakeStep();
			Person.Pos = At;
			Person.SpotYaw = static_cast<float>(Heading.Rotation().Yaw);
			Person.bGrounded = false;
			continue;
		}
		// The ground under him, by the rules the AI players' far bodies have (the land, a low top, a bridge's deck; never
		// a tree's crown), looked for round the height he had. With none found he holds where he is and the step is
		// not taken (the routes' own heights are a month old, and a rider is never moved to a place with no ground).
		Routes = Routes ? Routes : UBSAIPlayerSubsystem::Get(this);
		FVector Ground;
		// His mount is called whether ground is found or not (once a second; after ten calls with no mount it is said
		// once, and he stays at his post on foot: a mount the data names wrongly never comes).
		if (bNoMountYet && Now >= Person.NextMountTry)
		{
			Person.NextMountTry = Now + 1.0;
			if (Mount)
			{
				Mount->MountById(Spec.PatrolMount);
			}
			if ((!Mount || !Mount->HasMount()) && ++Person.PatrolMountTries == 10)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("People: %s #%d has no mount '%s' after ten calls: he stays at his post on foot"), *Spec.Name, Person.Copy + 1, *Spec.PatrolMount.ToString());
			}
		}
		if (!Routes || !Routes->FindWayGround(At, Person.bGrounded, static_cast<float>(Person.Pos.Z), Ground))
		{
			if (UCharacterMovementComponent* Held = Body->GetCharacterMovement())
			{
				Held->Velocity = FVector::ZeroVector;
			}
			// (A road with no ground under it is the level's fault: it is said once, with the place.)
			if (Person.PatrolNoGroundSince < 0.0)
			{
				Person.PatrolNoGroundSince = Now;
			}
			else if (Person.PatrolNoGroundSince < 1.e17 && Now - Person.PatrolNoGroundSince > 5.0)
			{
				Person.PatrolNoGroundSince = 1.e18;   // said
				UE_LOG(LogBrokenSky, Warning, TEXT("People: %s #%d holds on his patrol: no ground was found for five seconds at x=%.0f y=%.0f"), *Spec.Name, Person.Copy + 1, At.X, At.Y);
			}
			continue;
		}
		Person.PatrolNoGroundSince = -1.0;
		TakeStep();
		Person.Pos = FVector(At.X, At.Y, Ground.Z);
		Person.bGrounded = true;
		const double Half = Body->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		if (Index == TalkPerson)
		{
			// Talked to: he stands where he is and the exchange turns him (UpdateFacing).
			Body->SetActorLocation(FVector(At.X, At.Y, Person.Pos.Z + Half), false, nullptr, ETeleportType::TeleportPhysics);
		}
		else
		{
			Person.SpotYaw = static_cast<float>(Heading.Rotation().Yaw);
			Body->SetActorLocationAndRotation(FVector(At.X, At.Y, Person.Pos.Z + Half), FRotator(0.f, Person.SpotYaw, 0.f), false, nullptr, ETeleportType::TeleportPhysics);
			Body->SetFacingYaw(Person.SpotYaw);
		}
		if (UCharacterMovementComponent* Move = Body->GetCharacterMovement())
		{
			Move->Velocity = Heading * static_cast<double>(Speed);
		}
	}
}

void UBSNpcSubsystem::LogPatrols(int32 ExpectTurns) const
{
	int32 Riders = 0;
	int32 Short = 0;
	for (const FBSNpcPerson& Person : People)
	{
		const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
		if (Spec.PatrolBetween.Num() < 2 || Person.Copy < Spec.PatrolFromCopy)
		{
			continue;
		}
		++Riders;
		Short += Person.PatrolTurns < ExpectTurns ? 1 : 0;
		const ABSNpcCharacter* Body = Person.Body.Get();
		const UBSMountComponent* Mount = Body ? Body->GetMountComponent() : nullptr;
		UE_LOG(LogBrokenSky, Display, TEXT("BSNpcPatrols: %s #%d: %s, %.0f m along a way of %.0f m, going %s, %d ends reached; at x=%.0f y=%.0f z=%.0f; %s"), *Spec.Name, Person.Copy + 1,
			Person.bPatrols ? (Now < Person.PatrolRestUntil ? TEXT("rests") : TEXT("rides")) : TEXT("has no way yet"), Person.PatrolAt / 100.0, Person.Patrol.Length / 100.f,
			Person.PatrolWay > 0 ? TEXT("out") : TEXT("back"), Person.PatrolTurns, Person.Pos.X, Person.Pos.Y, Person.Pos.Z,
			Body ? (Mount && Mount->HasMount() ? TEXT("a body, in the saddle") : TEXT("a body, on foot")) : TEXT("no body (far from the player)"));
	}
	const FString Sum = FString::Printf(TEXT("BSNpcPatrols: %d riders of patrols; %d of them have reached fewer than %d ends of their way"), Riders, Short, ExpectTurns);
	if (ExpectTurns > 0 && (Short > 0 || Riders == 0))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("%s: NO"), *Sum);
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("%s"), *Sum);
	}
}

// ------------------------------------------------------------------------------------------------ every frame

void UBSNpcSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	// Online (task online-003). The server knows where everyone stands, with no body, so that it can check a trade or a
	// lesson by the person's place (stage 3, part 2). A client joined to it shows the people as single player does, from
	// the same data, so that every window has everyone at the same place (stage 3, part 3, third piece): the bodies near
	// its own hero, their turning to him, their lines and his talk with them are that window's own, and what a person
	// does for him (a trade, a lesson) is asked of the server. The riders of a patrol ride by the server's clock, on the
	// server as in every window (BSNpcPatrolOnline.cpp).
	if (!FBSNet::RunsLocalPlayerRules(World) && !FBSNet::IsJoinedClient(World))
	{
		if (!Settings)
		{
			Settings = UBSNpcSettings::Get();
		}
		if (!bAutoStartChecked && FBSNet::IsDedicatedServer(World) && Settings)
		{
			bAutoStartChecked = true;
			if (!bRunning && Settings->bAutoStartOnZone && IsZoneLevel())
			{
				StartPeople(NAME_None);
			}
		}
		if (bRunning && FBSNet::IsDedicatedServer(World))
		{
			UpdatePatrolsOnline(DeltaTime);
		}
		return;
	}
	if (!Settings)
	{
		Settings = UBSNpcSettings::Get();
	}
	Now = World->GetTimeSeconds();

	APlayerController* Controller = GetController();
	ACharacter* Hero = GetPlayerHero();
	bHasPlayer = Hero != nullptr;
	if (Hero)
	{
		PlayerPos = Hero->GetActorLocation();
	}
	if (Controller && HookedController.Get() != Controller)
	{
		HookInput(Controller);
	}

	// On the zone everyone is at their place when play begins.
	if (!bAutoStartChecked && Hero)
	{
		bAutoStartChecked = true;
		if (!bRunning && Settings->bAutoStartOnZone && IsZoneLevel())
		{
			StartPeople(NAME_None);
		}
	}

	// A held button that moves is the camera's, not a click.
	if ((bLeftHeld || bRightHeld) && Controller)
	{
		float X = 0.f;
		float Y = 0.f;
		Controller->GetInputMouseDelta(X, Y);
		const float Moved = FMath::Abs(X) + FMath::Abs(Y);
		LeftMoved += bLeftHeld ? Moved : 0.f;
		RightMoved += bRightHeld ? Moved : 0.f;
	}

	if (!bRunning)
	{
		return;
	}
	if (!bBodiesAsked && Now >= NextBodiesAsk && FBSNet::IsJoinedClient(World))
	{
		bBodiesAsked = AskForBodies();
		NextBodiesAsk = Now + 5.0;
	}
	if (Hero && Now >= NextLook)
	{
		NextLook = Now + 0.25;
		UpdateBodies(PlayerPos);
	}
	if (FBSNet::IsSinglePlayer(World))
	{
		UpdatePatrols(DeltaTime);
	}
	else
	{
		UpdatePatrolsOnline(DeltaTime);
	}
	UpdateGoing(DeltaTime);
	UpdateFacing(Hero, DeltaTime);
	UpdateTalk(Hero);
	UpdateSpeech(Hero);
	UpdateWalk(Hero, DeltaTime);
}

// ------------------------------------------------------------------------------------------------ tests

bool UBSNpcSubsystem::PutPlayerAt(FName NpcId, float Distance)
{
	ACharacter* Hero = GetPlayerHero();
	APlayerController* Controller = GetController();
	const int32 Index = FindPerson(NpcId, nullptr);
	if (!Hero || !Controller || !People.IsValidIndex(Index))
	{
		return false;
	}
	FBSNpcPerson& Person = People[Index];
	if (!Person.bGrounded)
	{
		FVector Ground;
		if (!FindGround(Person, Ground))
		{
			return false;
		}
		Person.Pos.Z = Ground.Z;
		Person.bGrounded = true;
	}
	// In front of them (behind them for a negative distance), looking at them.
	const FVector Ahead = FRotator(0.f, Person.SpotYaw, 0.f).Vector();
	FVector Where = Person.Pos + Ahead * Distance;
	// On the ground there: the surface nearest to the floor the person stands on.
	FBSNpcPerson Probe;
	Probe.Pos = Where;
	Probe.bHasHeight = true;
	Probe.Height = static_cast<float>(Person.Pos.Z);
	FVector Ground;
	if (FindGround(Probe, Ground))
	{
		Where.Z = Ground.Z;
	}
	Where.Z += Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 4.0;
	const float Yaw = FRotator::NormalizeAxis(Person.SpotYaw + (Distance >= 0.f ? 180.f : 0.f));
	Hero->SetActorLocation(Where, false, nullptr, ETeleportType::TeleportPhysics);
	Cast<IBSHeroPawn>(Hero)->SetFacingYaw(Yaw);
	Hero->SetActorRotation(FRotator(0.f, Yaw, 0.f));
	Controller->SetControlRotation(FRotator(Controller->GetControlRotation().Pitch, Yaw, 0.f));
	Hero->GetCharacterMovement()->StopMovementImmediately();
	// A walk a test ordered before this ends here: it would carry him off again.
	Walk.Person = INDEX_NONE;
	PlayerPos = Where;
	NextLook = 0.0;
	return true;
}

bool UBSNpcSubsystem::WalkPlayerTo(FName NpcId, float StopDistance)
{
	const ACharacter* Hero = GetPlayerHero();
	const int32 Index = FindPerson(NpcId, bHasPlayer ? &PlayerPos : nullptr);
	if (!Hero || !People.IsValidIndex(Index))
	{
		return false;
	}
	Walk.Person = Index;
	Walk.StopDistance = FMath::Max(StopDistance, 60.f);
	Walk.Started = Now;
	Walk.From = Hero->GetActorLocation();
	Walk.Legs.Start(Walk.From, Now);
	return true;
}

// ------------------------------------------------------------------------------------------------ poses (quests-002)

void UBSNpcSubsystem::ShowPose(FBSNpcPerson& Person, bool bAtOnce)
{
	ABSNpcCharacter* Body = Person.Body.Get();
	USkeletalMeshComponent* Mesh = Body ? Body->GetMesh() : nullptr;
	IBSActionAnimator* Anim = Mesh ? Cast<IBSActionAnimator>(Mesh->GetAnimInstance()) : nullptr;
	if (!Anim)
	{
		return;
	}
	const FName Clip = Person.Pose == PoseSitSeat ? ClipPoseSitSeat : Person.Pose == PoseSit ? ClipPoseSit : Person.Pose == PoseHeld ? Person.HeldClip : NAME_None;
	if (Person.PoseShown == Person.Pose)
	{
		// A loop the body dropped (a hit, a new body) is put back, looked at once a second.
		if (!Clip.IsNone() && Now >= Person.PoseCheckAt)
		{
			Person.PoseCheckAt = Now + 1.0;
			if (!Anim->IsActionPlaying(Clip))
			{
				Anim->PlayAction(Clip, 1.f, 0.25f, 0.3f, 0);
			}
		}
		return;
	}
	const FName Was = Person.PoseShown;
	Person.PoseShown = Person.Pose;
	Person.PoseCheckAt = Now + 1.0;
	if (Was == PoseLie)
	{
		Anim->SetDead(false);
	}
	if (Person.Pose == PoseLie)
	{
		Anim->SetDead(true);
		return;
	}
	if (!Clip.IsNone())
	{
		// Seated at once when the body is made; sitting down when a quest asks it.
		const float DownSeconds = (!bAtOnce && Person.Pose == PoseSit) ? Anim->PlayAction(ClipPoseSitDown, 1.f, 0.15f, 0.f) : 0.f;
		if (DownSeconds <= 0.f)
		{
			Anim->PlayAction(Clip, 1.f, bAtOnce ? 0.f : 0.3f, 0.3f, 0);
		}
		else
		{
			Person.PoseCheckAt = Now + DownSeconds - 0.05;
		}
		return;
	}
	// On their feet again: from lying or sitting on the ground through the clip that stands up from the ground; from a seat through the seat's.
	if (bAtOnce || Was.IsNone())
	{
		if (Was == PoseHeld)
		{
			Anim->StopAction(0.f);
		}
		return;
	}
	if (Was == PoseHeld)
	{
		Anim->StopAction(0.3f);   // a held loop (the panting) just ends
		return;
	}
	const FName Up = Was == PoseSitSeat ? ClipPoseSitSeatUp : ClipPoseSitUp;
	if (Anim->PlayAction(Up, 1.f, Was == PoseLie ? 0.45f : 0.1f, 0.25f) <= 0.f)
	{
		Anim->StopAction(0.3f);
	}
}

bool UBSNpcSubsystem::SetPose(FName NpcId, FName Pose)
{
	const FName Wanted = Pose == TEXT("stand") ? NAME_None : Pose;
	bool bFound = false;
	for (FBSNpcPerson& Person : People)
	{
		if (Data.Npcs[Person.Spec].Id != NpcId)
		{
			continue;
		}
		bFound = true;
		if (Person.Pose != Wanted)
		{
			Person.Pose = Wanted;
			ShowPose(Person, false);
		}
	}
	if (bFound)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("People: %s is now %s"), *NpcId.ToString(), Wanted.IsNone() ? TEXT("standing") : *Wanted.ToString());
	}
	return bFound;
}

FName UBSNpcSubsystem::GetPose(FName NpcId) const
{
	for (const FBSNpcPerson& Person : People)
	{
		if (Data.Npcs[Person.Spec].Id == NpcId)
		{
			return Person.Pose;
		}
	}
	return NAME_None;
}

bool UBSNpcSubsystem::IsOnFeet(int32 PersonIndex) const
{
	const FBSNpcPerson* Person = People.IsValidIndex(PersonIndex) ? &People[PersonIndex] : nullptr;
	return Person && Person->Pose.IsNone() && Person->PoseShown.IsNone() && Data.Npcs[Person->Spec].PoseClip.IsNone();
}

void UBSNpcSubsystem::UpdateWalk(ACharacter* Hero, float DeltaTime)
{
	if (Walk.Person == INDEX_NONE)
	{
		return;
	}
	APlayerController* Controller = GetController();
	if (!Hero || !Controller || !People.IsValidIndex(Walk.Person))
	{
		Walk.Person = INDEX_NONE;
		return;
	}
	const FBSNpcPerson& Person = People[Walk.Person];
	const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
	const FVector To = PersonLocation(Person) - Hero->GetActorLocation();
	const double Distance = To.Size2D();
	if (Distance <= Walk.StopDistance)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNpcWalkTo: the hero is %.0f cm from %s after %.1f s and %.0f cm of walking; %s"), Distance, *Spec.Name, Now - Walk.Started,
			FVector::Dist2D(Walk.From, Hero->GetActorLocation()), Person.Body.IsValid() ? TEXT("the person has a body") : TEXT("the person has NO body"));
		Walk.Person = INDEX_NONE;
		return;
	}
	if (Now - Walk.Started > 90.0)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSNpcWalkTo: still %.0f cm from %s after 90 s: gave up"), Distance, *Spec.Name);
		Walk.Person = INDEX_NONE;
		return;
	}
	const FVector Direction = Walk.Legs.Way(Hero->GetActorLocation(), To.GetSafeNormal2D(), Now, DeltaTime, TEXT("BSNpcWalkTo"));
	const float Yaw = static_cast<float>(Direction.Rotation().Yaw);
	Cast<IBSHeroPawn>(Hero)->SetFacingYaw(Yaw);
	Hero->AddMovementInput(Direction, 1.f);
	FRotator Control = Controller->GetControlRotation();
	Control.Yaw = FMath::FixedTurn(Control.Yaw, Yaw, 200.f * DeltaTime);
	Controller->SetControlRotation(Control);
}

void UBSNpcSubsystem::LogStatus(bool bEveryone) const
{
	const UBSGameSettings* Game = UBSGameSettings::Get();
	int32 Bodies = 0;
	int32 NoGround = 0;
	int32 Facing = 0;
	int32 OwnBody = 0;
	int32 Townsfolk = 0;
	TMap<FString, int32> MissingBodies;
	for (const FBSNpcPerson& Person : People)
	{
		Bodies += Person.Body.IsValid() ? 1 : 0;
		NoGround += Person.bNoGround ? 1 : 0;
		Facing += Person.Body.IsValid() && Person.bFacingPlayer ? 1 : 0;
		Townsfolk += Data.FindBody(Data.Npcs[Person.Spec].Id, Person.bFemale, Person.RaceId) ? 1 : 0;
		if (Game->FindPersonBody(Person.RaceId, Person.bFemale))
		{
			++OwnBody;
		}
		else
		{
			++MissingBodies.FindOrAdd(FString::Printf(TEXT("%s %s"), *Person.RaceId.ToString(), Person.bFemale ? TEXT("f") : TEXT("m")));
		}
	}
	FString States;
	for (const FName& State : WorldStates)
	{
		States += (States.IsEmpty() ? TEXT("") : TEXT(" ")) + State.ToString();
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSNpcStatus: %d people in the level ('%s'), %d with a body now (%d made, %d taken away), %d with no ground, %d turned to the player; talking with %s; lines heard %d, out of earshot %d; exchanges %d; world state: %s; %s"),
		People.Num(), StartedFilter.IsNone() ? TEXT("all") : *StartedFilter.ToString(), Bodies, BodiesSpawned, BodiesRemoved, NoGround, Facing,
		People.IsValidIndex(TalkPerson) ? *Data.Npcs[People[TalkPerson].Spec].Name : TEXT("nobody"), LinesSpoken, LinesUnheard, Exchanges, *States,
		Sequence.Lines.Num() > 0 ? *FString::Printf(TEXT("%s at line %d of %d"), *Sequence.Id.ToString(), Sequence.Next, Sequence.Lines.Num()) : TEXT("no talk running"));
	FString Missing;
	for (const TPair<FString, int32>& Pair : MissingBodies)
	{
		Missing += FString::Printf(TEXT("%s%s x%d"), Missing.IsEmpty() ? TEXT("") : TEXT(", "), *Pair.Key, Pair.Value);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSNpcStatus bodies: %d of %d have a body of their race and sex listed (+PersonBodies=; the default mesh stands in for: %s); %d have a body of their own in %s"), OwnBody, People.Num(), Missing.IsEmpty() ? TEXT("nobody") : *Missing, Townsfolk, *Settings->BodiesFile);
	for (const FString& Line : LastLines)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNpcStatus said: %s"), *Line);
	}
	for (int32 Index = 0; Index < People.Num(); ++Index)
	{
		const FBSNpcPerson& Person = People[Index];
		const ABSNpcCharacter* Body = Person.Body.Get();
		if (!Body && !bEveryone)
		{
			continue;
		}
		const FBSNpcSpec& Spec = Data.Npcs[Person.Spec];
		if (Body)
		{
			const USkeletalMesh* Mesh = Body->GetMesh() ? Body->GetMesh()->GetSkeletalMeshAsset() : nullptr;
			UE_LOG(LogBrokenSky, Display, TEXT("BSNpcStatus   %s | %s%s%s | %s %s | %s | x=%.0f y=%.0f z=%.0f yaw=%.0f (spot %.0f) | %.0f cm from the player%s | mesh %s | marker %s"),
				*Spec.Id.ToString(), *Spec.Name, Spec.Title.IsEmpty() ? TEXT("") : TEXT(", "), *Spec.Title, *Person.RaceId.ToString(), Person.bFemale ? TEXT("f") : TEXT("m"),
				*Spec.PlaceId.ToString(), Body->GetActorLocation().X, Body->GetActorLocation().Y, Body->GetActorLocation().Z, Body->GetActorRotation().Yaw, Person.SpotYaw,
				Person.PlayerDistance, Person.bFacingPlayer ? TEXT(", turned to him") : TEXT(""), *(GetNameSafe(Mesh) + (Body->WearsOwnBody() ? TEXT(" (their own)") : TEXT(""))), Body->GetMarker().IsNone() ? TEXT("none") : *Body->GetMarker().ToString());
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("BSNpcStatus   %s | %s | %s %s | %s | x=%.0f y=%.0f | %.0f cm from the player | %s"),
				*Spec.Id.ToString(), *Spec.Name, *Person.RaceId.ToString(), Person.bFemale ? TEXT("f") : TEXT("m"), *Spec.PlaceId.ToString(), Person.Pos.X, Person.Pos.Y,
				Person.PlayerDistance, Person.bNoGround ? TEXT("NO GROUND there") : TEXT("no body (too far)"));
		}
	}
}
