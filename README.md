# ApexExchange

**C++20 exchange engineering research project** — price-time-priority matching, deterministic command replay, risk controls, replicated session recovery and reproducible performance experiments.

[Live browser demo](https://varuni09.github.io/ApexExchange/#/) · [Measured results](docs/release/RESULTS.md) · [Architecture and limits](docs/release/ARCHITECTURE.md) · [Reproduction](docs/release/REPRODUCE.md)

The website is a demonstration of the matching engine, not a public deployment of the replicated trading server. This is a student research project, not a production exchange or trading system.

## Three headline results

| Result | Evidence |
|---|---|
| Historical replay | **1,512,179** AAPL visible-order events from the 2019-12-30 Nasdaq ITCH day; both backends matched independent reconstruction checkpoints and the same replay hash. |
| Book performance | **9.78M vs 6.51M events/s** pinned native vs flat book, median of three runs on WSL2. The flat candidate was **33.42% slower**; retain the native default. |
| Differential correctness | **600,000 Release + 60,000 ASan/UBSan test commands**, split between shared-gateway policy tests and direct native/candidate core comparisons. Zero observed replacement C++ allocations in the audited candidate core loop, not the whole server. |

**Negative result:** the synchronous durable single-server TCP burst experiment verified all 40,000 replies, but scheduled P99.99 latency was 54.21 s and 59.93 s at 1,000 and 4,000 offered commands/s respectively. This is an overload result, not a low-latency exchange claim. See the [raw evidence and exact measurements](docs/release/RESULTS.md).

## Architecture

```mermaid
flowchart TD
  C[Client: supported OUCH / SoupBinTCP subset] --> G[Session ownership and sequencing]
  G --> J[Durable input log]
  J --> M[Primary: risk + native matching]
  J --> R[Standby: deterministic execution + durable journal]
  M --> K[Commit / exact business reply agreement]
  R --> K
  F[Single-host fencing authority] -. controls active server .-> K
  K --> O[Participant reports and drop copy]
  K --> D[ITCH subset / MoldUDP64 unicast]
  D --> S[Independent subscriber and gap recovery]
  J --> P[Checkpoint recovery and offline replay]
```

The fenced research server is single-instrument. Multi-instrument sharding, bounded completion queues and account-wide risk coordination exist as separate experiments, not as a fully integrated multi-core trading server. See the [component map](docs/release/ARCHITECTURE.md).

## Reproduce

Linux/WSL2, C++20 compiler, CMake, Python 3, Bash and GNU Make; Clang/libFuzzer for decoder testing.

```bash
make -f Makefile.release evidence  # regenerate results from archived manifests and raw samples
make -f Makefile.release smoke     # historical fixture, native + flat, sanitizer checks
make -f Makefile.release bench     # full historical day + pinned profiles + TCP bursts
make -f Makefile.release check     # persistence/protocol and adversarial suites
```

For `bench`, place the historical dataset at `datasets/raw/12302019.NASDAQ_ITCH50.gz` or set `ITCH_FILE` to its location. Outputs are written to new temporary directories; raw historical data is not redistributed. Fresh measurements vary with hardware, compiler and load. [Detailed instructions](docs/release/REPRODUCE.md).

## What is not claimed

- Production readiness, exchange certification or complete Nasdaq protocol compliance; only selected message layouts and local session semantics are implemented.
- Cross-host partition-safe failover, physical power-loss durability, or unbounded replay retention. Fencing tests cover Linux processes on one host.
- Allocation-free gateway/networking, real wire-to-wire latency, bare-metal performance or hardware counter results. The `perf` tool failed under the tested WSL2 kernel.
- Complete memory-model proof, exhaustive correctness, or fuzzing coverage of the original C++ ITCH parser. The Python historical adapter was fuzzed separately.
- A performance win for every workload; the historical flat-book and synchronous durability results are negative. No claims of profitable strategies or financial returns.

[Rejected designs and decisions](docs/release/DECISIONS.md) · [Archived experimental documentation](docs/release/ARCHITECTURE.md#experiment-index) · [Earlier README](docs/release/README-before-v2.md)

See [LICENSE](LICENSE) for licensing terms.
