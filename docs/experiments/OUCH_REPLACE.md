# Phase 13B — Partial cancel and replace semantics

## Source and scope

Nasdaq OUCH 5.0 Order Entry Specification, October 2025, sections 2.2 and 2.3: https://www.nasdaqtrader.com/content/technicalsupport/specifications/TradingProducts/Ouch5.0.pdf . This is an in-process experimental subset extending Phase 13A, not Nasdaq compliance or a venue connection. The Phase 13A report describes the earlier behaviour; this document supersedes its X-only-full-cancel restriction.

X accepts 9 or 11 bytes with no appendage. Its unsigned 32-bit quantity is the intended lifetime total, not the quantity to remove. Given cumulative executions F and current leaves L, new leaves are min(L,max(0,target-F)). Zero cancels all. No increase is permitted. A no-op yields the internal NoChange result; absent orders yield UnknownOrder. In-place reduction preserves time priority, and releases only the removed amount of reservation. No external acknowledgements yet.

U accepts a 40-byte body with no appendage, positive reference numbers, positive total quantity below one million, positive bounded price, Day/IOC, visible and non-ISO fields. The replacement inherits side and symbol, with a fresh increasing account reference. Lifetime total includes executions on previous versions. A successful replacement cancels the prior ID and submits the new leaves under a fresh ID, always losing time priority (even at the same price). The new version carries forward cumulative executed quantity. Old IDs no longer refer to the active order. No side-change, hidden orders or other optional fields are supported.

## Explicit local policies (not the complete Nasdaq protocol)

Valid new entry and replace reference attempts consume the high-water mark even on a business rejection. Unknown targets, a disabled account, a quantity at or below the chain's executed count, or risk rejection leave the original order unchanged. Actual venue rules can differ, including canceling an original order or ignoring requests in some circumstances. X remains allowed on disabled accounts. Notional and order-size checks apply to the new remaining quantity; replacement is credited for the old open-order slot and remaining notional before admission. No position or credit controls yet. Gateway remains single-writer; accepted U is a cancel followed by submit, with no observer between them. This is business-rejection atomicity, not exception/crash atomicity: an unexpected exception poisons the gateway and requires recovery, which is still unimplemented. No persistent request outcomes or official outbound messages yet.

## Native change

BasicOrderBook::reduce_quantity performs an indexed lookup and in-place update of a resting list node, or calls existing cancel for zero. No existing matching, cancellation, network or WASM interfaces are changed. The dense/paged experimental books do not yet implement this API. No allocation or latency claims are made for the gateway.

## Verification

Run `OPS=10000 SAN_OPS=1000 bash scripts/run_ouch_gateway.sh "$(mktemp -d)"` and the ordinary native CTest suite. Existing `ouch-gateway.yml` runs Release and ASan/UBSan tests, with the same artifact name. Directed checks cover literal U fixture, truncation, appendages, X after fill, no increase, preserved FIFO on X, lost FIFO on U, chain fills across U, changed prices, old-reference isolation, crossing replacement, risk rejection and full-capacity replacement. Randomized streams compare ordinary and free-list touched native backends (same algorithm with different node allocation policies); this is not an independent semantic oracle. Both instances' state and risk totals are checked periodically. Tests record counts of attempted U and partial X, not just successful outcomes. All prior Phase 13A evidence is archived unchanged.
