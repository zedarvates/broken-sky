# Run two Unreal movement clients locally

By default this development mode runs the Broken Sky module on Unreal's empty Entry map.
Use [the L_Zone setup](ODYCER_ZONE.md#launch-two-l_zone-clients) for the
Dawnglade grid with human meshes. The following instructions cover Entry.
It draws a grid and debug capsules to test movement independently of valley
assets. It does not load a solo save, request an Unreal realm ticket, or
spawn the normal local hero. Combat and the full valley are still unavailable.

## Setup on Windows

1. Follow the [build guide](BUILDING.md) to build the **Development Editor**
   target with Unreal 5.9. Use the same checkout for both clients.
2. Set up [private Zig world mode](ODYCER_AUTHORITY.md#private-protocol-test)
   and two disposable UO accounts. The launcher connects to the trusted
   local Broken Sky accounts listener on 127.0.0.1, normally port 7700.
   Keep this internal listener off the network. The gateway must trust the
   certificates of both Zig servers.
3. From the repository root, run one command in each PowerShell window.
   Change the engine path to match your installation. Each window prompts
   for a separate account. Use `--create` only when you want the server to
   create a missing character. Omit it on later runs.

```powershell
python -B -m server.odycer.client --engine "C:\Program Files\Epic Games\UE_5.9" --hero Lunoria --create
```

```powershell
python -B -m server.odycer.client --engine "C:\Program Files\Epic Games\UE_5.9" --hero Solaris --create
```

The launcher passes the short-lived session and character ID to its child
process through the environment. The password stays in the launcher and
local authentication path. Keep the terminal open while playing. If startup
takes longer than the 60-second idle timeout, warm the editor build and
launch again. A failed admission stops input.

## Select the West Field grid

Use the [extended collision export](ODYCER_ZONE.md#include-west-field)
and its SHA-256 on an isolated Zig server. Rebuild the editor client.
Start both clients with the same profile and different owned characters.

```powershell
python -B -m server.odycer.client --engine "C:\Program Files\Epic Games\UE_5.9" --zone --west-field --welcome --hero Lunoria --create
```

Omit `--create` for an existing hero. The optional `--welcome` flag
enables quest controls. The launcher requires `--zone` for West Field.
Omitting `--west-field` with `--zone` selects the original welcome grid.
Each build pins both digests. A mismatch stops admission. Check the
server's grid and both launch commands before logging in again.

The camp center is 81.25 m west and 145 m south of the starting anchor.
Walk around the obstacle just west of the spawn. To populate the camp,
install the [version 2 creature index](ODYCER_CATALOG.md#west-field-population)
and matching templates before starting Zig. Use the gateway supporting
movement layout 4 to receive both the creature list and player health.

Leave one character at Hegga and walk the other to the field. Three
Driftstones should appear near the camp and disappear as the visitor
leaves their 64 m visibility radius. The character at Hegga should see
none. The client plays the idle clip and smooths small position changes
between server snapshots. Corrections over one metre snap to the new
point. The gold target marker follows the displayed mesh. Selection and
range checks use the latest confirmed position. These models have
collision disabled and never run local AI.

### Fight a Driftstone

Use a matching Zig build, gateway, fresh creature export and starting
kits. Add `--class cl_knight`, `--class cl_archer` or `--class cl_mender` to the West Field
launch command above when creating a hero. On admission, the gateway
reads the selected character's class from UO and returns a `primary`
hint for the HUD. If no skill is available the HUD only offers targeting.
A stale gateway without the hint needs an update. Keep the starting main hand
equipped. The client selects a nearby creature as it comes into view.
Press **Tab** to cycle between visible targets. Check the target's level,
distance and health at the bottom of the screen. A gold marker indicates
the selected creature when it is on screen.

Press **1** to request the selected class's primary attack.

- Knights use [Hew](ODYCER_AUTHORITY.md#knights-hew) within 2.5 m.
- Archers use [Quick Shot](ODYCER_AUTHORITY.md#archer-quick-shot)
  within 30 m. Equip the Ashwood Bow and keep a clear path to the
  target. A hit can start pursuit well outside the 8 m awareness radius.
- Menders use [Dawn Spark](ODYCER_AUTHORITY.md#mender-dawn-spark)
  within 25 m. Equip the Curlwood Crook and select a hostile creature.
  This is the starting damage spell. Healing allies is still pending.
- Skirmishers use [Twin Cut](ODYCER_AUTHORITY.md#skirmisher-twin-cut)
  within 2.2 m. Equip Needle Daggers and press **1** once. Stay in
  reach for the second strike 180 ms later. The HUD shows both damage
  amounts or the reason the second strike was interrupted.
- Mages use [Rune Bolt](ODYCER_AUTHORITY.md#mage-rune-bolt) within
  30 m. Equip the Shardtip Staff, select a creature and press **1**.
  Stand still for the 1.5-second cast. Moving before launch interrupts
  it. The progress bar estimates cast time. Wait for the server to
  confirm impact before starting the next cast.

The Archer, Mage, Mender and Skirmisher read the server inventory at admission even with
the bag closed. The current starting kits allow one main hand per class.
When UO reports it equipped the local view attaches the bow to the left
hand, the staff or crook to the right hand or a dagger to each hand. Both daggers
represent one item. Unequipping the pair removes both models. Other
players' weapons are still outside the presence snapshot.

A confirmed ranged attack turns the local character toward the last reported
target position and briefly frames the shot over the shoulder. Movement
resumes the running animation. The camera returns to the travel view after
the last shot. Movement keys keep their world directions throughout.
The weapon model and animation have no collision or hit detection.

Repeat after the one-second cooldown. Zig checks the target and path, resolves the hit
and sends the damage result. The health bar follows the next authoritative
snapshot. With [level progression](ODYCER_AUTHORITY.md#level-progression)
enabled, a fresh hero earns 17 XP from a level 2 Driftstone. One victory
and the welcome quest give 72 XP. Older runs below used 15 XP per kill
and 70 XP after turn-in. The creatures
can attack within [their territory](ODYCER_AUTHORITY.md#territorial-attacks-and-recovery).
Each defeated Driftstone returns after 45 seconds
as a new target. Collect any drops before the replacement appears.

To check pursuit, keep the second player outside the 8 m awareness
radius but within sight. Wound a Driftstone and run back along the
open approach. Both players should see the same injured creature follow,
then turn back at its leash and regain health. Both attacks are unavailable against
a returning target. Repeat with the first player disconnecting during
pursuit and the observer well away from its path.

The top bar shows server-confirmed health and flashes red on damage.
At zero HP wait for the return to Dawnglade. The client keeps receiving
world updates and disables movement prediction and combat while fallen.

On a confirmed kill within 2.5 m the client automatically requests
[loot](ODYCER_AUTHORITY.md#picking-up-driftstone-drops). After a distant kill or an
obstructed attempt, move within 2.5 m and press **F** to loot
the nearest Driftstone you defeated in this session.
Open **I** to see the server's inventory. Either, both or neither item
may drop. The client remembers the spot until pickup or a terminal
refusal. It cannot rediscover unclaimed corpses after reconnecting.

An automated run on the private Zig server used one offscreen D3D12
client and one NullRHI peer. The first client crossed 1,291 edges in
order via West Field, completed the quest and equipped the badge. The
second stopped at the western obstacle and observed the first leave.
After a server restart, both positions and inventories matched their
last confirmed states. A repeated turn-in returned `wrong_stage`.
The local build included private diagnostics. Manual controls and
frame rate were outside this test.

A repeat run with the creature catalogue recorded three level 2 models
at 50/50 HP on the visiting client, then three removals. The distant
peer created none. Two glowing cores are distinguishable in the field
capture. The third model was confirmed by the client log only.

## What to check

Use **WASD** to move. The cyan capsule is yours, and orange capsules show
the other players in Zig's latest roster. Walk in opposite directions and
check each window. The client predicts at most 42 cm ahead of the last
confirmed position. Each reply replaces that prediction. Blocked movement
must bring the character back to the server position.

Close one window. Verify that the remaining client removes the departed
actor. Relaunch the same character and check its saved position against the
server. Use the [authority map](ODYCER_AUTHORITY.md) to track the gameplay
systems still missing. Keep the ordinary title path for local and Unreal
realm games.

## Read live level progress

With the matching private server, the gateway includes the hero's level,
XP and threshold in [West Field snapshots](ODYCER_AUTHORITY.md#west-field-creatures).
For example, after a first victory a new hero sees these fields in the
next `/uo/input` response, alongside the current HP values.

```json
{"level": 1, "xp": "17", "xp_to_next": 100, "max_level": 25}
```

Read these fields from `vitals`. Do not copy progression from a nearby
player or advance the level locally. Layout 4 omits the four fields.

An isolated TLS run paired a layout 5 Mage with a layout 4 Knight.
The Mage's input replies reported 17, 34 and 51 XP after three kills.
The Knight's health block stayed in the old two-field format. After
the quest and an abrupt server restart, the Mage entered with 120/120 HP
and 6/150 XP at level 2. The Knight entered on layout 5 with 100/100 HP
and 0/100 XP at level 1. This verifies the transport and persistence.

In Unreal the gold bar below Health shows your level and progress to the
next level. It changes when the gateway delivers your own vitals. At the
level cap the bar stays full and reads `Max level`. A layout 4 session or
a catalogue without a curve shows Health alone. No HUD control can grant
XP or promote a hero.

### Two-client HUD check

Two automated Unreal 5.9 clients rendered West Field offscreen at 1280Ãƒâ€”720
using D3D12. Both started at 0/100 XP. The Mage hit a Driftstone for 18,
16 and 16 damage, picked up the drops and reached Maera with 76 HP and
17 XP. At the market the Mage had 100 HP, 72 XP and three silver.
The Knight stayed at 0 XP in both captures and throughout the input log.
The Mage's gold bar grew below Health without covering the target,
inventory, journal or shop. Both games exited normally.

After restarting the isolated Zig server, two fresh gateway sessions
restored both positions, inventory IDs, HP and XP. Repeating the turn-in
returned `wrong_stage` and left the Mage at 72 XP. The restart check did
not relaunch Unreal. Manual input, a visible level-up and the level cap
still need separate in-game checks.

### Integration prompt for level-up feedback

```text
Extend Broken Sky's West Field HUD with a short level-up notification.
Compare two consecutive accepted owner snapshots from the same UO session.
Never announce the initial snapshot, a reconnect or a duplicate update.
Keep legacy sessions and other modes unchanged. Verify with two fresh
Unreal clients against an isolated Zig server. Earn three kills and the
welcome reward, then confirm that only the Mage sees level 2 with 6/150 XP.
Capture both views before and after the reward. Restart and check that
the notification does not repeat. Do not deploy.
```

## Verify progression after a restart

Use two new accounts on a disposable West Field instance. Accept the
welcome quest, defeat three different Driftstones as a level 1 Mage
and return to Maera. The journal should report 51 XP before the reward.
After turn-in expect level 2, 6 XP, 120/120 HP, five silver, one badge
and two loaves. Reconnect after a server restart and compare the item IDs
and position as well as the journal. A second turn-in should return
`wrong_stage`. The other character should remain at level 1 with 0 XP.

This sequence passed with two TLS sessions and an abrupt stop of the
isolated game server after the reward and inventory read. The Mage had
84/100 HP before turn-in. The one-kill Unreal scenario is shorter.
For a fresh hero, `-BSOdycerHewProbe` checks the server's kill result
and the additional 55 XP from the welcome quest. Expect 17 then 72 XP
with the curve, or 15 then 70 XP with a pre-curve catalogue.

## Try the optional opening quest

Install the [welcome fixture](ODYCER_QUEST.md) on an isolated compatible
server. Add `--welcome` to the launch commands. The yellow capsule marks
the current quest point and the arrow shows the direction. Press **E**
beside Hegga to accept. Walk toward Maera and press **E** again to talk.
Check the XP, silver, badge and bread counts reported by Zig. The second
player has an independent journal. Flat sessions use placeholder capsules.

In Dawnglade, use matching grid v2 builds of the client, gateway and Zig
server. Both characters should see Hegga Roadmender near the starting
point and Maera at the destination, even with different journal phases.
The server places Hegga one metre along positive Z from the spawn at
an elevation of Ã¢Ë†â€™0.03 m. Maera stands at (152.5, 2.77, Ã¢Ë†â€™43.75) metres.
The client uses the latest server instance for **E**. If a contact
disappears, wait for a fresh snapshot before interacting again.

## Inspect and equip items in Dawnglade

Launch with `--zone` and a private build supporting the
[native bag request](ODYCER_AUTHORITY.md#reading-the-bag). Press **I** to
open or close the inventory. The manual client uses the original Slate bag. The grid holds
unequipped stacks, with worn items in a separate row. The count at the
bottom left excludes worn gear. The 48 cells describe the window layout.
Zig decides how many items the character can hold.

* Hover an icon to read its name and action. Click to select. **Up** and
  **Down** cycle through the response rows, including worn gear. Right-click
  or press **Enter** to equip, unequip or use the item. **X** sells a single
  selected item while the stall is open. Right-click never sells.
* Drag an unequipped item onto another cell to swap their display positions.
  The arrangement follows surviving instance IDs across bag refreshes and
  reopening in this session. It does not merge stacks or move items on the server.
* **I** or the close button closes both windows. Unknown or ambiguous catalog
  names and oversized bags fall back to the full paginated text view with
  **Page Up**, **Page Down** and the same keyboard actions.

The private gateway carries [equipment intents](ODYCER_AUTHORITY.md#equipment-intents).
A click targets the selected instance ID. The client refreshes worn items,
stacks and silver from Zig after a reply. This changes equipped slots in
the inventory. Character meshes still use the development appearance.

Open the bag on both clients. With `--welcome`, leave it open on the
first client while talking to Maera. The panel refreshes from Zig after a
successful interaction. Check for one additional badge, two loaves and
five more silver. Reopen the other bag and verify it is unchanged. Repeat
after a private server restart. Reopening always requests a fresh view.
An incompatible server may time out and close the session.

In West Field, select the loaves and press **Enter** to
[eat one](ODYCER_AUTHORITY.md#eating-a-millwheel-loaf). The footer shows
the server decision. You need missing health and six seconds out of combat.
Watch the health bar rise and check that the stack decreases by one.
At full health the food stays in your bag. Equip the badge, remove it
and equip it again. Verify one equipped badge after reconnecting.
For the optional class kits, also
remove a starting piece and check that its exact instance stays in the bag.

## Alder in Unreal

Install the [market export](ODYCER_CATALOG.md#alder-cobbs-stall) with
the matching Zig server, accounts gateway and West Field map. Rebuild
the Development Editor. For an existing Knight, run this from the
repository root and substitute your character name.

```powershell
python -B -m server.odycer.client --engine "C:\Program Files\Epic Games\UE_5.9" --zone --west-field --welcome --shop --hero Lunoria
```

The shop is optional. Leave out `--shop` when using a server without
the merchant protocol. With the shop enabled, finish the welcome quest
to earn five silver. Look for Alder Cobb in Market Row, roughly 12 m
east and 19 m south of Maera. The shop panel shows the distance after
the quest. Approach the open side of the stall from the south. The
counter can block a trade even when the characters are close.

* Within three metres press **B** to open the stall and your bag.
* Use **2**, **3** or **4** to buy one loaf, cider or biscuit respectively.
  Use the numbers above the letters on the keyboard.
* Select a stack with **Up** or **Down** and press **X** to sell one.
  Alder only accepts the three foods on his menu. **Enter** uses the
  selected bag item. **B** closes the stall and **I** closes both panels.

Buy a cider, sell it, then buy a biscuit. Check that the balance goes
from five silver to three, four and finally three. Reconnect after
restarting the private server. You should still have the biscuit,
three silver and no extra cider. A second account should be unaffected.

## Automated development probe

For the injured Knight on the extended combat route, add
`-BSOdycerFoodProbe` to the positive client's bag, gear and Hew probes.
After the final equipment change the client requests one loaf and waits
for server-confirmed full health before the final screenshot. Check
`SkyClient food 1 ok` and the sequence of `SkyClient vitals` lines.
After restart, verify one loaf, the equipped badge and full health.

To extend that route to the market, add `-BSOdycerShopProbe` to the
positive client. Generate the [market route](ODYCER_ZONE.md) with
`--west-field --shop`. It ends at grid cell (330, -47) relative to
Hegga, in 50 cm steps. The separator
pauses the route for turn-in, equipment and healing. Check the client
log for `SkyClient shop` decisions in order (browse, buy, sell, buy).
Frame 4 now shows the market after the final purchase. Check that the
earlier meal message has cleared from the bag.

With the extended West Field route and Hew probe, also add
`-BSOdycerChaseProbe` to the positive client. After defeating one
Driftstone and leaving the camp, the Knight pauses for twelve seconds
to keep the other two creatures in view until they reach home. Look for
`SkyClient observing return`. Compare each surviving actor's position
against its own starting point, the 30 m leash and the exported floor.

An isolated harness may pass `BS_UO_TEST_SESSION` and `BS_UO_TEST_HERO`
directly to each game process. Supply a fresh handle from `/uo/login`
and an owned decimal ID from `/uo/heroes`. Use the same local listener for both.
Launch the project with `/Engine/Maps/Entry?game=/Script/BrokenSky.BSOdycerMode`,
`-game -nullrhi -unattended -BSNoLoading -nosound`, the correct
`-BSAccountsPort=7700` and opposing `-BSOdycerProbe=1` and `-BSOdycerProbe=-1`.
Require a zero exit and the line `SkyClient confirmed local and remote movement`
in **both** fresh logs. This headless check does not exercise drawing or keyboard input.

For the quest variant add `-BSOdycerWelcome` to both probes. Use two new
characters. The positive direction accepts and walks to Maera. The negative
direction moves away and waits for the other actor to leave. Require
`SkyClient confirmed welcome reward` and `SkyClient confirmed departure`
respectively, then restart the private GameServer and inspect both journals.

### Reopen both heroes in Unreal after a restart

Use two living heroes on an isolated West Field server with layout 5 and
the level curve enabled. Record each position, primary skill, vitals,
journal, silver, stack IDs and equipment before exiting. Keep the same
database and checkpoint store when restarting the GameServer. Wait for
it to be ready and obtain a new session for each hero. Keep credentials
and session handles out of command lines and screenshots.

Start the two Development clients together. For each process, supply
`BS_UO_TEST_SESSION` and `BS_UO_TEST_HERO` in its private environment.
Use a fresh user directory and log per client. Adapt the listener port
and paths to your local setup. The previous direction and route flags
must be omitted.

```powershell
& "$env:BROKEN_SKY_ENGINE/Engine/Binaries/Win64/UnrealEditor-Cmd.exe" `
  (Resolve-Path game/BrokenSky.uproject).Path `
  "/Game/BrokenSky/Maps/L_Zone?game=/Script/BrokenSky.BSOdycerMode" `
  -game -unattended -nosound -NoLiveCoding -BSNoLoading -RenderOffscreen `
  -windowed -ResX=1280 -ResY=720 -ForceRes -d3d12 -BSAccountsPort=7700 `
  -BSOdycerWelcome -BSOdycerWestField -BSOdycerResumeProbe `
  "-UserDir=$RunDir" "-ABSLOG=$RunDir/resume.log"
```

The resume probe reads the bag and journal and sends stationary inputs.
It waits for a peer and the server's progression snapshot. It requests
`Dawnglade-resumed.png` after ten seconds of observation and exits four
seconds later. In each fresh log require `SkyClient resumed` with the
expected values, `SkyClient resume frame requested`, a clean exit and
no `SkyClient stopped`. Inspect both PNGs. Compare the full inventory
response against the original item IDs and slots, including items
outside the visible bag page. Confirm each peer's ID and position against
the other client's new admission. The summary alone cannot verify those
details. Automatic reconnection during a network outage is a separate test.

### Inventory and equipment checks

For the [Dawnglade route](ODYCER_ZONE.md), add `-BSOdycerBagProbe` to
both game processes to fetch each initial inventory and refresh the first
after turn-in. Look for `SkyClient bag stacks=` in both logs. With
`-BSOdycerFrames` and rendering enabled on the first client, inspect
`Dawnglade-4.png` in its screenshots folder for the refreshed panel.
This scripted path does not exercise physical keyboard input.

Add `-BSOdycerGearProbe` alongside the bag and welcome flags on the
positive client to run the bread refusal and three badge actions. Expect
`SkyClient equipment 1 unavailable` followed by results 2, 3 and 4 with
`ok`. Check the final screenshot and compare the badge ID and neck slot
against the inventory after restarting the private server.

Before launching Zig against a staged West Field runtime, run
`python -B -m server.odycer.catalog --check-loot RUNTIME` from the repository
root. Replace `RUNTIME` with the directory containing `templates`. A partial
copy of the monster and starting kit files can omit the Driftstone Core and
Drift Pebble. To restore missing definitions on a stopped test fixture, run
`python -B -m server.odycer.catalog --install-loot RUNTIME` and check again.
The installer refuses conflicting definitions and preserves drop chances.

On two clients, request safe logout during pickup on one and after reopening
the bag on the other. Check the pickup reply before the first safe request,
then both server close confirmations and both durable receipts. An empty
drop is valid. For a successful drop, verify the item in the owner's bag.
If Zig reports `LootTemplateNotFound`, check the staged directory before
investigating the subsequent transport timeout.

For a combat run, use the extended route generated with `--west-field`
and pass `-BSOdycerWestField` to both clients. Add `-BSOdycerHewProbe` to
the positive client. The flag retains its original name for compatibility.
It pauses within 2.1 m for a Knight or Skirmisher and 21.5 m for an Archer, Mage or Mender and requests
the admitted primary until Zig confirms defeat. After a ranged kill the
probe resumes the route and requests pickup within 1.9 m of the recorded
drop. Both routes continue to Maera. Add `-BSOdycerBowProbe` alongside
`-BSOdycerGearProbe` on the Archer to remove and re-equip the same bow
after the badge test. Verify the empty main hand and the return of the
original item ID in slot 13. For a Mender use `-BSOdycerCrookProbe`
instead of `-BSOdycerBowProbe` to check the crook in the same slot.
For a Mage use `-BSOdycerStaffProbe` to check the Shardtip Staff.
For a Skirmisher use `-BSOdycerDaggersProbe` with `-BSOdycerGearProbe`.
Check for one item ID and two models attached to `Gear_HandR` and
`Gear_HandL`. Confirm that both disappear and return together.
Check frame 2 for the
damaged target and frame 4 for the final reward. Confirm the peer keeps
its independent journal and inventory after restart.

The recorded food run used two UE 5.9 game processes with scripted input.
The Knight rendered offscreen with D3D12 and the Archer used NullRHI.
Only the isolated test export guaranteed both drops. Frame 2 showed
38/50 HP after a 12-point hit. Five hits defeated the Driftstone.
The Knight's bag grew from six stacks to eight after pickup and ten
after the quest. One loaf restored health progressively from 71 to 100.
Frame 4 showed one remaining loaf and the equipped badge.

After both clients exited, the harness restarted Zig and signed in again
through the gateway. Both positions and inventories matched, including
item IDs. The Knight retained 100 HP, 70 XP and five silver. Replaying the
meal left the remaining loaf untouched. A second turn-in was refused.
The Archer retained full health, zero XP and its original bag. This run
did not exercise physical keys or a manual reconnect in Unreal.

The subsequent two-client market run used the same rendering setup and
guaranteed test drops. The Knight crossed 1,359 grid edges, recovered
from 68 to 100 HP, bought and sold a cider, then bought a biscuit.
The final bag held eleven stacks, including one loaf and one biscuit.
After both clients exited, the harness restarted Zig and verified both
positions and inventories through new gateway sessions. Replaying all
three trades left the Knight at three silver and 70 XP with the same
item IDs. The Archer retained its starting equipment and zero silver.

The Archer then ran the same 1,359-step route in Unreal 5.9 with D3D12
offscreen and a Knight connected through a second Unreal client with
NullRHI. The first shot landed at 21.17 m. Six hits removed 50 HP.
The Archer collected both guaranteed test drops at 1.74 m, completed
the welcome quest, healed from 77 to 100 HP and traded at Alder's stall.
After the server restart the gateway confirmed Quick Shot for the Archer
and Hew for the Knight. Both positions and inventories matched exactly.
Replaying the meal, trades and turn-in left the Archer at 70 XP and
three silver. The test exercised automated input and gateway reconnect.
That run preceded the bow and camera changes. Its second frame showed
the damage panel with the distant target outside the travel view.

With the bow probe enabled, the next two-client test recorded six shot
animations for six confirmed hits, one bow removal and two attachments
at Gear_BowL with collision disabled. The second 1280 by 720 frame showed
the drawn bow and the target marker at (706, 219) at a range of 19.5 m.
Tall grass still obscured much of the creature. The same bow returned
to slot 13. After restarting Zig, both inventories matched the final
snapshots through fresh gateway sessions.

A Mender and a Knight then completed the automated two-client check.
The Mender opened at 21.45 m, defeated a Driftstone in six casts and
collected both guaranteed test drops at 1.78 m. The second frame showed
the crook, cast pose and marker. Grass obscured the impact. After
turn-in, the Mender removed and re-equipped the same crook, recovered
from 76 to 100 HP by eating and traded at Alder's stall. Fresh gateway
sessions after restart confirmed both primary skills and exact bags.
The Mender retained 70 XP and three silver after replay checks.

The Skirmisher and Knight check used two automated UE 5.9 clients
(D3D12 and NullRHI) on the isolated Zig server. At 1.69 m the Skirmisher
landed four Twin Cuts for 10, 14, 12 and 14 damage. The server recorded
second hits after 183, 184, 186 and 182 ms. The last strike awarded
15 XP. Frame 2 showed the attack pose, 5 + 5 damage and 40/50 target HP.
Grass partly hid the target. The test guaranteed both drops and recorded
one pickup. The Skirmisher completed the welcome quest, removed and
re-equipped the same pair, ate one loaf to recover from 53 to 100 HP
and traded with Alder. Fresh gateway sessions after a server restart
confirmed both inventories, positions and primary skills. A repeated
turn-in was refused with 70 XP and three silver unchanged. Manual
keyboard play and equipment visibility on the other client remain open.

The automated Mage and Knight run used two UE 5.9 game processes
(D3D12 and NullRHI). The first cast started at 21.42 m. Zig recorded
launch at 1,506 ms and impact at 2,120 ms. The Mage received 13, 12 and
11 input snapshots during the three casts. The hits removed 20, 17 and
13 HP. Frame 2 showed the staff, rune effect, marker and 30/50 target HP.
The client currently shows the gathering and impact effects. It does
not render the projectile in flight. One pickup at 1.78 m collected both
guaranteed test drops. The same staff was removed and re-equipped.
The Mage ate one loaf to recover from 74 to 100 HP and traded at Alder.
After restart, fresh gateway sessions verified both inventories, primary
skills and positions. Replaying the quest turn-in left 70 XP and three
silver. This build awards base kill XP. Level and gear modifiers remain
to be integrated.

## West Field market regression

See the [profile matrix](ODYCER_MATRIX.md) before choosing a binary. Use an isolated
development LoginServer, GameServer, PostgreSQL, sidecar and loopback accounts service.
This test spends silver and must only run on disposable heroes. Run Python with assertions
enabled. No in-game balance is written by the test.

1. Admit two fresh knights, then repeat with four. Verify distinct actors. Record all bags.
   Keep the witnesses near Hegga with stationary input while the first hero completes the
   welcome quest. Reject a second turn-in and compare silver, XP and quantities to the catalog.
2. Follow the market leg from Maera with real movement acknowledgements (see
   [zone guide](ODYCER_ZONE.md)). Never set position directly. Keep each session alive.
3. Call the helper below from the fixture. The request adapter accepts a route suffix and
   keyword fields, POSTs JSON to /uo/<suffix> with a new ask, checks HTTP 200, ok and
   matching ask, then returns the decoded fields. Supply the buyer first. Each link must
   have a fresh shop sequence. Keep handles and operation IDs in memory.
4. Sign out and reauthenticate the same heroes, preserving order. Repeat the return check
   with new sessions after a clean private GameServer restart using the same database and
   sidecar. Wait for the durable shutdown barrier. Do not retry an uncertain transaction
   with a new operation ID.

~~~python
from server.odycer.market_probe import exercise, verify_return

expected, operation = exercise(request, sessions)
# After fresh logins and /uo/enter for the same characters
verify_return(request, reconnected, expected, operation)
# After shutdown, restart, fresh logins and /uo/enter
verify_return(request, restarted, expected, operation)
~~~

The probe checks out-of-range witnesses, purchase, sale, replay, conflicting operation,
a second purchase, silver, stack IDs and complete item rows. The second offer must create
a new single-unit stack. This is a controlled catalog test, not a simultaneous race,
a crash test or a player-to-player transfer.

For a separate UE check, use the [resume procedure](#reopen-both-heroes-in-unreal-after-a-restart).
Add `-BSOdycerMarketReview` on the buyer near Alder, keeping the regular shop flag off.
The probe reads the menu without spending anything. Require the log line
`SkyClient market review offers=3`, an admitted peer and the resumed frame.
Run with `-BSLanguage=fr` and `-BSLanguage=en`, reversing the roles between launches.
Inspect both players and the original logs. A rendered offer list does not test the keyboard.

### Testing Slate bag input in an isolated fixture

Use disposable characters and a loopback gateway only. Never run this
test on an existing player's bag. It spends one silver. Prepare a Knight
with the six starting pieces equipped, the badge in the bag, two loaves,
one biscuit, full health, three silver and the completed quest beside Alder.
Bring a witness in through the read-only resume procedure. Add
`-BSOdycerOriginalBag` to the witness to capture the Slate bag.

On the test buyer use the same local setup with `-BSOdycerWelcome`,
`-BSOdycerWestField`, `-BSOdycerShop`, `-unattended`, `-RenderOffscreen` and
`-BSOdycerBagInputProbe`. Omit `-BSOdycerResumeProbe` on this buyer.
Require the log line `SkyClient bag input complete` and inspect
`Dawnglade-input.png`. The probe sends pointer events directly to Slate
handlers, checks a local drag across reopening, equips and removes the
same badge, checks the full-health refusal and clicks the vendor buttons
to buy and sell one cider. The legacy list uses the keyboard action handlers. It does not test physical
mouse capture or OS keyboard focus. Reconnect independently to check all
original item rows and two silver on the buyer, and unchanged witnesses.

### Trade with Alder in the original vendor window

In a private Development Editor session, use `--zone --west-field --welcome --shop`
as shown above. The original vendor window is the default with `-BSOdycerShop`.
Approach Alder from the customer side and press **B**. His window on the left
and the bag on the lower right share the same confirmed silver balance.
Unreal falls back to the list when an icon is ambiguous. For comparison,
add `-BSOdycerLegacyShop` to Unreal's command line to force the list.

* Select a shop row, then **Buy**, or right-click a shop row to buy one unit.
  **2**, **3** and **4** remain available.
* Select an unequipped item in the bag. Check its name in the vendor window
  before clicking **Sell selected** or pressing **X**. The quantity in the
  bag is the stack size. Each sale transfers one unit. Right-clicking in
  the bag still uses or equips the item.
* Close the stall with its cross to keep the bag open. **I** closes both.
  Walking out of reach closes the stall.

The West Field wire carries three offers, prices and a 64-bit purse.
It accepts one operation per unit and does not advertise remaining slots,
bulk orders or buyback. The server decides capacity and line of sight.
A pending action disables transactions. A sale button only acts on the
instance displayed in the last frame. A stale selection needs a new frame.

Run the isolated input fixture above with the default shop, then repeat
on fresh accounts with `-BSOdycerQuickBuy` for the right-click route.
Look for `SkyClient vendor click buy quick=0` or `quick=1`, then
`SkyClient vendor click sell after repaint`, two successful shop receipts,
nine original stacks and two silver after an independent login. Compare
`Dawnglade-input.png` against the same fixture with `-BSOdycerLegacyShop`.
The single-player quantity controls still use the original inventory rules.

Follow-up prompt for an isolated server extension

~~~text
Inspect the active Sky handler for messages 50 and 51 and its merchant receipts.
Check whether an atomic quantity, a sell quote and a capacity hint are negotiated.
If absent, document the missing contract and request a server profile decision.
Keep the single-unit controls until that decision. Verify refusal, full bags,
replay and reconnect on disposable characters before exposing any new action.
~~~

### Use the 3D character sheet and equipment

In a private Development Editor West Field session, press **C** to open the original character sheet
beside your bag. **C** again or the sheet cross keeps the bag open. **I**
closes both. The merchant and the sheet share the left side.

The sheet places the equipped human model between two columns.
A private capture uses the modular HumanMan body, the class weapons and
the original worn armour components. The West Field pilot has no avatar
appearance payload. The helmet portrait remains a fallback. The badge
has no worn mesh. Its original icon is drawn over the chest by Slate. The capture is local
to the sheet and does not change the world model or peer replication.

Right-click a wearable item in the bag to equip it. Right-click a worn row
on the sheet to remove that instance. Wait for the next inventory response.
The sheet uses the selected entry of `/uo/heroes` for name and class.
Health, level, experience, silver and worn items use confirmed world and
inventory data. The local class and item catalogs provide labels and art.

The private Zig profile in broken_sky_kits.zig permits a main hand, chest,
hands, legs, feet, the knight's off hand and the welcome badge at the neck.
Unknown or repeated worn slots suppress the sheet. Use the bag to inspect
the inventory. No local combat bonuses are added.

For the disposable bag input fixture, select the buyer's class at creation.
The knight has seven slots. The archer, mage, mender and skirmisher have
six each. Both skirmisher blades come from a single main-hand item.
Compare Dawnglade-before.png with Dawnglade-sheet.png while wearing
the badge. The probe right-clicks the badge, then the knight's shield or
the other classes' main weapon. Compare Dawnglade-unarmed.png with
Dawnglade-restored.png. The fourth gear response must restore that exact
instance. Reconnect and verify all item rows, including the loose badge.

Add `-BSOdycerEquipmentOnly` to `-BSOdycerBagInputProbe` to stop before
the food and merchant checks. Use the same stocked fixture. This probe
calls the sheet toggle and Slate handlers directly. Check physical C
separately. Identity comes from the roster before world entry. Movement
and resume probes skip the sheet.

#### Check the four armour slots and compare weapon poses

Use two fresh West Field characters of the same class in a disposable
local session with the bag input probe flags. Add `-BSOdycerArmourProbe`
to each unattended, offscreen instance. Leave out the resume probe.
The armour probe starts when the other player appears and requires no
quest reward. Use French on one client and English on the other.

The default sheet uses the approved weapon poses. C opens all four tabs.
Use -BSOdycerTwoTabs only to reproduce the earlier layout.

The probe removes and replaces hands (8), chest (3), legs (5) and feet
(6) through Slate. Compare Armour-N-off.png and Armour-N-on.png for
each wire slot N. Expect eight successful gear receipts per client.
Match the sheet read frame to the next armour update in the log.
Reconnect and compare all item instances, equipped flags and balances.
Armour updates reuse the preview body and request a new capture on
the first widget tick after the inventory response.

#### Default character sheet

Press C in West Field for the Character and Reputations tabs.
The model is larger, with chest and legs on the left, gloves and boots
on the right. Neck and weapon slots sit below it. Only the knight has a
separate shield. Right-click the icons to remove gear. The list on the
right identifies each item and shows server-confirmed health, experience
and silver. No item level or secondary attributes are inferred.

For diagnostics, `-BSOdycerNarrowSheet` retains the compact sheet.
The older `-BSOdycerSheetReview` flag is no longer needed.

#### Reputations in the wide sheet

In the default layout, click Reputations below the sheet. Toggle
Current faction to collapse or expand the score. Click Character to
resume equipment inspection. G keeps its separate compact faction view.
The tab reads the same session through /uo/faction every three seconds.
The gateway returns its latest standing_sync (240) for the selected
character. The current Zig profile sends this push on selection.
Refreshing the tab cannot force Zig to emit an updated score.

The packet name is membership (Neutral or Member). Rank is derived from
the signed standing with Zig game/faction_system.zig getReputationRank.
A neutral score of 0 is halfway between -300 and 300. Only closed
intervals have a bar. No floor for Hated or ceiling for Exalted is
assumed. Missing data has no selected rank. The current payload carries
one faction. Other factions, reputation history, renown and membership
operations require separate server support.

For the two-client armour scenario add `-BSOdycerReputationProbe`. Compare Armour-after.png, Reputation-open.png
and Reputation-collapsed.png. Verify the return to Character and the
eight equipment responses. Run the same checks in French and English.

#### Currencies and Titles

Press C. Choose Currencies,
then select Silver or Gems. Refresh requests the selected character's
inventory again. No buy, spend or conversion action is sent.

The gateway includes decimal strings in /uo/inventory. Silver is
the uint64 from inventory view 5, opcode 51. The optional gems field
comes from the most recent selected shop snapshot (114) on that TLS
connection. Refresh cannot force a new premium push. A missing or
malformed snapshot leaves the balance unavailable. A real zero is shown
as zero. Pending actions are checked for framing and never forwarded.

The local server extension is distributed as server/odycer/titles.patch
against the isolated Zig 0.15.2 Broken Sky profile. Check with git apply
--check before applying from the Zig tree root. Apply titles.sql once to
the isolated PostgreSQL game database and rebuild the game server.
Only trusted reward code may insert earned rows. The migration grants
nothing. Removing a title clears its equipped flag and keeps ownership.
#### Earned titles in Dawnglade

Apply server/odycer/honors.sql after titles.sql and deploy the Zig patch
before starting the private shard. Set UO_BROKEN_SKY_HONORS=1 only on
this game process to record successful dungeon completions. Omit the
variable on other templates. The SQL rules are installed per game DB.

The starter catalog gives one permanent title for each event.

| Event | Authoritative evidence | Default |
| --- | --- | --- |
| Welcome | Completed bs_q_the_reeves_welcome quest | Messager de l’aube |
| Achievement | Level reaches 2 | Étoile montante |
| Reputation | Any saved faction reaches 300 | Ami des peuples |
| Dungeon | Zig accepts completeInstance and the participant is present and alive | Briseur de sceaux |
| Feat | Both parties to a committed player trade | Négociateur |

Title IDs 710001 through 710005 are reserved for these rules in this
starter. Change labels before initial installation. The SQL reconciles
stored evidence on reapplication. It preserves the equipped flag and
never takes back an earned title after a later reputation loss.
This profile uses level and trade milestones. The separate in-memory
achievement and vanity engines do not publish their catalogs here.
A dungeon checkpoint failure is logged and requires reconciliation.
The migration cannot infer clears before tracking was installed.

On West Field admission the client requests its E4 collection. Opening
Titles refreshes it. The gateway copies only the confirmed active label
into existing visible peers on the same gateway. It never adds actors or
publishes the collection. A second gateway would require a shared stream.
World labels follow the model origin, are hidden beyond 31 metres
and are hidden by visibility blockers. Title names are server data.

For an isolated visibility run use four clients, one selected title each.
Enable -BSOdycerHonorProbe=0 through 3 with unattended West Field test
sessions. The first player must own and wear title 710001. Roles 0 and
1 capture Honor-0, Honor-2 and Honor-4. Verify all four logs and login
again after the run. Never use these probes on public characters.

POST /uo/titles takes ask, session, increasing sequence, action (list,
equip, clear) and integer title (zero except for equip). Inventory 50
extension E4 uses big endian u8 tag, u8 action (0/1/2), u32 admission
nonce, u32 sequence, u32 title ID. Reply 51 echoes all 14 bytes, then
u8 result (0 ok, 1 denied, 2 unavailable), u8 count and ascending rows
of u32 ID, u8 equipped, u8 byte length, UTF-8 name (1–96 bytes).
Up to 32 rows, four per page. Overflow fails closed. Labels are supplied
by the server. No local title cache survives a session.

Test two isolated players with distinct grants. Add -BSOdycerWalletProbe
and -BSOdycerTitleProbe to the armour scenario on fresh characters with
one earned, unequipped title each. Compare Wallet-titles, Title-equipped
and Title-cleared. The probe equips again before disconnecting. Verify
the active ID on a new login and after a server restart.

Follow-up prompt for a local Zig profile

~~~text
Test dungeon completion and faction advancement through the game on a private shard.
Check duplicate awards, interrupted saves and more than 32 titles.
Never grant titles from client input. Use only a disposable database.
~~~

Follow-up prompt for an isolated faction profile

~~~text
Check whether the Zig profile exposes a full list of standings with a
stable character scope and update events. Confirm two different scores
on isolated accounts before adding filters. Preserve the single-push
fallback and compare the tabs in both languages.
~~~

Follow-up prompt for an isolated profile

~~~text
Inspect the Zig roster and inventory handlers for negotiated portrait and
aggregate defence values. Verify their meaning on a private character.
Expose only confirmed values, preserve the original sheet and compare both
languages before enabling any new field.
~~~

## Achievements and feats review

Apply feats.sql after titles.sql and honors.sql, and rebuild Zig with the
cumulative titles.patch. The private client now enables J by default.
J opens the separate review window. C keeps the four approved tabs. E5
returns five rows for the selected character on open and manual refresh.
The server projects the welcome quest, level, highest faction standing,
boss clear and player trade from the starter rules. Earned goals stay
complete. Titles are granted on the server and equipped separately via E4.
No claim action or automatic equip. Native 501 events remain unused.

### Four-player acceptance scenario

Use an isolated database and test accounts only. Copy dawn_crypt.json into
templates/dungeons. In templates/monsters add dawn_watch and dawn_keeper
JSON files with id and name matching their stems, template_type monster,
base_stats level 1, strength 1 and health 40 and 100 respectively. Use the
arpg profile, private_dungeons true, dungeon_player_limit 4, group kill
credit, disabled player damage and zero spawn protection. Set UO_SKY_CRYPT
only on the test process (presence enables the gate, even a value of 0).
Leave it unset elsewhere. This is a one-room test, with no traversal.

1. Connect four distinct TLS world sessions. Check E5 item 710004 is locked
   for each. Invite and accept, then require a roster of four on every link.
2. Send 284 with character and registered source IDs (two big-endian u64).
   Require 285 status 1 and the same new copy ID for all four.
3. Use the instance spawn log to identify the watch and keeper in this
   isolated run. Each player sends 40 (u64 target, u32 skill 0) about once
   per second, guards first, then boss. Require 288 on every connection
   with the copy ID, 5 gold, 20 XP and zero items. Leave via 286 with
   character ID and require 287 success.
4. Verify E5 earned, equip 710004 via E4 for each player, restart Zig and
   reconnect all four. Confirm the equipped title. In development use
   -BSOdycerHonorProbe=N -BSOdycerFeatProbe on roles
   0 to 3. Render roles 0 and 1 in FR and EN, check all five selections.
   Roles 2 and 3 can use NullRHI. The combat driver uses live protocol
   sessions. Unreal checks the return state, not the dungeon fight.

### Play the Dawn Crypt from Unreal

**Update the gateway and private Zig server together.** The [server fingerprints](../server/odycer/dawn.zig.sha256) identify the tested sources. Each party read sends a snapshot request (212) followed by an eight-byte clock value (9). Zig must process both on the world queue and return the same eight bytes followed by its own timestamp. A heartbeat can arrive before the snapshot. The gateway requires a fresh snapshot and the matching clock echo before returning the party.

Use the private Zig server with durable storage, private dungeons and the West Field catalogue. For each existing hero, start a separate Development client with the following command and the appropriate hero name.

```powershell
python -B -m server.odycer.client --engine "$env:BROKEN_SKY_ENGINE" --zone --west-field --dawn --hero Lunoria
```

`--dawn` includes the welcome quest and passes `-BSOdycerDawn`. The older film used the separate `-BSOdycerCrypt` profile. Outside a ready party, **K** opens professions. With the party panel open and four members (including Hegga where applicable), **K** takes priority for crypt entry.

Press **P** for the party, **U** to invite and **Y** to accept. To choose a specific player, right-click their character and confirm. A party leader with two other players can recruit Hegga within three metres for the fourth slot. She fights in this dungeon only. She receives no player loot. Each human presses **K** in the party panel. Press **1** per class skill use, move with the arrows and press **E** at the cleared gate. Hold **E** together at opposite braziers for five seconds and **R** near a downed ally for four seconds. After victory, **E** at the chest collects your reward. Approach the glowing portal to bring up the return dialogue. Confirm with **Y** or stay with **N**. Press **E** there to reopen it. The server verifies your position. The five-minute exit timer still applies.

On 27 December 2026, four local Unreal clients entered one copy, moved,
hit the watchmen and keeper and returned to West Field. Two rendered
[French](media/odycer/crypt/fr/boss.webp) and [English](media/odycer/crypt/en/boss.webp)
views and two used NullRHI. The server recorded one clear for four heroes.
All four retained the achievement and active title 710004 after a private
game server restart and fresh logins.

**Regression check for XP on return.** Native combat bonuses can arrive
after the 5 gold and 20 XP clear notification. In two early runs the
next West Field input closed a session because XP exceeded the cost of
the current level. Build the Zig pair with the current
[titles.patch](../server/odycer/titles.patch). For a selected character
leaving its own private copy, Zig applies the West Field level curve to
the accumulated balance and saves any promotion before returning to
layout 5. The gateway still rejects an invalid level or remainder.

To force a promotion for every participant, set the experience payout
to 100 in a disposable copy of the dungeon template. Use four new level 1
heroes. Complete the room and leave through 286/287.
Check the first field response for a promotion, remaining XP below the
new threshold and updated maximum health. Compare all three values with
the next login after a clean shard restart. Other kill bonuses can change
the remainder. In a separate four-session TLS test, all four heroes
reached level 2 with 120 maximum HP. Three retained 0 XP and one
retained 90 XP. All four values matched after restart. The shipped
dungeon template still awards 20 XP. Remote latency and interrupted
exits still need testing.

The /uo/crypt route accepts monotonically sequenced enter, poll, move,
attack and leave intents. E6 on 50/51 selects the TLS character by runtime
ID and reads the Dawn Crypt source, private copy and player/monster
positions and health. Only an authoritative clear packet for the active
copy shows victory. A disappeared monster alone is insufficient.
The preview uses a fixed Highcrown room, Demon and Driftstone visuals,
and presentation offsets to separate overlapping spawns. It does not
stream arbitrary dungeon meshes, doors, chests or multiple floors.

For isolated unattended clients add -BSOdycerHonorProbe=N with roles
0 through 3 and -BSOdycerCryptProbe. The probe issues gameplay intents
in Unreal, checks the title and equips it after returning. No combat
target or result is sourced from logs. The original socket exercise
above remains a separate transport test.

Integration prompt

> Extend the private crypt preview with streamed server geometry, doors
> and chests. Test a wipe, an interrupted return and reward idempotency
> with four Unreal clients. Preserve J, the four C tabs and the main menu.
