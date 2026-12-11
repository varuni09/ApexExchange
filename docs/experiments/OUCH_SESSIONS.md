# Phase 13E: loopback order-entry session lab

## Contract
A separate Linux C++20 process wraps the existing Phase 13D gateway and owns one OrderBook on a single poll-loop thread. It binds only 127.0.0.1; up to 32 connections, eight accounts, one active connection per account, 256 active orders globally. This is a research harness, not a production service or Nasdaq transport implementation. It uses a local binary envelope around the restricted existing OUCH O/U/X decoder; no SoupBinTCP or official outbound OUCH encoding is claimed. Fixed public demo credentials are deliberately not security credentials. Do not expose this listener outside loopback. Execution reports go only to the initiating connection, not to resting counterparties. No idle eviction, cancel-on-disconnect, TLS, durable sessions, or server-side asynchronous market data yet.

All fields are big endian. Every frame has a two-byte body length, 1..8192; invalid length closes the connection. TCP may fragment or coalesce frames. Output is limited to 65536 queued bytes per connection; an otherwise valid new command is not applied if a maximum-sized reply cannot fit. Kernel socket buffers are separate. The parser temporarily holds at most one partial frame plus a 4096-byte read. Unexpected gateway exceptions fail the server rather than continuing inconsistent state.

| Body | Layout |
| --- | --- |
| L login | `L`, account u32, demo token u64 (`0x4150455800000000 + account`) |
| A login acknowledgement | `A`, next expected sequence u64 |
| C command | `C`, sequence u64, flags u8, OUCH bytes (1..47) |
| R response | `R`, sequence u64, gateway Code u16, order id u64, filled/resting/cancelled u32 each, trade count u16, then count records of buy id u64, sell id u64, price u64, quantity u32 |
| H heartbeat | `H`, echoed |
| E error | `E`, reason u8, expected sequence u64 (zero when unavailable) |

Flags low two bits select Normal=0, FOK=1, PostOnly=2, value 3 invalid; bit 2 enables STP, other bits invalid. Error reasons: 1 bad login; 2 already connected; 3 no login; 4 invalid envelope/flags; 5 same last sequence but different bytes; 6 sequence outside accepted/replay slot. Gateway Code numeric mapping is the enum declaration order in gateway.hpp, local to this lab. A malformed OUCH payload within a valid envelope is a gateway result and consumes sequence, as do business rejections. Invalid session envelopes do not. Heartbeats do not consume sequence. No sequence wrap is permitted.

Each account starts at sequence 1. The next valid command advances sequence and retains the exact last request and response. An exact retry of the latest request returns cached bytes without executing again. Earlier requests and sequence gaps are rejected. A disconnect retains account state and the most recent reply in RAM; reconnect returns the next expected sequence. Clients requiring retry safety should have one outstanding request per account. This does NOT establish effectively-once execution after a process crash: all state is lost on process exit. A reply cached in RAM is not a durable acknowledgement. A client can lose access to earlier responses if it pipelines multiple requests. No official exchange session semantics implied.

## Reproduce
`ROUNDS=100 SAN_ROUNDS=10 bash scripts/run_ouch_session.sh "$(mktemp -d /tmp/apex-session.XXXXXX)"`

Default: 1000 seeded trade cycles in Release, 100 in ASan/UBSan. Independent Python wire fixtures check exact bytes, FIFO trade IDs, quantities, cancellation remainder, login/ownership, fragmented and coalesced frames, heartbeat, wrong credentials, sequence gaps, conflicting retries, exact response replay, malformed inputs, reconnect after acknowledged and unacknowledged commands, and final gateway invariants. The same seed is used for both runs. These are functional tests, not latency measurements or an exhaustive concurrency/failure audit. Slow-reader overload policy is implemented but not deterministically stress-tested yet; persistent deduplication and durable acknowledgement are future work.
