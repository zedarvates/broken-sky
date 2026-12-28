# Broken Sky · Documentation

[English overview](../README.md) · [Présentation en français](../README.fr.md) · [Intégration Ultimate Odycer en français](ODYCER_FULL_AUTHORITY.md)

## Play the game

| Start here | Next step |
|---|---|
| [Build on Windows](BUILDING.md) | Download the separate assets, build the Unreal 5.9 editor target and open `L_Zone` for the valley. The editor starts on a small test map. |
| [Find a menu](MENU_INVENTORY.md) | Change the language, open the adventure guide or browse [achievements](ACHIEVEMENTS.md). |
| [Explore the valley](../wiki/pages/controls.html) | Read about [quests](../wiki/pages/quests.html) and [mounts](../wiki/pages/mounts.html). For the searchable guide, open `wiki/index.html` locally. |

## Choose who runs the world

| Mode | Who keeps the character? | Where to start |
|---|---|---|
| Solo | The local game | [Play and test](BUILDING.md) |
| Unreal realm | The Broken Sky accounts service stores heroes and saves. Unreal simulates the realm. | [Run a realm](../server/README.md). Optional [UO login](../server/odycer/README.md) changes how players sign in. |
| West Field | The external Zig GameServer owns the character and simulates a limited part of the valley. | [Set up a private world](ODYCER_AUTHORITY.md#private-protocol-test). The compatible Zig server is distributed separately. |

### Unreal realm

- **Players** can open the [auction house](AUCTIONS.md) with `/auction` or `/hdv`. Solo offers a read-only preview.
- **Realm owners** can review [F1 rules](F1_RULES.md), [add-ons](F1_ADDONS.md) and [live delegation](../server/plugins/ADMIN.md). The last guide walks through a two-client test and a restart.

### West Field

1. Check the [server profile](ODYCER_MATRIX.md) and [authority boundaries](ODYCER_AUTHORITY.md). Use disposable accounts and a private test database.
2. Export the [West Field collision grid](ODYCER_ZONE.md#include-west-field). Match the client and server grid digests. Install the [catalogues](ODYCER_CATALOG.md) for the encounters you want to test.
3. [Launch two clients](ODYCER_CLIENT.md#select-the-west-field-grid) with different heroes. Use `--zone --west-field` for the extended grid. Add `--welcome` for the [opening quest](ODYCER_QUEST.md) or `--shop` for [Alder’s stall](ODYCER_CLIENT.md#alder-in-unreal).
4. Choose a test below. Check each hero’s state again after reconnecting.

| Test | What to check |
|---|---|
| [Equipment and inventory](ODYCER_GEAR.md) | Compare **I** (bag) with **C** (character sheet) after equipping an item. |
| [Gathering and crafting](PROFESSIONS.md) | Use **Shift + J** near a resource and **K** outside the party panel. Compare inventory and ranks after the server restarts. |
| [Player auctions and mail](HDV_ODYCER.md) | Open **H** near Alder. After a sale, both players use **M** to collect their deliveries. Check the buyer’s items and the seller’s proceeds separately. |
| [Dawn Crypt](ODYCER_CLIENT.md#play-the-dawn-crypt-from-unreal) | Use four heroes with the Unreal flag `-BSOdycerCrypt`. The [launcher](../server/odycer/client.py) does not enable it. Check the reward, return to the valley and equip the title. |

## Contribute and verify

Start with the [contribution checklist](../CONTRIBUTING.md). Use the [scenario guide](../game/Tools/Tests/README.md) for gameplay checks and the [visual review guide](visual-review/GUIDE.md) for matching screenshots. The [protocol tests](ODYCER_AUTHORITY.md#verification-gates) use simulated transports. Live multiplayer checks require separate clients and a compatible server.
