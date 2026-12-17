# Inspect the running quest tracker in game

This first window is read-only. Press **F10** after joining a realm to request the current quest limit and spacing. Press F10 again to close it. The display is a snapshot. Reopen to refresh. Nothing opens on denial. No plugin package, credential, account list or path is sent to a client. The layout values themselves are already replicated for gameplay.

## Owner setup

Use an Unreal dedicated server with the existing accounts service and verified realm admissions. Configure the **server process only** before starting it. For example, to delegate inspection to hero 42 on realm 7 and hero 91 on realm 9:

```powershell
$env:BS_PLUGIN_VIEWERS = '7:42,9:91'
```

These example numbers are placeholders. Use stable IDs from the trusted service, never a character name, slot, client player number or user-supplied login parameter. Access is tied to a specific hero in that realm. It does not extend to other characters on the same account. Keep grants scoped to the correct accounts database. Clear and review grants before restoring or replacing a database or transferring a character. Clear the variable to revoke all grants. Environment changes take effect at the next host start.

The server checks its own bound controller and loaded visit on every request. It denies access without the accounts service, during a service outage or shutdown, or when the caller provides extra arguments. No grant authorizes updates, package installation, restarts or access to development cheats. The desktop manager remains separate. This does not grant management rights in a world hosted by Ultimate Odycer.

## Test coverage

- Run Tools/Tests/plugin_admin.txt in a non-public standalone test process with BS_PLUGIN_ADMIN_PREVIEW=1 and BS_TRACKER_LAYOUT=1:2:2. Use a fresh isolated save. Compare the open and closed pictures. This explicitly labelled offline fixture checks six grant comparisons. It never authenticates a real player and cannot run as a network client.
- Use the two-client runner with no accounts service and keep the preview variable enabled. Both ordinary clients press F10. The server must report two refusals and neither client may open the window. Repeat with latency and loss.

```powershell
pwsh -File game/Tools/Online/run_online.ps1 -Test online_plugin_admin -Name admin_clean -Headless
pwsh -File game/Tools/Online/run_online.ps1 -Test online_plugin_admin -Name admin_lag -Headless -Lag 200 -Loss 5
```

## Next integration prompt

> In an isolated account-backed Unreal test realm, use two disposable authenticated accounts. Grant inspection to only one verified realm and hero pair. Verify that F10 shows the server snapshot exclusively on that client, including after reconnect. Switch heroes and check denial. Test service unavailability and revocation after a controlled test-host restart. Never print tickets or modify live saves. Preserve matching screenshots and logs. Before adding write actions, specify independent server permissions and revalidate the catalogue revision at commit. A separate Ultimate Odycer adapter must check its own session and authority. Do not publish or restart shared services.
