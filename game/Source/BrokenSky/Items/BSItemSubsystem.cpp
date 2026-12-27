#include "BSItemSubsystem.h"
#include "BSWorldRules.h"
#include "BSGameState.h"
#include "BSWorldRuleMath.h"
#include "Net/BSOdycerIsolation.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSEmblemCheats.h"
#include "BSGameSettings.h"
#include "BSInventoryComponent.h"
#include "BSItemCheats.h"
#include "BSItemSettings.h"
#include "BSNet.h"
#include "BSQuestSubsystem.h"
#include "BrokenSky.h"
#include "BSText.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/World.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// The save's frame is the interface lane's (agents/reports/SAVE.md). Where it is in the tree this subsystem registers
// its section with it; where it is not, the section's three functions are still here and a test calls them itself.
#if __has_include("BSSaveSubsystem.h")
#include "BSSaveSection.h"
#include "BSSaveSubsystem.h"
#define BS_ITEMS_HAVE_SAVE 1
#else
#define BS_ITEMS_HAVE_SAVE 0
#endif

#if BS_ITEMS_HAVE_SAVE
/** The section "combat": experience inside the level, health, what a trainer taught, the bag, the purse, what is worn. */
class FBSCombatSaveSection : public IBSSaveSection
{
public:
	explicit FBSCombatSaveSection(UBSItemSubsystem* InOwner) : Owner(InOwner) {}

	virtual FName GetSaveName() const override { return TEXT("combat"); }
	virtual int32 GetSaveVersion() const override { return 1; }
	virtual void WriteSave(FJsonObject& Out) const override { if (const UBSItemSubsystem* Items = Owner.Get()) { Items->WriteSection(Out); } }
	virtual void ReadSave(const FJsonObject& In, int32 SavedVersion) override { if (UBSItemSubsystem* Items = Owner.Get()) { Items->ReadSection(In); } }
	virtual void ResetSave() override { if (UBSItemSubsystem* Items = Owner.Get()) { Items->ResetSection(); } }

private:
	TWeakObjectPtr<UBSItemSubsystem> Owner;
};
#else
class FBSCombatSaveSection
{
};
#endif

namespace
{
	using FJsonPtr = TSharedPtr<FJsonObject>;

	FJsonPtr LoadJsonFile(const FString& File)
	{
		const FString Path = FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), UBSCombatSettings::Get()->DataFolder, File));
		FString Text;
		FJsonPtr Root;
		if (FFileHelper::LoadFileToString(Text, *Path))
		{
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
			FJsonSerializer::Deserialize(Reader, Root);
		}
		if (!Root.IsValid())
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Items: %s is missing or is not JSON"), *Path);
		}
		return Root;
	}

	FString TextOf(const FJsonPtr& Object, const TCHAR* Key)
	{
		FString Value;
		Object->TryGetStringField(Key, Value);
		return Value;
	}

	int32 IntOf(const FJsonPtr& Object, const TCHAR* Key, int32 Default)
	{
		double Value = 0.0;
		return Object->TryGetNumberField(Key, Value) ? FMath::RoundToInt32(Value) : Default;
	}

	FName IdOf(const FString& Word)
	{
		return Word.IsEmpty() ? FName() : FName(*Word.TrimStartAndEnd().ToLower());
	}

	/** The design says what a thing restores in a sentence ("40 health, 60 s cooldown"; "health over 10 s, out of combat"). */
	void ReadRestores(const FString& Sentence, FBSItemSpec& Spec)
	{
		TArray<FString> Parts;
		Sentence.ParseIntoArray(Parts, TEXT(","));
		for (FString Part : Parts)
		{
			Part = Part.TrimStartAndEnd().ToLower();
			if (Part.EndsWith(TEXT("cooldown")))
			{
				Spec.UseCooldown = FCString::Atof(*Part);
			}
			else if (Part.StartsWith(TEXT("health over")))
			{
				Spec.HealOverSeconds = FCString::Atof(*Part.RightChop(11));
			}
			else if (Part.EndsWith(TEXT("health")))
			{
				Spec.HealNow = FCString::Atof(*Part);
			}
			else if (Part == TEXT("out of combat"))
			{
				Spec.bOutOfCombatOnly = true;
			}
			else
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Items: %s restores '%s': the part '%s' is not understood"), *Spec.Id.ToString(), *Sentence, *Part);
			}
		}
	}

	/** The design's words for the stats of a worn thing ("stats": {"health": 4, "speed_pct": -4}). */
	bool StatFromWord(const FString& Word, EBSItemStat& OutStat)
	{
		static const TPair<const TCHAR*, EBSItemStat> Words[] = {
			{ TEXT("health"), EBSItemStat::Health }, { TEXT("health_pct"), EBSItemStat::HealthPercent },
			{ TEXT("damage_pct"), EBSItemStat::DamagePercent }, { TEXT("healing_pct"), EBSItemStat::HealingPercent },
			{ TEXT("armour"), EBSItemStat::Armour }, { TEXT("damage_taken_pct"), EBSItemStat::DamageTakenPercent },
			{ TEXT("crit_pct"), EBSItemStat::CritPercent }, { TEXT("speed_pct"), EBSItemStat::SpeedPercent },
			{ TEXT("xp_pct"), EBSItemStat::ExperiencePercent } };
		for (const TPair<const TCHAR*, EBSItemStat>& Each : Words)
		{
			if (Word == Each.Key)
			{
				OutStat = Each.Value;
				return true;
			}
		}
		return false;
	}

	void ReadStats(const FJsonPtr& Row, FBSItemSpec& Spec)
	{
		const FJsonPtr* Stats = nullptr;
		if (!Row->TryGetObjectField(TEXT("stats"), Stats))
		{
			return;
		}
		for (const TPair<FString, TSharedPtr<FJsonValue>> Each : (*Stats)->Values)
		{
			FBSItemStat Stat;
			double Value = 0.0;
			if (!StatFromWord(Each.Key.TrimStartAndEnd().ToLower(), Stat.Stat) || !Each.Value.IsValid() || !Each.Value->TryGetNumber(Value) || Value == 0.0)
			{
				UE_LOG(LogBrokenSky, Warning, TEXT("Items: %s has the stat '%s', which is not understood"), *Spec.Id.ToString(), *Each.Key);
				continue;
			}
			Stat.Value = static_cast<float>(Value);
			Spec.Stats.Add(Stat);
		}
	}

	/**
	 * An accessory's effect is a sentence too: "jump height +10%", "camera zoom-out distance +15%", and since acc-001
	 * "experience from quests +10%", "mounted speed +8%", "health back on a kill +3%".
	 */
	void ReadEffect(const FString& Sentence, FBSItemSpec& Spec)
	{
		const FString Low = Sentence.ToLower();
		int32 Plus = INDEX_NONE;
		if (Low.FindChar(TEXT('+'), Plus))
		{
			Spec.EffectPercent = FCString::Atof(*Low.RightChop(Plus + 1));
		}
		if (Low.Contains(TEXT("jump")))
		{
			Spec.EffectKind = TEXT("jump_height");
		}
		else if (Low.Contains(TEXT("camera")))
		{
			Spec.EffectKind = TEXT("camera_distance");
		}
		else if (Low.Contains(TEXT("quest")))
		{
			Spec.EffectKind = TEXT("quest_xp");
		}
		else if (Low.Contains(TEXT("mount")))
		{
			Spec.EffectKind = TEXT("mount_speed");
		}
		else if (Low.Contains(TEXT("kill")))
		{
			Spec.EffectKind = TEXT("kill_heal");
		}
		if (Spec.EffectKind.IsNone() || Spec.EffectPercent <= 0.f)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Items: %s has the effect '%s', which is not understood"), *Spec.Id.ToString(), *Sentence);
			Spec.EffectKind = NAME_None;
			Spec.EffectPercent = 0.f;
		}
	}
}

UBSItemSubsystem* UBSItemSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UBSItemSubsystem>() : nullptr;
}

bool UBSItemSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	if (BSIsOdycerClient()) return false;
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UBSItemSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	Load();
	UBSItemCheats::RegisterWithCheatManagers();
	UBSEmblemCheats::RegisterWithCheatManagers();   // the guild emblem's check (quests-002-fix-1)
	if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->OnPlayerReady.AddDynamic(this, &UBSItemSubsystem::HandlePlayerReady);
		if (UBSCombatComponent* Unit = Combat->GetPlayerCombat())
		{
			HandlePlayerReady(Unit);
		}
	}
#if BS_ITEMS_HAVE_SAVE
	if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
	{
		SaveSection = MakeShared<FBSCombatSaveSection>(this);
		Save->RegisterSection(this, SaveSection.Get(), 100);
	}
#endif
	RegisterWithRealm();
}

void UBSItemSubsystem::Deinitialize()
{
#if BS_ITEMS_HAVE_SAVE
	if (SaveSection.IsValid())
	{
		if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
		{
			Save->UnregisterSection(SaveSection.Get());
		}
	}
#endif
	SaveSection.Reset();
	Super::Deinitialize();
}

void UBSItemSubsystem::Note(const FString& Text) const
{
	if (const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
	{
		Combat->Note(Text);
	}
}

void UBSItemSubsystem::AskSave(const TCHAR* Why) const
{
#if BS_ITEMS_HAVE_SAVE
	if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
	{
		if (!Save->IsLoading())
		{
			Save->RequestSave(FString(Why));
		}
	}
#endif
}

FString UBSItemSubsystem::NpcName(FName NpcId) const
{
	const FString* Name = NpcNames.Find(NpcId);
	return Name ? *Name : NpcId.ToString();
}

// ------------------------------------------------------------------------------------------------ the data

void UBSItemSubsystem::Load()
{
	if (bLoaded)
	{
		return;
	}
	bLoaded = true;
	const UBSItemSettings* Settings = UBSItemSettings::Get();
	static const FName KindQuest(TEXT("quest"));
	static const FName KindLoot(TEXT("loot"));
	static const FName KindTrophy(TEXT("trophy"));
	static const FName KindFood(TEXT("food"));
	static const FName KindPotion(TEXT("potion"));
	static const FName KindToy(TEXT("toy"));
	static const FName KindWeapon(TEXT("weapon"));
	static const FName KindTrinket(TEXT("trinket"));
	static const FName KindBag(TEXT("bag"));
	static const FName KindMountCall(TEXT("mount_call"));
	static const FName KindGlider(TEXT("glider"));
	static const FName KindElixir(TEXT("elixir"));
	static const FName KindEmblem(TEXT("emblem"));

	int32 Usable = 0;
	int32 Wearable = 0;
	if (const FJsonPtr Root = LoadJsonFile(Settings->ItemsFile))
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (Root->TryGetArrayField(TEXT("items"), Rows))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Rows)
			{
				const FJsonPtr* Row = nullptr;
				if (!Value.IsValid() || !Value->TryGetObject(Row))
				{
					continue;
				}
				FBSItemSpec Spec;
				Spec.Id = IdOf(TextOf(*Row, TEXT("id")));
				if (Spec.Id.IsNone())
				{
					continue;
				}
				Spec.Name = TextOf(*Row, TEXT("name"));
				Spec.Kind = IdOf(TextOf(*Row, TEXT("kind")));
				Spec.Description = TextOf(*Row, TEXT("description"));
				Spec.PriceSilver = FMath::Max(IntOf(*Row, TEXT("vendor_price_silver"), 0), 0);
				Spec.ForClass = IdOf(TextOf(*Row, TEXT("for_class")));
				// start_for: a class id, "all", or a list of them (the start armour, design/armour.md).
				const TArray<TSharedPtr<FJsonValue>>* StartRows = nullptr;
				FString StartWord;
				if ((*Row)->TryGetArrayField(TEXT("start_for"), StartRows))
				{
					for (const TSharedPtr<FJsonValue>& Each : *StartRows)
					{
						FString Word;
						if (Each.IsValid() && Each->TryGetString(Word) && !Word.IsEmpty())
						{
							Spec.StartFor.AddUnique(IdOf(Word));
						}
					}
				}
				else if ((*Row)->TryGetStringField(TEXT("start_for"), StartWord) && !StartWord.IsEmpty())
				{
					Spec.StartFor.Add(IdOf(StartWord));
				}
				Spec.ArmourSet = IdOf(TextOf(*Row, TEXT("armour_set")));
				Spec.Tier = IntOf(*Row, TEXT("tier"), 0);
				double Power = 0.0;
				Spec.WeaponPower = (*Row)->TryGetNumberField(TEXT("power"), Power) ? FMath::Max(static_cast<float>(Power), 0.f) : 0.f;

				// Where it is worn: a weapon in the main hand, a trinket in its own place, the rest (an accessory too: neck,
				// ring, belt, trinket) where the design's "slot" says.
				const FString SlotWord = TextOf(*Row, TEXT("slot"));
				if (Spec.Kind == KindWeapon)
				{
					Spec.EquipSlot = EBSEquipSlot::MainHand;
				}
				else if (Spec.Kind == KindTrinket)
				{
					Spec.EquipSlot = EBSEquipSlot::Trinket;
				}
				else if (!SlotWord.IsEmpty() && Spec.Kind != KindEmblem)   // (an emblem is never worn, whatever its row says)
				{
					Spec.EquipSlot = UBSInventoryComponent::SlotFromWord(SlotWord);
					if (Spec.EquipSlot == EBSEquipSlot::None)
					{
						UE_LOG(LogBrokenSky, Warning, TEXT("Items: %s is worn on '%s', which is no slot here"), *Spec.Id.ToString(), *SlotWord);
					}
				}

				const FString Restores = TextOf(*Row, TEXT("restores"));
				const FString Use = TextOf(*Row, TEXT("use"));
				const FString Effect = TextOf(*Row, TEXT("effect"));
				Spec.UseText = !Restores.IsEmpty() ? Restores : !Use.IsEmpty() ? Use : Effect;
				if (!Restores.IsEmpty())
				{
					ReadRestores(Restores, Spec);
				}
				if (!Effect.IsEmpty())
				{
					ReadEffect(Effect, Spec);
				}
				if (Spec.Kind == KindBag)
				{
					Spec.BagSlots = FMath::Max(IntOf(*Row, TEXT("slots"), 0), 0);
				}
				// An elixir's blessings, and its own short wait (so that a double click drinks one charge, not two).
				TArray<FString> Blesses;
				if ((*Row)->TryGetStringArrayField(TEXT("blesses"), Blesses))
				{
					for (const FString& Word : Blesses)
					{
						Spec.Blesses.AddUnique(FName(*Word.TrimStartAndEnd()));
					}
				}
				double CooldownSeconds = 0.0;
				if ((*Row)->TryGetNumberField(TEXT("cooldown_s"), CooldownSeconds) && CooldownSeconds > 0.0)
				{
					Spec.UseCooldown = static_cast<float>(CooldownSeconds);
				}
				// A worn thing's level, hand and stats; a medicine's shared wait.
				Spec.Level = FMath::Max(IntOf(*Row, TEXT("level"), 1), 1);
				Spec.Hand = IdOf(TextOf(*Row, TEXT("hand")).Replace(TEXT(" "), TEXT("_")));
				ReadStats(*Row, Spec);
				if (Settings->MedicineKinds.Contains(Spec.Kind))
				{
					Spec.CooldownGroup = Settings->MedicineGroup;
				}

				const bool bWorn = Spec.EquipSlot != EBSEquipSlot::None;
				// quests-002-fix-1: the guild emblem lies in the bag and shows that the hero is in a guild. It is not
				// worn, no trader takes it, and the bag keeps it.
				Spec.bKept = Spec.Kind == KindEmblem;
				const bool bOne = bWorn || Spec.Kind == KindBag || Spec.Kind == KindMountCall || Spec.Kind == KindGlider || Spec.bKept;
				Spec.MaxStack = bOne ? 1 : FMath::Max(Settings->BagStack, 1);
				// The tiers (design/items.md, "Tiers"): 1 common, 2 magic = rare, 3 unique = epic, 4 elite and 5 the boss's = legendary.
				Spec.Quality = Spec.Kind == KindQuest ? FName(TEXT("quest")) : QualityOfTier(Spec.Tier);
				Spec.bConsumed = Spec.Kind == KindFood || Spec.Kind == KindPotion || Spec.Kind == KindElixir || (Spec.Kind == KindBag && Spec.BagSlots > 0);
				// quests-002: a thing to open and look at (the treasure map): its pictures and the quest it starts.
				const TArray<TSharedPtr<FJsonValue>>* PictureRows = nullptr;
				if ((*Row)->TryGetArrayField(TEXT("pictures"), PictureRows))
				{
					for (const TSharedPtr<FJsonValue>& Each : *PictureRows)
					{
						FString Path;
						if (Each.IsValid() && Each->TryGetString(Path) && !Path.IsEmpty())
						{
							Spec.Pictures.Add(FSoftObjectPath(Path));
						}
					}
				}
				Spec.StartsQuest = IdOf(TextOf(*Row, TEXT("starts_quest")));
				Spec.bUsable = bWorn || Spec.bConsumed || Spec.Kind == KindToy || Spec.Kind == KindMountCall || Spec.Pictures.Num() > 0;
				if (Spec.Kind == KindQuest || Spec.PriceSilver <= 0 || Spec.bKept)
				{
					Spec.SellSilver = 0;
				}
				else if (Spec.Kind == KindLoot || Spec.Kind == KindTrophy)
				{
					Spec.SellSilver = Spec.PriceSilver;
				}
				else
				{
					Spec.SellSilver = FMath::Max(FMath::FloorToInt32(Spec.PriceSilver * Settings->SellBackShare), 1);
				}
				Usable += (Spec.bUsable && !bWorn) ? 1 : 0;
				Wearable += bWorn ? 1 : 0;
				ItemOrder.Add(Spec.Id);
				Items.Add(Spec.Id, Spec);
			}
		}
		// The old ids a save may still name and the items they became (weapons-001: the weapons in place of the old ones).
		const FJsonPtr* Was = nullptr;
		if (Root->TryGetObjectField(TEXT("replaced"), Was))
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>> Pair : (*Was)->Values)
			{
				const FName Now = IdOf(Pair.Value.IsValid() ? Pair.Value->AsString() : FString());
				if (Items.Contains(Now))
				{
					Replaced.Add(IdOf(Pair.Key), Now);
				}
				else
				{
					UE_LOG(LogBrokenSky, Warning, TEXT("Items: the replaced id %s becomes %s, which is no item"), *Pair.Key, *Now.ToString());
				}
			}
		}
		// What an old item is paid for when it cannot become its new item (the armour's swap, armour-swap-light-001: a
		// Guild Tabard of a hero who has his Guild Emblem already; design/items.md, "Old saves and the armour").
		ReplacedPaid.Reset();
		const FJsonPtr* Pays = nullptr;
		if (Root->TryGetObjectField(TEXT("replaced_paid"), Pays))
		{
			for (const TPair<FString, TSharedPtr<FJsonValue>> Pair : (*Pays)->Values)
			{
				double Silver = 0.0;
				if (Pair.Value.IsValid() && Pair.Value->TryGetNumber(Silver) && Silver > 0.0 && Replaced.Contains(IdOf(Pair.Key)))
				{
					ReplacedPaid.Add(IdOf(Pair.Key), FMath::RoundToInt32(Silver));
				}
				else
				{
					UE_LOG(LogBrokenSky, Warning, TEXT("Items: replaced_paid names %s, which is not a replaced id with silver above 0"), *Pair.Key);
				}
			}
		}
	}

	// Who sells and who teaches.
	int32 NotOffered = 0;
	if (const FJsonPtr Root = LoadJsonFile(Settings->NpcsFile))
	{
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (Root->TryGetArrayField(TEXT("npcs"), Rows))
		{
			for (const TSharedPtr<FJsonValue>& Value : *Rows)
			{
				const FJsonPtr* Row = nullptr;
				if (!Value.IsValid() || !Value->TryGetObject(Row))
				{
					continue;
				}
				const FName NpcId = IdOf(TextOf(*Row, TEXT("id")));
				if (NpcId.IsNone())
				{
					continue;
				}
				NpcNames.Add(NpcId, TextOf(*Row, TEXT("name")));
				TArray<FString> Sells;
				if ((*Row)->TryGetStringArrayField(TEXT("sells"), Sells) && Sells.Num() > 0)
				{
					TArray<FName>& Stock = Vendors.Add(NpcId);
					for (const FString& Word : Sells)
					{
						const FBSItemSpec* Spec = Items.Find(IdOf(Word));
						if (Spec && Spec->PriceSilver > 0)
						{
							Stock.Add(Spec->Id);
						}
						else
						{
							++NotOffered;
							UE_LOG(LogBrokenSky, Display, TEXT("Items: %s is to sell %s, which %s: not offered"), *NpcId.ToString(), *Word, Spec ? TEXT("has no price") : TEXT("is no item of the design"));
						}
					}
				}
				const FName After = IdOf(TextOf(*Row, TEXT("sells_after")));
				if (!After.IsNone() && Vendors.Contains(NpcId))
				{
					VendorAfter.Add(NpcId, After);
				}
				const FName Teaches = IdOf(TextOf(*Row, TEXT("teaches")));
				if (!Teaches.IsNone())
				{
					Trainers.Add(NpcId, Teaches);
				}
			}
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Items: %d items of the design (%d can be worn, %d used), %d vendors (%d of their wares have no price), %d trainers"),
		Items.Num(), Wearable, Usable, Vendors.Num(), NotOffered, Trainers.Num());
}

bool UBSItemSubsystem::GetItemSpec(FName ItemId, FBSItemSpec& OutSpec) const
{
	if (const FBSItemSpec* Spec = Items.Find(ItemId))
	{
		OutSpec = *Spec;
		return true;
	}
	return false;
}

FName UBSItemSubsystem::QualityOfTier(int32 Tier)
{
	static const FName Names[] = { FName(TEXT("common")), FName(TEXT("common")), FName(TEXT("rare")), FName(TEXT("epic")), FName(TEXT("legendary")) };
	return Names[FMath::Clamp(Tier, 0, static_cast<int32>(UE_ARRAY_COUNT(Names)) - 1)];
}

FName UBSItemSubsystem::ReplacedBy(FName OldId) const
{
	const FName* Now = Replaced.Find(OldId);
	return Now ? *Now : NAME_None;
}

int32 UBSItemSubsystem::PaidForReplaced(FName OldId) const
{
	const int32* Silver = ReplacedPaid.Find(OldId);
	return Silver ? *Silver : 0;
}

void UBSItemSubsystem::FindStartPieces(FName ClassId, TArray<FName>& OutItems) const
{
	OutItems.Reset();
	static const FName All(TEXT("all"));
	for (const FName& ItemId : ItemOrder)
	{
		const FBSItemSpec& Spec = Items.FindChecked(ItemId);
		if (Spec.EquipSlot != EBSEquipSlot::None && Spec.EquipSlot != EBSEquipSlot::MainHand && (Spec.StartFor.Contains(All) || (!ClassId.IsNone() && Spec.StartFor.Contains(ClassId))))
		{
			OutItems.Add(ItemId);
		}
	}
}

namespace
{
	/** The six Ordinary sets (design/armour_sets.json): the only ones a new hero chooses from. */
	const TCHAR* const BasicSets[] = { TEXT("Ord1"), TEXT("Ord2"), TEXT("Ord3"), TEXT("Ord4"), TEXT("Ord5"), TEXT("Ord6") };

	/** A piece of one of the six Ordinary sets in one of the four armour places, held to no class: what any new hero may
	 *  choose. The same test for the window, the server and the bag. */
	bool IsBasicSpec(const FBSItemSpec& Spec)
	{
		const bool bPlace = Spec.EquipSlot == EBSEquipSlot::Chest || Spec.EquipSlot == EBSEquipSlot::Hands || Spec.EquipSlot == EBSEquipSlot::Legs
			|| Spec.EquipSlot == EBSEquipSlot::Feet;
		// (The set's word is kept as the design's id, in either case: "Ord2" or "ord2".)
		const FString Set = Spec.ArmourSet.ToString();
		bool bBasicSet = false;
		for (const TCHAR* Basic : BasicSets)
		{
			bBasicSet |= Set.Equals(Basic, ESearchCase::IgnoreCase);
		}
		return bPlace && bBasicSet && Spec.ForClass.IsNone();
	}
}

void UBSItemSubsystem::FindBasicPieces(EBSEquipSlot Place, TArray<FName>& OutItems) const
{
	OutItems.Reset();
	for (const FName& ItemId : ItemOrder)
	{
		const FBSItemSpec& Spec = Items.FindChecked(ItemId);
		if (Spec.EquipSlot == Place && IsBasicSpec(Spec))
		{
			OutItems.Add(ItemId);
		}
	}
	// The sets' order (Ord1 to Ord6), whatever the order of the rows: the window steps through them the same way in
	// every place.
	OutItems.StableSort([this](const FName& A, const FName& B)
	{
		return Items.FindChecked(A).ArmourSet.ToString() < Items.FindChecked(B).ArmourSet.ToString();
	});
}

bool UBSItemSubsystem::IsBasicPiece(FName ItemId) const
{
	const FBSItemSpec* Spec = Items.Find(ItemId);
	return Spec && IsBasicSpec(*Spec);
}

bool UBSItemSubsystem::IsSlotUsed(EBSEquipSlot Slot) const
{
	for (const TPair<FName, FBSItemSpec>& Each : Items)
	{
		if (Each.Value.EquipSlot == Slot)
		{
			return true;
		}
	}
	return false;
}

FName UBSItemSubsystem::FindWeaponFor(FName ClassId, int32 Tier) const
{
	for (const FName& ItemId : ItemOrder)
	{
		const FBSItemSpec& Spec = Items.FindChecked(ItemId);
		if (Spec.EquipSlot == EBSEquipSlot::MainHand && Spec.ForClass == ClassId && Spec.Tier == Tier)
		{
			return ItemId;
		}
	}
	return NAME_None;
}

void UBSItemSubsystem::KeepStartChoice(const UObject* For, const TArray<FName>& Pieces)
{
	// (Those whose player has gone are dropped whenever one is kept: a realm's list does not grow with its guests.)
	for (auto It = StartChoices.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid())
		{
			It.RemoveCurrent();
		}
	}
	if (!For)
	{
		return;
	}
	if (Pieces.IsEmpty())
	{
		StartChoices.Remove(For);
	}
	else
	{
		StartChoices.Add(For, Pieces);
	}
}

bool UBSItemSubsystem::TakeStartChoice(const UObject* For, TArray<FName>& OutPieces)
{
	OutPieces.Reset();
	return For && StartChoices.RemoveAndCopyValue(For, OutPieces) && OutPieces.Num() > 0;
}

UBSInventoryComponent* UBSItemSubsystem::GetInventoryOf(const AActor* Actor)
{
	return Actor ? Actor->FindComponentByClass<UBSInventoryComponent>() : nullptr;
}

UBSCombatComponent* UBSItemSubsystem::GetPlayerUnit() const
{
	const UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this);
	return Combat ? Combat->GetPlayerCombat() : nullptr;
}

UBSInventoryComponent* UBSItemSubsystem::GiveInventory(UBSCombatComponent* Unit)
{
	AActor* Hero = Unit ? Unit->GetOwner() : nullptr;
	if (!Hero)
	{
		return nullptr;
	}
	Load();
	UBSInventoryComponent* Inventory = Hero->FindComponentByClass<UBSInventoryComponent>();
	if (!Inventory)
	{
		Inventory = NewObject<UBSInventoryComponent>(Hero, TEXT("Inventory"));
		Inventory->RegisterComponent();
		Inventory->Setup(this);
	}
	return Inventory;
}

void UBSItemSubsystem::HandlePlayerReady(UBSCombatComponent* Unit)
{
	UBSInventoryComponent* Before = PlayerInventory.Get();
	UBSInventoryComponent* Inventory = GiveInventory(Unit);
	if (!Inventory)
	{
		return;
	}
	if (Inventory == Before)
	{
		return;
	}
	PlayerInventory = Inventory;
	if (PendingSave.IsValid())
	{
		// A save was read before he had a bag.
		Inventory->ReadSave(*PendingSave);
		PendingSave.Reset();
	}
	else if (Before)
	{
		// Another body for the same hero: what he owns comes with him.
		FJsonObject Carried;
		Before->WriteSave(Carried);
		Inventory->ReadSave(Carried);
	}
	TArray<FString> Lines;
	Inventory->Describe(Lines);
	UE_LOG(LogBrokenSky, Display, TEXT("Items: %s has his inventory. %s. %s"), *Unit->GetUnitName(), *Lines[0], *Lines[2]);
	OnInventoryReady.Broadcast(Inventory);
}

// ------------------------------------------------------------------------------------------------ a vendor

namespace
{
	/** Online, on a joined client, his bag and skills are the server's: nothing here changes them but by asking it (the
	 *  bag's AsksServer). True there while that cannot be done yet (his bag has not come): then nothing is done at all. */
	bool CannotAskYet(const UWorld* World, const UBSInventoryComponent* Mine)
	{
		return FBSNet::IsJoinedClient(World) && !(Mine && Mine->AsksServer());
	}
}

bool UBSItemSubsystem::VendorOpen(FName NpcId, const AActor* For) const
{
	const FName* After = VendorAfter.Find(NpcId);
	if (!After)
	{
		return true;
	}
	UBSQuestSubsystem* Quests = UBSQuestSubsystem::Get(this);
	return Quests && Quests->GetQuestStateFor(For, *After) == EBSQuestState::Done;
}

const TArray<FName>* UBSItemSubsystem::StockOf(FName NpcId) const
{
	return Vendors.Find(NpcId);
}

static int32 BSVendorBuyPrice(const UBSItemSubsystem* Items, FName Vendor, const FBSItemSpec& Spec)
{
	int32 Tax = ABSGameState::Rule(Items, TEXT("vendor_buy_tax"), 0);
	if (const auto* Rates = FBSWorldRules::Get().VendorRates.Find(Vendor))
	{
		if (ABSGameState::Rule(Items, TEXT("shop_tax"), 0)) Tax = Rates->Shop;
		if (ABSGameState::Rule(Items, TEXT("regional_tax"), 0)) Tax += Rates->Regional;
		if (ABSGameState::Rule(Items, TEXT("faction_tax"), 0)) Tax += Rates->Faction;
	}
	return BSWorldRuleMath::BuyPrice(Spec.PriceSilver, FMath::Min(100, Tax));
}

bool UBSItemSubsystem::GetVendorStock(FName NpcId, TArray<FBSVendorOffer>& OutOffers) const
{
	OutOffers.Reset();
	const TArray<FName>* Stock = StockOf(NpcId);
	if (!Stock || !VendorOpen(NpcId))
	{
		return false;
	}
	const UBSInventoryComponent* Inventory = PlayerInventory.Get();
	for (const FName& ItemId : *Stock)
	{
		const FBSItemSpec* Spec = Items.Find(ItemId);
		if (!Spec)
		{
			continue;
		}
		FBSVendorOffer Offer;
		Offer.ItemId = ItemId;
		Offer.PriceSilver = BSVendorBuyPrice(this, NpcId, *Spec);
		const int32 Room = Inventory ? Inventory->RoomFor(ItemId) : 0;
		const int32 Paid = (Inventory && Offer.PriceSilver > 0) ? Inventory->GetMoney() / Offer.PriceSilver : 0;
		Offer.bCanAfford = Paid >= 1;
		Offer.bFits = Room >= 1;
		Offer.MaxBuy = FMath::Min3(Paid, Room, Spec->MaxStack);
		OutOffers.Add(Offer);
	}
	return true;
}

EBSItemResult UBSItemSubsystem::Buy(FName NpcId, FName ItemId, int32 Count)
{
	UBSInventoryComponent* Inventory = PlayerInventory.Get();
	if (CannotAskYet(GetWorld(), Inventory))
	{
		return EBSItemResult::Busy;   // first: nothing his window shows is the server's yet, so no other answer is true
	}
	if (!Inventory)
	{
		return EBSItemResult::NotAVendor;
	}
	if (Inventory->AsksServer())
	{
		if (!IsVendor(NpcId))
		{
			return EBSItemResult::NotAVendor;
		}
		return Inventory->AskOrBusy({ UBSInventoryComponent::EAsk::Buy, Count, 0, NpcId, ItemId });
	}
	return BuyFor(*Inventory, NpcId, ItemId, Count);
}

int32 UBSItemSubsystem::TestStopInPurchase = 0;

EBSItemResult UBSItemSubsystem::BuyFor(UBSInventoryComponent& Bag, FName NpcId, FName ItemId, int32 Count, int32* OutSilver)
{
	UBSInventoryComponent* Inventory = &Bag;
	const TArray<FName>* Stock = StockOf(NpcId);
	if (!Stock || !VendorOpen(NpcId, Bag.GetOwner()))
	{
		return EBSItemResult::NotAVendor;
	}
	const FBSItemSpec* Spec = Items.Find(ItemId);
	if (!Spec || !Stock->Contains(ItemId) || Count < 1)
	{
		return EBSItemResult::NotSold;
	}
	// The price in a wider number: any count a request names is priced right (and is then more than any purse holds).
	const int64 Price = static_cast<int64>(BSVendorBuyPrice(this, NpcId, *Spec)) * Count;
	if (Price > static_cast<int64>(Inventory->GetMoney()))
	{
		return EBSItemResult::TooPoor;
	}
	if (Inventory->RoomFor(ItemId) < Count)
	{
		return EBSItemResult::BagFull;
	}
	const int32 Cost = static_cast<int32>(Price);
	if (OutSilver)
	{
		*OutSilver = Cost;
	}
	Inventory->AddMoney(-Cost);
#if !UE_BUILD_SHIPPING && !BS_PUBLIC_BUILD
	if (TestStopInPurchase > 0 && --TestStopInPurchase == 0)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Items: the server ends in the middle of a purchase: %d silver taken, %d x %s not given (a test asked for it)"), Cost, Count, *ItemId.ToString());
		GLog->Flush();
		FPlatformMisc::RequestExitWithStatus(true, 0);
	}
#endif
	Inventory->AddItem(ItemId, Count, EBSItemWhy::Bought);
	Note(FString::Printf(TEXT("%s sells %d x %s for %d silver"), *NpcName(NpcId), Count, *Spec->Name, Cost));
	OnTraded.Broadcast(NpcId, ItemId, Count, Cost, true);
	return EBSItemResult::Done;
}

int32 UBSItemSubsystem::GetSellPrice(FName ItemId) const
{
	const FBSItemSpec* Spec = Items.Find(ItemId);
	if (!Spec || Spec->SellSilver <= 0) return 0;
	const int32 Rate = ABSGameState::Rule(this, TEXT("buyback"), 50);
	const int32 Base = Spec->SellSilver == Spec->PriceSilver || Rate == 50 ? Spec->SellSilver :
		(Rate ? FMath::Max(1, int32(int64(Spec->PriceSilver) * Rate / 100)) : 0);
	return BSWorldRuleMath::SellPrice(Base, ABSGameState::Rule(this, TEXT("vendor_sell_tax"), 0));
}

EBSItemResult UBSItemSubsystem::Sell(FName NpcId, int32 BagSlot, int32 Count)
{
	UBSInventoryComponent* Inventory = PlayerInventory.Get();
	if (CannotAskYet(GetWorld(), Inventory))
	{
		return EBSItemResult::Busy;
	}
	if (!IsVendor(NpcId) || !Inventory)
	{
		return EBSItemResult::NotAVendor;
	}
	if (Inventory->AsksServer())
	{
		// The count his window shows: "the whole stack" (none, or more than there is, as single player takes it) is the
		// stack he sees, so nothing that came into the slot after his click is sold with it.
		const TArray<FBSBagSlot>& Shown = Inventory->ReadSlots();
		const bool bShown = Shown.IsValidIndex(BagSlot) && Shown[BagSlot].Count > 0;
		const int32 Many = !bShown ? Count : (Count < 1 || Count > Shown[BagSlot].Count) ? Shown[BagSlot].Count : Count;
		return Inventory->AskOrBusy({ .Ask = UBSInventoryComponent::EAsk::Sell, .A = BagSlot, .B = Many, .Npc = NpcId, .Holds = bShown ? Shown[BagSlot].ItemId : NAME_None });
	}
	return SellFor(*Inventory, NpcId, BagSlot, Count);
}

EBSItemResult UBSItemSubsystem::SellFor(UBSInventoryComponent& Bag, FName NpcId, int32 BagSlot, int32 Count, int32* OutCount, int32* OutSilver)
{
	UBSInventoryComponent* Inventory = &Bag;
	if (!IsVendor(NpcId, Bag.GetOwner()))
	{
		return EBSItemResult::NotAVendor;
	}
	const TArray<FBSBagSlot>& Slots = Inventory->ReadSlots();
	if (!Slots.IsValidIndex(BagSlot) || Slots[BagSlot].ItemId.IsNone())
	{
		return EBSItemResult::Empty;
	}
	const FName ItemId = Slots[BagSlot].ItemId;
	const FBSItemSpec* Spec = Items.Find(ItemId);
	const int32 Each = GetSellPrice(ItemId);
	if (!Spec || Each <= 0)
	{
		return EBSItemResult::NotSellable;
	}
	const int32 Sold = (Count < 1 || Count > Slots[BagSlot].Count) ? Slots[BagSlot].Count : Count;
	const int64 Price = static_cast<int64>(Each) * Sold;
	if (!ABSGameState::PurseAllows(this, Inventory->GetMoney(), Price + Inventory->GetMoney()))
	{
		return EBSItemResult::NotSellable;   // (a purse can hold no more)
	}
	const int32 Paid = static_cast<int32>(Price);
	if (!Inventory->RemoveFromSlot(BagSlot, Sold))
	{
		return EBSItemResult::Empty;
	}
	if (OutCount)
	{
		*OutCount = Sold;
	}
	if (OutSilver)
	{
		*OutSilver = Paid;
	}
	Inventory->AddMoney(Paid);
	Note(FString::Printf(TEXT("%s buys %d x %s for %d silver"), *NpcName(NpcId), Sold, *Spec->Name, Paid));
	OnTraded.Broadcast(NpcId, ItemId, Sold, Paid, false);
	return EBSItemResult::Done;
}

// ------------------------------------------------------------------------------------------------ a trainer

EBSItemResult UBSItemSubsystem::GetTrainerOffers(FName NpcId, TArray<FBSTrainerOffer>& OutOffers) const
{
	return GetTrainerOffersFor(GetPlayerUnit(), NpcId, OutOffers);
}

EBSItemResult UBSItemSubsystem::GetTrainerOffersFor(const UBSCombatComponent* Unit, FName NpcId, TArray<FBSTrainerOffer>& OutOffers) const
{
	OutOffers.Reset();
	const FName* Teaches = Trainers.Find(NpcId);
	if (!Teaches || !Unit)
	{
		return EBSItemResult::NotATrainer;
	}
	if (*Teaches != Unit->GetClassId())
	{
		return EBSItemResult::OtherClass;
	}
	TArray<FBSSkillView> Views;
	Unit->GetSkillViews(Views);
	Views.Sort([](const FBSSkillView& A, const FBSSkillView& B) { return A.Spec.Slot < B.Spec.Slot; });
	const FBSSkillTree* Tree = Unit->GetTree();
	for (const FBSSkillView& View : Views)
	{
		// The class's own four; the tree's skills come below with the tree's other nodes, and a racial ability is no trainer's.
		if (View.Spec.bRacial || (Tree && Tree->FindNode(View.Spec.Id) && !Tree->FindNode(View.Spec.Id)->bInGame))
		{
			continue;
		}
		FBSTrainerOffer Offer;
		Offer.SkillId = View.Spec.Id;
		Offer.IconOf = View.Spec.Id;
		Offer.Name = View.Spec.Name;
		Offer.Does = View.Spec.Does;
		Offer.Slot = View.Spec.Slot;
		Offer.Level = View.Spec.LearnedAtLevel;
		Offer.CostSilver = 0;
		Offer.State = View.bKnown ? EBSTrainState::Known : Unit->GetLevel() >= View.Spec.LearnedAtLevel ? EBSTrainState::CanLearn : EBSTrainState::LevelTooLow;
		OutOffers.Add(Offer);
	}
	// His race's ability and trait (task skills-001, part 2): held from level 1, taught by nobody, shown here as known.
	if (const FBSRaceSpec* Race = Unit->GetRace())
	{
		if (!Race->Ability.Id.IsNone())
		{
			FBSTrainerOffer Offer;
			Offer.SkillId = Race->Ability.Id;
			Offer.IconOf = Race->Ability.Id;
			Offer.Name = Race->Ability.Name;
			// BSFMT puts each data text in the player's language (a composed line has no translation of its own).
			Offer.Does = Race->TraitName.IsEmpty() ? Race->Ability.Does
				: BSFMT("{Does} Trait of the race, {Trait}: {TraitDoes}", { TEXT("Does"), Race->Ability.Does }, { TEXT("Trait"), Race->TraitName },
					{ TEXT("TraitDoes"), Race->TraitDoes });
			Offer.Slot = Race->Ability.Slot;
			Offer.Level = 1;
			Offer.Kind = FName(TEXT("race"));
			Offer.BranchName = Race->Name;
			Offer.State = EBSTrainState::Known;
			OutOffers.Add(Offer);
		}
	}
	// The tree (design/skill_trees.json, task skills-001): by level, from 3 to 10, for silver; the two talents of the
	// choice at level 6 side by side.
	if (Tree)
	{
		for (const FBSTreeNode& Node : Tree->Nodes)
		{
			if (Node.bInGame)
			{
				continue;
			}
			FBSTrainerOffer Offer;
			Offer.SkillId = Node.Id;
			Offer.Name = Node.Name;
			Offer.Does = Node.Kind == EBSTreeNodeKind::Skill && !Node.Skill.Does.IsEmpty() ? Node.Skill.Does : Node.Does;
			Offer.Slot = Node.Kind == EBSTreeNodeKind::Skill ? Node.Skill.Slot : 0;
			Offer.Level = Node.Level;
			Offer.CostSilver = Node.CostSilver;
			Offer.Kind = Node.Kind == EBSTreeNodeKind::Skill ? FName(TEXT("skill")) : Node.Kind == EBSTreeNodeKind::Rank ? FName(TEXT("rank")) : FName(TEXT("talent"));
			Offer.Branch = Node.Branch;
			Offer.BranchName = Node.Branch.IsNone() ? FString() : Tree->BranchName(Node.Branch);
			Offer.Choice = Node.Choice;
			Offer.IconOf = Node.Kind == EBSTreeNodeKind::Skill ? Node.Id : Node.Kind == EBSTreeNodeKind::Rank ? Node.Of
				: Node.Changes.Num() > 0 ? Node.Changes[0].SkillId : Node.Empowers.Num() > 0 ? Node.Empowers[0].Next : NAME_None;
			switch (Unit->GetNodeState(Node.Id))
			{
			case EBSNodeState::Known: Offer.State = EBSTrainState::Known; break;
			case EBSNodeState::CanLearn: Offer.State = EBSTrainState::CanLearn; break;
			case EBSNodeState::NeedsFirst: Offer.State = EBSTrainState::NeedsFirst; break;
			case EBSNodeState::OtherBranch: Offer.State = EBSTrainState::OtherBranch; break;
			default: Offer.State = EBSTrainState::LevelTooLow; break;
			}
			OutOffers.Add(Offer);
		}
		OutOffers.StableSort([](const FBSTrainerOffer& A, const FBSTrainerOffer& B) { return A.Level < B.Level; });
	}
	return EBSItemResult::Done;
}

bool UBSItemSubsystem::GetUndoChoice(FName NpcId, int32& OutCostSilver, FString& OutBranchName, FName* OutBranchId) const
{
	const UBSCombatComponent* Unit = GetPlayerUnit();
	const bool bHasChoice = GetUndoChoiceFor(Unit, NpcId, OutCostSilver, OutBranchName);
	if (OutBranchId)
	{
		// The way the window's button stands for: a click on it undoes this way and no other (UndoChoice).
		*OutBranchId = bHasChoice ? Unit->GetBranch() : FName();
	}
	return bHasChoice;
}

bool UBSItemSubsystem::GetUndoChoiceFor(const UBSCombatComponent* Unit, FName NpcId, int32& OutCostSilver, FString& OutBranchName) const
{
	const FName* Teaches = Trainers.Find(NpcId);
	const FBSSkillTree* Tree = Unit ? Unit->GetTree() : nullptr;
	if (!Teaches || !Unit || *Teaches != Unit->GetClassId() || !Tree || Unit->GetBranch().IsNone())
	{
		return false;
	}
	OutCostSilver = Tree->BranchChangeSilver;
	OutBranchName = Tree->BranchName(Unit->GetBranch());
	return true;
}

EBSItemResult UBSItemSubsystem::UndoChoice(FName NpcId, FName ShownBranch)
{
	UBSCombatComponent* Unit = GetPlayerUnit();
	UBSInventoryComponent* Mine = PlayerInventory.Get();
	if (CannotAskYet(GetWorld(), Mine))
	{
		return EBSItemResult::Busy;
	}
	if (!Unit)
	{
		return EBSItemResult::NotATrainer;
	}
	// The way the button he clicked showed as chosen. (What he holds may have changed between that picture and this
	// click, online by the server's word: the click meant what the picture showed, so nothing else is undone.)
	const bool bOtherShown = !ShownBranch.IsNone() && !Unit->GetBranch().IsNone() && ShownBranch != Unit->GetBranch();
	if (Mine && Mine->AsksServer())
	{
		// Online, on a joined client: the trainer's own answer first, as single player says it; then the server is asked,
		// with the way his window shows as chosen (it undoes that choice, not one made meanwhile).
		const FName* Teaches = Trainers.Find(NpcId);
		if (!Teaches)
		{
			return EBSItemResult::NotATrainer;
		}
		if (*Teaches != Unit->GetClassId())
		{
			return EBSItemResult::OtherClass;
		}
		int32 Cost = 0;
		FString Branch;
		if (!GetUndoChoiceFor(Unit, NpcId, Cost, Branch))
		{
			return EBSItemResult::NoSuchItem;
		}
		if (bOtherShown)
		{
			return EBSItemResult::Changed;
		}
		return Mine->AskOrBusy({ .Ask = UBSInventoryComponent::EAsk::Undo, .Npc = NpcId, .Thing = ShownBranch.IsNone() ? Unit->GetBranch() : ShownBranch });
	}
	if (bOtherShown)
	{
		return EBSItemResult::Changed;
	}
	int32 Silver = 0;
	const EBSItemResult Result = UndoChoiceFor(*Unit, Mine, NpcId, &Silver);
	if (Result == EBSItemResult::Done)
	{
		OnChoiceUndone.Broadcast(NpcId, Silver);
	}
	return Result;
}

EBSItemResult UBSItemSubsystem::UndoChoiceFor(UBSCombatComponent& Learner, UBSInventoryComponent* Inventory, FName NpcId, int32* OutSilver)
{
	UBSCombatComponent* Unit = &Learner;
	const FName* Teaches = Trainers.Find(NpcId);
	if (!Teaches)
	{
		return EBSItemResult::NotATrainer;
	}
	if (*Teaches != Unit->GetClassId())
	{
		return EBSItemResult::OtherClass;
	}
	int32 Cost = 0;
	FString Branch;
	if (!GetUndoChoiceFor(Unit, NpcId, Cost, Branch))
	{
		return EBSItemResult::NoSuchItem;
	}
	if (Cost > 0 && (!Inventory || !Inventory->AddMoney(-Cost)))
	{
		return EBSItemResult::TooPoor;
	}
	const int32 Forgotten = Unit->ForgetChoice();
	if (Forgotten <= 0)
	{
		// Nothing was undone (the judge's read, 3 Dec 2026): the silver goes back.
		if (Cost > 0 && Inventory)
		{
			Inventory->AddMoney(Cost);
		}
		return EBSItemResult::NoSuchItem;
	}
	Note(FString::Printf(TEXT("%s undoes %s's choice of %s for %d silver: %d talents forgotten"), *NpcName(NpcId), *Unit->GetUnitName(), *Branch, Cost, Forgotten));
	AskSave(TEXT("a choice was undone"));
	if (OutSilver)
	{
		*OutSilver = Cost;
	}
	return EBSItemResult::Done;
}

EBSItemResult UBSItemSubsystem::Learn(FName NpcId, FName SkillId)
{
	UBSCombatComponent* Unit = GetPlayerUnit();
	UBSInventoryComponent* Mine = PlayerInventory.Get();
	if (CannotAskYet(GetWorld(), Mine))
	{
		return EBSItemResult::Busy;
	}
	if (!Unit)
	{
		return EBSItemResult::NotATrainer;
	}
	if (Mine && Mine->AsksServer())
	{
		TArray<FBSTrainerOffer> Offers;
		const EBSItemResult Can = GetTrainerOffersFor(Unit, NpcId, Offers);
		if (Can != EBSItemResult::Done)
		{
			return Can;
		}
		if (SkillId.IsNone())
		{
			// Online, none asks the server for everything, and that is LearnAll's: here it is no skill, said after the
			// trainer's own answer as single player says it (LearnFor finds no such offer).
			return EBSItemResult::NoSuchItem;
		}
		return Mine->AskOrBusy({ UBSInventoryComponent::EAsk::Learn, 0, 0, NpcId, SkillId });
	}
	return LearnFor(*Unit, Mine, NpcId, SkillId);
}

EBSItemResult UBSItemSubsystem::LearnFor(UBSCombatComponent& Learner, UBSInventoryComponent* Inventory, FName NpcId, FName SkillId)
{
	TArray<FBSTrainerOffer> Offers;
	const EBSItemResult Can = GetTrainerOffersFor(&Learner, NpcId, Offers);
	if (Can != EBSItemResult::Done)
	{
		return Can;
	}
	UBSCombatComponent* Unit = &Learner;
	const FBSTrainerOffer* Offer = Offers.FindByPredicate([SkillId](const FBSTrainerOffer& Each) { return Each.SkillId == SkillId; });
	if (!Offer)
	{
		return EBSItemResult::NoSuchItem;
	}
	if (Offer->State == EBSTrainState::Known)
	{
		return EBSItemResult::AlreadyKnown;
	}
	if (Offer->State == EBSTrainState::LevelTooLow)
	{
		return EBSItemResult::LevelTooLow;
	}
	if (Offer->State == EBSTrainState::NeedsFirst)
	{
		return EBSItemResult::NeedsFirst;
	}
	if (Offer->State == EBSTrainState::OtherBranch)
	{
		return EBSItemResult::OtherBranch;
	}
	if (Offer->CostSilver > 0 && (!Inventory || !Inventory->AddMoney(-Offer->CostSilver)))
	{
		return EBSItemResult::TooPoor;
	}
	if (!Unit->TeachSkill(SkillId))
	{
		// Not taught after all (the judge's read, 3 Dec 2026): the silver goes back.
		if (Offer->CostSilver > 0 && Inventory)
		{
			Inventory->AddMoney(Offer->CostSilver);
		}
		return EBSItemResult::AlreadyKnown;
	}
	Note(FString::Printf(TEXT("%s teaches %s %s (%s, slot %d) for %d silver"), *NpcName(NpcId), *Unit->GetUnitName(), *Offer->Name, *Offer->Kind.ToString(), Offer->Slot, Offer->CostSilver));
	AskSave(TEXT("a skill was learned"));
	return EBSItemResult::Done;
}

int32 UBSItemSubsystem::LearnAll(FName NpcId)
{
	UBSCombatComponent* Unit = GetPlayerUnit();
	UBSInventoryComponent* Mine = PlayerInventory.Get();
	if (!Unit || CannotAskYet(GetWorld(), Mine))
	{
		return 0;
	}
	if (Mine && Mine->AsksServer())
	{
		TArray<FBSTrainerOffer> Offers;
		GetTrainerOffersFor(Unit, NpcId, Offers);
		// (As the server will: everything he can learn now but the choice at level 6, which is the player's own.)
		const int32 Ready = Offers.FilterByPredicate([](const FBSTrainerOffer& Offer) { return Offer.State == EBSTrainState::CanLearn && Offer.Choice.IsNone(); }).Num();
		return Ready > 0 && Mine->AskOrBusy({ UBSInventoryComponent::EAsk::Learn, 0, 0, NpcId, NAME_None }) == EBSItemResult::Done ? Ready : 0;
	}
	return LearnAllFor(*Unit, Mine, NpcId);
}

int32 UBSItemSubsystem::LearnAllFor(UBSCombatComponent& Unit, UBSInventoryComponent* Inventory, FName NpcId)
{
	TArray<FBSTrainerOffer> Offers;
	int32 Taught = 0;
	if (GetTrainerOffersFor(&Unit, NpcId, Offers) == EBSItemResult::Done)
	{
		for (const FBSTrainerOffer& Offer : Offers)
		{
			// The choice at level 6 is the player's own: "learn all" never makes it.
			Taught += (Offer.State == EBSTrainState::CanLearn && Offer.Choice.IsNone() && LearnFor(Unit, Inventory, NpcId, Offer.SkillId) == EBSItemResult::Done) ? 1 : 0;
		}
	}
	return Taught;
}

// ------------------------------------------------------------------------------------------------ the save's section

void UBSItemSubsystem::WriteSection(FJsonObject& Out) const
{
	if (const UBSInventoryComponent* Inventory = PlayerInventory.Get())
	{
		Inventory->WriteSave(Out);
	}
	else if (PendingSave.IsValid())
	{
		// Read and never put back (the hero never came): keep what the file had.
		Out.Values = PendingSave->Values;
	}
}

bool UBSItemSubsystem::ReadSavedArmour(TArray<FName>& OutFour) const
{
	OutFour.Reset();
#if BS_ITEMS_HAVE_SAVE
	const UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this);
	TSharedPtr<FJsonObject> Section;
	// The section is this subsystem's own (FBSCombatSaveSection), its words the inventory's (WriteSave).
	if (!Save || !Save->HasSlot() || !Save->ReadSectionOfSlot(TEXT("combat"), Section) || !Section.IsValid()
		|| !UBSInventoryComponent::ReadSavedArmour(*Section, OutFour))
	{
		return false;
	}
	for (FName& ItemId : OutFour)
	{
		// (An id the game no longer knows shows that place bare: reading the save changes or pays for such a thing.)
		ItemId = (!ItemId.IsNone() && FindItem(ItemId)) ? ItemId : NAME_None;
	}
	return true;
#else
	return false;
#endif
}

void UBSItemSubsystem::ReadSection(const FJsonObject& In)
{
	if (UBSInventoryComponent* Inventory = PlayerInventory.Get())
	{
		Inventory->ReadSave(In);
	}
	else
	{
		PendingSave = MakeShared<FJsonObject>(In);
	}
}

void UBSItemSubsystem::ResetSection()
{
	PendingSave.Reset();
	if (UBSInventoryComponent* Inventory = PlayerInventory.Get())
	{
		Inventory->ResetState();
	}
}
