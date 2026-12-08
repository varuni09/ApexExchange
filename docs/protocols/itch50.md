# Nasdaq TotalView-ITCH 5.0 support

Source of truth: [Nasdaq TotalView-ITCH 5.0 specification](https://www.nasdaqtrader.com/content/technicalsupport/specifications/dataproducts/NQTVITCHspecification.pdf).

Code: `include/apex/marketdata/itch.hpp`, `src/marketdata/itch.cpp`,
`include/apex/marketdata/frame_reader.hpp`, `src/marketdata/frame_reader.cpp`.

## Wire conventions

- All integers are **big-endian**. Decoding uses byte shifts, so it is correct on
  any host CPU, whatever its own byte order.
- **Price(4):** unsigned 32-bit integer with 4 implied decimal places. This is the
  same as ApexExchange's tick convention (1 tick = $0.0001), so no conversion is needed.
- **Timestamp:** 6-byte unsigned integer, nanoseconds since midnight.
- **Alpha fields:** fixed-width ASCII, right-padded with spaces.
- Every message starts with the same 11-byte header:
  type (1), stock locate (2), tracking number (2), timestamp (6).

## File framing

Nasdaq's sample files store each message with a 2-byte big-endian length prefix
in front of it. `FrameReader` splits the stream into messages and reports a
truncated final frame as `Truncated`, not as a clean end.

## Message support

**Decoded** means every field listed in the code is extracted and tested.
**Recognised** means the type and exact length are validated and the header is
decoded, but the body is not.

| Type | Name | Length | Status | Order-book effect (Phase 4b) |
|---|---|---|---|---|
| S | System Event | 12 | Decoded | None (session state) |
| R | Stock Directory | 39 | Decoded (stock, market category, financial status, round lot size, round lots only) | Maps stock locate → symbol |
| A | Add Order (no attribution) | 36 | Decoded | Add visible order |
| F | Add Order with MPID | 40 | Decoded | Add visible order |
| E | Order Executed | 31 | Decoded | Reduce order shares |
| C | Order Executed With Price | 36 | Decoded | Reduce order shares |
| X | Order Cancel | 23 | Decoded | Reduce order shares (partial cancel) |
| D | Order Delete | 19 | Decoded | Remove order |
| U | Order Replace | 35 | Decoded | Remove original, add new order (loses time priority) |
| P | Trade (non-cross) | 44 | Decoded | None: execution of a **non-displayed** order |
| Q | Cross Trade | 40 | Decoded | None |
| B | Broken Trade | 19 | Decoded | None |
| H | Stock Trading Action | 25 | Recognised | — |
| Y | Reg SHO Restriction | 20 | Recognised | — |
| L | Market Participant Position | 26 | Recognised | — |
| V | MWCB Decline Level | 35 | Recognised | — |
| W | MWCB Status | 12 | Recognised | — |
| K | IPO Quoting Period Update | 28 | Recognised | — |
| J | LULD Auction Collar | 35 | Recognised | — |
| h | Operational Halt | 21 | Recognised | — |
| I | Net Order Imbalance Indicator | 50 | Recognised | — |
| N | Retail Price Improvement Indicator | 20 | Recognised | — |
| O | DLCR Price Discovery | 48 | Recognised | — |

Any other first byte is reported as `UnknownType`.

## Validation performed

- Empty messages → `Empty`.
- Unknown type byte → `UnknownType`.
- Length must equal the spec length **exactly** for that type → otherwise `WrongLength`.
  The length check happens before any field is read, so the parser never reads
  outside the message.
- Add Order side must be `'B'` or `'S'` → otherwise `InvalidField`.

Not validated yet: printable flags, event codes, cross types, and the Trade (P)
side indicator. These are kept as raw characters.

## Important: ITCH messages are not order submissions

ITCH reports the **results** of Nasdaq's matching engine. An Add Order message
says an order is now resting in Nasdaq's book; an Order Executed message says
part of it traded. Replaying ITCH means *applying* these events to a book. It
does not mean running them through ApexExchange's matching engine, which would
match orders a second time and produce wrong results. Phase 4b therefore uses a
separate replay book.

## Testing

- `tests/unit/itch_parser_test.cpp`: every decoded type built byte by byte from
  the spec; every known type rejected when one byte short or long; invalid side;
  unknown type; empty message; output unchanged on failure.
- `tests/unit/frame_reader_test.cpp`: clean end, truncated prefix, truncated body,
  zero-length frame, 200,000 frames across buffer refills, maximum 65,535-byte frame.
- `tests/fuzz/itch_random_bytes_test.cpp`: 200,000 random messages and 2,000 random
  streams. Run under AddressSanitizer in CI.

## Known limitations

- Lengths come from the ITCH 5.0 spec; older files may predate some message types (e.g. `O`).
- The random-bytes test is seeded random testing, not coverage-guided fuzzing.
- Not yet validated end-to-end against an independent decoder.
