# Working with an agent

- Start with [setup](docs/BUILDING.md) and [contribution checks](CONTRIBUTING.md). Read the affected code and its nearest tests. Keep the change focused on the requested behaviour.
- The Unreal project is in `game/`. Gameplay lives in `game/Source/BrokenSky/`, data in `game/Content/BrokenSky/Data/`, language files in `game/Loc/`, and account service tests in `server/accounts/tests/`.
- Language ownership: the game client is C++ / Unreal Engine 5.9 only. Zig Server V2 is server-side only. Python under `game/Tools/` and `server/odycer/` is tooling and tests, never a runtime dependency of the client. Never propose Zig or Python for game-client code.
- Keep at most **2 worktrees in play**. Before starting a third, consolidate and retire one. Never delete or overwrite a worktree that holds another agent's uncommitted work, and never touch localization files another agent owns.
- Set `BROKEN_SKY_ENGINE` to the Unreal 5.9 installation. After cloning, run `python game/Tools/get_assets.py` to download the large files. From the root, run `python game/Tools/setup.py`, then `pwsh -File game/Tools/build.ps1`. Close the editor before rebuilding.
- Use `pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/smoke.txt` and the relevant [feature scenarios](game/Tools/Tests/README.md). Verify the final completion line, errors and every picture. Test shared rules with two clients. Report any checks you could not run.
- Preserve other people’s edits. Ask before changing binary assets, opening an interactive program, publishing anything or overwriting a save. Never edit LFS pointer text, generated caches or account data. Keep the separate world level out of Git.
- For the Zig authoritative integration, start with [ODYCER_FULL_AUTHORITY.md](docs/ODYCER_FULL_AUTHORITY.md): architecture, authority boundary, wire contract and verification gates.
- Use the [wiki](wiki/index.html) to check the player’s experience. Keep text and tests in step with the code.
- Follow [visual reviews](docs/visual-review/GUIDE.md) before and after each visible milestone. Preserve the baseline, compare matching shots, inspect the static pair and optional animated WebP, and report gaps. For network features document unused server capabilities and include a [copyable integration prompt](docs/visual-review/PROMPTS.md).
