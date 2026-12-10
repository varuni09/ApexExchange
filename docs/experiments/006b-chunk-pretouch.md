# Experiment 006b — Is the free-list pool's p99.9 regression page faults?

## Question
Experiment 006: the free-list pool is 25% faster than malloc but its p99.9 is about 90% worse
(~1,050 ns vs ~550 ns, no overlap across clean batches). Untested explanation: the pool requests 256 KiB
chunks from `operator new` (above glibc's mmap threshold), so each run touches fresh pages for the first time
inside the timed region, while malloc reuses heap pages touched in earlier runs.

## Change
1. Diagnostic only: the latency tool prints `minflt=` (minor page faults during the timed loop) per run.
2. Intervention: `FreeListTouchedOrderBook` writes one byte per 4 KiB page of every new chunk when the
   chunk is allocated. This does not remove any faults; it moves them into the one operation that allocates
   the chunk, instead of spreading them over many operations.
   Latency tool mode 3. Google Benchmark `BM_Nodes_FreeListTouched`.

## Hypotheses
*Provenance: written by the assistant before any measurement of this change. Only correctness tests
(ASan + UBSan) were run; the fault counter could not be validated in the assistant's environment.*

**H1 (diagnosis): free-list runs fault far more than malloc runs.** Predicted `minflt` per run:
free-list at least 1,000, malloc under 200. Confidence 55%. (About 1,000 slow operations are needed to
move p99.9, and one fault is roughly 1 us.) If free-list `minflt` is low (under 300), page faults are not
the cause of the p99.9 gap and the tail comes from something else (candidate: poor locality from the
LIFO free list reusing recently freed blocks scattered across the pool).

**H2 (intervention): pre-touch brings p99.9 down.** Free-list-touched p99.9 within 20% of malloc's
(about 660 ns or less, from about 1,050). Confidence 45%. `minflt` stays about the same (within 10%): the faults
are moved, not removed.

**H3: p50 unchanged and max not meaningfully worse.** p50 within 3% of the plain free-list pool. Max
latency within run-to-run noise, since a chunk-allocating operation absorbs only about 64 faults (tens of
microseconds). Confidence 55%.

**H4: Google Benchmark unchanged.** `BM_Nodes_FreeListTouched` within 5% of `BM_Nodes_FreeList` (the pool
still grows inside the timed region in both). Confidence 50%.

## Method
Same machine, Release, seed 42, hint 100,000, reused trade buffer. Only run when the load average is under 0.5.
Google Benchmark: 4 variants, 10 interleaved repetitions. Latency: `apex_latency_bench 1000000 5 42 100000 1 <mode>`
in the order 0 2 3 0 2 3 0 2 3 (9 batches, 15 runs per mode). A difference counts only when the run ranges do not overlap.

## Results
Same machine and build as Experiment 006. Load average at the start: 0.18. All Google Benchmark CVs were
under 2.4%. Raw output: `docs/benchmarks/raw/bench006b.txt` and `latency006c.txt`. A separate earlier
session replicating Experiment 006 is in `bench006-replication.txt` and `latency006-replication.txt`.
The page-fault counter was checked first with a program that touches 100 MB one page at a time
(25,602 faults reported, expected about 25,600). A first version of that check was wrongly optimised away by the
compiler and printed 0; it was replaced.

### Page faults per run (`minflt`, timed loop only, 1,000,000 operations)
| Variant | Faults per run |
|---|---|
| malloc | 0 (all 15 runs) |
| free-list pool | 3,936 (all 15 runs) |
| free-list pool, pages pre-touched | 3,936 (all 15 runs) |
The free-list pool first-touches about 15.4 MiB per run (3,936 pages of 4 KiB); malloc touches none inside the timed loop.

### Latency tool (9 interleaved batches, order 0 2 3 x3; 15 runs per variant, medians in ns)
| | p50 | p95 | p99 | p99.9 | max | ops/s |
|---|---|---|---|---|---|---|
| malloc | 73 | 196 | 311 | 575 | 207,832 | 9,543,561 |
| free-list | 61 | 166 | 285 | 1,122 | 181,941 | 10,388,973 |
| free-list, pre-touched | 61 | 161 | 265 | 516 | 197,711 | 10,502,764 |

Run ranges for p99.9: malloc 529-895, free-list 1,097-1,277, pre-touched 458-612. Pre-touched vs free-list:
-54% (no overlap). Pre-touched vs malloc: -10% (ranges overlap, so no claim of a difference). The first batch of
malloc and free-list runs was disturbed (malloc run 3: 8.0 M ops/s, p99.9 895); restricting to the other 10 runs
per variant gives the same picture (p99.9: 556 / 1,110 / 522.5; p50: 72.5 / 61 / 61). The max column is dominated
by outliers (ranges 58,085 to 1,228,351) and cannot separate the variants.

### Google Benchmark (10 interleaved repetitions, 100,000 ops)
| Variant | Time (median) | Items/s (median) | CV |
|---|---|---|---|
| standard (malloc) | 4.75 ms | 21.00 M | 1.16% |
| pooled (`std::pmr`) | 6.18 ms | 16.19 M | 1.34% |
| free-list pool | 3.63 ms | 27.53 M | 1.77% |
| free-list pool, pages pre-touched | 3.63 ms | 27.54 M | 2.38% |
Free-list vs malloc: -23.6% run time, +31.1% throughput (Experiment 006 measured -25.0%).

## Were the hypotheses right?
- **H1: supported.** Free-list runs took 3,936 faults each against 0 for malloc (predicted at least 1,000
  and under 200).
- **H2: supported.** Pre-touched p99.9 was 516 ns against malloc's 575 (predicted within 20%, about 660 or
  less) and down 54% from 1,122. The fault count stayed at 3,936 (predicted within 10%): the faults were moved,
  not removed.
- **H3: supported.** p50 unchanged (61 vs 61 ns). Max latency was not measurably worse (197,711 vs 181,941 ns
  medians, ranges overlapping heavily); max is too noisy here to detect an effect of about 60 chunk-allocating
  operations.
- **H4: supported.** Pre-touched and plain free-list both measured 3.63 ms.

## Conclusion
The p99.9 regression found in Experiment 006 was the first-touch page faults of the pool's chunks: the faults
happen in the timed loop, about 3,936 of them per run, spread over many operations. Touching each chunk's pages at
allocation time concentrates them in the roughly 60 operations that allocate a chunk and removes the p99.9 penalty,
without changing throughput. The pre-touched free-list pool is faster than malloc at p50, p95 and p99, has a p99.9
that is not distinguishable from malloc's, and has 31% higher throughput on the benchmark.
What this does not show: the faults still occur during order processing. The operations that allocate a chunk
absorb them (each touches 64 pages) and that cost would appear at percentiles above p99.9 and in the max; the max
here is too noisy to measure it. A production design would pre-size and pre-touch the pool before the first order.
That is a candidate Experiment 007.
Why malloc has no faults in the timed loop was not investigated (consistent with it reusing heap memory that
earlier runs already touched).

## Limitations
- One synthetic workload, one machine (WSL2, no CPU pinning), one seed; no real-market data.
- Percentiles above p99.9 and the max were not measured meaningfully, so the cost of chunk-allocating operations is unquantified.
- The latency tool restarts the pool for every run, so the faults it counts include the whole pool growth; a
  long-running exchange would fault only while the book grows.
- The warm-up run is not counted; malloc's 0 faults may depend on that warm-up.
