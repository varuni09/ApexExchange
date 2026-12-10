# Phase 7 report: journal, snapshots and recovery

## Question
After a process crash or a damaged file, can the engine rebuild exactly the book that the surviving journal describes, and does it refuse to start when the damage is not a clean torn tail?

## What was built
- Append-only journal (`include/apex/persistence/journal.hpp`): 16-byte file header, records with length, sequence number, type, payload and CRC32. Format: `docs/design-decisions/journal-format.md`.
- Command codec: new-order and cancel commands, fixed little-endian layout, journaled before they are applied.
- Atomic snapshot: temp file, fdatasync, rename, directory fsync. CRC-protected, stores `last_seq`.
- `recover_book`: loads the snapshot if valid, otherwise replays from sequence 1, then replays the journal tail.

## Test results (from this session)
Normal build, full suite (`raw/recovery-ctest.txt`):
```
100% tests passed, 0 tests failed out of 115
Total Test time (real) =   4.13 sec
```
ASan + UBSan build, recovery tests (`raw/recovery-asan.txt`):
```
100% tests passed, 0 tests failed out of 14
Total Test time (real) =  24.77 sec
```

## What the tests establish
| Scenario | Test | Result checked |
|---|---|---|
| Write then read | `Journal.RoundTrip` | all records returned in order |
| Torn last record, every cut point inside it | `Journal.TruncatedTailAtEveryCutPoint` | status TruncatedTail, previous records intact |
| Reopen after torn tail | `Journal.ReopenTruncatesTornTailAndContinuesSequence` | tail removed, sequence continues without a gap |
| Byte flipped inside a middle record | `Journal.CorruptionInMiddleIsDetectedNotSkipped` | CorruptMiddle, writer refuses to open |
| Not a journal file | `Journal.BadHeader` | BadHeader |
| Process killed with SIGKILL during appends (20 rounds, varying delay) | `Journal.SurvivesKill9DuringAppends` | Clean or TruncatedTail, at least one record, reopen works |
| Full journal replay | `ReplayRecovery.FullJournalReproducesBookAndTrades` | trades and final book equal the original (4 seeds, 5000 commands, includes invalid orders) |
| Torn journal at many points | `ReplayRecovery.TornJournalRecoversExactPrefixState` | recovered state equals direct execution of exactly the surviving prefix |
| Snapshot plus tail | `SnapshotRecovery.SnapshotPlusTailEqualsOriginal` | final book and post-snapshot trades equal the original |
| Missing snapshot | `SnapshotRecovery.MissingSnapshotFallsBackToFullReplay` | full replay, same state |
| Corrupt snapshot | `SnapshotRecovery.CorruptSnapshotIsDetectedAndFullReplayUsed` | detected, full replay, same state |
| Truncated snapshot | `SnapshotRecovery.TruncatedSnapshotIsCorrupt` | never accepted |
| Snapshot newer than journal | `SnapshotRecovery.SnapshotAheadOfJournalIsRejected` | recovery returns false |
| Torn journal tail with a snapshot | `SnapshotRecovery.TornJournalTailWithSnapshot` | state equals the first N-1 commands |

## Guarantees claimed (and their scope)
1. If the journal is Clean or has a torn tail, recovery yields the state of replaying exactly the valid prefix. Tested on synthetic command streams of 400 to 5,000 commands.
2. Damage that is not a torn tail (bad header, corruption followed by valid data, sequence gap) is reported and recovery refuses; records are never skipped silently.
3. A damaged or missing snapshot never produces a wrong book; recovery falls back to full replay.
4. A process crash (SIGKILL) after `write()` returns does not lose or corrupt journaled records beyond a torn final record.

## Not claimed / not tested
- Power failure or OS crash. Cannot be simulated reliably under WSL2. `Durable` mode calls fdatasync, but the tests do not prove its effect.
- Durable versus Buffered difference is not measured (no write-latency benchmark yet).
- The snapshot's contents are not cross-checked against the journal; only `last_seq <= journal length` is verified. A snapshot with a valid CRC but wrong contents would be trusted.
- Corruption is tested at a few positions (one byte in a middle record, one in a snapshot), not exhaustively.
- Trades before a snapshot are not reconstructed after recovery.
- The kill -9 test depends on timing; it samples crash points but does not enumerate them.
- No fsync failure injection, no disk-full test, no concurrent writers (the journal is single-writer, single-threaded).
- Torn writes inside the 16-byte file header are only covered by the BadHeader rule.

## Next
Write-latency benchmark for None, Buffered and Durable modes, using the same method as the Phase 5 report.
