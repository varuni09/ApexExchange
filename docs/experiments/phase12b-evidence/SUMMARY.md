# Allocation and capacity audit

144 runs, 36 four-way comparisons, 14,400,000 measured commands. All aggregate results agree. All dense runs observed zero replacement C++ allocation and deallocation calls.

Median run counts (not latency measurements). Preinitialized means the trade vector was resized and cleared before measurement, not a guarantee of physical prefaulting. Minor/major faults are process-wide changes over the processing loop. RSS is whole-process peak, not book-only storage. Direct malloc/mmap and exception runtime allocations are not covered by this probe.

| Backend | Trade buffer preinitialized | Runs | New calls | New bytes | Delete calls | Minor faults | Major faults | Peak RSS KiB |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| bitmap | 0 | 18 | 0 | 0 | 0 | 0 | 0 | 17,116 |
| bitmap | 1 | 18 | 0 | 0 | 0 | 0 | 0 | 20,188 |
| final | 0 | 18 | 4 | 1,048,576 | 0 | 256.5 | 0 | 9,996 |
| final | 1 | 18 | 4 | 1,048,576 | 0 | 256.5 | 0 | 13,176 |
| map | 0 | 18 | 123,940.5 | 6,200,332 | 101,340.5 | 232 | 0 | 9,930 |
| map | 1 | 18 | 123,940.5 | 6,200,332 | 101,340.5 | 232 | 0 | 13,032 |
| scan | 0 | 18 | 0 | 0 | 0 | 0 | 0 | 17,114 |
| scan | 1 | 18 | 0 | 0 | 0 | 0 | 0 | 20,178 |
