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
| Networking: TCP server, framing, journaled commands, group commit (545x over sync-per-command, WSL2 virtual disk) | ✅ Implemented, localhost only. UDP market-data feed: packet codec and gap detector done, UDP transport in progress. SPSC event pipeline: planned |
| Event journal, snapshots, crash recovery | ✅ Implemented and tested for process crash and file damage (not power failure). See `docs/engineering-reports/phase7-recovery.md` |
| Strategy simulation sandbox | Planned (Phase 8) |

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

## Baseline performance

Measured on an Intel Core i5-1334U, Ubuntu 24.04 on WSL2, g++ 13.3.0, `-O3`.
Synthetic mixed workload, seed 42. Full methodology, raw numbers and limitations
are in [BENCHMARKS.md](BENCHMARKS.md).

| Metric | Result |
|---|---|
| Throughput, mixed workload (Google Benchmark, median of 3) | ~12.1 M ops/sec |
| Per-operation latency p50 / p99 / p99.9 (5 runs) | 128–138 / 533–595 / 913–1,066 ns |

Latencies include ~25 ns of clock overhead. These figures describe a small,
tightly clustered synthetic book; real market data is expected to be harder.

## Build and run

Requirements: Linux (or WSL2), CMake ≥ 3.20, a C++20 compiler (GCC 13 or Clang 18 tested).
GoogleTest and Google Benchmark are downloaded automatically by CMake.

```bash
git clone https://github.com/varuni09/ApexExchange.git
cd ApexExchange
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

./build/apex_exchange                       # matching demo
./build/apex_tests                          # all tests
./build/apex_benchmarks                     # throughput benchmarks
./build/apex_latency_bench 1000000 5 42     # latency percentiles
```

## Repository layout

```
include/apex/core/         Order model, validation, price formatting
include/apex/orderbook/    Order book and matching engine
include/apex/matching/     Reference engine for differential testing
src/                       Implementations
apps/exchange/             Matching demo
apps/latency_bench/        Per-operation latency tool
tests/unit/                GoogleTest unit tests
tests/differential/        Random operation generator and differential test
benchmarks/                Google Benchmark throughput suite
```

## Known limitations

- Single instrument only.
- Duplicate-id detection covers active orders only (session-wide uniqueness
  will belong to the order gateway).
- No self-trade prevention, order modification, IOC or FOK orders yet.
- Benchmarks were run on a laptop under WSL2 without CPU pinning; see BENCHMARKS.md.

## License

MIT. See [LICENSE](LICENSE).
