# Run a scenario

For the README screenshots, run [gallery_crypt_ui.txt](gallery_crypt_ui.txt) on L_Dev at 1280×720 with an isolated development profile in each language. The [four-player crypt probe](../../../docs/ODYCER_CLIENT.md#play-the-dawn-crypt-from-unreal) captures the party and encounter separately.

Start in the repository root after [building the editor](../../../README.md). The test launcher starts the game with uncooked project content. Close the editor before rebuilding.

```powershell
pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/smoke.txt
pwsh -File game/Tools/Online/run_online.ps1 -Test online_fight -Headless
pwsh -File game/Tools/Online/run_online.ps1 -Test online_fight -Headless -Lag 200 -Loss 5
```

[Window drag](window_drag.txt) checks the bag's close button, position on reopening and map zoom.
For [all window states](window_drag_all.txt), use a fresh standalone development profile on L_Dev.
Enable the local plugin preview in the test process only.

```powershell
pwsh -NoProfile -Command '$env:BS_PLUGIN_ADMIN_PREVIEW="1"; & ./game/Tools/run_game.ps1 -Test Tools/Tests/window_drag_all.txt -Width 1280 -Height 720'
```

Look for 31 distinct `DragCheck` results with `PASS` and no `missing` or `CHECK`.
Compare the two `drag_26` images for the connection dialog (128 pixels right and 43 down).
Group and trade use offline fixtures. This run does not exercise a live server.

[Smoke](smoke.txt) runs on the development level. Its three pictures show walking, riding and a jump. Read the last log lines and check every requested PNG under `game/Saved/Tests/`. A complete run prints `script ran to its end: True`. Investigate errors even when a picture looks right.

A single-player script contains a time in seconds followed by a console command. Use `shot name` to save a picture. End the script with `quit`. The launcher resolves the script name from `game/`. A script for the main zone needs `-Map /Game/BrokenSky/Maps/L_Zone`. Some scenarios need a prior save or a particular start state. Give each test its own save slot.

The online runner pairs [client A](online_fight_a.txt) and [client B](online_fight_b.txt) by their common name. It uses the zone by default. It starts a local server and both clients, then compares the logs under `game/Saved/Online/`. Check both completions and the comparison. Omit `-Headless` to inspect the two windows.

The Shipping target disables the test commands. Use the Development editor build for these scripts.


### Local title and server selector (2026-12-25)

`title_local_selector_20261225.txt` uses the fictional server rows in `title_local_selector_fixture.json`. Run in an isolated copy with `AccountsOrigin` empty and `bOdycerLogin=False`; temporarily substitute the fixture for `Content/BrokenSky/Data/servers.json` and restore the original in a finally step. Never click Connect. The visual-review pipeline exercises English/French titles, selection, return, credits, news, settings and solo. It also checks the existing white title mark and preserves the local account name. This is a Win64 Development recipe, not a VPS connectivity or Shipping test.

For the development admin panel, capture [the four reference views](admin_console.txt) with the [visual review runner](../../../docs/visual-review/GUIDE.md). Then run [admin_navigation](admin_navigation.txt) at 1280 × 720 to click every F1 tab and check the gear shortcut and Escape. Use the runner's isolated user directory. The scenarios leave add-on settings and support tickets unchanged. F10 plugin inspection has separate access checks.
