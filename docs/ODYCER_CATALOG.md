# Convert the welcome quest, starting gear and creatures to UO templates

Run these commands from the repository root with Python 3.11 or later.
The first reads the game data without writing files. The second creates a
new fixture and refuses an existing output directory.

```powershell
python -B -m server.odycer.catalog
python -B -m server.odycer.catalog --output "$env:TEMP/sky-welcome-fixture"
python -B -m unittest server.odycer.test_catalog
```

The source is [Broken Sky's authored JSON](../game/Content/BrokenSky/Data).
The audit counts 5 classes, 6 race records, 24 creature definitions, 250 items,
85 NPC definitions and 37 quests. The 81 explicit placements cover 75 NPC IDs.
Multiple guards can share one definition. Missing placement data requires
checking the game's spawn logic before placing more actors.

## What the fixture contains

| Output | Meaning |
| --- | --- |
| `templates/npcs/bs_npc_hegga.json` | Hegga Roadmender, the giver at the Valley Gate |
| `templates/npcs/bs_npc_maera.json` | Maera, the conversation target and recipient |
| `templates/quests/bs_q_the_reeves_welcome.json` | One non-repeatable talk objective, network ID 710001 |
| `templates/item/bs_it_reeves_badge.json` | One neck accessory |
| `templates/item/bs_it_millwheel_loaf.json` | Two loaves awarded from one consumable template |
| `broken_sky.json` | Placement, interaction roles and an audit of outstanding content |

Use the normal HybridTemplateManager, item loader and quest catalogue with
runtime reference checks in an isolated test directory. Stage the three
template subdirectories alongside the test server's existing catalogue.
Check for ID collisions before merging. Compare a baseline boot against
the fixture boot. Expect two extra items, one extra quest and no increase
in quarantined documents. Inspect any rejected references before proceeding.

The fixture treats one silver as one integer currency unit in the UO gold
field. The welcome reward is 55 XP, 5 silver, one badge and two loaves.
Badge XP bonuses and food regeneration still need server effect handlers.
The sidecar records X and Z in metres relative to Hegga. Maera is at
(152.5, −43.75). Ground height must come from the server collision map.

## Optional class kits

Use a private GameServer build that supports Broken Sky starting kits.
Generate a fresh fixture from the same checkout as the clients.

```powershell
python -B -m server.odycer.catalog --kits --output "$env:TEMP/sky-class-fixture"
python -B -m unittest server.odycer.test_catalog server.odycer.test_kits
```

This includes the welcome fixture above. It adds 26 item templates and
`broken_sky_kits.json`. Merge the templates into the isolated server's
catalog, checking for collisions. Place both JSON files from the fixture
root in the test server's working directory before starting it with
`UO_BROKEN_SKY=1`. The process reads the kit manifest once. Keep the
templates and manifest together. A missing item or incompatible slot
must prevent creation. Without the manifest, default creation retains
the generic UO starter path.

The exporter reads the hand assignments from `+ClassGear` in
[DefaultGame.ini](../game/Config/DefaultGame.ini) and the four default
armor pieces from `start_for` in `items.json`. A single paired item
referenced by both hands produces one instance, as in `StartingPieces`.

| Creation choice | Stored UO class | Equipped items |
| --- | --- | --- |
| `cl_knight` | `warrior` | 6 including the shield |
| `cl_archer` | `ranger` | 5 |
| `cl_mage` | `mage` | 5 |
| `cl_mender` | `healer` | 5 |
| `cl_skirmisher` | `adventurer` | 5 including the paired daggers |

With the [Dawnglade setup](ODYCER_ZONE.md) active, launch a fresh hero.

```powershell
python -B -m server.odycer.client --engine "C:\Program Files\Epic Games\UE_5.9" --zone --welcome --hero Solaris --create --class cl_archer
```

The class applies only when creating a missing hero. Omit both creation
options on subsequent logins. Existing saves keep their gear. The default
choice with kits installed is the knight. Inspect the bag with **I**.
The server creates the character, equipped rows and starter claim in one
transaction. Expect zero initial silver, no generic items and one claim
per new character. Restart before first selection and again after logout.
Compare item IDs, counts, slots and currency after each mount. After the
welcome reward, expect five silver and two additional stacks.

These are default loadouts for human characters. The UO class names above
are storage mappings. The skirmisher uses the adventurer base class until
its abilities are ported. Class abilities, percentage bonuses, alternative
starting outfits and mesh changes on the rendered hero remain outstanding.

## Optional creature catalogue

Run the following command from the fork root with a fresh output path.

```powershell
python -B -m server.odycer.catalog --kits --creatures --output "$env:TEMP/sky-creatures"
python -B -m unittest server.odycer.test_creatures
```

In an isolated test directory, merge the exported JSON files into their
matching template directories. Keep the existing UO templates. Place
`broken_sky_creatures.json` beside `broken_sky.json`. Use a compatible
private Zig build with the Broken Sky profile enabled. Omit the creature
index and templates to run the previous welcome fixture.

The index lists the sorted IDs of 24 files under `templates/monsters`.
The native UO biome loader reads health and strength from `base_stats`.
Strength holds minimum authored damage. The native loader requires at
least one, so a peaceful creature can have strength one and a null
`broken_sky.attack`. Only a defined attack permits combat. The Sky
section retains damage ranges, timing in seconds, reach in centimetres,
ability IDs, behaviour, aggro radius and leash in centimetres, respawn
delay, optional XP and drop conditions.
Drop and quest references use the original game IDs. Missing XP and zero
XP remain distinct.

Camp X and Z are metres relative to Hegga's original map anchor.
Each camp keeps its radius in metres, count, place and effective level.
On the initial welcome grid the server reports
`Sky creatures species=24 camps=40 population=118 supported_centers=0`.
Population is the sum of authored counts. Supported centers count only
camp origins with a sampled floor. Neither figure measures live actors.

Check startup with a mismatched template ID and with a zero camp radius
in disposable copies. Expect rejection before admission.

### West Field population

Export a fresh version 2 creature index and use the
[West Field grid](ODYCER_ZONE.md#include-west-field). Version 1 retains
catalogue validation only. With the new profile the server should report
one supported center and three distinct `Sky Driftstone` entries. Zig
checks each position against the camp radius and follows walkable edges
from the player origin to verify connectivity before admitting players.
The spawn points are fixed around the authored center. The three constructs
start at level 2 with 50 HP each. Their template specifies 8 m awareness,
a 30 m leash and a 45 second respawn delay. The West Field profile
requires a positive integer `broken_sky.respawn_s` in the monster file.
Changing it requires a fresh export and a server restart. The server
keeps a separate timer for each spawn point.

Inspect the [scoped snapshots](ODYCER_AUTHORITY.md#west-field-creatures)
with two characters. Re-export the catalogue to include the Knight's
`sk_hew` entry in the index. It carries level 1, 250 cm reach, a 9–12
physical damage roll and the 1,000 ms global cooldown from `classes.json`.
Use the Knight starting kit. Older indices without this skill leave the
attack unavailable. West Field uses the Driftstone's authored attack
range, damage bounds and interval. The private server accepts ranges
up to 1,200 cm and intervals from 0.1 to 3,600 seconds for this camp.
Regenerate the monster templates before starting a pursuit-enabled server.
The creature index remains version 2. Under `broken_sky` the exporter now
preserves `speeds.walk_cm_s` and `speeds.run_cm_s`. The Driftstone uses
450 cm/s for pursuit and return. Its walk speed of 250 cm/s is reserved
for roaming. The grid supports at most 500 cm/s for a 100 ms chase step.
The server requires `stand_percent` (80) and `return_heal_percent_s` (50).
Other camps, roaming, additional abilities and other species' loot still
need integration.

### Driftstone drops

Regenerate the creature export and install both the monster and item folders
before starting the compatible private server. The native monster loot loader
reads `loot_table.common_drops` in `templates/monsters/bs_cr_driftstone.json`.
The authored chances are 35% for one Driftstone Core and 5% for one Drift
Pebble. Each rolls separately. The table disables currency and sets
`category_fallback` to false so that disabling both drops cannot inject
generic items. Use a server build that supports this flag. Keep the two
`templates/item/bs_it_drift*.json` files alongside the existing kit and
quest items. The Pebble retains its level, trinket slot and caster modifiers
as content data. Equipping it and applying its modifiers remain unsupported.

Use an isolated test export for deterministic checks. Set each entry's
`chance` to 1.0 to exercise both grants and to 0.0 to exercise an empty
corpse. These substitutions also affect native rarity classification.
Restore the authored export for gameplay.

## Millwheel Loaf

Regenerate the welcome export before testing food in West Field. The item
file `templates/item/bs_it_millwheel_loaf.json` contains a
`broken_sky_food` section. The item remains a native consumable. Its
profile uses `duration_ms=10000`, `max_health_percent=100` and
`combat_ms=6000`, matching the original food description and game
settings. The converter rejects an unrecognized effect. Older templates
without this section leave food unavailable.

## Alder Cobb's stall

From the repository root, create a fresh, private export with
`python -B -m server.odycer.catalog --output ../sky-market --kits --creatures --shop`.
Use that directory with the matching private Zig build and the
[West Field grid](ODYCER_ZONE.md). Keep the existing save database
separate from generated templates. Omit `--shop` to leave the stall disabled.

The converter reads Alder's stock from `npcs.json`, the authored point
from `npc_spots.json` and prices from `items.json`. Check
`broken_sky_shop.json` and the NPC and item templates under `templates/`.
The server loads Alder at (164.842, -24.883) metres from Hegga's origin
and samples the floor from the grid. The stable offer order is Millwheel
Loaf (1 silver), Glade Cider (2) and Road Biscuit (1). All three use the
same timed food rule. Verify the three offers with
[`/uo/shop`](ODYCER_AUTHORITY.md#trading-with-alder).

## Runtime limits

The catalogue defines content. The optional [interaction handler](ODYCER_QUEST.md)
binds the two roles to stationary points in the test world. Verify distant interaction,
double turn-in, failed inventory insertion, reconnect and restart with
two characters. The other 36 quests remain listed as unconverted.
