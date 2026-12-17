# Server plugins from the in-game admin window

Design proposal for the Ultimate Odycer fork. No runtime support is implied. The current [manager](README.md) accepts only quest-tracker data. Its desktop window remains an offline maintenance tool. The proposed in-game window manages reviewed releases already present on a host. Never upload or execute code from a game client.

## Which server decides?

| Session | Authority for world rules | Admin window behaviour |
| --- | --- | --- |
| Standard Unreal realm | Unreal server | Offer only capabilities implemented by this realm. |
| Unreal with [UO login](../odycer/README.md) | Unreal server | Identity integration alone grants no UO world or operator access. |
| [UO world](../../docs/ODYCER_AUTHORITY.md) | Ultimate Odycer GameServer | Query the active realm through the authenticated UO integration. Only its acknowledgement confirms a change. |
| Standalone | Local game | No implicit access to a remote instance. |

Keep the core plugin model independent of UO. An adapter maps each capability to the service that actually owns the setting. Support presentation-only, server-only and coordinated server/client releases. A server-only rule using existing replicated events should need no client package. For a combined release, verify protocol and client support before activation. Never silently switch authority when a backend is offline.

## Owner and administrator workflow

1. The owner provisions trusted releases and delegates separate rights for viewing, configuring, activating, updating, rolling back, removing and scheduling restarts per realm. The owner role is provisioned out of band. Contributors supply packages without receiving management rights.
2. Open **Administration → Plugins** in the game. Display the realm, authority, effective version, pending revision, dependencies, affected systems and required action. Ordinary players receive neither management data nor controls. The server independently checks identity and scope on every request.
3. Preview a change using the plugin ID, reviewed version, typed settings, expected active revision and a unique request ID. The authority derives the realm from the session, checks permission, bounds, dependencies, conflicts and compatibility, then returns the actual impact. A manifest cannot grant permissions or promise hot reload.
4. Confirm the preview. Recheck permissions and revision at commit. Reject concurrent edits. Deduplicate retries. Publish a new revision only after the authority has persisted and applied it. Record actor, target, previous and requested versions, outcome and time. On timeout, show unknown and reconcile by request ID before retrying.
5. Send ordinary clients only the resulting gameplay events or required display settings. Rejoining clients receive the current state. Never expose registry paths, credentials, raw server commands or other realms.

## First candidate for Ultimate Odycer

West Field already reads the [creature catalogue](../../docs/ODYCER_CATALOG.md). The Driftstone template uses a positive integer in broken_sky.respawn_s. The documented starting value is 45 seconds. The following illustrates a proposed change, not an installable manifest or an existing endpoint.

```json
{
  "id": "west-field-respawn",
  "version": "1.0.0",
  "target": "server",
  "requires": ["creatures.respawn.v1"],
  "settings": {"creature": "cr_driftstone", "respawn_seconds": 60}
}
```

Resolve the creature against the active UO catalogue through the existing template loaders. Store a per-instance override separately from the contributor's original template. Validate server-defined limits. Start with **restart required** until the GameServer implements and tests an atomic runtime override. Do not edit authored files, re-register a temporary Zig creature or let a client own the timer.

- **Hot apply** only if the authority advertises support. Schedule deaths after commit with the new delay. Keep living creatures and existing timers unchanged. Removing the override restores the underlying value for future deaths.
- **Controlled reload** when a subsystem needs a safe boundary. Stop admitting affected operations, finish in-flight changes, validate the replacement and resume. A failed reload keeps the last working revision.
- **Restart required** for unsupported reloads, native modules or structural changes. Keep the current version active. Allow an authorized operator to cancel or schedule the pending revision. A separate restart permission, player warning, save checkpoint and supervisor acknowledgement are required for an immediate restart. Never restart on installation alone. Verify health before confirming activation. Block automatic rollback across irreversible data migrations.
- **Unavailable** when the capability or required adapter is absent. Restarting cannot add missing support.

## Integration prompt

> In the Ultimate Odycer fork, start with server/plugins/SERVER_PLUGINS.md, docs/ODYCER_AUTHORITY.md, docs/ODYCER_CATALOG.md and server/odycer/test_creatures.py. Trace the authoritative West Field timer and operator identity through the existing UO loaders and session code. First implement a read-only capability and effective-value query for the in-game admin window. Verify an owner, a delegated admin, a player, revoked rights, a different realm and UO login without UO world authority. Keep writes disabled until the server can enforce these checks. Then test a scoped 45-to-60-second override on a disposable realm with two clients, a pre-existing timer, a new kill, reconnect, duplicate request, concurrent edit, interrupted commit and rollback. Prove one spawn per death and unchanged rewards. Preserve visual baselines. Do not publish, restart shared services or modify live saves.
