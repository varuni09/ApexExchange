# Reproduce ApexExchange

This protocol reruns the existing C++ test suite and the Phase 5 baseline/final comparison, with multiple seeds and alternating configuration order. It does not change the engine or deploy a site.

## One command

Use a clean Git checkout on Ubuntu with Git, CMake, a C++20 compiler and Python 3. The CMake build may download its test and benchmark dependencies. No privileged operations are required. On a dedicated Linux machine, use:

```sh
APEX_ENVIRONMENT='dedicated Linux machine; describe hardware here' bash scripts/reproduce_phase11.sh /tmp/apex-evidence
```

The output directory must be empty and outside the checkout. On WSL2 label the environment WSL2. For a cloud VM label it as virtualized; do not claim bare-metal results. The manual GitHub Actions workflow **Reproducibility evidence** provides a separately hosted Linux run without requiring your own server.

## Evidence

- Commit SHA, source cleanliness, CPU, OS/kernel, memory, compiler and compilation commands.
- Clean Release build logs and full CTest output.
- Three seeds, three batches per seed, five measured runs per configuration by default. Each invocation warms up independently. The configurations match Phase 5 (baseline `0 0 0`, final `100000 1 3`).
- Run-level CSV and median/min/max summary for throughput and latency percentiles, with per-seed trade-count equality checks.
- Separate Google Benchmark throughput JSON; not interchangeable with timed-per-operation throughput.
- Optional whole-process hardware counters: unavailable or unsupported counters are not treated as zero.
- SHA-256 checksums for collected artifacts; this detects changes but does not independently authenticate authorship.

The workflow is manually triggered and does not gate existing Pages or native CI. Download artifacts from the workflow run before expiry. Publish selected raw outputs and a report with a link to the run and its source commit. Never present the numbers as production exchange or browser performance.

## Release criteria still requiring human verification

1. Independent code review and response to findings.
2. Reproduction on dedicated native Linux hardware, with CPU and system load documented.
3. Network experiments across distinct machines with clock methodology and limitations disclosed.
4. Review all reliability claims against test bodies; a process kill is not a power-loss test.
5. A recorded live demo and a tagged release with source and artifact provenance.
6. Developer can explain the matching and persistence design and independently reproduce or modify it.
