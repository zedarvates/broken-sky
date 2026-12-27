# Paired roster and appearance delivery for Broken Sky

The [server patch](roster_retry.patch) applies to the Zig Server V2 source directory. The private Hostinger build uses an isolated snapshot because the shared checkout has concurrent changes. Keep the patch until those changes can be reconciled in the upstream project.

## Behaviour

A confirmed player in Vates Carte can be reading when the periodic roster is ready. A failed nonblocking lock occurs before the transport admits any bytes. Store the actor, transport registration, selection epoch, nonce, world and instance in a bounded queue. Finish the other recipients immediately. Rebuild the current partition next tick and send only to matching recipients. A fresh roster precedes an appearance update. The queue holds no pointers, TLS buffers or positions.

The first offer permits up to two retries on separate ticks. An ordinary periodic refresh supersedes the pending work. Reconnection or a new selection invalidates the old entry. A full queue or sustained contention retains the existing error. Timeouts and partial writes follow the transport's original policy. No changes are required in the Unreal client.

## Verification

From a clean, coordinated Zig Server V2 checkout, run `git apply --check` with the full patch path. Once applied, run `zig test src/networking/roster_retry.zig -O ReleaseSafe`, then build the Linux server and run the transport and service discovery suites. The separate [loopback test](roster_retry_tls_test.patch) holds the real session lock from a second thread and verifies the replacement data at the TLS peer. It requires the server patch, the session transport test target, and the same test certificate and key as the other OpenSSL loopback tests. A dedicated session should use verified TLS on the private endpoint. Check the original roster failure counters, the deferred and delivered SKY_PRESENCE events, all clients’ movements, token renewals, player lists and simulation time.

Name refresh, legacy presence and unrelated broadcasts retain their own backpressure behaviour. No new protocol, public endpoint or database schema is introduced.
