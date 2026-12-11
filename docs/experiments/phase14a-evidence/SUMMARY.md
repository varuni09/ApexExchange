# Phase 14A — Offline sharded matching

54 runs; 10,800,000 measured commands; 18 matched workload groups.

Every timed run passed exact per-command and per-symbol serial replay verification in the C++ executable. CSV aggregate checks also passed.

| Pattern | Workers | Runs | Median commands/s | Median paired speedup vs 1 worker | Median busiest-worker share |
|---|---:|---:|---:|---:|---:|
| balanced | 1 | 9 | 13,334,200 | 1.000x | 100.00% |
| balanced | 2 | 9 | 20,126,800 | 1.512x | 50.02% |
| balanced | 4 | 9 | 38,732,200 | 2.877x | 25.09% |
| hot | 1 | 9 | 14,250,700 | 1.000x | 100.00% |
| hot | 2 | 9 | 14,806,100 | 1.035x | 94.70% |
| hot | 4 | 9 | 15,660,900 | 1.088x | 92.05% |

Timing includes worker wake-up, book operations, outcome and trade recording, and thread join; it excludes setup, partitioning, serial verification, networking, persistence, risk and live queueing. The hot workload intentionally concentrates about 90% of ingress on one symbol. No global cross-symbol execution order is claimed.
