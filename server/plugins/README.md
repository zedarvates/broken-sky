# Instance plugins and the quest tracker

For [proposal #1](https://github.com/witnesstodark/broken-sky/issues/1). The manager needs Python 3.11+ and its standard library. The tracker needs a matching Unreal build on host and clients. The registry is independent of the accounts service and game saves.

## Access and deployment

The game owner or a delegated administrator runs this tool on the host. Use a dedicated registry per instance in a private directory outside the web root, repository and client distribution. Restrict write access to the directory, registry, SQLite side files and launch configuration to those OS accounts. The host chooses the registry path. Never accept a path or command from a player. There is no network listener, in-game admin command or built-in account authentication. A copy of the tool on another machine only manages files accessible to that user.

## Preview a profile without applying it

From the repository root, try the [reviewed catalogue](catalog.json) and [example profile](profile.json).

```powershell
python -I -B server/plugins/preview.py server/plugins/catalog.json server/plugins/profile.json
```

By default this compares against an empty Unreal instance. Append `--db "path/to/instance.sqlite"` to read an existing registry. The result describes **saved startup settings**. It cannot tell which version is running. An empty profile proposes disabling all enabled packages. No files are installed, removed or activated. A blocked plan writes JSON to stderr and exits 1. Use `--expected` with the returned revision to reject a changed registry or catalogue on the next preview.

The owner controls the catalogue and its directory. Each release pins a local filename, a SHA-256 digest of UTF-8 bytes with CRLF normalized to LF, and exact versions for required and optional dependencies. A digest alone does not establish trust. Check the source and authorship before approving a release. The profile explicitly lists every desired package. Missing required releases, cycles, changed content and competing writers block the plan. Unavailable optional integrations produce warnings. The current game only implements the quest tracker, so two active layouts cannot be combined. Dependency ordering is tested separately with synthetic entries.

This is an offline planning tool. No in-game endpoint accepts a catalogue, a registry path or an authority choice. The `--authority uo` case deliberately refuses a plan until an authoritative adapter exists. A future in-game admin window must derive authority and permissions from the server session, revalidate the plan and use the exact reviewed content at commit. Manual commands in the desktop tool and CLI do not enforce this catalogue.

## Desktop panel

Run `python -I -B server/plugins/panel.py` from the repository root with Python 3.11+ and Tkinter. On Windows, double-clicking `panel.py` also works if Python is associated with that file type. To open a specific existing registry, append `--db "path/to/instance.sqlite"`.

1. Choose **New registry** in a private folder for a new instance, or **Open registry** to manage the same file as the CLI. Check the displayed path before changing anything.
2. Select **Install JSON**, review the package and confirm. Use `server/plugins/compact.json` for a first trial. The plugin starts disabled.
3. Select a row to enable or disable it. Only one layout can be enabled. **Next start** shows the saved selection, not the current state of a running server.
4. **Update from JSON** requires the same ID and a higher version. **Restore** consumes the single backup. **Uninstall** removes both versions after confirmation. **Refresh** reloads changes made by another operator.
5. Use the host startup procedure below with the same registry. The panel never starts or restarts a server.

The window uses local OS permissions. It does not expose a web endpoint. The tests use temporary registries and withdrawn Tk windows. Run `python -I -B -m unittest discover -s server/plugins -p "test_*.py" -v` in a graphical session with Tkinter.

## Try it in PowerShell

From the repository root, create a fresh disposable instance for the current operator.

```powershell
$demo = New-Item -ItemType Directory -Path (Join-Path $env:TEMP (New-Guid))
$manager = @('-I','-B','server/plugins/manage.py','--db',"$demo/instance.sqlite")
python @manager install server/plugins/compact.json
python @manager list
python @manager enable compact-tracker
python @manager config
python @manager environment

$next = Get-Content server/plugins/compact.json -Raw | ConvertFrom-Json
$next.version = '1.1.0'
$next.settings.gap = 1
$next | ConvertTo-Json | Set-Content "$demo/next.json" -Encoding utf8NoBOM
python @manager update "$demo/next.json"
python @manager rollback compact-tracker
python @manager disable compact-tracker
python @manager uninstall compact-tracker
python @manager list
```

A successful command prints JSON and exits 0. Check the exit code before consuming output. On error, keep the last known good configuration. An empty active map means the default game layout. After enabling the example, `config` prints the following instance snapshot.

```json
{"active":{"quest-tracker":{"id":"compact-tracker","settings":{"gap":2,"max_quests":3},"version":"1.0.0"}},"api":"1.0.0"}
```

## Contributor contract

Start from [compact.json](compact.json). Submit one reviewed UTF-8 JSON object up to 16 KiB. No executable files, URLs to fetch, extra fields or duplicate keys. The author field is attribution, not proof of identity. Operators must verify the source.

- Keep a stable ID of 1–64 lowercase letters, digits or hyphens starting with a letter. Supply a printable author name up to 100 characters.
- Use numeric major.minor.patch versions with up to nine digits per component and no leading zeros. The API range has exactly the form `>=1.0.0 <2.0.0` with an inclusive minimum and exclusive maximum. This pilot implements API 1.0.0.
- The only slot is `quest-tracker`. Set `max_quests` to 1–5 whole quests and `gap` to 0–12 logical UI units between blocks. Both are integers.
- Installation stores a disabled copy. Enable one package per slot. Disable the current one before switching. Update uses the package ID, requires a higher version and preserves activation. Rollback consumes the single previous version. Uninstall deletes both stored versions and leaves the submitted JSON file alone.

## Start a configured instance

After enabling the package, run the following in a dedicated PowerShell process for the instance. Use the same private database as above. Refresh the environment on **every** start, including after uninstall. Stop startup on manager failure.

```powershell
$snapshot = python @manager environment
if ($LASTEXITCODE -ne 0) { throw 'Plugin registry unavailable' }
$env:BS_TRACKER_LAYOUT = ($snapshot | ConvertFrom-Json -ErrorAction Stop).BS_TRACKER_LAYOUT
# This loopback test checks visible bodies and needs two rendered clients.
pwsh -File game/Tools/Online/run_online.ps1 -Test online_basic -Name plugins_trial
```

In production, pass that environment only to the server process. The host reads `BS_TRACKER_LAYOUT` when it creates the game state. Format `1:3:2` means protocol 1, three whole quests and a gap of two logical units. An empty or invalid value selects the original layout. A standalone game is its own host. Network clients receive a single replicated byte. They never need the registry, package or Python. Changes take effect on the next host start. No player role or client request can change the server setting. A modified client can still change its own rendering.

## Verification

Run `python -I -B -m unittest discover -s server/plugins -p test_manage.py -v` from the repository root. Tests use temporary databases.

Use `Tools/Tests/plugins_tracker.txt` on L_Zone at 1920 × 1080 with a fresh test save per run. Expect three notices by default. With max_quests 2 and gap 2, expect two notices and one folded quest. Disable the package, refresh the environment and repeat. Check the client logs for `Tracker plugin client: max_quests=2 gap=2` in the enabled two-client test. Repeat with `-Lag 200 -Loss 5`.

For a direct two-client check, use a fresh instance, install a copy of compact.json with max_quests set to 2, enable it and refresh the environment. Both heroes take three personal notices. Each client checks that two whole quests are drawn and one is folded. Archive the two PNGs under game/Saved/Tests before repeating, as the runner reuses their names.

```powershell
if ($env:BS_TRACKER_LAYOUT -ne '1:2:2') { throw 'Expected the two-quest test layout' }
pwsh -File game/Tools/Online/run_online.ps1 -Test online_plugin_tracker -Width 1280 -Height 720 -Name tracker_clean
# Archive plugin_tracker_a.png and plugin_tracker_b.png before the next run.
pwsh -File game/Tools/Online/run_online.ps1 -Test online_plugin_tracker -Width 1280 -Height 720 -Name tracker_lag -Lag 200 -Loss 5
```

The pilot does not use account roles, live reconfiguration or a package download service. It changes no quest rules, rewards or saves.

### Follow-up integration prompt

> In Broken Sky, test the host-selected quest tracker on a late join and reconnect. Start with server/plugins/README.md and ABSGameState. Give the client a conflicting local environment, check the replicated limits and verify the quest links and folded count with a long translation. Keep existing saves isolated. Compare matching screenshots and logs. Do not publish.
