# Phase 11 reproduction results

See environment.txt for commit, platform and CPU affinity. These are synthetic mixed workloads; each latency sample includes clock overhead. Values below summarize run-level statistics, not pooled operation samples.

Trade counts agree across all runs for each seed. Equal counts alone do not establish identical executions; see ctest.log for correctness tests.

| Seed | Metric | Baseline median [min–max] | Final median [min–max] | Change in median |
|---|---|---:|---:|---:|
| 42 | ops_per_sec | 5,452,174.0 [5,331,363–5,534,645] | 6,998,742.0 [6,872,716–7,111,263] | +28.4% |
| 42 | p50_ns | 134.0 [132–136] | 91.0 [90–91] | -32.1% |
| 42 | p95_ns | 325.0 [319–335] | 253.0 [240–266] | -22.2% |
| 42 | p99_ns | 451.0 [443–466] | 378.0 [350–405] | -16.2% |
| 42 | p999_ns | 650.0 [641–692] | 562.0 [514–597] | -13.5% |
| 42 | max_ns | 2,640,155.0 [2,463,944–3,072,250] | 115,616.0 [108,392–131,997] | -95.6% |
| 123 | ops_per_sec | 5,386,676.0 [5,300,083–5,548,455] | 6,889,121.0 [6,628,316–7,082,913] | +27.9% |
| 123 | p50_ns | 135.0 [132–137] | 91.0 [91–92] | -32.6% |
| 123 | p95_ns | 332.0 [318–345] | 265.0 [239–296] | -20.2% |
| 123 | p99_ns | 461.0 [441–484] | 400.0 [347–456] | -13.2% |
| 123 | p999_ns | 675.0 [635–709] | 591.0 [505–672] | -12.4% |
| 123 | max_ns | 2,746,294.0 [2,521,707–3,073,014] | 114,963.0 [108,615–137,840] | -95.8% |
| 2027 | ops_per_sec | 5,473,976.0 [5,382,033–5,555,263] | 6,966,261.0 [6,870,902–7,186,533] | +27.3% |
| 2027 | p50_ns | 134.0 [132–135] | 91.0 [90–91] | -32.1% |
| 2027 | p95_ns | 322.0 [316–334] | 255.0 [234–269] | -20.8% |
| 2027 | p99_ns | 446.0 [438–466] | 382.0 [337–413] | -14.3% |
| 2027 | p999_ns | 638.0 [626–671] | 564.0 [492–610] | -11.6% |
| 2027 | max_ns | 2,612,575.0 [2,468,501–2,869,089] | 113,609.0 [108,862–130,882] | -95.7% |

Higher throughput and lower latency are desirable. Median changes are descriptive; no statistical significance is claimed. Cloud VM results do not establish bare-metal performance. Hardware counters, if available, cover the full process rather than the matching loop alone.
