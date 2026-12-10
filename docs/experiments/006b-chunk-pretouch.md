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
