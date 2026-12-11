# Phase 13A: OUCH input subset and deterministic risk gateway lab

This is an isolated in-process experiment using the existing single-instrument OrderBook. It is not a Nasdaq-certified gateway, a live exchange connection, or a replacement for the TCP or WASM path.

Source: Nasdaq OUCH 5.0 Order Entry Specification (October 2025), sections 1.2, 2.1, 2.3, https://www.nasdaqtrader.com/content/technicalsupport/specifications/TradingProducts/Ouch5.0.pdf .

## Supported logical message bodies

* O: 47 bytes, no optional appendage. Big-endian numeric fields, unsigned price with four implied decimals. Symbol exactly `APEX    `, buy/sell only, visible principal order, non-ISO continuous market. Day or IOC, positive limit price up to 1,999,999,900 ticks and quantity 1..999,999. Day behaves as a resting limit until execution or cancellation; no trading calendar yet. IOC uses limit matching followed by synchronous removal of any remainder before returning. No externally observable intermediate state is exposed by this lab.
* X: 9 bytes or 11 bytes with zero appendage length. Full cancel only (intended total quantity zero). Partial cancel, replace, modify, hidden orders, short-sale markers, market-price sentinels and all appendages are rejected by this lab.
* Input is a complete body, not a TCP stream. No SoupBinTCP, outbound OUCH serialization, market data, authenticated sessions or persistent sequencing. Results are internal enums, not official OUCH reject or execution messages. Account IDs are trusted caller inputs. Do not connect to external venues.

## Risk rules

Account state is fixed at construction; a gateway exclusively owns a fresh book. A valid decoded O with a reference strictly above the account high-water mark consumes that reference, even on business rejection. Lower/equal references do not execute. Gaps are permitted. Malformed messages do not advance the mark. Each active order has a unique internal ID `(account << 32) | ref`. X only accesses orders belonging to the calling account. A second X against an absent order returns an internal UnknownOrder outcome. No original-result replay or persistence is provided.

Per-account limits: order size, static price collar, per-order notional, aggregate remaining open-order notional (gross, both sides; valued at each order's limit price), open-order count and entry disable. Cancellation remains possible when disabled. A global active order count is bounded. Admission reserves the entire incoming order conservatively, even if it might immediately execute. The gate can therefore reject marketable orders at capacity. Executions release reservation for both sides, and full cancels/IOC remainder release remaining reservation. Notional uses integer tick-shares, not floating point currency. This is not a position, P&L, credit, short-sale, dynamic collar or message-rate risk system. Self-trades are not prevented. The map allocates; no allocation-free or latency claim is made. Any unexpected engine outcome or exception poisons the gateway; restart/recovery is out of scope. No thread safety: single writer only.

## Verification

`OPS=10000 SAN_OPS=1000 bash scripts/run_ouch_gateway.sh "$(mktemp -d)"`

Default release: directed tests plus 100,000 commands per seed (42, 123, 2027). Sanitized: directed plus 10,000 per seed. Golden message fixtures, malformed sizes/fields, FIFO, IOC, per-account duplicate rejection, ownership isolation, reservation release, risk limits, full capacity and disable/cancel paths. Two independent gateway instances execute identical streams and compare outcomes, trade lists, periodic book snapshots, account state and ledger totals. This checks repeatability, not crash recovery or independent matching-oracle equivalence. A later phase must add persistent deduplication, an independent reference model, cancel-replace, position controls and transport.

The Phase 12C archived evidence documents workload-specific comparative results; experimental books remain out of the live server. This gateway also leaves all existing source and website files untouched.
