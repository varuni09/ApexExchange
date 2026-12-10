
## 2026-12-10 — Default node allocation
Decision: keep standard allocation (malloc) as the default. `PooledOrderBook` (std::pmr) stays as an experiment only.
Evidence: Experiment 005, pooled ~28% slower (Google Benchmark) and 17-27% slower at p50-p99.9.
Revisit if a non-virtual, preallocated pool (Experiment 006) beats malloc.

## 2026-12-10 — FreeListOrderBook stays opt-in
Decision: default stays standard allocation. `FreeListOrderBook` is faster at throughput and p50-p99 but has a
p99.9 regression (Experiment 006). Revisit after Experiment 006b.
