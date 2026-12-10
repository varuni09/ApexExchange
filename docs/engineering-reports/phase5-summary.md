# Phase 5 summary — baseline vs optimized engine (same session)

## Question
How much faster is the matching engine after the Phase 5 experiments (002 index capacity hint, 003 reused
trade buffer, 006b free-list node pool with page pre-touch), measured in one session?

## Method
Machine and build as in BENCHMARKS.md (i5-1334U, WSL2, g++ 13.3, Release). Load average at start: 0.07.
Tool: `apex_latency_bench 1000000 5 42 <hint> <reuse buffer> <node mode>`, 1,000,000 operations per run, seed 42,
5 measured runs per batch plus one warm-up; 3 alternating batches, 15 runs per configuration. Each sample includes
about 25 ns of clock overhead. Raw output: `docs/benchmarks/raw/latency-phase5-summary.txt`.
- Baseline: no index hint, fresh `std::vector<Trade>` per order, malloc (`0 0 0`).
- Final: hint 100,000, reused trade buffer, free-list pool with chunk page pre-touch (`100000 1 3`).
Every run produced exactly 656,705 trades.

## Results (medians over 15 runs per configuration, nanoseconds)
| | Baseline | Final | Change | Ranges |
|---|---|---|---|---|
| ops/s (incl. timing overhead) | 7,602,142 | 9,606,964 | +26% | 5.72-8.47 M vs 8.83-11.13 M |
| p50 | 89 | 61 | -31.5% | 83-100 vs 59-66 (no overlap) |
| p95 | 247 | 201 | -18.6% | 209-415 vs 144-251 (overlap) |
| p99 | 377 | 376 | no difference | 310-679 vs 233-436 (overlap) |
| p99.9 | 655 | 690 | no difference | 538-1,575 vs 467-746 (overlap) |
| max | 1,685,684 | 223,358 | -87% | 1.14-4.16 ms vs 0.07-0.83 ms (no overlap) |
| page faults per run | 0 | 3,936 | | |

Per batch (the session drifted: baseline throughput rose from 6.1 M to 8.2 M ops/s between batch 1 and batch 3):
| Batch | ops/s change | p50 change | p99 change | p99.9 change |
|---|---|---|---|---|
| 1 | +49% | -37% | -25% | -48% |
| 2 | +44% | -34% | -32% | -22% |
| 3 | +12% | -27% | +15% | +18% |

## What the data supports
- The median operation is about 30% faster and throughput about 26% higher. The p50 gap holds in every batch, with no range overlap.
- The worst-case latency dropped by about 87% (1.7 ms to 0.22 ms median max). This agrees with Experiment 002,
  where the hint removed rehash pauses (max about 6x lower). This summary did not isolate that cause.
- p99 and p99.9 are not shown to differ over the whole session. In batch 3 the final configuration is worse at
  p99 and p99.9 than the baseline, in batch 2 better, so the sign of the tail effect is not established.
- The size of the throughput gain depends on the batch (+12% to +49%) because the baseline's speed drifted.

## Which experiment contributed what
Measured separately in their own sessions; the effects are not additive and were not measured as a chain here.
| Experiment | Change | Result in its own session |
|---|---|---|
| 002 | index capacity hint | run time -24% (mixed workload), max about 6x lower |
| 003 | reused trade buffer | run time -16.6%, p50 -9% |
| 005 | `std::pmr` pool | refuted: run time +27.8% (slower) |
| 006 | free-list pool | run time -25%, p50 -16%, but p99.9 +90% |
| 006b | chunk page pre-touch | p99.9 regression removed (page faults 3,936 per run vs 0 for malloc) |

## Limitations
- One synthetic workload (seed 42), one machine (WSL2, no CPU pinning), one session; the session drifted.
- Tail percentiles (p99, p99.9) are not distinguishable between the configurations here.
- The final configuration takes 3,936 page faults per run during order processing (moved into the chunk-allocating
  operations, not removed); a long-running system would pre-size the pool at startup (not done).
- No real market data was used for these numbers.
- Memory use was not measured (the pool never returns memory until destroyed).

## Claims supported by this report
- On the synthetic mixed workload, median per-operation latency fell from 89 ns to 61 ns (-31.5%) and worst-case
  latency from 1.7 ms to 0.22 ms (-87%), with identical trade counts (656,705) in every run.
- Not supported: any tail (p99, p99.9) improvement, or any claim about real market data.
