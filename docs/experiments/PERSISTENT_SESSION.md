# Phase 15A — Persistent latest-request deduplication

## Contract and scope

Separate single-instrument loopback TCP lab reuses the Phase 13D risk gateway and Phase 13E session envelope. It is not the Phase 14 multi-core pipeline. Public lab credentials are not production authentication. Only the latest request and response per participant can be retried; older sequence numbers reject. Same sequence with different bytes rejects. A valid session-envelope command consumes sequence even when the OUCH operation is rejected. Heartbeats, login errors, duplicate retries and invalid envelopes are not journaled. No wall-clock time is part of the reply.

Single writer runs the command in memory, serializes reply, appends the request and reply CRC to the journal, and calls fdatasync before allowing the reply to enter the socket output queue. A write/sync failure terminates the process rather than continuing with unjournaled mutated state. No state is exposed to other participants between the application and the sync in this single event loop. An unacknowledged command may be recovered and must be retried with identical bytes, not a new sequence. It is not safe to retry a business intent under a fresh reference/sequence. No exactly-once network-delivery guarantee.

At startup acquire exclusive advisory lock, fsync parent directory, replay from empty state using the same deterministic configuration, verify reply CRC, rebuild latest response per account and validate gateway invariants before accepting connections. Refuse complete corrupted records rather than dropping them. Truncate an incomplete final fixed-size record and sync before serving. Advisory lock requires cooperating processes; do not rename, replace or delete an active log. Use a private local directory. No file rotation or snapshots; replay time, reference-history memory and file size grow with usage. Format APX1 assumes unchanged risk configuration and gateway semantics. Incompatible versions need an explicit migration, not silent reuse.

## Fixed 82-byte record (big endian)

| Bytes | Field |
|---|---|
| 0–3 | APX1 magic/version |
| 4–11 | Global record index, starting at 1 |
| 12–15 | Account |
| 16 | Request length (11–57 bytes) |
| 17–73 | Request bytes, zero padded |
| 74–77 | CRC32 of framed reply |
| 78–81 | CRC32 of preceding 78 bytes |

CRC detects accidental corruption, not adversarial manipulation; CRC equality is not proof of exact equality. Tests check actual reply bytes for acknowledged retries and independently expected fields for unseen replies. There is no independent durable commit watermark: loss/truncation of a previously acknowledged final record, including loss of an entire record, cannot be distinguished from an incomplete uncommitted append. No claim of power-loss durability, protection from disk failures, or crash-consistent snapshots. These remain Phase 15B/15C objectives. SIGKILL preserves OS page cache. The optional crash-at-record CLI argument is for testing only and must be omitted in ordinary operation.

## Verification

Run `bash scripts/run_persistent_session.sh "$(mktemp -d)"` from repository root. Default Release tests: 1,000 TCP trade cycles, 30 recovery trade cycles. Sanitized tests: 100 TCP cycles, five recovery cycles. Each recovery cycle kills after acknowledged maker, after successful taker sync before response enqueue, and after acknowledged cancel; another malformed business request is acknowledged then killed. Both builds test all 81 partial tail lengths, two complete corrupted records and refusal of a second writer. Assertions include exact retries, changed-payload conflicts, independent trade quantities and prices, outstanding cancellation quantities, recovered next sequence and gateway invariants. No latency claims; per-command fsync is intentionally conservative.

The archived Phase 14D evidence is independent of this lab. Its 54 runs match serial replay with the same epoch configuration. A 64-command roundtrip epoch showed median attempted processing of about 10.20M/s (one worker), 2.52M/s (two workers), 2.59M/s (four workers), including risk audits and barriers. Different epoch sizes change admission semantics; these are not end-to-end latency measurements.
