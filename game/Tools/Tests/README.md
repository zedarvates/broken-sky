# Run a scenario

Start in the repository root after [building the editor](../../../README.md). The test launcher starts the game with uncooked project content. Close the editor before rebuilding.

```powershell
pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/smoke.txt
pwsh -File game/Tools/Online/run_online.ps1 -Test online_fight -Headless
pwsh -File game/Tools/Online/run_online.ps1 -Test online_fight -Headless -Lag 200 -Loss 5
```

[Smoke](smoke.txt) runs on the development level. Its three pictures show walking, riding and a jump. Read the last log lines and check every requested PNG under `game/Saved/Tests/`. A complete run prints `script ran to its end: True`. Investigate errors even when a picture looks right.

A single-player script contains a time in seconds followed by a console command. Use `shot name` to save a picture. End the script with `quit`. The launcher resolves the script name from `game/`. A script for the main zone needs `-Map /Game/BrokenSky/Maps/L_Zone`. Some scenarios need a prior save or a particular start state. Give each test its own save slot.

The online runner pairs [client A](online_fight_a.txt) and [client B](online_fight_b.txt) by their common name. It uses the zone by default. It starts a local server and both clients, then compares the logs under `game/Saved/Online/`. Check both completions and the comparison. Omit `-Headless` to inspect the two windows.

The Shipping target disables the test commands. Use the Development editor build for these scripts.


### Local title and server selector (2026-12-25)

`title_local_selector_20261225.txt` uses the fictional server rows in `title_local_selector_fixture.json`. Run in an isolated copy with `AccountsOrigin` empty and `bOdycerLogin=False`; temporarily substitute the fixture for `Content/BrokenSky/Data/servers.json` and restore the original in a finally step. Never click Connect. The visual-review pipeline exercises English/French titles, selection, return, credits, news, settings and solo. It also checks the existing white title mark and preserves the local account name. This is a Win64 Development recipe, not a VPS connectivity or Shipping test.
