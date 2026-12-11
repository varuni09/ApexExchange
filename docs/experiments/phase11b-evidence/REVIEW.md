# Phase 11B evidence review

Source artifact: `apex-saturation-61d10e79b019ad9233174f31b9c06158888daf9f.zip`, commit `61d10e79b019ad9233174f31b9c06158888daf9f`, recorded 2026-12-11. Selected raw files are preserved unchanged. The archive CRC checks passed. 252 unique measured rows, 200,000 operations per row (50.4 million total), 252 histogram files, each with 200,000 counts for each of service, waiting and response. All 126 paired baseline/final trade counts agree. The benchmark implementation checks the final snapshot and invariants against its serial baseline; this review did not execute the C++ engine independently.

Environment: GitHub-hosted virtualized AMD EPYC 7763, four logical CPUs, GCC 13.3.0, pinned to logical CPU 0. Short finite runs, not a sustained capacity or SLA test. Medians below are across nine run-level results (three seeds, three repetitions), not pooled percentiles.

| Steady offered/s | Baseline completed/s | Final completed/s | Baseline response P99 ns | Final response P99 ns |
|---:|---:|---:|---:|---:|
|500000|500002|500002|2370|1400|
|1000000|1000000|1000000|4640|3448|
|2000000|2000010|2000010|15136|10237|
|4000000|4000010|4000010|260934|81123|
|6000000|5284450|5993620|4484704|117102|
|8000000|5344720|7271580|12308023|2466700|
|10000000|5359960|7274390|17151169|7417876|

At 10M/s offered the final mode completes 35.7% more commands/s in this finite drain-all experiment; median run response P99 is still 7.42 ms. The first tested steady load where the final mode falls materially behind is 8M/s. The injected 2 ms stall gives service P99 190 ns and response P99 1,957,843 ns. This tests scheduled-arrival accounting, not real network or queue backpressure. Small apparent throughput overshoots at low load reflect finite schedules with the first arrival at t=0 and final completion timing. No claim of hardware-counter support, dedicated bare metal, production readiness or allocation-free behavior is made.
