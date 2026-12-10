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
