# Baking the Dawnglade walking area

This offline export measures a single layer of the official L_Zone map around
Hegga and Maera. The dedicated Zig profile still needs a compatible runtime
loader to enforce this grid. Keep the output private and outside the checkout.
The gateway and the client must never supply floor heights or collision flags.

## Generate and verify

Install the game assets, build BrokenSkyEditor with UE 5.9 and enable the
project's PythonScriptPlugin. From the repository root in PowerShell, choose a
new output file in an existing writable directory. Use Python 3.11 or newer.

~~~powershell
$env:BS_ZONE_OUT = Join-Path $env:TEMP ("dawnglade-" + [guid]::NewGuid() + ".json")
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
Power loss, other quests and rendered play on L_Zone remain unverified.
