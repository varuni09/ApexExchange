# Phase 15D — synchronous replication and manual warm promotion

This target reuses the same OUCH gateway, session state machine and APX3 committed journal as Phase 15C. It is a two-process, single-instrument, loopback research server. It is **not** a consensus protocol, a fencing authority or a production HA deployment.

## Contract and protocol

The standby opens a separate journal and fully replays it before listening. A primary opens and replays its own journal, then connects to the standby over a persistent TCP connection. Both must report the same committed global count and FNV-1a raw-prefix fingerprint. A mismatch fails startup before the client listener opens. The fingerprint is non-cryptographic, not a proof against deliberate collision; the tests independently compare the full journal and commit marker bytes.

All messages have the existing two-byte network-order length prefix. The private replication channel has these bodies:

* `S | count:u64 | fingerprint:u64`: equal-prefix handshake; standby echoes exact bytes. One accepted replication connection at a time.
* `P | global_sequence:u64 | owner:u32 | request:bytes`: next command. Standby validates global sequence, owner, session sequence and policy bits. It applies the same gateway logic and persists input, output and watermark to its own file.
* `Q | global_sequence:u64 | exact_framed_business_reply:bytes`: returned only after standby commit. Primary compares the entire response to its own expected bytes.

The primary first durably logs and applies the request locally, then synchronously replicates it and compares the response. A new business acknowledgement is enqueued only after both journal commits and successful exact-response comparison. Connection loss, timeout or mismatch terminates the primary rather than admitting more commands. Previously committed retry responses are served from the existing latest-request cache. Transport rejects and login/heartbeat messages are not journaled. No market-data or drop-copy publisher exists yet.

The replica uses bounded frames and socket send/receive timeouts (2 seconds per blocking operation), not an absolute deadline or a pipelined network path. Sync on each record and watermark is deliberately correctness-first. No latency claims are made.

## Start and manual failover (local demo only)

Build with `cmake -S apps/persistent_session_lab -B /tmp/apex-repl -DCMAKE_BUILD_TYPE=Release` and `cmake --build /tmp/apex-repl --target apex_replicated_session -j2`.

In separate terminals with distinct journal files and ports:

```
APEX_REPLICA_ROLE=standby /tmp/apex-repl/apex_replicated_session 19002 /tmp/apex-standby.log
APEX_REPLICA_ROLE=primary APEX_REPLICA_PORT=19002 /tmp/apex-repl/apex_replicated_session 19001 /tmp/apex-primary.log
```

The standby refuses normal client logins. **Only after the operator has independently confirmed the primary process is dead and cannot return**, send `SIGUSR1` to the standby PID. Wait for `PROMOTED <count>` on its stdout, then reconnect clients to port 19002. Promotion happens in the same process, preserving the warm book. Its service is now unreplicated; no automatic rejoin or ongoing redundancy is provided. A signal is not fencing. Never use this demo for automatic promotion or expose the unauthenticated replication port to untrusted local processes.

If the primary died after local commit but before standby commit, that local-only command was not acknowledged and may be absent from the promoted history. The old primary must remain offline. If it died after standby commit but before client reply, the standby's recovered latest response allows an identical retry without reexecution. An unacknowledged command may have committed; callers must retry the same bytes and use the recovered session sequence. Only the latest request per account has cached response replay; older sequence numbers are rejected, not replayed.

The two journals must be equal at startup. Divergence is refused; there is no catch-up, repair, log shipping of historical records or safe reconfiguration yet. Manual promotion can be unsafe if the original primary is still live. The next phase must implement an independent monotone epoch authority and enforce fencing at publication, with a failover/rejoin protocol and partition tests. Same-host loopback and separate files do not provide independent disks or machine-failure tolerance. SIGKILL is not a power-loss test. This replica target performs full journal replay at startup; Phase 15C2 snapshot target remains available unchanged.

## Evidence

`test_replica.py` uses real TCP connections and separate server processes, independent expected fill tuples, exact retry bytes, full journal and watermark comparisons, and explicit process exit checks. It tests acknowledged history before manual warm promotion, a resting order crossing after promotion, restart/retry, a primary SIGKILL before replication, a primary SIGKILL after replication but before acknowledgement after sustained traffic, standby loss, standby commit-before-reply crash, and rejection of both different-count and equal-count divergent journals. Negative tests intentionally print `replica transport failed`. The legacy, sequenced, committed and snapshot test suites are retained in the existing runner. Local package testing used a mock order-book interface; the native workflow is the integration gate.
