# Ultimate Odycer login for Broken Sky

This page covers identity integration for the Unreal realm. For a character
and world owned by the Zig server, follow the [world setup](../../docs/ODYCER_AUTHORITY.md)
and [development client guide](../../docs/ODYCER_CLIENT.md).

For other engines, migration stages and Linux hosting, see the
[migration guide](../../docs/ULTIMATE_ODYCER_MIGRATION.md) and
[Hostinger deployment prompt](../../README.md#hostinger-game-server-prompt).

This experimental branch adds an optional identity provider for existing Ultimate Odycer
accounts. The Unreal client sends its login to the Broken Sky accounts service, which
checks it with the Zig LoginServer over verified TLS. Only run this with an accounts
service you trust with your credentials. Use disposable accounts for development.

Unreal still simulates the realm. Broken Sky PostgreSQL owns sessions, heroes, tickets
and saves. The Zig GameServer does not host this world. No automatic account merging,
registration, reset or continuous synchronization of bans is provided. Logging out
ends the local session. The provider token is discarded after authentication.

## Local setup

1. Follow [the game build guide](../../docs/BUILDING.md) and [accounts setup](../README.md).
   Keep both server directories together. Use an existing TLS-enabled Ultimate Odycer
   LoginServer and an account created there. For older builds create the writable
   `logs` directory in the LoginServer working directory before starting it.
2. Set these environment variables for the Broken Sky accounts service before launch.
   Replace the example port with your LoginServer listening port. For a private CA
   use its PEM file. Omit the CA variable for system trust.

   ```powershell
   $env:BS_ODYCER_HOST = 'localhost'
   $env:BS_ODYCER_PORT = '9001'
   $env:BS_ODYCER_ISSUER = 'dev01'
   $env:BS_ODYCER_CA = 'C:\certs\dev-ca.pem'
   python server/accounts/run.py start
   ```

   Keep the alphanumeric issuer stable for one UO account database. **Change it before
   pointing at an unrelated or reset database** to prevent reuse of numeric account IDs.
   An unset host disables the provider. The endpoint is operator-controlled.
3. In `game/Config/DefaultGame.ini` under `[/Script/BrokenSky.BSNetSettings]` set
   `AccountsOrigin=http://127.0.0.1:7700` for local tests and `bOdycerLogin=True`.
   Use HTTPS with the player-only proxy for remote access. Never expose the private
   realm API. Start an Unreal realm as usual to enter the world. The title now asks
   for an Ultimate Odycer username. Restore `False` for email or clear the origin for solo.

The client uses `POST /login` with integer `ask`, `kind=odycer`, `username` and `password`.
The accounts service checks username length (3–32 ASCII bytes) and password length
(6–128 UTF-8 bytes), applies login budgets and verifies handshake 1/2 and login 10/11
with protocol version 1.0.0. Only the issuer and verified numeric identity are mapped
to the local account. No fallback to email on errors. Transport failures return
`odycer_unavailable`. Existing sessions follow Broken Sky's idle expiry.

Run `python -m unittest -v server.odycer.test_bridge` from the repository root.
For integration testing, use isolated databases. Sign in, create a hero, join a realm,
save and leave. Sign in again and check hero identity and progress. Also check that
an incorrect password and an untrusted certificate do not issue sessions.

## Optional live GameServer status

Set `BS_ODYCER_GAME_PORT` to the Zig GameServer TLS port in the accounts service
environment. When it runs on another host, set `BS_ODYCER_GAME_HOST` to the DNS name
on its certificate. Otherwise the login host is used. Both endpoints must be
trusted by the same CA configuration. An absent or zero game port disables the feature.

When enabled, authenticated `/realms` and `/heroes` responses include the following
fields at the top level, separately from each Unreal realm's player count.

| Field | Meaning |
| --- | --- |
| `odycer_sessions` | Number of active Zig GameServer sessions. Zero means empty. A value of -1 means unavailable. |
| `odycer_version` | Version reported by the GameServer. Omitted on failure. |

With Odycer login enabled, the realm and hero screens use the notice area for
the count when no other message takes priority. Refresh after ten seconds to
request a new sample. The service caches successes and failures for that interval.
The read-only TLS exchange uses message 248 and response 249. It sends no player
data, creates no game session and does not change realm admission or saves.
