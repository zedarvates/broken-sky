# Realm administration and quest tracker inspection

## F1 on a dedicated Unreal server

In a non-public build with the development panel enabled, set this **only on the server** before startup. For example, to authorize hero 42 on realm 7 alone:

```powershell
$env:BS_REALM_ADMINS = '7:42'
```

Use comma-separated realm:hero pairs issued by the accounts service. Each matching hero is a **bootstrap owner** (grade 6) in that realm. An empty list grants nothing through this variable. Wildcards, display names, client settings and F10 viewer grants never authorize changes. Review hero IDs before transfers. Removing a bootstrap entry requires a host restart. Check separate account grades as well.

The owner can assign the **Administrator** grade (5) to another account in **F1 → Dashboard → Accounts → Staff & Access**. Account grades persist per realm. See [staff management](../../docs/REALM_ADMIN_2D.md) for the other powers this grants.

### Live realm add-ons

Open **F1 → Addons** on a dedicated Unreal realm. The [standalone manager](../../docs/F1_ADDONS.md) has a separate profile. On a realm, switch between the two built-in settings panels with **Edit tracker** or **Edit trade**.

| Role | Inspect settings | Change live settings | Delegate or revoke |
|---|---|---|---|
| Owner (6) | Both | Both unlocked slots | Each slot separately |
| Administrator (5) | Both | Only slots delegated to administrators in this realm | No |
| Other staff | F10 snapshot | No | No |
| Ordinary player | F10 only with an explicit viewer grant | No | No |

- **Delegate tracker** and **Delegate trade** grant the corresponding permission to all current and future grade-5 administrators in this realm. Both start off. **Revoke tracker** or **Revoke trade** takes effect on the server immediately. An old open panel cannot authorize a write.
- **Compact Tracker** controls the number of whole quests shown (1–5) and spacing (0–12). Use the plus and minus buttons to preview the values. **Apply tracker** enables the new layout for connected players and late joiners. **Disable tracker** restores the ordinary layout. No quest record is edited.
- **P2P Trade** sets the invitation range (2–20 m) and inactivity timeout (10–300 s). The break distance is two metres beyond invitation range. Apply or disable only when no invitations or trades are open. Busy changes are refused and must be submitted again. Disabling restores the base rules (10 m invitation range, 12 m break distance and 120 s timeout). An off slot shows a preset for the next activation. F10 reads the effective trade subsystem.
- **Cancel edit** discards the draft. **Restore previous** swaps the last two configurations of that slot without changing permissions. A stale revision requires reopening the editor. The panel refreshes every four seconds, and a denied opening closes it.
- Host variables `BS_TRACKER_LAYOUT` and `BS_P2P_TRADE_ADDON` lock their slot, even if malformed. Check F10 for active values. The Caldeira, UO respawn and LLM bot switches remain owner-only host presets. They do not reconfigure external services. This feature does not load packages or executable code from a network client.

The host binds every request to the current possessed character and authenticated visit and checks the grade, realm, slot, delegation, revision and value bounds. The client sends integer fields only for live changes. On success the dedicated server writes `Saved/Config/realm-<realm id>-addons.json` in its own user directory and updates gameplay. Use a separate persistent directory per server and accounts database. A missing file starts with the base game rules. A malformed profile or an interrupted replacement with only a `.bak` left disables editing. Stop the affected test host, preserve the files and verify the realm ID, permissions and revision before restoring a valid profile. A host override still permits the owner to revoke a delegation. The previously accepted layout reaches clients through the replicated game state. Match client and server builds when testing the extended F1 reply.

### Two-client regression

Use a fresh private accounts service, a fresh realm 1 user directory and two rendered development clients on the same build. Create Saelis first as hero 1 and Vaenor second as hero 2 on separate accounts. Vaenor must be the only non-staff entry when the owner opens Accounts. Set `BS_REALM_ADMINS=1:1` and `BS_PLUGIN_VIEWERS=1:2` on the server only. Use `-BSNetTests` for script synchronization and placement. These tests deliberately promote a disposable account. Never use an existing account database or production realm.

Run [owner](../../game/Tools/Tests/realm_addons_a.txt) and [player](../../game/Tools/Tests/realm_addons_b.txt) together at 1600 × 900 in English. After the second process exits, join with that account using [reconnect](../../game/Tools/Tests/realm_addons_back.txt) while the owner waits. Shut down the dedicated server cleanly, reuse its profile and accounts service, and run [restart](../../game/Tools/Tests/realm_addons_restart.txt) as the owner. Check the rendered tracker counts and the host's `RealmAddon` records, including refusals. The unattended `BSDev addonprobe` command sends the same structured network request as the panel. Its arguments are slot, expected revision, change, first and second setting. It never grants access.

Expected results with no host overrides

1. Both players take three notices. The viewer cannot open F1 or save a change. The owner selects two visible quests and a gap of three. Both clients fold the third notice. F10 shows 7 m and 70 s.
2. Reject a stale revision and a quest limit of six. Promotion alone must not grant editing or delegation. After the owner delegates the tracker, the administrator can switch both clients to one quest and restore two.
3. Revoke tracker access and delegate trade. Refuse the tracker change both before and after the administrator rejoins. The rejoined administrator can change the trade timeout to 80 s. Refuse an invitation at 8.5 m, accept one at close range and block rule changes during the invitation and active trade.
4. Reload revision 9 with only trade delegated (`admin_mask=2`), two quests, gap three and 7 m / 80 s. Disabling the tracker as owner restores three visible notices at revision 10.

## F10 read-only inspection

This window is read-only. Press **F10** after joining a realm to request the current quest limit and spacing. Press F10 again to close it. The display is a snapshot. Reopen to refresh. Nothing opens on denial. No plugin package, credential, account list or path is sent to a client. The layout values themselves are already replicated for gameplay.

## Owner setup

Use an Unreal dedicated server with the existing accounts service and verified realm admissions. Configure the **server process only** before starting it. For example, to delegate inspection to hero 42 on realm 7 and hero 91 on realm 9:

```powershell
$env:BS_PLUGIN_VIEWERS = '7:42,9:91'
```

These example numbers are placeholders. Use stable IDs from the trusted service, never a character name, slot, client player number or user-supplied login parameter. Access is tied to a specific hero in that realm. It does not extend to other characters on the same account. Keep grants scoped to the correct accounts database. Clear and review grants before restoring or replacing a database or transferring a character. Clear the variable to revoke all grants. Environment changes take effect at the next host start.

The server checks its own bound controller and loaded visit on every request. It denies access without the accounts service, during a service outage or shutdown, or when the caller provides extra arguments. F10 viewer grants authorize inspection only. The desktop manager remains separate. This does not grant management rights in a world hosted by Ultimate Odycer.

## Test coverage

- Run Tools/Tests/plugin_admin.txt in a non-public standalone test process with BS_PLUGIN_ADMIN_PREVIEW=1 and BS_TRACKER_LAYOUT=1:2:2. Use a fresh isolated save. Compare the open and closed pictures. This explicitly labelled offline fixture checks six grant comparisons. It never authenticates a real player and cannot run as a network client.
- Use the two-client runner with no accounts service and keep the preview variable enabled. Both ordinary clients press F10. The server must report two refusals and neither client may open the window. Repeat with latency and loss.

```powershell
pwsh -File game/Tools/Online/run_online.ps1 -Test online_plugin_admin -Name admin_clean -Headless
pwsh -File game/Tools/Online/run_online.ps1 -Test online_plugin_admin -Name admin_lag -Headless -Lag 200 -Loss 5
```

## Next integration prompt

> In an isolated account-backed Unreal test realm, use two disposable authenticated accounts. Grant inspection to only one verified realm and hero pair. Verify that F10 shows the server snapshot exclusively on that client, including after reconnect. Switch heroes and check denial. Test service unavailability and revocation after a controlled test-host restart. Never print tickets or modify live saves. Preserve matching screenshots and logs. For additional live slots, enforce the corresponding permission and revision at commit. A separate Ultimate Odycer adapter must check its own session and authority. Do not publish or restart shared services.
