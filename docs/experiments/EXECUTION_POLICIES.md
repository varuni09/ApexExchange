# Phase 13C — Local execution policies

## Contract

The restricted OUCH decoder is unchanged. `Gateway::handle(owner, bytes, policy)` accepts trusted, in-process local policy metadata. The default preserves Phase 13B behaviour. These are not claims of OUCH wire compliance. Normal and IOC can use self-trade prevention. FOK and post-only require the Day wire time-in-force in this laboratory; cancel messages cannot carry an execution policy. Invalid combinations fail before reference consumption.

* Fill-or-kill: the entire remaining quantity must be executable at eligible prices, otherwise reject without executing or resting anything. For replacement, remaining quantity excludes cumulative previous fills.
* Post-only: reject if any eligible opposite-side order exists. Otherwise rest normally with price-time priority.
* Self-trade prevention: reject the whole incoming order or replacement if its prospective execution would reach an order belonging to the same account, even if external liquidity precedes it. Do not cancel makers or execute partial trades. Own orders beyond the amount that would execute do not cause rejection. This is an explicit local policy, not a claim about a particular venue's STP rules.
* Precedence: decode/account/policy validation, duplicate/reference handling, existing business risk checks, then execution preflight. Post-only crossing takes precedence over STP. FOK+STP reports self-trade when the prospective prefix reaches own liquidity; otherwise insufficient liquidity if not fully executable. A business-rejected new/replace reference remains consumed as in Phase 13B. Resting book and reservations remain unchanged on these rejections.
* Replacements are preflighted before removing the original order. Ordinary business rejection preserves old quantity and priority. Exception/crash atomicity is not established; unexpected engine outcomes poison the gateway.

## Implementation and limits

A single writer uses the existing priority-ordered `snapshot()` to inspect prospective fills, then uses the ordinary matching engine. There is no intervening writer. The preflight allocates a snapshot and is O(number of resting orders); this is a correctness-first laboratory implementation, not the allocation-free dense-book hot path. It is not a network protocol, does not persist policies or request identity, and does not add position limits. The same policy implementation runs over both native backend types in replay tests, so replay agreement is not an independent semantic oracle.

## Verification

The existing Phase 13A/B directed tests are retained. Added directed tests cover price boundaries, FIFO, exact and insufficient FOK, post-only rest/reject, both sides, own order at or beyond the fill boundary, IOC+STP, policy conflicts, and reject-preserving replacement. Randomized tests mix local policies and check replay equivalence, ledger invariants, no mutations on policy rejection, complete FOK fills, no post-only executions and no same-account trades under STP. Counts are attempted policies, not successes. Policy counts can overlap.

Run from repository root:

```bash
OPS=10000 SAN_OPS=1000 bash scripts/run_ouch_gateway.sh "$(mktemp -d /tmp/apex-policy-smoke.XXXXXX)"
```

The existing OUCH workflow runs 100,000 operations per seed in Release and 10,000 under sanitizers. Prior Phase 13B runner evidence is archived in `phase13b-evidence/` without modification. New measurements must be generated from the new commit. No latency or throughput claim is made here.
