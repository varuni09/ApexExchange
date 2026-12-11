# Release evidence (archived runs)

- protocol: 39 manifest entries verified
- engine: 41 manifest entries verified
- historical: 12 manifest entries verified
- adversarial: 15 manifest entries verified
- hardware: 35 manifest entries verified

Historical messages scanned: 268,744,780; AAPL events: 1,512,179.

Replay checkpoint SHA-256: `7500fafb5d45ae06d999e7f51d730a980a1875201ac8f069e0de774af154ef3d`. (Original trace/checkpoint files not bundled.)

| Timed passive book maintenance | Native events/s | Flat events/s | Flat slower |
|---|---:|---:|---:|
| Original | 8,550,210 | 6,011,477 | 29.69% |
| Pinned | 9,780,772 | 6,512,179 | 33.42% |

WSL2; pinned logical CPUs, not isolated physical cores. Hardware counters unavailable.

| Offered commands/s | Verified | P50 (s) | P99 (s) | P99.9 (s) | P99.99 (s) | Max (s) |
|---:|---:|---:|---:|---:|---:|---:|
| 1,000 | 20,000 | 30.84 | 53.94 | 54.19 | 54.21 | 54.21 |
| 4,000 | 20,000 | 31.24 | 59.51 | 59.91 | 59.93 | 59.93 |

Scheduled application-loopback latency, single synchronous committed server, no replica. P99.99 has only about two tail observations per run. Not physical wire latency.

| Differential commands | Release | ASan/UBSan |
|---|---:|---:|
| Shared-gateway policies | 300,000 | 30,000 |
| Direct core operations (candidate allocation audit) | 300,000 | 30,000 |

Protocol transcripts (SHA-256 of bundled Release bytes):

- release-events.txt: `09ce5d197309827b54a2821ada08cb0e29aacbc3996f1f887f1148fd96bda947`
- release-mold.bin: `cb1e5eb28bd5c3a7b634fc1dabff64f396c0a7802ff07900f7a891d3d569522d`
- release-ouch-output.bin: `94cc97b3f6e583ea672e38cccfa2a68f624f6baa8b492f29fa52723d4efb6f6d`

For fault, fuzzing and failover logs see the archived ZIPs. Checksums establish archive consistency, not independent provenance or formal correctness.
