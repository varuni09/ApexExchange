# Reliability: what is guaranteed, what is tested, what is not

Status as of 2026-12-10. Every row cites test names. "Tested" means a test exercises the scenario
and its name states the guarantee; it does NOT mean the guarantee is proven in general.
Each row marked VERIFY was written from the test name alone and should be checked against
the test body (see the checklist at the end).

## Definitions

| Term | Meaning here |
|---|---|
| In-memory | Applied to the order book only. Lost on any crash. |
| Buffered write | `write()` returned: bytes are in the OS page cache. Survives a process crash (even `kill -9`), not a power loss. |
| Durable write | `fdatasync()` returned success for those bytes. |
| Acknowledged | The server has sent the client an ack for the command. |
| Recoverable | Recovery (journal replay, with snapshot if present) rebuilds the command's effect. |

Server modes and when the ack is sent (fill in from `apps/exchange_server/main.cpp`):

| Mode | Ack sent when | Source |
|---|---|---|
| `--group-commit` | After one `fdatasync` per connection read cycle, issued before the replies are flushed to the socket. If the sync fails the connection is closed with no ack (`server.cpp:201-205`) | `GroupCommit.AckImpliesCommandIsInJournalFileAndFewSyncs` |
| `--pipeline` | Responses are held in a FIFO and released only when `durable()` covers the latest accepted command (`server.hpp:20-26`) | `ServerPipeline.AcksOnlyAfterDurableAndJournalMatches` |
| `--sync-every N` | After `write()` only. `fdatasync` runs every Nth command (`server.cpp:121-124`) and nothing syncs before the flush (`server.cpp:201` applies only in group-commit mode), so **up to N-1 acked commands are buffered, not durable**. Safe against `kill -9`, not against power loss | read from code; no test |
| default (no flag) | After `write()` only. No `fdatasync` appears anywhere in this path, so no acked command is durable against power loss (read from the code; confirm in `main.cpp`) | read from code; no test |

## What can be lost, by failure type

| Failure | Acknowledged commands | Un-acknowledged commands | Evidence |
|---|---|---|---|
| Process crash (`kill -9`) | None lost (written before ack) in the modes tested | May or may not survive; recovery can contain MORE than was acked (e.g. acked=69155, recovered=69411) | kill -9 tests, `scripts/kill9_server_test.sh` (10 rounds, 0 failures) |
| Power loss or OS crash | **Not claimed. Untested.** From the code: `--pipeline` and `--group-commit` aim to lose none; `--sync-every N` can lose up to N-1; the default mode can lose everything since the last sync | Lost | none: `kill -9` leaves the page cache intact, so it cannot show that `fdatasync` works; WSL2's virtual disk adds more uncertainty |
| Torn last journal record | Unaffected (the record was complete before the ack) | Partial record discarded; sequence continues | `Journal.TruncatedTailAtEveryCutPoint`, `ReopenTruncatesTornTailAndContinuesSequence` |
| Corruption in the middle of the journal | **Fail-stop.** `read_journal` returns the valid prefix with `CorruptMiddle`, recovery refuses to start (`recovery.hpp:29` accepts only `Clean` and `TruncatedTail`), and the writer refuses to open the file. Nothing is deleted; an operator must decide. Everything after the damage is unrecoverable by the software | Same: everything after the damage | `Journal.CorruptionInMiddleIsDetectedNotSkipped` (`journal_test.cpp:88`) |
| Journal write or sync error | Commands after the failure are never reported durable | Not durable | `JournalPipeline.AppendFailureStopsAndOnlyEarlierBatchesAreDurable`, `SyncFailureStopsAndNothingAfterItIsDurable` (injected failures only) |
| UDP market-data loss, duplication, reorder | n/a (not part of order flow) | Repaired from retransmit history; beyond it, reported incomplete | `MdUdp.*`, `MdSession.*`, `GapDetector.*` |

## Scenario matrix

Status: **Tested** / **Partial** / **Untested**.

### A. Bad input

| # | Scenario | Behaviour | Evidence | Status | Gap |
|---|---|---|---|---|---|
| 1 | Invalid order (zero quantity, bad price, id 0, market order with a price) | Rejected, book unchanged | `OrderValidation.*`, `OrderBookTest.RejectsInvalidOrder`, `Server.InvalidOrderIsAcceptedAsFrameButRejectedByEngine` | Tested | |
| 2 | Duplicate order id | Rejected while the id is active | `OrderBookTest.RejectsDuplicateActiveId`, differential tests | Tested | Ids of filled or restarted sessions can be reused (documented limitation) |
| 3 | Malformed ITCH message (wrong length, unknown type, bad side, empty) | Rejected with a specific error, output unchanged | `ItchParse.Rejects*`, `ItchParse.FailedParseLeavesOutputUnchanged`, `ItchFuzz.*` | Tested | Random bytes only, not coverage-guided fuzzing |
| 4 | Truncated ITCH file | Reported as truncated, not as a clean end | `FrameReader.TruncatedBody`, `TruncatedLengthPrefix` | Tested | |
| 5 | Replay event that contradicts the book | Counted as an anomaly, book unchanged | `ReplayOrderBookTest.RejectsInvalidOperations`, `ReplayEngineTest.CountsRejectedEvents` | Tested | |
| 6 | Malformed TCP frame or payload | Bad header closes only that connection; bad payload or unknown type is rejected and the connection survives | `Wire.DecoderRejectsBadLengths`, `Server.BadFrameHeaderClosesThatConnectionOnly`, `Server.MalformedPayloadAndUnknownTypeAreRejectedConnectionSurvives`, `Server.FrameSentOneByteAtATime` | Tested | |
| 7 | Malformed UDP market-data packet | Rejected | `MdFeedCodec.RejectsBadInput`, `MdControl.RoundTripAndValidation`, `MdSession.SubscriberRejectsGarbage` | Tested | |

### B. Market-data sequence faults

| # | Scenario | Behaviour | Evidence | Status | Gap |
|---|---|---|---|---|---|
| 8 | Lost, duplicated, reordered packets | Gaps detected and filled by retransmit request; duplicates ignored | `GapDetector.*`, `MdUdp.LossDuplicationReorderThenRetransmitConverges`, `MdSession.UdpRecoveryViaHeartbeatAndRetransmitRequests`, `SubscriberLearnsLostTailFromHeartbeat` | Tested | Loopback with injected faults, not a real network |
| 9 | Retransmit history evicted | Publisher reports "incomplete" | `MdSession.PublisherEvictionReportsIncomplete` | Partial | What the subscriber does next (snapshot resync?) is untested |
| 10 | Late-joining subscriber (first packet has sequence N > 1) | With the default start the detector records the gap [1, N) as missing; with an explicit start there is no gap | `GapDetector.LateJoinWithDefaultStartRecordsGapFromOne`, `GapDetector.LateJoinWithExplicitStartHasNoGap` | Partial | Detector only; what `MdSession` does with a gap starting at 1 was not checked |
| 10b | Sequence number near UINT64_MAX | Ordinary wraparound is unreachable (64-bit). A packet whose `first_seq + count` would overflow is rejected (`SeqEvent::Invalid`), detector state unchanged; the subscriber treats it as a malformed datagram, delivers nothing and requests no retransmit | `GapDetector.OverflowingRangeIsRejectedAndStateUnchanged`, `GapDetector.LargeSequenceNumbersWithoutOverflowWork`, `MdSession.SubscriberTreatsOverflowingSequenceRangeAsBadAndKeepsState` | Tested | Sequence number UINT64_MAX itself can never be accepted |

### C. Journal and recovery

| # | Scenario | Behaviour | Evidence | Status | Gap |
|---|---|---|---|---|---|
| 11 | Journal truncated at any byte | Torn tail dropped, exact prefix state recovered | `Journal.TruncatedTailAtEveryCutPoint`, `ReplayRecovery.TornJournalRecoversExactPrefixState` | Tested | |
| 12 | Corruption in the middle (payload or CRC bytes) | `CorruptMiddle`: recovery and the writer both refuse (fail-stop). Reader returns only the records before the damage | `Journal.CorruptionInMiddleIsDetectedNotSkipped`: one byte flipped in record 2 of 4 gives `CorruptMiddle`, 1 record, `open()` false | Partial | One corruption case. A corrupted FINAL record is classified `TruncatedTail` (`journal.cpp:67`) and dropped silently, which is indistinguishable from a torn write |
| 12b | Corruption of any byte of a record header, including the LENGTH field | Detected by a CRC over the record header (journal format version 2). Recovery returns `CorruptMiddle` with only the records before the damage, and `JournalWriter::open` refuses the file and leaves it byte-for-byte unchanged | `Journal.EverySingleBitFlipInAMiddleRecordIsCorruptMiddle` (every bit of every byte of a middle record), `Journal.CorruptedLengthFieldIsNotMistakenForATornTail`, `Journal.FormatVersion1FileIsRejected` | Tested | In format version 1 (no header checksum) 26 of the 32 single-bit flips in the length field were reported as `TruncatedTail`, and `open` then truncated the file there, permanently deleting the later records. Version 1 files are now rejected as `BadHeader`. Each record is 4 bytes larger |
| 12c | Non-zero garbage after the last valid record (at least one minimum record long) | `CorruptMiddle`: the journal fails closed. `open` refuses the file and a human must decide. Only a tail that is entirely zero bytes is treated as a torn write | `Journal.NonZeroGarbageAfterTheLastRecordFailsClosed`, `Journal.ZeroFilledTailIsATornTail` | Tested | Availability trade-off: a torn tail that is garbage rather than zeros needs manual repair. Real torn writes leave a prefix of the intended bytes or zeros, which are handled automatically |
| 12d | Corruption inside the LAST record's payload or trailer | Indistinguishable from a torn write, so reported as `TruncatedTail`; recovery drops that one record and `open` truncates it | `Journal.CorruptionInTheLastRecordIsIndistinguishableFromATornTail` | Known limitation | Telling the two apart needs information outside the record, such as a commit marker or a second copy. An acknowledged record in this position can be lost without an error |
| 13 | Bad journal header | Rejected | `Journal.BadHeader` | Tested | |
| 14 | Snapshot missing, corrupt, truncated or ahead of the journal | Fall back to full replay, or reject if ahead | `SnapshotRecovery.*` | Tested | |
| 15 | Crash while a snapshot is being written | Temp file, `fdatasync`, `rename` into place, then `fsync` of the directory (`snapshot.cpp`). A crash leaves the old snapshot or the new one, never a partial one (by design, read from the code) | `SnapshotRecovery.TruncatedSnapshotIsCorrupt` (reading only) | Partial | No test kills the process during a write. The directory `fsync` result is ignored. A stale `.tmp` file may remain after a crash (harmless: it is truncated on the next write) |
| 16 | Recovery reproduces the original state | Same book and trades | `ReplayRecovery.FullJournalReproducesBookAndTrades`, `Server.JournaledSessionRecoversToSameBook`, `SnapshotRecovery.SnapshotPlusTailEqualsOriginal` | Tested | |

### D. Crashes and durability

| # | Scenario | Behaviour | Evidence | Status | Gap |
|---|---|---|---|---|---|
| 17 | `kill -9` during journal appends | File stays valid | `Journal.SurvivesKill9DuringAppends` | Tested | |
| 18 | `kill -9` of the server | Every acked command is in the journal | `GroupCommit.KillNineAfterAckNeverLosesAckedCommands`, `JournalPipelineReal.KillNineNeverLosesCommandsReportedDurable`, `kill9_server_test.sh` | Tested | Process crash only |
| 19 | Power loss, OS crash | none | no test | Not claimed | Cannot be tested under WSL2 (no way to cut power or drop the device cache). See "What can be lost" |
| 20 | Journal append or sync failure | Pipeline stops; nothing after the failure is durable. At server level, pipeline mode stops serving, `run()` returns with `error()` set, and every ack the client received is in the journal, in order | `JournalPipeline.AppendFailure...`, `SyncFailure...`, `ServerPipelineFailure.RealWriteFailureStopsTheServerAndEveryAckIsInTheJournal` | Tested (EFBIG) | Real `write()` failure produced with `RLIMIT_FSIZE` (EFBIG) in pipeline mode only. ENOSPC, a failing `fdatasync`, and direct/group-commit modes at server level are not covered by a test |
| 21 | Ack before durable | Never | `ServerPipeline.AcksOnlyAfterDurableAndJournalMatches`, `GroupCommit.AckImpliesCommandIsInJournalFileAndFewSyncs` | Tested | `--sync-every` mode: check |

### E. Overload and connections

| # | Scenario | Behaviour | Evidence | Status | Gap |
|---|---|---|---|---|---|
| 22 | Journal queue full | Backpressure, no loss. The server replies Reject (reason 3); the command is neither applied nor journaled. At server level: with the journal thread stopped and 6,000 commands sent, every command got one reply, rejects carry reason 3, acks are the first N in order, and book and journal hold exactly the accepted commands | `ServerPipelineOverload.FullQueueRejectsAndRejectedCommandsAreNeitherJournaledNorApplied`, `JournalPipeline.FullIsBackpressureNotLoss`, `SpscQueue.FullPushLeavesValueIntact` | Tested | One client, one run shape; the test relies on a 500 ms sleep so the server reads everything while the journal thread is stopped |
| 23 | Client disconnects: mid-frame at every cut point, by RST, by FIN then RST while replies are being sent, by half-close | Nothing partial is applied. The server closes its side of the socket (descriptor count returns to its baseline). The process survives: `send` uses `MSG_NOSIGNAL`, and a FIN-then-RST client makes the next `send` fail with EPIPE. A descriptor number reused by a NEW connection never receives the old connection's held acks (they are matched on connection id). **Characterization:** in direct mode a half-closed client still gets its reply; in pipeline mode the server closes the connection as soon as it sees end-of-stream, so the client never receives the ack for a command that is applied and journaled | `ServerDisconnect.*` (6 tests). Each guard was mutation-checked: removing `MSG_NOSIGNAL`, the socket `close`, the connection-id check, the end-of-stream close, or the flush before close makes a test fail | Tested | Loopback only. A plain "close with RST" test does NOT reach the EPIPE path; only FIN-then-RST does. The pipeline-mode half-close behaviour is pinned by a test but is a design choice to revisit |
| 24 | Client that never reads replies | Server disconnects a client whose unsent output exceeds 1 MiB (`kMaxPendingOut`), frees the descriptor and keeps serving others | `ServerSlowConsumer.ClientThatNeverReadsIsDisconnectedAndOthersKeepWorking` (fails with the check removed) | Tested (direct mode) | The separate pipeline-mode limit on held acks (`kMaxPendingAcks`, 65,536) is not tested. With the real journal it is only reachable if durable() stalls (the queue holds 4096), and `JournalPipe` is fixed to `JournalWriter`, so a test has no way to stall the sink. Judged from reading the code, not measured |
| 25 | File-descriptor exhaustion (`EMFILE`/`ENFILE` in `accept`) | **Bug found and fixed (2026-12-10):** while a connection waited in the backlog and no descriptor was free, the server spun at a full core (0.299 CPU-seconds in a 0.3 s window, against about 0 idle). It now keeps one reserved descriptor, accepts the waiting connection and closes it at once (counted by `shed_connections()`), keeps serving existing clients, and accepts new ones again when descriptors are free | `ServerDescriptors.OutOfDescriptorsShedsWaitingClientsWithoutSpinningAndRecovers` (fails on the previous code) | Tested | Only `accept` is covered; other descriptor users (journal open, snapshot write) are not tested under exhaustion. Shed clients see a close with no message. If the spare descriptor cannot be re-reserved the spin could return |
| 26 | High-volume burst | Trade count matches the in-process book | experiments 008 and 009 (200,000 commands at window 1024) | Partial | A benchmark check, not an assertion in a test |

### F. Concurrency

| # | Scenario | Behaviour | Evidence | Status | Gap |
|---|---|---|---|---|---|
| 27 | SPSC queue under two threads | Order and sum preserved, wraparound correct | `SpscQueue.TwoThreadStressPreservesOrderAndSum`, `WrapAroundManyTimes` | Tested | ThreadSanitizer runs locally only (`build-tsan`). CI runs AddressSanitizer and UBSan, not TSan |

## Tests to write next (Phase 7b), best value first

1. **Server-level queue-full reject (row 22).** Run the server with a tiny queue, flood it, and assert: a reject reply is sent, no ack for the rejected command, and the command is not in the journal.
2. **Real write failure (row 20).** Set `setrlimit(RLIMIT_FSIZE)` small and ignore `SIGXFSZ`: `write()` then fails with `EFBIG` without needing root. Assert the pipeline stops and acks stop.
3. **Client disconnect mid-frame and a non-reading client (rows 23, 24).** Assert the server survives, other clients are unaffected, and no partial command reaches the book.
4. **Bit-flip property test on the journal (row 12).** For every byte of a small journal, flip it and assert that recovery either reports an error or returns an exact prefix, and never silently produces a different valid state.
5. **Interrupted snapshot write (row 15).** Kill the process during a snapshot write; assert recovery uses the previous snapshot or a full replay.
6. **UDP wraparound and late join (row 10).**
7. **Power loss (row 19).** Cannot be tested honestly under WSL2. Either state "untested" in the README or try a QEMU VM that is killed abruptly.

## Still to check

1. Run the flip diagnostic (`journal_flip_diagnostic.txt`): which single-byte flips in a middle record are reported as `CorruptMiddle` and which as `TruncatedTail`? Any `TruncatedTail` row on a record that is followed by intact records confirms row 12b.
2. If 12b is confirmed: check what `JournalWriter::open` does with a `TruncatedTail` file (does it truncate?), then choose a fix (for example a separate checksum over the record header, so that damage to the header can be told apart from a torn write). That is a journal-format change and needs a version bump and migration tests.
3. Confirm in `apps/exchange_server/main.cpp` that the default mode never calls `sync`.