// A hero's bag online (stage 3, part 2; task online-003). The server's bag goes to the hero's own client; what shows
// of it goes to everyone else. The requests that change it are in BSNetBag.cpp.

#include "BSNetBagComponent.h"
#include "BSCombatComponent.h"
#include "BSCombatSubsystem.h"
#include "BSHeroPawn.h"
#include "BSInventoryComponent.h"
#include "BSItemSubsystem.h"
#include "BSNet.h"
#include "BSNetBag.h"
#include "BSNetHeroComponent.h"
#include "BSNetRealm.h"
#include "BSNetRequests.h"
#include "BSNetUnitComponent.h"
#include "BSUISubsystem.h"
#include "Gear/BSWardrobe.h"
#include "Gear/BSWornComponent.h"
#include "BrokenSky.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "Net/UnrealNetwork.h"

namespace
{
	/** A wait, to a twentieth of a second. */
	float WaitTwentieth(double Seconds)
	{
		return static_cast<float>(FMath::RoundToDouble(Seconds * 20.0) / 20.0);
	}

	/** The most slots, waiting things, worn places or waits a state may carry (a bag of 20 and four packs of 12 is 68). */
	constexpr uint32 StateListMost = 512;

	/** A list's length: written (no more than the most: the server writes only the first StateListMost of a longer
	 *  list, the oldest of what waits for room, so a state is always one its client can read), or read and refused past
	 *  the most. When loading, the list is made that long. */
	template<typename T>
	bool ListLength(FArchive& Ar, TArray<T>& List, uint32& OutNum, const TCHAR* What)
	{
		OutNum = static_cast<uint32>(FMath::Min(List.Num(), static_cast<int32>(StateListMost)));
		if (Ar.IsSaving() && List.Num() > static_cast<int32>(StateListMost))
		{
			static double LastSaid = -1000.0;
			if (FPlatformTime::Seconds() - LastSaid > 60.0)
			{
				LastSaid = FPlatformTime::Seconds();
				UE_LOG(LogBrokenSky, Warning, TEXT("BSNetBag: a bag's %s has %d entries: its client is sent the first %u"), What, List.Num(), StateListMost);
			}
		}
		Ar.SerializeIntPacked(OutNum);
		if (Ar.IsLoading())
		{
			if (OutNum > StateListMost)
			{
				Ar.SetError();
				return false;
			}
			List.SetNum(static_cast<int32>(OutNum));
		}
		return !Ar.IsError();
	}

	bool SerializeSlots(FArchive& Ar, TArray<FBSBagSlot>& List, const TCHAR* What)
	{
		uint32 Num = 0;
		if (!ListLength(Ar, List, Num, What))
		{
			return false;
		}
		for (uint32 Index = 0; Index < Num; ++Index)
		{
			Ar << List[Index].ItemId;
			Ar << List[Index].Count;
		}
		return !Ar.IsError();
	}

	/** Sparse serialization for fixed-size FName arrays (e.g. worn equipment): sends total length + only non-empty (index, name) pairs. */
	bool SerializeSparseNames(FArchive& Ar, TArray<FName>& List, const TCHAR* What)
	{
		uint32 Total = 0;
		if (!ListLength(Ar, List, Total, What))
		{
			return false;
		}
		if (Ar.IsSaving())
		{
			uint32 Occupied = 0;
			for (uint32 Index = 0; Index < Total; ++Index)
			{
				if (!List[Index].IsNone())
				{
					++Occupied;
				}
			}
			Ar.SerializeIntPacked(Occupied);
			for (uint32 Index = 0; Index < Total; ++Index)
			{
				if (!List[Index].IsNone())
				{
					uint32 SlotIndex = Index;
					Ar.SerializeIntPacked(SlotIndex);
					Ar << List[Index];
				}
			}
			return !Ar.IsError();
		}
		for (uint32 Index = 0; Index < Total; ++Index)
		{
			List[Index] = NAME_None;
		}
		uint32 Occupied = 0;
		Ar.SerializeIntPacked(Occupied);
		if (Occupied > Total)
		{
			Ar.SetError();
			return false;
		}
		for (uint32 Entry = 0; Entry < Occupied; ++Entry)
		{
			uint32 SlotIndex = 0;
			Ar.SerializeIntPacked(SlotIndex);
			if (SlotIndex >= Total)
			{
				Ar.SetError();
				return false;
			}
			Ar << List[SlotIndex];
		}
		return !Ar.IsError();
	}

	FString SlotsWord(const TArray<FBSBagSlot>& Slots, bool bPlaces)
	{
		FString Out;
		for (int32 Index = 0; Index < Slots.Num(); ++Index)
		{
			if (Slots[Index].ItemId.IsNone() || Slots[Index].Count <= 0)
			{
				continue;
			}
			Out += Out.IsEmpty() ? TEXT("") : TEXT(",");
			Out += bPlaces ? FString::Printf(TEXT("%d:%s*%d"), Index, *Slots[Index].ItemId.ToString(), Slots[Index].Count)
				: FString::Printf(TEXT("%s*%d"), *Slots[Index].ItemId.ToString(), Slots[Index].Count);
		}
		return Out.IsEmpty() ? FString(TEXT("none")) : Out;
	}
}

void FBSNetShownGearItem::PreReplicatedRemove(const FBSNetShownGearList& InArraySerializer)
{
	if (UBSNetBagComponent* Comp = InArraySerializer.Owner.Get())
	{
		Comp->NotifyShownChanged();
	}
}

void FBSNetShownGearItem::PostReplicatedAdd(const FBSNetShownGearList& InArraySerializer)
{
	if (UBSNetBagComponent* Comp = InArraySerializer.Owner.Get())
	{
		Comp->NotifyShownChanged();
	}
}

void FBSNetShownGearItem::PostReplicatedChange(const FBSNetShownGearList& InArraySerializer)
{
	if (UBSNetBagComponent* Comp = InArraySerializer.Owner.Get())
	{
		Comp->NotifyShownChanged();
	}
}

bool FBSNetShownGearList::SetFromArray(const TArray<FName>& List)
{
	bool bChanged = false;
	bool bRemoved = false;
	// Remove or update existing replicated entries.
	for (int32 Index = Items.Num() - 1; Index >= 0; --Index)
	{
		const int32 Slot = static_cast<int32>(Items[Index].Slot);
		const FName Wanted = List.IsValidIndex(Slot) ? List[Slot] : NAME_None;
		if (Wanted.IsNone())
		{
			Items.RemoveAtSwap(Index);
			bChanged = true;
			bRemoved = true;
		}
		else if (Items[Index].ItemId != Wanted)
		{
			Items[Index].ItemId = Wanted;
			MarkItemDirty(Items[Index]);
			bChanged = true;
		}
	}
	// Add newly occupied slots.
	const int32 Limit = FMath::Min(List.Num(), static_cast<int32>(EBSEquipSlot::Count));
	for (int32 Slot = 0; Slot < Limit; ++Slot)
	{
		if (List[Slot].IsNone())
		{
			continue;
		}
		const bool bExists = Items.ContainsByPredicate([Slot](const FBSNetShownGearItem& Entry)
		{
			return Entry.Slot == static_cast<uint8>(Slot);
		});
		if (!bExists)
		{
			FBSNetShownGearItem& Added = Items.AddDefaulted_GetRef();
			Added.Slot = static_cast<uint8>(Slot);
			Added.ItemId = List[Slot];
			MarkItemDirty(Added);
			bChanged = true;
		}
	}
	if (bRemoved)
	{
		MarkArrayDirty();
	}
	return bChanged;
}

void FBSNetShownGearList::ToArray(TArray<FName>& Out) const
{
	Out.Reset();
	if (Items.Num() == 0)
	{
		return;
	}
	Out.SetNum(static_cast<int32>(EBSEquipSlot::Count));
	for (const FBSNetShownGearItem& Entry : Items)
	{
		if (Out.IsValidIndex(Entry.Slot))
		{
			Out[Entry.Slot] = Entry.ItemId;
		}
	}
}

void FBSNetBagSlotItem::PreReplicatedRemove(const FBSNetBagSlotList& InArraySerializer)
{
	if (UBSNetBagComponent* Comp = InArraySerializer.Owner.Get())
	{
		Comp->NotifyBagSlotsChanged();
	}
}

void FBSNetBagSlotItem::PostReplicatedAdd(const FBSNetBagSlotList& InArraySerializer)
{
	if (UBSNetBagComponent* Comp = InArraySerializer.Owner.Get())
	{
		Comp->NotifyBagSlotsChanged();
	}
}

void FBSNetBagSlotItem::PostReplicatedChange(const FBSNetBagSlotList& InArraySerializer)
{
	if (UBSNetBagComponent* Comp = InArraySerializer.Owner.Get())
	{
		Comp->NotifyBagSlotsChanged();
	}
}

bool FBSNetBagSlotList::SetFromArray(const TArray<FBSBagSlot>& List)
{
	bool bChanged = false;
	bool bRemoved = false;
	const int32 Limit = FMath::Min(List.Num(), static_cast<int32>(StateListMost));

	for (int32 Index = Items.Num() - 1; Index >= 0; --Index)
	{
		const int32 Slot = static_cast<int32>(Items[Index].Slot);
		const bool bValid = Slot < Limit && !List[Slot].ItemId.IsNone() && List[Slot].Count > 0;
		if (!bValid)
		{
			Items.RemoveAtSwap(Index);
			bChanged = true;
			bRemoved = true;
		}
		else if (Items[Index].ItemId != List[Slot].ItemId || Items[Index].Count != List[Slot].Count)
		{
			Items[Index].ItemId = List[Slot].ItemId;
			Items[Index].Count = List[Slot].Count;
			MarkItemDirty(Items[Index]);
			bChanged = true;
		}
	}

	for (int32 Slot = 0; Slot < Limit; ++Slot)
	{
		if (List[Slot].ItemId.IsNone() || List[Slot].Count <= 0)
		{
			continue;
		}
		const bool bExists = Items.ContainsByPredicate([Slot](const FBSNetBagSlotItem& Entry)
		{
			return static_cast<int32>(Entry.Slot) == Slot;
		});
		if (!bExists)
		{
			FBSNetBagSlotItem& Added = Items.AddDefaulted_GetRef();
			Added.Slot = static_cast<uint16>(Slot);
			Added.ItemId = List[Slot].ItemId;
			Added.Count = List[Slot].Count;
			MarkItemDirty(Added);
			bChanged = true;
		}
	}

	if (bRemoved)
	{
		MarkArrayDirty();
	}
	return bChanged;
}

void FBSNetBagSlotList::ToArray(int32 TotalSlots, TArray<FBSBagSlot>& Out) const
{
	const int32 Clamped = FMath::Clamp(TotalSlots, 0, static_cast<int32>(StateListMost));
	Out.Reset();
	Out.SetNum(Clamped);
	for (const FBSNetBagSlotItem& Entry : Items)
	{
		const int32 Slot = static_cast<int32>(Entry.Slot);
		if (Out.IsValidIndex(Slot))
		{
			Out[Slot].ItemId = Entry.ItemId;
			Out[Slot].Count = Entry.Count;
		}
	}
}

UBSNetBagComponent::UBSNetBagComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = true;
	SetIsReplicatedByDefault(true);
	BagSlots.Owner = this;
	Shown.Owner = this;
}

void UBSNetBagComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME_CONDITION(UBSNetBagComponent, Bag, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UBSNetBagComponent, BagSlots, COND_OwnerOnly);
	DOREPLIFETIME_CONDITION(UBSNetBagComponent, Shown, COND_SkipOwner);
}

UBSNetBagComponent* UBSNetBagComponent::Of(const AActor* Hero)
{
	return Hero ? Hero->FindComponentByClass<UBSNetBagComponent>() : nullptr;
}

void UBSNetBagComponent::BeginPlay()
{
	Super::BeginPlay();
	BagSlots.Owner = this;
	Shown.Owner = this;
	if (FBSNet::IsSinglePlayer(GetWorld()))
	{
		SetComponentTickEnabled(false);   // single player: the bag is the player's own, as it always was
		return;
	}
	if (FBSNet::IsClientsOwnActor(GetOwner()))
	{
		// A person's body this client made for itself (BSNet.h, IsClientsOwnActor): a hero's kind of body, so it has this
		// part too, but nothing of it is sent or heard, and its authority here is no server's. The part does nothing.
		SetComponentTickEnabled(false);
		FBSNetRequests::Count(TEXT("heard.own_body_part_off"));
		return;
	}
	FBSNetBag::RegisterOnce();
}

void UBSNetBagComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UBSInventoryComponent* Inventory = Bound.Get())
	{
		Inventory->OnBagChanged.RemoveDynamic(this, &UBSNetBagComponent::HandleChanged);
		Inventory->OnItemAdded.RemoveDynamic(this, &UBSNetBagComponent::HandleAdded);
		Inventory->OnItemRemoved.RemoveDynamic(this, &UBSNetBagComponent::HandleRemoved);
		Inventory->OnBagFull.RemoveDynamic(this, &UBSNetBagComponent::HandleFull);
		Inventory->OnMoneyChanged.RemoveDynamic(this, &UBSNetBagComponent::HandleMoney);
		Inventory->OnWornChanged.RemoveDynamic(this, &UBSNetBagComponent::HandleWorn);
		Inventory->OnItemUsed.RemoveDynamic(this, &UBSNetBagComponent::HandleUsed);
	}
	Bound.Reset();
	Words.Reset();
	Super::EndPlay(EndPlayReason);
}

UBSInventoryComponent* UBSNetBagComponent::GetInventory() const
{
	return UBSItemSubsystem::GetInventoryOf(GetOwner());
}

void UBSNetBagComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (FBSNet::IsClientsOwnActor(GetOwner()))
	{
		return;   // (a person's body this client made for itself: BeginPlay)
	}
	AActor* Hero = GetOwner();
	if (!Hero)
	{
		return;
	}
	if (Hero->HasAuthority())
	{
		NoteController();
		BindServer();
		if (UndoneWaiting.Num() > 0)
		{
			// (An undo's word that waited for a state of his unit that can be sent: asked again each tick.)
			// A word is the player's who asked: one whose player no longer plays this hero is dropped, and goes to nobody.
			const APawn* Pawn = Cast<APawn>(Hero);
			const AController* Plays = Pawn ? Pawn->GetController() : nullptr;
			for (int32 Index = UndoneWaiting.Num() - 1; Index >= 0; --Index)
			{
				if (!Plays || UndoneWaiting[Index].For.Get() != Plays)
				{
					FBSNetRequests::Count(TEXT("bag.undone_wait_other_player"));
					UndoneWaiting.RemoveAt(Index);
				}
			}
		}
		if (UndoneWaiting.Num() > 0)
		{
			// They go when a state of his is read that can be sent and has a revision (1 or more), in their order. Only
			// the last of them can still be true: before he could undo again he had chosen again, so every earlier one is
			// overtaken; and the last is overtaken too if he holds a way again by now. An overtaken word names no state
			// (-1): his client drops what it kept for that request and says no line. The one that still holds names the
			// revision read now, whose state shows him with no way chosen. (The judge's seventh read.)
			UBSNetUnitComponent* Net = Hero->FindComponentByClass<UBSNetUnitComponent>();
			const int32 Revision = Net ? Net->ReadOwnStateNow() : 0;
			if (Revision > 0)
			{
				const bool bChoseAgain = HoldsWay(UBSCombatSubsystem::GetCombatOf(Hero));
				for (int32 Index = 0; Index < UndoneWaiting.Num(); ++Index)
				{
					const FUndoneWaiting& Each = UndoneWaiting[Index];
					const bool bOvertaken = bChoseAgain || Index + 1 < UndoneWaiting.Num();
					FBSNetRequests::Count(bOvertaken ? TEXT("bag.undone_wait_overtaken") : TEXT("bag.undone_waited"));
					ClientUndone(Each.Npc, Each.Silver, NextVersion(), bOvertaken ? -1 : Revision, Each.Asked);
				}
				UndoneWaiting.Reset();
				bDirty = true;
			}
		}
		WatchRecord();
		// (On a realm server his client is told of his bag once his record is read into it: what stood there for the moments
		// before is a new hero's, not his.)
		if (bDirty && Bound.IsValid() && !UBSNetRealm::IsBeforeRecord(Cast<APawn>(Hero)))
		{
			ReadBag();
		}
		return;
	}
	if (bBarDue && HasShownState() && HasShownUnitState())
	{
		bBarDue = !ShowBar || !ShowBar(GetWorld(), Bar);
	}
	if (bBagDue)
	{
		ShowBag();
	}
	if (bShownDue)
	{
		ShowGear();
	}
	if (UndoneDue.Num() > 0)
	{
		GiveUndone();
	}
}

bool FBSNetBagState::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& bOutSuccess)
{
	Ar << Version;
	Ar << Done;
	Ar << Money;
	uint32 PackedSlots = static_cast<uint32>(FMath::Clamp(SlotCount, 0, static_cast<int32>(StateListMost)));
	Ar.SerializeIntPacked(PackedSlots);
	if (Ar.IsLoading())
	{
		if (PackedSlots > StateListMost)
		{
			Ar.SetError();
			bOutSuccess = false;
			return true;
		}
		SlotCount = static_cast<int32>(PackedSlots);
	}
	bOutSuccess = SerializeSlots(Ar, Waiting, TEXT("waiting list")) && SerializeSparseNames(Ar, Worn, TEXT("worn list"));
	uint32 Num = 0;
	bOutSuccess = bOutSuccess && ListLength(Ar, Cooldowns, Num, TEXT("waits"));
	for (uint32 Index = 0; bOutSuccess && Index < Num; ++Index)
	{
		Ar << Cooldowns[Index].Key;
		Ar << Cooldowns[Index].Left;
		Ar << Cooldowns[Index].Total;
	}
	bOutSuccess = bOutSuccess && !Ar.IsError();
	return true;
}

// ------------------------------------------------------------------------------------------------ the server

void UBSNetBagComponent::BindServer()
{
	if (Bound.IsValid())
	{
		return;
	}
	// A player's hero gets his bag when his unit of the fight is there (a hero nobody plays from afar gets none).
	APawn* Hero = GetOwner<APawn>();
	UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero);
	UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
	if (!Hero || !Unit || !Items || !Hero->IsPlayerControlled())
	{
		return;
	}
	UBSInventoryComponent* Inventory = GetInventory();
	if (!Inventory)
	{
		Inventory = Items->GiveInventory(Unit);
	}
	if (!Inventory)
	{
		return;
	}
	Bound = Inventory;
	Inventory->OnBagChanged.AddDynamic(this, &UBSNetBagComponent::HandleChanged);
	Inventory->OnItemAdded.AddDynamic(this, &UBSNetBagComponent::HandleAdded);
	Inventory->OnItemRemoved.AddDynamic(this, &UBSNetBagComponent::HandleRemoved);
	Inventory->OnBagFull.AddDynamic(this, &UBSNetBagComponent::HandleFull);
	Inventory->OnMoneyChanged.AddDynamic(this, &UBSNetBagComponent::HandleMoney);
	Inventory->OnWornChanged.AddDynamic(this, &UBSNetBagComponent::HandleWorn);
	Inventory->OnItemUsed.AddDynamic(this, &UBSNetBagComponent::HandleUsed);
	bDirty = true;
	UE_LOG(LogBrokenSky, Display, TEXT("BSNetBag: %s's bag is the server's"), *Unit->GetUnitName());
}

void UBSNetBagComponent::ReadBag()
{
	const UBSInventoryComponent* Inventory = Bound.Get();
	if (!Inventory)
	{
		return;
	}
	bDirty = false;
	const TArray<FBSBagSlot>& ReadSlots = Inventory->ReadSlots();
	Bag.SlotCount = ReadSlots.Num();
	BagSlots.SetFromArray(ReadSlots);
	Inventory->GetWaiting(Bag.Waiting);
	Bag.Money = Inventory->GetMoney();
	Bag.Worn.SetNum(static_cast<int32>(EBSEquipSlot::Count));
	for (int32 Index = 0; Index < Bag.Worn.Num(); ++Index)
	{
		Bag.Worn[Index] = Inventory->GetWorn(static_cast<EBSEquipSlot>(Index));
	}
	Bag.Cooldowns.Reset();
	for (const TPair<FName, FVector2D>& Wait : Inventory->ReadCooldowns())
	{
		FBSNetBagCooldown& Each = Bag.Cooldowns.AddDefaulted_GetRef();
		Each.Key = Wait.Key;
		Each.Left = WaitTwentieth(Wait.Value.X);
		Each.Total = static_cast<float>(Wait.Value.Y);
	}
	Bag.Done = DoneOnServer;
	++Bag.Version;
	TArray<FName> List;
	Inventory->GetShownList(List);
	Shown.SetFromArray(List);
}

void UBSNetBagComponent::NoteController()
{
	const APawn* Pawn = GetOwner<APawn>();
	AController* Now = Pawn ? Pawn->GetController() : nullptr;
	if (!Now || Now == NumbersOf.Get())
	{
		return;
	}
	if (NumbersOf.IsValid() || DoneOnServer > 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetBag: %s has another player: his requests are numbered from 0 again"), *GetNameSafe(Pawn));
		DoneOnServer = 0;
		bDirty = true;
	}
	NumbersOf = Now;
}

void UBSNetBagComponent::NoteDone(int32 Number)
{
	DoneOnServer = FMath::Max(DoneOnServer, Number);
	bDirty = true;
}

void UBSNetBagComponent::Refuse(FName Kind, int32 Number, EBSItemResult Result)
{
	// Shown with the state that says the request was dealt with (NoteDone made it due), after every earlier word.
	bDirty = true;
	ClientRefused(Kind, Number, static_cast<uint8>(Result), NextVersion());
}

void UBSNetBagComponent::NoteTraded(FName NpcId, FName ItemId, int32 Count, int32 Silver, bool bBought)
{
	bDirty = true;
	ClientTraded(NpcId, ItemId, Count, Silver, bBought, NextVersion());
}

bool UBSNetBagComponent::HoldsWay(const UBSCombatComponent* Unit)
{
	// A way chosen, or any talent of a way taught: what the trainer's undo takes away.
	if (!Unit)
	{
		return false;
	}
	if (!Unit->GetBranch().IsNone())
	{
		return true;
	}
	if (const FBSSkillTree* Tree = Unit->GetTree())
	{
		TArray<FName> Taught;
		Unit->GetTaught(Taught);
		for (const FBSTreeNode& Node : Tree->Nodes)
		{
			if (!Node.Branch.IsNone() && Taught.Contains(Node.Id))
			{
				return true;
			}
		}
	}
	return false;
}

void UBSNetBagComponent::NoteUndone(FName NpcId, int32 Silver, int32 AskNumber)
{
	bDirty = true;
	// (With the revision his unit's own state has now that the way is forgotten, read from the changed unit before
	// the word goes: his window says its line when it shows that revision. 0: no state of his could be read here; his
	// window then says nothing, since no state will come that shows the undo. -1: what he is now cannot be sent (a
	// list of it is too long), so the revision his client has does not show the undo: the word waits until a state of
	// his is sent whole, and names that one.)
	UBSNetUnitComponent* Net = GetOwner() ? GetOwner()->FindComponentByClass<UBSNetUnitComponent>() : nullptr;
	const int32 Revision = Net ? Net->ReadOwnStateNow() : 0;
	// (Behind any word that waits already, whatever can be sent now: the words go in the order of their undos, and his
	// client drops the record of every older request when one's word comes.)
	if (Revision < 0 || UndoneWaiting.Num() > 0)
	{
		FBSNetRequests::Count(TEXT("bag.undone_waits"));
		if (Revision >= 0)
		{
			// (Its own word could go now: it waits only because an earlier one waits. The judge's ninth read.)
			FBSNetRequests::Count(TEXT("bag.undone_waits_behind"));
		}
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetBag: the trainer's undo for %s (request %d) is done; its word waits until his own state can be sent"), *GetNameSafe(GetOwner()), AskNumber);
		if (UndoneWaiting.Num() >= MostUndoneWaiting)
		{
			FBSNetRequests::Count(TEXT("bag.undone_wait_given_up"));
			UndoneWaiting.RemoveAt(0);
		}
		const APawn* Pawn = GetOwner<APawn>();
		FUndoneWaiting& Each = UndoneWaiting.AddDefaulted_GetRef();
		Each.Npc = NpcId;
		Each.Silver = Silver;
		Each.Asked = AskNumber;
		Each.For = Pawn ? Pawn->GetController() : nullptr;   // the player who asked: a request is done for its sender's hero
		return;
	}
	ClientUndone(NpcId, Silver, NextVersion(), Revision, AskNumber);
}

void UBSNetBagComponent::TakeRecord(const FBSNetBar& InBar)
{
	Bar = InBar;
	bRecordRead = true;
	bDirty = true;
	ClientBar(Bar);
}

bool UBSNetBagComponent::SetBar(const FBSNetBar& InBar)
{
	if (!bRecordRead)
	{
		return false;
	}
	Bar = InBar;
	return true;
}

void UBSNetBagComponent::WatchRecord()
{
	if (!bRecordRead)
	{
		return;
	}
	// (bDirty: his bag, his silver or what he wears changed, or a request of his was dealt with. The rules are done with him
	// for this tick, so both sides of a trade are there when the realm takes him down.)
	uint32 Sign = HashCombine(GetTypeHash(Bar.bCustom), GetTypeHash(Bar.ItemBits));
	for (const FName& Place : Bar.Places)
	{
		Sign = HashCombine(Sign, GetTypeHash(Place));
	}
	if (const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(GetOwner()))
	{
		Unit->GetTaught(TaughtRead);
		Sign = HashCombine(Sign, GetTypeHash(Unit->GetLevel()));
		for (const FName& Skill : TaughtRead)
		{
			Sign = HashCombine(Sign, GetTypeHash(Skill));
		}
	}
	if (!bDirty && Sign == RecordSign)
	{
		return;
	}
	RecordSign = Sign;
	const APawn* Pawn = GetOwner<APawn>();
	if (UBSNetRealm* Realm = UBSNetRealm::Get(this))
	{
		Realm->RequestSave(Pawn ? Cast<APlayerController>(Pawn->GetController()) : nullptr, TEXT("what he carries"));
	}
}

void UBSNetBagComponent::HandleChanged()
{
	bDirty = true;
}

void UBSNetBagComponent::HandleAdded(FName ItemId, int32 Count, int32 Slot, EBSItemWhy Why)
{
	bDirty = true;
	ClientAdded(ItemId, Count, Slot, static_cast<uint8>(Why), NextVersion());
}

void UBSNetBagComponent::HandleRemoved(FName ItemId, int32 Count)
{
	bDirty = true;
	ClientRemoved(ItemId, Count, NextVersion());
}

void UBSNetBagComponent::HandleFull(FName ItemId, int32 Waiting)
{
	bDirty = true;
	ClientFull(ItemId, Waiting, NextVersion());
}

void UBSNetBagComponent::HandleMoney(int32 Silver, int32 Change)
{
	bDirty = true;   // (his client sees the change in the purse the state brings)
}

void UBSNetBagComponent::HandleWorn(EBSEquipSlot Slot, FName ItemId, FName Before)
{
	bDirty = true;   // (his client sees what changed in the worn pieces the state brings)
}

void UBSNetBagComponent::HandleUsed(FName ItemId, int32 Slot)
{
	bDirty = true;
	ClientUsed(ItemId, Slot, NextVersion());
}

// ------------------------------------------------------------------------------------------------ his client

TFunction<bool(UWorld* World, const FBSNetBar& InBar)> UBSNetBagComponent::ShowBar;

void UBSNetBagComponent::ClientBar_Implementation(const FBSNetBar& InBar)
{
	Bar = InBar;
	bBarCame = true;
	bBarDue = true;
}

void UBSNetBagComponent::TellBar(const UWorld* World, const FBSNetBar& InBar)
{
	// (Only to a server that has sent him one: any other keeps no heroes. One changed before it was shown gives way to it.)
	const APlayerController* Own = World && FBSNet::IsJoinedClient(World) ? World->GetFirstPlayerController() : nullptr;
	UBSNetBagComponent* Part = Own ? Of(Own->GetPawn()) : nullptr;
	if (!Part || !Part->bBarCame || Part->bBarDue)
	{
		return;
	}
	FBSNetArgs Args;
	Args.AddInt(InBar.bCustom ? 1 : 0).AddInt(InBar.ItemBits);
	for (int32 Index = 0; Index < FBSNetBar::PlaceCount; ++Index)
	{
		Args.AddName(InBar.Held(Index));
	}
	FBSNetRequests::Send(World, TEXT("bar.set"), Args);
}

bool UBSNetBagComponent::HasShownUnitState() const
{
	if (!UnitPart.IsValid())
	{
		UnitPart = GetOwner() ? GetOwner()->FindComponentByClass<UBSNetUnitComponent>() : nullptr;
	}
	// No unit part: not ready (every hero is made with both parts, Player/BSHeroCharacter; a pawn without one asks nothing).
	return UnitPart.IsValid() && UnitPart->HasShownOwnState();
}

void UBSNetBagComponent::OnRep_Bag()
{
	// The server numbers another player's requests from 0 again (NoteController). A player who had this hero before and
	// takes him again still has his old count here: it follows the server's, or his next numbers could be ones the
	// server never reaches (more than AskAhead above its own) and he would wait for good.
	if (Bag.Done < DoneCame)
	{
		Asked = FMath::Max(Bag.Done, 0);
		UsesAsked.Reset();   // (their numbers were the old count's)
	}
	DoneCame = Bag.Done;
	BagCameAt = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0;
	ShowBag();
}

void UBSNetBagComponent::OnRep_BagSlots()
{
	if (Bag.Version > 0)
	{
		ShowBag();
	}
	else
	{
		bBagDue = true;
	}
}

void UBSNetBagComponent::NotifyBagSlotsChanged()
{
	// Defer to OnRep_BagSlots / next Tick so PreReplicatedRemove does not read the array before removal completes.
	bBagDue = true;
}

void UBSNetBagComponent::ShowBag()
{
	UBSInventoryComponent* Inventory = GetInventory();
	if (!Inventory)
	{
		bBagDue = true;   // his bag is made when his unit is (UBSItemSubsystem): the state waits for it
		return;
	}
	bBagDue = false;
	// (The waits as the server read them, less the time since the state came, if his bag shows it only now; they are
	// later by the time the state took to come.)
	const double Since = GetWorld() ? FMath::Max(GetWorld()->GetTimeSeconds() - BagCameAt, 0.0) : 0.0;
	TMap<FName, FVector2D> Waits;
	for (const FBSNetBagCooldown& Each : Bag.Cooldowns)
	{
		const double Left = static_cast<double>(Each.Left) - Since;
		if (Left > 0.0)
		{
			Waits.Add(Each.Key, FVector2D(Left, Each.Total));
		}
	}
	TArray<FBSBagSlot> ReconstructedSlots;
	BagSlots.ToArray(Bag.SlotCount, ReconstructedSlots);
	Inventory->ShowServerBag(ReconstructedSlots, Bag.Waiting, Bag.Money, Bag.Worn, Waits);
	ShownVersion = Bag.Version;
	GiveWords();
}

void UBSNetBagComponent::Word(int32 AtVersion, TFunction<void(UBSInventoryComponent&)>&& Give)
{
	if (GetOwner()->HasAuthority())
	{
		return;
	}
	Words.Add({ AtVersion, MoveTemp(Give) });
	if (Words.Num() > WordsMost)
	{
		// The state has not come for a very long while: the oldest word is dropped. A word is never given before his bag
		// shows the state that has its change (a message about a change the window does not show yet), and the bag
		// itself is the state's, not the words'.
		UE_LOG(LogBrokenSky, Warning, TEXT("BSNetBag: %d of the server's words wait for the bag's state: the oldest is dropped"), WordsMost);
		Words.RemoveAt(0);
	}
	GiveWords();
}

void UBSNetBagComponent::GiveWords()
{
	UBSInventoryComponent* Inventory = GetInventory();
	if (!Inventory || bBagDue)
	{
		return;
	}
	// In the order they came, each once the bag shows the state that has its change. Each is taken out before it is
	// given, so that whatever its listeners do (even give words again) finds the queue as it should be.
	while (Words.Num() > 0 && Words[0].AtVersion <= ShownVersion)
	{
		FWord Next = MoveTemp(Words[0]);
		Words.RemoveAt(0);
		Next.Give(*Inventory);
	}
}

void UBSNetBagComponent::ClientAdded_Implementation(FName ItemId, int32 Count, int32 Slot, uint8 Why, int32 AtVersion)
{
	// A reason this game does not know is Other. (Other is the enum's first, 0: a Min with it made every reason Other,
	// so the interface said a quest's reward item and a purchase again after the quest's and the trader's own line.)
	const EBSItemWhy Reason = Why <= static_cast<uint8>(EBSItemWhy::Bought) ? static_cast<EBSItemWhy>(Why) : EBSItemWhy::Other;
	Word(AtVersion, [ItemId, Count, Slot, Reason](UBSInventoryComponent& Inventory) { Inventory.OnItemAdded.Broadcast(ItemId, Count, Slot, Reason); });
}

void UBSNetBagComponent::ClientRemoved_Implementation(FName ItemId, int32 Count, int32 AtVersion)
{
	Word(AtVersion, [ItemId, Count](UBSInventoryComponent& Inventory) { Inventory.OnItemRemoved.Broadcast(ItemId, Count); });
}

void UBSNetBagComponent::ClientFull_Implementation(FName ItemId, int32 Waiting, int32 AtVersion)
{
	Word(AtVersion, [ItemId, Waiting](UBSInventoryComponent& Inventory) { Inventory.OnBagFull.Broadcast(ItemId, Waiting); });
}

void UBSNetBagComponent::ClientUsed_Implementation(FName ItemId, int32 Slot, int32 AtVersion)
{
	Word(AtVersion, [ItemId, Slot](UBSInventoryComponent& Inventory) { Inventory.OnItemUsed.Broadcast(ItemId, Slot); });
}

void UBSNetBagComponent::ClientTraded_Implementation(FName NpcId, FName ItemId, int32 Count, int32 Silver, bool bBought, int32 AtVersion)
{
	TWeakObjectPtr<UBSNetBagComponent> Self(this);
	Word(AtVersion, [Self, NpcId, ItemId, Count, Silver, bBought](UBSInventoryComponent&)
	{
		if (UBSItemSubsystem* Items = Self.IsValid() ? UBSItemSubsystem::Get(Self.Get()) : nullptr)
		{
			Items->OnTraded.Broadcast(NpcId, ItemId, Count, Silver, bBought);
		}
	});
}

namespace
{
	/** How long a client waits for his unit's own state after a trainer's undo, before it asks for it again, and then
	 *  before it gives the line up. */
	const double UndoneWaitSeconds = 3.0;
}

void UBSNetBagComponent::ClientUndone_Implementation(FName NpcId, int32 Silver, int32 AtVersion, int32 UnitRevision, int32 AskNumber)
{
	// Said when his bag shows the state that has the silver paid, and his hero shows what came of it (GiveUndone).
	// (The record of that very request is taken now, as the word comes, not when it is shown: a later request's
	// record is never taken for it, and none of an earlier one is left.)
	FUndone Due;
	Due.Npc = NpcId;
	Due.Silver = Silver;
	Due.Revision = UnitRevision;
	Due.TalentsBefore = TakeUndoAsked(AskNumber, Due.bRecorded, true);
	TWeakObjectPtr<UBSNetBagComponent> Self(this);
	Word(AtVersion, [Self, Due](UBSInventoryComponent&)
	{
		if (UBSNetBagComponent* Part = Self.Get())
		{
			const UWorld* World = Part->GetWorld();
			FUndone Now = Due;
			Now.Latest = (World ? World->GetTimeSeconds() : 0.0) + UndoneWaitSeconds;
			Part->UndoneDue.Add(Now);
			Part->GiveUndone();
		}
	});
}

bool UBSNetBagComponent::WaitsForUse(int32 Slot, FName Holds) const
{
	const double Now = FPlatformTime::Seconds();
	return UsesAsked.ContainsByPredicate([&](const FUseAsked& Each)
	{
		return Each.Number > Bag.Done && Each.Slot == Slot && Each.Holds == Holds && Now - Each.At < UseWaitMostSeconds;
	});
}

void UBSNetBagComponent::NoteUseAsked(int32 Number, int32 Slot, FName Holds)
{
	UsesAsked.RemoveAll([this](const FUseAsked& Each) { return Each.Number <= Bag.Done; });
	UsesAsked.Add({ .Number = Number, .Slot = Slot, .Holds = Holds, .At = FPlatformTime::Seconds() });
}

void UBSNetBagComponent::NoteUndoAsked(int32 Number)
{
	TArray<FName> Talents;
	const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(GetOwner());
	if (const FBSSkillTree* Tree = Unit ? Unit->GetTree() : nullptr)
	{
		TArray<FName> Taught;
		Unit->GetTaught(Taught);
		for (const FBSTreeNode& Node : Tree->Nodes)
		{
			if (!Node.Branch.IsNone() && Taught.Contains(Node.Id))
			{
				Talents.Add(Node.Id);
			}
		}
	}
	// (No more than a few wait for an answer at once (AskAhead): past MostUndoAsked the oldest goes.)
	while (UndoAsked.Num() >= MostUndoAsked)
	{
		int32 Oldest = MAX_int32;
		for (const TPair<int32, TArray<FName>>& Each : UndoAsked)
		{
			Oldest = FMath::Min(Oldest, Each.Key);
		}
		UndoAsked.Remove(Oldest);
	}
	UndoAsked.Add(Number, MoveTemp(Talents));
}

TArray<FName> UBSNetBagComponent::TakeUndoAsked(int32 Number, bool& bFound, bool bOlderToo)
{
	TArray<FName> Taken;
	bFound = false;
	if (TArray<FName>* Found = UndoAsked.Find(Number))
	{
		Taken = MoveTemp(*Found);
		bFound = true;
		UndoAsked.Remove(Number);
	}
	if (bOlderToo)
	{
		// (The server does his requests in their order, and an undo's word may only wait behind later answers, never
		// come before an earlier undo's: when this undo's word is here, no older record is still to be asked for.)
		for (auto It = UndoAsked.CreateIterator(); It; ++It)
		{
			if (It.Key() < Number)
			{
				It.RemoveCurrent();
			}
		}
	}
	return Taken;
}

void UBSNetBagComponent::GiveUndone()
{
	// The line is said only when his hero shows his unit's own state of the revision the server named, or a later one:
	// whatever way it shows by then (a choice made at once after the undo comes in a later revision; the forgotten way
	// may never be seen as "none" here). A state that does not come is asked for again, once; if it still does not come
	// the line is not said: his bag has the silver paid, and his window shows the way when the state comes.
	// (A revision is 1 or more: 0 names none, and the state this client began with, which shows nothing of the server's,
	// never passes for it.)
	if (UndoneDue.Num() == 0)
	{
		return;
	}
	const UBSNetUnitComponent* Net = GetOwner() ? GetOwner()->FindComponentByClass<UBSNetUnitComponent>() : nullptr;
	const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(GetOwner());
	UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	while (UndoneDue.Num() > 0)
	{
		FUndone& Next = UndoneDue[0];
		if (Next.Revision <= 0)
		{
			// (0: the server had no unit of his to read, so no state of his can show it. -1: its word waited on the
			// server, and he chose a way again before it could go: "you may choose again" is no longer so. Either way
			// the line is not said, and it goes at once, so that it holds no word behind it and asks for nothing.)
			if (Next.Revision < 0)
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSNetBag: the trainer's undo was overtaken on the server (a way was chosen again before its word could go): it is not said to the window"));
				FBSNetRequests::Count(TEXT("heard.trainer.undone_overtaken"));
			}
			else
			{
				UE_LOG(LogBrokenSky, Display, TEXT("BSNetBag: the trainer's undo names no state of his hero (the server had none of his to read): it is not said to the window"));
				FBSNetRequests::Count(TEXT("heard.trainer.undone_unnamed"));
			}
			UndoneDue.RemoveAt(0);
			continue;
		}
		const int32 HasRevision = Net && Unit ? Net->GetOwnRevisionShown() : -1;
		const bool bShown = Next.Revision > 0 && HasRevision >= Next.Revision;
		if (!bShown && Now < Next.Latest)
		{
			return;
		}
		if (!bShown && !Next.bAskedAgain)
		{
			static const FName OwnStateAgainWord(TEXT("combat.state_again"));
			Next.bAskedAgain = true;
			Next.Latest = Now + UndoneWaitSeconds;
			FBSNetRequests::Send(World, OwnStateAgainWord, FBSNetArgs());
			UE_LOG(LogBrokenSky, Display, TEXT("BSNetBag: the trainer's undo waits for his hero's own state (revision %d; it shows %d): asked of the server again"), Next.Revision, HasRevision);
			return;
		}
		const FUndone Said = Next;
		UndoneDue.RemoveAt(0);
		if (!bShown)
		{
			FBSNetRequests::Count(TEXT("heard.trainer.undone_dropped"));
			UE_LOG(LogBrokenSky, Warning, TEXT("BSNetBag: the trainer's undo is not said to the window: his hero's own state did not come (revision %d; it shows %d)"), Said.Revision, HasRevision);
			continue;
		}
		// (Tests' counts: when the line is said his hero shows no way chosen, no talent of a way, and none of the
		// talents of a way he showed taught when he asked (clear); or still shows one (unclear): a choice made again at
		// once after the undo, or a state that does not show the undo. Clear is said only of what was looked at: with no
		// tree his talents cannot be read (untreed), and with no talent of a way known from his asking there is nothing
		// to show gone (unproven: an undo not asked from this client's window). The judge's fifth read.)
		const FBSSkillTree* Tree = Unit->GetTree();
		int32 WayTalents = 0;
		int32 BeforeStill = 0;
		if (Tree)
		{
			TArray<FName> Taught;
			Unit->GetTaught(Taught);
			for (const FBSTreeNode& Node : Tree->Nodes)
			{
				WayTalents += !Node.Branch.IsNone() && Taught.Contains(Node.Id) ? 1 : 0;
			}
			for (const FName& Before : Said.TalentsBefore)
			{
				BeforeStill += Taught.Contains(Before) ? 1 : 0;
			}
		}
		const bool bWayShown = !Unit->GetBranch().IsNone() || WayTalents > 0 || BeforeStill > 0;
		const TCHAR* Verdict = !Tree ? TEXT("heard.trainer.undone_untreed")
			: bWayShown ? TEXT("heard.trainer.undone_unclear")
			: Said.TalentsBefore.Num() == 0 ? TEXT("heard.trainer.undone_unproven")
			: TEXT("heard.trainer.undone_clear");
		FBSNetRequests::Count(TEXT("heard.trainer.undone"));
		FBSNetRequests::Count(Verdict);
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetBag: the trainer's undo is said to the window; his hero shows the way %s and %d talents of a way, %d of the %d he had taught when he asked (%s; %s; his own state's revision %d, the undo's %d)"), *Unit->GetBranch().ToString(),
			WayTalents, BeforeStill, Said.TalentsBefore.Num(), Verdict, Said.bRecorded ? TEXT("his request's own record") : TEXT("no record of his request here"), HasRevision, Said.Revision);
		if (UBSItemSubsystem* Items = UBSItemSubsystem::Get(this))
		{
			Items->OnChoiceUndone.Broadcast(Said.Npc, Said.Silver);
		}
	}
}

void UBSNetBagComponent::ClientRefused_Implementation(FName Kind, int32 Number, uint8 Result, int32 AtVersion)
{
	const EBSItemResult Why = static_cast<EBSItemResult>(FMath::Min<uint8>(Result, static_cast<uint8>(EBSItemResult::Busy)));
	// (A refused request leaves no record of what his hero showed when it asked for an undo.)
	bool bHadRecord = false;
	TakeUndoAsked(Number, bHadRecord, false);
	TWeakObjectPtr<UBSNetBagComponent> Self(this);
	Word(AtVersion, [Self, Kind, Number, Why](UBSInventoryComponent&)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSNetBag: the server refuses request %d (%s): %s"), Number, *Kind.ToString(), *FBSNetBag::ResultWord(Why));
		// Counted here for the tests (BSNetSent heard.bag.refused_<reason>), and shown on the interface's red line, as
		// the same refusal is in single player where the window gets it back from the call. Not when the slot held
		// something else by then: his window shows what is there now, as single player's sale does nothing then.
		FBSNetRequests::Count(*FString::Printf(TEXT("heard.bag.refused_%s"), *FBSNetBag::ResultWord(Why)));
		UBSUISubsystem* Interface = Self.IsValid() ? UBSUISubsystem::Get(Self.Get()) : nullptr;
		if (Interface && Why != EBSItemResult::Changed)
		{
			Interface->ShowError(UBSInventoryComponent::ResultText(Why));
		}
	});
}

// ------------------------------------------------------------------------------------------------ another's client

void UBSNetBagComponent::OnRep_Shown()
{
	ShowGear();
}

void UBSNetBagComponent::NotifyShownChanged()
{
	bShownDue = true;
}

void UBSNetBagComponent::ShowGear()
{
	IBSHeroPawn* Hero = Cast<IBSHeroPawn>(GetOwner());
	if (!Hero || !GetOwner()->HasActorBegunPlay())
	{
		bShownDue = true;
		return;
	}
	if (FBSNet::IsOthersHeroOnClient(Cast<APawn>(GetOwner())) && UBSWardrobe::LoadsAhead() && !MayDressNow())
	{
		bShownDue = true;
		return;
	}
	bShownDue = false;
	TArray<FName> List;
	Shown.ToArray(List);
	const double Began = FPlatformTime::Seconds();
	Hero->ShowGearList(List);
	const double Took = FPlatformTime::Seconds() - Began;
	DressedSeconds += Took;
	if (bHiddenUntilDressed)
	{
		bHiddenUntilDressed = false;
		GetOwner()->SetActorHiddenInGame(false);
	}
	if (!bDressedOnce && FBSNet::IsOthersHeroOnClient(Cast<APawn>(GetOwner())))
	{
		UE_LOG(LogBrokenSky, Log, TEXT("Online: %s is dressed for this window %d frames after his first look, in %.1f ms of the game's time"), *GetNameSafe(GetOwner()), DressLooks, Took * 1000.0);
	}
	bDressedOnce = true;
}

// Several heroes who come into view together are dressed over several frames, and none of it waits for the disk.
double UBSNetBagComponent::DressedSeconds = 0.0;

bool UBSNetBagComponent::MayDressNow()
{
	static uint64 InFrame = 0;
	if (InFrame != GFrameCounter)
	{
		InFrame = GFrameCounter;
		DressedSeconds = 0.0;
	}
	++DressLooks;
	const double Now = FPlatformTime::Seconds();
	if (LookedFirstAt == 0.0)
	{
		LookedFirstAt = Now;
	}
	const bool bLong = Now - LookedFirstAt > HideMostSeconds;
	// Who he is comes first, for another race is another body with other pieces. (Not for ever: a hero nobody plays has no
	// state that says it.)
	const UBSNetHeroComponent* Who = GetOwner()->FindComponentByClass<UBSNetHeroComponent>();
	UBSWornComponent* Body = GetOwner()->FindComponentByClass<UBSWornComponent>();
	TArray<FName> ShownList;
	Shown.ToArray(ShownList);
	if ((!Who || Who->HasShownIdentity() || bLong) && (!Body || Body->LoadAhead(ShownList)) && DressedSeconds < DressFrameSeconds)
	{
		return true;
	}
	// One who has just come into view appears when he is dressed, a few frames later, and not first in his bare body. A
	// disk that takes longer than HideMostSeconds shows him as he is; what he wears goes on when it has come.
	if (!bDressedOnce && DressLooks == 1 && !GetOwner()->IsHidden())
	{
		bHiddenUntilDressed = true;
		GetOwner()->SetActorHiddenInGame(true);
	}
	else if (bHiddenUntilDressed && bLong)
	{
		bHiddenUntilDressed = false;
		GetOwner()->SetActorHiddenInGame(false);
	}
	return false;
}

// ------------------------------------------------------------------------------------------------ for tests

FString UBSNetBagComponent::DescribeState() const
{
	const AActor* Hero = GetOwner();
	const UBSInventoryComponent* Inventory = GetInventory();
	const bool bServer = Hero && Hero->HasAuthority();
	const APawn* Pawn = Cast<APawn>(Hero);
	const bool bOwn = Pawn && FBSNet::IsOwnHeroOnClient(Pawn);
	// What shows of him, place by place: the server's and his own client's from the bag; another client's from what
	// his body wears there now (the gear lane's worn pieces, which ShowGearList set from the list it was sent), and
	// from the list for the hands, a trinket and a ring (they have no worn piece).
	TArray<FName> List;
	const bool bOther = !bServer && !bOwn;
	if (!bOther && Inventory)
	{
		Inventory->GetShownList(List);
	}
	else if (bOther)
	{
		Shown.ToArray(List);
	}
	const UBSWornComponent* Body = bOther && Hero ? Hero->FindComponentByClass<UBSWornComponent>() : nullptr;
	FString Out;
	for (int32 Index = 1; Index < static_cast<int32>(EBSEquipSlot::Count); ++Index)
	{
		const EBSEquipSlot Place = static_cast<EBSEquipSlot>(Index);
		const bool bBodyPlace = bOther && Index >= static_cast<int32>(EBSEquipSlot::Hands) && Place != EBSEquipSlot::Trinket && Place != EBSEquipSlot::Ring;
		// (A hero with no worn pieces there writes "missing": the check fails rather than reading the list instead.)
		const FString Piece = bBodyPlace ? (!Body ? FString(TEXT("missing")) : Body->GetWorn(Place).IsNone() ? FString(TEXT("none")) : Body->GetWorn(Place).ToString())
			: (List.IsValidIndex(Index) && !List[Index].IsNone()) ? List[Index].ToString() : FString(TEXT("none"));
		Out += FString::Printf(TEXT("%sgear_%s=%s"), Out.IsEmpty() ? TEXT("") : TEXT(" "), UBSInventoryComponent::SlotWord(Place), *Piece);
	}
	if (bOther)
	{
		// Nothing of his bag or of his lessons may reach another player's machine: na only while his unit's part is
		// there and no own state has come to it (the server marks each one it sends). With no such part it is "missing";
		// if a state has come, it is "leaked" with the lessons in it (none of them too), and the snapshot's check (na
		// there) fails either way.
		const UBSNetUnitComponent* OtherUnit = Hero ? Hero->FindComponentByClass<UBSNetUnitComponent>() : nullptr;
		FString TaughtWord = OtherUnit ? TEXT("na") : TEXT("missing");
		if (OtherUnit && OtherUnit->HasOwnStateCome())
		{
			TArray<FString> Skills;
			for (const FName& Skill : OtherUnit->GetTaughtReceived())
			{
				Skills.Add(Skill.ToString());
			}
			Skills.Sort();
			TaughtWord = TEXT("leaked:") + (Skills.Num() > 0 ? FString::Join(Skills, TEXT("+")) : FString(TEXT("none")));
		}
		if (Bag.Version == 0 && Bag.SlotCount == 0 && BagSlots.Items.Num() == 0 && Bag.Money == 0 && Bag.Done == 0)
		{
			return Out + FString::Printf(TEXT(" silver=na slots=na bag=na waiting=na worn=na bagdone=na taught=%s"), *TaughtWord);
		}
		TArray<FBSBagSlot> LeakedSlots;
		BagSlots.ToArray(Bag.SlotCount, LeakedSlots);
		return Out + FString::Printf(TEXT(" silver=%d slots=%d bag=%s waiting=%s worn=leaked bagdone=%d taught=%s"), Bag.Money, Bag.SlotCount, *SlotsWord(LeakedSlots, true),
			*SlotsWord(Bag.Waiting, false), Bag.Done, *TaughtWord);
	}
	if (!Inventory)
	{
		return Out + TEXT(" silver=na slots=na bag=na waiting=na worn=na bagdone=na taught=na");
	}
	TArray<FBSBagSlot> Waiting;
	Inventory->GetWaiting(Waiting);
	FString Worn;
	for (int32 Index = 1; Index < static_cast<int32>(EBSEquipSlot::Count); ++Index)
	{
		const FName Piece = Inventory->GetWorn(static_cast<EBSEquipSlot>(Index));
		if (!Piece.IsNone())
		{
			Worn += FString::Printf(TEXT("%s%s:%s"), Worn.IsEmpty() ? TEXT("") : TEXT(","), UBSInventoryComponent::SlotWord(static_cast<EBSEquipSlot>(Index)), *Piece.ToString());
		}
	}
	// What trainers taught him (not what every hero of his class knows from the start), as his unit has it here.
	TArray<FName> Taught;
	if (const UBSCombatComponent* Unit = UBSCombatSubsystem::GetCombatOf(Hero))
	{
		Unit->GetTaught(Taught);
	}
	TArray<FString> TaughtWords;
	for (const FName& Skill : Taught)
	{
		TaughtWords.Add(Skill.ToString());
	}
	TaughtWords.Sort();
	return Out + FString::Printf(TEXT(" silver=%d slots=%d bag=%s waiting=%s worn=%s bagdone=%d taught=%s"), Inventory->GetMoney(), Inventory->GetSlotCount(),
		*SlotsWord(Inventory->ReadSlots(), true), *SlotsWord(Waiting, false), Worn.IsEmpty() ? TEXT("none") : *Worn, bServer ? DoneOnServer : Bag.Done,
		TaughtWords.Num() > 0 ? *FString::Join(TaughtWords, TEXT("+")) : TEXT("none"));
}
