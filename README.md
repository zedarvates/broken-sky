# The Broken Sky · Ultimate Odycer

**English** · [Français](README.fr.md) · [Development branch](https://github.com/zedarvates/broken-sky/tree/ultimate-odycer) · [Original game](https://github.com/witnesstodark/broken-sky) · [Compare the code](https://github.com/zedarvates/broken-sky/compare/6d76844bbeaf478773c5150b855a810da20c7813...69fc9fd9f0c364a50a8dd354f5d7237d1db077a6)

This fork of Stefan Vaskevich’s Unreal Engine 5.9 MMO adds a choice of servers, in-game administration and a way to test multiplayer rules on Ultimate Odycer. Solo play and Unreal realms remain available.

![Opening the micro menu, administration dashboard and add-on manager](docs/media/odycer/admin.webp)

*From the character window to the admin dashboard and add-on controls in a development build. All six animations use in-game screenshots.*

## Which version should I use?

| Version | What you get |
|---|---|
| [Original project](https://github.com/witnesstodark/broken-sky/tree/6d76844bbeaf478773c5150b855a810da20c7813) | Solo play, multiplayer realms and six interface languages. This fork’s `main` keeps that game code. |
| [`ultimate-odycer`](https://github.com/zedarvates/broken-sky/tree/ultimate-odycer) | Build this branch for the server picker, optional Odycer login, micro menu, admin tools, news panel and experimental Zig integration. The comparison above covers 81 commits up to `69fc9fd`. |
| **Menus and 11 languages** | Also on `ultimate-odycer`, the title and settings update adds the language picker, five more translations, editable announcements and versioned terms. [Illustrated guide](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/MENU_INVENTORY.md) · [Server editing guide](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/server/accounts/README.md) |

## Playing and hosting

- **Choose a server.** Enter the host and ports in the picker. Optional Odycer sign-in lets the accounts service handle login while Unreal continues to run the realm. See [account setup](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/server/odycer/README.md).
- **Manage a test session.** The micro menu brings character tools together. In development builds, the admin panel lets you inspect server information, check add-on status and toggle modules.
- **Test server rules.** A separate [private Zig world](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/ODYCER_FULL_AUTHORITY.md) prototype covers selected encounters in West Field, level and XP updates, party controls and faction standings. It needs a compatible external Zig Server V2. The full valley still runs in Unreal.

## What the optimizations change

| Change | Effect and limits |
|---|---|
| [Distant trees](https://github.com/zedarvates/broken-sky/commit/497d203104f7dddd23b1673b4b566d8ad87274ab) | The actor now ticks every 0.2 s. At 60 fps that schedules about 5 checks per second instead of 60, roughly 92% fewer. A tree update can wait until the next check. |
| [Navigation](https://github.com/zedarvates/broken-sky/commit/497d203104f7dddd23b1673b4b566d8ad87274ab) | `DynamicModifiersOnly` reuses baked navigation geometry. Runtime modifiers can change paths, while new walkable geometry needs an updated bake. |
| [Inventory replication](https://github.com/zedarvates/broken-sky/commit/12681e29cba911d073f8cbb9b66a02f72bed43cc) | Unreal’s Fast Array tracks changed bag slots. A sparse equipment list omits empty slots. The actual bandwidth saving depends on inventory activity. |

**Time on the server’s simulation thread.** In a [single-client selection test](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/evidence/prefetch_43b_proof.json), the external Zig server spent **4.9282 ms → 0.009 ms** claiming the character reference during a tick with prefetch enabled. That freed **4.9192 ms** in this step. Background work took about 11.085 ms. This sample measures neither total login time nor client frame rate. [Test conditions](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/ODYCER_AUTHORITY.md)

## In-game menus · from launch to play

### A shorter route to solo play

The earlier local title screen put language selection below the main actions. The new one keeps **Play solo** next to the server picker when the accounts service is configured. The last two frames show that layout in English and French. Unavailable actions, including the intro video, appear dimmed.

![Before and after the local title redesign, with the separate language button removed](docs/media/odycer/title.webp)

### Change language in one place

Open **Settings → General → Language** from the title, or press **Esc** in game and follow the same path. In French, look for **Paramètres → Général → Langue**.

![General settings and the open language list in French, then settings in English](docs/media/odycer/languages.webp)

The development branch adds **French, Italian, German, Korean and Arabic** to English, Russian, Spanish (Spain), Portuguese (Brazil), Simplified Chinese and Japanese. Automated checks cover 4,710 source entries in each of the ten translated catalogs, including formatting arguments and font coverage. Native-speaker review remains open.

### Update announcements and terms without rebuilding the game

| News | Terms of use |
|---|---|
| ![Successive French announcements and a Japanese announcement from a test service](docs/media/odycer/bulletins.webp) | ![Initial agreement, revised terms and the realm list on a test account](docs/media/odycer/terms.webp) |
| The accounts service supplies announcements in all 11 languages. Reopen News to fetch changes. If the service is unavailable, the client can reuse the last valid response for that language or bundled text. | The service publishes a revision. Online players read to the last page before accepting. A new revision asks again. Solo play remains available if they decline. |

News covers all 11 languages. The sample terms include English and French test text. Supply your own terms before opening a public realm.

### Find your way in game

Open the pause menu, choose the adventure guide and jump to a character panel. Dimmed entries identify features still in development.

![Pause menu, adventure guide and character sheet on the Unreal test map](docs/media/odycer/guide.webp)

## Build the public development branch

Use Windows, Unreal Engine 5.9, Visual Studio 2022 with C++ game tools, PowerShell 7, Python 3.11 and Git LFS. Allow about 15 GB of free space. The asset downloader fetches about 4.3 GB and can resume.

```powershell
git lfs install
git clone --branch ultimate-odycer https://github.com/zedarvates/broken-sky.git broken-sky
Set-Location broken-sky
python game/Tools/get_assets.py
$env:BROKEN_SKY_ENGINE = "C:\Program Files\Epic Games\UE_5.9"
python game/Tools/setup.py
pwsh -File game/Tools/build.ps1
```

[Build and run](docs/BUILDING.md) · [Wiki · open `wiki/index.html` locally](https://github.com/zedarvates/broken-sky/tree/ultimate-odycer/wiki) · [Contributing](CONTRIBUTING.md) · [Server migration](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/docs/ULTIMATE_ODYCER_MIGRATION.md) · [Hosting notes](https://github.com/zedarvates/broken-sky/blob/ultimate-odycer/README.md#hostinger-game-server-prompt)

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
