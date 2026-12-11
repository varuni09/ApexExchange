# Phase 13D: participant exposure and execution accounting

## Scope

Experimental in-process single-instrument gateway. Accounts start flat. No changes to the native matching engine, OUCH wire format or website. No authentication, margin, market marks, fees, P&L, daily reset, rate limits, cross-instrument risk or durable session recovery.

## Risk contract

For signed executed position P, outstanding buy quantity B and outstanding sell quantity S, enforce independently `P + B <= max_long_qty` and `S - P <= max_short_qty`. Do not offset outstanding orders: the opposite side may never fill. New orders reserve their entire quantity even for IOC/FOK, a deliberately conservative rule. Replace credits only the remaining quantity and notional of the old order on its unchanged side. Existing Phase 13B reference consumption applies to risk rejections.

Separate buy and sell open-notional caps measure remaining quantity times limit price, in ticks times shares, in addition to the combined open-notional cap. These are commitment measures, not marked-to-market exposure or maximum loss.

Track actual gross buy/sell execution notional at execution price, not the submitted limit. Buy fills increase position; sell fills decrease it. Permitted self-trades count both legs in gross turnover and net to zero position. Cash flow can be derived as sold minus bought notional using an appropriately wide signed representation.

The optional lifetime gross turnover budget `max_execution_notional` covers executed gross notional plus conservative outstanding reservations. Buy orders reserve limit price times quantity; sell orders reserve global maximum admissible price times quantity, since price improvement can increase sell turnover. Fills release the reservation and add actual notional; cancellations release without execution. No automatic reset. Default turnover and directional caps are uint64 max; position bounds must be at most 10^12 shares per side. Subtraction-based budget checks avoid overflow. Sell reservations can be overly restrictive by design. Execution price must be positive, inside the global domain and within both limits. Unexpected inconsistencies poison the gateway; exception rollback is not promised.

Trusted control-plane `kill_switch(owner)` disables entry/replace and cancels that owner's outstanding orders in ascending ID order. It releases commitments but retains position, execution counters and reference high-water mark. Manual cancel remains allowed while disabled. `disable(owner,false)` explicitly reenables. Neither control is an OUCH wire message. The kill switch scans the active map, does not liquidate positions, and is not crash-atomic or durable. Single-writer only.

## Verification

Retain all previous directed tests. Add worst-case long and short bounds, non-netting, directional notional caps, partial cancel and replacement credit, actual maker/taker execution prices, IOC position rejection, turnover exhaustion, self-trade accounting and kill-switch isolation/repeat/reenable. Three seeded streams compare the two existing native books. A separate test ledger derives signed positions and executed gross notional from reported trades and compares after each command. Periodic snapshot checks reconcile outstanding quantities and reservations. This is an independent accounting check, not a complete semantic oracle. Randomized position limits bind; turnover and kill-switch boundaries are covered by directed tests.

```bash
OPS=10000 SAN_OPS=1000 bash scripts/run_ouch_gateway.sh "$(mktemp -d /tmp/apex-risk-smoke.XXXXXX)"
```

Full CI defaults: 100,000 commands/seed Release, 10,000/seed ASan/UBSan. New `exposure_rejections` counts intentional business outcomes. Prior evidence archived unmodified in `phase13c-evidence/`. No latency or throughput claim.
