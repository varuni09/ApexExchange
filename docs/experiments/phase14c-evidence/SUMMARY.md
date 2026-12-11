# Phase 14C — Bounded response dispatch

144 runs; 14,400,000 attempted; 11,709,039 admitted; 896,734 queue_reject; 1,794,227 closed_reject; 11,705,205 delivered; 3,834 undeliverable. All reported exact admitted-stream replay.

| Mode | Workers | Ingress | Completion | Mailbox | Offered/s | Runs | Completed/s | Queue reject % | Closed reject % | Undeliverable | Delivered P99 µs | Dispatch P99 µs |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| healthy | 1 | 64 | 64 | 8 | 1000000 | 6 | 999,438 | 0.00 | 0.00 | 0.0 | 9.40 | 1.10 |
| healthy | 1 | 64 | 64 | 8 | 4000000 | 6 | 3,964,815 | 0.64 | 0.00 | 0.0 | 18.97 | 1.03 |
| healthy | 1 | 64 | 64 | 8 | 8000000 | 6 | 4,138,100 | 48.00 | 0.00 | 0.0 | 33.51 | 1.49 |
| healthy | 1 | 4096 | 4096 | 8 | 1000000 | 6 | 999,455 | 0.00 | 0.00 | 0.0 | 9.05 | 1.08 |
| healthy | 1 | 4096 | 4096 | 8 | 4000000 | 6 | 3,990,970 | 0.00 | 0.00 | 0.0 | 55.01 | 1.22 |
| healthy | 1 | 4096 | 4096 | 8 | 8000000 | 6 | 4,179,410 | 44.14 | 0.00 | 0.0 | 1032.21 | 1.37 |
| healthy | 2 | 64 | 64 | 8 | 1000000 | 6 | 983,856 | 1.17 | 0.00 | 0.0 | 12.86 | 1.26 |
| healthy | 2 | 64 | 64 | 8 | 4000000 | 6 | 3,977,750 | 0.22 | 0.00 | 0.0 | 16.94 | 4.70 |
| healthy | 2 | 64 | 64 | 8 | 8000000 | 6 | 7,232,500 | 8.93 | 0.00 | 0.0 | 49.52 | 29.15 |
| healthy | 2 | 4096 | 4096 | 8 | 1000000 | 6 | 999,172 | 0.00 | 0.00 | 0.0 | 13.71 | 2.96 |
| healthy | 2 | 4096 | 4096 | 8 | 4000000 | 6 | 3,986,430 | 0.00 | 0.00 | 0.0 | 25.79 | 4.44 |
| healthy | 2 | 4096 | 4096 | 8 | 8000000 | 6 | 7,714,135 | 0.00 | 0.00 | 0.0 | 714.83 | 652.62 |
| stalled | 1 | 64 | 64 | 8 | 1000000 | 6 | 749,030 | 0.07 | 24.98 | 15.0 | 8.80 | 1.00 |
| stalled | 1 | 64 | 64 | 8 | 4000000 | 6 | 2,983,870 | 0.30 | 24.94 | 25.0 | 16.70 | 1.23 |
| stalled | 1 | 64 | 64 | 8 | 8000000 | 6 | 4,147,620 | 23.01 | 24.88 | 25.0 | 33.44 | 1.37 |
| stalled | 1 | 4096 | 4096 | 8 | 1000000 | 6 | 749,711 | 0.00 | 24.98 | 15.0 | 8.45 | 1.08 |
| stalled | 1 | 4096 | 4096 | 8 | 4000000 | 6 | 2,995,985 | 0.00 | 24.94 | 58.5 | 24.70 | 1.17 |
| stalled | 1 | 4096 | 4096 | 8 | 8000000 | 6 | 4,187,545 | 19.12 | 24.87 | 127.5 | 1023.63 | 1.53 |
| stalled | 2 | 64 | 64 | 8 | 1000000 | 6 | 748,670 | 0.09 | 24.98 | 20.5 | 15.37 | 1.37 |
| stalled | 2 | 64 | 64 | 8 | 4000000 | 6 | 2,985,035 | 0.22 | 24.91 | 41.0 | 15.78 | 2.15 |
| stalled | 2 | 64 | 64 | 8 | 8000000 | 6 | 5,924,215 | 0.67 | 24.83 | 41.0 | 27.37 | 13.56 |
| stalled | 2 | 4096 | 4096 | 8 | 1000000 | 6 | 749,588 | 0.00 | 24.98 | 21.0 | 22.38 | 6.29 |
| stalled | 2 | 4096 | 4096 | 8 | 4000000 | 6 | 2,993,425 | 0.00 | 24.92 | 84.0 | 20.58 | 2.46 |
| stalled | 2 | 4096 | 4096 | 8 | 8000000 | 6 | 5,973,100 | 0.00 | 24.84 | 158.0 | 88.87 | 27.59 |

Healthy sinks are simulated by the dispatcher; delivery means in-process sink consumption, not TCP delivery. Undeliverable replies correspond to already executed commands and are not rolled back. Latency percentiles exclude rejected and undeliverable commands (dispatch delay includes all admitted commands); zero samples report zero. Different runs may admit different commands.
