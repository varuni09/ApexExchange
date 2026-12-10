
## 2026-12-10 — Default node allocation
Decision: keep standard allocation (malloc) as the default. `PooledOrderBook` (std::pmr) stays as an experiment only.
Evidence: Experiment 005, pooled ~28% slower (Google Benchmark) and 17-27% slower at p50-p99.9.
Revisit if a non-virtual, preallocated pool (Experiment 006) beats malloc.

## 2026-12-10 — FreeListOrderBook stays opt-in
Decision: default stays standard allocation. `FreeListOrderBook` is faster at throughput and p50-p99 but has a
p99.9 regression (Experiment 006). Revisit after Experiment 006b.

## 2026-12-10 — FreeListTouchedOrderBook is the preferred pool variant
Decision: `FreeListTouchedOrderBook` (Experiment 006b) is the variant to use when pooling. The default `OrderBook`
stays standard allocation until the pool is validated on real market data and pre-sized at startup (Experiment 007).
Evidence: -16% p50, -23.6% Google Benchmark time vs malloc, p99.9 not distinguishable from malloc.

## Server hands commands to the journal thread; acks wait for durable() (Phase 6f)
Decision: keep the book and matching on the single server thread; move only append + fdatasync to a journal thread.
Alternatives: sync on the server thread (group-commit mode, kept as an option), or a multi-threaded engine (rejected: breaks determinism).
Trade-off measured in experiment 008: faster at small client windows, slower at window 1024 on this machine; cause under investigation.
Known cost: acks are copied into a pending FIFO, and the server polls while acks are pending.
