# Baking the Dawnglade walking area

This offline export measures a single layer of the official L_Zone map around
Hegga and Maera. The dedicated Zig profile can enforce the grid with the optional
loader described below. Keep the output private and outside the checkout.
The gateway and the client must never supply floor heights or collision flags.

## Generate and verify

Install the game assets, build BrokenSkyEditor with UE 5.9 and enable the
project's PythonScriptPlugin. From the repository root in PowerShell, choose a
new output file in an existing writable directory. Use Python 3.11 or newer.

~~~powershell
$env:BS_ZONE_OUT = Join-Path $env:TEMP ("dawnglade-" + [guid]::NewGuid() + ".json")
$env:BS_ZONE_REGION = "welcome"
$project = (Resolve-Path game/BrokenSky.uproject).Path
$script = (Resolve-Path game/Tools/export_odycer_zone.py).Path
& "C:/Program Files/Epic Games/UE_5.9/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" $project -run=pythonscript "-script=`"$script`"" -nullrhi -unattended -nosound -nop4 -NoLiveCoding
if ($LASTEXITCODE) { throw "Editor failed" }
python -B -m server.odycer.zone $env:BS_ZONE_OUT
if ($LASTEXITCODE) { throw "Invalid grid" }
python -B -m unittest server.odycer.test_zone
~~~

Require ZONE_BAKED and repeat with a fresh filename. Compare SHA-256 hashes
before using the result. Rebuild whenever the level, collision assets, hero
capsule or NPC layout changes. The map digest alone excludes referenced meshes.

### Include West Field

For the extended export, set `$env:BS_ZONE_REGION = "west-field"` in place
of the welcome setting above. Use a fresh output path for each run. The
exporter reads the Driftstone camp at `pl_west_field` from the creature
catalogue and expands the bounds while retaining the original coordinate
origin and quest anchors. Only part of the camp's 50 m radius fits inside
this grid. Check support at every intended spawn point.

~~~powershell
$steps = Join-Path $env:TEMP ("west-" + [guid]::NewGuid() + ".txt")
python -B -m server.odycer.zone $env:BS_ZONE_OUT --west-field --directions $steps
if ($LASTEXITCODE) { throw "Unreachable West Field route" }
~~~

Two independent UE 5.9 exports of the 3.14 assets produced 533 × 443
samples, including 4,695 blocked cells. The SHA-256 was
`27b6cccc1fadad28ee3f494a7b3c03fc9d811677dbc88e9dfa2094f34d3c2987`.
Use this value for `$expected` below only when testing the extended
profile. The ordinary route still takes 387 crossings. The optional
route takes 1,291 crossings from Hegga via a cell within 50 cm of the
camp center to Maera. The directions file contains only cardinal inputs.
Zig checks movement against the grid at runtime. To include three
Driftstones, install the [West Field population](ODYCER_CATALOG.md#west-field-population).
The grid also works without that optional catalogue.

For the [market probe](ODYCER_CLIENT.md#automated-development-probe),
use a fresh output path and add `--shop` to the route generator.

~~~powershell
$steps = Join-Path $env:TEMP ("market-" + [guid]::NewGuid() + ".txt")
python -B -m server.odycer.zone $env:BS_ZONE_OUT --west-field --shop --directions $steps
~~~

The market route inserts a single `|` at Maera and adds 68 crossings
to the open side of Alder's counter. This marker pauses scripted input
for turn-in and healing. Only the movement directions go to Zig.

## Enable the grid on an isolated Zig GameServer

Use a compatible server build that supports UO_BROKEN_SKY_ZONE_SHA256.
An older binary can silently ignore this variable. Start with a new test
database and the [welcome templates](ODYCER_QUEST.md). Keep the original
flat-world test characters separate. The two profiles use different floors.

From the game server's private working directory, after validation, run
the following in a fresh PowerShell session with BS_ZONE_OUT set to the
verified file. Compare the digest against an independently trusted bake.

~~~powershell
$expected = "620fce723bb383f68b4d535eb60140e7cb28c35c70b0b4cdb250ae67350eeeaf"
if ((Get-FileHash $env:BS_ZONE_OUT).Hash -ne $expected) { throw "Unexpected grid" }
[IO.File]::Copy($env:BS_ZONE_OUT, (Join-Path $PWD "broken_sky_zone.json"), $false)
$env:UO_BROKEN_SKY = "1"
$env:UO_BROKEN_SKY_ZONE_SHA256 = $expected
~~~

Launch the isolated GameServer from that directory with the regular private
TLS and database configuration. The profile reads the grid once. When the
digest is configured, missing or mismatched bytes invalidate the profile.
Leaving the variable unset selects the legacy flat test surface in Sky mode.
Check that moving west from the origin stops before X = -2.75 m, then
confirm elevation changes when moving north. Stop if either check fails.

The current server uses the nearest sample, validates every crossing, and
requires both cardinal paths for a diagonal. Existing movement checks still
apply. Use manual directional input or a route following open edges. For the
development client use a fresh standalone process and the matching map.
The Python launcher hashes the local L_Zone.umap before requesting credentials.
This covers the map package only, not referenced meshes.
The L_Zone client pins the expected grid digest at build time. Deploy the
matching client, accounts gateway and private Zig build together. For a new
bake, review the geometry and update the pin before rebuilding the client.

### Profile check at admission

The client includes the expected lowercase 64-digit SHA-256 in the
`zone` field of `/uo/enter`. The accounts gateway sends character selection
over TLS as an eight-byte big-endian owned hero ID, version byte 2 and
32 raw digest bytes. Zig compares the digest with the bytes it loaded at
startup, before mounting the character. It acknowledges the exact request
on opcode 22, then applies normal ownership, lease and recovery checks.
The acknowledgement alone grants no access. Each pending selection retry
must repeat both checks.

A missing or mismatched binding on a grid server returns selection status
5. The gateway drops the handle on refusal or missing acknowledgement.
Log in again only after checking the deployment. The Entry pilot omits
`zone` and uses the original eight-byte selection on a flat server.
A grid client cannot select a hero on that server. These compatibility
checks do not prove that a player's machine is trustworthy. Zig still
validates each input, collision, elevation and interaction independently.

## Launch two L_Zone clients

Follow the [development client setup](ODYCER_CLIENT.md). In two terminals,
use different disposable accounts and new heroes. Run one command per terminal.

~~~powershell
python -B -m server.odycer.client --engine "C:/Program Files/Epic Games/UE_5.9" --zone --welcome --hero Lunoria --create
python -B -m server.odycer.client --engine "C:/Program Files/Epic Games/UE_5.9" --zone --welcome --hero Solaris --create
~~~

Use WASD to move. Press E near Hegga to accept the quest, then again at
Maera to turn it in. The gold arrow indicates the direction to the target.
Steer around obstacles yourself. Only the baked region is walkable. All players currently use the human presentation mesh.
The camera faces north and shortens its distance when geometry blocks
the view. The quest panel displays distance and the current prompt from
the last confirmed state. Hegga and Maera appear as non-colliding models
when the server journal identifies their interaction points. Hegga stands
one metre east of the shared spawn to avoid overlapping the player. These
models have no AI, local quest logic or authority over interaction range.

The launcher checks the hero list during initial loading for up to eight
intervals of 15 seconds. Once admitted, the client
sends only movement and interaction intents. Close the process to switch
back to solo or realm play.

For automated movement, export cardinal directions on the test machine.

~~~powershell
python -B -m server.odycer.zone $env:BS_ZONE_OUT --directions "$env:TEMP/sky-steps.txt"
~~~

Use the two [probe launches](ODYCER_CLIENT.md) with the map URL
`/Game/BrokenSky/Maps/L_Zone?game=/Script/BrokenSky.BSOdycerMode`.
Add `-BSOdycerWelcome` to both and `-BSOdycerRoute=<absolute-path-to-sky-steps.txt>`
to the positive probe. Quote the full argument if the path contains spaces.
Each letter requests a direction until the server confirms the next cell.
The route contains no credentials, player positions or rewards. The negative
probe walks west against a blocked cell and waits for departure.

## Capture a rendered probe

On the positive development probe replace `-nullrhi` with
`-RenderOffscreen -windowed -ResX=1280 -ResY=720 -ForceRes -BSOdycerFrames`.
Allow shader workers and give the process its own fresh `-UserDir`. Keep
the other client running with NullRHI if graphics memory is limited.
The capture run pauses briefly at Hegga and requests three screenshots
under Saved/Screenshots in the client directory. Use a fresh directory
for each run because frame names are fixed. Check that textures have
finished compiling, both heroes are visible at the start, the objective
changes along the path and the arrival prompt names Maera.

Collect the admission cell as well as each distinct confirmed cell, then
compare the ordered list with the exported path. Require a single accepted
quest, a single reward, peer departure and both saved positions after
restart. An editor exit code alone is insufficient. Search both logs for
`SkyClient stopped` and reject the run if present.

## Grid contract

Version 1 uses centimetres and row-major order. Cell (i,j) has Unreal XY
equal to Hegga's XY plus 50 times (low[0]+i, low[1]+j). Zig X and Z are those
horizontal offsets in metres. Zig Y is the difference between the sampled
floor and Hegga's floor in metres. The origin is at the hero's feet.

The exporter waits for static mesh compilation. It locates the landscape
under each sample, then sweeps the hero's 38 cm radius, 92 cm half-height
capsule using the Pawn collision profile and a 50 degree slope limit.
A null floor means unsupported or obstructed. Bit 0 permits the crossing
to the previous column and bit 1 to the previous row, in either direction.
Both require a capsule sweep with 3 cm clearance and a height change of at
most 45 cm. Outside the grid is unknown. A server must check every crossed
edge and prevent diagonal corner cutting. A destination check alone can
let a character cross a wall.

The offline check walks cardinal edges to within 2 m of Maera. It detects
broken paths, stale map hashes, invalid coordinates and missing blockers.
It cannot validate runtime actors, upper storeys, water, jumps or the rest
of the zone.

## Observations on 16 December 2026

Two independent editor runs on the 3.14 asset set produced identical bytes
(SHA-256 620fce723bb383f68b4d535eb60140e7cb28c35c70b0b4cdb250ae67350eeeaf).
Of 56,610 samples, 2,741 were blocked. A 387-step route ended at
(151, 2.77, -42.5) metres. A run before static meshes finished had zero
blocked cells and was rejected.

Separately, two UE 5.9 development clients on Entry with NullRHI and a
local build including unpublished UI changes observed reciprocal movement
on the private flat Zig world. One completed the welcome quest and the
other observed departure. Both exited successfully. HTTP journal checks
after restart confirmed a single reward and an unaffected second hero.

A separate TLS test killed the isolated GameServer 30.8 ms after the
reward response. On restart, position differed by less than 0.1 mm.
The journal retained 55 XP, 125 silver, one badge and two loaves.
A second turn-in failed. This covers a process exit after acknowledgement.
Power loss and other quests remain unverified.


With the grid enabled on a separate private Zig build, two TLS connections
tested the west obstacle and a route of 387 crossings. The server stopped
one character at X = -2.743 m. The other reached Maera at Y = 2.77 m.
The test compared each movement reply with the exported floor. A forced
exit 28.6 ms after the reward response preserved position, quest and items.
A repeat turn-in failed and the second hero's journal stayed unchanged.
Two Unreal 5.9 processes subsequently loaded L_Zone with the private grid
and NullRHI. Both instantiated local and remote human meshes with collision
disabled and reported reciprocal movement. The west probe stopped at
X = -2.52 m. The other crossed 387 edges, reached Y = 2.77 m and confirmed
one reward. Both exited with code zero. HTTP checks after restarting Zig
verified both positions within 1 cm, separate journals and a rejected
second turn-in. The local DLL included unpublished diagnostic UI. This run
did not measure rendering, manual input, combat or the rest of the map.

A subsequent run paired a rendered D3D12 client at 1280 x 720 with a
NullRHI peer. Inspection of three frames showed both heroes with Hegga,
the moving hero with the direction to Maera, and the interaction prompt
beside Maera at the fountain. The route matched all 388 cells in order
including admission. The server blocked the second player near X = -2.49 m.
Both characters retained their positions and independent quest states on
restart. The server refused another turn-in. The local test DLL included
the same private diagnostics as before.

These probes automate directions and interactions. They do not establish
keyboard usability, frame rate or full campaign coverage. An earlier run
exposed an interaction queued during acceptance, which the server rejected
as out of range. The client now clears pending interaction on quest replies.
