# Broken Sky West Field integration fixture

Use this folder on test machines with the native Zig LoginServer and GameServer.
The scripts are offline preparation and load-test tools. The Unreal client has no Python dependency.

## Stage a new runtime

From the checkout, run these commands against a **trusted, isolated test fixture** containing the West Field export, its matching UO templates and the asset registry.

```powershell
python -B -m unittest discover -s server/zig_test -v
python -B server/zig_test/stage.py $fixture $newRuntime --factions "$zigRoot/templates/guilds/broken_sky_factions.json"
```

The destination must be new and outside the input. Use the server build
that selects the verified Broken Sky zone instead of loading the procedural
planet descriptor. Start the processes in the staged runtime directory.
Set both server.redis_host and server.chat_host to the empty string in the isolated server configuration
and remove any inherited Redis endpoint. The test uses neither Redis nor the external chat service. The default profile still checks the chat endpoint. Supply the returned absolute
`tiles` directory as `UO_MAP_TILES_DIR` to GameServer. Use the resulting
`manifest` for the TLS clients. Run with `UO_GAME_TEMPLATE=broken_sky_west`,
`UO_BROKEN_SKY=1` and `UO_BROKEN_SKY_ZONE_SHA256` set to the returned `zone`.
The [authority guide](../../docs/ODYCER_AUTHORITY.md) describes the rest of the world setup.

- Single private PostgreSQL instance. The optional multi-database proxy has no clusters.
- The weather at startup is clear for the legacy Sosaria temperate preset.
- The shared Marais bootstrap is preserved. Three unsupported generic quests are excluded. Sets and wings remain in the collection catalogs.
  A conflicting duplicate fails staging. The original source documents are untouched.
- The legacy map loader gets 100 m chunks from the UE floor samples.
  The two zero-count legacy spawn tables are intentional. The Broken Sky adapter
  owns its actors and this scenario imports no generic harvest nodes.
  The original UE collision grid and its SHA-256 are preserved.
- Client asset hashes are retained. The template hashes and aggregate handshake
  are regenerated for the staged tree using the server registry ordering.

## Exercise the private server

From a trusted test runner, place `server`, `server/accounts` and this directory on
the Python import path. Call `clients.run(config)` with a dictionary. The same
dictionary can be supplied on stdin as JSON. Provide `login` and `game` as
loopback port numbers, `ca` as the public PEM certificate of the test CA,
`manifest` as the staged hexadecimal hash and `seconds` as the plateau duration.
Supply `users` as 1 to 20 triples of temporary username, password and unique
character name, held in memory. Do not write passwords into the report or the repository.
The test creates characters. Only use fresh disposable accounts and databases.

For remote checks, run the driver on the authorized host through a private SSH
session with loopback-only reverse forwards to the isolated listeners.
The test certificate must cover 127.0.0.1. TLS and SSH host verification remain enabled.
Allow one ramp step every 1.15 seconds. Each client enters West Field and submits
up to four movement inputs per second. The report measures end-to-end acknowledgements
during the common plateau, changes in authoritative position and rosters matching
the whole test population. A blocked move still has a protocol acknowledgement.
The result excludes renderer cost, HTTP gateway overhead and public ingress.

For a 3,600-second plateau, keep the same TLS game streams open during admission
and play. The endurance driver renews each active session with opcodes 15 and
16 after 40 minutes, before the one-hour login credential expires. The proof
is held only in memory. Renewal failure fails the test. Check each client's
`renewals` count, actor, complete roster and explicit logout in the result.
The supported plateau range is 5 to 3,600 seconds. When the services run
on the private VPS, use local SSH forwards from the driver to their loopback
ports, with the certificate of that exact instance.
