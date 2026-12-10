# Experiment 005 — Does a pooled allocator remove the cost of node allocations?

## Question
Experiment 004 showed the book makes 1.094 allocations per operation after the trade
vector is gone: list node 0.429, hash node 0.429, map node 0.236. If all of them cost as much
as the trade-vector allocations did (15.4 ns per allocate-and-free pair), removing them
would save about 17 ns of a 49.4 ns operation (34%). That equal-cost assumption was never
tested. This experiment tests it with the smallest code change: a pooled allocator for all
three node types (list, hash, map).

## Change (to be implemented after these hypotheses)
The three containers use a `std::pmr` allocator backed by one
`std::pmr::unsynchronized_pool_resource` owned by the book. Matching logic is untouched.
The original (malloc-based) book stays available as the baseline for the comparison.
Correctness: the differential test against the reference engine, plus `check_invariants()`.

## Hypotheses

*Provenance: the hypotheses below were written by the assistant, at the author's request,
before any pooled-allocator code was written or measured. They are predictions from the
measured results of Experiments 002-004, not from any measurement of this change.*

**H1: run time, pooled vs current** (Google Benchmark, idle machine, both with hint 100,000).
Prediction: 17% faster (range 8% to 28%). Confidence: 55%.
Reasoning: the 34% ceiling assumes node allocations cost 15.4 ns per pair. A pool replaces
the malloc/free call with a free-list pop and push, roughly 3-5 ns including the virtual call
that `std::pmr` adds, so about 11 ns of the 15 ns per pair should disappear: 1.094 x 11 =
12 ns, or about 24% of 49.4 ns. I shade that down to 17% because the nodes live for many
operations and are freed from scattered memory, so the free side may cost more than the
trade-vector pairs did and the pool cannot remove the cache misses on touching them.

**H2: what would mean "allocation is not the main cost".**
If the gain is below 5% (about five times the 1% run-to-run noise), I conclude the time is
going to pointer chasing and cache misses through the list, map and hash nodes, not to
`malloc`. The next tool would then be `perf` (cache-miss counters), and the next design change
would be a flat layout (array-based price levels, flat hash index), not a better allocator.

**H3: latency percentiles** (latency tool, 10 runs per variant, median across runs).
p50 improves 5-12%, p99 improves 8-18%, max unchanged (the max is OS noise, not allocation).
Confidence: 45% for the p50/p99 ranges, 70% for "max unchanged".

**H4: ways the pooled version could be slower or no better.**
Probability that the pooled version is not at least 3% faster: 20%.
Possible causes: the virtual call on every allocation, pool chunks being requested from the
system in growing sizes (page faults on first touch), and the pool never giving memory back
until the book is destroyed.

**H5: memory.**
Bytes requested stay the same, but total memory use may rise slightly because the pool rounds
up and keeps freed nodes. Confidence: 60% that peak memory is within 20% of the current version.

## Method
- Same machine and settings as Experiment 003 (i5-1334U, WSL2, g++ 13.3, Release), hint 100,000.
- Google Benchmark with `--benchmark_repetitions=10 --benchmark_enable_random_interleaving=true`,
  on an idle machine (load average near 0). Sessions with CV above 5% are discarded and re-run.
- Latency tool: 10 runs per variant, alternating current, pooled, current, pooled.
- A difference counts as established only when the run ranges do not overlap and the CV is small.
- Allocation counts re-checked with `apex_alloc_count` (the pooled version should make almost
  no calls to `operator new` per operation: only pool chunk requests).

## Results
(to be filled after measuring)

## Were the hypotheses right?
(to be filled after measuring)

## Conclusion and next step
(to be filled after measuring)

## Limitations
(to be filled after measuring)
