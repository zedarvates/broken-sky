#include "BSWorldEdge.h"
#include "Net/BSOdycerIsolation.h"
#include "BSGlideComponent.h"
#include "BSUISettings.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "LandscapeHeightfieldCollisionComponent.h"

UBSWorldEdgeSubsystem* UBSWorldEdgeSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSWorldEdgeSubsystem>() : nullptr;
}

bool UBSWorldEdgeSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UBSWorldEdgeSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSWorldEdgeSubsystem, STATGROUP_Tickables);
}

FBox2D UBSWorldEdgeSubsystem::PlayableFromSettings()
{
	// The big map's frame: the plan's picture, MapPlanSize pixels of MapCmPerPlanPixel each, the world's origin at
	// MapPlanOrigin (the same numbers the big map and the minimap draw by).
	const UBSUISettings* Map = UBSUISettings::Get();
	const double PerPixel = Map->MapCmPerPlanPixel;
	const FVector2D Min(-Map->MapPlanOrigin.X * PerPixel, -Map->MapPlanOrigin.Y * PerPixel);
	const FVector2D Max((Map->MapPlanSize.X - Map->MapPlanOrigin.X) * PerPixel, (Map->MapPlanSize.Y - Map->MapPlanOrigin.Y) * PerPixel);
	const double Inset = UBSWorldEdgeSettings::Get()->InsetCm;
	return FBox2D(Min + FVector2D(Inset, Inset), Max - FVector2D(Inset, Inset));
}

FVector2D UBSWorldEdgeSubsystem::ClampInside(const FVector2D& At, float InsetIn) const
{
	const FBox2D Land = bReady ? Playable : PlayableFromSettings();
	return FVector2D(FMath::Clamp(At.X, Land.Min.X + InsetIn, Land.Max.X - InsetIn), FMath::Clamp(At.Y, Land.Min.Y + InsetIn, Land.Max.Y - InsetIn));
}

float UBSWorldEdgeSubsystem::DistanceInside(const FVector2D& At, int32& OutSide) const
{
	// (+Y is south: the plan's first row is the north.)
	const float ToSide[4] = {static_cast<float>(At.Y - Playable.Min.Y), static_cast<float>(Playable.Max.Y - At.Y),
		static_cast<float>(Playable.Max.X - At.X), static_cast<float>(At.X - Playable.Min.X)};
	OutSide = 0;
	for (int32 Side = 1; Side < 4; ++Side)
	{
		if (ToSide[Side] < ToSide[OutSide])
		{
			OutSide = Side;
		}
	}
	return ToSide[OutSide];
}

float UBSWorldEdgeSubsystem::DistanceToSide(const FVector2D& At, int32 Side) const
{
	const float ToSide[4] = {static_cast<float>(At.Y - Playable.Min.Y), static_cast<float>(Playable.Max.Y - At.Y),
		static_cast<float>(Playable.Max.X - At.X), static_cast<float>(At.X - Playable.Min.X)};
	return ToSide[FMath::Clamp(Side, 0, 3)];
}

float UBSWorldEdgeSubsystem::TurnGlideAlong(const FVector& At, float HeadingDeg, float DeltaTime) const
{
	const UBSWorldEdgeSettings* Settings = UBSWorldEdgeSettings::Get();
	if (!bReady || Settings->GlideTurnCm <= 0.f)
	{
		return HeadingDeg;
	}
	// Each side's distance and its inward normal (N, S, E, W; +Y is south).
	const float ToSide[4] = {static_cast<float>(At.Y - Playable.Min.Y), static_cast<float>(Playable.Max.Y - At.Y),
		static_cast<float>(Playable.Max.X - At.X), static_cast<float>(At.X - Playable.Min.X)};
	const FVector2D Inward[4] = {FVector2D(0.0, 1.0), FVector2D(0.0, -1.0), FVector2D(-1.0, 0.0), FVector2D(1.0, 0.0)};
	const FVector2D Dir(FMath::Cos(FMath::DegreesToRadians(HeadingDeg)), FMath::Sin(FMath::DegreesToRadians(HeadingDeg)));
	FVector2D Out = FVector2D::ZeroVector;
	int32 Near = 0;
	int32 Only = INDEX_NONE;
	float Closest = Settings->GlideTurnCm;
	for (int32 Side = 0; Side < 4; ++Side)
	{
		if (ToSide[Side] < Settings->GlideTurnCm && FVector2D::DotProduct(Dir, Inward[Side]) < 0.0)
		{
			Out += Inward[Side];
			++Near;
			Only = Side;
			Closest = FMath::Min(Closest, ToSide[Side]);
		}
	}
	if (Near == 0)
	{
		return HeadingDeg;
	}
	FVector2D Wanted = Out;                      // into a corner: back out of it
	if (Near == 1)
	{
		// Along the wall, the way the heading already leans (to the right when it meets the wall square).
		const FVector2D Along(-Inward[Only].Y, Inward[Only].X);
		Wanted = FVector2D::DotProduct(Dir, Along) >= 0.0 ? Along : -Along;
	}
	const float WantedDeg = FMath::RadiansToDegrees(FMath::Atan2(Wanted.Y, Wanted.X));
	const float Share = 1.f - FMath::Clamp(Closest / Settings->GlideTurnCm, 0.f, 1.f);
	return FMath::FixedTurn(HeadingDeg, WantedDeg, Settings->GlideTurnRate * (1.f + 2.f * Share) * DeltaTime);
}

void UBSWorldEdgeSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	const UBSWorldEdgeSettings* Settings = UBSWorldEdgeSettings::Get();
	if (!Settings->bEnabled)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("World edge: off (UBSWorldEdgeSettings::bEnabled)"));
		return;
	}
	Playable = PlayableFromSettings();
	bReady = MakeWalls(InWorld);
	if (!bReady)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("World edge: the walls could not be made; no edge in this world"));
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("World edge: the playable land is x %.0f to %.0f, y %.0f to %.0f (the big map's frame less %.0f m); four invisible walls block pawns only"),
		Playable.Min.X, Playable.Max.X, Playable.Min.Y, Playable.Max.Y, Settings->InsetCm / 100.f);
}

bool UBSWorldEdgeSubsystem::MakeWalls(UWorld& World)
{
	const UBSWorldEdgeSettings* Settings = UBSWorldEdgeSettings::Get();
	FActorSpawnParameters Params;
	Params.Name = MakeUniqueObjectName(&World, AActor::StaticClass(), TEXT("BSWorldEdge"));
	Params.ObjectFlags |= RF_Transient;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AActor* Actor = World.SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Params);
	if (!Actor)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("World edge: the walls' actor could not be made"));
		return false;
	}
	Actor->SetReplicates(false);
	Actor->SetActorHiddenInGame(true);
	USceneComponent* Root = NewObject<USceneComponent>(Actor, TEXT("Root"));
	Actor->SetRootComponent(Root);
	Root->RegisterComponent();

	const double T = Settings->ThicknessCm;
	const double MidZ = 0.5 * (Settings->TopCm + Settings->BottomCm);
	const double HalfZ = 0.5 * FMath::Max(Settings->TopCm - Settings->BottomCm, 1000.f);
	const FVector2D C = Playable.GetCenter();
	const FVector2D H = Playable.GetExtent();
	// North, south, east, west: each reaches past the corners by its thickness, so the corners are closed.
	const FVector Centres[4] = {FVector(C.X, Playable.Min.Y - 0.5 * T, MidZ), FVector(C.X, Playable.Max.Y + 0.5 * T, MidZ),
		FVector(Playable.Max.X + 0.5 * T, C.Y, MidZ), FVector(Playable.Min.X - 0.5 * T, C.Y, MidZ)};
	const FVector Extents[4] = {FVector(H.X + T, 0.5 * T, HalfZ), FVector(H.X + T, 0.5 * T, HalfZ), FVector(0.5 * T, H.Y + T, HalfZ),
		FVector(0.5 * T, H.Y + T, HalfZ)};
	const TCHAR* Names[4] = {TEXT("North"), TEXT("South"), TEXT("East"), TEXT("West")};
	int32 Made = 0;
	for (int32 Side = 0; Side < 4; ++Side)
	{
		UBoxComponent* Box = NewObject<UBoxComponent>(Actor, Names[Side]);
		Box->SetupAttachment(Root);
		Box->SetBoxExtent(Extents[Side], false);
		Box->SetWorldLocation(Centres[Side]);
		// Pawns only: a hero walking, riding, gliding or swimming, an AI player, a creature. No camera, no trace by
		// channel, no overlap events, nothing to stand on, nothing in the navigation; never drawn.
		Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
		Box->SetCollisionObjectType(ECC_WorldDynamic);
		Box->SetCollisionResponseToAllChannels(ECR_Ignore);
		Box->SetCollisionResponseToChannel(ECC_Pawn, ECR_Block);
		Box->SetGenerateOverlapEvents(false);
		Box->CanCharacterStepUpOn = ECB_No;
		Box->SetCanEverAffectNavigation(false);
		Box->SetHiddenInGame(true);
		Box->SetVisibility(false);
		Box->bVisibleInReflectionCaptures = false;
		Box->RegisterComponent();
		Made += Box->IsRegistered() && Box->IsCollisionEnabled() ? 1 : 0;
	}
	Walls = Actor;
	return Made == 4;
}

void UBSWorldEdgeSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!bReady || !World)
	{
		return;
	}
	const UBSWorldEdgeSettings* Settings = UBSWorldEdgeSettings::Get();
	// The notice: the local player's hero, once per approach (a dedicated server has no screen).
	const ENetMode NetMode = World->GetNetMode();
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); NetMode != NM_DedicatedServer && It; ++It)
	{
		const APlayerController* Controller = It->Get();
		const APawn* Hero = Controller ? Controller->GetPawn() : nullptr;
		if (!Hero || !Controller->IsLocalController())
		{
			continue;
		}
		int32 Side = 0;
		const float Inside = DistanceInside(FVector2D(Hero->GetActorLocation()), Side);
		// In the air and heading at the wall (a glide, which turns along it from GlideTurnCm), the notice comes as it turns.
		const FVector2D Inward[4] = {FVector2D(0.0, 1.0), FVector2D(0.0, -1.0), FVector2D(-1.0, 0.0), FVector2D(1.0, 0.0)};
		const bool bInAir = Hero->GetMovementComponent() && Hero->GetMovementComponent()->IsFalling();
		const bool bAtWall = FVector2D::DotProduct(FVector2D(Hero->GetVelocity()), Inward[Side]) < -100.0;
		const float NoticeAt = (bInAir && bAtWall) ? FMath::Max(Settings->NoticeDistanceCm, Settings->GlideTurnCm) : Settings->NoticeDistanceCm;
		if (Inside < NoticeAt && !bWarned)
		{
			bWarned = true;
			bNoticeUp = true;
			NoticeShownAt = Inside;
			GoneCheckAt = -1.0;
			++NoticesShown;
			const FString* Texts[4] = {&Settings->NoticeNorth, &Settings->NoticeSouth, &Settings->NoticeEast, &Settings->NoticeWest};
			LastNotice = *Texts[Side];
			if (UBSUISubsystem* Interface = UBSUISubsystem::Get(this))
			{
				Interface->ShowError(LastNotice);
				NoticeCameAt = Interface->GetModel().Now;
			}
			UE_LOG(LogBrokenSky, Display, TEXT("World edge: notice %d at %.0f cm from the %s wall"), NoticesShown, Inside,
				Side == 0 ? TEXT("north") : Side == 1 ? TEXT("south") : Side == 2 ? TEXT("east") : TEXT("west"));
		}
		else if (Inside > Settings->NoticeRearmCm)
		{
			bWarned = false;
		}
		if (bNoticeUp && Inside > FMath::Max(NoticeShownAt, Settings->NoticeDistanceCm) + 100.f)
		{
			// He turned back: the notice goes now, not when its two seconds are over.
			bNoticeUp = false;
			if (UBSUISubsystem* Interface = UBSUISubsystem::Get(this))
			{
				const bool bStill = Interface->GetModel().ErrorText == LastNotice && Interface->GetModel().Now - Interface->GetModel().ErrorStart < 1.6;
				Interface->HideError(LastNotice);
				if (bStill)
				{
					++NoticesTakenDown;
					// Looked at again when its fade (the line's last 0.4 s) is over: it must be off the screen by then, sooner than
					// its own two seconds.
					GoneCheckAt = Interface->GetModel().Now + 0.45;
					UE_LOG(LogBrokenSky, Display, TEXT("World edge: notice %d taken down while it showed, at %.0f cm from the wall"), NoticesShown, Inside);
				}
			}
		}
		break;
	}
	if (GoneCheckAt > 0.0)
	{
		const UBSUISubsystem* Interface = UBSUISubsystem::Get(this);
		const double UINow = Interface ? Interface->GetModel().Now : GoneCheckAt;
		if (Interface && UINow >= GoneCheckAt)
		{
			GoneCheckAt = -1.0;
			const bool bOnScreen = Interface->GetModel().ErrorText == LastNotice && UINow - Interface->GetModel().ErrorStart < 2.0;
			const double Since = UINow - NoticeCameAt;
			if (!bOnScreen && Since < 2.0)
			{
				++NoticesGoneEarly;
				UE_LOG(LogBrokenSky, Display, TEXT("World edge: notice %d off the screen %.2f s after it came (its own time is 2 s)"), NoticesShown, Since);
			}
			else
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("World edge: notice %d %s %.2f s after it came"), NoticesShown, bOnScreen ? TEXT("still on the screen") : TEXT("off the screen only"), Since);
			}
		}
	}
	// Anything beyond the wall (a move made without a sweep, a position given from outside) is set down inside, by the
	// authority (a client's pawns are the server's to move).
	const double Now = World->GetTimeSeconds();
	if (NetMode != NM_Client && Now >= NextSetBack)
	{
		NextSetBack = Now + 0.5;
		SetBackPawns();
	}
}

void UBSWorldEdgeSubsystem::SetBackPawns()
{
	UWorld* World = GetWorld();
	const UBSWorldEdgeSettings* Settings = UBSWorldEdgeSettings::Get();
	for (TActorIterator<APawn> It(World); It; ++It)
	{
		APawn* Pawn = *It;
		// A pawn attached to another moves with it: the carrier is the one set back. (A hero's mount is part of the hero:
		// his own capsule, grown.)
		if (!Pawn || !Pawn->HasAuthority() || Pawn->IsPendingKillPending() || Pawn->GetAttachParentActor())
		{
			continue;
		}
		const FVector At = Pawn->GetActorLocation();
		int32 Side = 0;
		if (DistanceInside(FVector2D(At), Side) >= 0.f)
		{
			continue;
		}
		// The nearest spot SetBackInCm inside, or further in when there is no room for it there: on the Landscape (traced
		// from the wall's top to its foot, past trees, rocks and roofs, so a pawn deep under the ground or high in the air
		// comes down on the open ground), then moved clear of anything it would stand in (TeleportTo's own check,
		// UWorld::FindTeleportSpot). Only a set-down that succeeded counts.
		bool bDone = false;
		FVector To = At;
		for (const float In : {Settings->SetBackInCm, Settings->SetBackInCm + 500.f, Settings->SetBackInCm + 1500.f, Settings->SetBackInCm + 4000.f})
		{
			const FVector2D Spot = ClampInside(FVector2D(At), In);
			double Ground = 0.0;
			if (!LandscapeHeight(Spot, Ground, Pawn))
			{
				continue;
			}
			To = FVector(Spot.X, Spot.Y, Ground + Pawn->GetSimpleCollisionHalfHeight() + 10.0);
			if (Pawn->TeleportTo(To, Pawn->GetActorRotation(), false, false))
			{
				bDone = true;
				break;
			}
		}
		if (!bDone)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("World edge: %s is beyond the wall at x=%.0f y=%.0f z=%.0f and no open ground was found inside for it"),
				*GetNameSafe(Pawn), At.X, At.Y, At.Z);
			continue;
		}
		++SetBacks;
		LastSetBack = Pawn;
		To = Pawn->GetActorLocation();
		UE_LOG(LogBrokenSky, Display, TEXT("World edge: %s was beyond the wall at x=%.0f y=%.0f z=%.0f: set down inside at x=%.0f y=%.0f z=%.0f"),
			*GetNameSafe(Pawn), At.X, At.Y, At.Z, To.X, To.Y, To.Z);
	}
}

bool UBSWorldEdgeSubsystem::LandscapeHeight(const FVector2D& At, double& OutZ, const AActor* Ignore) const
{
	// Down from the wall's top: the first hit on the Landscape's collision; anything else hit on the way (a tree, a rock, a
	// roof) is passed by starting again just under it. The walls do not answer the visibility channel.
	const UWorld* World = GetWorld();
	const UBSWorldEdgeSettings* Settings = UBSWorldEdgeSettings::Get();
	FCollisionQueryParams Query(SCENE_QUERY_STAT(BSWorldEdgeGround), false, Ignore);
	double From = Settings->TopCm;
	for (int32 Try = 0; World && Try < 12; ++Try)
	{
		FHitResult Hit;
		if (!World->LineTraceSingleByChannel(Hit, FVector(At.X, At.Y, From), FVector(At.X, At.Y, Settings->BottomCm), ECC_Visibility, Query))
		{
			return false;
		}
		if (Hit.GetComponent() && Hit.GetComponent()->IsA<ULandscapeHeightfieldCollisionComponent>())
		{
			OutZ = Hit.ImpactPoint.Z;
			return true;
		}
		if (Hit.GetActor())
		{
			Query.AddIgnoredActor(Hit.GetActor());
		}
		From = Hit.ImpactPoint.Z - 1.0;
	}
	return false;
}

// ---------------------------------------------------------------------------------------------------- the tests' commands
// BSEdge: where the player's hero stands against the edge, and the counts. BSEdgeMark: remember where he stands now (and
// the nearest wall, and the set-backs so far). BSEdgeExpect inside | notices <n> | takendown <n> | gone <n> | shown <0|1> |
// slid <cm> | moved <cm> | inair <0|1> | gliding <0|1> | setbacks <n> | setbackinside | nonebeyond: an Error line when it
// is not so.

namespace
{
	FVector GEdgeMark = FVector::ZeroVector;
	int32 GEdgeMarkSide = 0;
	int32 GEdgeMarkSetBacks = 0;

	APawn* EdgeHero(UWorld* World)
	{
		const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
		return Controller ? Controller->GetPawn() : nullptr;
	}

	int32 PawnsBeyond(UWorld* World, const UBSWorldEdgeSubsystem* Edge, FString& OutNames)
	{
		int32 Count = 0;
		for (TActorIterator<APawn> It(World); It; ++It)
		{
			int32 Side = 0;
			if (Edge->DistanceInside(FVector2D(It->GetActorLocation()), Side) < 0.f)
			{
				++Count;
				OutNames += (OutNames.IsEmpty() ? TEXT("") : TEXT(", ")) + GetNameSafe(*It);
			}
		}
		return Count;
	}

#if !BS_PUBLIC_BUILD // piece L: no test words in a public build
	FAutoConsoleCommandWithWorldAndArgs GEdgeCommand(TEXT("BSEdge"), TEXT("Where the player's hero stands against the world's edge"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const UBSWorldEdgeSubsystem* Edge = UBSWorldEdgeSubsystem::Get(World);
			const APawn* Hero = EdgeHero(World);
			if (!Edge || !Edge->IsReady() || !Hero)
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSEdge: %s"), !Edge || !Edge->IsReady() ? TEXT("the edge is not up in this world") : TEXT("no hero"));
				return;
			}
			int32 Side = 0;
			const FVector At = Hero->GetActorLocation();
			const float Inside = Edge->DistanceInside(FVector2D(At), Side);
			FString Names;
			const int32 Beyond = PawnsBeyond(World, Edge, Names);
			const UBSUISubsystem* Interface = UBSUISubsystem::Get(World);
			const bool bShown = Interface && Interface->GetModel().ErrorText == Edge->GetLastNotice() && !Edge->GetLastNotice().IsEmpty()
				&& Interface->GetModel().Now - Interface->GetModel().ErrorStart < 2.0;
			UE_LOG(LogBrokenSky, Display, TEXT("BSEdge: the hero at x=%.0f y=%.0f z=%.0f, %.0f cm inside the %s wall; notices %d, on the screen %s; pawns set back %d; pawns beyond the wall now %d%s%s"),
				At.X, At.Y, At.Z, Inside, Side == 0 ? TEXT("north") : Side == 1 ? TEXT("south") : Side == 2 ? TEXT("east") : TEXT("west"),
				Edge->GetNoticesShown(), bShown ? TEXT("yes") : TEXT("no"), Edge->GetSetBacks(), Beyond, Beyond ? TEXT(": ") : TEXT(""), *Names);
		}));

	FAutoConsoleCommandWithWorldAndArgs GEdgeMarkCommand(TEXT("BSEdgeMark"), TEXT("Remember where the player's hero stands (BSEdgeExpect slid)"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const UBSWorldEdgeSubsystem* Edge = UBSWorldEdgeSubsystem::Get(World);
			if (const APawn* Hero = EdgeHero(World))
			{
				GEdgeMark = Hero->GetActorLocation();
				const float Inside = Edge ? Edge->DistanceInside(FVector2D(GEdgeMark), GEdgeMarkSide) : 0.f;
				GEdgeMarkSetBacks = Edge ? Edge->GetSetBacks() : 0;
				UE_LOG(LogBrokenSky, Display, TEXT("BSEdgeMark: x=%.0f y=%.0f z=%.0f, %.0f cm inside the nearest wall; %d set back so far"),
					GEdgeMark.X, GEdgeMark.Y, GEdgeMark.Z, Inside, GEdgeMarkSetBacks);
			}
		}));

	FAutoConsoleCommandWithWorldAndArgs GEdgeExpectCommand(TEXT("BSEdgeExpect"), TEXT("BSEdgeExpect inside | notices <n> | takendown <n> | gone <n> | shown <0|1> | slid <cm> | moved <cm> | inair <0|1> | gliding <0|1> | setbacks <n> | setbackinside | nonebeyond"),
		FConsoleCommandWithWorldAndArgsDelegate::CreateLambda([](const TArray<FString>& Args, UWorld* World)
		{
			const UBSWorldEdgeSubsystem* Edge = UBSWorldEdgeSubsystem::Get(World);
			const APawn* Hero = EdgeHero(World);
			const FString What = Args.Num() > 0 ? Args[0].ToLower() : FString();
			const float Value = Args.Num() > 1 ? FCString::Atof(*Args[1]) : 0.f;
			if (!Edge || !Edge->IsReady() || !Hero)
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSEdgeExpect %s: %s"), *What, !Edge || !Edge->IsReady() ? TEXT("the edge is not up in this world") : TEXT("no hero"));
				return;
			}
			int32 Side = 0;
			const FVector At = Hero->GetActorLocation();
			const float Inside = Edge->DistanceInside(FVector2D(At), Side);
			bool bOk = false;
			FString Is;
			if (What == TEXT("inside"))
			{
				bOk = Inside >= 0.f;
				Is = FString::Printf(TEXT("the hero is %.0f cm inside the wall"), Inside);
			}
			else if (What == TEXT("notices"))
			{
				bOk = Edge->GetNoticesShown() == FMath::RoundToInt(Value);
				Is = FString::Printf(TEXT("%d notices shown, %d expected"), Edge->GetNoticesShown(), FMath::RoundToInt(Value));
			}
			else if (What == TEXT("shown"))
			{
				const UBSUISubsystem* Interface = UBSUISubsystem::Get(World);
				const bool bShown = Interface && !Edge->GetLastNotice().IsEmpty() && Interface->GetModel().ErrorText == Edge->GetLastNotice()
					&& Interface->GetModel().Now - Interface->GetModel().ErrorStart < 2.0;
				bOk = bShown == (Value != 0.f);
				Is = FString::Printf(TEXT("the notice is %s (\"%s\")"), bShown ? TEXT("on the screen") : TEXT("not on the screen"), *Edge->GetLastNotice());
			}
			else if (What == TEXT("takendown"))
			{
				bOk = Edge->GetNoticesTakenDown() == FMath::RoundToInt(Value);
				Is = FString::Printf(TEXT("%d notices taken down while they showed, %d expected"), Edge->GetNoticesTakenDown(), FMath::RoundToInt(Value));
			}
			else if (What == TEXT("gone"))
			{
				bOk = Edge->GetNoticesGoneEarly() == FMath::RoundToInt(Value);
				Is = FString::Printf(TEXT("%d notices seen off the screen when their fade was over, sooner than their own two seconds; %d expected"), Edge->GetNoticesGoneEarly(), FMath::RoundToInt(Value));
			}
			else if (What == TEXT("slid"))
			{
				// Along the wall that was nearest at BSEdgeMark, still at it (within 3 m), never set back: pressed into the
				// wall, he went on beside it (a retreat or a set-back is no slide).
				const FVector2D Step = FVector2D(At) - FVector2D(GEdgeMark);
				const double Along = GEdgeMarkSide < 2 ? FMath::Abs(Step.X) : FMath::Abs(Step.Y);
				const float Near = Edge->DistanceToSide(FVector2D(At), GEdgeMarkSide);
				const int32 SetBacksSince = Edge->GetSetBacks() - GEdgeMarkSetBacks;
				bOk = Along >= Value && Near >= 0.f && Near <= 300.f && Inside >= 0.f && SetBacksSince == 0;
				Is = FString::Printf(TEXT("the hero went %.0f cm along the %s wall since BSEdgeMark (%.0f wanted), is %.0f cm from it (300 at most) and %.0f cm inside the nearest; set back %d times since"),
					Along, GEdgeMarkSide == 0 ? TEXT("north") : GEdgeMarkSide == 1 ? TEXT("south") : GEdgeMarkSide == 2 ? TEXT("east") : TEXT("west"), Value, Near, Inside, SetBacksSince);
			}
			else if (What == TEXT("moved"))
			{
				const double Moved = FVector2D::Distance(FVector2D(At), FVector2D(GEdgeMark));
				const int32 SetBacksSince = Edge->GetSetBacks() - GEdgeMarkSetBacks;
				bOk = Moved >= Value && Inside >= 0.f && SetBacksSince == 0;
				Is = FString::Printf(TEXT("the hero moved %.0f cm since BSEdgeMark (%.0f wanted), is %.0f cm inside the wall, set back %d times since"), Moved, Value, Inside, SetBacksSince);
			}
			else if (What == TEXT("gliding"))
			{
				const UBSGlideComponent* Glide = Hero->FindComponentByClass<UBSGlideComponent>();
				const bool bGliding = Glide && Glide->IsGliding();
				bOk = bGliding == (Value != 0.f);
				Is = FString::Printf(TEXT("the hero's wing is %s, %.0f cm inside the wall"), !Glide ? TEXT("missing") : bGliding ? TEXT("open") : TEXT("closed"), Inside);
			}
			else if (What == TEXT("setbacks"))
			{
				bOk = Edge->GetSetBacks() == FMath::RoundToInt(Value);
				Is = FString::Printf(TEXT("%d pawns set back so far, %d expected"), Edge->GetSetBacks(), FMath::RoundToInt(Value));
			}
			else if (What == TEXT("setbackinside"))
			{
				// The last pawn set back (put down beyond the wall) still lives, is not the hero, and stands inside.
				const APawn* Last = Edge->GetLastSetBack();
				int32 LastSide = 0;
				const float LastInside = Last ? Edge->DistanceInside(FVector2D(Last->GetActorLocation()), LastSide) : -1.f;
				bOk = Last && Last != Hero && LastInside >= 0.f;
				Is = Last ? FString::Printf(TEXT("%s, set back, is %.0f cm inside the wall"), *GetNameSafe(Last), LastInside) : FString(TEXT("no pawn was set back (or it is gone)"));
			}
			else if (What == TEXT("inair"))
			{
				// A glide turned along the wall flies on; one that met it head on closed its wing and fell.
				const bool bInAir = Hero->GetMovementComponent() && Hero->GetMovementComponent()->IsFalling();
				bOk = bInAir == (Value != 0.f);
				Is = FString::Printf(TEXT("the hero is %s, %.0f cm inside the wall"), bInAir ? TEXT("in the air") : TEXT("on the ground or in water"), Inside);
			}
			else if (What == TEXT("nonebeyond"))
			{
				FString Names;
				const int32 Beyond = PawnsBeyond(World, Edge, Names);
				bOk = Beyond == 0;
				Is = FString::Printf(TEXT("%d pawns beyond the wall%s%s; %d set back so far"), Beyond, Beyond ? TEXT(": ") : TEXT(""), *Names, Edge->GetSetBacks());
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSEdgeExpect: unknown '%s' (inside, notices, takendown, gone, shown, slid, moved, inair, gliding, setbacks, setbackinside, nonebeyond)"), *What);
				return;
			}
			if (bOk)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSEdgeExpect %s: yes, %s"), *What, *Is);
			}
			else
			{
				UE_LOG(LogBrokenSky, Error, TEXT("BSEdgeExpect %s: NO, %s"), *What, *Is);
			}
		}));
#endif
}
