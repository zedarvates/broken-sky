#include "BSSpyglass.h"
#include "Net/BSOdycerIsolation.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSLoadingSubsystem.h"
#include "BSNpcSubsystem.h"
#include "BSQuestData.h"
#include "BSQuestSubsystem.h"
#include "BSText.h"
#include "BSUISubsystem.h"
#include "BrokenSky.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PawnMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "BSKeyMap.h"

// ------------------------------------------------------------------------------------------------ the subsystem

UBSSpyglassSubsystem* UBSSpyglassSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSSpyglassSubsystem>() : nullptr;
}

bool UBSSpyglassSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UBSSpyglassSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	UBSSpyglassCheats::RegisterWithCheatManagers();
}

void UBSSpyglassSubsystem::Deinitialize()
{
	Close(TEXT("the world ends"));
	Super::Deinitialize();
}

TStatId UBSSpyglassSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UBSSpyglassSubsystem, STATGROUP_Tickables);
}

bool UBSSpyglassSubsystem::TraceGround(const FVector& At, FVector& OutGround) const
{
	const UWorld* World = GetWorld();
	FHitResult Hit;
	FCollisionQueryParams Params(TEXT("BSSpyglassGround"), false);
	if (World && World->LineTraceSingleByObjectType(Hit, FVector(At.X, At.Y, 200000.0), FVector(At.X, At.Y, -200000.0), FCollisionObjectQueryParams(ECC_WorldStatic), Params))
	{
		OutGround = Hit.ImpactPoint;
		return true;
	}
	return false;
}

bool UBSSpyglassSubsystem::Open(FName InQuestId, FName InObjectiveId, const FVector& GlassPoint)
{
	UWorld* World = GetWorld();
	APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(this);
	if (!Controller || !Pawn || !Quests)
	{
		return false;
	}
	if (View.bOpen)
	{
		return true;
	}
	UBSUISubsystem* UI = UBSUISubsystem::Get(this);
	const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Pawn);
	if (Unit && (Unit->IsDead() || Unit->IsInCombat()))
	{
		if (UI)
		{
			UI->ShowError(BSLOC("Not in a fight"));
		}
		return false;
	}
	if (Controller->GetViewTarget() != Pawn)
	{
		return false;   // something else has the view (the photo camera, the title)
	}

	// The sights of the objective, each with the point the glass must look at.
	TArray<FBSQuestSight> Wanted;
	if (!Quests->GetSights(InQuestId, InObjectiveId, Wanted) || Wanted.Num() == 0)
	{
		return false;
	}
	const UBSSpyglassSettings* Settings = UBSSpyglassSettings::Get();
	const UBSNpcSubsystem* People = UBSNpcSubsystem::Get(this);
	View = FBSSpyglassView();
	for (const FBSQuestSight& Sight : Wanted)
	{
		FBSSpyglassSight One;
		One.Id = Sight.Id;
		One.Text = Sight.Text;
		One.bFound = Quests->IsSightFound(InQuestId, InObjectiveId, Sight.Id);
		if (Sight.bHasAim)
		{
			One.Aim = Sight.Aim;
		}
		else
		{
			FVector Place = FVector::ZeroVector;
			FString Name;
			if (!People || !People->GetPlaceLocation(Sight.Place, Place, Name))
			{
				UE_LOG(LogBrokenSky, Error, TEXT("Spyglass: the sight '%s' looks at '%s', which is no place of the level; it is left out"), *Sight.Id.ToString(), *Sight.Place.ToString());
				continue;
			}
			FVector Ground = Place;
			if (!TraceGround(Place, Ground))
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Spyglass: no ground under '%s' (%s); the sight is aimed at the glass's own height"), *Sight.Place.ToString(), *Sight.Id.ToString());
				Ground.Z = GlassPoint.Z;
			}
			// To the right as seen from the glass: a quarter turn clockwise from the way to it (x east, y south).
			const FVector Way = (Ground - GlassPoint).GetSafeNormal2D();
			One.Aim = Ground + FVector(0.0, 0.0, Settings->AimLift.FindRef(Sight.Id)) + FVector(-Way.Y, Way.X, 0.0) * Settings->AimSide.FindRef(Sight.Id);
		}
		View.Sights.Add(One);
	}
	if (View.Sights.Num() == 0)
	{
		return false;
	}

	// The eye: over the glass's foot, a step towards the middle of the sights, so that the stand is behind the lens.
	FVector Middle = FVector::ZeroVector;
	for (const FBSSpyglassSight& Sight : View.Sights)
	{
		Middle += Sight.Aim;
	}
	Middle /= View.Sights.Num();
	const FVector Towards = (Middle - GlassPoint).GetSafeNormal2D();
	Eye = GlassPoint + FVector(0.0, 0.0, Settings->EyeHeight) + Towards * Settings->EyeForward;
	// Forward until nothing near is in any sight's way (the ledge's own rim stood in the beacon's on the Long Look).
	{
		FCollisionQueryParams Params(TEXT("BSSpyglassClear"), false, Pawn);
		auto Clear = [this, World, &Params, Settings](const FVector& From)
		{
			for (const FBSSpyglassSight& Sight : View.Sights)
			{
				FHitResult Hit;
				const FVector Way = (Sight.Aim - From).GetSafeNormal();
				const double Far = FMath::Min(static_cast<double>(Settings->ClearDistance), FVector::Dist(Sight.Aim, From) * 0.8);
				if (World->LineTraceSingleByChannel(Hit, From, From + Way * Far, ECC_Visibility, Params))
				{
					return false;
				}
			}
			return true;
		};
		const FVector Start = Eye;
		bool bClear = false;
		float Went = 0.f;
		for (; Went <= Settings->EyeForwardMost; Went += 100.f)
		{
			if (Clear(Start + Towards * Went))
			{
				bClear = true;
				break;
			}
		}
		if (bClear)
		{
			// A little further, if that is clear too: past the bushes on the rim, which stop no trace.
			const float More = (Went > 0.f && Clear(Start + Towards * (Went + Settings->EyeClearMargin))) ? Settings->EyeClearMargin : 0.f;
			Eye = Start + Towards * (Went + More);
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Spyglass: the eye is %.0f cm in front of the glass (%s)"), Settings->EyeForward + FVector::Dist2D(Eye, Start),
			bClear ? TEXT("every sight's way is clear from there") : TEXT("no clear place found: something near stands in a sight's way"));
	}

	// The limits: every sight inside them with room round it.
	const float MiddleYaw = static_cast<float>(Towards.Rotation().Yaw);
	float LowYaw = 0.f;
	float HighYaw = 0.f;
	float LowPitch = 0.f;
	float HighPitch = 0.f;
	int32 First = INDEX_NONE;
	for (int32 Index = 0; Index < View.Sights.Num(); ++Index)
	{
		const FRotator To = (View.Sights[Index].Aim - Eye).Rotation();
		const float Yaw = FRotator::NormalizeAxis(static_cast<float>(To.Yaw) - MiddleYaw);
		const float Pitch = FRotator::NormalizeAxis(static_cast<float>(To.Pitch));
		LowYaw = Index == 0 ? Yaw : FMath::Min(LowYaw, Yaw);
		HighYaw = Index == 0 ? Yaw : FMath::Max(HighYaw, Yaw);
		LowPitch = Index == 0 ? Pitch : FMath::Min(LowPitch, Pitch);
		HighPitch = Index == 0 ? Pitch : FMath::Max(HighPitch, Pitch);
		if (First == INDEX_NONE && !View.Sights[Index].bFound)
		{
			First = Index;
		}
	}
	YawMin = MiddleYaw + LowYaw - Settings->YawMargin;
	YawMax = MiddleYaw + HighYaw + Settings->YawMargin;
	PitchMin = LowPitch - Settings->PitchMargin;
	PitchMax = HighPitch + Settings->PitchMargin;

	// It opens beside the first sight not yet found (all found: on the first).
	const FRotator Start = (View.Sights[FMath::Max(First, 0)].Aim - Eye).Rotation();
	View.Yaw = MiddleYaw + FRotator::NormalizeAxis(static_cast<float>(Start.Yaw) - MiddleYaw) + (First != INDEX_NONE ? Settings->StartOffsetYaw : 0.f);
	View.Pitch = FRotator::NormalizeAxis(static_cast<float>(Start.Pitch));
	View.FieldOfView = FMath::Clamp(Settings->StartFieldOfView, Settings->MinFieldOfView, Settings->MaxFieldOfView);
	ClampView();

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.ObjectFlags |= RF_Transient;
	ACameraActor* Made = World->SpawnActor<ACameraActor>(Eye, FRotator(View.Pitch, View.Yaw, 0.f), Params);
	if (!Made)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Spyglass: the camera could not be made"));
		View = FBSSpyglassView();
		return false;
	}
	UCameraComponent* Lens = Made->GetCameraComponent();
	Lens->SetConstraintAspectRatio(false);
	Lens->SetFieldOfView(View.FieldOfView);
	Lens->PostProcessBlendWeight = 1.f;
	Lens->PostProcessSettings.bOverride_MotionBlurAmount = true;
	Lens->PostProcessSettings.MotionBlurAmount = 0.f;
	Camera = Made;

	// The hero stands where he is and is not in the picture; the play camera's own turning is read by TickLook.
	Player = Controller;
	HeldControl = Controller->GetControlRotation();
	WorkControl = FRotator(0.0, HeldControl.Yaw, 0.0);
	Controller->SetControlRotation(WorkControl);
	// No key that was down when it opened stays down under it (a move key, a mouse button): their releases would not
	// be heard by what the glass's keys block.
	Controller->FlushPressedKeys();
	PawnAtOpen = Pawn->GetActorLocation();
	if (UPawnMovementComponent* Movement = Pawn->GetMovementComponent())
	{
		Movement->StopMovementImmediately();
	}
	bHidPawn = !Controller->HiddenActors.Contains(Pawn);
	if (bHidPawn)
	{
		Controller->HiddenActors.Add(Pawn);
	}
	HiddenPawn = Pawn;
	if (Controller->PlayerCameraManager)
	{
		Controller->PlayerCameraManager->StopAllCameraShakes(true);
	}
	Controller->SetViewTarget(Made);

	// Its own keys on top of every other: F and Escape leave it, the wheel zooms, and nothing under it hears a key
	// (no skill, no jump, no mount, no menu) while the glass is open.
	// Leaving is the Talk key, the player's own (UBSKeyMap); Escape and the wheel stay fixed.
	Input = NewObject<UEnhancedInputComponent>(Controller, TEXT("BSSpyglassInput"));
	Input->bBlockInput = true;
	UBSKeyMap::Bind(this, Input, EBSKey::Interact, ETriggerEvent::Started, this, &UBSSpyglassSubsystem::OnLeaveKey);
	Input->BindKey(EKeys::Escape, IE_Pressed, this, &UBSSpyglassSubsystem::OnEscapeKey);
	Input->BindKey(EKeys::MouseScrollUp, IE_Pressed, this, &UBSSpyglassSubsystem::OnZoomIn);
	Input->BindKey(EKeys::MouseScrollDown, IE_Pressed, this, &UBSSpyglassSubsystem::OnZoomOut);
	Controller->PushInputComponent(Input);

	QuestId = InQuestId;
	ObjectiveId = InObjectiveId;
	HoldLeft = 0.f;
	bHoldBegun = false;
	OpenedReal = FPlatformTime::Seconds();
	View.bOpen = true;
	View.OpenedAt = World->GetTimeSeconds();
	UE_LOG(LogBrokenSky, Display, TEXT("Spyglass: opened for %s %s at %s: %d sights, field of view %.1f, yaw %.1f to %.1f, pitch %.1f to %.1f"), *QuestId.ToString(), *ObjectiveId.ToString(),
		*Eye.ToCompactString(), View.Sights.Num(), View.FieldOfView, YawMin, YawMax, PitchMin, PitchMax);
	return true;
}

void UBSSpyglassSubsystem::Close(const TCHAR* Why)
{
	if (!View.bOpen && !Camera)
	{
		return;
	}
	APlayerController* Controller = Player.Get();
	if (Controller)
	{
		if (Input)
		{
			Controller->PopInputComponent(Input);
		}
		if (AActor* Hidden = HiddenPawn.Get(); Hidden && bHidPawn)
		{
			Controller->HiddenActors.Remove(Hidden);
		}
		// Only if the view is still the glass's: whoever took it since keeps it. To the pawn he has now (it may be
		// another than the one that opened the glass), or to the controller itself if he has none: never left on a
		// camera that is about to be destroyed.
		if (Camera && Controller->GetViewTarget() == Camera)
		{
			Controller->SetViewTarget(Controller->GetPawn() ? static_cast<AActor*>(Controller->GetPawn()) : static_cast<AActor*>(Controller));
		}
		// His own look comes back only if the glass's working rotation is still what the controller holds: if something
		// else has turned him since (a new pawn, a teleport that faced him), that stands.
		if (Controller->GetControlRotation().Equals(WorkControl, 0.01))
		{
			Controller->SetControlRotation(HeldControl);
		}
	}
	if (Camera)
	{
		Camera->Destroy();
	}
	Camera = nullptr;
	Input = nullptr;
	Player.Reset();
	HiddenPawn.Reset();
	bHidPawn = false;
	int32 Found = 0;
	for (const FBSSpyglassSight& Sight : View.Sights)
	{
		Found += Sight.bFound ? 1 : 0;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Spyglass: closed (%s); %d of %d sights found"), Why, Found, View.Sights.Num());
	View = FBSSpyglassView();
	HoldLeft = 0.f;
}

void UBSSpyglassSubsystem::Unfind(FName InQuestId, FName InObjectiveId, FName SightId)
{
	if (!View.bOpen || QuestId != InQuestId || ObjectiveId != InObjectiveId)
	{
		return;
	}
	for (FBSSpyglassSight& Sight : View.Sights)
	{
		if (Sight.Id == SightId)
		{
			Sight.bFound = false;
		}
	}
}

void UBSSpyglassSubsystem::TakeFound()
{
	const UBSQuestSubsystem* Quests = View.bOpen ? UBSQuestSubsystem::Get(this) : nullptr;
	for (FBSSpyglassSight& Sight : View.Sights)
	{
		if (Quests && !Sight.bFound && Quests->IsSightFound(QuestId, ObjectiveId, Sight.Id))
		{
			Sight.bFound = true;
		}
	}
}

void UBSSpyglassSubsystem::OnLeaveKey()
{
	// The press that opened the glass may still be on its way through the keys: it does not close it again.
	if (FPlatformTime::Seconds() - OpenedReal >= UBSSpyglassSettings::Get()->LeaveKeyWait)
	{
		Close(TEXT("the player left it"));
	}
}

void UBSSpyglassSubsystem::OnEscapeKey()
{
	Close(TEXT("the player left it"));
}

bool UBSSpyglassSubsystem::IsViewOnGlass() const
{
	const APlayerController* Controller = Player.Get();
	return View.bOpen && Camera && Controller && Controller->GetViewTarget() == Camera;
}

void UBSSpyglassSubsystem::OnZoomIn()
{
	SetFieldOfView(View.FieldOfView * UBSSpyglassSettings::Get()->ZoomStep);
}

void UBSSpyglassSubsystem::OnZoomOut()
{
	SetFieldOfView(View.FieldOfView / UBSSpyglassSettings::Get()->ZoomStep);
}

void UBSSpyglassSubsystem::SetFieldOfView(float Degrees)
{
	if (!View.bOpen)
	{
		return;
	}
	const UBSSpyglassSettings* Settings = UBSSpyglassSettings::Get();
	View.FieldOfView = FMath::Clamp(Degrees, Settings->MinFieldOfView, FMath::Max(Settings->MaxFieldOfView, Settings->MinFieldOfView));
	ApplyView();
}

void UBSSpyglassSubsystem::ClampView()
{
	View.Yaw = FMath::Clamp(View.Yaw, YawMin, YawMax);
	View.Pitch = FMath::Clamp(View.Pitch, PitchMin, PitchMax);
}

void UBSSpyglassSubsystem::ApplyView()
{
	if (Camera)
	{
		Camera->SetActorLocationAndRotation(Eye, FRotator(View.Pitch, View.Yaw, 0.f));
		Camera->GetCameraComponent()->SetFieldOfView(View.FieldOfView);
	}
}

float UBSSpyglassSubsystem::LensHalfAngle() const
{
	int32 Width = 1920;
	int32 Height = 1080;
	if (const APlayerController* Controller = Player.Get())
	{
		Controller->GetViewportSize(Width, Height);
	}
	if (Width <= 0 || Height <= 0)
	{
		return View.FieldOfView * 0.25f;
	}
	// The field of view is across the picture's width; the lens's radius is a share of its smaller side.
	const float Radius = UBSSpyglassSettings::Get()->LensShare * FMath::Min(Width, Height);
	return FMath::RadiansToDegrees(FMath::Atan(Radius / (Width * 0.5f) * FMath::Tan(FMath::DegreesToRadians(View.FieldOfView * 0.5f))));
}

void UBSSpyglassSubsystem::TickLook(APlayerController& Controller, float DeltaTime)
{
	if (!View.bOpen || Player.Get() != &Controller)
	{
		return;
	}
	if (!Camera || Controller.GetViewTarget() != Camera || Controller.GetPawn() != HiddenPawn.Get())
	{
		return;   // Tick closes it; nothing is taken from a controller whose view or pawn is no longer the glass's
	}
	const FRotator Turned = (Controller.GetControlRotation() - WorkControl).GetNormalized();
	if (!Turned.IsNearlyZero(0.0001))
	{
		const float Rate = View.FieldOfView / FMath::Max(UBSSpyglassSettings::Get()->LookRateFieldOfView, 1.f);
		View.Yaw += static_cast<float>(Turned.Yaw) * Rate;
		View.Pitch += static_cast<float>(Turned.Pitch) * Rate;
		ClampView();
		ApplyView();
		Controller.SetControlRotation(WorkControl);
	}
}

void UBSSpyglassSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	if (!View.bOpen)
	{
		return;
	}
	const UWorld* World = GetWorld();
	APlayerController* Controller = Player.Get();
	APawn* Pawn = Controller ? Controller->GetPawn() : nullptr;
	UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(this);
	if (!World || !Controller || !Pawn || !Camera || !Quests)
	{
		Close(TEXT("the player is gone"));
		return;
	}
	if (Pawn != HiddenPawn.Get())
	{
		Close(TEXT("the player has another body"));
		return;
	}
	// Whoever else takes the view has it; a fight, a death or the loading screen ends the look.
	if (Controller->GetViewTarget() != Camera)
	{
		Close(TEXT("something else took the view"));
		return;
	}
	const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Pawn);
	if (Unit && (Unit->IsDead() || Unit->IsInCombat()))
	{
		Close(TEXT("a fight"));
		return;
	}
	if (UBSLoadingSubsystem::IsCovering(this))
	{
		Close(TEXT("the loading screen"));
		return;
	}
	// (Ready to hand in is the moment after the last sight: the glass stays open on it, its line showing.)
	if (const EBSQuestState State = Quests->GetQuestState(QuestId); State != EBSQuestState::Active && State != EBSQuestState::ReadyToTurnIn)
	{
		Close(TEXT("the quest is no longer in the log"));
		return;
	}
	const UBSSpyglassSettings* Settings = UBSSpyglassSettings::Get();
	View.HeroMoved = static_cast<float>(FVector::Dist(Pawn->GetActorLocation(), PawnAtOpen));

	// The sight nearest the middle of the lens, if it is near enough and not yet found, is being held.
	const FVector Forward = FRotator(View.Pitch, View.Yaw, 0.f).Vector();
	View.LensHalfAngle = LensHalfAngle();
	const float Reach = FMath::Max(View.LensHalfAngle * Settings->AimShare, 0.2f);
	int32 Nearest = INDEX_NONE;
	float NearestOff = Reach;
	for (int32 Index = 0; Index < View.Sights.Num(); ++Index)
	{
		FBSSpyglassSight& Sight = View.Sights[Index];
		const FVector To = (Sight.Aim - Eye).GetSafeNormal();
		Sight.OffDegrees = FMath::RadiansToDegrees(FMath::Acos(FMath::Clamp(static_cast<float>(FVector::DotProduct(Forward, To)), -1.f, 1.f)));
		const FRotator Towards = To.Rotation();
		Sight.OffYaw = FRotator::NormalizeAxis(static_cast<float>(Towards.Yaw) - View.Yaw);
		Sight.OffPitch = FRotator::NormalizeAxis(static_cast<float>(Towards.Pitch) - View.Pitch);
		if (!Sight.bFound && Sight.OffDegrees <= NearestOff)
		{
			NearestOff = Sight.OffDegrees;
			Nearest = Index;
		}
	}
	if (Nearest != View.Held)
	{
		View.Held = Nearest;
		HoldLeft = 0.f;
		bHoldBegun = false;
	}
	if (View.Held == INDEX_NONE)
	{
		View.HeldShare = 0.f;
		return;
	}
	// The hold is counted from the second look at it, and a long frame counts as a tenth of a second: a hitch in the
	// frame that first sees a sight in the middle does not find it at once.
	if (!bHoldBegun)
	{
		bHoldBegun = true;
		View.HeldShare = 0.f;
		return;
	}
	HoldLeft += FMath::Min(DeltaTime, 0.1f);
	View.HeldShare = FMath::Clamp(HoldLeft / FMath::Max(Settings->HoldSeconds, 0.05f), 0.f, 1.f);
	if (View.HeldShare >= 1.f)
	{
		FBSSpyglassSight& Sight = View.Sights[View.Held];
		Sight.bFound = true;
		View.Line = Sight.Text;
		View.LineAt = World->GetTimeSeconds();
		View.Held = INDEX_NONE;
		View.HeldShare = 0.f;
		HoldLeft = 0.f;
		// The quest counts it and says its line in the chat. If the objective is gone (the quest was given up through
		// a test), the glass has nothing left to count and closes.
		if (!Quests->CountSight(QuestId, ObjectiveId, Sight.Id))
		{
			Close(TEXT("the objective is no longer open"));
		}
	}
}

bool UBSSpyglassSubsystem::AimAt(const FString& Word, float OffYaw, float OffPitch)
{
	if (!View.bOpen)
	{
		return false;
	}
	int32 Index = INDEX_NONE;
	if (Word.IsNumeric())
	{
		Index = FCString::Atoi(*Word) - 1;
	}
	else
	{
		Index = View.Sights.IndexOfByPredicate([&Word](const FBSSpyglassSight& Sight) { return Sight.Id.ToString().Equals(Word, ESearchCase::IgnoreCase); });
	}
	if (!View.Sights.IsValidIndex(Index))
	{
		return false;
	}
	const FRotator To = (View.Sights[Index].Aim - Eye).Rotation();
	const float Mid = (YawMin + YawMax) * 0.5f;
	View.Yaw = Mid + FRotator::NormalizeAxis(static_cast<float>(To.Yaw) - Mid) + OffYaw;
	View.Pitch = FRotator::NormalizeAxis(static_cast<float>(To.Pitch)) + OffPitch;
	ClampView();
	ApplyView();
	return true;
}

void UBSSpyglassSubsystem::LogStatus() const
{
	if (!View.bOpen)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSSpyglass: closed"));
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSSpyglass: open for %s %s | eye %s | yaw %.2f (%.1f to %.1f) pitch %.2f (%.1f to %.1f) field of view %.2f | the lens's half angle %.2f, a sight counts within %.2f | held %d, %.0f%%"),
		*QuestId.ToString(), *ObjectiveId.ToString(), *Eye.ToCompactString(), View.Yaw, YawMin, YawMax, View.Pitch, PitchMin, PitchMax, View.FieldOfView, LensHalfAngle(),
		LensHalfAngle() * UBSSpyglassSettings::Get()->AimShare, View.Held, View.HeldShare * 100.f);
	for (const FBSSpyglassSight& Sight : View.Sights)
	{
		const FRotator To = (Sight.Aim - Eye).Rotation();
		UE_LOG(LogBrokenSky, Display, TEXT("BSSpyglass  %s: %s | aim %s, %.0f m away, yaw %.2f pitch %.2f | %.2f degrees off the middle | %s"), *Sight.Id.ToString(), Sight.bFound ? TEXT("found") : TEXT("not found"),
			*Sight.Aim.ToCompactString(), FVector::Dist(Sight.Aim, Eye) / 100.0, FRotator::NormalizeAxis(static_cast<float>(To.Yaw)), FRotator::NormalizeAxis(static_cast<float>(To.Pitch)), Sight.OffDegrees, *Sight.Text);
	}
}

// ------------------------------------------------------------------------------------------------ the test commands

void UBSSpyglassCheats::RegisterWithCheatManagers()
{
	static bool bRegistered = false;
	if (bRegistered)
	{
		return;
	}
	bRegistered = true;
	UCheatManager::RegisterForOnCheatManagerCreated(FOnCheatManagerCreated::FDelegate::CreateLambda([](UCheatManager* Manager)
	{
		if (Manager && !Manager->FindCheatManagerExtension(UBSSpyglassCheats::StaticClass()))
		{
			Manager->AddCheatManagerExtension(NewObject<UBSSpyglassCheats>(Manager));
		}
	}));
}

void UBSSpyglassCheats::BSSpyglass(const FString& What)
{
	UBSSpyglassSubsystem* Glass = UBSSpyglassSubsystem::Get(this);
	if (!Glass)
	{
		return;
	}
	if (What.Equals(TEXT("close"), ESearchCase::IgnoreCase))
	{
		Glass->Close(TEXT("the test closed it"));
	}
	Glass->LogStatus();
}

void UBSSpyglassCheats::BSSpyglassAim(const FString& Sight, float OffYaw, float OffPitch)
{
	UBSSpyglassSubsystem* Glass = UBSSpyglassSubsystem::Get(this);
	if (!Glass || !Glass->AimAt(Sight, OffYaw, OffPitch))
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSpyglassAim %s: NO, the glass is closed or has no such sight"), *Sight);
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSSpyglassAim %s %.2f %.2f: the glass looks there"), *Sight, OffYaw, OffPitch);
}

void UBSSpyglassCheats::BSSpyglassZoom(float FieldOfView)
{
	if (UBSSpyglassSubsystem* Glass = UBSSpyglassSubsystem::Get(this))
	{
		Glass->SetFieldOfView(FieldOfView);
		UE_LOG(LogBrokenSky, Display, TEXT("BSSpyglassZoom %.2f: the field of view is %.2f"), FieldOfView, Glass->GetView().FieldOfView);
	}
}

void UBSSpyglassCheats::BSSpyglassExpect(const FString& What, const FString& Value)
{
	const UBSSpyglassSubsystem* Glass = UBSSpyglassSubsystem::Get(this);
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (!Glass || !Controller)
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSpyglassExpect %s %s: NO, no player"), *What, *Value);
		return;
	}
	const FBSSpyglassView& View = Glass->GetView();
	FString Key = What;
	FString Rest;
	What.Split(TEXT("."), &Key, &Rest);
	FString Is;
	bool bYes = false;
	if (Key == TEXT("open"))
	{
		Is = View.bOpen ? TEXT("1") : TEXT("0");
		bYes = Is == Value;
	}
	else if (Key == TEXT("found"))
	{
		// found.<sight> 1|0
		const FBSSpyglassSight* Sight = View.Sights.FindByPredicate([&Rest](const FBSSpyglassSight& One) { return One.Id.ToString().Equals(Rest, ESearchCase::IgnoreCase); });
		Is = !Sight ? TEXT("no such sight") : (Sight->bFound ? TEXT("1") : TEXT("0"));
		bYes = Is == Value;
	}
	else if (Key == TEXT("count"))
	{
		int32 Found = 0;
		for (const FBSSpyglassSight& Sight : View.Sights)
		{
			Found += Sight.bFound ? 1 : 0;
		}
		Is = FString::FromInt(Found);
		bYes = Is == Value;
	}
	else if (Key == TEXT("fov"))
	{
		Is = FString::Printf(TEXT("%.2f"), View.FieldOfView);
		bYes = View.bOpen && FMath::Abs(View.FieldOfView - FCString::Atof(*Value)) <= 0.1f;
	}
	else if (Key == TEXT("view"))
	{
		// What the player sees through: the glass's own camera, or the hero's.
		const AActor* Target = Controller->GetViewTarget();
		Is = (Target && Target == Controller->GetPawn()) ? TEXT("hero") : (Glass->IsViewOnGlass() ? TEXT("glass") : TEXT("other"));
		bYes = Is == Value;
	}
	else if (Key == TEXT("hud"))
	{
		const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
		Is = (UI && UI->IsPartVisible(TEXT("player"))) ? TEXT("1") : TEXT("0");
		bYes = Is == Value;
	}
	else if (Key == TEXT("held"))
	{
		Is = View.Sights.IsValidIndex(View.Held) ? View.Sights[View.Held].Id.ToString() : FString(TEXT("none"));
		bYes = Is.Equals(Value, ESearchCase::IgnoreCase);
	}
	else if (Key == TEXT("moved"))
	{
		Is = FString::Printf(TEXT("%.0f cm"), View.HeroMoved);
		bYes = View.bOpen && View.HeroMoved <= FCString::Atof(*Value);
	}
	else if (Key == TEXT("menu"))
	{
		const UBSUISubsystem* UI = UBSUISubsystem::Get(this);
		Is = (UI && (UI->GetModel().bMenuOpen || UI->GetModel().bSettingsOpen)) ? TEXT("1") : TEXT("0");
		bYes = Is == Value;
	}
	else if (Key == TEXT("yaw") || Key == TEXT("pitch"))
	{
		const float Now = Key == TEXT("yaw") ? View.Yaw : View.Pitch;
		Is = FString::Printf(TEXT("%.2f"), Now);
		bYes = View.bOpen && FMath::Abs(FRotator::NormalizeAxis(Now - FCString::Atof(*Value))) <= 0.25f;
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSpyglassExpect %s: NO, no such check (open, found.<sight>, count, fov, view, hud, held, yaw, pitch, moved, menu)"), *What);
		return;
	}
	if (bYes)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSSpyglassExpect %s %s: yes"), *What, *Value);
	}
	else
	{
		UE_LOG(LogBrokenSky, Error, TEXT("BSSpyglassExpect %s %s: NO, it is %s"), *What, *Value, *Is);
	}
}
