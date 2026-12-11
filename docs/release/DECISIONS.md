# Rejected designs and decisions

| Hypothesis / design | Evidence | Decision |
|---|---|---|
| Flat book will improve real historical book maintenance | Original 8.55M native vs 6.01M flat events/s; pinned 9.78M vs 6.51M | Retain native default; candidate remains opt-in. A cache-locality explanation needs PMU data, which is unavailable. |
| Synchronous durable acknowledgement can be called low latency | All 40,000 replies correct, but scheduled tail latency measured in seconds in the single-server burst runs | Preserve correctness contract; do not claim low-latency full exchange. No optimization claim without profiling. |
| Two independent servers are enough for unrestricted automatic failover | Process fencing tests establish single-host safety, not distributed network partition safety | Limit scope to one host and explicitly fail closed where tested. |
| Snapshot and process termination tests prove power-loss durability | Truncation, SIGKILL, and injected sync errors tested; no physical/block-level write loss | Not claimed. Keep the journal and watermark, no unsafe compaction. |
| Stress + abstract model prove the queue under C++ weak memory | FIFO stress and bounded model pass; herd7 not run | No formal memory-model proof. |
| Kernel bypass or additional feature development is warranted | No hardware PMU or stage attribution | No io_uring/AF_XDP/kernel-bypass claim. Freeze the feature set. |

## Older reports

Earlier journal-format experiments are historical context, not current release metrics. The old README statement that experiments 008/009 were not re-measured is superseded by the later v2 rerun; consult the repository's experiment 011 and rerun reports for their exact conclusions. The original README is preserved for history, not authoritative release claims.

The flat-versus-native result is a refuted performance hypothesis on one symbol and one day; it does not imply the flat design loses on every workload. The benchmark maintains historical visible orders and does not simulate new aggressive matches. The latency experiment does not identify an isolated `fsync` cost, so no stage-level attribution is asserted.
