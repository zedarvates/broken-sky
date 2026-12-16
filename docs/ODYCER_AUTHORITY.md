# Moving Broken Sky gameplay to Ultimate Odycer

The [login integration](../server/odycer/README.md) keeps the Unreal realm.
The experimental `/uo/` routes instead attach one TLS connection per player
to a dedicated Ultimate Odycer Zig GameServer. They require a compatible
server build supplied separately. The public fork alone cannot run that server.

## What owns each decision?

| Area | Zig profile today | Remaining work before switching the game |
| --- | --- | --- |
| Identity and admission | LoginServer authenticates. GameServer checks the manifest, account and selected character. Optional [class kits](ODYCER_CATALOG.md#optional-class-kits) cover five classes. | Map races, appearance and alternate outfits. |
| World and collisions | UO test world `vates_carte` with optional [Dawnglade capsule grid](ODYCER_ZONE.md) enforced by Zig | Verify rendered L_Zone play, then extend the single-layer grid to dynamic obstacles and full map coverage. |
| Movement | Direction input, elapsed time and final position resolved by Zig | Integrate walking, jumping, swimming, mounts and gliding with visual prediction and correction. |
| Presence | Scoped player rosters, authoritative positions and removal in the [UE development client](ODYCER_CLIENT.md) | Validate L_Zone interpolation and locomotion visually. Add server-driven appearance and equipment. |
| NPCs and combat | Unavailable through the gateway | Map spawn, AI, ability and effect templates. Validate range, cooldowns and defeat on Zig. |
| Loot, inventory and economy | The welcome quest grants two item types and currency. The gateway reads the selected hero's native bag. | Add item use, loot rolls, trades and purchases in durable transactions with unique operation IDs. |
| Quests and progression | Optional [welcome quest](ODYCER_QUEST.md) with two server-side interaction points | Convert remaining objectives and effects. Verify retries and interrupted checkpoints. |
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
| `/uo/logout` | none | Handle invalidated |

For example, after entering, send one request at a time and increase the sequence.

```json
{"ask":5,"session":"<opaque handle>","sequence":1,"dx":1,"dz":0}
```

Each axis is an integer from -1 to 1. Send zeroes when idle to read updates.
Zig caps each step at 100 ms and normalizes diagonal input. Replace the peer
set on a newer generation. Reconcile the local display to the acknowledged
position even when blocked. Never send speed, elapsed time or coordinates.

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

## Verification gates

Run `python -B -m unittest server.odycer.test_inventory server.odycer.test_world server.odycer.test_gateway server.odycer.test_bridge`
from the repository root. These tests use simulated transports. Separately,
connect two disposable users to real servers, try selecting each other's
characters, walk in opposite directions and verify mutual updates. Replay a
sequence and submit coordinates. Both must fail. Disconnect one player and
check removal, then reconnect and repeat after restarting the test GameServer.
Compare saved position and character count. Repeat with two actual game clients
and complete a quest, loot and spend a reward before calling this playable.
