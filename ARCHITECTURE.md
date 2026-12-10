# Architecture

Single-threaded deterministic core; everything else feeds or observes it.

    clients --TCP frames--> exchange_server (epoll)
                              |  decode -> journal.write() -> [one fdatasync per read cycle] -> ack/trades out
                              v
                          OrderBook (matching)  <--differential tests-->  ReferenceEngine
                              |
                      journal + snapshots --> recovery (snapshot + journal tail)

    ITCH file --> frame_reader --> itch parser --> ReplayEngine / ReplayOrderBook --> snapshots/CSV

    (in progress) market-data publisher --UDP--> receiver: md_decode -> GapDetector -> retransmit request

Module map: `include/apex/{core,orderbook,matching,marketdata,replay,networking,persistence,memory,analytics}`.
Guarantees and non-guarantees: see `docs/engineering-reports/phase7-recovery.md` and `docs/experiments/004-group-commit.md`.
