# Benchmarks

Every number in this file was measured on the machine described in its entry.
Numbers from different machines or configurations must not be compared directly.

---

## Baseline 1 — `std::map` + `std::list` order book (Phase 3)

### Environment
| Item | Value |
|---|---|
| Date | 2026-12-08 |
| Git commit | ed154d0 (engine code; benchmark tools added in the next commit) |
| CPU | 13th Gen Intel Core i5-1334U (Google Benchmark reports 12 logical CPUs @ 2496 MHz) |
| Caches (as reported) | L1d 48 KiB ×6, L1i 32 KiB ×6, L2 1280 KiB ×6, L3 12 MiB ×1 |
| RAM | 7.6 GiB visible to WSL2 |
| OS | Ubuntu 24.04 on WSL2, kernel 6.18.58.1-microsoft-standard-WSL2 |
| Compiler | g++ 13.3.0 |
| Build | `-DCMAKE_BUILD_TYPE=Release` (`-O3 -DNDEBUG`) |
| Load at start | load average 0.96 / 0.82 / 0.44 |

### Workload
Mixed random stream from `tests/differential/random_operations.hpp`, seed 42:
~70% limit orders (prices within ±20 ticks of $100.00, qty 1–500), ~10% market
orders, ~20% cancels, ~3% invalid orders, ~5% reused ids.

### Throughput (Google Benchmark, `./build/apex_benchmarks --benchmark_repetitions=3`)
| Benchmark | Items/sec (median) | Items/sec (mean) | CV | Approx. ns/op (from median) |
|---|---|---|---|---|
| BM_MixedWorkload/100000 | 12.06 M | 12.21 M | 2.3% | ~83 |
| BM_RestNonCrossing/100000 | 6.73 M | 6.68 M | 1.8% | ~149 |
| BM_CancelAll/100000 | 15.80 M | 16.18 M | 9.7% | ~63 |

### Latency (`./build/apex_latency_bench 1000000 5 42`)
Clock overhead: 25 ns (median of two back-to-back `steady_clock::now()` reads),
included in every sample below. All latencies in nanoseconds.

| Run | ops/sec (incl. timing overhead) | p50 | p95 | p99 | p99.9 | max |
|---|---|---|---|---|---|---|
| 1 | 4,942,270 | 138 | 374 | 560 | 918 | 1,013,703 |
| 2 | 4,915,760 | 136 | 392 | 595 | 1,066 | 1,266,706 |
| 3 | 4,992,056 | 133 | 386 | 579 | 969 | 1,302,652 |
| 4 | 5,287,886 | 128 | 351 | 533 | 913 | 1,136,102 |
| 5 | 5,248,187 | 128 | 362 | 548 | 951 | 1,212,334 |

Every run produced exactly 656,705 trades (deterministic for the same input).

### Observations
- Throughput is stable for the mixed and resting workloads (CV ≈ 2%). The cancel
  benchmark varies more (CV ≈ 10%); with only 3 repetitions this may be noise.
- Resting-only is ~1.8× slower per order than the mixed workload, even though it
  does no matching. In the mixed workload, trades and cancels keep the book small;
  in the resting-only test the book grows to 100,000 orders, so there are more heap
  allocations, more cache misses, and `unordered_map` rehashing as it grows.
- Max latency (~1.0–1.3 ms) is roughly 1,000× the p99.9 (~0.9–1.1 µs). One sample in
  a million that slow is more likely an external interruption (OS/WSL2 scheduling,
  page fault, hash-table rehash) than typical engine cost. Not yet investigated.
- The latency tool reports lower ops/sec (~5M) than Google Benchmark (~12M) because
  it reads the clock twice per operation and stores every sample.
- Both Phase 8 aspirational targets (>1M events/sec, p99 < 10 µs) are met on this
  synthetic workload. This does not yet say anything about real market data, where
  the book is larger and prices more spread out.

### Hypotheses for Phase 5 (not yet tested)
- `submit()` returns a `std::vector<Trade>`, which may heap-allocate on every order that trades.
- `std::list` allocates one heap node per resting order.
- `std::map` allocates one node per new price level, and its nodes are scattered in memory.
- `std::unordered_map` (the id index) allocates per order and occasionally rehashes,
  which may explain some of the max-latency spikes.

### Limitations
- WSL2 runs inside a virtual machine; timer resolution and scheduling noise may differ from native Linux.
- No CPU pinning or frequency control. The i5-1334U mixes performance and efficiency
  cores, and the OS may move the process between them, adding variance.
- Per-operation timing adds clock overhead to every latency sample.
- Only 3 Google Benchmark repetitions and 5 latency runs.
- Single synthetic workload with a small, tightly clustered book; real market data
  (Phase 4) may behave very differently.
> **Benchmark names changed after Phase 5:** `BM_MixedWorkload/100000` and `BM_RestNonCrossing/100000` are now `/100000/0` (no index-capacity hint), the same code path as this baseline. A second argument is the hint, e.g. `/100000/100000`.
> Effect of the capacity hint, measured in a single session: see [Experiment 002](docs/experiments/002-index-capacity.md). Do not compare its numbers with the table below, which was measured on a different day.
---

## Experiment 005 — `std::pmr` pool for order-book nodes

Environment: same machine as Baseline 1 (i5-1334U, WSL2, Ubuntu 24.04, g++ 13.3.0, Release `-O3 -DNDEBUG`).
Load average at start: 0.26. Date: 2026-12-10. Details: `docs/experiments/005-pooled-allocator.md`.

### Google Benchmark (10 interleaved repetitions, `BM_Nodes_Standard` vs `BM_Nodes_Pooled`, 100,000 ops)
| Variant | Time (median) | Items/s (median) | CV |
|---|---|---|---|
| standard (malloc) | 4.71 ms | 21.26 M | 1.91% |
| pooled (`std::pmr`) | 6.02 ms | 16.63 M | 1.71% |

Change: run time +27.8% (slower), throughput -21.8%. About 13 ns slower per operation.

### Latency tool (`apex_latency_bench 1000000 5 42 100000 1 <0|1>`, 10 runs per variant, median)
| Variant | p50 | p95 | p99 | p99.9 | ops/s |
|---|---|---|---|---|---|
| standard | 71 | 192 | 307 | 580 | 9,721,146 |
| pooled | 90 | 244.5 | 378 | 678.5 | 8,114,639 |

Result: the pool is slower on every metric. Default stays standard allocation.

---

## Experiment 006 — non-virtual free-list node pool

Environment: as Baseline 1 (i5-1334U, WSL2, Ubuntu 24.04, g++ 13.3.0, Release). Date: 2026-12-10.
Details: `docs/experiments/006-free-list-pool.md`. Raw output: `docs/benchmarks/raw/`.

### Google Benchmark (10 interleaved repetitions, 100,000 ops; CVs 0.9-1.1%)
| Variant | Time (median) | Items/s (median) |
|---|---|---|
| standard (malloc) | 4.84 ms | 20.57 M |
| pooled (`std::pmr`) | 6.25 ms | 16.00 M |
| free-list pool | 3.63 ms | 27.48 M |

Free-list vs malloc: run time -25.0%, throughput +33.6%.

### Latency tool (clean batches, 10 runs per variant, median)
| Variant | p50 | p95 | p99 | p99.9 | ops/s |
|---|---|---|---|---|---|
| malloc | 71 | 188.5 | 299.5 | 552 | 9,882,745 |
| free-list | 59.5 | 155.5 | 260.5 | 1,046 | 10,832,993 |

p50 -16%, p95 -17.5%, p99 -13%, p99.9 +89.5% (cause untested).

---

## Experiment 006b — free-list pool with chunk page pre-touch

Environment: as Baseline 1. Date: 2026-12-10. Load average at start: 0.18.
Details: `docs/experiments/006b-chunk-pretouch.md`. Raw output: `docs/benchmarks/raw/`.

### Latency tool (15 runs per variant, medians, ns) and page faults per run
| Variant | p50 | p95 | p99 | p99.9 | ops/s | faults/run |
|---|---|---|---|---|---|---|
| malloc | 73 | 196 | 311 | 575 | 9,543,561 | 0 |
| free-list | 61 | 166 | 285 | 1,122 | 10,388,973 | 3,936 |
| free-list, pre-touched | 61 | 161 | 265 | 516 | 10,502,764 | 3,936 |

### Google Benchmark (10 interleaved repetitions)
malloc 4.75 ms, pmr 6.18 ms, free-list 3.63 ms, free-list pre-touched 3.63 ms (-23.6% vs malloc).

---

## Phase 5 summary (same-session baseline vs final)
Details and caveats: `docs/engineering-reports/phase5-summary.md`. Latency tool, 15 runs per configuration, medians:
p50 89 -> 61 ns (-31.5%), ops/s 7.60 M -> 9.61 M (+26%), max 1.69 ms -> 0.22 ms (-87%); p95, p99, p99.9 not distinguishable
(ranges overlap). Supersedes the Phase 3 baseline table for comparisons.

---

## Journal append latency (Phase 7)
Details and caveats: `docs/engineering-reports/phase7-journal-latency.md`. Medians over 15 runs: buffered 2.74 M appends/s (p50 331 ns),
batch100 110 k/s (p50 575 ns), durable 1.4 k/s (p50 659 us). WSL2 virtual disk; not idle.

---

## Network round trip vs engine-only (Phase 6b)
Details and caveats: `docs/engineering-reports/phase6b-network-latency.md`. Medians over 15 runs, 100k commands each: round-trip p50 31.9 us,
p99 58.7 us; engine-only p50 63 ns, p99 227 ns; closed-loop 30 k commands/s. WSL2, localhost, one client, not pinned.

---

## Pipelined throughput (Phase 6c)
Details and caveats: `docs/engineering-reports/phase6c-pipeline-throughput.md`. Medians over 15 runs, window W=1000: buffered 1.45 M cmds/s,
sync every 100: 109 k/s, sync every command: 1.4 k/s. W=1 buffered reproduces the 6b closed loop (29.6 k/s). WSL2, localhost, one client, not idle.

## Group commit (experiment 004)
Median of 15 runs, WSL2 virtual disk. Full table and limits: `docs/experiments/004-group-commit.md`.
- sync-per-command, W=1000: 572 cmds/s
- group commit, W=1000: 312,387 cmds/s (about 545x)
- buffered, no fsync, W=1000: 1,312,102 cmds/s (upper bound)

## SPSC queue vs mutex+condvar queue (experiment 007)
Median of 15 runs, WSL2, full table and limits in `docs/experiments/007-spsc-vs-mutex-queue.md`.
- Throughput: SPSC 99.8M-129.2M items/s vs mutex 5.4M-5.6M items/s (about 18-23x)
- One-way latency p50: SPSC 47-118 ns (bimodal per run) vs mutex about 15.5 us
- One-way latency p99: SPSC about 0.31-0.34 us vs mutex about 25-28 us

## Experiment 008: pipeline vs group-commit server (2026-12-10)
Median cmds/s, pipeline / group-commit: window 1: 745 / 500; window 64: 55,284 / 33,365; window 1024: 208,515 / 341,746.
13th Gen i5-1334U, WSL2, g++ 13.3.0 Release, 3 runs per cell. Details and limits: docs/experiments/008-pipeline-mode.md.

## Experiment 009: batch cap sweep (2026-12-10)
Window 1024, median cmds/s: group-commit 566,468; pipeline cap 256: 228,857; cap 1024: 562,827; cap 4096: 564,723. The 008 slowdown was the batch cap. Details: docs/experiments/009-batch-size.md.

## Experiment 010: market-maker half-spread sweep (2026-12-10)
Median final equity over 20 seeds: half-spread 100 ticks: -230M; 1000: +28M; 3000: +67M (19/20 profitable). Synthetic flow only. Details: docs/experiments/010-mm-spread.md.
