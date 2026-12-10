# Phase 6c: pipelined throughput vs window size and journal sync policy

## Question
How does server throughput over localhost TCP change with the number of commands in flight (window), and what does journal syncing cost?

## Method
i5-1334U, WSL2 (kernel 6.18.58.1), ext4 home directory, g++ 13.3.0, Release. Load average at start: 1.50 1.25 0.91 (not idle).
Tool: `apex_pipeline_client` against a fresh `apex_exchange_server` for every run (empty book, empty journal), driven by
`scripts/pipeline_bench.sh`. The client sends a window of W commands in one `send()`, then reads until every ack and trade of that window has
arrived. Window latency = first send to last reply. Seed 42. 3 batches x 5 measured runs, one discarded warm-up per cell and batch, so 15 runs
per cell. Every run compares the network trade count with an in-process engine run.
- buffered: journal `write()` per command, no fsync. 100,000 commands per run (100 windows at W=1000).
- sync100: `fdatasync()` every 100 commands. 100,000 commands per run.
- sync1: `fdatasync()` after every command. 10,000 commands per run (10 windows at W=1000).
Raw output: `docs/benchmarks/raw/pipeline-throughput.txt`.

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
| 1 | 31.5 us (31.3-31.7) | 31.6 us (31.6-32.3) | 772 us (696-881) |
| 10 | 39.5 us (39.2-39.8) | 42.9 us (42.6-49.8) | 7.21 ms (6.68-8.32) |
| 100 | 100.8 us (100.1-101.3) | 943 us (903 us-1.17 ms) | 70.9 ms (65.3-226.7) |
| 1000 | 665 us (649-703) | 8.83 ms (8.42-9.47) | 711 ms (653-840) |

Window latency p99 (computed for buffered and sync100):
| W | buffered | sync100 |
|---|---|---|
| 1 | 76 us (57-115) | 725 us (512-789) |
| 10 | 80.7 us (71-95) | 1.05 ms (0.94-16.9 ms) |
| 100 | 182 us (149-233) | 1.84 ms (1.62-2.87 ms) |
| 1000 | 978 us (778 us-1.75 ms) | 17.4 ms (16.1-28.6 ms) |
sync1 window p99 is in the raw file and was not tabulated.

## What the data supports
- Buffered throughput rises with window size: about 8x at W=10, 32x at W=100 and 49x at W=1000 versus W=1 (medians), with diminishing returns
  (W=100 to W=1000 is only 1.5x). W=1 reproduces the Phase 6b closed-loop result (about 30 k/s, p50 about 32 us).
- At W=1000 the buffered path processes about 1.45 M commands/s. The client builds and decodes frames with allocation, so this number may be
  limited by the client rather than the server. This experiment did not separate them.
- sync1 is about 1.2-1.4 k commands/s at every window size. Pipelining does not help because the server calls `fdatasync()` per command,
  about 0.7 ms each at the median on this setup.
- sync100 plateaus at about 100-109 k/s for W >= 100, roughly 13x below buffered at W=1000. Syncing every 100 commands costs more than the
  matching work it covers.
- At W=1 sync100 is about 20% below buffered (23.7 k vs 29.6 k/s), consistent with one sync per 100 commands.
- The tail under sync100 is unstable: sync100 W=1 batch 1 had runs at 10.5 k and 7.8 k/s with max window latency of 62 and 94 ms, and
  sync100 W=10 batch 1 had two runs at 17.8 k and 23.4 k/s with p99 of about 16 ms. Cause not established (virtual disk stalls are a candidate).
- sync1 W=100 batch 3 had runs at 392 and 860 cmds/s, again unexplained. Medians are barely affected, ranges are.

## Limitations
- WSL2 virtual disk: `fdatasync` costs here may not match native Linux, and this does not show data reached physical media.
- Durability: with `--sync-every N` for N > 1, acks are sent BEFORE the sync that covers them, so up to N-1 acknowledged commands would be
  lost on power failure. Only sync1 is "ack after durable write". Group commit (sync once per batch of received frames, then ack) is not implemented.
- Window latency is per batch of W commands, not per command. p99 over 100 windows (W=1000) is essentially the second-largest sample;
  W=1000 sync1 has only 10 windows per run.
- sync1 uses 10,000 commands and a different trade count than the other modes; its throughput is comparable, its trade counts are not.
- One machine, not idle, no CPU pinning, one workload (seed 42), localhost only, single client.
- Throughput measured while the server journals with `write()` to the same disk; no concurrent load on the engine.

## Claims supported
- On this machine, single-client pipelined throughput with a buffered journal reaches about 1.45 M commands/s at a window of 1000 (possibly
  client-limited), versus about 109 k/s with sync every 100 commands and about 1.4 k/s with sync per command.
- Not supported: any statement about power-failure durability, the cause of the sync tail stalls, or server-only capacity.
