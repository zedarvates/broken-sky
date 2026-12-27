#include "BSMountComponent.h"
#include "BSGameState.h"
#include "BSAnimCost.h"
#include "BSCombatComponent.h"
#include "BSGameSettings.h"
#include "BSHeroCharacter.h"
#include "BSActionAnimator.h"
#include "BSMountSettings.h"
#include "BSNet.h"
#include "BSRiderFitCheats.h"
#include "BSSwimComponent.h"
#include "BrokenSky.h"
#include "Animation/AnimInstance.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/SkeletalMeshSocket.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "UObject/ConstructorHelpers.h"
#include "ReferenceSkeleton.h"
#include "Rendering/SkeletalMeshLODRenderData.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "Rendering/SkinWeightVertexBuffer.h"
#include "HAL/IConsoleManager.h"
#include "BSKeyMap.h"

// The old way, for the before-and-after test only (Tools/Tests/combat_old_way.txt, 22 Nov 2026). 0 in every game.
static TAutoConsoleVariable<int32> CVarBSOldWayMount(TEXT("bs.OldWay.Mount"), 0,
	TEXT("1: the way on checked at its start only, and a dead rider set getting off over the dismount's time, as before 63e00c54. Tests only."), ECVF_Cheat);

UBSMountComponent::UBSMountComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	UBSRiderFitCheats::RegisterWithCheatManagers();
	// The rein's last piece, to the fist: the engine's plain box and plain material (as the projectiles use them).
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Plain(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	StrapMesh = Cube.Object;
	StrapMaterial = Plain.Object;
}

EBSMountCall UBSMountComponent::CallFromPlayer()
{
	if (HasMount())
	{
		Dismount();
		return EBSMountCall::GettingOff;
	}
	if (!bPlayerMayRide)
	{
		return EBSMountCall::NotYet;
	}
	TGuardValue<bool> OwnCall(bCallingOwn, true);   // (MountById notes it for IsByOwnCall)
	return MountById(GetOwnMountId()) ? EBSMountCall::GettingOn : EBSMountCall::Refused;
}

void UBSMountComponent::SetPlayerRiding(bool bMay, FName InOwnMount, const FString& InNotYetText)
{
	bPlayerMayRide = bMay;
	OwnMount = InOwnMount;
	NotYetText = InNotYetText;
}

FName UBSMountComponent::GetOwnMountId() const
{
	return OwnMount.IsNone() ? UBSGameSettings::Get()->DefaultMountId : OwnMount;
}

bool UBSMountComponent::MountById(FName MountId)
{
	const FBSMountSpec* Spec = UBSGameSettings::Get()->FindMount(MountId);
	if (!Spec)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Mount '%s' is not in the stable (DefaultGame.ini, BSGameSettings.Mounts)."), *MountId.ToString());
		return false;
	}
	// (Set before the mount begins, so that nothing it tells reads an older call's; put back when it is refused.)
	const bool bWasOwnCall = bByOwnCall;
	bByOwnCall = bCallingOwn;
	if (!Mount(*Spec))
	{
		bByOwnCall = bWasOwnCall;
		return false;
	}
	return true;
}

bool UBSMountComponent::MountFromNet(FName MountId, bool bSeatedAtOnce)
{
	const FBSMountSpec* Spec = UBSGameSettings::Get()->FindMount(MountId);
	if (!Spec || !GetOwner<ACharacter>() || State != EBSMountState::OnFoot)
	{
		return false;
	}
	return BeginMount(*Spec, bSeatedAtOnce);
}

void UBSMountComponent::SetGallopFromNet(bool bOn)
{
	ACharacter* Hero = GetOwner<ACharacter>();
	if (!FBSNet::IsNetDriven(Hero) || bGalloping == bOn)
	{
		return;
	}
	bGalloping = bOn;
	if (const UWorld* World = GetWorld())
	{
		GallopBegan = World->GetTimeSeconds();
	}
	// Where the server runs his moves itself, it runs them at his top speed: the gallop's while he gallops.
	if (const IBSHeroPawn* HeroBody = Cast<IBSHeroPawn>(Hero))
	{
		Hero->GetCharacterMovement()->MaxWalkSpeed = HeroBody->GetTopSpeed();
	}
}

bool UBSMountComponent::Mount(const FBSMountSpec& Spec)
{
	ACharacter* Hero = GetOwner<ACharacter>();
	// Online, a hero another machine moves gets on when the network says so (MountFromNet), never by himself.
	if (FBSNet::IsNetDriven(Hero))
	{
		return false;
	}
	const UBSSwimComponent* Swim = Hero ? Hero->FindComponentByClass<UBSSwimComponent>() : nullptr;
	// Not out of the air, and not afloat: a mount comes to a hero who stands.
	if (!Hero || State != EBSMountState::OnFoot || Hero->GetCharacterMovement()->IsFalling() || (Swim && Swim->IsSwimming()))
	{
		return false;
	}
	// Not in a fight, and not dead: riding off is no way out of a fight (the comb, 22 Nov 2026: a knight in a boar's
	// fight got on his horse). The player's hero only; an AI player's mounting is his own brain's.
	if (const UBSCombatComponent* Combat = Hero->FindComponentByClass<UBSCombatComponent>())
	{
		if (Combat->IsDead() || (Combat->IsPlayer() && Combat->IsInCombat()))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Mount %s: refused, %s is %s"), *Spec.Id.ToString(), *Combat->GetUnitName(), Combat->IsDead() ? TEXT("dead") : TEXT("in a fight"));
			return false;
		}
	}
	return BeginMount(Spec, false);
}

bool UBSMountComponent::BeginMount(const FBSMountSpec& Spec, bool bSeatedAtOnce)
{
	ACharacter* Hero = GetOwner<ACharacter>();
	// Online: a hero another machine moves is not moved here (his place, with the step aside and the rise, comes from
	// his own client), and a dedicated server shows no mount: there the rider is his capsule.
	const bool bNetDriven = FBSNet::IsNetDriven(Hero);
	const bool bShown = !IsRunningDedicatedServer();

	CurrentSpec = Spec;
	MountFit = FBSMountFit::Find(Spec.Id);
	bReinMeasured = false;

	UCapsuleComponent* Capsule = Hero->GetCapsuleComponent();
	USkeletalMeshComponent* HeroMesh = Hero->GetMesh();
	FootCapsuleRadius = Capsule->GetUnscaledCapsuleRadius();
	FootCapsuleHalfHeight = Capsule->GetUnscaledCapsuleHalfHeight();
	FootMeshLocation = HeroMesh->GetRelativeLocation();
	FootMeshRotation = HeroMesh->GetRelativeRotation();
	FootMeshScale = HeroMesh->GetRelativeScale3D();

	if (bShown)
	{
		// The mount's mesh, standing on the ground under the hero.
		MountMesh = NewObject<USkeletalMeshComponent>(Hero, TEXT("MountMesh"));
		MountMesh->SetupAttachment(Capsule);
		MountMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		MountMesh->SetCanEverAffectNavigation(false);
		ApplyMeshCost();
		MountMesh->RegisterComponent();
		if (USkeletalMesh* MountAsset = Cast<USkeletalMesh>(Spec.Mesh.TryLoad()))
		{
			MountMesh->SetSkeletalMesh(MountAsset);
		}
		if (UClass* AnimClass = Spec.AnimClass.TryLoadClass<UAnimInstance>())
		{
			MountMesh->SetAnimInstanceClass(AnimClass);
		}
	}

	// The mount arrives at his right hand (he gets on from its left side): the capsule goes under the saddle and
	// he is shown where he stood. Swept: against a wall he stops short.
	if (!bNetDriven)
	{
		MountStepFrom = Hero->GetActorLocation();
		Hero->AddActorWorldOffset(Hero->GetActorRightVector() * CurrentSpec.MountSideStep, true);
		// A mount is wider than he is: beside a stone or a wall its body would stand in it until his first step, and the
		// engine would push the two out of it then. Online the server's run of his moves did that at once, his own client
		// later, and the server refused his places for it (test online_basic on the packaged pair, 14 Dec 2026: 21 cm).
		// So he steps clear of it here, and the server is told the place where he ends (BSNetHeroComponent, TakeMount).
		const FVector Room = WayToRoom(CurrentSpec);
		if (!Room.IsZero())
		{
			const FVector Beside = Hero->GetActorLocation();
			Hero->AddActorWorldOffset(Room, true);
			UE_LOG(LogBrokenSky, Display, TEXT("Mount %s: %.0f cm clear of what is solid beside him (it is wider than he is)"), *CurrentSpec.Id.ToString(), FVector::Dist2D(Beside, Hero->GetActorLocation()));
		}
		MountStepEnd = Hero->GetActorLocation();
	}
	ApplyMountedBody();

	// Getting off ends in the frame this component puts him back on his feet: it must tick before his mesh does.
	HeroMesh->AddTickPrerequisiteComponent(this);

	SetState(bSeatedAtOnce ? EBSMountState::Mounted : EBSMountState::GettingOn);
	TellHero();
	SetComponentTickEnabled(true);
	return true;
}

void UBSMountComponent::Dismount()
{
	if (State == EBSMountState::Mounted || State == EBSMountState::GettingOn)
	{
		// From half way up he comes down from half way: the way off begins at the share of the seat he had reached.
		const float Seated = State == EBSMountState::GettingOn ? SeatAlpha : 1.f;
		SetState(EBSMountState::GettingOff);
		if (CVarBSOldWayMount.GetValueOnGameThread() == 0)
		{
			StateSeconds = (1.f - Seated) * FMath::Max(CurrentSpec.DismountSeconds, 0.f);
			SeatAlpha = Seated;
		}
	}
}

void UBSMountComponent::DismountAtOnce()
{
	if (State == EBSMountState::OnFoot)
	{
		return;
	}
	RestoreBodyOnFoot();
	SetState(EBSMountState::OnFoot);
	TellHero();
	SetComponentTickEnabled(false);
	UpdateRiderFit();
}

void UBSMountComponent::SetFootPlace(const FVector& MeshLocation)
{
	if (State != EBSMountState::OnFoot)
	{
		FootMeshLocation = MeshLocation;
	}
}

void UBSMountComponent::TellHero()
{
	// Only once the state is set: the hero reads HasMount() to choose his camera, acceleration, braking and jump. Told
	// while the state still said getting off he kept the mount's (the camera 70 cm higher and further back after every
	// ride: 2 Dec 2026, items-001), and told before the state left on foot he rode with the walker's.
	if (IBSHeroPawn* HeroBody = Cast<IBSHeroPawn>(GetOwner()))
	{
		HeroBody->OnMountChanged();
	}
}

void UBSMountComponent::ApplyMeshCost()
{
	const APawn* Rider = GetOwner<APawn>();
	bMeshCostForPlayer = Rider && Rider->IsPlayerControlled();
	bMeshPosedAlways = bMeshCostForPlayer && !FBSNet::IsOthersHeroOnClient(Rider);
	if (!MountMesh)
	{
		return;
	}
	// Anyone else's mount is posed only while it is drawn, and less often the smaller it is on the screen, as the
	// riders' own bodies are (30 Nov 2026: 80 riders gave 31 ms frames). Getting on and off end on this
	// component's own clock (TickComponent), not on a montage, so they end out of view too; ticking the montages out of
	// view (OnlyTickMontagesWhenNotRendered) ran the whole animation update and cost 4 ms with 30 riders. Beyond
	// OthersDrawDistance it is not drawn. The player's own mount always poses and is always drawn. Another player's, on a
	// client, is posed as his own body is (FBSAnimCost::SaveOnOthersHero: the two skip the same frames, piece QQ), also
	// while only his rider is in the picture (TickComponent), and is drawn at any distance, as a player's.
	MountMesh->VisibilityBasedAnimTickOption = bMeshPosedAlways ? EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones
		: EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
	FBSAnimCost::Apply(MountMesh, !bMeshPosedAlways);
	MountMesh->SetCullDistance(bMeshCostForPlayer ? 0.f : UBSMountSettings::Get()->OthersDrawDistance);
}

void UBSMountComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	StateSeconds += DeltaTime;
	// Whose mount it is can change after it came (a hero mounted before he was possessed): its cost follows.
	if (MountMesh)
	{
		const APawn* Rider = GetOwner<APawn>();
		const bool bForPlayer = Rider && Rider->IsPlayerControlled();
		if (bForPlayer != bMeshCostForPlayer || (bForPlayer && !FBSNet::IsOthersHeroOnClient(Rider)) != bMeshPosedAlways)
		{
			ApplyMeshCost();
		}
		// Another player at the picture's edge, his mount just under it: he is carried by its saddle, so it moves on.
		if (bMeshCostForPlayer && !bMeshPosedAlways)
		{
			const ACharacter* Body = GetOwner<ACharacter>();
			const bool bRiderSeen = Body && Body->GetMesh() && Body->GetMesh()->WasRecentlyRendered(0.3f);
			MountMesh->VisibilityBasedAnimTickOption = bRiderSeen ? EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones
				: EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered;
		}
	}

	// The way on is checked to its end, not only at its start (the reviewer's read, 22 Nov 2026): a rider who has
	// died is off his mount at once, in whatever state, and the player's hero whose fight began while he was getting
	// on comes down again (in the saddle a blow does not unseat him: that is the design, and it is left).
	if (State != EBSMountState::OnFoot && CVarBSOldWayMount.GetValueOnGameThread() == 0)
	{
		const UBSCombatComponent* Combat = GetOwner() ? GetOwner()->FindComponentByClass<UBSCombatComponent>() : nullptr;
		if (Combat && Combat->IsDead())
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Mount %s: %s is dead, off it at once"), *CurrentSpec.Id.ToString(), *Combat->GetUnitName());
			DismountAtOnce();
			return;
		}
		if (Combat && State == EBSMountState::GettingOn && Combat->IsPlayer() && Combat->IsInCombat())
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Mount %s: getting on is given up at %.0f percent of the way, %s is in a fight"), *CurrentSpec.Id.ToString(), SeatAlpha * 100.f, *Combat->GetUnitName());
			Dismount();
		}
	}

	if (State == EBSMountState::GettingOn)
	{
		const float Duration = FMath::Max(CurrentSpec.MountSeconds, KINDA_SMALL_NUMBER);
		SeatAlpha = FMath::Clamp(StateSeconds / Duration, 0.f, 1.f);
		if (SeatAlpha >= 1.f)
		{
			SetState(EBSMountState::Mounted);
		}
	}
	else if (State == EBSMountState::GettingOff)
	{
		const float Duration = FMath::Max(CurrentSpec.DismountSeconds, KINDA_SMALL_NUMBER);
		SeatAlpha = 1.f - FMath::Clamp(StateSeconds / Duration, 0.f, 1.f);
		// (Online, a hero another machine moves stays as he is at the end of the way off until the network says he is
		// on his feet: his capsule becomes the walker's in the frame his place does, by DismountAtOnce.)
		if (SeatAlpha <= 0.f && !FBSNet::IsNetDriven(GetOwner<APawn>()))
		{
			RestoreBodyOnFoot();
			SetState(EBSMountState::OnFoot);
			TellHero();
			SetComponentTickEnabled(false);
		}
	}
	UpdateGallop();
	UpdateGallopMeasure(DeltaTime);
	UpdateRiderFit();
}

void UBSMountComponent::SetState(EBSMountState NewState)
{
	if (bGalloping && NewState != EBSMountState::Mounted)
	{
		EndGallop(NewState == EBSMountState::OnFoot ? TEXT("off the mount") : TEXT("getting off"));
	}
	State = NewState;
	StateSeconds = 0.f;
	if (NewState == EBSMountState::Mounted)
	{
		SeatAlpha = 1.f;
	}
	else if (NewState == EBSMountState::OnFoot)
	{
		SeatAlpha = 0.f;
	}
	OnStateChanged.Broadcast(NewState, CurrentSpec.Id);
}

FVector UBSMountComponent::WayToRoom(const FBSMountSpec& Spec) const
{
	const ACharacter* Hero = GetOwner<ACharacter>();
	const UCapsuleComponent* Capsule = Hero ? Hero->GetCapsuleComponent() : nullptr;
	const UWorld* World = GetWorld();
	// (A hero is as tall as his look says: his capsule, on foot and on the mount, has his scale.)
	const float Scale = Capsule ? Capsule->GetShapeScale() : 1.f;
	const float Wider = (Spec.CapsuleRadius - FootCapsuleRadius) * Scale;
	if (!Capsule || !World || Wider <= 0.f)
	{
		return FVector::ZeroVector;
	}
	FCollisionQueryParams Params(SCENE_QUERY_STAT(BSMountRoom), false, Hero);
	FCollisionResponseParams Response;
	Capsule->InitSweepCollisionParams(Params, Response);
	Params.bFindInitialOverlaps = true;
	// Not heroes and creatures: each machine has them a little elsewhere, and the place must be the same on the server.
	Response.CollisionResponse.SetResponse(ECC_Pawn, ECR_Ignore);
	const ECollisionChannel Channel = Capsule->GetCollisionObjectType();
	const FCollisionShape Body = FCollisionShape::MakeCapsule(Spec.CapsuleRadius * Scale, Spec.CapsuleHalfHeight * Scale);
	// Where the mount's capsule will stand: its bottom where his is.
	const FVector Stand = Hero->GetActorLocation() + FVector(0.0, 0.0, (Spec.CapsuleHalfHeight - FootCapsuleHalfHeight) * Scale);
	const double Floor = Hero->GetCharacterMovement()->GetWalkableFloorZ();
	constexpr double Gap = 1.0;       // left between the two, so that a place rounded on its way to the server is free too
	constexpr int32 Passes = 6;       // a corner takes two or three; a gap too narrow for a mount never ends
	const double Most = 2.0 * Wider;
	FVector Way = FVector::ZeroVector;
	for (int32 Pass = 0; Pass < Passes; ++Pass)
	{
		TArray<FHitResult> Hits;
		World->SweepMultiByChannel(Hits, Stand + Way, Stand + Way + FVector(0.0, 0.0, 1.0), FQuat::Identity, Channel, Body, Params, Response);
		FVector Out = FVector::ZeroVector;
		bool bGround = false;
		for (const FHitResult& Hit : Hits)
		{
			if (!Hit.bBlockingHit || !Hit.bStartPenetrating || Hit.PenetrationDepth <= 0.f)
			{
				continue;
			}
			// The ground is no wall: the engine sets him on it. (The wide capsule dips into a slope. Such a sweep may name
			// only the first thing it stands in, so the next one leaves the ground out and asks for the rest.)
			if (Hit.Normal.Z >= Floor && Hit.GetComponent())
			{
				Params.AddIgnoredComponent(Hit.GetComponent());
				bGround = true;
				continue;
			}
			const double Flat = Hit.Normal.Size2D();
			if (Flat < 0.5)
			{
				continue;   // a low roof: no way over the ground leads out of it
			}
			const FVector Push = FVector(Hit.Normal.X, Hit.Normal.Y, 0.0) / Flat * (Hit.PenetrationDepth / Flat + Gap);
			if (Push.SizeSquared() > Out.SizeSquared())
			{
				Out = Push;   // the deepest first; what is left is the next pass's
			}
		}
		if (Out.IsZero())
		{
			if (bGround)
			{
				continue;
			}
			return Way;
		}
		Way += Out;
		if (Way.SizeSquared() > Most * Most)
		{
			break;
		}
	}
	return FVector::ZeroVector;
}

void UBSMountComponent::ApplyMountedBody()
{
	ACharacter* Hero = CastChecked<ACharacter>(GetOwner());
	UCapsuleComponent* Capsule = Hero->GetCapsuleComponent();
	USkeletalMeshComponent* HeroMesh = Hero->GetMesh();

	// A bigger capsule, with its bottom kept on the ground. (Online, a hero another machine moves: his place comes
	// from his own client, which has risen him already.)
	const float Rise = CurrentSpec.CapsuleHalfHeight - FootCapsuleHalfHeight;
	Capsule->SetCapsuleSize(CurrentSpec.CapsuleRadius, CurrentSpec.CapsuleHalfHeight, true);
	if (!FBSNet::IsNetDriven(Hero))
	{
		Hero->AddActorWorldOffset(FVector(0.f, 0.f, Rise), false);
	}
	if (!MountMesh)
	{
		// A dedicated server: the rider is his capsule, with the mount's speed and jump (the hero is told by BeginMount,
		// after the state has left on foot: TellHero).
		return;
	}

	MountMesh->SetRelativeLocation(CurrentSpec.MeshLocation + FVector(0.f, 0.f, -CurrentSpec.CapsuleHalfHeight));
	MountMesh->SetRelativeRotation(CurrentSpec.MeshRotation);
	MountMesh->SetRelativeScale3D(FVector(CurrentSpec.MeshScale));

	// The rider sits on the mount's socket; the hero's own animation plays the climb and the ride.
	HeroMesh->AttachToComponent(MountMesh, FAttachmentTransformRules::SnapToTargetNotIncludingScale, CurrentSpec.RiderSocket);
	HeroMesh->SetRelativeLocation(CurrentSpec.RiderLocation);
	HeroMesh->SetRelativeRotation(CurrentSpec.RiderRotation);

	// The rider's fit: his bounds reach his boots; the rein's last piece is made, and placed when his pose is final.
	FootBoundsScale = HeroMesh->BoundsScale;
	HeroMesh->SetBoundsScale(FMath::Max(FootBoundsScale, MountedBoundsScale));
	for (int32 Index = 0; Index < 2 && MountFit && MountFit->bReins && StrapMesh; ++Index)
	{
		UStaticMeshComponent* Strap = NewObject<UStaticMeshComponent>(Hero, Index == 0 ? TEXT("ReinStrapLeft") : TEXT("ReinStrapRight"));
		Strap->SetupAttachment(MountMesh);
		Strap->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Strap->SetCanEverAffectNavigation(false);
		Strap->SetStaticMesh(StrapMesh);
		if (StrapMaterial)
		{
			Strap->SetMaterial(0, StrapMaterial);
		}
		Strap->SetVisibility(false);
		Strap->RegisterComponent();
		if (UMaterialInstanceDynamic* Material = Strap->CreateDynamicMaterialInstance(0))
		{
			Material->SetVectorParameterValue(TEXT("Color"), FLinearColor(MountFit->ReinColour));
		}
		ReinStraps[Index] = Strap;
	}
	BonesHandle = HeroMesh->RegisterOnBoneTransformsFinalizedDelegate(FOnBoneTransformsFinalizedMultiCast::FDelegate::CreateUObject(this, &UBSMountComponent::PlaceReins));
	// (The hero is told by BeginMount, after the state has left on foot: TellHero.)
}

void UBSMountComponent::RestoreBodyOnFoot()
{
	ACharacter* Hero = CastChecked<ACharacter>(GetOwner());
	UCapsuleComponent* Capsule = Hero->GetCapsuleComponent();
	USkeletalMeshComponent* HeroMesh = Hero->GetMesh();

	if (MountMesh)   // (a dedicated server has no mount's mesh, and nothing of the rider's body was moved onto one)
	{
		HeroMesh->AttachToComponent(Capsule, FAttachmentTransformRules::KeepRelativeTransform);
		HeroMesh->SetRelativeLocation(FootMeshLocation);
		HeroMesh->SetRelativeRotation(FootMeshRotation);
		HeroMesh->SetRelativeScale3D(FootMeshScale);
		HeroMesh->SetBoundsScale(FootBoundsScale);
		HeroMesh->UnregisterOnBoneTransformsFinalizedDelegate(BonesHandle);
		BonesHandle.Reset();
		for (TObjectPtr<UStaticMeshComponent>& Strap : ReinStraps)
		{
			if (Strap)
			{
				Strap->DestroyComponent();
				Strap = nullptr;
			}
		}
		if (UAnimInstance* HeroAnim = HeroMesh->GetAnimInstance())
		{
			// The getting-off clip was made for the socket: it ends here, at once.
			HeroAnim->StopSlotAnimation(0.f, TEXT("DefaultSlot"));
		}
	}

	const float Drop = CurrentSpec.CapsuleHalfHeight - FootCapsuleHalfHeight;
	Capsule->SetCapsuleSize(FootCapsuleRadius, FootCapsuleHalfHeight, true);
	// (Online, a hero another machine moves: his place comes from his own client, which has set him down already.)
	if (!FBSNet::IsNetDriven(Hero))
	{
		Hero->AddActorWorldOffset(FVector(0.f, 0.f, -Drop), false);
		// He stands where the clip set him down: at the mount's left side.
		Hero->AddActorWorldOffset(-Hero->GetActorRightVector() * CurrentSpec.MountSideStep, true);
	}

	if (MountMesh)
	{
		MountMesh->DestroyComponent();
		MountMesh = nullptr;
	}
	// (The hero is told by the caller, after the state is on foot: TellHero.)
}

// ---------------------------------------------------------------------------------------------------------------
// The rider's fit (BSRiderFit.h): each frame the places of the mount's stirrups and rein ends are handed to the
// hero's animation in his mesh's own space, and a weapon stowed at his hip is turned clear of the mount.

namespace
{
	const TCHAR* FitSides[2] = { TEXT("Left"), TEXT("Right") };

	FTransform RestInComponent(const FReferenceSkeleton& Skeleton, int32 Bone)
	{
		FTransform Result = FTransform::Identity;
		for (int32 Index = Bone; Index != INDEX_NONE; Index = Skeleton.GetParentIndex(Index))
		{
			Result = Result * Skeleton.GetRefBonePose()[Index];
		}
		return Result;
	}

	/** The piece's long axis in its own space, from the grip's end to the tip's. */
	void BladeOf(const UStaticMeshComponent* Piece, FVector& OutGrip, FVector& OutTip)
	{
		const FBoxSphereBounds Bounds = Piece->GetStaticMesh()->GetBounds();
		int32 Axis = 0;
		for (int32 Index = 1; Index < 3; ++Index)
		{
			if (Bounds.BoxExtent[Index] > Bounds.BoxExtent[Axis])
			{
				Axis = Index;
			}
		}
		FVector Along = FVector::ZeroVector;
		Along[Axis] = (Bounds.Origin[Axis] >= 0.0 ? 1.0 : -1.0) * Bounds.BoxExtent[Axis];
		OutGrip = Bounds.Origin - Along;
		OutTip = Bounds.Origin + Along;
	}
}

FVector UBSMountComponent::SeatToHero(const FVector& InSeat) const
{
	const ACharacter* Hero = CastChecked<ACharacter>(GetOwner());
	return Hero->GetMesh()->GetRelativeTransform().InverseTransformPosition(InSeat);
}

FVector UBSMountComponent::HeroToSeat(const FVector& InHero) const
{
	const ACharacter* Hero = CastChecked<ACharacter>(GetOwner());
	return Hero->GetMesh()->GetRelativeTransform().TransformPosition(InHero);
}

void UBSMountComponent::TryFootPlace(bool bOn, const FVector& FootLeft, float KneeOut)
{
	const FBSMountFit* Data = FBSMountFit::Find(CurrentSpec.Id);
	if (State == EBSMountState::OnFoot || !Data)
	{
		return;
	}
	MountFit = Data;
	if (bOn)
	{
		TriedFit = *Data;
		TriedFit.bFeet = true;
		TriedFit.FootLeft = FootLeft;
		TriedFit.KneeOut = KneeOut;
		MountFit = &TriedFit;
	}
}

void UBSMountComponent::MeasureRider()
{
	const ACharacter* Hero = CastChecked<ACharacter>(GetOwner());
	const USkeletalMesh* Body = Hero->GetMesh()->GetSkeletalMeshAsset();
	if (Body && MeasuredBody.Get() != Body)
	{
		// Each body has its own legs and hands: the sole under the ball of the foot (the body stands on the floor at
		// rest) and the middle of the fist, in the space of the bone that carries them.
		MeasuredBody = Body;
		const FReferenceSkeleton& Skeleton = Body->GetRefSkeleton();
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const int32 Toe = Skeleton.FindBoneIndex(FName(*FString::Printf(TEXT("%sToeBase"), FitSides[Index])));
			const int32 Middle = Skeleton.FindBoneIndex(FName(*FString::Printf(TEXT("%sHandMiddle1"), FitSides[Index])));
			SoleInToe[Index] = FVector::ZeroVector;
			if (Toe != INDEX_NONE)
			{
				const FTransform ToeAtRest = RestInComponent(Skeleton, Toe);
				SoleInToe[Index] = ToeAtRest.InverseTransformPosition(FVector(ToeAtRest.GetLocation().X, ToeAtRest.GetLocation().Y, 0.0));
			}
			GripInHand[Index] = Middle != INDEX_NONE ? Skeleton.GetRefBonePose()[Middle].GetTranslation() * 0.5 : FVector::ZeroVector;
		}
	}
	if (!bReinMeasured && MountFit && MountFit->bReins && MountMesh && MountMesh->GetSkeletalMeshAsset())
	{
		// The rein's end is given in the seat's space with the mount at rest; it moves with the mount's own bone.
		bReinMeasured = true;
		const FReferenceSkeleton& Skeleton = MountMesh->GetSkeletalMeshAsset()->GetRefSkeleton();
		const int32 Bone = Skeleton.FindBoneIndex(MountFit->ReinBone);
		FTransform Seat = FTransform::Identity;
		if (const USkeletalMeshSocket* Socket = MountMesh->GetSocketByName(CurrentSpec.RiderSocket))
		{
			Seat = Socket->GetSocketLocalTransform() * RestInComponent(Skeleton, Skeleton.FindBoneIndex(Socket->BoneName));
		}
		else
		{
			Seat = RestInComponent(Skeleton, Skeleton.FindBoneIndex(CurrentSpec.RiderSocket));
		}
		const FTransform BoneAtRest = Bone != INDEX_NONE ? RestInComponent(Skeleton, Bone) : Seat;
		for (int32 Index = 0; Index < 2; ++Index)
		{
			const FVector AtRest((Index == 0 ? 1.0 : -1.0) * MountFit->ReinLeft.X, MountFit->ReinLeft.Y, MountFit->ReinLeft.Z);
			ReinInBone[Index] = BoneAtRest.InverseTransformPosition(Seat.TransformPosition(AtRest));
		}
	}
}

bool UBSMountComponent::ReinEndInWorld(int32 Side, FVector& OutPlace) const
{
	if (!MountFit || !MountFit->bReins || !MountMesh || !bReinMeasured)
	{
		return false;
	}
	const FTransform Bone = MountMesh->GetSocketTransform(MountMesh->GetBoneIndex(MountFit->ReinBone) != INDEX_NONE ? MountFit->ReinBone : CurrentSpec.RiderSocket);
	OutPlace = Bone.TransformPosition(ReinInBone[Side]);
	return true;
}

void UBSMountComponent::PlaceReins()
{
	// Called when the rider's pose of this frame is final: each strap runs from the mesh's rein end, which moves with
	// the mount's own bone, to the middle of his fist, wherever the clip has it.
	const ACharacter* Hero = GetOwner<ACharacter>();
	const USkeletalMeshComponent* HeroMesh = Hero ? Hero->GetMesh() : nullptr;
	for (int32 Index = 0; Index < 2; ++Index)
	{
		UStaticMeshComponent* Strap = ReinStraps[Index];
		if (!Strap)
		{
			continue;
		}
		FVector End;
		const bool bShown = HeroMesh && MountFit && FitSeated > 0.f && ReinEndInWorld(Index, End);
		if (bShown)
		{
			const FVector Fist = HeroMesh->GetSocketTransform(FName(*FString::Printf(TEXT("%sHand"), FitSides[Index]))).TransformPosition(GripInHand[Index]);
			// Getting on and off, the strap grows out of the rein's end as his feet find the stirrups.
			const FVector To = FMath::Lerp(End, Fist, FitSeated);
			const double Length = FVector::Dist(End, To);
			if (Length > 0.5)
			{
				const FVector Across = HeroMesh->GetComponentTransform().GetUnitAxis(EAxis::X);
				Strap->SetWorldLocationAndRotation((End + To) * 0.5, FRotationMatrix::MakeFromXY(To - End, Across).ToQuat());
				Strap->SetWorldScale3D(FVector(Length, MountFit->ReinWidth, MountFit->ReinThick) / 100.0);
			}
			Strap->SetVisibility(Length > 0.5);
		}
		else
		{
			Strap->SetVisibility(false);
		}
	}
}

void UBSMountComponent::UpdateRiderFit()
{
	RiderFitPose = FBSRiderFitPose();
	const ACharacter* Hero = GetOwner<ACharacter>();
	const bool bFit = Hero && bRiderFit && MountFit && MountMesh && State != EBSMountState::OnFoot;
	const float Seated = bFit ? FMath::SmoothStep(FitFromSeat, 1.f, SeatAlpha) : 0.f;
	PlaceHipPieces(Seated);
	FitSeated = Seated;
	if (Seated <= 0.f)
	{
		return;
	}
	MeasureRider();
	RiderFitPose.MaxReach = FitMaxReach;
	RiderFitPose.ToeReachDegrees = FitToeReachDegrees;
	const FTransform& HeroSpace = Hero->GetMesh()->GetComponentTransform();
	auto Mark = [this, &HeroSpace](const FVector& InHero, const FColor& Colour)
	{
		if (bShowFitMarks)
		{
			const FVector At = HeroSpace.TransformPosition(InHero);
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				FVector Arm = FVector::ZeroVector;
				Arm[Axis] = 4.0;
				DrawDebugLine(GetWorld(), At - Arm, At + Arm, Colour, false, -1.f, SDPG_Foreground, 0.5f);
			}
		}
	};
	for (int32 Index = 0; Index < 2; ++Index)
	{
		const double Side = Index == 0 ? 1.0 : -1.0;
		if (MountFit->bFeet)
		{
			FBSRiderLimb& Foot = RiderFitPose.Foot[Index];
			Foot.Alpha = Seated;
			Foot.Target = SeatToHero(FVector(Side * MountFit->FootLeft.X, MountFit->FootLeft.Y, MountFit->FootLeft.Z));
			Foot.PointInEnd = SoleInToe[Index];
			Foot.JointOut = MountFit->KneeOut;
			Mark(Foot.Target, FColor::Green);
			Mark(SeatToHero(FVector(Side * MountFit->TreadLeft.X, MountFit->TreadLeft.Y, MountFit->TreadLeft.Z)), FColor::Yellow);
		}
		FVector Rein;
		if (ReinEndInWorld(Index, Rein))
		{
			Mark(HeroSpace.InverseTransformPosition(Rein), FColor::Cyan);
		}
	}
}

void UBSMountComponent::PlaceHipPieces(float Seated)
{
	const ACharacter* Hero = GetOwner<ACharacter>();
	USkeletalMeshComponent* HeroMesh = Hero ? Hero->GetMesh() : nullptr;
	if (!HeroMesh)
	{
		return;
	}
	if (Seated <= 0.f || !MountFit || !MountFit->bHip)
	{
		// On his feet the gear's own places hold again: a piece still as this component turned it goes home.
		for (const TPair<TWeakObjectPtr<UStaticMeshComponent>, FQuat>& Turned : HipTurns)
		{
			UStaticMeshComponent* Piece = Turned.Key.Get();
			if (Piece && Piece->GetRelativeRotation().Quaternion().AngularDistance(Turned.Value) < 0.01f)
			{
				Piece->SetRelativeLocationAndRotation(FVector::ZeroVector, FQuat::Identity);
			}
		}
		HipTurns.Reset();
		return;
	}
	const FTransform& HeroSpace = HeroMesh->GetComponentTransform();
	for (USceneComponent* Child : HeroMesh->GetAttachChildren())
	{
		UStaticMeshComponent* Piece = Cast<UStaticMeshComponent>(Child);
		if (!Piece || !Piece->GetStaticMesh() || !Piece->IsVisible() || !HipSockets.Contains(Piece->GetAttachSocketName()))
		{
			continue;
		}
		// A piece the gear is carrying to its socket just now (a draw, a stow) is left alone until it is home.
		const FQuat Now = Piece->GetRelativeRotation().Quaternion();
		const FQuat* Mine = HipTurns.Find(Piece);
		if (Now.AngularDistance(FQuat::Identity) > 0.01f && !(Mine && Now.AngularDistance(*Mine) < 0.01f))
		{
			continue;
		}
		FVector Grip, Tip;
		BladeOf(Piece, Grip, Tip);
		const FTransform Socket = HeroMesh->GetSocketTransform(Piece->GetAttachSocketName());
		const FVector Home = Socket.GetRotation().RotateVector((Tip - Grip).GetSafeNormal());
		const double Side = HeroSpace.InverseTransformPosition(Socket.GetLocation()).X >= 0.0 ? 1.0 : -1.0;
		const double Down = FMath::DegreesToRadians(MountFit->HipTipDown);
		const double Out = FMath::DegreesToRadians(MountFit->HipTipOut);
		// In his mesh's space: X to his left, Y forward, Z up. The tip goes back, a little out and a little down.
		const FVector Wanted = HeroSpace.GetRotation().RotateVector(FVector(Side * FMath::Cos(Down) * FMath::Sin(Out), -FMath::Cos(Down) * FMath::Cos(Out), -FMath::Sin(Down)));
		const FQuat Turn = FQuat::Slerp(FQuat::Identity, FQuat::FindBetweenNormals(Home, Wanted), Seated);
		const FQuat Relative = (Socket.GetRotation().Inverse() * Turn * Socket.GetRotation()).GetNormalized();
		const FVector Shift = Socket.GetRotation().UnrotateVector(HeroSpace.GetRotation().RotateVector(FVector(Side * MountFit->HipOut * Seated, 0.0, 0.0)));
		Piece->SetRelativeLocationAndRotation(Shift, Relative);
		HipTurns.Add(Piece, Piece->GetRelativeRotation().Quaternion());
	}
}

float UBSMountComponent::LineToMount(const FVector& From, const FVector& To, float& OutShare) const
{
	OutShare = 0.f;
#if WITH_EDITOR
	USkeletalMeshComponent* Mesh = MountMesh.Get();
	FSkeletalMeshRenderData* Data = Mesh ? Mesh->GetSkeletalMeshRenderData() : nullptr;
	FSkinWeightVertexBuffer* Weights = Mesh ? Mesh->GetSkinWeightBuffer(0) : nullptr;
	if (!Data || Data->LODRenderData.Num() == 0 || !Weights)
	{
		return TNumericLimits<float>::Max();
	}
	// The mount's skin as it is shown now (the first level of detail, on the processor), in the mount mesh's space.
	const FSkeletalMeshLODRenderData& Detail = Data->LODRenderData[0];
	TArray<FMatrix44f> RefToLocals;
	Mesh->CacheRefToLocalMatrices(RefToLocals);
	TArray<FVector3f> Skin;
	USkeletalMeshComponent::ComputeSkinnedPositions(Mesh, Skin, RefToLocals, Detail, *Weights);
	if (Skin.Num() == 0)
	{
		return TNumericLimits<float>::Max();
	}
	const FTransform ToMount = Mesh->GetComponentTransform().Inverse();
	float Least = TNumericLimits<float>::Max();
	for (int32 Step = 0; Step <= 12; ++Step)
	{
		const float Share = Step / 12.f;
		const FVector3f At(ToMount.TransformPosition(FMath::Lerp(From, To, Share)));
		int32 Nearest = 0;
		float NearestSquared = TNumericLimits<float>::Max();
		for (int32 Vertex = 0; Vertex < Skin.Num(); ++Vertex)
		{
			const float Squared = FVector3f::DistSquared(Skin[Vertex], At);
			if (Squared < NearestSquared)
			{
				NearestSquared = Squared;
				Nearest = Vertex;
			}
		}
		// Inside the skin the distance counts as negative: the nearest vertex's own normal says which side.
		const FVector4f Normal = Detail.StaticVertexBuffers.StaticMeshVertexBuffer.VertexTangentZ(Nearest);
		const float Outside = FVector3f::DotProduct(At - Skin[Nearest], FVector3f(Normal.X, Normal.Y, Normal.Z)) >= 0.f ? 1.f : -1.f;
		const float Distance = Outside * FMath::Sqrt(NearestSquared);
		if (Distance < Least)
		{
			Least = Distance;
			OutShare = Share;
		}
	}
	return Least;
#else
	return TNumericLimits<float>::Max();
#endif
}

float UBSMountComponent::BladeToMount(const UStaticMeshComponent* Piece, float& OutShare) const
{
	OutShare = 0.f;
	if (!Piece || !Piece->GetStaticMesh())
	{
		return TNumericLimits<float>::Max();
	}
	// From a quarter of its length (the grip is at his hip, over the saddle) to the tip, along its middle line.
	FVector Grip, Tip;
	BladeOf(Piece, Grip, Tip);
	const FTransform& Space = Piece->GetComponentTransform();
	float Share = 0.f;
	const float Least = LineToMount(Space.TransformPosition(FMath::Lerp(Grip, Tip, 0.25)), Space.TransformPosition(Tip), Share);
	OutShare = 0.25f + 0.75f * Share;
	return Least;
}

void UBSMountComponent::DescribeFit(const FString& Label, TArray<FString>& OutLines) const
{
	const ACharacter* Hero = GetOwner<ACharacter>();
	const USkeletalMeshComponent* HeroMesh = Hero ? Hero->GetMesh() : nullptr;
	if (!HeroMesh || !MountMesh || State == EBSMountState::OnFoot)
	{
		OutLines.Add(FString::Printf(TEXT("%s: not on a mount"), *Label));
		return;
	}
	const FString Head = FString::Printf(TEXT("%s %s on %s (fit %s)"), *Label, *GetNameSafe(HeroMesh->GetSkeletalMeshAsset()), *CurrentSpec.Id.ToString(),
		!MountFit ? TEXT("no entry") : bRiderFit ? TEXT("on") : TEXT("off"));
	const FTransform& HeroSpace = HeroMesh->GetComponentTransform();
	for (int32 Index = 0; Index < 2 && MountFit; ++Index)
	{
		const double Side = Index == 0 ? 1.0 : -1.0;
		const FString Which = FString(FitSides[Index]).ToLower();
		if (MountFit->bFeet)
		{
			const FTransform Toe = HeroMesh->GetSocketTransform(FName(*FString::Printf(TEXT("%sToeBase"), FitSides[Index])));
			const FVector Sole = HeroToSeat(HeroSpace.InverseTransformPosition(Toe.TransformPosition(SoleInToe[Index])));
			// Against the tread's bar: along it the sole may stand anywhere between the iron's sides.
			FVector Off = FVector(Side * Sole.X, Sole.Y, Sole.Z) - MountFit->TreadLeft;
			Off.X = Side * (FMath::Abs(Off.X) > MountFit->TreadHalf ? Off.X - FMath::Sign(Off.X) * MountFit->TreadHalf : 0.0);
			const FVector Hip = HeroMesh->GetSocketLocation(FName(*FString::Printf(TEXT("%sUpLeg"), FitSides[Index])));
			const FVector Knee = HeroMesh->GetSocketLocation(FName(*FString::Printf(TEXT("%sLeg"), FitSides[Index])));
			const FVector Ankle = HeroMesh->GetSocketLocation(FName(*FString::Printf(TEXT("%sFoot"), FitSides[Index])));
			const double Used = FVector::Dist(Hip, Ankle) / FMath::Max(FVector::Dist(Hip, Knee) + FVector::Dist(Knee, Ankle), 1.0);
			OutLines.Add(FString::Printf(TEXT("%s: %s sole to tread %.1f cm (out %.1f, ahead %.1f, above %.1f), the leg at %.0f percent of its length: %s"), *Head, *Which,
				Off.Size(), Side * Off.X, Off.Y, Off.Z, Used * 100.0, Off.Size() <= 1.5 ? TEXT("yes") : TEXT("NO")));
			// How deep the leg's own line (hip to knee to ankle) lies under the mount's skin: a leg is about 6 cm thick about it.
			float ThighAt = 0.f, ShinAt = 0.f;
			const float Thigh = LineToMount(Hip, Knee, ThighAt);
			const float Shin = LineToMount(Knee, Ankle, ShinAt);
			if (Thigh != TNumericLimits<float>::Max())
			{
				OutLines.Add(FString::Printf(TEXT("%s: %s leg's line to the mount's skin: thigh %.1f cm, shin %.1f cm: %s"), *Head, *Which, Thigh, Shin, FMath::Min(Thigh, Shin) >= 0.f ? TEXT("yes") : TEXT("NO")));
			}
		}
		FVector Rein;
		if (ReinEndInWorld(Index, Rein))
		{
			// The rein's end as it is shown: the strap's own far end if it is there, the mesh's rein end if not.
			const FTransform Hand = HeroMesh->GetSocketTransform(FName(*FString::Printf(TEXT("%sHand"), FitSides[Index])));
			const FVector Fist = Hand.TransformPosition(GripInHand[Index]);
			const UStaticMeshComponent* Strap = ReinStraps[Index];
			const bool bStrap = Strap && Strap->IsVisible();
			const double Length = bStrap ? Strap->GetComponentScale().X * 100.0 : 0.0;
			const FVector Shown = bStrap ? Strap->GetComponentLocation() + Strap->GetComponentQuat().GetAxisX() * Length * 0.5 : Rein;
			const double Gap = FVector::Dist(Fist, Shown) / FMath::Max(HeroSpace.GetScale3D().X, 0.01);
			OutLines.Add(FString::Printf(TEXT("%s: %s fist to rein end %.1f cm (the strap from the mesh's rein %.1f cm long): %s"), *Head, *Which, Gap, Length, Gap <= 2.0 ? TEXT("yes") : TEXT("NO")));
		}
		else if (Index == 0)
		{
			OutLines.Add(FString::Printf(TEXT("%s: no reins on this mount"), *Head));
		}
	}
	for (const USceneComponent* Child : HeroMesh->GetAttachChildren())
	{
		const UStaticMeshComponent* Piece = Cast<UStaticMeshComponent>(Child);
		if (Piece && Piece->GetStaticMesh() && Piece->IsVisible() && HipSockets.Contains(Piece->GetAttachSocketName()))
		{
			float Share = 0.f;
			const float Room = BladeToMount(Piece, Share);
			if (Room == TNumericLimits<float>::Max())
			{
				OutLines.Add(FString::Printf(TEXT("%s: %s at %s: blade to the mount's body not measured in this build"), *Head, *GetNameSafe(Piece->GetStaticMesh()), *Piece->GetAttachSocketName().ToString()));
			}
			else
			{
				OutLines.Add(FString::Printf(TEXT("%s: %s at %s: blade to the mount's body %.1f cm at %.0f percent of its length: %s"), *Head, *GetNameSafe(Piece->GetStaticMesh()),
					*Piece->GetAttachSocketName().ToString(), Room, Share * 100.f, Room >= 3.f ? TEXT("yes") : TEXT("NO")));
			}
		}
	}
}

FVector UBSMountComponent::GetFitPlace(FName Part) const
{
	const ACharacter* Hero = CastChecked<ACharacter>(GetOwner());
	const USkeletalMeshComponent* HeroMesh = Hero->GetMesh();
	if (Part == TEXT("foot"))
	{
		return HeroMesh->GetSocketLocation(TEXT("LeftToeBase"));
	}
	if (Part == TEXT("hand"))
	{
		return HeroMesh->GetSocketLocation(TEXT("LeftHand"));
	}
	if (Part == TEXT("hip"))
	{
		return HeroMesh->GetSocketLocation(TEXT("LeftUpLeg")) - Hero->GetActorForwardVector() * 35.0;
	}
	if (Part == TEXT("seat"))
	{
		return HeroMesh->GetSocketLocation(TEXT("Hips")) - FVector(0.0, 0.0, 30.0);
	}
	return HeroMesh->GetSocketLocation(TEXT("Spine"));
}

// ---------------------------------------------------------------------------------------------------------------
// The gallop (BSMountSettings.h): Shift held while the player's hero rides forward multiplies the mount's top speed.
// The mount's own legs keep up by themselves: its stride phase is advanced by the ground covered
// (BSMountAnimInstance), so at twice the speed the gallop clip plays twice as fast and the hooves do not slide.

EBSGallopState UBSMountComponent::GetGallopState() const
{
	if (IsGalloping())
	{
		return EBSGallopState::Galloping;
	}
	return GallopCharge >= GetGallopChargeFloor() ? EBSGallopState::Ready : EBSGallopState::Recovering;
}

float UBSMountComponent::GetGallopChargeFloor()
{
	// Never 0 (an empty bar would read ready, and Shift held would begin and end a gallop every frame) nor over 1: a
	// value out of that range in the ini is taken as the default 10 percent.
	const float Floor = UBSMountSettings::Get()->GallopChargeFloor;
	return (Floor > 0.f && Floor <= 1.f) ? Floor : 0.1f;
}

float UBSMountComponent::GetGallopSpeedScale() const
{
	return IsGalloping() ? FMath::Max(UBSMountSettings::Get()->GallopSpeedScale, 1.f) : 1.f;
}

float UBSMountComponent::GetGallopSecondsSoFar() const
{
	const UWorld* World = GetWorld();
	return IsGalloping() && World ? static_cast<float>(World->GetTimeSeconds() - GallopBegan) : 0.f;
}

void UBSMountComponent::UpdateGallop()
{
	const UBSMountSettings* Settings = UBSMountSettings::Get();
	const UWorld* World = GetWorld();
	const ACharacter* Hero = IBSHeroPawn::CharacterOf(GetOwner());
	const IBSHeroPawn* HeroBody = Cast<IBSHeroPawn>(GetOwner());
	if (!World || !Hero)
	{
		return;
	}
	// Online, a hero another machine moves gallops as the network says (SetGallopFromNet): his keys are not here.
	if (FBSNet::IsNetDriven(Hero))
	{
		return;
	}
	// The charge goes by the world's clock, not by this tick: it fills on while he is on his feet and the
	// component does not tick.
	const double Now = World->GetTimeSeconds();
	const float Elapsed = GallopClock < 0.0 ? 0.f : static_cast<float>(FMath::Max(Now - GallopClock, 0.0));
	GallopClock = Now;

	// Shift, as the player's keys have it now; an AI player's hero has no player controller and never gallops.
	const APlayerController* Player = Cast<APlayerController>(Hero->GetController());
	if (!Player && !bGalloping)
	{
		GallopCharge = 1.f;
		return;
	}
	const bool bHeld = Player && UBSKeyMap::IsKeyDown(Player, EBSKey::Gallop);
	if (!bHeld)
	{
		bGallopWantsRelease = false;
	}

	// What bars it now.
	const TCHAR* Barred = nullptr;
	if (!OwnSwim.IsValid())
	{
		OwnSwim = Hero->FindComponentByClass<UBSSwimComponent>();
	}
	const UBSSwimComponent* Swim = OwnSwim.Get();
	const UBSCombatComponent* Combat = Hero->FindComponentByClass<UBSCombatComponent>();
	if (State != EBSMountState::Mounted)
	{
		Barred = TEXT("not in the saddle");
	}
	else if (Swim && (Swim->IsSwimming() || Swim->IsWading()))
	{
		Barred = TEXT("in water");
	}
	else if (Combat && Combat->IsPlayer() && Combat->IsInCombat())
	{
		Barred = TEXT("in a fight");
	}
	// Riding forward: his push (the keys' or a test's drive) points along his facing.
	const UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
	const FVector Push = Move ? Move->GetCurrentAcceleration().GetSafeNormal2D() : FVector::ZeroVector;
	const FVector Ahead = FRotator(0.f, HeroBody->GetFacingYaw(), 0.f).Vector();
	const bool bForward = !Push.IsNearlyZero() && FVector::DotProduct(Push, Ahead) >= Settings->GallopAheadShare;

	// The panel's endless stamina, where this machine decides the charge, or where the server has said it keeps its own
	// count full (on an online client the server's count ends a gallop, and a bar kept full here on its own would only
	// offer a gallop the server refuses).
	const bool bEndless = (bGallopEndless && (DecidesGallopCharge() || bGallopEndlessFromServer))
		|| ABSGameState::Rule(this, TEXT("unlimited_stamina"), 0) != 0;
	if (bEndless)
	{
		GallopCharge = 1.f;
	}
	if (bGalloping)
	{
		if (!bEndless)
		{
			GallopCharge = FMath::Max(GallopCharge - Elapsed / FMath::Max(Settings->GallopSeconds, 0.1f), 0.f);
		}
		const TCHAR* Why = Barred ? Barred
			: !bHeld ? TEXT("Shift let go")
			: !bForward ? TEXT("not riding forward")
			: GallopCharge <= 0.f ? TEXT("the charge is spent")
			: nullptr;
		if (Why)
		{
			// A spent charge alone asks no fresh press: with Shift still held the next gallop begins by itself as soon
			// as the floor is back. Every other ending with Shift down wants it let go first (a fight,
			// water, riding off the line ahead, getting off): else the gallop would flicker on and off at that edge.
			const bool bSpent = Barred == nullptr && bHeld && bForward && GallopCharge <= 0.f;
			EndGallop(Why, !bSpent);
		}
	}
	else
	{
		GallopCharge = FMath::Min(GallopCharge + Elapsed / FMath::Max(Settings->GallopRecoverSeconds, 0.1f), 1.f);
		// Begun with at least the floor's share of the charge (2 Dec 2026: no wait for a full one); it then runs
		// down to empty. The floor keeps Shift held on a spent charge from beginning and ending one every frame.
		const float Floor = GetGallopChargeFloor();
		if (bHeld && !bGallopWantsRelease && !Barred && bForward && GallopCharge >= Floor && Move && Move->IsMovingOnGround())
		{
			bGalloping = true;
			GallopBegan = Now;
			if (bLogGallop)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("Gallop: on at %.2f s, %s at %.0f cm/s, top %.0f cm/s"), Now, *CurrentSpec.Id.ToString(),
					Hero->GetVelocity().Size2D(), HeroBody->GetTopSpeed());
			}
		}
		else if (bHeld && !bGallopWantsRelease && bLogGallop && GallopCharge < Floor && Elapsed > 0.f && FMath::Fmod(Now, 1.0) < Elapsed)
		{
			// Once a second while Shift waits on a charge under the floor.
			UE_LOG(LogBrokenSky, Display, TEXT("Gallop: Shift held, the charge at %.0f percent is under the floor of %.0f percent"), GallopCharge * 100.f, Floor * 100.f);
		}
	}
}

void UBSMountComponent::SetGallopEndless(bool bOn)
{
	if (bOn != bGallopEndless)
	{
		++GallopEndlessChanges;
		bGallopEndlessFromServer = false;   // (each change waits for the server's answer to it)
	}
	bGallopEndless = bOn;
	if (bOn && DecidesGallopCharge())
	{
		GallopCharge = 1.f;
	}
}

void UBSMountComponent::SetGallopEndlessFromServer(bool bOn, float ServerCharge)
{
	// (Its caller takes only the answer to the flag's last change.)
	bGallopEndlessFromServer = bOn && bGallopEndless;
	if (bGallopEndlessFromServer)
	{
		GallopCharge = 1.f;
	}
	else if (!bGalloping)
	{
		// The server's own count: a refill it made while it kept the charge full, or none at all where it refused. (Not
		// in a gallop: its count then is a delay older than the drain here, and its own end of the gallop says so.)
		GallopCharge = FMath::Clamp(ServerCharge, 0.f, 1.f);
	}
}

bool UBSMountComponent::DecidesGallopCharge() const
{
	return GetNetMode() != NM_Client;
}

void UBSMountComponent::EndGallopFromServer(float ServerCharge, bool bSpent)
{
	GallopCharge = FMath::Clamp(FMath::Min(GallopCharge, ServerCharge), 0.f, 1.f);
	if (bGalloping)
	{
		// The server's count spent: as a spent charge here (no fresh press). A refusal: Shift must be pressed again, else
		// every frame would ask the server once more.
		EndGallop(bSpent ? TEXT("the server's count of the charge is spent") : TEXT("the server ended it"), !bSpent);
		return;
	}
	if (!bSpent)
	{
		// The gallop here ended before the refusal came: Shift still held must still be let go first.
		const APawn* Hero = GetOwner<APawn>();
		const APlayerController* Player = Hero ? Cast<APlayerController>(Hero->GetController()) : nullptr;
		bGallopWantsRelease = Player && UBSKeyMap::IsKeyDown(Player, EBSKey::Gallop);
	}
}

void UBSMountComponent::EndGallop(const TCHAR* Why, bool bFreshPress)
{
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : GallopBegan;
	LastGallopSeconds = static_cast<float>(Now - GallopBegan);
	LastGallopEnd = Why;
	bGalloping = false;
	// Shift still down: the next gallop wants it let go and pressed again, unless the ending asks none (a spent charge).
	const APawn* Hero = GetOwner<APawn>();
	const APlayerController* Player = Hero ? Cast<APlayerController>(Hero->GetController()) : nullptr;
	bGallopWantsRelease = bFreshPress && Player && UBSKeyMap::IsKeyDown(Player, EBSKey::Gallop);
	if (bLogGallop)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Gallop: off at %.2f s after %.2f s (%s), the charge at %.0f percent"), Now, LastGallopSeconds, Why, GallopCharge * 100.f);
	}
}

void UBSMountComponent::BeginGallopMeasure(float Seconds, const FString& Label)
{
	const AActor* Hero = GetOwner();
	MeasureLeft = FMath::Max(Seconds, 0.1f);
	MeasureSeconds = 0.f;
	MeasureDistance = 0.f;
	MeasureStrides = 0.f;
	MeasureLastPhase = -1.f;
	MeasureLastPlace = Hero ? Hero->GetActorLocation() : FVector::ZeroVector;
	MeasureLabel = Label;
}

void UBSMountComponent::UpdateGallopMeasure(float DeltaTime)
{
	const AActor* Hero = GetOwner();
	if (MeasureLeft <= 0.f || !Hero)
	{
		return;
	}
	const FVector Place = Hero->GetActorLocation();
	MeasureDistance += static_cast<float>(FVector::Dist2D(Place, MeasureLastPlace));
	MeasureLastPlace = Place;
	MeasureSeconds += DeltaTime;
	MeasureLeft -= DeltaTime;
	const IBSActionAnimator* Animator = MountMesh ? Cast<IBSActionAnimator>(MountMesh->GetAnimInstance()) : nullptr;
	FBSAnimGait Stride;
	const FBSAnimGait* Anim = (Animator && Animator->GetGait(Stride) && Stride.bMount) ? &Stride : nullptr;
	if (Anim)
	{
		const float Step = MeasureLastPhase < 0.f ? 0.f : FMath::Frac(Anim->Phase - MeasureLastPhase + 1.f);
		MeasureStrides += Step < 0.5f ? Step : 0.f;
		MeasureLastPhase = Anim->Phase;
	}
	if (MeasureLeft > 0.f)
	{
		return;
	}
	MeasuredSpeed = MeasureSeconds > 0.f ? MeasureDistance / MeasureSeconds : 0.f;
	const float StridesPerSecond = MeasureSeconds > 0.f ? MeasureStrides / MeasureSeconds : 0.f;
	MeasuredPlayRate = Anim ? StridesPerSecond * Anim->GallopClipSeconds : 0.f;
	// At the gallop's full weight the clip's own ground speed times its play rate is the speed over the ground: what is
	// left between the two is how far the hooves slide a second.
	const float Scale = MountMesh ? static_cast<float>(MountMesh->GetComponentScale().Z) : 1.f;
	const float ClipGround = Anim ? Anim->GallopClipSpeed * Scale * MeasuredPlayRate : 0.f;
	UE_LOG(LogBrokenSky, Display, TEXT("BSGallopMeasure %s: %.0f cm/s over %.2f s (%.0f cm), %s, %.2f strides a second, the gallop clip at %.2f times its speed (its own %.0f cm/s x %.2f = %.0f cm/s, the gallop's weight %.2f), %s"),
		*MeasureLabel, MeasuredSpeed, MeasureSeconds, MeasureDistance, IsGalloping() ? TEXT("galloping") : TEXT("not galloping"), StridesPerSecond,
		MeasuredPlayRate, Anim ? Anim->GallopClipSpeed * Scale : 0.f, MeasuredPlayRate, ClipGround, Anim ? Anim->GallopWeight : 0.f, *DescribeGallop());
}

FString UBSMountComponent::DescribeGallop() const
{
	const ACharacter* Hero = IBSHeroPawn::CharacterOf(GetOwner());
	const IBSHeroPawn* HeroBody = Cast<IBSHeroPawn>(GetOwner());
	const EBSGallopState Now = GetGallopState();
	return FString::Printf(TEXT("state=%s charge=%.2f floor=%.2f speed=%.0f top=%.0f scale=%.2f seated=%d last=%.2f s (%s)"),
		Now == EBSGallopState::Galloping ? TEXT("galloping") : Now == EBSGallopState::Ready ? TEXT("ready") : TEXT("recovering"),
		GallopCharge, GetGallopChargeFloor(), Hero ? Hero->GetVelocity().Size2D() : 0.0, HeroBody ? HeroBody->GetTopSpeed() : 0.f, GetGallopSpeedScale(),
		State == EBSMountState::Mounted ? 1 : 0, LastGallopSeconds, LastGallopEnd.IsEmpty() ? TEXT("none yet") : *LastGallopEnd);
}
