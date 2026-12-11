# Sequenced event contract (v1, offline validation)

## Hypothesis and scope
An authoritative APX3 journal can reproduce exact TCP business responses, execution legs and a subscriber's logical resting book without relying on client timestamps or nondeterministic process state. This is the correctness oracle for subsequent live OUCH/ITCH transport integration, not a production publisher. The live server and offline exporter share the business reply serializer, so the exact reply bytes must match the recorded journal output and the TCP fixture independently checks those bytes. No new order types or features are introduced.

## Usage
Build `apex_export_committed` in the existing persistent-session CMake project. Stop the chosen authoritative server and select its journal and `.commit` sidecar. Run `apex_export_committed JOURNAL > events.tmp && mv events.tmp events.txt`. A failed export can have emitted a partial prefix; only consume a successful export with its final END record. Never export a divergent, unreplicated former primary as an authoritative stream: the local watermark does not establish replica acknowledgement. The tool holds a shared journal lock, does not create, truncate or modify input files, rejects a live writer and validates the complete committed prefix. Bytes after the local watermark are intentionally ignored. No snapshot is needed for this full-replay verification.

## Canonical rows
ASCII, one space separator and LF terminator, decimal unsigned identifiers/quantities (price ticks), lowercase hex. Header `APEX-EVENTS 1`, footer `END <global sequence>` (zero for empty).

- `R seq owner reply_hex`: exact framed business reply, including rejects.
- `T seq ordinal buy_id sell_id price quantity`: each trade in engine order, ordinal starts at 1 per command.
- `D seq ordinal owner order_id side price quantity`: buy then sell participant drop-copy legs, including both sides of self trades; this is a private research export and must not be exposed as public market data.
- `M seq X|Q|A id side price quantity`: net order-book delta at command boundary. X removes an order (old quantity); Q changes remaining quantity downward while preserving FIFO; A adds a new order at end of price-level FIFO. Removes/reductions precede additions. These are not ITCH messages and do not represent intracommand transitions.
- `B seq count fingerprint`: FNV-1a 64-bit fingerprint of canonical book rows `id side price qty\n`, buys descending price then sells ascending price, FIFO within a price. This is a noncryptographic invariant check, not an authentication mechanism.

The subscriber reconstructs independently from M rows and checks B for every command; T and D are compared against actual TCP replies. Exact record replay and CRC/watermark checks fail closed. The test reports SHA-256 of the entire canonical event stream and stores the validated bytes in CI evidence.

## Reproduce
`TCP_ROUNDS=100 SAN_TCP_ROUNDS=10 ROUNDS=3 SAN_ROUNDS=2 REPLICA_ROUNDS=100 SAN_REPLICA_ROUNDS=10 bash scripts/run_persistent_session.sh "$(mktemp -d)"`

The new test uses the existing replicated target, 9 directed commands plus TCP_ROUNDS seeded mixed-policy commands, with retry of every command, then compares primary, standby and repeat export byte-for-byte. It checks rejection, exact reply, trade legs, FIFO, partial cancel, replacement, and book reconstruction, plus read-only refusal and corruption cases. Release and sanitizer evidence is written alongside all existing regressions.

## Not claimed
No live event publication or recovery over SoupBinTCP/MoldUDP64, no official ITCH compliance, no independent matching reference implementation, no cross-host fencing, no power-loss durability, no benchmark/hot-path performance. Snapshot differencing is deliberately offline and allocates; do not put it in the hot path. Transport rejects before business sequencing are not in APX3. The FNV book check does not prove all possible states identical. The exporter is bound to the current single-instrument server configuration (8 accounts, 256 active capacity, default limits). A later config/schema change needs explicit versioning. The next protocol work must generate events from authoritative execution transitions and fence publication; do not treat this offline dump as an exactly-once live stream.
