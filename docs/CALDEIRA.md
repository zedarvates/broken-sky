# Caldeira workshop for development builds

The workshop is a local simulator for testing a dungeon layout and four encounters.
It has no write access to the game server, characters, or account database.
The workshop opens in English. Select Français or English in either window.
The browser remembers the choice locally. Serve language.js alongside both HTML files.
The language switch does not save the draft, change permissions or update a game profile.

## Run locally

From server/caldera with Python 3.11 or newer, run one service.

* python caldera.py starts an isolated demonstration with temporary admin and GM codes.
* python uo_stone.py https://your-webadmin-origin uses an existing trusted WebAdmin deployment with a valid TLS certificate. Supply only the HTTPS origin. Enter credentials at the terminal prompts. The optional --gm-id argument takes an explicitly authorized moderator ID. Admin accounts have full local workshop access.

Open http://127.0.0.1:8766/#rank and expand Administration. In linked mode the terminal provides a single-use pairing code for three minutes. The browser never receives WebAdmin credentials. WebAdmin roles are checked before privileged calls and periodically while polling. A role change, verification failure or expiry removes access. Lock the panel when finished. Restart the linked service to pair again. Stop with Ctrl+C.

GM access covers encounter profiles. Admin access also covers map markers, group size, timer, ranking, display points and rollback. Changes apply to new runs and reset the in-memory scores. Restore creates a new revision. The two modes keep separate local SQLite histories. Keep these files private and out of Git.

The editor exports individual BossTemplate files. Abilities and reinforcements are simulated. No live template update occurs. Real game admission, character-bound permissions, score integrity and authoritative combat require the separate UO server. Never expose this loopback service as a shared realm.

## Checks

From server/caldera run python -B -m unittest discover, node test_editor.cjs and node test_panel.cjs. Set UO_PARTS to the Ultimate Odycer dungeon-editor parts.json for the external catalogue check. The HTTP tests run on ephemeral loopback ports. WebAdmin responses are simulated.
