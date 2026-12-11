# Phase 14C: bounded response dispatch and slow-consumer isolation

## Contract

One ingress thread routes commands to single-writer shards through bounded SPSC queues. Each matching worker publishes the original command index to its own bounded completion ring after applying the command and recording its outcome. A single dispatcher polls the completion rings round-robin, correlates replies by ingress index, and owns four bounded logical client mailboxes. Healthy logical sinks drain immediately; one intentionally stalled sink never reads. This is an in-process model, not a TCP server.

If a completion ring is full, its worker waits; it does not silently discard a completion. If a client mailbox is full, the dispatcher marks that client disconnected, marks queued and subsequent replies for that client undeliverable, and continues servicing the other clients. Ingress rejects commands for a client once it observes disconnection; races can leave previously admitted commands in flight. An undeliverable response does not undo a match. Durable reply recovery and exactly-once retry remain later work. Cross-shard responses may arrive out of ingress order, and are correlated rather than globally reordered. No participant ownership, risk or cancellation-on-disconnect guarantee is added by this lab.

The experiment ledger and trade histories are pre-sized to a finite workload (with dynamic growth possible for trade buffers); the mailboxes are bounded in item count, not an allocation-free design. This is not a continuously running bounded-memory production server. It uses the existing native OrderBook and serial replay of exactly the admitted stream; the replay is not an independent matching semantics oracle.

## Reproduce

```bash
OPS=10000 SAN_OPS=1000 SEEDS=42 REPS=1 WORKERS="1 2" CAPS=64 RATES=1000000 bash scripts/run_response_dispatch.sh "$(mktemp -d)"
```

The full default experiment on four logical CPUs produces 144 runs, 14.4M attempted commands, plus separate sanitizer runs. Two CPUs are reserved for ingress and dispatcher; unsupported worker counts are skipped. Two traffic modes, three seeds, two repetitions, two queue sizes and three arrival rates. `TSAN=1` enables a separate ThreadSanitizer build; unsupported runtimes fail explicitly.

## Acceptance

- Deterministic prequeued test: 64 admitted, 48 delivered to healthy clients and 16 undeliverable for stalled client, exactly one disconnect. A healthy control delivers all 64. Dispatcher is deliberately gated until ingress finishes and a completion ring reports full; no sleep-based timing assumptions.
- Every attempted command is admitted, queue-rejected, or closed-client-rejected, exactly once.
- Every admitted command matches serial replay in response, trade history and final snapshot; every admitted reply is delivered or explicitly undeliverable. No healthy reply is undeliverable.
- ASan/UBSan test the same directed scenario and live scheduled arrival workloads.

Completed throughput includes routing, matching and dispatch/drain, not physical network or persistence. Delivered P99 is measured from scheduled arrival to simulated sink consumption. Dispatch P99 includes all admitted completions from matching end to dispatch. Rejected/undeliverable outcomes are reported alongside delivered latency. A zero-sample percentile is recorded as zero, not evidence of low latency. Completion-full count records commands whose first publication attempt encountered a full ring, not spin iterations. Different modes may admit different command streams; throughput comparisons are descriptive, not identical-workload matching microbenchmarks.

## Prior evidence

`phase14b-evidence/` preserves the uploaded Phase 14B archive (all nine checksums verified). It reports 216 runs, 21.6M attempted, 18,800,692 admitted and 2,799,308 rejected, with exact admitted-stream replay. At 8M offered/s and 64-slot queues balanced throughput rose from 3.338M/s (one worker) to 7.941M/s (three workers). This prior virtualized-runner result is not a prediction for Phase 14C.
