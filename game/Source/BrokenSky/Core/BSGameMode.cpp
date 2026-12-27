#include "BSGameMode.h"
#include "BrokenSky.h"
#include "BSGameSettings.h"
#include "BSGameState.h"
#include "BSHeroCharacter.h"
#include "BSHeroWay.h"
#include "BSNet.h"
#include "BSNetPlayerComponent.h"
#include "BSNetRealm.h"
#include "BSNetSettings.h"
#include "BSNetSpots.h"
#include "BSPlayerController.h"
#include "BSPlayerState.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "GameFramework/PlayerState.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
#include "TimerManager.h"

ABSGameMode::ABSGameMode()
{
	DefaultPawnClass = ABSHeroCharacter::StaticClass();
	PlayerControllerClass = ABSPlayerController::StaticClass();
	GameStateClass = ABSGameState::StaticClass();
	PlayerStateClass = ABSPlayerState::StaticClass();
}

void ABSGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	if (GEngine && FBSNet::IsDedicatedServer(GetWorld()))
	{
		// Warnings of the engine's that a client can make it write as often as he sends: a move older than the last one, a
		// call that names a thing the server has not. No honest run has them, and they would fill a server's disk (piece X).
		GEngine->Exec(GetWorld(), TEXT("Log LogNetPlayerMovement Error"));
		GEngine->Exec(GetWorld(), TEXT("Log LogNetPackageMap Error"));
	}
	if (IsRunningDedicatedServer())
	{
		// A dedicated server shows nobody: it loads no bodies, mounts or gear (online, stage 1, step 9).
		UE_LOG(LogBrokenSky, Display, TEXT("Bodies and mounts: none loaded, this is a dedicated server"));
		return;
	}
	const double Started = FPlatformTime::Seconds();
	const int32 Missing = UBSGameSettings::Get()->LoadBodiesAndMounts(PreloadedBodies);
	UE_LOG(LogBrokenSky, Display, TEXT("Bodies and mounts: %d loaded before play in %.0f ms%s"), PreloadedBodies.Num(),
		(FPlatformTime::Seconds() - Started) * 1000.0, Missing > 0 ? *FString::Printf(TEXT(", %d named in the config did not load"), Missing) : TEXT(""));
}

void ABSGameMode::InitGameState()
{
	Super::InitGameState();
	ABSGameState* State = GetGameState<ABSGameState>();
	if (State && !FBSNet::IsSinglePlayer(GetWorld()))
	{
		FString Realm = TEXT("Local");
		FParse::Value(FCommandLine::Get(), TEXT("BSRealm="), Realm);
		State->RealmName = Realm;
		UE_LOG(LogBrokenSky, Display, TEXT("Online: this server is the realm '%s'. The single-player rules (AI players, creatures, people, quests, traders, the save) stand still here in stage 1."), *Realm);
	}
}

void ABSGameMode::BeginPlay()
{
	Super::BeginPlay();
	GetWorldTimerManager().SetTimer(EngineListsTimer, this, &ABSGameMode::EmptyEngineLists, 5.0f, true);
}

void ABSGameMode::EmptyEngineLists()
{
	UWorld* World = GetWorld();
	// The physics thread hands over the places of the bodies that were just teleported, once a step, and the engine takes them
	// from the queue only when it replicates a simulated body. No actor of this game does that, so the queue grew by 2 MB a
	// minute and stayed. To ask for nobody's place takes everything from it and registers nothing.
	if (FPhysScene* Physics = World->GetPhysicsScene())
	{
		int32 Frame = 0;
		Physics->GetStateFromReplicationCache(Chaos::FPhysicsObjectHandle(nullptr), Frame);
	}
	// For each connection the engine writes down how long every actor waited for its turn. It is meant for a program that reads
	// and clears it, and here there is none: 1.5 MB a minute with sixteen players.
	if (const UNetDriver* Driver = World->GetNetDriver())
	{
		for (UNetConnection* Connection : Driver->ClientConnections)
		{
			if (Connection)
			{
				Connection->ResetActorsStarvedByClassTimeMap();
			}
		}
	}
}

void ABSGameMode::PreLoginAsync(const FString& Options, const FString& Address, const FUniqueNetIdRepl& UniqueId, const FOnPreLoginCompleteDelegate& OnComplete)
{
	UBSNetRealm* Realm = UBSNetRealm::Get(this);
	if (!Realm)
	{
		Super::PreLoginAsync(Options, Address, UniqueId, OnComplete);
		return;
	}
	FString Refusal;
	PreLogin(Options, Address, UniqueId, Refusal);
	if (!Refusal.IsEmpty())
	{
		OnComplete.ExecuteIfBound(Refusal);
		return;
	}
	Realm->Admit(Options, Address, OnComplete);
}

FString ABSGameMode::InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal)
{
	const int32 Limit = ABSGameState::Rule(this, TEXT("players"), 0);
	if (Limit > 0 && GetNetMode() == NM_DedicatedServer && GetNumPlayers() >= Limit)
		return TEXT("Realm full");
	const FString Refusal = Super::InitNewPlayer(NewPlayerController, UniqueId, Options, Portal);
	if (NewPlayerController && !FBSNet::IsSinglePlayer(GetWorld()))
	{
		// (The name a client comes with is its computer's, and the engine sends a player's name to every other player. His
		// hero's name takes its place: ABSPlayerState::SetHero.)
		ChangeName(NewPlayerController, TEXT("Player"), false);
	}
	UBSNetRealm* Realm = UBSNetRealm::Get(this);
	return Realm && Refusal.IsEmpty() ? Realm->Bind(NewPlayerController, Options) : Refusal;
}

void ABSGameMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	if (!FBSNet::IsSinglePlayer(GetWorld()))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Online: a player joined, %d in the realm now"), GetNumPlayers());
	}
}

bool ABSGameMode::AllowCheats(APlayerController* P)
{
#if BS_PUBLIC_BUILD
	return false;
#else
	return Super::AllowCheats(P);
#endif
}

bool ABSGameMode::AllowPausing(APlayerController* PC)
{
	return FBSNet::IsSinglePlayer(GetWorld()) && Super::AllowPausing(PC);
}

void ABSGameMode::Logout(AController* Exiting)
{
	if (!FBSNet::IsSinglePlayer(GetWorld()))
	{
		const ABSPlayerState* State = Exiting ? Exiting->GetPlayerState<ABSPlayerState>() : nullptr;
		UE_LOG(LogBrokenSky, Display, TEXT("Online: %s left, %d in the realm now"), (State && State->HasHero()) ? *State->GetHero().Name : TEXT("a player"), FMath::Max(GetNumPlayers() - 1, 0));
		if (UBSNetPlayerComponent* Player = Exiting ? Exiting->FindComponentByClass<UBSNetPlayerComponent>() : nullptr)
		{
			Player->TellRefusals();
		}
	}
	Super::Logout(Exiting);
}

AActor* ABSGameMode::ChoosePlayerStart_Implementation(AController* Player)
{
	if (AActor* Start = Super::ChoosePlayerStart_Implementation(Player))
	{
		return Start;
	}
	// The engine passes over a start with no room on it and close by, and then takes the world's origin, which lies under the
	// ground: the fourteenth of sixteen players who came within half a minute stood there for an hour (piece V).
	const TActorIterator<APlayerStart> First(GetWorld());
	if (!First)
	{
		return nullptr;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("The player start is crowded: the hero gets a spot near it"));
	return *First;
}

FVector ABSGameMode::FreeSpotNear(const FVector& Start, float Yaw) const
{
	const ACharacter* Shape = DefaultPawnClass ? Cast<ACharacter>(DefaultPawnClass->GetDefaultObject()) : nullptr;
	if (!Shape)
	{
		return Start;
	}
	// None free (a crowd on every spot of the rings): he is put on the start itself, as before there were rings.
	FVector Spot;
	FBSNetSpots::FreeSpotNear(GetWorld(), Start, Yaw, Shape->GetCapsuleComponent()->GetScaledCapsuleRadius(), Shape->GetCapsuleComponent()->GetScaledCapsuleHalfHeight(), Spot);
	return Spot;
}

APawn* ABSGameMode::SpawnDefaultPawnAtTransform_Implementation(AController* NewPlayer, const FTransform& SpawnTransform)
{
	FActorSpawnParameters Params;
	Params.Instigator = GetInstigator();
	Params.ObjectFlags |= RF_Transient;	// never saved into a level
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn;
	UClass* PawnClass = GetDefaultPawnClassForController(NewPlayer);
	FTransform Where = SpawnTransform;
	if (!FBSNet::IsSinglePlayer(GetWorld()))
	{
		// Start on the right ground before the client sees a pawn. ReadHero restores a saved way as usual.
		const UBSNetRealm* Realm = UBSNetRealm::Get(this);
		const bool bArrival = Realm && Realm->IsArriving(Cast<APlayerController>(NewPlayer));
		const UBSHeroWaySubsystem* Way = bArrival ? GetWorld()->GetSubsystem<UBSHeroWaySubsystem>() : nullptr;
		const ACharacter* Shape = Way && PawnClass && PawnClass->IsChildOf(ACharacter::StaticClass()) ? PawnClass->GetDefaultObject<ACharacter>() : nullptr;
		FVector Centre;
		if (Shape && Way->FindStart(Shape, Centre))
		{
			// Use this hero's capsule for spacing and for the floor check on each additional spot.
			const UCapsuleComponent* Capsule = Shape->GetCapsuleComponent();
			const float Radius = Capsule->GetScaledCapsuleRadius();
			const float HalfHeight = Capsule->GetScaledCapsuleHalfHeight();
			FVector Spot;
			FBSNetSpots::FreeSpotNear(GetWorld(), Centre, Where.Rotator().Yaw, Radius, HalfHeight, Spot);
			Where.SetLocation(Spot);
			UE_LOG(LogBrokenSky, Display, TEXT("Realm start: x=%.0f y=%.0f z=%.0f radius=%.0f half=%.0f"), Spot.X, Spot.Y, Spot.Z, Radius, HalfHeight);
		}
		else
		{
			if (bArrival)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Realm start: no open ground at the configured start in this level, using the player start"));
			}
			Where.SetLocation(FreeSpotNear(Where.GetLocation(), Where.Rotator().Yaw));
		}
	}
	APawn* Pawn = GetWorld()->SpawnActor<APawn>(PawnClass, Where, Params);
	if (!Pawn)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("The player has no hero: %s could not be spawned at %s"),
			*GetNameSafe(PawnClass), *Where.GetLocation().ToCompactString());
	}
	return Pawn;
}
