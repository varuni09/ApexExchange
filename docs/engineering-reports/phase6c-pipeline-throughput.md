# Phase 6c: pipelined throughput vs window size and journal sync policy

## Question
How does server throughput over localhost TCP change with the number of commands in flight (window), and what does journal syncing cost?

## Method
i5-1334U, WSL2 (kernel 6.18.58.1), ext4 home directory, g++ 13.3.0, Release. Load average at start: 1.50 1.25 0.91 (not idle).
Tool: `apex_pipeline_client` against a fresh `apex_exchange_server` for every run (empty book, empty journal), driven by
`scripts/pipeline_bench.sh`. The client sends a window of W commands in one `send()`, then reads until every ack and trade of that window has
arrived. Window latency = first send to last reply. Seed 42. 3 batches x 5 measured runs, one discarded warm-up per cell and batch, so 15 runs
per cell. Every run compares the network trade count with an in-process engine run.
- buffered: journal `write()` per command, no fsync. 100,000 commands per run.
- sync100: `fdatasync()` every 100 commands. 100,000 commands per run.
- sync1: `fdatasync()` after every command. 10,000 commands per run.
Raw output: `docs/benchmarks/raw/pipeline-throughput.txt`.
Journal format: v1 (before the header-CRC change).

## Results (medians over 15 runs; range in parentheses)
Commands per second:
| W | buffered | sync100 | sync1 |
|---|---|---|---|
| 1 | 29,590 (25.7k-31.0k) | 23,661 (7.8k-24.0k) | 1,217 (1.0k-1.36k) |
| 10 | 244,034 (231k-247k) | 74,914 (17.8k-78.7k) | 1,348 (1.15k-1.46k) |
| 100 | 947,295 (912k-976k) | 101,797 (77k-104k) | 1,355 (392-1,504) |
| 1000 | 1,451,352 (1.31M-1.50M) | 108,884 (88.5k-111.3k) | 1,408 (654-1,499) |

Window latency p50 (first send to last reply):
| W | buffered | sync100 | sync1 |
|---|---|---|---|
| 1 | 31.5 us | 31.6 us | 772 us |
| 10 | 39.5 us | 42.9 us | 7.21 ms |
| 100 | 100.8 us | 943 us | 70.9 ms |
| 1000 | 665 us | 8.83 ms | 711 ms |

## What the data supports
- Buffered throughput rises with window size (about 8x at W=10, 32x at W=100, 49x at W=1000 versus W=1), with diminishing returns.
  W=1 reproduces the Phase 6b closed-loop result (about 30 k/s).
- At W=1000 buffered reaches about 1.45 M commands/s. The client allocates when decoding, so this may be client-limited; not separated here.
- sync1 stays at about 1.2-1.4 k commands/s at every window size: one `fdatasync` per command (about 0.7 ms) cannot be hidden by pipelining.
- sync100 plateaus at about 100-109 k/s for W >= 100, roughly 13x below buffered at W=1000.
- sync100 tails are unstable (some runs at 7.8-17.8 k/s with window max of 60-95 ms); cause not established.

## Limitations
- WSL2 virtual disk: `fdatasync` costs may not match real hardware; this does not show data reached physical media.
- With `--sync-every N` (N > 1) acks are sent BEFORE the sync that covers them, so up to N-1 acknowledged commands can be lost on power failure.
- Window latency is per batch, not per command. p99 over 100 windows (W=1000) is noisy.
- sync1 uses 10,000 commands, other modes 100,000; compare rates only.
- One machine, not idle, no CPU pinning, one workload (seed 42), localhost, single client.

## Claims supported
- Single-client pipelined throughput: about 1.45 M cmds/s buffered (possibly client-limited), about 109 k/s sync every 100, about 1.4 k/s sync every command.
- Not supported: power-failure durability, the cause of the sync tail stalls, server-only capacity.
