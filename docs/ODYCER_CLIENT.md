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

Two automated Unreal 5.9 clients rendered West Field offscreen at 1280×720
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
an elevation of −0.03 m. Maera stands at (152.5, 2.77, −43.75) metres.
The client uses the latest server instance for **E**. If a contact
disappears, wait for a fresh snapshot before interacting again.

## Inspect and equip items in Dawnglade

Launch with `--zone` and a private build supporting the
[native bag request](ODYCER_AUTHORITY.md#reading-the-bag). Press **I** to
open or close the inventory. Each line shows the stack quantity and name.
An asterisk marks equipped gear. Use **Page Up** and **Page Down** when
there are more than twelve stacks. With a private server supporting
[equipment intents](ODYCER_AUTHORITY.md#equipment-intents), select a row
with **Up** or **Down**. Press **Enter** for the action shown in the
footer. Gear offers **Equip** or **Unequip**. Consumables in West Field
offer **Use**. Zig checks the selected instance against your current bag.
The highlight follows the selected instance. The asterisk changes only
after a fresh server snapshot arrives. This changes equipped slots in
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

* Within four metres press **B** to open the stall and your bag.
  Move within three metres for transactions.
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
