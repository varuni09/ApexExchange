# Roadmap

| Phase | Scope | Status |
|---|---|---|
| 0-1 | Order model, order book, CLI | Done |
| 2 | Matching engine (limit, market, partial fills) | Done |
| 3 | Reference engine, differential tests, baseline benchmarks | Done |
| 4 | ITCH 5.0 parser, replay, snapshots | Done |
| 5 | Allocation and memory experiments (002-006b) | Done |
| 6a-c | TCP epoll server, framing, pipelined client, group commit | Done |
| 6d | UDP market-data feed: codec + gap detection (done), loopback transport + fault injection (in progress), heartbeat + retransmit request (next) | In progress |
| 6e | SPSC ring buffer + tests + mutex-queue comparison (experiment 007); journaling thread pipeline with group commit, backpressure, failure handling, kill -9 tests | Done |
| 6f | Pipeline wired into the epoll server (--pipeline): acks released at durable(), queue-full reject, real-process kill -9 test, experiment 008 | Done |
| 7 | Journal, snapshots, recovery, kill -9 tests | Done (process crash only; no power-loss testing) |
| 7b | Fault-injection suite across modules | Planned |
| 8 | Strategy simulation | Planned |
| 9 | perf stat evidence, native Linux reruns, README results table, demo video | Planned |
