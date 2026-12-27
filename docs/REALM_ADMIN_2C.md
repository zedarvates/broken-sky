# Realm accounts and sanctions (2C)

Open F1 → Dashboard → Accounts or Bans on the dedicated Unreal realm. The service lists accounts with characters on this realm only. Search by character substring or account number. Each row shows one representative name. Staff accounts are counted separately and available through Staff. Profiles show up to six characters and eight recent records, active bans first. Neither passwords nor network addresses belong here.

Grant access on the server through BS_REALM_ADMINS. Within those grants, BS_ACCOUNT_READERS restricts account tools to inspection and BS_ACCOUNT_GMS limits bans to 24 hours and disallows lifting bans. Both use comma-separated realm:hero entries, without spaces. Reader takes precedence. These restrictions apply to account tools only. The server and service protect every account containing a granted character on this realm.

Use Write text then Note for private history or Warn for a live notice. Disconnect ends the session. Choose a character or Ban account, duration and reason, then confirm. An account ban covers every character on this realm. Lift ban revokes one record. Other active restrictions continue. The service checks admission at ticket creation and redemption. The realm disconnects affected sessions and rechecks on heartbeats. History persists in PostgreSQL. Delivery of a warning is separate from its recording.

## Test contract 2C.1 — directory

Use isolated test logins only. From server/accounts run
`python -B -m unittest -v tests.test_moderation.Moderation.test_directory`.
Require offline search, two characters, separate staff, refusal for stale visits, self-targeting and restricted roles.

Use the 2B local supervisor and test accounts on realm 1. Check Saelis is hero 1 and Vaenor belongs to disposable account 3 before running. Adapt fixture IDs in the scenarios for any other private test database. Set BS_REALM_ADMINS=1:1 on the supervisor alone. Run two windowed 960×540 clients with -BSNetTests and -BSTest pointing to Tools/Tests/realm_2c_admin.txt and realm_2c_player.txt respectively. Use account plan join,stay:200,stay:3,quit. The pair also executes 2C.2.

Require blocked F1 and refused directory/ban calls from the player, separate staff count, search by Vae, correct profile, note, warning delivered to Vaenor. Inspect directory, search, profile, denied and warning captures. Check the server decisions as well as screenshots.

## Test contract 2C.2 — persistent bans

Run `python -B -m unittest -v tests.test_moderation.Moderation.test_sanctions` from server/accounts. Require replay safety, rejection of a previously issued ticket, a permanent ban across service restart, revocation, character scope and expiry.

In the paired scenarios confirm a 15-minute Spam account ban. Verify forced exit, then a supervised 30-second restart and final writes. After generation 2 registers, run realm_2c_after.txt as Saelis while Vaenor retries without a scenario (enter,quit). Require realm_banned before revocation. Check Bans, offline profile and confirmation. After server acknowledgement of unban run realm_2c_back.txt as Vaenor. Require admission and an online profile. Inspect confirm, banned, countdown, restart, persist, offline, lift, revoked, online and back captures. End the supervisor through stop.txt, verify both drains and stop the private service. If interrupted, inspect the account and lift only the test sanction or let it expire.

## Boundaries

This does not implement IP filtering, credential changes, account deletion, standalone mode or Zig support. No cross-realm ban. The database test uses a shortened deadline for expiry. No permanent ban is required in the interactive scenario.

Integration prompt

> Connect the dedicated Unreal F1 account tools to the local account service using realm grants. Preserve protected accounts, realm scope, replay handling and ticket checks. Run both 2C contracts on disposable accounts, compare matching windowed captures and report service, realm and visual results separately.
