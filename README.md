# ApexExchange

[![CI](https://github.com/varuni09/ApexExchange/actions/workflows/ci.yml/badge.svg)](https://github.com/varuni09/ApexExchange/actions/workflows/ci.yml)

**High-performance electronic exchange simulator, market replay and low-latency research platform, written in C++20.**

*Engineering speed, correctness and reliability from the ground up.*

ApexExchange is a from-scratch miniature electronic exchange: a limit order book
with price-time-priority matching, verified against an independent reference
engine and measured with reproducible benchmarks. It is a systems-engineering
and research project, not a trading bot. It never touches real money.

---

## Status

| Component | Status |
|---|---|
| Order model with integer tick prices | ✅ Implemented |
| Limit order book (price levels, FIFO queues, O(1) cancel) | ✅ Implemented |
| Matching engine: limit + market orders, partial fills | ✅ Implemented |
| Reference engine + randomized differential testing | ✅ Implemented |
| Throughput and latency benchmarks | ✅ Implemented |
| Nasdaq TotalView-ITCH 5.0 parser, replay order book, snapshots, CSV export | ✅ Implemented (supported messages only, see docs) |
| Memory and allocation experiments (002–006b) | ✅ Done. Synthetic workload: p50 -31.5%, max -87%, tail percentiles (p99, p99.9) not distinguishable. See `docs/engineering-reports/phase5-summary.md` |
| Networking: TCP server (epoll, framing), journaled commands, group commit (545x over sync-per-command, WSL2 virtual disk), journal pipeline mode (SPSC queue + journal thread), UDP market-data feed with gap detection and retransmit | ✅ Implemented, localhost only. See experiments 007-009 and `docs/reliability.md` |
| Event journal, snapshots, crash recovery | ✅ Implemented and tested for process crash and file damage (not power failure). See `docs/engineering-reports/phase7-recovery.md` |
| Strategy simulation sandbox (portfolio tracker, seeded simulator, TWAP, market maker) | ✅ Implemented on synthetic order flow only; says nothing about real markets (experiment 010) |

## Matching rules

- **Price-time priority:** an incoming order trades against the best opposite
  price first, then against the oldest order at that price.
- **Trades execute at the resting order's price.**
- **Limit orders** trade while the opposite best price is acceptable; any
  remainder rests in the book.
- **Market orders** trade at any price; any remainder is cancelled, never rested.
- **Prices are integers** in ticks of $0.0001 (the convention used by Nasdaq ITCH),
  so there are no floating-point comparison errors.
- After every operation the book is never crossed (best bid < best ask).

## Correctness

Speed is only useful if the answers are right, so correctness is checked three ways:

1. **Unit tests** (GoogleTest) for each matching rule and edge case.
2. **Invariant checks** after every operation: book not crossed, no empty price
   levels, all quantities positive, id index consistent with the book.
3. **Differential testing** against `ReferenceEngine`, a deliberately simple
   linear-scan implementation of the same rules. Both engines process identical
   seeded random streams of limit orders, market orders, cancels and invalid
   orders, and every result and the full book state must match.

Current result: **500,000 randomized operations across 100 seeds, 324,635 trades,
0 mismatches.** Deliberately breaking time priority is caught at seed 1,
operation 49.

CI builds and tests with GCC and Clang in Debug and Release, plus a run under
AddressSanitizer and UndefinedBehaviorSanitizer.

## What this project demonstrates

- **Correctness:** a fast order book checked against an independent reference engine on randomized streams, plus a full-day Nasdaq ITCH replay (268.7 M messages, 0 parse errors).
- **Durability engineering:** an append-only CRC-protected journal, snapshots, recovery, and `kill -9` tests showing that acknowledged commands are not lost in the group-commit and pipeline modes.
- **Measured performance work:** allocation experiments with hypotheses, baselines and stated limits, including results that did not hold (pool allocator slower than malloc; an earlier pipeline comparison that did not reproduce).
- **Honest limits:** WSL2 only, synthetic workloads, power loss untested. See [docs/reliability.md](docs/reliability.md).

## Results

All numbers: Intel i5-1334U laptop, Ubuntu 24.04 on WSL2, g++ 13.3, Release, no CPU pinning, synthetic workloads unless stated.
Medians over repeated runs; ranges, methods and limits are in the linked reports. WSL2's virtual disk makes fsync numbers
non-transferable to real hardware.

| What | Result | Report |
|---|---|---|
| Full-day Nasdaq ITCH 5.0 replay (30 Dec 2019) | 268,744,780 messages, 0 parse errors, 0 rejected events, 255 s (about 1.05 M msg/s) | `docs/experiments/phase4b-full-replay.md` |
| Allocation experiments | p50 89 -> 61 ns (-31.5%), max 1.7 ms -> 0.22 ms; p99 and p99.9 not distinguishable | `docs/engineering-reports/phase5-summary.md` |
| Localhost TCP round trip, 1 client | p50 31.9 us, of which the engine is about 63 ns | `docs/engineering-reports/phase6b-network-latency.md` |
| Pipelined throughput, window 1000 | buffered 1.45 M cmds/s (may be client-limited); fsync every 100: 109 k; fsync every command: 1.4 k | `docs/engineering-reports/phase6c-pipeline-throughput.md` |
| Group commit vs sync per command | 312 k vs 572 cmds/s (separate session, fsync about 1.7 ms) | `docs/experiments/004-group-commit.md` |
| SPSC queue vs mutex queue | 18-23x throughput, about 80x lower p99 | `docs/experiments/007-spsc-vs-mutex-queue.md` |
| Journal append by sync policy | 2.7 M/s buffered, 110 k/s sync every 100, 1.4 k/s sync every append | `docs/engineering-reports/phase7-journal-latency.md` |
| Market-maker simulation | tight quotes lose, wide quotes profit at the median (synthetic flow only) | `docs/experiments/010-mm-spread.md` |

Older Phase 3 baseline figures are in [BENCHMARKS.md](BENCHMARKS.md).

## Reliability

What is guaranteed, what is tested and what is not (power loss is untested): [docs/reliability.md](docs/reliability.md).

Architecture diagrams: [docs/architecture/overview.md](docs/architecture/overview.md).

## Build and run

Requirements: Linux (or WSL2), CMake 3.20+, a C++20 compiler (GCC 13 and Clang 18 tested).

```bash
git clone https://github.com/varuni09/ApexExchange.git
cd ApexExchange
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure

./build/apex_exchange                                           # matching demo
./build/apex_exchange_server 9000 /tmp/apex.journal --pipeline  # TCP server (or --group-commit, --sync-every N)
./build/apex_latency_bench 1000000 5 42                         # per-operation latency
```

## Known limitations

- Single instrument; no self-trade prevention, order modification, IOC or FOK.
- Power loss and OS crash are not tested (WSL2 cannot simulate them); process crash (kill -9) is.
- Benchmarks come from one laptop under WSL2; native Linux reruns and hardware counters (perf) are still to do.
- Experiments 008 and 009 were first measured on journal format v1 (3 repetitions) and re-measured with 5 repetitions on the v2 files; the pipeline-vs-group-commit ratio varies between sessions (docs/experiments/008-009-rerun.md).
- Strategy results use synthetic order flow and say nothing about real markets.

## License

MIT. See [LICENSE](LICENSE).
