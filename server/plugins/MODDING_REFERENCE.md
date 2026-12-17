# What modding tools teach us about realm plugins

Research note, 17 December 2026. Companion to [server plugin design](SERVER_PLUGINS.md). The [current manager](README.md) handles one quest-tracker slot and one previous version per package. The workflow below is a proposal.

## Practices worth adopting

| Evidence | Broken Sky and Ultimate Odycer decision |
| --- | --- |
| [Nexus Collections](https://help.nexusmods.com/article/115-guidelines-for-collections) reference mods. [Collection options](https://modding.wiki/en/nexusmods/collections/creating-collections/mod-options) recommend exact versions for stable sets. [Submission guidelines](https://help.nexusmods.com/article/28-file-submission-guidelines) cover rights and attribution. | Keep one page per contribution, with release history, author, source, permission to distribute, screenshots and known issues. Share a profile by reference. Never assume that referencing a file allows repackaging it. |
| [Vortex conflict rules](https://github.com/Nexus-Mods/Vortex/wiki/MODDINGWIKI-Users-General-Managing-File-Conflicts) let users choose which file wins. | Show the precise resource that conflicts. For exclusive gameplay settings reject competing writers until the owner selects one. Do not silently let the last installed plugin decide rewards. |
| [Fabric metadata](https://docs.fabricmc.net/develop/loader/fabric-mod-json) distinguishes environments and dependency types. | Declare target, required and optional dependencies, incompatible versions and protocol constraints. Show the chain of missing requirements before touching a running realm. |
| [Paper plugin metadata](https://docs.papermc.io/paper/dev/plugin-yml) distinguishes dependencies, optional integrations and permissions. | Treat compatibility and operator authorization as separate checks. Declaring a permission cannot grant it. |
| [Unreal Game Features](https://dev.epicgames.com/documentation/unreal-engine/game-features-and-modular-gameplay-in-unreal-engine) can attach components to eligible actors on clients, servers or both. | Evaluate Game Features for prebuilt Unreal extensions. A component on the Unreal server cannot change gameplay owned by a separate Zig process. |
| [Oxide lifecycle](https://docs.oxidemod.com/guides/developers/plugin-lifecycle) supports hot loading and unload hooks. [Configuration guidance](https://docs.oxidemod.com/guides/owners/configure-plugins) warns that unload can overwrite edited settings. | Stage changes in a new revision. Quiesce outgoing handlers, preserve old state separately and acknowledge only after the new version is active. Require restart when no safe transition exists. |

## From a contributor to a live realm

1. **Author** supplies a manifest, example settings, change log, migration and removal notes, license and minimal reproducible test. Supply a small example and a local validator so authors can check a package without access to the realm.
2. **Owner** reviews each release and approves the exact artifact for a private catalogue. Record its digest and origin. A digest identifies bytes, not a trustworthy author. Start with data-only packages. Native code requires separate review and deployment.
3. **Administrator in game** opens Administration → Plugins → Preview changes. Display target realm, actual authority, versions before and after, required dependencies, optional features, conflicts, affected players and downtime. Separate permission to change configuration from permission to restart. Players cannot install or approve releases.
4. **Resolver** checks the entire proposed profile for missing dependencies, cycles, incompatible versions, client requirements and conflicting settings. A missing optional dependency disables only the optional integration. Refuse removal if an active plugin requires the package. Keep the current profile intact on any failure.
5. **Authority** rechecks permissions, realm and expected revision. Apply only the reviewed plan. Track desired, pending and active revisions separately. Save the exact resolved package versions, hashes, settings schema and effective configuration for each revision. Restore a complete tested set only when its data migrations are reversible.

## Example preview for West Field

| Requested operation | Expected decision |
| --- | --- |
| Enable compact quest tracker for an Unreal realm | Existing pilot reads the host environment at startup. Live changes need a new server-side handler. |
| Change Driftstone respawn from 45 to 60 seconds on the UO world | Current [West Field catalogue](../../docs/ODYCER_CATALOG.md) requires a fresh export and server restart. Show pending until the GameServer confirms the active value. |
| Use that same UO capability on an Unreal realm with UO login only | Unavailable. The identity provider does not control spawning. |
| A second package proposes 30 seconds for the same creature | Show both package names and the conflicting field. Keep the current timer until resolved. |
| A contributor republishes different bytes with the same version | Block activation until a new release is reviewed. |

## First deliverable

Build a read-only in-game preview for one owner-approved local profile before adding downloads. Test a valid set, an absent required dependency, an optional dependency, a cycle, a changed digest, a duplicate writer, denied access and a stale revision. Verify no database or world mutation during preview. Reuse Ultimate Odycer's template loaders and keep the external panel available for recovery.
