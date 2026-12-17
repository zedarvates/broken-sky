#include "BSWornComponent.h"
#include "BrokenSky.h"
#include "BSActionAnimator.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/AssetManager.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableManager.h"
#include "Engine/World.h"
#include "GameFramework/Character.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Crc.h"
#include "Misc/PackageName.h"
#include "Items/BSInventoryComponent.h"
#include "Items/BSItemSubsystem.h"
#include "Player/BSHeroPawn.h"
#include "BSGameSettings.h"
#include "BSGearSettings.h"
#include "TimerManager.h"
#include "UObject/UObjectIterator.h"

const FBSWornLook* UBSWornSettings::FindLook(FName ItemId, int32* OutIndex) const
{
	const int32 Index = WornLooks.IndexOfByPredicate([ItemId](const FBSWornLook& Row) { return Row.ItemId == ItemId; });
	if (OutIndex)
	{
		*OutIndex = Index;
	}
	return Index == INDEX_NONE ? nullptr : &WornLooks[Index];
}

const FBSWornColours* UBSWornSettings::FindGuildColours(const FString& Guild) const
{
	return Guild.IsEmpty() ? nullptr : GuildColours.FindByPredicate([&Guild](const FBSWornColours& Row) { return Row.Guild == Guild; });
}

namespace
{
	/** 0 to 1, the same for one name and word every time (a hero's draw for a row, or for his colours). */
	double Draw01(const FString& Name, const FString& Word)
	{
		return static_cast<double>(FCrc::StrCrc32(*(Name + TEXT("|") + Word))) / 4294967296.0;
	}
}

UBSWornComponent::UBSWornComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickInterval = 0.2f;   // to notice another body and the camera's distance
	const int32 Slots = static_cast<int32>(EBSEquipSlot::Count);
	Worn.Init(NAME_None, Slots);
	LookIndex.Init(INDEX_NONE, Slots);
	Pieces.Init(nullptr, Slots);
	KeptMeshes.Init(nullptr, Slots);
	KeptMaterials.Init(nullptr, Slots);
	KeptFor.Init(nullptr, Slots);
	KeptItem.Init(NAME_None, Slots);
	KeptFit.Init(NAME_None, Slots);
	KeptWhy.Init(FString(), Slots);
	Said.Init(FString(), Slots);
	Far.Init(false, Slots);
	FromCrowd.Init(false, Slots);
	BagSeen.Init(NAME_None, Slots);
}

FName UBSWornComponent::GetWorn(EBSEquipSlot Slot) const
{
	const int32 Index = static_cast<int32>(Slot);
	return Worn.IsValidIndex(Index) ? Worn[Index] : NAME_None;
}

bool UBSWornComponent::HasPiece(EBSEquipSlot Slot) const
{
	const int32 Index = static_cast<int32>(Slot);
	return KeptMeshes.IsValidIndex(Index) && KeptMeshes[Index] != nullptr && !Worn[Index].IsNone();
}

void UBSWornComponent::BeginPlay()
{
	Super::BeginPlay();
	static const FName AIPlayerTag(TEXT("AIPlayer"));
	if (UBSWornSettings::Get()->bDressCrowd && GetOwner() && GetOwner()->ActorHasTag(AIPlayerTag))
	{
		DressAsCrowd();
	}
	if (GetOwner() && GetOwner()->ActorHasTag(AIPlayerTag) && ArmAsCrowd().IsNone() && GetWorld())
	{
		// The items may be read a moment after the first bodies come (the world's start): once more on the next frame.
		GetWorld()->GetTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]() { ArmAsCrowd(); }));
	}
}

FName UBSWornComponent::ArmAsCrowd(int32 MostTier, FName ShieldAsked)
{
	IBSHeroPawn* Hero = Cast<IBSHeroPawn>(GetOwner());
	if (!Hero)
	{
		return NAME_None;
	}
	const FBSHeroIdentity& Who = Hero->GetIdentity();
	const FName Weapon = UBSGearSettings::CrowdWeapon(this, Who, MostTier);
	FBSClassGear Arms;
	if (Weapon.IsNone() || !UBSGearSettings::MakePieces(Who.ClassId, Weapon, Arms))
	{
		return NAME_None;
	}
	// The other hand: a shield of the by the players' rules (shields-001), else what his class's row carries there.
	const FName Shield = ShieldAsked.IsNone() ? UBSGearSettings::CrowdShield(this, Who, MostTier) : ShieldAsked;
	const FBSClassGear* Own = UBSGameSettings::Get()->FindGear(Who.ClassId);
	CrowdShieldId = NAME_None;
	if (Arms.OffHand.Mesh.IsNull())
	{
		if (!Shield.IsNone() && UBSGearSettings::MakeOffHand(Who.ClassId, Shield, Arms.OffHand))
		{
			CrowdShieldId = Shield;
		}
		else if (Own)
		{
			Arms.OffHand = Own->OffHand;
			// His class's own piece there counts in his fights as a shield does, when it is one (the knight's start
			// shield; never the second of a pair of daggers, which is his weapon): the judge's read, 5 Dec.
			const UBSItemSubsystem* Items = UBSItemSubsystem::Get(this);
			const FBSItemSpec* OwnOff = (Items && !Own->OffHand.ItemId.IsNone() && Own->OffHand.ItemId != Own->MainHand.ItemId)
				? Items->FindItem(Own->OffHand.ItemId) : nullptr;
			if (OwnOff && OwnOff->EquipSlot == EBSEquipSlot::OffHand)
			{
				CrowdShieldId = OwnOff->Id;
			}
		}
	}
	Arms.Id = TEXT("crowd");
	CrowdWeapon = Weapon;
	Hero->SetGearPieces(Arms);
	return Weapon;
}

void UBSWornComponent::DressAsCrowd()
{
	const AActor* Owner = GetOwner();
	const IBSHeroPawn* Hero = Cast<IBSHeroPawn>(GetOwner());
	if (!Hero)
	{
		return;
	}
	const FBSHeroIdentity& Who = Hero->GetIdentity();
	const UBSWornSettings* Settings = UBSWornSettings::Get();
	const FString Name = Who.Name.IsEmpty() ? Owner->GetName() : Who.Name;
	const FBSWornColours* Guild = Settings->FindGuildColours(Who.Guild);
	const FBSWornColours* Free = Settings->FreeColours.Num() > 0
		? &Settings->FreeColours[FMath::Min(static_cast<int32>(Draw01(Name, TEXT("colours")) * Settings->FreeColours.Num()), Settings->FreeColours.Num() - 1)]
		: nullptr;
	bool bChanged = false;
	auto Put = [this, Settings, &bChanged](FName ItemId)
	{
		int32 LookRow = INDEX_NONE;
		const FBSWornLook* Look = Settings->FindLook(ItemId, &LookRow);
		const int32 Index = Look ? static_cast<int32>(Look->Slot) : INDEX_NONE;
		if (!Worn.IsValidIndex(Index) || !Worn[Index].IsNone())
		{
			return;
		}
		Worn[Index] = ItemId;
		LookIndex[Index] = LookRow;
		FromCrowd[Index] = true;
		Colours.Remove(Index);
		bChanged = true;
	};
	// His armour by his level (armour-001): one set of his level whole, chosen by his name, or a share of them in a
	// piece of one of those sets in each place (pieces of two or more sets: the place's draw is taken again from the
	// next set when all would come from one).
	TArray<const FBSCrowdSet*> Mine;
	for (const FBSCrowdSet& Set : Settings->CrowdSets)
	{
		if (Set.Items.Num() > 0 && Who.Level >= Set.FromLevel && Who.Level <= Set.ToLevel)
		{
			Mine.Add(&Set);
		}
	}
	if (Mine.Num() > 0)
	{
		auto Pick = [&Mine, &Name](const TCHAR* Salt) { return FMath::Min(static_cast<int32>(Draw01(Name, Salt) * Mine.Num()), Mine.Num() - 1); };
		const int32 Whole = Pick(TEXT("set"));
		// The draw's word is "mix" (armour-002, lane gear's decision 26): a draw is the chance of a name, and over the 130
		// names of the roster (design/ai_players.json) the word "mixed" fell under a third for 53 of them (41%; lane
		// light counted 37 mixed of 80). "mix" does so for 43 (33%), the share the rows ask for.
		if (Mine.Num() > 1 && Draw01(Name, TEXT("mix")) < Settings->CrowdMixedShare)
		{
			const int32 Places = Mine[Whole]->Items.Num();
			TArray<int32> From;
			for (int32 Place = 0; Place < Places; ++Place)
			{
				From.Add(Pick(*FString::Printf(TEXT("set%d"), Place)));
			}
			if (!From.ContainsByPredicate([&From](int32 Set) { return Set != From[0]; }) && Places > 1)
			{
				From[Places - 1] = (From[0] + 1) % Mine.Num();
			}
			for (int32 Place = 0; Place < Places; ++Place)
			{
				const TArray<FName>& Items = Mine[From[Place]]->Items;
				Put(Items[FMath::Min(Place, Items.Num() - 1)]);
			}
		}
		else
		{
			for (const FName& ItemId : Mine[Whole]->Items)
			{
				Put(ItemId);
			}
		}
	}
	for (const FBSCrowdWear& Row : Settings->CrowdWear)
	{
		// one of several items (the ten cloaks), chosen by his name; whether he wears one at all is the row's draw. Both
		// draws are keyed by the row's ItemId (else its first item), so the rows of one kind by level draw alike.
		const FName Key = (Row.ItemId.IsNone() && Row.OneOf.Num() > 0) ? Row.OneOf[0] : Row.ItemId;
		const FName ItemId = Row.OneOf.Num() > 0
			? Row.OneOf[FMath::Min(static_cast<int32>(Draw01(Name, Key.ToString() + TEXT("which")) * Row.OneOf.Num()), Row.OneOf.Num() - 1)]
			: Row.ItemId;
		int32 LookRow = INDEX_NONE;
		const FBSWornLook* Look = Settings->FindLook(ItemId, &LookRow);
		const int32 Index = Look ? static_cast<int32>(Look->Slot) : INDEX_NONE;
		if (!Worn.IsValidIndex(Index) || !Worn[Index].IsNone()
			|| Who.Level < Row.FromLevel || Who.Level > Row.ToLevel
			|| (Row.Classes.Num() > 0 && !Row.Classes.Contains(Who.ClassId))
			|| (Row.Guilds.Num() > 0 && !Row.Guilds.Contains(Who.Guild))
			|| (Row.bGuildOnly && Who.Guild.IsEmpty())
			|| Draw01(Name, Key.ToString()) >= Row.Share)
		{
			continue;
		}
		Worn[Index] = ItemId;
		LookIndex[Index] = LookRow;
		FromCrowd[Index] = true;
		Colours.Remove(Index);
		// (A guild named in the rows' words with no colours of its own wears the free colours too.)
		if (const FBSWornColours* Dye = Row.bDye ? (Guild ? Guild : Free) : nullptr)
		{
			Colours.Add(Index, TPair<FLinearColor, FLinearColor>(Dye->Main, Dye->Trim));
		}
		bChanged = true;
	}
	if (bChanged)
	{
		LookHowFar();
		Refresh(false);
	}
}

void UBSWornComponent::UndressCrowd()
{
	bool bChanged = false;
	for (int32 Index = 0; Index < Worn.Num(); ++Index)
	{
		if (FromCrowd[Index])
		{
			FromCrowd[Index] = false;
			Worn[Index] = NAME_None;
			LookIndex[Index] = INDEX_NONE;
			ClearColours(static_cast<EBSEquipSlot>(Index));
			bChanged = true;
		}
	}
	if (bChanged)
	{
		Refresh(false);
	}
}

void UBSWornComponent::CameraCut()
{
	LastDistance = -1.f;
	if (LookHowFar())
	{
		Refresh(false);
	}
}

void UBSWornComponent::BodyChanged()
{
	const USkeletalMeshComponent* Body = GetBody();
	if (Body && HasBegunPlay() && (Body->GetSkeletalMeshAsset() != ShownOn.Get() || Body != ShownBody.Get()))
	{
		LookHowFar();
		Refresh(false);
	}
}

void UBSWornComponent::FollowBag()
{
	const UBSInventoryComponent* Inventory = Bag.Get();
	const IBSHeroPawn* Hero = Cast<IBSHeroPawn>(GetOwner());
	if (!Inventory || !Hero)
	{
		return;
	}
	const UBSWornSettings* Settings = UBSWornSettings::Get();
	// Only what the bag changed since the last look is followed (every fifth of a second): following the bag's whole
	// state took off, a frame later, every piece a test put on with BSWorn (GEAR10's first game: nothing showed).
	bool bBagChanged = false;
	for (const FBSWornLook& Look : Settings->WornLooks)
	{
		// Each slot that has a look, once (rows of one slot follow each other in the loop; a repeat changes nothing).
		const FName InBag = Inventory->GetWorn(Look.Slot);
		const int32 Index = static_cast<int32>(Look.Slot);
		if (!Worn.IsValidIndex(Index) || !BagSeen.IsValidIndex(Index) || BagSeen[Index] == InBag)
		{
			continue;
		}
		BagSeen[Index] = InBag;
		bBagChanged = true;
		if (Worn[Index] != InBag)
		{
			FromCrowd[Index] = false;
			SetWorn(InBag, Look.Slot);
		}
	}
	// The guild tabard (a look with bGuildColours) in his guild's colours, if his guild has a row: looked at when the bag
	// changed or he changed guild, so a test's BSWornDye on a guild tabard stays.
	if (!bBagChanged && BagGuild == Hero->GetIdentity().Guild)
	{
		return;
	}
	BagGuild = Hero->GetIdentity().Guild;
	const FBSWornColours* Guild = Settings->FindGuildColours(Hero->GetIdentity().Guild);
	for (int32 Index = 0; Index < Worn.Num(); ++Index)
	{
		const FBSWornLook* Look = Worn[Index].IsNone() ? nullptr : LookAt(Index);
		if (!Look || !Look->bGuildColours)
		{
			continue;
		}
		const TPair<FLinearColor, FLinearColor>* Now = Colours.Find(Index);
		if (Guild && (!Now || Now->Key != Guild->Main || Now->Value != Guild->Trim))
		{
			SetColours(static_cast<EBSEquipSlot>(Index), Guild->Main, Guild->Trim);
		}
		else if (!Guild && Now)
		{
			ClearColours(static_cast<EBSEquipSlot>(Index));
		}
	}
}

USkeletalMeshComponent* UBSWornComponent::GetBody() const
{
	const ACharacter* Character = Cast<ACharacter>(GetOwner());
	return Character ? Character->GetMesh() : nullptr;
}

const FBSWornLook* UBSWornComponent::LookAt(int32 Index) const
{
	const TArray<FBSWornLook>& Rows = UBSWornSettings::Get()->WornLooks;
	const int32 Row = LookIndex.IsValidIndex(Index) ? LookIndex[Index] : INDEX_NONE;
	if (Rows.IsValidIndex(Row) && Rows[Row].ItemId == Worn[Index])
	{
		return &Rows[Row];
	}
	// the rows changed (the editor): the item's row now
	return Worn[Index].IsNone() ? nullptr : UBSWornSettings::Get()->FindLook(Worn[Index]);
}

bool UBSWornComponent::CameraDistance(float& OutDistance) const
{
	const USkeletalMeshComponent* Body = GetBody();
	const UWorld* World = GetWorld();
	const APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (!Body || !Controller || !Controller->PlayerCameraManager)
	{
		return false;
	}
	OutDistance = static_cast<float>(FVector::Dist(Controller->PlayerCameraManager->GetCameraLocation(), Body->Bounds.Origin));
	return true;
}

bool UBSWornComponent::SetWorn(FName ItemId, EBSEquipSlot Slot)
{
	int32 Row = INDEX_NONE;
	if (const FBSWornLook* Look = ItemId.IsNone() ? nullptr : UBSWornSettings::Get()->FindLook(ItemId, &Row))
	{
		Slot = Look->Slot;
	}
	const int32 Index = static_cast<int32>(Slot);
	if (!Worn.IsValidIndex(Index) || Slot == EBSEquipSlot::None)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Worn: %s has no +WornLooks= row and no slot was given: nothing changes"), *ItemId.ToString());
		return false;
	}
	// A guild's colours belong to the item they were given for: another item in an occupied slot shows its own, and
	// taking off (even from an empty slot) clears colours given before (the reviewer's read of GEAR9).
	if (ItemId.IsNone() || (!Worn[Index].IsNone() && Worn[Index] != ItemId))
	{
		ClearColours(Slot);
	}
	Worn[Index] = ItemId;
	LookIndex[Index] = Row;
	FromCrowd[Index] = false;
	LookHowFar();
	Refresh();
	return true;
}

void UBSWornComponent::SetColours(EBSEquipSlot Slot, const FLinearColor& Main, const FLinearColor& Trim)
{
	const int32 Index = static_cast<int32>(Slot);
	if (Pieces.IsValidIndex(Index))
	{
		Colours.Add(Index, TPair<FLinearColor, FLinearColor>(Main, Trim));
		ApplyColours(Index);
	}
}

void UBSWornComponent::ClearColours(EBSEquipSlot Slot)
{
	const int32 Index = static_cast<int32>(Slot);
	if (Colours.Remove(Index) > 0)
	{
		ApplyColours(Index);   // the item's own colours (a cloak of a colour), or the texture's
	}
}

void UBSWornComponent::ApplyColours(int32 Index)
{
	USkeletalMeshComponent* Piece = Pieces.IsValidIndex(Index) ? Pieces[Index].Get() : nullptr;
	if (!Piece)
	{
		return;
	}
	// A dye given (a guild's, a test's) goes first; else the item's own colours (the ten cloaks); else none.
	const TPair<FLinearColor, FLinearColor>* Pair = Colours.Find(Index);
	const FBSWornLook* Look = (!Pair && Worn.IsValidIndex(Index) && !Worn[Index].IsNone()) ? LookAt(Index) : nullptr;
	TPair<FLinearColor, FLinearColor> Own;
	if (Look && Look->bOwnColours)
	{
		Own = TPair<FLinearColor, FLinearColor>(Look->Colour, Look->TrimColour);
		Pair = &Own;
	}
	if (Pair)
	{
		// (WornColour at primitive data index 0, WornColour2 at 4: a = 1 says "coloured".)
		Piece->SetCustomPrimitiveDataVector4(0, FVector4(Pair->Key.R, Pair->Key.G, Pair->Key.B, 1.0));
		Piece->SetCustomPrimitiveDataVector4(4, FVector4(Pair->Value.R, Pair->Value.G, Pair->Value.B, 1.0));
	}
	else
	{
		// a = 0: the texture's own colours (also on a piece kept from an item that was coloured)
		Piece->SetCustomPrimitiveDataFloat(3, 0.f);
		Piece->SetCustomPrimitiveDataFloat(7, 0.f);
	}
}

void UBSWornComponent::ApplyShadow(int32 Index, const FBSWornLook& Look, float Distance)
{
	USkeletalMeshComponent* Piece = Pieces[Index];
	const UBSWornSettings* Settings = UBSWornSettings::Get();
	const bool bNow = Piece->CastShadow;
	const float Edge = Settings->ShadowDistance * (bNow ? Settings->KeepFactor : 1.f);
	const USkeletalMeshComponent* Body = ShownBody.Get();
	const bool bCast = Look.bBody ? (Body && Body->CastShadow) : (Look.bShadow && Settings->ShadowDistance > 0.f && Distance < Edge);
	if (bNow != bCast)
	{
		Piece->SetCastShadow(bCast);
	}
}

bool UBSWornComponent::LookHowFar()
{
	const UBSWornSettings* Settings = UBSWornSettings::Get();
	float Distance = 0.f;
	const bool bCamera = CameraDistance(Distance);
	// How fast he and the camera close on each other (a rider, a glide): a piece is made that much earlier, so that
	// it is there before the next look a fifth of a second later (the reviewer's read of GEAR9).
	const UWorld* World = GetWorld();
	const double Now = World ? World->GetTimeSeconds() : 0.0;
	if (bCamera && LastDistance >= 0.f && Now > LastLookTime)
	{
		ClosingSpeed = FMath::Max(0.f, static_cast<float>((LastDistance - Distance) / (Now - LastLookTime)));
	}
	else
	{
		ClosingSpeed = 0.f;
	}
	LastDistance = bCamera ? Distance : -1.f;
	LastLookTime = Now;
	const float Lead = ClosingSpeed * (FMath::Max(PrimaryComponentTick.TickInterval, 0.f) + 0.1f);
	bool bChanged = false;
	for (int32 Index = 0; Index < Worn.Num(); ++Index)
	{
		const FBSWornLook* Look = Worn[Index].IsNone() ? nullptr : LookAt(Index);
		if (!Look)
		{
			continue;
		}
		const float Draw = Look->DrawDistance > 0.f ? Look->DrawDistance : Settings->MaxDrawDistance;
		bool bFar = false;
		if (Settings->bMakeOnlyNear && Draw > 0.f && !Look->bBody)   // (a piece that is the body there is always made)
		{
			// Made a little before the renderer shows it at Draw; kept a little longer; with no camera yet (the first
			// moments of a level) nothing is made until there is one.
			const float Make = Draw * Settings->MakeAhead + Lead;
			bFar = !bCamera || Distance > (Pieces[Index] ? Make * Settings->KeepFactor : Make);
		}
		if (bFar != Far[Index])
		{
			Far[Index] = bFar;
			bChanged = true;
		}
		if (Pieces[Index] && bCamera)
		{
			ApplyShadow(Index, *Look, Distance);
		}
	}
	return bChanged;
}

void UBSWornComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	// The player's hero (not an AI player) wears what his bag says: his bag is found once a second until it is there.
	static const FName AIPlayerTag(TEXT("AIPlayer"));
	const UBSWornSettings* Settings = UBSWornSettings::Get();
	if (Settings->bFollowBag && !Bag.IsValid() && GetOwner() && !GetOwner()->ActorHasTag(AIPlayerTag))
	{
		BagLookLeft -= DeltaTime;
		if (BagLookLeft <= 0.f)
		{
			BagLookLeft = 1.f;
			Bag = GetOwner()->FindComponentByClass<UBSInventoryComponent>();
		}
	}
	if (Bag.IsValid() && Settings->bFollowBag)
	{
		FollowBag();
	}
	// Another mesh on the body, or another body component (one replaced): the pieces are found and put on again.
	const USkeletalMeshComponent* Body = GetBody();
	const bool bOtherBody = Body && (Body->GetSkeletalMeshAsset() != ShownOn.Get() || Body != ShownBody.Get());
	if (LookHowFar() || bOtherBody)
	{
		Refresh(bOtherBody);
	}
}

void UBSWornComponent::RemovePiece(int32 Index, bool& bChainsChanged)
{
	USkeletalMeshComponent* Piece = Pieces.IsValidIndex(Index) ? Pieces[Index].Get() : nullptr;
	if (Pieces.IsValidIndex(Index))
	{
		Pieces[Index] = nullptr;
	}
	if (IsValid(Piece))
	{
		Piece->SetLeaderPoseComponent(nullptr);   // off the body's list of followers before it goes
		Piece->DestroyComponent();
		bChainsChanged = true;
	}
}

void UBSWornComponent::RemovePart(int32 Row, bool& bChainsChanged)
{
	USkeletalMeshComponent* Part = Parts.IsValidIndex(Row) ? Parts[Row].Get() : nullptr;
	if (Parts.IsValidIndex(Row))
	{
		Parts[Row] = nullptr;
	}
	if (IsValid(Part))
	{
		Part->SetLeaderPoseComponent(nullptr);
		Part->DestroyComponent();
		bChainsChanged = true;
	}
}

// How a follower (a worn piece, a bare part of a body in parts) keeps up with the body (armour-002, the crowd's cost).
// 1: as the engine makes it: the follower has a tick of its own every frame, which looks whether it was drawn, works
//    out its level of detail and sends its bones to the renderer again, also in a frame in which the body made no new
//    pose (a far hero's pose is made every second to fourth frame: BSAnimCost).
// 0: the follower has no tick. The body tells its followers when it has a new pose and gives them its level of detail
//    (USkinnedMeshComponent::RefreshFollowerComponents, UpdateLODStatus_Internal), and they send their bones then.
//    Without a tick the follower never learns that it was drawn, and the engine sends a mesh's bones only if it was
//    drawn lately or is asked to always: so it is asked to always (AlwaysTickPoseAndRefreshBones; it poses nothing,
//    and it is told only while the body, which is drawn or not with it, makes poses).
// 0 is how the game runs (lane gear's decision 29): with a crowd of 130 in the bodies it took about two thirds of the
// parts' extra time off the game thread (armour_cost_2), and nothing looks different (the films of armour-002).
static const int32 GFollowerTickAtStart = 0;
static TAutoConsoleVariable<int32> CVarFollowerTick(TEXT("bs.Worn.FollowerTick"), GFollowerTickAtStart,
	TEXT("0: a worn piece or bare part has no tick, and the body tells it when there is a new pose. 1: it ticks every frame, as the engine makes it."));

static void FollowAsAsked(USkeletalMeshComponent* Piece)
{
	const bool bTick = CVarFollowerTick.GetValueOnGameThread() != 0;
	Piece->VisibilityBasedAnimTickOption = bTick ? GetDefault<USkeletalMeshComponent>()->VisibilityBasedAnimTickOption
		: EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
	// also when the engine registers the tick again (it turns on a tick that starts enabled)
	Piece->PrimaryComponentTick.bStartWithTickEnabled = bTick;
	if (Piece->IsComponentTickEnabled() != bTick)
	{
		Piece->SetComponentTickEnabled(bTick);
	}
}

void UBSWornComponent::FollowersAsAsked()
{
	for (USkeletalMeshComponent* Piece : Pieces)
	{
		if (IsValid(Piece))
		{
			FollowAsAsked(Piece);
		}
	}
	for (USkeletalMeshComponent* Part : Parts)
	{
		if (IsValid(Part))
		{
			FollowAsAsked(Part);
		}
	}
}

// bs.Worn.FollowerTick set from the console (a trial, the cost test): every follower in the game follows it at once.
static void FollowersOnSwitch()
{
	static int32 Was = GFollowerTickAtStart;   // followers are made as asked (MakeFollower)
	const int32 Asked = CVarFollowerTick.GetValueOnGameThread();
	if (Asked == Was)
	{
		return;
	}
	Was = Asked;
	int32 Heroes = 0;
	for (TObjectIterator<UBSWornComponent> It; It; ++It)
	{
		UBSWornComponent* Worn = *It;
		const UWorld* World = (IsValid(Worn) && !Worn->IsTemplate()) ? Worn->GetWorld() : nullptr;
		if (World && World->IsGameWorld())
		{
			Worn->FollowersAsAsked();
			++Heroes;
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Worn: bs.Worn.FollowerTick %d: the followers of %d heroes %s"), Asked, Heroes,
		Asked != 0 ? TEXT("tick every frame") : TEXT("have no tick; their bodies tell them of a new pose"));
}
static FAutoConsoleVariableSink GWornFollowerTickSink(FConsoleCommandDelegate::CreateStatic(&FollowersOnSwitch));

USkeletalMeshComponent* UBSWornComponent::MakeFollower(USkeletalMeshComponent* Body)
{
	USkeletalMeshComponent* Piece = NewObject<USkeletalMeshComponent>(GetOwner());
	Piece->SetupAttachment(Body);
	Piece->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Piece->SetGenerateOverlapEvents(false);
	Piece->SetCanEverAffectNavigation(false);
	Piece->bUseAttachParentBound = true;      // the body's bounds: no bounds of its own to work out
	Piece->SetCastShadow(false);              // ApplyShadow gives a piece its shadow; a bare part takes the body's
	Piece->RegisterComponent();
	FollowAsAsked(Piece);
	return Piece;
}

FName UBSWornComponent::ChestFit() const
{
	const int32 ChestIndex = static_cast<int32>(EBSEquipSlot::Chest);
	const FBSWornLook* Look = IsBodyPiece(ChestIndex) ? LookAt(ChestIndex) : nullptr;
	return Look ? Look->Fit : NAME_None;
}

bool UBSWornComponent::IsBodyPiece(int32 Index) const
{
	const FBSWornLook* Look = (Worn.IsValidIndex(Index) && !Worn[Index].IsNone()) ? LookAt(Index) : nullptr;
	return Look && Look->bBody && KeptMeshes[Index] != nullptr;
}

// design point 3: the parts drawn only with a piece (the shin under trousers over bare feet). 0 leaves them out, as before
// they were made: for a before picture (test armour_shin_*), never in play.
static TAutoConsoleVariable<int32> CVarFittedParts(TEXT("bs.ShinParts"), 1,
	TEXT("1: the body's own shin is drawn under trousers over bare feet (design point 3). 0: not (a before picture)."));

// The package of a body's part: beside the body's own, /Game/.../<Body>/SK_<Body>_<Suffix>.
static FString PartPackage(const FString& BodyPackage, const FString& Suffix)
{
	return FString::Printf(TEXT("%s_%s"), *BodyPackage, *Suffix);
}

// The package of a piece on a body: SK_<Body>_<Piece>; of a piece fitted to what is on the chest, the body's own mesh for
// that fit where it has one.
static FString PiecePackage(const FString& BodyName, const FBSWornLook& Look, FName Fit)
{
	const FString Piece = Look.Piece.ToString();
	const FString Package = FString::Printf(TEXT("%s/%s/SK_%s_%s"), *UBSWornSettings::Get()->WornFolder, *Piece, *BodyName, *Piece);
	if (Look.bFitsChest)
	{
		const FString Fitted = FString::Printf(TEXT("%s_%s"), *Package, Fit.IsNone() ? TEXT("Bare") : *Fit.ToString());
		if (FPackageName::DoesPackageExist(Fitted))
		{
			return Fitted;
		}
	}
	return Package;
}

static FSoftObjectPath AssetIn(const FString& Package)
{
	return FSoftObjectPath(FString::Printf(TEXT("%s.%s"), *Package, *FPackageName::GetShortName(Package)));
}

void UBSWornComponent::PartPaths(const FSoftObjectPath& BodyMesh, TArray<FSoftObjectPath>& Out)
{
	for (const FBSBodyPart& Row : UBSWornSettings::Get()->BodyParts)
	{
		const FString Package = (Row.Part.IsNone() || Row.OnlyWith != EBSEquipSlot::None) ? FString() : PartPackage(BodyMesh.GetLongPackageName(), Row.Part.ToString());
		if (!Package.IsEmpty() && FPackageName::DoesPackageExist(Package))
		{
			Out.Add(AssetIn(Package));
		}
	}
}

bool UBSWornComponent::LoadAhead(const TArray<FName>& Ids)
{
	const USkeletalMeshComponent* Body = GetBody();
	const USkeletalMesh* BodyMesh = Body ? Body->GetSkeletalMeshAsset() : nullptr;
	if (!BodyMesh)
	{
		return true;   // nothing to be dressed: as it was
	}
	if (AheadOn.Get() != BodyMesh || AheadIds != Ids)
	{
		AheadOn = BodyMesh;
		AheadIds = Ids;
		// The same names as Refresh finds (FindKept, FitParts): a piece this misses is loaded there, in the frame, as before.
		const UBSWornSettings* Settings = UBSWornSettings::Get();
		const FString BodyPackage = BodyMesh->GetOutermost()->GetName();
		FString BodyName = BodyMesh->GetName();
		BodyName.RemoveFromStart(TEXT("SK_"));
		TArray<FSoftObjectPath> Paths;
		PartPaths(FSoftObjectPath(BodyMesh), Paths);
		auto Want = [&Paths](const FString& Package)
		{
			const bool bThere = FPackageName::DoesPackageExist(Package);
			if (bThere)
			{
				Paths.Add(AssetIn(Package));
			}
			return bThere;
		};
		const FBSWornLook* Looks[static_cast<int32>(EBSEquipSlot::Count)] = {};
		for (const FName& Id : Ids)
		{
			const FBSWornLook* Look = Id.IsNone() ? nullptr : Settings->FindLook(Id);
			if (Look && Look->Slot < EBSEquipSlot::Count)
			{
				Looks[static_cast<int32>(Look->Slot)] = Look;
			}
		}
		auto IsTheBody = [&](EBSEquipSlot Slot, FName ForFit)
		{
			const FBSWornLook* Look = Slot < EBSEquipSlot::Count ? Looks[static_cast<int32>(Slot)] : nullptr;
			return Look && Look->bBody && FPackageName::DoesPackageExist(PiecePackage(BodyName, *Look, ForFit));
		};
		const FName Fit = IsTheBody(EBSEquipSlot::Chest, NAME_None) ? Looks[static_cast<int32>(EBSEquipSlot::Chest)]->Fit : NAME_None;
		for (const FBSWornLook* Look : Looks)
		{
			if (Look && Want(PiecePackage(BodyName, *Look, Fit)) && !Look->Material.IsNull() && FPackageName::DoesPackageExist(Look->Material.GetLongPackageName()))
			{
				Paths.Add(Look->Material);
			}
		}
		for (const FBSBodyPart& Row : Settings->BodyParts)
		{
			if (!Row.Part.IsNone() && Row.OnlyWith != EBSEquipSlot::None && IsTheBody(Row.OnlyWith, Fit) && !(Row.Slot != EBSEquipSlot::None && IsTheBody(Row.Slot, Fit)))
			{
				const FName Cut = Looks[static_cast<int32>(Row.OnlyWith)]->Fit;
				if (!Cut.IsNone())
				{
					Want(PartPackage(BodyPackage, FString::Printf(TEXT("%s_%s"), *Row.Part.ToString(), *Cut.ToString())));
				}
			}
		}
		Ahead = Paths.Num() > 0 ? UAssetManager::GetStreamableManager().RequestAsyncLoad(MoveTemp(Paths), FStreamableDelegate(), FStreamableManager::AsyncLoadHighPriority) : nullptr;
	}
	return !Ahead.IsValid() || !Ahead->IsLoadingInProgress();
}

// A part's mesh beside the body's own mesh (its head), on the same skeleton; or none.
static USkeletalMesh* LoadBodyPart(const USkeletalMesh* BodyMesh, const FString& Suffix)
{
	const FString Package = PartPackage(BodyMesh->GetOutermost()->GetName(), Suffix);
	const FString Name = FPackageName::GetShortName(Package);
	USkeletalMesh* Found = FPackageName::DoesPackageExist(Package) ? LoadObject<USkeletalMesh>(nullptr, *FString::Printf(TEXT("%s.%s"), *Package, *Name)) : nullptr;
	if (Found && Found->GetSkeleton() != BodyMesh->GetSkeleton())
	{
		UE_LOG(LogBrokenSky, Error, TEXT("Worn: the body part %s is on another skeleton than %s: not shown"), *Name, *BodyMesh->GetName());
		Found = nullptr;
	}
	return Found;
}

void UBSWornComponent::FindParts(USkeletalMesh* BodyMesh)
{
	const TArray<FBSBodyPart>& Rows = UBSWornSettings::Get()->BodyParts;
	if (PartsFor.Get() == BodyMesh && PartMeshes.Num() == Rows.Num())
	{
		return;
	}
	PartsFor = BodyMesh;
	PartMeshes.Reset();
	PartMeshes.SetNum(Rows.Num());
	PartFit.Reset();
	PartFit.SetNum(Rows.Num());
	Parts.SetNum(Rows.Num());
	if (!BodyMesh)
	{
		return;
	}
	// A row OnlyWith a slot finds its mesh by the piece worn there (FitParts).
	for (int32 Row = 0; Row < Rows.Num(); ++Row)
	{
		PartMeshes[Row] = (!Rows[Row].Part.IsNone() && Rows[Row].OnlyWith == EBSEquipSlot::None) ? LoadBodyPart(BodyMesh, Rows[Row].Part.ToString()) : nullptr;
	}
}

void UBSWornComponent::FitParts(const USkeletalMesh* BodyMesh)
{
	const TArray<FBSBodyPart>& Rows = UBSWornSettings::Get()->BodyParts;
	for (int32 Row = 0; Row < Rows.Num() && Row < PartMeshes.Num() && Row < PartFit.Num(); ++Row)
	{
		if (Rows[Row].OnlyWith == EBSEquipSlot::None || Rows[Row].Part.IsNone())
		{
			continue;
		}
		// Looked for only while it can show: a piece that is the body worn in the OnlyWith slot and its own slot bare (boots
		// over the shin: nothing is loaded for it, so a crowd in boots loads no shin).
		const int32 With = static_cast<int32>(Rows[Row].OnlyWith);
		const bool bCovered = Rows[Row].Slot != EBSEquipSlot::None && IsBodyPiece(static_cast<int32>(Rows[Row].Slot));
		const FBSWornLook* Look = (CVarFittedParts.GetValueOnGameThread() != 0 && IsBodyPiece(With) && !bCovered) ? LookAt(With) : nullptr;
		const FName Fit = Look ? Look->Fit : NAME_None;
		if (Fit != PartFit[Row])
		{
			PartFit[Row] = Fit;
			PartMeshes[Row] = (BodyMesh && !Fit.IsNone()) ? LoadBodyPart(BodyMesh, FString::Printf(TEXT("%s_%s"), *Rows[Row].Part.ToString(), *Fit.ToString())) : nullptr;
		}
	}
}

void UBSWornComponent::FindKept(int32 Index, const FBSWornLook* Look, USkeletalMesh* BodyMesh, const FString& BodyName, FName Fit)
{
	const FName ItemId = Worn[Index];
	if (ItemId.IsNone() || !Look)
	{
		KeptMeshes[Index] = nullptr;
		KeptMaterials[Index] = nullptr;
		KeptFor[Index] = nullptr;
		KeptItem[Index] = NAME_None;
		KeptFit[Index] = NAME_None;
		return;
	}
	if (!BodyMesh || (KeptFor[Index].Get() == BodyMesh && KeptItem[Index] == ItemId && KeptFit[Index] == Fit))
	{
		return;
	}
	// Looked for once for this body and item; held while it is worn (no load and no disk on the way back near).
	KeptFor[Index] = BodyMesh;
	KeptItem[Index] = ItemId;
	KeptFit[Index] = Fit;
	KeptMeshes[Index] = nullptr;
	KeptMaterials[Index] = nullptr;
	KeptWhy[Index].Reset();
	const FString Package = PiecePackage(BodyName, *Look, Fit);
	const FString Name = FPackageName::GetShortName(Package);
	USkeletalMesh* Found = FPackageName::DoesPackageExist(Package) ? LoadObject<USkeletalMesh>(nullptr, *FString::Printf(TEXT("%s.%s"), *Package, *Name)) : nullptr;
	if (!Found)
	{
		KeptWhy[Index] = FString::Printf(TEXT("the body %s has no piece %s: worn and not seen"), *BodyName, *Package);
	}
	else if (Found->GetSkeleton() != BodyMesh->GetSkeleton())
	{
		KeptWhy[Index] = FString::Printf(TEXT("%s is on another skeleton than %s: not shown"), *Name, *BodyMesh->GetName());
	}
	else
	{
		KeptMeshes[Index] = Found;
		KeptMaterials[Index] = (!Look->Material.IsNull() && FPackageName::DoesPackageExist(Look->Material.GetLongPackageName()))
			? Cast<UMaterialInterface>(Look->Material.TryLoad()) : nullptr;
	}
}

void UBSWornComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	// The pieces are the actor's components, not this one's: with the worn component taken off a hero that stays, they
	// would stay drawn and led (the reviewer's read of GEAR9). Every slot is emptied; the body's sway looks again.
	check(IsInGameThread());
	bool bChainsChanged = false;
	for (int32 Index = 0; Index < Pieces.Num(); ++Index)
	{
		RemovePiece(Index, bChainsChanged);
		Worn[Index] = NAME_None;
		LookIndex[Index] = INDEX_NONE;
		KeptMeshes[Index] = nullptr;
		KeptMaterials[Index] = nullptr;
		KeptFor[Index] = nullptr;
		KeptItem[Index] = NAME_None;
		KeptFit[Index] = NAME_None;
		FromCrowd[Index] = false;
	}
	// (The bare parts of a body in parts go with it too: without this component nothing would hide them under a piece.
	// A hero in parts keeps his worn component for as long as he is there.)
	for (int32 Row = 0; Row < Parts.Num(); ++Row)
	{
		RemovePart(Row, bChainsChanged);
	}
	PartMeshes.Reset();
	PartFit.Reset();
	PartsFor = nullptr;
	Colours.Reset();
	USkeletalMeshComponent* Body = ShownBody.Get();
	if (bChainsChanged && !bDestroyingHierarchy && IsValid(Body))
	{
		if (IBSActionAnimator* Sway = Cast<IBSActionAnimator>(Body->GetAnimInstance()))
		{
			Sway->SwayFollowersChanged();
		}
	}
	ShownBody = nullptr;
	ShownOn = nullptr;
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

void UBSWornComponent::Refresh(bool bSay)
{
	// Followers are added to and taken from the body's list here only, on the game thread (the sway reads that list in
	// UBSSwayAnimInstance::TakeProfile, on the game thread too).
	check(IsInGameThread());
	USkeletalMeshComponent* Body = GetBody();
	USkeletalMesh* BodyMesh = Body ? Body->GetSkeletalMeshAsset() : nullptr;
	ShownOn = BodyMesh;
	if (ShownBody.Get() != Body)
	{
		// Another body component: the pieces on the old one are unlinked and destroyed (they are made again on the new
		// one below), and the old body's sway, if it is still there, looks at its followers again.
		USkeletalMeshComponent* OldBody = ShownBody.Get();
		bool bOldChanged = false;
		for (int32 Index = 0; Index < Pieces.Num(); ++Index)
		{
			RemovePiece(Index, bOldChanged);
		}
		for (int32 Row = 0; Row < Parts.Num(); ++Row)
		{
			RemovePart(Row, bOldChanged);
		}
		if (bOldChanged && IsValid(OldBody))
		{
			if (IBSActionAnimator* OldSway = Cast<IBSActionAnimator>(OldBody->GetAnimInstance()))
			{
				OldSway->SwayFollowersChanged();
			}
		}
		ShownBody = Body;
	}
	const UBSWornSettings* Settings = UBSWornSettings::Get();
	FString BodyName = BodyMesh ? BodyMesh->GetName() : FString();
	BodyName.RemoveFromStart(TEXT("SK_"));
	float Distance = 0.f;
	const bool bCamera = CameraDistance(Distance);
	// A piece made, taken away or given another mesh: which of the body's chains have skin is looked at again.
	bool bChainsChanged = false;

	// What each slot's item is on this body: first the pieces that do not ask what is on the chest, then, with the
	// chest piece's fit known, those that are fitted to it (a cloak over a jacket).
	FindParts(BodyMesh);
	const int32 ChestIndex = static_cast<int32>(EBSEquipSlot::Chest);
	for (int32 Round = 0; Round < 2; ++Round)
	{
		const FBSWornLook* ChestLook = (Round == 1 && IsBodyPiece(ChestIndex)) ? LookAt(ChestIndex) : nullptr;
		const FName Fit = ChestLook ? ChestLook->Fit : NAME_None;
		for (int32 Index = 0; Index < Worn.Num(); ++Index)
		{
			const FBSWornLook* Look = Worn[Index].IsNone() ? nullptr : LookAt(Index);
			if ((Look && Look->bFitsChest) == (Round == 1))
			{
				FindKept(Index, Look, BodyMesh, BodyName, (Look && Look->bFitsChest) ? Fit : NAME_None);
			}
		}
	}

	for (int32 Index = 0; Index < Worn.Num(); ++Index)
	{
		const FName ItemId = Worn[Index];
		const FBSWornLook* Look = ItemId.IsNone() ? nullptr : LookAt(Index);

		USkeletalMesh* PieceMesh = nullptr;
		FString Why;
		if (ItemId.IsNone())
		{
		}
		else if (!BodyMesh)
		{
			Why = TEXT("no body to wear it on");
		}
		else if (!Look)
		{
			Why = TEXT("no +WornLooks= row: worn and not seen");
		}
		else if (!KeptMeshes[Index])
		{
			Why = KeptWhy[Index];
		}
		else if (Far[Index])
		{
			Why = TEXT("beyond its draw distance: no piece is made until he is near");
		}
		else
		{
			PieceMesh = KeptMeshes[Index];
		}
		UMaterialInterface* Material = PieceMesh ? KeptMaterials[Index].Get() : nullptr;

		USkeletalMeshComponent* Piece = Pieces[Index];
		if (Piece && !IsValid(Piece))
		{
			Pieces[Index] = nullptr;                  // destroyed by someone else: made again below if it is wanted
			Piece = nullptr;
		}
		if (!PieceMesh)
		{
			RemovePiece(Index, bChainsChanged);
			Said[Index] = ItemId.IsNone() ? FString() : FString::Printf(TEXT("%s: %s"), *ItemId.ToString(), *Why);
		}
		else
		{
			bool bLink = false;
			if (!Piece)
			{
				Piece = MakeFollower(Body);
				Pieces[Index] = Piece;
				bLink = true;
			}
			if (Piece->GetSkeletalMeshAsset() != PieceMesh)
			{
				Piece->SetSkeletalMeshAsset(PieceMesh);   // another body, or another piece in the slot: other bones may have skin
				bLink = true;
			}
			if (bLink || Piece->LeaderPoseComponent.Get() != Body)
			{
				Piece->SetLeaderPoseComponent(Body, true);
				bChainsChanged = true;
			}
			if (Material)
			{
				for (int32 Slot = 0; Slot < Piece->GetNumMaterials(); ++Slot)
				{
					if (Piece->GetMaterial(Slot) != Material)
					{
						Piece->SetMaterial(Slot, Material);
					}
				}
			}
			else if (Piece->OverrideMaterials.Num() > 0)
			{
				// An item with no material of its own on a piece kept from another item: no override of that one stays.
				Piece->EmptyOverrideMaterials();
			}
			// Beyond its distance a piece is not drawn (the renderer, every frame); it never has an animation of its own.
			// A piece that is the body there is drawn as far as the body is.
			Piece->SetCullDistance(Look->bBody ? Body->LDMaxDrawDistance : (Look->DrawDistance > 0.f ? Look->DrawDistance : Settings->MaxDrawDistance));
			if (bCamera || Look->bBody)
			{
				ApplyShadow(Index, *Look, Distance);
			}
			ApplyColours(Index);
			const UMaterialInterface* Own = (!Material && Look->Material.IsNull() && Piece->GetNumMaterials() > 0) ? Piece->GetMaterial(0) : nullptr;
			Said[Index] = FString::Printf(TEXT("%s: %s in %s on %s, led by the body's pose"), *ItemId.ToString(), *PieceMesh->GetName(),
				Material ? *Material->GetName() : Own ? *FString::Printf(TEXT("%s, the mesh's own"), *Own->GetName()) : TEXT("NO MATERIAL (the mesh's own)"),
				*BodyMesh->GetName());
			if (Look->bOwnColours && !Colours.Contains(Index))
			{
				// (the colour as the config's sRGB palette names it: armour-001's ten cloaks)
				Said[Index] += FString::Printf(TEXT(", in its own colour #%s, trim #%s"), *Look->Colour.ToFColorSRGB().ToHex().Left(6),
					*Look->TrimColour.ToFColorSRGB().ToHex().Left(6));
			}
		}
		if (bSay && !Said[Index].IsEmpty())
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Worn: %s wears %s"), *GetNameSafe(GetOwner()), *Said[Index]);
		}
	}
	// A body in parts: each bare part is drawn until a piece that is the body there is worn in its slot. It is the body:
	// its own material, the body's shadow and draw distance, the body's pose.
	// A part OnlyWith a slot (the shin) is drawn only while a piece that is the body is worn there, in its own cut.
	// A part with AlsoSlot (the foot's cuff) is drawn only while both its slots are bare.
	const TArray<FBSBodyPart>& PartRows = Settings->BodyParts;
	FitParts(BodyMesh);
	bool bPartsChanged = false;
	for (int32 Row = 0; Row < Parts.Num(); ++Row)
	{
		USkeletalMesh* PartMesh = (Body && PartMeshes.IsValidIndex(Row) && PartRows.IsValidIndex(Row)) ? PartMeshes[Row].Get() : nullptr;
		const bool bUnder = PartMesh && ((PartRows[Row].Slot != EBSEquipSlot::None && IsBodyPiece(static_cast<int32>(PartRows[Row].Slot)))
			|| (PartRows[Row].AlsoSlot != EBSEquipSlot::None && IsBodyPiece(static_cast<int32>(PartRows[Row].AlsoSlot))));
		USkeletalMeshComponent* Part = Parts[Row];
		if (Part && !IsValid(Part))
		{
			Parts[Row] = nullptr;
			Part = nullptr;
		}
		if (!PartMesh || bUnder)
		{
			bPartsChanged |= Part != nullptr;
			RemovePart(Row, bChainsChanged);
			continue;
		}
		bool bLink = false;
		if (!Part)
		{
			Part = MakeFollower(Body);
			Parts[Row] = Part;
			bLink = true;
			bPartsChanged = true;
		}
		if (Part->GetSkeletalMeshAsset() != PartMesh)
		{
			Part->SetSkeletalMeshAsset(PartMesh);
			bLink = true;
			bPartsChanged = true;
		}
		if (bLink || Part->LeaderPoseComponent.Get() != Body)
		{
			Part->SetLeaderPoseComponent(Body, true);
			bChainsChanged = true;
		}
		Part->SetCullDistance(Body->LDMaxDrawDistance);
		if (Part->CastShadow != Body->CastShadow)
		{
			Part->SetCastShadow(Body->CastShadow);
		}
	}
	if (bSay || bPartsChanged)
	{
		int32 Has = 0, Bare = 0, Under = 0;
		FString Line;
		if (CountParts(Has, Bare, Under, &Line))
		{
			UE_LOG(LogBrokenSky, Display, TEXT("Worn: %s is a body in parts on %s: %s"), *GetNameSafe(GetOwner()), *GetNameSafe(BodyMesh), *Line);
		}
	}
	if (bChainsChanged)
	{
		// A cloak's chain sways only where a mesh has skin on its bones: the body's anim instance looks again before its
		// next update (on the game thread, as this is: UBSSwayAnimInstance::TakeProfile).
		if (IBSActionAnimator* Sway = Body ? Cast<IBSActionAnimator>(Body->GetAnimInstance()) : nullptr)
		{
			Sway->SwayFollowersChanged();
		}
	}
}

void UBSWornComponent::Count(int32& OutWorn, int32& OutPieces, int32& OutDrawn, int32& OutFar, int32& OutMissing, int32& OutShadows) const
{
	OutWorn = OutPieces = OutDrawn = OutFar = OutMissing = OutShadows = 0;
	for (int32 Index = 0; Index < Worn.Num(); ++Index)
	{
		if (Worn[Index].IsNone() || !LookAt(Index))
		{
			continue;
		}
		++OutWorn;
		if (!KeptMeshes[Index])
		{
			++OutMissing;
		}
		else if (const USkeletalMeshComponent* Piece = Pieces[Index])
		{
			++OutPieces;
			OutShadows += Piece->CastShadow ? 1 : 0;
			OutDrawn += Piece->WasRecentlyRendered(0.25f) ? 1 : 0;
		}
		else
		{
			OutFar += Far[Index] ? 1 : 0;
		}
	}
}

bool UBSWornComponent::CountParts(int32& OutParts, int32& OutBare, int32& OutUnder, FString* OutLine, int32* OutWrong) const
{
	OutParts = OutBare = OutUnder = 0;
	if (OutWrong)
	{
		*OutWrong = 0;
	}
	const TArray<FBSBodyPart>& Rows = UBSWornSettings::Get()->BodyParts;
	TArray<FString> Words;
	for (int32 Row = 0; Row < PartMeshes.Num() && Row < Rows.Num(); ++Row)
	{
		// A part with AlsoSlot (the foot's cuff) goes with its Slot's part: not a place of its own, not counted, but named:
		// drawn while both its slots are bare, else not.
		if (Rows[Row].AlsoSlot != EBSEquipSlot::None)
		{
			if (PartMeshes[Row])
			{
				const bool bShownNow = Parts.IsValidIndex(Row) && IsValid(Parts[Row]);
				const bool bCovered = (Rows[Row].Slot != EBSEquipSlot::None && IsBodyPiece(static_cast<int32>(Rows[Row].Slot)))
					|| IsBodyPiece(static_cast<int32>(Rows[Row].AlsoSlot));
				Words.Add(FString::Printf(TEXT("%s %s"), *Rows[Row].Part.ToString(), bShownNow == !bCovered
					? (bShownNow ? TEXT("bare") : TEXT("under")) : (bShownNow ? TEXT("DRAWN THOUGH COVERED") : TEXT("NOT DRAWN THOUGH BARE"))));
				if (OutWrong && bShownNow == bCovered)
				{
					++*OutWrong;
				}
			}
			continue;
		}
		// A part OnlyWith a slot counts only while it is needed: a piece that is the body worn there, its own slot bare.
		if (Rows[Row].OnlyWith != EBSEquipSlot::None)
		{
			const bool bShownNow = Parts.IsValidIndex(Row) && IsValid(Parts[Row]);
			const bool bNeeded = CVarFittedParts.GetValueOnGameThread() != 0 && IsBodyPiece(static_cast<int32>(Rows[Row].OnlyWith))
				&& !(Rows[Row].Slot != EBSEquipSlot::None && IsBodyPiece(static_cast<int32>(Rows[Row].Slot)));
			if (!bNeeded && !bShownNow)
			{
				continue;
			}
			++OutParts;
			// What the component draws, not what it was meant to: a shin left drawn, or the last trousers' cut, fails.
			const USkeletalMesh* Drawn = bShownNow ? Parts[Row]->GetSkeletalMeshAsset() : nullptr;
			if (bShownNow && bNeeded && Drawn && Drawn == PartMeshes[Row].Get())
			{
				++OutBare;
				Words.Add(FString::Printf(TEXT("%s bare (%s)"), *Rows[Row].Part.ToString(), *GetNameSafe(Drawn)));
			}
			else if (bShownNow && !bNeeded)
			{
				Words.Add(FString::Printf(TEXT("%s DRAWN THOUGH NOT NEEDED (%s)"), *Rows[Row].Part.ToString(), *GetNameSafe(Drawn)));
			}
			else if (bShownNow)
			{
				Words.Add(FString::Printf(TEXT("%s DRAWN WITH THE WRONG MESH (%s, not %s)"), *Rows[Row].Part.ToString(), *GetNameSafe(Drawn),
					*GetNameSafe(PartMeshes[Row])));
			}
			else
			{
				Words.Add(FString::Printf(TEXT("%s NOT DRAWN AND NOTHING IN ITS PLACE (no %s_%s beside the body)"), *Rows[Row].Part.ToString(),
					*Rows[Row].Part.ToString(), *(PartFit.IsValidIndex(Row) ? PartFit[Row] : NAME_None).ToString()));
			}
			continue;
		}
		if (!PartMeshes[Row])
		{
			continue;
		}
		++OutParts;
		const int32 Index = static_cast<int32>(Rows[Row].Slot);
		const bool bShown = Parts.IsValidIndex(Row) && IsValid(Parts[Row]);
		if (bShown)
		{
			++OutBare;
			Words.Add(FString::Printf(TEXT("%s bare"), *Rows[Row].Part.ToString()));
		}
		else if (Rows[Row].Slot != EBSEquipSlot::None && IsBodyPiece(Index))
		{
			++OutUnder;
			Words.Add(FString::Printf(TEXT("%s under %s"), *Rows[Row].Part.ToString(), *GetNameSafe(KeptMeshes[Index])));
		}
		else
		{
			Words.Add(FString::Printf(TEXT("%s NOT DRAWN AND NOTHING IN ITS PLACE"), *Rows[Row].Part.ToString()));
		}
	}
	if (OutLine)
	{
		*OutLine = FString::Join(Words, TEXT(", "));
	}
	return OutParts > 0;
}

FString UBSWornComponent::Describe() const
{
	TArray<FString> Lines;
	for (const FString& Line : Said)
	{
		if (!Line.IsEmpty())
		{
			Lines.Add(Line);
		}
	}
	return Lines.Num() > 0 ? FString::Join(Lines, TEXT(" | ")) : FString(TEXT("nothing worn that shows"));
}
