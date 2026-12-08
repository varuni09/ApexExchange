# Benchmarks

Every number in this file was measured on the machine described in its entry.
Numbers from different machines or configurations must not be compared directly.

---

## Baseline 1 — `std::map` + `std::list` order book (Phase 3)

### Environment
| Item | Value |
|---|---|
| Date | <YYYY-MM-DD> |
| Git commit | <output of `git rev-parse --short HEAD`> |
| CPU | <`lscpu \| grep "Model name"`> |
| Cores / threads | <`nproc`> |
| RAM | <`free -h`, total> |
| OS | <`lsb_release -d`> on WSL2, kernel <`uname -r`> |
| Compiler | <`g++ --version`, first line> |
| Build | `-DCMAKE_BUILD_TYPE=Release` (`-O3 -DNDEBUG`) |
| Power / load | <plugged in? other apps closed?> |

### Workload
Mixed random stream from `tests/differential/random_operations.hpp`, seed 42:
~70% limit orders (prices within ±20 ticks of $100.00, qty 1–500), ~10% market
orders, ~20% cancels, ~3% invalid orders, ~5% reused ids.

### Throughput (Google Benchmark, `./build/apex_benchmarks`, 3 repetitions)
| Benchmark | Items/sec (median) | Notes |
|---|---|---|
| BM_MixedWorkload/100000 | | |
| BM_RestNonCrossing/100000 | | |
| BM_CancelAll/100000 | | |

### Latency (`./build/apex_latency_bench 1000000 5 42`)
Clock overhead: <__> ns (included in every sample).

| Run | ops/sec | p50 | p95 | p99 | p99.9 | max |
|---|---|---|---|---|---|---|
| 1 | | | | | | |
| 2 | | | | | | |
| 3 | | | | | | |
| 4 | | | | | | |
| 5 | | | | | | |

### Observations
<What surprised you? How much did runs vary? Why might max be so much larger than p99.9?>

### Hypotheses for Phase 5 (not yet tested)
- `submit()` returns a `std::vector<Trade>`, which may heap-allocate on every order that trades.
- `std::list` allocates one heap node per resting order.
- `std::map` allocates one node per new price level, and its nodes are scattered in memory.
- `std::unordered_map` (the id index) allocates per order and occasionally rehashes,
  which may explain some of the max-latency spikes.

### Limitations
- WSL2 runs inside a virtual machine; timer resolution and scheduling noise may differ from native Linux.
- No CPU pinning or frequency control; turbo boost and background processes add variance.
- Per-operation timing adds clock overhead to every latency sample.
- Single synthetic workload; real market data (Phase 4) may behave differently.
