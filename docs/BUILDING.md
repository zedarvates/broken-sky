# Build and play on Windows

1. **Install the tools.** Use 64-bit Windows, Unreal Engine 5.9, Visual Studio 2022 with Game development with C++ and a Windows SDK, Git with Git LFS, PowerShell 7 and Python 3.11. Install the engine’s editor plugins listed in [BrokenSky.uproject](../game/BrokenSky.uproject). Run the following commands in PowerShell.

2. **Clone the repository.** Copy the HTTPS clone URL from this repository’s Code menu. Use a short folder name. The clone has all the text and the wiki, and small pointers in place of the large files. Don't use the source ZIP, because the scripts need Git.

   ```powershell
   git lfs install
   $repo = Read-Host 'Paste the clone URL'
   git clone $repo broken-sky
   Set-Location broken-sky
   ```

3. **Download the art, the sound and the maps.** One script fetches about 4.3 GB from a separate file server, checks every file and puts it in place. If it stops, run it again and it carries on. Keep about 15 GB free.

   ```powershell
   python game/Tools/get_assets.py
   ```

   It also brings the big valley map, `game/Content/BrokenSky/Maps/L_Zone.umap`, which Git ignores because of its size.

4. **Build the editor target.** Set the engine directory to the folder that contains `Engine`. Keep this shell open for the remaining steps. The preflight checks the local engine, level header and large files. If you only have the test level, run `python game/Tools/setup.py --dev`, build the editor target and skip ahead to the smoke test. The first build and shader compilation take time.

   ```powershell
   $env:BROKEN_SKY_ENGINE = Read-Host 'Full path to your UE_5.9 folder'
   python game/Tools/setup.py
   pwsh -File game/Tools/build.ps1
   ```

5. **Play.** Open `game/BrokenSky.uproject`. The editor starts on the small development map. Open `Content/BrokenSky/Maps/L_Zone` in the Content Browser and press Play. For the standalone game with uncooked content, run this from the same shell.

   ```powershell
   & "$env:BROKEN_SKY_ENGINE/Engine/Binaries/Win64/UnrealEditor.exe" (Resolve-Path game/BrokenSky.uproject).Path -game
   ```

![The rider on the chosen mount](../wiki/media/f6067814ecb21716.webp)

For the first launch, see the [illustrated menu guide](MENU_INVENTORY.md#find-a-screen). The login form depends on whether an accounts service is configured. Choose **Settings → General → Language** to [change language](../wiki/pages/ui.html#language) before playing.

Start at Valley Gate. Press **F** to talk to Hegga and **Y** to accept the first quest. See [controls](../wiki/pages/controls.html), [quests](../wiki/pages/quests.html) and [riding and gliding](../wiki/pages/mounts.html).

## Test and package

Close the editor, then run a short walking, riding and jumping test. Check the exit code, the final `script ran to its end: True` and all three pictures under `game/Saved/Tests/`. See the [scenario guide](../game/Tools/Tests/README.md) for more tests and [local multiplayer](../server/README.md) for the accounts service.

```powershell
pwsh -File game/Tools/run_game.ps1 -Test Tools/Tests/smoke.txt
```

To cook and package the full zone for Win64, choose a new output directory outside the repository. This example makes a Development build with the test tools. Add `-Public` and choose a separate new folder for the `BrokenSkyPublic` Shipping target, which disables the test scripts and development panel.

```powershell
pwsh -File game/Tools/package.ps1 -Output ../BrokenSky-Development
```

The launcher is under the output folder’s `Windows` directory.
