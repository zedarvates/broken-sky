#include "BSHeroCharacter.h"
#include "BSCameraBoom.h"
#include "Engine/SkeletalMeshSocket.h"
#include "BrokenSky.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSGameState.h"
#include "BSEmoteComponent.h"
#include "BSGameSettings.h"
#include "Gear/BSGearSettings.h"
#include "BSGlideComponent.h"
#include "BSGroundFitAnimInstance.h"
#include "BSHeroMovementComponent.h"
#include "BSMountComponent.h"
#include "BSNet.h"
#include "BSNetHeroComponent.h"
#include "BSNetUnitComponent.h"
#include "BSNetBagComponent.h"
#include "BSNetQuestComponent.h"
#include "BSSwimComponent.h"
#include "Gear/BSWornComponent.h"
#include "Gear/BSWeaponFit.h"
#include "Gear/BSBackCarry.h"
#include "Algo/Sort.h"
#include "Animation/AnimInstance.h"
#include "Animation/AnimSequenceBase.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NiagaraComponent.h"
#include "NiagaraFunctionLibrary.h"
#include "NiagaraSystem.h"
#include "Materials/MaterialInterface.h"
#include "Scalability.h"
#include "HAL/IConsoleManager.h"
#include "Misc/PackageName.h"
#include "UObject/UObjectIterator.h"
#include "GameFramework/SpringArmComponent.h"
#include "UObject/ConstructorHelpers.h"

static TAutoConsoleVariable<int32> CVarBSOldWayFallGrip(TEXT("bs.OldWay.FallGrip"), 0,
	TEXT("1: a dead hero's right-hand piece is held as the shared fall holds it, whatever his body's row says (FallGrip), as before pig-fall-001. Tests only."), ECVF_Cheat);
static TAutoConsoleVariable<int32> CVarBSOldWayDeathDrop(TEXT("bs.OldWay.DeathDrop"), 0,
	TEXT("1: no piece leaves a dead hero's hand (the shield, the bow, the staff and the left dagger stay held), as before pig-fall-003. Tests only."), ECVF_Cheat);

namespace
{
	/** A carried piece: seen and nothing else. It takes its place from a socket of the body when it gets a mesh. */
	void SetUpGearPiece(UStaticMeshComponent* Piece, USceneComponent* Body)
	{
		Piece->SetupAttachment(Body);
		Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Piece->SetGenerateOverlapEvents(false);
		Piece->SetCanEverAffectNavigation(false);
		Piece->SetVisibility(false);
		// A shield's own light (its overlay, shields-001) is a detail of the hand: not drawn from farther than this.
		Piece->SetOverlayMaterialMaxDrawDistance(3000.f);
	}
}

const FName ABSHeroCharacter::CameraBoomName(TEXT("CameraBoom"));
const FName ABSHeroCharacter::FollowCameraName(TEXT("FollowCamera"));

ABSHeroCharacter::ABSHeroCharacter(const FObjectInitializer& ObjectInitializer)
	// The engine's movement, with the online game's part (the server's check of a move, the body's yaw in the move, the
	// easing of another player's hero): in single player it is the engine's movement and nothing else.
	: Super(ObjectInitializer.SetDefaultSubobjectClass<UBSHeroMovementComponent>(ACharacter::CharacterMovementComponentName))
{
	PrimaryActorTick.bCanEverTick = true;

	GetCapsuleComponent()->InitCapsuleSize(38.f, 92.f);

	// The controller's rotation is the camera's; the body's yaw is set from FacingYaw in Tick.
	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->bOrientRotationToMovement = false;
	Move->MaxWalkSpeed = RunSpeed;
	Move->MaxAcceleration = 2600.f;
	Move->BrakingDecelerationWalking = 2400.f;
	Move->GroundFriction = 8.f;
	Move->JumpZVelocity = 520.f;
	JumpMaxCount = 2;
	Move->AirControl = 0.35f;
	Move->GravityScale = 1.35f;
	Move->SetWalkableFloorAngle(50.f);
	Move->MaxStepHeight = 45.f;

	GetMesh()->SetRelativeLocation(FVector(0.f, 0.f, -92.f));
	GetMesh()->SetRelativeRotation(FRotator(0.f, -90.f, 0.f));
	GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	// The engine's arm, with the play camera's own probe (UBSCameraBoom: a post does not pull the camera, a wall does).
	// Optional: a person (ABSNpcCharacter) has neither; nobody looks through a person's eyes.
	CameraBoom = CreateOptionalDefaultSubobject<UBSCameraBoom>(CameraBoomName);
	if (CameraBoom)
	{
		CameraBoom->SetupAttachment(RootComponent);
		CameraBoom->SetRelativeLocation(FVector(0.f, 0.f, CameraPivotHeight));
		CameraBoom->TargetArmLength = StartCameraDistance;
		CameraBoom->bUsePawnControlRotation = true;
		CameraBoom->bEnableCameraLag = true;
		CameraBoom->CameraLagSpeed = 14.f;
		CameraBoom->ProbeSize = 14.f;
	}
	FollowCamera = CameraBoom ? CreateOptionalDefaultSubobject<UCameraComponent>(FollowCameraName) : nullptr;
	if (FollowCamera)
	{
		FollowCamera->SetupAttachment(CameraBoom, USpringArmComponent::SocketName);
		FollowCamera->bUsePawnControlRotation = false;
		FollowCamera->FieldOfView = 80.f;
	}

	MountComponent = CreateDefaultSubobject<UBSMountComponent>(TEXT("Mount"));
	GlideComponent = CreateDefaultSubobject<UBSGlideComponent>(TEXT("Glide"));
	SwimComponent = CreateDefaultSubobject<UBSSwimComponent>(TEXT("Swim"));
	NetHeroComponent = CreateDefaultSubobject<UBSNetHeroComponent>(TEXT("NetHero"));
	NetUnitComponent = CreateDefaultSubobject<UBSNetUnitComponent>(TEXT("NetUnit"));
	NetBagComponent = CreateDefaultSubobject<UBSNetBagComponent>(TEXT("NetBag"));
	NetQuestComponent = CreateDefaultSubobject<UBSNetQuestComponent>(TEXT("NetQuest"));
	EmoteComponent = CreateDefaultSubobject<UBSEmoteComponent>(TEXT("Emote"));

	GearMainHand = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("GearMainHand"));
	GearOffHand = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("GearOffHand"));
	GearWorn = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("GearWorn"));
	SetUpGearPiece(GearMainHand, GetMesh());
	SetUpGearPiece(GearOffHand, GetMesh());
	SetUpGearPiece(GearWorn, GetMesh());

	// Stand-in body from the engine's basic shapes (100 cm across, 100 cm high).
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cylinder(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));

	StandInBody = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("StandInBody"));
	StandInBody->SetupAttachment(GetMesh());
	StandInBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StandInBody->SetRelativeLocation(FVector(0.f, 0.f, 92.f));
	StandInBody->SetRelativeScale3D(FVector(0.6f, 0.6f, 1.8f));
	if (Cylinder.Succeeded())
	{
		StandInBody->SetStaticMesh(Cylinder.Object);
	}

	// The mesh component faces +Y (yaw -90 to the capsule), so the nose points along the mesh's +Y.
	StandInNose = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("StandInNose"));
	StandInNose->SetupAttachment(GetMesh());
	StandInNose->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StandInNose->SetRelativeLocation(FVector(0.f, 36.f, 154.f));
	StandInNose->SetRelativeScale3D(FVector(0.14f, 0.3f, 0.14f));
	if (Cube.Succeeded())
	{
		StandInNose->SetStaticMesh(Cube.Object);
	}
}

void ABSHeroCharacter::BeginPlay()
{
	Super::BeginPlay();
	FacingYaw = GetActorRotation().Yaw;
	WantedCameraDistance = FMath::Clamp(StartCameraDistance, MinCameraDistance, MaxCameraDistance);
	WantedPivotHeight = CameraPivotHeight;
	if (CameraBoom)
	{
		CameraBoom->TargetArmLength = WantedCameraDistance;
	}
	OwnFieldOfView = FollowCamera ? FollowCamera->FieldOfView : 80.f;
	ApplySettingsMesh();
	if (IsRunningDedicatedServer())
	{
		return;   // nobody looks at him there: no body (ApplySettingsMesh), and nothing worn on it
	}
	// What he wears, seen on his body (the gear lane's, GEAR10): an AI player is dressed by the crowd's rows as it
	// begins play, the player's hero follows his bag (UBSWornComponent).
	UBSWornComponent* Worn = FindComponentByClass<UBSWornComponent>();
	if (!Worn)
	{
		Worn = NewObject<UBSWornComponent>(this, TEXT("Worn"));
		Worn->RegisterComponent();
	}
	GearWornLook = Worn;
	Worn->BodyChanged();
}

void ABSHeroCharacter::SetIdentity(const FBSHeroIdentity& NewIdentity)
{
	const bool bBodyChanges = !bBodyAsked || NewIdentity.RaceId != BodyRaceAsked || NewIdentity.bFemale != bBodyFemaleAsked;
	Identity = NewIdentity;
	if (bBodyChanges && HasActorBegunPlay())
	{
		ApplySettingsMesh(!MountComponent->HasMount());
	}
}

void ABSHeroCharacter::ApplySettingsMesh(bool bPlaceMesh)
{
	const UBSGameSettings* Settings = UBSGameSettings::Get();
	if (IsRunningDedicatedServer())
	{
		// A dedicated server shows nobody: the hero is his capsule there, and no body, animation or gear is loaded
		// (online, stage 1; the wiki page tech-online, step 9).
		return;
	}
	// A player's hero and an AI player wear the body of their race and sex, whatever their class (armour-swap-001):
	// its head leads, and UBSWornComponent draws its other parts and what is worn in their place. One of the zone's
	// people wears the people's body of his race and sex until his own takes its place (ABSNpcCharacter::BeginPlay).
	static const FName NpcTag(TEXT("NPC"));
	const bool bPerson = ActorHasTag(NpcTag);
	bBodyAsked = true;
	BodyRaceAsked = Identity.RaceId;
	bBodyFemaleAsked = Identity.bFemale;
	const FBSHeroBody* Body = bPerson ? Settings->FindPersonBody(Identity.RaceId, Identity.bFemale) : Settings->FindHeroBody(Identity.RaceId, Identity.bFemale);
	if (!Body && !bPerson && Settings->HeroBodies.Num() > 0)
	{
		Body = &Settings->HeroBodies[0];   // a hero with no race yet, or one whose race and sex are not listed
	}
	USkeletalMesh* BodyMesh = Body ? Cast<USkeletalMesh>(Body->Mesh.TryLoad()) : nullptr;
	if (!BodyMesh && Body && !bPerson && Settings->HeroBodies.Num() > 0 && Body != &Settings->HeroBodies[0])
	{
		// A listed body that does not load: the first row's, a body in parts too, rather than the old whole body below.
		UE_LOG(LogBrokenSky, Error, TEXT("Hero: the body %s of %s %s does not load: the first row's instead"), *Body->Mesh.ToString(),
			*Identity.RaceId.ToString(), Identity.bFemale ? TEXT("woman") : TEXT("man"));
		Body = &Settings->HeroBodies[0];
		BodyMesh = Cast<USkeletalMesh>(Body->Mesh.TryLoad());
	}
	StrideScale = BodyMesh ? FMath::Clamp(Body->StrideScale, 0.5f, 2.f) : 1.f;
	BodyGearScale = BodyMesh && !bPerson ? Body->GearScale : 1.f;
	// The piece in his right hand turned in the grip while he is dead (pig-fall-001): Z first, then Y, then X.
	const FVector FallGrip = BodyMesh ? Body->FallGrip : FVector::ZeroVector;
	GearFallGrip = FQuat(FVector::XAxisVector, FMath::DegreesToRadians(FallGrip.X)) * FQuat(FVector::YAxisVector, FMath::DegreesToRadians(FallGrip.Y))
		* FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(FallGrip.Z));
	if (!BodyMesh)
	{
		BodyMesh = Cast<USkeletalMesh>(Settings->HeroMesh.TryLoad());
	}
	if (!BodyMesh)
	{
		return;
	}

	if (GetMesh()->GetSkeletalMeshAsset() != BodyMesh)
	{
		GetMesh()->SetSkeletalMesh(BodyMesh);
	}
	if (bPlaceMesh)
	{
		GetMesh()->SetRelativeLocation(Settings->HeroMeshLocation);
		GetMesh()->SetRelativeRotation(Settings->HeroMeshRotation);
		GetMesh()->SetRelativeScale3D(FVector(Settings->HeroMeshScale));
	}
	if (UClass* AnimClass = Settings->HeroAnimClass.TryLoadClass<UAnimInstance>())
	{
		GetMesh()->SetAnimInstanceClass(AnimClass);
	}

	StandInBody->SetVisibility(false);
	StandInNose->SetVisibility(false);
	// What is worn is found again for this body now, not at the worn component's next look: a body in parts would be
	// a head alone until then.
	if (UBSWornComponent* Worn = GearWornLook.Get())
	{
		Worn->BodyChanged();
	}
}

void ABSHeroCharacter::RefreshBody()
{
	if (HasActorBegunPlay())
	{
		ApplySettingsMesh(!MountComponent->HasMount());
	}
}

void ABSHeroCharacter::SetWeaponsDrawn(bool bDrawn)
{
	if (bWeaponsDrawn == bDrawn)
	{
		return;
	}
	bWeaponsDrawn = bDrawn;
	GearPlaceLeft = -1.f;
	bGearClipKeyed = false;

	// The draw or the stow that suits where the main piece is stowed (A_Hero_DrawHip, _DrawHips, _DrawBack,
	// _DrawBackLeft and their stows); the pieces change socket when the hand is there. Not over an action: a skill
	// that starts the fight shows the weapon by its own swing, and then they change at once, as they always did.
	// Not on a mount: the rider's arms are the riding clips', and there is no draw for the saddle.
	const FBSClassGear* Gear = UBSGameSettings::Get()->FindGear(GearIdInUse);
	UAnimInstance* Instance = GetMesh()->GetAnimInstance();
	IBSActionAnimator* Anim = Cast<IBSActionAnimator>(Instance);
	if (Gear && Anim && GearMainHand->GetStaticMesh() && !Gear->MainHand.StowedSocket.IsNone()
		&& !Gear->MainHand.DrawnSocket.IsNone() && !Instance->IsAnyMontagePlaying() && !MountComponent->HasMount())
	{
		const FName Stowed = Gear->MainHand.StowedSocket;
		const TCHAR* Place = Stowed == FName(TEXT("Gear_HipL")) ? TEXT("Hip")
			: Stowed == FName(TEXT("Gear_HipR")) ? TEXT("Hips")
			: Stowed == FName(TEXT("Gear_BackBow")) ? TEXT("BackLeft") : TEXT("Back");
		const FName Clip(*FString::Printf(TEXT("%s%s"), bDrawn ? TEXT("Draw") : TEXT("Stow"), Place));
		const float Seconds = Anim->PlayAction(Clip);
		if (Seconds > 0.f)
		{
			// hero_clips.json: times.switch_s, which the combat data keeps as the clip's hit moment; half the clip without it.
			// A clip with keys for the piece (the staff over the shoulder) changes socket on the switch itself: the
			// hand closes on the piece then, and the keys take it on; the others start their short carry half before.
			UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
			const float* At = Combat ? Combat->GetData().ClipHitSeconds.Find(Clip) : nullptr;
			// Keys are made for one piece, against its hand's socket and from where it hangs (the staff's, from
			// Gear_BackStaff): another piece that plays the same clip goes the short way.
			const FBSPieceKeys* Keys = PieceKeysOf(Clip);
			bGearClipKeyed = Keys && !Keys->IsEmpty() && !Keys->Socket.IsNone() && !Keys->From.IsNone()
				&& Keys->Socket == Gear->MainHand.DrawnSocket && Keys->From == Gear->MainHand.StowedSocket;
			GearClipTime = 0.f;
			bGearStowFollowed = false;
			GearPlaceLeft = FMath::Max((At ? *At : 0.5f * Seconds) - (bGearClipKeyed ? 0.f : 0.5f * GearCarrySeconds), 0.f);
			GearClip = Clip;
			return;
		}
	}
	PlaceGear(true);
}

void ABSHeroCharacter::SetGearId(FName Id)
{
	GearOverrideId = Id;
	TickGear(0.f);
	if (GearPieces.IsValid())
	{
		ApplyGear();   // between a row and the inventory's pieces the id in use may stay the same
	}
}

const FBSClassGear* ABSHeroCharacter::GearRow() const
{
	return (GearPieces.IsValid() && GearOverrideId.IsNone()) ? GearPieces.Get() : UBSGameSettings::Get()->FindGear(GearIdInUse);
}

void ABSHeroCharacter::SetGearPieces(const FBSClassGear& Pieces)
{
	GearPieces = MakeShared<FBSClassGear>(Pieces);
	ApplyGear();
}

void ABSHeroCharacter::ShowGearList(const TArray<FName>& Ids)
{
	auto At = [&Ids](EBSEquipSlot Slot)
	{
		const int32 Index = static_cast<int32>(Slot);
		return Ids.IsValidIndex(Index) ? Ids[Index] : FName();
	};
	// As his own machine dresses him from his bag (UBSInventoryComponent): empty hands show nothing; a weapon with a look
	// of its own shows its mesh on its kind's sockets; another, the row that holds it in the main hand (his class's first).
	FBSClassGear Arms;
	const FName Main = At(EBSEquipSlot::MainHand);
	if (!Main.IsNone() && !UBSGearSettings::MakePieces(Identity.ClassId, Main, Arms))
	{
		const FBSClassGear* Own = UBSGameSettings::Get()->FindGear(Identity.ClassId);
		const TArray<FBSClassGear>& Rows = UBSGameSettings::Get()->ClassGear;
		for (int32 Index = -1; Index < Rows.Num(); ++Index)
		{
			const FBSClassGear* Row = Index < 0 ? Own : &Rows[Index];
			if (Row && Row->MainHand.ItemId == Main)
			{
				Arms.MainHand = Row->MainHand;
				Arms.Worn = Row->Worn;
				if (Row->OffHand.ItemId == Main)
				{
					Arms.OffHand = Row->OffHand;
				}
				break;
			}
		}
	}
	// The other hand: a shield with a look of its own (the shields, shields-001) on his class's off-hand sockets; else the
	// row that holds that item there; a pair's second dagger came with the main.
	const FName Off = At(EBSEquipSlot::OffHand);
	FBSGearPiece Shield;
	if (!Off.IsNone() && Arms.OffHand.ItemId != Off && UBSGearSettings::MakeOffHand(Identity.ClassId, Off, Shield))
	{
		Arms.OffHand = Shield;
	}
	else if (!Off.IsNone() && Arms.OffHand.ItemId != Off && !(UBSGearSettings::LookOf(Off) && UBSGearSettings::LookOf(Off)->bOffHand))
	{
		// (a shield his class does not carry shows nothing: MakeOffHand refused it)
		for (const FBSClassGear& Row : UBSGameSettings::Get()->ClassGear)
		{
			if (Row.OffHand.ItemId == Off)
			{
				Arms.OffHand = Row.OffHand;
				break;
			}
		}
	}
	else if (Off.IsNone() && Arms.OffHand.ItemId != Main)
	{
		Arms.OffHand = FBSGearPiece();
	}
	Arms.Id = TEXT("shown");
	SetGearPieces(Arms);
	// What he wears on his body, place by place (none takes a place's piece off).
	if (UBSWornComponent* Worn = GearWornLook.Get())
	{
		for (int32 Index = static_cast<int32>(EBSEquipSlot::Hands); Index < static_cast<int32>(EBSEquipSlot::Count); ++Index)
		{
			const EBSEquipSlot Slot = static_cast<EBSEquipSlot>(Index);
			if (Slot != EBSEquipSlot::Trinket && Slot != EBSEquipSlot::Ring && Worn->GetWorn(Slot) != At(Slot))
			{
				Worn->SetWorn(At(Slot), Slot);
			}
		}
	}
}

void ABSHeroCharacter::ClearGearPieces()
{
	GearPieces.Reset();
	ApplyGear();
}

void ABSHeroCharacter::TickGear(float DeltaSeconds)
{
	// A draw or a stow in play: the pieces change socket at its switch time, and are carried there. If the clip is
	// gone before that (a blow was asked for and took its place, a cast was cut, he got on a mount), they change now:
	// the blow does not wait for the draw, and it must not be struck with an empty hand.
	if (GearPlaceLeft >= 0.f)
	{
		GearPlaceLeft -= DeltaSeconds;
		GearClipTime += DeltaSeconds;
		// The draw plays from the spine up; anything else on the whole body's slot means the draw is over (IsActionPlaying).
		const IBSActionAnimator* Anim = Cast<IBSActionAnimator>(GetMesh()->GetAnimInstance());
		const bool bClipPlays = Anim && !MountComponent->HasMount() && Anim->IsActionPlaying(GearClip);
		if (GearPlaceLeft < 0.f || !bClipPlays)
		{
			// On a keyed draw's own switch the hand is on the piece: its carry follows the keys. Cut short, it goes the short way.
			bGearKeysNow = bGearClipKeyed && bClipPlays && bWeaponsDrawn;
			GearPlaceWhy = bClipPlays ? 1 : 2;
			PlaceGear(true);
			bGearKeysNow = false;
			GearPlaceWhy = 0;
		}
		else if (bGearClipKeyed && !bWeaponsDrawn && GearMainHand)
		{
			// A keyed stow: until the hand lets go, the piece in it follows the keys from the hold to how it hangs on the back.
			const FBSPieceKeys* Keys = PieceKeysOf(GearClip);
			if (Keys && GearClipTime >= Keys->First())
			{
				const FTransform Key = Keys->Sample(GearClipTime);
				GearMainHand->SetRelativeLocationAndRotation(Key.GetLocation(), Key.GetRotation());
				bGearStowFollowed = true;
			}
		}
	}
	// How far the stowed pieces are to their run places (the gear lane's fit per body, a twin socket "<socket>Run"):
	// with his speed over the ground, eased, GearRunMost of the way at a full run; never in the saddle.
	const float GroundSpeed = MountComponent->HasMount() ? 0.f : static_cast<float>(GetVelocity().Size2D());
	const float RunWanted = GearRunTo > GearRunFrom ? FMath::Clamp((GroundSpeed - GearRunFrom) / (GearRunTo - GearRunFrom), 0.f, 1.f) : 0.f;
	GearRunShare = GearRunSeconds > 0.f ? FMath::FInterpConstantTo(GearRunShare, RunWanted, DeltaSeconds, 1.f / GearRunSeconds) : RunWanted;
	const float RunApplied = FMath::InterpEaseInOut(0.f, 1.f, GearRunShare, 2.f) * GearRunMost;
	const bool bRunMoved = RunApplied != GearRunApplied;
	GearRunApplied = RunApplied;
	// In the saddle the stowed shield is turned to lie on the seated back (GearRideTilt), eased the same way.
	GearRideShare = GearRunSeconds > 0.f ? FMath::FInterpConstantTo(GearRideShare, MountComponent->HasMount() ? 1.f : 0.f, DeltaSeconds, 1.f / GearRunSeconds)
		: (MountComponent->HasMount() ? 1.f : 0.f);
	const float RideApplied = FMath::InterpEaseInOut(0.f, 1.f, GearRideShare, 2.f);
	const bool bRideMoved = RideApplied != GearRideApplied;
	GearRideApplied = RideApplied;
	// Dead, the piece in his right hand turns in the grip as his body's row says (pig-fall-001), eased in from the fall's
	// start over GearFallSeconds and back the same way as he stands up. Only a body with a turn: on the others nothing moves.
	const UBSCombatComponent* Fallen = GearCombat.Get();
	const bool bFallTurns = Fallen && Fallen->IsDead() && !GearFallGrip.Equals(FQuat::Identity) && CVarBSOldWayFallGrip.GetValueOnGameThread() == 0;
	const float FallWanted = bFallTurns ? 1.f : 0.f;
	GearFallShare = GearFallSeconds > 0.f ? FMath::FInterpConstantTo(GearFallShare, FallWanted, DeltaSeconds, 1.f / GearFallSeconds) : FallWanted;
	if (bFallTurns && GearFallSeconds > 0.f)
	{
		// The time he has been dead is a floor under the share (the judge's reads of pig-fall-001): a body changed while he
		// falls or lies, or his combat found late, takes the turn the fall has reached by now, not one eased in from
		// nothing through the snout. A client's ShowDeath plays the clip from its start and counts from 0 with it.
		GearFallShare = FMath::Max(GearFallShare, FMath::Clamp(Fallen->GetSecondsDead() / GearFallSeconds, 0.f, 1.f));
	}
	const float FallApplied = FMath::InterpEaseInOut(0.f, 1.f, GearFallShare, 2.f);
	const bool bFallMoved = FallApplied != GearFallApplied;
	GearFallApplied = FallApplied;
	// The pieces that leave his hands as he lands dead, and come back as he stands (pig-fall-003).
	TickGearDrop(DeltaSeconds);

	for (int32 Index = GearCarries.Num() - 1; Index >= 0; --Index)
	{
		FGearCarry& Carry = GearCarries[Index];
		if (Carry.MadeFrame == GFrameCounter)
		{
			continue;
		}
		Carry.Left -= DeltaSeconds;
		UStaticMeshComponent* Piece = Carry.Piece.Get();
		const FBSPieceKeys* Keys = Carry.KeysClip.IsNone() ? nullptr : PieceKeysOf(Carry.KeysClip);
		if (Piece && Keys)
		{
			// The clip's own way for it (the staff into the hold): the keys, with this body's difference at the take eased away.
			Carry.ClipTime += DeltaSeconds;
			const float Span = FMath::Max(Keys->Last() - Carry.KeysFrom, KINDA_SMALL_NUMBER);
			const float Eased = FMath::InterpEaseInOut(0.f, 1.f, FMath::Clamp((Carry.ClipTime - Carry.KeysFrom) / Span, 0.f, 1.f), 2.f);
			const FTransform Key = Keys->Sample(Carry.ClipTime);
			const FGearRunFit& HomeFit = GearRunFitOf(Piece);
			if (Carry.Left > 0.f)
			{
				Piece->SetRelativeLocationAndRotation(Key.GetLocation() + Carry.FixLocation * (1.f - Eased),
					FQuat::Slerp(Carry.FixRotation, FQuat::Identity, Eased) * Key.GetRotation());
				SizeGear(Piece, FMath::Lerp(Carry.FromSize, HomeFit.Size, static_cast<double>(Eased)));
			}
			else
			{
				const FTransform Home = GearRunPlace(HomeFit);
				Piece->SetRelativeLocationAndRotation(Home.GetLocation(), Home.GetRotation());
				SizeGear(Piece, HomeFit.Size);
			}
		}
		else if (Piece)
		{
			const float Done = GearCarrySeconds > 0.f ? 1.f - FMath::Clamp(Carry.Left / GearCarrySeconds, 0.f, 1.f) : 1.f;
			const float Eased = FMath::InterpEaseInOut(0.f, 1.f, Done, 2.f);
			// Home is the socket, or its run place while he runs: a piece put away at a run does not jump there after.
			const FGearRunFit& HomeFit = GearRunFitOf(Piece);
			const FTransform Home = GearRunPlace(HomeFit);
			Piece->SetRelativeLocationAndRotation(FMath::Lerp(Carry.FromLocation, Home.GetLocation(), Eased),
				FQuat::Slerp(Carry.FromRotation, Home.GetRotation(), Eased));
			SizeGear(Piece, FMath::Lerp(Carry.FromSize, HomeFit.Size, static_cast<double>(Eased)));
		}
		if (!Piece || Carry.Left <= 0.f)
		{
			GearCarries.RemoveAtSwap(Index);
		}
	}

	// The pieces at rest on their sockets go to their run places and back. Nothing is written at a steady share when
	// both sockets are on one bone (the place does not change), nor for a piece with no run place on this body.
	for (UStaticMeshComponent* Piece : {GearMainHand.Get(), GearOffHand.Get(), GearWorn.Get()})
	{
		if (!Piece || !Piece->GetStaticMesh() || GearCarries.ContainsByPredicate([Piece](const FGearCarry& Carry) { return Carry.Piece.Get() == Piece; }))
		{
			continue;
		}
		const int32 DropSlot = GearSlotOf(Piece);
		if (DropSlot >= 0 && DropSlot < 2 && (GearDrops[DropSlot].bDown || GearDrops[DropSlot].PickLeft >= 0.f))
		{
			continue;   // on the ground, or on its way back from it: TickGearDrop places it
		}
		bool bFresh = false;
		const FGearRunFit& Fit = GearRunFitOf(Piece, &bFresh);
		// The piece in his right hand is looked at while it is turned in the grip (dead), and written once more as the turn ends.
		const bool bFallHolds = Fit.bRightHand && (bFallMoved || GearFallApplied > 0.f);
		if (!bFresh && !bFallHolds && (Fit.Run.IsNone() || (!bRunMoved && !bRideMoved && (Fit.bOneBone || GearRunApplied <= 0.f))))
		{
			continue;
		}
		const FTransform Place = GearRunPlace(Fit);
		// Turned and held still while he lies: written only when it is not there (a piece made or put on its socket again).
		if (bFallHolds && !bFallMoved && !bFresh && !bRunMoved && !bRideMoved && Piece->GetRelativeLocation().Equals(Place.GetLocation(), 0.01)
			&& Piece->GetRelativeTransform().GetRotation().AngularDistance(Place.GetRotation()) < 1.e-3)
		{
			continue;
		}
		Piece->SetRelativeLocationAndRotation(Place.GetLocation(), Place.GetRotation());
		SizeGear(Piece, Fit.Size);
	}

	// The combat component is added to a hero after he begins play, if at all: look for it now and then.
	if (!GearCombat.IsValid())
	{
		GearCombatLookLeft -= DeltaSeconds;
		if (GearCombatLookLeft <= 0.f)
		{
			GearCombatLookLeft = 1.f;
			GearCombat = FindComponentByClass<UBSCombatComponent>();
		}
	}
	const UBSCombatComponent* Combat = GearCombat.Get();

	// Whose gear: the id he was given, else his class, else the class combat plays him as.
	FName Wanted = GearOverrideId;
	if (Wanted.IsNone())
	{
		Wanted = Identity.ClassId;
	}
	if (Wanted.IsNone() && Combat)
	{
		Wanted = Combat->GetClassId();
	}
	if (Wanted != GearIdInUse)
	{
		GearIdInUse = Wanted;
		ApplyGear();
	}

	// In the hands while he fights, casts, or has just used a skill (the global cooldown runs); a dead hero keeps
	// what he held when he fell.
	if (!Combat || Combat->IsDead())
	{
		return;
	}
	const bool bFighting = Combat->IsInCombat() || Combat->IsCasting() || Combat->GetGlobalCooldownLeft() > 0.f;
	if (bFighting)
	{
		SheatheLeft = SheatheDelay;
		if (!bFightDrew)
		{
			bFightDrew = true;
			SetWeaponsDrawn(true);
		}
	}
	else if (bFightDrew)
	{
		SheatheLeft -= DeltaSeconds;
		if (SheatheLeft <= 0.f)
		{
			bFightDrew = false;
			SetWeaponsDrawn(false);
		}
	}
}

bool ABSHeroCharacter::GetGearFallTurn(FQuat& OutNow, FQuat& OutWhole) const
{
	OutWhole = GearFallGrip;
	OutNow = FQuat::Identity;
	// The turn the piece in his right hand really has (the judge's reads of pig-fall-001): its place on the socket now
	// against where it would sit unturned (GearRunPlace puts the turn first, in the piece's own axes, so the rotation is
	// Unturned * Turn). No visible piece on his right hand's socket: false.
	const UStaticMeshComponent* Piece = GearMainHand.Get();
	const FGearRunFit& Fit = GearRunFits[0];
	if (!Piece || !Piece->IsVisible() || !Piece->GetStaticMesh() || !Fit.bRightHand || Piece->GetAttachSocketName() != FName(TEXT("Gear_HandR")))
	{
		return false;
	}
	const FQuat Unturned = GearRunPlace(Fit, false).GetRotation();
	OutNow = Unturned.Inverse() * Piece->GetRelativeTransform().GetRotation();
	OutNow.Normalize();
	return true;
}

FName ABSHeroCharacter::GearSocketNow(int32 Slot) const
{
	const FBSClassGear* Gear = GearRow();
	const FBSGearPiece* Spec = Gear ? (Slot == 0 ? &Gear->MainHand : &Gear->OffHand) : nullptr;
	const UStaticMeshComponent* Piece = Slot == 0 ? GearMainHand.Get() : GearOffHand.Get();
	if (!Spec || !Piece || !Piece->GetStaticMesh())
	{
		return FName();
	}
	return (bWeaponsDrawn && !Spec->DrawnSocket.IsNone()) ? Spec->DrawnSocket : Spec->StowedSocket;
}

void ABSHeroCharacter::TickGearDrop(float DeltaSeconds)
{
	const UBSGearSettings* Settings = UBSGearSettings::Get();
	const UBSCombatComponent* Fallen = GearCombat.Get();
	const bool bDead = Fallen && Fallen->IsDead();
	UStaticMeshComponent* const Pieces[2] = { GearMainHand.Get(), GearOffHand.Get() };
	for (int32 Slot = 0; Slot < 2; ++Slot)
	{
		UStaticMeshComponent* Piece = Pieces[Slot];
		FGearDrop& Drop = GearDrops[Slot];
		if (!Piece)
		{
			Drop = FGearDrop();
			continue;
		}
		if (Drop.bDown)
		{
			// Still dead, and still the piece that left the hand (a mesh put on the slot meanwhile goes to its own socket).
			if (bDead && Piece->GetStaticMesh() && Piece->GetStaticMesh() == Drop.Mesh.Get())
			{
				// From the hand to its rest: it falls, slow from the hand and quick at the ground, and turns to lie flat.
				if (!Drop.bAtRest)
				{
					Drop.Seconds += DeltaSeconds;
					const float Share = Settings->DeathDropSeconds > 0.f ? FMath::Clamp(Drop.Seconds / Settings->DeathDropSeconds, 0.f, 1.f) : 1.f;
					Piece->SetWorldLocationAndRotation(FMath::Lerp(Drop.From.GetLocation(), Drop.Rest.GetLocation(), static_cast<double>(Share * Share)),
						FQuat::Slerp(Drop.From.GetRotation(), Drop.Rest.GetRotation(), FMath::InterpEaseInOut(0.f, 1.f, Share, 2.f)));
					Drop.bAtRest = Share >= 1.f;
				}
				continue;
			}
			// He stands again (or the piece changed): back to the socket it belongs on now. Beside him, it goes from the
			// ground into his hand over DeathPickSeconds; far off (he stood up at the camp), it is there at once.
			const bool bSameMesh = Piece->GetStaticMesh() == Drop.Mesh.Get();
			const FName Socket = GearSocketNow(Slot);
			if (Socket.IsNone())
			{
				Piece->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, Drop.Socket);
				Piece->SetVisibility(false);
				Drop = FGearDrop();
				Drop.bRefused = bDead;   // a piece put on while he still lies is not let go of in this death (the judge's fourth read)
				continue;
			}
			const bool bNear = bSameMesh && Settings->DeathPickSeconds > 0.f
				&& FVector::Dist(Piece->GetComponentLocation(), GetMesh()->GetSocketLocation(Socket)) <= Settings->DeathPickMostCm;
			UE_LOG(LogBrokenSky, Display, TEXT("Gear: %s takes %s up from the ground to %s%s"), *GetName(), *Piece->GetName(), *Socket.ToString(),
				bNear ? *FString::Printf(TEXT(" over %.2f s"), Settings->DeathPickSeconds)
				: bSameMesh ? TEXT(" at once (he stands up elsewhere)") : TEXT(" at once (another piece took its place)"));
			Drop = FGearDrop();
			Drop.bRefused = bDead;   // a piece changed while he lies is not let go of again in this death
			if (bNear)
			{
				Drop.PickFrom = Piece->GetComponentTransform();
				Drop.Mesh = Piece->GetStaticMesh();
				Piece->AttachToComponent(GetMesh(), FAttachmentTransformRules(EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, false), Socket);
				Drop.PickLeft = Settings->DeathPickSeconds;
				continue;
			}
			Piece->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, Socket);
			const FGearRunFit& Fit = GearRunFitOf(Piece);
			const FTransform Home = GearRunPlace(Fit);
			Piece->SetRelativeLocationAndRotation(Home.GetLocation(), Home.GetRotation());
			SizeGear(Piece, Fit.Size);
			continue;
		}
		if (Drop.PickLeft >= 0.f)
		{
			// From the ground into the hand as he gets up: from where it lay in the world to where it sits on its socket now,
			// so that it does not swing with the wrist on the way. Another
			// piece put on the slot meanwhile is home at once.
			Drop.PickLeft -= DeltaSeconds;
			const FGearRunFit& Fit = GearRunFitOf(Piece);
			const FTransform Home = GearRunPlace(Fit);
			const bool bSameMesh = Piece->GetStaticMesh() && Piece->GetStaticMesh() == Drop.Mesh.Get();
			const float Share = (bSameMesh && Settings->DeathPickSeconds > 0.f) ? 1.f - FMath::Clamp(Drop.PickLeft / Settings->DeathPickSeconds, 0.f, 1.f) : 1.f;
			if (Share >= 1.f)
			{
				Piece->SetRelativeLocationAndRotation(Home.GetLocation(), Home.GetRotation());
				SizeGear(Piece, Fit.Size);
				Drop = FGearDrop();
				continue;
			}
			const float Eased = FMath::InterpEaseInOut(0.f, 1.f, Share, 2.f);
			const FTransform There = FTransform(Home.GetRotation(), Home.GetLocation(), Fit.Size) * GetMesh()->GetSocketTransform(Piece->GetAttachSocketName());
			if (FVector::Dist(There.GetLocation(), Drop.PickFrom.GetLocation()) > Settings->DeathPickMostCm)
			{
				// He is far from it now (his new place came after his standing up): home at once, never across the land.
				Piece->SetRelativeLocationAndRotation(Home.GetLocation(), Home.GetRotation());
				SizeGear(Piece, Fit.Size);
				Drop = FGearDrop();
				continue;
			}
			Piece->SetWorldLocationAndRotation(FMath::Lerp(Drop.PickFrom.GetLocation(), There.GetLocation(), static_cast<double>(Eased)),
				FQuat::Slerp(Drop.PickFrom.GetRotation(), There.GetRotation(), Eased));
			Piece->SetWorldScale3D(FMath::Lerp(Drop.PickFrom.GetScale3D(), There.GetScale3D(), static_cast<double>(Eased)));
			continue;
		}
		if (!bDead)
		{
			Drop.bRefused = false;
			Drop.RetryLeft = 0.f;
			Drop.bNoGroundSaid = false;
			continue;
		}
		// In the hand: it leaves it as he lands (or at its row's own time), if its socket has a row; a place refused is
		// not looked for again in this death.
		if (Drop.bRefused || CVarBSOldWayDeathDrop.GetValueOnGameThread() != 0 || !Piece->GetStaticMesh() || !Piece->IsVisible())
		{
			continue;
		}
		const FName Socket = Piece->GetAttachSocketName();
		const FBSDeathDrop* Row = UBSGearSettings::DeathDropOf(Socket);
		const float LetGoAt = Row ? (Row->At > 0.f ? Row->At : Settings->DeathDropAt) : 0.f;
		if (!Row || Fallen->GetSecondsDead() < LetGoAt)
		{
			continue;
		}
		if (Drop.RetryLeft > 0.f)
		{
			Drop.RetryLeft -= DeltaSeconds;
			continue;
		}
		FTransform Rest;
		bool bNoGround = false;
		if (!FindDropRest(Piece, *Row, Rest, &bNoGround))
		{
			if (bNoGround)
			{
				// No ground under its place (yet): the world may still be loading there, so it is looked for again.
				if (!Drop.bNoGroundSaid)
				{
					UE_LOG(LogBrokenSky, Display, TEXT("Gear: %s keeps %s on %s for now: no static ground under where it would lie"), *GetName(), *Piece->GetName(), *Socket.ToString());
					Drop.bNoGroundSaid = true;
				}
				Drop.RetryLeft = 0.5f;
				continue;
			}
			UE_LOG(LogBrokenSky, Warning, TEXT("Gear: %s keeps %s on %s: the ground where it would lie is too uneven"), *GetName(), *Piece->GetName(), *Socket.ToString());
			Drop.bRefused = true;
			continue;
		}
		GearCarries.RemoveAll([Piece](const FGearCarry& Carry) { return Carry.Piece.Get() == Piece; });
		Drop.bDown = true;
		Drop.bAtRest = false;
		// A hero seen late (come into view, or a player joined while he lay) shows it where it is by now: on the ground.
		Drop.Seconds = FMath::Max(0.f, Fallen->GetSecondsDead() - LetGoAt);
		Drop.Socket = Socket;
		Drop.Mesh = Piece->GetStaticMesh();
		Drop.From = Piece->GetComponentTransform();
		Drop.Rest = Rest;
		Piece->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
		if (Settings->DeathDropSeconds <= 0.f || Drop.Seconds >= Settings->DeathDropSeconds)
		{
			Piece->SetWorldLocationAndRotation(Rest.GetLocation(), Rest.GetRotation());
			Drop.bAtRest = true;
		}
		else if (Drop.Seconds > 0.f)
		{
			// Where it is by now on its way down, from this frame on.
			const float Share = Drop.Seconds / Settings->DeathDropSeconds;
			Piece->SetWorldLocationAndRotation(FMath::Lerp(Drop.From.GetLocation(), Rest.GetLocation(), static_cast<double>(Share * Share)),
				FQuat::Slerp(Drop.From.GetRotation(), Rest.GetRotation(), FMath::InterpEaseInOut(0.f, 1.f, Share, 2.f)));
		}
		const FVector Stood = GetActorTransform().InverseTransformPosition(Rest.GetLocation());
		// The world's place and yaw too: online every machine writes this line for every hero, and they must agree.
		UE_LOG(LogBrokenSky, Display, TEXT("Gear: %s (%s) lets go of %s on %s %.2f s into the fall: it comes to rest at (%.0f, %.0f) cm of where he stood, at %.0f %.0f %.0f in the world, yaw %.0f"),
			*GetName(), *Fallen->GetUnitName(), *Piece->GetName(), *Socket.ToString(), Fallen->GetSecondsDead(), Stood.X, Stood.Y,
			Rest.GetLocation().X, Rest.GetLocation().Y, Rest.GetLocation().Z, Rest.Rotator().Yaw);
	}
}

namespace
{
	/** The piece's own box (at scale 1), its axes ordered by size: thinnest, middle, longest. */
	void DropAxes(const FBox& Box, const FVector& Scale, int32& OutThin, int32& OutMiddle, int32& OutLong)
	{
		const FVector Size = Box.GetSize() * Scale.GetAbs();
		int32 Order[3] = { 0, 1, 2 };
		Algo::Sort(Order, [&Size](int32 A, int32 B) { return Size[A] < Size[B] || (Size[A] == Size[B] && A < B); });
		OutThin = Order[0];
		OutMiddle = Order[1];
		OutLong = Order[2];
	}

	/** Points of the piece's face that lies on the ground, in its own axes at scale 1: a grid of 3 by 3 over that face.
	 *  bMaxFace: the face at the box's max on the thin axis. */
	void DropFoot(const FBox& Box, int32 Thin, bool bMaxFace, TArray<FVector>& OutPoints)
	{
		const int32 A = (Thin + 1) % 3, B = (Thin + 2) % 3;
		for (int32 I = 0; I <= 2; ++I)
		{
			for (int32 J = 0; J <= 2; ++J)
			{
				FVector Point;
				Point[Thin] = bMaxFace ? Box.Max[Thin] : Box.Min[Thin];
				Point[A] = FMath::Lerp(Box.Min[A], Box.Max[A], 0.5 * I);
				Point[B] = FMath::Lerp(Box.Min[B], Box.Max[B], 0.5 * J);
				OutPoints.Add(Point);
			}
		}
	}

	/** The static world's ground straight under a point (pawns and the hero himself are not ground). */
	bool DropGround(const UWorld* World, const FVector& At, const FCollisionQueryParams& Params, FVector& OutGround, FVector* OutNormal = nullptr)
	{
		FHitResult Hit;
		// From a metre up: a bridge or a roof over him (2 m or more over his feet) is not taken for the ground.
		if (!World->LineTraceSingleByObjectType(Hit, At + FVector(0.0, 0.0, 100.0), At - FVector(0.0, 0.0, 300.0), FCollisionObjectQueryParams(ECC_WorldStatic), Params))
		{
			return false;
		}
		OutGround = Hit.ImpactPoint;
		if (OutNormal)
		{
			*OutNormal = Hit.ImpactNormal;
		}
		return true;
	}

	/** How far the face of a piece lying there may stand off the ground at its highest point (an uneven place is refused). */
	constexpr double DropMostOffCm = 15.0;
}

bool ABSHeroCharacter::FindDropRest(const UStaticMeshComponent* Piece, const FBSDeathDrop& Row, FTransform& OutRest, bool* bOutNoGround) const
{
	const UStaticMesh* PieceMesh = Piece->GetStaticMesh();
	const UWorld* World = GetWorld();
	if (!PieceMesh || !World)
	{
		return false;
	}
	const FBox Box = PieceMesh->GetBoundingBox();
	const FVector Scale = Piece->GetComponentScale().GetAbs();   // the gear is never mirrored; a negative scale would turn the face
	int32 Thin = 0, Middle = 1, Long = 2;
	DropAxes(Box, Scale, Thin, Middle, Long);
	// Where he stood and the way he faced: the server's, so every machine finds the same place.
	const FRotator Facing(0.0, GetActorRotation().Yaw, 0.0);
	const FVector Feet = GetActorLocation() - FVector(0.0, 0.0, GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
	const FVector Spot = Feet + Facing.RotateVector(FVector(Row.Place.X, Row.Place.Y, 0.0));
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(BSGearDrop), false, this);
	FVector Ground, Normal;
	if (!DropGround(World, Spot, Params, Ground, &Normal))
	{
		if (bOutNoGround)
		{
			*bOutNoGround = true;
		}
		return false;
	}
	// The ground there must be his own ground: within a walkable slope of his feet, not a floor a storey under a ledge.
	const double Step = 30.0 + 0.6 * FVector::Dist2D(Spot, Feet);
	if (FMath::Abs(Ground.Z - Feet.Z) > Step)
	{
		return false;
	}
	const FVector Up = Normal.Z > 0.5 ? Normal : FVector::UpVector;
	// Its thinnest side up (or down: bFlip), its longest along the row's way over the slope.
	const FVector Way = Facing.RotateVector(FRotator(0.0, Row.Yaw, 0.0).Vector());
	FVector Axes[3];
	Axes[Thin] = Row.bFlip ? -Up : Up;
	Axes[Long] = (Way - Up * FVector::DotProduct(Way, Up)).GetSafeNormal();
	Axes[Middle] = FVector::CrossProduct(Axes[(Middle + 1) % 3], Axes[(Middle + 2) % 3]);
	const FQuat Turn(FMatrix(Axes[0], Axes[1], Axes[2], FVector::ZeroVector));
	// The middle of the face it lies on, on the ground at the spot; then up as far as the ground under any point of that
	// face reaches (a bump, the slope's curve), so that no part of it is in the ground. Refused where the ground under a
	// point is missing (an edge) or the face would stand more than DropMostOffCm off it somewhere.
	FVector FaceMiddle = Box.GetCenter();
	FaceMiddle[Thin] = Row.bFlip ? Box.Max[Thin] : Box.Min[Thin];
	FVector Origin = Ground - Turn.RotateVector(FaceMiddle * Scale);
	TArray<FVector> Foot;
	DropFoot(Box, Thin, Row.bFlip, Foot);
	double Lift = 0.0, Least = TNumericLimits<double>::Max();
	for (const FVector& Point : Foot)
	{
		const FVector At = Origin + Turn.RotateVector(Point * Scale);
		FVector Under;
		if (!DropGround(World, At, Params, Under))
		{
			if (bOutNoGround)
			{
				*bOutNoGround = true;
			}
			return false;
		}
		Lift = FMath::Max(Lift, Under.Z - At.Z);
		Least = FMath::Min(Least, Under.Z - At.Z);
	}
	constexpr double Over = 0.5;   // a little over the ground at its lowest point
	if (Lift + Over - Least > DropMostOffCm)
	{
		return false;
	}
	Origin.Z += Lift + Over;
	OutRest = FTransform(Turn, Origin, Piece->GetComponentScale());
	return true;
}

bool ABSHeroCharacter::ExpectGearDrop(const FString& Value, FString& OutIs) const
{
	USkeletalMeshComponent* Body = GetMesh();
	const UWorld* World = GetWorld();
	if (!Body || !World)
	{
		OutIs = TEXT("no body");
		return false;
	}
	if (!Body->WasRecentlyRendered(0.5f))
	{
		Body->RefreshBoneTransforms();
	}
	// His body's span seen from where he stood, as he faced: where a piece may lie clear of him.
	const FTransform Stood(FRotator(0.0, GetActorRotation().Yaw, 0.0), GetActorLocation() - FVector(0.0, 0.0, GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
	FBox2D Span(ForceInit);
	TArray<FVector> Joints;
	TArray<FName> JointNames;
	for (int32 Bone = 1; Bone < Body->GetNumBones(); ++Bone)
	{
		if (Body->GetBoneName(Bone).ToString().Contains(TEXT("Cloak")))
		{
			continue;
		}
		Joints.Add(Body->GetBoneTransform(Bone).GetLocation());
		JointNames.Add(Body->GetBoneName(Bone));
		const FVector Local = Stood.InverseTransformPosition(Joints.Last());
		Span += FVector2D(Local.X, Local.Y);
	}
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(BSGearDropExpect), false, this);
	// Each piece of his hands is counted once: lying (off his hands), on its way back (picking), on the socket it belongs
	// on now (held), or wrong (hidden, or on another socket).
	int32 Lying = 0, Picking = 0, Held = 0, Wrong = 0, Faults = 0;
	FString Each;
	const UStaticMeshComponent* const Pieces[2] = { GearMainHand.Get(), GearOffHand.Get() };
	for (int32 Slot = 0; Slot < 2; ++Slot)
	{
		const UStaticMeshComponent* Piece = Pieces[Slot];
		if (!Piece || !Piece->GetStaticMesh())
		{
			continue;
		}
		const FGearDrop& Drop = GearDrops[Slot];
		if (!Drop.bDown)
		{
			// On a socket of its row: where it belongs now, or the other while a draw or a put-away changes it.
			const FName Socket = GearSocketNow(Slot);
			const FBSClassGear* Gear = GearRow();
			const FBSGearPiece* Spec = Gear ? (Slot == 0 ? &Gear->MainHand : &Gear->OffHand) : nullptr;
			const FName On = Piece->GetAttachSocketName();
			const bool bOnIt = Piece->IsVisible() && Piece->GetAttachParent() == Body && !Socket.IsNone()
				&& (On == Socket || (Spec && !On.IsNone() && (On == Spec->DrawnSocket || On == Spec->StowedSocket)));
			if (bOnIt && Drop.PickLeft >= 0.f)
			{
				++Picking;
			}
			else if (bOnIt)
			{
				++Held;
			}
			else if (!Socket.IsNone())
			{
				++Wrong;
				Each += FString::Printf(TEXT("; WRONG %s on %s (%s), it belongs on %s"), *GetNameSafe(Piece->GetStaticMesh()),
					*Piece->GetAttachSocketName().ToString(), Piece->IsVisible() ? TEXT("shown") : TEXT("hidden"), *Socket.ToString());
			}
			continue;
		}
		++Lying;
		// Its face on the ground: each point's height over the static ground under it (none in it, none floating).
		const FBox Box = Piece->GetStaticMesh()->GetBoundingBox();
		const FTransform Now = Piece->GetComponentTransform();
		int32 Thin = 0, Middle = 1, Long = 2;
		DropAxes(Box, Now.GetScale3D(), Thin, Middle, Long);
		FVector MinFace = Box.GetCenter(), MaxFace = Box.GetCenter();
		MinFace[Thin] = Box.Min[Thin];
		MaxFace[Thin] = Box.Max[Thin];
		TArray<FVector> Foot;
		DropFoot(Box, Thin, Now.TransformPosition(MaxFace).Z < Now.TransformPosition(MinFace).Z, Foot);   // the lower face
		double Least = TNumericLimits<double>::Max(), Most = -TNumericLimits<double>::Max();
		int32 NoGround = 0;
		for (const FVector& Point : Foot)
		{
			const FVector At = Now.TransformPosition(Point);
			FVector Under;
			if (!DropGround(World, At, Params, Under))
			{
				++NoGround;
				continue;
			}
			Least = FMath::Min(Least, At.Z - Under.Z);
			Most = FMath::Max(Most, At.Z - Under.Z);
		}
		// Clear of him: the nearest of his joints to the piece's box.
		double Nearest = TNumericLimits<double>::Max();
		int32 NearestIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Joints.Num(); ++Index)
		{
			const FVector Local = Now.InverseTransformPosition(Joints[Index]);
			const FVector OnBox(FMath::Clamp(Local.X, Box.Min.X, Box.Max.X), FMath::Clamp(Local.Y, Box.Min.Y, Box.Max.Y), FMath::Clamp(Local.Z, Box.Min.Z, Box.Max.Z));
			const double Far = FVector::Dist(Now.TransformPosition(OnBox), Joints[Index]);
			if (Far < Nearest)
			{
				Nearest = Far;
				NearestIndex = Index;
			}
		}
		const bool bGood = Drop.bAtRest && NoGround == 0 && NearestIndex != INDEX_NONE && Least >= -1.0 && Least <= 2.0 && Most <= DropMostOffCm && Nearest >= 8.0;
		Faults += bGood ? 0 : 1;
		const FVector Middle2D = Stood.InverseTransformPosition(Now.TransformPosition(Box.GetCenter()));
		const FVector NearAt = NearestIndex != INDEX_NONE ? Stood.InverseTransformPosition(Joints[NearestIndex]) : FVector::ZeroVector;
		Each += FString::Printf(TEXT("; %s%s lies %.1f to %.1f cm over the ground%s, %.0f cm from his nearest joint (%s at %.0f, %.0f), its middle at (%.0f, %.0f)%s"),
			bGood ? TEXT("") : TEXT("FAULT "), *GetNameSafe(Piece->GetStaticMesh()), Least, Most,
			NoGround ? *FString::Printf(TEXT(" (no ground under %d of its 9 points)"), NoGround) : TEXT(""),
			Nearest, NearestIndex != INDEX_NONE ? *JointNames[NearestIndex].ToString() : TEXT("none"), NearAt.X, NearAt.Y, Middle2D.X, Middle2D.Y,
			Drop.bAtRest ? TEXT("") : TEXT(" (still falling)"));
	}
	OutIs = FString::Printf(TEXT("%d lying, %d on the way back, %d on their sockets, %d wrong; his body from x %.0f to %.0f and y %.0f to %.0f cm of where he stood%s"),
		Lying, Picking, Held, Wrong, Span.Min.X, Span.Max.X, Span.Min.Y, Span.Max.Y, *Each);
	if (Value.Equals(TEXT("held"), ESearchCase::IgnoreCase))
	{
		return Lying == 0 && Picking == 0 && Wrong == 0;
	}
	FString Word, Count;
	if (Value.Split(TEXT(" "), &Word, &Count) && Count.IsNumeric())
	{
		const int32 Wanted = FCString::Atoi(*Count);
		if (Word.Equals(TEXT("lying"), ESearchCase::IgnoreCase))
		{
			return Lying == Wanted && Faults == 0 && Picking == 0 && Wrong == 0;
		}
		if (Word.Equals(TEXT("picking"), ESearchCase::IgnoreCase))
		{
			return Picking == Wanted && Lying == 0 && Wrong == 0;
		}
	}
	OutIs = TEXT("ask it as held, lying <n> or picking <n>; ") + OutIs;
	return false;
}

int32 ABSHeroCharacter::GearSlotOf(const UStaticMeshComponent* Piece) const
{
	return Piece == GearMainHand ? 0 : Piece == GearOffHand ? 1 : Piece == GearWorn ? 2 : INDEX_NONE;
}

const ABSHeroCharacter::FGearRunFit& ABSHeroCharacter::GearRunFitOf(UStaticMeshComponent* Piece, bool* bOutFresh)
{
	USkeletalMeshComponent* Body = GetMesh();
	const UObject* BodyMesh = Body->GetSkeletalMeshAsset();
	const FName Stow = Piece->GetAttachSocketName();
	// One entry per slot (the reviewer's read of GEAR9): a slot's component made again takes its slot's entry.
	const int32 Slot = GearSlotOf(Piece);
	static FGearRunFit None;
	if (Slot == INDEX_NONE)
	{
		None = FGearRunFit();
		return None;
	}
	FGearRunFit* Fit = &GearRunFits[Slot];
	// A worn cloak that shows on this body: the stowed piece goes over it, where the body has "<stow>Cloak" (GEAR10).
	if (!GearWornLook.IsValid())
	{
		GearWornLook = FindComponentByClass<UBSWornComponent>();   // taken off and put on again (BSWornRemove)
	}
	const UBSWornComponent* Worn = GearWornLook.Get();
	const bool bCloak = Worn && Worn->HasPiece(EBSEquipSlot::Back);
	// The jacket worn on one of the modular bodies (armour-001): the piece sits on the body's socket for it, "<stow><Fit>".
	const FName Jacket = Worn ? Worn->ChestFit() : NAME_None;
	const UObject* PieceMesh = Piece->GetStaticMesh();
	// The weapon's own shift off its stowed socket (weapons-001): only there, not in the hand. A class's +ClassGear= row
	// names the item and carries no shift (the New Hero stage, a hero with no bag): the item's look gives it. Part of the
	// key, so a piece made again with the same mesh and another shift is placed again.
	FVector Own = FVector::ZeroVector;
	FVector Ride = FVector::ZeroVector;
	FVector Size = FVector::OneVector;
	float HipTurn = 0.f;
	float Roll = 0.f;
	if (const FBSClassGear* Gear = Stow.IsNone() ? nullptr : GearRow())
	{
		const FBSGearPiece& Spec = Slot == 0 ? Gear->MainHand : Slot == 1 ? Gear->OffHand : Gear->Worn;
		const FBSWeaponLook* Item = UBSGearSettings::LookOf(Spec.ItemId);
		Size = UBSGearSettings::BodyPieceScale(Spec.StowedSocket, BodyGearScale);
		const bool bStowed = Stow == Spec.StowedSocket;
		if (bStowed)
		{
			Own = Spec.StowedOffset.IsZero() && Item ? Item->StowedOffset : Spec.StowedOffset;
			if (BodyMesh)
			{
				Own += BSWeaponFit::BowOffset(BodyMesh->GetFName(), Stow);
			}
		}
		// The paired daggers are about the same length, but some are already broad.
		// Widen the narrow ones most, preserving the grip pivot in either hand and at both hips.
		static const FName Daggers(TEXT("cl_skirmisher"));
		if (Slot < 2 && Item && Item->Sockets == Daggers && Piece->GetStaticMesh())
		{
			const FVector Extent = Piece->GetStaticMesh()->GetBounds().BoxExtent;
			const double Width = FMath::Clamp(11.5 / FMath::Max(Extent.X, 1.0), 1.30, 1.85);
			Size *= FVector(Width, 1.50, 1.27);
			HipTurn = BSWeaponFit::DaggerTurn(Slot == 0, bStowed);
			if (bStowed)
			{
				// Both hip sockets point local +Y to the hero's right.
				const float Side = Stow == FName(TEXT("Gear_HipR")) ? 1.f : -1.f;
				Own.Y += Side * (3.5 + .45 * Extent.Y);
			}
		}
		if (bStowed)
		{
			// The saddle's shift is the item's own, whoever made the piece (the bag's pieces carry their shift already).
			Ride = Item ? Item->StowedRideOffset : FVector::ZeroVector;
			// Smaller put away (armour-swap-001: the tallest shield clear of the raised heel); in the hand its own size.
			Size *= (Item && Item->StowedScale > 0.f) ? Item->StowedScale : 1.f;
		}
		else if (Stow == Spec.DrawnSocket)
		{
			// A tall shield stands upright in the hand (shields-001): the forearm socket lays the forearm straight across
			// the shield, which tipped a kite or the eagle half over; turned about its face, the arm crosses its back aslant.
			Roll = Item && Item->bOffHand ? Item->DrawnRoll : 0.f;
		}
	}
	// The hero's main-hand weapon, for another piece, while it is put away on the back: the archer's quiver lies on the
	// cloak over the bow there (armour-light-002, C2); with the bow in hand it lies on the cloak alone.
	const bool bBowOnBack = Slot != 0 && GearMainHand && GearMainHand->GetAttachSocketName() == FName(TEXT("Gear_BackBow"));
	const UObject* With = bBowOnBack ? GearMainHand->GetStaticMesh() : nullptr;
	const int32 CarryStamp = FBSBackCarry::Stamp();
	if (Fit->bKnown && Fit->Piece.Get() == Piece && Fit->Stow == Stow && Fit->Body.Get() == BodyMesh && Fit->bCloak == bCloak
		&& Fit->Jacket == Jacket && Fit->Mesh.Get() == PieceMesh && Fit->Own.Equals(Own) && Fit->Ride.Equals(Ride) && Fit->Roll == Roll && Fit->BaseSize == Size
		&& Fit->HipTurn == HipTurn && Fit->With.Get() == With && Fit->CarryStamp == CarryStamp)
	{
		return *Fit;
	}
	if (bOutFresh)
	{
		*bOutFresh = true;
	}
	Fit->Piece = Piece;
	Fit->bKnown = true;
	Fit->Stow = Stow;
	Fit->Body = const_cast<UObject*>(BodyMesh);
	Fit->Run = NAME_None;
	Fit->bOneBone = false;
	Fit->bCloak = bCloak;
	Fit->Jacket = Jacket;
	Fit->bOver = false;
	Fit->Over = FTransform::Identity;
	Fit->Mesh = const_cast<UObject*>(PieceMesh);
	Fit->Own = Own;
	Fit->Ride = Ride;
	Fit->BaseSize = Size;
	Fit->Size = Size;
	Fit->bMeasured = false;
	Fit->HipTurn = HipTurn;
	Fit->Roll = Roll;
	Fit->bRightHand = Slot == 0 && Stow == FName(TEXT("Gear_HandR"));
	Fit->With = const_cast<UObject*>(With);
	Fit->CarryStamp = CarryStamp;
	// These fits include the full mesh at this body's scale, its jacket and the cloak.
	// They replace the item's old offsets, including the hip roll and the run socket.
	if (BodyMesh && PieceMesh)
	{
		if (const BSWeaponFit::FPlacement* Row = BSWeaponFit::Find(BodyMesh->GetFName(), Jacket, bCloak, Stow, PieceMesh->GetFName()))
		{
			Fit->bMeasured = true;
			Fit->bOneBone = true;
			Fit->Over = Row->Place;
			Fit->Size *= Row->Scale;
			Fit->There = FTransform(Row->RunDelta);
			// Keep the saddle adjustment on shields. A changing clearance uses the same bone.
			if (!Row->RunDelta.IsNearlyZero() || Stow == FName(TEXT("Gear_BackShield")))
			{
				Fit->Run = Stow;
			}
			return *Fit;
		}
	}
	// Over a worn cloak on one of the modular bodies the stowed piece lies on the cloth: turned about its own origin and moved
	// out as back_carry.json gives it for this body, jacket, socket and weapon, else not at all (armour-light-002, C2).
	Fit->Carry = bCloak ? FBSBackCarry::Of(BodyMesh, Jacket, Stow, PieceMesh, With) : FTransform::Identity;
	const FName Run = Stow.IsNone() ? NAME_None : FName(*(Stow.ToString() + TEXT("Run")));
	const USkeletalMeshSocket* RunSocket = Run.IsNone() ? nullptr : Body->GetSocketByName(Run);
	const USkeletalMeshSocket* StowSocket = Stow.IsNone() ? nullptr : Body->GetSocketByName(Stow);
	if (RunSocket && !StowSocket)
	{
		// A twin without its stow socket would start the blend at the body's origin: the piece stays as it is.
		UE_LOG(LogBrokenSky, Warning, TEXT("BSGear: %s has %s and no %s: the piece is not moved in a run"), *GetNameSafe(BodyMesh), *Run.ToString(), *Stow.ToString());
	}
	else if (RunSocket)
	{
		Fit->Run = Run;
		Fit->bOneBone = RunSocket->BoneName == StowSocket->BoneName;
		Fit->There = RunSocket->GetSocketLocalTransform().GetRelativeTransform(StowSocket->GetSocketLocalTransform());
	}
	const FName Cloak = (bCloak && StowSocket) ? FName(*(Stow.ToString() + TEXT("Cloak"))) : FName();
	if (const USkeletalMeshSocket* CloakSocket = Cloak.IsNone() ? nullptr : Body->GetSocketByName(Cloak))
	{
		// (Both on one bone, as the fits are written: the sockets' own; else the place now, which a run seldom bends.)
		Fit->bOver = true;
		Fit->Over = CloakSocket->BoneName == StowSocket->BoneName
			? CloakSocket->GetSocketLocalTransform().GetRelativeTransform(StowSocket->GetSocketLocalTransform())
			: Body->GetSocketTransform(Cloak, RTS_Component).GetRelativeTransform(Body->GetSocketTransform(Stow, RTS_Component));
	}
	// No cloak's place: the jacket's own, where this body has one (the body's stow socket is its bare back's).
	const FName JacketStow = (!Fit->bOver && StowSocket && !Jacket.IsNone()) ? FName(*(Stow.ToString() + Jacket.ToString())) : FName();
	if (const USkeletalMeshSocket* JacketSocket = JacketStow.IsNone() ? nullptr : Body->GetSocketByName(JacketStow))
	{
		Fit->bOver = true;
		Fit->Over = JacketSocket->BoneName == StowSocket->BoneName
			? JacketSocket->GetSocketLocalTransform().GetRelativeTransform(StowSocket->GetSocketLocalTransform())
			: Body->GetSocketTransform(JacketStow, RTS_Component).GetRelativeTransform(Body->GetSocketTransform(Stow, RTS_Component));
	}
	return *Fit;
}

void ABSHeroCharacter::SizeGear(UStaticMeshComponent* Piece, const FVector& Size)
{
	if (Piece && !Piece->GetRelativeScale3D().Equals(Size, 1.e-4))
	{
		Piece->SetRelativeScale3D(Size);
	}
}

FTransform ABSHeroCharacter::GearRunPlace(const FGearRunFit& Fit, bool bFallTurn) const
{
	FTransform Place = FTransform::Identity;   // the socket itself: a stowed piece is snapped to it (PlaceGear), its fit is the socket
	if (!Fit.Run.IsNone() && GearRunApplied > 0.f)
	{
		const FTransform There = Fit.bOneBone ? Fit.There
			: GetMesh()->GetSocketTransform(Fit.Run, RTS_Component).GetRelativeTransform(GetMesh()->GetSocketTransform(Fit.Stow, RTS_Component));
		Place = FTransform(FQuat::Slerp(FQuat::Identity, There.GetRotation(), GearRunApplied), FMath::Lerp(FVector::ZeroVector, There.GetLocation(), GearRunApplied));
	}
	// Over a worn cloak: the place over it, carried with the run place (in the frame of that place).
	if (Fit.bOver || Fit.bMeasured)
	{
		Place = Fit.Over * Place;
	}
	// In the saddle: turned about the piece's own Y axis (the line across his back) through its own origin, where Place
	// puts it; Place's shift off the socket stays as it is (polish-001: the angle was fitted with this pivot).
	if (!Fit.Run.IsNone() && GearRideApplied > 0.f && GearRideTilt != 0.f)
	{
		Place = FTransform(FQuat(FVector::YAxisVector, FMath::DegreesToRadians(GearRideTilt * GearRideApplied))) * Place;
	}
	if (Fit.bMeasured)
	{
		return GearRideApplied > 0.f ? FTransform(Fit.Ride * GearRideApplied) * Place : Place;
	}
	// The weapon's own shift, in the axes of the place it has now (weapons-001: the weapons keep out of the hair); a
	// shield's own turn about its face in the hand, about its grip (shields-001).
	if (Fit.Roll != 0.f)
	{
		Place = FTransform(FQuat(FVector::XAxisVector, FMath::DegreesToRadians(Fit.Roll))) * Place;
	}
	// Dead, the piece in his right hand turns in the grip as his body's row says, about the grip (pig-fall-001: the blade
	// off the War Pigs' snouts, which the shared fall put it through).
	if (bFallTurn && Fit.bRightHand && GearFallApplied > 0.f)
	{
		Place = FTransform(FQuat::Slerp(FQuat::Identity, GearFallGrip, GearFallApplied)) * Place;
	}
	// In the saddle a piece may sit elsewhere on the back too (polish-002: the Eaglewall's foot cleared off the cantle).
	const FVector Own = Fit.Own + Fit.Ride * GearRideApplied;
	// Over a worn cloak on one of the modular bodies: on the cloth (Fit.Carry, armour-light-002 C2), in the piece's own axes.
	const FTransform Seated = Fit.Carry * (Own.IsNearlyZero() ? Place : FTransform(Own) * Place);
	return Fit.HipTurn == 0.f ? Seated : FTransform(FQuat(FVector::ZAxisVector, FMath::DegreesToRadians(Fit.HipTurn))) * Seated;
}

void ABSHeroCharacter::ApplyGear()
{
	// A dedicated server shows nobody: his body is not loaded there (ApplySettingsMesh), so no piece is loaded or put
	// on it either. A piece on a socket of a body with no mesh made the engine write a warning at every move of the
	// hero ("GetSocketInfoByName: No SkeletalMesh"): hundreds in one test, and far more with a full realm.
	const FBSClassGear* Gear = IsRunningDedicatedServer() ? nullptr : GearRow();
	// The meshes are loaded before play begins (BSGameSettings::LoadBodiesAndMounts), so this finds them in memory.
	GearMainHand->SetStaticMesh(Gear ? Cast<UStaticMesh>(Gear->MainHand.Mesh.TryLoad()) : nullptr);
	GearOffHand->SetStaticMesh(Gear ? Cast<UStaticMesh>(Gear->OffHand.Mesh.TryLoad()) : nullptr);
	GearWorn->SetStaticMesh(Gear ? Cast<UStaticMesh>(Gear->Worn.Mesh.TryLoad()) : nullptr);
	PlaceGear();
	RefreshGearEffects();
}

// bs.WeaponEffects set from the console, not through BSWeaponFx: every hero's gear effects and overlays follow at once,
// not at his next draw (the judge's read, 5 Dec). The sink runs on the game thread after console variables change.
static void RefreshGearEffectsOnSwitch()
{
	static bool bWasOn = true;
	const bool bOn = UBSGearSettings::WeaponEffectsOn();
	if (bOn == bWasOn)
	{
		return;
	}
	bWasOn = bOn;
	for (TObjectIterator<ABSHeroCharacter> It; It; ++It)
	{
		const UWorld* World = IsValid(*It) && !It->IsTemplate() ? It->GetWorld() : nullptr;
		if (World && World->IsGameWorld())
		{
			It->RefreshGearEffects();
		}
	}
}
static FAutoConsoleVariableSink GGearEffectsSwitchSink(FConsoleCommandDelegate::CreateStatic(&RefreshGearEffectsOnSwitch));

int32 ABSHeroCharacter::RefreshGearEffects()
{
	const FBSClassGear* Gear = GearRow();
	SetGearEffect(GearMainEffect, GearMainHand, Gear ? Gear->MainHand.ItemId : FName());
	SetGearEffect(GearOffEffect, GearOffHand, Gear ? Gear->OffHand.ItemId : FName());
	SetGearOverlay(GearMainHand, Gear ? Gear->MainHand.ItemId : FName());
	SetGearOverlay(GearOffHand, Gear ? Gear->OffHand.ItemId : FName());
	GearOverlayQuality = Scalability::GetQualityLevels().EffectsQuality;
	ShowGearEffects();
	return (GearMainEffect ? 1 : 0) + (GearOffEffect ? 1 : 0) + (GearMainHand && GearMainHand->GetOverlayMaterial() ? 1 : 0)
		+ (GearOffHand && GearOffHand->GetOverlayMaterial() ? 1 : 0);
}

void ABSHeroCharacter::SetGearOverlay(UStaticMeshComponent* Piece, FName ItemId)
{
	// A dedicated server draws nothing. The overlay is the piece's mesh drawn again with the look's material, so it
	// follows the piece wherever it is (the hand, the back, every clip) and costs one more draw of a few thousand
	// triangles; it is not drawn beyond OverlayMaterialMaxDrawDistance.
	UMaterialInterface* Overlay = (Piece && Piece->GetStaticMesh() && !IsRunningDedicatedServer() && GetNetMode() != NM_DedicatedServer)
		? UBSGearSettings::OverlayOf(UBSGearSettings::LookOf(ItemId)) : nullptr;
	if (Piece && Piece->GetOverlayMaterial() != Overlay)
	{
		Piece->SetOverlayMaterial(Overlay);
	}
}

void ABSHeroCharacter::SetGearEffect(TObjectPtr<UNiagaraComponent>& Effect, UStaticMeshComponent* Piece, FName ItemId)
{
	// A dedicated server draws nothing; the effects can be switched off for everyone (the cost measurement).
	const FBSWeaponLook* Look = UBSGearSettings::LookOf(ItemId);
	UNiagaraSystem* System = (Look && !Look->Effect.IsNull() && Piece && Piece->GetStaticMesh() && !IsRunningDedicatedServer()
		&& GetNetMode() != NM_DedicatedServer && UBSGearSettings::WeaponEffectsOn()) ? Cast<UNiagaraSystem>(Look->Effect.TryLoad()) : nullptr;
	if (Effect && (!System || Effect->GetAsset() != System || Effect->GetAttachParent() != Piece))
	{
		Effect->ComponentTags.Remove(UBSGearSettings::ActiveWeaponLoop);
		Effect->DestroyComponent();
		Effect = nullptr;
	}
	if (!System)
	{
		return;
	}
	if (!Effect)
	{
		// Fixed to the piece itself (its origin is the grip, its length +Z), so it follows the socket, the draw and every
		// clip. Not culled at spawn: a held effect lives as long as the weapon is held, and its effect type culls it.
		Effect = UNiagaraFunctionLibrary::SpawnSystemAttached(System, Piece, NAME_None, FVector::ZeroVector, FRotator::ZeroRotator,
			EAttachLocation::SnapToTarget, false, true, ENCPoolMethod::None, false);
		if (!Effect)
		{
			return;
		}
	}
	Effect->ComponentTags.AddUnique(UBSGearSettings::ActiveWeaponLoop);
	// SnapToTarget keeps the previous world size. A newly attached effect must
	// follow this item's local dimensions, even after a same-socket equipment swap.
	Effect->SetRelativeScale3D(FVector::OneVector);
	for (const TPair<FName, float>& Pair : Look->EffectFloats)
	{
		Effect->SetVariableFloat(FName(*(TEXT("User.") + Pair.Key.ToString())), Pair.Value);
	}
	for (const TPair<FName, FLinearColor>& Pair : Look->EffectColors)
	{
		Effect->SetVariableLinearColor(FName(*(TEXT("User.") + Pair.Key.ToString())), Pair.Value);
	}
}

void ABSHeroCharacter::ShowGearEffects()
{
	// Drawn: the whole effect; put away on the back or the hip: quieter; a piece not shown: none.
	static const FName UserAlpha(TEXT("User.Alpha"));
	const float Stowed = UBSGearSettings::Get()->StowedEffectAlpha;
	if (GearOverlayQuality != Scalability::GetQualityLevels().EffectsQuality)
	{
		// The graphics settings changed the effects' quality: the overlays for it (the lighter one below High).
		const FBSClassGear* Gear = GearRow();
		SetGearOverlay(GearMainHand, Gear ? Gear->MainHand.ItemId : FName());
		SetGearOverlay(GearOffHand, Gear ? Gear->OffHand.ItemId : FName());
		GearOverlayQuality = Scalability::GetQualityLevels().EffectsQuality;
	}
	for (UStaticMeshComponent* Piece : { GearMainHand.Get(), GearOffHand.Get() })
	{
		// The overlay reads how quiet it is from the piece's custom primitive data: none in the hand, put away the
		// weapons' share (a shield's light is quieter on his back, as a weapon's effect is).
		const float Quiet = bWeaponsDrawn ? 0.f : 1.f - Stowed;
		if (Piece && Piece->GetOverlayMaterial()
			&& !FMath::IsNearlyEqual(Piece->GetCustomPrimitiveData().Data.IsValidIndex(UBSGearSettings::OverlayQuietIndex)
				? Piece->GetCustomPrimitiveData().Data[UBSGearSettings::OverlayQuietIndex] : 0.f, Quiet))
		{
			Piece->SetCustomPrimitiveDataFloat(UBSGearSettings::OverlayQuietIndex, Quiet);
		}
	}
	for (const TPair<UNiagaraComponent*, const UStaticMeshComponent*>& Pair : {
		TPair<UNiagaraComponent*, const UStaticMeshComponent*>(GearMainEffect.Get(), GearMainHand.Get()),
		TPair<UNiagaraComponent*, const UStaticMeshComponent*>(GearOffEffect.Get(), GearOffHand.Get()) })
	{
		if (UNiagaraComponent* Effect = Pair.Key)
		{
			const bool bShown = Pair.Value && Pair.Value->IsVisible();
			Effect->SetVisibility(bShown);
			Effect->SetVariableFloat(UserAlpha, bWeaponsDrawn ? 1.f : Stowed);
		}
	}
}

void ABSHeroCharacter::PlaceGear(bool bCarry)
{
	GearPlaceLeft = -1.f;
	const FBSClassGear* Gear = GearRow();
	auto Place = [this, bCarry](UStaticMeshComponent* Piece, const FBSGearPiece* Spec)
	{
		const int32 DropSlot = GearSlotOf(Piece);
		if (DropSlot >= 0 && DropSlot < 2)
		{
			if (GearDrops[DropSlot].bDown)
			{
				return;   // it lies on the ground while he is dead: TickGearDrop gives it back to its socket as he stands
			}
		}
		// A piece with no place in the hand stays where it is stowed; one with no place at all is not shown.
		FName Socket = NAME_None;
		if (Spec && Piece->GetStaticMesh())
		{
			Socket = (bWeaponsDrawn && !Spec->DrawnSocket.IsNone()) ? Spec->DrawnSocket : Spec->StowedSocket;
		}
		const bool bWasShown = Piece->IsVisible() && !Piece->GetAttachSocketName().IsNone();
		Piece->SetVisibility(!Socket.IsNone());
		if (!Socket.IsNone() && Piece->GetAttachSocketName() != Socket)
		{
			GearCarries.RemoveAll([Piece](const FGearCarry& Carry) { return Carry.Piece.Get() == Piece; });
			if (DropSlot >= 0 && DropSlot < 2)
			{
				GearDrops[DropSlot].PickLeft = -1.f;   // on its way back from the ground to another socket: this carry takes it
			}
			if (bCarry && bWasShown && GearCarrySeconds > 0.f)
			{
				// It stays where it is in the world, now as a child of its new socket, and TickGear takes it home.
				Piece->AttachToComponent(GetMesh(), FAttachmentTransformRules(EAttachmentRule::KeepWorld, EAttachmentRule::KeepWorld, EAttachmentRule::KeepRelative, false), Socket);
				FGearCarry Carry;
				Carry.MadeFrame = GFrameCounter;
				Carry.Piece = Piece;
				Carry.FromLocation = Piece->GetRelativeLocation();
				Carry.FromRotation = Piece->GetRelativeTransform().GetRotation();
				Carry.FromSize = Piece->GetRelativeScale3D();
				Carry.Left = GearCarrySeconds;
				const FBSPieceKeys* Keys = (bGearKeysNow && Piece == GearMainHand) ? PieceKeysOf(GearClip) : nullptr;
				if (Piece == GearMainHand && !(Keys && !Keys->IsEmpty()))
				{
					// For BSGearExpect take: how far it was from where it goes when it left its old socket. A keyed stow
					// lets go where its keys ended; on a body the keys fit, that is where it hangs.
					const FTransform Home = GearRunPlace(GearRunFitOf(Piece));
					const float OffCm = static_cast<float>((Carry.FromLocation - Home.GetLocation()).Size());
					const float OffDeg = static_cast<float>(FMath::RadiansToDegrees(Carry.FromRotation.AngularDistance(Home.GetRotation())));
					const TCHAR* Word = GearPlaceWhy == 0 ? TEXT("now") : GearPlaceWhy == 2 ? TEXT("cut") : !bGearClipKeyed ? TEXT("plain")
						: (bGearStowFollowed && OffCm <= GearKeysMostOffCm && OffDeg <= GearKeysMostOffDeg) ? TEXT("keyed") : TEXT("short");
					GearLastTake = FString::Printf(TEXT("%s %s %.0f deg %.1f cm"), Word, GearPlaceWhy == 0 ? TEXT("-") : *GearClip.ToString(), OffDeg, OffCm);
				}
				if (Keys && !Keys->IsEmpty())
				{
					// The hand took it where it hung; from here it goes the clip's way. What this body's hand differs
					// from the keys at the take is eased away by their end.
					const FTransform First = Keys->Sample(GearClipTime);
					const FQuat FixRotation = Carry.FromRotation * First.GetRotation().Inverse();
					const FVector FixLocation = Carry.FromLocation - First.GetLocation();
					const float FixDegrees = static_cast<float>(FMath::RadiansToDegrees(2.0 * FMath::Acos(FMath::Min(FMath::Abs(FixRotation.GetNormalized().W), 1.0))));   // the short way round
					// Far off the keys (a piece that hangs elsewhere than the one they were made for): easing that away
					// would swing it through the body, so it goes the short way.
					const bool bNear = FixLocation.Size() <= GearKeysMostOffCm && FixDegrees <= GearKeysMostOffDeg;
					GearLastTake = FString::Printf(TEXT("%s %s %.0f deg %.1f cm"), bNear ? TEXT("keyed") : TEXT("short"), *GearClip.ToString(), FixDegrees, FixLocation.Size());
					UE_LOG(LogBrokenSky, Display, TEXT("Gear: %s takes %s at %.2f s into %s: this body's hand is %.0f degrees and %.1f cm off the keys%s"),
						*GetName(), *Piece->GetName(), GearClipTime, *GearClip.ToString(), FixDegrees, FixLocation.Size(),
						bNear ? *FString::Printf(TEXT(", eased away in %.2f s"), FMath::Max(Keys->Last() - GearClipTime, 0.f)) : TEXT(": too far, the short way"));
					if (bNear)
					{
						Carry.KeysClip = GearClip;
						Carry.ClipTime = GearClipTime;
						Carry.KeysFrom = GearClipTime;
						Carry.FixRotation = FixRotation;
						Carry.FixLocation = FixLocation;
						Carry.Left = FMath::Max(Keys->Last() - GearClipTime, 0.f);
					}
				}
				GearCarries.Add(Carry);
			}
			else
			{
				Piece->AttachToComponent(GetMesh(), FAttachmentTransformRules::SnapToTargetNotIncludingScale, Socket);
				if (Piece == GearMainHand && bWasShown)
				{
					GearLastTake = FString::Printf(TEXT("now %s 0 deg 0.0 cm"), GearPlaceWhy == 0 ? TEXT("-") : *GearClip.ToString());
				}
			}
		}
	};
	Place(GearMainHand, Gear ? &Gear->MainHand : nullptr);
	Place(GearOffHand, Gear ? &Gear->OffHand : nullptr);
	Place(GearWorn, Gear ? &Gear->Worn : nullptr);
	ShowGearEffects();
}

const FBSPieceKeys* ABSHeroCharacter::PieceKeysOf(FName Clip) const
{
	UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	return Combat ? Combat->GetData().ClipPieceKeys.Find(Clip) : nullptr;
}

bool ABSHeroCharacter::GetCarriedPiece(EBSGearSlot Slot, FBSCarriedPiece& OutPiece) const
{
	const FBSClassGear* Gear = GearRow();
	const UStaticMeshComponent* Piece = GearMainHand;
	const FBSGearPiece* Spec = Gear ? &Gear->MainHand : nullptr;
	if (Slot == EBSGearSlot::OffHand)
	{
		Piece = GearOffHand;
		Spec = Gear ? &Gear->OffHand : nullptr;
	}
	else if (Slot == EBSGearSlot::Worn)
	{
		Piece = GearWorn;
		Spec = Gear ? &Gear->Worn : nullptr;
	}
	if (!Spec || !Piece->GetStaticMesh())
	{
		return false;
	}
	OutPiece.Slot = Slot;
	OutPiece.ItemId = Spec->ItemId;
	OutPiece.Mesh = Piece->GetStaticMesh();
	OutPiece.bDrawn = bWeaponsDrawn && !Spec->DrawnSocket.IsNone();
	OutPiece.Socket = Piece->GetAttachSocketName();
	return true;
}

void ABSHeroCharacter::GetCarriedGear(TArray<FBSCarriedPiece>& OutPieces) const
{
	OutPieces.Reset();
	FBSCarriedPiece Piece;
	if (GetCarriedPiece(EBSGearSlot::MainHand, Piece))
	{
		OutPieces.Add(Piece);
	}
	if (GetCarriedPiece(EBSGearSlot::OffHand, Piece))
	{
		OutPieces.Add(Piece);
	}
	if (GetCarriedPiece(EBSGearSlot::Worn, Piece))
	{
		OutPieces.Add(Piece);
	}
}

FString ABSHeroCharacter::DescribeGear() const
{
	FString Out = FString::Printf(TEXT("gear=%s %s"), GearIdInUse.IsNone() ? TEXT("none") : *GearIdInUse.ToString(),
		bWeaponsDrawn ? TEXT("drawn") : TEXT("stowed"));
	if (GearPlaceLeft >= 0.f)
	{
		Out += FString::Printf(TEXT(" (%s plays: the pieces change socket in %.2f s)"), *GearClip.ToString(), GearPlaceLeft);
	}
	if (GearPieces.IsValid() && GearOverrideId.IsNone())
	{
		Out += TEXT(" (the inventory's pieces)");
	}
	else if (!UBSGameSettings::Get()->FindGear(GearIdInUse))
	{
		Out += TEXT(" (no +ClassGear= row with this id)");
	}
	auto Add = [this, &Out](const TCHAR* What, EBSGearSlot Slot, const UStaticMeshComponent* Piece)
	{
		if (!Piece->GetStaticMesh())
		{
			return;
		}
		// The item it is, by the row; then where its socket is in the body's own space (centimetres; the body faces
		// +Y), to hold against GEAR.md.
		FBSCarriedPiece Carried;
		const FString Item = (GetCarriedPiece(Slot, Carried) && !Carried.ItemId.IsNone()) ? Carried.ItemId.ToString() : FString(TEXT("no item"));
		const FName Socket = Piece->GetAttachSocketName();
		const FVector At = GetMesh()->GetSocketTransform(Socket, RTS_Component).GetLocation();
		Out += FString::Printf(TEXT(" | %s=%s (%s) on %s at %.0f %.0f %.0f%s%s"), What, *Piece->GetStaticMesh()->GetName(), *Item,
			*Socket.ToString(), At.X, At.Y, At.Z, Piece->IsVisible() ? TEXT("") : TEXT(" hidden"),
			GetMesh()->DoesSocketExist(Socket) ? TEXT("") : TEXT(" (NO SUCH SOCKET on this body: it sits at the feet)"));
		// How far it is from its socket's own place now: the share applied, and the piece's offset itself.
		const int32 FitSlot = GearSlotOf(Piece);
		const FGearRunFit* Fit = FitSlot != INDEX_NONE && GearRunFits[FitSlot].Piece.Get() == Piece ? &GearRunFits[FitSlot] : nullptr;
		if (Fit && Fit->bOver && Fit->Stow == Socket)
		{
			Out += FString::Printf(TEXT(" (over the worn cloak: %sCloak, %.1f cm and %.1f degrees off %s)"), *Socket.ToString(),
				Fit->Over.GetLocation().Size(), FMath::RadiansToDegrees(Fit->Over.GetRotation().GetAngle()), *Socket.ToString());
		}
		if (Fit && !Fit->Own.IsNearlyZero() && Fit->Stow == Socket)
		{
			Out += FString::Printf(TEXT(" (its own shift off %s: %.1f %.1f %.1f cm)"), *Socket.ToString(), Fit->Own.X, Fit->Own.Y, Fit->Own.Z);
		}
		// Read off the component. The paired daggers have distinct width, depth and length.
		const FVector Scale = Piece->GetRelativeScale3D();
		if (!Scale.IsUniform(1.e-3))
		{
			Out += FString::Printf(TEXT(" (mesh scale %.3f %.3f %.3f)"), Scale.X, Scale.Y, Scale.Z);
		}
		else if (!FMath::IsNearlyEqual(static_cast<float>(Scale.X), 1.f, 1.e-3f))
		{
			Out += FString::Printf(TEXT(" (its size here: %.3f of its size in the hand)"), Piece->GetRelativeScale3D().X);
		}
		if (Fit && Fit->Roll != 0.f && Fit->Stow == Socket)
		{
			Out += FString::Printf(TEXT(" (its own turn about its face on %s: %.0f degrees)"), *Socket.ToString(), Fit->Roll);
		}
		if (Fit && !Fit->Run.IsNone() && Fit->Stow == Socket && GearRunApplied > 0.f)
		{
			Out += FString::Printf(TEXT(" (%.0f%% of the way to %s: %.1f cm and %.1f degrees off %s; he runs)"), GearRunApplied * 100.f, *Fit->Run.ToString(),
				Piece->GetRelativeLocation().Size(), FMath::RadiansToDegrees(Piece->GetRelativeRotation().Quaternion().GetAngle()), *Socket.ToString());
		}
		if (Fit && !Fit->Run.IsNone() && Fit->Stow == Socket && GearRideApplied > 0.f && GearRideTilt != 0.f)
		{
			Out += FString::Printf(TEXT(" (turned %.0f degrees across his back in the saddle)"), GearRideTilt * GearRideApplied);
			if (!Fit->Ride.IsNearlyZero() && GearRideApplied > 0.f)
			{
				const FVector Ride = Fit->Ride * GearRideApplied;
				Out += FString::Printf(TEXT(" (and shifted %.1f %.1f %.1f cm more there)"), Ride.X, Ride.Y, Ride.Z);
			}
		}
		if (Fit && Fit->Stow == Socket && !Fit->Ride.IsNearlyZero())
		{
			// Where it stands now against its socket, read off the piece itself (the judge's read of polish-002: on foot
			// before a ride and after it the same; in the saddle eased to the shift).
			const FVector Stands = Piece->GetRelativeLocation();
			Out += FString::Printf(TEXT(" (it stands %.1f %.1f %.1f cm from its socket; %.0f%% in the saddle)"), Stands.X, Stands.Y, Stands.Z, GearRideApplied * 100.f);
		}
	};
	Add(TEXT("main"), EBSGearSlot::MainHand, GearMainHand);
	Add(TEXT("off"), EBSGearSlot::OffHand, GearOffHand);
	Add(TEXT("worn"), EBSGearSlot::Worn, GearWorn);
	// A weapon's own effect (weapons-001): its system, whether it shows, and how strong (User.Alpha: drawn 1, stowed less).
	auto AddEffect = [&Out](const TCHAR* What, const UNiagaraComponent* Effect)
	{
		if (Effect && Effect->GetAsset())
		{
			Out += FString::Printf(TEXT(" | %s effect=%s%s"), What, *Effect->GetAsset()->GetName(), Effect->IsVisible() ? TEXT("") : TEXT(" hidden"));
		}
	};
	AddEffect(TEXT("main"), GearMainEffect);
	AddEffect(TEXT("off"), GearOffEffect);
	return Out;
}

void ABSHeroCharacter::Tick(float DeltaSeconds)
{
	if (const ABSGameState* Rules = GetWorld()->GetGameState<ABSGameState>())
	{
		JumpMaxCount = Rules->bAllowDoubleJump && !MountComponent->HasMount() ? 2 : 1;
		// The glider owns gravity while airborne and restores it when the glide ends.
		if (!GlideComponent->IsGliding())
		{
			GetCharacterMovement()->GravityScale = 1.35f * (ABSGameState::Rule(this, TEXT("gravity_percent"), 100) / 100.f);
		}
	}
	Super::Tick(DeltaSeconds);
	// A dedicated server shows nobody: no gear to place there, and no camera to ease.
	const bool bServerOnly = IsRunningDedicatedServer();
	if (!bServerOnly)
	{
		TickGear(DeltaSeconds);
	}

	// Online, a hero another machine moves (another player's hero on a client; a remote player's hero on the server):
	// his yaw comes from the network (BSHeroMovementComponent). Only the turn's rate is read off it here, for the
	// leans and the turn on the spot.
	if (FBSNet::IsNetDriven(this))
	{
		const float Yaw = GetActorRotation().Yaw;
		if (DeltaSeconds > KINDA_SMALL_NUMBER)
		{
			const float Rate = bNetYawKnown ? FRotator::NormalizeAxis(Yaw - NetLastYaw) / DeltaSeconds : 0.f;
			TurnRate = FMath::FInterpTo(TurnRate, Rate, DeltaSeconds, 10.f);
		}
		NetLastYaw = Yaw;
		bNetYawKnown = true;
		FacingYaw = Yaw;
		return;
	}

	const bool bMounted = MountComponent->HasMount();
	const float Smoothing = bMounted ? MountComponent->GetSpec().TurnSmoothing : (SwimComponent->IsSwimming() ? SwimComponent->GetTurnSmoothing() : TurnSmoothing);

	// A hero nobody steers by facing turns to where it is going.
	if (!bSteeredByFacing)
	{
		const FVector Velocity = GetVelocity();
		if (Velocity.SizeSquared2D() > FMath::Square(20.f))
		{
			FacingYaw = Velocity.Rotation().Yaw;
		}
	}

	// Turn the body to its facing.
	const float OldYaw = GetActorRotation().Yaw;
	// Seated, the seat has the body's yaw.
	const float WantedYaw = bSeatLocked ? SeatYaw : FacingYaw;
	float NewYaw = WantedYaw;
	if (GlideComponent->IsGliding())
	{
		// In a glide the wing has the heading: it turns to the facing at its own rate, and the body is on it.
		NewYaw = GlideComponent->GetHeading();
	}
	else if (Smoothing > 0.f)
	{
		NewYaw = FMath::FixedTurn(OldYaw, WantedYaw, Smoothing * DeltaSeconds);
	}
	SetActorRotation(FRotator(0.f, NewYaw, 0.f));
	if (DeltaSeconds > KINDA_SMALL_NUMBER)
	{
		const float Rate = FRotator::NormalizeAxis(NewYaw - OldYaw) / DeltaSeconds;
		TurnRate = FMath::FInterpTo(TurnRate, Rate, DeltaSeconds, 10.f);
	}

	// Ease the boom to the wanted distance and height (a person has none).
	if (bServerOnly || !CameraBoom || !FollowCamera)
	{
		return;
	}
	const float BoomScale = CameraDistanceScale * CameraStretchScale;
	const float Distance = FMath::Clamp(WantedCameraDistance * BoomScale, MinCameraDistance, MaxCameraDistance * BoomScale);
	CameraBoom->TargetArmLength = FMath::FInterpTo(CameraBoom->TargetArmLength, Distance, DeltaSeconds, ZoomSmoothing);
	FVector Pivot = CameraBoom->GetRelativeLocation();
	Pivot.Z = FMath::FInterpTo(Pivot.Z, WantedPivotHeight + CameraStretchRise, DeltaSeconds, 6.f);
	CameraBoom->SetRelativeLocation(Pivot);
	const float WantedFieldOfView = CameraStretchFieldOfView > 0.f ? CameraStretchFieldOfView : OwnFieldOfView;
	if (!FMath::IsNearlyEqual(FollowCamera->FieldOfView, WantedFieldOfView, 0.01f))
	{
		FollowCamera->SetFieldOfView(FMath::FInterpTo(FollowCamera->FieldOfView, WantedFieldOfView, DeltaSeconds, 3.f));
	}

	// WoW-style first person: when the boom is fully zoomed in, hide the hero's body from its own camera.
	const bool bFirstPerson = CameraBoom->TargetArmLength <= 30.f;
	if (USkeletalMeshComponent* BodyMesh = GetMesh())
	{
		BodyMesh->SetOwnerNoSee(bFirstPerson);
		BodyMesh->bCastHiddenShadow = bFirstPerson; // keep shadow in first person
	}
	auto SetPieceFirstPerson = [bFirstPerson](UStaticMeshComponent* Piece)
	{
		if (Piece)
		{
			Piece->SetOwnerNoSee(bFirstPerson);
			Piece->bCastHiddenShadow = bFirstPerson;
		}
	};
	SetPieceFirstPerson(GearMainHand);
	SetPieceFirstPerson(GearOffHand);
	SetPieceFirstPerson(GearWorn);
	SetPieceFirstPerson(StandInBody);
}

float ABSHeroCharacter::GetTopSpeed() const
{
	// On a mount its own top speed, times the gallop's while Shift has it galloping (BSMountComponent), times what an
	// accessory adds to a mount's speed (acc-001).
	if (MountComponent->HasMount())
	{
		return MountComponent->GetSpec().GallopSpeed * MountComponent->GetGallopSpeedScale() * GearMountSpeedScale
			* (ABSGameState::Rule(this, TEXT("mount_percent"), 100) / 100.f);
	}
	const float Speed = RunSpeed * GearSpeedScale * (ABSGameState::Rule(this, TEXT("run_percent"), 100) / 100.f);
	// A remote controller has no local keyboard. The server checks its maximum allowed speed.
	const APlayerController* PC = Cast<APlayerController>(GetController());
	const bool bRemote = FBSNet::IsServerCopyOfRemote(this);
	if (bRemote || (PC && (PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift))))
	{
		const ABSGameState* Rules = GetWorld()->GetGameState<ABSGameState>();
		if (!Rules || Rules->bAllowSprint)
		{
			const float Sprint = Speed * SprintSpeedScale * (ABSGameState::Rule(this, TEXT("sprint_percent"), 100) / 100.f);
			return bRemote ? FMath::Max(Speed, Sprint) : Sprint;
		}
	}
	return Speed;
}

void ABSHeroCharacter::SetCameraStretch(float DistanceScale, float PivotRise, float FieldOfView)
{
	CameraStretchScale = FMath::Max(DistanceScale, 0.1f);
	CameraStretchRise = PivotRise;
	CameraStretchFieldOfView = FieldOfView;
}

float ABSHeroCharacter::GetTurnRateShare() const
{
	if (GlideComponent->IsGliding())
	{
		return GlideComponent->GetTurnRateShare();
	}
	if (SwimComponent->IsSwimming())
	{
		return SwimComponent->GetTurnRateShare();
	}
	return MountComponent->HasMount() ? MountComponent->GetSpec().TurnRateShare : 1.f;
}

void ABSHeroCharacter::SetSeatLock(bool bLocked, float Yaw)
{
	bSeatLocked = bLocked;
	SeatYaw = FRotator::NormalizeAxis(Yaw);
	if (!bLocked)
	{
		FacingYaw = GetActorRotation().Yaw;
	}
}

void ABSHeroCharacter::MoveByFacing(float Forward, float Right)
{
	Forward = FMath::Clamp(Forward, -1.f, 1.f);
	Right = FMath::Clamp(Right, -1.f, 1.f);
	MoveIntent = FVector2D(Forward, Right);
	if (bSeatLocked)
	{
		return;   // seated or sitting down: the quests' seats move him, and stand him up on a key
	}

	// In a glide the keys are the wing's: forward dives, back flares, sideways turns. Nothing pushes the capsule.
	if (GlideComponent->IsGliding())
	{
		GlideComponent->SetInput(Forward, Right);
		return;
	}

	// While the hero climbs on or off, the mount stands.
	const EBSMountState MountState = MountComponent->GetState();
	if (MountState == EBSMountState::GettingOn || MountState == EBSMountState::GettingOff)
	{
		Forward = 0.f;
		Right = 0.f;
	}

	const bool bMounted = MountComponent->HasMount();
	const float BackShare = bMounted ? MountComponent->GetSpec().BackwardSpeedShare : BackwardSpeedShare;
	// A mount does not step sideways at a gallop: strafing is a slow side step.
	if (bMounted)
	{
		Right *= 0.35f;
	}

	UCharacterMovementComponent* Move = GetCharacterMovement();
	// In water: slower on the bed the deeper he wades; afloat the engine's flight moves him, at the swim's speeds.
	Move->MaxWalkSpeed = ((Forward < 0.f) ? GetTopSpeed() * BackShare : GetTopSpeed()) * SwimComponent->GetWadeSpeedShare()
		* UBSGroundFitAnimInstance::ClimbSpeedShareOf(this);     // slower on a climb (D029, BSGroundClimb.h)
	if (SwimComponent->IsSwimming())
	{
		Move->MaxFlySpeed = SwimComponent->GetSwimSpeedFor(Forward, Right);
	}

	if (Forward == 0.f && Right == 0.f)
	{
		return;
	}

	const FRotator Facing(0.f, FacingYaw, 0.f);
	const FVector Direction = Facing.RotateVector(FVector(Forward, Right, 0.f));
	AddMovementInput(Direction.GetSafeNormal(), FMath::Min(Direction.Size(), 1.f));
}

void ABSHeroCharacter::AddZoom(float Notches)
{
	WantedCameraDistance = FMath::Clamp(WantedCameraDistance - Notches * ZoomStep, MinCameraDistance, MaxCameraDistance);
}

void ABSHeroCharacter::OnMountChanged()
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	if (MountComponent->HasMount())
	{
		const FBSMountSpec& Spec = MountComponent->GetSpec();
		Move->MaxAcceleration = Spec.Acceleration;
		Move->BrakingDecelerationWalking = Spec.BrakingDeceleration;
		Move->JumpZVelocity = Spec.JumpZVelocity;
		JumpMaxCount = 1;
		CameraDistanceScale = Spec.CameraDistanceScale;
		WantedPivotHeight = CameraPivotHeight + Spec.CameraRise;
	}
	else
	{
		Move->MaxAcceleration = 2600.f;
		Move->BrakingDecelerationWalking = 2400.f;
		Move->JumpZVelocity = 520.f;
		const ABSGameState* Rules = GetWorld()->GetGameState<ABSGameState>();
		JumpMaxCount = !Rules || Rules->bAllowDoubleJump ? 2 : 1;
		CameraDistanceScale = 1.f;
		WantedPivotHeight = CameraPivotHeight;
	}
	Move->MaxWalkSpeed = GetTopSpeed();
}
