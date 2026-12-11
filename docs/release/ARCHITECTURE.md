# Architecture and evidence boundary

## Operational research path

`apps/persistent_session_lab` is the integrated research-server family. Build `apex_fenced_session` (check the CMake target list for all variants). `apps/ouch_gateway_lab` provides request decoding, account ownership, risk, and execution-policy preflight. The native book remains the performance baseline; `APEX_FLAT_BOOK=ON` selects the bounded candidate in supported builds. See the [release README](../../README.md) for the primary diagram.

Commands passing transport/session checks are sequenced into the durable journal before applying risk and matching. Business rejects are included. Committed replies are verified on replay; output streams are generated deterministically and tested against live/replay transcripts. Not every transport rejection or output byte is itself independently committed and compared by the replica before acknowledgement. A complete event-level consensus contract is not established.

The replication path compares business responses across two processes. An authority confirms primary termination before promoting the standby and advancing the epoch. The promoted process can operate without redundancy; both nodes share the same host failure domain. The journal, snapshot, and watermark have process-crash tests, but no block-device loss validation. Snapshot recovery retains the full journal; no compaction claim.

OUCH order reports and drop copy use separate bounded histories. ITCH A/E/X/D updates are derived from committed state changes and published over loopback UDP unicast with bounded Mold retransmission. Subscriber tests reconstruct visible order state. Demo credentials, synthetic timestamps and local reject codes are not production semantics.

## Latency budget: measurement status, not targets

| Stage | Available evidence | Measurement status |
|---|---|---|
| Ingress / framing / sequencing | Decoder fuzzing and session tests | No isolated stage latency |
| Risk and matching | Historical passive book-maintenance loop timing; separate synthetic core/shard experiments | Not directly comparable to per-request gateway latency |
| Local journal and commit watermark | Fault and recovery tests | No isolated stage latency |
| Replica agreement | Two-process exact response tests | Not timed in hardware burst run |
| Report and feed serialization | Byte-identical fixture/transcript comparisons | No isolated stage latency |
| Queueing, socket delivery, client decode | Scheduled application-loopback latency, single committed server | End-to-end combined P99.99 54.21/59.93 seconds under offered bursts; cannot assign cause or budget to individual stages |

The end-to-end result includes scheduled waiting, not only service. No stage-by-stage numerical budget can be justified from these measurements. Hardware run used i5-1334U, GCC 13.3, WSL2, logical CPUs 0/1; `perf` not available for the kernel. See [RESULTS](RESULTS.md) and archived environment/compile-command logs.

## Experiment index

The following labs remain explicitly **research artifacts**, not part of the recommended operational path. Their source and tests are retained for reproducibility (some runners depend on them). Do not remove or relocate them without auditing references.

- Offline sharding / live queues / response dispatch / shared multi-instrument risk: `apps/sharded_book_lab`, `apps/live_shard_lab`, `apps/response_dispatch_lab`, `apps/multi_risk_lab`.
- Historical performance: `apps/real_itch_bench`, `apps/hardware_profile`.
- Adversarial correctness: `apps/adversarial_lab`; extracts the actual queue implementation from `apps/live_shard_lab`.
- Earlier performance and gateway experiments: [experiment reports](../experiments/).

No additional architecture feature is a release requirement for this research snapshot. Limitations remain visible rather than represented as completed experiments.
