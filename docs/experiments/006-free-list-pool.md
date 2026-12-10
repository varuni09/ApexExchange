# Experiment 006 — Non-virtual fixed-size free-list pool

## Background
Experiment 005 showed the `std::pmr` pool was ~28% slower than malloc.
Untested suspects: virtual dispatch, chunk growth, locality.

## Change
(to be written when implemented)

## Hypotheses
*Provenance: written before any benchmark of this change was run.*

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
