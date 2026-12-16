# Welcome quest interaction contract

This is a private test profile. Use the [catalogue exporter](ODYCER_CATALOG.md)
and a compatible Ultimate Odycer build. Place the exported `broken_sky.json`
beside the test server's configuration and stage the corresponding JSON
templates before startup. Check the server's admission report. Use
`UO_BROKEN_SKY=1` on the test process and the [gateway setup](ODYCER_AUTHORITY.md).

## Send an intent

After `/uo/enter`, POST to `/uo/quest`. Use a separate increasing positive
integer sequence for quest calls, starting at 1 per session.

```json
{"ask":11,"session":"<opaque handle>","sequence":1,"action":"journal"}
```

| Action | Server decision |
| --- | --- |
| `journal` | Read progress and the current interaction point. |
| `accept` | Accept The Reeve's Welcome near Hegga if the character is eligible. |
| `talk` | Credit the conversation near Maera and attempt to finish the quest. |

Use the next sequence for each new request. Keep sending movement intents
between interactions. In grid sessions, read the current `actor` string
from the matching entry in `npcs` on enter or input. Send it as `npc` for
`accept` (Hegga) and `talk` (Maera). Replace the placeholder below.

```json
{"ask":12,"session":"<opaque handle>","sequence":2,"action":"accept","npc":"<current Hegga actor>"}
```

Opcode 70 uses `!BIIBQ` for targeted grid actions (version 2, nonce,
sequence, action, actor). Omit `npc` for journal reads and all flat
requests, which use `!BIIB` version 1. Coordinates, balances, reward
quantities, unknown actions and extra fields fail as
`bad_request`. A successful HTTP exchange still requires checking `result`.

| Result | Client behavior |
| --- | --- |
| `ok` | Render the returned phase, level, XP, silver and inventory counts. |
| `out_of_range` | Move closer using normal input. |
| `wrong_contact` | Refresh the snapshot and check the instance for this action. |
| `wrong_stage` | Refresh the journal. Avoid replaying an earlier action. |
| `stale` | Discard the response and verify the active session. |
| `not_installed` | Hide the quest and check the server fixture. |
| `unavailable` | Reload the journal and check the server log before retrying. |

Zig checks the live contact and a three-metre 3D radius for each interaction.
`point` contains X and Z in metres. After [grid admission](ODYCER_ZONE.md#profile-check-at-admission)
the v2 journal includes a finite `height` in metres from the server grid.
The gateway requires exactly 51 bytes for v2 with the elevation appended
as a big-endian float. Flat sessions retain the 47-byte v1 response. XP and silver are decimal strings to preserve 64-bit precision.
Badge and loaf counts cover the bag only. The client must never apply
the reward locally.

## Acceptance checks

With two fresh accounts, request a conversation before acceptance, repeat
acceptance, then talk from the wrong location. Check the refusal and the
unchanged balances each time. Walk the first character to Maera, finish
the quest and compare the reward to the source catalogue. Repeat the
interaction, check the second character, log out and restart the isolated
GameServer. Require identical journal state and item counts after re-entry.
Test a full bag and interruption during the checkpoint independently.

Check that both grid contacts remain visible after completion. Repeat
with a player ID and the other contact's ID and verify unchanged rewards.
NPC navigation, dialogue choices and line-of-sight checks remain open.
