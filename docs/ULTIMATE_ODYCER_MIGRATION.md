# Migrating a multiplayer game to Ultimate Odycer

Start with one playable path. A player signs in, selects a hero, joins a world,
moves, leaves and returns to the saved position. Record the current behavior before
moving any part of that path. This guide uses Broken Sky as the worked example.

The table describes the original Unreal realm with optional UO login. The
separate [Zig world pilot](ODYCER_AUTHORITY.md) uses UO characters and
directional input. See the [two-client instructions](ODYCER_CLIENT.md) and
[private Hostinger prompt](../README.md#hostinger-prompt-for-the-private-zig-world).

| Capability | Owner in the Unreal realm | What a deeper migration requires |
| --- | --- | --- |
| Account authentication | Ultimate Odycer LoginServer over TLS when enabled | Provision existing UO identities and plan account recovery |
| Local sessions, heroes, entry tickets and saves | Broken Sky accounts service and PostgreSQL | Migrate IDs and records with a tested reverse mapping |
| Realm admission, movement, replication and combat | Unreal dedicated server | Implement a compatible UO game client or gateway and port the rules |
| Active UO session count | Zig GameServer, read through the accounts service | Keep it separate from per-realm Unreal occupancy |

**For a playable deployment today, retain the Unreal realm.** Changing the address
of an Unreal net driver to the Zig port cannot translate the two protocols.
For hosting, jump to [Hostinger staging](#hostinger-staging) or copy the
[agent prompt](../README.md#hostinger-game-server-prompt).

## 1. Inventory the project

For each login, world and save operation, write down the caller, transport,
authoritative process, durable ID, storage location and behavior on retry.
Capture a baseline using two disposable players and a private database.
Keep account IDs, character IDs, runtime entity IDs and connection IDs separate.

For Broken Sky, follow these files in order.

1. [Client settings](../game/Source/BrokenSky/Net/BSNetSettings.h) and
   [title screen](../game/Source/BrokenSky/UI/BSAccountTitle.cpp) select the login provider.
2. [Account routes](../server/accounts/accounts/service.py) validate the caller.
   [Authentication](../server/accounts/accounts/auth.py) applies throttling and issues a local session.
3. [The Python bridge](../server/odycer/bridge.py) speaks UO's binary TLS protocol.
4. [The realm](../game/Source/BrokenSky/Net/BSNetRealm.cpp) handles admission, heartbeats,
   versioned saves and departures.

For another engine, locate the equivalents before replacing code. A project
without a backend needs a trusted service for identity mapping, ticket issuance
and persistence. Keep database access and service credentials off player devices.

## 2. Add login behind a switch

Use the [local setup](../server/odycer/README.md) to test the reference implementation.
For another project, keep its existing session API and implement the provider on
the server side. The example below is the Broken Sky HTTP contract.

```text
Client          -> HTTPS player API   POST /login {ask, kind: "odycer", username, password}
Accounts        -> UO LoginServer     TLS handshake messages 1/2, login 10/11
Accounts        -> PostgreSQL         map (issuer, verified player ID) to a local account
Accounts        -> Client             {ok, ask, session, account}
Client          -> Accounts           /realms, /heroes, /heroes/create, /enter
Client          -> Unreal realm       join the advertised address with the entry ticket
Unreal realm    -> Private accounts   /realm/ticket, /realm/save, /realm/leave
```

The accounts service handles the password in memory. Terminate HTTPS at a trusted
proxy, verify the upstream TLS chain and hostname, and exclude bodies and tokens
from logs. The bridge discards the UO login token. A Broken Sky session cannot
authenticate a future native GameServer client.

Use a unique, stable issuer per identity database. If a database is replaced
with unrelated identities, allocate a new issuer before admitting players.
For existing saves, require proof of ownership of both accounts before linking.
Keep an audited mapping and reject collisions. Never match by display name alone.

Test a successful login, repeated login, invalid password, expired session,
untrusted certificate and provider outage. Verify that no failure issues a
session and the previous login method still works for its own accounts.

## 3. Connect the GameServer in stages

### Read-only status implemented here

Enable the optional game port. The bridge requests status with message 248
and reads response 249. The application returns the count in `odycer_sessions`
and the reported version in `odycer_version`. Missing count means disabled,
zero means no active sessions, and -1 means unavailable. Refresh after ten
seconds. This request never admits a player to a Zig world.

### Moving gameplay to Zig in another release

1. **Choose an integration point.** Keep the engine's network layer and use a
   trusted server adapter for selected services, or implement a native client
   for UO's versioned world protocol. Record which process owns each rule.
2. **Implement game admission.** Use the target UO release's client contract
   for realm selection, verified TLS endpoints, game authentication, asset
   manifest and disconnect handling. Keep any token exchange short-lived.
   Validate the selected character belongs to the authenticated account.
3. **Port one area.** Export stable zone, spawn, character and item IDs.
   Record units, axes, origin, rotation convention and collision bounds.
   Unreal uses centimeters. Verify the target world's scale with a measured
   route. Test a spawn, a slope, a blocked path and a transition in both directions.
4. **Map data through the release's JSON catalog and loaders.** Start with a
   single item, quest and reward. Validate required fields, references, version
   and duplicate IDs before startup. Keep a versioned crosswalk, for example
   `source_item_id → target_template_id → schema_version`. This is a migration
   record. Generate actual templates against the installed release's schema.
5. **Compare movement in a private world.** Send timestamped inputs to the
   candidate server, compare its positions with the current authority and
   record drift, corrections and missed departures. Keep one authority for
   visible movement. Verify that both players see each other leave and rejoin.
6. **Move durable writes last.** Dry-run the conversion against a restored copy.
   Compare hero counts, inventories, XP, currencies and quest flags. Give each
   reward operation an idempotency key and test a retry after a disconnect.
   Drain writes, capture a final checkpoint and switch one test realm first.

To roll back after new writes, pause admissions, preserve the new records and
reconcile the changes since the checkpoint before reverting ownership. Restoring
an older database alone would discard player progress.

## Hostinger staging

Use a VPS or Game Panel instance with permission to run custom native services,
configure networking and maintain persistent storage. Inspect the actual OS,
panel, architecture and available capacity. Keep existing AMP instances and
reverse proxy configuration intact. A panel-only account may require help from
the VPS administrator. Size the host from measured load with the cooked map.

### Artifacts to have before deployment

- An approved Linux UO release with matching libraries, configuration, templates,
  database migrations and TLS certificates, or reachable private UO services.
  Record the release and checksums. A binary from a different release can reject
  newer region definitions during startup.
- A compatible Linux **BrokenSkyServer** package with cooked content and a client
  from the same revision. The [dedicated target](../game/Source/BrokenSkyServer.Target.cs)
  requires a source build of Unreal 5.9. The [Windows build guide](BUILDING.md)
  covers the client. A Windows client package cannot serve as the Linux realm.
  Verify that the selected map exists in the cooked package.
- The fork's `server/accounts`, `server/odycer` and `game/Content/BrokenSky/Data`
  trees with their relative paths intact. The [Linux adapter](../server/accounts/accounts/host_linux.py)
  targets Ubuntu 24.04 with PostgreSQL 18 tools under `/usr/lib/postgresql/18/bin`.
  Verify Python, venv, pip, Git, PostgreSQL 18 and its client tools on the target.
  Keep the accounts cluster separate from UO's database.

### Package a Linux realm on a build machine

Use a complete checkout with the matching game content. Follow the asset
instructions in [BUILDING.md](BUILDING.md). Use a Linux x86-64 build machine
with Python 3.11+, Bash, Git LFS, a source-built Unreal 5.9 editor, the Linux
toolchain and the project's required plugins. Keep build work off the live VPS.
From the repository root, preview the Shipping server command first.

```bash
export UE_SOURCE=/opt/UnrealEngine
export ARCHIVE=/srv/builds/sky-linux-001
python3 -B -m server.odycer.linux_server package --engine "$UE_SOURCE" --output "$ARCHIVE"
```

The [helper](../server/odycer/linux_server.py) prints a JSON report. Review
`errors` and `argv`. The preview never invokes Unreal or creates the archive.
It checks the source engine layout and version, server target, checkout,
LFS pointers and the size and SHA-256 of the separately distributed valley map.
Choose a new archive path outside both the checkout and engine.

After the checks pass, run the build explicitly on that machine.

```bash
python3 -B -m server.odycer.linux_server package --engine "$UE_SOURCE" --output "$ARCHIVE" --execute
```

The helper returns Unreal Automation Tool's exit code. Keep the build log.
Verify the launcher, binary, runtime libraries and cooked map in the archive,
then start it privately with a compatible client. Record the revision and
checksums before transfer. A successful preview alone does not establish that
the toolchain can compile or cook the game. The full Linux build is unverified.

### Network layout for a single host

| Listener | Reachability | Purpose |
| --- | --- | --- |
| 443/TCP | Approved testers | HTTPS reverse proxy for player requests |
| 127.0.0.1:7702 | Proxy only | Player API, with one trusted `X-Real-IP` |
| 127.0.0.1:7700 | Local services | Private accounts and realm operations |
| 127.0.0.1:7701 | Local services | Broken Sky PostgreSQL cluster |
| 7777/UDP example | Approved testers | Actual Unreal game listener, verify the chosen port |
| Configured UO TLS ports | Accounts service over private networking | Login and optional status |

Keep the Unreal realm and accounts service on the same host and network namespace
for this layout. The [realm HTTP client](../game/Source/BrokenSky/Net/BSNetCall.cpp)
uses loopback. Inside separate containers, 127.0.0.1 points to different machines
from the processes' perspective. The advertised game address must be reachable
from the player's network.

### Bring up the services

1. Create a private staging directory and an unprivileged service account. Back
   up existing data and configuration. Verify UO startup and TLS independently.
   Use the approved release's startup procedure and working directory.
2. Run the following example from the fork root as the accounts service user.
   Substitute real, certificate-matching names and ports. Use a new private
   home for a new instance. Configure the same environment in its service manager.

   ```bash
   export BS_ODYCER_HOST=login.internal.example.org
   export BS_ODYCER_PORT=9001
   export BS_ODYCER_ISSUER=staging01
   export BS_ODYCER_CA=/etc/broken-sky/uo-ca.pem
   export BS_ODYCER_GAME_HOST=game.internal.example.org
   export BS_ODYCER_GAME_PORT=9002
   export BS_HOME=/var/lib/broken-sky/accounts
   export REALM_LAUNCHER=/srv/broken-sky/LinuxServer/BrokenSkyServer.sh

   python3 -B -m server.odycer.linux_server host --launcher "$REALM_LAUNCHER"
   ```

   Substitute the actual package launcher. Resolve every reported error before
   continuing. The offline host check inspects local dependencies, file access,
   platform and provider settings. It does not open a connection, install
   software, verify DNS or inspect firewall rules. A zero exit code only covers
   these local checks. The JSON always reports `deployment_verified: false`.

   ```bash
   python3 -B -m unittest -v server.odycer.test_bridge server.odycer.test_linux_server
   python3 server/accounts/run.py setup
   python3 server/accounts/run.py start --home "$BS_HOME" --players-port 7702
   python3 server/accounts/run.py status --home "$BS_HOME"
   ```

   The UO ports above are examples. Omit the CA variable for system trust.
   Omit the game host and port to disable status. The launcher starts background
   processes. Configure the supervisor accordingly and verify recovery after reboot.
3. Configure a dedicated HTTPS virtual host. In its player location, the essential
   Nginx directives for a direct client connection are shown below. Preserve TLS,
   access restrictions and existing sites. Validate configuration before reload.

   ```nginx
   location / {
       proxy_pass http://127.0.0.1:7702;
       proxy_set_header X-Real-IP $remote_addr;
       proxy_set_header Host $host;
   }
   ```

   Overwrite incoming IP headers. If another proxy sits upstream, configure the
   trusted proxy addresses first. Keep the private port off the public route.
   Verify that the public interface rejects `/realm/hello`.
4. Start the cooked server using its package launcher. Set `REALM_LAUNCHER` to
   its absolute path and confirm the map package name. Give the realm read
   access only to its own caller file. Keep the home private. If separate users
   are used, provision a protected copy of that file and refresh it on key rotation.

   ```bash
   "$REALM_LAUNCHER" /Game/BrokenSky/Maps/L_Zone -port=7777 -log \
     -BSRealm=Staging -BSRealmFile="$BS_HOME/callers/realm-1.json" \
     -BSAccountsPort=7700 -BSRealmAddress=play.example.org:7777
   ```

   Without an advertised address the realm defaults to loopback. Confirm the
   listener, registration, heartbeat and externally reachable address.
5. In the **client** configuration, set the following values before packaging.
   Use a valid HTTPS origin without a path. Keep mail and test credentials out
   of the packaged client.

   ```ini
   [/Script/BrokenSky.BSNetSettings]
   AccountsOrigin=https://accounts.example.org
   bOdycerLogin=True
   ```

### Acceptance and recovery

From an allowed tester machine, send two requests without credentials to the
staging proxy. Replace the example origin. Inspect the JSON even on HTTP 200.

```bash
origin=https://accounts.example.org
curl -fsS -H 'Content-Type: application/json' --data '{"ask":1}' "$origin/realms"
curl -fsS -H 'Content-Type: application/json' --data '{"ask":2}' "$origin/realm/hello"
```

The first response should report `session_unknown`. The second should report
`bad_request` on the standard player interface, or be denied by the proxy.
If it reports `realm_refused`, check whether the proxy points to the private
port. Remove public access until the routing is fixed.

| Symptom | First check |
| --- | --- |
| Login unavailable | Verify LoginServer hostname, CA, port and issuer configuration in the service environment |
| All player calls rejected | Check the proxy targets 7702 and sends exactly one valid `X-Real-IP` |
| Realm missing or offline | Check the realm caller file, private port, hello and heartbeat |
| Login succeeds but travel times out | Check advertised address, UDP routing, cooked map and client/server build compatibility |
| UO count stays at zero | Join with an actual UO game client and allow the cache to expire. Unreal players have separate sessions |

Before opening access, test two independent clients, simultaneous movement,
departure, reconnect and saved progress after a controlled restart. Verify a
backup using a new filename in a private directory owned by the service user.

```bash
python3 server/accounts/run.py backup --home "$BS_HOME" --to "$BACKUP_FILE"
python3 server/accounts/run.py check "$BACKUP_FILE" --home "$BS_HOME"
```

Rehearse a restore into a separate home on unused ports. Restore generates
new realm keys. Refresh any protected caller file copies before bringing realms
back online. Back up UO separately. Keep the
previous release, service definitions and configuration available for rollback.
The [accounts launcher](../server/accounts/run.py) documents backup and restore.

**Evidence for this fork.** Local tests covered TLS login, two authenticated Zig
sessions, status after shutdown and a PostgreSQL save round trip with simulated
Unreal realm calls. The modified Unreal source files compiled on Windows.
Linux packaging, a live Hostinger realm and a two-client Unreal playtest remain
unverified.
