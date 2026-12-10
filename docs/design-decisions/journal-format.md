# Journal format and durability (Phase 7a)

## What is journaled
Every inbound command (new order, cancel, later modify) is journaled BEFORE it is applied to the book,
including commands the engine later rejects. Reason: replay feeds the same command stream to the
engine and must reproduce the same rejections and the same state. Outputs (trades, acks) are not
journaled; they are derived.

## File layout (all integers little-endian, fixed width, no struct dumping)
File header, 16 bytes:
| offset | size | field |
|---|---|---|
| 0 | 4 | magic 0x4150_4A4E ("APJN") |
| 4 | 2 | version (1) |
| 6 | 2 | reserved (0) |
| 8 | 8 | reserved (0) |

Record, 20 + payload_len bytes:
| offset | size | field |
|---|---|---|
| 0 | 4 | payload_len (max 1 MiB) |
| 4 | 8 | seq (first record is 1, each next is previous + 1) |
| 12 | 2 | type (application defined) |
| 14 | 2 | flags (0) |
| 16 | payload_len | payload |
| 16 + payload_len | 4 | crc32 (IEEE) over bytes [0, 16 + payload_len) |

## Event states and what survives
| State | Process crash (kill -9) | Power failure / OS crash |
|---|---|---|
| In engine memory only | lost | lost |
| In user-space buffer (not yet write()) | lost | lost |
| In OS page cache (write() returned) | survives | may be lost |
| On disk (fdatasync() returned) | survives | survives (assuming honest storage) |
| Acknowledged to client | depends on ack policy below | depends on ack policy below |

The writer calls write() directly (no user-space buffer), so row 2 does not exist in the implementation.

## Ack policy
- Mode `Durable`: ack only after fdatasync(). No acknowledged command is lost on power failure. Slowest.
- Mode `Buffered`: ack after write(). Acknowledged commands survive a process crash but can be lost on power failure.
- Mode `None`: ack before write(). Acknowledged commands can be lost on process crash. Benchmark use only.
Guarantee claimed and tested: after recovery, the state equals the state produced by replaying exactly the
records that were fsync'd (Durable) or written (Buffered, process crash only). No guarantee is claimed for
power failure in Buffered mode, and power failure itself is not tested (cannot be simulated reliably in WSL2).

## Recovery algorithm
open file; if size < 16 or bad magic/version -> BadHeader
pos = 16; expected_seq = 1
loop:
  if pos == size -> Clean
  if size - pos < 20 -> TruncatedTail (valid_bytes = pos)
  len = u32 at pos; if len > MAX -> CorruptMiddle if more data can follow, else TruncatedTail (see below)
  end = pos + 16 + len + 4
  if end > size -> TruncatedTail
  if crc mismatch:
      if end == size -> TruncatedTail (last record torn / garbled)
      else -> CorruptMiddle (valid data follows a bad record)
  if seq != expected_seq -> SequenceGap (stop)
  accept record; pos = end; expected_seq++
Action: Clean -> proceed. TruncatedTail -> ftruncate to valid_bytes and proceed.
CorruptMiddle / SequenceGap / BadHeader -> refuse to start, report offset. Never silently skip records.
For a bad `len` we treat the record as TruncatedTail only if at most 20 + MAX bytes remain after pos, else CorruptMiddle.

## Known limitations
- A torn write whose garbage happens to satisfy the CRC is not detected (probability about 2^-32).
- A corrupted last record is indistinguishable from a torn last record; both are dropped.
- Directory fsync after file creation is not done in v1.
- Disks that lie about fsync are out of scope.
