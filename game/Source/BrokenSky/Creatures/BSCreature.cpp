#include "BSCreature.h"
#include "BSGameState.h"
#include "BSAnimCost.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSCreatureSubsystem.h"
#include "BSActionAnimator.h"
#include "BSMountComponent.h"
#include "BSMoveSubsystem.h"
#include "BSNet.h"
#include "BSNetUnitComponent.h"
#include "BSPartyQuestion.h"
#include "BSSwimComponent.h"
#include "BrokenSky.h"
#include "Gear/BSGearSettings.h"
#include "Animation/AnimInstance.h"
#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/OverlapResult.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"
#include "HAL/IConsoleManager.h"
#include "BSShelter.h"

// The old way, for the before-and-after test only (Tools/Tests/combat_old_way.txt, 22 Nov 2026). 0 in every game.
static TAutoConsoleVariable<int32> CVarBSOldWayFallClear(TEXT("bs.OldWay.FallClear"), 0,
	TEXT("1: a creature's body stays where it fell, in a hero or not, as before 2b955dbb. Tests only."), ECVF_Cheat);

#if !BS_PUBLIC_BUILD // piece L: no test words in a public build
static TAutoConsoleVariable<int32> CVarBSOldWayServerSleep(TEXT("bs.OldWay.ServerSleep"), 0,
	TEXT("1: on a server a creature that falls asleep keeps the speed it had, as before online piece FF; 1 or 2: one with no hero near stands also where a player sees it, as before piece OO. Tests only."), ECVF_Cheat);
#endif

/** Online piece FF: on a server a creature whose movement is switched off is stopped and sent. */
static bool RestsForThePlayers(const UWorld* World)
{
#if !BS_PUBLIC_BUILD
	if (CVarBSOldWayServerSleep.GetValueOnGameThread() == 1)
	{
		return false;
	}
#endif
	return !FBSNet::IsSinglePlayer(World);
}

/** Online piece OO: on a server a creature that a player sees from afar walks. */
static bool WalksForThePlayers(const UWorld* World)
{
#if !BS_PUBLIC_BUILD
	if (CVarBSOldWayServerSleep.GetValueOnGameThread() != 0)
	{
		return false;
	}
#endif
	return FBSNet::IsDedicatedServer(World);
}

bool ABSCreature::bSaving = true;
FBSApartStats ABSCreature::Apart;
int32 ABSCreature::MaxEngagersOverride = -1;
TSet<FName> ABSCreature::KindsHeldAtBirth;
double ABSCreature::BrainSeconds = 0.0;
double ABSCreature::StepSeconds = 0.0;
int64 ABSCreature::StepTicks = 0;
int64 ABSCreature::BrainTicks = 0;

namespace
{
	/** Counts a brain's tick into ABSCreature::BrainSeconds, whichever way the tick returns. */
	struct FBSBrainClock
	{
		double Began = FPlatformTime::Seconds();
		~FBSBrainClock()
		{
			ABSCreature::BrainSeconds += FPlatformTime::Seconds() - Began;
			++ABSCreature::BrainTicks;
		}
	};

	const FName StanceCharge(TEXT("Charge"));
	const FName StanceIdle(TEXT("Idle"));
	const FName StanceGraze(TEXT("Graze"));
	const FName StanceAlert(TEXT("Alert"));

	/** Afloat: one who swims is nobody's to notice or to fight. */
	bool IsAfloat(const UBSCombatComponent* Unit)
	{
		const AActor* Owner = Unit ? Unit->GetOwner() : nullptr;
		const UBSSwimComponent* Swim = Owner ? Owner->FindComponentByClass<UBSSwimComponent>() : nullptr;
		return Swim && Swim->IsSwimming();
	}

	/** How quickly a creature gets going and stops, on its own legs. */
	const float WalkAcceleration = 2400.f;

	/** The asset a config row names, if the project has it: a row may name one that is still to be made. */
	bool HasAsset(const FSoftObjectPath& Path)
	{
		return !Path.IsNull() && FPackageName::DoesPackageExist(Path.GetLongPackageName());
	}
}

ABSCreature::ABSCreature()
{
	PrimaryActorTick.bCanEverTick = true;
	AutoPossessAI = EAutoPossessAI::Disabled;
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	bUseControllerRotationYaw = false;

	GetCapsuleComponent()->InitCapsuleSize(50.f, 60.f);
	// Seen by a click on it, never by the camera's boom.
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	GetCapsuleComponent()->SetGenerateOverlapEvents(false);

	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->bRunPhysicsWithNoController = true;   // the brain is in Tick; no controller
	Move->bOrientRotationToMovement = false;
	Move->MaxAcceleration = 2400.f;
	Move->BrakingDecelerationWalking = 2400.f;
	Move->SetWalkableFloorAngle(50.f);
	Move->MaxStepHeight = 45.f;

	GetMesh()->SetCollisionEnabled(ECollisionEnabled::NoCollision);

	Combat = CreateDefaultSubobject<UBSCombatComponent>(TEXT("Combat"));
	NetUnit = CreateDefaultSubobject<UBSNetUnitComponent>(TEXT("NetUnit"));

	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	StandInBody = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("StandInBody"));
	StandInBody->SetupAttachment(RootComponent);
	StandInBody->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StandInNose = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("StandInNose"));
	StandInNose->SetupAttachment(StandInBody);
	StandInNose->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	// The engine's plain material with a colour of its own (the cube's default is the grey world grid).
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Plain(TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (Cube.Succeeded())
	{
		StandInBody->SetStaticMesh(Cube.Object);
		StandInNose->SetStaticMesh(Cube.Object);
	}
	if (Plain.Succeeded())
	{
		StandInBody->SetMaterial(0, Plain.Object);
		StandInNose->SetMaterial(0, Plain.Object);
	}
}

const TCHAR* ABSCreature::StateWord(EBSCreatureState InState)
{
	switch (InState)
	{
	case EBSCreatureState::Idle: return TEXT("idle");
	case EBSCreatureState::Stroll: return TEXT("stroll");
	case EBSCreatureState::Warn: return TEXT("warn");
	case EBSCreatureState::Fight: return TEXT("fight");
	case EBSCreatureState::Return: return TEXT("return");
	case EBSCreatureState::Watch: return TEXT("watch");
	case EBSCreatureState::Run: return TEXT("run");
	case EBSCreatureState::Follow: return TEXT("follow");
	default: return TEXT("dead");
	}
}

void ABSCreature::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ABSCreature, NetKind);
	DOREPLIFETIME(ABSCreature, NetShow);
	DOREPLIFETIME(ABSCreature, QuestHero);
	DOREPLIFETIME(ABSCreature, bQuestLed);
}

bool ABSCreature::IsNetRelevantFor(const AActor* RealViewer, const AActor* ViewTarget, const FVector& SrcLocation) const
{
	// One hero's own: the client of the player it was given to has it, all its life. Nobody's once he has left,
	// nobody's while another player has his body, and no watcher of his hero is sent it either (the judge's second read).
	// The members of his party are sent it too, each to his own player's connection: from the moment one joins to the moment he leaves.
	if (bQuestOwned)
	{
		const AController* Player = QuestPlayer.Get();
		if (!QuestHero || !Player || QuestHero->GetController() != Player)
		{
			return false;
		}
		if (Player != RealViewer && !FBSPartyQuestion::AreTogether(GetWorld(), Player, RealViewer))
		{
			return false;
		}
	}
	return Super::IsNetRelevantFor(RealViewer, ViewTarget, SrcLocation);
}

void ABSCreature::SetQuestHero(APawn* Hero, AController* Player, bool bLed)
{
	if (QuestHero != Hero || QuestPlayer.Get() != Player || !bQuestOwned)
	{
		bQuestOwned = true;
		QuestHero = Hero;
		// (The player its maker names, his quest book's: not whoever has that hero at this moment. A hero that changed
		// hands between the camp's making and this body's would have given it to the new player.)
		QuestPlayer = Hero ? Player : nullptr;
		if (Combat)
		{
			Combat->SetOnlyFor(UBSCombatSubsystem::GetCombatOf(Hero));
		}
		OnRep_QuestHero();
	}
	bQuestLed = bLed;
}

void ABSCreature::OnRep_QuestHero()
{
	GetCapsuleComponent()->SetCollisionResponseToChannel(ECC_Pawn, ECR_Ignore);
}

void ABSCreature::OnRep_NetKind()
{
	// A client: the server's creature arrives. Its body, look, abilities and combat unit are made here as the server
	// made them (its brain does not run here; Tick).
	UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this);
	const FBSCreatureSpec* Kind = System ? System->GetData().FindCreature(NetKind.Kind) : nullptr;
	// A kind the game's data cannot make here yet (not read yet, or a build without it): tried again once a second
	// (Tick), with one line.
	bNetKindDue = !Kind && !NetKind.Kind.IsNone();
	if (bNetKindDue)
	{
		const UWorld* World = GetWorld();
		NetKindTryAt = (World ? World->GetTimeSeconds() : 0.0) + 1.0;
		if (!bNetKindDueSaid)
		{
			bNetKindDueSaid = true;
			UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %s is of the kind '%s', which this machine's data has not got (yet): tried again every second"), *GetName(), *NetKind.Kind.ToString());
		}
	}
	if (!Kind)
	{
		return;
	}
	const int32 Coat = static_cast<int32>(NetKind.Coat) - 1;
	if (Spec.Id == NetKind.Kind)
	{
		if (Coat != CoatPick)
		{
			// The same kind in another coat: the body is dressed again, nothing else is made anew.
			CoatPick = Coat;
			ApplyLook(UBSCombatSettings::Get()->CreatureLooks.FindByPredicate([this](const FBSCreatureLook& Row) { return Row.Id == Spec.Id; }));
		}
		return;
	}
	CoatPick = Coat;
	InitCreature(Kind->AtLevel(NetKind.Level), NetKind.Home, NetKind.HomeRadius);
	OnRep_NetShow();
}

void ABSCreature::PostNetReceiveVelocity(const FVector& NewVelocity)
{
	WordAt = -1.0;   // (the world's time moves on only after the words are read: in a long frame a fresh one would look old)
	Super::PostNetReceiveVelocity(NewVelocity);
}

void ABSCreature::HoldWithoutWord()
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const double Now = GetWorld()->GetTimeSeconds();
	WordAt = WordAt < 0.0 ? Now : WordAt;
	// (Its own beat comes with the word. One that falls is left to its fall.)
	if (NetShow.WalksOnly != 0 && Move->IsMovingOnGround() && !Move->Velocity.IsNearlyZero() && Now - WordAt > 0.01 * NetShow.WalksOnly + Settings->WalkWordGrace)
	{
		Move->Velocity = FVector::ZeroVector;   // (the next word brings its speed again)
	}
}

void ABSCreature::OnRep_NetShow()
{
	if (Spec.Id.IsNone())
	{
		return;   // shown once its kind has come
	}
	const EBSCreatureState Shown = static_cast<EBSCreatureState>(NetShow.State);
	if (State != Shown)
	{
		State = Shown;
		OnStateChanged.Broadcast(this, Shown);
	}
	RushPhase = static_cast<EBSRushPhase>(NetShow.RushPhase);
	AbilityPhase = static_cast<EBSRushPhase>(NetShow.AbilityPhase);
	HowlCount = NetShow.Howls;
	AbilityBlows = NetShow.Blows;
	// One that only walks steps four times a second on the server: its body here is eased over such a step, so that a turn
	// looks like a turn and not like a snap. Any other as the engine has it.
	const UCharacterMovementComponent* Move = GetCharacterMovement();
	if (FNetworkPredictionData_Client_Character* Drawn = GetNetMode() == NM_Client ? Move->GetPredictionData_Client_Character() : nullptr)
	{
		const bool bEased = NetShow.WalksOnly != 0;
		Drawn->SmoothNetUpdateTime = bEased ? 0.01f * NetShow.WalksOnly : Move->NetworkSimulatedSmoothLocationTime;
		Drawn->SmoothNetUpdateRotationTime = bEased ? 0.01f * NetShow.WalksOnly : Move->NetworkSimulatedSmoothRotationTime;
	}
	ActiveAbility = Abilities.IndexOfByPredicate([this](const FBSCreatureAbility& Each) { return Each.Row.Id == NetShow.Ability; });
	if (Gait.bHas && NetShow.GaitSerial != GaitSerialShown)
	{
		// A new piece of its walk (BSCreatureGait.cpp). This machine draws the body a little behind the server's (its
		// mesh glides between the server's words of its place), so a piece that follows another waits until the body
		// drawn here has come to where the server's began it (ShowGait): the legs then go from one piece into the next
		// at the same place on the floor as the server's, and the piece before is played to its end. Taken at once: a
		// walk's start and a stand (the body hardly moves there), and any piece for a body that shows none (first seen
		// in the middle of a walk, a player who joins): its ground is counted from where the server's body began the
		// piece, so its legs are where the server's are and not at the piece's first frame.
		GaitSerialShown = NetShow.GaitSerial;
		const EBSGaitPiece Piece = static_cast<EBSGaitPiece>(NetShow.Gait);
		const bool bFollows = (Piece == EBSGaitPiece::Walk && GaitPiece == EBSGaitPiece::Start)
			|| (Piece == EBSGaitPiece::Stop && (GaitPiece == EBSGaitPiece::Start || GaitPiece == EBSGaitPiece::Walk));
		bGaitNextDue = bFollows;
		if (bFollows)
		{
			GaitNext = Piece;
			GaitNextAt = NetShow.GaitAt;
			bGaitNextShort = NetShow.GaitShort != 0;
			GaitNextFor = 0.5f;
		}
		else
		{
			TakeGaitPiece(Piece, NetShow.GaitAt, NetShow.GaitShort != 0);
		}
	}
	if (!NetShow.Stance.IsNone() && NetShow.Stance != Stance)
	{
		SetStance(NetShow.Stance);
	}
}

bool ABSCreature::PlayBeastClip(IBSActionAnimator* Beast, FName Clip, float BlendIn, float BlendOut, float PlayFor)
{
	if (GetNetMode() == NM_DedicatedServer)
	{
		MulticastBeastClip(Clip, BlendIn, BlendOut, PlayFor);
	}
	const float* Rate = ClipRates.Find(Clip);
	return Beast && Beast->PlayClip(Clip, BlendIn, BlendOut, PlayFor, Rate ? *Rate : 1.f);
}

void ABSCreature::MulticastBeastClip_Implementation(FName Clip, float BlendIn, float BlendOut, float PlayFor)
{
	if (HasAuthority())
	{
		return;   // a multicast runs on the server too: it played the clip already
	}
	if (IBSActionAnimator* Beast = Cast<IBSActionAnimator>(GetMesh()->GetAnimInstance()))
	{
		const float* Rate = ClipRates.Find(Clip);
		Beast->PlayClip(Clip, BlendIn, BlendOut, PlayFor, Rate ? *Rate : 1.f);
	}
}

void ABSCreature::InitCreature(const FBSCreatureSpec& InSpec, const FVector& Home, float HomeRadius)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	Spec = InSpec;
	HomePoint = Home;
	// One that lies in ambush stays where it lives; the two of a pair keep to their spot.
	HomeRange = Spec.bAmbush ? 0.f : FMath::Min(HomeRadius, Spec.bPairs ? FMath::Min(Settings->StrollRadius, Settings->PairStrollRadius) : Settings->StrollRadius);
	CampCentre = Home;
	CampRadius = HomeRadius;

	const FBSCreatureLook* Look = nullptr;
	for (const FBSCreatureLook& Row : Settings->CreatureLooks)
	{
		if (Row.Id == Spec.Id)
		{
			Look = &Row;
			break;
		}
	}
	if (HasAuthority())
	{
		CoatPick = INDEX_NONE;   // each making picks a coat by chance, as it always did (a client wears the server's)
	}
	ApplyLook(Look);
	MeasureBody(Look);
	if (HasAuthority())
	{
		// What a client needs to make the same body (online; in single player nobody reads it).
		NetKind.Kind = Spec.Id;
		NetKind.Home = Home;
		NetKind.HomeRadius = HomeRadius;
		NetKind.Coat = static_cast<uint8>(CoatPick + 1);
		NetKind.Level = static_cast<uint8>(FMath::Clamp(Spec.Level, 0, 255));
	}

	// On a body with clips of its own the attack is that body's clip, and its blow lands when the clip says.
	UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this);
	const FBSBodyClips* BodyClips = (Look && System && GetMesh()->GetSkeletalMeshAsset()) ? System->GetData().FindBodyClips(Look->Clips) : nullptr;
	// Clips its body plays faster than they were made, and a walk with a start and a stop of its own (BSCreatureGait.cpp).
	ClipRates = BodyClips ? BodyClips->Rates : TMap<FName, float>();
	Gait = FBSGaitFacts();
	EndGait();
	GaitRestLeft = 0.f;
	// (A body made anew as another kind: what the last kind's walk left on its animation instance is let go, its
	// standing feet, their hold and a held piece of its walk. A kind with a walk of its own gives its feet again.)
	GaitFeetGivenTo.Reset();
	bGaitShown = false;
	// (And what a client kept of the server's walk: a piece that waited for its place, the ground counted so far and
	// the last piece shown. The server's word as it stands now is shown anew once this kind is made: OnRep_NetKind.)
	bGaitNextDue = false;
	bGaitLastKnown = false;
	GaitStalledFor = 0.f;
	GaitSerialShown = 0;
	// (A script's next foe belongs to the body its script made, not to the next kind in this actor.)
	NextFoeOfScript = nullptr;
	if (IBSActionAnimator* Beast = Cast<IBSActionAnimator>(GetMesh()->GetAnimInstance()))
	{
		Beast->SetStandingFeet(TArray<FName>(), 0.f);
		Beast->HoldFeet(false);
		Beast->HoldGait(NAME_None, 0.f, -1.f);
	}
	if (BodyClips)
	{
		const FName WalkClip = BodyClips->Clip(TEXT("walk"));
		Gait.StartClip = BodyClips->Clip(TEXT("walk_start"));
		Gait.StopClip = BodyClips->Clip(TEXT("walk_stop"));
		const TArray<float>* StartWay = BodyClips->Ground.Find(Gait.StartClip);
		const TArray<float>* StopWay = BodyClips->Ground.Find(Gait.StopClip);
		const float* WalkSeconds = BodyClips->Seconds.Find(WalkClip);
		if (StartWay && StopWay && WalkSeconds && Spec.WalkSpeed > 1.f)
		{
			Gait.StartCm = *StartWay;
			Gait.StopCm = *StopWay;
			if (const TArray<float>* Aside = BodyClips->Side.Find(Gait.StartClip))
			{
				Gait.StartSide = *Aside;
			}
			if (const TArray<float>* Aside = BodyClips->Side.Find(Gait.StopClip))
			{
				Gait.StopSide = *Aside;
			}
			Gait.Feet = BodyClips->FeetBones;
			Gait.ToeRestCm = BodyClips->ToeRestCm;
			Gait.Fps = BodyClips->GroundFps;
			// (The walk's clip holds the floor at the kind's walking speed: creatures.json has the clip's own.)
			Gait.WalkSpeed = Spec.WalkSpeed;
			Gait.StrideCm = Spec.WalkSpeed * *WalkSeconds;
			auto GroundAt = [this](float Seconds)
			{
				const float Frame = FMath::Max(Seconds, 0.f) * Gait.Fps;
				const int32 Low = FMath::Clamp(FMath::FloorToInt32(Frame), 0, Gait.StopCm.Num() - 1);
				const int32 High = FMath::Min(Low + 1, Gait.StopCm.Num() - 1);
				return FMath::Lerp(Gait.StopCm[Low], Gait.StopCm[High], FMath::Clamp(Frame - static_cast<float>(Low), 0.f, 1.f));
			};
			Gait.StopLongCm = GroundAt(BodyClips->Time(Gait.StopClip, TEXT("long_s"), 0.f));
			Gait.StopShortCm = GroundAt(BodyClips->Time(Gait.StopClip, TEXT("short_s"), 0.f));
			Gait.bHas = Gait.StartLength() > 1.f && Gait.StopLength() > 1.f && Gait.StrideCm > 1.f;
			UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %s walks with a start and a stop of its own: %s %.1f cm, a stride of %.1f cm at %.0f cm/s, %s %.1f cm (%.1f cm from its second step)"),
				*Spec.Id.ToString(), *Gait.StartClip.ToString(), Gait.StartLength(), Gait.StrideCm, Gait.WalkSpeed, *Gait.StopClip.ToString(), Gait.StopLength() - Gait.StopLongCm, Gait.StopLength() - Gait.StopShortCm);
		}
	}
	if (BodyClips && Spec.bHasAttack)
	{
		const FName AttackClip = BodyClips->Clip(TEXT("attack"));
		if (!AttackClip.IsNone())
		{
			Spec.Attack.Clip = AttackClip;
			Spec.Attack.HitSeconds = BodyClips->Time(AttackClip, TEXT("hit_s"), -1.f);
			// A clip with a second blow (the demon's two chops, demon-001): two hits, each when the clip says, and no
			// ability begins over the clip (AbilityWaitLeft).
			const float Second = BodyClips->Time(AttackClip, TEXT("hit2_s"), -1.f);
			if (Spec.Attack.HitSeconds >= 0.f && Second > Spec.Attack.HitSeconds)
			{
				Spec.Attack.Hits = 2;
				Spec.Attack.HitGapSeconds = Second - Spec.Attack.HitSeconds;
			}
			const float* Length = BodyClips->Seconds.Find(AttackClip);
			AttackClipSeconds = Length ? *Length : 0.f;
		}
	}

	// A kind a script plays from its first frame (the demon kneels until his intro, demon-001).
	bScriptHeld = KindsHeldAtBirth.Contains(Spec.Id);

	// Its howl (wolf-001): the body's "howl" clip and its length, where it has one.
	HowlClip = BodyClips ? BodyClips->Clip(TEXT("howl")) : NAME_None;
	const float* HowlLength = HowlClip.IsNone() ? nullptr : BodyClips->Seconds.Find(HowlClip);
	HowlClipSeconds = HowlLength ? *HowlLength : 0.f;
	HowlDelay = -1.f;
	HowlLeft = 0.f;
	LookClip = BodyClips ? BodyClips->Clip(TEXT("look")) : NAME_None;
	const float* LookLength = LookClip.IsNone() ? nullptr : BodyClips->Seconds.Find(LookClip);
	LookClipSeconds = LookLength ? *LookLength : 0.f;

	// Its abilities: each one's name and tell from the design, how it strikes from the settings' row (the Tusk Rush from
	// the settings' own numbers), the clip and its moments from its body.
	Abilities.Reset();
	ActiveAbility = INDEX_NONE;
	for (const FName AbilityId : Spec.Abilities)
	{
		const FBSAbilitySpec* Design = (System && Spec.bHasAttack) ? System->GetData().FindAbility(AbilityId) : nullptr;
		if (!Design)
		{
			continue;
		}
		FBSCreatureAbility Ability;
		const FBSCreatureAbilityRow* Row = Settings->CreatureAbilities.FindByPredicate([AbilityId](const FBSCreatureAbilityRow& Each) { return Each.Id == AbilityId; });
		if (Row)
		{
			Ability.Row = *Row;
		}
		else if (AbilityId == Settings->RushAbility)
		{
			Ability.Row = FBSCreatureAbilityRow(*AbilityId.ToString(), EBSAbilityKind::Rush, Settings->RushLength, Settings->RushDamageFactor, Settings->RushCooldown, Settings->RushMinDistance, Settings->RushMaxDistance, 0.f,
				TEXT("charge_tell"), TEXT("hit_s"), Settings->RushSpeedFactor);
			Ability.Row.RecoverSeconds = Settings->RushRecoverSeconds;
			Ability.Row.TellStance = NAME_None;
		}
		else
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %s has the ability %s, which has no row in CreatureAbilities and is not played"), *Spec.Id.ToString(), *AbilityId.ToString());
			continue;
		}
		Ability.Name = Design->Name;
		Ability.TellSeconds = Design->TellSeconds;
		Ability.HitDelay = Ability.Row.HitDelay;
		Ability.Clip = BodyClips ? BodyClips->Clip(Ability.Row.TellClip) : NAME_None;
		if (!Ability.Clip.IsNone())
		{
			Ability.TellSeconds = BodyClips->Time(Ability.Clip, TEXT("go_s"), Ability.TellSeconds);
			const float Blow = BodyClips->Time(Ability.Clip, *Ability.Row.HitTime.ToString(), -1.f);
			Ability.HitDelay = Blow >= Ability.TellSeconds ? Blow - Ability.TellSeconds : Ability.Row.HitDelay;
			const float* Whole = BodyClips->Seconds.Find(Ability.Clip);
			Ability.ClipSeconds = Whole ? *Whole : 0.f;
			if (Ability.Row.bClipEndsWithBlow && Blow >= 0.f)
			{
				// A person's swing or shot has no tell of its own: the design's tell stands, and the clip is begun so
				// late in it that its blow's moment is the ability's.
				Ability.TellSeconds = Design->TellSeconds;
				Ability.HitDelay = Ability.Row.HitDelay;
				Ability.ClipDelay = FMath::Max(Ability.TellSeconds + Ability.HitDelay - Blow, 0.f);
			}
		}
		Abilities.Add(Ability);
	}
	StrollSpeed = Spec.WalkSpeed;

	ApplySaving();

	Combat->SetupCreature(Spec);
	Combat->OnProvoked.AddUObject(this, &ABSCreature::HandleProvoked);
	Combat->OnDied.AddDynamic(this, &ABSCreature::HandleDied);
	Combat->OnDamageTaken.AddDynamic(this, &ABSCreature::HandleHarm);
	GetCharacterMovement()->MaxWalkSpeed = Spec.WalkSpeed;
	// Its brain first, then its legs, then its body's pose, in the same frame and in every mode: what the brain allows
	// for this frame's step is the step taken, and a clip begun or a blow struck in the tick shows in this frame's pose.
	GetCharacterMovement()->AddTickPrerequisiteActor(this);
	GetMesh()->AddTickPrerequisiteActor(this);
	{
		// The engine's own order is the other way round (a movement component ticks before its owner); both together
		// are a cycle, which the engine breaks by dropping one of the two, with a warning for every creature on every
		// frame. Without the engine's the order is the brain's, and quiet. Online it was taken out first; single
		// player kept both until demon-001-fix-1, and there the engine dropped now the one, now the other, from frame to
		// frame (about 10,000 warnings a session; the packaged game ran the legs first on most frames, the uncooked
		// game the brain). Then a clip begun in the tick started a frame late, behind the ability's clock, and a
		// blow's hold caught the body a frame late: the demon's stomp struck a frame before his foot was down.
		UCharacterMovementComponent* Move = GetCharacterMovement();
		Move->bTickBeforeOwner = false;
		PrimaryActorTick.RemovePrerequisite(Move, Move->PrimaryComponentTick);
	}
	IdleLeft = FMath::FRandRange(1.f, Settings->IdleMaxSeconds);
	SetStance(StanceGraze);
}

void ABSCreature::SetCamp(const FVector& Centre, float Radius)
{
	CampCentre = Centre;
	CampRadius = Radius;
}

void ABSCreature::SetStance(FName NewStance)
{
	Stance = NewStance;
	bStanceDue = GetMesh()->GetSkeletalMeshAsset() != nullptr;
	IBSActionAnimator* Beast = Cast<IBSActionAnimator>(GetMesh()->GetAnimInstance());
	if (Beast && Beast->ShowStance(NewStance))
	{
		bStanceDue = false;
	}
}

FString ABSCreature::DescribeBody() const
{
	if (!GetMesh()->GetSkeletalMeshAsset())
	{
		return TEXT("a plain box");
	}
	const UAnimInstance* Instance = GetMesh()->GetAnimInstance();
	const IBSActionAnimator* Beast = Cast<IBSActionAnimator>(Instance);
	return FString::Printf(TEXT("%s in %s with %s%s"), *GetMesh()->GetSkeletalMeshAsset()->GetName(), *GetNameSafe(GetMesh()->GetMaterial(0)), Instance ? *Instance->GetClass()->GetName() : TEXT("no animation"),
		Beast ? *Beast->DescribeClips() : TEXT(""));
}

void ABSCreature::ApplyLook(const FBSCreatureLook* Look)
{
	static const FBSCreatureLook Plain;
	const FBSCreatureLook& Row = Look ? *Look : Plain;
	TurnRate = Row.TurnRate;
	LyingHeight = Row.LyingHeight;

	// The capsule first, with its bottom kept where it was: where the rules run. A joined client's copy stands where the
	// server says, which is this capsule's middle already; lifted here too it stood too high until the server's next
	// word, and the engine kept the difference to glide away later (the demon's body rose 85 cm at his first step on a
	// client; demon-001-fix-1).
	const float OldHalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	GetCapsuleComponent()->SetCapsuleSize(Row.CapsuleRadius, Row.CapsuleHalfHeight);
	if (HasAuthority())
	{
		// (Both heights as the world has them: the row's is the capsule's own, before the actor's scale.)
		AddActorWorldOffset(FVector(0.f, 0.f, GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - OldHalfHeight));
	}

	USkeletalMesh* BodyMesh = HasAsset(Row.Mesh) ? Cast<USkeletalMesh>(Row.Mesh.TryLoad()) : nullptr;
	if (!BodyMesh && !Row.Mesh.IsNull())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %s has no mesh '%s' in the project yet, so it is the plain box"), *Spec.Id.ToString(), *Row.Mesh.ToString());
	}
	if (BodyMesh)
	{
		// A body borrowed from a hero or a mount, scaled and tinted.
		GetMesh()->SetSkeletalMesh(BodyMesh);
		GetMesh()->SetRelativeLocation(FVector(Row.MeshLocation.X, Row.MeshLocation.Y, Row.MeshLocation.Z - Row.CapsuleHalfHeight));
		GetMesh()->SetRelativeRotation(Row.MeshRotation);
		GetMesh()->SetRelativeScale3D(FVector(Row.Scale));
		// The engine glides a joined client's copy of a body after each word from the server, and while it glides it writes
		// the mesh's place and turn under the capsule anew on every frame, from the offsets it noted when the actor was
		// made: before this look, so the capsule's middle and no turn. The look tells it its own (demon-001-fix-1: on a
		// client the demon was drawn a quarter turn off his way for as long as he walked, and his standing feet slid the
		// whole way).
		CacheInitialMeshOffset(GetMesh()->GetRelativeLocation(), GetMesh()->GetRelativeRotation());
		UClass* AnimClass = HasAsset(Row.AnimClass) ? Row.AnimClass.TryLoadClass<UAnimInstance>() : nullptr;
		if (!AnimClass && HasAsset(Row.StandInAnimClass))
		{
			AnimClass = Row.StandInAnimClass.TryLoadClass<UAnimInstance>();
		}
		if (AnimClass)
		{
			GetMesh()->SetAnimInstanceClass(AnimClass);
		}
		// One of the kind's coats, or the mesh's own materials tinted.
		TArray<FSoftObjectPath> Coats = Row.Coats.FilterByPredicate([](const FSoftObjectPath& Path) { return HasAsset(Path); });
		// (Online a client wears the coat the server's body was given: CoatPick came with it.)
		CoatPick = Coats.IsValidIndex(CoatPick) ? CoatPick : (Coats.Num() > 0 ? FMath::RandHelper(Coats.Num()) : INDEX_NONE);
		UMaterialInterface* Coat = Coats.IsValidIndex(CoatPick) ? Cast<UMaterialInterface>(Coats[CoatPick].TryLoad()) : nullptr;
		if (Coat)
		{
			GetMesh()->SetMaterial(0, Coat);
		}
		else
		{
			for (int32 Index = 0; Index < GetMesh()->GetNumMaterials(); ++Index)
			{
				if (UMaterialInstanceDynamic* Material = GetMesh()->CreateDynamicMaterialInstance(Index))
				{
					Material->SetVectorParameterValue(TEXT("Tint"), Row.Tint);
					Material->SetVectorParameterValue(TEXT("Color"), Row.Tint);
				}
			}
		}
		StandInBody->SetVisibility(false);
		StandInNose->SetVisibility(false);

		// What it holds: a static mesh on a socket of the body, for good (a creature neither draws nor stows). The log
		// says it once per kind: "Creatures: <id> holds <mesh> on <socket>", or why a piece was left out.
		static const FName HeldTag(TEXT("BSHeld"));
		static TSet<FName> HeldSaid;
		for (UActorComponent* Old : GetComponentsByTag(UStaticMeshComponent::StaticClass(), HeldTag))
		{
			Old->DestroyComponent();
		}
		const bool bSayHeld = !HeldSaid.Contains(Row.Id);
		HeldSaid.Add(Row.Id);
		HeldPieces.Reset();
		// (The gear lane's block [/Script/BrokenSky.BSGearSettings] may say what this kind holds in the look's stead.)
		for (const FBSCreatureHeld& Piece : UBSGearSettings::HeldOf(Row.Id, Row.Held))
		{
			UStaticMesh* HeldMesh = HasAsset(Piece.Mesh) ? Cast<UStaticMesh>(Piece.Mesh.TryLoad()) : nullptr;
			const bool bSocket = GetMesh()->DoesSocketExist(Piece.Socket);
			if (!HeldMesh || !bSocket)
			{
				UE_CLOG(bSayHeld, LogBrokenSky, Display, TEXT("Creatures: %s holds nothing on %s: %s"), *Row.Id.ToString(), *Piece.Socket.ToString(),
					!HeldMesh ? *FString::Printf(TEXT("no mesh '%s' in the project yet"), *Piece.Mesh.ToString()) : *FString::Printf(TEXT("NO SUCH SOCKET on %s"), *BodyMesh->GetName()));
				continue;
			}
			UStaticMeshComponent* Held = NewObject<UStaticMeshComponent>(this);
			Held->ComponentTags.Add(HeldTag);
			Held->SetStaticMesh(HeldMesh);
			Held->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Held->SetGenerateOverlapEvents(false);
			Held->SetCanEverAffectNavigation(false);
			Held->SetupAttachment(GetMesh(), Piece.Socket);
			Held->SetRelativeTransform(Piece.bRest ? FTransform(Piece.RestRotation, Piece.RestLocation, FVector(Piece.Scale))
				: FTransform(Piece.Rotation, Piece.Location, FVector(Piece.Scale)));
			Held->RegisterComponent();
			if (Piece.bRest || Piece.AwayAfterShot > 0.f)
			{
				FHeldPiece& Kept = HeldPieces.AddDefaulted_GetRef();
				Kept.Piece = Held;
				Kept.bRest = Piece.bRest;
				Kept.GripLocation = Piece.Location;
				Kept.GripRotation = Piece.Rotation.Quaternion();
				Kept.RestLocation = Piece.RestLocation;
				Kept.RestRotation = Piece.RestRotation.Quaternion();
				Kept.RestSeconds = Piece.RestSeconds;
				Kept.GripSeconds = Piece.GripSeconds;
				Kept.AwayAfterShot = Piece.AwayAfterShot;
			}
			UE_CLOG(bSayHeld, LogBrokenSky, Display, TEXT("Creatures: %s holds %s on %s (at %s, turned %s, scale %.2f)"), *Row.Id.ToString(), *HeldMesh->GetName(), *Piece.Socket.ToString(),
				*Piece.Location.ToCompactString(), *Piece.Rotation.ToCompactString(), Piece.Scale * Row.Scale);
		}
		return;
	}

	// The plain box, standing on the ground, with a nose at the front.
	const FVector Size = Row.Size * Row.Scale;
	StandInBody->SetRelativeScale3D(Size / 100.f);
	StandInBody->SetRelativeLocation(FVector(0.f, 0.f, -Row.CapsuleHalfHeight + Size.Z * 0.5f));
	StandInNose->SetRelativeScale3D(FVector(0.22f, 0.4f, 0.3f));
	StandInNose->SetRelativeLocation(FVector(58.f, 0.f, 20.f));   // in the body's own space: 100 is its whole length
	if (UMaterialInstanceDynamic* Material = StandInBody->CreateDynamicMaterialInstance(0))
	{
		Material->SetVectorParameterValue(TEXT("Color"), Row.Tint);
	}
	if (UMaterialInstanceDynamic* Material = StandInNose->CreateDynamicMaterialInstance(0))
	{
		Material->SetVectorParameterValue(TEXT("Color"), Row.Tint * 0.45f);
	}
}

float ABSCreature::FeetHeight() const
{
	return static_cast<float>(GetActorLocation().Z) - GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
}

void ABSCreature::ApplySaving()
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	GetMesh()->VisibilityBasedAnimTickOption = (bSaving && Settings->bPoseOnlyWhenSeen) ? EVisibilityBasedAnimTickOption::OnlyTickPoseWhenRendered
		: EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	FBSAnimCost::Apply(GetMesh(), bSaving && Settings->bLowerPoseRateWhenFar);
	GetMesh()->SetCullDistance(bSaving ? Settings->CreatureDrawDistance : 0.f);
	if (!bSaving)
	{
		SetStandsStill(false);
		ApplyTier(ETier::Awake);
	}
}

void ABSCreature::SetStandsStill(bool bStill)
{
	if (bStandsStill != bStill)
	{
		bStandsStill = bStill;
		SwitchMovement();
	}
}

void ABSCreature::SwitchMovement()
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	const bool bMoved = bMoves;
	bMoves = !bStandsStill && Tier != ETier::Asleep;
	if (!bMoves && bMoved && HasAuthority() && RestsForThePlayers(GetWorld()))
	{
		// The last word the players' games get from here is "here, standing". With the speed it had (a runner that brakes, a
		// stroller) nothing would ever change again, and each game would carry its copy on with that speed for ever
		// (13 Dec 2026, online piece AA: a Furrowling ran 130 m through the land while the server's lay at rest).
		Move->StopMovementImmediately();
		ForceNetUpdate();
	}
	Move->SetComponentTickEnabled(bMoves && !bWalksOnly);
}

bool ABSCreature::IsEngaged() const
{
	switch (State)
	{
	case EBSCreatureState::Idle:
	case EBSCreatureState::Stroll:
	case EBSCreatureState::Watch:
		break;
	default:
		return true;   // Fight, Warn, Return, Run, Follow, Dead
	}
	return (Combat && Combat->IsInCombat()) || Followed.IsValid() || RushPhase != EBSRushPhase::None;
}

void ABSCreature::UpdateTier(const TArray<FVector>* Heroes, TArrayView<const FVector> Eyes)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	ETier Wanted = ETier::Awake;
	if (Heroes && bSaving && Settings->AwakeRadius > 0.f && !IsEngaged())
	{
		const FVector At = GetActorLocation();
		const double RadiusSquared = FMath::Square(static_cast<double>(Settings->AwakeRadius));
		const bool bHeroNear = Heroes->ContainsByPredicate([&](const FVector& Hero) { return FVector::DistSquared(Hero, At) <= RadiusSquared; });
		if (!bHeroNear)
		{
			bool bGoesOn = GetMesh()->WasRecentlyRendered(Settings->SeenSeconds);
			if (!bGoesOn && WalksForThePlayers(GetWorld()))
			{
				const double Seen = FMath::Square(static_cast<double>(Settings->ServerSeenRadius));
				bGoesOn = Eyes.ContainsByPredicate([&](const FVector& Eye) { return FVector::DistSquared(Eye, At) < Seen; });
			}
			// (One that falls comes down first: asleep it would hang in the air, and the stop would take its fall.)
			bGoesOn = bGoesOn || (GetCharacterMovement()->IsFalling() && RestsForThePlayers(GetWorld()));
			Wanted = bGoesOn ? ETier::Slow : ETier::Asleep;
		}
	}
	ApplyTier(Wanted);
}

void ABSCreature::ApplyTier(ETier NewTier)
{
	if (Tier == NewTier)
	{
		return;
	}
	Tier = NewTier;
	const bool bAsleep = NewTier == ETier::Asleep;
	if (bWalksOnly)
	{
		// In the middle of a step: the part of it that the players' games have shown by now, and no more.
		const float Gone = static_cast<float>(GetWorld()->GetTimeSeconds() - SteppedAt);
		if (bMoves && Gone > 0.001f)
		{
			StepLegs(FMath::Min(Gone, 0.5f));
		}
		ConsumeMovementInputVector();
	}
	bWalksOnly = NewTier == ETier::Slow && FBSNet::IsDedicatedServer(GetWorld());
	float Interval = NewTier == ETier::Slow ? UBSCombatSettings::Get()->SlowTickSeconds : 0.f;
	if (bWalksOnly)
	{
		// Each its own beat, a tenth more or less, so that those who were seen at the same look do not all step in one frame.
		Interval = UBSCombatSettings::Get()->ServerWalkSeconds * (0.9f + 0.2f * FMath::Frac(GetUniqueID() * 0.618034f));
	}
	// The interval and what is left of the old one together: woken from Slow it ticks this frame, not after 0.1 s.
	PrimaryActorTick.UpdateTickIntervalAndCoolDown(Interval);
	SetActorTickEnabled(!bAsleep);
	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->PrimaryComponentTick.UpdateTickIntervalAndCoolDown(Interval);
	if (FBSNet::IsDedicatedServer(GetWorld()))
	{
		GetMesh()->PrimaryComponentTick.UpdateTickIntervalAndCoolDown(bWalksOnly ? Interval : 0.f);
	}
	if (bWalksOnly)
	{
		SteppedAt = GetWorld()->GetTimeSeconds();
		StepWants = Move->Velocity;
		NearBodies.Reset();
		NearUnits.Reset();
		Move->MaxAcceleration = WalkAcceleration;
		if (bMoves && Move->IsMovingOnGround() && Move->MaxWalkSpeed > 0.f)
		{
			// It was walking: its next step goes on as the players' games show it until then.
			AddMovementInput(Move->Velocity.GetSafeNormal2D(), static_cast<float>(FMath::Min(Move->Velocity.Size2D() / Move->MaxWalkSpeed, 1.0)));
		}
	}
	if (NewTier == ETier::Awake)
	{
		StillLookLeft = 0.f;   // its next brain tick asks again whether it may stand still with a hero this near
	}
	SwitchMovement();
	if (Combat)
	{
		Combat->PrimaryComponentTick.UpdateTickIntervalAndCoolDown(Interval);
		Combat->SetComponentTickEnabled(!bAsleep && !bWalksOnly);
	}
	// Asleep its skeleton is not posed at all; drawn again, the subsystem's next look wakes it within a quarter second.
	GetMesh()->SetComponentTickEnabled(!bAsleep);
}

void ABSCreature::SetState(EBSCreatureState NewState)
{
	if (State == NewState)
	{
		return;
	}
	State = NewState;
	// Anything that engages it wakes it at once, whatever its tier.
	if (Tier != ETier::Awake && IsEngaged())
	{
		ApplyTier(ETier::Awake);
	}
	// Anything but standing needs its legs at once.
	if (NewState != EBSCreatureState::Idle && NewState != EBSCreatureState::Watch && NewState != EBSCreatureState::Dead)
	{
		SetStandsStill(false);
	}
	// On a run it stops at an edge (a cliff, the rift) and does not go over; chasing someone it goes where they went.
	GetCharacterMovement()->bCanWalkOffLedges = NewState != EBSCreatureState::Run;
	// What the body shows while it stands: grazing at rest (head up for a while after a run), head up when it watches or warns.
	const bool bAlert = NewState == EBSCreatureState::Watch || NewState == EBSCreatureState::Warn || (NewState == EBSCreatureState::Idle && WaryLeft > 0.f);
	SetStance(bAlert ? StanceAlert : NewState == EBSCreatureState::Idle ? StanceGraze : StanceIdle);
	if (UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this))
	{
		System->Note(FString::Printf(TEXT("%s: %s (%.0f cm from home)"), *Spec.Name, StateWord(NewState), FVector::Dist2D(GetActorLocation(), HomePoint)));
	}
	OnStateChanged.Broadcast(this, NewState);
}

float ABSCreature::NoticeRadius(float Base, const UBSCombatComponent* Hero) const
{
	// A hero of a lower level is noticed from further away, one of a higher level from nearer.
	const float PerLevel = UBSCombatSettings::Get()->NoticePerLevel;
	return Base * FMath::Clamp(1.f + PerLevel * (Spec.Level - Hero->GetLevel()), 0.5f, 1.5f);
}

void ABSCreature::Engage(UBSCombatComponent* Target)
{
	if (!Target || Target->IsDead() || State == EBSCreatureState::Dead || State == EBSCreatureState::Return || !Spec.bHasAttack || bScriptHeld)
	{
		return;
	}
	// One hero's own fights only him and what is his, and nothing that is not his fights it (a crew's call, a test's word).
	if (Combat && !Combat->IsThereFor(Target))
	{
		return;
	}
	// Nothing begins a fight with the player's hero while a loading screen or the title hides the world (the playtest,
	// 22 Nov 2026); one already fighting him goes on, its blows and abilities held until the screen lifts.
	if (FBSShelter::Shelters(Target) && !(State == EBSCreatureState::Fight && Foe.Get() == Target))
	{
		return;
	}
	const bool bNewFight = State != EBSCreatureState::Fight;
	Foe = Target;
	bAtFoe = false;
	bAtWait = false;
	FoeStalledFor = 0.f;
	HeldShortLeft = 0.f;
	WaterHeldFor = 0.f;
	SightLookLeft = 0.f;
	UnseenFor = 0.f;
	if (bNewFight)
	{
		FightSeconds = 0.f;
	}
	// The design's fairness: only so many fight one hero at once. Whoever comes after them waits its turn.
	bEngages = MayEngage(Target);
	bBites = bEngages && MayBite(Target);
	EngageLookLeft = 0.25f;
	Combat->SetTarget(Target);
	Combat->TouchCombat();
	SetState(EBSCreatureState::Fight);
	UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this);
	if (!bEngages && System)
	{
		System->Note(FString::Printf(TEXT("%s waits its turn at %s: %d are at him already"), *Spec.Name, *Target->GetUnitName(), CountEngagers(Target)));
	}
	else if (!bBites && System)
	{
		System->Note(FString::Printf(TEXT("%s keeps its distance from %s: %d bite him already (%d engage him, %d may)"), *Spec.Name, *Target->GetUnitName(), CountEngagers(Target, true), CountEngagers(Target),
			MaxEngagersOverride >= 0 ? MaxEngagersOverride : UBSCombatSettings::Get()->MaxEngagers));
	}
	// One of a pair calls the other.
	ABSCreature* Other = (bNewFight && Spec.bPairs) ? Mate.Get() : nullptr;
	if (Other && (Other->State == EBSCreatureState::Idle || Other->State == EBSCreatureState::Stroll || Other->State == EBSCreatureState::Warn || Other->State == EBSCreatureState::Watch)
		&& FVector::DistSquared2D(Other->GetActorLocation(), GetActorLocation()) <= FMath::Square(static_cast<double>(UBSCombatSettings::Get()->PairCallDistance)))
	{
		if (System)
		{
			System->Note(FString::Printf(TEXT("%s calls its mate"), *Spec.Name));
		}
		Other->Engage(Target);
	}
	if (bNewFight)
	{
		// A howl is over the moment a fight begins.
		HowlDelay = -1.f;
		HowlLeft = 0.f;
	}
	// One of a pack calls the rest of its camp (wolf-001): the two or three of a camp fight together, and the fairness
	// rule above still says which of them bites. Only the one that began calls: a mate it calls does not call on in its
	// turn, so the call reaches no further than PackCallDistance from the first.
	static bool bPackCalling = false;
	const UBSCreatureSubsystem* Pack = (bNewFight && Spec.bPack && !bPackCalling) ? UBSCreatureSubsystem::Get(this) : nullptr;
	if (Pack)
	{
		TGuardValue<bool> Calling(bPackCalling, true);
		TArray<ABSCreature*> Mates;
		Pack->GetCampMates(this, Mates);
		int32 Called = 0;
		const double Reach = FMath::Square(static_cast<double>(UBSCombatSettings::Get()->PackCallDistance));
		for (ABSCreature* Each : Mates)
		{
			if ((Each->State == EBSCreatureState::Idle || Each->State == EBSCreatureState::Stroll || Each->State == EBSCreatureState::Warn || Each->State == EBSCreatureState::Watch)
				&& FVector::DistSquared2D(Each->GetActorLocation(), GetActorLocation()) <= Reach)
			{
				Each->Engage(Target);
				Called += Each->State == EBSCreatureState::Fight ? 1 : 0;
			}
		}
		if (Called > 0 && System)
		{
			System->Note(FString::Printf(TEXT("%s calls its pack: %d more come for %s"), *Spec.Name, Called, *Target->GetUnitName()));
		}
	}
}

void ABSCreature::AskHowl(float Delay)
{
	if (!Spec.bHowls || State == EBSCreatureState::Dead || State == EBSCreatureState::Fight || State == EBSCreatureState::Return || HowlLeft > 0.f)
	{
		return;
	}
	HowlDelay = FMath::Max(Delay, 0.f);
	ApplyTier(ETier::Awake);
}

bool ABSCreature::TickHowl(float DeltaSeconds)
{
	if (State == EBSCreatureState::Fight || State == EBSCreatureState::Return || State == EBSCreatureState::Dead || State == EBSCreatureState::Run || Followed.IsValid())
	{
		HowlDelay = -1.f;
		HowlLeft = 0.f;
		return false;
	}
	if (HowlLeft > 0.f)
	{
		HowlLeft -= DeltaSeconds;
		return true;   // it stands and howls
	}
	HowlDelay -= DeltaSeconds;
	if (HowlDelay >= 0.f)
	{
		return false;
	}
	HowlDelay = -1.f;
	GetCharacterMovement()->StopMovementImmediately();
	if (State == EBSCreatureState::Stroll || State == EBSCreatureState::Warn)
	{
		SetState(EBSCreatureState::Idle);
	}
	SetStance(StanceIdle);
	IBSActionAnimator* Beast = Cast<IBSActionAnimator>(GetMesh()->GetAnimInstance());
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const bool bClip = !HowlClip.IsNone() && Beast && Beast->HasClip(HowlClip);
	HowlLeft = bClip && HowlClipSeconds > 0.f ? HowlClipSeconds : Settings->HowlSeconds;
	if (bClip)
	{
		PlayBeastClip(Beast, HowlClip, 0.25f, 0.35f, HowlLeft);
	}
	++HowlCount;
	IdleLeft = FMath::Max(IdleLeft, HowlLeft + 1.f);
	if (UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this))
	{
		System->Note(FString::Printf(TEXT("%s howls at x=%.0f y=%.0f (%s, %.1f s)"), *Spec.Name, GetActorLocation().X, GetActorLocation().Y, bClip ? *HowlClip.ToString() : TEXT("no clip"), HowlLeft));
	}
	return true;
}

void ABSCreature::GoHome()
{
	EndRush();
	EndAbility();
	for (FBSCreatureAbility& Ability : Abilities)
	{
		Ability.CooldownLeft = 0.f;   // the next fight opens with its rush, its spit or its lunge again
	}
	FightSeconds = 0.f;
	bEngages = true;
	bBites = true;
	bAtWait = false;
	WaterHeldFor = 0.f;
	bSeesFoe = true;
	SightLookLeft = 0.f;
	UnseenFor = 0.f;
	Foe = nullptr;
	Harm.Reset();
	Combat->ClearTarget();
	Combat->CancelCast();
	Combat->SetUntouchable(true);
	SetState(EBSCreatureState::Return);
}

// ------------------------------------------------------------------------------------------------ abilities with a tell

FName ABSCreature::GetAbilityId() const
{
	return (Abilities.IsValidIndex(ActiveAbility) && (RushPhase != EBSRushPhase::None || AbilityPhase != EBSRushPhase::None)) ? Abilities[ActiveAbility].Row.Id : FName();
}

uint8 ABSCreature::GetAbilityBlows(FName AbilityId) const
{
	const int32 Index = Abilities.IndexOfByPredicate([AbilityId](const FBSCreatureAbility& Each) { return Each.Row.Id == AbilityId; });
	return AbilityBlows.IsValidIndex(Index) ? AbilityBlows[Index] : 0;
}

bool ABSCreature::BeginAbility(int32 Index, UBSCombatComponent* Target)
{
	if (!Abilities.IsValidIndex(Index) || !Target)
	{
		return false;
	}
	FBSCreatureAbility& Ability = Abilities[Index];
	if (!Combat->BeginTell(Ability.Row.Id, Ability.Name, Ability.TellSeconds, Target))
	{
		return false;
	}
	// It stops and shows what is coming: its clip where its body has one (a rush's clip is the tell alone, the
	// others carry the blow and the moment after as well), else a stance.
	GetCharacterMovement()->StopMovementImmediately();
	const bool bRush = Ability.Row.Kind == EBSAbilityKind::Rush;
	IBSActionAnimator* Beast = Cast<IBSActionAnimator>(GetMesh()->GetAnimInstance());
	// (A clip that ends with the blow waits: TickAbility begins it.)
	AbilityClipLeft = (!bRush && Beast && !Ability.Clip.IsNone() && Ability.ClipDelay > 0.f && Beast->HasClip(Ability.Clip)) ? Ability.ClipDelay : -1.f;
	const bool bPlays = AbilityClipLeft < 0.f && Beast && !Ability.Clip.IsNone()
		&& PlayBeastClip(Beast, Ability.Clip, 0.05f, bRush ? 0.1f : 0.2f, bRush ? Ability.TellSeconds : FMath::Max(Ability.ClipSeconds, Ability.TellSeconds + Ability.HitDelay));
	SetStance((bPlays || AbilityClipLeft >= 0.f || Ability.Row.TellStance.IsNone()) ? StanceIdle : Ability.Row.TellStance);
	ActiveAbility = Index;
	Ability.CooldownLeft = Ability.Row.Cooldown;
	if (bRush)
	{
		RushPhase = EBSRushPhase::Tell;
		return true;
	}
	AbilityPhase = EBSRushPhase::Tell;
	AbilityPhaseLeft = 0.f;
	// (Its clip, begun just now, runs on by this frame's time when the body is posed, later in this frame (the body's
	// tick comes after this one, InitCreature): the ability's clock counts the frame too, or its blow would land the
	// frame after its clip shows it.)
	AbilityElapsed = GetWorld() ? GetWorld()->GetDeltaSeconds() : 0.f;
	AbilityAim = Target->GetUnitLocation();
	// A sweep: through the tell it turns its nose from its target, so that he is behind its shoulder when the tail comes.
	AbilityYaw = static_cast<float>((AbilityAim - GetActorLocation()).Rotation().Yaw) - Ability.Row.TurnAway;
	if (Ability.Row.Kind == EBSAbilityKind::Ring)
	{
		// The ring is on the ground for as long as the tell: whoever draws it hears of it now.
		if (UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this))
		{
			System->OnGroundEffect.Broadcast(Combat, Ability.Row.Id, FVector(GetActorLocation().X, GetActorLocation().Y, FeetHeight()), Ability.Row.Reach, Ability.TellSeconds + Ability.HitDelay);
		}
	}
	return true;
}

void ABSCreature::SetScriptHeld(bool bHeld)
{
	if (bScriptHeld == bHeld)
	{
		return;
	}
	bScriptHeld = bHeld;
	ApplyTier(ETier::Awake);
	if (bHeld)
	{
		EndRush();
		EndAbility();
		AbilityWaitLeft = 0.f;
		if (GetCharacterMovement())
		{
			GetCharacterMovement()->StopMovementImmediately();
		}
	}
}

bool ABSCreature::BeginRushTell(UBSCombatComponent* Target)
{
	return BeginAbility(ActiveAbility, Target);
}

void ABSCreature::EndAbility()
{
	if (AbilityPhase == EBSRushPhase::None)
	{
		return;
	}
	if (AbilityPhase == EBSRushPhase::Tell)
	{
		Combat->CancelCast();
	}
	AbilityPhase = EBSRushPhase::None;
	AbilityClipLeft = -1.f;
	SetStance(StanceIdle);
}

void ABSCreature::CallCrew(const FBSCreatureAbility& Ability, UBSCombatComponent* Target)
{
	UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this);
	const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	if (!System || !Creatures || !Target)
	{
		return;
	}
	// Those of its crew that live near and do not strike her target already: the nearest first. One that stood by
	// (it waited its turn, or had not seen him) comes; the first of them go in beside her whatever the turn rule says.
	TArray<ABSCreature*> Round;
	Creatures->GetCreaturesNear(GetActorLocation(), Ability.Row.Reach, Round);
	int32 Came = 0;
	int32 Strike = 0;
	FString Names;
	for (ABSCreature* Other : Round)
	{
		if (Came >= Ability.Row.CallCount)
		{
			break;
		}
		if (Other == this || !Ability.Row.Calls.Contains(Other->Spec.Id) || Other->State == EBSCreatureState::Dead || Other->State == EBSCreatureState::Return || !Other->Spec.bHasAttack
			|| (Other->State == EBSCreatureState::Fight && Other->Foe.Get() == Target && Other->bBites))
		{
			continue;
		}
		const float Away = static_cast<float>(FVector::Dist2D(Other->GetActorLocation(), GetActorLocation()));
		Other->Engage(Target);
		if (Other->State != EBSCreatureState::Fight)
		{
			continue;
		}
		if (Strike < Ability.Row.CallBiters)
		{
			++Strike;
			Other->bEngages = true;
			Other->bBites = true;
			Other->bAtWait = false;
			Other->SetStance(StanceIdle);
		}
		Names += FString::Printf(TEXT("%s%s (%.0f cm off%s)"), Came > 0 ? TEXT(", ") : TEXT(""), *Other->Spec.Name, Away, Other->bBites ? TEXT(", goes in") : Other->bEngages ? TEXT(", keeps its distance") : TEXT(", waits its turn"));
		++Came;
	}
	System->Note(Came > 0
		? FString::Printf(TEXT("%s's %s: %d of the crew answer and fight %s: %s"), *Spec.Name, *Ability.Name, Came, *Target->GetUnitName(), *Names)
		: FString::Printf(TEXT("%s's %s: nobody of the crew is left within %.0f cm to answer"), *Spec.Name, *Ability.Name, Ability.Row.Reach));
}

bool ABSCreature::StrikesFromAfar() const
{
	return Spec.Attack.Range > UBSCombatSettings::Get()->MeleeRangeMax;
}

bool ABSCreature::TickKeepOff(UBSCombatComponent* Target, float TargetDistance, float DeltaSeconds)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	if (Spec.Attack.Range <= Settings->MeleeRangeMax || !Target)
	{
		return false;
	}
	const float Far = FMath::Max(Spec.Attack.Range * 0.8f, 40.f);
	const bool bWasBacking = bBacking;
	bBacking = false;
	if (!bBites)
	{
		// Not its turn to shoot at will: it stays at its own distance (it does not come to the waiting ring, into a
		// sword's reach) and faces him; one that engages him has its aimed shot from there.
		if (TargetDistance > Far)
		{
			MoveTowards(Target->GetUnitLocation(), Spec.RunSpeed, 5.f, DeltaSeconds);
			bAtWait = false;
			return true;
		}
		bAtWait = true;
		if (!bEngages && Stance != StanceAlert)
		{
			SetStance(StanceAlert);
		}
	}
	else
	{
		// It stands for its shot, and a moment after it.
		if (Combat->IsCasting() || Combat->CanUseSkill(1) == EBSSkillResult::Started)
		{
			ShotStandLeft = Settings->RangedShotStandSeconds;
			return false;
		}
		ShotStandLeft -= DeltaSeconds;
		if (ShotStandLeft > 0.f || TargetDistance > Far)
		{
			return false;
		}
	}
	// Between its shots: a step back from one who has come near, while it has room behind it.
	TurnTowards(Target->GetUnitLocation(), DeltaSeconds);
	if (Settings->RangedKeepOff <= 0.f || TargetDistance >= Settings->RangedKeepOff || TargetDistance < Settings->RangedCornered || Combat->IsRooted())
	{
		return true;
	}
	BackLookLeft -= DeltaSeconds;
	if (BackLookLeft <= 0.f)
	{
		BackLookLeft = 0.2f;
		const FVector Here = GetActorLocation();
		const FVector Behind = Here - GetActorForwardVector() * (BodyBack + 120.f);
		bBackRoom = FVector::DistSquared2D(Behind, HomePoint) <= FMath::Square(Spec.BackRoom > 0.f ? Spec.BackRoom : Settings->RangedBackRoom);
		if (bBackRoom)
		{
			// Ground behind it, at about the height of its feet: not a ledge's edge, not a wall.
			FHitResult Hit;
			const FCollisionQueryParams Params(TEXT("BSCreatureBack"), false, this);
			const float Feet = FeetHeight();
			const bool bGround = GetWorld()->LineTraceSingleByObjectType(Hit, FVector(Behind.X, Behind.Y, Feet + 150.f), FVector(Behind.X, Behind.Y, Feet - Settings->RangedBackDrop), FCollisionObjectQueryParams(ECC_WorldStatic), Params);
			const UBSMoveSubsystem* Water = UBSMoveSubsystem::Get(this);
			bBackRoom = bGround && Hit.ImpactPoint.Z < Feet + 60.f && !(Water && Settings->CreatureDeepWater > 0.f && Water->IsDeepAt(Behind, Settings->CreatureDeepWater));
		}
	}
	if (bBackRoom)
	{
		bBacking = true;
		if (!bWasBacking)
		{
			if (UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this))
			{
				System->Note(FString::Printf(TEXT("%s steps back from %s, who is %.0f cm from it"), *Spec.Name, *Target->GetUnitName(), TargetDistance));
			}
		}
		GetCharacterMovement()->MaxWalkSpeed = Spec.RunSpeed * Settings->RangedBackSpeedShare * Combat->GetSpeedShare();
		AddMovementInput(-GetActorForwardVector(), 1.f);
	}
	return true;
}

void ABSCreature::TickAbility(UBSCombatComponent* Target, float DeltaSeconds)
{
	if (!Abilities.IsValidIndex(ActiveAbility))
	{
		EndAbility();
		return;
	}
	const FBSCreatureAbility& Ability = Abilities[ActiveAbility];
	AbilityElapsed += DeltaSeconds;
	// A clip that ends with the blow is begun when its time has come (in the tell, or in the moment before the blow).
	if (AbilityClipLeft >= 0.f && AbilityPhase != EBSRushPhase::Recover)
	{
		AbilityClipLeft -= DeltaSeconds;
		if (AbilityClipLeft <= 0.f)
		{
			AbilityClipLeft = -1.f;
			if (IBSActionAnimator* Beast = Cast<IBSActionAnimator>(GetMesh()->GetAnimInstance()))
			{
				PlayBeastClip(Beast, Ability.Clip, 0.1f, 0.2f, Ability.ClipSeconds);
			}
		}
	}
	if (AbilityPhase == EBSRushPhase::Tell)
	{
		if (Ability.Row.Kind == EBSAbilityKind::Sweep)
		{
			SetActorRotation(FRotator(0.f, FMath::FixedTurn(static_cast<float>(GetActorRotation().Yaw), AbilityYaw, TurnRate * DeltaSeconds), 0.f));
		}
		else if (Ability.Row.Kind == EBSAbilityKind::Spit)
		{
			// (No line shows the aim since ground-001, 3 Dec 2026. The aimed shot is told by the ring under its target and the
			// glint at the weapon.)
			TurnTowards(Target->GetUnitLocation(), DeltaSeconds);
		}
		if (Combat->ConsumeTellDone())
		{
			// A spit goes to where its target stands now; whoever has left that place by the time it lands is missed.
			AbilityAim = Target->GetUnitLocation();
			AbilityPhase = EBSRushPhase::Rush;
			// The blow lands by the ability's own clock, which began with its clip: the tell's end is heard a frame late
			// and the moment before the blow would begin a frame later still, so the blow came up to two frames after
			// the frame its clip shows it on (the demon's foot was down before his stomp struck; demon-001-fix-1).
			AbilityPhaseLeft = Ability.Clip.IsNone() ? Ability.HitDelay : FMath::Max(Ability.TellSeconds + Ability.HitDelay - AbilityElapsed, 0.f);
		}
		else if (!Combat->IsCasting())
		{
			EndAbility();   // the tell was broken
			return;
		}
		if (AbilityPhase != EBSRushPhase::Rush || AbilityPhaseLeft > 0.f)
		{
			return;
		}
	}
	else
	{
		AbilityPhaseLeft -= DeltaSeconds;
	}
	if (AbilityPhaseLeft > 0.f)
	{
		return;
	}
	if (AbilityPhase == EBSRushPhase::Rush)
	{
		// (Its index and its id taken before the blow: a death it deals sets off others' code. The kind's abilities are
		// made once, at InitCreature; the count goes up only while that index still holds the same ability.)
		const int32 Struck = ActiveAbility;
		const FName StruckId = Ability.Row.Id;
		StrikeAbility(Ability, Target);
		if (AbilityBlows.Num() != Abilities.Num())
		{
			AbilityBlows.SetNumZeroed(Abilities.Num());
		}
		if (AbilityBlows.IsValidIndex(Struck) && Abilities[Struck].Row.Id == StruckId)
		{
			++AbilityBlows[Struck];   // (a count that wraps: whoever shows the blow takes each change for one blow)
		}
		// A blow that lands holds both bodies from this very frame (the row's hit_stop_ms), before this frame's pose is
		// made: the body's own tick, later in this frame, then moves the clip on by almost nothing, and the body was held
		// in the pose of the frame before (the demon's foot hung over the floor while his stomp's ring of fire spread
		// under it; demon-001-fix-1). So the clip is brought to where this frame shows it without a hold, less what the
		// body's tick will still add at its rate now: under a hold that is the blow's own moment or just past it; with
		// no hold (a blow that struck nobody, a shot let fly) it is where the clip is already, and nothing is skipped.
		if (!Ability.Clip.IsNone())
		{
			if (IBSActionAnimator* Beast = Cast<IBSActionAnimator>(GetMesh()->GetAnimInstance()))
			{
				const float* Found = ClipRates.Find(Ability.Clip);
				const float Rate = Found ? *Found : 1.f;
				const float Shown = FMath::Max(AbilityElapsed - FMath::Max(Ability.ClipDelay, 0.f), 0.f) * Rate;   // (no delay: -1)
				Beast->BringClipTo(Ability.Clip, Shown - DeltaSeconds * Rate * GetMesh()->GlobalAnimRateScale);
			}
		}
		AbilityPhase = EBSRushPhase::Recover;
		AbilityPhaseLeft = Ability.Row.RecoverSeconds;
		if (Ability.Row.bOnce)
		{
			Abilities[ActiveAbility].CooldownLeft = 1.e9f;   // done to its end: not again in this fight (GoHome clears it)
		}
		return;
	}
	AbilityPhase = EBSRushPhase::None;
}

void ABSCreature::StrikeAbility(const FBSCreatureAbility& Ability, UBSCombatComponent* Target)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this);
	if (!System)
	{
		return;
	}
	const FVector Here = GetActorLocation();
	if (Ability.Row.Kind == EBSAbilityKind::Spit)
	{
		// From its snout, straight through where its target stood, a little further and never beyond its reach.
		FVector From = Here + GetActorForwardVector() * BodyFront + FVector(0.f, 0.f, GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * Ability.Row.LaunchHeightShare);
		if (!Ability.Row.LaunchSocket.IsNone() && GetMesh() && GetMesh()->DoesSocketExist(Ability.Row.LaunchSocket))
		{
			From = GetMesh()->GetSocketLocation(Ability.Row.LaunchSocket);   // from its hand (the demon's fireball)
		}
		const float Way = static_cast<float>(FVector::Dist(From, AbilityAim));
		System->LaunchAimed(Combat, Target, Ability.Row.Id, From, AbilityAim, Ability.Row.ProjectileSpeed, FMath::Min(Way + 300.f, FMath::Max(Ability.Row.Reach, Way)), Ability.Row.DamageFactor);
		HeldShotLeaves();   // the bolt on the crossbow goes with the dart (the gear lane's)
		System->Note(FString::Printf(TEXT("%s %s (%s) at where %s stands, %.0f cm away"), *Spec.Name, Ability.Row.bClipEndsWithBlow ? TEXT("shoots") : TEXT("spits"), *Ability.Name, *Target->GetUnitName(), Way));
		return;
	}
	if (Ability.Row.Kind == EBSAbilityKind::Call)
	{
		CallCrew(Ability, Target);
		return;
	}
	// A sweep, a swing or a ring: every hero near enough; for a sweep behind or beside it as it stands now, for a swing in front of it.
	const bool bSwing = Ability.Row.Kind == EBSAbilityKind::Swing;
	TArray<UBSCombatComponent*> Near;
	System->GetHostilesNear(Combat, Ability.Row.Reach + BodyFront + BodyBack, Near);
	const FVector Behind = bSwing ? GetActorForwardVector() : -GetActorForwardVector();
	const float Arc = FMath::Cos(FMath::DegreesToRadians(Ability.Row.ArcDegrees * 0.5f));
	int32 Struck = 0;
	FString Names;
	for (UBSCombatComponent* Unit : Near)
	{
		if (Unit->GetFaction() != EBSFaction::Heroes)
		{
			continue;   // not the horse that grazes beside it
		}
		const FVector To = Unit->GetUnitLocation() - Here;
		if (FMath::Abs(static_cast<float>(To.Z)) > 2.f * Settings->ApartHeight || static_cast<float>(To.Size2D()) - Unit->GetBodyReach() > Ability.Row.Reach)
		{
			continue;
		}
		if ((Ability.Row.Kind == EBSAbilityKind::Sweep || bSwing) && static_cast<float>(FVector::DotProduct(To.GetSafeNormal2D(), Behind)) < Arc)
		{
			continue;   // in front of it: the tail does not come there (a swing: behind or beside it, where the pick does not come)
		}
		Combat->StrikeFor(Unit, Ability.Row.DamageFactor, Ability.Row.Id);
		Names += (Struck++ > 0 ? TEXT(", ") : TEXT("")) + Unit->GetUnitName();
	}
	System->Note(FString::Printf(TEXT("%s's %s (%s, %.0f cm): %s"), *Spec.Name, *Ability.Name, bSwing ? TEXT("an arc in front of it") : Ability.Row.Kind == EBSAbilityKind::Sweep ? TEXT("an arc behind it") : TEXT("a ring round it"), Ability.Row.Reach,
		Struck > 0 ? *FString::Printf(TEXT("it strikes %s"), *Names) : TEXT("it strikes nobody, all had left it")));
	if (Struck == 0)
	{
		System->NoteMiss(Combat, Target, Ability.Row.Id, EBSMissKind::Miss);
	}
}

bool ABSCreature::GetDodge(const UBSCombatComponent* Unit, FVector& OutWay, bool* bOutEitherSide) const
{
	OutWay = FVector::ZeroVector;
	bool bEither = false;
	ON_SCOPE_EXIT
	{
		if (bOutEitherSide)
		{
			*bOutEitherSide = bEither;
		}
	};
	if (!Unit || Unit->IsDead() || State != EBSCreatureState::Fight || !Abilities.IsValidIndex(ActiveAbility))
	{
		return false;
	}
	const FBSCreatureAbility& Ability = Abilities[ActiveAbility];
	FVector To = Unit->GetUnitLocation() - GetActorLocation();
	To.Z = 0.0;
	const float Away = static_cast<float>(To.Size());
	const FVector Out = Away > 1.f ? To / Away : -GetActorForwardVector();
	const bool bMeant = Foe.Get() == Unit;
	// Sideways out of a line: to the side he is on already; on the line itself always the same side for the same two.
	auto Sideways = [this, Unit, &To, &bEither](const FVector& Line)
	{
		const FVector Side(-Line.Y, Line.X, 0.0);
		const double Off = FVector::DotProduct(To, Side);
		bEither = FMath::Abs(Off) <= 60.0;
		const bool bLeft = FMath::Abs(Off) > 20.0 ? Off > 0.0 : ((Unit->GetUniqueID() ^ GetUniqueID()) & 1u) != 0u;
		return bLeft ? Side : -Side;
	};
	if (Ability.Row.Kind == EBSAbilityKind::Rush)
	{
		if (RushPhase == EBSRushPhase::Tell && bMeant && Combat->GetCastShare() >= 0.5f)
		{
			OutWay = Sideways(Out);
			return true;
		}
		if (RushPhase == EBSRushPhase::Rush)
		{
			const double Along = FVector::DotProduct(To, RushDirection);
			const double Off = FMath::Abs(FVector::DotProduct(To, FVector(-RushDirection.Y, RushDirection.X, 0.0)));
			if (Along > -100.0 && Off < BodyHalfWidth + Unit->GetBodyReach() + 80.f)
			{
				OutWay = Sideways(RushDirection);
				return true;
			}
		}
		return false;
	}
	if (AbilityPhase == EBSRushPhase::None || Ability.Row.Kind == EBSAbilityKind::Call)
	{
		return false;   // (a call strikes nobody: the answer to it is a stun, or to fight on)
	}
	if (Ability.Row.Kind == EBSAbilityKind::Swing)
	{
		// The arc in front of it as it stands (it does not turn through the tell), a little wider and longer than the
		// blow so that he does not stop on its edge: straight away from it, or, for one who stands near the arc's
		// side already, round to that side and behind it.
		if (AbilityPhase == EBSRushPhase::Recover || Away - Unit->GetBodyReach() > Ability.Row.Reach + 60.f)
		{
			return false;
		}
		const FVector Ahead = GetActorForwardVector();
		const double Front = FVector::DotProduct(Out, Ahead);
		const double Edge = FMath::Cos(FMath::DegreesToRadians(FMath::Min(Ability.Row.ArcDegrees * 0.5f + 15.f, 180.f)));
		if (Front < Edge)
		{
			return false;
		}
		const double Near = FMath::Cos(FMath::DegreesToRadians(FMath::Max(Ability.Row.ArcDegrees * 0.5f - 25.f, 0.f)));
		if (Ability.Row.ArcDegrees < 140.f && Front < Near)
		{
			const FVector Side(-Ahead.Y, Ahead.X, 0.0);
			OutWay = FVector::DotProduct(Out, Side) >= 0.0 ? Side : -Side;
			return true;
		}
		OutWay = Out;
		return true;
	}
	if (Ability.Row.Kind == EBSAbilityKind::Spit)
	{
		// From the tell's last part until the ember has landed (the moment after the throw).
		if (!bMeant || (AbilityPhase == EBSRushPhase::Tell && Combat->GetCastShare() < 0.6f))
		{
			return false;
		}
		OutWay = Sideways(Out);
		return true;
	}
	if (AbilityPhase == EBSRushPhase::Recover || Away - Unit->GetBodyReach() > Ability.Row.Reach + 60.f)
	{
		return false;
	}
	if (Ability.Row.Kind == EBSAbilityKind::Sweep)
	{
		// Where the tail will come: behind it as it will stand when the tell is over. Well in front of that he is safe.
		const FVector WillFace = FRotator(0.f, AbilityYaw, 0.f).Vector();
		if (FVector::DotProduct(Out, -WillFace) < -0.25)
		{
			return false;
		}
	}
	OutWay = Out;
	return true;
}

// ------------------------------------------------------------------------------------------------ its turn at a hero

int32 ABSCreature::CountEngagers(const UBSCombatComponent* Target, bool bBitersOnly) const
{
	int32 Count = 0;
	const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	if (Creatures && Target)
	{
		TArray<ABSCreature*> Round;
		// Wherever they are: one called from the far side of its ground counts from the moment it sets out.
		Creatures->GetCreaturesNear(Target->GetUnitLocation(), 30000.f, Round);
		for (const ABSCreature* Other : Round)
		{
			Count += (Other != this && Other->State == EBSCreatureState::Fight && Other->bEngages && (Other->bBites || !bBitersOnly) && Other->Foe.Get() == Target) ? 1 : 0;
		}
	}
	return Count;
}

bool ABSCreature::MayEngage(const UBSCombatComponent* Target) const
{
	const int32 Most = MaxEngagersOverride >= 0 ? MaxEngagersOverride : UBSCombatSettings::Get()->MaxEngagers;
	return Most <= 0 || Spec.bNamed || !Target || Target->GetFaction() != EBSFaction::Heroes || CountEngagers(Target) < Most;
}

bool ABSCreature::MayBite(const UBSCombatComponent* Target) const
{
	// A test that takes the limit off takes this one off with it.
	const int32 Most = MaxEngagersOverride == 0 ? 0 : UBSCombatSettings::Get()->MaxMeleeAttackers;
	return Most <= 0 || Spec.bNamed || !Target || Target->GetFaction() != EBSFaction::Heroes || CountEngagers(Target, true) < Most;
}

void ABSCreature::TickWaiting(UBSCombatComponent* Target, float DeltaSeconds)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const FVector There = Target->GetUnitLocation();
	const FVector Here = GetActorLocation();
	FVector Off = (Here - There).GetSafeNormal2D();
	if (Off.IsNearlyZero())
	{
		Off = -GetActorForwardVector();
	}
	const float Ring = Settings->EngageWaitDistance + BodyFront + Target->GetBodyReach();
	// One of a pack does not stand at its place: it circles him on the ring, now one way, now the other (wolf-001, "one
	// circling while one bites"). Its place is always a little ahead of it round the ring, so it walks round him.
	if (Spec.bPack && Settings->CircleSpeed > 0.f)
	{
		CircleTurnLeft -= DeltaSeconds;
		if (CircleTurnLeft <= 0.f)
		{
			CircleTurnLeft = FMath::FRandRange(Settings->CircleTurnMinSeconds, FMath::Max(Settings->CircleTurnMaxSeconds, Settings->CircleTurnMinSeconds));
			CircleSign = FMath::RandBool() ? 1.f : -1.f;
		}
		const float Out = static_cast<float>(FVector::Dist2D(Here, There));
		const float Lead = FMath::Clamp(Settings->CircleSpeed / FMath::Max(Ring, 100.f), 0.1f, 0.6f);   // about a second ahead, in radians
		const FVector Ahead = Off.RotateAngleAxis(FMath::RadiansToDegrees(Lead) * CircleSign, FVector::UpVector);
		const FVector Round = FVector(There.X, There.Y, Here.Z) + Ahead * Ring;
		// Far off the ring it comes in at its run; on it, at the circling pace.
		const float Pace = FMath::Abs(Out - Ring) > 250.f
			? FMath::Clamp(FMath::Sqrt(2.f * GetCharacterMovement()->BrakingDecelerationWalking * FMath::Abs(Out - Ring)) + 60.f, Settings->CircleSpeed, Spec.RunSpeed)
			: Settings->CircleSpeed;
		bAtWait = false;
		if (Stance != StanceAlert)
		{
			SetStance(StanceAlert);
		}
		MoveTowards(Round, Pace, 10.f, DeltaSeconds);
		return;
	}
	// On the ring round him at its own bearing, its nose the waiting distance from his body.
	const FVector Spot = FVector(There.X, There.Y, Here.Z) + Off * Ring;
	const float Left = static_cast<float>(FVector::Dist2D(Here, Spot));
	// It comes up to its place and follows him when he goes; it never backs away from one who walks up to it
	// (he could not catch it), and where a rush has left it beside him it stays.
	const bool bNearer = FVector::DistSquared2D(Here, There) < FVector::DistSquared2D(Spot, There);
	bAtWait = bNearer || Left < (bAtWait ? 250.f : 80.f);
	if (!bAtWait)
	{
		const float Pace = FMath::Clamp(FMath::Sqrt(2.f * GetCharacterMovement()->BrakingDecelerationWalking * Left) + 60.f, 0.f, Spec.RunSpeed);
		MoveTowards(Spot, Pace, 40.f, DeltaSeconds);
	}
	else
	{
		TurnTowards(There, DeltaSeconds);
		if (Stance != StanceAlert)
		{
			SetStance(StanceAlert);
		}
	}
}

bool ABSCreature::IsWaterAhead(float DeltaSeconds)
{
	WaterLookLeft -= DeltaSeconds;
	if (WaterLookLeft <= 0.f)
	{
		WaterLookLeft = 0.2f;
		const float Deep = UBSCombatSettings::Get()->CreatureDeepWater;
		const UBSMoveSubsystem* Water = UBSMoveSubsystem::Get(this);
		const FVector Here = GetActorLocation();
		// One that stands in deep water already (made there, carried there) may walk out of it any way it likes.
		bWaterAhead = Deep > 0.f && Water && Water->IsDeepAt(Here + GetActorForwardVector() * (BodyFront + 80.f), Deep) && !Water->IsDeepAt(Here, Deep);
	}
	return bWaterAhead;
}

// ------------------------------------------------------------------------------------------------ the rush

void ABSCreature::EndRush()
{
	if (RushPhase == EBSRushPhase::None)
	{
		return;
	}
	if (RushPhase == EBSRushPhase::Tell)
	{
		Combat->CancelCast();
	}
	RushPhase = EBSRushPhase::None;
	RushesLeft = 0;
	UCharacterMovementComponent* Move = GetCharacterMovement();
	Move->bCanWalkOffLedges = State != EBSCreatureState::Run;
	Move->MaxAcceleration = 2400.f;
	SetStance(StanceIdle);
}

void ABSCreature::TickRush(UBSCombatComponent* Target, float DeltaSeconds)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this);
	UCharacterMovementComponent* Move = GetCharacterMovement();
	if (!Abilities.IsValidIndex(ActiveAbility))
	{
		EndRush();
		return;
	}
	const FBSCreatureAbility& Ability = Abilities[ActiveAbility];

	if (RushPhase == EBSRushPhase::Tell)
	{
		TurnTowards(Target->GetUnitLocation(), DeltaSeconds);
		if (Combat->ConsumeTellDone())
		{
			// It goes: the line is from where it stands to where its target stands now, and it cannot leave it.
			RushDirection = (Target->GetUnitLocation() - GetActorLocation()).GetSafeNormal2D();
			if (RushDirection.IsNearlyZero())
			{
				RushDirection = GetActorForwardVector();
			}
			RushStart = GetActorLocation();
			RushStruck.Reset();
			RushStalledFor = 0.f;
			const float Speed = FMath::Max(Spec.RunSpeed * Ability.Row.SpeedFactor, 100.f);
			RushPhaseLeft = 1.5f * Ability.Row.Reach / Speed + 0.3f;
			RushPhase = EBSRushPhase::Rush;
			Move->bCanWalkOffLedges = false;   // not over the rift after a hero who stepped aside
			Move->MaxAcceleration = 12000.f;
			SetStance(StanceCharge);
			if (System)
			{
				System->Note(FString::Printf(TEXT("%s rushes (%s): %.0f cm in a line at %.0f cm/s"), *Spec.Name, *Ability.Name, Ability.Row.Reach, Speed));
			}
		}
		else if (!Combat->IsCasting())
		{
			EndRush();   // the tell was broken
		}
		return;
	}

	if (RushPhase == EBSRushPhase::Rush)
	{
		const float Speed = FMath::Max(Spec.RunSpeed * Ability.Row.SpeedFactor, 100.f) * Combat->GetSpeedShare();
		SetActorRotation(FRotator(0.f, static_cast<float>(RushDirection.Rotation().Yaw), 0.f));
		Move->MaxWalkSpeed = Speed;
		if (!Combat->IsRooted())
		{
			AddMovementInput(RushDirection, 1.f);
		}
		// Whoever is in its line: in front of it and within reach of its body, once each. One who still stands
		// straight ahead of its tusks when it reaches him ends the rush: it stops just short of his body and does
		// not run on into him. One who stepped out of the line is passed.
		// The same for any other body straight ahead (another boar at the same hero, an AI player): it does not ram it.
		bool bStopped = false;
		float StoppedGap = 0.f;
		FString StoppedName;
		{
			const float StopWithin = Settings->RushStopGap + Speed * DeltaSeconds;
			LookForBodies(FMath::Max(Settings->RushReach, StopWithin) + 60.f);   // every tick of a rush: it covers a body's length in a tenth of a second
			ApartLookLeft = Settings->ApartLookSeconds;
			const FBSFootprint Mine = Combat->GetFootprint();
			const FVector2D Line(RushDirection.X, RushDirection.Y);
			const float Feet = FeetHeight();
			for (int32 Index = 0; Index < NearBodies.Num(); ++Index)
			{
				const ACharacter* Other = NearBodies[Index].Get();
				UBSCombatComponent* Unit = NearUnits[Index].Get();
				if (!Other || (Unit && Unit->IsDead()))
				{
					continue;
				}
				const UCapsuleComponent* Capsule = Other->GetCapsuleComponent();
				if (FMath::Abs(static_cast<float>(Other->GetActorLocation().Z) - Capsule->GetScaledCapsuleHalfHeight() - Feet) > Settings->ApartHeight)
				{
					continue;
				}
				FVector2D Away;
				const float Gap = FBSFootprint::Gap(Mine, Unit ? Unit->GetFootprint() : FBSFootprint::Circle(Other->GetActorLocation(), Capsule->GetScaledCapsuleRadius()), &Away);
				const FVector Theirs = Other->GetVelocity();
				const float Coming = FMath::Max(-static_cast<float>(Theirs.X * Line.X + Theirs.Y * Line.Y), 0.f);   // one who walks at it is reached sooner
				const bool bInItsWay = Gap <= StopWithin + Coming * DeltaSeconds && FVector2D::DotProduct(-Away, Line) > 0.7;
				const FVector To = (Other->GetActorLocation() - GetActorLocation()).GetSafeNormal2D();
				if (Unit && Unit->GetFaction() == EBSFaction::Heroes && Combat->IsHostileTo(Unit) && !RushStruck.Contains(Unit)
					&& (bInItsWay || (Gap <= Settings->RushReach && FVector::DotProduct(To, RushDirection) > 0.0)))
				{
					RushStruck.Add(Unit);
					Combat->StrikeFor(Unit, Ability.Row.DamageFactor, Ability.Row.Id);
				}
				if (bInItsWay && !bStopped)
				{
					bStopped = true;
					StoppedGap = Gap;
					StoppedName = Unit ? Unit->GetUnitName() : FString(TEXT("a body in its line"));
				}
			}
		}
		// Not into deep water after one who swam away: it stops at the edge.
		const UBSMoveSubsystem* Water = UBSMoveSubsystem::Get(this);
		const bool bAtWater = Water && Water->IsDeepAt(GetActorLocation() + RushDirection * (BodyFront + 60.f), Settings->CreatureDeepWater);
		if (bStopped || bAtWater)
		{
			// Now, and with what was asked of its legs for this frame taken back: in a long frame that alone would carry it on into him.
			Move->StopMovementImmediately();
			ConsumeMovementInputVector();
		}
		RushPhaseLeft -= DeltaSeconds;
		const float Covered = static_cast<float>(FVector::Dist2D(GetActorLocation(), RushStart));
		// Held by whoever it struck, by a rock or by an edge: a quarter of a second without moving ends it.
		RushStalledFor = GetVelocity().SizeSquared2D() < FMath::Square(60.0) ? RushStalledFor + DeltaSeconds : 0.f;
		if (bStopped || bAtWater || Covered >= Ability.Row.Reach || RushPhaseLeft <= 0.f || RushStalledFor > 0.25f || Combat->IsRooted())
		{
			if (System)
			{
				System->Note(FString::Printf(TEXT("%s's rush ends after %.0f cm: %s"), *Spec.Name, Covered, bStopped ? *FString::Printf(TEXT("%s and stops %.0f cm short of %s"), RushStruck.Num() > 0 ? TEXT("it struck") : TEXT("it struck nobody"), StoppedGap, *StoppedName)
					: bAtWater ? TEXT("it stops at the water") : RushStruck.Num() > 0 ? TEXT("it struck") : TEXT("it missed, nobody was in its line")));
				if (RushStruck.Num() == 0 && !bStopped)
				{
					System->NoteMiss(Combat, Target, Ability.Row.Id, EBSMissKind::Miss);
				}
			}
			RushPhase = EBSRushPhase::Recover;
			// Before the second of two it takes a breath, so that a hero who stood can step away.
			RushPhaseLeft = RushesLeft > 1 ? FMath::Max(Ability.Row.RecoverSeconds, Settings->RushTwiceBreathSeconds) : Ability.Row.RecoverSeconds;
			Move->bCanWalkOffLedges = true;
			Move->MaxAcceleration = 2400.f;
			Move->MaxWalkSpeed = Spec.RunSpeed;
			SetStance(StanceIdle);
		}
		return;
	}

	// It stands a moment; then the second rush of two, or the fight goes on.
	RushPhaseLeft -= DeltaSeconds;
	if (RushPhaseLeft <= 0.f)
	{
		RushPhase = EBSRushPhase::None;
		if (--RushesLeft > 0)
		{
			BeginRushTell(Target);
		}
	}
}

// ------------------------------------------------------------------------------------------------ following

bool ABSCreature::FollowUnit(UBSCombatComponent* Leader, float NearDistance, float FarDistance, float Speed)
{
	if (!Leader || Leader == Combat || Leader->IsDead() || State == EBSCreatureState::Dead || State == EBSCreatureState::Fight || State == EBSCreatureState::Return)
	{
		return false;
	}
	Followed = Leader;
	ApplyTier(ETier::Awake);
	FollowNear = FMath::Max(NearDistance, 50.f);
	FollowFar = FMath::Max(FarDistance, FollowNear);
	FollowSpeed = Speed > 0.f ? Speed : Spec.WalkSpeed;
	FollowWay = EBSFollowWay::With;
	RunPoints.Reset();
	SetState(EBSCreatureState::Follow);
	return true;
}

void ABSCreature::StopFollowing()
{
	Followed = nullptr;
	if (State == EBSCreatureState::Follow)
	{
		HomePoint = FVector(GetActorLocation().X, GetActorLocation().Y, FeetHeight());
		IdleLeft = FMath::FRandRange(UBSCombatSettings::Get()->IdleMinSeconds, UBSCombatSettings::Get()->IdleMaxSeconds);
		SetState(EBSCreatureState::Idle);
	}
}

bool ABSCreature::TickFollowKind(float DeltaSeconds)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	KindLookLeft -= DeltaSeconds;
	if (KindLookLeft <= 0.f)
	{
		KindLookLeft = 1.f;
		const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
		KindLeader = Creatures ? Creatures->FindNearestOfKind(Spec.Follows, GetActorLocation(), Settings->FollowKindRadius) : nullptr;
	}
	const ABSCreature* Leader = KindLeader.Get();
	if (!Leader || Leader->GetState() == EBSCreatureState::Dead)
	{
		return false;
	}
	if (Leader->GetState() == EBSCreatureState::Fight)
	{
		// The adult fights: it scatters, once, and stays out of it.
		if (!bScattered)
		{
			bScattered = true;
			return RunFrom(Leader->GetActorLocation(), FVector::ZeroVector, Settings->FollowScatterDistance);
		}
		return false;
	}
	bScattered = false;
	const float Away = static_cast<float>(FVector::Dist2D(GetActorLocation(), Leader->GetActorLocation()));
	if (Away > Settings->FollowKindFar && State != EBSCreatureState::Stroll)
	{
		// After it, to a spot beside it; at a trot, and at a run when it has been left far behind.
		const float Angle = FMath::FRandRange(0.f, 2.f * PI);
		const float Out = FMath::FRandRange(0.5f, 1.f) * Settings->FollowKindNear;
		StrollPoint = Leader->GetActorLocation() + FVector(FMath::Cos(Angle) * Out, FMath::Sin(Angle) * Out, 0.f);
		StrollSpeed = Away > 3.f * Settings->FollowKindFar ? Spec.RunSpeed : FMath::Min(Spec.WalkSpeed * 1.6f, Spec.RunSpeed);
		HomePoint = FVector(StrollPoint.X, StrollPoint.Y, FeetHeight());
		SetState(EBSCreatureState::Stroll);
	}
	return false;
}


bool ABSCreature::CanRun() const
{
	// Not one that follows a unit either: it stays with whoever it was given to.
	return State != EBSCreatureState::Dead && State != EBSCreatureState::Fight && State != EBSCreatureState::Return && State != EBSCreatureState::Follow && Combat && !Combat->IsStunned();
}

bool ABSCreature::RunAlong(const TArray<FVector>& Points)
{
	if (!CanRun() || Points.Num() == 0)
	{
		return false;
	}
	RunPoints = Points;
	RunIndex = 0;
	bFleeing = false;
	StalledFor = 0.f;
	// Twice the time the way takes at its run, and a little: past that something stands in the way.
	double Way = FVector::Dist2D(GetActorLocation(), Points[0]);
	for (int32 Index = 1; Index < Points.Num(); ++Index)
	{
		Way += FVector::Dist2D(Points[Index - 1], Points[Index]);
	}
	RunLeft = 2.f * static_cast<float>(Way) / FMath::Max(Spec.RunSpeed, 1.f) + 3.f;
	SetState(EBSCreatureState::Run);
	return true;
}

bool ABSCreature::RunFrom(const FVector& Threat, const FVector& Place, float StopDistance)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	// The far side of its camp as seen from the threat; from a threat in the camp's middle, straight away from it.
	FVector Away = (CampCentre - Threat).GetSafeNormal2D();
	if (FVector::DistSquared2D(CampCentre, Threat) < FMath::Square(100.0))
	{
		Away = (GetActorLocation() - Threat).GetSafeNormal2D();
	}
	if (Away.IsNearlyZero())
	{
		Away = -GetActorForwardVector();
	}
	const FVector Here = GetActorLocation();
	const float Step = Settings->FleeMinDistance;
	// Never further from its camp than the camp is wide.
	const float Bound = FMath::Max(CampRadius, Step);
	auto Kept = [this, Bound](const FVector& Point)
	{
		return CampCentre + (Point - CampCentre).GetClampedToMaxSize2D(Bound);
	};
	FVector Off = (Here - Threat).GetSafeNormal2D();
	if (Off.IsNearlyZero())
	{
		Off = Away;
	}
	FVector To;
	if (StopDistance > 0.f)
	{
		// A timid one: straight away from whoever it is, until it is this far from them.
		To = Kept(Threat + Off * StopDistance);
	}
	else
	{
		To = CampCentre + Away * CampRadius * Settings->FleeShare;
		if (FVector::Dist2D(To, Threat) < Step || FVector::Dist2D(To, Here) < Step * 0.4f)
		{
			// The far side is no escape (a small camp, or it stands there already): on from where it is, straight away.
			To = Kept(Here + Off * Step);
		}
	}
	if (FVector::Dist2D(To, Here) < Step * 0.4f)
	{
		// Cornered at the edge of its range: along the edge, the way that leads from the threat.
		const FVector Outward = (Here - CampCentre).GetSafeNormal2D();
		const FVector Side(-Outward.Y, Outward.X, 0.0);
		const FVector Left = Kept(Here + Side * Step);
		const FVector Right = Kept(Here - Side * Step);
		To = FVector::DistSquared2D(Left, Threat) > FVector::DistSquared2D(Right, Threat) ? Left : Right;
	}
	// Its own place beside the others, and with that still inside its range (the design keeps a camp's edge clear of rims and roads).
	const float Range = FMath::Max(CampRadius, Step);
	To = CampCentre + (To + FVector(Place.X, Place.Y, 0.0) - CampCentre).GetClampedToMaxSize2D(Range);
	if (!RunAlong({ To }))
	{
		return false;
	}
	bFleeing = true;
	ThreatPoint = Threat;
	return true;
}

void ABSCreature::Settle()
{
	RunPoints.Reset();
	RunIndex = 0;
	bLookBack = bFleeing;   // after running from something it turns to look at where that was
	bFleeing = false;
	HomePoint = FVector(GetActorLocation().X, GetActorLocation().Y, FeetHeight());
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	WaryLeft = Settings->WarySeconds;
	IdleLeft = Settings->WarySeconds + FMath::FRandRange(Settings->IdleMinSeconds, Settings->IdleMaxSeconds);
	SetState(EBSCreatureState::Idle);
}

void ABSCreature::HandleProvoked(UBSCombatComponent* By)
{
	ApplyTier(ETier::Awake);   // struck or drawn while it slept: it acts this frame, not at the next look
	if (By && State == EBSCreatureState::Fight && !bBites && By == Foe.Get())
	{
		// Struck by its hero while it kept its distance: it goes in, and the one that bit him (unless that one has a
		// name) takes its place among those that keep off. Still only so many bite him, and he chose which.
		const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
		TArray<ABSCreature*> Round;
		if (Creatures)
		{
			Creatures->GetCreaturesNear(By->GetUnitLocation(), 30000.f, Round);
		}
		for (ABSCreature* Other : Round)
		{
			if (Other != this && Other->State == EBSCreatureState::Fight && Other->bBites && !Other->Spec.bNamed && Other->Foe.Get() == By && Other->RushPhase == EBSRushPhase::None
				&& Other->AbilityPhase == EBSRushPhase::None)
			{
				Other->bBites = false;
				Other->bEngages = bEngages;
				Other->bAtWait = false;
				Other->bAtFoe = false;
				break;
			}
		}
		bEngages = true;
		bBites = true;
		bAtWait = false;
		SetStance(StanceIdle);
		if (UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this))
		{
			System->Note(FString::Printf(TEXT("%s is struck by %s and goes in at him"), *Spec.Name, *By->GetUnitName()));
		}
		return;
	}
	const UBSCombatComponent* Hunted = Foe.Get();
	if (By && State == EBSCreatureState::Fight && Hunted && Hunted != By && Hunted->IsPrey() && !By->IsPrey() && Spec.bHasAttack)
	{
		// It was at a creature it hunts (a wolf at the Lost Lamb, wolf-001) and someone strikes it: it turns on them. That
		// is how a hero keeps them off what he leads.
		Engage(By);
		if (UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this))
		{
			System->Note(FString::Printf(TEXT("%s leaves %s and turns on %s, who struck it"), *Spec.Name, *Hunted->GetUnitName(), *By->GetUnitName()));
		}
		return;
	}
	if (!By || State == EBSCreatureState::Fight)
	{
		return;
	}
	if (Spec.bHasAttack)
	{
		// Struck or held: whatever it was doing, it turns on whoever did it (a passive one too, if it can fight).
		Engage(By);
		return;
	}
	// It cannot fight: it runs, and a herd runs with it.
	const FVector Threat = By->GetUnitLocation();
	UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	if (!(Spec.bHerd && Creatures && Creatures->AlarmCamp(this, Threat) > 0) && !IsFleeing())
	{
		RunFrom(Threat, FVector::ZeroVector, Spec.Behaviour == EBSCreatureBehaviour::Skittish ? UBSCombatSettings::Get()->TimidStopDistance : 0.f);
	}
}

// ------------------------------------------------------------------------------------------------ whom it fights

void ABSCreature::HandleHarm(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId, bool bKilled)
{
	ApplyTier(ETier::Awake);
	if (Source && Source != Combat && Amount > 0.f && !bKilled)
	{
		Harm.FindOrAdd(Source) += Amount;
	}
}

int32 ABSCreature::CountHarmOfGone() const
{
	int32 Gone = 0;
	for (const TPair<TWeakObjectPtr<UBSCombatComponent>, float>& Each : Harm)
	{
		Gone += Each.Key.IsValid() ? 0 : 1;
	}
	return Gone;
}

UBSCombatComponent* ABSCreature::PickFoe(bool bFoeGone)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this);
	UBSCombatComponent* Now = bFoeGone ? nullptr : Foe.Get();
	// Who has done most to it, of those who still stand and are not afloat.
	UBSCombatComponent* Most = nullptr;
	float MostHarm = 0.f;
	float NowHarm = 0.f;
	for (auto It = Harm.CreateIterator(); It; ++It)
	{
		UBSCombatComponent* Unit = It.Key().Get();
		if (!Unit || Unit->IsDead())
		{
			It.RemoveCurrent();
			continue;
		}
		if (Unit == Now)
		{
			NowHarm = It.Value();
		}
		if (It.Value() > MostHarm && !IsAfloat(Unit) && Combat->IsHostileTo(Unit))
		{
			Most = Unit;
			MostHarm = It.Value();
		}
	}
	TArray<UBSCombatComponent*> Near;
	if (System && (bFoeGone || Settings->GuardDrawRadius > 0.f))
	{
		System->GetHostilesNear(Combat, FMath::Max(Settings->GuardDrawRadius, Spec.AggroRadius * 1.5f), Near);
	}
	// One of its foe's party who guards near it draws it (the knight's Stand Fast), and holds it as one who has
	// done clearly more than anyone: when his guard is over, another must outdo that to turn it again.
	for (UBSCombatComponent* Unit : Near)
	{
		if (Now && Unit != Now && Unit->IsGuarding() && Unit->IsPartyOf(Now) && Combat->GetDistanceTo(Unit) <= Settings->GuardDrawRadius && !IsAfloat(Unit))
		{
			Harm.FindOrAdd(Unit) = FMath::Max(Harm.FindRef(Unit), FMath::Max(MostHarm, NowHarm) * Settings->FoeSwitchFactor + Settings->FoeSwitchMargin + 1.f);
			return Unit;
		}
	}
	if (Now)
	{
		return (Most && Most != Now && MostHarm > NowHarm * Settings->FoeSwitchFactor + Settings->FoeSwitchMargin) ? Most : Now;
	}
	if (Most)
	{
		return Most;
	}
	// Its foe is gone and nobody else has struck it: a hero in its sight, as it would notice him the moment it was home.
	for (UBSCombatComponent* Unit : Near)
	{
		if (Unit->GetFaction() == EBSFaction::Heroes && !IsAfloat(Unit) && Combat->GetDistanceTo(Unit) <= Spec.AggroRadius * 1.5f
			&& !(StrikesFromAfar() && Combat->AsksSight() && !Combat->HasLineOfSight(Unit)))
		{
			return Unit;
		}
	}
	// Nobody in its sight either: whom the script that made it names (the demon's arena holds heroes further off than he
	// would notice by himself; without this he went home with living heroes before him, demon-001-fix-1).
	if (bFoeGone && NextFoeOfScript)
	{
		UBSCombatComponent* Unit = NextFoeOfScript();
		if (Unit && !Unit->IsDead() && Combat->IsHostileTo(Unit) && !IsAfloat(Unit))
		{
			return Unit;
		}
	}
	return nullptr;
}

void ABSCreature::TurnOn(UBSCombatComponent* NewFoe, const TCHAR* Why)
{
	UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this);
	if (System)
	{
		const UBSCombatComponent* Old = Foe.Get();
		System->Note(FString::Printf(TEXT("%s turns from %s on %s: %s (it counts %.0f for him, %.0f for the other: the harm each did to it, and what a guard's draw adds)"), *Spec.Name, Old ? *Old->GetUnitName() : TEXT("one who fell"), *NewFoe->GetUnitName(), Why,
			Harm.FindRef(NewFoe), Old ? Harm.FindRef(const_cast<UBSCombatComponent*>(Old)) : 0.f));
	}
	Foe = NewFoe;
	bAtFoe = false;
	bAtWait = false;
	FoeStalledFor = 0.f;
	HeldShortLeft = 0.f;
	WaterHeldFor = 0.f;
	SightLookLeft = 0.f;
	UnseenFor = 0.f;
	// Its turn at this hero: each hero has his own one that bites and one more that engages.
	bEngages = MayEngage(NewFoe);
	bBites = bEngages && MayBite(NewFoe);
	EngageLookLeft = 0.25f;
	Combat->SetTarget(NewFoe);
	SetStance(StanceIdle);
}

void ABSCreature::HandleDied(UBSCombatComponent* Unit, UBSCombatComponent* Killer)
{
	Foe = nullptr;
	Harm.Reset();
	RushPhase = EBSRushPhase::None;
	AbilityPhase = EBSRushPhase::None;
	AbilityClipLeft = -1.f;
	EndGait();
	SetState(EBSCreatureState::Dead);
	// It falls clear of the heroes who stand against it, then the body stays where it fell and nobody stumbles over it.
	// (Online the server's body falls clear; a client's follows where the server puts it.)
	if (CVarBSOldWayFallClear.GetValueOnGameThread() == 0 && HasAuthority())
	{
		BeginFallClear(Killer);
	}
	GetCapsuleComponent()->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SetStandsStill(true);   // a body that lies needs no movement
	if (!Combat->DidDeathClipPlay())
	{
		// No death clip yet: the body is laid on its side so a corpse reads as one.
		if (StandInBody->IsVisible())
		{
			const float Width = static_cast<float>(StandInBody->GetRelativeScale3D().Y) * 100.f;
			StandInBody->SetRelativeRotation(FRotator(0.f, 0.f, 90.f));
			StandInBody->SetRelativeLocation(FVector(0.f, 0.f, -GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + Width * 0.5f));
		}
		else
		{
			// Frozen as it stood and tipped over, about the line it faces along.
			GetMesh()->bPauseAnims = true;
			GetMesh()->AddWorldRotation(FQuat(GetActorForwardVector(), -HALF_PI));
			GetMesh()->AddWorldOffset(FVector(0.f, 0.f, LyingHeight));
		}
	}
}

void ABSCreature::BeginFallClear(const UBSCombatComponent* Killer)
{
	// The dead do not block and are not pushed, so a hero who stood in a creature when it died stayed drawn in its
	// body for as long as he stood (the first play, 22 Nov 2026: the hero in the fallen boar). The rule: a body falls
	// no nearer than DeadClearGap to a living hero's body. Measured once, at its death; the body slides straight back
	// from him over DeadClearSeconds, while its death clip begins. A killing blow also carries an ordinary creature a little way from its source. Creatures are not asked: they stand where their turn puts them.
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	UWorld* World = GetWorld();
	FallClearLeft = 0.f;
	if (!World || !Combat || Settings->DeadClearGap <= 0.f)
	{
		return;
	}
	LookForBodies(Settings->DeadClearGap + 100.f);
	const FBSFootprint Mine = Combat->GetFootprint();
	const float Feet = FeetHeight();
	FVector2D Push = FVector2D::ZeroVector;
	// Keep the existing clearances and floor check. Even a ranged finish has a direction.
	if (Killer && Killer != Combat && !Spec.bNamed)
	{
		Push = FVector2D(GetActorLocation() - Killer->GetUnitLocation()).GetSafeNormal() * 38.;
	}
	FString Who = Killer ? Killer->GetUnitName() : FString();
	TArray<const UBSCombatComponent*, TInlineAllocator<4>> TooNear;
	for (int32 Index = 0; Index < NearBodies.Num(); ++Index)
	{
		const ACharacter* Other = NearBodies[Index].Get();
		const UBSCombatComponent* Unit = NearUnits[Index].Get();
		if (!Other || !Unit || Unit->IsDead() || Other->Implements<UBSCombatBrain>())
		{
			continue;
		}
		const float TheirFeet = static_cast<float>(Other->GetActorLocation().Z) - Other->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		if (FMath::Abs(TheirFeet - Feet) > Settings->ApartHeight)
		{
			continue;
		}
		FVector2D Away;
		const float Gap = FBSFootprint::Gap(Mine, Unit->GetFootprint(), &Away);
		if (Gap < Settings->DeadClearGap)
		{
			if (Away.IsNearlyZero())
			{
				Away = FVector2D(-GetActorForwardVector().X, -GetActorForwardVector().Y).GetSafeNormal();
			}
			Push += Away * (Settings->DeadClearGap - Gap);
			Who = Unit->GetUnitName();
			TooNear.Add(Unit);
		}
	}
	if (Push.Size() < 1.0)
	{
		return;
	}
	const FVector Way(Push.GetSafeNormal().X, Push.GetSafeNormal().Y, 0.0);
	// How far is measured where the body would lie, not guessed where it fell: the shortest way out of a long body is
	// across it, and one that slides along its length (a hero in its very middle: straight back from him) needs its
	// half-length (the first test, 22 Nov 2026: a boar killed with the knight in its middle slid 113 cm and lay 12 cm
	// from him). Each try adds what is still short of the gap, to DeadClearMost at the most.
	double By = Push.Size();
	for (int32 Try = 0; Try < 6 && By < Settings->DeadClearMost; ++Try)
	{
		FBSFootprint Moved = Mine;
		Moved.Start += FVector2D(Way.X, Way.Y) * By;
		Moved.End += FVector2D(Way.X, Way.Y) * By;
		float Least = TNumericLimits<float>::Max();
		for (const UBSCombatComponent* Hero : TooNear)
		{
			Least = FMath::Min(Least, FBSFootprint::Gap(Moved, Hero->GetFootprint()));
		}
		const double Short = static_cast<double>(Settings->DeadClearGap) - static_cast<double>(Least);
		if (Short <= 0.0)
		{
			break;
		}
		By += Short + 1.0;
	}
	By = FMath::Min(By, static_cast<double>(Settings->DeadClearMost));
	const FVector Here = GetActorLocation();
	FVector There = Here + Way * By;
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(BSCreatureFallClear), false, this);
	const FCollisionObjectQueryParams Ground(ECC_WorldStatic);
	FHitResult Hit;
	// Not into a wall or a rock behind it...
	if (World->LineTraceSingleByObjectType(Hit, Here, There + Way * BodyBack, Ground, Params) && Hit.ImpactNormal.Z < 0.7)
	{
		There = Here + Way * FMath::Clamp(static_cast<double>(Hit.Distance) - BodyBack, 0.0, By);
	}
	// ...and onto the ground there: over an edge with none within a step, it stays where it is.
	FHitResult Under;
	FHitResult UnderThere;
	const FVector Up(0.0, 0.0, 100.0);
	const FVector Down(0.0, 0.0, 300.0);
	if (!World->LineTraceSingleByObjectType(Under, Here + Up, Here - Down, Ground, Params)
		|| !World->LineTraceSingleByObjectType(UnderThere, There + Up, There - Down, Ground, Params)
		|| FMath::Abs(UnderThere.Location.Z - Under.Location.Z) > 60.0)
	{
		return;
	}
	There.Z += UnderThere.Location.Z - Under.Location.Z;
	FallClearFrom = Here;
	FallClearTo = There;
	FallClearLeft = FallClearSeconds = FMath::Max(Settings->DeadClearSeconds, 0.01f);
	if (UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this))
	{
		System->Note(FString::Printf(TEXT("%s falls clear of %s: its body slides %.0f cm back from him"), *Spec.Name, *Who, FVector::Dist2D(Here, There)));
	}
}

void ABSCreature::TickFallClear(float DeltaSeconds)
{
	if (FallClearLeft <= 0.f)
	{
		return;
	}
	FallClearLeft = FMath::Max(FallClearLeft - DeltaSeconds, 0.f);
	// Fast at first, slowing: a body thrown back by the blow that felled it.
	const float Share = 1.f - FMath::Square(FallClearLeft / FallClearSeconds);
	SetActorLocation(FMath::Lerp(FallClearFrom, FallClearTo, Share), false, nullptr, ETeleportType::TeleportPhysics);
}

void ABSCreature::TickLieOnGround(float DeltaSeconds)
{
	// A death clip lays the body down on a level floor: on a slope (anim-001, 5 Dec 2026: a boar killed on a ramp of 20
	// degrees) its downhill end hung in the air and its uphill end stood in the ground. So the mesh is turned to the
	// ground under the body, about the ground under its middle, while the clip lays it down; the ground fit lets go of
	// the dead (GroundFitWanted), and the capsule stays upright. On every machine: a client's body follows the server's
	// place, and the ground under it is the same.
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	USkeletalMeshComponent* Body = GetMesh();
	UWorld* World = GetWorld();
	if (!Combat || !Combat->IsDead() || !Body || !World || Settings->DeadTiltMostDeg <= 0.f || (StandInBody && StandInBody->IsVisible()))
	{
		if (LieFor >= 0.f && Body)
		{
			// Up again (a body that rises where it fell): the mesh as it was before it lay down.
			Body->SetRelativeTransform(LieMeshRelative);
		}
		LieFor = -1.f;
		bLieFound = false;
		return;
	}
	if (LieFor < 0.f)
	{
		LieFor = 0.f;
		LieMeshRelative = Body->GetRelativeTransform();
		bLieFound = false;
		bLieToldSettled = false;
		LieRetryLeft = 0.f;
	}
	LieFor += DeltaSeconds;
	const float Seconds = FMath::Max(Settings->DeadTiltSeconds, 0.01f);
	const FVector Centre = GetActorLocation();
	// The ground is asked for at its death and again only when the body has moved (its slide clear, a client's late
	// place); with no ground found yet (a client whose ground is not there yet), twice a second until there is.
	const bool bMoved = bLieFound && FVector::DistSquared(Centre, LieTracedAt) > 1.0;
	LieRetryLeft -= DeltaSeconds;
	const bool bAsk = bMoved || (!bLieFound && LieRetryLeft <= 0.f);
	if (!bAsk && (!bLieFound || LieFor > Seconds + DeltaSeconds))
	{
		return;   // lying as it will lie: nothing to do each frame
	}

	const float HalfHeight = GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
	const FVector Floor = Centre - FVector(0.0, 0.0, HalfHeight);
	if (bAsk)
	{
		LieTracedAt = Centre;
		LieRetryLeft = 0.5f;
		const FBSFootprint Print = Combat->GetFootprint();
		const FVector Ahead = GetActorForwardVector().GetSafeNormal2D();
		const FVector Right = GetActorRightVector().GetSafeNormal2D();
		const double Front = FVector2D::Distance(Print.End, FVector2D(Centre.X, Centre.Y)) + Print.Radius;
		const double Back = FVector2D::Distance(Print.Start, FVector2D(Centre.X, Centre.Y)) + Print.Radius;
		const double Side = FMath::Max(static_cast<double>(Print.Radius), 30.0);
		const FCollisionQueryParams Params(SCENE_QUERY_STAT(BSCreatureLie), false, this);
		const FCollisionObjectQueryParams Ground(ECC_WorldStatic);
		// The ground's height at a point near the body, or nothing: of all the ground under and over that point within
		// reach, the face nearest the body's own floor (not a deck or a bridge over it, not a cellar under it); none that
		// is a wall or a drop (steeper than the most it lies along) rather than the slope it lies on. The capsule's floor
		// is not the ground's height under its middle: it is held a little over the ground, and on a slope its round end
		// touches the ground uphill of the middle, a few centimetres over it (Slack).
		const double Steepest = FMath::Tan(FMath::DegreesToRadians(FMath::Min(Settings->DeadTiltMostDeg + 15.f, 75.f)));
		const double Slack = 25.0 + GetCapsuleComponent()->GetScaledCapsuleRadius() * 0.25;
		// Of the faces found, the one nearest Expected: under the middle the body's floor, at an end the ground the middle
		// lies on carried out to it (a shelf under a ramp's end is not the ramp).
		auto HeightAt = [&](const FVector& Where, double Away, double Expected, double& OutZ, FVector* OutNormal)
		{
			const double Reach = HalfHeight + Away * Steepest + Slack + 50.0;
			TArray<FHitResult> Hits;
			World->LineTraceMultiByObjectType(Hits, FVector(Where.X, Where.Y, Floor.Z + Reach), FVector(Where.X, Where.Y, Floor.Z - Reach), Ground, Params);
			bool bFound = false;
			for (const FHitResult& Hit : Hits)
			{
				if (Hit.ImpactNormal.Z > 0.3 && Hit.ImpactPoint.Z <= Floor.Z + Away * Steepest + Slack && Hit.ImpactPoint.Z >= Floor.Z - Away * Steepest - Slack
					&& (!bFound || FMath::Abs(Hit.ImpactPoint.Z - Expected) < FMath::Abs(OutZ - Expected)))
				{
					OutZ = Hit.ImpactPoint.Z;
					if (OutNormal)
					{
						*OutNormal = Hit.ImpactNormal;
					}
					bFound = true;
				}
			}
			return bFound;
		};
		double Middle = Floor.Z;
		FVector MiddleNormal = FVector::UpVector;
		if (!HeightAt(Floor, 0.0, Floor.Z, Middle, &MiddleNormal))
		{
			// No ground under it (yet, or not after a move): the pose it has stays, and it asks again twice a second.
			bLieFound = false;
			bLieToldSettled = false;
			return;
		}
		auto OnMiddlesGround = [&](const FVector& Where)
		{
			const FVector Off = Where - Floor;
			return Middle - (MiddleNormal.X * Off.X + MiddleNormal.Y * Off.Y) / MiddleNormal.Z;
		};
		// A slope from the points found either side of the middle: both, or the one there is with the middle.
		auto SlopeAlong = [&](const FVector& Way, double Plus, double Minus)
		{
			double Up = Middle;
			double Down = Middle;
			const FVector UpAt = Floor + Way * Plus;
			const FVector DownAt = Floor - Way * Minus;
			// An end far off the middle's ground is something else (a shelf under a ramp's lip): that side is not taken.
			auto Near = [&](const FVector& At, double Away, double& OutZ)
			{
				const double Expected = OnMiddlesGround(At);
				return HeightAt(At, Away, Expected, OutZ, nullptr) && FMath::Abs(OutZ - Expected) <= 15.0 + Away * 0.27;
			};
			const bool bUp = Near(UpAt, Plus, Up);
			const bool bDown = Near(DownAt, Minus, Down);
			return bUp && bDown ? (Up - Down) / (Plus + Minus) : bUp ? (Up - Middle) / Plus : bDown ? (Middle - Down) / Minus : 0.0;
		};
		const double AlongSlope = SlopeAlong(Ahead, Front, Back);
		const double AcrossSlope = SlopeAlong(Right, Side, Side);
		const FVector Normal = (FVector::UpVector - Ahead * AlongSlope - Right * AcrossSlope).GetSafeNormal();
		FQuat Tilt = FQuat::FindBetweenNormals(FVector::UpVector, Normal);
		const float Most = FMath::DegreesToRadians(Settings->DeadTiltMostDeg);
		FVector Axis;
		float Angle;
		Tilt.ToAxisAndAngle(Axis, Angle);
		const bool bFirst = !bLieFound;
		LieTilt = Angle > Most ? FQuat(Axis, Most) : Tilt;
		LieMiddle = Middle;
		bLieFound = true;
		bLieToldSettled = false;
		const UBSCombatSubsystem* CombatLog = bFirst ? UBSCombatSubsystem::Get(this) : nullptr;
		if (CombatLog)
		{
			// The combat log's own switch (BSCombatLog 1): one line a body, for the tests.
			CombatLog->Note(FString::Printf(TEXT("%s (%s) lies on the ground at (%.0f, %.0f, %.0f): along it %.1f degrees (up ahead), across %.1f (up to its right), turned %.1f"),
				*Combat->GetUnitName(), *GetName(), Floor.X, Floor.Y, Middle, FMath::RadiansToDegrees(FMath::Atan(AlongSlope)), FMath::RadiansToDegrees(FMath::Atan(AcrossSlope)),
				FMath::RadiansToDegrees(FMath::Min(Angle, Most))));
		}
	}
	const float Weight = FMath::SmoothStep(0.f, 1.f, FMath::Clamp(LieFor / Seconds, 0.f, 1.f));
	const FQuat Tilt = FQuat::Slerp(FQuat::Identity, LieTilt, Weight);
	// As the clip lays it on the capsule's floor, then that floor turned to the ground and set on it.
	const FTransform Laid = LieMeshRelative * GetCapsuleComponent()->GetComponentTransform();
	const FVector Pivot(Floor.X, Floor.Y, FMath::Lerp(Floor.Z, LieMiddle, static_cast<double>(Weight)));
	Body->SetWorldLocationAndRotation(Pivot + Tilt.RotateVector(Laid.GetLocation() - Floor), Tilt * Laid.GetRotation());
	if (Weight >= 1.f && !bLieToldSettled)
	{
		bLieToldSettled = true;
		if (const UBSCombatSubsystem* CombatLog = UBSCombatSubsystem::Get(this))
		{
			CombatLog->Note(FString::Printf(TEXT("%s (%s) lies still: its mesh turned %.1f degrees from how the clip lays it, the ground under its middle %.1f cm under the capsule's floor"),
				*Combat->GetUnitName(), *GetName(), FMath::RadiansToDegrees(Body->GetComponentQuat().AngularDistance(Laid.GetRotation())), Floor.Z - LieMiddle));
		}
	}
}

void ABSCreature::TurnTowards(const FVector& Point, float DeltaSeconds)
{
	const FVector To = Point - GetActorLocation();
	if (To.SizeSquared2D() > 1.0)
	{
		const float Yaw = FMath::FixedTurn(static_cast<float>(GetActorRotation().Yaw), static_cast<float>(To.Rotation().Yaw), TurnRate * DeltaSeconds);
		SetActorRotation(FRotator(0.f, Yaw, 0.f));
	}
}

bool ABSCreature::MoveTowards(const FVector& Point, float Speed, float StopWithin, float DeltaSeconds)
{
	const FVector To = Point - GetActorLocation();
	if (To.SizeSquared2D() <= FMath::Square(StopWithin))
	{
		return true;
	}
	TurnTowards(Point, DeltaSeconds);
	// Not into deep water, whatever it is after (it stands and turns; held only once it faces its goal); home it goes
	// through anything.
	bHeldByWater = false;
	if (State != EBSCreatureState::Return && IsWaterAhead(DeltaSeconds))
	{
		bHeldByWater = FVector::DotProduct(To.GetSafeNormal2D(), GetActorForwardVector()) > 0.9;
		return false;
	}
	if (!Combat->IsRooted())
	{
		// The way it faces, and slower the more it still has to turn: no body slides sideways, a long one runs an arc.
		GetCharacterMovement()->MaxWalkSpeed = Speed * Combat->GetSpeedShare();
		const FVector Ahead = GetActorForwardVector();
		const float Along = static_cast<float>(FVector::DotProduct(To.GetSafeNormal2D(), Ahead));
		AddMovementInput(Ahead, FMath::Clamp(Along, 0.2f, 1.f));
	}
	return false;
}

void ABSCreature::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!HasAuthority())
	{
		// Online, on a client: the server's creature thinks, fights and moves; this body shows it (OnRep_NetShow, the
		// unit's UBSNetUnitComponent) and keeps what it holds in its hands.
		if (bNetKindDue && GetWorld() && GetWorld()->GetTimeSeconds() >= NetKindTryAt)
		{
			OnRep_NetKind();
		}
		HoldWithoutWord();
		ShowGait(DeltaSeconds);
		TickHeld(DeltaSeconds);
		TickLieOnGround(DeltaSeconds);
		if (bStanceDue)
		{
			SetStance(Stance);
		}
		return;
	}
	ON_SCOPE_EXIT
	{
		if (GetNetMode() == NM_DedicatedServer)
		{
			NetShow.State = static_cast<uint8>(State);
			NetShow.Stance = Stance;
			NetShow.RushPhase = static_cast<uint8>(RushPhase);
			NetShow.AbilityPhase = static_cast<uint8>(AbilityPhase);
			NetShow.Ability = GetAbilityId();
			NetShow.Howls = HowlCount;
			NetShow.Blows = AbilityBlows;
			NetShow.Gait = static_cast<uint8>(GaitPiece);
			NetShow.GaitSerial = GaitSerial;
			NetShow.GaitAt = GaitAt;
			NetShow.WalksOnly = bWalksOnly ? static_cast<uint8>(FMath::Clamp(FMath::RoundToInt32(100.f * PrimaryActorTick.TickInterval), 1, 255)) : 0;
			NetShow.GaitShort = (GaitPiece == EBSGaitPiece::Stop && GaitFromCm >= Gait.StopShortCm - 0.01f) ? 1 : 0;
		}
	};
	const FBSBrainClock Clock;
	if (bWalksOnly)
	{
		const double Began = FPlatformTime::Seconds();
		TickWalksOnly(DeltaSeconds);
		StepSeconds += FPlatformTime::Seconds() - Began;
		++StepTicks;
		return;
	}
	TickBrain(DeltaSeconds);
	TickGait(DeltaSeconds);
	ShowGait(DeltaSeconds);
	TickApart(DeltaSeconds);
	TickHeld(DeltaSeconds);
	TickFallClear(DeltaSeconds);
	TickLieOnGround(DeltaSeconds);
}

void ABSCreature::TickWalksOnly(float DeltaSeconds)
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	const FVector Wanted = StepWants;
	SteppedAt = GetWorld()->GetTimeSeconds();
	if (bMoves)
	{
		StepLegs(DeltaSeconds);
	}
	const FVector Got = Move->Velocity;
	TickBrain(DeltaSeconds);
	TickGait(DeltaSeconds);
	if (bWalksOnly && Move->IsMovingOnGround())
	{
		StepWants = GetPendingMovementInputVector().GetClampedToMaxSize(1.0) * Move->MaxWalkSpeed;
		// Something holds it (a wall, another body) and it goes on against that: the speed it really has, not a walk on the spot.
		const bool bHeld = FVector::DotProduct(Got, Wanted) < 0.5 * Wanted.SizeSquared2D() && FVector::DotProduct(StepWants, Wanted) > 0.0;
		Move->Velocity = bHeld ? Got : StepWants;
	}
}

void ABSCreature::StepLegs(float DeltaSeconds)
{
	UCharacterMovementComponent* Move = GetCharacterMovement();
	// (The engine cuts a long step into twentieths of a second; one that falls needs that, one that walks does not.)
	TGuardValue<float> Whole(Move->MaxSimulationTimeStep, Move->IsMovingOnGround() ? FMath::Max(DeltaSeconds, Move->MaxSimulationTimeStep) : Move->MaxSimulationTimeStep);
	Move->TickComponent(DeltaSeconds, ELevelTick::LEVELTICK_All, nullptr);
	SteppedAt = GetWorld()->GetTimeSeconds();
}

void ABSCreature::TickHeld(float DeltaSeconds)
{
	if (HeldPieces.Num() == 0 || (Combat && Combat->IsDead()))
	{
		return;   // nothing to turn; a dead one keeps its tool as it fell
	}
	// A blow, an ability's clip, a flinch, a death: all are one-shots on the body's slot (asked only of one with a
	// tool that rests between blows).
	bool bClip = false;
	if (HeldPieces.ContainsByPredicate([](const FHeldPiece& Held) { return Held.bRest; }))
	{
		const UAnimInstance* Anim = GetMesh() ? GetMesh()->GetAnimInstance() : nullptr;
		bClip = Anim && Anim->IsAnyMontagePlaying();
	}
	for (FHeldPiece& Held : HeldPieces)
	{
		UStaticMeshComponent* Piece = Held.Piece.Get();
		if (!Piece)
		{
			continue;
		}
		if (Held.bRest)
		{
			const float Seconds = bClip ? Held.GripSeconds : Held.RestSeconds;
			const float Wanted = bClip ? 0.f : 1.f;
			if (Held.Rest != Wanted)
			{
				Held.Rest = Seconds > 0.f ? FMath::FInterpConstantTo(Held.Rest, Wanted, DeltaSeconds, 1.f / Seconds) : Wanted;
				const float Eased = FMath::InterpEaseInOut(0.f, 1.f, Held.Rest, 2.f);
				Piece->SetRelativeLocationAndRotation(FMath::Lerp(Held.GripLocation, Held.RestLocation, Eased),
					FQuat::Slerp(Held.GripRotation, Held.RestRotation, Eased));
			}
		}
		// A bolt that left with the shot (HeldShotLeaves) is laid in again when its time is over.
		if (Held.AwayLeft > 0.f)
		{
			Held.AwayLeft -= DeltaSeconds;
			if (Held.AwayLeft <= 0.f)
			{
				Piece->SetVisibility(true);
			}
		}
	}
}

void ABSCreature::HeldShotLeaves()
{
	for (FHeldPiece& Held : HeldPieces)
	{
		UStaticMeshComponent* Piece = Held.Piece.Get();
		if (Piece && Held.AwayAfterShot > 0.f)
		{
			Held.AwayLeft = Held.AwayAfterShot;
			Piece->SetVisibility(false);
		}
	}
}

void ABSCreature::TickBrain(float DeltaSeconds)
{
	if (State == EBSCreatureState::Dead || !Combat)
	{
		return;
	}
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	UBSCombatSubsystem* System = UBSCombatSubsystem::Get(this);
	if (!System)
	{
		return;
	}
	const float HomeDistance = static_cast<float>(FVector::Dist2D(GetActorLocation(), HomePoint));

	// One that stands on the ground with no hero near has its movement switched off; a look twice a second.
	StillLookLeft -= DeltaSeconds;
	if (StillLookLeft <= 0.f)
	{
		StillLookLeft = 0.5f;
		bool bStill = false;
		if (bSaving && Settings->StandStillRadius > 0.f && (State == EBSCreatureState::Idle || State == EBSCreatureState::Watch)
			&& (bStandsStill || (GetCharacterMovement()->IsMovingOnGround() && GetVelocity().IsNearlyZero(1.0))))
		{
			bStill = bWalksOnly || !System->IsHostileHeroNear(Combat, Settings->StandStillRadius);
		}
		SetStandsStill(bStill);
	}
	if (bStanceDue)
	{
		SetStance(Stance);
	}
	if (bScriptHeld)
	{
		return;   // a script plays its body now (SetScriptHeld: the demon's intro)
	}

	// Home again: whole, and open to harm as before.
	if (State == EBSCreatureState::Return)
	{
		const float Regen = Settings->LeashHealShare * (ABSGameState::Rule(this, TEXT("mob_regen"), 100) / 100.f);
		Combat->Restore(Combat->GetMaxHealth() * Regen * DeltaSeconds);
		if (MoveTowards(HomePoint, Spec.RunSpeed, 60.f, DeltaSeconds))
		{
			Combat->Restore(Combat->GetMaxHealth());
			Combat->SetUntouchable(false);
			Combat->EndCombat();
			IdleLeft = FMath::FRandRange(Settings->IdleMinSeconds, Settings->IdleMaxSeconds);
			SetState(EBSCreatureState::Idle);
		}
		return;
	}

	if (State == EBSCreatureState::Fight)
	{
		UBSCombatComponent* Target = Foe.Get();
		if ((!Target || Target->IsDead()) && HomeDistance <= Spec.Leash)
		{
			// Its foe has fallen or is gone: the next of those who struck it, or a hero in its sight (one of a party).
			if (UBSCombatComponent* Next = PickFoe(true))
			{
				EndRush();
				// A body with a walk of its own stands out the rest of an ability that is past its blow before it goes for
				// the next: the rest of the clip still plays on it, and it would walk off under that clip (online, the
				// demon's stomp felled its target and he glided 206 cm towards the next hero; demon-001-fix-1).
				if (!(Gait.bHas && AbilityPhase == EBSRushPhase::Recover))
				{
					EndAbility();
				}
				TurnOn(Next, TEXT("its foe is down"));
				Target = Next;
			}
		}
		if (!Target || Target->IsDead() || HomeDistance > Spec.Leash)
		{
			GoHome();
			return;
		}
		Combat->TouchCombat();
		FightSeconds += DeltaSeconds;
		for (FBSCreatureAbility& Ability : Abilities)
		{
			Ability.CooldownLeft = FMath::Max(Ability.CooldownLeft - DeltaSeconds, 0.f);
		}
		if (Combat->IsStunned())
		{
			EndRush();
			EndAbility();
			return;
		}
		if (RushPhase != EBSRushPhase::None)
		{
			TickRush(Target, DeltaSeconds);
			return;
		}
		if (AbilityPhase != EBSRushPhase::None)
		{
			TickAbility(Target, DeltaSeconds);
			return;
		}
		// One who swims is nobody's to fight: it lets him go, as past its leash.
		if (IsAfloat(Target))
		{
			System->Note(FString::Printf(TEXT("%s will not fight %s, who swims: it goes home"), *Spec.Name, *Target->GetUnitName()));
			GoHome();
			return;
		}
		// Its foe in its sight (online-a-001, 8 Dec 2026: bCreaturesNeedSight): a look four times a second. Out of it, its
		// strikes from afar wait (its plain attack: the skill's own check; an aimed ability: below). One that strikes from
		// afar and has not seen him for a while gives him up and goes home, as at the water's edge: a Rimcutter Lookout shot
		// a hero inside the walls of Kestrel Watch's top through the tower's stone.
		SightLookLeft -= DeltaSeconds;
		if (SightLookLeft <= 0.f)
		{
			SightLookLeft = 0.25f;
			bSeesFoe = !Combat->AsksSight() || Combat->HasLineOfSight(Target);
		}
		UnseenFor = bSeesFoe ? 0.f : UnseenFor + DeltaSeconds;
		if (UnseenFor > Settings->CreatureSightGiveUpSeconds && StrikesFromAfar())
		{
			System->Note(FString::Printf(TEXT("%s has not seen %s for %.1f s: it goes home"), *Spec.Name, *Target->GetUnitName(), UnseenFor));
			GoHome();
			return;
		}
		// Whom it fights, with several heroes at it: a look four times a second, never in the middle of a tell.
		FoeLookLeft -= DeltaSeconds;
		if (FoeLookLeft <= 0.f && !Combat->IsCasting())
		{
			FoeLookLeft = 0.25f;
			UBSCombatComponent* Wanted = PickFoe(false);
			if (Wanted && Wanted != Target)
			{
				TurnOn(Wanted, Wanted->IsGuarding() ? TEXT("he guards and draws it") : TEXT("he has done clearly more to it"));
				Target = Wanted;
			}
		}
		// Its turn? One bites; one more engages him from a few steps off with what it can do from there; whoever
		// came after them waits there and does nothing, until one of them has fallen.
		if (!bBites)
		{
			EngageLookLeft -= DeltaSeconds;
			if (EngageLookLeft <= 0.f)
			{
				EngageLookLeft = 0.25f;
				if (!bEngages && MayEngage(Target))
				{
					bEngages = true;
					System->Note(FString::Printf(TEXT("%s: its turn at %s has come"), *Spec.Name, *Target->GetUnitName()));
				}
				else if (bEngages && MayBite(Target))
				{
					// (Not in the look in which it took its turn: the one that has kept its distance goes in first.)
					bBites = true;
					bAtWait = false;
					SetStance(StanceIdle);
					System->Note(FString::Printf(TEXT("%s goes in at %s"), *Spec.Name, *Target->GetUnitName()));
				}
			}
		}
		// What it can do besides its bite: the first of its abilities that is ready and has its target at the right
		// distance (a rush, a spit or a lunge opens the fight; a sweep, a stamp or a flare comes in the middle of it).
		// One that keeps its distance has only what works from there.
		const float TargetDistance = Combat->GetDistanceTo(Target);
		AbilityWaitLeft = FMath::Max(AbilityWaitLeft - DeltaSeconds, 0.f);
		if (bEngages && !Combat->IsCasting() && !Combat->IsRooted() && AbilityWaitLeft <= 0.f)
		{
			const int32 LimitAbilities = Spec.Rank == EBSCreatureRank::Normal ? Abilities.Num()
				: FMath::Min(Abilities.Num(), ABSGameState::Rule(this, TEXT("special_skills"), 2));
			for (int32 Index = 0; Index < LimitAbilities; ++Index)
			{
				const FBSCreatureAbility& Ability = Abilities[Index];
				if (Ability.CooldownLeft > 0.f || FightSeconds < Ability.Row.FirstAfter || TargetDistance < Ability.Row.MinDistance || TargetDistance > Ability.Row.MaxDistance
					|| (!bBites && Ability.Row.Kind != EBSAbilityKind::Rush && Ability.Row.Kind != EBSAbilityKind::Spit)
					// aimed: only at a foe in its sight, looked at again as it begins (the look four times a second may be a quarter of
					// a second old; the judge's first read of online-a-001, 9 Dec)
					|| (Ability.Row.Kind == EBSAbilityKind::Spit && (!bSeesFoe || (Combat->AsksSight() && !Combat->HasLineOfSight(Target))))
					|| (Ability.Row.HealthUnder > 0.f && Combat->GetHealthShare() >= Ability.Row.HealthUnder))
				{
					continue;
				}
				if (IsGaitBusy())
				{
					// It walks (a walk with a stop of its own): it comes to a stand first, at the next landing of a foot.
					bGaitStopAsked = true;
					break;
				}
				RushesLeft = (Ability.Row.Kind == EBSAbilityKind::Rush && Settings->RushTwiceCreatures.Contains(Spec.Id) && Combat->GetHealthShare() < Settings->RushTwiceHealthShare) ? 2 : 1;
				if (BeginAbility(Index, Target))
				{
					return;
				}
			}
		}
		// (The abilities' own: a kind that strikes from afar keeps off instead of coming to the waiting ring or standing at a sword.)
		if (TickKeepOff(Target, TargetDistance, DeltaSeconds))
		{
			return;
		}
		if (!bBites)
		{
			TickWaiting(Target, DeltaSeconds);
			return;
		}
		// Up to it, then at it, facing it. One that bites stops with its nose a little short of its target's body
		// and stays there until the target has stepped well away (its attack reaches further than that, so not every
		// step sends it after him); one that strikes from afar stops near enough to strike with a little to spare.
		const float Far = FMath::Max(Spec.Attack.Range * 0.8f, 40.f);
		const float Stand = Spec.Attack.Range <= Settings->MeleeRangeMax ? FMath::Min(Far, Settings->MeleeStandGap) : Far;
		HeldShortLeft = FMath::Max(HeldShortLeft - DeltaSeconds, 0.f);
		const float Limit = !bAtFoe ? Stand : HeldShortLeft > 0.f ? Far : FMath::Min(Far, Stand + Settings->MeleeFollowSlack);
		// Its place: straight in front of it on the ring round its target, or beside the others that are there.
		bool bBeside = false;
		const FVector Spot = bAtFoe ? GetActorLocation() : FoeSpot(Target, Stand, bBeside);
		const float SpotDistance = static_cast<float>(FVector::Dist2D(GetActorLocation(), Spot));
		if (Gait.bHas)
		{
			// A walk with a start and a stop of its own (the demon's): it stops only where a foot lands, a stride apart,
			// so it does not follow a small step. It goes after a target that is out of its reach (Far), walks until its
			// stop ends between its standing gap and its reach, and while it walks or settles it begins no blow.
			const bool bWalks = GaitPiece != EBSGaitPiece::Still;
			if ((bWalks || TargetDistance > Far) && !Combat->IsCasting() && AbilityWaitLeft <= 0.f)
			{
				bAtFoe = false;
				GaitTowards(bBeside ? Spot : Target->GetUnitLocation(), bBeside ? SpotDistance : FMath::Max(TargetDistance - Stand, 0.f), FMath::Max(Far - Stand - 15.f, 0.f), DeltaSeconds);
			}
			else
			{
				bAtFoe = true;
				FoeStalledFor = 0.f;
				TurnTowards(Target->GetUnitLocation(), DeltaSeconds);
				if (!IsGaitBusy() && AbilityWaitLeft <= 0.f && Combat->CanUseSkill(1) == EBSSkillResult::Started)
				{
					Combat->UseSkill(1);
					if (Spec.Attack.Hits > 1 && AttackClipSeconds > 0.f)
					{
						AbilityWaitLeft = AttackClipSeconds * 0.85f;
					}
				}
			}
			return;
		}
		if ((TargetDistance > Limit || (!bAtFoe && bBeside && SpotDistance > 30.f)) && !Combat->IsCasting() && AbilityWaitLeft <= 0.f)
		{
			bAtFoe = false;
			// Slower over the last steps: it stops where it means to, not a body's length further on. And not at all
			// towards one who comes at it faster than it could stop.
			const float Brake = GetCharacterMovement()->BrakingDecelerationWalking;
			const FVector ToMe = (GetActorLocation() - Target->GetUnitLocation()).GetSafeNormal2D();
			const float Coming = Target->GetOwner() ? FMath::Max(static_cast<float>(FVector::DotProduct(Target->GetOwner()->GetVelocity(), ToMe)), 0.f) : 0.f;
			const float Left = bBeside ? SpotDistance : FMath::Max(TargetDistance - Stand, 0.f);
			const float Pace = FMath::Clamp(FMath::Sqrt(2.f * Brake * Left) + 60.f - 1.5f * Coming, 0.f, Spec.RunSpeed);
			MoveTowards(Spot, Pace, 5.f, DeltaSeconds);
			// Held at a water's edge with its target beyond its reach: after a while it gives him up.
			WaterHeldFor = (bHeldByWater && TargetDistance > Far) ? WaterHeldFor + DeltaSeconds : 0.f;
			if (WaterHeldFor > Settings->WaterGiveUpSeconds)
			{
				System->Note(FString::Printf(TEXT("%s will not follow %s into the water: it goes home"), *Spec.Name, *Target->GetUnitName()));
				GoHome();
				return;
			}
			// Kept from its place by the others round its target, yet near enough to strike: it fights from where it stands for a while.
			FoeStalledFor = (TargetDistance <= Far && GetVelocity().SizeSquared2D() < FMath::Square(40.0)) ? FoeStalledFor + DeltaSeconds : 0.f;
			if (FoeStalledFor > 0.4f)
			{
				bAtFoe = true;
				FoeStalledFor = 0.f;
				HeldShortLeft = Settings->MeleeHeldShortSeconds;
			}
		}
		else
		{
			bAtFoe = true;
			FoeStalledFor = 0.f;
			TurnTowards(Target->GetUnitLocation(), DeltaSeconds);
			if (AbilityWaitLeft <= 0.f && Combat->CanUseSkill(1) == EBSSkillResult::Started)
			{
				Combat->UseSkill(1);
				if (Spec.Attack.Hits > 1 && AttackClipSeconds > 0.f)
				{
					// Its clip shows every blow and the swing's end (the demon's two chops and his sweep, 4.4 s): it stands
					// in it, turning to its foe, and begins nothing else until the clip is nearly over.
					AbilityWaitLeft = AttackClipSeconds * 0.85f;
				}
			}
		}
		return;
	}

	// On a run: through its points, then it lives where it stops.
	if (State == EBSCreatureState::Run)
	{
		RunLeft -= DeltaSeconds;
		StalledFor = GetVelocity().SizeSquared2D() < FMath::Square(50.0) ? StalledFor + DeltaSeconds : 0.f;
		const bool bLast = RunIndex >= RunPoints.Num() - 1;
		if (RunLeft <= 0.f || StalledFor > 0.8f || !RunPoints.IsValidIndex(RunIndex))
		{
			// Too long on the way, or held by something: it stays where it is.
			Settle();
		}
		else if (MoveTowards(RunPoints[RunIndex], Spec.RunSpeed, bLast ? 150.f : 350.f, DeltaSeconds))
		{
			++RunIndex;
			if (bLast)
			{
				Settle();
			}
		}
		return;
	}

	// Given to a unit to follow: after it at a walk; where the unit rides or has got far ahead it stops and eats.
	if (State == EBSCreatureState::Follow)
	{
		const UBSCombatComponent* Leader = Followed.Get();
		if (!Leader || Leader->IsDead())
		{
			StopFollowing();
			return;
		}
		HomePoint = FVector(GetActorLocation().X, GetActorLocation().Y, FeetHeight());
		const UBSMountComponent* Mount = Leader->GetOwner() ? Leader->GetOwner()->FindComponentByClass<UBSMountComponent>() : nullptr;
		const float Away = Combat->GetDistanceTo(Leader);
		// Lost by distance alone; once lost it comes again when its leader is well inside that distance.
		const bool bTooFar = Away > FollowFar * (FollowWay == EBSFollowWay::Lost ? Settings->FollowFoundShare : 1.f);
		const EBSFollowWay Way = (Mount && Mount->IsMounted()) ? EBSFollowWay::WaitsForRider : bTooFar ? EBSFollowWay::Lost : EBSFollowWay::With;
		if (Way != FollowWay)
		{
			FollowWay = Way;
			if (UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this))
			{
				Creatures->NoteFollower(this, Leader, Way, Away);
			}
			OnFollowChanged.Broadcast(this, Way);
		}
		const bool bWaits = Way != EBSFollowWay::With;
		if (!bWaits && Away > FollowNear)
		{
			if (Stance != StanceIdle)
			{
				SetStance(StanceIdle);
			}
			// It keeps up. Beside its leader it goes at his pace (at its own walk at least); the further it has fallen
			// behind, the nearer to its own speed and to a little more than his, so that it comes up with him again;
			// never faster than its legs allow.
			const float LeaderSpeed = Leader->GetOwner() ? static_cast<float>(Leader->GetOwner()->GetVelocity().Size2D()) : 0.f;
			const float Behind = FMath::Clamp((Away - FollowNear) / FMath::Max(Settings->FollowBehind, 1.f), 0.f, 1.f);
			const float Fast = FMath::Max(FollowSpeed, Spec.RunSpeed);
			const float Own = FMath::Lerp(FMath::Min(Spec.WalkSpeed, FollowSpeed), Fast, Behind);
			const float Top = Fast * Settings->FollowTopFactor;
			const float Pace = FMath::Min(FMath::Max(Own, LeaderSpeed * FMath::Lerp(1.f, Settings->FollowCatchUp, Behind)), Top);
			MoveTowards(Leader->GetUnitLocation(), Pace, 1.f, DeltaSeconds);
		}
		else if (Stance != (bWaits ? StanceGraze : StanceIdle))
		{
			SetStance(bWaits ? StanceGraze : StanceIdle);
		}
		return;
	}

	// Its head comes down again a while after a run; until then it looks back at what it ran from.
	if (WaryLeft > 0.f)
	{
		WaryLeft -= DeltaSeconds;
		if (bLookBack && State == EBSCreatureState::Idle)
		{
			TurnTowards(ThreatPoint, DeltaSeconds);
		}
		if (WaryLeft <= 0.f)
		{
			bLookBack = false;
			if (State == EBSCreatureState::Idle)
			{
				SetStance(StanceGraze);
			}
		}
	}

	// No hero is near one that only walks: it looks for nobody, and one that watched somebody has lost him.
	if (bWalksOnly && State == EBSCreatureState::Watch)
	{
		IdleLeft = FMath::FRandRange(Settings->IdleMinSeconds, Settings->IdleMaxSeconds);
		SetState(EBSCreatureState::Idle);
	}

	// A timid one freezes with its head up when someone comes near, and bounds away when they come nearer.
	if (!bWalksOnly && Spec.Behaviour == EBSCreatureBehaviour::Skittish && Spec.FleeRadius > 0.f)
	{
		LookLeft -= DeltaSeconds;
		if (LookLeft <= 0.f)
		{
			LookLeft = 0.2f;
			const float Watch = Spec.WatchRadius > 0.f ? Spec.WatchRadius : Spec.FleeRadius * Settings->TimidWatchFactor;
			TArray<UBSCombatComponent*> Near;
			System->GetHostilesNear(Combat, Watch, Near);
			// Heroes only: a boar that roots beside it is no fright.
			UBSCombatComponent* const* Hero = Near.FindByPredicate([](const UBSCombatComponent* Unit) { return Unit->GetFaction() == EBSFaction::Heroes; });
			const UBSCombatComponent* Nearest = Hero ? *Hero : nullptr;
			if (Nearest && Combat->GetDistanceTo(Nearest) <= Spec.FleeRadius && RunFrom(Nearest->GetUnitLocation(), FVector::ZeroVector, Settings->TimidStopDistance))
			{
				return;
			}
			if (Nearest && State != EBSCreatureState::Watch)
			{
				SetState(EBSCreatureState::Watch);
			}
			else if (!Nearest && State == EBSCreatureState::Watch)
			{
				IdleLeft = FMath::FRandRange(Settings->IdleMinSeconds, Settings->IdleMaxSeconds);
				SetState(EBSCreatureState::Idle);
			}
		}
		if (State == EBSCreatureState::Watch)
		{
			return;
		}
	}

	// A passive one only watches: a rider from further off than someone on foot.
	if (!bWalksOnly && Spec.Behaviour == EBSCreatureBehaviour::Passive)
	{
		const float Watch = Spec.WatchRadius > 0.f ? Spec.WatchRadius : Settings->WatchRadius;
		LookLeft -= DeltaSeconds;
		if (LookLeft <= 0.f && Watch > 0.f)
		{
			LookLeft = 0.2f;
			TArray<UBSCombatComponent*> Near;
			System->GetHostilesNear(Combat, Watch, Near);
			bool bSeen = false;
			for (const UBSCombatComponent* Unit : Near)
			{
				if (Unit->GetFaction() != EBSFaction::Heroes)
				{
					continue;   // it does not lift its head at a boar
				}
				const UBSMountComponent* Mount = Unit->GetOwner() ? Unit->GetOwner()->FindComponentByClass<UBSMountComponent>() : nullptr;
				const bool bRider = Mount && Mount->IsMounted();
				if (bRider && Settings->IgnoresRiders.Contains(Spec.Id))
				{
					continue;   // the design: it ignores riders
				}
				if (Spec.bFlock && bRider && Combat->GetDistanceTo(Unit) <= Settings->FlockShuffleRadius)
				{
					// A flock shuffles away from a mount: a few steps at its walk, straight away, inside its pasture.
					if (State != EBSCreatureState::Stroll)
					{
						const FVector Off = (GetActorLocation() - Unit->GetUnitLocation()).GetSafeNormal2D();
						const FVector To = GetActorLocation() + (Off.IsNearlyZero() ? GetActorForwardVector() : Off) * Settings->FlockShuffleDistance;
						StrollPoint = CampCentre + (To - CampCentre).GetClampedToMaxSize2D(FMath::Max(CampRadius, Settings->FlockShuffleDistance));
						StrollSpeed = Spec.WalkSpeed;
						HomePoint = FVector(StrollPoint.X, StrollPoint.Y, FeetHeight());
						SetState(EBSCreatureState::Stroll);
					}
					bSeen = false;
					break;
				}
				if (Combat->GetDistanceTo(Unit) <= Watch * (bRider ? 1.f : Settings->WatchOnFootShare))
				{
					bSeen = true;
					break;
				}
			}
			if (bSeen && State != EBSCreatureState::Watch)
			{
				SetState(EBSCreatureState::Watch);
			}
			else if (!bSeen && State == EBSCreatureState::Watch)
			{
				IdleLeft = FMath::FRandRange(Settings->IdleMinSeconds, Settings->IdleMaxSeconds);
				SetState(EBSCreatureState::Idle);
			}
		}
		if (State == EBSCreatureState::Watch)
		{
			return;
		}
	}

	// At peace: does anyone come too near?
	// (One that only walks has no hero near; but a hunter goes for prey, and a lamb can be far from who leads it.)
	if ((!bWalksOnly || Settings->PreyHunters.Contains(Spec.Id)) && Spec.bHasAttack && (Spec.Behaviour == EBSCreatureBehaviour::Hostile || Spec.Behaviour == EBSCreatureBehaviour::Territorial))
	{
		LookLeft -= DeltaSeconds;
		if (LookLeft <= 0.f || State == EBSCreatureState::Warn)
		{
			LookLeft = 0.2f;
			const float Widest = FMath::Max(Spec.WarnRadius, Spec.AggroRadius) * 1.5f;
			TArray<UBSCombatComponent*> Near;
			System->GetHostilesNear(Combat, Widest, Near);
			// Heroes only: a boar does not turn on the furrowling or the horse beside it, whatever side they are of.
			// ...and not one who swims: it does not go into the water after him.
			// A kind that hunts (a Driftstone) goes for prey too: the Lost Lamb led through its field.
			const bool bHunts = Settings->PreyHunters.Contains(Spec.Id);
			// Of those (nearest first), the first that is within the reach it is noticed from: a hero of a high level who
			// stands nearer but is not yet noticed does not hide the lamb behind him. None noticed: the nearest, for a warning.
			// One that strikes from afar notices only one in its sight (online-a-001: bCreaturesNeedSight).
			UBSCombatComponent* Nearest = nullptr;
			const bool bMustSee = StrikesFromAfar() && Combat->AsksSight();
			bool bNoticed = false;
			for (UBSCombatComponent* Unit : Near)
			{
				if ((Unit->GetFaction() != EBSFaction::Heroes && !(bHunts && Unit->IsPrey())) || IsAfloat(Unit))
				{
					continue;
				}
				if (!Nearest)
				{
					Nearest = Unit;
				}
				if (Combat->GetDistanceTo(Unit) <= NoticeRadius(Spec.AggroRadius, Unit) && (!bMustSee || Combat->HasLineOfSight(Unit)))
				{
					Nearest = Unit;
					bNoticed = true;
					break;
				}
			}
			const float Distance = Nearest ? Combat->GetDistanceTo(Nearest) : 1.e9f;
			if (Nearest && bNoticed)
			{
				Engage(Nearest);
				return;
			}
			if (Spec.Behaviour == EBSCreatureBehaviour::Territorial && Nearest && Distance <= NoticeRadius(Spec.WarnRadius, Nearest))
			{
				// A warning: it faces whoever it is, and attacks if they stay.
				SetState(EBSCreatureState::Warn);
				TurnTowards(Nearest->GetUnitLocation(), DeltaSeconds);
				CrowdedFor += DeltaSeconds;
				if (CrowdedFor >= Settings->CrowdedSeconds)
				{
					Engage(Nearest);
				}
				return;
			}
			if (State == EBSCreatureState::Warn)
			{
				CrowdedFor = 0.f;
				IdleLeft = FMath::FRandRange(Settings->IdleMinSeconds, Settings->IdleMaxSeconds);
				SetState(EBSCreatureState::Idle);
			}
		}
		if (State == EBSCreatureState::Warn)
		{
			return;
		}
	}

	// A howl its camp asked for, or one going on (wolf-001).
	if ((HowlDelay >= 0.f || HowlLeft > 0.f) && TickHowl(DeltaSeconds))
	{
		return;
	}

	// A kind that follows another keeps near the nearest of it.
	if (!Spec.Follows.IsNone() && TickFollowKind(DeltaSeconds))
	{
		return;
	}

	if (State == EBSCreatureState::Stroll)
	{
		if (MoveTowards(StrollPoint, StrollSpeed, 40.f, DeltaSeconds) || bHeldByWater)
		{
			// There, or at a water's edge: it stays where it is.
			IdleLeft = FMath::FRandRange(Settings->IdleMinSeconds, Settings->IdleMaxSeconds);
			SetState(EBSCreatureState::Idle);
			// A body with a look round of its own looks about now and then where it stops (wolf-001), if it stays
			// long enough for the whole clip.
			IBSActionAnimator* Beast = LookClip.IsNone() ? nullptr : Cast<IBSActionAnimator>(GetMesh()->GetAnimInstance());
			if (Beast && LookClipSeconds > 0.f && IdleLeft > LookClipSeconds && FMath::FRand() < Settings->LookRoundShare && Beast->HasClip(LookClip))
			{
				PlayBeastClip(Beast, LookClip, 0.3f, 0.4f, LookClipSeconds);
			}
		}
		return;
	}

	IdleLeft -= DeltaSeconds;
	if (IdleLeft <= 0.f && HomeRange > 50.f)
	{
		const float Angle = FMath::FRandRange(0.f, 2.f * PI);
		const float Out = HomeRange * FMath::Sqrt(FMath::FRand());
		StrollPoint = HomePoint + FVector(FMath::Cos(Angle) * Out, FMath::Sin(Angle) * Out, 0.f);
		StrollSpeed = Spec.WalkSpeed;
		SetState(EBSCreatureState::Stroll);
	}
}

// ------------------------------------------------------------------------------------------------ bodies never share a place

void ABSCreature::MeasureBody(const FBSCreatureLook* Look)
{
	static const FBSCreatureLook Plain;
	const FBSCreatureLook& Row = Look ? *Look : Plain;
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const float Radius = GetCapsuleComponent()->GetScaledCapsuleRadius();
	float Front = Radius;
	float Back = Radius;
	float Side = Radius;
	const TCHAR* How = TEXT("its box");
	if (const USkeletalMesh* BodyMesh = GetMesh()->GetSkeletalMeshAsset())
	{
		// The mesh's own box, turned and scaled as the body wears it, drawn in a little.
		const FBox Box = BodyMesh->GetBounds().GetBox().TransformBy(FTransform(Row.MeshRotation, FVector(Row.MeshLocation.X, Row.MeshLocation.Y, 0.0), FVector(Row.Scale)));
		Front = static_cast<float>(Box.Max.X) * Settings->BodyMeasureShare;
		Back = static_cast<float>(-Box.Min.X) * Settings->BodyMeasureShare;
		Side = static_cast<float>(FMath::Max(Box.Max.Y, -Box.Min.Y)) * Settings->BodyMeasureShare;
		How = TEXT("its mesh");
	}
	else
	{
		// The plain box: half its length behind, half and the nose in front.
		const FVector Size = Row.Size * Row.Scale;
		Front = static_cast<float>(Size.X) * 0.69f;
		Back = static_cast<float>(Size.X) * 0.5f;
		Side = static_cast<float>(Size.Y) * 0.5f;
	}
	if (Row.BodyFront > 0.f || Row.BodyBack > 0.f || Row.BodyHalfWidth > 0.f)
	{
		Front = Row.BodyFront > 0.f ? Row.BodyFront : Front;
		Back = Row.BodyBack > 0.f ? Row.BodyBack : Back;
		Side = Row.BodyHalfWidth > 0.f ? Row.BodyHalfWidth : Side;
		How = TEXT("its row");
	}
	// Never shorter than its capsule. Never narrower either (the capsule is what stops another body at its flank),
	// and not much wider: a mesh's box takes spread wings and horns for width.
	BodyFront = FMath::Max(Front, Radius);
	BodyBack = FMath::Max(Back, Radius);
	BodyHalfWidth = Row.BodyHalfWidth > 0.f ? Row.BodyHalfWidth : FMath::Clamp(Side, Radius, Radius * 1.3f);
	Combat->SetBodyShape(BodyFront, BodyBack, BodyHalfWidth);

	static TSet<FName> Said;
	if (!Said.Contains(Spec.Id))
	{
		Said.Add(Spec.Id);
		UE_LOG(LogBrokenSky, Display, TEXT("Creatures: %s covers the ground %.0f cm ahead of its middle, %.0f behind and %.0f to each side (%s measured %.0f, %.0f, %.0f; its capsule is %.0f round)"),
			*Spec.Id.ToString(), BodyFront, BodyBack, BodyHalfWidth, How, Front, Back, Side, Radius);
	}
}

bool ABSCreature::CanBePushed() const
{
	return State != EBSCreatureState::Dead && State != EBSCreatureState::Return && RushPhase != EBSRushPhase::Rush && !bStandsStill && !bWalksOnly;
}

void ABSCreature::TickApart(float DeltaSeconds)
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	NearestGap = 1.e9f;
	NearestBody = nullptr;
	if (State == EBSCreatureState::Dead || bStandsStill || !Combat || Settings->ApartMargin <= 0.f)
	{
		return;
	}
	// Who is near: a look a few times a second at the bodies round it (heroes, AI players, other creatures).
	ApartLookLeft -= DeltaSeconds;
	if (ApartLookLeft <= 0.f)
	{
		ApartLookLeft = Settings->ApartLookSeconds * FMath::FRandRange(0.8f, 1.2f);
		LookForBodies(Settings->ApartLookRadius);
	}
	UCharacterMovementComponent* Move = GetCharacterMovement();
	const bool bRushing = RushPhase == EBSRushPhase::Rush;
	const bool bMayMove = State != EBSCreatureState::Return;
	if (NearBodies.Num() == 0)
	{
		if (bMayMove && !bRushing)
		{
			Move->MaxAcceleration = WalkAcceleration;
		}
		return;
	}

	const FBSFootprint Mine = Combat->GetFootprint();
	const float Feet = FeetHeight();
	FVector2D Push = FVector2D::ZeroVector;
	bool bGivesWay = false;
	// The way out of each body it must not walk into, with how much of walking into it is taken away (in Z).
	TArray<FVector, TInlineAllocator<8>> Slides;
	for (int32 Index = 0; Index < NearBodies.Num(); ++Index)
	{
		const ACharacter* Other = NearBodies[Index].Get();
		const UBSCombatComponent* Unit = NearUnits[Index].Get();
		// The dead lie where they fell; a hero carried through by a dash is gone before anything could give way.
		if (!Other || (Unit && (Unit->IsDead() || Unit->IsDashing())))
		{
			continue;
		}
		const UCapsuleComponent* Capsule = Other->GetCapsuleComponent();
		const float TheirFeet = static_cast<float>(Other->GetActorLocation().Z) - Capsule->GetScaledCapsuleHalfHeight();
		if (FMath::Abs(TheirFeet - Feet) > Settings->ApartHeight)
		{
			continue;   // on a ledge above or below: no ground shared
		}
		const FBSFootprint Theirs = Unit ? Unit->GetFootprint() : FBSFootprint::Circle(Other->GetActorLocation(), Capsule->GetScaledCapsuleRadius());
		FVector2D Away;
		const float Gap = FBSFootprint::Gap(Mine, Theirs, &Away);
		const IBSCombatBrain* Beast = Cast<IBSCombatBrain>(Other);
		if (Gap < NearestGap)
		{
			NearestGap = Gap;
			NearestBody = Other;
		}
		// A test's watch: each pair once (of two creatures, the one made first counts).
		if (Apart.bOn && Beast && GetUniqueID() < Other->GetUniqueID())
		{
			Apart.DeepestBeasts = FMath::Max(Apart.DeepestBeasts, -Gap);
			if (-Gap > Settings->ApartCountDepth)
			{
				Apart.DeepSecondsBeasts += DeltaSeconds;
			}
		}
		else if (Apart.bOn && !Beast)
		{
			if (-Gap > Apart.Deepest)
			{
				Apart.Deepest = -Gap;
				Apart.DeepestWho = FString::Printf(TEXT("%s and %s"), *Spec.Name, Unit ? *Unit->GetUnitName() : TEXT("a body that is no unit"));
			}
			if (-Gap > Settings->ApartCountDepth)
			{
				Apart.DeepSeconds += DeltaSeconds;
			}
		}
		if (Away.IsNearlyZero())
		{
			// One exactly on the other: each its own way.
			Away = GetUniqueID() < Other->GetUniqueID() ? FVector2D(1.0, 0.0) : FVector2D(-1.0, 0.0);
		}
		if (Gap < Settings->ApartSlideGap)
		{
			Slides.Add(FVector(Away.X, Away.Y, FMath::Clamp((Settings->ApartSlideGap - Gap) / FMath::Max(Settings->ApartSlideGap - Settings->ApartMargin, 1.f), 0.f, 1.f)));
		}
		// A hero or an AI player who comes at it: how fast, by how he moves; and once he stands at its body, by where
		// his legs are told to go (one who is stopped by its body has no speed left, and still means to walk on).
		float Closing = 0.f;
		if (!Beast)
		{
			const FVector Coming = Other->GetVelocity();
			Closing = static_cast<float>(Coming.X * Away.X + Coming.Y * Away.Y);
			if (Gap < Settings->ApartMargin)
			{
				const UCharacterMovementComponent* Legs = Other->GetCharacterMovement();
				const FVector Means = Legs ? Legs->GetCurrentAcceleration().GetSafeNormal2D() * Legs->GetMaxSpeed() : FVector::ZeroVector;
				Closing = FMath::Max(Closing, static_cast<float>(Means.X * Away.X + Means.Y * Away.Y));
			}
			Closing = FMath::Clamp(Closing, 0.f, Settings->ApartGiveWaySpeed);
		}
		if (Gap >= Settings->ApartMargin + Closing * Settings->ApartGiveWayAhead)
		{
			continue;
		}
		float Speed = FMath::Clamp((Settings->ApartMargin - Gap) * Settings->ApartRate, 0.f, Settings->ApartMaxSpeed);
		if (Beast)
		{
			// Two creatures share the giving way; one that cannot move leaves all of it to the other.
			if (Beast->CanBePushed())
			{
				Speed *= 0.5f;
			}
		}
		else if (Closing > Speed)
		{
			// It gives way as fast as he comes. He is never pushed.
			Speed = Closing;
			bGivesWay = true;
		}
		Push += Away * Speed;
	}
	if (Apart.bOn)
	{
		Apart.Seconds += DeltaSeconds;
	}
	if (!bMayMove)
	{
		return;   // counted, not pushed: one that runs home is nobody's to hold
	}
	if (bRushing)
	{
		// A rush keeps its heading and its pace: it is only moved sideways, off the flank of the one that rushes beside it.
		const FVector2D Line(RushDirection.X, RushDirection.Y);
		Push -= Line * FVector2D::DotProduct(Push, Line);
		Slides.Reset();
	}
	else
	{
		Move->MaxAcceleration = bGivesWay ? Settings->ApartAcceleration : WalkAcceleration;
	}
	if ((Push.SizeSquared() < 1.0 && Slides.Num() == 0) || Combat->IsRooted())
	{
		return;
	}
	// What its brain asked of its legs this tick, as a speed over the ground: less what would carry it on into a body
	// that is already beside it (it slides along that body and round it), and with the giving way added.
	const float Top = Move->MaxWalkSpeed;
	FVector Asked = ConsumeMovementInputVector() * Top;
	for (const FVector& Slide : Slides)
	{
		const double Into = -(Asked.X * Slide.X + Asked.Y * Slide.Y);
		if (Into > 0.0)
		{
			Asked.X += Slide.X * Into * Slide.Z;
			Asked.Y += Slide.Y * Into * Slide.Z;
		}
	}
	const FVector Wanted = Asked + FVector(Push.X, Push.Y, 0.0);
	const float Fastest = FMath::Max3(Top, FMath::Min(static_cast<float>(Wanted.Size2D()), Settings->ApartGiveWaySpeed), 1.f);
	Move->MaxWalkSpeed = Fastest;
	AddMovementInput(Wanted / Fastest, 1.f);
}

void ABSCreature::LookForBodies(float Beyond)
{
	NearBodies.Reset();
	NearUnits.Reset();
	TArray<FOverlapResult> Found;
	const FCollisionQueryParams Params(SCENE_QUERY_STAT(BSCreatureApart), false, this);
	const float Look = FMath::Max(BodyFront, BodyBack) + Beyond;
	GetWorld()->OverlapMultiByObjectType(Found, GetActorLocation(), FQuat::Identity, FCollisionObjectQueryParams(ECC_Pawn), FCollisionShape::MakeSphere(Look), Params);
	for (const FOverlapResult& Result : Found)
	{
		ACharacter* Other = Cast<ACharacter>(Result.GetActor());
		if (Other && !NearBodies.Contains(Other))
		{
			// (One hero's own animal is no body to what is not his, and what is not his is none to it: no client but
			// his has it, so nothing else stops or steps aside for it. A body with no unit is nobody's own: what makes
			// a thing one hero's is its unit's SetOnlyFor, so every player's client has such a body, this animal's
			// hero's too, and stepping round it is what he should see. Today those are the stable's standing animals.)
			UBSCombatComponent* Unit = Other->FindComponentByClass<UBSCombatComponent>();
			if (Combat && Unit && !Combat->IsThereFor(Unit))
			{
				continue;
			}
			NearBodies.Add(Other);
			NearUnits.Add(Unit);
		}
	}
}

FVector ABSCreature::FoeSpot(const UBSCombatComponent* Target, float Stand, bool& bOutBeside) const
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	const FVector There = Target->GetUnitLocation();
	const FVector Here = GetActorLocation();
	const FVector2D Off(Here.X - There.X, Here.Y - There.Y);
	const float OffBy = static_cast<float>(Off.Size());
	const float Inner = Target->GetBodyReach() + Stand;
	const float Ring = BodyFront + Inner;
	float Bearing = FMath::Atan2(static_cast<float>(Off.Y), static_cast<float>(Off.X));
	float Shift = 0.f;
	const UBSCreatureSubsystem* Creatures = UBSCreatureSubsystem::Get(this);
	if (Creatures && OffBy < Ring + Settings->FoeSpotRadius)
	{
		TArray<ABSCreature*> Round;
		Creatures->GetCreaturesNear(There, Ring + Settings->FoeSpotRadius, Round);
		for (const ABSCreature* Other : Round)
		{
			if (Other == this || Other->State != EBSCreatureState::Fight || Other->Foe.Get() != Target)
			{
				continue;
			}
			const FVector2D Theirs(Other->GetActorLocation().X - There.X, Other->GetActorLocation().Y - There.Y);
			const float TheirsBy = static_cast<float>(Theirs.Size());
			// One in its place keeps it; of two on their way the nearer goes first.
			if (!Other->bAtFoe && (TheirsBy > OffBy || (TheirsBy == OffBy && Other->GetUniqueID() > GetUniqueID())))
			{
				continue;
			}
			// How far round the ring two noses must be from each other so that neither body is in the other.
			const float Need = 2.f * FMath::Asin(FMath::Min((BodyHalfWidth + Other->BodyHalfWidth + 2.f * Settings->ApartMargin) * 0.5f / FMath::Max(Inner + BodyHalfWidth, 1.f), 1.f));
			const float Between = FMath::FindDeltaAngleRadians(FMath::Atan2(static_cast<float>(Theirs.Y), static_cast<float>(Theirs.X)), Bearing);
			if (FMath::Abs(Between) < Need)
			{
				const bool bMyWay = Between > 0.f || (Between == 0.f && GetUniqueID() > Other->GetUniqueID());
				Shift += (bMyWay ? 1.f : -1.f) * (Need - FMath::Abs(Between));
			}
		}
	}
	Shift = FMath::Clamp(Shift, -HALF_PI, HALF_PI);
	bOutBeside = FMath::Abs(Shift) > 0.05f;
	Bearing += Shift;
	return FVector(There.X + FMath::Cos(Bearing) * Ring, There.Y + FMath::Sin(Bearing) * Ring, Here.Z);
}
