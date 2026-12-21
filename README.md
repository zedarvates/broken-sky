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

## Credits and licensing

Original game by [Stefan Vaskevich](https://www.youtube.com/@stefan_ai_3d). The [itch.io build](https://witnesstodark.itch.io/the-broken-sky), [trailer](https://youtu.be/q_KPwp2OXBM) and [development history](docs/HISTORY.md) describe the original project.

[MIT code](LICENSE) · [CC BY 4.0 for the original author’s art, writing and sound](LICENSE-ART.md). Credit **Stefan Vaskevich, World of Oldcraft: The Broken Sky**. [Third-party credits and terms](CREDITS.md).
