# Visual reviews for Broken Sky

Use Python 3.11+, Beautiful Soup 4 (beautifulsoup4) and Pillow with animated WebP support from the repository root. Read the [integration prompts](PROMPTS.md) for private Odycer extensions.

## Language

New visual reports open in English. Select Français to switch the interface and prompts. Links carry the preference across local pages. Keep the original text inside archived game captures. Use English for new scenario notes or add their English and French variants to gallery_en.json. Run the scripts from this directory as installed, including bilingual.py and its catalogue.

## Field notes · 28 December 2026

The [English and French chapter notes](west/chapters.json) cover ten chapters. The achievement atlas compares two versions. Friends shows the visitor on the left and the host on the right. Select a step to compare their screens or open **All steps** for chronological playback. Equipment follows the shield, badge and trade. The workshop and bag pairs compare two heroes. Select the third still to compare hero A before and after reconnecting. F1 and F10 show different clients. The realm permissions, search and crypt sequences show different roles or moments in play. Captures retain their original languages, including mixed labels in West Field.

The [builder](west/build.py) needs the private archives listed below. Keep the report and ZIP private. The source list pins every original by SHA-256. A fresh capture needs a separate review with updated observations. Never substitute a later run under these captions.

| Input | Archive root |
| --- | --- |
| `--session` | `r1798454151/session03/Saved/Screenshots/WindowsEditor` with nine West03 stills |
| `--evening` | `r1798459747` with the ue0 and ue1 capture trees |
| `--bag` | `r1798458882` with five buyer stills and one witness still |
| `--friends` | The run identified in the Friends chapter, with visitor and host capture trees |
| `--atlas` | Folder containing baseline.png, rendu and fr/Saved/Tests from the 27 December atlas checks |
| Repository | `docs/media/odycer` for the Dawn Crypt and realm add-ons |

Set the five archive paths in PowerShell. Use a fresh output name. The last two commands check the ZIP and open the local report in headless Edge with Playwright, using a simulated clipboard.

~~~powershell
$west = "docs/visual-review/west"
$out = "builds/visual/west-28"
python -B "$west/build.py" $out --session $session --evening $evening --atlas $atlas --friends $friends --bag $bag
python -B "$west/test_west.py" archive $out
python -B "$west/test_west.py" gallery $out --captures "$out-preview"
~~~

Extract the ZIP before opening index.html. Use the language switch or append `?lang=fr#friends` to open Friends in French. Each chapter provides a copyable prompt. The archive excludes logs, profiles, credentials and local filesystem paths. The test scripts check media integrity and navigation. They do not replay the gameplay scenarios.

### Friends capture protocol

The retained run launched the host after the visitor entered. Simultaneous loading had timed out on the host. **Panels** enlarges both windows for the selected step and **Replay** animates those same crops through all seven steps. The test compares each crop with the original pixels.

Use two disposable accounts in the same private West Field with separate empty user directories. Start English development clients with `-unattended -RenderOffscreen -BSOdycerWestField -BSOdycerWelcome`, a distinct `-UserDir` per role and `-ExecCmds="BSWestFriendsProbe visitor"` or `-ExecCmds="BSWestFriendsProbe host"`. Use the test fixture for admission. Keep session credentials out of arguments and reports.

After both clients log admission and probe readiness, create `friends-step-N` in each user directory in order. Wait for both step confirmations and, on odd steps, both PNGs before continuing. Step 0 opens O. Steps 2, 4, 6, 8, 10 and 12 send the friend request, accept it, request a visit, refuse it, ask again and accept the visit. Step 13 records arrival. Step 14 exits both clients. Check both exit codes and compare the authoritative positions and timers before refusal and after consent. Two views of an interaction can differ in camera position and polling time.

## Capture an automated scenario

Follow [the build guide](../BUILDING.md). Use a built Windows Unreal 5.9 Development Editor target, set BROKEN_SKY_ENGINE, and obtain permission to launch the game. On Odin reserve the output path and run each launch through the coordination client with --heavy. Use a new feature folder for each baseline.

~~~powershell
$tool = "docs/visual-review"
$runs = "builds/visual/ride"
python -B "$tool/pipeline.py" "$runs/base" --revision "$(git rev-parse --short HEAD)-base" --note "Before HUD work"
# Inspect all original PNGs, make the change, then rebuild the game.
python -B "$tool/pipeline.py" "$runs/v01" --base "$runs/base" --revision "$(git rev-parse --short HEAD)-v01" --note "Check mount icon at 9.1 seconds"
python -B "$tool/audit.py" "$runs/base" "$runs/v01" --smoke
~~~

Open `v01/report/index.html`. The report includes full PNGs, static pairs, optional lossless WebP animations, counts of pixels with any RGB difference, a copy of the prompts and both manifests. Record human observations separately. A difference count cannot identify a regression. The comparison never writes to the original archive. Existing output directories are refused. SHA-256 detects changes to evidence against its manifest. Keep the original manifest separately for protection against deliberate changes.

For each later milestone use the same base and a fresh sibling such as v02. Use accurate revision labels for dirty builds. The recorded DLL hash identifies the binary independently of the label. For another trusted timed solo script, pass the same `--test Tools/Tests/name.txt --map /Game/BrokenSky/Maps/L_Zone --width 1280 --height 720` on both launches and omit --smoke from audit. Only use the zone map if installed. Supported scripts have unique simple shot names, one final quit and no launcher directives. Use the dedicated runner for multiplayer, pre-existing saves or special launch flags.

The launcher mirrors the unattended game flags of run_game.ps1 and uses an isolated Unreal UserDir and a unique Test_Visual slot per run. It reads the actual process exit, the ordered BSTest shot lines and final quit, checks errors and decodes each PNG. A timeout (240 s), failed run or mismatched settings stops the workflow. Preserve the failed directory and inspect engine.log before deciding on a fresh run. The tool never retries a launch. Keep raw logs and private saves local.

Offline checks use generated fixtures. Browser tests require Playwright and Microsoft Edge, including the language tests. Run `python -B -m unittest discover -s docs/visual-review`. The historical example test skips when demo/ is absent. Neither those tests nor smoke validate the Odycer server.

## Manual review and other launchers

1. Read docs/BUILDING.md, CONTRIBUTING.md and game/Tools/Tests/README.md. Record the original commit, local edits, engine build, map, role, time, weather, camera, FOV, graphics preset, language, HUD and test slot. Identify the intended visible change. Keep the original baseline for the entire feature.
2. With permission to run the game, use a fresh disposable slot and the relevant scenario. Archive any existing shots and log first. The runner replaces its log and may reuse PNG names. Smoke covers movement only. For a specific screen, use a scenario with a timed `shot name` after the UI settles. Use the private launcher in docs/ODYCER_CLIENT.md for Odycer views. Smoke cannot validate the gateway.
3. Require a zero exit, self-quit, `script ran to its end: True`, zero errors and every expected fresh picture. Inspect all of them. For smoke expect walked, riding and jump. Copy the reported PNGs and log into a fresh private directory under builds/visual before editing. Repeat after each visible milestone with the same settings, naming directories base, v01, v02, etc. Capture both roles for shared behavior. Keep sessions, names and tokens out of published material.
4. Compare the same named shot against the base and optionally the last accepted milestone. Use actual commit or worktree identifiers and observations in place of example values.

~~~powershell
pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/smoke.txt -Width 1280 -Height 720
# After collecting both runs, assuming the archived riding shots have these names
python docs/visual-review/review.py builds/visual/base/smoke_02_riding.png builds/visual/v01/smoke_02_riding.png builds/visual/riding-v01 --revisions base-sha candidate-sha --scene "L_Dev / riding / 9.1s / player" --note "Record the visible change, regression risks and remaining checks here."
~~~

5. Open index.html locally. Check pair.png, both full views and the optional animated change.webp. record.json stores hashes of input files. Equal RGB images skip animation. Different sizes or existing report directories stop the command. Matching sizes do not prove matching cameras. Retake mismatches. Document missing evidence explicitly.
6. In the feature notes report purpose, revisions, reproduction, observed impact, remaining defects, tests and status of visual review. Link the private report, distinguish technical verification from player approval and deployment. For server-only work include protocol tests and explain why there is no visible delta.

## Client opportunities

Scope is the private Entry map at 7565d69. See docs/ODYCER_CLIENT.md, docs/ODYCER_QUEST.md, game/Source/BrokenSky/Net/BSOdycerMode.cpp and wiki/pages/quests.html. See PROMPTS.md for individual tasks.

| Player need | Existing signal | Proposed UI | Limit |
| --- | --- | --- | --- |
| Understand a refused interaction | /uo/quest result and phase, debug journal | Localized advice beside the objective | No automatic retry or reward |
| Locate nearby companions | Confirmed and Peers, debug list and capsules | Relative radar with stale state | Visible peers only, no party membership implied |
| See earnings after turning in | Journal counts, XP and silver strings | Personal receipt from confirmed snapshots | Changes may have other causes |
| Share an errand | Personal journal only in this contract | Group invitation and consent | Requires a new server contract before enabling |

The README road animation is a historical illustration. Frames 72 and 90 differ in framing and rider. They do not measure this branch. Run demo.py with the repository path from a fresh output folder to regenerate example/.

## Show the feature that changed

Lead with the changed feature. Keep smoke repeats in a separate technical report. For a window, preserve the original screen and capture the same open tab, role, scale, data and camera at each revision. Include a matching crop for small text. Compare the old and new layouts directly. Label closed/open, player/GM/admin and different tabs as interactions or permissions.

For Caldeira, capture the same entrance before placement and after each stone appears. Then show the meeting and score windows separately. Track the instance editor and boss editor independently with a reference per panel. Mark plans, browser prototypes and Unreal captures explicitly. If a window is still being designed, date the first available view and keep it as the reference for the next iteration. Include a copyable prompt for each feature.

## Caldeira workshop

From the repository root with Python, Pillow, Playwright and Microsoft Edge on Windows, run the following commands in sequence. Use a fresh directory for each run.

~~~powershell
python -B docs/visual-review/atelier.py builds/visual/caldera-01
python -B docs/visual-review/check_atelier.py builds/visual/caldera-01
~~~

Open index.html in that directory. The headless browser routes requests to an in-process Realm with a disposable SQLite database. It records the instance, moves the guardian six tiles east, changes capacity and duration, saves the new boss health, reloads it and restores V1 as V4. The verifier checks the expected configuration values, restoration digest, links and pixels. This scenario uses the current XL layout and English controls. Review the crops when those change. No Unreal client or live server participates.
