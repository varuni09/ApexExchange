# Roadmap

| Phase | Scope | Status |
|---|---|---|
| 0-1 | Order model, order book, CLI | Done |
| 2 | Matching engine (limit, market, partial fills) | Done |
| 3 | Reference engine, differential tests, baseline benchmarks | Done |
| 4 | ITCH 5.0 parser, replay, snapshots | Done |
| 5 | Allocation and memory experiments (002-006b) | Done |
| 6a-c | TCP epoll server, framing, pipelined client, group commit | Done |
| 6d | UDP market-data feed: codec, gap detection, loopback transport, fault injection, heartbeat, retransmit, recovery | Done |
| 6e | SPSC ring buffer + tests + mutex-queue comparison (experiment 007); journaling thread pipeline with group commit, backpressure, failure handling, kill -9 tests | Done |
| 6f | Pipeline wired into the epoll server (--pipeline): acks released at durable(), queue-full reject, real-process kill -9 test, experiment 008 | Done |
| 7 | Journal, snapshots, recovery, kill -9 tests | Done (process crash only; no power-loss testing) |
| 7b | Fault-injection suite across modules (tracked in docs/reliability.md) | Done; remaining Partial rows and the Not-claimed power-loss row are documented |
| 8 | Strategy simulation: portfolio tracker, seeded simulator, TWAP, market maker, experiment 010 | Done (synthetic flow only) |
| 9 | Hardware counters (perf stat) and native Linux reruns | Blocked: perf is not available for the WSL2 kernel (checked 2026-12-10). Demo video dropped. |
