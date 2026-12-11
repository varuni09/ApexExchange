# Sparse paged order book evidence

72 runs, 36 paired aggregate comparisons, 7,200,000 measured commands. All pairs agree; zero observed replacement C++ allocation and deallocation calls.

Run-level medians. Estimated book bytes exclude external command and trade buffers and allocator metadata. RSS is whole-process peak. Timing includes per-command clock reads and allocation-probe instrumentation; not bare-metal or wire-to-wire latency.

| Pattern | Width | Backend | Runs | Pages/side budget | Estimated book bytes | Peak RSS KiB | Commands/s | P50 ns | P99 ns | P99.9 ns | P99.99 ns |
|---|---:|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| sparse | 65,536 | bitmap | 9 | 1,024 | 9,659,980 | 17,604.0 | 10,078,000 | 50.0 | 200.0 | 431.0 | 681.0 |
| sparse | 65,536 | paged | 9 | 16 | 8,636,468 | 16,568.0 | 9,846,660 | 60.0 | 201.0 | 411.0 | 692.0 |
| sparse | 1,048,576 | bitmap | 9 | 16,384 | 25,638,284 | 33,204.0 | 10,692,600 | 50.0 | 180.0 | 261.0 | 511.0 |
| sparse | 1,048,576 | paged | 9 | 16 | 9,009,012 | 16,968.0 | 9,834,910 | 60.0 | 191.0 | 281.0 | 581.0 |
| uniform | 65,536 | bitmap | 9 | 1,024 | 9,659,980 | 17,572.0 | 9,554,080 | 51.0 | 221.0 | 451.0 | 601.0 |
| uniform | 65,536 | paged | 9 | 1,024 | 9,692,852 | 17,600.0 | 9,574,840 | 60.0 | 220.0 | 430.0 | 581.0 |
| uniform | 1,048,576 | bitmap | 9 | 16,384 | 25,638,284 | 33,180.0 | 7,218,610 | 100.0 | 370.0 | 501.0 | 9,568.0 |
| uniform | 1,048,576 | paged | 9 | 16,384 | 26,162,676 | 33,684.0 | 8,766,730 | 60.0 | 261.0 | 481.0 | 8,626.0 |
