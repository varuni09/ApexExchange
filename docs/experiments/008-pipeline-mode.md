# Experiment 008: journal pipeline mode vs group-commit mode (epoll server)

## Question
Does moving append + fdatasync onto a dedicated journal thread (`--pipeline`) beat the server thread doing
one fdatasync per read cycle (`--group-commit`), at different client pipelining depths?

## Hypothesis (written before the run)
Pipeline mode overlaps disk sync with network I/O, so it should win at every window size.

## Setup
- Machine: 13th Gen Intel Core i5-1334U (12 logical CPUs), 7.6 GiB RAM, WSL2 (Linux 6.18.58.1-microsoft-standard-WSL2)
- Compiler: g++ 13.3.0, CMAKE_BUILD_TYPE=Release
- Server: `apex_exchange_server 0 <journal> {--group-commit | --pipeline}`, fresh server and fresh journal per run, journal in /tmp
- Client: `apex_pipeline_client <port> <commands> 42 <window>`; sends a window in one send(), waits for every ack and trade of
  that window. Window latency = first send to last reply.
- Commands: 20,000 at window 1, 200,000 at windows 64 and 1024. Seed 42. 3 repetitions per cell, no warm-up run.
- Raw data: `docs/experiments/008-pipeline-mode-raw.txt`
- Correctness check: the client compares the trade count to an in-process OrderBook run. Counts match in all 18 runs
  (14,461 trades at window 1; 147,015 at windows 64 and 1024).

## Results (median of 3 runs; raw ranges in the raw file)
| Window | Mode | cmds/s | window p50 | window p99 |
|---|---|---|---|---|
| 1 | group-commit | 500 | 2.02 ms | 5.07 ms |
| 1 | pipeline | 745 | 1.06 ms | 3.29 ms |
| 64 | group-commit | 33,365 | 1.86 ms | 3.08 ms |
| 64 | pipeline | 55,284 | 1.07 ms | 2.64 ms |
| 1024 | group-commit | 341,746 | 2.79 ms | 4.33 ms |
| 1024 | pipeline | 208,515 | 4.63 ms | 8.31 ms |

Pipeline / group-commit throughput: 1.49x at window 1, 1.66x at window 64, 0.61x at window 1024.

## Findings
1. At small windows pipeline mode is faster (about 1.5x to 1.7x) with lower p50 latency. Hypothesis holds there.
2. At window 1024 pipeline mode is slower, about 39% lower throughput and about 1.9x higher p99. Hypothesis fails there.
3. The sync cost dominates small windows: window-1 latency is about 1 to 2 ms, which is the fdatasync, not the engine.

## Candidate explanations for finding 2 (NOT yet tested)
- The journal thread caps a batch at 256 commands (kMaxBatch), so a 1024-command window needs at least 4 fdatasync calls
  where group-commit does about 1 per read cycle. More syncs per command.
- Acks are held in a FIFO and copied (one heap-allocated vector per frame group) before release; group-commit mode writes
  straight into the connection buffer.
- While acks are pending the server polls epoll with timeout 0 (busy loop), which may compete with the journal thread for
  CPU or memory bandwidth.
- The client decodes with an allocating FrameDecoder and may itself limit throughput at large windows (noted in the client source).
The follow-up section below measures the first one. The rest need separate experiments.

## Limits and sources of error
- Only 3 repetitions per cell; group-commit window 64 varies 33,004 to 41,755 cmds/s. No confidence intervals.
- WSL2 on a laptop CPU: no CPU pinning, no frequency control, other processes running. fdatasync cost depends on the
  virtual disk layer and is not representative of a bare-metal NVMe server.
- Client and server share the machine and the CPU.
- Localhost TCP only. No packet loss, no real NIC.
- One workload (seeded random mix with about 73% of commands producing trades).
- Latency is window-level (first send to last reply), not per-command.
- kill -9 tests (`scripts/kill9_server_test.sh`) show write-before-ack ordering, not power-loss durability, because the OS
  page cache survives kill -9.

## Follow-up measurement (window 1024, pipeline mode, one run)
pipeline: durable=200000 syncs=801 failed=0
Average commands per fdatasync: 249.7 (batch cap 256)


## Revision (5-repetition rerun)
The earlier "correction" calling the window 1 and 64 results unconfirmed over-weighted one outlier session. The rerun (docs/experiments/008-009-rerun.md) reproduces the window 64 advantage (1.37x, non-overlapping ranges); the window 1 advantage is likely but not established (1.18x, overlapping ranges).
