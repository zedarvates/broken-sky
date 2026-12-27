// The interface's bridge to combat (Source/BrokenSky/Combat): what the unit frames, the action bar, the cast bar,
// floating numbers, creatures' name plates and the chat's Combat tab take from it. Everything here reads combat's
// getters and binds its delegates; nothing here changes combat's files.

#include "BSUISubsystem.h"
#include "BSText.h"
#include "BSSaveSubsystem.h"
#include "BSChatSubsystem.h"
#include "BSCombatComponent.h"
#include "BSCombatSettings.h"
#include "BSCombatSubsystem.h"
#include "BSDemonSubsystem.h"
#include "BSHeroCharacter.h"
#include "BSUISettings.h"
#include "BSUIStyle.h"
#include "BrokenSky.h"

namespace
{
	FString UpperFirst(const FString& Text)
	{
		FString Result = Text;
		if (Result.Len() > 0)
		{
			Result[0] = FChar::ToUpper(Result[0]);
		}
		return Result;
	}
}

void UBSUISubsystem::BindCombat()
{
	BindInventory();
	// The subsystem's delegates, once: they fire for every unit.
	if (!BoundCombat.IsValid())
	{
		if (UBSCombatSubsystem* Combat = UBSCombatSubsystem::Get(this))
		{
			Combat->OnDamage.AddDynamic(this, &UBSUISubsystem::HandleDamage);
			Combat->OnHeal.AddDynamic(this, &UBSUISubsystem::HandleHeal);
			Combat->OnUnitDied.AddDynamic(this, &UBSUISubsystem::HandleUnitDied);
			Combat->OnUnitRevived.AddDynamic(this, &UBSUISubsystem::HandleUnitRevived);
			BoundCombat = Combat;
		}
	}
	UBSCombatSubsystem* Combat = BoundCombat.Get();
	if (!Combat)
	{
		return;
	}

	// The player's own component, whenever it is a new one (asked every frame, so no event can be missed).
	UBSCombatComponent* Player = Combat->GetPlayerCombat();
	if (Player == BoundPlayerCombat.Get())
	{
		return;
	}
	if (UBSCombatComponent* Old = BoundPlayerCombat.Get())
	{
		Old->OnTargetChanged.RemoveDynamic(this, &UBSUISubsystem::HandleCombatTargetChanged);
		Old->OnCastStarted.RemoveDynamic(this, &UBSUISubsystem::HandleCastStarted);
		Old->OnCastEnded.RemoveDynamic(this, &UBSUISubsystem::HandleCastEnded);
		Old->OnExperienceGained.RemoveDynamic(this, &UBSUISubsystem::HandleExperience);
		Old->OnLootReceived.RemoveDynamic(this, &UBSUISubsystem::HandleLoot);
		Old->OnSkillRefused.RemoveDynamic(this, &UBSUISubsystem::HandleSkillRefused);
	}
	BoundPlayerCombat = Player;
	if (Player)
	{
		Player->OnTargetChanged.AddDynamic(this, &UBSUISubsystem::HandleCombatTargetChanged);
		Player->OnCastStarted.AddDynamic(this, &UBSUISubsystem::HandleCastStarted);
		Player->OnCastEnded.AddDynamic(this, &UBSUISubsystem::HandleCastEnded);
		Player->OnExperienceGained.AddDynamic(this, &UBSUISubsystem::HandleExperience);
		Player->OnLootReceived.AddDynamic(this, &UBSUISubsystem::HandleLoot);
		Player->OnSkillRefused.AddDynamic(this, &UBSUISubsystem::HandleSkillRefused);
		LastKnownLevel = Player->GetLevel();
		bPlayerWasDead = Player->IsDead();
		// What it targets already is the target.
		if (UBSCombatComponent* Aimed = Player->GetTarget())
		{
			TargetActor = Aimed->GetOwner();
			Model.TargetSince = Model.Now;
		}
		UE_LOG(LogBrokenSky, Display, TEXT("Interface: bound to combat: %s, level %d, %.0f health"), *Player->GetUnitName(), Player->GetLevel(), Player->GetMaxHealth());
	}
}

void UBSUISubsystem::UnbindCombat()
{
	if (UBSCombatSubsystem* Combat = BoundCombat.Get())
	{
		Combat->OnDamage.RemoveDynamic(this, &UBSUISubsystem::HandleDamage);
		Combat->OnHeal.RemoveDynamic(this, &UBSUISubsystem::HandleHeal);
		Combat->OnUnitDied.RemoveDynamic(this, &UBSUISubsystem::HandleUnitDied);
		Combat->OnUnitRevived.RemoveDynamic(this, &UBSUISubsystem::HandleUnitRevived);
	}
	if (UBSCombatComponent* Old = BoundPlayerCombat.Get())
	{
		Old->OnTargetChanged.RemoveDynamic(this, &UBSUISubsystem::HandleCombatTargetChanged);
		Old->OnCastStarted.RemoveDynamic(this, &UBSUISubsystem::HandleCastStarted);
		Old->OnCastEnded.RemoveDynamic(this, &UBSUISubsystem::HandleCastEnded);
		Old->OnExperienceGained.RemoveDynamic(this, &UBSUISubsystem::HandleExperience);
		Old->OnLootReceived.RemoveDynamic(this, &UBSUISubsystem::HandleLoot);
		Old->OnSkillRefused.RemoveDynamic(this, &UBSUISubsystem::HandleSkillRefused);
	}
	BoundCombat.Reset();
	BoundPlayerCombat.Reset();
}

EBSUnitRelation UBSUISubsystem::RelationOf(const UBSCombatComponent* Unit) const
{
	if (!Unit)
	{
		return EBSUnitRelation::Neutral;
	}
	if (Unit->IsDead())
	{
		return EBSUnitRelation::Dead;
	}
	const UBSCombatComponent* Player = BoundPlayerCombat.Get();
	if (Player && Player->IsHostileTo(Unit))
	{
		// A beast that leaves heroes alone is yellow until it fights; one that attacks is red.
		const FBSCreatureSpec* Creature = Unit->GetCreatureSpec();
		const bool bCalm = Unit->GetFaction() == EBSFaction::Neutral
			|| (Creature && (Creature->Behaviour == EBSCreatureBehaviour::Passive || Creature->Behaviour == EBSCreatureBehaviour::Skittish));
		return (bCalm && !Unit->IsInCombat()) ? EBSUnitRelation::Neutral : EBSUnitRelation::Hostile;
	}
	return Unit->GetFaction() == EBSFaction::Heroes ? EBSUnitRelation::Player : EBSUnitRelation::Neutral;
}

bool UBSUISubsystem::ReadCombatUnit(const AActor* Unit, const UBSCombatComponent* Combat, FBSUIUnitState& OutState) const
{
	if (!Combat)
	{
		return false;
	}
	OutState.bValid = true;
	OutState.Name = Combat->GetUnitName();
	OutState.Level = Combat->GetLevel();
	OutState.MaxHealth = FMath::Max(Combat->GetMaxHealth(), 1.f);
	OutState.Health = FMath::Clamp(Combat->GetHealth(), 0.f, OutState.MaxHealth);
	OutState.bDead = Combat->IsDead();
	OutState.bHasResource = Combat->HasResource();
	OutState.Resource = Combat->GetResource();
	OutState.MaxResource = FMath::Max(Combat->GetMaxResource(), 1.f);
	OutState.Relation = RelationOf(Combat);
	OutState.bCasting = Combat->IsCasting() && !Combat->IsDead();
	OutState.CastShare = Combat->GetCastShare();
	OutState.CastName = Combat->GetCastSkillName();

	const IBSNameplateUnit* Plated = Cast<IBSNameplateUnit>(Unit);
	if (const FBSHeroIdentity* Who = Plated ? Plated->GetHeroIdentity() : nullptr)
	{
		// A hero's name is its identity's: combat may have met the hero before it was named.
		if (!Who->Name.IsEmpty())
		{
			OutState.Name = Who->Name;
		}
		OutState.ClassName = ClassDisplayName(Combat->GetClassId());
		OutState.Portrait = PortraitFor(Who->RaceId, Who->bFemale);
		const FName* Token = UBSUISettings::Get()->ResourceTokenByClass.Find(Combat->GetClassId());
		OutState.ResourceToken = Token ? *Token : FName(TEXT("focus"));
	}
	else if (const FBSCreatureSpec* Creature = Combat->GetCreatureSpec())
	{
		// Only exact matches from the board paintings. The board's generic hunt
		// fallback would give every other creature the face of a boar.
		static const TMap<FName, FName> Portraits = {
			{ TEXT("cr_furrow_boar"), TEXT("notice_boar") },
			{ TEXT("cr_cliff_wyrmling"), TEXT("notice_wyrm") },
			{ TEXT("cr_shade_lizard"), TEXT("notice_lizard") },
			{ TEXT("cr_driftstone"), TEXT("notice_driftstone") },
			{ TEXT("cr_greater_driftstone"), TEXT("notice_driftstone") },
			{ TEXT("cr_wild_rift_strider"), TEXT("notice_strider") },
			{ TEXT("cr_rimcutter_chiseler"), TEXT("notice_rimcutter") }
		};
		OutState.ClassName = UpperFirst(Creature->Kind.ToString());
		OutState.Portrait = Style.IsValid() ? Style->Portrait(Creature->Id, NAME_None) : FName(NAME_None);
		if (OutState.Portrait.IsNone())
		{
			const FName* Picture = Portraits.Find(Creature->Id);
			OutState.Portrait = Picture && Style && Style->HasPicture(*Picture) ? *Picture : UBSUISettings::Get()->CreaturePortrait;
		}
	}
	return true;
}

FString UBSUISubsystem::SkillNameOf(const UBSCombatComponent* User, FName SkillId) const
{
	if (!User || SkillId.IsNone())
	{
		return FString();
	}
	TArray<FBSSkillView> Views;
	User->GetSkillViews(Views);
	for (const FBSSkillView& View : Views)
	{
		if (View.Spec.Id == SkillId)
		{
			return View.Spec.Name;
		}
	}
	if (const FBSCreatureSpec* Creature = User->GetCreatureSpec())
	{
		if (Creature->Attack.Id == SkillId)
		{
			return Creature->Attack.Name;
		}
	}
	// A rank or a talent of his tree ("Hew, rank 2", "Iron Patience"): it is no skill of its own, so only the tree knows its
	// name. Without this, "You have learned" showed the node's id (skills-001, the trainer's window at level 10).
	if (const FBSSkillTree* Tree = User->GetTree())
	{
		if (const FBSTreeNode* Node = Tree->FindNode(SkillId))
		{
			return Node->Name;
		}
	}
	return FString();
}

FString UBSUISubsystem::ItemName(FName ItemId) const
{
	if (const FBSUIItem* Item = Bag.FindItem(ItemId))
	{
		return Item->Name;
	}
	// Not in the design's list: the id itself, readable.
	FString Text = ItemId.ToString();
	Text.RemoveFromStart(TEXT("it_"));
	return UpperFirst(Text.Replace(TEXT("_"), TEXT(" ")));
}

void UBSUISubsystem::UpdateFromCombat()
{
	UBSCombatComponent* Player = BoundPlayerCombat.Get();
	if (!Player)
	{
		return;
	}
	// The action bar: what the player's layout puts in each place, as it stands this frame (BSUIActionBar.cpp).
	UpdateActionBar(Player);

	// A level set from outside an experience gain (a test, a load) is taken quietly; a gain says so itself.
	LastKnownLevel = Player->GetLevel();

	const int32 ForNext = Player->GetExperienceForNextLevel();
	Model.Experience = ForNext > 0 ? FMath::Clamp(static_cast<float>(Player->GetExperience()) / static_cast<float>(ForNext), 0.f, 1.f) : 0.f;

	// Dead: a toast that counts down to standing up again, and where. One toast for the whole wait (design point 14,
	// 3 Dec 2026: shown again each 0.6 s, it faded in and dropped down again each time, a blink at every second):
	// shown once at death and held until he stands again; only its line, the countdown, changes.
	if (Player->IsDead())
	{
		const UBSCombatSubsystem* Combat = BoundCombat.Get();
		if (!bPlayerWasDead)
		{
			bPlayerWasDead = true;
			RevivePlace.Reset();
			if (Combat)
			{
				Combat->FindRevivePoint(Player->GetUnitLocation(), RevivePlace);
				// Combat explains itself in brackets when no place of the design is near; the toast keeps the place.
				int32 Bracket = INDEX_NONE;
				if (RevivePlace.FindChar(TEXT('('), Bracket))
				{
					RevivePlace = RevivePlace.Left(Bracket).TrimEnd();
				}
				RevivePlace.RemoveFromStart(TEXT("where the hero began"));
				if (RevivePlace.IsEmpty())
				{
					RevivePlace = BSLOC("where you set out");
				}
			}
			UE_LOG(LogBrokenSky, Display, TEXT("Interface: the death toast says 'You stand again %s%s' (hero at %.0f, %.0f)"),
				RevivePlace.StartsWith(TEXT("where")) ? TEXT("") : TEXT("at "), *RevivePlace, Player->GetUnitLocation().X, Player->GetUnitLocation().Y);
		}
		const float Left = FMath::Max(Player->GetReviveDelay() - Player->GetSecondsDead(), 0.f);
		const bool bNamed = !RevivePlace.StartsWith(TEXT("where"));
		const FString Line = bNamed ? BSFMT("You stand again at {Place} in {Seconds} s", { TEXT("Place"), RevivePlace }, { TEXT("Seconds"), FMath::CeilToInt32(Left) })
			: BSFMT("You stand again {Place} in {Seconds} s", { TEXT("Place"), RevivePlace }, { TEXT("Seconds"), FMath::CeilToInt32(Left) });
		if (!bToastHeld)
		{
			ShowToast(BSLOC("You have died"), Line, TEXT("icon_ui_inn"), 1.f);
			bToastHeld = true;
		}
		// Held: it stands as long as he lies dead (its time is kept ahead of its age), and other toasts wait for it.
		Model.ToastLine = Line;
		Model.ToastSeconds = FMath::Max(Model.ToastSeconds, static_cast<float>(Model.Now - Model.ToastStart) + 1.f);
	}
	else
	{
		bPlayerWasDead = false;
		if (bToastHeld)
		{
			// He stands again: the toast closes (HandleUnitRevived has begun its fade) and what waited follows.
			bToastHeld = false;
			Model.ToastSeconds = FMath::Min(Model.ToastSeconds, static_cast<float>(Model.Now - Model.ToastStart) + 0.4f);
		}
	}
}

void UBSUISubsystem::AddCombatPlates(const FVector& Origin, float Reach, const AActor* Target)
{
	const UBSCombatSubsystem* Combat = BoundCombat.Get();
	if (!Combat)
	{
		return;
	}
	const UBSUISettings* Config = UBSUISettings::Get();
	const UBSCombatComponent* Player = BoundPlayerCombat.Get();
	// (demon-001: the demon burns away as he dies; his name goes with the last of him, not over the bare stone.)
	// His plate goes by what this machine draws of him alone, targeted or not: the dead units' timer is for the others
	// (it took an untargeted demon's name away while his body still burnt, and a new target brought it back).
	const UBSDemonSubsystem* Demon = UBSDemonSubsystem::Get(this);
	const AActor* DemonBody = Demon ? Demon->GetDemonBody() : nullptr;
	TArray<UBSCombatComponent*> CombatUnits;
	Combat->GetUnits(CombatUnits);
	for (const UBSCombatComponent* Unit : CombatUnits)
	{
		AActor* Owner = Unit ? Unit->GetOwner() : nullptr;
		if (!Owner || Unit == Player)
		{
			continue;
		}
		// (How far it is comes first: most units of the zone are far away, and that is the cheapest question.)
		const bool bIsTarget = Owner == Target;
		const float Distance = static_cast<float>(FVector::Dist(Origin, Unit->GetUnitLocation()));
		if (Distance > (bIsTarget ? Reach : Config->NameplateFadeEnd))
		{
			continue;
		}
		// Heroes have their plates already (the AI players' subsystem, the player's own setting); a unit that
		// speaks for itself does too. Both implement IBSNameplateUnit.
		if (Owner->Implements<UBSNameplateUnit>())
		{
			continue;
		}
		if (Owner == DemonBody ? !Demon->IsBodyShown() : (Unit->IsDead() && !bIsTarget && Unit->GetSecondsDead() > Config->DeadPlateSeconds))
		{
			continue;
		}
		FBSUIPlate Plate;
		Plate.Info.Name = Unit->GetUnitName();
		Plate.Info.Level = Unit->GetLevel();
		Plate.Info.Relation = RelationOf(Unit);
		Plate.Info.WorldLocation = Unit->GetPlateLocation();
		Plate.Info.Health = Unit->GetHealth();
		Plate.Info.MaxHealth = Unit->GetMaxHealth();
		// The bar shows on a creature that is hurt, fought or the target.
		Plate.Info.bShowHealth = !Unit->IsDead() && (bIsTarget || Unit->IsInCombat() || Unit->GetHealth() < Unit->GetMaxHealth());
		if (Unit->IsEvading())
		{
			Plate.Info.SubLine = BSLOC("Evading");
		}
		else if (Unit->IsCasting() && !Unit->IsDead() && !Unit->GetCastSkillName().IsEmpty())
		{
			// What it is about to do stands under its name for as long as it shows it (the boar's Tusk Rush).
			Plate.Info.SubLine = Unit->GetCastSkillName();
		}
		Plate.Actor = Owner;
		Plate.Distance = Distance;
		Plate.bIsTarget = bIsTarget;
		Model.Plates.Add(MoveTemp(Plate));
	}
}

// ---------------------------------------------------------------------------------------------- what combat says

void UBSUISubsystem::HandleCombatTargetChanged(UBSCombatComponent* Unit, UBSCombatComponent* NewTarget)
{
	if (bSettingTarget)
	{
		return;
	}
	AActor* Owner = NewTarget ? NewTarget->GetOwner() : nullptr;
	if (TargetActor.Get() != Owner)
	{
		TargetActor = Owner;
		Model.TargetSince = Model.Now;
	}
}

void UBSUISubsystem::HandleCastStarted(UBSCombatComponent* Unit, FName SkillId, float Seconds)
{
	// An instant skill has no bar.
	if (!Unit || Seconds <= 0.05f)
	{
		return;
	}
	FString Name = Unit->GetCastSkillName();
	if (Name.IsEmpty())
	{
		Name = SkillNameOf(Unit, SkillId);
	}
	StartCast(Name, Seconds);
	bCastFromCombat = true;
}

void UBSUISubsystem::HandleCastEnded(UBSCombatComponent* Unit, FName SkillId, bool bCompleted)
{
	if (bCastFromCombat)
	{
		EndCast(!bCompleted);
		bCastFromCombat = false;
	}
}

void UBSUISubsystem::HandleDamage(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId, bool bKilled)
{
	const UBSCombatComponent* Player = BoundPlayerCombat.Get();
	if (!Player || !Target || (Source != Player && Target != Player))
	{
		return;   // a fight between others: no numbers, no lines
	}
	const int32 Whole = FMath::Max(FMath::RoundToInt32(Amount), 0);
	const FString Skill = SkillNameOf(Source, SkillId);
	const bool bLog = UBSUISettings::Get()->bCombatLog;
	if (Target == Player)
	{
		AddFloatingNumber(Target->GetOwner(), Whole, EBSFloatingText::Taken);
		if (bLog)
		{
			FString Line;
			if (!Source)
			{
				Line = Skill.IsEmpty() ? BSFMT("Something hits you for {Amount}.", { TEXT("Amount"), Whole })
					: BSFMT("Something's {Skill} hits you for {Amount}.", { TEXT("Skill"), Skill }, { TEXT("Amount"), Whole });
			}
			else
			{
				Line = Skill.IsEmpty() ? BSFMT("{Unit} hits you for {Amount}.", { TEXT("Unit"), Source->GetUnitName() }, { TEXT("Amount"), Whole })
					: BSFMT("{Unit}'s {Skill} hits you for {Amount}.", { TEXT("Unit"), Source->GetUnitName() }, { TEXT("Skill"), Skill }, { TEXT("Amount"), Whole });
			}
			AddChatLine(Line, TEXT("hit.taken"), true);
		}
	}
	else
	{
		AddFloatingNumber(Target->GetOwner(), Whole, EBSFloatingText::Dealt);
		if (bLog)
		{
			AddChatLine(Skill.IsEmpty() ? BSFMT("You hit {Unit} for {Amount}.", { TEXT("Unit"), Target->GetUnitName() }, { TEXT("Amount"), Whole })
				: BSFMT("Your {Skill} hits {Unit} for {Amount}.", { TEXT("Skill"), Skill }, { TEXT("Unit"), Target->GetUnitName() }, { TEXT("Amount"), Whole }), TEXT("chat.say"), true);
		}
	}
}

void UBSUISubsystem::HandleHeal(UBSCombatComponent* Source, UBSCombatComponent* Target, float Amount, FName SkillId)
{
	const UBSCombatComponent* Player = BoundPlayerCombat.Get();
	if (!Player || !Target || (Source != Player && Target != Player))
	{
		return;
	}
	const int32 Whole = FMath::Max(FMath::RoundToInt32(Amount), 0);
	if (Whole <= 0)
	{
		return;
	}
	AddFloatingNumber(Target->GetOwner(), Whole, EBSFloatingText::Heal);
	if (UBSUISettings::Get()->bCombatLog)
	{
		const FString Skill = SkillNameOf(Source, SkillId);
		FString Line;
		if (Source == Player)
		{
			if (Target == Player)
			{
				Line = Skill.IsEmpty() ? BSFMT("Your healing heals you for {Amount}.", { TEXT("Amount"), Whole })
					: BSFMT("Your {Skill} heals you for {Amount}.", { TEXT("Skill"), Skill }, { TEXT("Amount"), Whole });
			}
			else
			{
				Line = Skill.IsEmpty() ? BSFMT("Your healing heals {Unit} for {Amount}.", { TEXT("Unit"), Target->GetUnitName() }, { TEXT("Amount"), Whole })
					: BSFMT("Your {Skill} heals {Unit} for {Amount}.", { TEXT("Skill"), Skill }, { TEXT("Unit"), Target->GetUnitName() }, { TEXT("Amount"), Whole });
			}
		}
		else
		{
			Line = Source ? BSFMT("{Unit} heals you for {Amount}.", { TEXT("Unit"), Source->GetUnitName() }, { TEXT("Amount"), Whole })
				: BSFMT("Something heals you for {Amount}.", { TEXT("Amount"), Whole });
		}
		AddChatLine(Line, TEXT("hit.heal"), true);
	}
}

void UBSUISubsystem::HandleUnitDied(UBSCombatComponent* Unit, UBSCombatComponent* Killer)
{
	const UBSCombatComponent* Player = BoundPlayerCombat.Get();
	if (!Unit || !Player)
	{
		return;
	}
	if (Unit == Player)
	{
		AddChatLine(BSLOC("You have died."), TEXT("chat.error"), false);
		AddChatLine(Killer ? BSFMT("{Unit} kills you.", { TEXT("Unit"), Killer->GetUnitName() }) : FString(BSLOC("You die.")), TEXT("hit.taken"), true);
		// A dead hero casts nothing.
		if (Model.Cast.EndKind == 0)
		{
			EndCast(true);
			bCastFromCombat = false;
		}
	}
	else if (Killer == Player && UBSUISettings::Get()->bCombatLog)
	{
		AddChatLine(BSFMT("{Unit} dies.", { TEXT("Unit"), Unit->GetUnitName() }), TEXT("chat.say"), true);
	}
}

void UBSUISubsystem::HandleUnitRevived(UBSCombatComponent* Unit)
{
	if (Unit && Unit == BoundPlayerCombat.Get())
	{
		const bool bNamed = !RevivePlace.IsEmpty() && !RevivePlace.StartsWith(TEXT("where"));
		AddChatLine(bNamed ? BSFMT("You stand again at {Place}.", { TEXT("Place"), RevivePlace }) : FString(BSLOC("You stand again.")), TEXT("chat.system"), false);
		// The toast has said its piece: it is held no longer, and closes.
		bToastHeld = false;
		Model.ToastSeconds = FMath::Min(Model.ToastSeconds, static_cast<float>(Model.Now - Model.ToastStart) + 0.4f);
	}
}

void UBSUISubsystem::HandleExperience(UBSCombatComponent* Unit, int32 Amount, int32 Experience, int32 Level)
{
	if (!Unit || Unit != BoundPlayerCombat.Get())
	{
		return;
	}
	if (Amount > 0)
	{
		AddFloatingNumber(Unit->GetOwner(), Amount, EBSFloatingText::Experience);
		// A kill names its creature (board-001: what a kill teaches depends on the creature and its level).
		const FString& From = Unit->GetExperienceFrom();
		AddChatLine(From.IsEmpty() ? BSFMT("You gain {Amount} experience.", { TEXT("Amount"), Amount })
			: BSFMT("You gain {Amount} experience: {Creature}.", { TEXT("Amount"), Amount }, { TEXT("Creature"), From }), TEXT("chat.system"), false);
	}
	if (LastKnownLevel > 0 && Level > LastKnownLevel)
	{
		// The banner waits while a person's window is open (UpdateBanner); the sound, the chat's line and the help come at once.
		ShowLevelBanner(Level);
		PlaySound(TEXT("level_up"));
		ShowHelp(TEXT("level"), BSLOC("A new level. Your class trainer can teach you more: look for the anvil on the map."), 9.f);
		if (UBSSaveSubsystem* Save = UBSSaveSubsystem::Get(this))
		{
			Save->RequestSave(TEXT("a level gained"));
		}
		AddChatLine(BSFMT("You have reached level {Level}.", { TEXT("Level"), Level }), TEXT("chat.system"), false);
	}
	LastKnownLevel = Level;
}

void UBSUISubsystem::HandleLoot(UBSCombatComponent* Unit, FName ItemId, int32 Count)
{
	if (!Unit || Unit != BoundPlayerCombat.Get())
	{
		return;
	}
	if (Bag.GetSource())
	{
		return;   // the game's inventory takes loot itself; the line and the toast come with its OnItemAdded
	}
	// Into the bag, with the chat's line and a toast (BSUIWindows.cpp).
	GiveItem(ItemId, Count);
}

void UBSUISubsystem::HandleSkillRefused(UBSCombatComponent* Unit, FName SkillId, EBSSkillResult Reason)
{
	if (Unit && Unit == BoundPlayerCombat.Get())
	{
		ShowError(UpperFirst(FBSText::Tr(UBSCombatComponent::ResultText(Reason))));
	}
}

void UBSUISubsystem::LogCombatState() const
{
	const UBSCombatComponent* Player = BoundPlayerCombat.Get();
	if (!Player)
	{
		UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: combat: not bound (the bars read full, the slots are empty)"));
		return;
	}
	const UBSCombatComponent* Aimed = Player->GetTarget();
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: combat: %s level %d, %.0f/%.0f health, %s, experience %d of %d, auto-attack %d, casting %d, dead %d; combat's target %s"),
		*Player->GetUnitName(), Player->GetLevel(), Player->GetHealth(), Player->GetMaxHealth(), Player->HasResource() ? TEXT("has a resource") : TEXT("no resource"),
		Player->GetExperience(), Player->GetExperienceForNextLevel(), Player->IsAutoAttacking() ? 1 : 0, Player->IsCasting() ? 1 : 0, Player->IsDead() ? 1 : 0,
		Aimed ? *FString::Printf(TEXT("%s (%.0f/%.0f)"), *Aimed->GetUnitName(), Aimed->GetHealth(), Aimed->GetMaxHealth()) : TEXT("none"));
	FString Bar;
	for (int32 Index = 0; Index < Model.Slots.Num(); ++Index)
	{
		const FBSUIActionSlot& Slot = Model.Slots[Index];
		if (Slot.Icon.IsNone())
		{
			continue;
		}
		Bar += FString::Printf(TEXT("%s=%s%s%s%s%s "), *Slot.KeyLabel, *Slot.Icon.ToString(),
			Slot.CooldownLeft > 0.f ? *FString::Printf(TEXT(" cd %.1f/%.1f%s"), Slot.CooldownLeft, Slot.CooldownTotal, Slot.bGlobalCooldown ? TEXT(" global") : TEXT("")) : TEXT(""),
			Slot.bLocked ? TEXT(" locked") : (Slot.bUsable ? TEXT("") : TEXT(" greyed")), Slot.bOutOfRange ? TEXT(" out-of-range") : TEXT(""), Slot.bActive ? TEXT(" on") : TEXT(""));
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: action bar: %s"), Bar.IsEmpty() ? TEXT("empty") : *Bar);
	int32 Creatures = 0, WithBar = 0;
	for (const FBSUIPlate& Plate : Model.Plates)
	{
		if (Plate.AIPlayerId < 0 && Plate.Info.Relation != EBSUnitRelation::Player && Plate.Info.Relation != EBSUnitRelation::Party)
		{
			++Creatures;
			WithBar += Plate.Info.bShowHealth ? 1 : 0;
		}
	}
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: creatures' name plates %d, %d with a health bar; toast %s"), Creatures, WithBar,
		Model.Now - Model.ToastStart < Model.ToastSeconds ? *FString::Printf(TEXT("'%s: %s'"), *Model.ToastTitle, *Model.ToastLine) : TEXT("none"));
	// News in the middle: a level's banner behind a person's window, the toast clear of title rows.
	const FString Showing = GetBannerShowing();
	const FBox2f ToastBox = GetToastBox();
	UE_LOG(LogBrokenSky, Display, TEXT("BSUIState: banner %s; a level's banner %s; the toast's box %.0f,%.0f to %.0f,%.0f (%.0f, %.0f off its place)"),
		Showing.IsEmpty() ? TEXT("none") : *FString::Printf(TEXT("'%s'"), *Showing), HeldLevelBanner.bSet ? TEXT("waits for a person's window") : TEXT("none"),
		ToastBox.Min.X, ToastBox.Min.Y, ToastBox.Max.X, ToastBox.Max.Y, Model.ToastShift.X, Model.ToastShift.Y);
}

bool UBSUISubsystem::BuildSlotTooltip(int32 Index, FBSUITooltip& Out) const
{
	if (!Model.Slots.IsValidIndex(Index) || Model.Slots[Index].SkillId.IsNone() || !BuildSkillTooltip(Model.Slots[Index].SkillId, Out))
	{
		return false;
	}
	Out.Key = FName(*FString::Printf(TEXT("slot_%d"), Index));
	return true;
}
