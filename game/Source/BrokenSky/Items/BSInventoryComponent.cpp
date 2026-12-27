#include "BSInventoryComponent.h"
#include "BSGameState.h"
#include "BSMountComponent.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSGameSettings.h"
#include "Gear/BSGearSettings.h"
#include "Gear/BSWornComponent.h"
#include "BSHeroCharacter.h"
#include "BSItemSettings.h"
#include "BSItemSubsystem.h"
#include "BSNet.h"
#include "BSRuneSubsystem.h"
#include "BSDraughtEffects.h"
#include "BSText.h"
#include "BrokenSky.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerState.h"

namespace
{
	const FName EffectJump(TEXT("jump_height"));
	const FName EffectCamera(TEXT("camera_distance"));
	const FName EffectQuestExperience(TEXT("quest_xp"));
	const FName EffectMountSpeed(TEXT("mount_speed"));
	const FName EffectKillHeal(TEXT("kill_heal"));
	const int32 SlotTotal = static_cast<int32>(EBSEquipSlot::Count);

	int32 BaseSlots()
	{
		return FMath::Max(UBSItemSettings::Get()->BagSlots, 1);
	}
}

UBSInventoryComponent::UBSInventoryComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	Worn.Init(NAME_None, SlotTotal);
}

TFunction<bool(UBSInventoryComponent& Bag, const UBSInventoryComponent::FAsk& Ask)> UBSInventoryComponent::AskServer;
TFunction<bool(const UBSInventoryComponent& Bag)> UBSInventoryComponent::AsksServerFor;

bool UBSInventoryComponent::IsMirror() const
{
	return FBSNet::IsJoinedClient(GetWorld());
}

void UBSInventoryComponent::Setup(UBSItemSubsystem* InItems)
{
	Items = InItems;
	Slots.Reset();
	Slots.SetNum(BaseSlots());
	Worn.Init(NAME_None, SlotTotal);
	Waiting.Reset();
	Money = 0;
	KitClass = NAME_None;
	bStartArmour = false;
	if (const IBSHeroPawn* Hero = Cast<IBSHeroPawn>(GetOwner()))
	{
		const ACharacter* Body = GetOwner<ACharacter>();
		BaseJump = (Body && Body->GetCharacterMovement()) ? Body->GetCharacterMovement()->JumpZVelocity : 0.f;
		BaseCameraDistance = Hero->GetMaxCameraDistance();
	}
	if (UBSCombatComponent* Combat = GetCombat())
	{
		if (!bBound)
		{
			bBound = true;
			Combat->OnLootReceived.AddDynamic(this, &UBSInventoryComponent::HandleLoot);
			SetupHandle = Combat->OnHeroSetup.AddUObject(this, &UBSInventoryComponent::HandleHeroSetup);
		}
	}
	bQuiet = true;
	HandleHeroSetup();
	bQuiet = false;
}

void UBSInventoryComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UBSCombatComponent* Combat = GetCombat())
	{
		if (bBound)
		{
			Combat->OnLootReceived.RemoveDynamic(this, &UBSInventoryComponent::HandleLoot);
			Combat->OnHeroSetup.Remove(SetupHandle);
		}
	}
	bBound = false;
	Super::EndPlay(EndPlayReason);
}

const FBSItemSpec* UBSInventoryComponent::Find(FName ItemId) const
{
	return Items ? Items->FindItem(ItemId) : nullptr;
}

UBSCombatComponent* UBSInventoryComponent::GetCombat() const
{
	return GetOwner() ? GetOwner()->FindComponentByClass<UBSCombatComponent>() : nullptr;
}

void UBSInventoryComponent::Changed(const TCHAR* Why)
{
	if (!bQuiet)
	{
		OnBagChanged.Broadcast();
		if (Items)
		{
			Items->AskSave(Why);
		}
	}
}

// ------------------------------------------------------------------------------------------------ every frame

void UBSInventoryComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	for (auto It = Cooldowns.CreateIterator(); It; ++It)
	{
		It.Value().X -= DeltaTime;
		if (It.Value().X <= 0.0)
		{
			It.RemoveCurrent();
		}
	}

	// Food at work: it stops when a fight begins, when he is whole, and when it is eaten up. (Online, on his client, the
	// server's bag does this: his health comes with his unit.)
	if (MendLeft > 0.f && IsMirror())
	{
		MendLeft = 0.f;
	}
	if (MendLeft > 0.f)
	{
		UBSCombatComponent* Combat = GetCombat();
		if (!Combat || Combat->IsDead() || Combat->IsInCombat() || Combat->GetHealth() >= Combat->GetMaxHealth())
		{
			if (Items && Combat)
			{
				Items->Note(FString::Printf(TEXT("%s's %s stops working with %.1f s left (%s): %.0f of %.0f"), *Combat->GetUnitName(), *MendingItem.ToString(), MendLeft,
					Combat->IsInCombat() ? TEXT("a fight") : Combat->IsDead() ? TEXT("dead") : TEXT("whole"), Combat->GetHealth(), Combat->GetMaxHealth()));
			}
			MendLeft = 0.f;
		}
		else
		{
			const float Step = FMath::Min(DeltaTime, MendLeft);
			Combat->Restore(MendPerSecond * Step);
			MendLeft -= Step;
			if (MendLeft <= 0.f && Items)
			{
				Items->Note(FString::Printf(TEXT("%s's %s is eaten up: %.0f of %.0f"), *Combat->GetUnitName(), *MendingItem.ToString(), Combat->GetHealth(), Combat->GetMaxHealth()));
			}
		}
	}

	// A trinket's higher jump, on foot only: the mounts set their own jump and put the hero's back when he gets off.
	FitJump();
}

void UBSInventoryComponent::FitJump()
{
	if (BaseJump <= 0.f)
	{
		return;
	}
	const ACharacter* Body = Cast<ACharacter>(GetOwner());
	UCharacterMovementComponent* Move = Body ? Body->GetCharacterMovement() : nullptr;
	const UBSMountComponent* Mount = Body ? Body->FindComponentByClass<UBSMountComponent>() : nullptr;
	if (!Move || (Mount && Mount->HasMount()))
	{
		return;
	}
	const float Percent = GetWornEffect(EffectJump);
	// Height goes with the square of the speed he leaves the ground at.
	const float GearJump = Percent > 0.f ? BaseJump * FMath::Sqrt(1.f + Percent / 100.f) : BaseJump;
	const float Wanted = GearJump * (ABSGameState::Rule(this, TEXT("jump_percent"), 100) / 100.f);
	const bool bOurs = FMath::IsNearlyEqual(Move->JumpZVelocity, BaseJump, 0.5f) || FMath::IsNearlyEqual(Move->JumpZVelocity, JumpGiven, 0.5f);
	if (bOurs && !FMath::IsNearlyEqual(Move->JumpZVelocity, Wanted, 0.5f))
	{
		Move->JumpZVelocity = Wanted;
		JumpGiven = Wanted;
		if (Items)
		{
			Items->Note(FString::Printf(TEXT("the hero leaves the ground at %.0f cm/s (his own: %.0f; a trinket gives %.0f%% of height)"), Wanted, BaseJump, Percent));
		}
	}
}

// ------------------------------------------------------------------------------------------------ reading

int32 UBSInventoryComponent::GetUsedSlots() const
{
	int32 Used = 0;
	for (const FBSBagSlot& Slot : Slots)
	{
		Used += Slot.ItemId.IsNone() ? 0 : 1;
	}
	return Used;
}

bool UBSInventoryComponent::GetItemSpec(FName ItemId, FBSItemSpec& OutSpec) const
{
	if (const FBSItemSpec* Spec = Find(ItemId))
	{
		OutSpec = *Spec;
		return true;
	}
	return false;
}

int32 UBSInventoryComponent::CountOf(FName ItemId) const
{
	int32 Total = 0;
	for (const FBSBagSlot& Slot : Slots)
	{
		Total += Slot.ItemId == ItemId ? Slot.Count : 0;
	}
	for (const FWaiting& Entry : Waiting)
	{
		Total += Entry.ItemId == ItemId ? Entry.Count : 0;
	}
	return Total;
}

int32 UBSInventoryComponent::RoomFor(FName ItemId) const
{
	const FBSItemSpec* Spec = Find(ItemId);
	if (!Spec)
	{
		return 0;
	}
	int32 Room = 0;
	for (const FBSBagSlot& Slot : Slots)
	{
		if (Slot.ItemId.IsNone())
		{
			Room += Spec->MaxStack;
		}
		else if (Slot.ItemId == ItemId)
		{
			Room += FMath::Max(Spec->MaxStack - Slot.Count, 0);
		}
	}
	return Room;
}

int32 UBSInventoryComponent::GetWaitingCount() const
{
	int32 Total = 0;
	for (const FWaiting& Entry : Waiting)
	{
		Total += Entry.Count;
	}
	return Total;
}

void UBSInventoryComponent::GetWaiting(TArray<FBSBagSlot>& OutWaiting) const
{
	OutWaiting.Reset();
	for (const FWaiting& Entry : Waiting)
	{
		FBSBagSlot Row;
		Row.ItemId = Entry.ItemId;
		Row.Count = Entry.Count;
		OutWaiting.Add(Row);
	}
}

FName UBSInventoryComponent::GetWorn(EBSEquipSlot Slot) const
{
	const int32 Index = static_cast<int32>(Slot);
	return (Index > 0 && Worn.IsValidIndex(Index)) ? Worn[Index] : FName();
}

void UBSInventoryComponent::GetWornPieces(TArray<FBSWornPiece>& OutPieces) const
{
	OutPieces.Reset();
	for (int32 Index = 1; Index < SlotTotal; ++Index)
	{
		FBSWornPiece Piece;
		Piece.Slot = static_cast<EBSEquipSlot>(Index);
		Piece.ItemId = Worn.IsValidIndex(Index) ? Worn[Index] : FName();
		OutPieces.Add(Piece);
	}
}

void UBSInventoryComponent::GetShownList(TArray<FName>& OutIds) const
{
	OutIds = Worn;
	OutIds.SetNum(SlotTotal);
	// The accessories that are not drawn on the body (the trinket, the ring) are not shown.
	OutIds[static_cast<int32>(EBSEquipSlot::Trinket)] = NAME_None;
	OutIds[static_cast<int32>(EBSEquipSlot::Ring)] = NAME_None;
	while (OutIds.Num() > 0 && OutIds.Last().IsNone())
	{
		OutIds.Pop();
	}
}

FName UBSInventoryComponent::CooldownKey(const FBSItemSpec& Spec)
{
	return Spec.CooldownGroup.IsNone() ? Spec.Id : Spec.CooldownGroup;
}

float UBSInventoryComponent::GetUseCooldownLeft(FName ItemId) const
{
	// A medicine waits with every other medicine: the wait is kept under the group's name.
	const FBSItemSpec* Spec = Find(ItemId);
	const FVector2D* Wait = Cooldowns.Find(Spec ? CooldownKey(*Spec) : ItemId);
	return Wait ? FMath::Max(static_cast<float>(Wait->X), 0.f) : 0.f;
}

float UBSInventoryComponent::GetUseCooldownTotal(FName ItemId) const
{
	const FBSItemSpec* Spec = Find(ItemId);
	const FVector2D* Wait = Cooldowns.Find(Spec ? CooldownKey(*Spec) : ItemId);
	return Wait ? static_cast<float>(Wait->Y) : 0.f;
}

float UBSInventoryComponent::WeaponPowerOf(const FBSItemSpec* Weapon)
{
	const UBSItemSettings* Settings = UBSItemSettings::Get();
	if (!Weapon)
	{
		return Settings->EmptyHandsPower;
	}
	// Its own power (weapons-002: each weapon of a level and rarity hits differently), else its tier's.
	return Weapon->WeaponPower > 0.f ? Weapon->WeaponPower : Settings->PowerOfTier(Weapon->Tier);
}

float UBSInventoryComponent::GetWeaponPower() const
{
	return WeaponPowerOf(Find(GetWorn(EBSEquipSlot::MainHand)));
}

// ------------------------------------------------------------------------------------------------ what worn things add

FBSGearTotals UBSInventoryComponent::TotalsOf(const TArray<FName>& Pieces) const
{
	FBSGearTotals Totals;
	for (int32 Index = 1; Index < SlotTotal && Index < Pieces.Num(); ++Index)
	{
		const FBSItemSpec* Spec = Pieces[Index].IsNone() ? nullptr : Find(Pieces[Index]);
		if (!Spec)
		{
			continue;
		}
		for (const FBSItemStat& Stat : Spec->Stats)
		{
			Totals.Stats[static_cast<int32>(Stat.Stat)] += Stat.Value;
		}
		if (Spec->EffectKind == EffectJump)
		{
			Totals.JumpPercent += Spec->EffectPercent;
		}
		else if (Spec->EffectKind == EffectCamera)
		{
			Totals.CameraPercent += Spec->EffectPercent;
		}
		else if (Spec->EffectKind == EffectQuestExperience)
		{
			Totals.QuestExperiencePercent += Spec->EffectPercent;
		}
		else if (Spec->EffectKind == EffectMountSpeed)
		{
			Totals.MountSpeedPercent += Spec->EffectPercent;
		}
		else if (Spec->EffectKind == EffectKillHeal)
		{
			Totals.KillHealPercent += Spec->EffectPercent;
		}
	}
	const int32 Main = static_cast<int32>(EBSEquipSlot::MainHand);
	Totals.WeaponPower = WeaponPowerOf(Pieces.IsValidIndex(Main) && !Pieces[Main].IsNone() ? Find(Pieces[Main]) : nullptr);
	return Totals;
}

FBSGearTotals UBSInventoryComponent::GetGearTotals() const
{
	return TotalsOf(Worn);
}

FBSGearTotals UBSInventoryComponent::GetGearTotalsWith(FName ItemId) const
{
	TArray<FName> Pieces = Worn;
	if (Pieces.Num() < SlotTotal)
	{
		Pieces.SetNum(SlotTotal);
	}
	const FBSItemSpec* Spec = Find(ItemId);
	if (Spec && Spec->EquipSlot != EBSEquipSlot::None && Pieces.IsValidIndex(static_cast<int32>(Spec->EquipSlot)))
	{
		Pieces[static_cast<int32>(Spec->EquipSlot)] = ItemId;
	}
	return TotalsOf(Pieces);
}

FBSGearTotals UBSInventoryComponent::GetGearTotalsWithout(EBSEquipSlot Slot) const
{
	TArray<FName> Pieces = Worn;
	if (Pieces.IsValidIndex(static_cast<int32>(Slot)))
	{
		Pieces[static_cast<int32>(Slot)] = NAME_None;
	}
	return TotalsOf(Pieces);
}

FBSGearBonus UBSInventoryComponent::BonusOf(const FBSGearTotals& Totals)
{
	FBSGearBonus Bonus;
	Bonus.Health = Totals.Of(EBSItemStat::Health);
	Bonus.HealthPercent = Totals.Of(EBSItemStat::HealthPercent);
	Bonus.DamagePercent = Totals.Of(EBSItemStat::DamagePercent);
	Bonus.HealingPercent = Totals.Of(EBSItemStat::HealingPercent);
	Bonus.Armour = Totals.Of(EBSItemStat::Armour);
	Bonus.DamageTakenPercent = Totals.Of(EBSItemStat::DamageTakenPercent);
	Bonus.CritPercent = Totals.Of(EBSItemStat::CritPercent);
	Bonus.ExperiencePercent = Totals.Of(EBSItemStat::ExperiencePercent);
	Bonus.QuestExperiencePercent = Totals.QuestExperiencePercent;
	Bonus.KillHealPercent = Totals.KillHealPercent;
	return Bonus;
}

EBSItemResult UBSInventoryComponent::CanWearItem(FName ItemId) const
{
	const FBSItemSpec* Spec = Find(ItemId);
	return Spec ? CanWear(*Spec) : EBSItemResult::NoSuchItem;
}

void UBSInventoryComponent::GetWearClasses(FName ItemId, TArray<FName>& OutClasses) const
{
	OutClasses.Reset();
	const FBSItemSpec* Spec = Find(ItemId);
	if (!Spec)
	{
		return;
	}
	if (!Spec->ForClass.IsNone())
	{
		OutClasses.Add(Spec->ForClass);
	}
	else if (Spec->EquipSlot == EBSEquipSlot::OffHand)
	{
		// The other hand is for the classes that carry something there (CanWear's rule): the Knight and his shield.
		for (const FBSClassGear& Row : UBSGameSettings::Get()->ClassGear)
		{
			FName Main;
			FName Off;
			StartingPieces(Row.Id, Main, Off);
			if (!Off.IsNone())
			{
				OutClasses.AddUnique(Row.Id);
			}
		}
	}
}

bool UBSInventoryComponent::GetUseFacts(FName ItemId, FBSItemUseFacts& OutFacts) const
{
	OutFacts = FBSItemUseFacts();
	const FBSItemSpec* Spec = Find(ItemId);
	if (!Spec || !Spec->bUsable || Spec->EquipSlot != EBSEquipSlot::None)
	{
		return false;
	}
	const UBSItemSettings* Settings = UBSItemSettings::Get();
	const UBSCombatComponent* Combat = GetCombat();
	const float Most = Combat ? Combat->GetMaxHealth() : 0.f;
	OutFacts.bConsumed = Spec->bConsumed;
	OutFacts.bOutOfCombatOnly = Spec->bOutOfCombatOnly;
	OutFacts.BagSlots = Spec->BagSlots;
	OutFacts.bBagAlreadyOpened = Spec->BagSlots > 0 && Slots.Num() > BaseSlots();
	if (Spec->BagSlots <= 0 && Spec->HealNow > 0.f)
	{
		OutFacts.HealNow = Spec->HealNow;
		OutFacts.HealNowShare = Most > 0.f ? Spec->HealNow / Most : 0.f;
	}
	else if (Spec->BagSlots <= 0 && Spec->HealOverSeconds > 0.f)
	{
		// Food: a share of his whole health, evenly over its seconds.
		OutFacts.HealOverShare = Settings->FoodHealShare;
		OutFacts.HealOver = Most * Settings->FoodHealShare;
		OutFacts.HealOverSeconds = Spec->HealOverSeconds;
	}
	// (The whistle calls the mount as the H key does, and the key has no wait: neither has the whistle. A toy that is not
	// in the game yet does nothing when used, and has no wait either.)
	static const FName MountCallKind(TEXT("mount_call"));
	const bool bNoWait = Spec->bConsumed || Spec->Kind == MountCallKind || Settings->ToysNotBuilt.Contains(ItemId);
	OutFacts.Cooldown = Spec->UseCooldown > 0.f ? Spec->UseCooldown : (bNoWait ? 0.f : Settings->ToyCooldown);
	// What using it adds to the bag now: a second pack adds nothing.
	OutFacts.BagSlots = OutFacts.bBagAlreadyOpened ? 0 : Spec->BagSlots;
	OutFacts.CooldownGroup = Spec->CooldownGroup;
	OutFacts.CooldownLeft = GetUseCooldownLeft(ItemId);
	OutFacts.Blesses = Spec->Blesses;
	return true;
}

bool UBSInventoryComponent::GetWeaponFacts(FName ItemId, FBSItemWeaponFacts& OutFacts) const
{
	OutFacts = FBSItemWeaponFacts();
	const FBSItemSpec* Spec = Find(ItemId);
	if (!Spec || Spec->EquipSlot != EBSEquipSlot::MainHand)
	{
		return false;
	}
	// The blow auto-attack repeats is the first skill of the weapon's class (the hero's own when the weapon is anybody's),
	// with this weapon in the hand and the rest of what he wears as it is: the same factor AddHit will use.
	return WeaponFactsWith(Spec->ForClass, GetGearTotalsWith(ItemId), OutFacts);
}

bool UBSInventoryComponent::GetWornWeaponFacts(FName ClassId, FBSItemWeaponFacts& OutFacts) const
{
	return WeaponFactsWith(ClassId, GetGearTotals(), OutFacts);
}

bool UBSInventoryComponent::WeaponFactsWith(FName ClassId, const FBSGearTotals& Totals, FBSItemWeaponFacts& OutFacts) const
{
	OutFacts = FBSItemWeaponFacts();
	const UBSCombatComponent* Combat = GetCombat();
	UBSCombatSubsystem* Rules = Combat ? UBSCombatSubsystem::Get(this) : nullptr;
	if (!Rules)
	{
		return false;
	}
	const FName WeaponClass = ClassId.IsNone() ? Combat->GetClassId() : ClassId;
	const FBSClassSpec* Class = Rules->GetData().FindClass(WeaponClass);
	const FBSSkillSpec* First = nullptr;
	// A weapon of his own class: his own first skill as it lands, with the rank and the talents he holds (Hew, rank 2, from
	// the trainer at level 3), as AddHit uses it (weapons-002). Another class's weapon: that class's own numbers.
	if (WeaponClass == Combat->GetClassId())
	{
		for (const FBSSkillSpec& Skill : Combat->ReadSkills())
		{
			if (Skill.Slot == 1)
			{
				First = &Skill;
				break;
			}
		}
	}
	if (!First && Class)
	{
		for (const FBSSkillSpec& Skill : Class->Skills)
		{
			if (Skill.Slot == 1)
			{
				First = &Skill;
				break;
			}
		}
	}
	if (!First || First->DamageMax <= 0.f)
	{
		return false;
	}
	const float Factor = Combat->DamageFactorWith(Totals.WeaponPower, BonusOf(Totals));
	OutFacts.SkillId = First->Id;
	OutFacts.SkillName = First->Name;
	OutFacts.DamageKind = First->DamageKind;
	OutFacts.DamageMin = FMath::RoundToFloat(First->DamageMin * Factor);
	OutFacts.DamageMax = FMath::RoundToFloat(First->DamageMax * Factor);
	OutFacts.Hits = FMath::Max(First->Hits, 1);
	OutFacts.Interval = FMath::Max(UBSCombatSettings::Get()->AutoAttackSeconds, First->Cooldown);
	// The mean a second over many blows: critical hits counted in at his critical chance with it on (UBSCombatSettings::
	// CritMultiplier), so more critical chance shows as more damage a second.
	const float Crit = UBSCombatComponent::CritChanceOf(BonusOf(Totals));
	const float CritMean = 1.f + Crit * (UBSCombatSettings::Get()->CritMultiplier - 1.f);
	OutFacts.PerSecond = OutFacts.Interval > 0.f ? (OutFacts.DamageMin + OutFacts.DamageMax) * 0.5f * OutFacts.Hits * CritMean / OutFacts.Interval : 0.f;
	OutFacts.Power = Totals.WeaponPower;
	return true;
}

float UBSInventoryComponent::GetWornEffect(FName EffectKind) const
{
	float Percent = 0.f;
	for (int32 Index = 1; Index < SlotTotal; ++Index)
	{
		const FBSItemSpec* Spec = Worn[Index].IsNone() ? nullptr : Find(Worn[Index]);
		if (Spec && Spec->EffectKind == EffectKind)
		{
			Percent += Spec->EffectPercent;
		}
	}
	return Percent;
}

FString UBSInventoryComponent::ResultText(EBSItemResult Result)
{
	switch (Result)
	{
	case EBSItemResult::Done: return BSLOC("Done");
	case EBSItemResult::Empty: return BSLOC("There is nothing there");
	case EBSItemResult::NoSuchItem: return BSLOC("There is no such thing");
	case EBSItemResult::NotUsable: return BSLOC("You cannot use that");
	case EBSItemResult::OnCooldown: return BSLOC("That is not ready yet");
	case EBSItemResult::InCombat: return BSLOC("You cannot do that in a fight");
	case EBSItemResult::NotNeeded: return BSLOC("You do not need that now");
	case EBSItemResult::Dead: return BSLOC("You are dead");
	case EBSItemResult::NotWearable: return BSLOC("You cannot wear that");
	case EBSItemResult::WrongClass: return BSLOC("Your class cannot use that");
	case EBSItemResult::BagFull: return BSLOC("Your bag is full");
	case EBSItemResult::TooPoor: return BSLOC("You do not have enough silver");
	case EBSItemResult::NotSold: return BSLOC("That is not for sale here");
	case EBSItemResult::NotSellable: return BSLOC("Nobody will buy that");
	case EBSItemResult::NotAVendor: return BSLOC("They have nothing to trade");
	case EBSItemResult::NotATrainer: return BSLOC("They have nothing to teach");
	case EBSItemResult::OtherClass: return BSLOC("They teach another class");
	case EBSItemResult::LevelTooLow: return BSLOC("Your level is too low");
	case EBSItemResult::AlreadyKnown: return BSLOC("You know that already");
	case EBSItemResult::TooFar: return BSLOC("You are too far away");
	case EBSItemResult::Busy: return BSLOC("Wait for the server");
	case EBSItemResult::NeedsFirst: return BSLOC("You must learn what comes before it first");
	case EBSItemResult::OtherBranch: return BSLOC("You chose the other way");
	default: return BSLOC("That cannot be done");
	}
}

const TCHAR* UBSInventoryComponent::SlotWord(EBSEquipSlot Slot)
{
	switch (Slot)
	{
	case EBSEquipSlot::MainHand: return TEXT("main_hand");
	case EBSEquipSlot::OffHand: return TEXT("off_hand");
	case EBSEquipSlot::Hands: return TEXT("hands");
	case EBSEquipSlot::Wrists: return TEXT("wrists");
	case EBSEquipSlot::Back: return TEXT("back");
	case EBSEquipSlot::Tabard: return TEXT("tabard");
	case EBSEquipSlot::Neck: return TEXT("neck");
	case EBSEquipSlot::Belt: return TEXT("belt");
	case EBSEquipSlot::Trinket: return TEXT("trinket");
	case EBSEquipSlot::Chest: return TEXT("chest");
	case EBSEquipSlot::Legs: return TEXT("legs");
	case EBSEquipSlot::Feet: return TEXT("feet");
	case EBSEquipSlot::Ring: return TEXT("ring");
	default: return TEXT("none");
	}
}

EBSEquipSlot UBSInventoryComponent::SlotFromWord(const FString& Word)
{
	const FString Clean = Word.TrimStartAndEnd().ToLower().Replace(TEXT(" "), TEXT("_"));
	for (int32 Index = 1; Index < SlotTotal; ++Index)
	{
		if (Clean == SlotWord(static_cast<EBSEquipSlot>(Index)))
		{
			return static_cast<EBSEquipSlot>(Index);
		}
	}
	return EBSEquipSlot::None;
}

int32 UBSInventoryComponent::FindSlotOf(FName ItemId) const
{
	return Slots.IndexOfByPredicate([ItemId](const FBSBagSlot& Slot) { return Slot.ItemId == ItemId; });
}

void UBSInventoryComponent::Describe(TArray<FString>& OutLines) const
{
	FString Contents;
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		if (!Slots[Index].ItemId.IsNone())
		{
			Contents += FString::Printf(TEXT("%s[%d] %s x%d"), Contents.IsEmpty() ? TEXT("") : TEXT(", "), Index, *Slots[Index].ItemId.ToString(), Slots[Index].Count);
		}
	}
	OutLines.Add(FString::Printf(TEXT("bag: %d of %d slots used: %s"), GetUsedSlots(), Slots.Num(), Contents.IsEmpty() ? TEXT("nothing") : *Contents));
	FString Queue;
	for (const FWaiting& Entry : Waiting)
	{
		Queue += FString::Printf(TEXT("%s%s x%d"), Queue.IsEmpty() ? TEXT("") : TEXT(", "), *Entry.ItemId.ToString(), Entry.Count);
	}
	OutLines.Add(FString::Printf(TEXT("waiting for room: %s | purse: %d silver"), Queue.IsEmpty() ? TEXT("nothing") : *Queue, Money));
	FString Pieces;
	for (int32 Index = 1; Index < SlotTotal; ++Index)
	{
		if (!Worn[Index].IsNone())
		{
			Pieces += FString::Printf(TEXT("%s%s=%s"), Pieces.IsEmpty() ? TEXT("") : TEXT(", "), SlotWord(static_cast<EBSEquipSlot>(Index)), *Worn[Index].ToString());
		}
	}
	OutLines.Add(FString::Printf(TEXT("worn: %s | weapon power %.2f"), Pieces.IsEmpty() ? TEXT("nothing") : *Pieces, GetWeaponPower()));
}

// ------------------------------------------------------------------------------------------------ the bag

int32 UBSInventoryComponent::PlaceInSlots(const FBSItemSpec& Spec, int32 Count, int32& OutSlot)
{
	int32 Left = Count;
	const int32 MaxStack = FMath::Max(Spec.MaxStack, 1);
	// Onto stacks of the same item first.
	for (int32 Index = 0; Index < Slots.Num() && Left > 0; ++Index)
	{
		FBSBagSlot& Slot = Slots[Index];
		if (Slot.ItemId == Spec.Id && Slot.Count < MaxStack)
		{
			const int32 Taken = FMath::Min(MaxStack - Slot.Count, Left);
			Slot.Count += Taken;
			Left -= Taken;
			OutSlot = Index;
		}
	}
	// Then into empty slots.
	for (int32 Index = 0; Index < Slots.Num() && Left > 0; ++Index)
	{
		FBSBagSlot& Slot = Slots[Index];
		if (Slot.ItemId.IsNone())
		{
			const int32 Taken = FMath::Min(MaxStack, Left);
			Slot.ItemId = Spec.Id;
			Slot.Count = Taken;
			Left -= Taken;
			OutSlot = Index;
		}
	}
	return Left;
}

int32 UBSInventoryComponent::AddItem(FName ItemId, int32 Count, EBSItemWhy Why)
{
	if (ItemId.IsNone() || Count <= 0)
	{
		return 0;
	}
	if (IsMirror())
	{
		// Online, on a client: the bag is the server's; nothing comes in here but by the server's state.
		UE_LOG(LogBrokenSky, Warning, TEXT("Items: %d x %s for a bag that shows the server's: refused here"), Count, *ItemId.ToString());
		return Count;
	}
	const FBSItemSpec* Spec = Find(ItemId);
	if (!Spec)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Items: the design has no item '%s': %d of it are refused"), *ItemId.ToString(), Count);
		return Count;
	}
	if (Spec->bKept)
	{
		// A thing the bag keeps (the guild emblem) is one of a kind in a bag: a hero has it or has it not. It cannot
		// be thrown away, so a second one could never be got rid of: a reward given again (a hand-in tried twice, a
		// quest reset by a test) adds none and counts as given (the judge's read of quests-002-fix-1).
		const bool bWaits = Waiting.ContainsByPredicate([ItemId](const FWaiting& Entry) { return Entry.ItemId == ItemId && Entry.Count > 0; });
		if (CountOf(ItemId) > 0 || bWaits)
		{
			if (Items)
			{
				Items->Note(FString::Printf(TEXT("the bag has its %s already (%s): no second one is added"), *ItemId.ToString(), bWaits ? TEXT("it waits for room") : TEXT("in a slot")));
			}
			return 0;
		}
		Count = 1;
	}
	if (Why == EBSItemWhy::Loot && Spec->EquipSlot != EBSEquipSlot::None && ABSGameState::Rule(this, TEXT("bind_pickup"), 0))
	{
		if (auto* GS = GetWorld()->GetGameState<ABSGameState>()) GS->BoundEquipment(Cast<APawn>(GetOwner()), ItemId, true);
	}
	int32 Slot = INDEX_NONE;
	const int32 Left = PlaceInSlots(*Spec, Count, Slot);
	const int32 Taken = Count - Left;
	if (Left > 0)
	{
		FWaiting Entry;
		Entry.ItemId = ItemId;
		Entry.Count = Left;
		Entry.Why = Why;
		Waiting.Add(Entry);
	}
	if (Items)
	{
		Items->Note(FString::Printf(TEXT("the bag takes %d x %s%s (now %d of it, %d of %d slots used)"), Taken, *ItemId.ToString(),
			Left > 0 ? *FString::Printf(TEXT("; the bag is full and %d wait for room"), Left) : TEXT(""), CountOf(ItemId), GetUsedSlots(), Slots.Num()));
	}
	if (!bQuiet)
	{
		if (Taken > 0)
		{
			OnItemAdded.Broadcast(ItemId, Taken, Slot, Why);
		}
		if (Left > 0)
		{
			OnBagFull.Broadcast(ItemId, Left);
		}
	}
	Changed(TEXT("an item came in"));
	return Left;
}

void UBSInventoryComponent::DeliverWaiting()
{
	if (bDelivering || Waiting.Num() == 0)
	{
		return;
	}
	bDelivering = true;
	for (int32 Index = 0; Index < Waiting.Num(); ++Index)
	{
		FWaiting& Entry = Waiting[Index];
		const FBSItemSpec* Spec = Find(Entry.ItemId);
		if (!Spec)
		{
			Entry.Count = 0;
			continue;
		}
		int32 Slot = INDEX_NONE;
		const int32 Left = PlaceInSlots(*Spec, Entry.Count, Slot);
		const int32 Taken = Entry.Count - Left;
		Entry.Count = Left;
		if (Taken > 0)
		{
			if (Items)
			{
				Items->Note(FString::Printf(TEXT("there is room now: %d x %s that waited go into the bag (%d still wait)"), Taken, *Entry.ItemId.ToString(), Left));
			}
			if (!bQuiet)
			{
				OnItemAdded.Broadcast(Entry.ItemId, Taken, Slot, Entry.Why);
			}
		}
	}
	Waiting.RemoveAll([](const FWaiting& Entry) { return Entry.Count <= 0; });
	bDelivering = false;
}

int32 UBSInventoryComponent::RemoveItem(FName ItemId, int32 Count)
{
	if (ItemId.IsNone() || Count <= 0)
	{
		return 0;
	}
	if (IsMirror())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Items: taking %d x %s from a bag that shows the server's: refused here"), Count, *ItemId.ToString());
		return 0;
	}
	int32 ToTake = Count;
	for (int32 Index = Waiting.Num() - 1; Index >= 0 && ToTake > 0; --Index)
	{
		if (Waiting[Index].ItemId == ItemId)
		{
			const int32 Taken = FMath::Min(Waiting[Index].Count, ToTake);
			Waiting[Index].Count -= Taken;
			ToTake -= Taken;
		}
	}
	Waiting.RemoveAll([](const FWaiting& Entry) { return Entry.Count <= 0; });
	for (int32 Index = Slots.Num() - 1; Index >= 0 && ToTake > 0; --Index)
	{
		FBSBagSlot& Slot = Slots[Index];
		if (Slot.ItemId == ItemId)
		{
			const int32 Taken = FMath::Min(Slot.Count, ToTake);
			Slot.Count -= Taken;
			ToTake -= Taken;
			if (Slot.Count <= 0)
			{
				Slot = FBSBagSlot();
			}
		}
	}
	const int32 Removed = Count - ToTake;
	if (Removed > 0)
	{
		if (Items)
		{
			Items->Note(FString::Printf(TEXT("%d x %s leave the bag (now %d of it)"), Removed, *ItemId.ToString(), CountOf(ItemId)));
		}
		if (!bQuiet)
		{
			OnItemRemoved.Broadcast(ItemId, Removed);
		}
		DeliverWaiting();
		Changed(TEXT("an item left"));
	}
	return Removed;
}

bool UBSInventoryComponent::RemoveFromSlot(int32 Slot, int32 Count)
{
	if (!Slots.IsValidIndex(Slot) || Slots[Slot].ItemId.IsNone() || Count <= 0 || Slots[Slot].Count < Count)
	{
		return false;
	}
	// A thing the bag keeps (the guild emblem) is not thrown away and not sold: refused here, so on the server too, and
	// by whatever asks to empty a slot later.
	if (const FBSItemSpec* Kept = Find(Slots[Slot].ItemId); Kept && Kept->bKept)
	{
		return false;
	}
	if (IsMirror())
	{
		return AskOrBusy({ .Ask = EAsk::Drop, .A = Slot, .B = Count, .Holds = Slots[Slot].ItemId }) == EBSItemResult::Done;
	}
	const FName ItemId = Slots[Slot].ItemId;
	Slots[Slot].Count -= Count;
	if (Slots[Slot].Count <= 0)
	{
		Slots[Slot] = FBSBagSlot();
	}
	if (!bQuiet)
	{
		OnItemRemoved.Broadcast(ItemId, Count);
	}
	DeliverWaiting();
	Changed(TEXT("an item left"));
	return true;
}

bool UBSInventoryComponent::MoveSlot(int32 From, int32 To)
{
	if (!Slots.IsValidIndex(From) || !Slots.IsValidIndex(To) || From == To || Slots[From].ItemId.IsNone())
	{
		return false;
	}
	if (IsMirror())
	{
		return AskOrBusy({ .Ask = EAsk::Move, .A = From, .B = To, .Holds = Slots[From].ItemId, .HoldsB = Slots[To].ItemId }) == EBSItemResult::Done;
	}
	FBSBagSlot& Source = Slots[From];
	FBSBagSlot& Target = Slots[To];
	if (Target.ItemId == Source.ItemId)
	{
		const FBSItemSpec* Spec = Find(Source.ItemId);
		const int32 MaxStack = Spec ? Spec->MaxStack : 1;
		const int32 Taken = FMath::Min(MaxStack - Target.Count, Source.Count);
		if (Taken <= 0)
		{
			Swap(Source, Target);
		}
		else
		{
			Target.Count += Taken;
			Source.Count -= Taken;
			if (Source.Count <= 0)
			{
				Source = FBSBagSlot();
			}
		}
	}
	else
	{
		Swap(Source, Target);
	}
	DeliverWaiting();
	Changed(TEXT("the bag was put in order"));
	return true;
}

bool UBSInventoryComponent::AddMoney(int32 Change)
{
	if (IsMirror())
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Items: %d silver for a purse that shows the server's: refused here"), Change);
		return false;
	}
	// (Reckoned in a wider number: no change can wrap the purse round past its largest or below nothing.)
	const int64 After = static_cast<int64>(Money) + Change;
	if (After < 0 || After > MAX_int32)
	{
		return false;
	}
	if (Change == 0)
	{
		return true;
	}
	Money += Change;
	if (Items)
	{
		Items->Note(FString::Printf(TEXT("the purse %s %d silver: %d now"), Change > 0 ? TEXT("takes") : TEXT("pays"), FMath::Abs(Change), Money));
	}
	if (!bQuiet)
	{
		OnMoneyChanged.Broadcast(Money, Change);
		if (Items)
		{
			Items->AskSave(TEXT("the purse changed"));
		}
	}
	return true;
}

// ------------------------------------------------------------------------------------------------ using

EBSItemResult UBSInventoryComponent::CanUseSlot(int32 Slot) const
{
	if (!Slots.IsValidIndex(Slot) || Slots[Slot].ItemId.IsNone())
	{
		return EBSItemResult::Empty;
	}
	const FBSItemSpec* Spec = Find(Slots[Slot].ItemId);
	if (!Spec)
	{
		return EBSItemResult::NoSuchItem;
	}
	const UBSCombatComponent* Combat = GetCombat();
	if (Spec->EquipSlot != EBSEquipSlot::None)
	{
		return CanWear(*Spec);
	}
	if (!Spec->bUsable)
	{
		return EBSItemResult::NotUsable;
	}
	if (Combat && Combat->IsDead())
	{
		return EBSItemResult::Dead;
	}
	if (GetUseCooldownLeft(Spec->Id) > 0.f)
	{
		return EBSItemResult::OnCooldown;
	}
	if (Spec->BagSlots > 0)
	{
		return Slots.Num() > BaseSlots() ? EBSItemResult::NotNeeded : EBSItemResult::Done;
	}
	if (Spec->bOutOfCombatOnly && Combat && Combat->IsInCombat())
	{
		return EBSItemResult::InCombat;
	}
	if (Spec->Blesses.Num() > 0)
	{
		// An elixir is drunk only when every blessing it gives is in the data and the rune stones' part is there to time
		// them: a charge is never spent for less than it gives (the judge's read, dreamer-001).
		const FBSRuneData& Runes = UBSRuneSubsystem::GetData();
		for (const FName& Kind : Spec->Blesses)
		{
			if (!Runes.FindBlessing(Kind))
			{
				static TSet<FName> Warned;
				if (!Warned.Contains(Spec->Id))
				{
					Warned.Add(Spec->Id);
					UE_LOG(LogBrokenSky, Warning, TEXT("Items: %s gives the blessing '%s', which no data names: it is not drunk"), *Spec->Id.ToString(),
						*Kind.ToString());
				}
				return EBSItemResult::NotUsable;
			}
		}
		// No body to bless (a bag with no hero), no blessing given: the Hunter's Pie is eaten at full health for its
		// blessing alone, so it is not spent where that would fail (the judge's read, polish-001).
		if (!UBSRuneSubsystem::Get(this) || !GetOwner<APawn>())
		{
			return EBSItemResult::NotUsable;
		}
	}
	// Healing alone is not wanted at full health; a food that blesses besides (the Hunter's Pie, polish-001) is eaten for its
	// blessings all the same.
	if ((Spec->HealNow > 0.f || Spec->HealOverSeconds > 0.f) && Spec->Blesses.Num() == 0 && Combat && Combat->GetHealth() >= Combat->GetMaxHealth())
	{
		return EBSItemResult::NotNeeded;
	}
	return EBSItemResult::Done;
}

EBSItemResult UBSInventoryComponent::UseSlot(int32 Slot)
{
	if (IsMirrorNotReady())
	{
		return EBSItemResult::Busy;   // before what it shows is looked at: it shows nothing of the server's yet
	}
	const EBSItemResult Can = CanUseSlot(Slot);
	if (Can != EBSItemResult::Done)
	{
		return Can;
	}
	if (IsMirror())
	{
		return AskOrBusy({ .Ask = EAsk::Use, .A = Slot, .Holds = Slots[Slot].ItemId });
	}
	const FBSItemSpec Spec = *Find(Slots[Slot].ItemId);
	if (Spec.EquipSlot != EBSEquipSlot::None)
	{
		return EquipFromSlot(Slot);
	}
	UBSCombatComponent* Combat = GetCombat();
	// The numbers the tooltip told him (GetUseFacts) are the numbers applied here.
	FBSItemUseFacts Facts;
	GetUseFacts(Spec.Id, Facts);
	const FString Who = Combat ? Combat->GetUnitName() : FString(TEXT("the hero"));
	if (Spec.bConsumed)
	{
		Slots[Slot].Count -= 1;
		if (Slots[Slot].Count <= 0)
		{
			Slots[Slot] = FBSBagSlot();
		}
	}
	if (Spec.BagSlots > 0)
	{
		Slots.SetNum(Slots.Num() + Spec.BagSlots);
		if (Items)
		{
			Items->Note(FString::Printf(TEXT("%s opens %s: the bag has %d slots now"), *Who, *Spec.Name, Slots.Num()));
		}
	}
	else if (Facts.HealNow > 0.f && Combat)
	{
		if (Items)
		{
			Items->Note(FString::Printf(TEXT("%s drinks %s: %.0f health at once, ready again in %.0f s%s"), *Who, *Spec.Name, Facts.HealNow, Facts.Cooldown,
				Facts.CooldownGroup.IsNone() ? TEXT("") : *FString::Printf(TEXT(" (every %s waits with it)"), *Facts.CooldownGroup.ToString())));
		}
		Combat->ApplyHeal(Facts.HealNow, Combat, Spec.Id);
	}
	else if (Facts.HealOverSeconds > 0.f && Combat)
	{
		MendingItem = Spec.Id;
		MendLeft = Facts.HealOverSeconds;
		MendPerSecond = Facts.HealOver / Facts.HealOverSeconds;
		if (Items)
		{
			Items->Note(FString::Printf(TEXT("%s eats %s: %.1f health a second for %.0f s, out of combat (%.0f of %.0f now)"), *Who, *Spec.Name, MendPerSecond, MendLeft,
				Combat->GetHealth(), Combat->GetMaxHealth()));
		}
	}
	else if (Facts.Blesses.Num() == 0 && Items)
	{
		Items->Note(FString::Printf(TEXT("%s uses %s"), *Who, *Spec.Name));
	}
	if (Facts.Blesses.Num() > 0)
	{
		// An elixir (dreamer-001), or a food that also blesses (polish-001: the hunter's pie of quests-002, healed above):
		// its blessings, given and timed here, where the rules run; his client is told.
		UBSRuneSubsystem* Runes = UBSRuneSubsystem::Get(this);
		APawn* Hero = GetOwner<APawn>();
		int32 Given = 0;
		for (const FName& Kind : Facts.Blesses)
		{
			Given += (Runes && Runes->GrantBlessing(Hero, Kind)) ? 1 : 0;
		}
		// The other players' clients: his body sways for them too (his own screen and steps are his client's).
		if (UBSDraughtEffects* Draughts = UBSDraughtEffects::Get(this))
		{
			Draughts->TellSway(Hero);
		}
		if (Items)
		{
			Items->Note(FString::Printf(TEXT("%s takes %s: %d of %d blessings given (%s); %d left"), *Who, *Spec.Name, Given, Facts.Blesses.Num(),
				*FString::JoinBy(Facts.Blesses, TEXT(", "), [](const FName& Kind) { return Kind.ToString(); }), CountOf(Spec.Id)));
		}
	}
	if (Facts.Cooldown > 0.f)
	{
		Cooldowns.Add(CooldownKey(Spec), FVector2D(Facts.Cooldown, Facts.Cooldown));
	}
	if (!bQuiet)
	{
		OnItemUsed.Broadcast(Spec.Id, Slot);
		if (Spec.bConsumed)
		{
			OnItemRemoved.Broadcast(Spec.Id, 1);
		}
	}
	DeliverWaiting();
	Changed(TEXT("an item was used"));
	return EBSItemResult::Done;
}

// ------------------------------------------------------------------------------------------------ wearing

void UBSInventoryComponent::StartingPieces(FName ClassId, FName& OutMain, FName& OutOff) const
{
	OutMain = NAME_None;
	OutOff = NAME_None;
	if (const FBSClassGear* Row = UBSGameSettings::Get()->FindGear(ClassId))
	{
		if (Find(Row->MainHand.ItemId))
		{
			OutMain = Row->MainHand.ItemId;
		}
		if (!Row->OffHand.ItemId.IsNone() && Row->OffHand.ItemId != Row->MainHand.ItemId && Find(Row->OffHand.ItemId))
		{
			OutOff = Row->OffHand.ItemId;
		}
	}
	if (OutMain.IsNone() && Items)
	{
		OutMain = Items->FindWeaponFor(ClassId, 1);
	}
}

EBSItemResult UBSInventoryComponent::CanWear(const FBSItemSpec& Spec) const
{
	if (Spec.EquipSlot == EBSEquipSlot::None)
	{
		return EBSItemResult::NotWearable;
	}
	const UBSCombatComponent* Combat = GetCombat();
	if (Combat && Combat->IsDead())
	{
		return EBSItemResult::Dead;
	}
	// An item's level sets what its stats may add (design/items.md); it is not a level he needs to wear it. Whether it
	// should be is an open design question (items-001): the quests give their rewards at about their own level.
	return ClassMayWear(Spec) ? EBSItemResult::Done : EBSItemResult::WrongClass;
}

bool UBSInventoryComponent::ClassMayWear(const FBSItemSpec& Spec) const
{
	const UBSCombatComponent* Combat = GetCombat();
	const FName ClassId = Combat ? Combat->GetClassId() : FName();
	if (!Spec.ForClass.IsNone() && Spec.ForClass != ClassId)
	{
		return false;
	}
	if (Spec.EquipSlot == EBSEquipSlot::OffHand)
	{
		// Something for the other hand is for a class that carries something there: the knight and his shield.
		FName Main;
		FName Off;
		StartingPieces(ClassId, Main, Off);
		return !Off.IsNone();
	}
	return true;
}

void UBSInventoryComponent::SetWorn(EBSEquipSlot Slot, FName ItemId)
{
	const int32 Index = static_cast<int32>(Slot);
	if (Index > 0 && Worn.IsValidIndex(Index))
	{
		Worn[Index] = ItemId;
	}
}

EBSItemResult UBSInventoryComponent::EquipFromSlot(int32 Slot)
{
	if (IsMirrorNotReady())
	{
		return EBSItemResult::Busy;
	}
	if (!Slots.IsValidIndex(Slot) || Slots[Slot].ItemId.IsNone())
	{
		return EBSItemResult::Empty;
	}
	const FBSItemSpec* Spec = Find(Slots[Slot].ItemId);
	if (!Spec)
	{
		return EBSItemResult::NoSuchItem;
	}
	const EBSItemResult Can = CanWear(*Spec);
	if (Can != EBSItemResult::Done)
	{
		return Can;
	}
	if (IsMirror())
	{
		return AskOrBusy({ .Ask = EAsk::Equip, .A = Slot, .Holds = Slots[Slot].ItemId });
	}
	const FName ItemId = Spec->Id;
	const EBSEquipSlot Where = Spec->EquipSlot;
	const FName Before = GetWorn(Where);
	if (Slots[Slot].Count > 1)
	{
		// One of a stack is put on; what was worn needs a slot of its own.
		if (!Before.IsNone() && !Slots.ContainsByPredicate([](const FBSBagSlot& Each) { return Each.ItemId.IsNone(); }))
		{
			return EBSItemResult::BagFull;
		}
		Slots[Slot].Count -= 1;
		if (const FBSItemSpec* Old = Find(Before))
		{
			int32 Put = INDEX_NONE;
			PlaceInSlots(*Old, 1, Put);
		}
	}
	else if (Before.IsNone())
	{
		Slots[Slot] = FBSBagSlot();
	}
	else
	{
		Slots[Slot].ItemId = Before;
		Slots[Slot].Count = 1;
	}
	SetWorn(Where, ItemId);
	if (ABSGameState::Rule(this, TEXT("bind_equip"), 0))
	{
		if (auto* GS = GetWorld()->GetGameState<ABSGameState>()) GS->BoundEquipment(Cast<APawn>(GetOwner()), ItemId, true);
	}
	if (Items)
	{
		const UBSCombatComponent* Combat = GetCombat();
		Items->Note(FString::Printf(TEXT("%s puts on %s (%s)%s"), Combat ? *Combat->GetUnitName() : TEXT("the hero"), *ItemId.ToString(), SlotWord(Where),
			Before.IsNone() ? TEXT("") : *FString::Printf(TEXT("; %s goes into the bag"), *Before.ToString())));
	}
	Refit();
	if (!bQuiet)
	{
		OnWornChanged.Broadcast(Where, ItemId, Before);
	}
	DeliverWaiting();
	Changed(TEXT("a piece was put on"));
	return EBSItemResult::Done;
}

EBSItemResult UBSInventoryComponent::Unequip(EBSEquipSlot Slot, int32 ToBagSlot)
{
	if (IsMirrorNotReady())
	{
		return EBSItemResult::Busy;
	}
	const FName ItemId = GetWorn(Slot);
	if (ItemId.IsNone())
	{
		return EBSItemResult::Empty;
	}
	int32 Target = ToBagSlot;
	if (Target < 0)
	{
		Target = Slots.IndexOfByPredicate([](const FBSBagSlot& Each) { return Each.ItemId.IsNone(); });
	}
	if (!Slots.IsValidIndex(Target) || !Slots[Target].ItemId.IsNone())
	{
		return EBSItemResult::BagFull;
	}
	if (IsMirror())
	{
		return AskOrBusy({ .Ask = EAsk::Unequip, .A = static_cast<int32>(Slot), .B = ToBagSlot, .Holds = ItemId });
	}
	Slots[Target].ItemId = ItemId;
	Slots[Target].Count = 1;
	SetWorn(Slot, NAME_None);
	if (Items)
	{
		const UBSCombatComponent* Combat = GetCombat();
		Items->Note(FString::Printf(TEXT("%s takes off %s (%s): into bag slot %d"), Combat ? *Combat->GetUnitName() : TEXT("the hero"), *ItemId.ToString(), SlotWord(Slot), Target));
	}
	Refit();
	if (!bQuiet)
	{
		OnWornChanged.Broadcast(Slot, NAME_None, ItemId);
	}
	Changed(TEXT("a piece was taken off"));
	return EBSItemResult::Done;
}

void UBSInventoryComponent::HandleHeroSetup()
{
	const UBSCombatComponent* Combat = GetCombat();
	const FName ClassId = Combat ? Combat->GetClassId() : FName();
	const FName ClassBefore = KitClass;
	if (ClassId != KitClass && IsMirror())
	{
		// Online, on a client: what he wears is the server's, and comes with its state.
		KitClass = ClassId;
	}
	if (ClassId != KitClass)
	{
		// Another class: his hands hold that class's own pieces, as a new hero's do.
		KitClass = ClassId;
		FName Main;
		FName Off;
		StartingPieces(ClassId, Main, Off);
		const FName MainBefore = GetWorn(EBSEquipSlot::MainHand);
		const FName OffBefore = GetWorn(EBSEquipSlot::OffHand);
		SetWorn(EBSEquipSlot::MainHand, Main);
		SetWorn(EBSEquipSlot::OffHand, Off);
		if (Items)
		{
			Items->Note(FString::Printf(TEXT("%s is a %s: he wields %s%s"), Combat ? *Combat->GetUnitName() : TEXT("the hero"), *ClassId.ToString(),
				Main.IsNone() ? TEXT("nothing") : *Main.ToString(), Off.IsNone() ? TEXT("") : *FString::Printf(TEXT(" and %s"), *Off.ToString())));
		}
		if (!bQuiet)
		{
			OnWornChanged.Broadcast(EBSEquipSlot::MainHand, Main, MainBefore);
			OnWornChanged.Broadcast(EBSEquipSlot::OffHand, Off, OffBefore);
		}
		// A new hero's own choice of basic armour, where one was kept for him (online the server took it with his hero,
		// before this bag was made: UBSItemSubsystem::KeepStartChoice), then his class's own in the places it left.
		TArray<FName> Chosen;
		const APawn* Body = Cast<APawn>(GetOwner());
		if (Items && Body && Items->TakeStartChoice(Body->GetPlayerState(), Chosen))
		{
			WearStartChoice(Chosen);
		}
		// A hero whose save says he has had his start set, read before his class was known, gets no second one (a piece
		// he sold would come back): his class has only now been told, it has not changed (armour-swap-light-001).
		if (!(bStartArmour && ClassBefore.IsNone()))
		{
			WearStartArmour(ClassId);
		}
		// From here his save says so, when his class has a kit: read again, it gives him no second set.
		TArray<FName> Kit;
		if (Items)
		{
			Items->FindStartPieces(ClassId, Kit);
		}
		bStartArmour = bStartArmour || Kit.Num() > 0;
	}
	Refit();
}

int32 UBSInventoryComponent::WearStartArmour(FName ClassId)
{
	TArray<FName> Pieces;
	if (Items)
	{
		Items->FindStartPieces(ClassId, Pieces);
	}
	int32 Put = 0;
	for (const FName& ItemId : Pieces)
	{
		const FBSItemSpec* Spec = Find(ItemId);
		if (!Spec || !GetWorn(Spec->EquipSlot).IsNone() || CanWear(*Spec) == EBSItemResult::WrongClass)
		{
			continue;
		}
		SetWorn(Spec->EquipSlot, ItemId);
		++Put;
		if (!bQuiet)
		{
			OnWornChanged.Broadcast(Spec->EquipSlot, ItemId, FName());
		}
	}
	return Put;
}

int32 UBSInventoryComponent::WearStartChoice(const TArray<FName>& Pieces)
{
	if (IsMirror())
	{
		// Online, on a client: what he wears is the server's, and comes with its state (the choice went with his request).
		return 0;
	}
	int32 Changed = 0;
	bool bPlaced[4] = { false, false, false, false };
	for (const FName& ItemId : Pieces)
	{
		const FBSItemSpec* Spec = Find(ItemId);
		if (!Spec || !Items || !Items->IsBasicPiece(ItemId))
		{
			continue;
		}
		// One piece a place: the first the list names for it.
		const int32 Place = Spec->EquipSlot == EBSEquipSlot::Chest ? 0 : Spec->EquipSlot == EBSEquipSlot::Hands ? 1 : Spec->EquipSlot == EBSEquipSlot::Legs ? 2 : 3;
		if (bPlaced[Place])
		{
			continue;
		}
		bPlaced[Place] = true;
		const FName Before = GetWorn(Spec->EquipSlot);
		if (Before == ItemId)
		{
			continue;
		}
		SetWorn(Spec->EquipSlot, ItemId);
		++Changed;
		if (!bQuiet)
		{
			OnWornChanged.Broadcast(Spec->EquipSlot, ItemId, Before);
		}
	}
	if (Changed > 0)
	{
		Refit();
	}
	return Changed;
}

bool UBSInventoryComponent::ReadSavedArmour(const FJsonObject& Section, TArray<FName>& OutFour)
{
	OutFour.Reset();
	bool bHadStart = false;
	const TSharedPtr<FJsonObject>* Pieces = nullptr;
	if (!Section.TryGetBoolField(TEXT("start_armour"), bHadStart) || !bHadStart || !Section.TryGetObjectField(TEXT("worn"), Pieces) || !Pieces || !Pieces->IsValid())
	{
		return false;
	}
	for (const EBSEquipSlot Place : { EBSEquipSlot::Chest, EBSEquipSlot::Hands, EBSEquipSlot::Legs, EBSEquipSlot::Feet })
	{
		FString Id;
		OutFour.Add((*Pieces)->TryGetStringField(SlotWord(Place), Id) && !Id.IsEmpty() ? FName(*Id) : NAME_None);
	}
	return true;
}

int32 UBSInventoryComponent::PutBackWorn(const TArray<FName>& FourPlaces)
{
	if (IsMirror())
	{
		return 0;
	}
	static const EBSEquipSlot Places[4] = { EBSEquipSlot::Chest, EBSEquipSlot::Hands, EBSEquipSlot::Legs, EBSEquipSlot::Feet };
	int32 Changed = 0;
	for (int32 Row = 0; Row < 4 && Row < FourPlaces.Num(); ++Row)
	{
		const FName ItemId = FourPlaces[Row];
		const FName Before = GetWorn(Places[Row]);
		if (Before == ItemId || (!ItemId.IsNone() && !Find(ItemId)))
		{
			continue;
		}
		SetWorn(Places[Row], ItemId);
		++Changed;
		if (!bQuiet)
		{
			OnWornChanged.Broadcast(Places[Row], ItemId, Before);
		}
	}
	if (Changed > 0)
	{
		Refit();
	}
	return Changed;
}

int32 UBSInventoryComponent::ShowBagOnBody()
{
	// The hands as the bag says (Refit gives the body its pieces), then each place that has a look: the worn component
	// follows only what the bag changes, so a look lent to the body is taken back here, place by place.
	Refit();
	UBSWornComponent* Body = GetOwner() ? GetOwner()->FindComponentByClass<UBSWornComponent>() : nullptr;
	if (!Body)
	{
		return INDEX_NONE;
	}
	int32 Changed = 0;
	TSet<EBSEquipSlot> Seen;
	for (const FBSWornLook& Look : UBSWornSettings::Get()->WornLooks)
	{
		if (Seen.Contains(Look.Slot))
		{
			continue;
		}
		Seen.Add(Look.Slot);
		const FName InBag = GetWorn(Look.Slot);
		if (Body->GetWorn(Look.Slot) != InBag)
		{
			Body->SetWorn(InBag, Look.Slot);
			++Changed;
		}
	}
	return Changed;
}

void UBSInventoryComponent::Refit()
{
	// Everything he wears, summed once: combat takes its part, the body the rest.
	const FBSGearTotals Totals = GetGearTotals();
	UBSCombatComponent* Combat = GetCombat();
	if (Combat)
	{
		Combat->SetGearPower(Totals.WeaponPower);
		Combat->SetGearBonus(BonusOf(Totals));
	}
	IBSHeroPawn* Hero = Cast<IBSHeroPawn>(GetOwner());
	if (!Hero)
	{
		return;
	}
	Hero->SetGearSpeedScale(UBSItemSettings::Get()->GearSpeedScale(Totals.Of(EBSItemStat::SpeedPercent)));
	// An accessory's faster mount (acc-001): the mount's own top speed, times this, while he rides.
	Hero->SetGearMountSpeedScale(1.f + FMath::Max(Totals.MountSpeedPercent, 0.f) / 100.f);
	// The jump at once too (not only at the next frame's tick), so that what is worn and what he does never differ.
	FitJump();
	if (BaseCameraDistance > 0.f)
	{
		Hero->SetMaxCameraDistance(BaseCameraDistance * (1.f + Totals.CameraPercent / 100.f));
	}

	// The pieces his body carries. A weapon with a look of its own (the weapons, +WeaponLooks=, weapons-001) shows its
	// mesh on his class's sockets, with what is worn with it (a quiver) and the other hand of a pair. Else from the gear
	// rows: the row whose main hand is the weapon gives the main hand, what is worn with it and, where the row's other
	// hand is the same item (a pair of knives), that hand too; the row whose off hand is the off-hand item gives the off hand.
	const FName Main = GetWorn(EBSEquipSlot::MainHand);
	const FName Off = GetWorn(EBSEquipSlot::OffHand);
	FBSClassGear Pieces;
	Pieces.Id = TEXT("worn");
	bool bMainFound = Main.IsNone() || UBSGearSettings::MakePieces(Combat ? Combat->GetClassId() : FName(), Main, Pieces);
	// A shield with a look of its own (the shields, shields-001): its mesh on his class's off-hand sockets.
	// One his class does not carry shows nothing: the rows below are not searched for it.
	const FBSWeaponLook* OffLook = Off.IsNone() ? nullptr : UBSGearSettings::LookOf(Off);
	bool bOffFound = Off.IsNone() || UBSGearSettings::MakeOffHand(Combat ? Combat->GetClassId() : FName(), Off, Pieces.OffHand)
		|| (OffLook && OffLook->bOffHand && !OffLook->Mesh.IsNull());
	const TArray<FBSClassGear>& Rows = UBSGameSettings::Get()->ClassGear;
	// His own class's row first, so a piece two rows share comes with his class's sockets.
	const FBSClassGear* Own = UBSGameSettings::Get()->FindGear(Combat ? Combat->GetClassId() : FName());
	for (int32 Index = -1; Index < Rows.Num(); ++Index)
	{
		const FBSClassGear* Row = Index < 0 ? Own : &Rows[Index];
		if (!Row)
		{
			continue;
		}
		if (!bMainFound && Row->MainHand.ItemId == Main)
		{
			bMainFound = true;
			Pieces.MainHand = Row->MainHand;
			Pieces.Worn = Row->Worn;
			if (Off.IsNone() && Row->OffHand.ItemId == Main)
			{
				Pieces.OffHand = Row->OffHand;
			}
		}
		if (!bOffFound && Row->OffHand.ItemId == Off)
		{
			bOffFound = true;
			Pieces.OffHand = Row->OffHand;
		}
	}
	for (const FName& Missing : { bMainFound ? FName() : Main, bOffFound ? FName() : Off })
	{
		if (!Missing.IsNone() && !SaidNoMesh.Contains(Missing))
		{
			SaidNoMesh.Add(Missing);
			UE_LOG(LogBrokenSky, Display, TEXT("Items: no +ClassGear= row shows %s: it is wielded and not seen"), *Missing.ToString());
		}
	}
	Hero->SetGearPieces(Pieces);
}

void UBSInventoryComponent::HandleLoot(UBSCombatComponent* Unit, FName ItemId, int32 Count)
{
	// Online, on his client, the loot is already in the server's bag, which this one shows.
	if (Unit && Unit == GetCombat() && !IsMirror())
	{
		// A creature's coin (the design's drop "silver": the Grey Wolf's, wolf-001) goes into the purse, not the bag.
		static const FName Silver(TEXT("silver"));
		if (ItemId == Silver)
		{
			const int32 Limit = ABSGameState::Rule(this, TEXT("wallet_cap"), 0);
			int32 Credit = Limit ? FMath::Clamp(Count, 0, FMath::Max(0, Limit - Money)) : FMath::Min(Count, MAX_int32 - Money);
			if (auto* GS = GetWorld()->GetGameState<ABSGameState>()) Credit = GS->CollectGuildTax(Cast<APawn>(GetOwner()), Credit);
			AddMoney(Credit);
			return;
		}
		AddItem(ItemId, Count, EBSItemWhy::Loot);
	}
}

// ------------------------------------------------------------------------------------------------ online

void UBSInventoryComponent::ShowServerBag(const TArray<FBSBagSlot>& InSlots, const TArray<FBSBagSlot>& InWaiting, int32 InMoney, const TArray<FName>& InWorn,
	const TMap<FName, FVector2D>& InCooldowns)
{
	Slots = InSlots;
	Waiting.Reset();
	for (const FBSBagSlot& Each : InWaiting)
	{
		if (!Each.ItemId.IsNone() && Each.Count > 0)
		{
			FWaiting& Wait = Waiting.AddDefaulted_GetRef();
			Wait.ItemId = Each.ItemId;
			Wait.Count = Each.Count;
		}
	}
	Cooldowns = InCooldowns;
	struct FWornChange
	{
		EBSEquipSlot Slot;
		FName Now;
		FName Before;
	};
	TArray<FWornChange> WornChanges;
	for (int32 Index = 1; Index < Worn.Num(); ++Index)
	{
		const FName Now = InWorn.IsValidIndex(Index) ? InWorn[Index] : NAME_None;
		if (Worn[Index] != Now)
		{
			WornChanges.Add({ static_cast<EBSEquipSlot>(Index), Now, Worn[Index] });
			Worn[Index] = Now;
		}
	}
	if (WornChanges.Num() > 0)
	{
		Refit();
	}
	const int32 Change = InMoney - Money;
	Money = InMoney;
	if (bQuiet)
	{
		return;
	}
	for (const FWornChange& Each : WornChanges)
	{
		OnWornChanged.Broadcast(Each.Slot, Each.Now, Each.Before);
	}
	if (Change != 0)
	{
		OnMoneyChanged.Broadcast(Money, Change);
	}
	OnBagChanged.Broadcast();
}

// ------------------------------------------------------------------------------------------------ the save

void UBSInventoryComponent::WriteSave(FJsonObject& Out) const
{
	if (const UBSCombatComponent* Combat = GetCombat())
	{
		Out.SetNumberField(TEXT("xp"), Combat->GetExperience());
		// As hurt as he left; a dead hero comes back whole (he stands again at a safe place).
		Out.SetNumberField(TEXT("health"), Combat->IsDead() ? 1.0 : FMath::RoundToDouble(Combat->GetHealthShare() * 1000.0) / 1000.0);
		TArray<FName> Taught;
		Combat->GetTaught(Taught);
		TArray<TSharedPtr<FJsonValue>> Learned;
		for (const FName& SkillId : Taught)
		{
			Learned.Add(MakeShared<FJsonValueString>(SkillId.ToString()));
		}
		Out.SetArrayField(TEXT("learned"), Learned);
	}
	Out.SetNumberField(TEXT("silver"), Money);
	// This hero has had his class's start armour (a new hero when he was made; one from before the swap of the heroes the
	// first time his save was read, ReadSave): a save without the word is from before the swap. The value itself is
	// written: false of a pawn whose class's kit was never given, and read again such a save still gives the start set.
	Out.SetBoolField(TEXT("start_armour"), bStartArmour);
	Out.SetNumberField(TEXT("bag_slots"), Slots.Num());
	TArray<TSharedPtr<FJsonValue>> Bag;
	for (int32 Index = 0; Index < Slots.Num(); ++Index)
	{
		if (!Slots[Index].ItemId.IsNone())
		{
			const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("slot"), Index);
			Row->SetStringField(TEXT("item"), Slots[Index].ItemId.ToString());
			Row->SetNumberField(TEXT("count"), Slots[Index].Count);
			Bag.Add(MakeShared<FJsonValueObject>(Row));
		}
	}
	Out.SetArrayField(TEXT("bag"), Bag);
	TArray<TSharedPtr<FJsonValue>> Queue;
	for (const FWaiting& Entry : Waiting)
	{
		const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
		Row->SetStringField(TEXT("item"), Entry.ItemId.ToString());
		Row->SetNumberField(TEXT("count"), Entry.Count);
		Queue.Add(MakeShared<FJsonValueObject>(Row));
	}
	Out.SetArrayField(TEXT("waiting"), Queue);
	const TSharedRef<FJsonObject> Pieces = MakeShared<FJsonObject>();
	for (int32 Index = 1; Index < SlotTotal; ++Index)
	{
		if (!Worn[Index].IsNone())
		{
			Pieces->SetStringField(SlotWord(static_cast<EBSEquipSlot>(Index)), Worn[Index].ToString());
		}
	}
	Out.SetObjectField(TEXT("worn"), Pieces);
}

void UBSInventoryComponent::ReadSave(const FJsonObject& In)
{
	bQuiet = true;
	UBSCombatComponent* Combat = GetCombat();
	Waiting.Reset();
	Cooldowns.Reset();
	MendLeft = 0.f;
	TSet<FName> Unknown;
	// OutOld: the save's own id, when the design replaced it by the item returned.
	auto Known = [this, &Unknown](const FString& Word, FName* OutOld = nullptr) -> const FBSItemSpec*
	{
		const FName ItemId(*Word.TrimStartAndEnd().ToLower());
		const FBSItemSpec* Spec = Word.IsEmpty() ? nullptr : Find(ItemId);
		// An old item the design replaced (the weapons, weapons-001; the worn things that left with the swap of the
		// heroes, armour-swap-light-001): the save gets the item that took its place.
		const FName Now = (!Spec && Items) ? Items->ReplacedBy(ItemId) : FName();
		if (!Now.IsNone())
		{
			Spec = Find(Now);
			if (Spec && OutOld)
			{
				*OutOld = ItemId;
			}
			if (Spec && !Unknown.Contains(ItemId))
			{
				Unknown.Add(ItemId);
				UE_LOG(LogBrokenSky, Display, TEXT("Items: the save names '%s', which is now %s: swapped"), *Word, *Now.ToString());
			}
		}
		if (!Spec && !Word.IsEmpty() && !Unknown.Contains(ItemId))
		{
			Unknown.Add(ItemId);
			UE_LOG(LogBrokenSky, Display, TEXT("Items: the save names '%s', which the design no longer has: skipped"), *Word);
		}
		return Spec;
	};

	double Number = 0.0;
	int32 SlotCount = BaseSlots();
	if (In.TryGetNumberField(TEXT("bag_slots"), Number))
	{
		SlotCount = FMath::Clamp(FMath::RoundToInt32(Number), BaseSlots(), BaseSlots() + 64);
		// An opened Traveller's Pack was saved as 32 slots in 3.9. Grow it before restoring any
		// slot or waiting stack. Keep the order, the unopened starter bag and any larger save.
		if (SlotCount == 32 && SlotCount > BaseSlots())
		{
			if (const FBSItemSpec* Pack = Find(TEXT("it_travellers_pack")))
			{
				SlotCount = FMath::Max(SlotCount, BaseSlots() + Pack->BagSlots);
			}
		}
	}
	Slots.Reset();
	Slots.SetNum(SlotCount);

	// The worn things that left the game with the swap of the heroes (armour-swap-light-001, L2; design/items.md, "Old
	// saves and the armour"). Each becomes its new item where it lies, but:
	//  - one that was worn, and whose new item goes in another place (the Wyrmscale Bracers, now gloves), is settled
	//    when every worn place has been read: worn there if nothing is, otherwise into the bag;
	//  - one whose new item the bag keeps one of (the Guild Tabard, now the Guild Emblem): the first becomes it, in the
	//    slot it lay in, unless the save names the new item itself anywhere; every other is paid for.
	struct FOldItem
	{
		FName Old;
		const FBSItemSpec* Spec = nullptr;
		EBSEquipSlot Was = EBSEquipSlot::None;
	};
	TArray<FOldItem> Moved;
	// Every item the save names, in the bag, in what waits and in what is worn: known before the first row is placed, so
	// that an old item becomes its kept new item in its own slot at once (the judge, 8 Dec 2026: settled only at the end,
	// its slot stood free meanwhile and another moved piece took it).
	TSet<FName> Named;
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	for (const TCHAR* Field : { TEXT("bag"), TEXT("waiting") })
	{
		if (In.TryGetArrayField(Field, Rows))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Rows)
			{
				const TSharedPtr<FJsonObject>* Row = nullptr;
				FString Word;
				if (Value.IsValid() && Value->TryGetObject(Row) && (*Row)->TryGetStringField(TEXT("item"), Word))
				{
					Named.Add(FName(*Word.TrimStartAndEnd().ToLower()));
				}
			}
		}
	}
	const TSharedPtr<FJsonObject>* Pieces = nullptr;
	const bool bHasWorn = In.TryGetObjectField(TEXT("worn"), Pieces) && Pieces;
	if (bHasWorn)
	{
		// (the same places the worn part is read from below: a word under any other key is no item of his)
		for (int32 Index = 1; Index < SlotTotal; ++Index)
		{
			FString Word;
			if ((*Pieces)->TryGetStringField(SlotWord(static_cast<EBSEquipSlot>(Index)), Word))
			{
				Named.Add(FName(*Word.TrimStartAndEnd().ToLower()));
			}
		}
	}
	// An old item whose new item the bag keeps one of. True: this one becomes the new item (the caller puts one where
	// the old one lay). The others, and all of them when the save holds the new item itself, are paid for.
	TSet<FName> Become;
	int64 Paid = 0;
	auto Becomes = [this, &Named, &Become, &Paid](FName Old, const FBSItemSpec& Spec, int32 Count) -> bool
	{
		const bool bThisOne = !Named.Contains(Spec.Id) && !Become.Contains(Spec.Id);
		const int32 Extra = Count - (bThisOne ? 1 : 0);
		if (bThisOne)
		{
			Become.Add(Spec.Id);
			UE_LOG(LogBrokenSky, Display, TEXT("Items: the save's %s is now his %s"), *Old.ToString(), *Spec.Id.ToString());
		}
		if (Extra > 0)
		{
			const int64 Silver = static_cast<int64>(Items ? Items->PaidForReplaced(Old) : 0) * Extra;
			Paid += Silver;
			UE_LOG(LogBrokenSky, Display, TEXT("Items: the save's %s (%d) cannot become his %s, he has it already: paid for, %lld silver"), *Old.ToString(), Extra, *Spec.Id.ToString(), Silver);
		}
		return bThisOne;
	};
	// One of it into the bag: the slot asked for if it is free, else where there is room. False: the bag is full, it waits.
	auto PutOne = [this](const FBSItemSpec& Spec, int32 Prefer) -> bool
	{
		if (Slots.IsValidIndex(Prefer) && Slots[Prefer].ItemId.IsNone())
		{
			Slots[Prefer].ItemId = Spec.Id;
			Slots[Prefer].Count = 1;
			return true;
		}
		int32 Put = INDEX_NONE;
		if (PlaceInSlots(Spec, 1, Put) > 0)
		{
			FWaiting Entry;
			Entry.ItemId = Spec.Id;
			Entry.Count = 1;
			Waiting.Add(Entry);
			return false;
		}
		return true;
	};
	auto Has = [this](FName ItemId) -> bool
	{
		return CountOf(ItemId) > 0 || Worn.Contains(ItemId) || Waiting.ContainsByPredicate([ItemId](const FWaiting& Entry) { return Entry.ItemId == ItemId && Entry.Count > 0; });
	};

	if (In.TryGetArrayField(TEXT("bag"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Rows)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FString Word;
			if (!Value.IsValid() || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("item"), Word))
			{
				continue;
			}
			FName Old;
			const FBSItemSpec* Spec = Known(Word, &Old);
			if (!Spec)
			{
				continue;
			}
			int32 Count = (*Row)->TryGetNumberField(TEXT("count"), Number) ? FMath::RoundToInt32(Number) : 1;
			Count = FMath::Clamp(Count, 1, 100000);
			const int32 Index = (*Row)->TryGetNumberField(TEXT("slot"), Number) ? FMath::RoundToInt32(Number) : INDEX_NONE;
			if (!Old.IsNone() && Spec->bKept)
			{
				if (!Becomes(Old, *Spec, Count))
				{
					continue;
				}
				Count = 1;
			}
			if (Slots.IsValidIndex(Index) && Slots[Index].ItemId.IsNone())
			{
				const int32 Here = FMath::Min(Count, FMath::Max(Spec->MaxStack, 1));
				Slots[Index].ItemId = Spec->Id;
				Slots[Index].Count = Here;
				Count -= Here;
			}
			if (Count > 0)
			{
				int32 Put = INDEX_NONE;
				const int32 Left = PlaceInSlots(*Spec, Count, Put);
				if (Left > 0)
				{
					FWaiting Entry;
					Entry.ItemId = Spec->Id;
					Entry.Count = Left;
					Waiting.Add(Entry);
				}
			}
		}
	}
	if (In.TryGetArrayField(TEXT("waiting"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Value : *Rows)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			FString Word;
			if (!Value.IsValid() || !Value->TryGetObject(Row) || !(*Row)->TryGetStringField(TEXT("item"), Word))
			{
				continue;
			}
			FName Old;
			if (const FBSItemSpec* Spec = Known(Word, &Old))
			{
				int32 Count = FMath::Clamp((*Row)->TryGetNumberField(TEXT("count"), Number) ? FMath::RoundToInt32(Number) : 1, 1, 100000);
				if (!Old.IsNone() && Spec->bKept)
				{
					if (!Becomes(Old, *Spec, Count))
					{
						continue;
					}
					Count = 1;
				}
				FWaiting Entry;
				Entry.ItemId = Spec->Id;
				Entry.Count = Count;
				Waiting.Add(Entry);
			}
		}
	}
	Money = In.TryGetNumberField(TEXT("silver"), Number) ? FMath::Clamp(FMath::RoundToInt32(Number), 0, 100000000) : 0;

	// What is worn: only if the file says (an older file keeps the class's own pieces); a piece he may not wear goes into the bag.
	KitClass = Combat ? Combat->GetClassId() : FName();
	bool bMainLost = false;
	bool bOffLost = false;
	if (bHasWorn)
	{
		for (int32 Index = 1; Index < SlotTotal; ++Index)
		{
			const EBSEquipSlot Where = static_cast<EBSEquipSlot>(Index);
			FString Word;
			(*Pieces)->TryGetStringField(SlotWord(Where), Word);
			FName Old;
			const FBSItemSpec* Spec = Known(Word, &Old);
			// (His class's rule alone: a hero read while he lies dead keeps what he wore, and wears nothing of another class.)
			const bool bWearable = Spec && Spec->EquipSlot == Where && ClassMayWear(*Spec);
			// A weapon in his hands that the design no longer has, or one he may not hold now (another class's: it goes
			// into the bag), leaves his hands empty although he held something.
			bMainLost |= Where == EBSEquipSlot::MainHand && !bWearable && !Word.TrimStartAndEnd().IsEmpty() && Word.TrimStartAndEnd() != TEXT("none");
			// The same for the other hand (shields-001): a knight whose shield the design no longer has keeps one.
			bOffLost |= Where == EBSEquipSlot::OffHand && !bWearable && !Word.TrimStartAndEnd().IsEmpty() && Word.TrimStartAndEnd() != TEXT("none");
			if (bWearable)
			{
				Worn[Index] = Spec->Id;
			}
			else
			{
				Worn[Index] = NAME_None;
				if (Spec && !Old.IsNone())
				{
					// The design replaced it: where its new item goes is settled below, when every place has been read.
					Moved.Add({ Old, Spec, Where });
				}
				else if (Spec)
				{
					int32 Put = INDEX_NONE;
					if (PlaceInSlots(*Spec, 1, Put) > 0)
					{
						FWaiting Entry;
						Entry.ItemId = Spec->Id;
						Entry.Count = 1;
						Waiting.Add(Entry);
					}
				}
			}
		}
		for (const FOldItem& Piece : Moved)
		{
			const EBSEquipSlot To = Piece.Spec->EquipSlot;
			if (Piece.Spec->bKept)
			{
				if (Becomes(Piece.Old, *Piece.Spec, 1))
				{
					PutOne(*Piece.Spec, INDEX_NONE);
				}
			}
			else if (To != EBSEquipSlot::None && GetWorn(To).IsNone() && ClassMayWear(*Piece.Spec))
			{
				Worn[static_cast<int32>(To)] = Piece.Spec->Id;
				UE_LOG(LogBrokenSky, Display, TEXT("Items: the save's %s was worn (%s): its %s is worn (%s)"), *Piece.Old.ToString(), SlotWord(Piece.Was), *Piece.Spec->Id.ToString(), SlotWord(To));
			}
			else
			{
				const bool bInBag = PutOne(*Piece.Spec, INDEX_NONE);
				UE_LOG(LogBrokenSky, Display, TEXT("Items: the save's %s was worn (%s): its %s %s"), *Piece.Old.ToString(), SlotWord(Piece.Was), *Piece.Spec->Id.ToString(),
					bInBag ? TEXT("goes into the bag") : TEXT("waits for room in the bag"));
			}
		}
	}
	else
	{
		FName Main;
		FName Off;
		StartingPieces(KitClass, Main, Off);
		Worn.Init(NAME_None, SlotTotal);
		SetWorn(EBSEquipSlot::MainHand, Main);
		SetWorn(EBSEquipSlot::OffHand, Off);
		// His armour: the one rule below (the judge, 8 Dec 2026: given here as well, a save that says "start_armour" and
		// has no "worn" got the set a second time, and a piece in his bag was not seen).
	}
	// What the old items that could not be changed are paid, into the purse (counted in 64 bits; the purse's own limit).
	Money = static_cast<int32>(FMath::Clamp<int64>(static_cast<int64>(Money) + Paid, 0, 100000000));
	// A hero from before the swap of the heroes has no armour: his clothes were part of his body (armour-swap-light-001;
	// lane gear's decision by design point 5, each class starts in its own default). The first time his save is read he
	// gets his class's start set, once: a save written from then on says "start_armour". A piece he has already is not
	// given again; a piece whose place is free is worn; one whose place is taken (he wore gloves) goes into the bag.
	// (No level is needed to wear a thing, CanWear.) While the items or his class are not known nothing can be given,
	// and his save goes on saying that he has not had it.
	bool bHadStart = false;
	bStartArmour = In.TryGetBoolField(TEXT("start_armour"), bHadStart) && bHadStart;
	if (!bStartArmour && Items && !KitClass.IsNone())
	{
		// His class is the one asked at the top of this read, and ClassMayWear asks the same; the pieces are the design's
		// own items (FindStartPieces walks them), so each is found. Said from here on when his class has a kit.
		TArray<FName> Start;
		Items->FindStartPieces(KitClass, Start);
		bStartArmour = Start.Num() > 0;
		for (const FName& ItemId : Start)
		{
			const FBSItemSpec* Spec = Find(ItemId);
			if (!Spec || Spec->EquipSlot == EBSEquipSlot::None || Has(ItemId) || !ClassMayWear(*Spec))
			{
				continue;
			}
			if (GetWorn(Spec->EquipSlot).IsNone())
			{
				Worn[static_cast<int32>(Spec->EquipSlot)] = ItemId;
				UE_LOG(LogBrokenSky, Display, TEXT("Items: the save is from before the armour: he wears his class's %s (%s)"), *ItemId.ToString(), SlotWord(Spec->EquipSlot));
			}
			else
			{
				const bool bInBag = PutOne(*Spec, INDEX_NONE);
				UE_LOG(LogBrokenSky, Display, TEXT("Items: the save is from before the armour: his class's %s %s (he wears %s)"), *ItemId.ToString(),
					bInBag ? TEXT("goes into the bag") : TEXT("waits for room in the bag"), *GetWorn(Spec->EquipSlot).ToString());
			}
		}
	}
	// No hero is left with nothing in his hands (weapons-001): a save whose weapon the design no longer has (and no
	// weapon took its place, +replaced), or whose weapon he may not hold, gives him his class's own start weapon. Hands
	// he emptied himself stay empty, so a weapon put in the bag and loaded again is not given twice.
	if (bMainLost && GetWorn(EBSEquipSlot::MainHand).IsNone())
	{
		FName Main;
		FName Off;
		StartingPieces(KitClass, Main, Off);
		if (!Main.IsNone())
		{
			SetWorn(EBSEquipSlot::MainHand, Main);
			UE_LOG(LogBrokenSky, Display, TEXT("Items: the save left his hands empty: he holds his class's %s"), *Main.ToString());
		}
	}
	// No knight is left without a shield (shields-001): the old Roadwarden's Shield is +replaced by the start shield; a
	// shield the design no longer has, and nothing replaced, gives him his class's start shield. One he took off himself
	// stays off.
	if (bOffLost && GetWorn(EBSEquipSlot::OffHand).IsNone())
	{
		FName Main;
		FName Off;
		StartingPieces(KitClass, Main, Off);
		if (!Off.IsNone())
		{
			SetWorn(EBSEquipSlot::OffHand, Off);
			UE_LOG(LogBrokenSky, Display, TEXT("Items: the save left his other hand empty: he carries his class's %s"), *Off.ToString());
		}
	}

	if (Combat)
	{
		const TArray<TSharedPtr<FJsonValue>>* Learned = nullptr;
		if (In.TryGetArrayField(TEXT("learned"), Learned))
		{
			TArray<FName> Taught;
			for (const TSharedPtr<FJsonValue>& Value : *Learned)
			{
				FString Word;
				if (Value.IsValid() && Value->TryGetString(Word) && !Word.IsEmpty())
				{
					Taught.Add(FName(*Word));
				}
			}
			Combat->SetTaught(Taught);
		}
		const int32 Experience = In.TryGetNumberField(TEXT("xp"), Number) ? FMath::RoundToInt32(Number) : 0;
		const float Share = In.TryGetNumberField(TEXT("health"), Number) ? static_cast<float>(Number) : 1.f;
		Combat->RestoreState(Experience, FMath::Clamp(Share, 0.1f, 1.f));
	}
	bQuiet = false;
	Refit();
	// "Read me again": the slots, the purse, what is worn.
	OnBagChanged.Broadcast();
	OnMoneyChanged.Broadcast(Money, 0);
}

int32 UBSInventoryComponent::RecordingBagCapacity() const
{
	const FBSItemSpec* Pack = Find(TEXT("it_travellers_pack"));
	return BaseSlots() + (Pack ? Pack->BagSlots : 0);
}

bool UBSInventoryComponent::FillRecordingBag(TConstArrayView<FName> Gear)
{
	if (IsMirror() || !GetWorld() || GetWorld()->GetNetMode() != NM_Standalone) return false;
	const int32 Capacity = RecordingBagCapacity();
	if (Gear.Num() > Capacity) return false;
	// All kit entries are single, wearable pieces. Validate the entire replacement before
	// touching the rehearsal inventory. Do not put extras in the player's delivery queue.
	TArray<FBSBagSlot> Replacement;
	Replacement.SetNum(Capacity);
	for (int32 Index = 0; Index < Gear.Num(); ++Index)
	{
		if (CanWearItem(Gear[Index]) != EBSItemResult::Done) return false;
		Replacement[Index].ItemId = Gear[Index];
		Replacement[Index].Count = 1;
	}
	Slots = MoveTemp(Replacement);
	Waiting.Reset();
	OnBagChanged.Broadcast();
	return true;
}

void UBSInventoryComponent::PrepareRecordingBag(TFunctionRef<void()> Fill)
{
	if (IsMirror() || !GetWorld() || GetWorld()->GetNetMode() != NM_Standalone) return;
	ResetState();
	{
		TGuardValue<bool> Quiet(bQuiet, true);
		Fill();
	}
	ShowBagOnBody();
	OnBagChanged.Broadcast();
	OnMoneyChanged.Broadcast(Money, 0);
}

void UBSInventoryComponent::ResetState()
{
	bQuiet = true;
	Slots.Reset();
	Slots.SetNum(BaseSlots());
	Waiting.Reset();
	Cooldowns.Reset();
	MendLeft = 0.f;
	Money = 0;
	Worn.Init(NAME_None, SlotTotal);
	KitClass = NAME_None;
	bStartArmour = false;
	HandleHeroSetup();
	if (UBSCombatComponent* Combat = GetCombat())
	{
		Combat->RestoreState(0, 1.f);
	}
	bQuiet = false;
	OnBagChanged.Broadcast();
	OnMoneyChanged.Broadcast(Money, 0);
}
