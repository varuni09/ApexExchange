# Historical ITCH visible-book benchmark (final package 3)

## Hypothesis and verdict
The preallocated flat-level backend may reduce allocation and improve locality compared with the native `OrderBook` on a historical visible-order update stream. Sorted-vector insertion and erase may instead dominate when price levels are numerous. No real-data verdict exists until the same complete raw day and symbol are tested on both backends. The fixture proves plumbing only.

## Run
Use a complete Nasdaq TotalView-ITCH 5.0 raw file with two-byte big-endian length prefixes, gzip or uncompressed. This is not a PCAP or a CSV file. Use data you are entitled to access; do not commit the dataset, decoded trace or derived book outputs. Public sample directory: https://emi.nasdaq.com/ITCH/Nasdaq%20ITCH/ . The runner records both the source file SHA-256 and decompressed stream SHA-256, symbol, counts, selected-event peak live orders, compiler, CPU and OS. A full day with start/end system events is required. These markers are necessary, not proof of authenticity or absence of gaps. For an existing local dataset:

```
REPS=3 bash scripts/run_real_itch.sh /absolute/path/to/day.NASDAQ_ITCH50.gz AAPL "$(mktemp -d /tmp/apex-real-itch.XXXXXX)"
```

Use `CPU=<allowed logical CPU>` to pin timed runs. `INTERVAL` controls untimed checkpoint frequency. Keep input and output outside the repository. The evidence ZIP contains hashes and metadata, not the raw data or full traces. Store the output directory for independent re-hashing. GitHub Actions uses a small explicitly synthetic fixture, not a real day.

## Semantics and limits
A/F insert displayed orders, E/C reduce executed shares, X reduces cancelled shares, D deletes, U removes the old reference and appends the new reference with new price and shares, keeping the side. Selected symbol uses the directory's stock locate. Other symbols and messages that do not update displayed orders are excluded, including non-displayed trades, cross trades, broken-trade notices, administrative messages. Invalid selected-symbol references, underflow, invalid sizes, missing day boundary or truncated framing fail closed. This is a new narrow adapter; it is not an end-to-end test of the repository's existing ITCH parser. It is based on the ITCH 5.0 specification: https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHSpecification_5.0.pdf .

Historical messages describe completed exchange actions, not aggressive requests. To avoid synthetic fills when a historical book is crossed, each backend uses one independent book for each side, no cross-side matching. This uses the exact same native and flat order-book methods for passive maintenance, and is **not** a benchmark of live matching throughput, trade execution latency, networking, or risk. Both side books receive the same capacity (maximum observed live orders of either side, at least 1). Preallocation uses future knowledge for this offline experiment. Flat capacity is bounded to five million nodes per side. Full input normalization and in-memory trace loading are outside timing. Large days need local storage and RAM; use one symbol per run. Each selected message is counted once (a replacement entails two core operations).

The independent Python order ledger emits normalized action lines and periodic FIFO snapshots sorted by side and price, preserving insertion order at a price. C++ verification runs both backends twice and compares the full transcript byte for byte to the independent oracle. Each operation must succeed; periodic and final snapshots are actual engine state, not per-command full-state verification. Timing excludes normalization, loading, allocation/initialization, output/checkpoints and final invariants; final timed state is still compared. Two backends alternate order by repetition. Results include medians, all raw runs and ratio. Never infer bare-metal or cache-counter results from VM timing. Package 2 already checks aggressive matching on synthetic commands.

## Completion gate
Native fixture smoke passes; a user-supplied actual complete ITCH day produces exact equal hashes across both backends, with per-run throughput and honest verdict. If no data is accessible, report historical benchmarking as unverified instead of substituting the synthetic fixture.
