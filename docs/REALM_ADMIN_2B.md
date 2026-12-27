# Realm administration — wave 2B

Open **F1 → Dashboard → Server controls** on a dedicated Unreal realm. Only existing realm grants apply. These controls are unavailable on standalone and Zig servers.

- **Write** focuses the announcement field. Type up to 120 characters, press Enter to finish editing and choose **Send to all**. The notice goes to connected heroes in this realm. Chat keeps a copy. The audit records the action without its body.
- **Save players** requests one persisted record per loaded, connected hero, including unchanged heroes. The journal entry means the request was accepted. Check **Heroes saved** for actual acknowledgements and failures. This does not back up the map, transient creatures or account database.
- **Maintenance** blocks admission of new players after ticket validation. Existing clients stay connected. Staff with an explicit realm hero grant can enter. **Reopen realm** lifts the restriction. Restart resets maintenance.
- Select 30 seconds, 5 minutes or 15 minutes. Confirm within 15 seconds or go back. **Cancel restart** is available until shutdown starts. The server disconnects players and drains final writes. Reconnect manually after launch. The journal is per process. Keep the two server logs for the complete history.

## Local supervisor

Use a fresh private directory and an existing local realm caller file. Set BROKEN_SKY_ENGINE and the server's BS_REALM_ADMINS grants in the launching shell only. Run from the repository root with the account service already listening.

~~~powershell
pwsh -File game/Tools/run_realm_supervised.ps1 -RealmFile server/accounts/local/home/callers/realm-1.json -RunDir "$env:LOCALAPPDATA/Realm-$(Get-Date -Format yyyyMMdd-HHmmss)"
~~~

The launcher binds loopback. Write stop into stop.txt in the run directory to drain and stop permanently. Each generation must exit successfully, log a complete drain and emit its unique restart marker. A crash, incomplete drain or external stop never authorizes a replacement. Without the launcher, the panel shows scheduling as unavailable.

## Test contract

Use disposable test logins only. Start server/accounts/run.py start --test-logins with free ports 7700, 7701 and 7777. Use the launcher with -TestMode and server-only grant 1:1. Wait for realm 1. Launch two Unreal clients in Entry with -game -windowed -ResX=960 -ResY=540 -BSNetTests -multiprocess -multiprocesssaveconfig -unattended, the test-login caller, realm 1 and account plan join,stay:390,quit. Supply the respective game/Tools/Tests/realm_wave2b_*.txt with -BSTest.

1. Run admin (reviewa, Saelis) and player (reviewb, Vaenor) together. Require three denied player actions, no player panel, one 20-character announcement delivered to both, two confirmed records, zero save failures and matching screenshots.
2. Keep the admin online. When player exits, retry reviewb with join,quit and no scenario. Require a maintenance refusal. Check the first schedule is cancelled and access reopens. Rejoin reviewb with join,stay:265,quit and no scenario before the second countdown.
3. Require the second schedule, notices, final write and exactly one new process. Rejoin both accounts with the return scenario, giving the second client's shot a distinct filename. Compare hero positions within 100 cm to the recorded server positions. Check the loaded record versions against the acknowledged saves.
4. Verify the journal and all shots, inspect errors, drain the second generation with stop.txt and stop only the disposable account service launched for the run.

## Integration prompt

> Map realm announcements, explicit character save receipts, maintenance admissions and supervised scheduled restarts onto the Zig authority. Verify the existing grant boundary and protocol first. Preserve denial, cancellation, drain and reconnect tests. Keep world snapshots and cross-realm announcements out of scope until supported by separate contracts.
