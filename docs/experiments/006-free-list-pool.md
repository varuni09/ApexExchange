# Experiment 006 — Non-virtual fixed-size free-list pool

## Background
Experiment 005 showed the `std::pmr` pool was ~28% slower than malloc.
Untested suspects: virtual dispatch, chunk growth, locality.

## Change
(to be written when implemented)

## Hypotheses
*Provenance: written before any benchmark of this change was run.*

**H1:** FILL IN a predicted % change in run time vs standard, and a confidence.
**H2:** FILL IN latency percentile prediction.
**H3:** FILL IN what would show the pool is not the bottleneck.

## Method
Same machine, Release, same seed 42, same benchmark (`BM_Nodes_*`) and latency harness.
Differential test against the reference engine must pass before benchmarking.
10 interleaved repetitions; latency order 0,1,0,1.
