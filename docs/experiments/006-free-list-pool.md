# Experiment 006 — Non-virtual fixed-size free-list pool

## Background
Experiment 005 showed the `std::pmr` pool was ~28% slower than malloc.
Untested suspects: virtual dispatch, chunk growth, locality.

## Change
New policy `FreeListNodes` (`include/apex/memory/free_list_nodes.hpp`): non-virtual, one intrusive free list
per 16-byte size class (up to 256 bytes), blocks carved from 256 KiB chunks with a bump pointer, memory returned
only when the book is destroyed. Larger requests (the hash bucket array) go to operator new.
Correctness: 9 new unit tests, and the book is compared with the standard book on 40 random seeds.

## Hypotheses
*Provenance: hypotheses written before any benchmark of this change was run. The assistant ran only
correctness tests (ASan + UBSan) and an allocation-call count (standard ~109,500 operator new calls over
100k operations, pmr 15, free-list 4), no timing measurements.*

**H1: run time, free-list pool vs standard malloc** (Google Benchmark, 10 interleaved reps).
Prediction: within -5% to +10% of standard (no large gain). Confidence: 40%.
Reasoning: glibc's thread cache already makes small alloc/free cheap, and 005 showed the pmr pool
cost about 13 ns more per operation. Removing the virtual call and growth logic should help, but
nodes still live in scattered memory.
**H2: latency percentiles.** p50 improves 0-10% and p99/p99.9 improve more than p50, because the
pool avoids malloc slow paths. Confidence: 35%.
**H3: what would show the allocator is not the bottleneck.** If 006 is still slower than malloc, or
within 5% either way, the cost is locality (nodes spread across the pool) or the container nodes
(`std::map`, `std::list`) allocating outside the pool.

## Method
Same machine, Release, same seed 42, same benchmark (`BM_Nodes_*`) and latency harness.
Differential test against the reference engine must pass before benchmarking.
10 interleaved repetitions; latency order 0,1,0,1.

## Results
Machine and build as in Baseline 1 (i5-1334U, WSL2, g++ 13.3, Release). Load average at the start of the
Google Benchmark session: 0.69 (above the 0.5 target; every CV was under 1.2%, so the session is valid under
the rule in Method). Latency session load average at start: 0.25. Raw output: `docs/benchmarks/raw/`.

### Google Benchmark (10 interleaved repetitions, 100,000 ops, three variants in one session)
| Variant | Time (median) | Items/s (median) | CV (time) |
|---|---|---|---|
| standard (malloc) | 4.84 ms | 20.57 M | 1.12% |
| pooled (`std::pmr`) | 6.25 ms | 16.00 M | 0.92% |
| free-list pool | 3.63 ms | 27.48 M | 0.90% |

Free-list vs malloc: **run time -25.0%, throughput +33.6%**, about 12 ns saved per operation (48.4 vs 36.3 ns).
The difference is about 22 times the standard deviation of the malloc runs (0.054 ms). Free-list vs pmr:
-41.9% run time. Reproducibility: malloc 4.84 ms here vs 4.71 ms in Experiment 005 (2.8% apart), pmr 6.25 vs 6.02 ms
(3.8% apart). The individual free-list repetitions were not reviewed, only the aggregates.

### Latency tool (`apex_latency_bench 1000000 5 42 100000 1 <0|2>`, batches ordered malloc, free-list x3)
Clean batches 2 and 3 (10 runs per variant), medians:
| | p50 | p95 | p99 | p99.9 | ops/s |
|---|---|---|---|---|---|
| malloc | 71 | 188.5 | 299.5 | 552 | 9,882,745 |
| free-list | 59.5 | 155.5 | 260.5 | 1,046 | 10,832,993 |
| change | -16.2% | -17.5% | -13.0% | **+89.5%** | +9.6% |

Run ranges, clean batches: p50 malloc 69-72 vs free-list 59-60 (no overlap); p95 173-206 vs 146-165 (no overlap);
p99 264-343 vs 237-282 (overlap); p99.9 497-605 vs 1,022-1,080 (no overlap, free-list slower).
Batch 1 (first malloc and first free-list batch) was degraded by machine noise (malloc ops/s fell to 7.6 M,
p99.9 up to 1,663) and is not used for the table. It shows the same direction at p50 (-16%) and a smaller p99.9
gap (1,185 vs 1,064). An earlier session (`latency006.txt`, load average 0.69 at start) showed the same
pattern in its first batch: p50 -15%, p99.9 +86% (1,082-1,101 vs 519-678). The second batch of that session was
noisy for both variants and is not used.
ops/s differ by only +9.6% because the tool adds about 25 ns of clock overhead per operation to both sides.
Implied saving per operation: 101.2 vs 92.3 ns, about 9 ns (Google Benchmark: about 12 ns).

## Were the hypotheses right?
- **H1: refuted.** Predicted within -5% to +10% of malloc (no large gain), confidence 40%; measured -25.0%.
  The pool is faster by far more than predicted.
- **H2: partly wrong.** p50 improved by 16%, more than the predicted 0-10%. The prediction that p99 and p99.9
  would improve more than p50 failed: p99 improved by 13%, a little less than p50, and p99.9 got
  about 90% worse.
- **H3: not triggered.** It described what to conclude if the pool were slower than or within 5% of malloc.
  It was 25% faster, so this note draws no conclusion from H3.

Unpredicted result: p99.9 is about 90% worse and the effect is consistent across batches.

## Conclusion
The free-list pool is a real gain for typical operations (-25% run time, -16% p50) and the first allocator
change in this project to beat malloc on throughput. In Experiment 005 the `std::pmr` pool was 28% slower than
malloc; here a non-virtual free-list pool on the same workload is 25% faster. Which of the differences between
the two pools causes that (virtual dispatch, size-class lookup, chunk handling, bump allocation) was not
measured. The p99.9 regression is a real cost for a latency-focused project and was not predicted.

Untested explanation for the tail: the pool requests 256 KiB chunks from `operator new`. That is above glibc's
mmap threshold, so each run's chunks may be fresh mappings whose pages are touched for the first time during the
timed region (page faults), while malloc reuses heap pages touched by earlier runs. This would show up as
slow operations at p99.9. Next: Experiment 006b, touch each chunk's pages when the chunk is allocated and
re-measure p99.9.
Decision: `FreeListOrderBook` stays an opt-in variant; the default is not changed until the tail is understood.

## Limitations
- One workload, one machine (WSL2, no CPU pinning), one seed (42).
- Google Benchmark session started at load average 0.69; the latency session needed one batch discarded for noise.
- Individual free-list Google Benchmark repetitions were not reviewed; ranges are not reported for them.
- No hardware counters, no page-fault counts, so the p99.9 explanation is a hypothesis.
- Pool memory is never returned until the book is destroyed; peak memory was not measured.

## Update
The p99.9 regression was explained and removed in Experiment 006b (`006b-chunk-pretouch.md`): it was page faults
on first touch of the pool's chunks.
