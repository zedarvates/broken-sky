# Convert the welcome quest to UO templates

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

## Runtime limits

The catalogue defines content. The sidecar still needs an interaction
handler to bind instances to the two NPC roles and verify proximity in
the correct world. Keep quest requests closed until those checks and
durable reward delivery are connected. Verify distant interaction,
double turn-in, failed inventory insertion, reconnect and restart with
two characters. The other 36 quests remain listed as unconverted.
