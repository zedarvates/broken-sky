# Core vs Addon Architecture (Broken Sky & Ultimate Odycer)

This document defines the boundary between the game **core** and **managed addons** controlled by `server/plugins/`.

## 1. Core (remains in the main codebase)

These subsystems own identity, transport, security and the minimal gameplay loop and must not be turned into addons:

- **Identity, session and admission**: `server/accounts/`, `BSNetAccount`, `BSNetRealm`, `/uo/login`, `/uo/heroes`, `/uo/enter`, `/uo/logout`.
- **Authority and network isolation**: `BSOdycerMode`, `BSOdycerIsolation`, `BSOdycerZone`, `BSNetCall`, `BSGameState`.
- **Core simulation**: movement, primary combat and unit replication (`BSHeroMovementComponent`, `BSNetCombat`, `BSNetUnitComponent`).
- **In-game addon admin bridge**: `BSPluginAdmin` (server-checked read-only snapshot).

## 2. Managed addons (registry, catalogue and profiles)

Each optional or per-realm feature uses a typed **slot** defined in `server/plugins/slots.py`:

| Slot | Target | Authority | Apply mode | Host env var | Wrapped subsystem |
| --- | --- | --- | --- | --- | --- |
| `quest-tracker` | `client` | `unreal` | `next-start` | `BS_TRACKER_LAYOUT` | `SBSHudQuests` / `ABSGameState` |
| `dungeon-caldeira` | `combined` | `any` | `next-start` | `BS_CALDEIRA_ADDON` | `game/Plugins/Caldeira` + `server/caldera/` |
| `uo-creatures-respawn` | `server` | `uo` | `restart-required` | `BS_UO_RESPAWN_OVERRIDE` | `server/odycer/creatures.py` (`creatures.json` never mutated) |
| `uo-p2p-trade` | `combined` | `any` | `next-start` | `BS_P2P_TRADE_ADDON` | `BSNetP2PTrade` |
| `llm-test-players` | `server` | `any` | `next-start` | `BS_LLM_BOTS_ADDON` | `server/odycer/bots/jev.py` (stores only `api_key_env` variable name, never a secret) |

## 3. Manifest contract (API `1.0.0` backward-compatible)

- **Required fields** (unchanged): `id`, `author`, `version`, `api`, `slot`, `settings`.
- **Optional v2 fields**: `target` (`client` | `server` | `combined`), `authority` (`unreal` | `uo` | `any`), `apply_mode` (`next-start` | `hot-apply` | `controlled-reload` | `restart-required`), `capabilities` (versioned strings such as `creatures.respawn.v1`).
- **Invariants**: pure UTF-8 JSON <= 16 KiB, no unknown or duplicate keys, no executable code, SHA-256 verified by the owner catalogue, one active package per slot in the per-instance SQLite registry.

## 4. Authority rules

- `authority=unreal` rejects `uo`-only slots.
- `authority=uo` rejects `unreal`-only slots (such as `quest-tracker`) and requires `uo_adapter.py`, which validates overrides against authored game data (such as `game/Content/BrokenSky/Data/creatures.json`) without mutating source files.
