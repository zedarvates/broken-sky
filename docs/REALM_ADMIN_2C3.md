# Realm firewall and verification contract (2C.3)

On a dedicated Unreal realm, open F1 → Dashboard → Firewall. Enter IP accepts a single IPv4 or IPv6 address. Search IP looks up an exact address. Show all clears the filter. Add IP opens a confirmation with a duration and reason. Remove opens a separate confirmation. Active rules show the issuer, reason and UTC deadline. Permanent rules require explicit removal.

To target a connected player, open Accounts, select an online non-staff account and use Block IP. The realm reads the live connection, ignoring any address in the player's request. Confirm the address carefully. A shared IP can affect multiple players. Current sessions remain connected. Use the existing Disconnect action separately if required.

The service enforces exact address restrictions on a new visit at ticket redemption. Login and ticket issuance remain available. Existing account and hero bans still apply. The authenticated realm supplies the transport peer observed at PreLoginAsync and its own realm-specific staff grants. Only granted characters bypass the IP rule. Readers and GMs cannot view or edit firewall rules. A legacy server without a peer cannot admit new visits while a restriction is active. Deploy the matching realm and service together.

Rules persist in PostgreSQL, including their revocation metadata. IPv4-mapped IPv6 addresses resolve to the same rule as IPv4. No CIDR ranges, hostnames, operating system firewall changes, proxy header interpretation, standalone or Zig coverage. An upstream relay may have a shared transport address. Treat rule data and screenshots as private.

## Dedicated test contract

Use only a private disposable fixture with no pre-existing rules, local test logins, realm 1 and the 2B supervisor. Reviewa is Saelis (hero 1), reviewb is Vaenor (account 3). Grant BS_REALM_ADMINS=1:1 only to the realm process. Both clients use loopback. Never run these scripts against live accounts.

1. Service. From server/accounts run `python -B -m unittest -v tests.test_moderation`. Require rejected permissions, invalid input, normalized duplicate prevention, replay safety, another IP admitted, missing peer denied, service restart persistence, removal and expiry. Keep both account regression tests passing.
2. Build. Compile the main Unreal 5.9 editor module. Require the same DLL in both generations and all clients, two windowed 960×540 clients with -BSNetTests, clean process exits and final writes. Use the private account service with --test-logins. Run each scenario via -BSTest with the absolute path under game/Tools/Tests.
3. Panel. Launch realm_2c3_admin.txt and realm_2c3_player.txt with account plan join,stay:200,stay:3,quit. Require the player to be refused F1, list and write. Confirm a one-hour rule for 192.0.2.58, search and revoke it. Select account 3, preview its actual peer and confirm 15 minutes. Require both heroes to remain connected before the supervised restart. Inspect empty, manual, search, removed, profile, target, active, denied, connected and restart shots.
4. Gate. After the supervised restart, start realm_2c3_after.txt for Saelis and a fresh Vaenor client without a scenario using join,stay:4,quit. Require ip_restricted from the server before removal, successful staff entry and the surviving rule. After the removal acknowledgement start realm_2c3_back.txt for Vaenor. Require two simultaneous heroes and inspect persist, lift, cleared, online and back. Stop only the fixture using stop.txt, wait for the drain and stop the test service. If interrupted, inspect the active list and lift only these two test rules or allow their deadlines to pass.

Integration prompt

> Integrate the Unreal realm firewall with the account service, preserving authenticated transport peer checks, staff recovery, scope and audit. Run this contract using disposable two-client fixtures. Compare the matching list and confirmation captures, verify actual refusal and return, and report any untested capabilities.
