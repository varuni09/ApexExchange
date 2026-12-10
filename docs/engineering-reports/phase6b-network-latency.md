# Phase 6b: round-trip latency over TCP vs engine-only latency

## Question
How much of a client's round-trip time on localhost is the matching engine, and how much is everything else?

## Method
i5-1334U, WSL2 (kernel 6.18.58.1), ext4, g++ 13.3.0, Release. Load average at start: 0.19 0.35 0.67.
Tool: `apex_trading_client` against a fresh `apex_exchange_server` for every run (server restarted, empty book, empty journal).
100,000 commands per run (limit and market orders plus cancels, seed 42). 3 batches x 5 measured runs, each batch preceded by one
discarded warm-up run, so 15 runs.
- rtt: closed loop. Send one command, wait for the ack and all of its trade frames, then send the next. Frames are prebuilt, so frame
  construction is not timed.
- engine: the same command stream run in the client process on an in-process `OrderBook` (no network, no journal), timed per operation.
- The server journals each command with `write()` before applying it (Buffered, no fsync). TCP_NODELAY on both sides.
- Each sample includes about 25 ns of clock overhead.
- Every run checks that the trade count over the network equals the local count (72,942 in all runs).
Raw output: `docs/benchmarks/raw/network-latency.txt`.

## Results (medians over 15 runs; range in parentheses)
| | Round trip (TCP) | Engine only (in process) |
|---|---|---|
| p50 | 31.9 us (31.7-32.6) | 63 ns (62-64) |
| p95 | 35.4 us (34.8-75.2) | not recorded |
| p99 | 58.7 us (54.2-157.2) | 227 ns (217-253) |
| p99.9 | 153.9 us (121.3-779.2) | not recorded |
| max | 1.36 ms (0.60-4.87 ms) | 60 us (13-477 us) |
| commands/s (closed loop) | 30,041 (23,902-30,535) | |

## What the data supports
- The median round trip is about 32 us; the engine-only median on the same stream is 63 ns. The engine's share of the median round
  trip is about 0.2% (a ratio of roughly 500x).
- The round-trip median is stable (all 15 runs within 31.7-32.6 us). The tail is not: p95 ranged 34.8-75.2 us and p99 54-157 us, with the worst
  runs in batch 3 (run 1 also had the lowest throughput, 23.9 k/s).
- Single-client closed-loop throughput is about 30 k commands/s, which is simply 1 / round-trip time. It says nothing about the
  server's capacity under load.
- The network path produced the same trade count as the local engine in every run (72,942).

## What this does not show
- Where the other ~32 us goes. It includes the journal `write()`, two process context switches on WSL2, loopback TCP and epoll
  wake-ups, but this experiment did not separate them.
- Any server-side processing time. The engine column is measured in the client process, not inside the server.
- Throughput under concurrent or pipelined load (the client keeps one command in flight).

## Limitations
- One machine, WSL2 virtualized networking and scheduling, no CPU pinning for server or client, one workload (seed 42), one session.
- Localhost only: no real network latency, packet loss or reordering.
- Engine percentiles p95 and p99.9 were not recorded by the tool.
- Not comparable with the Phase 5 numbers: different command mix (cancels included) and a different tool.

## Claims supported
- On this machine, a single-client round trip over localhost TCP to the journaled server has a median of about 32 us, of which the
  matching engine accounts for about 63 ns.
- Not supported: any statement about production latency, or about what fraction of the 32 us is due to the journal, TCP or scheduling.
