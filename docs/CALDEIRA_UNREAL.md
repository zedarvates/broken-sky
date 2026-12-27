# Caldeira XL in the Unreal 5.9 client

The native stone hint and Close button use English unless Unreal is running in French. Inside the workshop, use English or Français to change the browser language independently. The browser remembers the choice locally.

The Win64 Development and DebugGame plugin is opt-in. The score stone is a
temporary local object on L_Zone, eight metres east of the Long Look blessing.
Its ground trace uses X -79900 and Y -34400 in centimetres. No level asset changes.

1. Build BrokenSkyEditor following [BUILDING.md](BUILDING.md). Start one
   [workshop service](CALDEIRA.md) on the same machine before opening the panel.
   Use a trusted local machine. The loopback port must belong to that service.
2. Launch the development client with `-CaldeiraLocal` and no addon variable
   for port 8766. For a managed launch, give both processes the same enabled
   `BS_CALDEIRA_ADDON` value from the registry (port 8765 in the example package).
   Ensure the checkout includes `game/Plugins/Caldeira` before building. Approach within 4.5 m
   with a clear line of sight. Press F8 or click the stone. The embedded browser
   requires CEF and a rendered viewport.
3. Players can inspect times and form groups. For staff testing, expand
   Administration and enter the one-time pairing code from the linked service.
   Keep WebAdmin credentials in the terminal. The GM can edit encounters.
   The admin can also restore revisions and change instance settings.
4. Lock staff access before closing. Close (Fermer in French) and leaving range close the viewport
   panel. Closing the panel is not a WebAdmin logout. Stop the local service when done.

The [Before & after guide](CALDEIRA.md#before--after) is served inside the existing F8
browser. It also opens from the boss editor. It needs no separate Unreal window,
external navigation or staff grant. Closing the guide returns to the editor.
For a private engine check, compare both entry points at 1280 × 720, switch
languages, check the stills, animation and prompt selection, then confirm that
closing the guide preserves an unsaved draft. Distinguish the archived views
inside the guide from fresh evidence of the current build.

## Reproduce in a private checkout

In a cone-mode sparse checkout, check `git sparse-checkout list` first. If
Caldeira is absent, use `git sparse-checkout add game/Plugins/Caldeira` from
the repository root. Check that the descriptor and three source files appear
in `git ls-files -v game/Plugins/Caldeira` without the skip-worktree flag.
Build the editor target and look for the Caldeira module in the build output.
Old files under Binaries alone cannot register the plugin.

Run from the root with a fresh test slot and a disposable service.

~~~powershell
$slot = 'Test_Caldera_' + [guid]::NewGuid().ToString('N')
& ./game/Tools/run_game.ps1 -Map /Game/BrokenSky/Maps/L_Zone -Test Tools/Tests/caldera_gate.txt -Width 1280 -Height 720 -MaxFps 40 -TimeoutSeconds 500 -Extra @('-CaldeiraLocal',"-BSSaveSlot=$slot")
& ./game/Tools/Online/run_online.ps1 -Test online_caldera -Name ("caldera_" + [guid]::NewGuid().ToString('N')) -NoCrowd -Width 1280 -Height 800
~~~

For matched captures, run the gate scenario once with
`BS_CALDEIRA_ADDON=1:0:8766:normal:45:1` on the **client only**. Then run it
with `1:1:8766:normal:45:1` on both the workshop and the client. An explicit
disabled flag takes precedence over `-CaldeiraLocal`. Use a separate test slot
and user directory for every pass. Preserve the PNGs and logs before repeating
the same shot names. F8 should only open the panel in the enabled pass.
Check the log for stone placement, panel open, page loaded and panel closed
before the scripted relocation. The rune at the final destination belongs to
the original level.

Use [caldera_guide.txt](../game/Tools/Tests/caldera_guide.txt) on the enabled
client with the same map, resolution and frame cap. Start in English with a
fresh browser profile and the [local comparison images](CALDEIRA.md#optional-local-images).
The script sends keys and pointer events through Slate. Its screen coordinates
are specific to 1280 × 720. Run in windowed mode for hardware cursor support.
Inspect every image, including the two animation frames. A successful script
exit alone cannot confirm which browser control received a click.

The online scripts drive movement, F8 and screenshots. They do not grant rights
or perform privileged operations. Role tests require a separate isolated harness
or two operators. Check both client logs for page load, close and quit, the
server summary for errors, and all ten images. Use one staff session per run.
Join a player to revision 1, start, change guardian health from 500 to 780,
then form and start another group on revision 2. Verify the GM cannot restore.
In an independent admin run restore revision 1 as revision 3. Check both
running groups still have their original health and revision.

## Attack patterns

Open Bosses and mini-bosses from the score stone as GM or admin. Choose an
encounter, then **Area and timing** beside an ability in the desired phase.
The map uses the published layout. The offline HTML uses the bundled layout.

* The diamond anchors the 17 × 17 grid to the selected boss. Click to place
  a disk, ring, line, cone or cross. Change range and rotate in quarter turns.
  Free brush adds or erases cells by dragging. Saved zones reopen as editable
  cell masks. Only floor tiles can be hit. Walls do not shield a marked tile.
* Choose a warning of 1–15 seconds, 1–6 impacts and an interval of 0.25–10
  seconds. Preview plays the sequence. Keep the draft and publish the
  profiles for future runs. Immediate counterattack removes that ability's mask.
* The server selects the phase after applying the player's strike. An enemy
  can skip a phase when hit hard. Its attack cycle pauses during the volley.
  At each impact every player still inside adds one penalty to the group.
  Changing the revision leaves existing runs and scheduled impacts untouched.
  The local simulation assumes one player takes all hits.
* Export all four profiles to keep zones and timings. Single UO BossTemplate
  export omits the local extension. The standalone dungeon runs classic solo
  rules. Run the Python service to play with the edited patterns.

## Two Unreal clients on a Zig GameServer

The private `broken_sky_west` profile covers Dawnglade. Its F8 entrance is
at server X 0, Z −3 metres, within 4.5 metres of the starting area. This is
a native 3D chamber built at runtime in the Unreal plugin. Each group uses
a private ECS instance and roster scope. Dawnglade keeps the return position.
The solo stone at Long Look keeps the workshop and SQLite history described
above. The two services use separate sessions.

1. Use the private [West Field setup](ODYCER_CLIENT.md#select-the-west-field-grid)
   and a private Zig Server V2 checkout with `sky_caldeira.zig`, the matching
   map, the Caldeira admission counter and the Broken Sky packet handler.
   The private server sources live outside this repository. When changing
   the shipped layout or encounters, run the following from the Broken Sky
   root before rebuilding the two targets. Set `$ZigRoot` to that checkout.

   ~~~powershell
   python -B server/caldera/export_zig.py "$ZigRoot/src/networking/handlers/sky_caldeira_map.zig"
   pwsh -File game/Tools/build.ps1
   ~~~

2. Build the private LoginServer and GameServer with
   `zig build build-player-journey-e2e` using an isolated installation prefix.
   This server checkout reads `UO_BROKEN_SKY=1`, the lower-case SHA-256 of
   the installed West Field JSON in `UO_BROKEN_SKY_ZONE_SHA256`, and
   `UO_SKY_CALDEIRA=1` on the GameServer only. Leave `UO_GAME_TEMPLATE` unset.
   Set options.private_dungeons to true in the runtime gameplay.json
   before starting the private GameServer. Entry fails closed when disabled.
   The level requirement is 5. The separate `test-level-one`
   value is accepted only with `ENVIRONMENT=development` for fresh test heroes.
   Omission disables Caldeira. Use a disposable database for trials.
3. Configure the local launcher with the LoginServer and GameServer addresses,
   ports, trusted CA, issuer and world manifest from the private setup. Use
   `BS_ODYCER_HOST`, `BS_ODYCER_PORT`, `BS_ODYCER_GAME_HOST`,
   `BS_ODYCER_GAME_PORT`, `BS_ODYCER_CA`, `BS_ODYCER_ISSUER` and
   `BS_ODYCER_WORLD_MANIFEST`. Use a separate terminal for each owned test
   character. Both prompts read the account interactively.

   ~~~powershell
   python -B server/caldera/zig_client.py --engine "$env:BROKEN_SKY_ENGINE" --hero Aldric
   python -B server/caldera/zig_client.py --engine "$env:BROKEN_SKY_ENGINE" --hero Brenna
   ~~~

4. Open the party panel with P. Use U to invite the nearest other player,
   then P and Y on the second client to accept. Close the party panels.
   Gather at Dawnglade and press F8 on each client. Enter starts or ends
   the run for the leader. Hold WASD to move relative to the camera. Mouse
   movement controls yaw and pitch. Q and E also turn continuously. Space
   jumps. Keys 1–3 guide you to the seals, 4 to the guardian and 5 to the
   exit. X or manual movement cancels guidance. Move away before striking
   the same target again. The leader returns everyone with Enter. F8
   closes the waiting view. The optional -CaldeiraBoard flag retains the
   old map interface.

### Private rooms and movement

Zig assigns the group a unique private scope for both entity visibility
and player rosters. Public input during the visit only refreshes the
session and reports the frozen return position. The private snapshot
carries the group positions. Leaving restores both scopes. Changed
membership invalidates the run on the next input. Active runs are volatile.

Operation 4 sends two signed offsets in 2.25 cm units. Zig checks a
maximum length of 50 units, a 90 ms cooldown and the swept footprint
against the compiled floor plan. The 48 by 48 plan describes walls and
optional navigation routes. Manual movement can stop between centres.
Response bytes 108–127 contain five pairs of unsigned big-endian
coordinates. Operation 5 starts a one-second jump with an 1100 ms
cooldown. The high four bits of the member location encode height in
8 cm units. The low twelve identify the floor section. Jumping never
bypasses walls. The current level has a single walkable floor.

To repeat the visibility check, admit an independent observer at Dawnglade,
then check both directions before entry, inside, at the guardian and back
outside. Start a second group and reject its input for the first run ID.

### Shards

The server credits one collectible shard to each member who landed a hit.
PostgreSQL stores the balance by account and persistent character ID in
key_value. A unique receipt per victory guards each increment. The entire
party commits together before victory is visible. If storage fails, retry
the exit step. Reopening F8 in a group reads the balance at the entrance.
The response reserves bytes 102�107 for version, earned and a big-endian
32-bit balance. No bag slots or currency are changed. Restarting the
GameServer clears active runs and retains committed shards.

### Wire and verification

The launcher binds the native view or optional embedded page to a single selected TLS connection
using a separate random capability on its own loopback port. The client
receives no staff access. The relay accepts poll, start, step and end
intents. It derives the nonce from the selected world and serializes
requests with movement. The Zig handler uses opcode 40 with marker
`0xc7` and an exact 28-byte request. It returns opcode 44 with the echoed
request and a 128-byte result. The big-endian request carries the marker,
admission nonce, sequence, layout fingerprint, run ID, operation, X and Z.
The server validates membership, selection epoch, distance, level, leader,
run ID, traversable edges and cooldowns. It resolves HP, penalties, the
three seals, guardian, timeout and victory on its own clock.

For comparison, capture both rendered clients before F8, while waiting,
after both move, with all seals, at victory and after return. Compare
the same player's views and compare the two clients at each milestone.
Check the party, run, hit log and final elapsed time on the server.
Also test the normal level gate, a non-leader start, replay, a stale run
and an impossible move. Keep the two test profiles, sessions and logs
separate. Never include a session, board key or database in a gallery.

## Boundaries and integration prompts

The Zig board uses a compiled revision of the shipped plan and strike
tables. Runs are in memory. Roster or admission changes invalidate the
old board when the server sees the changed group. Timed area masks, staff
editing and permanent scores
remain outside this protocol. The offline examples in the guide stay
archived. The following prompts cover additional work.

**Character identity**

> In Broken Sky, read AGENTS.md, docs/ODYCER_CLIENT.md and docs/CALDEIRA_UNREAL.md.
> Check the private gateway's authenticated character and session support.
> Bind workshop access to a short-lived server-issued identity scoped to the
> character, instance and role. Revoke on disconnect or role change. Test two
> disposable users, reconnect and refusal. Keep credentials out of Slate and logs.
> Preserve offline play and deliver local evidence without publishing.

**Encounter revisions**

> Inspect the Ultimate Odycer instance lifecycle and authoritative group state.
> Add a development-only adapter to pin a validated Caldeira revision at run
> start. Enforce GM edits and admin-only restore on the server. Reject stale
> writes. Test two active groups across a revision change, rollback and restart.
> Compare the two Unreal clients against server records. Do not deploy.

**Timed areas**

> In a private development build, inspect Ultimate Odycer's combat clock and
> position validation. Add versioned area masks to a separate encounter
> extension. Broadcast warning and impact times to both Unreal clients.
> Resolve hits from authoritative positions, including late joins and lag.
> Keep legacy BossTemplate files compatible. Check dodge, repeated hits,
> rollback and a running group against server traces. Do not publish.
