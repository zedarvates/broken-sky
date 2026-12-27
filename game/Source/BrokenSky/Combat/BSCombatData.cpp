#include "BSCombatData.h"
#include "BSGameState.h"
#include "BSCombatSettings.h"
#include "BrokenSky.h"
#include "BSText.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

float FBSCreatureSpec::RuleScale(const UObject* Context, EBSCreatureStat Stat) const
{
	struct FRate { const TCHAR* Key; int32 Default; };
	// Indexed by EBSCreatureRank, then EBSCreatureStat. Read the current value at use time.
	static constexpr FRate Rates[][4] = {
		{ { TEXT("normal_hp"), 100 }, { TEXT("normal_damage"), 100 }, { TEXT("normal_xp"), 100 }, { TEXT("normal_loot"), 100 } },
		{ { TEXT("veteran_hp"), 150 }, { TEXT("veteran_damage"), 120 }, { TEXT("veteran_xp"), 150 }, { TEXT("veteran_loot"), 150 } },
		{ { TEXT("elite_hp"), 100 }, { TEXT("elite_damage"), 100 }, { TEXT("elite_xp"), 100 }, { TEXT("elite_loot"), 100 } },
		{ { TEXT("champion_hp"), 500 }, { TEXT("champion_damage"), 200 }, { TEXT("champion_xp"), 500 }, { TEXT("champion_loot"), 500 } },
		{ { TEXT("rare_hp"), 400 }, { TEXT("rare_damage"), 180 }, { TEXT("rare_xp"), 500 }, { TEXT("rare_loot"), 800 } },
		{ { TEXT("boss_hp"), 1500 }, { TEXT("boss_damage"), 300 }, { TEXT("boss_xp"), 1000 }, { TEXT("boss_loot"), 1000 } },
		{ { TEXT("world_boss_hp"), 500 }, { TEXT("world_boss_damage"), 200 }, { TEXT("world_boss_xp"), 500 }, { TEXT("world_boss_loot"), 300 } }
	};
	static_assert(UE_ARRAY_COUNT(Rates) == static_cast<int32>(EBSCreatureRank::WorldBoss) + 1);
	const FRate& Rate = Rates[static_cast<uint8>(Rank)][static_cast<uint8>(Stat)];
	return ABSGameState::Rule(Context, Rate.Key, Rate.Default) / 100.f;
}

namespace
{
	using FJsonPtr = TSharedPtr<FJsonObject>;
	using FJsonVal = TSharedPtr<FJsonValue>;

	FJsonPtr LoadObject(const FString& Path)
	{
		FString Text;
		FJsonPtr Root;
		if (FFileHelper::LoadFileToString(Text, *Path))
		{
			const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Text);
			FJsonSerializer::Deserialize(Reader, Root);
		}
		return Root;
	}

	float Number(const FJsonPtr& Object, const TCHAR* Key, float Default)
	{
		double Value = 0.0;
		return Object->TryGetNumberField(Key, Value) ? static_cast<float>(Value) : Default;
	}

	/** [min, max] or one number. */
	bool Range(const FJsonPtr& Object, const TCHAR* Key, float& OutMin, float& OutMax)
	{
		const FJsonVal Value = Object->TryGetField(Key);
		if (!Value.IsValid())
		{
			return false;
		}
		if (Value->Type == EJson::Array && Value->AsArray().Num() >= 2)
		{
			OutMin = static_cast<float>(Value->AsArray()[0]->AsNumber());
			OutMax = static_cast<float>(Value->AsArray()[1]->AsNumber());
			return true;
		}
		if (Value->Type == EJson::Number)
		{
			OutMin = OutMax = static_cast<float>(Value->AsNumber());
			return true;
		}
		return false;
	}

	FString DataPath(const FString& File)
	{
		return FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectContentDir(), UBSCombatSettings::Get()->DataFolder, File));
	}
}

FName FBSCombatData::ClipForSkill(const FString& Weapon, const FString& Animation, float Range, float CastTime, bool bChannel, bool bProjectile)
{
	// The seven clips the animation lane makes: Attack1H, Attack2H, Shoot, Cast, Channel (and Hit, Death, played elsewhere).
	if (bChannel)
	{
		return TEXT("Channel");
	}
	const bool bCaster = Weapon.Contains(TEXT("staff")) || Weapon.Contains(TEXT("rod"));
	if (Weapon.Contains(TEXT("bow")))
	{
		// A shot; the archer's leap back has no clip among the seven.
		return (bProjectile || Range > 600.f) ? FName(TEXT("Shoot")) : NAME_None;
	}
	// A charge and a dash end in a blow at the target: the design's words for Shield Rush ("charge, shield bash") and
	// Slip Step ("low dash"), the only two that say so. They play the one-handed blow, not the caster's gesture their
	// reach of 12 and 8 m would give them (the comb, 22 Nov 2026). A body without the clip plays nothing for them.
	if (!bCaster && !bProjectile && (Animation.Contains(TEXT("charge")) || Animation.Contains(TEXT("dash"))))
	{
		// A charge behind a shield (Shield Rush, "charge, shield bash") plays the knight's blow with the shield held up
		// in front of him (Attack1HShield, polish-002 item 11): the bare blow's free arm swung out and laid a tall shield
		// flat for a moment.
		return (Weapon.Contains(TEXT("shield")) && Animation.Contains(TEXT("shield"))) ? FName(TEXT("Attack1HShield")) : FName(TEXT("Attack1H"));
	}
	if (bProjectile || Range > 600.f || bCaster)
	{
		return TEXT("Cast");
	}
	// A spin round the hero (Turning Blades) has no clip of its own yet: the design's stand-in is the one-handed blow.
	if (Animation.Contains(TEXT("spin")))
	{
		return TEXT("Attack1H");
	}
	// A blow round the hero with no reach of its own (Shield Toll, "sword beaten on the shield", task skills-001): the
	// one-handed blow is the nearest of the seven until it has a clip of its own.
	if (Range <= 0.f && Animation.Contains(TEXT("beaten on the shield")))
	{
		return TEXT("Attack1H");
	}
	if (Range <= 0.f)
	{
		return NAME_None;   // a guard, a stance: nothing among the seven fits
	}
	if (Animation.Contains(TEXT("overhead")) || CastTime > 0.f)
	{
		return TEXT("Attack2H");
	}
	return TEXT("Attack1H");
}

void FBSCombatData::Load()
{
	const UBSCombatSettings* Settings = UBSCombatSettings::Get();
	Classes.Reset();
	Creatures.Reset();
	Trees.Reset();
	Races.Reset();
	SafePlaces.Reset();
	XpToNext.Reset();
	bTestData = false;

	LoadClasses(DataPath(Settings->ClassesFile));
	LoadTrees(DataPath(Settings->TreesFile));
	LoadRaces(DataPath(Settings->RacesFile));
	LoadCreatures(DataPath(Settings->CreaturesFile));
	LoadSafePlaces(DataPath(Settings->PlacesFile));
	LoadHeroClips(DataPath(Settings->HeroClipsFile));
	LoadBodyClips(DataPath(Settings->BodyClipsFile));
	if (Classes.Num() == 0 || Creatures.Num() == 0)
	{
		UE_LOG(LogBrokenSky, Warning, TEXT("Combat: %s%s not read from %s; TEST DATA stands in (run python Tools/AIPlayers/sync_data.py)"),
			Classes.Num() == 0 ? TEXT("classes.json ") : TEXT(""), Creatures.Num() == 0 ? TEXT("creatures.json") : TEXT(""), *DataPath(TEXT("")));
		AddTestData();
	}
	bLoaded = true;

	int32 Skills = 0;
	int32 NotBuilt = 0;
	for (const TPair<FName, FBSClassSpec>& Pair : Classes)
	{
		for (const FBSSkillSpec& Skill : Pair.Value.Skills)
		{
			++Skills;
			NotBuilt += Skill.bBuilt ? 0 : 1;
		}
	}
	int32 Camps = 0;
	int32 Fighters = 0;
	for (const TPair<FName, FBSCreatureSpec>& Pair : Creatures)
	{
		Camps += Pair.Value.Camps.Num();
		Fighters += Pair.Value.bHasAttack ? 1 : 0;
	}
	int32 Nodes = 0;
	for (const TPair<FName, FBSSkillTree>& Pair : Trees)
	{
		Nodes += Pair.Value.Nodes.Num();
	}
	UE_LOG(LogBrokenSky, Display, TEXT("Combat data%s: %d classes with %d skills (%d wait for a later stage), global cooldown %.1f s, max level %d; %d creature kinds (%d fight) in %d camps; %d safe places; hit times for %d clips; %d skill trees with %d nodes; %d races"),
		bTestData ? TEXT(" (TEST DATA)") : TEXT(""), Classes.Num(), Skills, NotBuilt, GlobalCooldown, MaxLevel, Creatures.Num(), Fighters, Camps, SafePlaces.Num(), ClipHitSeconds.Num(), Trees.Num(), Nodes, Races.Num());
}

FBSSkillSpec FBSCombatData::ReadSkill(const TSharedPtr<FJsonObject>& SkillObject, const FString& Weapon)
{
	FBSSkillSpec Skill;
	FString Word;
	if (SkillObject->TryGetStringField(TEXT("id"), Word)) { Skill.Id = FName(*Word); }
	SkillObject->TryGetStringField(TEXT("name"), Skill.Name);
	SkillObject->TryGetStringField(TEXT("does"), Skill.Does);
	if (SkillObject->TryGetStringField(TEXT("damage_kind"), Word)) { Skill.DamageKind = Word.TrimStartAndEnd().ToLower(); }
	Skill.Slot = FMath::RoundToInt32(Number(SkillObject, TEXT("slot"), 1.f));
	Skill.LearnedAtLevel = FMath::RoundToInt32(Number(SkillObject, TEXT("learned_at_level"), Number(SkillObject, TEXT("level"), 1.f)));
	Skill.Range = Number(SkillObject, TEXT("range_cm"), 0.f);
	Skill.MinRange = Number(SkillObject, TEXT("min_range_cm"), 0.f);
	Skill.CastTime = Number(SkillObject, TEXT("cast_time_s"), 0.f);
	Skill.Cooldown = Number(SkillObject, TEXT("cooldown_s"), 0.f);
	Skill.ProjectileSpeed = Number(SkillObject, TEXT("projectile_speed_cm_s"), 0.f);

	FString Target;
	SkillObject->TryGetStringField(TEXT("target"), Target);
	if (Target == TEXT("self")) { Skill.Target = EBSSkillTarget::Self; }
	else if (Target == TEXT("self_area")) { Skill.Target = EBSSkillTarget::SelfArea; }
	// "arc" is the design's later word for the fan that is there under "cone" (skill_trees.json, the build list's step 3).
	else if (Target == TEXT("cone") || Target == TEXT("arc")) { Skill.Target = EBSSkillTarget::Cone; }
	else if (Target == TEXT("ground")) { Skill.Target = EBSSkillTarget::Ground; }
	else if (Target == TEXT("ally_or_self")) { Skill.Target = EBSSkillTarget::AllyOrSelf; }
	else if (Target == TEXT("line")) { Skill.Target = EBSSkillTarget::Line; }
	else { Skill.Target = EBSSkillTarget::Enemy; }

	bool bChannel = false;
	const FJsonPtr* Power = nullptr;
	if (SkillObject->TryGetObjectField(TEXT("power"), Power))
	{
		SetSkillFields(Skill, *Power);
		(*Power)->TryGetBoolField(TEXT("channel"), bChannel);
		Skill.LeadIn = FMath::Clamp(Number(*Power, TEXT("lead_in_s"), 0.f), 0.f, Skill.CastTime);
	}
	Skill.bChannel = bChannel;
	// A skill aimed at an enemy with a least range is a charge: the unit runs to its target (Shield Rush).
	Skill.bCharge = Skill.Target == EBSSkillTarget::Enemy && Skill.MinRange > 0.f && !Skill.bDashThrough && Skill.ProjectileSpeed <= 0.f;
	// Every kind of skill the design has is done now: a hit, a heal, a guard, a charge, a dash, an area, a cone,
	// a circle on the ground, a shell of absorbed damage, a channel, a line.
	Skill.bBuilt = true;

	Skill.NoTarget = ReadNoTarget(SkillObject, Skill.Target);

	FString Animation;
	SkillObject->TryGetStringField(TEXT("animation"), Animation);
	Skill.Clip = ClipForSkill(Weapon, Animation, Skill.Range, Skill.CastTime, bChannel, Skill.ProjectileSpeed > 0.f);
	// The return stroke belongs to the second hit. Low Cut and Slip Step have one hit each.
	if (Skill.Id == TEXT("sk_twin_cut")) { Skill.Clip = TEXT("Attack1HTwin"); }
	if (Skill.Id == TEXT("sk_stand_fast")) { Skill.Clip = TEXT("StandFast"); }
	if (Skill.Id == TEXT("sk_leap_back")) { Skill.Clip = TEXT("LeapBack"); }
	// Drawn Shot ("full draw, release"): the bow is held at the full draw through the cast (polish-002, item 6). High
	// Volley's cast keeps Shoot: its arrows are shot high, and ShootHeld aims level.
	if (Weapon.Contains(TEXT("bow")) && Animation.Contains(TEXT("full draw")))
	{
		Skill.CastClip = TEXT("ShootHeld");
	}
	return Skill;
}

int32 FBSCombatData::SetSkillFields(FBSSkillSpec& Skill, const TSharedPtr<FJsonObject>& Object)
{
	// Each field the design names is set; one it does not name keeps its value (skill_trees.json, "order_of_changes").
	if (!Object.IsValid())
	{
		return 0;
	}
	int32 Count = 0;
	auto Take = [&Object, &Count](const TCHAR* Key, float& Field)
	{
		double Value = 0.0;
		if (Object->TryGetNumberField(Key, Value))
		{
			Field = static_cast<float>(Value);
			++Count;
		}
	};
	if (Range(Object, TEXT("damage"), Skill.DamageMin, Skill.DamageMax)) { ++Count; }
	if (Range(Object, TEXT("heal"), Skill.HealMin, Skill.HealMax)) { ++Count; }
	float Hits = static_cast<float>(Skill.Hits);
	Take(TEXT("hits"), Hits);
	Skill.Hits = FMath::Max(1, FMath::RoundToInt32(Hits));
	Take(TEXT("stun_s"), Skill.StunSeconds);
	Take(TEXT("root_s"), Skill.RootSeconds);
	Take(TEXT("slow"), Skill.Slow);
	Take(TEXT("slow_s"), Skill.SlowSeconds);
	Take(TEXT("damage_taken_multiplier"), Skill.DamageTakenMultiplier);
	Take(TEXT("duration_s"), Skill.BuffSeconds);
	Take(TEXT("radius_cm"), Skill.Radius);
	Take(TEXT("cone_deg"), Skill.ConeDegrees);
	float Most = static_cast<float>(Skill.MaxTargets);
	Take(TEXT("max_targets"), Most);
	Skill.MaxTargets = FMath::RoundToInt32(Most);
	Take(TEXT("knockback_cm"), Skill.Knockback);
	Take(TEXT("absorb"), Skill.Absorb);
	Take(TEXT("move_cm"), Skill.MoveDistance);
	if (Object->HasTypedField<EJson::String>(TEXT("move")))
	{
		Skill.bDashThrough = true;
		++Count;
	}
	Take(TEXT("heal_per_s"), Skill.HealPerSecond);
	Take(TEXT("damage_per_s"), Skill.DamagePerSecond);
	// The trees' own fields, and the top-level ones a talent may change.
	Take(TEXT("cast_time_s"), Skill.CastTime);
	Take(TEXT("cooldown_s"), Skill.Cooldown);
	Take(TEXT("range_cm"), Skill.Range);
	Take(TEXT("crit_chance_add"), Skill.CritChanceAdd);
	Take(TEXT("width_cm"), Skill.LineWidth);
	Take(TEXT("linger_damage_per_s"), Skill.LingerDamagePerSecond);
	Take(TEXT("linger_s"), Skill.LingerSeconds);
	Take(TEXT("target_damage_taken_multiplier"), Skill.TargetDamageTakenMultiplier);
	Take(TEXT("self_damage_taken_multiplier"), Skill.SelfDamageTakenMultiplier);
	Take(TEXT("self_guard_s"), Skill.SelfGuardSeconds);
	Take(TEXT("heal_at_end"), Skill.HealAtEnd);
	Take(TEXT("heal_share_of_max"), Skill.HealShareOfMax);
	Take(TEXT("absorb_share_of_max"), Skill.AbsorbShareOfMax);
	Take(TEXT("damage_done_multiplier"), Skill.DamageDoneMultiplier);
	bool bYes = false;
	if (Object->TryGetBoolField(TEXT("arrives_at_once"), bYes)) { Skill.bArrivesAtOnce = bYes; ++Count; }
	if (Object->TryGetBoolField(TEXT("frees_holds"), bYes)) { Skill.bFreesHolds = bYes; ++Count; }
	return Count;
}

void FBSCombatData::LoadClasses(const FString& Path)
{
	const FJsonPtr Root = LoadObject(Path);
	if (!Root.IsValid())
	{
		return;
	}
	GlobalCooldown = Number(Root, TEXT("global_cooldown_s"), 1.f);
	const FJsonPtr* Levels = nullptr;
	if (Root->TryGetObjectField(TEXT("levels"), Levels))
	{
		MaxLevel = FMath::RoundToInt32(Number(*Levels, TEXT("max_level"), 10.f));
		HealthAtLevel1 = Number(*Levels, TEXT("health_at_level_1"), 100.f);
		HealthPerLevel = Number(*Levels, TEXT("health_per_level"), 20.f);
		PowerPerLevel = Number(*Levels, TEXT("power_per_level"), 0.08f);
		const TArray<FJsonVal>* Table = nullptr;
		if ((*Levels)->TryGetArrayField(TEXT("xp_to_next"), Table))
		{
			for (const FJsonVal& Item : *Table)
			{
				XpToNext.Add(FMath::RoundToInt32(Item->AsNumber()));
			}
		}
		const FJsonPtr* Kill = nullptr;
		if ((*Levels)->TryGetObjectField(TEXT("kill_xp"), Kill))
		{
			KillAbovePerLevel = Number(*Kill, TEXT("above_per_level"), KillAbovePerLevel);
			KillAboveMostLevels = FMath::RoundToInt32(Number(*Kill, TEXT("above_most_levels"), static_cast<float>(KillAboveMostLevels)));
			KillBelowZeroAt = FMath::Max(Number(*Kill, TEXT("below_zero_at"), KillBelowZeroAt), 1.f);
		}
	}

	const TArray<FJsonVal>* List = nullptr;
	if (!Root->TryGetArrayField(TEXT("classes"), List))
	{
		return;
	}
	for (const FJsonVal& Item : *List)
	{
		if (!Item.IsValid() || Item->Type != EJson::Object)
		{
			continue;
		}
		const FJsonPtr Object = Item->AsObject();
		FBSClassSpec Class;
		FString Id;
		if (!Object->TryGetStringField(TEXT("id"), Id))
		{
			continue;
		}
		Class.Id = FName(*Id);
		Object->TryGetStringField(TEXT("name"), Class.Name);
		Object->TryGetStringField(TEXT("weapon"), Class.Weapon);
		Class.HealthBonus = Number(Object, TEXT("health_bonus"), 0.f);

		const TArray<FJsonVal>* Skills = nullptr;
		if (Object->TryGetArrayField(TEXT("skills"), Skills))
		{
			for (const FJsonVal& SkillValue : *Skills)
			{
				if (!SkillValue.IsValid() || SkillValue->Type != EJson::Object)
				{
					continue;
				}
				const FBSSkillSpec Skill = ReadSkill(SkillValue->AsObject(), Class.Weapon);
				Class.Skills.Add(Skill);
			}
		}
		Class.Skills.Sort([](const FBSSkillSpec& A, const FBSSkillSpec& B) { return A.Slot < B.Slot; });
		Classes.Add(Class.Id, Class);
	}
}

EBSNoTarget FBSCombatData::ReadNoTarget(const TSharedPtr<FJsonObject>& SkillObject, EBSSkillTarget Target)
{
	// The design's word (aim.with_no_target); without one, what the skill's kind of aim does in classic aiming.
	FString Word;
	const TSharedPtr<FJsonObject>* Aim = nullptr;
	if (SkillObject.IsValid() && SkillObject->TryGetObjectField(TEXT("aim"), Aim))
	{
		(*Aim)->TryGetStringField(TEXT("with_no_target"), Word);
	}
	if (Word == TEXT("free_swing")) { return EBSNoTarget::FreeSwing; }
	if (Word == TEXT("ahead")) { return EBSNoTarget::Ahead; }
	if (Word == TEXT("self")) { return EBSNoTarget::OnSelf; }
	if (Word == TEXT("own_feet")) { return EBSNoTarget::OwnFeet; }
	if (Word == TEXT("none_needed")) { return EBSNoTarget::NoneNeeded; }
	if (Word == TEXT("refuse")) { return EBSNoTarget::Refuse; }
	switch (Target)
	{
	case EBSSkillTarget::Enemy: return EBSNoTarget::Refuse;
	case EBSSkillTarget::AllyOrSelf: return EBSNoTarget::OnSelf;
	case EBSSkillTarget::Ground: return EBSNoTarget::OwnFeet;
	default: return EBSNoTarget::NoneNeeded;
	}
}

void FBSCombatData::LoadTrees(const FString& Path)
{
	const FJsonPtr Root = LoadObject(Path);
	if (!Root.IsValid())
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Combat: no skill trees at %s; the heroes have their four skills (run python Tools/AIPlayers/sync_data.py)"), *Path);
		return;
	}
	int32 ChangeSilver = 10;
	const FJsonPtr* Rules = nullptr;
	if (Root->TryGetObjectField(TEXT("rules"), Rules))
	{
		ChangeSilver = FMath::RoundToInt32(Number(*Rules, TEXT("branch_change_silver"), 10.f));
	}
	const TArray<FJsonVal>* List = nullptr;
	if (!Root->TryGetArrayField(TEXT("classes"), List))
	{
		return;
	}
	auto Names = [](const FJsonPtr& Object, const TCHAR* Key)
	{
		TArray<FName> Out;
		const TArray<FJsonVal>* Array = nullptr;
		if (Object->TryGetArrayField(Key, Array))
		{
			for (const FJsonVal& Value : *Array)
			{
				FString Word;
				if (Value.IsValid() && Value->TryGetString(Word) && !Word.IsEmpty())
				{
					Out.Add(FName(*Word));
				}
			}
		}
		return Out;
	};
	auto Word = [](const FJsonPtr& Object, const TCHAR* Key)
	{
		FString Text;
		return (Object->TryGetStringField(Key, Text) && !Text.IsEmpty()) ? FName(*Text) : FName();
	};
	for (const FJsonVal& Item : *List)
	{
		if (!Item.IsValid() || Item->Type != EJson::Object)
		{
			continue;
		}
		const FJsonPtr Object = Item->AsObject();
		FBSSkillTree Tree;
		Tree.ClassId = Word(Object, TEXT("id"));
		const FBSClassSpec* Class = Classes.Find(Tree.ClassId);
		if (Tree.ClassId.IsNone() || !Class)
		{
			UE_LOG(LogBrokenSky, Warning, TEXT("Combat: a skill tree for %s, a class classes.json does not have; left out"), *Tree.ClassId.ToString());
			continue;
		}
		Tree.BranchChangeSilver = ChangeSilver;
		const TArray<FJsonVal>* Branches = nullptr;
		if (Object->TryGetArrayField(TEXT("branches"), Branches))
		{
			for (const FJsonVal& Branch : *Branches)
			{
				if (Branch.IsValid() && Branch->Type == EJson::Object)
				{
					FString Name;
					Branch->AsObject()->TryGetStringField(TEXT("name"), Name);
					Tree.Branches.Add(TPair<FName, FString>(Word(Branch->AsObject(), TEXT("id")), Name));
				}
			}
		}
		const TArray<FJsonVal>* Nodes = nullptr;
		if (!Object->TryGetArrayField(TEXT("nodes"), Nodes))
		{
			continue;
		}
		for (const FJsonVal& NodeValue : *Nodes)
		{
			if (!NodeValue.IsValid() || NodeValue->Type != EJson::Object)
			{
				continue;
			}
			const FJsonPtr NodeObject = NodeValue->AsObject();
			FBSTreeNode Node;
			Node.Id = Word(NodeObject, TEXT("id"));
			NodeObject->TryGetStringField(TEXT("name"), Node.Name);
			NodeObject->TryGetStringField(TEXT("does"), Node.Does);
			FString Kind;
			NodeObject->TryGetStringField(TEXT("kind"), Kind);
			Node.Kind = Kind == TEXT("rank") ? EBSTreeNodeKind::Rank : Kind == TEXT("talent") ? EBSTreeNodeKind::Talent : EBSTreeNodeKind::Skill;
			FString Status;
			NodeObject->TryGetStringField(TEXT("status"), Status);
			Node.bInGame = Status == TEXT("in the game");
			Node.Level = FMath::RoundToInt32(Number(NodeObject, TEXT("level"), 1.f));
			Node.CostSilver = FMath::RoundToInt32(Number(NodeObject, TEXT("cost_silver"), 0.f));
			Node.Requires = Names(NodeObject, TEXT("requires"));
			Node.Branch = Word(NodeObject, TEXT("branch"));
			Node.Choice = Word(NodeObject, TEXT("choice"));
			if (Node.Kind == EBSTreeNodeKind::Skill && !Node.bInGame)
			{
				Node.Skill = ReadSkill(NodeObject, Class->Weapon);
				Node.Skill.LearnedAtLevel = Node.Level;
			}
			else if (Node.Kind == EBSTreeNodeKind::Skill)
			{
				// One of the class's own four: the tree says what it does with no target in mixed aiming.
				if (FBSClassSpec* Own = Classes.Find(Tree.ClassId))
				{
					if (FBSSkillSpec* Skill = Own->Skills.FindByPredicate([&Node](const FBSSkillSpec& Each) { return Each.Id == Node.Id; }))
					{
						Skill->NoTarget = ReadNoTarget(NodeObject, Skill->Target);
					}
				}
			}
			if (Node.Kind == EBSTreeNodeKind::Rank)
			{
				Node.Of = Word(NodeObject, TEXT("of"));
				const FJsonPtr* Power = nullptr;
				if (NodeObject->TryGetObjectField(TEXT("power"), Power))
				{
					Node.Set = *Power;
				}
			}
			const TArray<FJsonVal>* Changes = nullptr;
			if (NodeObject->TryGetArrayField(TEXT("changes"), Changes))
			{
				for (const FJsonVal& ChangeValue : *Changes)
				{
					const FJsonPtr* Set = nullptr;
					if (ChangeValue.IsValid() && ChangeValue->Type == EJson::Object && ChangeValue->AsObject()->TryGetObjectField(TEXT("set"), Set))
					{
						FBSSkillChange Change;
						Change.SkillId = Word(ChangeValue->AsObject(), TEXT("skill"));
						Change.Set = *Set;
						Node.Changes.Add(Change);
					}
				}
			}
			const FJsonPtr* Empower = nullptr;
			if (NodeObject->TryGetObjectField(TEXT("empower"), Empower))
			{
				FBSEmpowerRule Rule;
				Rule.After = Word(*Empower, TEXT("after"));
				Rule.Next = Word(*Empower, TEXT("next"));
				Rule.WithinSeconds = Number(*Empower, TEXT("within_s"), 4.f);
				Rule.CastTime = Number(*Empower, TEXT("cast_time_s"), -1.f);
				Rule.DamageMultiplier = Number(*Empower, TEXT("damage_multiplier"), 1.f);
				Node.Empowers.Add(Rule);
			}
			const FJsonPtr* Unit = nullptr;
			if (NodeObject->TryGetObjectField(TEXT("unit"), Unit))
			{
				Node.HealthBonusAdd = Number(*Unit, TEXT("health_bonus_add"), 0.f);
			}
			if (!Node.Id.IsNone())
			{
				Tree.Nodes.Add(MoveTemp(Node));
			}
		}
		Trees.Add(Tree.ClassId, MoveTemp(Tree));
	}
}

void FBSCombatData::LoadRaces(const FString& Path)
{
	const FJsonPtr Root = LoadObject(Path);
	const TArray<FJsonVal>* List = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("races"), List))
	{
		UE_LOG(LogBrokenSky, Display, TEXT("Combat: no races at %s; no hero has a racial ability or trait (run python Tools/AIPlayers/sync_data.py)"), *Path);
		return;
	}
	for (const FJsonVal& Item : *List)
	{
		if (!Item.IsValid() || Item->Type != EJson::Object)
		{
			continue;
		}
		const FJsonPtr Object = Item->AsObject();
		FBSRaceSpec Race;
		FString Id;
		if (!Object->TryGetStringField(TEXT("id"), Id) || Id.IsEmpty())
		{
			continue;
		}
		Race.Id = FName(*Id);
		Object->TryGetStringField(TEXT("name"), Race.Name);
		Object->TryGetStringField(TEXT("plural"), Race.Plural);
		Object->TryGetBoolField(TEXT("playable"), Race.bPlayable);
		const FJsonPtr* Ability = nullptr;
		if (Object->TryGetObjectField(TEXT("ability"), Ability))
		{
			Race.Ability = ReadSkill(*Ability, FString());
			Race.Ability.bRacial = true;
			Race.Ability.LearnedAtLevel = 1;
			Race.Ability.Slot = UBSCombatSettings::Get()->RacialSlot;
			FString Clip;
			if ((*Ability)->TryGetStringField(TEXT("clip"), Clip))
			{
				Race.Ability.Clip = Clip.IsEmpty() || Clip == TEXT("none") ? NAME_None : FName(*Clip);   // a stand-in of the seven, named by the design
			}
		}
		const FJsonPtr* Trait = nullptr;
		if (Object->TryGetObjectField(TEXT("trait"), Trait))
		{
			FString Word;
			if ((*Trait)->TryGetStringField(TEXT("id"), Word)) { Race.TraitId = FName(*Word); }
			(*Trait)->TryGetStringField(TEXT("name"), Race.TraitName);
			(*Trait)->TryGetStringField(TEXT("does"), Race.TraitDoes);
			Race.TraitCritChance = Number(*Trait, TEXT("crit_chance_add"), 0.f);
			Race.TraitHoldsShorter = Number(*Trait, TEXT("holds_shorter"), 0.f);
			Race.TraitHealingTaken = Number(*Trait, TEXT("healing_taken_add"), 0.f);
			Race.TraitHealth = Number(*Trait, TEXT("health_bonus_add"), 0.f);
			Race.TraitDamageTakenLess = Number(*Trait, TEXT("damage_taken_less"), 0.f);
			Race.TraitRegen = Number(*Trait, TEXT("regen_add"), 0.f);
		}
		Races.Add(Race.Id, Race);
	}
}

const FBSRaceSpec* FBSCombatData::FindRace(FName RaceId) const
{
	if (const FBSRaceSpec* Found = Races.Find(RaceId))
	{
		return Found;
	}
	// "Light Elf", "light elf" and "light_elf" are one race; "War Pig" and "warpig" too.
	const FString Plain = RaceId.ToString().ToLower().Replace(TEXT(" "), TEXT("")).Replace(TEXT("_"), TEXT(""));
	for (const TPair<FName, FBSRaceSpec>& Pair : Races)
	{
		if (Pair.Key.ToString().ToLower().Replace(TEXT("_"), TEXT("")) == Plain)
		{
			return &Pair.Value;
		}
	}
	return nullptr;
}

void FBSCombatData::LoadCreatures(const FString& Path)
{
	const FJsonPtr Root = LoadObject(Path);
	const TArray<FJsonVal>* List = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("creatures"), List))
	{
		return;
	}
	Abilities.Reset();
	const TArray<FJsonVal>* AbilityList = nullptr;
	if (Root->TryGetArrayField(TEXT("abilities"), AbilityList))
	{
		for (const FJsonVal& Item : *AbilityList)
		{
			FString Id;
			if (Item.IsValid() && Item->Type == EJson::Object && Item->AsObject()->TryGetStringField(TEXT("id"), Id))
			{
				FBSAbilitySpec Ability;
				Ability.Id = FName(*Id);
				Item->AsObject()->TryGetStringField(TEXT("name"), Ability.Name);
				Ability.TellSeconds = Number(Item->AsObject(), TEXT("tell_s"), 0.8f);
				Abilities.Add(Ability.Id, Ability);
			}
		}
	}
	TMap<FName, FString> Groups;
	for (const FJsonVal& Item : *List)
	{
		if (!Item.IsValid() || Item->Type != EJson::Object)
		{
			continue;
		}
		const FJsonPtr Object = Item->AsObject();
		FBSCreatureSpec Creature;
		FString Word;
		if (!Object->TryGetStringField(TEXT("id"), Word))
		{
			continue;
		}
		Creature.Id = FName(*Word);
		Object->TryGetStringField(TEXT("name"), Creature.Name);
		if (Object->TryGetStringField(TEXT("kind"), Word)) { Creature.Kind = FName(*Word); }
		if (Object->TryGetStringField(TEXT("behaviour"), Word))
		{
			if (Word == TEXT("hostile")) { Creature.Behaviour = EBSCreatureBehaviour::Hostile; }
			else if (Word == TEXT("territorial")) { Creature.Behaviour = EBSCreatureBehaviour::Territorial; }
			else if (Word == TEXT("skittish")) { Creature.Behaviour = EBSCreatureBehaviour::Skittish; }
			else { Creature.Behaviour = EBSCreatureBehaviour::Passive; }
		}
		Creature.Level = FMath::RoundToInt32(Number(Object, TEXT("level"), 1.f));
		Creature.Health = Number(Object, TEXT("health"), 50.f);
		Creature.AggroRadius = Number(Object, TEXT("aggro_radius_cm"), 0.f);
		Creature.WarnRadius = Number(Object, TEXT("warn_radius_cm"), 0.f);
		Creature.Leash = Number(Object, TEXT("leash_cm"), 3500.f);
		Creature.RespawnSeconds = Number(Object, TEXT("respawn_s"), 60.f);
		Creature.Experience = FMath::RoundToInt32(Number(Object, TEXT("xp"), 0.f));
		Object->TryGetBoolField(TEXT("attackable"), Creature.bAttackable);
		Object->TryGetBoolField(TEXT("attackable_by_creatures"), Creature.bPrey);
		Object->TryGetBoolField(TEXT("ambush"), Creature.bAmbush);
		Object->TryGetBoolField(TEXT("named"), Creature.bNamed);
		bool bElite = false;
		if (Object->TryGetBoolField(TEXT("elite"), bElite) && bElite)
		{
			Creature.Rank = EBSCreatureRank::Elite;
		}
		Object->TryGetBoolField(TEXT("spares_prey"), Creature.bSparesPrey);
		Object->TryGetBoolField(TEXT("howls"), Creature.bHowls);
		const FJsonPtr* PerLevel = nullptr;
		if (Object->TryGetObjectField(TEXT("per_level"), PerLevel))
		{
			Creature.HealthPerLevel = Number(*PerLevel, TEXT("health"), 0.f);
			Creature.DamagePerLevel = Number(*PerLevel, TEXT("damage"), 0.f);
			Creature.ExperiencePerLevel = Number(*PerLevel, TEXT("xp"), 0.f);
		}
		Creature.WatchRadius = Number(Object, TEXT("watch_radius_cm"), 0.f);
		Creature.FleeRadius = Number(Object, TEXT("flee_radius_cm"), 0.f);
		Creature.BackRoom = Number(Object, TEXT("back_room_cm"), 0.f);
		if (Object->TryGetStringField(TEXT("group"), Word))
		{
			Creature.bHerd = Word.StartsWith(TEXT("herd"));
			Creature.bFlock = Word.StartsWith(TEXT("flock"));
			Creature.bPairs = Word.StartsWith(TEXT("pairs"));
			Creature.bPack = Word.StartsWith(TEXT("pack"));
			Groups.Add(Creature.Id, Word);
		}

		const FJsonPtr* Speeds = nullptr;
		if (Object->TryGetObjectField(TEXT("speeds"), Speeds))
		{
			Creature.WalkSpeed = Number(*Speeds, TEXT("walk_cm_s"), 150.f);
			Creature.RunSpeed = Number(*Speeds, TEXT("run_cm_s"), 600.f);
		}

		const FJsonPtr* Attack = nullptr;
		if (Object->TryGetObjectField(TEXT("attack"), Attack))
		{
			Creature.bHasAttack = true;
			const TArray<FJsonVal>* Named = nullptr;
			if ((*Attack)->TryGetArrayField(TEXT("abilities"), Named))
			{
				for (const FJsonVal& Name : *Named)
				{
					if (Name.IsValid() && Name->Type == EJson::String)
					{
						Creature.Abilities.Add(FName(*Name->AsString()));
					}
				}
			}
			FBSSkillSpec& Skill = Creature.Attack;
			Skill.Id = TEXT("attack");
			Skill.Name = BSLOC("Attack");
			Skill.Slot = 1;
			Skill.Target = EBSSkillTarget::Enemy;
			Range(*Attack, TEXT("damage"), Skill.DamageMin, Skill.DamageMax);
			Skill.Cooldown = Number(*Attack, TEXT("interval_s"), 2.f);
			Skill.Range = Number(*Attack, TEXT("range_cm"), 220.f);
			// An attack from further than a lunge is thrown or shot.
			Skill.ProjectileSpeed = Skill.Range > 600.f ? 2500.f : 0.f;
			Skill.Clip = TEXT("Attack");
		}

		// Its drops.
		const auto ReadDrops = [&](const TSharedPtr<FJsonObject>& From, TArray<FBSDropSpec>& Into)
		{
			const TArray<FJsonVal>* Drops = nullptr;
			if (!From->TryGetArrayField(TEXT("drops"), Drops))
			{
				return;
			}
			for (const FJsonVal& DropValue : *Drops)
			{
				if (!DropValue.IsValid() || DropValue->Type != EJson::Object)
				{
					continue;
				}
				FBSDropSpec Drop;
				if (DropValue->AsObject()->TryGetStringField(TEXT("item"), Word))
				{
					Drop.Item = FName(*Word);
					Drop.Chance = Number(DropValue->AsObject(), TEXT("chance"), 1.f);
					float Low = 1.f;
					float High = 1.f;
					if (Range(DropValue->AsObject(), TEXT("count"), Low, High))
					{
						Drop.CountMin = FMath::RoundToInt32(Low);
						Drop.CountMax = FMath::RoundToInt32(High);
					}
					Into.Add(Drop);
				}
			}
		};
		ReadDrops(Object, Creature.Drops);

		const TArray<FJsonVal>* Spawns = nullptr;
		if (Object->TryGetArrayField(TEXT("spawns"), Spawns))
		{
			for (const FJsonVal& SpawnValue : *Spawns)
			{
				if (!SpawnValue.IsValid() || SpawnValue->Type != EJson::Object)
				{
					continue;
				}
				const FJsonPtr Spawn = SpawnValue->AsObject();
				const TArray<FJsonVal>* Point = nullptr;
				if (!Spawn->TryGetArrayField(TEXT("cm"), Point) || Point->Num() < 2)
				{
					continue;
				}
				FBSCreatureCamp Camp;
				if (Spawn->TryGetStringField(TEXT("place"), Word)) { Camp.Place = FName(*Word); }
				Camp.Centre = FVector((*Point)[0]->AsNumber(), (*Point)[1]->AsNumber(), Point->Num() >= 3 ? (*Point)[2]->AsNumber() : 0.0);
				Camp.Radius = Number(Spawn, TEXT("radius_cm"), 1000.f);
				Camp.Count = FMath::Max(1, FMath::RoundToInt32(Number(Spawn, TEXT("count"), 1.f)));
				Camp.Level = FMath::Max(0, FMath::RoundToInt32(Number(Spawn, TEXT("level"), 0.f)));
				Creature.Camps.Add(Camp);
			}
		}
		Creatures.Add(Creature.Id, Creature);
	}

	// "follows the nearest Furrow Boar": the kind of that name is the one it trots after.
	const FString FollowsWords(TEXT("follows the nearest "));
	for (const TPair<FName, FString>& Group : Groups)
	{
		if (!Group.Value.StartsWith(FollowsWords))
		{
			continue;
		}
		const FString Leader = Group.Value.RightChop(FollowsWords.Len()).TrimStartAndEnd();
		for (const TPair<FName, FBSCreatureSpec>& Other : Creatures)
		{
			if (Other.Value.Name.Equals(Leader, ESearchCase::IgnoreCase))
			{
				Creatures[Group.Key].Follows = Other.Key;
				break;
			}
		}
	}
}

void FBSCombatData::LoadSafePlaces(const FString& Path)
{
	const FJsonPtr Root = LoadObject(Path);
	const TArray<FJsonVal>* List = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("places"), List))
	{
		return;
	}
	const TArray<FName>& Kinds = UBSCombatSettings::Get()->SafePlaceKinds;
	for (const FJsonVal& Item : *List)
	{
		if (!Item.IsValid() || Item->Type != EJson::Object)
		{
			continue;
		}
		const FJsonPtr Object = Item->AsObject();
		FString Kind;
		FString Id;
		const TArray<FJsonVal>* Point = nullptr;
		if (!Object->TryGetStringField(TEXT("kind"), Kind) || !Kinds.Contains(FName(*Kind)) || !Object->TryGetStringField(TEXT("id"), Id)
			|| !Object->TryGetArrayField(TEXT("cm"), Point) || Point->Num() < 2)
		{
			continue;
		}
		FBSSafePlace Place;
		Place.Id = FName(*Id);
		Object->TryGetStringField(TEXT("name"), Place.Name);
		Place.Pos = FVector((*Point)[0]->AsNumber(), (*Point)[1]->AsNumber(), 0.0);
		const TArray<FJsonVal>* Stand = nullptr;
		if (Object->TryGetArrayField(TEXT("stand_cm"), Stand) && Stand->Num() >= 2)
		{
			Place.Stand = FVector((*Stand)[0]->AsNumber(), (*Stand)[1]->AsNumber(), 0.0);
			double Yaw = 0.0;
			Object->TryGetNumberField(TEXT("stand_yaw"), Yaw);
			Place.StandYaw = static_cast<float>(Yaw);
			Place.bHasStand = true;
		}
		SafePlaces.Add(Place);
	}
}

void FBSCombatData::LoadBodyClips(const FString& Path)
{
	BodyClips.Reset();
	const FJsonPtr Root = LoadObject(Path);
	const FJsonPtr* Bodies = nullptr;
	if (!Root.IsValid() || !Root->TryGetObjectField(TEXT("mounts"), Bodies))
	{
		return;
	}
	for (const TPair<FString, FJsonVal> Pair : (*Bodies)->Values)
	{
		if (!Pair.Value.IsValid() || Pair.Value->Type != EJson::Object)
		{
			continue;
		}
		const FJsonPtr Body = Pair.Value->AsObject();
		FBSBodyClips Clips;
		const FJsonPtr* Names = nullptr;
		if (Body->TryGetObjectField(TEXT("creature_clips"), Names))
		{
			for (const TPair<FString, FJsonVal> Name : (*Names)->Values)
			{
				if (Name.Value.IsValid() && Name.Value->Type == EJson::String)
				{
					Clips.Names.Add(FName(*Name.Key), FName(*Name.Value->AsString()));
				}
			}
		}
		const TArray<FJsonVal>* List = nullptr;
		if (Body->TryGetArrayField(TEXT("clips"), List))
		{
			for (const FJsonVal& Item : *List)
			{
				FString ClipName;
				if (!Item.IsValid() || Item->Type != EJson::Object || !Item->AsObject()->TryGetStringField(TEXT("name"), ClipName))
				{
					continue;
				}
				const FJsonPtr Object = Item->AsObject();
				// A clip the game plays faster than it was made ("rate"): its length and its moments are the played ones.
				const float Rate = FMath::Max(Number(Object, TEXT("rate"), 1.f), 0.05f);
				if (!FMath::IsNearlyEqual(Rate, 1.f))
				{
					Clips.Rates.Add(FName(*ClipName), Rate);
				}
				Clips.Seconds.Add(FName(*ClipName), Number(Object, TEXT("seconds"), 0.f) / Rate);
				const FJsonPtr* Times = nullptr;
				if (Object->TryGetObjectField(TEXT("times"), Times))
				{
					for (const TPair<FString, FJsonVal> Time : (*Times)->Values)
					{
						if (Time.Value.IsValid() && Time.Value->Type == EJson::Number)
						{
							Clips.Times.Add(FName(*FString::Printf(TEXT("%s.%s"), *ClipName, *Time.Key)), static_cast<float>(Time.Value->AsNumber()) / Rate);
						}
					}
				}
				// A walk's start or stop: the ground covered by each frame.
				const TArray<FJsonVal>* Ground = nullptr;
				if (Object->TryGetArrayField(TEXT("ground_cm"), Ground) && Ground->Num() > 1)
				{
					TArray<float>& Way = Clips.Ground.Add(FName(*ClipName));
					for (const FJsonVal& Each : *Ground)
					{
						Way.Add(Each.IsValid() && Each->Type == EJson::Number ? static_cast<float>(Each->AsNumber()) : (Way.Num() ? Way.Last() : 0.f));
					}
					Clips.GroundFps = FMath::Max(Number(Object, TEXT("ground_fps"), Clips.GroundFps), 1.f);
				}
				const TArray<FJsonVal>* Aside = nullptr;
				if (Object->TryGetArrayField(TEXT("ground_side_cm"), Aside) && Aside->Num() > 1)
				{
					TArray<float>& Way = Clips.Side.Add(FName(*ClipName));
					for (const FJsonVal& Each : *Aside)
					{
						Way.Add(Each.IsValid() && Each->Type == EJson::Number ? static_cast<float>(Each->AsNumber()) : (Way.Num() ? Way.Last() : 0.f));
					}
				}
			}
		}
		// The feet that hold the floor: four bones a leg.
		const FJsonPtr* Feet = nullptr;
		if (Body->TryGetObjectField(TEXT("feet"), Feet))
		{
			Clips.ToeRestCm = Number(*Feet, TEXT("toe_rest_cm"), 0.f);
			const TArray<FJsonVal>* Legs = nullptr;
			if ((*Feet)->TryGetArrayField(TEXT("legs"), Legs))
			{
				for (const FJsonVal& Leg : *Legs)
				{
					const TArray<FJsonVal>* Four = nullptr;
					if (Leg.IsValid() && Leg->TryGetArray(Four) && Four->Num() == 4)
					{
						for (const FJsonVal& Each : *Four)
						{
							Clips.FeetBones.Add(Each.IsValid() ? FName(*Each->AsString()) : NAME_None);
						}
					}
				}
			}
		}
		BodyClips.Add(FName(*Pair.Key), MoveTemp(Clips));
	}
}

void FBSCombatData::LoadHeroClips(const FString& Path)
{
	ClipHitSeconds.Reset();
	ClipSeconds.Reset();
	ClipPieceKeys.Reset();
	const FJsonPtr Root = LoadObject(Path);
	const TArray<FJsonVal>* List = nullptr;
	if (!Root.IsValid() || !Root->TryGetArrayField(TEXT("clips"), List))
	{
		return;
	}
	for (const FJsonVal& Item : *List)
	{
		if (!Item.IsValid() || Item->Type != EJson::Object)
		{
			continue;
		}
		const FJsonPtr Object = Item->AsObject();
		FString Name;
		if (!Object->TryGetStringField(TEXT("name"), Name))
		{
			continue;
		}
		ClipSeconds.Add(FName(*Name), Number(Object, TEXT("seconds"), 0.f));
		const FJsonPtr* Times = nullptr;
		if (Object->TryGetObjectField(TEXT("times"), Times))
		{
			double Hit = 0.0;
			if ((*Times)->TryGetNumberField(TEXT("hit_s"), Hit) || (*Times)->TryGetNumberField(TEXT("down_s"), Hit))
			{
				ClipHitSeconds.Add(FName(*Name), static_cast<float>(Hit));
			}
		}
		// [seconds, qx, qy, qz, qw, x, y, z cm] per key, in the socket's own space as Unreal has it
		const FJsonPtr* Piece = nullptr;
		const TArray<FJsonVal>* Keys = nullptr;
		if (Object->TryGetObjectField(TEXT("piece_keys"), Piece) && (*Piece)->TryGetArrayField(TEXT("keys"), Keys))
		{
			FBSPieceKeys Made;
			FString Socket;
			FString From;
			if ((*Piece)->TryGetStringField(TEXT("socket"), Socket) && !Socket.IsEmpty())
			{
				Made.Socket = FName(*Socket);
			}
			// A row written before "from" was (5 Dec 2026) is the staff's: draw.py made it from Gear_BackStaff. One that
			// names it empty is for no piece.
			if (!(*Piece)->HasField(TEXT("from")))
			{
				Made.From = FName(TEXT("Gear_BackStaff"));
			}
			else if ((*Piece)->TryGetStringField(TEXT("from"), From) && !From.IsEmpty())
			{
				Made.From = FName(*From);
			}
			for (const FJsonVal& Key : *Keys)
			{
				const TArray<FJsonVal>* Row = nullptr;
				if (!Key.IsValid() || !Key->TryGetArray(Row) || Row->Num() < 8)
				{
					continue;
				}
				auto At = [Row](int32 Index) { return (*Row)[Index]->AsNumber(); };
				Made.Times.Add(static_cast<float>(At(0)));
				Made.Rotations.Add(FQuat(At(1), At(2), At(3), At(4)).GetNormalized());
				Made.Locations.Add(FVector(At(5), At(6), At(7)));
			}
			if (!Made.IsEmpty())
			{
				ClipPieceKeys.Add(FName(*Name), MoveTemp(Made));
			}
		}
	}
}

float FBSCombatData::HeroMaxHealth(const FBSClassSpec* Class, int32 Level) const
{
	const float Base = HealthAtLevel1 + HealthPerLevel * FMath::Max(Level - 1, 0);
	return FMath::RoundToFloat(Base * (1.f + (Class ? Class->HealthBonus : 0.f)));
}

int32 FBSCombatData::XpForNextLevel(int32 Level) const
{
	return (Level >= 1 && Level < MaxLevel && XpToNext.IsValidIndex(Level - 1)) ? XpToNext[Level - 1] : 0;
}

float FBSCombatData::KillExperienceShare(int32 CreatureLevel, int32 HeroLevel) const
{
	const int32 Gap = CreatureLevel - HeroLevel;
	if (Gap >= 0)
	{
		return 1.f + KillAbovePerLevel * static_cast<float>(FMath::Min(Gap, KillAboveMostLevels));
	}
	// Below him: a smooth step from the whole of it at his own level down to nothing at KillBelowZeroAt levels below,
	// flat at both ends (0.91 one level below, 0.70 two, 0.43 three, 0.18 four, 0.02 five with the design's 5.5).
	const float Left = FMath::Clamp(1.f + static_cast<float>(Gap) / KillBelowZeroAt, 0.f, 1.f);
	return Left * Left * (3.f - 2.f * Left);
}

/** TEST DATA: one class with one cut and one creature, so the code runs without the design's files. */
void FBSCombatData::AddTestData()
{
	bTestData = true;
	if (XpToNext.Num() == 0)
	{
		XpToNext = { 100, 150, 200, 250, 300, 400, 500, 600, 700 };
	}
	if (Classes.Num() == 0)
	{
		FBSClassSpec Class;
		Class.Id = TEXT("cl_knight");
		Class.Name = TEXT("Test Fighter");
		Class.Weapon = TEXT("sword");
		FBSSkillSpec Skill;
		Skill.Id = TEXT("sk_test_cut");
		Skill.Name = TEXT("Test Cut");
		Skill.DamageMin = 9.f;
		Skill.DamageMax = 12.f;
		Skill.Clip = TEXT("Attack1H");
		Class.Skills.Add(Skill);
		Classes.Add(Class.Id, Class);
	}
	if (Creatures.Num() == 0)
	{
		FBSCreatureSpec Creature;
		Creature.Id = TEXT("cr_furrow_boar");
		Creature.Name = TEXT("Test Boar");
		Creature.Behaviour = EBSCreatureBehaviour::Territorial;
		Creature.Health = 60.f;
		Creature.AggroRadius = 600.f;
		Creature.WarnRadius = 1000.f;
		Creature.Experience = 12;
		Creature.bHasAttack = true;
		Creature.Attack.Id = TEXT("attack");
		Creature.Attack.Name = TEXT("Attack");
		Creature.Attack.DamageMin = 5.f;
		Creature.Attack.DamageMax = 7.f;
		Creature.Attack.Cooldown = 2.f;
		Creature.Attack.Range = 220.f;
		Creature.Attack.Clip = TEXT("Attack");
		Creatures.Add(Creature.Id, Creature);
	}
}
