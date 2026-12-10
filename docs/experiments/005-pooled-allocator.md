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
Measured on the machine described in Method (i5-1334U, WSL2, g++ 13.3, Release), idle
(load average 0.26 at the start). One session: benchmark first, then the latency tool.

### Google Benchmark (`BM_Nodes_Standard` vs `BM_Nodes_Pooled`, 10 interleaved repetitions each)
| Variant | Time per 100,000 ops (median) | Items/s (median) | CV (time) |
|---|---|---|---|
| standard (malloc) | 4.71 ms | 21.26 M | 1.91% |
| pooled (`std::pmr` pool) | 6.02 ms | 16.63 M | 1.71% |

Change: **run time +27.8% (slower), throughput -21.8%.** Means: 4.71 ms vs 6.05 ms (+28.5%).
Per operation: 47.1 ns vs 60.2 ns, about 13 ns slower. Both CVs are under 2%, so the session is
valid under the Method rule (discard above 5%). The fastest pooled repetition (5.94 ms) is far
above the standard mean (4.71 ms, standard deviation 0.09 ms). Raw output: `docs/benchmarks/raw/bench005.txt`.

### Latency tool (10 runs per variant, batches ordered standard, pooled, standard, pooled)
| Median of 10 runs (ns) | p50 | p95 | p99 | p99.9 | ops/s |
|---|---|---|---|---|---|
| standard | 71 | 192 | 307 | 580 | 9,721,146 |
| pooled | 90 | 244.5 | 378 | 678.5 | 8,114,639 |
| change | +26.8% | +27.3% | +23.1% | +17.0% | -16.5% |

Run ranges: p50 standard 70-73 vs pooled 87-93 (no overlap); ops/s standard 9.04-10.17 M vs
pooled 7.60-8.66 M (no overlap). The p95, p99 and p99.9 ranges overlap, so the larger p50 and
throughput gaps are the firmer evidence. Every run produced 656,705 trades.
Ordering effect: pooled p50 was 87-89 in batch 2 and 91-93 in batch 4, while standard p50 was 71
in both batches. The pooled variant got slower during the session; the cause was not investigated.
It does not change the conclusion, since the pooled variant's best batch (87 ns) is above
the standard variant's worst p50 (73 ns). Raw output: `docs/benchmarks/raw/latency005.txt`.


## Were the hypotheses right?
- **H1: refuted, and in the opposite direction.** Predicted 17% faster (range 8% to 28%);
  measured 27.8% slower (Google Benchmark, CV under 2%). The reasoning assumed the pool would
  save about 12 ns per node alloc/free pair; the pool instead cost about 12 ns more per pair
  (13 ns per operation). The assumption that a free-list pop/push through `std::pmr` is cheaper
  than glibc's thread-cached malloc/free did not hold here.
- **H2: its trigger condition was met, but its conclusion is not established.** H2 said a gain
  below 5% would point to pointer chasing and cache misses, not `malloc`. The result is
  worse than "below 5%", so the trigger applies. However, a slowdown does not show that cache
  misses are the main cost; it shows the pool added cost. No counters were collected (`perf` was
  not available), so the pointer-chasing explanation remains untested.
- **H3: refuted.** Predicted p50 5-12% faster and p99 8-18% faster; measured p50 +26.8% and
  p99 +23.1% (slower). The "max unchanged" part held: max latency median was 151,890 ns (standard, range
  63,913-1,222,510) vs 137,566.5 ns (pooled, range 41,080-266,211). The ranges overlap almost
  entirely, so the max is dominated by outliers, not by the allocator.
- **H4: happened.** It gave a 20% probability that the pooled version would not be at least 3%
  faster. It was not faster at all. The listed causes (virtual call, chunk growth, memory never
  returned) are untested, so none can be named as the real cause.
- **H5: untested.** Peak memory was not measured.

Summary: the predictions were wrong on direction for H1 and H3. The 55% and 45% confidences were
too high, and the shared assumption (that `std::pmr` pool allocation would beat glibc malloc here)
was the error.

## Conclusion and next step
Keep standard allocation as the default. The `std::pmr` pool made this workload about 28%
slower in the Google Benchmark (CV under 2% on both sides), and the latency tool agrees in
direction (+17% to +27% across percentiles, -16.5% ops/s). That is about 13 ns more per operation.

The cause was not measured. Untested candidates: virtual dispatch through `memory_resource`,
pool chunk growth, lost locality, per-allocation bookkeeping. `perf` was not available in this
WSL2 setup, so no hardware counters were collected.

Next: Experiment 006, a non-virtual fixed-size free-list pool, to test whether the pool idea
itself or the `std::pmr` implementation is the problem.


## Limitations
- One workload, one machine (WSL2, no CPU pinning), one seed (42).
- One Google Benchmark session; latency figures are medians of 10 runs per variant.
- No allocation counts and no hardware counters (no `perf`), so the cause of the slowdown is unknown.
- The pooled variant drifted slower within the session (see Results).

