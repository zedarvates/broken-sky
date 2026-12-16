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
between interactions. Coordinates, balances, reward quantities and target
IDs are never accepted as inputs. Unknown actions and extra fields fail as
`bad_request`. A successful HTTP exchange still requires checking `result`.

| Result | Client behavior |
| --- | --- |
| `ok` | Render the returned phase, level, XP, silver and inventory counts. |
| `out_of_range` | Move closer using normal input. |
| `wrong_stage` | Refresh the journal. Avoid replaying an earlier action. |
| `stale` | Discard the response and verify the active session. |
| `not_installed` | Hide the quest and check the server fixture. |
| `unavailable` | Reload the journal and check the server log before retrying. |

The pilot points are stationary on the flat test world. A three-metre
server-side radius gates the interactions. `point` contains X and Z in
metres. XP and silver are decimal strings to preserve 64-bit precision.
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

The interaction points do not provide NPC appearance, dialogue choices,
navigation, or visibility checks against the valley terrain. Those features
need the matching map, NPC actors and client presentation.
