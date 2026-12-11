# Phase 15E: supervised single-host failover

The existing replicated session server is the execution component. The new
`apex_fenced_session` target adds Linux process fencing; `supervise.py` is the
sole cooperating authority for a fresh two-process cluster. The previous
replicated target is retained as a regression baseline. No changes to the
journal format or order semantics are made.

## Contract and threat model

* One Linux host, trusted local processes and private cluster directory, one
  supervisor, two separate journals, loopback TCP. The authority obtains an
  exclusive lifetime lock. The active server obtains a different exclusive
  lifetime lock before serving trading clients. These files must not be removed.
* The initial durable epoch is `1 1` (generation 1, node 1). The standby refuses
  SIGUSR1 promotion in this epoch. The primary acknowledges new business
  commands only after both journals commit and exact replies agree.
* Each node emits a heartbeat from its actual event loop, not another thread.
  Missing heartbeat or primary death triggers SIGKILL to the owned primary
  child and `wait()` confirmation. If termination cannot be confirmed, no
  promotion occurs. A stalled primary cannot resume because it is dead.
* After reaping the primary, the supervisor atomically publishes `2 2` using
  fsync, rename, and directory fsync, then signals the standby. It closes
  replica connections and obtains the active lock before accepting trading
  traffic. A stale epoch-1 primary launch fails before opening its journal.
* Clients reconnect to the new port reported by `ACTIVE 2 2 PORT COUNT`.
  The latest request per participant can be retried byte-for-byte. The
  promoted node is degraded: no replica is available. Acknowledgements after
  promotion rely on its local durable journal only. Existing TCP data already
  sent before fencing is not revoked. Transport frames do not carry epoch IDs.
* Standby loss fails closed (primary is fenced). Parent death sends SIGKILL to
  both children via Linux PR_SET_PDEATHSIG. Automatic supervisor restart,
  journal reconciliation and rejoin are deliberately refused; preserve the
  directory for investigation. No automatic directory reset. This is one
  failover per fresh cluster. Unacknowledged commands may commit or be retried.

This is **not** distributed fencing: no quorum, network partition tolerance,
independent hosts, remote power fencing, authenticated replication, stable VIP,
rejoin, or protection against malicious processes with the same OS privileges.
The supervisor and host are single points of failure. The heartbeat timeout is
not a latency SLA and slow storage may cause false failover. SIGKILL is not a
power-loss test. Before any cross-host deployment an independently enforced
fencing mechanism and epoch-aware output publication are required.

## Reproduce

```bash
cmake -S apps/persistent_session_lab -B /tmp/apex-fenced-build -DCMAKE_BUILD_TYPE=Release
cmake --build /tmp/apex-fenced-build --target apex_fenced_session -j2
python3 apps/persistent_session_lab/test_fenced.py /tmp/apex-fenced-build/apex_fenced_session --rounds 100
```

Use `scripts/run_persistent_session.sh` for the full regression and sanitizer
suite. New tests exercise SIGSTOP before and after replication at the final
trade after sustained traffic, an acknowledged trade followed by SIGKILL,
pre-epoch promotion refusal, competing authority rejection, stale startup,
exact retry bytes and unchanged journal, no second fill, both journal and
watermark equality, parent death via pidfd, and standby failure. Tests require
Linux with pidfd support (Linux 5.3+, Python 3.9+). They use sequential TCP
request/reply traffic, not an open-loop saturation workload. No claim of
cross-host availability or zero loss across arbitrary hardware failure.

Manual demo (fresh private directory only):

```bash
python3 apps/persistent_session_lab/supervise.py /tmp/apex-fenced-build/apex_fenced_session "$(mktemp -d /tmp/apex-cluster.XXXXXX)"
```

`NODE` lines show child PIDs and ports; `ACTIVE` identifies the active node.
The test-only stop hooks must not be used for normal sessions.
