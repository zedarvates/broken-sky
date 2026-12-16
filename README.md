<div align="center">

<a href="https://witnesstodark.itch.io/the-broken-sky"><img src="docs/media/readme/film.webp" alt="The Broken Sky: riding into Hewnwood, gliding over the rift, a fight, the river, the city and the barley at sunset" width="100%"></a>

<h1>World of Oldcraft: The Broken Sky</h1>

**Experimental fork · [Ultimate Odycer login and setup](server/odycer/README.md)**

Build this branch to use the optional login provider. The downloads below are from the original project.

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

## Licence

The code is [MIT](LICENSE). My own art, text and sound are [CC BY 4.0](LICENSE-ART.md): use them for anything you like, and credit "Stefan Vaskevich, World of Oldcraft: The Broken Sky". Some parts came from other people or services and keep their own terms. [CREDITS.md](CREDITS.md) lists them.

Made by [Stefan Vaskevich](https://www.youtube.com/@stefan_ai_3d). You can support the next version on [Patreon](https://www.patreon.com/Stefan3DAI).
