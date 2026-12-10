
- 2026-12-10: Experiment 005 (std::pmr pool) finished. Pooled is ~28% slower than malloc. Next: diagnose, then Experiment 006.
- 2026-12-10: Experiment 006 (free-list pool) measured: -25% run time vs malloc, p50 -16%, but p99.9 +90%. Next: 006b (chunk page pre-touch) to test the tail.
- 2026-12-10: Experiment 006b done. The p99.9 regression was page faults (3,936 per run vs 0 for malloc); pre-touching chunk pages fixes it. Candidate next: 007 (pre-size and pre-touch the pool before the first order).
- 2026-12-10: Phase 5 summary written (docs/engineering-reports/phase5-summary.md): p50 -31.5%, max -87%, tail percentiles unchanged. Phase 5 complete.
- 2026-12-10: Phase 7 (journal, snapshots, recovery) tests and report: docs/engineering-reports/phase7-recovery.md.
- 2026-12-10: Journal write-latency benchmark done: docs/engineering-reports/phase7-journal-latency.md. Phase 7 complete.
- 2026-12-10: Phase 6a (epoll TCP server, framing, journaled commands) done. 9 Wire/Server tests pass in the normal build and under TSan (GCC, ASLR disabled via setarch). Smoke test: recovery on restart verified.
- 2026-12-10: Phase 6b done: trading client and round-trip benchmark (docs/engineering-reports/phase6b-network-latency.md). Engine is about 0.2% of the localhost round trip.
- 2026-12-10: Phase 6c done: --sync-every option, pipelined client, throughput report (docs/engineering-reports/phase6c-pipeline-throughput.md).
