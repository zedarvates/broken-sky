#include "BSNetHeroComponent.h"
#include "BSAnimCost.h"
#include "BSNetCheater.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSEmoteComponent.h"
#include "BSGameSettings.h"
#include "BSGlideComponent.h"
#include "BSHeroMovementComponent.h"
#include "BSHeroPawn.h"
#include "BSMountComponent.h"
#include "BSMountSettings.h"
#include "BSMoveSubsystem.h"
#include "BSNet.h"
#include "BSNetRequests.h"
#include "BSNetSeatComponent.h"
#include "BSNetSettings.h"
#include "BSNetTools.h"
#include "BSPlayerState.h"
#include "BSQuestSettings.h"
#include "BSQuestSubsystem.h"
#include "BSSwimComponent.h"
#include "BrokenSky.h"
#include "Components/CapsuleComponent.h"
#include "Gear/BSWardrobe.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/Controller.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerState.h"
#include "Net/UnrealNetwork.h"

namespace
{
	/** The least of the server's own count of the charge it takes a gallop with: the client's floor less the lag's
	 *  share (BSNetSettings.GallopLagSeconds says why), and never under half the floor, whatever the lag is set to, so
	 *  an empty bar is never a gallop. One rule for the server's three checks (the request, the moves' flag, a gallop
	 *  asked while getting on); 2 Dec 2026, items-001. */
	float GallopChargeNeeded()
	{
		const UBSMountSettings* Mounts = UBSMountSettings::Get();
		const float Floor = UBSMountComponent::GetGallopChargeFloor();
		const float Rate = 1.f / FMath::Max(FMath::Min(Mounts->GallopSeconds, Mounts->GallopRecoverSeconds), 0.1f);
		return FMath::Max(Floor - UBSNetSettings::Get()->GallopLagSeconds * Rate, Floor * 0.5f);
	}
}

UBSNetHeroComponent::UBSNetHeroComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;   // single player: never
	PrimaryComponentTick.TickGroup = TG_PrePhysics;
	SetIsReplicatedByDefault(true);
}

void UBSNetHeroComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	// The hero's own client leads: it needs none of this back.
	DOREPLIFETIME_CONDITION(UBSNetHeroComponent, MountId, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(UBSNetHeroComponent, RideRight, COND_OwnerOnly);   // (his own client's: TickOwner)
	DOREPLIFETIME_CONDITION(UBSNetHeroComponent, bGettingOff, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(UBSNetHeroComponent, bGalloping, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(UBSNetHeroComponent, bGliding, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(UBSNetHeroComponent, GlideEnd, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(UBSNetHeroComponent, GlideBank, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(UBSNetHeroComponent, GlideDive, COND_SkipOwner);
	DOREPLIFETIME_CONDITION(UBSNetHeroComponent, GlideFlare, COND_SkipOwner);
}

ACharacter* UBSNetHeroComponent::GetHero() const
{
	return IBSHeroPawn::CharacterOf(GetOwner());
}

UBSMountComponent* UBSNetHeroComponent::GetMount() const
{
	if (!Mount.IsValid() && GetOwner())
	{
		Mount = GetOwner()->FindComponentByClass<UBSMountComponent>();
	}
	return Mount.Get();
}

UBSGlideComponent* UBSNetHeroComponent::GetGlide() const
{
	if (!Glide.IsValid() && GetOwner())
	{
		Glide = GetOwner()->FindComponentByClass<UBSGlideComponent>();
	}
	return Glide.Get();
}

UBSSwimComponent* UBSNetHeroComponent::GetSwim() const
{
	if (!Swim.IsValid() && GetOwner())
	{
		Swim = GetOwner()->FindComponentByClass<UBSSwimComponent>();
	}
	return Swim.Get();
}

UBSHeroMovementComponent* UBSNetHeroComponent::GetHeroMovement() const
{
	return GetOwner() ? GetOwner()->FindComponentByClass<UBSHeroMovementComponent>() : nullptr;
}

void UBSNetHeroComponent::BeginPlay()
{
	Super::BeginPlay();
	ACharacter* Hero = GetHero();
	if (!Hero || FBSNet::IsSinglePlayer(GetWorld()))
	{
		return;
	}
	// On a client no hero may call a mount until the server has said he may (RideRight, TickOwner): a press before that
	// says not yet. (The server's own copy is not asked: it asks his book.)
	if (!Hero->HasAuthority())
	{
		if (UBSMountComponent* M = GetMount())
		{
			M->SetPlayerRiding(false, FName(), M->GetNotYetText());
		}
	}
	if (FBSNet::IsClientsOwnActor(GetOwner()))
	{
		// A person's body this client made for itself (BSNet.h, IsClientsOwnActor): a hero's kind of body, so it has this
		// part too, but nothing of it is sent or heard, and its authority here is no server's. The part does nothing.
		SetComponentTickEnabled(false);
		FBSNetRequests::Count(TEXT("heard.own_body_part_off"));
		return;
	}
	// Before his movement: what the hero's client tells the server of his state goes out ahead of the move made in it.
	Hero->GetCharacterMovement()->AddTickPrerequisiteComponent(this);
	if (Hero->HasAuthority())
	{
		Hero->SetNetCullDistanceSquared(FMath::Square(UBSNetSettings::Get()->HeroSeenDistance));
		// (Counts a test may read as 0 before the first gallop: BeginGallopHere.)
		FBSNetRequests::MayCountForHero({TEXT("mount.gallop_taken"), TEXT("mount.gallop_taken_full"), TEXT("mount.gallop_taken_part"), TEXT("mount.gallop_taken_odd")});
		// (And the panel's endless stamina, ServerGallopEndless: taken on, taken off, or refused.)
		FBSNetRequests::MayCountForHero({TEXT("dev.stamina_on"), TEXT("dev.stamina_off"), TEXT("dev.stamina_refused")});
		// (And the mount's requests: each asked, each taken by whose call, each refused for his right: ServerMount.)
		FBSNetRequests::MayCountForHero({TEXT("mount.asked"), TEXT("mount.taken_own"), TEXT("mount.taken_test"), TEXT("mount.refused_no_right"),
			TEXT("mount.refused_not_his"), TEXT("mount.refused_not_for_tests"), TEXT("mount.refused_no_book"), TEXT("mount.refused_no_stand"),
			TEXT("mount.refused_wait_ended"), TEXT("mount.wait_dropped"), TEXT("mount.refused_basic"), TEXT("mount.refused_take"), TEXT("mount.taken_waited"),
			TEXT("mount.refused_waited"), TEXT("mount.step_made"), TEXT("mount.refused_fight")});
	}
	else if (FBSNet::IsOthersHeroOnClient(Hero) && UBSWardrobe::LoadsAhead())
	{
		// Who he is, where his player's state is here already (mostly: it comes when he joins, the hero when he is near).
		// The hero makes his body right after this, in his own BeginPlay: without it that was the first row's body, and his
		// own in the next tick, so every hero who came into view was made twice (piece MM, 14 Dec 2026).
		TickIdentity();
	}
	SetComponentTickEnabled(true);
}

void UBSNetHeroComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (FBSNet::IsClientsOwnActor(GetOwner()))
	{
		return;   // (a person's body this client made for itself: BeginPlay)
	}
	ACharacter* Hero = GetHero();
	if (!Hero || !Hero->HasActorBegunPlay())
	{
		return;
	}
	TickIdentity();
	if (FBSNet::IsOthersHeroOnClient(Hero))
	{
		TickOther();
	}
	else if (FBSNet::IsOwnHeroOnClient(Hero))
	{
		if (Hero->IsLocallyControlled())
		{
			TickOwner(DeltaTime);
		}
	}
	else if (Hero->HasAuthority())
	{
		TickServer(DeltaTime);
	}
}

// ---------------------------------------------------------------------------------------------------------------
// Who he is.

bool UBSNetHeroComponent::HasShownIdentity() const
{
	const ACharacter* Hero = GetHero();
	return Hero && ShownState.IsValid() && Hero->GetPlayerState() == ShownState.Get();
}

void UBSNetHeroComponent::TickIdentity()
{
	ACharacter* Hero = GetHero();
	const ABSPlayerState* State = Hero->GetPlayerState<ABSPlayerState>();
	// (Not before the state has a hero, serial 1 on, and never a state on its way out: its weak pointer below would read
	// as none, and the identity would be put on again each tick. The judge's read online-next-10dec-1.)
	if (!IsValid(State) || !State->HasHero())
	{
		return;
	}
	IBSHeroPawn* Body = Cast<IBSHeroPawn>(Hero);
	// (An AI player's body on the server is driven by an AI controller, which is local there: a bot's player state is no
	// person's hero. Lane fx's piece F, its judge's read, 9 Dec 2026.)
	const bool bLocal = Hero->IsLocallyControlled() && !State->IsABot();
	if (State->GetHeroSerial() == ShownIdentity && State == ShownState.Get())
	{
		// The same hero. Whose he is can become known after who he is: the identity may arrive before this machine's
		// player has him (and a hero can change hands). "The one hero a person plays" is put right then.
		if (bLocal != bShownLocal)
		{
			FBSHeroIdentity Who = Body->GetIdentity();
			Who.bIsPlayer = bLocal;
			Body->SetIdentity(Who);
			bShownLocal = bLocal;
		}
		return;
	}
	FBSHeroIdentity Who = State->GetHero();
	Who.bIsPlayer = bLocal;   // "the one hero a person plays", on that person's own machine
	Body->SetIdentity(Who);
	ShownIdentity = State->GetHeroSerial();
	ShownState = State;
	bShownLocal = bLocal;
	UE_LOG(LogBrokenSky, Display, TEXT("Online: the hero of this player is %s, %s %s %s, level %d (%s)"), *Who.Name, *Who.RaceId.ToString(), Who.bFemale ? TEXT("woman") : TEXT("man"),
		*Who.ClassId.ToString(), Who.Level, Hero->HasAuthority() ? TEXT("set by the server") : bLocal ? TEXT("this client's own, as the server checked it") : TEXT("another player's, from the server"));
}

// ---------------------------------------------------------------------------------------------------------------
// The hero's own client: it does everything as in single player, and says here what it did.

bool UBSNetHeroComponent::OwnerGlides() const
{
	const UBSGlideComponent* G = GetGlide();
	return G && G->IsGliding();
}

bool UBSNetHeroComponent::OwnerGallops() const
{
	const UBSMountComponent* M = GetMount();
	return M && M->IsGalloping();
}

void UBSNetHeroComponent::TickOwner(float DeltaTime)
{
	if (bSavesOnHim)
	{
		bSavesOnHim = false;   // (he was another's, or nobody's yet, when he came: TickOther)
		FBSAnimCost::SaveOnOthersHero(GetHero(), false);
	}
	// His right to ride and his own mount, as the server holds them from his book (RideRight, both in one): his bar shows
	// the mount locked and his own call asks nothing until he may, and his own call calls the mount he chose. Until the
	// server has said, he may not (a press says not yet), and no mount is his.
	if (UBSMountComponent* RideMount = GetMount())
	{
		const bool bMayRide = RideRight.bKnown && RideRight.bMay;
		const FName OwnRide = RideRight.bKnown ? RideRight.OwnMount : FName();
		if (RideMount->MayPlayerRide() != bMayRide || RideMount->GetChosenOwnMount() != OwnRide)
		{
			RideMount->SetPlayerRiding(bMayRide, OwnRide, RideMount->GetNotYetText());
		}
	}
	if (const UBSMountComponent* M = GetMount())
	{
		// The panel's endless stamina (devpanel-001) sits on his own mount component, on foot too: the server is told
		// of every change, by the component's count of them (a new body's component is a new one, told again), and keeps
		// its own count full while it is on.
		if (M->GetGallopEndlessChanges() != SentGallopEndlessChanges)
		{
			SentGallopEndlessChanges = M->GetGallopEndlessChanges();
			ServerGallopEndless(M->IsGallopEndless(), SentGallopEndlessChanges);
		}
		const FName Now = M->HasMount() ? M->GetSpec().Id : FName();
		if (Now != SentMountId)
		{
			if (!SentMountId.IsNone())
			{
				ServerMountOff();
			}
			if (!Now.IsNone())
			{
				ServerMount(Now, ++MountRequest, M->GetMountStepFrom(), M->GetMountStepEnd(), M->IsByOwnCall());
			}
			SentMountId = Now;
			bSentGettingOff = false;
			bSentGalloping = false;
		}
		if (!Now.IsNone())
		{
			if (M->GetState() == EBSMountState::GettingOff && !bSentGettingOff)
			{
				ServerDismount();
				bSentGettingOff = true;
			}
			const bool bGallop = M->IsGalloping();
			if (bGallop != bSentGalloping)
			{
				if (bGallop)
				{
					++GallopRequest;
				}
				ServerGallop(bGallop, GallopRequest);
				bSentGalloping = bGallop;
			}
		}
	}
	if (const UBSGlideComponent* G = GetGlide())
	{
		const bool bNow = G->IsGliding();
		if (bNow != bSentGliding)
		{
			if (bNow)
			{
				++GlideRequest;
			}
			ServerGlide(bNow, static_cast<uint8>(bNow ? EBSGlideEnd::None : G->GetLastReport().Reason), GlideRequest);
			bSentGliding = bNow;
			PoseLeft = 0.f;
		}
		if (bNow)
		{
			PoseLeft -= DeltaTime;
			if (PoseLeft <= 0.f)
			{
				PoseLeft = 1.f / FMath::Max(UBSNetSettings::Get()->GlidePoseRate, 1.f);
				ServerGlidePose(static_cast<int8>(FMath::RoundToInt32(FMath::Clamp(G->GetBankShare(), -1.f, 1.f) * 127.f)),
					static_cast<int8>(FMath::RoundToInt32(FMath::Clamp(G->GetDiveShare(), 0.f, 1.f) * 127.f)),
					static_cast<int8>(FMath::RoundToInt32(FMath::Clamp(G->GetFlareShare(), 0.f, 1.f) * 127.f)));
			}
		}
	}
}

bool UBSNetHeroComponent::SetRealmMount(FName Id)
{
	ACharacter* Hero = GetHero();
	UBSMountComponent* M = GetMount();
	UBSHeroMovementComponent* Move = GetHeroMovement();
	if (!Hero || !Hero->HasAuthority() || !FBSNet::IsDedicatedServer(GetWorld()) || !Move || !M) return false;
	if (!Id.IsNone() && (!UBSGameSettings::Get()->FindMount(Id) || bGliding || !Move->IsMovingOnGround())) return false;

	DropWaitingMount(TEXT("realm mount change"));
	DroppedCalls.Mount.Reset();
	const FVector Before = Hero->GetActorLocation();
	const float OldHalf = Hero->GetSimpleCollisionHalfHeight();
	M->DismountAtOnce();
	const bool bApplied = Id.IsNone() || M->MountFromNet(Id, true);
	MountId = bApplied ? Id : NAME_None;
	bGettingOff = bGalloping = bGallopWanted = false;
	Move->NoteStateChanged();
	ClientRealmMount(MountId);
	// A net-driven capsule changes size without moving its centre. Keep its feet on the floor.
	Move->ServerPlace(Before + FVector(0, 0, Hero->GetSimpleCollisionHalfHeight() - OldHalf), Hero->GetActorRotation().Yaw);
	Hero->ForceNetUpdate();
	return bApplied;
}

void UBSNetHeroComponent::ClientRealmMount_Implementation(FName Id)
{
	UBSMountComponent* M = GetMount();
	ACharacter* Hero = GetHero();
	if (!M || !Hero || !Hero->IsLocallyControlled()) return;
	++MountRequest;
	const FVector Before = Hero->GetActorLocation();
	const float OldHalf = Hero->GetSimpleCollisionHalfHeight();
	M->DismountAtOnce();
	if (!Id.IsNone()) M->MountFromNet(Id, true);
	Hero->SetActorLocation(Before + FVector(0, 0, Hero->GetSimpleCollisionHalfHeight() - OldHalf), false, nullptr, ETeleportType::TeleportPhysics);
	SentMountId = Id;
	bSentGettingOff = bSentGalloping = false;
}

void UBSNetHeroComponent::ClientMountRefused_Implementation(uint8 Serial)
{
	if (Serial != MountRequest)
	{
		return;   // it answers an older request: he has got off and on again since
	}
	if (UBSMountComponent* M = GetMount())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Online: the server did not take the mount; %s is on his feet again"), *IBSHeroPawn::NameOf(GetOwner()));
		M->DismountAtOnce();
	}
	SentMountId = FName();
	bSentGettingOff = false;
	bSentGalloping = false;
}

void UBSNetHeroComponent::ClientGlideRefused_Implementation(uint8 Serial)
{
	if (Serial != GlideRequest)
	{
		return;   // it answers an older glide: he has opened his wing again since
	}
	UBSGlideComponent* G = GetGlide();
	if (G && G->IsGliding())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Online: the server did not take the glide, or ended it; %s's wing closes"), *IBSHeroPawn::NameOf(GetOwner()));
		G->EndGlide();
	}
	bSentGliding = false;
}

void UBSNetHeroComponent::ClientGallopEnded_Implementation(float ServerCharge, uint8 Serial, bool bSpent)
{
	if (Serial != GallopRequest)
	{
		return;   // it answers an older gallop: he has begun another since
	}
	// Applied to the attempt it answers even when the gallop here has already ended (a refusal that comes after Shift
	// was let go still wants a fresh press, and the charge is the server's).
	if (UBSMountComponent* M = GetMount())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Online: the server ended the gallop (%s; its count of the charge is at %.0f percent); %s rides on at a run"),
			bSpent ? TEXT("its charge is spent") : TEXT("refused"), ServerCharge * 100.f, *IBSHeroPawn::NameOf(GetOwner()));
		M->EndGallopFromServer(ServerCharge, bSpent);
	}
	bSentGalloping = false;
}

void UBSNetHeroComponent::ClientGallopEndless_Implementation(bool bOn, uint8 Serial, float ServerCharge)
{
	UBSMountComponent* M = GetMount();
	// Only the answer to the switch's last change here: an older one would confirm a later change before the server
	// had it (or undo one it has).
	if (!M || Serial != SentGallopEndlessChanges || Serial != M->GetGallopEndlessChanges())
	{
		return;
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Online: the server %s %s's gallop charge full (the panel's endless stamina; its count is at %.0f percent)"),
		bOn ? TEXT("keeps") : TEXT("does not keep"), *IBSHeroPawn::NameOf(GetOwner()), ServerCharge * 100.f);
	M->SetGallopEndlessFromServer(bOn, ServerCharge);
}

// ---------------------------------------------------------------------------------------------------------------
// The server: it takes what the hero's client says, if what it holds of him allows it.

bool UBSNetHeroComponent::MayGlide() const
{
	// (Whether he owns a glider comes with the bag, in stage 3: until then every hero may open one.)
	const UBSMountComponent* M = GetMount();
	const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(GetOwner());
	return !(M && M->HasMount()) && !(Unit && Unit->IsDead());
}

void UBSNetHeroComponent::BeginGallopHere(UBSMountComponent* M)
{
	bGalloping = true;
	M->SetGallopFromNet(true);
	// On a full charge (it is kept at exactly 1 once it has filled), on a part-filled one (from 0 to below 1), or on a
	// charge that is neither, which must never be.
	FBSNetRequests::CountFor(TEXT("mount.gallop_taken"), GetOwner());
	FBSNetRequests::CountFor(ServerGallopCharge == 1.f ? TEXT("mount.gallop_taken_full")
		: ServerGallopCharge >= 0.f && ServerGallopCharge < 1.f ? TEXT("mount.gallop_taken_part") : TEXT("mount.gallop_taken_odd"), GetOwner());
}

void UBSNetHeroComponent::NoteMoveGallops()
{
	// The same rule as the request's (ServerGallop), without a refusal's word to his client: the request brings that.
	UBSMountComponent* M = GetMount();
	const UWorld* World = GetWorld();
	if (M && World && !bGalloping && World->GetTimeSeconds() >= GallopFlagQuietUntil && M->GetState() == EBSMountState::Mounted && !bGettingOff
		&& ServerGallopCharge >= GallopChargeNeeded())
	{
		bGallopWanted = false;
		BeginGallopHere(M);
	}
}

bool UBSNetHeroComponent::TakeMount(FName InMountId, const FVector& StepFrom, const FVector& StepEnd, bool bOwnCall)
{
	ACharacter* Hero = GetHero();
	UBSMountComponent* M = GetMount();
	if (!Hero || !M)
	{
		return false;
	}
	const bool bWasOnFoot = !M->HasMount();
	if (!bWasOnFoot)
	{
		M->DismountAtOnce();
	}
	// His client stepped him aside with his foot capsule and then rose him with the mount's (UBSMountComponent::BeginMount):
	// the server does the same before his moves from there come, so that they are run and judged from that place. (A
	// step judged from where he stood, by the mount's wider capsule, was refused beside a tree.)
	UBSHeroMovementComponent* Move = GetHeroMovement();
	const FBSMountSpec* Spec = UBSGameSettings::Get()->FindMount(InMountId);
	const FVector Before = Hero->GetActorLocation();
	const float FootHalf = Hero->GetSimpleCollisionHalfHeight();
	// (The step aside, and from its end the way clear of what the mount's wider body would stand in: at most twice what
	// the mount is wider by, UBSMountComponent::WayToRoom.)
	const float Scale = Hero->GetCapsuleComponent()->GetShapeScale();
	const float Wider = Spec ? FMath::Max(Spec->CapsuleRadius * Scale - Hero->GetSimpleCollisionRadius(), 0.f) : 0.f;
	const bool bStepped = bWasOnFoot && Move && Spec && Move->ServerTakeMountStep(StepFrom, StepEnd, Spec->MountSideStep + 2.f * Wider);
	if (!M->MountFromNet(InMountId, false))
	{
		if (bStepped)
		{
			Hero->SetActorLocation(Before, false, nullptr, ETeleportType::TeleportPhysics);
		}
		return false;
	}
	if (bStepped)
	{
		Hero->AddActorWorldOffset(FVector(0.0, 0.0, Hero->GetSimpleCollisionHalfHeight() - FootHalf), false);
	}
	MountId = InMountId;
	bGettingOff = false;
	bGalloping = false;
	bGallopWanted = false;
	if (Move)
	{
		Move->NoteStateChanged();
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Online: %s gets on %s"), *IBSHeroPawn::NameOf(Hero), *InMountId.ToString());
	FBSNetRequests::CountFor(bOwnCall ? TEXT("mount.taken_own") : TEXT("mount.taken_test"), Hero);
	if (bStepped)
	{
		FBSNetRequests::CountFor(TEXT("mount.step_made"), Hero);   // (here, and not by his own moves)
	}
	return true;
}

const TCHAR* UBSNetHeroComponent::RideRefusal(FName InMountId, bool bOwnCall, FString& OutWhy, bool& bOutUnknown) const
{
	bOutUnknown = false;
	// Not in a fight, and not dead, whoever asks: single player's own rule (UBSMountComponent::Mount; riding off is no way
	// out of a fight). His client holds it too, by the fight the server told it of.
	const UBSCombatComponent* Combat = GetOwner() ? GetOwner()->FindComponentByClass<UBSCombatComponent>() : nullptr;
	if (Combat && (Combat->IsDead() || (Combat->IsPlayer() && Combat->IsInCombat())))
	{
		OutWhy = Combat->IsDead() ? TEXT("he is dead") : TEXT("he is in a fight");
		return TEXT("mount.refused_fight");
	}
	if (!bOwnCall)
	{
		if (FBSNetTools::TestsAllowed())
		{
			return nullptr;
		}
		OutWhy = TEXT("not his own call, and this server was not started for tests");
		return TEXT("mount.refused_not_for_tests");
	}
	bool bMay = true;
	FName Own;
	if (!LookUpRideRight(bMay, Own))
	{
		bOutUnknown = true;
		return nullptr;
	}
	if (!bMay)
	{
		OutWhy = TEXT("he has no right to ride yet");
		return TEXT("mount.refused_no_right");
	}
	const FName His = Own.IsNone() ? UBSGameSettings::Get()->DefaultMountId : Own;
	if (InMountId != His)
	{
		OutWhy = FString::Printf(TEXT("not his own mount, which is %s"), *His.ToString());
		return TEXT("mount.refused_not_his");
	}
	return nullptr;
}

bool UBSNetHeroComponent::LookUpRideRight(bool& bOutMay, FName& OutOwnMount) const
{
	bOutMay = true;
	OutOwnMount = NAME_None;
	if (BookHeldUntil >= 0.0 && GetWorld() && GetWorld()->GetTimeSeconds() < BookHeldUntil && FBSNetTools::TestsAllowed())
	{
		return false;   // (a test holds his book unknown: BSNetBookHold)
	}
	if (const UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(this))
	{
		return Quests->RideRightOf(GetHero(), bOutMay, OutOwnMount);
	}
	const UBSQuestSettings* Rules = UBSQuestSettings::Get();
	return Rules && !Rules->bEnabled;   // (no quests here at all: he may only where they are switched off)
}

bool FBSNetRideRight::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	uint8 Bits = (bKnown ? 1 : 0) | (bMay ? 2 : 0);
	Ar << Bits;
	bKnown = (Bits & 1) != 0;
	bMay = (Bits & 2) != 0;
	bOutSuccess = FBSNetName::SerializeName(Ar, OwnMount) && !Ar.IsError();
	return true;
}

void UBSNetHeroComponent::TestAskMount(FName InMountId, bool bOwnCall)
{
	const ACharacter* Hero = GetHero();
	if (!Hero || !Hero->IsLocallyControlled() || Hero->HasAuthority())
	{
		return;
	}
	const FVector Here = Hero->GetActorLocation();
	ServerMount(InMountId, ++MountRequest, Here, Here, bOwnCall);
}

void UBSNetHeroComponent::TestAskBookHold(float Seconds)
{
	const ACharacter* Hero = GetHero();
	if (Hero && Hero->IsLocallyControlled() && !Hero->HasAuthority())
	{
		ServerTestBookHold(Seconds);
	}
}

void UBSNetHeroComponent::ServerTestBookHold_Implementation(float Seconds)
{
#if !UE_BUILD_SHIPPING
	if (FBSNetTools::TestsAllowed() && FMath::IsFinite(Seconds))
	{
		TestBookHoldSeconds = FMath::Clamp(Seconds, 0.f, 10.f);
		UE_LOG(LogBrokenSky, Display, TEXT("Online: %s's next request for a mount finds his book unknown for %.2f s (a test asked for it)"), *IBSHeroPawn::NameOf(GetOwner()), TestBookHoldSeconds);
		return;
	}
#endif
	FBSNetRequests::Count(TEXT("net.test_refused"));   // (a server for players hears no test's word)
}

void UBSNetHeroComponent::TestAskMountOff()
{
	const ACharacter* Hero = GetHero();
	if (Hero && Hero->IsLocallyControlled() && !Hero->HasAuthority())
	{
		ServerMountOff();
	}
}

void UBSNetHeroComponent::ServerMount_Implementation(const FBSNetName& MountSent, uint8 Serial, const FVector_NetQuantize10& StepFrom, const FVector_NetQuantize10& StepEnd, bool bOwnCall)
{
	const FBSNetAudit::FScope Audit(GetOwner(), TEXT("call.mount"));
	const FName InMountId = MountSent.Value;   // (one the server does not know arrives as none, and is refused)
	ACharacter* Hero = GetHero();
	UBSMountComponent* M = GetMount();
	if (!Hero || !M)
	{
		return;
	}
	const FBSNetRequests::FLines Lines(Hero);
	DropWaitingMount(TEXT("a newer request came"));   // (whatever becomes of the newer one: an older is never granted after it)
	if (!FBSNetRequests::TakeCall(Hero, TEXT("call.mount")))
	{
		DroppedCalls.Mount = Serial;
		return;
	}
	DroppedCalls.Mount.Reset();
	FBSNetRequests::CountFor(TEXT("mount.asked"), Hero);
	if (TestBookHoldSeconds > 0.f && FBSNetTools::TestsAllowed())
	{
		// (A test's hold, armed by BSNetBookHold, begins as this request comes: his book is unknown for so long.)
		BookHeldUntil = GetWorld()->GetTimeSeconds() + TestBookHoldSeconds;
		UE_LOG(LogBrokenSky, Display, TEXT("Online: %s's book is held unknown for %.2f s (a test asked for it)"), *IBSHeroPawn::NameOf(Hero), TestBookHoldSeconds);
	}
	TestBookHoldSeconds = 0.f;
	// What the server can say for itself: the mount is one of the stable's, and here he is not afloat and under no wing.
	const UCharacterMovementComponent* Move = Hero->GetCharacterMovement();
	const bool bAfloat = Move->MovementMode == MOVE_Flying;
	if (!UBSGameSettings::Get()->FindMount(InMountId) || bGliding || bAfloat)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Online: %s asked for the mount '%s' and was refused (%s)"), *IBSHeroPawn::NameOf(Hero), *InMountId.ToString(),
			bGliding ? TEXT("he glides") : bAfloat ? TEXT("he is afloat") : TEXT("no such mount"));
		FBSNetRequests::CountFor(TEXT("mount.refused_basic"), Hero);
		FBSNetRequests::Refuse(Hero, TEXT("call.mount"), TEXT("no such mount, or he glides or is afloat"), true);
		ClientMountRefused(Serial);
		return;
	}
	// No fight, and the right to ride (12 Dec 2026). His own call (the H key, the bar's button, the whistle) is held as single player
	// holds it: to his right to ride and to his own mount, asked of his book now (RideRefusal). Single player never holds a
	// test command's or the admin panel's call: a server started for tests takes one, a server for players does not.
	FString Why;
	bool bRightUnknown = false;
	if (const TCHAR* Refused = RideRefusal(InMountId, bOwnCall, Why, bRightUnknown))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Online: %s asked for the mount '%s' and was refused (%s)"), *IBSHeroPawn::NameOf(Hero), *InMountId.ToString(), *Why);
		FBSNetRequests::CountFor(Refused, Hero);
		FBSNetRequests::Refuse(Hero, TEXT("call.mount"), Refused, true);
		ClientMountRefused(Serial);
		return;
	}
	// A mount comes to a hero who stands (the game's own rule, UBSMountComponent::Mount). His moves and this request
	// travel apart: where the server still has him in the air, the request waits a moment for his landing to come. (And
	// where no book of his is here yet, a new body's, it waits for that: his right is asked again then.)
	if (Move->IsFalling() || bRightUnknown)
	{
		WaitingMountId = InMountId;
		WaitingMountSerial = Serial;
		WaitingController = Hero->GetController();   // (the request is his player's: another's body is not answered for him)
		bWaitingOwnCall = bOwnCall;
		// (A fall's wait makes no step: his moves since he got on bring it. A wait for his book alone keeps the step he
		// asked with, made when the mount is taken if it is still to be made: ServerTakeMountStep makes none from a place
		// that is not the last one it took.)
		WaitingStepFrom = Move->IsFalling() ? FVector::ZeroVector : FVector(StepFrom);
		WaitingStepEnd = Move->IsFalling() ? FVector::ZeroVector : FVector(StepEnd);
		WaitingMountUntil = GetWorld()->GetTimeSeconds() + UBSNetSettings::Get()->MountWaitSeconds;
		return;
	}
	if (!TakeMount(InMountId, StepFrom, StepEnd, bOwnCall))
	{
		FBSNetRequests::CountFor(TEXT("mount.refused_take"), Hero);
		ClientMountRefused(Serial);
	}
}

void UBSNetHeroComponent::ServerDismount_Implementation()
{
	const FBSNetAudit::FScope Audit(GetOwner(), TEXT("call.dismount"));
	FBSNetRequests::NoteDone();   // (it only ends something: never refused)
	DroppedCalls.Mount.Reset();
	DropWaitingMount(TEXT("he gets off"));   // (as his getting off begins: a request that still waits is not granted after it)
	UBSMountComponent* M = GetMount();
	if (M && M->HasMount())
	{
		M->Dismount();
		M->SetGallopFromNet(false);
		bGettingOff = true;
		bGalloping = false;
		bGallopWanted = false;
	}
}

void UBSNetHeroComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// (The server: a request that still waits ends with the body, counted while the hero can still be named.)
	if (GetOwner() && GetOwner()->HasAuthority())
	{
		DropWaitingMount(TEXT("his body is gone"));
	}
	Super::EndPlay(EndPlayReason);
}

void UBSNetHeroComponent::DropWaitingMount(const TCHAR* Why)
{
	if (WaitingMountId.IsNone())
	{
		return;
	}
	// Ended with no answer: the client that asked has a newer request since, or wants no mount any more, or is no longer
	// this body's (no word goes to a new owner for a request he never made). Counted, so that every request asked has
	// one end: taken, refused or dropped.
	UE_LOG(LogBrokenSky, Display, TEXT("Online: %s's waiting request for the mount '%s' is dropped (%s)"), *IBSHeroPawn::NameOf(GetOwner()), *WaitingMountId.ToString(), Why);
	FBSNetRequests::CountFor(TEXT("mount.wait_dropped"), GetOwner());
	WaitingMountId = FName();
	WaitingController = nullptr;
}

void UBSNetHeroComponent::ServerMountOff_Implementation()
{
	const FBSNetAudit::FScope Audit(GetOwner(), TEXT("call.mountoff"));
	FBSNetRequests::NoteDone();   // (as above)
	DroppedCalls.Mount.Reset();
	DropWaitingMount(TEXT("he wants no mount now"));
	bGallopWanted = false;
	UBSMountComponent* M = GetMount();
	if (!M || !M->HasMount())
	{
		return;   // he is on his feet here already: nothing changes, and nothing is told to the check
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Online: %s is off %s"), *IBSHeroPawn::NameOf(GetOwner()), *M->GetSpec().Id.ToString());
	M->DismountAtOnce();
	MountId = FName();
	bGettingOff = false;
	bGalloping = false;
	if (UBSHeroMovementComponent* Move = GetHeroMovement())
	{
		Move->NoteStateChanged();
	}
}

void UBSNetHeroComponent::ServerGallop_Implementation(bool bOn, uint8 Serial)
{
	const FBSNetAudit::FScope Audit(GetOwner(), TEXT("call.gallop"));
	UBSMountComponent* M = GetMount();
	if (!M)
	{
		return;
	}
	GallopSerialSeen = Serial;
	const FBSNetRequests::FLines Lines(GetOwner());
	DroppedCalls.Gallop.Reset();
	if (bOn && !FBSNetRequests::TakeCall(GetOwner(), TEXT("call.gallop")))
	{
		bGallopWanted = bGallopWanted && bGalloping;
		DroppedCalls.Gallop = Serial;
		return;
	}
	if (bOn && bGalloping)
	{
		FBSNetRequests::NoteDone();
		return;   // his moves said so already (NoteMoveGallops)
	}
	if (!bOn)
	{
		FBSNetRequests::NoteDone();
		bGallopWanted = false;
		bGalloping = false;
		M->SetGallopFromNet(false);
		// Moves he made while still galloping can come after this word: their flag begins no new gallop.
		GallopFlagQuietUntil = GetWorld()->GetTimeSeconds() + 0.75;
		return;
	}
	// A gallop is taken when he rides here and the server's own count of its charge says he has one. A refusal is told
	// to his client, which rides on at a run; without that his moves at a gallop's speed would be over the budget.
	if (!M->HasMount() || bGettingOff || ServerGallopCharge < GallopChargeNeeded())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Online: %s asked for a gallop and was refused (%s; the charge here is at %.0f percent)"), *IBSHeroPawn::NameOf(GetOwner()),
			!M->HasMount() ? TEXT("he is on his feet here") : bGettingOff ? TEXT("he is getting off") : TEXT("the charge"), ServerGallopCharge * 100.f);
		FBSNetRequests::Refuse(GetOwner(), TEXT("call.gallop"), TEXT("not in the saddle, or no charge"), true);
		bGallopWanted = false;
		ClientGallopEnded(ServerGallopCharge, Serial, false);
		return;
	}
	// Only in the saddle. The server's own clip of getting on began a connection's delay after his client's: where he
	// is still getting on here, the gallop is taken the moment he sits (TickServer).
	if (M->GetState() != EBSMountState::Mounted)
	{
		bGallopWanted = true;
		return;
	}
	BeginGallopHere(M);
}

void UBSNetHeroComponent::ServerGallopEndless_Implementation(bool bOn, uint8 Serial)
{
	const FBSNetAudit::FScope Audit(GetOwner(), TEXT("call.endless"));
	const FBSNetRequests::FLines Lines(GetOwner());
	if (bOn && !FBSNetRequests::TakeCall(GetOwner(), TEXT("call.endless")))
	{
		return;
	}
	// The panel's endless stamina: a developer's switch, so the server takes it only
	// where test tools are allowed (FBSNetTools::TestsAllowed: never in a shipping build, and only on a server started
	// with -BSNetTests). Anywhere else it is read as a cheater's ask: refused and counted (said in the log once), and his
	// charge stays the server's own count. On or off, it changes nothing but his own charge here.
	if (bOn && !FBSNetTools::TestsAllowed())
	{
		FBSNetRequests::CountFor(TEXT("dev.stamina_refused"), GetOwner());
		FBSNetRequests::Refuse(GetOwner(), TEXT("call.endless"), TEXT("test tools are not allowed here"), true);
		if (!bEndlessRefusalSaid)
		{
			bEndlessRefusalSaid = true;
			UE_LOG(LogBrokenSky, Display, TEXT("Online: %s asked for endless stamina and was refused (test tools are not allowed on this server)"), *IBSHeroPawn::NameOf(GetOwner()));
		}
		bServerGallopEndless = false;
		ClientGallopEndless(false, Serial, ServerGallopCharge);
		return;
	}
	FBSNetRequests::NoteDone();
	if (bOn != bServerGallopEndless)
	{
		bServerGallopEndless = bOn;
		if (bOn)
		{
			ServerGallopCharge = 1.f;
		}
		FBSNetRequests::CountFor(bOn ? TEXT("dev.stamina_on") : TEXT("dev.stamina_off"), GetOwner());
		UE_LOG(LogBrokenSky, Display, TEXT("Online: the server %s %s's gallop charge full (the panel's endless stamina; the charge is at %.0f percent)"),
			bOn ? TEXT("keeps") : TEXT("no longer keeps"), *IBSHeroPawn::NameOf(GetOwner()), ServerGallopCharge * 100.f);
	}
	ClientGallopEndless(bOn, Serial, ServerGallopCharge);
}

void UBSNetHeroComponent::ServerGlide_Implementation(bool bOn, uint8 EndReason, uint8 Serial)
{
	const FBSNetAudit::FScope Audit(GetOwner(), TEXT("call.glide"));
	UBSGlideComponent* G = GetGlide();
	if (!G)
	{
		return;
	}
	GlideSerialSeen = Serial;
	const FBSNetRequests::FLines Lines(GetOwner());
	DroppedCalls.Glide.Reset();
	if (bOn && !FBSNetRequests::TakeCall(GetOwner(), TEXT("call.glide")))
	{
		DroppedCalls.Glide = Serial;
		return;
	}
	if (bOn && !MayGlide())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Online: %s asked for a glide and was refused (he is on a mount here, or dead)"), *IBSHeroPawn::NameOf(GetOwner()));
		FBSNetRequests::Refuse(GetOwner(), TEXT("call.glide"), TEXT("on a mount, or dead"), true);
		ClientGlideRefused(Serial);
		return;
	}
	if (bOn == bGliding)
	{
		FBSNetRequests::NoteDone();
		return;
	}
	// (Why it ended is his client's word, which every other client is told: one of the game's own reasons, or none.)
	EndReason = EndReason <= static_cast<uint8>(EBSGlideEnd::Moved) ? EndReason : 0;
	bGliding = bOn;
	GlideEnd = bOn ? 0 : EndReason;
	GlideBank = GlideDive = GlideFlare = 0;
	GlideOffAir = 0.f;
	G->SetGlideFromNet(bOn, static_cast<EBSGlideEnd>(EndReason));
	if (UBSHeroMovementComponent* Move = GetHeroMovement())
	{
		Move->NoteStateChanged();
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Online: %s %s"), *IBSHeroPawn::NameOf(GetOwner()),
		bOn ? TEXT("opens his wing") : *FString::Printf(TEXT("ends his glide (%s)"), UBSGlideComponent::EndWord(static_cast<EBSGlideEnd>(EndReason))));
}

void UBSNetHeroComponent::ServerGlidePose_Implementation(int8 Bank, int8 Dive, int8 Flare)
{
	const FBSNetAudit::FScope Audit(GetOwner(), TEXT("call.pose"));
	FBSNetRequests::NoteDone();   // (how his wing leans: shown, and only while he glides)
	if (bGliding)
	{
		GlideBank = Bank;
		GlideDive = FMath::Max<int8>(Dive, 0);
		GlideFlare = FMath::Max<int8>(Flare, 0);
		if (UBSGlideComponent* G = GetGlide())
		{
			G->SetPoseFromNet(GlideBank / 127.f, GlideDive / 127.f, GlideFlare / 127.f);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------
// An AI player's hero (piece N): the server's own choice, shown to every client. No player's request comes here.

bool UBSNetHeroComponent::IsCrowdBodyHere(const TCHAR* Call)
{
	const ACharacter* Hero = GetHero();
	const APlayerState* State = Hero ? Hero->GetPlayerState() : nullptr;
	const AController* Controller = Hero ? Hero->GetController() : nullptr;
	const TCHAR* Why = (!Hero || !Hero->HasAuthority() || !FBSNet::IsDedicatedServer(GetWorld())) ? TEXT("not on a dedicated server")
		: (Controller && Controller->IsPlayerController()) || FBSNet::IsNetDriven(Hero) ? TEXT("a player has him")
		: (!State || !State->IsABot()) ? TEXT("no AI player's state") : nullptr;
	if (!Why)
	{
		return true;
	}
	FBSNetRequests::Count(TEXT("crowd.refused"));
	if (!bSaidNoCrowdBody)
	{
		bSaidNoCrowdBody = true;
		UE_LOG(LogBrokenSky, Warning, TEXT("Online: %s for %s is refused (%s): the crowd's calls are for an AI player's body only"), Call, *IBSHeroPawn::NameOf(GetOwner()), Why);
	}
	return false;
}

bool UBSNetHeroComponent::ServerShowCrowdMount()
{
	const UBSMountComponent* M = GetMount();
	if (!IsCrowdBodyHere(TEXT("the crowd's mount")) || !M)
	{
		return false;
	}
	MountId = M->HasMount() ? M->GetSpec().Id : FName();
	bGettingOff = M->GetState() == EBSMountState::GettingOff;
	bGalloping = false;
	return true;
}

bool UBSNetHeroComponent::ServerShowCrowdGlide()
{
	const UBSGlideComponent* G = GetGlide();
	if (!IsCrowdBodyHere(TEXT("the crowd's wing")) || !G)
	{
		return false;
	}
	const bool bNow = G->IsGliding();
	if (bNow != bGliding)
	{
		bGliding = bNow;
		GlideEnd = bNow ? 0 : static_cast<uint8>(G->GetLastReport().Reason);
		GlideOffAir = 0.f;
	}
	auto Share = [bNow](float Value) { return bNow ? static_cast<int8>(FMath::RoundToInt(Value * 127.f)) : static_cast<int8>(0); };
	GlideBank = Share(G->GetBankShare());
	GlideDive = Share(G->GetDiveShare());
	GlideFlare = Share(G->GetFlareShare());
	return true;
}

void UBSNetHeroComponent::TickServer(float DeltaTime)
{
	const ACharacter* Hero = GetHero();
	UBSMountComponent* M = GetMount();
	const UCharacterMovementComponent* Move = Hero ? Hero->GetCharacterMovement() : nullptr;
	const UBSNetSettings* Net = UBSNetSettings::Get();

	// What was dropped over the calls' limit: his client is told once a tick, with the newest of each, whatever comes after.
	if (DroppedCalls.Mount.IsSet())
	{
		ClientMountRefused(DroppedCalls.Mount.GetValue());
		DroppedCalls.Mount.Reset();
	}
	if (DroppedCalls.Gallop.IsSet())
	{
		if (!bGalloping)
		{
			ClientGallopEnded(ServerGallopCharge, DroppedCalls.Gallop.GetValue(), false);
		}
		DroppedCalls.Gallop.Reset();
	}
	if (DroppedCalls.Glide.IsSet())
	{
		if (!bGliding)
		{
			ClientGlideRefused(DroppedCalls.Glide.GetValue());
		}
		DroppedCalls.Glide.Reset();
	}

	// His right to ride and his own mount, from his book, for his own client (RideRight; sent only when it changes).
	if (Hero)
	{
		FBSNetRideRight Right;
		Right.bKnown = LookUpRideRight(Right.bMay, Right.OwnMount);
		if (!(Right == RideRight))
		{
			RideRight = Right;
		}
	}

	// A mount asked for while he was in the air here, or before his book was: he gets on when his landing (and his book)
	// has come, or not at all. His right is asked again when he stands, when the wait ends, or when a wing or water ends
	// it, and only then: a change of his book while he is still falling ends nothing. The wait's end is final. Each
	// request has one end, counted once (a refusal of his book's named first).
	if (!WaitingMountId.IsNone() && Hero && (!WaitingController.IsValid() || Hero->GetController() != WaitingController.Get()))
	{
		DropWaitingMount(TEXT("his body is not his any more"));
	}
	if (!WaitingMountId.IsNone() && Move)
	{
		const FName Wanted = WaitingMountId;
		const bool bAloft = bGliding || Move->MovementMode == MOVE_Flying;
		const bool bStands = !bAloft && !Move->IsFalling();
		const bool bExpired = GetWorld()->GetTimeSeconds() >= WaitingMountUntil;
		if (!bStands)
		{
			// (He fell while he waited for his book: from here on his moves bring the step, as after any fall.)
			WaitingStepFrom = WaitingStepEnd = FVector::ZeroVector;
		}
		FString Why;
		bool bRightUnknown = false;
		const TCHAR* Refused = bAloft || bStands || bExpired ? RideRefusal(Wanted, bWaitingOwnCall, Why, bRightUnknown) : nullptr;
		if (bAloft || bExpired || Refused)
		{
			WaitingMountId = FName();
			WaitingController = nullptr;
			// (One reason, for the log and the count alike: the book's refusal first, then whether he stood, then his book.)
			const TCHAR* Counted = Refused ? Refused : bAloft || !bStands ? TEXT("mount.refused_no_stand") : bRightUnknown ? TEXT("mount.refused_no_book")
				: TEXT("mount.refused_wait_ended");
			if (!Refused)
			{
				Why = bAloft || !bStands ? TEXT("he did not come to stand here") : bRightUnknown ? TEXT("no book of his came") : TEXT("the wait ended as he came to stand");
			}
			UE_LOG(LogBrokenSky, Display, TEXT("Online: %s asked for the mount '%s' and was refused (%s)"), *IBSHeroPawn::NameOf(Hero), *Wanted.ToString(), *Why);
			FBSNetRequests::CountFor(Counted, Hero);
			FBSNetRequests::CountFor(TEXT("mount.refused_waited"), Hero);   // (beside its reason: refused out of a wait)
			ClientMountRefused(WaitingMountSerial);
		}
		else if (bStands && !bRightUnknown)
		{
			WaitingMountId = FName();
			WaitingController = nullptr;
			// (After a fall his moves since he got on have come by now, and brought the step with them: none is kept for
			// it. After a wait for his book alone the step he asked with is made now, if it is still to be made.)
			if (TakeMount(Wanted, WaitingStepFrom, WaitingStepEnd, bWaitingOwnCall))
			{
				FBSNetRequests::CountFor(TEXT("mount.taken_waited"), Hero);
			}
			else
			{
				FBSNetRequests::CountFor(TEXT("mount.refused_take"), Hero);
				FBSNetRequests::CountFor(TEXT("mount.refused_waited"), Hero);
				ClientMountRefused(WaitingMountSerial);
			}
		}
	}

	// The gallop's charge, counted here as the hero's own client counts it: it drains while he gallops and fills again.
	// The panel's endless stamina keeps it full (ServerGallopEndless).
	const UBSMountSettings* Settings = UBSMountSettings::Get();
	if (bServerGallopEndless)
	{
		ServerGallopCharge = 1.f;
	}
	if (bGalloping && !bServerGallopEndless)
	{
		ServerGallopCharge = FMath::Max(ServerGallopCharge - DeltaTime / FMath::Max(Settings->GallopSeconds, 0.1f), 0.f);
		if (ServerGallopCharge <= 0.f)
		{
			bGalloping = false;
			if (M)
			{
				M->SetGallopFromNet(false);
			}
			ClientGallopEnded(0.f, GallopSerialSeen, true);
		}
	}
	else if (!bGalloping)
	{
		ServerGallopCharge = FMath::Min(ServerGallopCharge + DeltaTime / FMath::Max(Settings->GallopRecoverSeconds, 0.1f), 1.f);
		// A gallop asked for while he was still getting on here: taken the moment he sits.
		if (bGallopWanted && M)
		{
			if (!M->HasMount() || bGettingOff)
			{
				bGallopWanted = false;
			}
			else if (M->GetState() == EBSMountState::Mounted)
			{
				bGallopWanted = false;
				if (ServerGallopCharge >= GallopChargeNeeded())
				{
					BeginGallopHere(M);
				}
				else
				{
					ClientGallopEnded(ServerGallopCharge, GallopSerialSeen, false);
				}
			}
		}
	}

	// A wing the server holds open while it has him on the ground or afloat: his client's word that the glide ended is
	// late or never comes. The server ends it itself, and tells him. (An AI player's glide has no client's word to wait
	// for: his own glide part ends it here, and the crowd sends that end with its reason. A hero whose player has left in
	// a fight has no connection either, and no AI player's state: the server ends his.)
	const APlayerState* GliderState = Hero ? Hero->GetPlayerState() : nullptr;
	if (bGliding && Move && !(GliderState && GliderState->IsABot()))
	{
		GlideOffAir = Move->MovementMode == MOVE_Falling ? 0.f : GlideOffAir + DeltaTime;
		if (GlideOffAir > Net->GlideGroundSeconds)
		{
			const EBSGlideEnd Why = Move->MovementMode == MOVE_Flying ? EBSGlideEnd::Water : EBSGlideEnd::Landed;
			bGliding = false;
			GlideEnd = static_cast<uint8>(Why);
			GlideBank = GlideDive = GlideFlare = 0;
			GlideOffAir = 0.f;
			if (UBSGlideComponent* G = GetGlide())
			{
				G->SetGlideFromNet(false, Why);
			}
			if (UBSHeroMovementComponent* Check = GetHeroMovement())
			{
				Check->NoteStateChanged();
			}
			UE_LOG(LogBrokenSky, Display, TEXT("Online: %s's glide is ended by the server (%s here, and no word from his client)"), *IBSHeroPawn::NameOf(Hero), UBSGlideComponent::EndWord(Why));
			ClientGlideRefused(GlideSerialSeen);
		}
	}
}

// ---------------------------------------------------------------------------------------------------------------
// Another player's hero on a client: what the server sent against what is shown.

void UBSNetHeroComponent::TickOther()
{
	if (!bSavesOnHim)
	{
		bSavesOnHim = true;
		FBSAnimCost::SaveOnOthersHero(GetHero(), true);
	}
	// Another player's body never pulls this player's camera in, as no AI player's, creature's or person's does in
	// single player (BSAIPlayerController): the camera passes through every body but his own. Found in stage 3.1's
	// film: a hero who stood up just in front of the other had that one's camera pressed against his back.
	UCapsuleComponent* Capsule = GetHero()->GetCapsuleComponent();
	if (Capsule && Capsule->GetCollisionResponseToChannel(ECC_Camera) != ECR_Ignore)
	{
		Capsule->SetCollisionResponseToChannel(ECC_Camera, ECR_Ignore);
	}
	if (UBSMountComponent* M = GetMount())
	{
		const FName Shown = M->HasMount() ? M->GetSpec().Id : FName();
		// The server has him riding and not getting off, and here he is getting off the same mount: he got off and on
		// again between two of the server's messages, and this client saw neither. He sits again, at once.
		const bool bMissedRemount = !Shown.IsNone() && Shown == MountId && !bGettingOff && M->GetState() == EBSMountState::GettingOff;
		if (Shown != MountId || bMissedRemount)
		{
			if (!Shown.IsNone())
			{
				M->DismountAtOnce();
			}
			if (!MountId.IsNone())
			{
				// One who was riding before this client saw him sits in the saddle at once; anyone else is seen getting on.
				M->MountFromNet(MountId, !bShownOnce || bMissedRemount);
			}
			// His body changed its shape and his place with it (a step aside, a higher capsule): no easing across that.
			if (UBSHeroMovementComponent* Move = GetHeroMovement())
			{
				Move->SnapProxy();
			}
		}
		if (M->HasMount())
		{
			if (bGettingOff && (M->GetState() == EBSMountState::Mounted || M->GetState() == EBSMountState::GettingOn))
			{
				M->Dismount();
			}
			M->SetGallopFromNet(bGalloping && !bGettingOff);
		}
	}
	if (UBSGlideComponent* G = GetGlide())
	{
		if (G->IsGliding() != bGliding)
		{
			G->SetGlideFromNet(bGliding, static_cast<EBSGlideEnd>(GlideEnd));
		}
		if (bGliding)
		{
			G->SetPoseFromNet(GlideBank / 127.f, GlideDive / 127.f, GlideFlare / 127.f);
		}
	}
	bShownOnce = true;
}

// ---------------------------------------------------------------------------------------------------------------
// What the server's movement check asks.

float UBSNetHeroComponent::GetSpeedCeiling(EMovementMode Mode, bool bGlides) const
{
	if (Mode == MOVE_Flying)
	{
		// Afloat: the swim's own speeds; going afloat he keeps up to 1.4 times the swim's speed of his way, and the
		// current and the push back from a lip carry him on top of his own stroke.
		const UBSSwimComponent* S = GetSwim();
		return S ? 1.4f * FMath::Max3(S->SwimSpeed, S->SwimSideSpeed, S->SwimBackSpeed) + S->LipPushSpeed + 100.f : 600.f;
	}
	if (Mode == MOVE_Falling && bGlides)
	{
		const UBSGlideComponent* G = GetGlide();
		return G ? FMath::Max3(G->DiveSpeed, G->CruiseSpeed, G->FlareSpeed) : 2600.f;
	}
	// On foot his own speed; on a mount the mount's, times the gallop's while the server has him galloping.
	const IBSHeroPawn* Body = Cast<IBSHeroPawn>(GetOwner());
	return Body ? Body->GetTopSpeed() : 600.f;
}

float UBSNetHeroComponent::GetJumpSpeed() const
{
	const ACharacter* Hero = GetHero();
	return Hero ? Hero->GetCharacterMovement()->JumpZVelocity : 520.f;
}

bool UBSNetHeroComponent::IsSwimPlace(const FVector& CapsuleMiddle, float HalfHeight) const
{
	const UBSMoveSubsystem* Waters = UBSMoveSubsystem::Get(this);
	const UBSNetSettings* Net = UBSNetSettings::Get();
	FBSWaterSample Sample;
	if (!Waters || !Waters->WaterAt(CapsuleMiddle, Sample))
	{
		return false;
	}
	// He goes afloat a frame's fall over the surface and comes down to his float line: his feet are never far over the
	// water, and never far under his swim line either (nobody dives in this game).
	const UBSSwimComponent* Own = GetSwim();
	const float Feet = static_cast<float>(CapsuleMiddle.Z) - HalfHeight;
	if (Feet > Sample.SurfaceZ + Net->SwimSlack || (Own && Feet < Sample.SurfaceZ - Own->GetSwimLine() - Net->SwimDeepSlack))
	{
		return false;
	}
	// Deep enough to swim, by his own swim's rule: it takes him afloat where the bed lies his swim line under the
	// surface and stands him up where it is shallower (BSSwimComponent). Where the bed is nearer the surface than
	// that he would be on his feet.
	if (const UBSSwimComponent* S = GetSwim())
	{
		const float Need = S->GetSwimLine() - S->StandBand - Net->SwimBedSlack;
		if (Need > 1.f)
		{
			// The bed is the level's own ground: another swimmer over it is not the bed.
			const FVector From(CapsuleMiddle.X, CapsuleMiddle.Y, Sample.SurfaceZ);
			const FCollisionQueryParams Params(SCENE_QUERY_STAT(BSNetSwimBed), false, GetOwner());
			FHitResult Bed;
			if (GetWorld()->LineTraceSingleByObjectType(Bed, From, From - FVector(0.0, 0.0, Need), FCollisionObjectQueryParams(ECC_WorldStatic), Params))
			{
				return false;
			}
		}
	}
	return true;
}

FString UBSNetHeroComponent::DescribeState() const
{
	const UBSMountComponent* M = GetMount();
	const UBSGlideComponent* G = GetGlide();
	const UBSSwimComponent* S = GetSwim();
	// The emote the server has him in (BSEmoteComponent): emote=dance, emote=none.
	const UBSEmoteComponent* E = GetOwner() ? GetOwner()->FindComponentByClass<UBSEmoteComponent>() : nullptr;
	// The seat he is on (Quests/BSNetSeatComponent): as the server has it, and on a client the one he is seen sitting on.
	const UBSNetSeatComponent* Seat = UBSNetSeatComponent::Of(GetOwner());
	const FName Sat = !Seat ? FName() : GetOwnerRole() == ROLE_Authority ? Seat->GetSeat() : Seat->GetShownSeat();
	return FString::Printf(TEXT("mount=%s riding=%d seat=%d gallop=%d glide=%d swim=%d sat=%s %s"), (M && M->HasMount()) ? *M->GetSpec().Id.ToString() : TEXT("none"),
		(M && M->HasMount()) ? 1 : 0, M ? static_cast<int32>(M->GetState()) : 0, (M && M->IsGalloping()) ? 1 : 0, (G && G->IsGliding()) ? 1 : 0, (S && S->IsSwimming()) ? 1 : 0, Sat.IsNone() ? TEXT("none") : *Sat.ToString().Replace(TEXT(" "), TEXT("_")),
		E ? *E->DescribeState() : TEXT("emote=none"));
}
