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

## Server pipeline mode (Phase 6f)
`apex_exchange_server --pipeline` runs two threads. The server thread (epoll loop) decodes frames, submits each journaled
command to a `JournalPipeline` (SPSC queue), applies it to the book, and parks the responses in a FIFO keyed by the ticket
of the latest accepted command. The journal thread drains up to 256 commands, appends them, calls one fdatasync, then
publishes `durable()`. The server releases parked responses once `durable() >= ticket`. Queue full: the command is neither
journaled nor applied and the client gets Reject (reason 3). Pipeline failure: acks are withheld and the server exits non-zero.
Guarantee tested: no client receives an ack for a command that is not in the journal file (kill -9 test). Not guaranteed or
tested: power-loss durability.
