# Phase 7 benchmark: journal append latency by sync policy

## Question
What does each sync policy cost per append, on this machine?

## Method
i5-1334U, WSL2 (kernel 6.18.58.1), ext4 home directory, g++ 13.3.0, Release build. Tool: `apex_journal_bench`, 22-byte payloads
(38-byte records). 3 alternating batches of 5 measured runs per mode plus one discarded warm-up run per invocation, so 15 runs per mode.
Load average at start: 1.73 1.58 0.91 (the machine was not idle). Each latency sample includes about 25 ns of clock overhead.
Raw output: `docs/benchmarks/raw/journal-latency.txt`.
- buffered: `write()` per append, no fsync. 1,000,000 appends per run.
- batch100: `write()` per append, `fdatasync()` after every 100 appends. 200,000 appends per run. Latency samples exclude the
  sync call; throughput is wall-clock and includes it.
- durable: `fdatasync()` after every append. 20,000 appends per run.

## Results (medians over 15 runs; range in parentheses)
| | buffered | batch100 | durable |
|---|---|---|---|
| appends/s | 2,739,564 (2.67-2.83 M) | 110,248 (100.7-118.4 k) | 1,414 (879-1,482) |
| p50 | 331 ns (316-339) | 575 ns (570-590) | 659 us (640-791) |
| p95 | 357 ns (343-368) | 1,102 ns (855-1,190) | 804 us (762 us-1.44 ms) |
| p99 | 1,121 ns (1,089-1,148) | 4,191 ns (4,024-5,111) | 1.58 ms (0.96-18.7 ms) |
| p99.9 | 2,106 ns (2,071-2,187) | 7,996 ns (6,717-14,192) | 4.42 ms (1.86-23.5 ms) |
| max | 214 us (0.12-0.89 ms) | 137 us (0.07-0.52 ms) | 10.0 ms (5.8-35.5 ms) |

## What the data supports
- Throughput differs by orders of magnitude and the ranges do not overlap: buffered about 25x batch100, batch100 about 78x durable
  (medians).
- A durable append costs about 0.66 ms at the median, which is the cost of one `fdatasync()` on this setup. Batching 100 appends per sync
  gives about 78x the durable throughput.
- Durable tail latency is unstable. One run in batch 3 had p99 of 18.7 ms and 879 appends/s; batch 3 durable runs were generally slower than batches 1 and 2.
- Per-append latency in batch100 (p50 575 ns) is higher than in buffered (331 ns) even though the sync time is excluded. The cause is not
  established by this experiment.

## Limitations
- WSL2 runs on a virtualized disk. The `fdatasync` costs here may not match native Linux or real server storage, and this experiment does not show
  that data reached physical media.
- One machine, one payload size, one session, not idle (load 1.73 at start), no CPU pinning.
- Different append counts per mode, so file sizes differ (about 38 MB, 7.6 MB, 0.76 MB per run).
- Single-threaded writer, no concurrent load, no real command stream; payload content is not representative.
- The batch100 latency samples exclude the sync call by design, so they understate the cost to a client waiting for durability.

## Claims supported
- On this machine, buffered appends sustain about 2.7 M/s, batch-100 sync about 110 k/s, per-append sync about 1.4 k/s.
- Not supported: absolute durability cost on real hardware, any claim about power-failure behavior.
