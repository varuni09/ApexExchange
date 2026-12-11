# Phase 15C1 — Independent commit watermark

## Contract

`apex_committed_session PORT JOURNAL` uses a distinct APX3 journal and a mandatory
`JOURNAL.commit` sidecar. New paths must not exist; there is no automatic migration
from APX1/APX2. Keep both files together on a local Linux filesystem. A single
exclusive journal lock protects cooperating writers; never rename or replace a
live journal or run different binaries against the same path. No snapshot or log
compaction is implemented.

For each admitted business request the server synchronizes the input record,
applies it, synchronizes the exact output record, then advances the watermark.
The watermark is written to a uniquely named temporary file in the same directory,
fsynced, closed, renamed over the old marker and followed by directory fsync.
Only after all those steps succeed may the reply be enqueued. Any error is fatal
to the serving process. A complete input without an output is still an irrevocable
intent, including an input visible on restart that may not have been acknowledged.

## Recovery

The 24-byte big-endian marker stores magic `AWC1`, committed global sequence (u64),
end offset (u64), and CRC32 of the first 20 bytes. Recovery refuses missing or
invalid markers, missing journals when a marker exists, journals shorter than the
committed offset, CRC errors, wrong record sequences, wrong committed boundaries,
and regenerated replies different from stored bytes. Incomplete tails beyond the
marker can be repaired; complete inputs are replayed and missing outputs generated.
A complete suffix is synced before promoting the marker. The server does not
listen until replay and invariant checks succeed. The marker is not a state snapshot.

Creation can fail between creating the log and publishing the initial marker;
that leaves an unusable pair that must be inspected by an operator rather than
silently repaired. Crash-left temporary files are ignored, not automatically
promoted. Remove them only with the server stopped and after inspecting evidence.

## Reproduce

Run `scripts/run_persistent_session.sh` with an empty output directory. It builds
and verifies APX1, APX2 and APX3 in Release and ASan/UBSan modes. The new independent
Python suite checks all truncations of an acknowledged final command, the same
tails with an earlier marker, malformed/missing markers, missing journal, complete
record corruption, a valid-CRC incorrect marker boundary, exclusive writer locking,
and five deterministic process-death boundaries. The ordinary TCP fixtures run
against all three binaries. Test environment hooks intentionally kill only the lab
server; do not set them in normal operation.

## Limitations and next steps

The sidecar provides an independently persisted logical boundary, not redundancy:
it may reside on the same device. Coordinated loss/rollback of both files, a
well-formed stale marker combined with journal loss, wrong copied marker/log pairs,
and malicious changes are not ruled out. CRC is not cryptographic authentication.
The test simulates process death and byte truncation, not real storage power loss,
write-cache behavior or fsync failure. The sync-per-command policy has not been
benchmarked and adds filesystem operations. Snapshotting complete session, risk
and matching state, atomic snapshot publication, replication, durable fencing and
quorum commit remain open. A snapshot is not a substitute for a committed log.
