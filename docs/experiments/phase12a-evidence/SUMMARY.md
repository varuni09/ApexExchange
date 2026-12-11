# Cache-aware order book experiment

216 measured runs; 54 matched four-way comparisons. All aggregate results agree. See verification.log for per-command checks.

Median of run-level statistics (not pooled latency). Throughput includes clock instrumentation and loop bookkeeping. Peak RSS is whole-process high-water memory, not book-only memory. Estimated book bytes are provided only for dense variants; 0 in CSV means not measured.

| Pattern | Tick width | Backend | Runs | Commands/s | P50 ns | P99 ns | P99.9 ns | P99.99 ns | Peak RSS KiB | Estimated book bytes |
|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|
| deep | 4,096 | bitmap | 9 | 16,222,900 | 30 | 50 | 1,532 | 1,692 | 17,416 | 8,661,228 |
| deep | 4,096 | final | 9 | 15,340,500 | 30 | 40 | 3,315 | 3,565 | 10,160 | not measured |
| deep | 4,096 | map | 9 | 13,413,600 | 30 | 61 | 3,996 | 4,166 | 9,956 | not measured |
| deep | 4,096 | scan | 9 | 13,077,000 | 30 | 130 | 4,647 | 4,948 | 17,420 | 8,661,228 |
| deep | 65,536 | bitmap | 9 | 16,221,300 | 30 | 60 | 1,543 | 1,732 | 18,544 | 9,659,980 |
| deep | 65,536 | final | 9 | 15,417,000 | 30 | 40 | 3,305 | 3,576 | 10,220 | not measured |
| deep | 65,536 | map | 9 | 13,435,200 | 30 | 61 | 3,996 | 4,237 | 9,964 | not measured |
| deep | 65,536 | scan | 9 | 4,022,980 | 30 | 160 | 48,183 | 56,575 | 18,404 | 9,659,980 |
| narrow | 4,096 | bitmap | 9 | 15,056,600 | 40 | 150 | 280 | 381 | 17,440 | 8,661,228 |
| narrow | 4,096 | final | 9 | 13,166,100 | 50 | 120 | 170 | 1,983 | 10,984 | not measured |
| narrow | 4,096 | map | 9 | 11,753,900 | 51 | 170 | 1,352 | 4,447 | 10,848 | not measured |
| narrow | 4,096 | scan | 9 | 3,247,940 | 40 | 2,824 | 4,788 | 12,350 | 17,456 | 8,661,228 |
| narrow | 65,536 | bitmap | 9 | 15,369,800 | 40 | 140 | 250 | 371 | 18,404 | 9,659,980 |
| narrow | 65,536 | final | 9 | 13,234,400 | 50 | 111 | 160 | 1,612 | 10,976 | not measured |
| narrow | 65,536 | map | 9 | 11,782,700 | 51 | 170 | 1,362 | 4,356 | 10,852 | not measured |
| narrow | 65,536 | scan | 9 | 295,251 | 140 | 60,851 | 92,398 | 128,091 | 18,472 | 9,659,980 |
| wide | 4,096 | bitmap | 9 | 15,089,300 | 40 | 120 | 210 | 401 | 17,448 | 8,661,228 |
| wide | 4,096 | final | 9 | 11,653,300 | 60 | 140 | 180 | 1,152 | 10,932 | not measured |
| wide | 4,096 | map | 9 | 10,300,000 | 70 | 190 | 1,412 | 4,557 | 10,928 | not measured |
| wide | 4,096 | scan | 9 | 2,632,840 | 40 | 3,345 | 6,199 | 13,490 | 17,444 | 8,661,228 |
| wide | 65,536 | bitmap | 9 | 14,188,200 | 40 | 160 | 300 | 381 | 18,448 | 9,659,980 |
| wide | 65,536 | final | 9 | 10,814,000 | 60 | 171 | 221 | 7,721 | 11,452 | not measured |
| wide | 65,536 | map | 9 | 9,605,280 | 70 | 220 | 1,492 | 4,667 | 11,404 | not measured |
| wide | 65,536 | scan | 9 | 199,022 | 140 | 51,997 | 94,148 | 125,602 | 18,460 | 9,659,980 |
