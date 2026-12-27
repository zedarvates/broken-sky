# Règles des royaumes Broken Sky

203 paramètres dans 13 catégories. 189 sont raccordés dans Unreal et 74 dans le profil Zig. Les deux colonnes se recoupent. Une coche indique un branchement dans le code. Le scénario rules_duo vérifie un échantillon de règles répliquées. Les autres effets nécessitent leurs propres essais.

Les valeurs sont des entiers. Pour un interrupteur, 0 désactive et 1 active. Les coûts en XP sont des seuils par niveau. Les seuils de repos, de boss et de taxes sont détaillés dans le [guide](F1_RULES.md).

## Movement

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Double jump | `double_jump` | 1 | 0 – 1 | ✓ | — |
| Dash (Slip Step) | `dash` | 1 | 0 – 1 | ✓ | — |
| Sprint | `sprint` | 1 | 0 – 1 | ✓ | — |
| Run speed | `run_percent` | 100% | 25 – 300 | ✓ | ✓ |
| Jump strength | `jump_percent` | 100% | 25 – 300 | ✓ | — |
| Gravity | `gravity_percent` | 100% | 25 – 300 | ✓ | — |
| Sprint speed | `sprint_percent` | 100% | 25 – 300 | ✓ | — |
| Mount speed | `mount_percent` | 100% | 25 – 300 | ✓ | — |
| Powered glider flight | `flight` | 0 | 0 – 1 | ✓ | — |
| Teleport | `teleport` | 1 | 0 – 1 | ✓ | — |
| Unlimited gallop | `unlimited_stamina` | 0 | 0 – 1 | ✓ | — |
| Fall damage | `fall_damage` | 1 | 0 – 1 | ✓ | — |

## Progression

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Realm level cap | `level_cap` | 25 | 1 – 25 | ✓ | ✓ |
| Freeze XP | `xp_lock` | 0 | 0 – 1 | ✓ | ✓ |
| XP multiplier | `xp_percent` | 100% | 0 – 10000 | ✓ | ✓ |
| Guest level cap | `guest_cap` | 25 | 1 – 25 | ✓ | — |
| Allow personal XP lock | `personal_lock` | 0 | 0 – 1 | ✓ | — |
| Group level sync | `sync_group` | 0 | 0 – 1 | ✓ | — |
| Scheduled level cap | `scheduled_cap` | 0 | 0 – 1 | ✓ | — |
| Zone level limits | `zone_cap` | 0 | 0 – 1 | ✓ | — |
| Excess XP mode | `overflow` | 0 | 0 – 2 | ✓ | — |
| Catch-up bonus | `catchup` | 50% | 0 – 1000 | ✓ | — |
| Low enemy penalty | `lower_penalty` | 0% | 0 – 100 | ✓ | — |
| High enemy bonus | `higher_bonus` | 10% | 0 – 1000 | ✓ | — |

## XP curve

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Lv 1 > 2 | `xp_1` | 100 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 2 > 3 | `xp_2` | 150 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 3 > 4 | `xp_3` | 200 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 4 > 5 | `xp_4` | 250 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 5 > 6 | `xp_5` | 300 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 6 > 7 | `xp_6` | 400 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 7 > 8 | `xp_7` | 500 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 8 > 9 | `xp_8` | 600 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 9 > 10 | `xp_9` | 700 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 10 > 11 | `xp_10` | 800 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 11 > 12 | `xp_11` | 900 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 12 > 13 | `xp_12` | 1050 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 13 > 14 | `xp_13` | 1200 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 14 > 15 | `xp_14` | 1350 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 15 > 16 | `xp_15` | 1550 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 16 > 17 | `xp_16` | 1750 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 17 > 18 | `xp_17` | 2000 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 18 > 19 | `xp_18` | 2300 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 19 > 20 | `xp_19` | 2600 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 20 > 21 | `xp_20` | 2950 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 21 > 22 | `xp_21` | 3350 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 22 > 23 | `xp_22` | 3850 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 23 > 24 | `xp_23` | 4400 XP | 1 – 1000000 | ✓ | ✓ |
| Lv 24 > 25 | `xp_24` | 5000 XP | 1 – 1000000 | ✓ | ✓ |

## Rested XP

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Enable rest bonus | `rest_enabled` | 0 | 0 – 1 | ✓ | ✓ |
| Offline accrual | `rest_offline` | 1 | 0 – 1 | ✓ | ✓ |
| Towns and inns | `rest_town` | 0 | 0 – 1 | ✓ | — |
| Guild lodge rest | `rest_house` | 0 | 0 – 1 | ✓ | — |
| Combat XP | `rest_combat` | 1 | 0 – 1 | ✓ | ✓ |
| Quest XP | `rest_quest` | 1 | 0 – 1 | ✓ | ✓ |
| Profession XP | `rest_craft` | 0 | 0 – 1 | — | ✓ |
| Gathering XP | `rest_gather` | 0 | 0 – 1 | — | ✓ |
| Show reserve on HUD | `rest_hud` | 1 | 0 – 1 | ✓ | — |
| XP per hour | `rest_hour` | 5% | 0 – 100 | ✓ | ✓ |
| Maximum reserve | `rest_cap` | 150% | 0 – 1000 | ✓ | ✓ |
| Rested XP rate | `rest_multiplier` | 200% | 100 – 1000 | ✓ | ✓ |
| Retention in days | `rest_days` | 7 | 1 – 365 | ✓ | ✓ |

## Combat

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Health regeneration | `regen_percent` | 100% | 0 – 1000 | ✓ | — |
| Mage mana regen (0 off) | `mana` | 0% | 0 – 1000 | ✓ | — |
| Player damage | `damage` | 100% | 0 – 1000 | ✓ | — |
| Enemy damage | `mob_damage` | 100% | 0 – 1000 | ✓ | — |
| Cooldowns | `cooldown` | 100% | 0 – 1000 | ✓ | — |
| Death XP loss | `death_loss` | 0% | 0 – 1000 | ✓ | — |
| Gear wear on death | `durability` | 0% | 0 – 1000 | ✓ | — |
| Revive delay (s) | `respawn_delay` | 6 | 0 – 1000 | ✓ | — |
| Friendly fire | `friendly_fire` | 0 | 0 – 1 | ✓ | — |
| Adaptive difficulty | `difficulty_scaling` | 0 | 0 – 1 | ✓ | — |

## Elites

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Normal HP | `normal_hp` | 100% | 1 – 10000 | ✓ | — |
| Normal DAMAGE | `normal_damage` | 100% | 1 – 10000 | ✓ | — |
| Normal XP | `normal_xp` | 100% | 1 – 10000 | ✓ | — |
| Normal LOOT | `normal_loot` | 100% | 1 – 10000 | ✓ | — |
| Veteran HP | `veteran_hp` | 150% | 1 – 10000 | ✓ | — |
| Veteran DAMAGE | `veteran_damage` | 120% | 1 – 10000 | ✓ | — |
| Veteran XP | `veteran_xp` | 150% | 1 – 10000 | ✓ | — |
| Veteran LOOT | `veteran_loot` | 150% | 1 – 10000 | ✓ | — |
| Elite HP | `elite_hp` | 100% | 1 – 10000 | ✓ | ✓ |
| Elite DAMAGE | `elite_damage` | 100% | 1 – 10000 | ✓ | ✓ |
| Elite XP | `elite_xp` | 100% | 1 – 10000 | ✓ | ✓ |
| Elite LOOT | `elite_loot` | 100% | 1 – 10000 | ✓ | — |
| Champion HP | `champion_hp` | 500% | 1 – 10000 | ✓ | — |
| Champion DAMAGE | `champion_damage` | 200% | 1 – 10000 | ✓ | — |
| Champion XP | `champion_xp` | 500% | 1 – 10000 | ✓ | — |
| Champion LOOT | `champion_loot` | 500% | 1 – 10000 | ✓ | — |
| Rare HP | `rare_hp` | 400% | 1 – 10000 | ✓ | — |
| Rare DAMAGE | `rare_damage` | 180% | 1 – 10000 | ✓ | — |
| Rare XP | `rare_xp` | 500% | 1 – 10000 | ✓ | — |
| Rare LOOT | `rare_loot` | 800% | 1 – 10000 | ✓ | — |
| Boss HP | `boss_hp` | 1500% | 1 – 10000 | ✓ | — |
| Boss DAMAGE | `boss_damage` | 300% | 1 – 10000 | ✓ | — |
| Boss XP | `boss_xp` | 1000% | 1 – 10000 | ✓ | — |
| Boss LOOT | `boss_loot` | 1000% | 1 – 10000 | ✓ | — |
| Elite spawn chance | `elite_spawn` | 0% | 0 – 100 | ✓ | — |
| Detection radius | `aggro` | 100% | 0 – 1000 | ✓ | — |
| Chase distance | `chase` | 100% | 0 – 1000 | ✓ | — |
| Out-of-combat regen | `mob_regen` | 100% | 0 – 1000 | ✓ | — |
| Resistances | `resistance` | 100% | 0 – 1000 | ✓ | — |
| Special skills | `special_skills` | 2 | 0 – 16 | ✓ | — |
| Random variants | `random_variants` | 0 | 0 – 1 | ✓ | — |
| Scale by player count | `elite_scaling` | 0 | 0 – 1 | ✓ | — |
| Immunities | `immunities` | 0 | 0 – 1 | ✓ | — |

## World bosses

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Enable encounters | `wb_enabled` | 0 | 0 – 1 | ✓ | ✓ |
| World Boss HP | `world_boss_hp` | 500% | 1 – 10000 | ✓ | ✓ |
| World Boss DAMAGE | `world_boss_damage` | 200% | 1 – 10000 | ✓ | ✓ |
| World Boss XP | `world_boss_xp` | 500% | 1 – 10000 | ✓ | ✓ |
| World Boss LOOT | `world_boss_loot` | 300% | 1 – 10000 | ✓ | — |
| Scheduled spawns | `wb_schedule` | 0 | 0 – 1 | ✓ | — |
| Random respawn | `wb_random` | 0 | 0 – 1 | ✓ | ✓ |
| Map marker | `wb_map` | 0 | 0 – 1 | ✓ | — |
| Scale by participants | `wb_scaling` | 0 | 0 – 1 | ✓ | ✓ |
| Phase transitions | `wb_phases` | 0 | 0 – 1 | ✓ | — |
| Count healing | `wb_heal` | 0 | 0 – 1 | ✓ | — |
| Count tanking | `wb_tank` | 0 | 0 – 1 | ✓ | — |
| Personal loot | `wb_personal` | 0 | 0 – 1 | ✓ | — |
| Contribution ranking | `wb_ranking` | 0 | 0 – 1 | ✓ | — |
| Respawn (min) | `wb_respawn` | 180 | 1 – 10080 | ✓ | ✓ |
| Announcement (min) | `wb_announce` | 10 | 0 – 10080 | ✓ | — |
| Minimum players | `wb_players` | 5 | 1 – 100 | ✓ | ✓ |
| Enrage (s) | `wb_enrage` | 600 | 0 – 10080 | ✓ | — |
| Reward lock (h) | `wb_lock` | 0 | 0 – 10080 | ✓ | — |
| Required contribution | `wb_share` | 1% | 0 – 100 | ✓ | — |

## Economy

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Buy from NPC tax | `vendor_buy_tax` | 0% | 0 – 100 | ✓ | ✓ |
| Sell to NPC tax | `vendor_sell_tax` | 0% | 0 – 100 | ✓ | ✓ |
| Player trade tax | `trade_tax` | 0% | 0 – 100 | ✓ | — |
| Auction fee | `auction_tax` | 0% | 0 – 100 | ✓ | — |
| Listing fee | `listing_tax` | 0% | 0 – 100 | ✓ | — |
| Guild tax | `guild_tax` | 0% | 0 – 100 | ✓ | — |
| Territory owner tax | `property_tax` | 0% | 0 – 100 | ✓ | — |
| Gold rewards | `gold_percent` | 100% | 0 – 1000 | ✓ | ✓ |
| Merchant buyback | `buyback` | 50% | 0 – 100 | ✓ | — |
| Repairs | `repair` | 100% | 0 – 1000 | ✓ | — |
| Teleport cost | `travel` | 0% | 0 – 1000 | ✓ | — |
| Currency limit | `wallet_cap` | 0 | 0 – 1000000 | ✓ | ✓ |
| Territorial treasury | `territory_fund` | 0 | 0 – 1 | ✓ | — |
| Regional taxes | `regional_tax` | 0 | 0 – 1 | ✓ | — |
| Faction taxes | `faction_tax` | 0 | 0 – 1 | ✓ | — |
| Merchant overrides | `shop_tax` | 0 | 0 – 1 | ✓ | — |

## Loot

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Loot multiplier | `loot_percent` | 100% | 0 – 10000 | ✓ | — |
| Common drops | `drop_common` | 100% | 0 – 1000 | ✓ | — |
| Uncommon drops | `drop_uncommon` | 100% | 0 – 1000 | ✓ | — |
| Rare drops | `drop_rare` | 100% | 0 – 1000 | ✓ | — |
| Epic drops | `drop_epic` | 100% | 0 – 1000 | ✓ | — |
| Legendary drops | `drop_legendary` | 100% | 0 – 1000 | ✓ | — |
| Bad luck protection | `pity` | 0 | 0 – 1 | ✓ | — |
| Anti-farming | `farm_limit` | 0 | 0 – 1 | ✓ | — |
| Auto loot quest chests | `auto_loot` | 0 | 0 – 1 | ✓ | — |
| Bind on pickup | `bind_pickup` | 0 | 0 – 1 | ✓ | — |
| Bind on equip | `bind_equip` | 0 | 0 – 1 | ✓ | — |
| Temporary rewards | `event_bonus` | 0 | 0 – 1 | ✓ | — |
| Owner priority (s) | `loot_owner` | 60 | 0 – 1000 | ✓ | — |
| Daily reward limit | `reward_limit` | 0 | 0 – 1000 | ✓ | — |
| Loot sharing mode | `loot_mode` | 0 | 0 – 2 | ✓ | — |

## Dungeons

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Minimum level | `instance_min` | 1 | 1 – 25 | — | ✓ |
| Maximum level | `instance_max` | 25 | 1 – 25 | — | ✓ |
| Gear score | `instance_gear` | 0 | 0 – 1000 | — | ✓ |
| Party size | `instance_size` | 5 | 2 – 5 | — | ✓ |
| Entries per reset | `instance_entries` | 0 | 0 – 1000 | — | ✓ |
| Boss lock (h) | `instance_lock` | 24 | 0 – 1000 | — | ✓ |
| Reset interval (h) | `instance_reset` | 24 | 1 – 1000 | — | ✓ |
| Death limit | `instance_deaths` | 0 | 0 – 1000 | — | ✓ |
| Time limit (min) | `instance_timer` | 0 | 0 – 1000 | — | ✓ |
| Combat resurrection | `combat_revive` | 0 | 0 – 1 | — | ✓ |
| Raid mode | `raid_mode` | 0 | 0 – 1 | — | ✓ |
| Instance difficulty | `instance_difficulty` | 100% | 0 – 1000 | — | ✓ |

## Professions

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Gather speed | `harvest` | 100% | 0 – 1000 | ✓ | ✓ |
| Node respawn | `nodes` | 100% | 0 – 1000 | ✓ | ✓ |
| Gather amount | `yield` | 100% | 0 – 1000 | ✓ | ✓ |
| Profession XP | `craft_xp` | 100% | 0 – 1000 | ✓ | ✓ |
| Tool durability | `tools` | 100% | 0 – 1000 | ✓ | ✓ |
| Craft success | `craft_success` | 100% | 0 – 100 | ✓ | ✓ |
| Exceptional harvest | `exceptional` | 0% | 0 – 100 | ✓ | ✓ |
| Maximum skill | `craft_level` | 75 | 1 – 75 | ✓ | ✓ |
| Specialization limit | `specializations` | 2 | 0 – 2 | ✓ | ✓ |

## Guilds & PvP

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Player combat | `pvp` | 0 | 0 – 1 | ✓ | — |
| Alliances | `alliances` | 0 | 0 – 1 | ✓ | — |
| War declarations | `war` | 0 | 0 – 1 | ✓ | — |
| Territory capture | `capture` | 0 | 0 – 1 | ✓ | — |
| Siege windows | `siege` | 0 | 0 – 1 | ✓ | — |
| Safe zones | `safe_zones` | 0 | 0 – 1 | ✓ | — |
| Drop items on death | `pvp_drop` | 0 | 0 – 1 | ✓ | — |
| Prevent win trading | `pvp_farm` | 0 | 0 – 1 | ✓ | — |
| Direct trade | `trade` | 1 | 0 – 1 | ✓ | — |
| Share group XP | `share_xp` | 1 | 0 – 1 | ✓ | — |
| Guild members | `guild_size` | 50 | 1 – 50 | ✓ | — |
| Guild creation cost | `guild_cost` | 0 | 0 – 100000 | ✓ | — |
| Protection level | `newbie` | 10 | 0 – 100000 | ✓ | — |
| Murder penalty | `karma` | 10 | 0 – 100000 | ✓ | — |
| Party size | `party` | 6 | 2 – 6 | ✓ | — |
| Maximum online | `players` | 0 | 0 – 100000 | ✓ | — |
| PvP rewards | `pvp_rewards` | 100% | 0 – 1000 | ✓ | — |

## World

| Réglage F1 | Clé JSON | Défaut | Bornes | Unreal | Odycer |
|---|---|---:|---|:---:|:---:|
| Day / night cycle | `cycle` | 0 | 0 – 1 | ✓ | — |
| Day length (s) | `day_seconds` | 2400 | 0 – 86400 | ✓ | — |
| Weather preset | `weather` | 0 | 0 – 3 | ✓ | — |
| Monster density | `density` | 100% | 0 – 1000 | ✓ | — |
| Monster respawn | `spawn` | 100% | 0 – 1000 | ✓ | — |
| Event frequency | `events` | 100% | 0 – 1000 | ✓ | — |
| Autosave (0 = default) | `save_interval` | 0 s | 0 – 86400 | ✓ | — |
| Dynamic weather | `dynamic_weather` | 0 | 0 – 1 | ✓ | — |
| Regional overrides | `zone_override` | 0 | 0 – 1 | ✓ | — |
| Timed overrides | `event_expiry` | 0 | 0 – 1 | ✓ | — |
