# Moving Broken Sky gameplay to Ultimate Odycer

The [login integration](../server/odycer/README.md) keeps the Unreal realm.
The experimental `/uo/` routes instead attach one TLS connection per player
to a dedicated Ultimate Odycer Zig GameServer. They require a compatible
server build supplied separately. The public fork alone cannot run that server.

The [development client](ODYCER_CLIENT.md#select-the-west-field-grid) sends JSON
requests to the accounts gateway over loopback HTTP. The gateway handles TLS
to the Zig servers. Check the [profile matrix](ODYCER_MATRIX.md) before choosing
a server build. A client control can be present even when the server lacks the
matching feature.

## What owns each decision?

| Area | Zig profile today | Remaining work before switching the game |
| --- | --- | --- |
| Identity and admission | LoginServer authenticates. GameServer checks the manifest, account and selected character. Optional [class kits](ODYCER_CATALOG.md#optional-class-kits) cover five classes. | Map races, appearance and alternate outfits. |
| World and collisions | UO test world `vates_carte` with optional [Dawnglade capsule grid](ODYCER_ZONE.md) enforced by Zig | Verify rendered L_Zone play, then extend the single-layer grid to dynamic obstacles and full map coverage. |
| Movement | Direction input, elapsed time and final position resolved by Zig | Integrate walking, jumping, swimming, mounts and gliding with visual prediction and correction. |
| Presence | Scoped player rosters, authoritative positions and removal in the [UE development client](ODYCER_CLIENT.md) | Validate L_Zone interpolation and locomotion visually. Add server-driven appearance and equipment. |
| NPCs | Zig spawns two stationary Dawnglade contacts from the UO catalogue and validates dialogue against live entities | Extend the roster, navigation and AI. |
| Creatures | Three shared Driftstones with pursuit, return, healing and timed replacement | Add roaming, obstacle detours and more camps. |
| Combat | Knight Hew, Archer Quick Shot, Mender Dawn Spark, Skirmisher Twin Cut and Mage Rune Bolt, server damage, death and return to Dawnglade | Add remaining skills, attack animations and more enemy abilities. |
| Inventory and vendors | Zig rolls Driftstone drops, equips kits and the badge, and commits food consumption and [Alder trades](#trading-with-alder). | Add other loot tables, medicines and merchants. |
| [Player auctions and mail](HDV_ODYCER.md) | On a compatible profile, Zig checks market access and ownership, settles buyouts and delivers items or proceeds by mail. | Verify recovery with a full bag and simultaneous purchases on the chosen build. |
| [Professions](PROFESSIONS.md) | The West Field server checks timed harvests and crafting. The practice workshop uses local state. | Repeat the private two-client restart test with manual input. |
| [Parties](SPEC_ODYCER_PARTY.md) and [Dawn Crypt](ODYCER_CLIENT.md#play-the-dawn-crypt-from-unreal) | The server tracks membership, the private encounter and rewards. The client renders a fixed room. | Test a wipe, interrupted return and duplicate reward requests. |
| Quests and progression | Optional [welcome quest](ODYCER_QUEST.md) with two server-side interaction points and [server level progression](#level-progression) | Convert remaining objectives and effects. Verify retries and interrupted checkpoints. |
| Saves | UO owns its characters. No Broken Sky hero or ticket is created by these routes. | Verify every migrated item, quest, XP and currency mutation across disconnects and crashes. |

Keep the original single-player and realm paths available. Within a Zig session,
stop on transport failure. Never resume from a client save or silently request
a legacy ticket. During migration, hide unsupported actions in the Zig client.

## Private protocol test

1. Use disposable databases and accounts. Enable PostgreSQL `fsync` and
   `synchronous_commit` on the UO database. Start the TLS LoginServer, then
   start a separate compatible Zig GameServer with `UO_BROKEN_SKY=1` in
   that process only. Keep both listeners private.
2. Follow the [accounts setup](../server/README.md). In the accounts process,
   configure the [provider](../server/odycer/README.md), set
   `BS_ODYCER_GAME_HOST` and `BS_ODYCER_GAME_PORT` to the TLS game listener,
   and set `BS_ODYCER_WORLD_MANIFEST` to the 64 hexadecimal digits of
   `manifest_hash` in the matching UO asset registry. Restart only the test
   accounts process. Unset the manifest to disable the routes.
3. Use a single accounts process. Handles are random, process-local and
   expire after 60 seconds of inactivity. Use loopback or HTTPS. Keep
   passwords, handles and provider tokens out of logs and shell history.

Send JSON POST requests with a distinct integer `ask` each time. Check the
echoed `ask` and `ok` before using any fields. Include the returned `session`
on every call after login. Keep all identifiers as decimal strings.

| Route | Additional fields | Result |
| --- | --- | --- |
| `/uo/login` | `username`, `password` | Opaque session |
| `/uo/heroes` | none | Owned heroes |
| `/uo/create` | `name`, optional `class` from the kit table | New human character ID |
| `/uo/enter` | `hero`, plus `zone` for [Dawnglade](ODYCER_ZONE.md#profile-check-at-admission) | Runtime actor, position, sequence, roster generation, peers and confirmed grid digest when requested |
| `/uo/input` | `sequence`, `dx`, `dz` | Updated snapshot and `blocked` |
| `/uo/quest` | Separate `sequence`, `action` | Journal, proximity refusal or reward state |
| `/uo/inventory` | none | Full read-only bag and silver after admission |
| `/uo/equipment` | Separate `sequence`, `action`, `item` | Decision and refreshed bag |
| `/uo/logout` | none | Handle invalidated |

The table covers admission and basic interactions. The [world gateway](../server/odycer/gateway.py)
also exposes party, faction, title, achievement and crypt routes. The
[accounts extension](../server/accounts/accounts/odycer_market.py) adds
`/uo/market`, `/uo/professions` and `/uo/rules`. The market shares its
sequence counter with `/uo/shop`.

For example, after entering, send one `/uo/input` request at a time and increase the sequence.

```json
{"ask":5,"session":"<opaque handle>","sequence":1,"dx":1,"dz":0}
```

Each axis is an integer from -1 to 1. Send zeroes when idle to read updates.
Zig caps each step at 100 ms and normalizes diagonal input. Replace the peer
set on a newer generation. Reconcile the local display to the acknowledged
position even when blocked. Never send speed, elapsed time or coordinates.

## Dawnglade contacts

The private server uses the UO biome catalogue to spawn Hegga and Maera
once per world. Check the startup log for both template IDs. Each grid
movement or idle acknowledgement carries a full set of visible contacts.
The server checks world membership, entity identity, health and position.
Journal progress belongs to each character separately.

Opcode 31 uses network byte order. Welcome grid input uses `!BIIbb` with version 2,
nonce, sequence and two axes. The acknowledgement starts with `!BBIIfff`
(version, status, nonce, sequence, XYZ), then `!QB` (recipient ID, count).
At most two `!QBfffB` rows follow. Each carries an instance ID, role,
XYZ in metres and the byte length of the following printable UTF-8 name
(1–64 bytes). Role 0 maps to `bs_npc_hegga` and 1 to `bs_npc_maera`.
Flat sessions keep the 22-byte v1 acknowledgement.

The gateway replaces `npcs` atomically, including removal on an empty set.
Each row contains `actor` as a decimal string, `template`, `name` and
`position`. Discard instance IDs on disconnect. See the
[dialogue contract](ODYCER_QUEST.md) for intent validation.

## West Field creatures

Use the [version 2 creature catalogue](ODYCER_CATALOG.md#west-field-population)
with a compatible private Zig build. The gateway chooses movement layout 5
for the pinned West Field grid. The input fields remain identical to v2.
After the NPC rows, the response adds a one-byte count and zero to three
`!QBfffIIH` rows. Each row contains an instance ID, species code (1 for
Driftstone), XYZ in metres, current HP, maximum HP and level. Layout 4
ends with `!II` for the receiving player's current and maximum HP.
Layout 5 keeps the complete layout 4 response and appends 20 bytes in
network order (`!IQII`). These are the receiving hero's level, XP in
that level, full cost of the next level and level cap. The server reads
the selected character and loaded curve under the same world lock as
health and position. Other players' roster entries contain no XP.

The gateway publishes `vitals.hp`, `vitals.maximum`, `vitals.level`,
`vitals.xp`, `vitals.xp_to_next` and `vitals.max_level` on entry and
every accepted or blocked input. XP is a decimal string to preserve
64-bit values. The next level cost is the full threshold. At level 2
with 6 XP and a threshold of 150, the remaining cost is 144. At the cap
the threshold and XP are zero. With no curve installed both the cap and
threshold are zero. This last case can carry legacy XP totals.

A missing field, zero level, impossible threshold, invalid HP or malformed
population invalidates the response. The gateway checks the entire packet
before replacing the previous snapshot. Neither the layout nor any XP field
is accepted from an HTTP movement intent.

Upgrade the dedicated Zig server before upgrading the gateway. To keep
a layout 4 server during a staged upgrade, set `BS_ODYCER_WEST_LAYOUT=4`
on the gateway before starting it. The choice is fixed when entering the
world. Remove the override after upgrading. There is no automatic retry
with a different layout. Flat and welcome-only worlds keep layouts 1 and 2.
For characters created before the curve, follow the
[flat XP migration](#migrating-flat-xp) before enabling layout 5.

The gateway returns `creatures` alongside `npcs` on entry and every input.
An actor has a decimal string `actor`, `template` set to `bs_cr_driftstone`,
`position`, `hp`, `maximum` and `level`. Replace the complete set on each
valid reply. Clear missing actors. Instance IDs are valid for this session
only. An empty set is normal at Hegga.

Walk both characters to the camp. Match the three IDs and compare
positions and health at the same tick. Move one character beyond 64 m
from each creature's current position in 3D. Its next
snapshot must omit those entities while the other character retains them.
Zig checks world membership, private scope, health and distance. A creature
ID submitted for a welcome quest interaction must return `wrong_contact`
when the action otherwise matches the journal stage.

## Territorial attacks and recovery

The server checks confirmed heroes in the same world on a 100 ms scan
interval. Each Driftstone acquires the nearest visible hero within 8 m.
It follows a retreating target beyond 9.6 m, up to 45 cm per scan.
Zig checks each step against the same floor and edge grid as the player.
While standing within its 12 m attack range, it rolls 5–7 physical
damage every 2.2 seconds before mitigation. A new target gets a full
attack interval before the first hit. Only the server clock advances AI.

The 30 m leash is measured horizontally from each creature's own spawn.
The server turns the creature back before a step would exceed it. Loss
of sight or departure can transfer attention to a nearby hero. With no
eligible target, the creature returns along its validated steps. This
history is bounded at 256 steps per pursuit. A full history or a blocked
step also ends pursuit. On return the creature cannot attack, take a primary
hit or earn the attacker XP. It regenerates half its maximum HP per
second and reaches full HP at home. No client can specify the return
path, select the creature's victim or change its health.

At zero HP the server blocks movement, attacks, looting, equipment changes
and quest advancement. Keep sending idle input to observe recovery.
The native death system applies the regional penalty and schedules a
return to the origin near Hegga. Loading a saved zero-HP hero resumes
the five-second wait without applying the penalty again. Refresh inventory
after recovery. The West Field camp is in the native low-risk region.

## Knight's Hew

Use the [West Field population](ODYCER_CATALOG.md#west-field-population)
and a Knight with the starting main hand equipped. POST to `/uo/attack`
using the latest creature instance and an independent increasing sequence.

```json
{"ask":42,"session":"<handle>","skill":"sk_hew","target":"<creature actor>","sequence":1}
```

Opcode 40 uses `!BIIQ` with action 1 for Hew, admission nonce, sequence
and target. Opcode 44 echoes those fields and appends `!BIIQ` with result
code, applied damage, remaining health and attacker XP. In order from zero
the results are `ok`, `stale`, `invalid_target`, `unavailable`,
`out_of_range`, `obstructed`, `cooldown` and `defeated`. Only successful
hits return `damage`, `hp` and decimal string `xp` through the gateway.
Consume a sequence even on refusal. On a lost response reconnect and
read the journal and nearby population before choosing another action.

Zig checks the selected living character, world, session, class, gear,
living creature, 3D range, traversable grid segment and cooldown. It uses
the native damage calculator, corpse and death systems. The Sky profile
credits only the authored monster XP before checkpointing the character.
The grid segment check approximates melee clearance on one terrain layer.
World population is rebuilt on restart. Pending respawn timers and
unclaimed corpses do not survive restart.

### Archer Quick Shot

Update the private Zig handler before exporting the new creature index.
Older strict decoders may reject the additional `sk_quick_shot` field.
Regenerate the West Field profile from the same catalogue as the starting
kits. A missing skill disables that action on the server.

With an Archer selected and the Ashwood Bow equipped, send the same
`/uo/attack` intent with `"skill":"sk_quick_shot"`. Use action 3 on opcode
40 and share the sequence with Hew. Action 2 stays reserved for pickup.
The gateway checks the echo, including the action. Zig checks the native
ranger class, level, equipped kit weapon and durability. It applies the
authored instant hit (8–11 physical damage before mitigation, 30 m in 3D,
one second global cooldown) against the current actor position. The
piercing profile uses the native physical calculator. Separate piercing
resistance and the arrow visual are still pending.

A first wound can start pursuit outside the 8 m proximity scan. An
engaged creature keeps its current target. The usual leash, return
immunity and initial attack delay apply. The terrain check follows
walkable edges on the exported layer. It cannot resolve shots above
low cover. Test a blocked edge, the wrong class, a removed bow, a shot
beyond 30 m and an immediate repeat. Verify that neither client sees
extra damage and only the killer receives XP. The base award is 15 before level scaling.

### Mender Dawn Spark

Upgrade the private Zig handler, regenerate the West Field creature index
and update the gateway and Unreal client together. The new index includes
`sk_dawn_spark`. Older strict index readers can reject this field.

On the Mender's connection, send `"skill":"sk_dawn_spark"` in the same
`/uo/attack` intent. Opcode 40 action 4 shares the attack sequence with
Hew and Quick Shot. Zig requires a living healer with an equipped,
durable Curlwood Crook and a visible enemy within 25 m. The profile
exports level, 3D range, damage and cooldown from the game catalogue.
Zig maps the authored light damage to the native holy damage type.
The spell rolls 8–10 before mitigation and uses a one-second global
cooldown. The server resolves it immediately. The client plays a cast
and an impact effect after confirmation. The projectile travel visual
and allied healing remain pending.

For a negative test, stand between 25 and 30 m from a Driftstone.
Dawn Spark should return `out_of_range`. Trying Quick Shot on that
Mender should return `unavailable`. At closer range verify the same
refusal after removing the crook, then re-equip it. A blocked segment
should return `obstructed` and an immediate second cast after a hit
should return `cooldown`. Observe the same HP from another session.

### Skirmisher Twin Cut

Regenerate the West Field export with the matching private Zig handler.
The strict creature index now requires `sk_twin_cut`. The exporter checks
the class, slot, target, damage type, hit count and timing. The 180 ms
interval follows the default for successive hits in `BSCombatComponent`.

Send one `/uo/attack` request with `"skill":"sk_twin_cut"`, the selected
target, session and next attack sequence. Opcode 40 action 5 starts the
one-second cooldown. Zig requires the adventurer class and a usable pair
of Needle Daggers in the main hand. Each strike rolls 5–7 slashing damage
before mitigation. A lethal first hit ends the attack immediately.

If the target survives, the world tick schedules the second strike for
180 ms after the first. It checks the session and character selection,
life, equipment, 2.2 m reach and clear path again. A disconnect cancels
the pending strike. The gateway reads opcode 40 action `0x85` with the
original sequence and target to collect the result. A pending reply
allows another read. A completed receipt can be consumed once and expires
after ten seconds. Polling cannot trigger damage.

On success, `hits` lists the actual HP losses and `damage` is their sum.
If the second strike is refused, `interrupted` explains why the response
contains only the first hit. A lethal second strike uses the same death,
XP and corpse handling as a lethal first strike.

To verify timing, watch HP from another session while withholding the
receipt request. Check that a replay or a foreign session cannot claim
the receipt. Repeat with the daggers removed between strikes and check
for zero additional damage. On logout inspect the server log as well as
HP. A Driftstone can heal on returning home.

### Mage Rune Bolt

Upgrade the private Zig handler, West Field export, HTTP gateway and UE
client together. A strict reader predating `sk_rune_bolt` can reject the
new creature index. Keep `/uo/cast-result` available wherever the gateway
accepts `/uo/attack`. Both use the same authenticated session.

1. Send `/uo/attack` with the selected session, `skill` set to
   `sk_rune_bolt`, target entity ID as a string and a fresh sequence.
   Opcode 40 action 6 requires a living Mage with a usable Shardtip Staff,
   a visible enemy, a clear segment and at most 30 m of separation.
2. A `pending` reply starts the client presentation. Keep sending input.
   The server owns a 1,500 ms timer. An accepted displacement before
   launch interrupts the spell, even if the player immediately returns.
   A second cast while the first is outstanding returns `cooldown`.
3. At launch Zig checks eligibility again and schedules impact using the
   3D distance and the exported speed of 35 m/s. At impact it checks
   class, gear, life, path and range again, then rolls 16–20 rune damage
   through the native magical damage calculator. Moving after launch
   alone does not interrupt the projectile. Leaving range can still
   prevent impact.
4. Poll `/uo/cast-result` with the original session, sequence and target.
   Opcode 40 action `0x86` reads the server receipt. Pending replies carry
   no damage, HP or XP. The first terminal read consumes the receipt.
   A foreign session, wrong target or repeated read gets `stale`.
   The tick resolves damage independently of polling. A later accepted
   cast can replace an unread result. Read the result before recasting.

For a timing check, stand 18 m from a stationary Driftstone. A second
session should see unchanged HP after 1.6 seconds and a hit after about
2.02 seconds, even if the caster has yet to read the result. Repeat with
movement during casting and with the staff removed before launch.
Neither attempt should reduce HP. Test a blocked line and a target beyond
30 m separately. Close the session to discard its pending work.

### Level progression

Export a fresh West Field catalogue with the matching private Zig build.
The optional `progression` record in the creature index comes from
`classes.json`. Older strict readers may reject the additional field.
An older index without this record still uses base XP and fixed health.
The game client supplies neither level nor XP.

The server rounds solo kill XP after applying the level gap. Each level
above the hero adds 10% up to five levels. For lower enemies it uses
`t²(3 − 2t)` where `t` is one minus the level difference divided by 5.5,
clamped to the unit interval. A level 2 Driftstone gives 17 XP to a
level 1 hero, 15 to a level 2 hero and zero to a level 8 hero.

The journal returns `level` and `xp` within the current level. The first
two thresholds are 100 and 150. Extra XP carries over until level 25,
where earning stops. Each promotion adds 20 base HP and restores living
heroes to full health. Primary attack power scales by 8% of base per
level above the first. The welcome reward uses the native quest checkpoint
to save level, remaining XP, HP, position, silver, bag and journal together.
The server applies the promotion after the checkpoint accepts the update.

The current kits have no kill XP bonus. Equipment modifiers, shared
party awards and class trainer unlocks remain outside this integration.
The badge's quest bonus is relevant to future quests. It cannot be worn
before it is earned in the welcome quest.

#### Migrating flat XP

The pre-curve West Field profile stored lifetime XP at level 1. With the
curve enabled, layout 5 requires XP **below** the next threshold. Changing
the gateway layout alone cannot convert a save.

1. Rehearse on an isolated copy with its matching checkpoint store. Keep an
   untouched backup. Confirm that the source used flat XP, level 1 and
   100 maximum HP. Stop if profiles have different origins or custom HP.
2. Install a dedicated Zig build supporting `UO_GAME_TEMPLATE` (`4225047c5`)
   and export the West Field index with `progression`. Duplicate the profile
   and add-on (`templates/game_profiles/` + `templates/game_addons/`) with
   `"convert_flat_xp": true` on the GameServer only (keep it `false` in the
   shipped `sky_west.json` and on fresh worlds). Stop the old server cleanly
   before restoring or preparing PostgreSQL and start the upgraded server with
   a virgin or head-coherent SQLite sidecar (`DB_SQLITE_FALLBACK_PATH`) so
   `character_write_clock` never triggers `CharacterExternalHeadConflict`
   (selection status `3`).
3. Enter each affected hero through the normal gateway. Conversion runs
   on the first accepted movement input, including the stationary entry
   sample. It uses the mounted character's guarded checkpoint before
   publishing the new stats. It never grants items, silver or quest credit.
   Living heroes refill on promotion. Zero HP stays zero during conversion.
4. Compare the journal, inventory IDs, position and vitals after restarting.
   For example, 100 flat XP becomes level 2 with 0/150 XP and 120 maximum HP.
   A second entry must produce no additional conversion. Heroes below the
   first threshold and heroes already above level 1 are skipped.

This is a per-character migration. Offline heroes remain unchanged until
they enter. Audit remaining profiles before removing the flag and restarting.
Do not use it to reinterpret existing higher-level XP or to change curves.
A rollback requires the matching pre-upgrade data and server configuration.

#### Integration prompt for party experience

~~~text
Extend Broken Sky's dedicated Ultimate Odycer profile to share XP through
the native party roster. Read BSCombatSubsystem.cpp and classes.json for
eligibility, level gaps, splitting and rounding. Resolve participants and
worn bonuses on Zig. Keep non-party and other server modes unchanged.
Use two disposable accounts to check a nearby member, a distant member,
departure before death, replay and restart. Compare both journals and
bags after reconnect. Document remaining gaps. Never touch production.
~~~

### Timed replacement

The world tick uses a monotonic timer starting at death. On the first
eligible tick after the authored delay (45 seconds), Zig creates a
full-health Driftstone at the original spawn point with a new entity ID
and spawn incarnation. The old corpse and its unclaimed drops expire.
If allocation fails, the server retains the corpse and retries later.

To check the transition, keep two heroes within visibility range. Observe
the other two creatures while waiting. The replacement must have the
same level and position on both clients. Send a new Hew and pickup request
using the dead actor's ID. Both must return `invalid_target`. Kill the
new actor, collect its drops, then reconnect after a restart. A fresh
Knight with two kills and no other XP should have 30 XP. Compare both
inventories by item ID, name and quantity.

## Picking up Driftstone drops

After `defeated`, POST `{"ask":7,"session":"<handle>","sequence":1,"target":"123"}`
to `/uo/loot`. Use the defeated actor's decimal ID and a separate increasing
pickup sequence. Stay within 2.5 metres. The gateway sends opcode 40 with
`!BIIQ` (tag 2, admission nonce, sequence, target). Opcode 44 echoes those
17 bytes and appends a result byte, in order from zero through eight,
`ok`, `stale`, `invalid_target`, `unavailable`, `out_of_range`, `obstructed`,
`empty`, `already_looted`, `not_owner`.

The server checks world membership, character health, range, grid clearance,
ownership and corpse identity. The native solo transfer checks the spawn
incarnation and records the award before publishing inventory. An expired
roll can return `empty`. Refresh the bag after a decision or a reconnect.
Never infer the items from the kill or roll them on the client.

## Reading the bag

After entering, POST `{"ask":6,"session":"<opaque handle>"}` to
`/uo/inventory`. Refresh on opening the bag and after a reward. Replace
the entire view on success. Never add quest counters to the returned stacks.
Discard the view on logout or transport failure.

The gateway sends opcode 50 with bytes `00 05` and the admission nonce
(big-endian uint32). The dedicated profile checks the selected character,
world and nonce before invoking native inventory view 5. Require a server
build with this check. Earlier builds ignore this request. A timeout ends
the session. The profile ignores direct inventory mutations.

Opcode 51 must carry the native `ff 49 48 02` layout. The JSON result has
`silver` as a decimal string and `items` as an array. Each stack contains
`id`, `template` (decimal strings), `name`, `quantity`, `durability`,
`maxDurability`, `quality`, `kind`, `equipped`, `slot` (nullable), `healing`
and `defense`. The template field is a 32-bit display hint. Different keys
can share its low bits. Never use it to authorize an action.

The optional kit profile resolves the class on Zig and loads the item
templates server-side. The gateway rejects client-supplied gear, slots
and starting balances. Existing characters retain their original inventory.
Compare reward deltas against each character's own starting bag.

## Equipment intents

POST to `/uo/equipment` after entering. Use the decimal instance ID from
the selected stack in the latest bag. For example, replace the placeholder
and sample ID with the current session and an owned item.

```json
{"ask":7,"session":"<opaque handle>","sequence":1,"action":"equip","item":"234829"}
```

Use `equip` or `unequip`. Start the equipment sequence at one and increase
it independently of movement and quest sequences. Send one request at a
time. Zig chooses the slot using the full template identity and checks the
mounted character, class, current occupant and world scope. Remove the
current item before equipping another. Supported items are the hero's
installed [starting kit](ODYCER_CATALOG.md#optional-class-kits) and the
Reeve's Badge. Food and generic UO starter items cannot be equipped here.

The gateway sends opcode 50 with marker `e1`, action byte 1 or 2, and
three big-endian uint32 values for the nonce, equipment sequence and item
ID. The dedicated profile validates the intent before calling the native
equipment handler. Opcode 51 returns the action byte on success or
`ff 45` and a refusal code (0 changed, 1 stale, 2 unavailable). The
gateway then reads the complete bag. Replace the displayed snapshot on
every decision, including refusals. On transport failure, reconnect and
read the bag before taking further action. Never retry a toggle blindly.

## Eating a Millwheel Loaf

Use the [food template](ODYCER_CATALOG.md#millwheel-loaf) and West Field
profile. POST to `/uo/consume` using the selected stack's decimal instance ID.

```json
{"ask":7,"session":"<handle>","sequence":1,"item":"123","operation":"2012f5c2229944768be5b9da4551b643"}
```

Generate a fresh nonzero 128-bit operation ID for each new action. Send
32 lowercase hex digits. On an uncertain result, reuse the same operation
and stack ID with a fresh sequence. The gateway sends opcode 50 with
`!BIII16s` (0xe2, admission nonce, food sequence, item ID, operation).
Opcode 51 echoes the request and appends one byte. Codes 0–7 mean
`ok`, `stale`, `unavailable`, `full`, `fighting`, `eating`, `replayed`,
and `conflict`. Replace the bag from the response and observe HP on
movement replies. Never grant health locally.

Zig checks the selected hero, world, session, stack, life and combat
state. One accepted request removes one unit. The native inventory-use
receipt and character checkpoint share a local transaction. Replays on
that server cannot start another heal or spend a second unit. Reusing the
operation for another stack returns `conflict`. Keep the server's SQLite
outbox across restarts. These receipts are local to that outbox.

After combat, wait six seconds. Eating restores up to one full health bar
evenly over ten seconds, capped at maximum HP. Combat interrupts the
effect. Session loss or server restart ends the remaining healing time.
The consumed unit stays spent. The server checkpoints health at completion.

## Recovery during travel

The private server tracks movement separately for each admission.
On a valid input from a living character, Zig checkpoints unsaved
travel after one second at rest or thirty seconds of continued travel.
Travel saves are rate-limited to one attempt per five seconds per
character. Keep sending idle inputs while stationary. Rejected movement
never sets a new location. A process crash can roll back movement since
the last durable checkpoint. Inventory transactions have their own
immediate commit boundary.

## Trading with Alder

Use the [optional West Field stall](ODYCER_CATALOG.md#alder-cobbs-stall)
and a server that supports inventory request 50 with discriminator
`0xe3`. POST to `/uo/shop` with the usual `ask`, `session`, a positive
increasing shop `sequence` and one of these actions.

| Action | Additional fields | Server response |
|---|---|---|
| `browse` | None | Vendor ID, name, position and ordered offers |
| `buy` | `vendor`, `offer`, `operation` | Decision and refreshed bag with silver |
| `sell` | `vendor`, `item`, `operation` | Decision and refreshed bag with silver |

Use decimal strings for IDs. Sell by the exact item instance in the bag.
Each trade handles one unit. Generate a fresh nonzero 128-bit operation
ID in 32 lowercase hex digits. After a lost reply, browse again to get
the current actor ID and retry with the **same operation** and a fresh
sequence. A committed request returns `replayed`. Changing its action
or selector returns `conflict`. Keep the SQLite outbox with the world.
Receipts are scoped to that database, account and character.

Browsing is available across the zone. Trading requires a living player
within three horizontal metres, a clear segment and a valid world and
vendor. Zig calculates the price and prepares the complete bag with
UO's merchant system. The checkpoint, balance and receipt commit before
the live inventory changes. Alder buys back only his three foods for
half the price rounded down, with a one-silver minimum. Purchases use
a new slot. Batch orders, merging purchases into stacks and other merchants
remain unsupported. See [Alder in Unreal](ODYCER_CLIENT.md#alder-in-unreal)
for the controls and a restart check.

### Character selection refusal statuses and mount prefetch

Opcode `22` (`character_select`) uses either an 8-byte payload (`!Q`, flat/legacy mode) or a 41-byte `sha256_v2` payload (`!QB32s`: 8-byte big-endian character ID, version byte `2`, 32 raw SHA-256 bytes of `broken_sky_zone.json`). On West Field (`27b6cccc1fadad28ee3f494a7b3c03fc9d811677dbc88e9dfa2094f34d3c2987`), Zig echoes the 41-byte acknowledgement before mounting the character and returning the 36-byte success payload. Any refusal returns 9 bytes (`!QB`: character ID + status byte, see `character_wire.zig:selectionRefusalStatus` and `broken_sky.zig:97-105`):

- `1`: generic refusal (ownership, invalid payload or internal error).
- `2`: revision conflict or catch-up pending (`CharacterRevisionConflict`, `*PendingCatchup`, `CharacterSidecarRecoveryPending`). The gateway (`server/odycer/world.py:240-242`) retries with a short backoff while reloading full prepared state.
- `3`: external head conflict or operator quarantine (`CharacterExternalHeadConflict`, `CharacterRecoverySidecarConflict`, `CharacterSidecarIntentPending`, `CharacterCommitOutcomeUnknown`, `*Quarantined`). Stop immediately without looping; reconcile PostgreSQL `character_write_clock` against the server's SQLite sidecar (`DB_SQLITE_FALLBACK_PATH`). Never mutate PostgreSQL directly while a sidecar holds an older `(generation, revision)` head.
- `4`: `ShardHandoffExpired`.
- `5`: incompatible terrain profile or SHA-256 digest (rejected before mounting or acquiring any persistence lease).

#### Wire opcode summary (Unreal gateway <-> Zig TLS)

| Opcode | Message (`core_types.zig`) | Purpose |
|---:|---|---|
| `1` / `2` | `handshake_request` / `handshake_response` | TLS handshake, client version `1.0.0`, JWT proof, 32-byte `manifest_hash` |
| `3` | `disconnect` | Graceful session teardown |
| `10` / `11` | `login_request` / `login_response` | LoginServer authentication (`player_id` + JWT) |
| `13` / `14` | `authenticate_request` / `authenticate_response` | GameServer session admission (follows opcode `95` `session_resume_token_push`) |
| `20` | `character_create` | Hero creation (class kits when `broken_sky_kits.json` is installed) |
| `22` | `character_select` | 8-byte legacy or 41-byte `sha256_v2` selection + refusal codes `1`–`5` |
| `23` | `character_list` | Owned character summaries |
| `31` | `movement_request` | Authoritative directional step + private snapshot (layout `1`/`2`/`4`/`5`) |
| `40` / `44` | `attack_request` / `combat_result` | Combat & loot (`1` Hew, `2` loot, `3` Quick Shot, `4` Dawn Spark, `5`/`0x85` Twin Cut, `6`/`0x86` Rune Bolt) |
| `50` / `51` | `inventory_request` / `inventory_update` | `00 05` full bag (`ff 49 48 02`), `0xe1` equipment, `0xe2` food, `0xe3` shop, auctions and mail, `0xe6` crypt snapshot |
| `70` | `interact_request` | Dawnglade quest dialogue (Hegga, Maera) |
| `248` | `server_status_request` | Read-only GameServer population and version probe |
| `580` | `world_spawn_select` | Nonce-bound `vates_carte` world allowlist check |
| `587` | `player_roster` | Bounded presence snapshot and client acknowledgement |

#### Multi-client mount prefetch (`UO_MOUNT_PREFETCH=1`)

On Zig Server V2 builds including commit `e4a17abe1` (`src/networking/mount_prefetch.zig`, `src/game/character_persistence.zig`, `src/networking/server.zig`), setting `UO_MOUNT_PREFETCH=1` on `mmorpg-server` (optionally with `ODYCER_TICK_PROBE=1` to log `CHARACTER_SWAP_BREAKDOWN` and `MOUNT_PREFETCH`) moves PostgreSQL loading and durable ref claiming (`claimCharacterRefDurableObserved`) off the simulation tick while preserving `CharacterRevisionConflict` (status `2`) and `CharacterExternalHeadConflict` (status `3`).

- **Measured gain (`e4a17abe1`)**: in-tick `claim_ref_ns` drops from **~115 ms** to **0.015 ms** (15 µs), eliminating tick stalls during concurrent Unreal 5.9 client logins.
- **43-byte path measurement (19 Dec 2026, build `7c5b5a571`)**: `claim_ref_ns` = **4,928,200 ns** with `UO_MOUNT_PREFETCH=0` vs **9,000 ns** with `=1` (~548x), one `MOUNT_PREFETCH consumed=1` line and no conflict. Scope: one TLS client per case; a second simultaneous session on the same account is refused by this build, so the multi-client gain is not measured here. Proof: [prefetch_43b_proof.json](evidence/prefetch_43b_proof.json).
- **Wire scope (`mount_prefetch.zig`, `broken_sky.zig:permitsCharacterSelectPrefetch`)**: one speculative worker slot per world with transparent fallback to the synchronous path on saturation or pipelined packets; `MountPrefetch.submit` accepts both 10-byte legacy `character_select` frames (`broken_sky_flat` / standard) and 43-byte `sha256_v2` West Field frames after fail-closed TLS + terrain SHA-256 validation (mismatched clients fall back to the synchronous status `5` refusal without acquiring any persistence lease).

## Verification gates

Run `python -B -m unittest server.odycer.test_shop server.odycer.test_catalog server.odycer.test_inventory server.odycer.test_world server.odycer.test_gateway server.odycer.test_bridge`
from the repository root. These tests use simulated transports. Separately,
connect two disposable users to real servers, try selecting each other's
characters, walk in opposite directions and verify mutual updates. Replay a
sequence and submit coordinates. Both must fail. Disconnect one player and
check removal, then reconnect and repeat after restarting the test GameServer.
Compare saved position and character count. Repeat with two actual game clients
and complete a quest, loot and spend a reward before calling this playable.
