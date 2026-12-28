# The Broken Sky · Ultimate Odycer

**English** · [Français](README.fr.md) · [Documentation](docs/README.md) · [Build guide](docs/BUILDING.md) · [Menu guide](docs/MENU_INVENTORY.md) · [Original game](https://github.com/witnesstodark/broken-sky)

[Explore our changes on the `ultimate-odycer` branch](https://github.com/zedarvates/broken-sky/tree/ultimate-odycer)

Explore the valley on foot or horseback, pick up your first quest at Valley Gate and trade what you find with other players. This fork of Stefan Vaskevich’s game brings together solo play, Unreal multiplayer realms and an experimental Ultimate Odycer integration.

[**▶ Watch the demo · 5:30 · @ProUltimateServeur**](https://youtu.be/GE9-__WU5bk) · English audio · EN/FR subtitles

[![Watch four heroes face the Dawn Keeper in Broken Sky on YouTube](docs/media/odycer/demo/dawn-keeper.webp)](https://youtu.be/GE9-__WU5bk)

## Choose how to play

| Mode | First steps | Requirements |
|---|---|---|
| Solo | Choose **Play solo**. At Valley Gate, press **F** to talk to Hegga and **Y** to accept her quest. | A local build and the valley assets. |
| Unreal realm | Pick a server to join a party, form a guild or trade with another player. | A [realm and accounts service](server/README.md). |
| West Field | Try the [character sheet](docs/ODYCER_GEAR.md), inventory and server-confirmed titles. | A [private world gateway](docs/ODYCER_AUTHORITY.md#private-protocol-test), the [West Field grid](docs/ODYCER_ZONE.md#include-west-field) and a compatible Zig Server V2 build supplied separately. |

### First steps in West Field

Follow the [development client guide](docs/ODYCER_CLIENT.md#select-the-west-field-grid). The launcher needs `--zone --west-field` to load this part of the valley. Add `--welcome` for the opening quest.

| What you want to do | Controls |
|---|---|
| Gather and craft | **Shift + J** selects a nearby resource. **K** opens [professions](docs/PROFESSIONS.md) with the party panel closed. Check your bag with **I**. |
| Trade with another player | Press **H** near Alder to open the [auction house](docs/HDV_ODYCER.md). **M** opens mail to collect items or payment. On an Unreal realm, use [`/auction` or `/hdv`](docs/AUCTIONS.md). |
| Check progress | **J** opens achievements. **C** opens the character sheet, including equipment and titles. |

In the [27 December gathering test](docs/PROFESSIONS.md#validation-de-la-récolte-chronométrée-sur-west-field), two automated Unreal clients completed 15 attempts, including 13 successful harvests, and crafted 13 times. After a private GameServer restart, both heroes recovered their bags, positions, stocks and ranks. The test used simulated input.

## What’s new

- **Interface** — Move windows, browse [achievements and trophies](docs/ACHIEVEMENTS.md) and search the Atlas for your next goal. Eleven languages are available.
- **Economy** — Explore [professions](docs/PROFESSIONS.md), the [realm auction house](docs/AUCTIONS.md) and [West Field trading](docs/HDV_ODYCER.md).
- **Administration** — In development builds, press **F1** to explore [203 rule settings](docs/F1_RULES_CATALOG.md) or manage [add-ons](docs/F1_ADDONS.md). The [GitHub feed](https://github.com/zedarvates/broken-sky-addons) distributes configuration packages. Available actions depend on the server and your permissions.

## Inside the demo

Vaenor presses jump twice in both runs. When the admin disables double jump in the **F1** panel, his peak height drops from **2.02 m to 1.02 m**.

| [1:00 · Two Unreal clients](https://youtu.be/GE9-__WU5bk?t=60) | [1:25 · Movement settings in F1](https://youtu.be/GE9-__WU5bk?t=85) |
|---|---|
| ![Saelis and Vaenor in the same market square, seen from both clients](docs/media/odycer/demo/two-clients.webp) | ![Side-by-side replay with double jump enabled and disabled](docs/media/odycer/demo/double-jump.webp) |

| [2:55 · Player trade](https://youtu.be/GE9-__WU5bk?t=175) | [3:50 · F1 → Addons](https://youtu.be/GE9-__WU5bk?t=230) |
|---|---|
| ![Saelis and Vaenor each confirm the exchange of biscuits and silver](docs/media/odycer/demo/trade.webp) | [![F1 Addons panel with five configurations and three tracked quests](docs/media/odycer/demo/addons.webp)](https://youtu.be/GE9-__WU5bk?t=230) |

### [Compact Tracker add-on](https://youtu.be/GE9-__WU5bk?t=215)

In the standalone development client, we use **F1 → Addons** to limit the tracker to two quests. [After the client restarts at 4:01](https://youtu.be/GE9-__WU5bk?t=241), all three quests are still in the log.

[![Two quests on screen out of three in the journal](docs/media/odycer/demo/tracker.webp)](https://youtu.be/GE9-__WU5bk?t=245)

## Manage realm add-ons live

On a dedicated Unreal development server, open **F1 → Addons**. The owner (grade 6) can delegate quest tracking and player trading separately to **all administrators in the realm** (grade 5). Both start as owner-only settings. **F10** shows a read-only snapshot.

| Saelis delegates quest tracking | Vaenor previews a change |
|---|---|
| [![The owner can revoke tracker access or delegate trade settings](docs/media/odycer/realm-addons/owner.webp)](docs/media/odycer/realm-addons/owner.webp) | [![The administrator previews a one-quest limit and can restore the previous layout](docs/media/odycer/realm-addons/admin.webp)](docs/media/odycer/realm-addons/admin.webp) |

In our two-client Unreal 5.9 test, both players saw the tracker change from **3 quests to 2, then 1 and back to 2**. Each player kept all three quests in their log.

| After Vaenor reconnects | After the server restarts |
|---|---|
| [![The administrator can edit trade settings while the tracker is owner-only again](docs/media/odycer/realm-addons/reconnect.webp)](docs/media/odycer/realm-addons/reconnect.webp) | [![The owner sees revision 9 with two quests and trade settings of 7 m and 80 s](docs/media/odycer/realm-addons/restart.webp)](docs/media/odycer/realm-addons/restart.webp) |

Saelis then revoked tracker access and delegated trading. After reconnecting, Vaenor could change the timeout from **70 to 80 seconds**. The server retained both the permissions and the settings across a restart.

[Set up permissions and reproduce the test](server/plugins/ADMIN.md) · [Join the add-on discussion](https://github.com/witnesstodark/broken-sky/issues/1)

## Dawn Crypt · four players

The [private crypt test](docs/ODYCER_CLIENT.md#play-the-dawn-crypt-from-unreal) requires four distinct heroes and the Unreal flag `-BSOdycerCrypt` on each client. The standard [West Field launcher](server/odycer/client.py) does not set this flag.

Open the party panel with **P**, invite with **U** and accept with **Y**. Once all four heroes appear, each player presses **K** with the panel open. Move with the arrow keys and hold **Space** to attack. After victory, press **K** to return to the valley. Check the achievement with **J** and equip the title on the **C** character sheet.

For the [recorded run](https://youtu.be/GE9-__WU5bk?t=255), four automated Unreal clients on one PC joined the same private Zig server. All four rendered the fight. The demo uses four classes with distinct weapons. The character skins and some combat animations are specific to the recording.

| [4:25 · The four classes](https://youtu.be/GE9-__WU5bk?t=265) | [4:32 · Close combat](https://youtu.be/GE9-__WU5bk?t=272) |
|---|---|
| ![The party surrounds a watchman inside the crypt](docs/media/odycer/demo/watchman.webp) | ![The knight and skirmisher face a watchman at close range](docs/media/odycer/demo/melee.webp) |

Each hero earned **5 gold and 20 XP** for clearing the room. All four still had their titles equipped after the test server restarted.

| [4:43 · Victory](https://youtu.be/GE9-__WU5bk?t=283) | [4:48 · Title equipped](https://youtu.be/GE9-__WU5bk?t=288) |
|---|---|
| ![The party receives gold and experience after the fight](docs/media/odycer/demo/rewards.webp) | ![Back in the valley with the new title equipped](docs/media/odycer/demo/title.webp) |

## Build on Windows

Both `main` and `ultimate-odycer` carry this version. Install Unreal Engine 5.9, Visual Studio 2022 with C++ game tools, PowerShell 7, Python 3.11 and Git LFS. Allow about 15 GB for the project, including a separate asset download of about 4.3 GB.

```powershell
git lfs install
git clone https://github.com/zedarvates/broken-sky.git broken-sky
Set-Location broken-sky
python game/Tools/get_assets.py
$env:BROKEN_SKY_ENGINE = "C:\Program Files\Epic Games\UE_5.9"
python game/Tools/setup.py
pwsh -File game/Tools/build.ps1
```

Open `game/BrokenSky.uproject` and load `Content/BrokenSky/Maps/L_Zone` to explore the valley. The editor starts on the small test map. For the offline player guide, open `wiki/index.html`.

[Test scenarios](game/Tools/Tests/README.md) · [Contributing](CONTRIBUTING.md) · [Zig integration scope](docs/ODYCER_FULL_AUTHORITY.md) · [Server migration](docs/ULTIMATE_ODYCER_MIGRATION.md)

## In-game menus · from launch to play

### A shorter route to solo play

![Title screen in English](docs/media/odycer/ui/en/title.webp)

The title screen offers solo play and a realm picker when an accounts service is configured. Unavailable actions appear dimmed.

### Change language in one place

Open **Settings → General → Language** from the title, or press **Esc** in game and follow the same path. In French, look for **Paramètres → Général → Langue**.

![General settings and the open language list in French, then settings in English](docs/media/odycer/languages.webp)

This fork adds **French, Italian, German, Korean and Arabic** to English, Russian, Spanish (Spain), Portuguese (Brazil), Simplified Chinese and Japanese. Automated checks cover 4,870 source entries in each of the ten translated catalogs, including formatting arguments and font coverage. Native-speaker review remains open.

### Update announcements and terms without rebuilding the game

| News | Terms of use |
|---|---|
| ![Successive French announcements and a Japanese announcement from a test service](docs/media/odycer/bulletins.webp) | ![Initial agreement, revised terms and the realm list on a test account](docs/media/odycer/terms.webp) |
| The accounts service supplies announcements in all 11 languages. Reopen News to fetch changes. If the service is unavailable, the client can reuse the last valid response for that language or bundled text. | The service publishes a revision. Online players read to the last page before accepting. A new revision asks again. Solo play remains available if they decline. |

News and sample test terms cover all 11 languages. Supply your own terms before opening a public realm.

### Find your way in game

Open the adventure guide from the pause menu to see your achievements. In development builds, **F1** opens the dashboard and add-on manager. These screenshots use the Unreal test map.

| Achievements | Add-ons · F1 |
|---|---|
| ![Achievement overview](docs/media/odycer/ui/en/achievements.webp) | ![Add-on manager](docs/media/odycer/ui/en/addons.webp) |

![Development dashboard](docs/media/odycer/ui/en/admin.webp)

## What the optimizations change

| Change | Effect and limits |
|---|---|
| [Distant trees](https://github.com/zedarvates/broken-sky/commit/497d203104f7dddd23b1673b4b566d8ad87274ab) | The actor now ticks every 0.2 s. At 60 fps that schedules about 5 checks per second instead of 60, roughly 92% fewer. A tree update can wait until the next check. |
| [Navigation](https://github.com/zedarvates/broken-sky/commit/497d203104f7dddd23b1673b4b566d8ad87274ab) | `DynamicModifiersOnly` reuses baked navigation geometry. Runtime modifiers can change paths, while new walkable geometry needs an updated bake. |
| [Inventory replication](https://github.com/zedarvates/broken-sky/commit/12681e29cba911d073f8cbb9b66a02f72bed43cc) | Unreal’s Fast Array tracks changed bag slots. A sparse equipment list omits empty slots. The actual bandwidth saving depends on inventory activity. |

**Time on the server’s simulation thread.** In a [single-client selection test](docs/evidence/prefetch_43b_proof.json), the external Zig server spent **4.9282 ms → 0.009 ms** claiming the character reference during a tick with prefetch enabled. That freed **4.9192 ms** in this step. Background work took about 11.085 ms. This sample measures neither total login time nor client frame rate. [Test conditions](docs/ODYCER_AUTHORITY.md)

## Hostinger prompt for the private Zig world

<details>
<summary>Show deployment instructions</summary>

Use this prompt for the [Zig pilot](docs/ODYCER_AUTHORITY.md). You need
compatible Linux server builds and permission to use them on the VPS.

```text
Prepare a private Broken Sky movement and welcome quest test on my existing
Hostinger Game Server VPS <saved SSH connection>. Use zedarvates/broken-sky,
branch ultimate-odycer, at <reviewed commit>. Read docs/ODYCER_AUTHORITY.md,
docs/ODYCER_CLIENT.md, docs/ODYCER_CATALOG.md and docs/ODYCER_QUEST.md.

Check architecture, RAM, free disk, available ports, PostgreSQL, SSH access
and support for custom processes. Verify the supplied UO Linux LoginServer
and GameServer builds support the Broken Sky profile and interaction replies.
Stop and report missing prerequisites. Never install an unrelated game
template, reset the VPS, change production data or open public ports.

Use a new unprivileged service account, private working directories, separate
test databases, durable PostgreSQL settings and verified TLS. Read secrets
from the approved secret store. Keep them out of Git, logs and chat. Export
the welcome fixture to a new directory. Check for collisions and stage it
only in the disposable UO runtime. Start LoginServer, then GameServer with
UO_BROKEN_SKY=1. Verify the catalog and manifest. Run one accounts gateway
with the matching BS_ODYCER_WORLD_MANIFEST and private TLS endpoints.

Bind a private reverse proxy to loopback. Permit only the documented player
POST routes under /uo/, overwrite X-Real-IP, and forward to the player
listener. Use an SSH tunnel to this proxy on each trusted test workstation.
Keep admin, database and raw internal account listeners inaccessible.
Run two matching UE development clients locally with --welcome and --port
set to the forwarded port. Check mutual movement, early talk refusal,
completion, logout, isolated restart and no duplicate rewards.

Report the tested commits, redacted results, service status, private tunnel
instructions, recovery and rollback steps. Clearly label untested checks.
Do not treat this pilot as a complete MMO or deploy a public service.
```

</details>

## Hostinger game server prompt

<details>
<summary>Show deployment instructions</summary>

For the separate Zig world experiment, read the [authority map](docs/ODYCER_AUTHORITY.md),
[two-client Unreal development guide](docs/ODYCER_CLIENT.md) and
[quest conversion example](docs/ODYCER_CATALOG.md).
The following prompt targets the existing Unreal realm with optional Odycer login.

Use the [migration guide](docs/ULTIMATE_ODYCER_MIGRATION.md) to prepare your artifacts.
The fork connects to Ultimate Odycer for login and live session counts. **A playable
world still requires a matching Unreal dedicated server and client.** This repository
does not distribute Ultimate Odycer or a Linux realm package.

Replace the angle-bracket fields below. Give the agent access through your deployment
tool's saved SSH connection. Keep passwords, private keys and tokens out of the prompt.

```text
Bring up a private Broken Sky test realm on my Hostinger Game Server VPS.
Use https://github.com/zedarvates/broken-sky, branch ultimate-odycer.
Resolve and record the commit. Read docs/ULTIMATE_ODYCER_MIGRATION.md and
server/odycer/README.md before making changes.

VPS connection profile: <saved SSH profile>
Game Panel instance or service namespace: <name>
HTTPS accounts hostname: <accounts.example.org>
Advertised Unreal address: <play.example.org:7777>
Testers allowed through the firewall: <approved source addresses or VPN>
Verified UO Linux release or existing private TLS services: <artifact or service refs>
Matching Linux BrokenSkyServer package, cooked map and client: <artifact refs>
Trusted checksums, TLS materials and configuration: <secure references only>

1. Inspect the OS, architecture, access rights, RAM, CPU, free disk, occupied
   ports, DNS, firewall and existing AMP, web and database services. Preserve
   other instances. Do not reinstall the OS, buy upgrades or replace the panel.
   Verify artifact versions, checksums and map availability. If a dependency
   is missing, report exactly what is needed and what can still be tested.
   For a missing realm package, run the guide's package preview on a Linux
   build machine. Keep Unreal compilation off the live VPS.
2. Back up affected configuration and data. Stage an isolated release with
   unprivileged services and persistent data outside the checkout. Use the
   approved UO package instructions and matching templates. Verify LoginServer
   and GameServer TLS. Keep their databases separate from Broken Sky's.
3. Configure the BS_ODYCER_* settings from the guide. From the fork root run
   python3 -B -m server.odycer.linux_server host --launcher "$REALM_LAUNCHER"
   as the service user with the staged launcher path. Resolve any errors before
   starting services. This offline check cannot certify connectivity. Start Broken Sky
   accounts with --players-port 7702. Proxy HTTPS only to the loopback
   player port and overwrite X-Real-IP. Keep 7700, 7701, 7702, databases
   and admin interfaces private. Never enable test logins on this host.
4. Start the matching Unreal realm with its own caller file and reachable
   -BSRealmAddress. Restrict HTTPS and the actual Unreal UDP port to testers.
   Set AccountsOrigin and bOdycerLogin=True in the matching client build.
   Configure supervised startup and graceful shutdown for this instance.
5. Verify from a tester machine with two disposable accounts. Check TLS,
   login, realm selection, hero creation, simultaneous play, movement seen
   by both clients, save, logout and reconnect after a controlled restart
   of this new instance. Check UO status separately from Unreal population.
6. Report the client URL and game address, versions, service names, ports,
   redacted evidence, failed or untested checks, backup locations and exact
   rollback steps. If a change breaks an existing service, revert only your
   changes. Do not claim a playable deployment until a client joins the map.
```

</details>

## Credits and licensing

Original game by [Stefan Vaskevich](https://www.youtube.com/@stefan_ai_3d). The [itch.io build](https://witnesstodark.itch.io/the-broken-sky), [trailer](https://youtu.be/q_KPwp2OXBM) and [development history](docs/HISTORY.md) describe the original project.

[MIT code](LICENSE) · [CC BY 4.0 for the original author’s art, writing and sound](LICENSE-ART.md). Credit **Stefan Vaskevich, World of Oldcraft: The Broken Sky**. [Third-party credits and terms](CREDITS.md).
