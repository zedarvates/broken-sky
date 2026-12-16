#include "BSLowFences.h"
#include "Net/BSOdycerIsolation.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/HitResult.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "UObject/UObjectIterator.h"

const FName FBSLowFence::Tag(TEXT("BSLowFence"));

bool FBSLowFence::Is(const UPrimitiveComponent* Component)
{
	return Component && Component->ComponentTags.Contains(Tag);
}

bool FBSLowFence::TopOf(const FHitResult& Hit, double& OutTopZ)
{
	const UStaticMeshComponent* Component = Cast<UStaticMeshComponent>(Hit.GetComponent());
	if (!Is(Component) || !Component->GetStaticMesh())
	{
		return false;
	}
	const FBoxSphereBounds Own = Component->GetStaticMesh()->GetBounds();
	FTransform Where = Component->GetComponentTransform();
	if (const UInstancedStaticMeshComponent* Many = Cast<UInstancedStaticMeshComponent>(Component))
	{
		// One component holds every fence of the mesh: the one that was hit.
		if (!Many->GetInstanceTransform(Hit.Item, Where, true))
		{
			return false;
		}
	}
	OutTopZ = Own.TransformBy(Where).GetBox().Max.Z;
	return true;
}

UBSFenceSubsystem* UBSFenceSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSFenceSubsystem>() : nullptr;
}

bool UBSFenceSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UBSFenceSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSFenceSubsystem, STATGROUP_Tickables);
}

void UBSFenceSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UBSFenceCheats::RegisterWithCheatManagers();
	FWorldDelegates::LevelAddedToWorld.AddUObject(this, &UBSFenceSubsystem::HandleLevelAdded);
	const int32 Found = SetOn(UBSFenceSettings::Get()->bOn);
	UE_LOG(LogBrokenSky, Display, TEXT("Fences: %d components of the level are low fences (%s)"), Found, bMarked ? TEXT("nobody stands on one, a hero in the air near its top passes it") : TEXT("the rule is off: as the level has them"));
}

void UBSFenceSubsystem::HandleLevelAdded(ULevel* Level, UWorld* World)
{
	// A level that comes in later may bring fences: they are marked as the others are.
	if (World == GetWorld())
	{
		SetOn(bMarked);
	}
}

void UBSFenceSubsystem::Deinitialize()
{
	FWorldDelegates::LevelAddedToWorld.RemoveAll(this);
	Super::Deinitialize();
}

int32 UBSFenceSubsystem::SetOn(bool bOn)
{
	const UWorld* World = GetWorld();
	const UBSFenceSettings* Settings = UBSFenceSettings::Get();
	Count = 0;
	bMarked = bOn;
	if (!World)
	{
		return 0;
	}
	for (TObjectIterator<UStaticMeshComponent> It; It; ++It)
	{
		UStaticMeshComponent* Component = *It;
		if (Component->GetWorld() != World || !Component->GetStaticMesh() || Component->HasAnyFlags(RF_ClassDefaultObject) || !Settings->LowFences.Contains(Component->GetStaticMesh()->GetFName()))
		{
			continue;
		}
		++Count;
		// What the level gave it is kept, for the day the rule is switched off.
		if (!Authored.Contains(Component))
		{
			Authored.Add(Component, TPair<TEnumAsByte<ECanBeCharacterBase>, FWalkableSlopeOverride>(Component->CanCharacterStepUpOn, Component->GetWalkableSlopeOverride()));
		}
		if (bOn)
		{
			Component->ComponentTags.AddUnique(FBSLowFence::Tag);
			// Its top is no floor: a body that comes down on it slides off, and nobody steps up onto it.
			Component->CanCharacterStepUpOn = ECB_No;
			Component->SetWalkableSlopeOverride(FWalkableSlopeOverride(WalkableSlope_Unwalkable, 0.f));
		}
		else
		{
			const TPair<TEnumAsByte<ECanBeCharacterBase>, FWalkableSlopeOverride>& Was = Authored[Component];
			Component->ComponentTags.Remove(FBSLowFence::Tag);
			Component->CanCharacterStepUpOn = Was.Key;
			Component->SetWalkableSlopeOverride(Was.Value);
		}
	}
	return Count;
}

void UBSFenceSubsystem::WatchJump(float Seconds)
{
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const ACharacter* Hero = Controller ? Controller->GetCharacter() : nullptr;
	if (!Hero)
	{
		return;
	}
	bWatching = true;
	bWatched = false;
	WatchBegan = World->GetTimeSeconds();
	WatchUntil = WatchBegan + Seconds;
	WatchStart = Hero->GetActorLocation() - FVector(0.0, 0.0, Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
	WatchEnd = WatchStart;
	WatchTop = 0.f;
	WatchAir = 0.f;
	WatchOnTop = 0.f;
	WatchLastZ = static_cast<float>(WatchStart.Z);
	WatchWay = 0;
	WatchTurns = 0;
	WatchStretches = 0;
	WatchFrames = 0;
	bWatchWasInAir = false;
}

void UBSFenceSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!bWatching)
	{
		return;
	}
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	const ACharacter* Hero = Controller ? Controller->GetCharacter() : nullptr;
	if (!Hero)
	{
		bWatching = false;
		return;
	}
	const FVector Feet = Hero->GetActorLocation() - FVector(0.0, 0.0, Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
	const bool bInAir = Hero->GetCharacterMovement()->IsFalling();
	const float Rise = static_cast<float>(Feet.Z - WatchStart.Z);
	++WatchFrames;
	WatchEnd = Feet;
	WatchTop = FMath::Max(WatchTop, Rise);
	WatchAir += bInAir ? DeltaTime : 0.f;
	WatchStretches += bInAir && !bWatchWasInAir ? 1 : 0;
	// Standing (not in the air) on a low fence: what the engine has under his feet is one of the settings' meshes.
	const UStaticMeshComponent* Floor = Cast<UStaticMeshComponent>(Hero->GetCharacterMovement()->CurrentFloor.HitResult.GetComponent());
	const bool bOnFence = !bInAir && Floor && Floor->GetStaticMesh() && UBSFenceSettings::Get()->LowFences.Contains(Floor->GetStaticMesh()->GetFName());
	WatchOnTop += bOnFence ? DeltaTime : 0.f;
	// A turn of his height: from rising to sinking or back, by over 2 cm (a clean jump has one, its top).
	const float Step = static_cast<float>(Feet.Z) - WatchLastZ;
	if (FMath::Abs(Step) > 2.f)
	{
		const int32 Way = Step > 0.f ? 1 : -1;
		WatchTurns += WatchWay != 0 && Way != WatchWay ? 1 : 0;
		WatchWay = Way;
		WatchLastZ = static_cast<float>(Feet.Z);
	}
	bWatchWasInAir = bInAir;
	bWatchEndedOnGround = !bInAir;
	if (World->GetTimeSeconds() >= WatchUntil)
	{
		bWatching = false;
		bWatched = true;
		UE_LOG(LogBrokenSky, Display, TEXT("BSJumpWatch: %.2f s, %d frames: from x=%.0f y=%.0f z=%.0f to x=%.0f y=%.0f z=%.0f; his feet rose %.0f cm at the most; in the air %.2f s in %d stretches; %d turns of his height; %.0f ms standing on a low fence"),
			World->GetTimeSeconds() - WatchBegan, WatchFrames, WatchStart.X, WatchStart.Y, WatchStart.Z, WatchEnd.X, WatchEnd.Y, WatchEnd.Z, WatchTop, WatchAir, WatchStretches, WatchTurns, WatchOnTop * 1000.f);
	}
}

bool UBSFenceSubsystem::GetLastJump(FVector& OutEnd, int32& OutStretches, float& OutRise, float& OutOnTop, int32& OutTurns) const
{
	OutEnd = WatchEnd;
	OutStretches = WatchStretches;
	OutRise = WatchTop;
	OutOnTop = WatchOnTop;
	OutTurns = WatchTurns;
	return bWatched;
}

bool UBSFenceSubsystem::LastJumpEndedOnGround() const
{
	return bWatchEndedOnGround;
}

void UBSFenceCheats::RegisterWithCheatManagers()
{
	static bool bRegistered = false;
	if (bRegistered)
	{
		return;
	}
	bRegistered = true;
	auto Add = [](UCheatManager* Manager)
	{
		if (Manager && !Manager->FindCheatManagerExtension(UBSFenceCheats::StaticClass()))
		{
			Manager->AddCheatManagerExtension(NewObject<UBSFenceCheats>(Manager));
		}
	};
	UCheatManager::RegisterForOnCheatManagerCreated(FOnCheatManagerCreated::FDelegate::CreateLambda(Add));
	for (TObjectIterator<UCheatManager> It; It; ++It)
	{
		if (!It->HasAnyFlags(RF_ClassDefaultObject))
		{
			Add(*It);
		}
	}
}

void UBSFenceCheats::BSFences(int32 On)
{
	if (UBSFenceSubsystem* Fences = UBSFenceSubsystem::Get(this))
	{
		const int32 Found = Fences->SetOn(On != 0);
		UE_LOG(LogBrokenSky, Display, TEXT("BSFences %d: %d components of the level are low fences; %s"), On, Found, On != 0 ? TEXT("nobody stands on one, a hero in the air near its top passes it") : TEXT("the rule is off: as the level has them"));
	}
}

void UBSFenceCheats::BSJumpWatch(float Seconds)
{
	if (UBSFenceSubsystem* Fences = UBSFenceSubsystem::Get(this))
	{
		Fences->WatchJump(Seconds);
	}
}

void UBSFenceCheats::BSJumpExpect(FName Axis, FName Side, float Value, int32 MaxStretches, int32 MaxOnTopMs)
{
	const UBSFenceSubsystem* Fences = UBSFenceSubsystem::Get(this);
	FVector End;
	int32 Stretches = 0;
	int32 Turns = 0;
	float Rise = 0.f;
	float OnTop = 0.f;
	if (!Fences || !Fences->GetLastJump(End, Stretches, Rise, OnTop, Turns))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSJumpExpect: NO, no jump was watched to its end (BSJumpWatch first, and wait its seconds)"));
		return;
	}
	const double At = Axis == TEXT("x") ? End.X : End.Y;
	const bool bBeyond = Side == TEXT("over") ? At > Value : At < Value;
	// One clean jump: in the air at least once (one who walked through a fence that was not there never left the
	// ground) and no more than asked, on no fence in between, and on the ground at the end.
	const bool bClean = Stretches >= 1 && Stretches <= MaxStretches && OnTop * 1000.f <= static_cast<float>(MaxOnTopMs) && Fences->LastJumpEndedOnGround();
	const FString Words = FString::Printf(TEXT("he ended at %s=%.0f (%s %.0f asked), in the air in %d stretches (at most %d), %.0f ms standing on a fence (at most %d), his feet rose %.0f cm, %d turns of his height"),
		*Axis.ToString(), At, *Side.ToString(), Value, Stretches, MaxStretches, OnTop * 1000.f, MaxOnTopMs, Rise, Turns);
	if (bBeyond && bClean)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSJumpExpect: yes, %s"), *Words);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSJumpExpect: NO, %s%s%s"), *Words, bBeyond ? TEXT("") : TEXT(": he did not get over"), bClean ? TEXT("") : TEXT(": not one clean jump"));
	}
}

void UBSFenceCheats::BSFenceExpectBlocked(FName Axis, FName Side, float Value)
{
	const UBSFenceSubsystem* Fences = UBSFenceSubsystem::Get(this);
	FVector End;
	int32 Stretches = 0;
	int32 Turns = 0;
	float Rise = 0.f;
	float OnTop = 0.f;
	if (!Fences || !Fences->GetLastJump(End, Stretches, Rise, OnTop, Turns))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSFenceExpectBlocked: NO, nothing was watched to its end (BSJumpWatch first, and wait its seconds)"));
		return;
	}
	const double At = Axis == TEXT("x") ? End.X : End.Y;
	const bool bBeyond = Side == TEXT("over") ? At > Value : At < Value;
	if (!bBeyond && Stretches == 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSFenceExpectBlocked: yes, he walked at the fence and it stopped him at %s=%.0f (the line is %s %.0f); he never left the ground"), *Axis.ToString(), At, *Side.ToString(), Value);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSFenceExpectBlocked: NO, he ended at %s=%.0f (the line is %s %.0f), in the air in %d stretches: %s"), *Axis.ToString(), At, *Side.ToString(), Value, Stretches,
			bBeyond ? TEXT("he is beyond a fence he only walked at") : TEXT("he left the ground"));
	}
}
