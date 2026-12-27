# Caldeira workshop for development builds

The workshop is a local simulator for testing a dungeon layout and four encounters.
It has no write access to the game server, characters, or account database.
The workshop opens in English. Select Français or English in either window.
The browser remembers the choice per origin. Keep language.js, guide.js and guide.css alongside both HTML files.
The language switch does not save the draft, change permissions or update a game profile.

## Run locally

From server/caldera with Python 3.11 or newer, run one service.

* python caldera.py starts an isolated demonstration with temporary admin and GM codes.
* python uo_stone.py https://your-webadmin-origin uses an existing trusted WebAdmin deployment with a valid TLS certificate. Supply only the HTTPS origin. Enter credentials at the terminal prompts. The optional --gm-id argument takes an explicitly authorized moderator ID. Admin accounts have full local workshop access.

Open the loopback address printed at startup with `/#rank` and expand Administration. Both services default to http://127.0.0.1:8766/#rank. For managed launches pass the same `BS_CALDEIRA_ADDON` to the service and the development client. The supplied [manifest](../server/plugins/caldeira.json) selects port 8765. The workshop reads the enable flag and port only. Difficulty, timing and rights still come from the workshop. An explicitly disabled addon or invalid port stops startup. A host toggle alone cannot start a service on another computer.

If the configured port is occupied, the workshop exits before pairing. Only open F8 once the workshop has bound the intended port. For a private development session with port 8766 free, start both processes from shells with the following setting. This does not edit the registry.

```powershell
$env:BS_CALDEIRA_ADDON = '1:1:8766:normal:45:1'
```

In linked mode the terminal provides a single-use pairing code for three minutes. The browser never receives WebAdmin credentials. WebAdmin roles are checked before privileged calls and periodically while polling. A role change, verification failure or expiry removes access. Lock the panel when finished. Restart the linked service to pair again. Stop with Ctrl+C.

## Before & after

Select **Before & after** beside English and Français. The courtyard opens the score stone example. The boss editor opens the guardian example. Switch between the four examples, select **Play comparison** for an animated WebP or **Side by side** for stills. Expand **Next step for Ultimate Odycer** to read the integration prompt. **Copy prompt** selects the text for Ctrl+C when the browser denies clipboard access. Close with Escape or Close to return to the same draft. A running group's timer keeps ticking.

The F8 comparison uses archived Unreal captures. The other three examples illustrate the [four local revisions](visual-review/GUIDE.md#caldeira-workshop). They are independent of the current session. Viewing the examples never grants permissions, publishes profiles or restores a revision. The offline HTML supports the same guide.

### Optional local images

The guide works with captions and prompts alone. Keep reviewed examples in the ignored `server/caldera/guide-media/` directory. Only the twelve named PNG and WebP files are served. Every local visitor can see them. Exclude credentials, player data, logs and other private material. Use a fresh output directory and review the captures before installing them.

From the repository root, generate a gallery using the visual review guide. Check the guardian, the settings and the V1–V4 values against the captions before copying the nine workshop images.

```powershell
$gallery = 'builds/visual/caldera-01'
$dest = 'server/caldera/guide-media'
New-Item -ItemType Directory -Path $dest -ErrorAction Stop
foreach ($name in 'instance1-instance.png','instance2-instance.png','instance.webp',
                  'boss2-boss.png','boss3-boss.png','boss.webp',
                  'instance2-retour.png','instance4-retour.png','retour.webp') {
    Copy-Item -LiteralPath (Join-Path $gallery $name) -Destination $dest
}
```

For the optional Unreal pair, use `gatea.png` for the base view, `gateb.png` for the corresponding view with the F8 panel open and `gate.webp` for the animation. Keep the original manifests outside this directory. The server never mounts a report folder. Archived text in the images keeps its original language.

GM access covers encounter profiles. Admin access also covers map markers, group size, timer, ranking, display points and rollback. Changes apply to new runs and reset the in-memory scores. Restore creates a new revision. The two modes keep separate local SQLite histories. Keep these files private and out of Git.

The editor exports individual BossTemplate files. Abilities and reinforcements are simulated. No live template update occurs. Real game admission, character-bound permissions, score integrity and authoritative combat require the separate UO server. Never expose this loopback service as a shared realm.

## Checks

From server/caldera run python -B -m unittest discover, node test_editor.cjs, node test_patterns.cjs and node test_panel.cjs. Set UO_PARTS to the Ultimate Odycer dungeon-editor parts.json for the external catalogue check. The HTTP tests run on ephemeral loopback ports. WebAdmin responses are simulated. From the repository root run `python -B -m unittest discover -s docs/visual-review -p test_languages.py` with headless Edge and Playwright for the guide.
