#include "BSDraughtEffects.h"
#include "Net/BSOdycerIsolation.h"
#include "BSHeroPawn.h"
#include "BSItemSettings.h"
#include "BSNet.h"
#include "BSNetRequests.h"
#include "BSRuneComponent.h"
#include "BSRuneSubsystem.h"
#include "BrokenSky.h"
#include "Camera/CameraComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	const FName DraughtSwayKind(TEXT("draught.sway"));
	const FName DraughtStatHaze(TEXT("haze"));
	const FName DraughtStrengthParam(TEXT("Strength"));

	/** The player's own hero on this machine (none on a dedicated server). */
	APawn* DraughtOwnHero(const UWorld* World)
	{
		const APlayerController* Own = World ? World->GetFirstPlayerController() : nullptr;
		APawn* Pawn = (Own && Own->IsLocalController()) ? Own->GetPawn() : nullptr;
		return IBSHeroPawn::CharacterOf(Pawn) ? Pawn : nullptr;
	}

	/** His haze blessing as the rune subsystem knows it: its seconds left and its whole time. False: none known. */
	bool DraughtHazeBlessing(const APawn* Hero, float& OutLeft, float& OutTotal)
	{
		const UBSRuneSubsystem* Runes = Hero ? UBSRuneSubsystem::Get(Hero) : nullptr;
		if (!Runes)
		{
			return false;
		}
		TArray<FBSRuneBlessingView> Views;
		Runes->GetBlessings(Hero, Views);
		for (const FBSRuneBlessingView& View : Views)
		{
			if (View.Spec && View.Spec->Stat == DraughtStatHaze && View.SecondsLeft > 0.f)
			{
				OutLeft = View.SecondsLeft;
				OutTotal = FMath::Max(View.SecondsTotal, View.SecondsLeft);
				return true;
			}
		}
		return false;
	}

	/** Eased in over In from its start and out over Out before its end: 0 to 1, smooth at both ends. */
	float DraughtEase(float Since, float Left, float In, float Out)
	{
		const float Rise = FMath::SmoothStep(0.f, 1.f, Since / FMath::Max(In, 0.1f));
		const float Fall = FMath::SmoothStep(0.f, 1.f, Left / FMath::Max(Out, 0.1f));
		return FMath::Clamp(FMath::Min(Rise, Fall), 0.f, 1.f);
	}
}

UBSDraughtEffects* UBSDraughtEffects::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSDraughtEffects>() : nullptr;
}

bool UBSDraughtEffects::ShouldCreateSubsystem(UObject* Outer) const
{
	if (BSIsOdycerClient()) return false;
	const UWorld* World = Cast<UWorld>(Outer);
	return World && (World->WorldType == EWorldType::Game || World->WorldType == EWorldType::PIE);
}

void UBSDraughtEffects::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Collection.InitializeDependency<UBSRuneSubsystem>();
	RegisterOnce();
}

void UBSDraughtEffects::Deinitialize()
{
	ClearScreen();
	for (const FSwaying& Each : Swaying)
	{
		if (ACharacter* Body = Each.Body.Get(); Body && Body->GetMesh())
		{
			Body->GetMesh()->SetRelativeRotation(Each.Base);
		}
	}
	Swaying.Reset();
	Super::Deinitialize();
}

TStatId UBSDraughtEffects::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSDraughtEffects, STATGROUP_Tickables);
}

void UBSDraughtEffects::RegisterOnce()
{
	static bool bDone = false;
	if (bDone)
	{
		return;
	}
	bDone = true;
	// A joined client: another player drank; his body sways for these seconds (the first actor, the first float).
	FBSNetRequests::HandleNotice(DraughtSwayKind, [](UWorld* World, const FBSNetArgs& Args)
	{
		UBSDraughtEffects* Effects = UBSDraughtEffects::Get(World);
		APawn* Hero = Cast<APawn>(Args.Actor(0));
		const float Seconds = FMath::Clamp(Args.Float(0), 0.f, 600.f);
		if (!Effects || !Hero || !World || Seconds <= 0.f)
		{
			return;
		}
		const double Now = World->GetTimeSeconds();
		FTold& Was = Effects->Told.FindOrAdd(Hero);
		// Drinking again while it lasts starts its time anew, without easing in a second time.
		Was.Begins = Was.Ends > Now ? Was.Begins : Now;
		Was.Ends = Now + Seconds;
		UE_LOG(LogBrokenSky, Display, TEXT("Draught: %s sways for %.0f s (the server's word)"), *GetNameSafe(Hero), Seconds);
	});
}

void UBSDraughtEffects::TellSway(APawn* Hero)
{
	UWorld* World = GetWorld();
	float Left = 0.f;
	float Total = 0.f;
	if (!World || !Hero || !FBSNet::RunsWorldRules(World) || !DraughtHazeBlessing(Hero, Left, Total))
	{
		return;
	}
	const AController* Drinker = Hero->GetController();
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* Controller = It->Get();
		// His own client knows it from his blessings ("runes.state"); this machine's player sees it from the rules.
		if (Controller && !Controller->IsLocalController() && Controller != Drinker)
		{
			FBSNetRequests::Notify(Controller, DraughtSwayKind, FBSNetArgs().AddActor(Hero).AddFloat(Left));
		}
	}
}

float UBSDraughtEffects::HazeOf(const APawn* Hero) const
{
	const UBSItemSettings* Settings = UBSItemSettings::Get();
	float Left = 0.f;
	float Total = 0.f;
	const UWorld* World = GetWorld();
	if (DraughtHazeBlessing(Hero, Left, Total))
	{
		// Eased in from when it was first seen, not from the blessing's last start: a second swig refreshes the time
		// and the screen swims on without fading out and in again.
		const double Now = World ? World->GetTimeSeconds() : 0.0;
		const double Began = Now - FMath::Max(Total - Left, 0.f);
		FVector2D& Seen = HazeSince.FindOrAdd(Hero, FVector2D(Began, Now + Left));
		if (Began > Seen.Y + 0.25)
		{
			// The haze it knew had ended before this one began (a frame may not have looked between): this one is new.
			Seen.X = Began;
		}
		Seen.Y = Now + Left;
		return DraughtEase(static_cast<float>(Now - Seen.X), Left, Settings->HazeEaseIn, Settings->HazeEaseOut);
	}
	HazeSince.Remove(Hero);
	const FTold* Was = Hero ? Told.Find(const_cast<APawn*>(Hero)) : nullptr;
	if (Was && World)
	{
		const double Now = World->GetTimeSeconds();
		if (Now < Was->Ends)
		{
			return DraughtEase(static_cast<float>(Now - Was->Begins), static_cast<float>(Was->Ends - Now), Settings->HazeEaseIn, Settings->HazeEaseOut);
		}
	}
	return 0.f;
}

float UBSDraughtEffects::DriftFor(const APawn* Hero, float Forward, float Right) const
{
	const float Haze = HazeOf(Hero);
	const UWorld* World = GetWorld();
	if (Haze <= 0.f || !World)
	{
		return 0.f;
	}
	// Only while he walks; slow and uneven, so that it pulls one way for a few steps, then the other.
	const float Moving = FMath::Clamp(FMath::Abs(Forward) + FMath::Abs(Right), 0.f, 1.f);
	const float T = static_cast<float>(World->GetTimeSeconds());
	const float Pull = 0.8f * FMath::Sin(T * 0.55f) + 0.2f * FMath::Sin(T * 1.7f + 1.3f);
	return UBSItemSettings::Get()->DriftMost * Haze * Moving * Pull;
}

FVector2D UBSDraughtEffects::GetSwayOf(const APawn* Hero) const
{
	for (const FSwaying& Each : Swaying)
	{
		if (Each.Body.Get() == Hero)
		{
			return Each.Lean;
		}
	}
	return FVector2D::ZeroVector;
}

void UBSDraughtEffects::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	UWorld* World = GetWorld();
	if (!World || !World->HasBegunPlay())
	{
		return;
	}
	if (FBSNet::HasLocalPlayer(World))
	{
		TickScreen(DraughtOwnHero(World));
	}
	TickSway();
	// What the server told of others, once it is over.
	const double Now = World->GetTimeSeconds();
	for (auto It = Told.CreateIterator(); It; ++It)
	{
		if (!It->Key.IsValid() || It->Value.Ends <= Now)
		{
			It.RemoveCurrent();
		}
	}
}

void UBSDraughtEffects::TickScreen(APawn* Own)
{
	const float Strength = Own ? HazeOf(Own) : 0.f;
	UCameraComponent* Camera = Own ? Own->FindComponentByClass<UCameraComponent>() : nullptr;
	if (Strength <= 0.f || !Camera)
	{
		if (ScreenStrength > 0.f || HazeCamera.IsValid())
		{
			ClearScreen();
			UE_LOG(LogBrokenSky, Display, TEXT("Draught: the screen is clear again"));
		}
		return;
	}
	if (!HazeMaterial)
	{
		UMaterialInterface* Base = bMaterialMissing ? nullptr : TSoftObjectPtr<UMaterialInterface>(UBSItemSettings::Get()->HazeMaterial).LoadSynchronous();
		if (!Base)
		{
			if (!bMaterialMissing)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Draught: no haze material at %s (run Tools/Dreamer/ue_build_haze.py)"), *UBSItemSettings::Get()->HazeMaterial.ToString());
			}
			bMaterialMissing = true;
			return;
		}
		HazeMaterial = UMaterialInstanceDynamic::Create(Base, this);
	}
	if (HazeCamera.Get() != Camera)
	{
		ClearScreen();
		HazeCamera = Camera;
		Camera->PostProcessSettings.AddBlendable(HazeMaterial.Get(), 1.f);
		UE_LOG(LogBrokenSky, Display, TEXT("Draught: the screen swims (%s)"), *GetNameSafe(Own));
	}
	HazeMaterial->SetScalarParameterValue(DraughtStrengthParam, Strength);
	ScreenStrength = Strength;
}

void UBSDraughtEffects::ClearScreen()
{
	if (UCameraComponent* Camera = HazeCamera.Get(); Camera && HazeMaterial)
	{
		Camera->PostProcessSettings.RemoveBlendable(HazeMaterial.Get());
	}
	HazeCamera = nullptr;
	ScreenStrength = 0.f;
}

void UBSDraughtEffects::TickSway()
{
	// The sway is only seen: a dedicated server, which draws nothing, turns no mesh. A body gone while it swayed is
	// let go of here.
	Swaying.RemoveAll([](const FSwaying& Each) { return !Each.Body.IsValid(); });
	for (auto It = HazeSince.CreateIterator(); It; ++It)
	{
		if (!It->Key.IsValid())
		{
			It.RemoveCurrent();
		}
	}
	UWorld* World = GetWorld();
	if (!World || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}
	const UBSItemSettings* Settings = UBSItemSettings::Get();
	// Who may sway: every player's hero where the rules run, his own on a joined client, and those the server told of.
	TArray<APawn*> Heroes;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		if (const APlayerController* Controller = It->Get(); Controller && Controller->GetPawn())
		{
			Heroes.AddUnique(Controller->GetPawn());
		}
	}
	for (const TPair<TWeakObjectPtr<APawn>, FTold>& Each : Told)
	{
		if (APawn* Hero = Each.Key.Get())
		{
			Heroes.AddUnique(Hero);
		}
	}
	for (const FSwaying& Each : Swaying)
	{
		if (ACharacter* Body = Each.Body.Get())
		{
			Heroes.AddUnique(Body);
		}
	}
	const float T = static_cast<float>(World->GetTimeSeconds());
	for (APawn* Hero : Heroes)
	{
		ACharacter* Body = IBSHeroPawn::CharacterOf(Hero);
		USkeletalMeshComponent* Mesh = Body ? Body->GetMesh() : nullptr;
		if (!Mesh)
		{
			continue;
		}
		// On his feet only: not in the air, the water or a seat.
		const UCharacterMovementComponent* Moves = Body->GetCharacterMovement();
		const IBSHeroPawn* Pawn = Cast<IBSHeroPawn>(Body);
		const bool bOnFeet = Moves && Moves->MovementMode == MOVE_Walking && !(Pawn && Pawn->IsSeatLocked());
		const float Haze = bOnFeet ? HazeOf(Hero) : 0.f;
		const int32 Index = Swaying.IndexOfByPredicate([Body](const FSwaying& Each) { return Each.Body.Get() == Body; });
		if (Haze <= 0.f)
		{
			if (Index != INDEX_NONE)
			{
				Mesh->SetRelativeRotation(Swaying[Index].Base);
				Swaying.RemoveAtSwap(Index);
				UE_LOG(LogBrokenSky, Display, TEXT("Draught: %s stands straight again"), *GetNameSafe(Body));
			}
			continue;
		}
		if (Index == INDEX_NONE)
		{
			FSwaying Started;
			Started.Body = Body;
			Started.Base = Mesh->GetRelativeRotation().Quaternion();
			Started.Phase = static_cast<float>(GetTypeHash(Body->GetFName()) % 628) / 100.f;
			Swaying.Add(Started);
			UE_LOG(LogBrokenSky, Display, TEXT("Draught: %s begins to sway"), *GetNameSafe(Body));
		}
		FSwaying& Now = Swaying[Index == INDEX_NONE ? Swaying.Num() - 1 : Index];
		// From the feet: a slow lean to the sides with a wobble on it, and a little to and fro; more while he walks.
		const float Speed = FMath::Clamp(static_cast<float>(Body->GetVelocity().Size2D()) / 400.f, 0.f, 1.f);
		const float Amount = Haze * (0.7f + 0.3f * Speed);
		const float Roll = Settings->SwayRoll * Amount * (0.75f * FMath::Sin(T * 1.9f + Now.Phase) + 0.25f * FMath::Sin(T * 0.7f + 2.f * Now.Phase));
		const float Pitch = Settings->SwayPitch * Amount * FMath::Sin(T * 1.3f + Now.Phase);
		Now.Lean = FVector2D(Roll, Pitch);
		Mesh->SetRelativeRotation(FQuat(FRotator(Pitch, 0.f, Roll)) * Now.Base);
	}
}
