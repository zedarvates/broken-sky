<div align="center">

<a href="https://witnesstodark.itch.io/the-broken-sky"><img src="docs/media/readme/film.webp" alt="The Broken Sky: riding into Hewnwood, gliding over the rift, a fight, the river, the city and the barley at sunset" width="100%"></a>

<h1>World of Oldcraft: The Broken Sky</h1>

**Experimental fork · [Local setup](server/odycer/README.md) · [Migration guide](docs/ULTIMATE_ODYCER_MIGRATION.md) · [Hostinger prompt](#hostinger-game-server-prompt)**

Build this branch for optional Odycer login or the [private Zig world pilot](docs/ODYCER_CLIENT.md).
The downloads below are from the original project.

**An online MMO in Unreal Engine 5.9, built with AI agents.**

[Watch the video](https://youtu.be/q_KPwp2OXBM) · [Play it on itch.io](https://witnesstodark.itch.io/the-broken-sky) · [How it was made](docs/HISTORY.md) · [Build the project](docs/BUILDING.md) · [Help out](#build-it-with-me)

</div>

You wake up in Dawnglade, a farming village at the edge of a rift. Learn to fight, find a mount and ride up to Highcrown, the city on the plateau. The fastest way back down is to jump off the wall with a glider.

- **37 quests** in one valley, from level 1 to 10
- **Six races and five classes**, with 56 weapons and armour you can swap piece by piece
- **Multiplayer** on a dedicated server, with parties, chat and guilds. You can also play alone.
- **Simulated adventurers** who quest, ride and sit in the inn next to you
- **A demon** somewhere under the rocks. Finding him is your problem.

## From 12.6 to 49.5 billion tokens

In November 2026 I gave Claude Fable 5.2 a brief, a cloud PC and a target of 10 billion tokens. It worked almost alone for eight days and stopped at 12.66 billion. The result was playable, and also empty in places.

The top comment under [that video](https://youtu.be/19bPFaUszM0) asked me to refine it for one more week. So I went on. Every build got played, every problem got written down, and teams of agents fixed it around the clock.

These clips flip between the two versions on the same route.

<table>
<tr>
<td width="50%"><img src="docs/media/readme/light.webp" alt="The light, before and after" width="100%"><br><b>Light.</b> You can see your own hero in the shade now.</td>
<td width="50%"><img src="docs/media/readme/road.webp" alt="The road and the woods, before and after" width="100%"><br><b>The road and the woods.</b> 8,339 trees became 26,074.</td>
</tr>
<tr>
<td><img src="docs/media/readme/water.webp" alt="The river and the rift, before and after" width="100%"><br><b>Water and the rift.</b> Real banks, and a rope bridge.</td>
<td><img src="docs/media/readme/villages.webp" alt="Three meadows that became hamlets" width="100%"><br><b>Villages.</b> Three empty meadows became hamlets with quests.</td>
</tr>
<tr>
<td><img src="docs/media/readme/heroes.webp" alt="Heroes and armour, before and after" width="100%"><br><b>Heroes.</b> 16 armour sets you can mix, even on a War Pig.</td>
<td><img src="docs/media/readme/fights.webp" alt="Fights, before and after" width="100%"><br><b>Fights.</b> Skills got new effects, so you can read what happens.</td>
</tr>
</table>

| | Version one | Now |
|---|---|---|
| Tokens | 12.66 billion | 49.5 billion |
| At API prices | $6,528 | about $22,000 |
| Quests | 16 | 37 |
| Trees | 8,339 | 26,074 |
| Multiplayer | none | a real server |

[The long version](docs/HISTORY.md) goes build by build.

### The art

The concept art, armour sheets, icons and painted loading screens started on Higgsfield. Most 3D models came out of Tripo and were fitted together in Blender. Every loading screen is a real place in the game, painted over a screenshot.

<img src="docs/media/readme/art.webp" alt="Game screenshots turning into painted loading screens" width="100%">

## How it's made

1. **Somebody plays.** They send a screenshot and say what feels wrong.
2. **An agent turns that into a task** with steps, and a place in the game where the fix can be checked.
3. **Another agent builds it** in its own copy of the project, then films the spot before and after.
4. **A second model reviews** the code and the pictures.
5. **A person looks at the result** and decides.

The agents read [AGENTS.md](AGENTS.md) first. It says where things live, how to build and how to test, and it works for Claude Code, Codex and most other coding agents. Feel free to point yours at it.

## What's in here

| Folder | What you'll find |
|---|---|
| [`game/`](game) | The Unreal project: C++ in `Source`, quests and tuning in `Content/BrokenSky/Data`, six languages in `Loc` |
| [`game/Tools/`](game/Tools) | Scripts that build the game, run it and check it |
| [`server/`](server) | The accounts service and how to run a local multiplayer test |
| [`assets/`](assets) | Editable art and sound |
| [`wiki/`](wiki/index.html) | The game's own wiki. Open `wiki/index.html` from disk. |
| [`docs/`](docs) | The history and the build guide |

## Run it

To play, get the build from [itch.io](https://witnesstodark.itch.io/the-broken-sky).

To work on it you need Windows, Unreal Engine 5.9, Visual Studio 2022, Python 3.11 and Git LFS.

```powershell
git clone https://github.com/witnesstodark/broken-sky.git
cd broken-sky
python game/Tools/get_assets.py
$env:BROKEN_SKY_ENGINE = "C:\Program Files\Epic Games\UE_5.9"
python game/Tools/setup.py
pwsh -File game/Tools/build.ps1
```

The clone is about 450 MB, mostly the wiki's pictures. `get_assets.py` then downloads the art, about 4.3 GB, from a separate file server and checks every file. Run it again if the connection breaks and it carries on where it stopped. The [build guide](docs/BUILDING.md) has every step, including packaging your own version.

## Build it with me

I'd like this to become a game people make together, so pull requests are open. You don't have to be an engine programmer.

- **Found a bug?** Open an issue with the place, your hero and what happened. A short clip helps a lot.
- **Want a small first task?** Fix a quest hint, add a missing sound or improve a translation.
- **Have a bigger idea?** Open an issue before you start, so nobody else is building the same thing.
- **Working with an agent?** Great. Tell me which one, and play the result yourself before you send it.

[CONTRIBUTING.md](CONTRIBUTING.md) explains how to send a change and what gets checked.

## Hostinger prompt for the private Zig world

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

## Hostinger game server prompt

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

## Licence

The code is [MIT](LICENSE). My own art, text and sound are [CC BY 4.0](LICENSE-ART.md): use them for anything you like, and credit "Stefan Vaskevich, World of Oldcraft: The Broken Sky". Some parts came from other people or services and keep their own terms. [CREDITS.md](CREDITS.md) lists them.

Made by [Stefan Vaskevich](https://www.youtube.com/@stefan_ai_3d). You can support the next version on [Patreon](https://www.patreon.com/Stefan3DAI).
