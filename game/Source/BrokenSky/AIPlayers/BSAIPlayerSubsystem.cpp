#include "BSAIPlayerSubsystem.h"
#include "Net/BSOdycerIsolation.h"
#include "BSAnimCost.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "BSAIPlayerCheats.h"
#include "BSAIPlayerController.h"
#include "BSAIPlayerSettings.h"
#include "BSChatSubsystem.h"
#include "BSGameSettings.h"
#include "BSHeroCharacter.h"
#include "BSMountComponent.h"
#include "BSNet.h"
#include "BSNetCensus.h"
#include "BrokenSky.h"
#include "Animation/AnimInstance.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "DrawDebugHelpers.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/CheatManager.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformTime.h"
#include "Misc/App.h"
#include "Misc/Paths.h"
#include "UObject/UObjectGlobals.h"

namespace
{
	double MsSince(uint64 Start)
	{
		return FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - Start);
	}

	const TCHAR* LevelLetter(EBSAISimLevel Level)
	{
		switch (Level)
		{
		case EBSAISimLevel::Full: return TEXT("F");
		case EBSAISimLevel::Cheap: return TEXT("C");
		case EBSAISimLevel::Abstract: return TEXT("A");
		default: return TEXT("-");
		}
	}

	const TCHAR* ActivityWord(EBSAIActivity Activity)
	{
		switch (Activity)
		{
		case EBSAIActivity::Idle: return TEXT("idle");
		case EBSAIActivity::Wander: return TEXT("wander");
		case EBSAIActivity::Vendor: return TEXT("vendor");
		case EBSAIActivity::Stable: return TEXT("stable");
		case EBSAIActivity::Inn: return TEXT("inn");
		case EBSAIActivity::Sit: return TEXT("sit");
		case EBSAIActivity::Gather: return TEXT("gather");
		case EBSAIActivity::RideOut: return TEXT("ride_out");
		case EBSAIActivity::Travel: return TEXT("travel");
		case EBSAIActivity::Follow: return TEXT("follow");
		case EBSAIActivity::LoggingOut: return TEXT("logging_out");
		case EBSAIActivity::Roam: return TEXT("roam");
		case EBSAIActivity::Glide: return TEXT("glide");
		default: return TEXT("none");
		}
	}
}

UBSAIPlayerSubsystem* UBSAIPlayerSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSAIPlayerSubsystem>() : nullptr;
}

bool UBSAIPlayerSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UBSAIPlayerSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSAIPlayerSubsystem, STATGROUP_Tickables);
}

void UBSAIPlayerSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	// (online piece V) The players' parties the crowd fills: none in an empty realm.
	FBSNetCensus::Add(TEXT("crowd.parties"), [](const UWorld& World) { const UBSAIPlayerSubsystem* Mine = Get(&World); return Mine ? Mine->HeroParties.Num() : 0; });
#if !BS_PUBLIC_BUILD
	RegisterRideWords();   // (the test word BSAINetRide: BSAIPlayerRideOnline.cpp)
	RegisterTalkWords();   // (BSAINetTalk: BSAIPlayerChatOnline.cpp)
#endif
	FBSAIBefore::Apply();
	Settings = UBSAIPlayerSettings::Get();
	bDebugDraw = Settings->bDebugDraw;
	ChurnMin = Settings->ChurnMinSeconds;
	ChurnMax = FMath::Max(Settings->ChurnMaxSeconds, ChurnMin);
	UBSAIPlayerCheats::RegisterWithCheatManagers();
	OnEmote.AddUniqueDynamic(this, &UBSAIPlayerSubsystem::HandleEmoteOnBody);
	if (FBSNet::IsDedicatedServer(&InWorld))
	{
		FBSPartyQuestion::SetFillers(&InWorld, this);   // the crowd fills real players' parties (piece Z; where its part is open)
	}
#if !BS_PUBLIC_BUILD // piece L: no test words in a public build
	RegisterEmoteTest();
	RegisterSitTest();
	RegisterPartyTest();
#endif
}

void UBSAIPlayerSubsystem::HandleEmoteOnBody(int32 AIPlayerId, ABSHeroCharacter* Hero, FName Emote, AActor* Target)
{
	// The body's own controller, as the roster keeps it (the one that possesses that body).
	const FBSAIPlayer* Owner = Hero ? Players.FindByPredicate([Hero](const FBSAIPlayer& P) { return P.Hero.Get() == Hero; }) : nullptr;
	ABSAIPlayerController* Controller = Owner ? Owner->Controller.Get() : nullptr;
	Controller = (Controller && Controller->GetPawn() == Hero) ? Controller : nullptr;
	const float Seconds = Controller ? Controller->PlayEmote(Emote) : 0.f;
	if (Seconds > 0.f)
	{
		++EmoteClipsPlayed;
		++EmoteClipsByName.FindOrAdd(Emote);
		if (bDebugDraw)
		{
			UE_LOG(LogBrokenSky, Display, TEXT("AI players: %d plays the clip of '%s' (%.1f s)"), AIPlayerId, *Emote.ToString(), Seconds);
		}
	}
	else
	{
		++EmoteClipsNotPlayed;
	}
}

void UBSAIPlayerSubsystem::Deinitialize()
{
	WatchWorldTicks(false);
	FBSPartyQuestion::SetFillers(GetWorld(), nullptr);
	FBSNetCrowdChat::SetEars(GetWorld(), nullptr);
	bRunning = false;
	HeroParties.Reset();
	Players.Reset();
	Super::Deinitialize();
}

// ------------------------------------------------------------------------------------------------ start and stop

void UBSAIPlayerSubsystem::StartPopulation(int32 Count)
{
	// The zone's own routes on a zone level, the test routes anywhere else.
	bool bZone = false;
	if (const UWorld* World = GetWorld())
	{
		const FString MapName = World->GetMapName();
		for (const FString& Word : UBSAIPlayerSettings::Get()->ZoneMaps)
		{
			if (!Word.IsEmpty() && MapName.Contains(Word))
			{
				bZone = true;
				break;
			}
		}
	}
	StartPopulationOn(Count, bZone);
}

bool UBSAIPlayerSubsystem::LoadData(bool bZoneRoutes)
{
	Settings = UBSAIPlayerSettings::Get();
	Random.Initialize(Settings->Seed != 0 ? Settings->Seed : static_cast<int32>(FPlatformTime::Cycles64() & 0x7fffffff));

	// The roster and the archetypes.
	Data = FBSAIPlayerData();
	FString Error;
	const FString RosterPath = BSAIPlayerDataIO::DataPath(Settings->RosterFile);
	if (!BSAIPlayerDataIO::LoadRoster(RosterPath, Data, Error))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("AI players: no design roster (%s); using TEST DATA"), *Error);
		Data = FBSAIPlayerData();
		BSAIPlayerDataIO::BuildTestRoster(Data, 140);
	}
	BSAIPlayerDataIO::AddDefaultArchetypes(Data);

	// The prepared lines.
	Lines.Reset();
	Lines.RepeatSeconds = Settings->LineRepeatSeconds;
	const FString LinesPath = BSAIPlayerDataIO::DataPath(Settings->LinesFile);
	const int32 LineCount = FPaths::FileExists(LinesPath) ? Lines.LoadFromJsonFile(LinesPath, Error) : 0;
	if (LineCount == 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("AI players: no design lines at %s; using TEST DATA"), *LinesPath);
		Lines.Reset();
		Lines.AddTestLines();
	}
	else
	{
		UE_LOG(LogBrokenSky, Display, TEXT("AI players: %d prepared lines from %s"), LineCount, *LinesPath);
	}
	RegisterLineAliases();
	Lines.DescribeToLog();
	DeriveZoneTopics();

	// The routes.
	bZoneGraph = false;
	// (Read anew, by a test's BSAISpawn: their spots and their ends are looked at anew too. Until 15 Dec 2026 they stayed as the
	// design drew them after a second reading, some of them inside buildings.)
	bSpotsOpened = false;
	NextSpotsLook = 0.0;
	SpotsWaits = 0;
	EndsMovedAt.Reset();
	LastRiders.Reset();
	ResetFloods();
	if (bZoneRoutes)
	{
		const FString PlanPath = BSAIPlayerDataIO::DataPath(Settings->ZonePlanFile);
		const FString BuiltPath = BSAIPlayerDataIO::DataPath(TEXT("zone_data.json"));
		const FString PlacesPath = BSAIPlayerDataIO::DataPath(Settings->PlacesFile);
		if (BSAIPlayerDataIO::BuildZoneGraph(Graph, PlanPath, BuiltPath, PlacesPath, Random, Error))
		{
			bZoneGraph = true;
			Graph.DescribeToLog(TEXT("the zone plan"));
		}
		else
		{
			// The test routes belong to the test level: on the zone they would put a crowd at the map's middle.
			UE_LOG(LogBrokenSky, Warning, TEXT("AI players: no zone routes (%s). Nobody comes: run python Tools/AIPlayers/sync_data.py to fill Content/BrokenSky/Data"), *Error);
			Players.Reset();
			return false;
		}
	}
	if (!bZoneGraph)
	{
		BSAIPlayerDataIO::BuildTestGraph(Graph, BSAIPlayerDataIO::DataPath(Settings->PlacesFile), Random);
		Graph.DescribeToLog(TEXT("TEST DATA built in code"));
	}

	// How the population is shared out over the places.
	PlaceShare.Init(0.f, Graph.Places.Num());
	float Total = 0.f;
	auto TakeShare = [this, &Total](FName Place, float Share)
	{
		const int32 Index = Graph.FindPlaceIndex(Place);
		if (Index != INDEX_NONE && Share > 0.f)
		{
			PlaceShare[Index] = Share;
			Total += Share;
		}
	};
	for (const TPair<FName, float>& Pair : Data.PlaceShares)
	{
		TakeShare(Pair.Key, Pair.Value);
	}
	if (Total <= 0.f)
	{
		for (const FBSAIPlaceShare& Entry : Settings->PlaceShares)
		{
			TakeShare(Entry.Place, Entry.Share);
		}
	}
	if (Total <= 0.f && Data.bTestRoster)
	{
		// The test roster names no places: by the room each place has.
		for (int32 Index = 0; Index < Graph.Places.Num(); ++Index)
		{
			PlaceShare[Index] = static_cast<float>(Graph.Places[Index].Spots.Num());
		}
	}

	// One record for every hero of the roster.
	const UBSGameSettings* Game = UBSGameSettings::Get();
	KeptAssets.Reset();
	for (const FBSMountSpec& Spec : Game->Mounts)
	{
		if (UObject* MountAsset = Spec.Mesh.TryLoad())
		{
			KeptAssets.Add(MountAsset);
		}
		if (UClass* MountAnim = Spec.AnimClass.TryLoadClass<UAnimInstance>())
		{
			KeptAssets.Add(MountAnim);
		}
	}
	const FName DefaultMount = Game->FindMount(Game->DefaultMountId) ? Game->DefaultMountId : NAME_None;
	Players.Reset();
	WaySearchJobs.Reset();   // (nobody waits for them any more)
	Players.SetNum(Data.Roster.Num());
	static const FName Fallback(TEXT("socialite"));
	for (int32 Index = 0; Index < Players.Num(); ++Index)
	{
		FBSAIPlayer& P = Players[Index];
		P.Id = Index;
		P.Entry = Data.Roster[Index];
		P.Entry.Identity.bIsPlayer = false;
		P.Archetype = Data.FindArchetype(P.Entry.Archetype);
		if (!P.Archetype || P.Archetype->Routines.Num() == 0)
		{
			P.Archetype = Data.FindArchetype(Fallback);
		}
		P.MountId = (!P.Entry.MountId.IsNone() && Game->FindMount(P.Entry.MountId)) ? P.Entry.MountId : DefaultMount;
		if (!PartRunsHere(EBSAIOnlinePart::Ride))
		{
			// Where riding is not online yet (a server, BSAIPlayerOnline.cpp) he goes on foot: no mount, so no step,
			// routine or leader puts him in a saddle.
			P.MountId = NAME_None;
		}
		P.Pace = 1.f + Random.FRandRange(-Settings->SpeedSpread, Settings->SpeedSpread);
		P.Home = Graph.FindPlaceIndex(P.Entry.HomePlace);
	}

	int32 OwnMounts = 0;
	for (const FBSAIPlayer& P : Players)
	{
		OwnMounts += (!P.Entry.MountId.IsNone() && P.MountId == P.Entry.MountId) ? 1 : 0;
		// A mount the design names and the stable does not have is said, once for each hero: he rides the default instead.
		if (!P.Entry.MountId.IsNone() && P.MountId != P.Entry.MountId && PartRunsHere(EBSAIOnlinePart::Ride, false))
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("AI players: %s is given the mount '%s', which the stable (Config/DefaultGame.ini, +Mounts=) does not have: he rides %s"),
				*P.Entry.Identity.Name, *P.Entry.MountId.ToString(), *P.MountId.ToString());
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("AI players: roster of %d from %s, %d archetypes, %d group behaviours, %d kinds speak in the zone channel; default mount %s (%d heroes ride a mount of their own that the stable has)"),
		Players.Num(), *Data.RosterSource, Data.Archetypes.Num(), Data.Groups.Num(), ZoneTopicsByArchetype.Num(), *DefaultMount.ToString(), OwnMounts);
	return true;
}

void UBSAIPlayerSubsystem::StartPopulationOn(int32 Count, bool bZoneRoutes)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (bRunning)
	{
		StopPopulation();
	}
	if (!LoadData(bZoneRoutes))
	{
		return;
	}

	Now = 0.0;
	Parties.Reset();
	Gatherings.Reset();
	PendingLines.Reset();
	PlayerParty = FBSAIParty();
	PendingInvite = INDEX_NONE;
	OnlineCount = 0;
	Stats = FBSAIStats();
	ReadPlayer();
	// Every roster entry's body, look and height, and the player's own look: who is online is chosen by them.
	ReadLooks();
	ReadPlayerLook();
	ReadStalls();
	FBSAICrowdTally Tally;

	// Online: a crowd that was given no number of its own fills the realm, and follows the real players (RealmPlayers).
	bFillsRealm = Count < 0 && Settings->Population <= 0 && FBSNet::IsDedicatedServer(World);
	if (bFillsRealm)
	{
		Count = CountRealmSeats();
	}
	if (Count < 0)
	{
		// The settings' number, else what the design says, else the 120 the system is built for.
		Count = Settings->Population > 0 ? Settings->Population : (Data.Concurrent > 0 ? Data.Concurrent : 120);
	}
	OnlineTarget = FMath::Clamp(Count, 0, Players.Num());
	bRunning = true;

	// The first fill: everyone at once, already at their places and busy, no lines.
	// Who is online keeps the design's mix of kinds: the heroes are dealt kind by kind, so every kind gets its share.
	TArray<int32> Shuffled;
	for (int32 Index = 0; Index < Players.Num(); ++Index)
	{
		Shuffled.Add(Index);
	}
	for (int32 Index = Shuffled.Num() - 1; Index > 0; --Index)
	{
		Shuffled.Swap(Index, Random.RandRange(0, Index));
	}
	TMap<FName, TArray<int32>> ByKind;
	for (int32 Id : Shuffled)
	{
		ByKind.FindOrAdd(Players[Id].Entry.Archetype).Add(Id);
	}
	TArray<int32> Order;
	{
		// Largest remainder: each kind's exact share of the seats, then the leftovers to the largest fractions.
		TArray<TPair<float, FName>> Remainders;
		for (TPair<FName, TArray<int32>>& Pair : ByKind)
		{
			const float Exact = Players.Num() > 0 ? static_cast<float>(Pair.Value.Num()) * OnlineTarget / Players.Num() : 0.f;
			const int32 Whole = FMath::Min(FMath::FloorToInt32(Exact), Pair.Value.Num());
			for (int32 Index = 0; Index < Whole; ++Index)
			{
				// Of the kind's heroes the one who adds most to the crowd's spread of looks (BSAIPlayerCrowd.cpp); by the dice alone with the switch off.
				Order.Add(TakeVaried(Pair.Value, Tally));
			}
			Remainders.Add(TPair<float, FName>(Exact - Whole, Pair.Key));
		}
		Remainders.Sort([](const TPair<float, FName>& A, const TPair<float, FName>& B) { return A.Key > B.Key; });
		for (int32 Index = 0; Order.Num() < OnlineTarget && Index < Remainders.Num() * 4; ++Index)
		{
			TArray<int32>& Left = ByKind[Remainders[Index % Remainders.Num()].Value];
			if (Left.Num() > 0)
			{
				Order.Add(TakeVaried(Left, Tally));
			}
		}
	}
	OnlineTarget = FMath::Min(OnlineTarget, Order.Num());
	// Homes by share, largest remainder first, so the head counts are right from the first second.
	TArray<int32> Seats;
	{
		float Total = 0.f;
		for (float Share : PlaceShare) { Total += Share; }
		TArray<TPair<float, int32>> Remainders;
		int32 Given = 0;
		Seats.Init(0, PlaceShare.Num());
		for (int32 Index = 0; Index < PlaceShare.Num(); ++Index)
		{
			const float Exact = Total > 0.f ? PlaceShare[Index] / Total * OnlineTarget : 0.f;
			Seats[Index] = FMath::FloorToInt32(Exact);
			Given += Seats[Index];
			Remainders.Add(TPair<float, int32>(Exact - Seats[Index], Index));
		}
		Remainders.Sort([](const TPair<float, int32>& A, const TPair<float, int32>& B) { return A.Key > B.Key; });
		for (int32 Index = 0; Given < OnlineTarget && Remainders.Num() > 0; ++Index)
		{
			++Seats[Remainders[Index % Remainders.Num()].Value];
			++Given;
		}
	}
	int32 SeatPlace = 0;
	for (int32 Index = 0; Index < OnlineTarget; ++Index)
	{
		FBSAIPlayer& P = Players[Order[Index]];
		while (SeatPlace < Seats.Num() && Seats[SeatPlace] <= 0)
		{
			++SeatPlace;
		}
		if (P.Home == INDEX_NONE || Seats.IsValidIndex(P.Home) == false || PlaceShare[P.Home] <= 0.f)
		{
			P.Home = Seats.IsValidIndex(SeatPlace) ? SeatPlace : 0;
		}
		if (Seats.IsValidIndex(P.Home))
		{
			--Seats[P.Home];
		}
		Login(P, true);
	}
	FormParties(FMath::RoundToInt32(OnlineTarget * Settings->PartyShare));
	// The towns' public places: those asked to them are there already, as everyone is (BSAIPlayerTown.cpp).
	ReadTownRows();
	UpdateTown(true);

	NextLevels = 0.0;
	NextLeave = Now + Random.FRandRange(ChurnMin, ChurnMax);
	NextScene = Now + Random.FRandRange(4.f, 12.f);
	NextStrayWhisper = Settings->StrayWhisperMinGap > 0.f ? Now + Random.FRandRange(Settings->StrayWhisperMinGap, FMath::Max(Settings->StrayWhisperMaxGap, Settings->StrayWhisperMinGap)) : 1.e12;
	NextGuildInvite = 0.0;
	PendingGuildInvite = INDEX_NONE;
	NextLogin = Now + Settings->LoginGapMaxSeconds;
	NextChurn = Now + 1.0;
	NextBalance = Now + Settings->BalanceSeconds;
	NextZoneChat = Now + Random.FRandRange(1.5f, 4.f);
	NextGuildChat = Now + Random.FRandRange(8.f, 20.f);
	NextPartyChat = Now + Random.FRandRange(10.f, 25.f);
	NextInvite = Settings->InviteMinGap > 0.f ? Now + Random.FRandRange(Settings->InviteMinGap * 0.4f, Settings->InviteMaxGap * 0.6f) : 1.e12;
	NextReactions = 0.0;
	NextGroups = 0.0;

	UE_LOG(LogBrokenSky, Display, TEXT("AI players: started with %d online of a roster of %d, on %s"),
		OnlineCount, Players.Num(), bZoneGraph ? TEXT("the zone's routes") : TEXT("the test routes"));
}

void UBSAIPlayerSubsystem::StopPopulation()
{
	for (FBSAIPlayer& P : Players)
	{
		if (P.bOnline)
		{
			FinishLogout(P, true);
		}
	}
	Parties.Reset();
	Gatherings.Reset();
	PendingLines.Reset();
	PlayerParty = FBSAIParty();
	PendingInvite = INDEX_NONE;
	OnlineCount = 0;
	OnlineTarget = 0;
	bFillsRealm = false;
	bRunning = false;
}

void UBSAIPlayerSubsystem::SetOnlineTarget(int32 Count)
{
	bFillsRealm = false;   // the number that was asked for holds
	OnlineTarget = FMath::Clamp(Count, 0, Players.Num());
}

void UBSAIPlayerSubsystem::SetSessionSeconds(float MinSeconds, float MaxSeconds)
{
	ChurnMin = FMath::Max(MinSeconds, 1.f);
	ChurnMax = FMath::Max(MaxSeconds, ChurnMin);
	NextLeave = Now + Random.FRandRange(ChurnMin, ChurnMax);
}

// ------------------------------------------------------------------------------------------------ the frame

void UBSAIPlayerSubsystem::ReadPlayer()
{
	bHasPlayer = false;
	if (bServerCrowd)
	{
		// A server has no player of its own (its first player controller is a joined player's): the crowd is near every
		// real player's hero for its levels (ReadServerHeroes), and nothing of "the player" runs.
		return;
	}
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	const IBSHeroPawn* Body = Cast<IBSHeroPawn>(Pawn);
	ACharacter* Hero = Body ? Cast<ACharacter>(Pawn) : nullptr;
	if (Hero != PlayerHero.Get())
	{
		PlayerMount = Hero ? Hero->FindComponentByClass<UBSMountComponent>() : nullptr;
	}
	PlayerHero = Hero;
	if (!Hero)
	{
		return;
	}
	bHasPlayer = true;
	const FVector PlayerWas = PlayerPos;
	PlayerPos = Hero->GetActorLocation() - FVector(0.f, 0.f, Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
	if (FVector::DistSquared2D(PlayerWas, PlayerPos) > FMath::Square(1500.0))
	{
		// (A leap from place to place, a test's or a loading screen's: the bodies that come and go round him in the next
		// seconds are not counted as seen coming; piece E7.)
		PopQuietUntil = Now + 5.0;
	}
	const FVector Velocity = Hero->GetVelocity();
	PlayerSpeed = static_cast<float>(Velocity.Size2D());
	PlayerYaw = Hero->GetActorRotation().Yaw;
	PlayerDir = PlayerSpeed > 30.f ? FVector2D(Velocity.X, Velocity.Y).GetSafeNormal() : FVector2D(FMath::Cos(FMath::DegreesToRadians(PlayerYaw)), FMath::Sin(FMath::DegreesToRadians(PlayerYaw)));
	const UBSMountComponent* Mount = PlayerMount.Get();
	bPlayerMounted = Mount && Mount->HasMount();
	PlayerIdentity = Body->GetIdentity();
	PlayerIdentity.bIsPlayer = true;

	DesignMount(bPlayerMounted ? Mount->GetSpec().Id : FName(), PlayerMountDesignId, PlayerMountName);
}

void UBSAIPlayerSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!Settings)
	{
		return;
	}
	// Online (piece F, BSAIPlayerOnline.cpp): the crowd is the server's own on a dedicated server (when bOnServer is
	// on), and a joined client only dresses the bodies the server sends it. Single player is as it always was.
	if (FBSNet::IsJoinedClient(GetWorld()))
	{
		TickJoinedClient(DeltaTime);
		return;
	}
	bServerCrowd = FBSNet::IsDedicatedServer(GetWorld());
	if (!RunsCrowdHere())
	{
		return;
	}
	if (bServerCrowd && !FBSNetCrowdChat::EarsOf(GetWorld()))
	{
		FBSNetCrowdChat::SetEars(GetWorld(), this);   // whispers and emotes to an AI player reach him (BSAIPlayerChatOnline.cpp)
	}

	// On a level named in AutoStartMaps the crowd is there when play begins.
	if (!bAutoStartChecked)
	{
		ReadPlayer();
		const UWorld* World = GetWorld();
		if (bHasPlayer || (World && World->GetTimeSeconds() > 3.f))
		{
			bAutoStartChecked = true;
			if (Settings->bEnabled && World && !bRunning)
			{
				const FString MapName = World->GetMapName();
				for (const FString& Word : Settings->AutoStartMaps)
				{
					if (!Word.IsEmpty() && MapName.Contains(Word))
					{
						StartPopulation(-1);
						break;
					}
				}
			}
		}
	}
	if (!bRunning)
	{
		// (A measure whose time ran out while the crowd stood still ends now; the judge's second read.)
		if (FramesUntil > 0.0 && FPlatformTime::Seconds() >= FramesUntil)
		{
			EndFrames();
		}
		// (No crowd: nothing of the world's ticks is watched, unless BSAIFrames measures.)
		if (bWatchingTicks && FramesUntil <= 0.0)
		{
			WatchWorldTicks(false);
		}
		return;
	}
	// A dedicated server's world ticks are watched while its crowd runs (fx-next-10dec): a long one is said by its parts.
	if (bServerCrowd && !bWatchingTicks)
	{
		WatchWorldTicks(true);
	}
	bInCrowdTick = true;
	WatchCrowdBegan = FPlatformTime::Seconds();

	const uint64 FrameStart = FPlatformTime::Cycles64();
	// This tick's time in searches for ways cell by cell and in looks along ways, noted after each part (the long tick's
	// line says them; fx-next-10dec).
	TickCellMs = 0.0;
	TickCells = 0;
	TickWayOpenMs = 0.0;
	TickWayOpens = 0;
	const int32 SpawnedBefore = Stats.BodiesSpawned;
	// While the thinking is spread (bSpreadWays), every way the crowd asks for in this tick may wait for a search that goes
	// on over frames: in the thinking, the bodies that come, the moving and the groups alike (fx-next-10dec).
	bWaySearchesSpread = SpreadsWays();
	// This frame's time for searches and looks along ways, once for the whole tick (the judge's first read: the levels'
	// part spent what the last tick had left).
	WaySearchLeftMs = FMath::Max(Settings->WaySearchMsPerFrame, 0.5f);
	SureWakesThisTick = 0;
	if (!bWaySearchesSpread && WaySearchJobs.Num() > 0)
	{
		// The spread was turned off while searches went on: they end now, at once, and whoever waited sets off.
		FinishAllQueued();
	}
	DeltaTime = FMath::Min(DeltaTime, 0.1f);
	Now += DeltaTime;
	MountBudget = 1;
	ReadPlayer();
	// Once a second: the body the player wears now (nobody of the crowd is his twin).
	ReadPlayerLook();

	// Who is simulated how.
	uint64 Mark = FPlatformTime::Cycles64();
	if (Now >= NextLevels)
	{
		UpdateLevels();
		NextLevels = Now + Settings->LevelSeconds;
	}
	ApplyLevels();
	BuildNeighbourGrid();
	const double LevelsMs = MsSince(Mark);
	const double LevelsCellMs = TickCellMs;
	const int32 BodiesMadeHere = Stats.BodiesSpawned - SpawnedBefore;

	// Decisions. While the thinking is spread (bSpreadWays), a search for a way gets this frame's time for searches and
	// goes on in the next frames when it needs more; the searches that go on from earlier frames come first, and the
	// ones who waited for them set off (fx-next-10dec).
	Mark = FPlatformTime::Cycles64();
	const double CellMsBeforeThinking = TickCellMs;
	const int32 CellsBeforeThinking = TickCells;
	const double WayOpenMsBeforeThinking = TickWayOpenMs;
	const int32 WayOpensBeforeThinking = TickWayOpens;
	if (bWaySearchesSpread)
	{
		PumpWaySearches();
	}
	const double PumpMs = MsSince(Mark);
	const double ThinkGap = 1.0 / FMath::Max(Settings->ThinkHz, 0.5f);
	double SlowestThinkMs = 0.0;
	int32 SlowestThinker = INDEX_NONE;
	EBSAIActivity SlowestWas = EBSAIActivity::None;
	uint8 SlowestPhaseWas = 0;
	for (int32 Index = 0; Index < Players.Num(); ++Index)
	{
		FBSAIPlayer& P = Players[Index];
		if (P.bOnline && Now >= P.NextThink)
		{
			P.NextThink = Now + ThinkGap;
			const EBSAIActivity Was = P.Activity;
			const uint8 PhaseWas = P.Phase;
			const uint64 OneMark = FPlatformTime::Cycles64();
			Think(P);
			const double OneMs = MsSince(OneMark);
			if (OneMs > SlowestThinkMs)
			{
				SlowestThinkMs = OneMs;
				SlowestThinker = Index;
				SlowestWas = Was;
				SlowestPhaseWas = PhaseWas;
			}
		}
	}
	const double DecideMs = MsSince(Mark);
	const double DecideCellMs = TickCellMs - CellMsBeforeThinking;
	const int32 DecideCells = TickCells - CellsBeforeThinking;
	const double DecideWayOpenMs = TickWayOpenMs - WayOpenMsBeforeThinking;
	const int32 DecideWayOpens = TickWayOpens - WayOpensBeforeThinking;
	// The level's seats: the table, the player's own seat, the bodies on seats.
	UpdateSeats(DeltaTime);
	// The player's party as units of combat: what it fights this frame, who fell, who stands again.
	if (bServerCrowd)
	{
		UpdateHeroParties(DeltaTime);
	}
	else
	{
		UpdatePartyFight(DeltaTime);
	}
	const double SeatsFightMs = MsSince(Mark) - DecideMs;
	// A test's watch of what the bodies stand on.
	WatchGround();
	WatchWorld();
	// ...and of the fountains' basins and the riders' pace.
	WatchWays();
	const double WatchMs = MsSince(Mark) - DecideMs - SeatsFightMs;
	// Once the level's collision is there: the spots laid out from the design's words that lie in a building move before its wall.
	OpenSpots();
	// ...and the flood of the open cells from the ends, a small share of it each frame.
	StepFloods(FloodMsTaken);
	const double ThinkMs = MsSince(Mark);
	const double ThinkCellMs = TickCellMs - CellMsBeforeThinking;
	if (ThinkMs > 50.0)
	{
		++LongThinkSteps;
	}
	if (ThinkMs > 50.0 && LongThinkLines < 20)
	{
		// A long thinking step, said by its parts (the crowd's worst ticks, on a server and in single player alike), with
		// the deciding's time in searches for ways cell by cell and in the looks along ways (fx-next-10dec).
		++LongThinkLines;
		const FBSAIPlayer* Slowest = Players.IsValidIndex(SlowestThinker) ? &Players[SlowestThinker] : nullptr;
		UE_LOG(LogBrokenSky, Display, TEXT("AI players: a thinking step of %.1f ms: deciding %.1f ms (the slowest, %s, %.1f ms, from %s phase %d to %s phase %d, %s; the searches going on from earlier frames %.1f ms; searches for ways cell by cell %.1f ms, %d cells; looks along ways %.1f ms, %d of them, some within the searches), seats and the party's fight %.1f ms, the tests' watches %.1f ms, the spots %.1f ms; the ways spread over frames: %s"),
			ThinkMs, DecideMs, Slowest ? *Slowest->Entry.Identity.Name : TEXT("nobody"), SlowestThinkMs,
			*StaticEnum<EBSAIActivity>()->GetNameStringByValue(static_cast<int64>(SlowestWas)), SlowestPhaseWas,
			Slowest ? *StaticEnum<EBSAIActivity>()->GetNameStringByValue(static_cast<int64>(Slowest->Activity)) : TEXT("-"), Slowest ? Slowest->Phase : 0,
			Slowest ? (Slowest->Hero.IsValid() ? TEXT("with a body") : TEXT("with no body")) : TEXT("-"),
			PumpMs, DecideCellMs, DecideCells, DecideWayOpenMs, DecideWayOpens,
			SeatsFightMs, WatchMs, ThinkMs - DecideMs - SeatsFightMs - WatchMs, SpreadsWays() ? TEXT("on") : TEXT("off"));
	}

	// Moving, by level.
	double FullMs = 0.0;
	double CheapMs = 0.0;
	double AbstractMs = 0.0;
	const double CheapGap = 1.0 / FMath::Max(Settings->CheapHz, 1.f);
	const double AbstractGap = 1.0 / FMath::Max(Settings->AbstractHz, 0.2f);
	for (FBSAIPlayer& P : Players)
	{
		if (!P.bOnline)
		{
			continue;
		}
		Mark = FPlatformTime::Cycles64();
		if (P.Hero.IsValid() && P.Level == EBSAISimLevel::Cheap && (P.bGliding || (P.Controller.IsValid() && P.Controller->IsFlying())))
		{
			// A glider with a body flies with the wing every frame, at any level.
			FlyGlide(P, DeltaTime);
			P.LastMove = Now;
			CheapMs += MsSince(Mark);
		}
		else if (P.Level == EBSAISimLevel::Full)
		{
			MoveFull(P, DeltaTime);
			P.LastMove = Now;
			FullMs += MsSince(Mark);
		}
		else if (Now >= P.NextMove)
		{
			const bool bCheap = (P.Level == EBSAISimLevel::Cheap);
			MoveCheap(P, static_cast<float>(Now - P.LastMove), bCheap);
			P.LastMove = Now;
			P.NextMove = Now + (bCheap ? CheapGap : AbstractGap);
			(bCheap ? CheapMs : AbstractMs) += MsSince(Mark);
		}
		else if (P.Level == EBSAISimLevel::Cheap && P.Controller.IsValid() && Settings->bCheapCarry)
		{
			// Between two placings a body somebody sees is eased to the place it was last given, every frame.
			P.Controller->CarryKinematic();
			CheapMs += MsSince(Mark);
		}
	}

	const double MoveCellMs = TickCellMs - LevelsCellMs - ThinkCellMs;
	// Groups, the player, coming and going, chat.
	Mark = FPlatformTime::Cycles64();
	if (Now >= NextGroups)
	{
		NextGroups = Now + 0.25;
		UpdateGatherings();
		UpdateParties();
		UpdateScenes();
	}
	if (Now >= NextReactions)
	{
		NextReactions = Now + 0.1;
		UpdateReactions();
	}
	if (Now >= NextChurn)
	{
		NextChurn = Now + 1.0;
		UpdateComingAndGoing();
	}
	if (Now >= NextBalance)
	{
		NextBalance = Now + Settings->BalanceSeconds;
		BalancePlaces();
	}
	if (Now >= NextTown)
	{
		NextTown = Now + Settings->TownSeconds;
		UpdateTown(false);
		SendTwinsApart();
	}
	UpdateChat();
	if (bServerCrowd)
	{
#if !BS_PUBLIC_BUILD
		HoldTestRiders();
		HoldTestPeople();
		TickRideWaits();
#endif
		TellRiders();   // online: who rides now and who glides, for every client (BSAIPlayerRideOnline.cpp)
		TellGliders();
	}
	if (bServerCrowd && Now >= NextServerLine)
	{
		// Online: the server's own line about its crowd, for the tests and the logs (BSAIPlayerOnline.cpp).
		NextServerLine = Now + 10.0;
		WriteServerLine();
	}
	const double SocialMs = MsSince(Mark);
	const double SocialCellMs = TickCellMs - LevelsCellMs - ThinkCellMs - MoveCellMs;

	const double TotalMs = MsSince(FrameStart);
	bInCrowdTick = false;
	if (bInWorldTick)
	{
		WatchTickCrowdMs += TotalMs;
		WatchTickBodies += BodiesMadeHere;
		WatchCrowdPart = WatchPostActors > 0.0 ? 2 : (WatchPreActors > 0.0 ? 1 : 0);
	}
	if (TotalMs > 20.0)
	{
		// A long tick of the crowd, said by its parts with each part's time in searches for ways cell by cell, at most
		// 40 times (fx-next-10dec: a tick holds at most a small slice of a search while the thinking is spread).
		++LongTicks;
		if (LongTickLines < 40)
		{
			++LongTickLines;
			UE_LOG(LogBrokenSky, Display, TEXT("AI players: a long tick of %.1f ms: levels %.1f ms (searches %.1f ms, %d bodies made), thinking %.1f ms (searches %.1f ms), moving %.1f ms (searches %.1f ms), social %.1f ms (searches %.1f ms); looks along ways %.1f ms; the ways spread over frames %s"),
				TotalMs, LevelsMs, LevelsCellMs, BodiesMadeHere, ThinkMs, ThinkCellMs, FullMs + CheapMs + AbstractMs, MoveCellMs, SocialMs, SocialCellMs, TickWayOpenMs,
				SpreadsWays() ? TEXT("on") : TEXT("off"));
		}
	}
	Stats.TotalMs += TotalMs;
	Stats.LevelsMs += LevelsMs;
	Stats.ThinkMs += ThinkMs;
	Stats.FullMs += FullMs;
	Stats.CheapMs += CheapMs;
	Stats.AbstractMs += AbstractMs;
	Stats.SocialMs += SocialMs;
	Stats.MaxTotalMs = FMath::Max(Stats.MaxTotalMs, TotalMs);
	Stats.MaxLevelsMs = FMath::Max(Stats.MaxLevelsMs, LevelsMs);
	Stats.MaxThinkMs = FMath::Max(Stats.MaxThinkMs, ThinkMs);
	Stats.MaxMoveMs = FMath::Max(Stats.MaxMoveMs, FullMs + CheapMs + AbstractMs);
	Stats.MaxSocialMs = FMath::Max(Stats.MaxSocialMs, SocialMs);
	Stats.FrameMs += FApp::GetDeltaTime() * 1000.0;
	++Stats.Frames;
	if (FramesUntil > 0.0)
	{
		// BSAIFrames: this frame's time and the crowd's own tick.
		FramesMs.Add(FApp::GetDeltaTime() * 1000.0);
		FramesCrowdMs.Add(static_cast<float>(TotalMs));
		if (FPlatformTime::Seconds() >= FramesUntil)
		{
			EndFrames();
		}
	}
	if (bServerCrowd)
	{
		LineTickSumMs += TotalMs;
		++LineTicks;
		if (TotalMs > LineTickWorstMs)
		{
			LineTickWorstMs = TotalMs;
			LineTickWorstPartsMs[0] = LevelsMs;
			LineTickWorstPartsMs[1] = ThinkMs;
			LineTickWorstPartsMs[2] = FullMs + CheapMs + AbstractMs;
			LineTickWorstPartsMs[3] = SocialMs;
		}
	}

	// (Outside the crowd's tick, a test's word or a fast-forward, every way is looked for at once.)
	bWaySearchesSpread = false;

	// Debug drawing is not part of the cost: it is off in the game.
	if (bDebugDraw)
	{
		DrawDebug();
	}
}

// ------------------------------------------------------------------------------------------------ levels and bodies

void UBSAIPlayerSubsystem::UpdateLevels()
{
	const float Hysteresis = FMath::Max(Settings->LevelHysteresis, 1.f);
	TArray<TPair<float, int32>, TInlineAllocator<160>> WantFull;
	TArray<TPair<float, int32>, TInlineAllocator<160>> WantBody;
	ReadServerHeroes();

	for (FBSAIPlayer& P : Players)
	{
		if (!P.bOnline)
		{
			continue;
		}
		P.PlayerDistance = DistanceToWatcher(P.Pos);
		EBSAISimLevel Wanted = EBSAISimLevel::Abstract;
		if (ForcedLevel != EBSAISimLevel::Offline)
		{
			Wanted = ForcedLevel;
		}
		else
		{
			if (P.PlayerDistance < Settings->CheapRadius * (P.HasBody() ? Hysteresis : 1.f))
			{
				Wanted = EBSAISimLevel::Cheap;
			}
			if (P.PlayerDistance < Settings->FullRadius * (P.Level == EBSAISimLevel::Full ? Hysteresis : 1.f))
			{
				Wanted = EBSAISimLevel::Full;
			}
			// Out of the player's sight and not close: cheap until his body is drawn on the screen again (30 Nov
			// 2026). One who is full now leaves it only a little beyond the radius, as with the other levels.
			const float UnseenRadius = Settings->FullUnseenRadius * (P.Level == EBSAISimLevel::Full ? Hysteresis : 1.f);
			// (A server draws nothing and does not know who sees whom: there the radius alone decides.)
			if (Wanted == EBSAISimLevel::Full && Settings->FullUnseenRadius > 0.f && P.PlayerDistance > UnseenRadius && !bServerCrowd)
			{
				const ABSAIPlayerController* Controller = P.Controller.Get();
				if (Controller && Controller->MayGoCheapUnseen() && !Controller->WasOnScreen(Settings->FullSeenSeconds))
				{
					Wanted = EBSAISimLevel::Cheap;
				}
			}
			if (P.bInPlayerParty && Wanted == EBSAISimLevel::Cheap)
			{
				Wanted = EBSAISimLevel::Full;
			}
		}
		P.WantedLevel = Wanted;
		if (Wanted == EBSAISimLevel::Full)
		{
			// (One of the player's party keeps his full body whatever the crowd: he may have to fight.)
			WantFull.Add(TPair<float, int32>(P.bInPlayerParty ? 0.f : P.PlayerDistance, P.Id));
		}
		if (Wanted != EBSAISimLevel::Abstract)
		{
			WantBody.Add(TPair<float, int32>(P.PlayerDistance, P.Id));
		}
	}

	if (ForcedLevel != EBSAISimLevel::Offline)
	{
		return;
	}
	// The caps: the nearest keep their level, the furthest step down.
	auto ByDistance = [](const TPair<float, int32>& A, const TPair<float, int32>& B) { return A.Key < B.Key; };
	if (WantFull.Num() > Settings->MaxFull)
	{
		WantFull.Sort(ByDistance);
		for (int32 Index = Settings->MaxFull; Index < WantFull.Num(); ++Index)
		{
			Players[WantFull[Index].Value].WantedLevel = EBSAISimLevel::Cheap;
		}
	}
	if (WantBody.Num() > Settings->MaxBodies)
	{
		WantBody.Sort(ByDistance);
		for (int32 Index = Settings->MaxBodies; Index < WantBody.Num(); ++Index)
		{
			Players[WantBody[Index].Value].WantedLevel = EBSAISimLevel::Abstract;
		}
	}
}

void UBSAIPlayerSubsystem::ApplyLevels()
{
	int32 Budget = FMath::Max(Settings->BodyChangesPerFrame, 1);
	const int32 Count = Players.Num();
	for (int32 Step = 0; Step < Count; ++Step)
	{
		FBSAIPlayer& P = Players[(LevelCursor + Step) % Count];
		if (!P.bOnline || P.Level == P.WantedLevel)
		{
			continue;
		}
		const bool bWantsBody = (P.WantedLevel == EBSAISimLevel::Full || P.WantedLevel == EBSAISimLevel::Cheap);
		if (bWantsBody && !P.Hero.IsValid() && Now < P.NextBodyTry)
		{
			continue;   // (his point was no place for a body a moment ago: piece E7)
		}
		if (bWantsBody != P.Hero.IsValid())
		{
			if (Budget <= 0)
			{
				LevelCursor = (LevelCursor + Step) % Count;   // go on from here next frame
				return;
			}
			--Budget;
		}
		SetLevel(P, P.WantedLevel);
	}
}

void UBSAIPlayerSubsystem::SetLevel(FBSAIPlayer& P, EBSAISimLevel NewLevel)
{
	const bool bBody = (NewLevel == EBSAISimLevel::Full || NewLevel == EBSAISimLevel::Cheap);
	if (bBody)
	{
		if (!P.Hero.IsValid() && P.Move == EBSAIMove::Path && P.Path.IsValid() && !P.bGliding)
		{
			// A body comes into the world on the line his way was looked along (one with no body walks his lane beside it,
			// and nobody sees him), and never inside a building: there he is put before its wall and asks his way from there
			// (piece E6).
			P.Lateral = 0.f;
			AdvanceOnPath(P, 0.f);
			FVector Ground = P.Pos;
			FString By;
			if (P.Move == EBSAIMove::Path && TraceGround(P.Pos, Ground) && IsInBuilding(Ground, By))
			{
				FVector Open = Ground;
				KeepInTheOpen(Open, P.Path.Points[0].Pos);
				UE_LOG(LogBrokenSky, Display, TEXT("AI ways: %s would have come into the world inside %s at x=%.0f y=%.0f: he comes at x=%.0f y=%.0f and asks his way from there"),
					*P.Entry.Identity.Name, *By, P.Pos.X, P.Pos.Y, Open.X, Open.Y);
				P.Pos = Open;
				StartTravel(P, P.Target, P.bWalk);
			}
		}
		// (One who sits on his own seat comes into the world on it. One who has taken a seat and is still on his way to it,
		// or gets up from it, is looked at like everybody: on 14 Dec 2026 one whose way led over another bench got his body
		// in that moment, on its top. Held back, he goes on without a body, sits down, and has one then.)
		const bool bSitsOnHisSeat = LevelSeats.IsValidIndex(P.Seat) && P.Pose == EBSAIPose::Sitting && FVector::DistSquared2D(P.Pos, LevelSeats[P.Seat].Stand) < FMath::Square(static_cast<double>(Settings->SeatArriveDistance));
		if (!bBeforeE7 && !P.Hero.IsValid() && !P.bGliding && !bSitsOnHisSeat && Settings->bOpenWays && bSpotsOpened)
		{
			// The pose he would come at, whoever he is and however he got there: ground a hero can stand on, not inside a
			// building, not on a small thing's top. Else no body now, and he is asked again in two seconds, when he has
			// walked on or his step has changed (the reviewer's read of E6, finding 1: only a walker's point was looked
			// at, and a miss of the ground still made a body).
			FVector Ground = P.Pos;
			if (!IsPlaceForBody(P.Pos, &Ground))
			{
				++BodiesHeldBack;
				UE_CLOG(Settings->bWayLog || BodiesHeldBack <= 20, LogBrokenSky, Display, TEXT("AI ways: %s gets no body at x=%.0f y=%.0f now: no place for one (no ground, inside a building, or a small thing's top)"), *P.Entry.Identity.Name, P.Pos.X, P.Pos.Y);
				P.Level = EBSAISimLevel::Abstract;
				P.NextBodyTry = Now + 2.0;
				return;
			}
			P.Pos.Z = Ground.Z;
		}
		if (!P.Hero.IsValid() && !SpawnBody(P))
		{
			P.Level = EBSAISimLevel::Abstract;
			return;
		}
		P.Level = NewLevel;
		if (ABSAIPlayerController* Controller = P.Controller.Get())
		{
			Controller->SetSimLevel(NewLevel);
			Controller->Pose = (P.Move == EBSAIMove::None && P.Phase == 2) ? P.Pose : EBSAIPose::Standing;
			Controller->Activity = P.Activity;
			SyncSeat(P);
		}
		if (NewLevel == EBSAISimLevel::Cheap && !P.bGliding)
		{
			MoveCheap(P, 0.f, true);
		}
	}
	else
	{
		ReleaseBody(P);
		P.Level = NewLevel;
	}
	P.LastMove = Now;
	P.NextMove = Now + Random.FRandRange(0.f, 0.2f);
	P.StuckMark = P.Pos;
	P.StuckCheck = Now + 0.5;
	P.StuckSeconds = 0.f;
	P.StuckStage = 0;
	P.DodgeLeft = 0.f;
	P.bHasGroundZ = false;
}

// (TraceGround and TraceGroundNear are in BSAIPlayerGround.cpp: the ground a hero can have walked to.)

bool UBSAIPlayerSubsystem::SpawnBody(FBSAIPlayer& P)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return false;
	}
	UClass* HeroClass = Settings->HeroClass.IsValid() ? Settings->HeroClass.TryLoadClass<ABSHeroCharacter>() : nullptr;
	if (!HeroClass)
	{
		HeroClass = ABSHeroCharacter::StaticClass();
	}

	FVector Ground = P.Pos;
	if (!P.bGliding)
	{
		// (One who is on the glide line comes into the world in the air, where he is.)
		TraceGround(P.Pos, Ground);
	}
	P.Pos = Ground;
	const float HalfHeight = HeroClass->GetDefaultObject<ABSHeroCharacter>()->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const FTransform Where(FRotator(0.f, P.Yaw, 0.f), Ground + FVector(0.f, 0.f, HalfHeight + 2.f));

	ABSHeroCharacter* Hero = World->SpawnActorDeferred<ABSHeroCharacter>(HeroClass, Where, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!Hero)
	{
		return false;
	}
	Hero->Identity = P.Entry.Identity;
	Hero->AutoPossessAI = EAutoPossessAI::Disabled;
	Hero->AutoPossessPlayer = EAutoReceiveInput::Disabled;
	static const FName AIPlayerTag(TEXT("AIPlayer"));
	Hero->Tags.Add(AIPlayerTag);
	Hero->FinishSpawning(Where);

	FActorSpawnParameters ControllerParams;
	ControllerParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ABSAIPlayerController* Controller = World->SpawnActor<ABSAIPlayerController>(ABSAIPlayerController::StaticClass(), Where, ControllerParams);
	if (!Controller)
	{
		Hero->Destroy();
		return false;
	}
	Controller->AIPlayerId = P.Id;
	if (bServerCrowd)
	{
		// Online: who he is reaches every client through a bot's player state (BSAIPlayerOnline.cpp). Without one no
		// client would know who he is: no body then.
		if (!GiveBodyPlayerState(P, Controller))
		{
			Controller->Destroy();
			Hero->Destroy();
			return false;
		}
	}
	Controller->Possess(Hero);

	P.Hero = Hero;
	P.Controller = Controller;
	P.GlideStage = 0;
	++Stats.BodiesSpawned;
	NoteBodyChange(P, true);
	// His own height, his colours, his guild's cloth (BSAIPlayerCrowd.cpp).
	DressBody(P, Hero);

	// It may be in the saddle already.
	if (P.bMounted && !P.MountId.IsNone() && Hero->GetMountComponent())
	{
		NoteShutRan(EBSAIOnlinePart::Ride, P.Entry.Identity.Name, TEXT("comes into the world in the saddle"));
		Hero->GetMountComponent()->MountById(P.MountId);
	}
	return true;
}

void UBSAIPlayerSubsystem::ReleaseBody(FBSAIPlayer& P)
{
	if (ABSAIPlayerController* Controller = P.Controller.Get())
	{
		Controller->UnPossess();
		TakeBodyPlayerState(Controller);
		Controller->Destroy();
	}
	if (ABSHeroCharacter* Hero = P.Hero.Get())
	{
		Hero->Destroy();
		++Stats.BodiesRemoved;
		NoteBodyChange(P, false);
	}
	P.Controller = nullptr;
	P.Hero = nullptr;
	// One who was in the air with the wing is carried down the line again from where he was.
	P.GlideStage = 0;
}

// ------------------------------------------------------------------------------------------------ coming and going

void UBSAIPlayerSubsystem::Login(FBSAIPlayer& P, bool bFirstFill)
{
	if (P.bOnline || Graph.Places.Num() == 0 || PlayersNames.Contains(P.Entry.Identity.Name))
	{
		return;
	}
	P.bOnline = true;
	++OnlineCount;
	++Stats.Logins;
	P.Level = EBSAISimLevel::Abstract;
	P.WantedLevel = EBSAISimLevel::Abstract;
	P.bLeavingByGate = false;
	P.bGliding = false;
	P.bStayMounted = false;
	P.Word = NAME_None;
	P.Says.Reset();
	P.Activity = EBSAIActivity::None;
	P.Phase = 0;
	P.Move = EBSAIMove::None;
	P.Routine = INDEX_NONE;
	P.Step = INDEX_NONE;
	P.Spot = INDEX_NONE;
	P.Party = INDEX_NONE;
	P.bInPlayerParty = false;
	DropMemberUnit(P);
	P.Gathering = INDEX_NONE;
	P.TravelOrder = INDEX_NONE;
	P.Pose = EBSAIPose::Standing;
	P.bMounted = false;
	P.bArrived = false;
	P.DodgeLeft = 0.f;
	P.LookUntil = 0.0;
	P.NextThink = Now + Random.FRandRange(0.f, 0.25f);
	P.NextMove = Now + Random.FRandRange(0.f, 0.5f);
	P.LastMove = Now;
	P.NextBodyTry = 0.0;
	P.StuckRefused = 0;
	P.LeaveWalks = 0;

	if (!Graph.Places.IsValidIndex(P.Home))
	{
		// Where people are missing most.
		TArray<int32> Wanted;
		ComputeWanted(Wanted);
		TArray<int32> Have;
		Have.Init(0, Graph.Places.Num());
		for (const FBSAIPlayer& Other : Players)
		{
			if (Other.bOnline && Have.IsValidIndex(Other.Home) && Other.Id != P.Id)
			{
				++Have[Other.Home];
			}
		}
		int32 Best = 0;
		for (int32 Index = 1; Index < Wanted.Num(); ++Index)
		{
			if (Wanted[Index] - Have[Index] > Wanted[Best] - Have[Best])
			{
				Best = Index;
			}
		}
		P.Home = Best;
	}
	P.Area = P.Home;

	// A hero of the design starts somewhere in its round, not all at step one; a new arrival starts at the gate, as its routine says.
	if (bFirstFill && P.Archetype && P.Archetype->Routines.Num() == 1 && P.Archetype->Then.IsNone() && P.Archetype->Routines[0].Steps.Num() > 1)
	{
		P.Routine = 0;
		P.Step = Random.RandRange(-1, P.Archetype->Routines[0].Steps.Num() - 2);
	}
	const int32 Gate = Graph.FindPlaceIndex(Settings->LeaveByPlace);
	if (!bFirstFill && P.bHasLastPos)
	{
		// Back where it logged out.
		P.Area = Graph.PlaceAt(P.Pos);
	}
	else if (!bFirstFill && Gate != INDEX_NONE)
	{
		// In through the gate.
		P.Pos = Graph.Places[Gate].Centre + FVector(Random.FRandRange(-80.f, 80.f), Random.FRandRange(-80.f, 80.f), 0.f);
		P.Yaw = Random.FRandRange(-180.f, 180.f);
		P.Area = Gate;
	}
	else
	{
		// At the inn's door if the place has one, else somewhere in it.
		static const FName InnKind(TEXT("inn"));
		const FBSRoutePlace& Place = Graph.Places[P.Home];
		const int32 Door = bFirstFill ? INDEX_NONE : Graph.FindFreeSpot(P.Home, InnKind, Random);
		if (Door != INDEX_NONE)
		{
			P.Pos = Graph.Spots[Door].Pos + FVector(Random.FRandRange(-60.f, 60.f), Random.FRandRange(-60.f, 60.f), 0.f);
		}
		else
		{
			const float Angle = Random.FRandRange(0.f, 2.f * PI);
			const float Out = Place.Radius * 0.6f * FMath::Sqrt(Random.FRand());
			P.Pos = Place.Centre + FVector(FMath::Cos(Angle) * Out, FMath::Sin(Angle) * Out, 0.f);
		}
		P.Yaw = Random.FRandRange(-180.f, 180.f);
	}

	// Nobody comes into the world inside a building: the spots first (once), then his own point.
	OpenSpots();
	if (Graph.Places.IsValidIndex(P.Home))
	{
		const int32 Node = Graph.Places[P.Home].Node;
		const FVector Anchor = Graph.Nodes.IsValidIndex(Node) ? Graph.Nodes[Node].Pos : Graph.Places[P.Home].Centre;
		KeepInTheOpen(P.Pos, Anchor);
		// Nor behind a wall no hero can walk round from his place's road: as near to his point as a hero can get.
		FVector LastFree;
		if (Settings->bOpenWays && Graph.Nodes.IsValidIndex(Node) && FVector::Dist2D(Anchor, P.Pos) > 100.0 && !WayIsOpen(Anchor, P.Pos, false, LastFree))
		{
			TArray<FVector> Way;
			// On a server with players in it one who comes later makes no search here (it took 90 ms of one tick, online
			// piece T). Only the point he comes in at hangs on it, not his way on: without it that is the last free point
			// on the straight way from his place's road, as for one whose search found none. A hero can walk to it.
			const bool bSpareSearch = bServerCrowd && !bFirstFill;
			const int32 Found = bSpareSearch ? 0 : FindCellWay(Anchor, P.Pos, Settings->WayCellBudget, Way);
			if (Found == 2 && Way.Num() > 0)
			{
				P.Pos = Way.Last();
			}
			else if (Found == 0)
			{
				P.Pos = LastFree;
			}
		}
		// After every move the point is looked at once more: one that is no place for a body is drawn again within his
		// place a few times, else he comes in by the gate (piece E6: two were put on Reeve's House's top, whose place's
		// middle and road node lie in the house, e6b).
		FVector FirstGround = P.Pos;
		if (IsClearStand(P.Pos, &FirstGround))
		{
			// (At the height his ground was found at: the first look threw it away; the reviewer's read of E6, finding 1.)
			P.Pos.Z = bBeforeE7 ? P.Pos.Z : FirstGround.Z;
		}
		else
		{
			const FBSRoutePlace& Home = Graph.Places[P.Home];
			bool bFound = false;
			for (int32 Try = 0; Try < 8 && !bFound; ++Try)
			{
				const float Angle = Random.FRandRange(0.f, 2.f * PI);
				const float Out = FMath::Max(Home.Radius, 600.f) * FMath::Sqrt(Random.FRand());
				FVector Point = Home.Centre + FVector(FMath::Cos(Angle) * Out, FMath::Sin(Angle) * Out, 0.f);
				FVector Ground = Point;
				if (IsClearStand(Point, &Ground))
				{
					P.Pos = Ground;
					bFound = true;
				}
			}
			if (!bFound && Gate != INDEX_NONE)
			{
				P.Pos = Graph.Places[Gate].Centre + FVector(Random.FRandRange(-80.f, 80.f), Random.FRandRange(-80.f, 80.f), 0.f);
				P.Area = Gate;
				// (The gate's point is looked at as any other, a few draws; one that still fails gets no body there:
				// SetLevel asks again when he has walked on. The reviewer's read of E6, finding 1.)
				for (int32 Try = 0; Try < 6 && !bBeforeE7; ++Try)
				{
					const FVector Point = Graph.Places[Gate].Centre + FVector(Random.FRandRange(-250.f, 250.f), Random.FRandRange(-250.f, 250.f), 0.f);
					FVector Ground = Point;
					if (IsClearStand(Point, &Ground))
					{
						P.Pos = Ground;
						break;
					}
				}
			}
		}
	}

	if (!bFirstFill && !bBeforeE7 && bHasPlayer && !bFastForwarding && FVector::Dist2D(P.Pos, PlayerPos) < Settings->NoPopRadius)
	{
		// Nobody comes into the world before the player's eyes (where he logged out, at the gate the player stands in):
		// he comes at a road point out of that radius and walks in (piece E7).
		FVector Out;
		if (FindOutOfSight(P.Pos, Out))
		{
			P.Pos = Out;
			P.Area = Graph.PlaceAt(P.Pos);
			++LoginsMovedOut;
		}
	}

	if (bFirstFill)
	{
		// Already in the middle of its day: at its spot with part of the stay done, or part of the way along its road.
		NextStep(P);
		if (P.Move == EBSAIMove::Path && P.Path.IsValid())
		{
			// Most are where their step has them; of those with a long way to it, one in four is caught on the road. A glide is always in the air.
			const bool bLongTrip = P.bGliding || (P.Path.Length > Settings->RideMinLength && Random.FRand() < 0.25f);
			if (bLongTrip)
			{
				P.PathDist = P.Path.Length * Random.FRandRange(0.05f, 0.9f);
				P.bMounted = WantsRide(P);
				AdvanceOnPath(P, 0.f);
			}
			else
			{
				P.Pos = P.Path.Points.Last().Pos;
				P.Yaw = P.SpotYaw;
				P.Move = EBSAIMove::None;
				P.bArrived = true;
				OnArrive(P);
				P.PhaseEnd = Now + P.StepSeconds * Random.FRandRange(0.15f, 1.f);
			}
		}
		else if (P.Phase == 1 && P.Move == EBSAIMove::None && !P.bGliding && FVector::DistSquared2D(P.Pos, P.Target) > FMath::Square(3.0 * Settings->ArriveRadius))
		{
			// No way led from where he was put to his step's point: his home place's middle can lie in a house (Reeve's
			// House: two stood on it for good, the ground test of 22 Nov 2026). At the first fill he is at his point at once,
			// where a body can stand there (ground, not in a building, room for him); else his point is where he was put,
			// which is in the open (the reviewer's read of E4, finding 4). A seat's point is looked at as open ground; a point
			// is taken at the height its ground was found at; and one that fails is not arrived at: what his step claimed is
			// let go and the brain begins his next step from where he was put (the reviewer's read of E5, finding 2).
			const bool bSeat = LevelSeats.IsValidIndex(P.Seat);
			FVector Ground = P.Target;
			if (bSeat ? IsOpenGround(LevelSeats[P.Seat].Stand) : IsClearStand(P.Target, &Ground))
			{
				if (!bSeat)
				{
					P.Target = Ground;
				}
				P.Pos = P.Target;
				P.Yaw = P.SpotYaw;
				P.bArrived = true;
				OnArrive(P);
				P.PhaseEnd = Now + P.StepSeconds * Random.FRandRange(0.15f, 1.f);
			}
			else
			{
				if (bSeat)
				{
					ReleaseSeat(P);
				}
				ReleaseSpot(P);
				P.Target = P.Pos;
				P.Path.Reset();
				P.Move = EBSAIMove::None;
				P.bArrived = false;
				P.Phase = 0;
			}
		}
	}
	else
	{
		Announce(P, true);
		// A hello in the zone channel, or to the guild if it is the player's.
		if (Random.FRand() < Settings->HelloChance)
		{
			static const FName Arriving(TEXT("arriving"));
			const bool bGuildMate = !PlayerIdentity.Guild.IsEmpty() && PlayerIdentity.Guild == P.Entry.Identity.Guild;
			SpeakLater(P, Arriving, bGuildMate ? EBSChatChannel::Guild : EBSChatChannel::Zone, Random.FRandRange(2.f, 7.f));
		}
	}
	OnPresence.Broadcast(P.Id, true);
}

void UBSAIPlayerSubsystem::BeginLogout(FBSAIPlayer& P)
{
	// (A way he waited for is not his any more: he leaves, and a choice that waited with it stands as it is.)
	P.bWayPending = false;
	DropTrial(P);
	LeaveGathering(P);
	LeaveParty(P);
	if (P.bInPlayerParty)
	{
		SetInPlayerParty(P.Id, false);
	}
	ReleaseSpot(P);
	P.bStayMounted = false;
	P.bGliding = false;
	P.Word = NAME_None;
	P.Says.Reset();
	if (Random.FRand() < Settings->HelloChance)
	{
		static const FName Leaving(TEXT("leaving"));
		Speak(P, Leaving, EBSChatChannel::Say);
	}
	P.Activity = EBSAIActivity::LoggingOut;

	// Near the player: nobody fades before his eyes, at the gate or seated; he walks to a road point out of sight and
	// goes there (piece E7).
	if (!bBeforeE7 && bHasPlayer && !bFastForwarding && FVector::Dist2D(P.Pos, PlayerPos) < Settings->NoPopRadius)
	{
		P.Area = Graph.PlaceAt(P.Pos);
		// (His way there may be searched over frames: he stands, and EndTrial decides it when it is known: walked, or the
		// gate or a seat as below; the judge's third read.)
		if (WalkOutOfSight(P, 3))
		{
			if (P.TrialKind != 3)
			{
				++P.LeaveWalks;
				++LeaversWalked;
			}
			return;
		}
	}
	LeaveByGateOrSeat(P);
}

void UBSAIPlayerSubsystem::LeaveByGateOrSeat(FBSAIPlayer& P, bool bMayWalk)
{
	// Near the gate: out through it on foot. Further away: sit down where it is and fade.
	const int32 Gate = Graph.FindPlaceIndex(Settings->LeaveByPlace);
	if (bMayWalk && Gate != INDEX_NONE && FVector::Dist2D(P.Pos, Graph.Places[Gate].Centre) < Settings->LeaveWalkDistance && Random.FRand() < 0.7f)
	{
		P.bLeavingByGate = true;
		P.Area = Gate;
		P.Pose = EBSAIPose::Standing;
		P.bMayRide = false;
		P.SpotYaw = P.Yaw;
		StartTravel(P, Graph.Places[Gate].Centre + FVector(Random.FRandRange(-60.f, 60.f), Random.FRandRange(-60.f, 60.f), 0.f), false);
		if (ABSAIPlayerController* Leaver = P.Controller.Get())
		{
			Leaver->Pose = P.Pose;
			Leaver->Activity = P.Activity;
			Leaver->Word = NAME_None;
		}
		return;
	}
	P.bLeavingByGate = false;
	P.Move = EBSAIMove::None;
	P.Phase = 2;
	P.PhaseEnd = Now + Settings->LogoutSeconds;
	P.LeaveLatest = P.PhaseEnd + 2.0 * Settings->LogoutSeconds;
	// (He sits down before he goes; on a server that has the sitting shut he stands, bSitOnServer.)
	P.Pose = PartRunsHere(EBSAIOnlinePart::Sit) ? EBSAIPose::Sitting : EBSAIPose::Standing;
	P.Target = P.Pos;
	P.TargetYaw = P.Yaw;
	P.SpotYaw = P.Yaw;
	if (ABSAIPlayerController* Controller = P.Controller.Get())
	{
		Controller->Pose = P.Pose;
		Controller->Activity = P.Activity;
	}
	static const FName SitEmote(TEXT("sit"));
	Emote(P, SitEmote, false);
}

void UBSAIPlayerSubsystem::FinishLogout(FBSAIPlayer& P, bool bQuiet)
{
	if (!P.bOnline)
	{
		return;
	}
	if (!bQuiet)
	{
		Announce(P, false);
	}
	LeaveGathering(P);
	LeaveParty(P);
	if (P.bInPlayerParty)
	{
		SetInPlayerParty(P.Id, false);
	}
	if (PendingInvite == P.Id)
	{
		PendingInvite = INDEX_NONE;
	}
	if (PendingGuildInvite == P.Id)
	{
		PendingGuildInvite = INDEX_NONE;
	}
	P.bLeavingByGate = false;
	P.bGliding = false;
	P.bStayMounted = false;
	P.Town = INDEX_NONE;
	P.TownDo = EBSAITownDo::None;
	DropTrial(P);
	ReleaseSpot(P);
	ReleaseBody(P);
	P.bOnline = false;
	P.Level = EBSAISimLevel::Offline;
	P.WantedLevel = EBSAISimLevel::Offline;
	P.Activity = EBSAIActivity::None;
	P.Move = EBSAIMove::None;
	P.Phase = 0;
	P.bWayPending = false;
	P.bMounted = false;
	P.bHasLastPos = true;
	P.OfflineUntil = Now + Settings->OfflineMinSeconds * Random.FRandRange(1.f, 2.5f);
	--OnlineCount;
	++Stats.Logouts;
	if (!bQuiet)
	{
		OnPresence.Broadcast(P.Id, false);
	}
}

int32 UBSAIPlayerSubsystem::PickLogin()
{
	// Who comes in: someone of the kind the crowd is shortest of against the roster's mix, so every part of the zone keeps its people.
	TMap<FName, int32> Online;
	TMap<FName, int32> InRoster;
	for (const FBSAIPlayer& P : Players)
	{
		++InRoster.FindOrAdd(P.Entry.Archetype);
		if (P.bOnline && P.Activity != EBSAIActivity::LoggingOut)
		{
			++Online.FindOrAdd(P.Entry.Archetype);
		}
	}
	int32 Best = INDEX_NONE;
	float BestShort = -1.e9f;
	for (const FBSAIPlayer& P : Players)
	{
		if (P.bOnline || Now < P.OfflineUntil || PlayersNames.Contains(P.Entry.Identity.Name))
		{
			continue;
		}
		const float Wanted = static_cast<float>(InRoster.FindRef(P.Entry.Archetype)) * OnlineTarget / FMath::Max(Players.Num(), 1);
		const float Short = Wanted - Online.FindRef(P.Entry.Archetype) + Random.FRandRange(0.f, 0.5f);
		if (Short > BestShort)
		{
			BestShort = Short;
			Best = P.Id;
		}
	}
	if (Best != INDEX_NONE && Settings->bVariedCrowd)
	{
		// Of that kind's heroes who may come, the one who adds most to the spread of looks of those online (never the player's body where another is to be had).
		FBSAICrowdTally Tally;
		TArray<int32> Candidates;
		for (const FBSAIPlayer& P : Players)
		{
			if (P.bOnline && P.Activity != EBSAIActivity::LoggingOut)
			{
				CountInTally(P, Tally);
			}
			// (Not one whose name a player's hero has: Login would send him away again and again, and the place stay empty.)
			else if (!P.bOnline && Now >= P.OfflineUntil && P.Entry.Archetype == Players[Best].Entry.Archetype && !PlayersNames.Contains(P.Entry.Identity.Name))
			{
				Candidates.Add(P.Id);
			}
		}
		const int32 Varied = TakeVaried(Candidates, Tally);
		Best = Varied != INDEX_NONE ? Varied : Best;
	}
	return Best;
}

void UBSAIPlayerSubsystem::UpdateComingAndGoing()
{
	int32 OnTheirWay = 0;   // a realm's: those who leave already (single player's rules below are as they were)
	if (bFillsRealm)
	{
		FollowRealPlayers();
		for (const FBSAIPlayer& P : Players)
		{
			OnTheirWay += (P.bOnline && P.Activity == EBSAIActivity::LoggingOut) ? 1 : 0;
		}
	}
	// Every few minutes one hero leaves the zone; the seat it frees is taken by someone who comes in.
	if (Now >= NextLeave)
	{
		NextLeave = Now + Random.FRandRange(ChurnMin, ChurnMax);
		TArray<int32, TInlineAllocator<128>> Staying;
		for (const FBSAIPlayer& P : Players)
		{
			if (P.bOnline && P.Activity != EBSAIActivity::LoggingOut && !P.bInPlayerParty && !P.bGliding && P.Id != PendingInvite && P.Id != PendingGuildInvite)
			{
				Staying.Add(P.Id);
			}
		}
		// (In a realm only when its number is whole and nobody is on his way out: one who gives up his seat is change enough.)
		if (Staying.Num() > 0 && OnlineCount >= OnlineTarget && (!bFillsRealm || (OnlineCount == OnlineTarget && OnTheirWay == 0)))
		{
			// Whoever wears the player's body goes first (the roster had no other of his kind when he came).
			TArray<int32, TInlineAllocator<8>> InPlayersBody;
			for (int32 Id : Staying)
			{
				if (Settings->bVariedCrowd && PlayerBodyId != INDEX_NONE && Players[Id].BodyId == PlayerBodyId)
				{
					InPlayersBody.Add(Id);
				}
			}
			BeginLogout(Players[InPlayersBody.Num() > 0 ? InPlayersBody[Random.RandRange(0, InPlayersBody.Num() - 1)] : Staying[Random.RandRange(0, Staying.Num() - 1)]]);
		}
	}

	// Someone comes in when a seat is free and the gap since the last login has passed.
	if (OnlineCount < OnlineTarget && Now >= NextLogin)
	{
		const int32 Comer = PickLogin();
		if (Comer != INDEX_NONE)
		{
			Login(Players[Comer], false);
			NextLogin = Now + Random.FRandRange(Settings->LoginGapMinSeconds, FMath::Max(Settings->LoginGapMaxSeconds, Settings->LoginGapMinSeconds));
		}
	}
	// Too many (the target was lowered): one leaves.
	else if (OnlineCount > OnlineTarget)
	{
		TArray<int32, TInlineAllocator<64>> Staying;
		for (const FBSAIPlayer& P : Players)
		{
			if (P.bOnline && P.Activity != EBSAIActivity::LoggingOut && !P.bInPlayerParty)
			{
				Staying.Add(P.Id);
			}
		}
		int32 Leaving = 0;
		for (const FBSAIPlayer& P : Players)
		{
			Leaving += (P.bOnline && P.Activity == EBSAIActivity::LoggingOut) ? 1 : 0;
		}
		if (bFillsRealm)
		{
			// Real players took their seats: as many go now as there are too many, first those whom no real player is near
			// (one without a body is seen by nobody as he goes).
			Staying.StableSort([this](int32 A, int32 B) { return !Players[A].Hero.IsValid() && Players[B].Hero.IsValid(); });
			// Who fills a real player's party goes last, when nobody else is left to go (piece Z): a realm full of real players has
			// no AI player in it. (BeginLogout takes him out of the party first.)
			for (const FBSAIPlayer& P : Players)
			{
				if (P.bOnline && P.Activity != EBSAIActivity::LoggingOut && P.bInPlayerParty)
				{
					Staying.Add(P.Id);
				}
			}
			for (int32 Index = 0; Index < Staying.Num() && OnlineCount - Leaving - Index > OnlineTarget; ++Index)
			{
				BeginLogout(Players[Staying[Index]]);
			}
		}
		else if (Staying.Num() > 0 && OnlineCount - Leaving > OnlineTarget)
		{
			BeginLogout(Players[Staying[Random.RandRange(0, Staying.Num() - 1)]]);
		}
	}
}

void UBSAIPlayerSubsystem::ComputeWanted(TArray<int32>& OutWanted) const
{
	OutWanted.Init(0, Graph.Places.Num());
	float Total = 0.f;
	for (float Share : PlaceShare)
	{
		Total += Share;
	}
	if (Total <= 0.f)
	{
		return;
	}
	for (int32 Index = 0; Index < OutWanted.Num() && Index < PlaceShare.Num(); ++Index)
	{
		OutWanted[Index] = FMath::RoundToInt32(PlaceShare[Index] / Total * OnlineCount);
	}
}

void UBSAIPlayerSubsystem::BalancePlaces()
{
	// Head counts by home against the shares; one hero moves house from the fullest place to the emptiest.
	TArray<int32> Wanted;
	ComputeWanted(Wanted);
	TArray<int32> Have;
	Have.Init(0, Graph.Places.Num());
	for (const FBSAIPlayer& P : Players)
	{
		if (P.bOnline)
		{
			const int32 Counted = (P.TravelOrder != INDEX_NONE) ? P.TravelOrder : P.Home;
			if (Have.IsValidIndex(Counted))
			{
				++Have[Counted];
			}
		}
	}
	int32 Short = INDEX_NONE;
	int32 Over = INDEX_NONE;
	for (int32 Index = 0; Index < Wanted.Num(); ++Index)
	{
		const int32 Gap = Wanted[Index] - Have[Index];
		if (Gap >= 2 && (Short == INDEX_NONE || Gap > Wanted[Short] - Have[Short])) { Short = Index; }
		if (Gap <= -2 && (Over == INDEX_NONE || Gap < Wanted[Over] - Have[Over])) { Over = Index; }
	}
	if (Short == INDEX_NONE || Over == INDEX_NONE)
	{
		return;
	}
	TArray<int32, TInlineAllocator<64>> Movers;
	for (const FBSAIPlayer& P : Players)
	{
		if (P.bOnline && P.Home == Over && P.TravelOrder == INDEX_NONE && P.Activity != EBSAIActivity::LoggingOut
			&& P.Activity != EBSAIActivity::Follow && !P.bInPlayerParty && P.Gathering == INDEX_NONE)
		{
			Movers.Add(P.Id);
		}
	}
	if (Movers.Num() == 0)
	{
		return;
	}
	FBSAIPlayer& Mover = Players[Movers[Random.RandRange(0, Movers.Num() - 1)]];
	Mover.TravelOrder = Short;
	if (Mover.Phase == 2)
	{
		Mover.PhaseEnd = FMath::Min(Mover.PhaseEnd, Now + Random.FRandRange(1.f, 6.f));
	}
}

// ------------------------------------------------------------------------------------------------ what others read

void UBSAIPlayerSubsystem::GetHeroesNear(FVector Origin, float Radius, TArray<FBSNearbyHero>& OutHeroes, bool bBodiesOnly) const
{
	OutHeroes.Reset();
	const double RadiusSquared = FMath::Square(static_cast<double>(Radius));
	for (const FBSAIPlayer& P : Players)
	{
		if (!P.bOnline || (bBodiesOnly && !P.Hero.IsValid()))
		{
			continue;
		}
		ABSHeroCharacter* Hero = P.Hero.Get();
		const FVector Location = Hero ? Hero->GetActorLocation() : P.Pos + FVector(0.f, 0.f, 92.f);
		const double DistanceSquared = FVector::DistSquared(Location, Origin);
		if (DistanceSquared > RadiusSquared)
		{
			continue;
		}
		FBSNearbyHero Near;
		Near.Id = P.Id;
		Near.Identity = P.Entry.Identity;
		Near.Location = Location;
		const float HalfHeight = Hero ? Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() : 92.f;
		Near.PlateLocation = Location + FVector(0.f, 0.f, HalfHeight + (P.bMounted ? 95.f : 28.f));
		if (const ABSAIPlayerController* SeatController = P.Controller.Get(); SeatController && SeatController->IsOnSeat())
		{
			// On a seat his head is lower and further back: his name goes with it.
			Near.PlateLocation += SeatController->GetSeatPlateOffset();
		}
		Near.bHostile = false;
		Near.bInPlayerParty = P.bInPlayerParty;
		Near.bGuildMate = !PlayerIdentity.Guild.IsEmpty() && PlayerIdentity.Guild == P.Entry.Identity.Guild;
		Near.bMounted = P.bMounted;
		Near.Level = P.Level;
		Near.Activity = P.Activity;
		Near.Distance = static_cast<float>(FMath::Sqrt(DistanceSquared));
		Near.Hero = Hero;
		OutHeroes.Add(Near);
	}
	OutHeroes.Sort([](const FBSNearbyHero& A, const FBSNearbyHero& B) { return A.Distance < B.Distance; });
}

void UBSAIPlayerSubsystem::GetMinimapPoints(FVector Origin, float Radius, TArray<FBSMinimapPoint>& OutPoints) const
{
	OutPoints.Reset();
	const double RadiusSquared = FMath::Square(static_cast<double>(Radius));
	for (const FBSAIPlayer& P : Players)
	{
		if (!P.bOnline || FVector::DistSquared2D(P.Pos, Origin) > RadiusSquared)
		{
			continue;
		}
		FBSMinimapPoint Point;
		Point.Id = P.Id;
		Point.Location = P.Pos;
		Point.Yaw = P.Yaw;
		Point.bInPlayerParty = P.bInPlayerParty;
		Point.bGuildMate = !PlayerIdentity.Guild.IsEmpty() && PlayerIdentity.Guild == P.Entry.Identity.Guild;
		Point.bMounted = P.bMounted;
		OutPoints.Add(Point);
	}
}

int32 UBSAIPlayerSubsystem::GetIdOfHero(const AActor* Hero) const
{
	// The roster's controller of that body (the one that possesses it), and its id.
	const FBSAIPlayer* Owner = Hero ? Players.FindByPredicate([Hero](const FBSAIPlayer& P) { return P.Hero.Get() == Hero; }) : nullptr;
	const ABSAIPlayerController* Controller = Owner ? Owner->Controller.Get() : nullptr;
	return (Controller && Controller->GetPawn() == Hero) ? Controller->AIPlayerId : INDEX_NONE;
}

bool UBSAIPlayerSubsystem::GetIdentity(int32 Id, FBSHeroIdentity& OutIdentity) const
{
	if (!Players.IsValidIndex(Id))
	{
		return false;
	}
	OutIdentity = Players[Id].Entry.Identity;
	return true;
}

bool UBSAIPlayerSubsystem::FindPlaceLocation(FName PlaceId, FVector& OutLocation) const
{
	if (const FBSRoutePlace* Place = Graph.FindPlace(PlaceId))
	{
		OutLocation = Place->Centre;
		return true;
	}
	return false;
}

bool UBSAIPlayerSubsystem::FindRoadPath(const FVector& From, const FVector& To, FBSRoutePath& OutPath) const
{
	OutPath.Reset();
	return Graph.Nodes.Num() > 1 && Graph.FindPath(From, To, OutPath, 150.f) && OutPath.IsValid();
}

// ------------------------------------------------------------------------------------------------ tests

void UBSAIPlayerSubsystem::FastForward(float Seconds)
{
	if (!bRunning || Seconds <= 0.f)
	{
		return;
	}
	const float Step = 0.25f;
	const double ThinkGap = 1.0 / FMath::Max(Settings->ThinkHz, 0.5f);
	int32 Steps = 0;
	bFastForwarding = true;
	PopQuietUntil = 1.e18;
	for (float Done = 0.f; Done < Seconds; Done += Step, ++Steps)
	{
		Now += Step;
		for (FBSAIPlayer& P : Players)
		{
			if (!P.bOnline)
			{
				continue;
			}
			if (Now >= P.NextThink)
			{
				P.NextThink = Now + ThinkGap;
				Think(P);
			}
			if (P.bOnline)
			{
				MoveCheap(P, Step, false);
				P.LastMove = Now;
			}
		}
		UpdateGatherings();
		UpdateParties();
		UpdateScenes();
		if (Steps % 4 == 0)
		{
			UpdateComingAndGoing();
		}
		if (Now >= NextBalance)
		{
			NextBalance = Now + Settings->BalanceSeconds;
			BalancePlaces();
		}
		if (Now >= NextTown)
		{
			NextTown = Now + Settings->TownSeconds;
			UpdateTown(false);
			SendTwinsApart();
		}
	}

	bFastForwarding = false;
	PopQuietUntil = Now + 5.0;

	// The chat keeps its own pace: its timers move with the clock, and nothing queued is said late.
	NextZoneChat += Seconds;
	NextGuildChat += Seconds;
	NextPartyChat += Seconds;
	NextInvite += Seconds;
	NextStrayWhisper += Seconds;
	PendingLines.Reset();

	// The bodies catch up with where their heroes now are.
	for (FBSAIPlayer& P : Players)
	{
		if (!P.bOnline || !P.Hero.IsValid())
		{
			continue;
		}
		FVector Ground = P.Pos;
		TraceGround(P.Pos, Ground);
		P.Pos = Ground;
		if (ABSAIPlayerController* Controller = P.Controller.Get())
		{
			if (ABSHeroCharacter* Hero = P.Hero.Get())
			{
				MountBudget = 1;
				SyncMount(P, Hero, P.bMounted);
			}
			Controller->PlaceKinematic(P.Pos, P.Yaw, FVector::ZeroVector);
			Controller->Pose = P.Pose;
			Controller->Activity = P.Activity;
		}
		P.StuckMark = P.Pos;
		P.StuckCheck = Now + 0.5;
		P.StuckSeconds = 0.f;
	}
	NextLevels = 0.0;
	UE_LOG(LogBrokenSky, Display, TEXT("AI players: fast-forwarded %.0f s (%d steps); the clock reads %.0f s"), Seconds, Steps, Now);
}

void UBSAIPlayerSubsystem::ResetStats()
{
	const FBSAIStats Old = Stats;
	Stats = FBSAIStats();
	// The counters of things that happened stay; only the timing starts again.
	Stats.StuckSteps = Old.StuckSteps;
	Stats.StuckJumps = Old.StuckJumps;
	Stats.StuckTeleports = Old.StuckTeleports;
	Stats.Mounts = Old.Mounts;
	Stats.Dismounts = Old.Dismounts;
	Stats.Logins = Old.Logins;
	Stats.Logouts = Old.Logouts;
	Stats.Greets = Old.Greets;
	Stats.Dodges = Old.Dodges;
	Stats.BodiesSpawned = Old.BodiesSpawned;
	Stats.BodiesRemoved = Old.BodiesRemoved;
	Stats.MinCliffClearance = Old.MinCliffClearance;
	Stats.MaxOffRoad = Old.MaxOffRoad;
}

void UBSAIPlayerSubsystem::LogStats(bool bReset)
{
	int32 Full = 0;
	int32 Cheap = 0;
	int32 Abstract = 0;
	int32 Awake = 0;
	for (const FBSAIPlayer& P : Players)
	{
		if (!P.bOnline) { continue; }
		Full += (P.Level == EBSAISimLevel::Full) ? 1 : 0;
		Cheap += (P.Level == EBSAISimLevel::Cheap) ? 1 : 0;
		Abstract += (P.Level == EBSAISimLevel::Abstract) ? 1 : 0;
		if (const ABSAIPlayerController* Controller = P.Controller.Get())
		{
			Awake += (P.Level == EBSAISimLevel::Full && Controller->IsPhysicsAwake()) ? 1 : 0;
		}
	}
	const double Frames = FMath::Max(Stats.Frames, 1);
	UE_LOG(LogBrokenSky, Display,
		TEXT("BSAIStats online=%d full=%d (physics awake %d) cheap=%d counted=%d | subsystem avg %.3f ms a frame (max %.3f) over %d frames: levels %.3f think %.3f full %.3f cheap %.3f counted %.3f social %.3f | frame %.2f ms (%.0f fps)"),
		OnlineCount, Full, Awake, Cheap, Abstract, Stats.TotalMs / Frames, Stats.MaxTotalMs, Stats.Frames,
		Stats.LevelsMs / Frames, Stats.ThinkMs / Frames, Stats.FullMs / Frames, Stats.CheapMs / Frames, Stats.AbstractMs / Frames, Stats.SocialMs / Frames,
		Stats.FrameMs / Frames, Stats.FrameMs > 0.0 ? 1000.0 * Frames / Stats.FrameMs : 0.0);
	UE_LOG(LogBrokenSky, Display,
		TEXT("BSAIStats per hero: full %.1f us, cheap %.1f us, counted %.1f us | worst frame by part: levels (bodies made and removed) %.2f ms, think %.2f, moving %.2f, social %.2f | bodies spawned %d removed %d | mounts %d dismounts %d | stuck: steps aside %d, jumps %d, teleports %d | nearest to a cliff edge %.0f cm, furthest off a road's edge %.0f cm | logins %d logouts %d greets %d dodges %d"),
		Full > 0 ? Stats.FullMs / Frames * 1000.0 / Full : 0.0, Cheap > 0 ? Stats.CheapMs / Frames * 1000.0 / Cheap : 0.0, Abstract > 0 ? Stats.AbstractMs / Frames * 1000.0 / Abstract : 0.0,
		Stats.MaxLevelsMs, Stats.MaxThinkMs, Stats.MaxMoveMs, Stats.MaxSocialMs,
		Stats.BodiesSpawned, Stats.BodiesRemoved, Stats.Mounts, Stats.Dismounts, Stats.StuckSteps, Stats.StuckJumps, Stats.StuckTeleports,
		Stats.MinCliffClearance > 1.e8f ? -1.f : Stats.MinCliffClearance, Stats.MaxOffRoad, Stats.Logins, Stats.Logouts, Stats.Greets, Stats.Dodges);

	// Who sits, and which emotes found a clip.
	int32 SittingPose = 0;
	int32 SeatedBodies = 0;
	for (const FBSAIPlayer& P : Players)
	{
		const ABSAIPlayerController* Controller = P.bOnline ? P.Controller.Get() : nullptr;
		SittingPose += (P.bOnline && P.Pose == EBSAIPose::Sitting) ? 1 : 0;
		SeatedBodies += (Controller && Controller->IsSeated()) ? 1 : 0;
	}
	FString ByName;
	for (const TPair<FName, int32>& Pair : EmoteClipsByName)
	{
		ByName += FString::Printf(TEXT("%s%s %d"), ByName.IsEmpty() ? TEXT("") : TEXT(", "), *Pair.Key.ToString(), Pair.Value);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIStats bodies: sitting pose %d, seated bodies %d | emote clips played %d (%s), not played %d (no clip of that name, or the body sat, rode or moved)"),
		SittingPose, SeatedBodies, EmoteClipsPlayed, ByName.IsEmpty() ? TEXT("none") : *ByName, EmoteClipsNotPlayed);
	int32 SeatsTaken = 0;
	int32 OnSeats = 0;
	int32 Gliders = 0;
	int32 GlidersWithBody = 0;
	for (const FBSAISeat& Seat : LevelSeats)
	{
		SeatsTaken += Seat.User != INDEX_NONE ? 1 : 0;
	}
	for (const FBSAIPlayer& P : Players)
	{
		const ABSAIPlayerController* Controller = P.bOnline ? P.Controller.Get() : nullptr;
		OnSeats += (Controller && Controller->IsSeatedOnSeat()) ? 1 : 0;
		Gliders += (P.bOnline && P.bGliding) ? 1 : 0;
		GlidersWithBody += (P.bOnline && P.bGliding && Controller) ? 1 : 0;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIStats seats and gliders: %d seats of the level, %d taken by an AI player (on his way or on it), %d bodies seated on one with the seat clips, at most %d taken at once | %d on the glide line, %d of them with a body and a wing; %d landed, %d ended otherwise"),
		LevelSeats.Num(), SeatsTaken, OnSeats, Stats.SeatMaxTaken, Gliders, GlidersWithBody, Stats.GlideLanded, Stats.GlideEndedOther);
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIStats thinking: since the start %d thinking steps over 50 ms and %d ticks of the crowd over 20 ms; the ways spread over frames %s: %s"),
		LongThinkSteps, LongTicks, SpreadsWays() ? TEXT("on") : TEXT("off"), *WaySearchSummary());
	if (bWatchingTicks)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIStats world ticks: %s"), *WorldTickSummary());
	}
	if (bReset)
	{
		ResetStats();
	}
}

void UBSAIPlayerSubsystem::SetSpreadWays(int32 On)
{
	SpreadWaysWord = On < 0 ? -1 : (On != 0 ? 1 : 0);
	UE_LOG(LogBrokenSky, Display, TEXT("BSAISpreadWays: the ways' searches spread over frames %s (%s)"), SpreadsWays() ? TEXT("on") : TEXT("off"),
		SpreadWaysWord < 0 ? TEXT("as the settings say") : TEXT("by the test word"));
}

bool UBSAIPlayerSubsystem::SpreadsWays() const
{
	return SpreadWaysWord < 0 ? (Settings && Settings->bSpreadWays) : SpreadWaysWord != 0;
}

void UBSAIPlayerSubsystem::MeasureFrames(float Seconds)
{
	FramesMs.Reset();
	FramesCrowdMs.Reset();
	FramesBegan = FPlatformTime::Seconds();
	FramesUntil = FramesBegan + FMath::Max(Seconds, 1.f);
	FramesLongAtStart = LongThinkSteps;
	// The world's ticks are watched for as long (on a server they are watched always: its counts begin anew here).
	ResetWorldTickWatch();
	WatchWorldTicks(true);
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIFrames: measuring each frame and the crowd's own tick for %.0f s (the ways spread over frames %s)"), Seconds, SpreadsWays() ? TEXT("on") : TEXT("off"));
}

void UBSAIPlayerSubsystem::EndFrames()
{
	FramesUntil = 0.0;
	if (FramesMs.Num() == 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSAIFrames: no frame of the crowd was measured (it did not run)"));
		if (!bServerCrowd)
		{
			WatchWorldTicks(false);
		}
		return;
	}
	TArray<float> Frames = FramesMs;
	TArray<float> Crowd = FramesCrowdMs;
	Frames.Sort();
	Crowd.Sort();
	auto At = [](const TArray<float>& Sorted, float Share) { return Sorted[FMath::Clamp(FMath::FloorToInt32(Sorted.Num() * Share), 0, Sorted.Num() - 1)]; };
	auto Over = [](const TArray<float>& Values, float Limit) { int32 Count = 0; for (const float Value : Values) { Count += Value > Limit ? 1 : 0; } return Count; };
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIFrames spread=%s seconds=%.1f frames=%d frame_median_ms=%.2f frame_p99_ms=%.2f frame_worst_ms=%.2f frames_over_33=%d frames_over_50=%d frames_over_100=%d crowd_median_ms=%.2f crowd_p99_ms=%.2f crowd_worst_ms=%.2f crowd_over_10=%d crowd_over_33=%d long_thinking_steps=%d online=%d"),
		SpreadsWays() ? TEXT("on") : TEXT("off"), FPlatformTime::Seconds() - FramesBegan, Frames.Num(), At(Frames, 0.5f), At(Frames, 0.99f), Frames.Last(),
		Over(Frames, 33.3f), Over(Frames, 50.f), Over(Frames, 100.f), At(Crowd, 0.5f), At(Crowd, 0.99f), Crowd.Last(), Over(Crowd, 10.f), Over(Crowd, 33.3f),
		LongThinkSteps - FramesLongAtStart, GetOnlineCount());
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIFrames ways: %s"), *WaySearchSummary());
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIFrames world ticks: %s"), *WorldTickSummary());
	FramesMs.Reset();
	FramesCrowdMs.Reset();
	if (!bServerCrowd)
	{
		WatchWorldTicks(false);
	}
}

// ------------------------------------------------------------------------------------------------ the world's ticks watched

void UBSAIPlayerSubsystem::WatchWorldTicks(bool bOn)
{
	if (bOn == bWatchingTicks)
	{
		return;
	}
	bWatchingTicks = bOn;
	bInWorldTick = false;
	if (bOn)
	{
		WatchHandles[0] = FWorldDelegates::OnWorldTickStart.AddUObject(this, &UBSAIPlayerSubsystem::OnWatchTickStart);
		WatchHandles[1] = FWorldDelegates::OnWorldPreActorTick.AddUObject(this, &UBSAIPlayerSubsystem::OnWatchPreActors);
		WatchHandles[2] = FWorldDelegates::OnWorldPostActorTick.AddUObject(this, &UBSAIPlayerSubsystem::OnWatchPostActors);
		WatchHandles[3] = FWorldDelegates::OnWorldTickEnd.AddUObject(this, &UBSAIPlayerSubsystem::OnWatchTickEnd);
		WatchHandles[4] = FCoreUObjectDelegates::GetPreGarbageCollectDelegate().AddUObject(this, &UBSAIPlayerSubsystem::OnWatchGcStart);
		WatchHandles[5] = FCoreUObjectDelegates::GetPostGarbageCollect().AddUObject(this, &UBSAIPlayerSubsystem::OnWatchGcEnd);
	}
	else
	{
		FWorldDelegates::OnWorldTickStart.Remove(WatchHandles[0]);
		FWorldDelegates::OnWorldPreActorTick.Remove(WatchHandles[1]);
		FWorldDelegates::OnWorldPostActorTick.Remove(WatchHandles[2]);
		FWorldDelegates::OnWorldTickEnd.Remove(WatchHandles[3]);
		FCoreUObjectDelegates::GetPreGarbageCollectDelegate().Remove(WatchHandles[4]);
		FCoreUObjectDelegates::GetPostGarbageCollect().Remove(WatchHandles[5]);
		for (FDelegateHandle& Handle : WatchHandles)
		{
			Handle.Reset();
		}
	}
}

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#include <intrin.h>
#endif

namespace
{
	/** The cycles the processor has given this thread so far; 0 where the machine does not say. */
	uint64 OwnCycles()
	{
#if PLATFORM_WINDOWS
		::ULONG64 Cycles = 0;
		return ::QueryThreadCycleTime(::GetCurrentThread(), &Cycles) ? Cycles : 0;
#else
		return 0;
#endif
	}

	/**
	 * Milliseconds between two of those counts; below 0 where one of them is missing or the clock's rate is not known yet
	 * (the first second). The count runs at the processor's steady clock, as __rdtsc does: held against GetThreadTimes
	 * over 8 s of work on the machine of the tests it was 3 % low (online piece T); that one has steps of 16 ms.
	 */
	double OwnMs(uint64 From, uint64 To)
	{
#if PLATFORM_WINDOWS
		static const uint64 StartStamp = __rdtsc();
		static const double StartSeconds = FPlatformTime::Seconds();
		const double Seconds = FPlatformTime::Seconds() - StartSeconds;
		return (From > 0 && To >= From && Seconds > 1.0) ? static_cast<double>(To - From) / (static_cast<double>(__rdtsc() - StartStamp) / Seconds) * 1000.0 : -1.0;
#else
		return -1.0;
#endif
	}
}

void UBSAIPlayerSubsystem::ResetWorldTickWatch()
{
	WatchWorkWorstMs = 0.0;
	WatchWorkLong = 0;
	WatchWorkMeasured = 0;
	WatchBeganCycles = 0;
	WatchTicks = 0;
	WatchLong = 0;
	WatchLongLines = 0;
	WatchWorstMs = 0.0;
	for (int32& Count : WatchLargest)
	{
		Count = 0;
	}
	WatchGcs = 0;
	WatchGcsOutside = 0;
	WatchGcWorstMs = 0.0;
}

void UBSAIPlayerSubsystem::OnWatchTickStart(UWorld* InWorld, ELevelTick, float)
{
	if (InWorld != GetWorld())
	{
		return;
	}
	bInWorldTick = true;
	WatchBegan = FPlatformTime::Seconds();
	if (bServerCrowd)
	{
		// The thread's own work from the last tick's start to this one's: the tick, and all the engine does between two.
		const uint64 Cycles = OwnCycles();
		const double WorkMs = OwnMs(WatchBeganCycles, Cycles);
		WatchBeganCycles = Cycles;
		if (WorkMs >= 0.0)
		{
			++WatchWorkMeasured;
			WatchWorkWorstMs = FMath::Max(WatchWorkWorstMs, WorkMs);
			WatchWorkLong += WorkMs > 50.0 ? 1 : 0;
		}
	}
	WatchPreActors = 0.0;
	WatchPostActors = 0.0;
	WatchTickGcMs = 0.0;
	WatchGcByPart[0] = WatchGcByPart[1] = WatchGcByPart[2] = 0.0;
	WatchGcInCrowdMs = 0.0;
	WatchTickCrowdMs = 0.0;
	WatchTickBodies = 0;
	WatchCrowdPart = -1;
}

void UBSAIPlayerSubsystem::OnWatchPreActors(UWorld* InWorld, ELevelTick, float)
{
	if (bInWorldTick && InWorld == GetWorld())
	{
		WatchPreActors = FPlatformTime::Seconds();
	}
}

void UBSAIPlayerSubsystem::OnWatchPostActors(UWorld* InWorld, ELevelTick, float)
{
	if (bInWorldTick && InWorld == GetWorld())
	{
		WatchPostActors = FPlatformTime::Seconds();
	}
}

void UBSAIPlayerSubsystem::OnWatchGcStart()
{
	// (The engine collects garbage on the game thread: these two calls come from there, one before and one after.)
	WatchGcBegan = FPlatformTime::Seconds();
	WatchGcStartPart = !bInWorldTick ? -1 : (WatchPostActors > 0.0 ? 2 : (WatchPreActors > 0.0 ? 1 : 0));
}

void UBSAIPlayerSubsystem::OnWatchGcEnd()
{
	if (WatchGcBegan <= 0.0)
	{
		return;
	}
	const double End = FPlatformTime::Seconds();
	const double Ms = (End - WatchGcBegan) * 1000.0;
	++WatchGcs;
	WatchGcWorstMs = FMath::Max(WatchGcWorstMs, Ms);
	if (bInWorldTick && WatchGcStartPart >= 0)
	{
		// Each collection in the part it began in; one inside the crowd's own tick is taken out of the crowd's share.
		WatchTickGcMs += Ms;
		WatchGcByPart[WatchGcStartPart] += Ms;
		if (bInCrowdTick)
		{
			WatchGcInCrowdMs += (End - FMath::Max(WatchGcBegan, WatchCrowdBegan)) * 1000.0;
		}
	}
	else
	{
		++WatchGcsOutside;
	}
	WatchGcBegan = 0.0;
}

void UBSAIPlayerSubsystem::OnWatchTickEnd(UWorld* InWorld, ELevelTick, float)
{
	if (!bInWorldTick || InWorld != GetWorld())
	{
		return;
	}
	bInWorldTick = false;
	const double End = FPlatformTime::Seconds();
	const double TotalMs = (End - WatchBegan) * 1000.0;
	++WatchTicks;
	WatchWorstMs = FMath::Max(WatchWorstMs, TotalMs);
	if (TotalMs <= 33.3)
	{
		return;
	}
	++WatchLong;
	// The tick's three parts as the engine's own marks divide it: before the actors' ticks (the network's receiving is
	// there), the actors' and the subsystems' ticks, and after them (the network's sending is there). The crowd's own tick
	// and the garbage collected are taken out of the part they fell in, so that each is counted once.
	double Parts[3] = {
		WatchPreActors > 0.0 ? (WatchPreActors - WatchBegan) * 1000.0 : 0.0,
		(WatchPreActors > 0.0 && WatchPostActors > 0.0) ? (WatchPostActors - WatchPreActors) * 1000.0 : 0.0,
		WatchPostActors > 0.0 ? (End - WatchPostActors) * 1000.0 : TotalMs };
	const double Raw[3] = { Parts[0], Parts[1], Parts[2] };
	// (The crowd's own without the garbage collected inside it; each part without the crowd's and the garbage in it.)
	const double CrowdOwn = FMath::Max(WatchTickCrowdMs - WatchGcInCrowdMs, 0.0);
	if (WatchCrowdPart >= 0)
	{
		Parts[WatchCrowdPart] = FMath::Max(Parts[WatchCrowdPart] - CrowdOwn, 0.0);
	}
	for (int32 Part = 0; Part < 3; ++Part)
	{
		Parts[Part] = FMath::Max(Parts[Part] - WatchGcByPart[Part], 0.0);
	}
	// The largest of: the crowd, garbage, the other actors and subsystems, before the actors, after the actors.
	const double Shares[5] = { CrowdOwn, WatchTickGcMs, Parts[1], Parts[0], Parts[2] };
	int32 Largest = 0;
	for (int32 Index = 1; Index < 5; ++Index)
	{
		Largest = Shares[Index] > Shares[Largest] ? Index : Largest;
	}
	++WatchLargest[Largest];
	if (WatchLongLines < 80)
	{
		++WatchLongLines;
		const double WorkMs = bServerCrowd ? OwnMs(WatchBeganCycles, OwnCycles()) : -1.0;
		const FString Work = !bServerCrowd ? FString() : WorkMs < 0.0 ? FString(TEXT("; the thread's own work not measured")) : FString::Printf(TEXT("; the thread's own work %.1f ms"), WorkMs);
		static const TCHAR* Names[5] = { TEXT("the crowd's own"), TEXT("garbage"), TEXT("the other actors and subsystems"), TEXT("before the actors"), TEXT("after the actors") };
		UE_LOG(LogBrokenSky, Display, TEXT("AI players: a long world tick of %.1f ms: before the actors' ticks %.1f ms, the actors' and subsystems' ticks %.1f ms, after them %.1f ms; the crowd's own %.1f ms (%d bodies made), garbage collected %.1f ms; the largest part: %s%s"),
			TotalMs, Raw[0], Raw[1], Raw[2], CrowdOwn, WatchTickBodies, WatchTickGcMs, Names[Largest], *Work);
	}
}

FString UBSAIPlayerSubsystem::WorldTickSummary() const
{
	const FString Work = !bServerCrowd ? FString() : FString::Printf(TEXT("; the thread's own work from one tick's start to the next over 50 ms %d times, the most %.1f ms, measured %d times"),
		WatchWorkLong, WatchWorkWorstMs, WatchWorkMeasured);
	return FString::Printf(TEXT("world ticks watched %d, the longest %.1f ms, over 33.3 ms %d (the largest part of them: the crowd's own %d, garbage %d, the other actors and subsystems %d, before the actors %d, after the actors %d); garbage collected %d times (the longest %.1f ms), %d of them outside a world tick%s"),
		WatchTicks, WatchWorstMs, WatchLong, WatchLargest[0], WatchLargest[1], WatchLargest[2], WatchLargest[3], WatchLargest[4], WatchGcs, WatchGcWorstMs, WatchGcsOutside, *Work);
}

int32 UBSAIPlayerSubsystem::LogMounts(int32* OutChecked) const
{
	// The stable's mounts in its own order, then "no mount of his own" (the design names none: he takes the default).
	const UBSGameSettings* Game = UBSGameSettings::Get();
	TArray<FName> Ids;
	for (const FBSMountSpec& Spec : Game->Mounts)
	{
		Ids.Add(Spec.Id);
	}
	TMap<FName, int32> Roster;
	TMap<FName, int32> Online;
	TMap<FName, int32> Riding;
	int32 NoMount = 0;
	int32 NoMountOnline = 0;
	int32 Checked = 0;
	int32 Wrong = 0;
	for (const FBSAIPlayer& P : Players)
	{
		const bool bOwn = !P.Entry.MountId.IsNone();
		NoMount += bOwn ? 0 : 1;
		NoMountOnline += (!bOwn && P.bOnline) ? 1 : 0;
		if (bOwn)
		{
			++Roster.FindOrAdd(P.Entry.MountId);
			Online.FindOrAdd(P.Entry.MountId) += P.bOnline ? 1 : 0;
		}
		if (!P.bOnline || !P.bMounted)
		{
			continue;
		}
		++Riding.FindOrAdd(P.MountId);
		// A rider with a body: what is under him, by the mount component's own word and by the mesh it wears.
		const ABSHeroCharacter* Hero = P.Hero.Get();
		const UBSMountComponent* Mount = Hero ? Hero->GetMountComponent() : nullptr;
		if (!Mount || !Mount->HasMount())
		{
			continue;
		}
		++Checked;
		const FBSMountSpec* Wanted = Game->FindMount(P.MountId);
		const USkeletalMeshComponent* Body = Mount->GetMountMesh();
		const USkeletalMesh* Worn = Body ? Body->GetSkeletalMeshAsset() : nullptr;
		const bool bRightId = Mount->GetSpec().Id == P.MountId && (P.Entry.MountId.IsNone() || P.Entry.MountId == P.MountId);
		const bool bRightMesh = Wanted && Worn && Wanted->Mesh.GetAssetName() == Worn->GetName();
		if (!bRightId || !bRightMesh)
		{
			++Wrong;
			UE_LOG(LogBrokenSky, Error, TEXT("BSAIMounts: %s is given %s by the design and sits on %s (mesh %s)"), *P.Entry.Identity.Name,
				P.Entry.MountId.IsNone() ? TEXT("no mount of his own") : *P.Entry.MountId.ToString(), *Mount->GetSpec().Id.ToString(), *GetNameSafe(Worn));
		}
	}
	FString Line;
	for (const FName Id : Ids)
	{
		Line += FString::Printf(TEXT("%s%s %d of the roster, %d in the zone now, %d in the saddle"), Line.IsEmpty() ? TEXT("") : TEXT(" | "), *Id.ToString(), Roster.FindRef(Id), Online.FindRef(Id), Riding.FindRef(Id));
	}
	for (const TPair<FName, int32>& Pair : Roster)
	{
		if (!Ids.Contains(Pair.Key))
		{
			Line += FString::Printf(TEXT(" | %s %d of the roster, NOT IN THE STABLE"), *Pair.Key.ToString(), Pair.Value);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIMounts: %s | no mount of his own (rides the default, %s) %d of the roster, %d in the zone now"), *Line, *Game->DefaultMountId.ToString(), NoMount, NoMountOnline);
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIMounts: %d riders with a body looked at: %d sit on the mount the design gives them, %d on another"), Checked, Checked - Wrong, Wrong);
	if (OutChecked)
	{
		*OutChecked = Checked;
	}
	return Wrong;
}

int32 UBSAIPlayerSubsystem::SaddleNear(int32 Count, FName MountId, const FVector* From, TArray<int32>* OutWho)
{
	const ACharacter* Player = PlayerHero.Get();
	if (!Player && !From)
	{
		return 0;
	}
	TArray<FBSAIPlayer*> Near;
	for (FBSAIPlayer& P : Players)
	{
		if (P.bOnline && P.Hero.IsValid() && P.Phase == 2 && P.Move == EBSAIMove::None && !P.bGliding && !P.bStayMounted && !P.MountId.IsNone() && P.Pose != EBSAIPose::Sitting
			&& P.Gathering == INDEX_NONE && (MountId.IsNone() || P.MountId == MountId)
			&& !(From && IsSmallTop(P.Pos)))   // (online: one who stands on the fountain's rim is put off it as he rides, and off his mount: lane online's run of 12 Dec)
		{
			Near.Add(&P);
		}
	}
	const FVector Eye = From ? *From : Player->GetActorLocation();
	Near.Sort([Eye](const FBSAIPlayer& A, const FBSAIPlayer& B) { return FVector::DistSquared2D(A.Pos, Eye) < FVector::DistSquared2D(B.Pos, Eye); });
	Near.SetNum(FMath::Min(Near.Num(), FMath::Max(Count, 0)));
	for (FBSAIPlayer* P : Near)
	{
		if (OutWho)
		{
			OutWho->Add(P->Id);
		}
		P->bStayMounted = true;
		// Long enough at his place for a test to look at him.
		P->PhaseEnd = FMath::Max(P->PhaseEnd, Now + 120.0);
	}
	return Near.Num();
}

bool UBSAIPlayerSubsystem::FindNearestRider(FName MountId, FVector& OutFeet, float& OutYaw, FString& OutName, FName& OutMount) const
{
	const ACharacter* Player = PlayerHero.Get();
	double BestSquared = TNumericLimits<double>::Max();
	bool bFound = false;
	for (const FBSAIPlayer& P : Players)
	{
		const ABSAIPlayerController* Controller = P.bOnline ? P.Controller.Get() : nullptr;
		const ABSHeroCharacter* Hero = P.Hero.Get();
		if (!Player || !Controller || !Hero || !Hero->GetMountComponent()->IsMounted() || (!MountId.IsNone() && Hero->GetMountComponent()->GetSpec().Id != MountId))
		{
			continue;
		}
		const double Squared = FVector::DistSquared2D(Hero->GetActorLocation(), Player->GetActorLocation());
		if (Squared < BestSquared)
		{
			BestSquared = Squared;
			OutFeet = Controller->GetFeet();
			OutYaw = static_cast<float>(Hero->GetActorRotation().Yaw);
			OutName = P.Entry.Identity.Name;
			OutMount = Hero->GetMountComponent()->GetSpec().Id;
			bFound = true;
		}
	}
	return bFound;
}

void UBSAIPlayerSubsystem::LogPopulation() const
{
	int32 ByLevel[4] = { 0, 0, 0, 0 };
	int32 ByActivity[14] = { 0 };
	TMap<FName, int32> ByRegion;
	TMap<FName, int32> ByKind;
	int32 Moving = 0;
	int32 Mounted = 0;
	int32 InParty = 0;
	int32 Sitting = 0;
	TArray<int32> AtHome;
	TArray<int32> AtPlace;
	AtHome.Init(0, Graph.Places.Num());
	AtPlace.Init(0, Graph.Places.Num());
	for (const FBSAIPlayer& P : Players)
	{
		if (!P.bOnline) { continue; }
		++ByLevel[static_cast<int32>(P.Level)];
		++ByActivity[FMath::Clamp(static_cast<int32>(P.Activity), 0, 13)];
		++ByKind.FindOrAdd(P.Entry.Archetype);
		Moving += (P.Move != EBSAIMove::None && P.Speed > 20.f) ? 1 : 0;
		Mounted += P.bMounted ? 1 : 0;
		InParty += (P.Party != INDEX_NONE || P.bInPlayerParty) ? 1 : 0;
		Sitting += (P.Pose == EBSAIPose::Sitting) ? 1 : 0;
		if (AtHome.IsValidIndex(P.Home)) { ++AtHome[P.Home]; }
		const int32 Here = Graph.PlaceAt(P.Pos);
		if (AtPlace.IsValidIndex(Here) && FVector::Dist2D(Graph.Places[Here].Centre, P.Pos) <= Graph.Places[Here].Radius * 1.2f) { ++AtPlace[Here]; }
		if (AtPlace.IsValidIndex(Here)) { ++ByRegion.FindOrAdd(Graph.Places[Here].Region.IsNone() ? FName(TEXT("zone")) : Graph.Places[Here].Region); }
	}
	int32 ActiveParties = 0;
	for (const FBSAIParty& Party : Parties) { ActiveParties += Party.bActive ? 1 : 0; }
	int32 ActiveGatherings = 0;
	int32 Talkers = 0;
	for (const FBSAIGathering& Gathering : Gatherings)
	{
		if (Gathering.bActive) { ++ActiveGatherings; Talkers += Gathering.Members.Num(); }
	}

	UE_LOG(LogBrokenSky, Display, TEXT("BSAIPopulation online=%d of %d wanted (roster %d) | full=%d cheap=%d counted=%d | moving=%d mounted=%d sitting=%d | parties=%d (heroes in a party %d, with the player %d) | circles=%d (talkers %d) | clock %.0f s"),
		OnlineCount, OnlineTarget, Players.Num(), ByLevel[0], ByLevel[1], ByLevel[2], Moving, Mounted, Sitting, ActiveParties, InParty, PlayerParty.Members.Num(), ActiveGatherings, Talkers, Now);

	FString Activities;
	for (int32 Index = 1; Index < 14; ++Index)
	{
		if (ByActivity[Index] > 0)
		{
			Activities += FString::Printf(TEXT("%s=%d "), ActivityWord(static_cast<EBSAIActivity>(Index)), ByActivity[Index]);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIPopulation doing: %s"), *Activities);
	FString Regions;
	for (const TPair<FName, int32>& Pair : ByRegion)
	{
		Regions += FString::Printf(TEXT("%s=%d "), *Pair.Key.ToString(), Pair.Value);
	}
	FString Kinds;
	for (const TPair<FName, int32>& Pair : ByKind)
	{
		Kinds += FString::Printf(TEXT("%s=%d "), *Pair.Key.ToString(), Pair.Value);
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIPopulation by region (nearest place): %s| by kind: %s"), *Regions, *Kinds);

	TArray<int32> Wanted;
	ComputeWanted(Wanted);
	FString PlacesText;
	for (int32 Index = 0; Index < Graph.Places.Num(); ++Index)
	{
		if (Wanted[Index] > 0)
		{
			PlacesText += FString::Printf(TEXT("%s: lives %d of %d wanted, there now %d | "), *Graph.Places[Index].Id.ToString(), AtHome[Index], Wanted[Index], AtPlace[Index]);
		}
		else if (AtPlace[Index] > 0)
		{
			PlacesText += FString::Printf(TEXT("%s %d | "), *Graph.Places[Index].Id.ToString(), AtPlace[Index]);
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSAIPopulation places: %s"), *PlacesText);
}

void UBSAIPlayerSubsystem::LogChatReport(float WindowSeconds) const
{
	const UBSChatSubsystem* Chat = UBSChatSubsystem::Get(this);
	const UWorld* World = GetWorld();
	if (!Chat || !World)
	{
		return;
	}
	const float NowSeconds = static_cast<float>(World->GetTimeSeconds());
	const float From = NowSeconds - WindowSeconds;
	int32 ByChannel[7] = { 0 };
	TMap<FString, int32> Texts;
	float LastZone = -1.f;
	float MinZoneGap = 1.e9f;
	float MaxZoneGap = 0.f;
	float FirstZone = -1.f;
	int32 Total = 0;
	for (const FBSChatMessage& Message : Chat->GetHistory())
	{
		if (Message.WorldSeconds < From)
		{
			continue;
		}
		++Total;
		++ByChannel[FMath::Clamp(static_cast<int32>(Message.Channel), 0, 6)];
		if (Message.Channel != EBSChatChannel::System && Message.Channel != EBSChatChannel::Emote)
		{
			++Texts.FindOrAdd(Message.Text);
		}
		if (Message.Channel == EBSChatChannel::Zone)
		{
			if (LastZone >= 0.f)
			{
				MinZoneGap = FMath::Min(MinZoneGap, Message.WorldSeconds - LastZone);
				MaxZoneGap = FMath::Max(MaxZoneGap, Message.WorldSeconds - LastZone);
			}
			else
			{
				FirstZone = Message.WorldSeconds;
			}
			LastZone = Message.WorldSeconds;
		}
	}
	int32 Repeats = 0;
	FString Worst;
	int32 WorstCount = 1;
	for (const TPair<FString, int32>& Pair : Texts)
	{
		Repeats += Pair.Value - 1;
		if (Pair.Value > WorstCount)
		{
			WorstCount = Pair.Value;
			Worst = Pair.Key;
		}
	}
	const int32 Zone = ByChannel[static_cast<int32>(EBSChatChannel::Zone)];
	const float ZoneGap = Zone > 1 ? (LastZone - FirstZone) / (Zone - 1) : 0.f;
	UE_LOG(LogBrokenSky, Display,
		TEXT("BSAIChatReport last %.0f s: %d messages | say %d zone %d guild %d party %d whisper %d system %d emote %d | zone gap avg %.1f s, shortest %.1f s, longest %.1f s (wanted %.1f to %.1f s at %d online of %d) | texts said twice or more: %d%s | times someone stayed silent rather than repeat a line: %d | out of earshot: %d"),
		WindowSeconds, Total, ByChannel[0], ByChannel[1], ByChannel[2], ByChannel[3], ByChannel[4], ByChannel[5], ByChannel[6],
		ZoneGap, Zone > 1 ? MinZoneGap : 0.f, MaxZoneGap, Settings->ZoneChatMinGap, Settings->ZoneChatMaxGap, OnlineCount, Settings->ZoneChatFullPopulation,
		Repeats, Repeats > 0 ? *FString::Printf(TEXT(" (worst: \"%s\" x%d)"), *Worst, WorstCount) : TEXT(""),
		Lines.GetForcedRepeats(), Chat->GetUnheardCount());
}

// ------------------------------------------------------------------------------------------------ debug drawing

void UBSAIPlayerSubsystem::DrawDebug()
{
	const UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	const FVector Eye = bHasPlayer ? PlayerPos : FVector::ZeroVector;
	const double ReachSquared = FMath::Square(static_cast<double>(Settings->DebugDrawRadius));
	const FVector Lift(0.f, 0.f, 12.f);

	for (const FBSRouteEdge& Edge : Graph.Edges)
	{
		const FVector& A = Graph.Nodes[Edge.A].Pos;
		const FVector& B = Graph.Nodes[Edge.B].Pos;
		if (FVector::DistSquared2D(A, Eye) > ReachSquared && FVector::DistSquared2D(B, Eye) > ReachSquared)
		{
			continue;
		}
		const FColor Colour = Edge.bRide ? FColor(60, 200, 90) : (Edge.Kind == EBSRouteKind::Link ? FColor(140, 140, 140) : FColor(230, 200, 60));
		DrawDebugLine(World, A + Lift, B + Lift, Colour, false, -1.f, 0, 6.f);
		// The edges of what a hero may use.
		const FVector Side = FVector::CrossProduct(FVector::UpVector, (B - A).GetSafeNormal2D()) * Edge.HalfWidth;
		DrawDebugLine(World, A + Lift + Side, B + Lift + Side, FColor(60, 110, 70), false, -1.f, 0, 1.5f);
		DrawDebugLine(World, A + Lift - Side, B + Lift - Side, FColor(60, 110, 70), false, -1.f, 0, 1.5f);
	}
	for (const FBSRouteGraph::FCliffSegment& Cliff : Graph.Cliffs)
	{
		const FVector A(Cliff.A.X, Cliff.A.Y, Eye.Z + 15.0);
		const FVector B(Cliff.B.X, Cliff.B.Y, Eye.Z + 15.0);
		if (FVector::DistSquared2D(A, Eye) <= ReachSquared)
		{
			DrawDebugLine(World, A, B, FColor(230, 50, 40), false, -1.f, 0, 8.f);
		}
	}
	for (const FBSRouteSpot& Spot : Graph.Spots)
	{
		if (FVector::DistSquared2D(Spot.Pos, Eye) > ReachSquared)
		{
			continue;
		}
		static const FName GatherKind(TEXT("gather"));
		// (Black: closed for good, beyond a cliff's edge or where no flood reached it; SettleSpot.)
		const FColor Colour = Spot.User == -2 ? FColor(15, 15, 15) : Spot.Kind == GatherKind ? FColor(200, 90, 220) : (Spot.bSit ? FColor(70, 160, 240)
			: (Spot.User != INDEX_NONE ? FColor(240, 240, 240) : FColor(120, 120, 120)));
		const FVector Face = FRotator(0.f, Spot.Yaw, 0.f).RotateVector(FVector(45.f, 0.f, 0.f));
		DrawDebugLine(World, Spot.Pos + Lift, Spot.Pos + Lift + Face, Colour, false, -1.f, 0, 3.f);
		DrawDebugPoint(World, Spot.Pos + Lift, 7.f, Colour, false, -1.f);
	}
	for (const FBSRoutePlace& Place : Graph.Places)
	{
		if (FVector::DistSquared2D(Place.Centre, Eye) <= ReachSquared)
		{
			DrawDebugCircle(World, Place.Centre + Lift, Place.Radius, 48, FColor(90, 150, 230), false, -1.f, 0, 3.f, FVector(1.f, 0.f, 0.f), FVector(0.f, 1.f, 0.f), false);
		}
	}

	// A mark under everyone in the saddle (mounts have no mesh yet) and a dot for everyone with no body.
	for (const FBSAIPlayer& P : Players)
	{
		if (!P.bOnline || FVector::DistSquared2D(P.Pos, Eye) > ReachSquared)
		{
			continue;
		}
		if (P.bMounted && P.Hero.IsValid())
		{
			DrawDebugBox(World, P.Pos + FVector(0.f, 0.f, 60.f), FVector(95.f, 32.f, 55.f), FQuat(FRotator(0.f, P.Yaw, 0.f)), FColor(150, 95, 40), false, -1.f, 0, 5.f);
		}
		if (!P.Hero.IsValid())
		{
			DrawDebugPoint(World, P.Pos + FVector(0.f, 0.f, 100.f), 9.f, FColor(250, 140, 30), false, -1.f);
		}
		if (Now < P.LookUntil && P.Hero.IsValid())
		{
			DrawDebugLine(World, P.Pos + FVector(0.f, 0.f, 165.f), P.LookAt, FColor(250, 250, 90), false, -1.f, 0, 2.f);
		}
	}

	// Labels over heads, twice a second.
	if (Now >= NextDebugLabels)
	{
		NextDebugLabels = Now + 0.5;
		for (const FBSAIPlayer& P : Players)
		{
			ABSHeroCharacter* Hero = P.Hero.Get();
			if (!P.bOnline || !Hero || FVector::DistSquared2D(P.Pos, Eye) > ReachSquared)
			{
				continue;
			}
			const FBSHeroIdentity& Who = P.Entry.Identity;
			FString Label = Who.Guild.IsEmpty() ? Who.Name : FString::Printf(TEXT("%s <%s>"), *Who.Name, *Who.Guild);
			const bool bThere = (P.Move == EBSAIMove::None && P.Phase == 2);
			Label += FString::Printf(TEXT("\n%d %s | %s%s | %s"), Who.Level, *Who.ClassId.ToString(), (bThere && !P.Word.IsNone()) ? *P.Word.ToString() : ActivityWord(P.Activity),
				P.bMounted ? TEXT(" riding") : (P.Pose == EBSAIPose::Sitting ? TEXT(" sitting") : (P.Pose == EBSAIPose::Talking ? TEXT(" talking") : TEXT(""))), LevelLetter(P.Level));
			const FColor Colour = P.bInPlayerParty ? FColor(90, 170, 255) : (P.Party != INDEX_NONE ? FColor(150, 220, 255) : (P.Level == EBSAISimLevel::Full ? FColor::White : FColor(190, 190, 190)));
			DrawDebugString(World, FVector(0.f, 0.f, Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 45.f), Label, Hero, Colour, 0.6f, true, 1.f);
		}
	}
}

// ------------------------------------------------------------------------------------------------ a test's "before"

bool FBSAIBefore::Is()
{
	static const bool bBefore = FParse::Param(FCommandLine::Get(), TEXT("BSAIBefore"));
	return bBefore;
}

void FBSAIBefore::Apply()
{
	static bool bApplied = false;
	if (bApplied || !Is())
	{
		return;
	}
	bApplied = true;
	UBSAIPlayerSettings* Ai = GetMutableDefault<UBSAIPlayerSettings>();
	Ai->NeverGroundMeshes.Reset();
	Ai->WayBodyRoom = 0.f;
	Ai->WallKeepOff = 110.f;
	Ai->MovedOutElbowRoom = Ai->WallElbowRoom;
	Ai->GatewayClear = 0.f;
	Ai->bCheapCarry = false;
	UBSAnimCostSettings* Cost = GetMutableDefault<UBSAnimCostSettings>();
	Cost->EveryFrameWithin = 238.f;
	Cost->SecondFrameWithin = 336.f;
	UE_LOG(LogBrokenSky, Display, TEXT("AI players: -BSAIBefore: the AI runs as it was until 2 Dec 2026 (a test's before; never in play)"));
}
