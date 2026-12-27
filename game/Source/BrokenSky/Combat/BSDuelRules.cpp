#include "BSDuelRules.h"
#include "BSDuelMath.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSGameState.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSMountComponent.h"
#include "BSNet.h"
#include "BSNetCombat.h"
#include "BSNetRealm.h"
#include "BSPartyQuestion.h"
#include "BSPlayerState.h"
#include "BSWorldRules.h"
#include "GameFramework/PlayerController.h"
#include "Net/UnrealNetwork.h"

void UBSDuelRules::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(UBSDuelRules, Consent);
}

bool UBSDuelRules::SetChoice(APlayerController* From, APawn* Body, bool bCombat, int32 Choice)
{
	if (!From || !Body || !Body->HasAuthority() || From->GetPawn() != Body || Body->GetController() != From
		|| UBSNetRealm::IsBeforeRecord(Body) || Choice < 0 || Choice > (bCombat ? 2 : 1)) return false;
	const auto* Unit = UBSCombatSubsystem::GetCombatOf(Body);
	if (!Unit || Unit->GetFaction() != EBSFaction::Heroes) return false;
	if (bCombat)
	{
		const auto* State = Body->GetPlayerState<ABSPlayerState>();
		if (!FBSNet::IsDedicatedServer(Body->GetWorld()) || !State || !State->HasHero()) return false;
		if (Choice && (Unit->IsDead() || Unit->IsInCombat() || !ABSGameState::Rule(Unit, TEXT("pvp"), 0)
			|| !BSDuelMath::Consents(Choice, ABSGameState::Rule(Unit, TEXT("pvp_drop"), 0) != 0))) return false;
	}
	else if (Choice && !ABSGameState::Rule(Unit, TEXT("personal_lock"), 0)) return false;

	auto* Options = Body->FindComponentByClass<UBSDuelRules>();
	if (!Options)
	{
		if (!Choice) return true;
		Options = NewObject<UBSDuelRules>(Body);
		Options->SetIsReplicated(true);
		Options->RegisterComponent();
	}
	if (bCombat)
	{
		Options->Consent = uint8(Choice);
		Body->ForceNetUpdate();
	}
	else Options->bLockXP = Choice != 0;
	return true;
}

bool UBSDuelRules::CanFight(const UBSCombatComponent* First, const UBSCombatComponent* Second)
{
	if (!First || !Second || First == Second || First->GetFaction() != EBSFaction::Heroes
		|| Second->GetFaction() != EBSFaction::Heroes) return false;
	const auto* World = First->GetWorld();
	if (!World || World != Second->GetWorld() || FBSNet::IsSinglePlayer(World)
		|| !ABSGameState::Rule(First, TEXT("pvp"), 0)) return false;
	const auto* A = Cast<APawn>(First->GetOwner());
	const auto* B = Cast<APawn>(Second->GetOwner());
	const auto* Left = A ? A->FindComponentByClass<UBSDuelRules>() : nullptr;
	const auto* Right = B ? B->FindComponentByClass<UBSDuelRules>() : nullptr;
	if (!Left || !Right || !Left->Consent || !Right->Consent) return false;
	if (!ABSGameState::GuildCombatAllowed(A, B)) return false;
	if (FBSNet::IsDedicatedServer(World) && (!A->IsPlayerControlled() || !B->IsPlayerControlled()
		|| UBSNetRealm::IsBeforeRecord(A) || UBSNetRealm::IsBeforeRecord(B))) return false;

	bool bSafe = false;
	if (ABSGameState::Rule(First, TEXT("safe_zones"), 0))
	{
		auto* Combat = UBSCombatSubsystem::Get(First);
		if (!Combat || Combat->GetData().SafePlaces.IsEmpty()) return false;
		for (const auto& Place : Combat->GetData().SafePlaces)
		{
			const FVector Center = Place.bHasStand ? Place.Stand : Place.Pos;
			if (FVector::DistSquared(A->GetActorLocation(), Center) <= 1440000.0
				|| FVector::DistSquared(B->GetActorLocation(), Center) <= 1440000.0)
			{
				bSafe = true;
				break;
			}
		}
	}
	return BSDuelMath::CanFight(true, ABSGameState::Rule(First, TEXT("pvp_drop"), 0) != 0,
		Left->Consent, Right->Consent, FMath::Min(First->GetLevel(), Second->GetLevel()),
		ABSGameState::Rule(First, TEXT("newbie"), 10), bSafe, FBSPartyQuestion::AreTogether(World, A, B),
		ABSGameState::Rule(First, TEXT("friendly_fire"), 0) != 0);
}

EBSSkillResult UBSDuelRules::Strike(UBSCombatComponent* Attacker, UBSCombatComponent* Target, const FBSSkillSpec& Skill)
{
	// A manual basic attack between consenting players. No area effects, queued hits or automatic swings.
	if (!Attacker || !Target || !FBSNet::IsDedicatedServer(Attacker->GetWorld()) || Attacker->GetTarget() != Target
		|| Skill.Slot != 1 || Skill.Target != EBSSkillTarget::Enemy || !Skill.bBuilt || Skill.DamageMax <= 0.f
		|| !Attacker->IsThereFor(Target) || !CanFight(Attacker, Target)) return EBSSkillResult::WrongTarget;
	if (Attacker->IsDead()) return EBSSkillResult::Dead;
	if (Target->IsDead() || Target->IsEvading()) return EBSSkillResult::TargetDead;
	if (Attacker->IsStunned()) return EBSSkillResult::Stunned;
	const auto* Mount = Attacker->GetOwner()->FindComponentByClass<UBSMountComponent>();
	if (Attacker->IsDashing() || Attacker->IsCasting() || (Mount && Mount->HasMount())) return EBSSkillResult::Busy;
	auto* Options = Attacker->GetOwner()->FindComponentByClass<UBSDuelRules>();
	const double Now = Attacker->GetWorld()->GetTimeSeconds();
	if (!Options || Options->NextStrike > Now) return EBSSkillResult::OnCooldown;
	TArray<FBSSkillView> Views;
	Attacker->GetSkillViews(Views);
	const auto* View = Views.FindByPredicate([&Skill](const FBSSkillView& Row) { return Row.Spec.Id == Skill.Id; });
	if (!View || !View->bKnown) return EBSSkillResult::NotLearned;
	if (View->CooldownLeft > 0.f) return EBSSkillResult::OnCooldown;
	const float Gap = Attacker->GetDistanceTo(Target);
	if (Gap > Skill.Range) return EBSSkillResult::OutOfRange;
	if (Gap < Skill.MinRange) return EBSSkillResult::TooClose;
	if (!Attacker->HasLineOfSight(Target)) return EBSSkillResult::NotInSight;
	Options->NextStrike = Now + FMath::Max(Attacker->GetAutoAttackInterval(), Skill.CastTime);
	Attacker->StrikeFor(Target, Attacker->GetDamageBuffMultiplier(), Skill.Id);
	return EBSSkillResult::Started;
}

bool UBSDuelRules::LocksXP(const UBSCombatComponent* Unit)
{
	if (!Unit || !Unit->GetOwner() || !ABSGameState::Rule(Unit, TEXT("personal_lock"), 0)) return false;
	const auto* Options = Unit->GetOwner()->FindComponentByClass<UBSDuelRules>();
	return Options && Options->bLockXP;
}

int32 UBSDuelRules::LevelCap(const UBSCombatComponent* Unit, int32 RealmCap)
{
	// A guest is an unsaved player admitted by a dedicated server without the accounts service.
	const auto* Pawn = Unit ? Cast<APawn>(Unit->GetOwner()) : nullptr;
	if (!Pawn || !FBSNet::IsDedicatedServer(Unit->GetWorld()) || !Pawn->IsPlayerControlled()
		|| UBSNetRealm::Get(Unit)) return RealmCap;
	const auto& Rules = FBSWorldRules::Get();
	const int32* Index = Rules.Indices.Find(TEXT("guest_cap"));
	if (!Index || !Rules.Specs.IsValidIndex(*Index) || !Rules.Specs[*Index].bActive) return RealmCap;
	return FMath::Min(RealmCap, ABSGameState::Rule(Unit, TEXT("guest_cap"), 25));
}

int32 UBSDuelRules::Overflow(UBSCombatComponent* Unit, int32 Current, int32 Award, int32 Need)
{
	if (!Unit || Award <= 0 || !FBSNet::RunsWorldRules(Unit->GetWorld())) return 0;
	const int32 Mode = ABSGameState::Rule(Unit, TEXT("overflow"), 0);
	if (Mode == 1) return BSDuelMath::Banked(Current, Award, Need);
	if (Mode == 2 && Award >= 100)
	{
		auto* Bag = UBSItemSubsystem::GetInventoryOf(Unit->GetOwner());
		const int32 Silver = Award / 100;
		if (Bag && ABSGameState::PurseAllows(Unit, Bag->GetMoney(), int64(Bag->GetMoney()) + Silver))
			Bag->AddMoney(Silver);
	}
	return 0;
}

void UBSDuelRules::ResolveKill(UBSCombatComponent* Winner, UBSCombatComponent* Defeated)
{
	if (!Winner || !Defeated || !FBSNet::IsDedicatedServer(Winner->GetWorld()) || !Defeated->IsDead()
		|| !CanFight(Winner, Defeated)) return;
	auto* Net = Winner->GetWorld()->GetSubsystem<UBSNetCombatSubsystem>();
	if (!Net || !Net->AllowDuelReward(Winner, Defeated)) return;
	const int32 XP = BSDuelMath::KillXP(Defeated->GetLevel(), ABSGameState::Rule(Winner, TEXT("pvp_rewards"), 100),
		ABSGameState::Rule(Winner, TEXT("karma"), 10));
	if (XP > 0) Winner->GiveExperience(XP, Defeated->GetUnitName(), UBSCombatComponent::EExperienceSource::Combat);

	// Account-backed heroes require an atomic two-inventory transaction.
	if (UBSNetRealm::Get(Winner) || !ABSGameState::Rule(Winner, TEXT("pvp_drop"), 0)) return;
	auto* Bag = UBSItemSubsystem::GetInventoryOf(Defeated->GetOwner());
	auto* Recipient = UBSItemSubsystem::GetInventoryOf(Winner->GetOwner());
	if (!Bag || !Recipient || Bag == Recipient) return;
	// Only ordinary, saleable loot. AddItem queues the item when all slots are full.
	for (int32 Slot = 0; Slot < Bag->GetSlotCount(); ++Slot)
	{
		const FName Item = Bag->ReadSlots()[Slot].ItemId;
		FBSItemSpec Spec;
		if (Item.IsNone() || !Bag->GetItemSpec(Item, Spec) || Spec.bKept || Spec.Kind != TEXT("loot")
			|| Spec.Quality != TEXT("common") || Spec.SellSilver <= 0) continue;
		if (Bag->RemoveFromSlot(Slot, 1)) Recipient->AddItem(Item, 1, EBSItemWhy::Loot);
		break;
	}
}
