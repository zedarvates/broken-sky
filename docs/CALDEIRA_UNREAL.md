# Caldeira XL in the Unreal 5.9 client

The native stone hint and Close button use English unless Unreal is running in French. Inside the workshop, use English or Français to change the browser language independently. The browser remembers the choice locally.

The Win64 Development and DebugGame plugin is opt-in. The score stone is a
temporary local object on L_Zone, eight metres east of the Long Look blessing.
Its ground trace uses X -79900 and Y -34400 in centimetres. No level asset changes.

1. Build BrokenSkyEditor following [BUILDING.md](BUILDING.md). Start one
   [workshop service](CALDEIRA.md) on the same machine before opening the panel.
   Use a trusted local machine. The loopback port must belong to that service.
2. Launch the development client with `-CaldeiraLocal`. Approach within 4.5 m
   with a clear line of sight. Press F8 or click the stone. The embedded browser
   requires CEF and a rendered viewport.
3. Players can inspect times and form groups. For staff testing, expand
   Administration and enter the one-time pairing code from the linked service.
   Keep WebAdmin credentials in the terminal. The GM can edit encounters.
   The admin can also restore revisions and change instance settings.
4. Lock staff access before closing. Close (Fermer in French) and leaving range close the viewport
   panel. Closing the panel is not a WebAdmin logout. Stop the local service when done.

## Reproduce in a private checkout

Run from the root with a fresh test slot and a disposable service.

~~~powershell
$slot = 'Test_Caldera_' + [guid]::NewGuid().ToString('N')
& ./game/Tools/run_game.ps1 -Map /Game/BrokenSky/Maps/L_Zone -Test Tools/Tests/caldera_gate.txt -Width 1280 -Height 720 -MaxFps 40 -TimeoutSeconds 500 -Extra @('-CaldeiraLocal',"-BSSaveSlot=$slot")
& ./game/Tools/Online/run_online.ps1 -Test online_caldera -Name ("caldera_" + [guid]::NewGuid().ToString('N')) -NoCrowd -Width 1280 -Height 800
~~~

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

## Boundaries and integration prompts

WebAdmin authorizes workshop operations. Unreal networking drives the heroes.
The local Python service owns the simulated encounters, groups and SQLite
history. No live Zig encounter or character data is modified.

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
