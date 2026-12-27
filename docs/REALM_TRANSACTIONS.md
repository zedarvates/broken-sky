# Realm trades, guilds and group replies

## Authority and compatibility

Use the editor build and the accounts service from the same revision. The accounts service creates schema version 5 when it starts. Run the persistence tests in a disposable local home.

A dedicated server with a realm caller file owns the two inventory snapshots. The player supplies an offer, never a saved inventory. The server checks the two net silver balances in 64 bits, constructs both slot arrays and takes two complete records before publishing inventory notifications. A conflicting save rejects the trade. While the pair is being written, ordinary saves and final writes wait. Only the matching success response with both advanced versions produces a completion notice. A permanent conflict forces both players to reload their durable records.

`POST /realm/trade` carries the realm credentials, an operation ID and two records with the same fields as a save. The service locks heroes in ID order, writes both and stores the reply in the same PostgreSQL transaction. Retrying the identical request with a fresh ask returns the stored versions in request order. Changing the payload under the same ID is refused. Replacing a realm instance retires its receipts.

Guild creation, admission, departure, expulsion and rank changes use the same receipt mechanism. The realm reads `/realm/guild/info` when a hero loads. It maps the authoritative roster to controllers by hero ID and refreshes the nameplates and member list. Invitations expire after 30 seconds and belong to the current world only. An invitation ID binds an answer or expiry notice to the displayed invitation. A dedicated server without a realm caller file keeps its guilds and trades in memory.

The Odycer route consumes pushed party snapshots up to the heartbeat reply following the requested snapshot. It accepts a poll at the same revision. In the Odycer client, **F** requests nearby loot and **G** opens the faction panel. A party probe requires a nonempty faction ID, name and integral signed standing before capturing the panel.

## Reproduction

Run the following from the repository root with the accounts virtual environment available and free test ports.

```powershell
$env:PYTHONPATH = (Resolve-Path server/accounts).Path
& server/accounts/local/venv/Scripts/python.exe -B -m unittest -v tests.test_guilds tests.test_party_route
pwsh -File game/Tools/Online/run_online.ps1 -Test online_p2p_trade -Headless -NoCrowd
pwsh -File game/Tools/Online/run_online.ps1 -Test online_guild -Headless -NoCrowd
```

The Python tests exercise a real accounts service and disposable PostgreSQL database for trades and guilds, and a framed stream for party replies. The two-client scenarios use a standalone dedicated server. Check both players' balances after a normal trade and a refused overflow, then check both ranks, succession and absence of the invitation after expiration.

### Restart with the real game

Run the accounts service with test logins in a new private home. Keep the same home and caller files between the two runs. Use loopback and free ports. Never supply the file contents on the command line.

1. Launch the editor project on `/Game/BrokenSky/Maps/L_Zone` with `-server -nullrhi -unattended -BSNetTests -multiprocess -multihome=127.0.0.1 -port=<game-port> -BSAccountsPort=<accounts-port> -BSRealmFile=<home>/callers/realm-1.json -BSRealmStopFile=<unique-stop-path>`. Disable AI players as in the two-client runner.
2. Launch two clients on `/Engine/Maps/Entry` with `-game -unattended -nullrhi -multiprocess -BSNetTests -BSAccountFile=<home>/callers/test-login.json -BSAccountsPort=<accounts-port> -BSAccountRealm=1 -BSAccountPlan=join,stay:180,quit`. For A use `-BSAccountName=reviewa -BSAccountHero=Saelis,light_elf,m,cl_mage`. For B use `-BSAccountName=reviewb -BSAccountHero=Vaenor,orc,m,cl_knight`. Set `-BSTest=<absolute path>` to the corresponding `game/Tools/Tests/realm_social_start_a.txt` or `realm_social_start_b.txt`.
3. After both clients quit, write `stop` to the designated stop file and require the server to report that every hero was written. Verify 25 silver and one biscuit for the leader, 10 and two biscuits for the officer.
4. Restart the server with a fresh stop path. Reconnect both clients using the `realm_social_return` scripts. Require the same holdings and ranks, then leadership transfer to Vaenor after Saelis leaves.

For the separate overlapping invitation test, start a standalone dedicated server with three clients using the same options as the headless online runner. Give Saelis, Vaenor and Linneth the `online_trade_overlap_a`, `_b` and `_c` scripts. Require `invite_pending` on C and an active session on A and B at 60 seconds.

## Further integration

The Zig world does not participate in the Unreal realm transaction. These changes do not use Zig guild storage, offline invitation delivery or a cross-server trade coordinator. A live Zig test should verify the ordering of the heartbeat against the snapshot response before relying on it across server revisions.

Copyable integration prompt

```text
Read AGENTS.md, docs/ODYCER_FULL_AUTHORITY.md and docs/visual-review/GUIDE.md. Use a disposable realm and two isolated Unreal clients. Trade, interrupt the accounts link before and after commit, reconnect and check item and currency conservation. Found a guild, promote the other member and restart the dedicated server before the leader leaves. Verify the roster, permissions, online flags, expiry and succession on both clients. Separately run a private Odycer pair and record the leave, snapshot and heartbeat order. Verify F and G near and away from loot, then check that a refused faction request fails the probe. Preserve matching screenshots and logs without credentials. Document any capability still unused and do not deploy.
```
