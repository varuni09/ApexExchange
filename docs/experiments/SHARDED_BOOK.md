# Phase 14A — Deterministic single-writer sharding (offline lab)

## Contract
The simulated instrument ID is external to the native order format. `(instrument, order ID)` is the identity namespace. A static modulo assignment gives each instrument exactly one worker for an entire run. All commands for that instrument execute in original ingress order, with no shared mutable matching book. Different symbols have no cross-book trades or order dependencies; no global execution ordering is claimed. Risk, protocol sessions, journal, and live market-data are not integrated. This is not a live exchange server.

The workload is pre-generated and partitioned before timing. All workers start from a common gate; thread creation and partitioning are excluded from the timer. Each thread writes only its assigned book, trade histories, and disjoint per-command outcomes. The timed interval includes wake-up, execution, outcome recording, and joining. A serial replay of the identical ingress stream checks exact status, quantities, trade offsets, ordered trade vectors, final snapshots and invariants. This verifies sharding equivalence against the same native engine, not independent semantic correctness of that engine. Directed tests cover isolation of matching and cancellation, FIFO, duplicate IDs, and partial fills.

## Reproduction
```
OPS=10000 SAN_OPS=1000 REPS=1 SEEDS=42 WORKERS="1 2 4" \
  bash scripts/run_sharded_book.sh "$(mktemp -d)"
```
Defaults: 200,000 commands, 3 seeds, 3 repetitions, 16 instruments, balanced and ~90% hot-symbol traffic. Workers 1/2/4/8 subject to `nproc` and symbol count. Pinning uses the allowed Linux logical CPU IDs, not isolated physical cores; use `PIN=unpin` if affinity is unsupported. `TSAN=1` enables a separate TSan build/test; failures are not suppressed, but availability depends on runtime/VM. ASan/UBSan are mandatory. On CI, artifact publication also happens on failure; a successful workflow and checksummed complete report are required before claiming results. No throughput target is guaranteed.

Compare paired runs within the same pattern, seed, repetition and worker count. Expect skew to limit speedup; negative scaling is informative. Shared result cache lines, scheduler effects, memory bandwidth, CPU topology and frequency are potential confounders. No latency or network performance claims follow from this batch throughput test. Virtual runners are not bare metal.

Next: live ingress sequencer, bounded per-worker queues, explicit rejection accounting, and response correlation. Cross-instrument risk and durable sequencing need separate explicit contracts before integration with the OUCH gateway.
