# F1 add-ons and GitHub updates

## Read changes before installing

After **Check updates**, click **Update** to preview the target version. The dialog shows the source, current and proposed versions, changes and benefits. In **Update all**, use **Next** and **Prev** to read each entry. **Confirm all** installs the whole batch, including entries on other pages. **Cancel** discards the plan. Reading a note never writes settings.

The public repository generates bilingual release notes from [notes.json](https://github.com/zedarvates/broken-sky-addons/blob/main/notes.json). F1 reads the notes from the selected version in the same catalogue response. French uses English as a fallback. Older catalogues without notes still work and display a missing-information message. The standalone client saves only the selected configuration and digest, not the notes.

Open **F1 → Addons** in the standalone development game. The small number beside the name identifies the selected configuration package. It does not identify a native plugin build or the running version on a remote server. Use the gear to edit a draft. The small steps change a setting by one and the larger steps change it by ten. Save writes the draft. Cancel, Escape or closing the panel discards it. Escape closes the panel. The switch chooses the state for the next launch.

The five bundled 1.0.0 configurations in `server/plugins/catalog.json` remain available offline. Opening F1 and loading an installed package require no connection. **Check updates** downloads the public [GitHub catalogue](https://github.com/zedarvates/broken-sky-addons) over HTTPS. The request sends no save data or credentials. The feed includes JSON configuration packages, with a 256 KiB total limit, a 15 second timeout and a maximum of 64 versions per add-on. F1 checks IDs, slots, versions, API compatibility, SHA-256 and setting ranges before offering the updates. An unavailable or invalid feed leaves local settings intact.

GitHub access controls and HTTPS are the trust boundary. Digests detect inconsistent content. Maintain previous releases in the repository, publish new versions through reviewed pull requests and run its catalogue checks before merging. Changes to main become available after GitHub refreshes its cache. This screen never installs native code.

Select **Update** for one eligible package or **Update all** to review a batch. Confirm rechecks the saved profile, local catalogue and selected package contents. It saves the selected configuration and one rollback in the same profile write. Existing activation and explicit setting overrides survive an update. Restore selects the previous release when it is still available. Locked rows belong to an environment override. An unavailable row cannot be edited.

Local choices live in `Saved/Config/bs_addons.json` next to the legacy switches. Caldeira, P2P Trade and Compact Tracker use their existing process settings at the next standalone launch. The Caldeira Unreal plugin consumes the port and enable flag. Dungeon service rules, UO respawn and LLM bot settings still require separate host configuration. These presets do not change running services. No keys are editable. The separate desktop registry, realm administration protocol and F10 inspection permissions are unchanged. Public builds have no local F1.

## Test in isolation

Use the visual review pipeline on L_Dev with a new UserDir for each scenario. Never run these write tests with a real save or operator profile.

- Unattended scenarios default to local checks. Add `-BSAddonGitHubLive` to check the main feed. For `admin_github.txt` use `-BSAddonGitHubTest -unattended -Multiprocess` and an isolated profile. This uses the separate GitHub fixture `tests/demo.json`. Check the two-version confirmation, restart offline with that profile, verify 7 m and 90 s for trade, then restore both packages to 1.0.0.

- `admin_addons_base.txt` opens the list for matching before and after pictures.
- `admin_addons.txt` uses the shipped catalogue. Check the saved profile for a trade distance of 7 m, a 70 s timeout, a four-quest tracker, a 70 s respawn preset and a 75 percent confidence threshold. The cancelled dungeon draft must leave no override. Copy only this configuration to a fresh test UserDir and check trade and tracker startup logs.
- `admin_updates.txt` requires a disposable project catalogue. Add a 1.1.0 Caldeira release and 1.0.2 and 1.0.10 trade releases with 8 m and 90 s defaults. Include a 1.0.1 bot entry with a deliberately incorrect digest. Check numeric order, rejection of the invalid package, individual update and restore, cancellation, and a batch preserving the explicit 7 m override and picking up the new 90 s default.
- Run `smoke.txt` and `admin_navigation.txt` to check the surrounding interface.

### Compare the tracker across three launches

Use the development client on `/Game/BrokenSky/Maps/L_Zone` at 1920 × 1080 with the English UI. Start with a new, empty test UserDir. Keep this same UserDir and `-BSSaveSlot=Test_TrackerRelaunch` for the whole sequence. Run the scripts from `game/Tools/Tests` in order, waiting for each process to exit. If launching Unreal directly, pass the extra flags in the script headers on the command line.

1. `addons_tracker_relaunch_1.txt` takes three notices, saves the hero and uses F1 to set the limit to two and enable Compact Tracker.
2. `addons_tracker_relaunch_2.txt` requires `-BSContinue`. Check the two visible entries and the overflow indicator. Open the journal image and compare all three names with the first run. The script restores the default limit and disables the add-on.
3. `addons_tracker_relaunch_3.txt` also requires `-BSContinue`. Check the three visible entries and compare the `BSUIState: quests:` log line across all three runs.

On the second and third launches, verify that the save was continued before the first automatic write. Starting a new game and then issuing `BSSaveLoad` can overwrite the test slot on entering the starting area. Taking new notices also changes the sample.
