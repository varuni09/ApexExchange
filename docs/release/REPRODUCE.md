# Reproduce the research snapshot

The release archive contains five evidence ZIPs from the final work packages. Their manifests are verified by `scripts/release_evidence.py`; the script independently recomputes medians, nearest-rank scheduled latency percentiles from raw samples, and bundled protocol transcript hashes. The historical original trace and checkpoint files are large and not included; the archived hash manifest reports their equality. Full replay regenerates those files.

| Archive | Content |
|---|---|
| `evidence/protocol.zip` | Native protocol, failover and deterministic-output reports and transcript bytes (commit 2c5ee65…) |
| `evidence/engine.zip` | Native/candidate differential comparisons and allocation audit (59e3eac…) |
| `evidence/historical.zip` | Real AAPL replay timings and hash manifests (user's WSL2) |
| `evidence/adversarial.zip` | Decoder fuzz, bounded queue, injected sync failures (6ee1701…) |
| `evidence/hardware.zip` | Pinned timing, raw burst samples, failed counter collection (6ee1701… plus uncommitted profiling files at run time) |

These are archived test outputs, not independent external certification. Logs include compiler, hardware and local file paths; review before publishing. Manifests cover listed entries only, not every optional nested artifact.

## Commands

```bash
make -f Makefile.release evidence
make -f Makefile.release smoke
make -f Makefile.release bench
make -f Makefile.release check
```

If your repository has no pre-existing Makefile, the installer also creates a minimal Makefile forwarding to these targets, so `make bench` works directly. Existing Makefiles are not replaced; use `-f Makefile.release` to avoid overriding older targets.

`bench` uses the existing `datasets/raw/12302019.NASDAQ_ITCH50.gz` by default. To override: `make -f Makefile.release bench ITCH_FILE=/path/to/dataset.gz SYMBOL=AAPL`. The raw uncompressed SHA-256 in the reference run is `5d81c2e14a0f748b29c674b6a342796932702034b4dd341e39e9a9ec5bac610f`. Use the same day and symbol for comparison. The normalizer scans all messages, benchmarks selected visible-order events and checks the independent oracle. It then reuses the generated trace for pinned runs and loopback bursts. `REPS`, `COMMANDS`, `RATES`, `BURST`, `SERVER_CPU`, `CLIENT_CPU` are runner parameters. The default values reproduce the recorded design (not identical timing numbers).

`check` runs the full persistent/protocol/flat differential suite and the adversarial runner. Install Clang and Atheris for coverage-guided fuzzing of C++ wire decoders and the Python historical adapter respectively. Missing herd7 is explicitly reported; no physical storage fault is attempted. For a local fast smoke, use the existing runner variables. Raw data, build products and temporary journals are not release files.

## Release criteria

The six work packages end here as a research release. No promise of production readiness. Cross-host failover, full protocol conformance, allocation-free whole-server processing, bare-metal counters, physical wire timing, block-level loss and formal weak-memory verification are explicitly unverified. No further package is required solely to remove these qualifications.
