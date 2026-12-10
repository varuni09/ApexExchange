# Architecture overview

Every box below corresponds to code in this repository. Nothing planned-but-unbuilt is drawn.

## 1. Components and data flow

```mermaid
flowchart LR
    subgraph Input
        ITCH[Nasdaq ITCH 5.0 file<br/>frame_reader + itch parser]
        CLI[TCP clients<br/>trading_client, pipeline_client]
        SYN[Synthetic streams<br/>seeded generators]
    end

    subgraph Replay["Replay path (separate state)"]
        RE[ReplayEngine<br/>per-stock ReplayOrderBook]
        SNAP[MarketSnapshot + CSV export]
    end

    subgraph Server["apex_exchange_server (single-threaded epoll)"]
        WIRE[Wire framing<br/>length-prefixed]
        OB[OrderBook<br/>price-time priority matching]
    end

    subgraph Persist["Persistence"]
        J[Journal<br/>CRC-protected records]
        S[Snapshot<br/>atomic rename]
        REC[recover_book<br/>snapshot + journal tail]
    end

    REF[ReferenceEngine<br/>differential testing only]
    STRAT[Strategy sim<br/>Portfolio, TWAP, market maker]
    MD[Market-data feed over UDP<br/>Publisher / Subscriber<br/>gap detection, retransmit]

    ITCH --> RE --> SNAP
    CLI --> WIRE --> OB
    WIRE -- journal before apply --> J
    J --> REC --> OB
    S --> REC
    OB -. same streams .- REF
    SYN --> REF
    SYN --> STRAT --> OB
    MD
```

## 2. When an ack is sent, by server mode

```mermaid
sequenceDiagram
    participant C as Client
    participant S as Server thread
    participant J as Journal (file)

    Note over C,J: default and --sync-every N
    C->>S: command
    S->>J: write()
    S->>S: apply to book
    S-->>C: ack (fdatasync only every N commands, after acks)

    Note over C,J: --group-commit
    C->>S: commands (one read cycle)
    S->>J: write() each
    S->>S: apply to book
    S->>J: one fdatasync
    S-->>C: acks

    Note over C,J: --pipeline
    C->>S: command
    S->>J: submit to journal thread (queue full: reject, reason 3)
    S->>S: apply to book
    J->>J: batched write + fdatasync
    S-->>C: ack held until durable() covers the command
```

Durability caveat: `kill -9` is tested; power loss is not (see `docs/reliability.md`).

## 3. Module map

| Directory | Contents |
|---|---|
| `include/apex/core` | Order model, integer tick prices, validation |
| `include/apex/orderbook` | `BasicOrderBook` (std, pooled and free-list node allocation) |
| `include/apex/matching` | `ReferenceEngine` |
| `include/apex/marketdata`, `replay`, `analytics` | ITCH parser, frame reader, replay books, snapshots, CSV |
| `include/apex/networking` | TCP wire format and server; UDP market-data feed, session, loopback transport |
| `include/apex/concurrency` | SPSC queue, journal pipeline |
| `include/apex/persistence` | Journal, snapshot, command codec, recovery, CRC32 |
| `include/apex/memory` | Free-list node pool |
| `include/apex/strategies` | Portfolio, seeded simulator, TWAP, market maker |
