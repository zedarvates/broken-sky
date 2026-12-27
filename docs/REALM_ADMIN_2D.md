# Staff grades and commands — 2D.1 / 2D.2

In a dedicated Unreal realm, open F1 → Dashboard → Accounts. Select a character's account and choose Staff & Access. Pick a grade and confirm. Use Staff to find a promoted account. This screen includes the four most recent grade changes. PostgreSQL retains the history. Characters of one account share a grade on that realm.

Server-defined BS_REALM_ADMINS grants remain recovery owners. Their accounts and the caller's own account cannot be edited. Only owners may assign roles. Only a configured owner can demote a persistent owner. Preserve at least one configured owner. Existing BS_ACCOUNT_READERS and BS_ACCOUNT_GMS restrictions on configured account tools still apply. The plugin inspection grant remains independent.

- Player has no F1 staff access.
- Counselor has tickets, journal and Go To.
- Game Master has moderation, recovery, travel and temporary bans up to 24 hours.
- Seer adds event spawning, light, travel to places, healing and resurrection to basic support.
- Developer has travel, lighting, personal level, gear and mounts.
- Administrator has realm operations and account moderation.
- Owner also assigns grades.

Use Dashboard for self visibility and damage protection, Heroes for search and Details, or select a player in the world before opening F1 and use Inspect target. Bring Here records the location for Return in this session. Jail freezes and silences a player until Release or disconnect. It requires an unfrozen, unmuted target. Kill uses combat damage and respects protection. Ban options opens the account workflow. Staff are excluded from normal player targets. A grade change closes the target panel and clears self powers.

## Dedicated test contract

Use disposable private fixtures only. Run `python -B -m unittest -v tests.test_moderation` in server/accounts. Require replay safety, account-wide grants across service restart, rejection of self-grants, protection of staff and loss of permission on demotion. Compile the main Unreal 5.9 DLL. Use the 2B private supervisor with test logins, realm 1, BS_REALM_ADMINS=1:1 only on the realm. Saelis is hero 1 and Vaenor is disposable account 3. Start with Vaenor as Player.

1. Launch two 960×540 windowed clients with -BSNetTests and -BSTest targeting Tools/Tests/realm_2d_admin.txt and realm_2d_player.txt, plan join,stay:200,stay:3,quit. Require jail, release and resource restoration. Refuse player promotion. Promote Vaenor with F1. Verify separate staff display, self powers and refusal of server saves for GM.
2. After supervised restart run realm_2d_after.txt and realm_2d_back.txt. Require GM access without new promotion, then Player assignment, panel closure, refused power and F1, roster return and grade history. Inspect the matching captures and server decisions. If interrupted after promotion use Accounts → Staff to restore Player before ending the fixture.
3. Require both realm drains, four clean client exits, matching loaded modules and service shutdown. Preserve logs separately from caches. Isolate technical results from visual review. This run covers a representative command subset. No standalone or Zig coverage.

Integration prompt

> Integrate per-realm grades with the authenticated account service and dedicated Unreal F1. Preserve administrator recovery, independent plugin grants and server-side command checks. Run the two-generation paired scenarios with disposable accounts and compare staff and player views before and after revocation.
