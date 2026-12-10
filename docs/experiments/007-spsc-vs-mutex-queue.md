# Experiment 007: SPSC lock-free ring vs bounded mutex+condvar queue

## Hypothesis
A cache-line-padded SPSC ring (acquire/release atomics, cached opposite index) has much higher throughput
and much lower hand-off latency than a bounded mutex + condition-variable queue of the same capacity,
because it avoids lock acquisition and kernel sleep/wake (futex) on the hot path.

## Setup
- Code: `include/apex/concurrency/spsc_queue.hpp`, `apps/queue_bench/main.cpp`, `scripts/queue_bench.sh`.
- Raw output: `docs/benchmarks/raw/queue-bench.txt`.
- Both queues: capacity 1024, uint64_t items. SPSC producers/consumers spin with `pause`; the mutex queue blocks on condvars.
- Throughput: 10,000,000 items producer -> consumer, checksum verified. Pingpong: 200,000 round trips, one-way latency = RTT / 2, echo verified.
- Pinning: "pinned" = CPUs 0 and 2; "unpinned" = OS-scheduled.
- 3 batches x (1 discarded warmup + 5 measured runs) = 15 measured runs per cell. Statistic: median across runs.
- Machine: i5-1334U (12 logical CPUs), 7.6 GiB RAM, WSL2 kernel 6.18.58.1, g++ 13.3.0, CMAKE_BUILD_TYPE=Release, load average 0.24 at start.

## Results (medians of 15 runs)
| queue | test | pinning | median | min-max (first value) |
|---|---|---|---|---|
| spsc | throughput | pinned | 99.8M items/s | 52.2M-140.0M |
| spsc | throughput | unpinned | 129.2M items/s | 67.4M-152.6M |
| mutex | throughput | pinned | 5.44M items/s | 4.03M-6.43M |
| mutex | throughput | unpinned | 5.65M items/s | 3.95M-5.94M |

One-way latency, median of per-run percentiles:
| queue | pinning | p50 | p99 | p99.9 | median of per-run max |
|---|---|---|---|---|---|
| spsc | pinned | 118 ns | 335 ns | 1.28 us | 160 us |
| spsc | unpinned | 47 ns | 309 ns | 1.22 us | 174 us |
| mutex | pinned | 15.5 us | 27.6 us | 75.1 us | 1.60 ms |
| mutex | unpinned | 15.4 us | 25.2 us | 57.6 us | 1.46 ms |

## Findings
- Hypothesis supported. SPSC throughput is about 18-23x the mutex queue; one-way p50 latency is about 130-330x lower; p99 about 80x lower.
- SPSC per-run p50 is bimodal: about 40-50 ns in some runs and about 120-135 ns in others (pinned: 7 low / 8 high; unpinned: 9 low / 6 high). Pinning did not remove this. The cause was not isolated; likely vCPU placement under WSL2.
- Mutex one-way p50 is about 15 us in every run, consistent with a futex wake and context switch per hand-off.

## Limitations
- WSL2: virtualized CPU topology (reported 6 cores x 2 threads on a 2P+8E chip), so it is unknown whether CPUs 0 and 2 are different physical cores. Scheduler noise inflates max latencies.
- Throughput varies widely between runs (SPSC 52M-140M in one cell). Quote the ratio as a range.
- SPSC spins and keeps two cores at 100% CPU; the mutex queue sleeps. CPU cost is not measured.
- Hardware counters (cache misses, branch misses) were not collected: `perf` unavailable.
- One mutex-queue design, one payload type (8 bytes), one capacity. No batching, no spin-then-block mutex variant.
- Correctness of the SPSC queue is tested (ASan/UBSan/TSan, 1M-item two-thread stress), but weak-memory hardware (ARM) was not tested.

Build flags (CMAKE_CXX_FLAGS_RELEASE): -O3 -DNDEBUG
