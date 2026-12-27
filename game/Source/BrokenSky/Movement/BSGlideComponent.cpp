#include "BSGlideComponent.h"
#include "BSGameState.h"
#include "BSGlideWind.h"
#include "BSAudioSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "DevTools/BSDevSubsystem.h"
#include "BSEffectsData.h"
#include "BSEffectsSubsystem.h"
#include "BSActionAnimator.h"
#include "BSHeroCharacter.h"
#include "BSMountComponent.h"
#include "BSMoveSettings.h"
#include "BSMoveSubsystem.h"
#include "BSNet.h"
#include "BSSwimComponent.h"
#include "BSWorldEdge.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	/** The seconds his movement goes this frame, against which the next frame judges the step it made: the whole frame,
	 *  but on a client joined to a server his own hero's move is at most the engine's MaxMoveDeltaTime (0.125 s: the
	 *  server would clamp a longer one anyway), however long the frame. After a long frame there (the game stood still
	 *  while it made a person's body near him) his step is that much shorter, and it is no wall (online-003: two runs of
	 *  online_two_heroes ended the glide as a wall 2.1 s in, each after such a frame). */
	float MovedSeconds(const ACharacter* Hero, float DeltaTime)
	{
		const UCharacterMovementComponent* Move = Hero && Hero->GetLocalRole() == ROLE_AutonomousProxy ? Hero->GetCharacterMovement() : nullptr;
		const FNetworkPredictionData_Client_Character* Data = Move ? Move->GetPredictionData_Client_Character() : nullptr;
		return Data && Data->MaxMoveDeltaTime > 0.f ? FMath::Min(DeltaTime, Data->MaxMoveDeltaTime * Hero->GetActorTimeDilation()) : DeltaTime;
	}

	/** The hero's glide and swim clips, as his animation has them (false: no hero's animation on that body). */
	bool GlideClipsOf(const ACharacter* Hero, FBSMoveClips& Out)
	{
		const IBSActionAnimator* Mixer = (Hero && Hero->GetMesh()) ? Cast<IBSActionAnimator>(Hero->GetMesh()->GetAnimInstance()) : nullptr;
		return Mixer && Mixer->GetMoveClips(Out);
	}
}

UBSGlideComponent::UBSGlideComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
}

ACharacter* UBSGlideComponent::GetHero() const
{
	return IBSHeroPawn::CharacterOf(GetOwner());
}

IBSHeroPawn* UBSGlideComponent::GetHeroBody() const
{
	return Cast<IBSHeroPawn>(GetOwner());
}

UBSMountComponent* UBSGlideComponent::GetOwnMount() const
{
	if (!OwnMount.IsValid() && GetOwner())
	{
		OwnMount = GetOwner()->FindComponentByClass<UBSMountComponent>();
	}
	return OwnMount.Get();
}

UBSSwimComponent* UBSGlideComponent::GetOwnSwim() const
{
	if (!OwnSwim.IsValid() && GetOwner())
	{
		OwnSwim = GetOwner()->FindComponentByClass<UBSSwimComponent>();
	}
	return OwnSwim.Get();
}

void UBSGlideComponent::BeginPlay()
{
	Super::BeginPlay();
	ACharacter* Hero = GetHero();
	if (!Hero)
	{
		return;
	}
	Heading = Hero->GetActorRotation().Yaw;
	// The glide writes the velocity the fall of the same frame then moves him by.
	Hero->GetCharacterMovement()->AddTickPrerequisiteComponent(this);
	Hero->LandedDelegate.AddDynamic(this, &UBSGlideComponent::OnHeroLanded);
	Hero->MovementModeChangedDelegate.AddDynamic(this, &UBSGlideComponent::OnFallModeChanged);
	Hero->OnCharacterMovementUpdated.AddDynamic(this, &UBSGlideComponent::MeasureFall);
}

void UBSGlideComponent::SetHasGlider(bool bHas)
{
	if (bHasGlider == bHas)
	{
		return;
	}
	bHasGlider = bHas;
	if (!bHas && bGliding)
	{
		Finish(EBSGlideEnd::Closed);
	}
	UpdateGliderMeshes();
}

void UBSGlideComponent::SetGliderCarried(bool bCarried)
{
	bCarriedOnly = bCarried;
	UpdateGliderMeshes();
}

bool UBSGlideComponent::BeginGlide(FString* OutWhyNot)
{
	auto No = [OutWhyNot](const TCHAR* Why)
	{
		if (OutWhyNot)
		{
			*OutWhyNot = Why;
		}
		return false;
	};
	ACharacter* Hero = GetHero();
	if (!Hero)
	{
		return No(TEXT("no hero"));
	}
	if (FBSNet::IsNetDriven(Hero))
	{
		return No(TEXT("online, his own machine opens his wing"));
	}
	if (bGliding)
	{
		return No(TEXT("he glides already"));
	}
	if (!bHasGlider)
	{
		return No(TEXT("he has no glider"));
	}
	if (GetOwnMount()->HasMount())
	{
		return No(TEXT("he is on a mount"));
	}
	UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
	if (!Move->IsFalling())
	{
		return No(TEXT("he is not in the air"));
	}
	if (ReopenLeft > 0.f)
	{
		return No(TEXT("the wing was closed a moment ago"));
	}
	if (const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero); Unit && Unit->IsDead())
	{
		return No(TEXT("he is dead"));
	}
	MeasureGround();
	if (HeightOverGround < MinOpenHeight)
	{
		return No(TEXT("he is too low over the ground"));
	}

	bGliding = true;
	GlideSeconds = 0.f;
	TrackLength = 0.f;
	BlockedSeconds = 0.f;
	StepSeconds = 0.f;
	StepSpeed = 0.f;
	LaunchLeft = 0.f;
	LogLeft = 1.f;
	StartLocation = LastLocation = Hero->GetActorLocation();
	Heading = Hero->GetActorRotation().Yaw;

	// The fall he is in becomes the glide: what he has forward along his heading, and all of his speed down.
	const FVector Velocity = Move->Velocity;
	const FVector Forward = FRotator(0.f, Heading, 0.f).Vector();
	ForwardSpeed = FMath::Max(static_cast<float>(FVector::DotProduct(Velocity, Forward)), 0.f);
	SinkSpeed = -static_cast<float>(Velocity.Z);
	SavedGravityScale = Move->GravityScale;
	Move->GravityScale = 0.f;

	if (!bMeshTilted)
	{
		RestMeshLocation = Hero->GetMesh()->GetRelativeLocation();
		RestMeshRotation = Hero->GetMesh()->GetRelativeRotation().Quaternion();
		bMeshTilted = true;
	}
	GetHeroBody()->SetCameraStretch(CameraDistanceScale, CameraRise, CameraFieldOfView);
	UpdateGliderMeshes();
	SetComponentTickEnabled(true);

	const UBSMoveSettings* Settings = UBSMoveSettings::Get();
	UBSMoveSubsystem* World = UBSMoveSubsystem::Get(this);
	StartPlace = World ? World->PlaceAt(StartLocation) : FName();
	if (UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(this))
	{
		if (!Settings->GlideOpenSound.IsNone())
		{
			Audio->PlayEventAt(Settings->GlideOpenSound, StartLocation);
		}
		if (Hero->IsPlayerControlled() && !Settings->GlideMusicPlace.IsNone())
		{
			Audio->SetMusicPlace(Settings->GlideMusicPlace);
		}
	}
	OnGlideBegan.Broadcast(Hero, StartLocation, StartPlace);
	if (World)
	{
		World->NotifyGlideBegan(Hero, StartLocation, StartPlace);
	}
	return true;
}

bool UBSGlideComponent::ToggleFromKey()
{
	ACharacter* Hero = GetHero();
	if (!Hero)
	{
		return false;
	}
	if (bGliding)
	{
		Finish(EBSGlideEnd::Closed);
		return true;
	}
	if (!bHasGlider && UBSMoveSettings::Get()->bPlayerStartsWithGlider && Hero->IsPlayerControlled())
	{
		SetHasGlider(true);
	}
	return BeginGlide();
}

bool UBSGlideComponent::Launch()
{
	ACharacter* Hero = GetHero();
	// Not on a mount, and not afloat: there is no running jump out of deep water.
	const UBSMountComponent* Mount = GetOwnMount();
	const UBSSwimComponent* Swim = GetOwnSwim();
	if (!Hero || !bHasGlider || bGliding || (Mount && Mount->HasMount()) || (Swim && Swim->IsSwimming()) || FBSNet::IsNetDriven(Hero))
	{
		return false;
	}
	if (!Hero->GetCharacterMovement()->IsFalling())
	{
		// A running jump along his facing: over an edge it carries him out to where the wing may open.
		const FVector Forward = FRotator(0.f, Hero->GetActorRotation().Yaw, 0.f).Vector();
		Hero->LaunchCharacter(Forward * LaunchForward + FVector(0.0, 0.0, LaunchUp), true, true);
	}
	else if (BeginGlide())
	{
		return true;
	}
	LaunchLeft = LaunchWaitSeconds;
	SetComponentTickEnabled(true);
	return true;
}

bool UBSGlideComponent::SteerTo(FVector Point)
{
	TArray<FVector> One;
	One.Add(Point);
	return SteerAlong(One);
}

bool UBSGlideComponent::SteerAlong(const TArray<FVector>& Points)
{
	// Only a glide, or a launch that waits for its drop, can be steered: a course left over from a glide that
	// never began would take the next one somewhere nobody meant.
	if ((!bGliding && LaunchLeft <= 0.f) || Points.Num() == 0)
	{
		return false;
	}
	SteerPoints = Points;
	SteerIndex = 0;
	return true;
}

void UBSGlideComponent::StopSteering()
{
	SteerPoints.Reset();
	SteerIndex = 0;
}

void UBSGlideComponent::SetInput(float Forward, float Right)
{
	InputForward = FMath::Clamp(Forward, -1.f, 1.f);
	InputRight = FMath::Clamp(Right, -1.f, 1.f);
}

void UBSGlideComponent::OnFallModeChanged(ACharacter* Hero, EMovementMode PreviousMode, uint8 PreviousCustomMode)
{
	// Movement may leave the ground and land within a single long step.
	bFallingUnassisted = Hero && Hero->IsPlayerControlled() && Hero->GetCharacterMovement()->IsFalling() && !bGliding;
	if (bFallingUnassisted)
	{
		FallTopZ = Hero->GetActorLocation().Z;
	}
}

void UBSGlideComponent::MeasureFall(float DeltaSeconds, FVector OldLocation, FVector OldVelocity)
{
	const ACharacter* Hero = GetHero();
	const UCharacterMovementComponent* Move = Hero ? Hero->GetCharacterMovement() : nullptr;
	if (!Move || !Hero->IsPlayerControlled() || !Move->IsFalling() || bGliding)
	{
		bFallingUnassisted = false;
		return;
	}
	const double Z = Hero->GetActorLocation().Z;
	// A warp to another ledge starts a new fall. It must never count the gap between the two places.
	if (!bFallingUnassisted || Move->bJustTeleported)
	{
		FallTopZ = Move->bJustTeleported ? Z : FMath::Max(OldLocation.Z, Z);
		bFallingUnassisted = true;
	}
	FallTopZ = FMath::Max(FallTopZ, Z);
}

void UBSGlideComponent::OnHeroLanded(const FHitResult& Hit)
{
	const bool bMeasure = bFallingUnassisted;
	bFallingUnassisted = false;
	if (bGliding)
	{
		Finish(EBSGlideEnd::Landed);
		return;
	}
	ACharacter* Hero = GetHero();
	if (!bMeasure || !Hero || !Hero->IsPlayerControlled() || !Hero->GetCharacterMovement()->IsFalling())
	{
		return;
	}
	// The jump from the lower stair at Kestrel Watch drops about 4.5 m from its apex.
	// Leave normal jumps (including the stag), steps and changes of slope below the threshold.
	constexpr float SafeCm = 300.f;
	constexpr float LethalCm = 2500.f;
	const float Drop = static_cast<float>(FallTopZ - Hero->GetActorLocation().Z);
	if (Drop <= SafeCm)
	{
		return;
	}
	const UBSSwimComponent* Swim = GetOwnSwim();
	float Surface = 0.f;
	if (Swim && (Swim->IsSwimming() || (Swim->GetWaterUnder(Surface) && Surface - Hit.ImpactPoint.Z >= Swim->GetSwimLine())))
	{
		return;
	}
	if (FBSNet::IsSinglePlayer(GetWorld()))
	{
		const UBSDevSubsystem* Dev = UBSDevSubsystem::Get(this);
		if (Dev && Dev->IsStoryScene())
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Landing: %.0f cm in a Story scene, safe"), Drop);
			return;
		}
	}
	UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
	if (!Unit || Unit->IsDead())
	{
		return;
	}
	const float Share = FMath::Clamp((Drop - SafeCm) / (LethalCm - SafeCm), 0.f, 1.f);
	if (Hero->IsLocallyControlled() && !IsRunningDedicatedServer())
	{
		if (UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(this))
		{
			Audio->PlayEventFrom(TEXT("combat.body"), Hero);
		}
		if (UBSEffectsSubsystem* Effects = UBSEffectsSubsystem::Get(this))
		{
			Effects->ShakeCamera(EBSFxShake::Medium, 0.55f + Share * 0.65f);
		}
	}
	if (Hero->HasAuthority())
	{
		const float Taken = Unit->ApplyDamage(Unit->GetMaxHealth() * Share, nullptr, TEXT("fall_impact"));
		UE_LOG(LogBrokenSky, Display, TEXT("Landing: %.0f cm, lost %.0f health, %.0f of %.0f left, dead %d"), Drop,
			Taken, Unit->GetHealth(), Unit->GetMaxHealth(), Unit->IsDead() ? 1 : 0);
	}
}

void UBSGlideComponent::SetGlideFromNet(bool bOn, EBSGlideEnd Reason)
{
	ACharacter* Hero = GetHero();
	if (!Hero || !FBSNet::IsNetDriven(Hero) || bGliding == bOn)
	{
		return;
	}
	bGliding = bOn;
	if (bOn)
	{
		bHasGlider = true;   // he has one: his own machine opened it
	}
	else
	{
		LastReport.Reason = Reason;
		if (WingWind)
		{
			WingWind->SetStrength(0.f);
		}
	}
	if (IsRunningDedicatedServer())
	{
		return;   // nobody looks at him there: that he glides is all the server needs to know
	}
	UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
	if (bOn)
	{
		GlideSeconds = 0.f;
		Heading = Hero->GetActorRotation().Yaw;
		StartLocation = LastLocation = Hero->GetActorLocation();
		// Between two updates he is carried on by the speed that came with the last one, with no fall of his own.
		SavedGravityScale = Move->GravityScale;
		Move->GravityScale = 0.f;
		if (!bMeshTilted)
		{
			RestMeshLocation = Hero->GetMesh()->GetRelativeLocation();
			RestMeshRotation = Hero->GetMesh()->GetRelativeRotation().Quaternion();
			bMeshTilted = true;
		}
		UpdateGliderMeshes();
		SetComponentTickEnabled(true);
		const FName Sound = UBSMoveSettings::Get()->GlideOpenSound;
		if (UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(this); Audio && !Sound.IsNone())
		{
			Audio->PlayEventAt(Sound, StartLocation);
		}
	}
	else
	{
		Move->GravityScale = SavedGravityScale;
		Heading = Hero->GetActorRotation().Yaw;
		FurlLeft = Reason == EBSGlideEnd::Landed ? GetLandFold() : 0.f;
	}
}

void UBSGlideComponent::SetPoseFromNet(float BankShare, float InDiveShare, float InFlareShare)
{
	if (bGliding && FBSNet::IsNetDriven(GetHero()))
	{
		Bank = FMath::Clamp(BankShare, -1.f, 1.f) * MaxBank;
		DiveShare = FMath::Clamp(InDiveShare, 0.f, 1.f);
		FlareShare = FMath::Clamp(InFlareShare, 0.f, 1.f);
	}
}

void UBSGlideComponent::Finish(EBSGlideEnd Reason)
{
	// (Online, a hero another machine moves: his glide ends when the network says so, SetGlideFromNet.)
	if (!bGliding || FBSNet::IsNetDriven(GetHero()))
	{
		return;
	}
	bGliding = false;
	if (WingWind)
	{
		WingWind->SetStrength(0.f);
	}
	ACharacter* Hero = GetHero();
	if (!Hero)
	{
		return;
	}
	UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
	Move->GravityScale = SavedGravityScale;
	GetHeroBody()->ClearCameraStretch();
	// He goes on facing the way he flew, whoever steered.
	GetHeroBody()->SyncFacingYaw(Heading);
	if (Reason != EBSGlideEnd::Landed)
	{
		ReopenLeft = ReopenSeconds;
	}
	SteerPoints.Reset();
	SteerIndex = 0;
	InputForward = InputRight = 0.f;

	FBSGlideReport Report;
	Report.Hero = Hero;
	Report.Reason = Reason;
	Report.StartLocation = StartLocation;
	Report.EndLocation = Hero->GetActorLocation();
	Report.StartPlace = StartPlace;
	Report.Seconds = GlideSeconds;
	Report.TrackLength = TrackLength + static_cast<float>(FVector::Dist2D(Report.EndLocation, LastLocation));
	Report.Drop = static_cast<float>(StartLocation.Z - Report.EndLocation.Z);
	UBSMoveSubsystem* World = UBSMoveSubsystem::Get(this);
	Report.EndPlace = World ? World->PlaceAt(Report.EndLocation) : FName();
	LastReport = Report;
	FurlLeft = Reason == EBSGlideEnd::Landed ? GetLandFold() : 0.f;
	if (UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(this); Audio && Hero->IsPlayerControlled() && !UBSMoveSettings::Get()->GlideMusicPlace.IsNone())
	{
		Audio->SetMusicPlace(NAME_None);
	}
	OnGlideEnded.Broadcast(Report);
	if (World)
	{
		World->NotifyGlideEnded(Report);
	}
}

void UBSGlideComponent::MeasureGround()
{
	HeightOverGround = ProbeDepth;
	const ACharacter* Hero = GetHero();
	UWorld* World = GetWorld();
	if (!Hero || !World)
	{
		return;
	}
	// What a hero's capsule would stand on: whatever blocks a pawn, straight under his feet.
	const FVector Feet = Hero->GetActorLocation() - FVector(0.0, 0.0, Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BSGlideGround), false, Hero);
	FHitResult Hit;
	if (World->LineTraceSingleByChannel(Hit, Feet, Feet - FVector(0.0, 0.0, ProbeDepth), ECC_Pawn, Params))
	{
		HeightOverGround = Hit.Distance;
	}
	// Over water the surface is what he comes down on: the flare is for it, and a wing opens by his height over it.
	float Surface = 0.f;
	if (GetOwnSwim()->GetWaterUnder(Surface) && Feet.Z > Surface)
	{
		HeightOverGround = FMath::Min(HeightOverGround, static_cast<float>(Feet.Z) - Surface);
	}
}

void UBSGlideComponent::TickSteering(float DeltaTime, float& OutPitchInput)
{
	const ACharacter* Hero = GetHero();
	const FVector Now = Hero->GetActorLocation();
	while (SteerIndex < SteerPoints.Num() - 1 && FVector::Dist2D(Now, SteerPoints[SteerIndex]) < WaypointRadius)
	{
		++SteerIndex;
	}
	const FVector Target = SteerPoints[SteerIndex];
	const FVector To = Target - Now;
	if (To.SizeSquared2D() > FMath::Square(200.0))
	{
		const float Wanted = static_cast<float>(FMath::RadiansToDegrees(FMath::Atan2(To.Y, To.X)));
		Heading = FMath::FixedTurn(Heading, Wanted, MaxTurnRate * DeltaTime);
	}

	// The way that is left over the ground to where the landing's flare should begin (SteerFlareRun short of the
	// last point, LandingFlareHeight over its ground), and the height that is left over that. Until the last
	// stretch he keeps SteerArriveHeight in hand, because the ground before a landing place is often higher than
	// the place; the last stretch is a dive.
	double Remaining = FVector::Dist2D(Now, Target);
	for (int32 Index = SteerIndex; Index < SteerPoints.Num() - 1; ++Index)
	{
		Remaining += FVector::Dist2D(SteerPoints[Index], SteerPoints[Index + 1]);
	}
	const double Feet = Now.Z - Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const double Over = Feet - SteerPoints.Last().Z;
	const double Way = Remaining - SteerFlareRun;
	OutPitchInput = 0.f;
	if (Way <= 0.0)
	{
		// Over the place: far too high, he circles down slowly; else the flare lands him.
		OutPitchInput = Over > 2.0 * LandingFlareHeight ? -1.f : 0.f;
		return;
	}
	const double InHand = FMath::Clamp((Way - 500.0) / FMath::Max(SteerDiveRun, 1.f), 0.0, 1.0) * SteerArriveHeight;
	const double Height = Over - LandingFlareHeight - InHand;
	if (Height > 0.0)
	{
		// The dive whose slope ends at that point: forward(p) / sink(p) = Way / Height, p from 0 (cruise) to 1.
		const double Ratio = Way / Height;
		const double Cruise = CruiseSpeed / FMath::Max(CruiseSink, 1.f);
		const double Dive = DiveSpeed / FMath::Max(DiveSink, 1.f);
		if (Ratio < 0.6 * Dive)
		{
			// Too high even for the steepest dive, which would only carry him past in a wide turn: slow, small
			// circles at the flare's pace until the slope is flyable.
			OutPitchInput = -1.f;
		}
		else if (Ratio < Cruise)
		{
			const double Bottom = Ratio * (DiveSink - CruiseSink) - (DiveSpeed - CruiseSpeed);
			OutPitchInput = Bottom > KINDA_SMALL_NUMBER ? static_cast<float>(FMath::Clamp((CruiseSpeed - Ratio * CruiseSink) / Bottom, 0.0, 1.0)) : 1.f;
		}
	}
}

void UBSGlideComponent::TickFlight(float DeltaTime)
{
	ACharacter* Hero = GetHero();
	UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
	if (!Move->IsFalling())
	{
		// On his feet with no word from the landing, or put to sleep by whoever owns him.
		Finish(Move->IsMovingOnGround() ? EBSGlideEnd::Landed : EBSGlideEnd::Closed);
		return;
	}
	if (const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero); Unit && Unit->IsDead())
	{
		Finish(EBSGlideEnd::Dead);
		return;
	}

	// What the last frame's fall made of the velocity it was given.
	const FVector Now = Hero->GetActorLocation();
	const float Step = static_cast<float>(FVector::Dist2D(Now, LastLocation));
	if (Step > 5000.f)
	{
		LastLocation = Now;
		Finish(EBSGlideEnd::Moved);
		return;
	}
	TrackLength += Step;
	// Against the frame that made the step, not this one: a long frame after a short one is not a wall.
	if (GlideSeconds > OpenSeconds && StepSeconds > KINDA_SMALL_NUMBER)
	{
		BlockedSeconds = (Step < WallSpeedShare * StepSpeed * StepSeconds) ? BlockedSeconds + StepSeconds : 0.f;
		if (BlockedSeconds >= WallSeconds)
		{
			LastLocation = Now;
			Finish(EBSGlideEnd::Wall);
			return;
		}
	}
	LastLocation = Now;
	GlideSeconds += DeltaTime;
	MeasureGround();

	// ---- Where to: the keys through the hero's facing, or the wing's own steering ----
	const float OldHeading = Heading;
	float Pitch = InputForward;
	if (SteerPoints.Num() > 0)
	{
		TickSteering(DeltaTime, Pitch);
		GetHeroBody()->SyncFacingYaw(Heading);
	}
	else
	{
		if (InputRight != 0.f)
		{
			GetHeroBody()->SyncFacingYaw(GetHeroBody()->GetFacingYaw() + InputRight * MaxTurnRate * DeltaTime);
		}
		Heading = FMath::FixedTurn(Heading, GetHeroBody()->GetFacingYaw(), MaxTurnRate * DeltaTime);
	}
	// light-009: near the world's edge the wing turns along its invisible wall; met head on, a wall closes the wing.
	if (const UBSWorldEdgeSubsystem* Edge = UBSWorldEdgeSubsystem::Get(Hero))
	{
		const float Along = Edge->TurnGlideAlong(Now, Heading, DeltaTime);
		if (Along != Heading)
		{
			Heading = Along;
			GetHeroBody()->SyncFacingYaw(Heading);
		}
	}
	InputForward = InputRight = 0.f;
	const float Rate = DeltaTime > KINDA_SMALL_NUMBER ? FRotator::NormalizeAxis(Heading - OldHeading) / DeltaTime : 0.f;
	Bank = FMath::FInterpTo(Bank, FMath::Clamp(Rate / FMath::Max(MaxTurnRate, 1.f), -1.f, 1.f) * MaxBank, DeltaTime, BankEase);

	// ---- How fast: cruise, the dive or the flare by the keys; close over the ground the landing's flare ----
	const float Landing = HeightOverGround < LandingFlareHeight
		? FMath::Clamp((LandingFlareHeight - HeightOverGround) / FMath::Max(0.5f * LandingFlareHeight, 1.f), 0.f, 1.f) : 0.f;
	float WantedForward = Pitch >= 0.f ? FMath::Lerp(CruiseSpeed, DiveSpeed, Pitch) : FMath::Lerp(CruiseSpeed, FlareSpeed, -Pitch);
	float WantedSink = Pitch >= 0.f ? FMath::Lerp(CruiseSink, DiveSink, Pitch) : FMath::Lerp(CruiseSink, FlareSink, -Pitch);
	if (SteerPoints.IsEmpty() && ABSGameState::Rule(this, TEXT("flight"), 0))
	{
		// Neutral holds altitude, forward dives, pulling back climbs under the open wing.
		const float Climb = FMath::Clamp(float(StartLocation.Z + 4000.0 - Now.Z), 0.f, 180.f);
		WantedSink = Pitch < 0.f ? Climb * Pitch : DiveSink * Pitch;
	}
	WantedForward = FMath::Lerp(WantedForward, LandingSpeed, Landing);
	WantedSink = FMath::Lerp(WantedSink, LandingSink, Landing);
	// The last of it: a hard flare to a walk's pace, so the boots that touch need two short steps and no more.
	const float Touch = HeightOverGround < TouchFlareHeight
		? FMath::Clamp((TouchFlareHeight - HeightOverGround) / FMath::Max(0.5f * TouchFlareHeight, 1.f), 0.f, 1.f) : 0.f;
	WantedForward = FMath::Lerp(WantedForward, TouchSpeed, Touch);
	WantedSink = FMath::Lerp(WantedSink, TouchSink, Touch);
	ForwardSpeed = FMath::FInterpTo(ForwardSpeed, WantedForward, DeltaTime, Touch > 0.f ? FMath::Max(TouchEase, SpeedEase) : SpeedEase);
	const float SinkEase = (GlideSeconds < OpenSeconds || Landing > 0.f) ? FMath::Max(OpenSinkEase, SpeedEase) : SpeedEase;
	SinkSpeed = FMath::FInterpTo(SinkSpeed, WantedSink, DeltaTime, SinkEase);
	DiveShare = FMath::FInterpTo(DiveShare, FMath::Max(Pitch, 0.f) * (1.f - Landing), DeltaTime, 4.f);
	FlareShare = FMath::FInterpTo(FlareShare, FMath::Max(FMath::Max(-Pitch, 0.f), Landing), DeltaTime, 4.f);

	Move->Velocity = FRotator(0.f, Heading, 0.f).Vector() * ForwardSpeed + FVector(0.0, 0.0, -SinkSpeed);
	StepSeconds = MovedSeconds(Hero, DeltaTime);
	StepSpeed = ForwardSpeed;

	if (bLogFlight)
	{
		LogLeft -= DeltaTime;
		if (LogLeft <= 0.f)
		{
			LogLeft = 1.f;
			UE_LOG(LogBrokenSky, Display, TEXT("Glide flight: %s"), *Describe());
		}
	}
}

void UBSGlideComponent::TickAttitude(float DeltaTime)
{
	ACharacter* Hero = GetHero();
	if (!bMeshTilted || !Hero)
	{
		return;
	}
	// On a mount the body is the mount component's.
	if (GetOwnMount()->HasMount())
	{
		bMeshTilted = false;
		BodyPitch = BodyRoll = StandInPitch = 0.f;
		return;
	}
	// Nose down in a dive, up in a flare, rolled into the turn; and until the animation has a glide pose, the
	// falling pose is laid forward under the wing (the wing itself is not).
	const float WingPitch = bGliding ? FlarePitch * FlareShare - DivePitch * DiveShare : 0.f;
	const float Ease = bGliding ? AttitudeEase : AttitudeEase * 2.5f;
	BodyPitch = FMath::FInterpTo(BodyPitch, WingPitch, DeltaTime, Ease);
	BodyRoll = FMath::FInterpTo(BodyRoll, bGliding ? Bank : 0.f, DeltaTime, Ease);
	// The stand-in's lie is gone the moment the wing is: he lands and falls upright.
	StandInPitch = bGliding ? FMath::FInterpTo(StandInPitch, HasGlideClips() ? 0.f : -StandInBodyPitch, DeltaTime, Ease) : 0.f;
	if (!bGliding)
	{
		Bank = FMath::FInterpTo(Bank, 0.f, DeltaTime, Ease);
		DiveShare = FlareShare = 0.f;
	}

	const bool bDone = !bGliding && FMath::Abs(BodyPitch) < 0.5f && FMath::Abs(BodyRoll) < 0.5f;
	if (bDone)
	{
		BodyPitch = BodyRoll = 0.f;
		bMeshTilted = false;
	}
	const FQuat Tilt = FRotator(BodyPitch + StandInPitch, 0.f, BodyRoll).Quaternion();
	Hero->GetMesh()->SetRelativeLocationAndRotation(Tilt.RotateVector(RestMeshLocation), Tilt * RestMeshRotation);
	if (WingPivot)
	{
		WingPivot->SetRelativeRotation(FRotator(BodyPitch, 0.f, BodyRoll));
	}
}

void UBSGlideComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	ACharacter* Hero = GetHero();
	if (!Hero)
	{
		SetComponentTickEnabled(false);
		return;
	}
	// Online, another player's hero on a client: his own client flies the wing. Here it is only shown.
	if (FBSNet::IsNetDriven(Hero))
	{
		if (bGliding)
		{
			GlideSeconds += DeltaTime;
			Heading = Hero->GetActorRotation().Yaw;
		}
		TickAttitude(DeltaTime);
		TickWing(DeltaTime);
		if (!bGliding && !bMeshTilted && WingSpread <= 0.f && FurlLeft <= 0.f)
		{
			SetComponentTickEnabled(false);
		}
		return;
	}
	ReopenLeft = FMath::Max(ReopenLeft - DeltaTime, 0.f);

	// A launch waits for the height the wing needs: over an edge he ran or jumped off, it opens.
	if (!bGliding && LaunchLeft > 0.f)
	{
		LaunchLeft -= DeltaTime;
		if (Hero->GetCharacterMovement()->IsFalling() && BeginGlide())
		{
			LaunchLeft = 0.f;
		}
		else if (LaunchLeft <= 0.f)
		{
			StopSteering();   // no drop came: the course it was given goes with the launch
		}
	}

	if (bGliding)
	{
		TickFlight(DeltaTime);
	}
	TickAttitude(DeltaTime);
	TickWing(DeltaTime);

	if (!bGliding && !bMeshTilted && LaunchLeft <= 0.f && ReopenLeft <= 0.f && WingSpread <= 0.f && FurlLeft <= 0.f)
	{
		SetComponentTickEnabled(false);
	}
}

float UBSGlideComponent::GetOpenSwitch() const
{
	FBSMoveClips Mixer;
	return (GlideClipsOf(GetHero(), Mixer) && Mixer.bGlideLayer && Mixer.bGlideOpenClip) ? Mixer.GlideOpenSwitch : OpenSwitchSeconds;
}

float UBSGlideComponent::GetLandFold() const
{
	FBSMoveClips Mixer;
	// The landing clip is played from its touch (the capsule has landed), so its fold comes that much sooner.
	return (GlideClipsOf(GetHero(), Mixer) && Mixer.bGlideLayer && Mixer.bGlideLandClip) ? FMath::Max(Mixer.GlideLandFold - Mixer.GlideLandTouch, 0.f) : LandFoldSeconds;
}

void UBSGlideComponent::TickWing(float DeltaTime)
{
	// Spread from the opening's open_s; after a landing it stays until the landing's fold_s, then furls and is gone.
	// Closed in the air, against a wall, in death: it furls at once.
	FurlLeft = bGliding ? 0.f : FMath::Max(FurlLeft - DeltaTime, 0.f);
	const bool bWanted = bGliding ? GlideSeconds >= GetOpenSwitch() : FurlLeft > 0.f;
	const float Old = WingSpread;
	WingSpread = FMath::FInterpConstantTo(WingSpread, bWanted ? 1.f : 0.f, DeltaTime, 1.f / FMath::Max(SpreadSeconds, KINDA_SMALL_NUMBER));
	// A remote hero's velocity comes from the network. Nothing here changes the flight.
	// A landing can leave the wing open for a few frames, but the wake ends immediately.
	if (ACharacter* Hero = GetHero(); IsValid(Hero) && bGliding && OpenWing && !bStandInWing && WingSpread > 0.f && GetNetMode() != NM_DedicatedServer)
	{
		const float Speed = FBSNet::IsNetDriven(Hero) ? static_cast<float>(Hero->GetVelocity().Size2D()) : ForwardSpeed;
		const float Air = FMath::SmoothStep(FlareSpeed, (CruiseSpeed + DiveSpeed) * 0.5f, Speed)
			* FMath::SmoothStep(0.75f, 1.f, WingSpread);
		if (!WingWind && Air > 0.01f)
		{
			WingWind = NewObject<UBSGlideWind>(Hero, TEXT("GliderWind"));
			WingWind->SetupAttachment(OpenWing);
			WingWind->RegisterComponent();
		}
		if (WingWind)
		{
			WingWind->SetStrength(Air);
		}
	}
	if (WingSpread == Old)
	{
		return;
	}
	if (Old >= 1.f)
	{
		const FName Furl = UBSMoveSettings::Get()->GlideFurlSound;
		if (UBSAudioSubsystem* Audio = UBSAudioSubsystem::Get(this); Audio && !Furl.IsNone() && GetOwner())
		{
			Audio->PlayEventAt(Furl, GetOwner()->GetActorLocation());
		}
	}
	if ((Old <= 0.f) != (WingSpread <= 0.f))
	{
		UpdateGliderMeshes();
	}
	ApplyWingSpread();
}

void UBSGlideComponent::ApplyWingSpread()
{
	if (!OpenWing)
	{
		return;
	}
	const UBSMoveSettings* Settings = UBSMoveSettings::Get();
	const float Spread = FMath::SmoothStep(0.f, 1.f, WingSpread);
	if (!bStandInWing)
	{
		// The gear lane's wing spreads along its span (the mesh's X) about its middle plane, from the share of the
		// span at which the hoop round him is already clear of his arms.
		OpenWing->SetRelativeScale3D(FVector(FMath::Lerp(FMath::Clamp(Settings->GliderSpreadFrom, 0.02f, 1.f), 1.f, Spread), 1.f, 1.f));
		return;
	}
	// Two flat halves beside him, each growing outward from the rib at his side.
	const float Gap = 0.5f * Settings->StandInGap;
	const float Width = FMath::Max((0.5f * Settings->StandInSpan - Gap) * Spread, 1.f);
	const FVector Middle = Settings->GliderBarOffset + FVector(-Settings->StandInBack, 0.0, Settings->StandInRise);
	const FVector Scale(Settings->StandInChord / 100.f, Width / 100.f, 0.03f);
	OpenWing->SetRelativeLocation(Middle + FVector(0.0, -(Gap + 0.5f * Width), 0.0));
	OpenWing->SetRelativeScale3D(Scale);
	if (OpenWingRight)
	{
		OpenWingRight->SetRelativeLocation(Middle + FVector(0.0, Gap + 0.5f * Width, 0.0));
		OpenWingRight->SetRelativeScale3D(Scale);
	}
}

bool UBSGlideComponent::HasGlideClips() const
{
	FBSMoveClips Mixer;
	return GlideClipsOf(GetHero(), Mixer) && Mixer.bGlideLayer;
}

void UBSGlideComponent::MakeGliderMeshes()
{
	ACharacter* Hero = GetHero();
	if (!Hero || WingPivot)
	{
		return;
	}
	const UBSMoveSettings* Settings = UBSMoveSettings::Get();
	UMaterialInterface* Plain = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	auto Dye = [this, Plain](UStaticMeshComponent* Piece, const FLinearColor& Colour)
	{
		if (UMaterialInstanceDynamic* Material = Plain ? UMaterialInstanceDynamic::Create(Plain, this) : nullptr)
		{
			Material->SetVectorParameterValue(TEXT("Color"), Colour);
			Piece->SetMaterial(0, Material);
		}
	};
	auto Make = [Hero](const TCHAR* Name)
	{
		UStaticMeshComponent* Piece = NewObject<UStaticMeshComponent>(Hero, Name);
		Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Piece->SetGenerateOverlapEvents(false);
		Piece->SetCanEverAffectNavigation(false);
		Piece->SetVisibility(false);
		return Piece;
	};

	WingPivot = NewObject<USceneComponent>(Hero, TEXT("GliderPivot"));
	WingPivot->SetupAttachment(Hero->GetCapsuleComponent());
	WingPivot->RegisterComponent();

	// The open wing: the gear lane's mesh (its origin at the bar, facing +Y as the bodies do), or two plain sheets
	// of its size beside him: he lies in the wing, between its halves, and the camera behind him sees his back.
	OpenWing = Make(TEXT("GliderOpen"));
	OpenWing->SetupAttachment(WingPivot);
	if (UStaticMesh* Mesh = Cast<UStaticMesh>(Settings->GliderOpenMesh.TryLoad()))
	{
		OpenWing->SetStaticMesh(Mesh);
		OpenWing->SetRelativeLocationAndRotation(Settings->GliderBarOffset, FRotator(0.f, -90.f, 0.f));
	}
	else
	{
		bStandInWing = true;
		UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
		OpenWing->SetStaticMesh(Cube);
		Dye(OpenWing, FLinearColor(0.42f, 0.37f, 0.27f));
		OpenWingRight = Make(TEXT("GliderOpenRight"));
		OpenWingRight->SetupAttachment(WingPivot);
		OpenWingRight->SetStaticMesh(Cube);
		Dye(OpenWingRight, FLinearColor(0.42f, 0.37f, 0.27f));
		OpenWingRight->RegisterComponent();
	}
	OpenWing->RegisterComponent();
	ApplyWingSpread();

	// The folded one: on its socket of the skeleton, or as a plain roll across the small of the back.
	FoldedWing = Make(TEXT("GliderFolded"));
	USkeletalMeshComponent* Body = Hero->GetMesh();
	UStaticMesh* FoldedMesh = Cast<UStaticMesh>(Settings->GliderFoldedMesh.TryLoad());
	const bool bSocket = Body->DoesSocketExist(Settings->GliderFoldedSocket);
	FoldedWing->SetupAttachment(Body, bSocket ? Settings->GliderFoldedSocket : Settings->GliderFoldedStandInBone);
	if (FoldedMesh)
	{
		FoldedWing->SetStaticMesh(FoldedMesh);
	}
	else
	{
		FoldedWing->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")));
		FoldedWing->SetRelativeScale3D(FVector(0.18f, 0.18f, 1.05f));
		Dye(FoldedWing, FLinearColor(0.42f, 0.37f, 0.27f));
	}
	if (!bSocket)
	{
		// In a spine bone's own space: X across the back, Y up the spine, -Z behind it.
		FoldedWing->SetRelativeLocation(FVector(0.0, 0.0, -24.0));
		if (!FoldedMesh)
		{
			FoldedWing->SetRelativeRotation(FRotator(90.f, 0.f, 0.f));
		}
	}
	FoldedWing->RegisterComponent();
}

void UBSGlideComponent::UpdateGliderMeshes()
{
	if (GetNetMode() == NM_DedicatedServer)
	{
		// Nobody sees a wing there, and the heroes have no bodies to hang one on (12 Dec 2026: the server loaded the meshes at
		// each AI player's launch and wrote a warning at every step of the folded one).
		return;
	}
	const bool bAny = bHasGlider || bCarriedOnly || WingSpread > 0.f;
	if (!bAny && !WingPivot)
	{
		return;
	}
	MakeGliderMeshes();
	const bool bOpen = WingSpread > 0.f;
	if (OpenWing)
	{
		OpenWing->SetVisibility(bOpen);
	}
	if (OpenWingRight)
	{
		OpenWingRight->SetVisibility(bOpen);
	}
	// The folded wing only on a back that was said to be free for it, and never beside the open one.
	if (FoldedWing)
	{
		FoldedWing->SetVisibility(bCarriedOnly && !bOpen);
	}
}

const TCHAR* UBSGlideComponent::EndWord(EBSGlideEnd Reason)
{
	switch (Reason)
	{
	case EBSGlideEnd::Landed: return TEXT("landed");
	case EBSGlideEnd::Closed: return TEXT("closed");
	case EBSGlideEnd::Wall: return TEXT("wall");
	case EBSGlideEnd::Water: return TEXT("water");
	case EBSGlideEnd::Dead: return TEXT("dead");
	case EBSGlideEnd::Moved: return TEXT("moved");
	default: return TEXT("none");
	}
}

FString UBSGlideComponent::Describe() const
{
	const ACharacter* Hero = GetHero();
	const FVector At = Hero ? Hero->GetActorLocation() : FVector::ZeroVector;
	FString Out = FString::Printf(
		TEXT("glide=%d has_glider=%d x=%.0f y=%.0f z=%.0f heading=%.1f forward=%.0f sink=%.0f height=%.0f bank=%.1f dive=%.2f flare=%.2f seconds=%.1f track_m=%.0f drop_m=%.1f"),
		bGliding ? 1 : 0, bHasGlider ? 1 : 0, At.X, At.Y, At.Z, Heading, bGliding ? ForwardSpeed : 0.f, bGliding ? SinkSpeed : 0.f,
		HeightOverGround, Bank, DiveShare, FlareShare, bGliding ? GlideSeconds : 0.f,
		bGliding ? TrackLength / 100.f : 0.f, bGliding ? static_cast<float>(StartLocation.Z - At.Z) / 100.f : 0.f);
	if (SteerPoints.Num() > 0)
	{
		Out += FString::Printf(TEXT(" steering=%d/%d to x=%.0f y=%.0f (%.0f m)"), SteerIndex + 1, SteerPoints.Num(),
			SteerPoints[SteerIndex].X, SteerPoints[SteerIndex].Y, FVector::Dist2D(At, SteerPoints[SteerIndex]) / 100.0);
	}
	Out += FString::Printf(TEXT(" wing=%s spread=%.2f%s pose=%s"),
		(OpenWing && OpenWing->IsVisible()) ? TEXT("open") : ((FoldedWing && FoldedWing->IsVisible()) ? TEXT("folded") : TEXT("none")),
		WingSpread, UBSMoveSettings::Get()->GliderOpenMesh.IsNull() ? TEXT(" (stand-in sheets)") : TEXT(""),
		HasGlideClips() ? TEXT("clips") : TEXT("stand-in"));
	if (LastReport.Reason != EBSGlideEnd::None)
	{
		Out += FString::Printf(TEXT(" last_end=%s at x=%.0f y=%.0f z=%.0f place=%s"), EndWord(LastReport.Reason),
			LastReport.EndLocation.X, LastReport.EndLocation.Y, LastReport.EndLocation.Z,
			LastReport.EndPlace.IsNone() ? TEXT("none") : *LastReport.EndPlace.ToString());
	}
	return Out;
}
