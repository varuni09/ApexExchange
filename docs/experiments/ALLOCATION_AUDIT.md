# Phase 12B: allocation and capacity audit

## Hypothesis
The Phase 12A dense book's preallocated nodes, index, free list and price levels can process in-band commands without replacement C++ allocation/deallocation calls when the trade output vector has enough reserved capacity. This is a scoped claim, not a general hard-real-time or allocation-free exchange guarantee.

## Method
Build a standalone executable, leaving the matching engine, dense backend, and website unchanged. A thread-local probe replaces scalar, array, aligned and nothrow global C++ new/delete. Direct calls calibrate the counter before each run. Construct books, generate workloads and reserve output capacity outside the measured scope. The processing loop contains no time measurements; collect process-level minor and major page-fault deltas separately. Run the original map, free-list, dense scan and dense bitmap against identical generated commands. Compare all aggregate results, and fail if a dense run has nonzero replacement C++ allocation or deallocation calls. Phase 12A provided per-command comparisons against the existing engine; this audit adds allocation evidence rather than replacing those tests.

Directed tests cover bitmap word boundaries up to 1,048,576 ticks; full capacity and out-of-band exception paths without state mutation; maximal 4,096-order sweep with a reserved trade buffer; FIFO, ID/slot reuse; and 128,000 cancel/reinsert commands deliberately creating an open-addressing cluster across the end of the table. Compare collision churn with the existing order book. Exception paths, invariant scans, snapshots, initial allocations and output formatting are outside the measured allocation contract. The full-capacity policy rejects even a crossing limit order conservatively. This is an experimental contract, not a production admission policy.

Default matrix: 3 seeds, 3 patterns, 2 widths, 2 output-buffer initialization policies and 4 backends = 144 runs of 100,000 commands each. `preinitialized=1` resizes and clears the reserved trade vector before the loop; it is not a physical-page residency guarantee. Use `OPS=10000 SEEDS=42 WIDTHS=4096 PATTERNS=narrow` for a smoke test. Compare page faults and allocations separately; no new latency claims are made by this audit.

## Reproduce

```bash
bash scripts/run_allocation_audit.sh "$(mktemp -d /tmp/apex-allocation.XXXXXX)"
```

The GitHub Actions workflow also runs directed ASan/UBSan diagnostics. Only a successful job and actual artifacts establish the result. Results can be reviewed in `SUMMARY.md`, `runs.csv`, `directed.log`, `environment.txt` and `SHA256SUMS`. The sanitizer log is uploaded separately inside the same artifact, outside the release evidence checksum manifest.

## Limitations
Replacement C++ new/delete counters are not interceptors for direct malloc, mmap, custom allocators, or exception runtime allocation; no claim about those paths. Probe is single-threaded and not a latency benchmark. Page faults and RSS are process-wide and affected by OS/VM behavior. Hash clusters may have long worst-case service times despite allocation-free operation. The dense book has an explicit finite price domain and order capacity. A sparse paged backend, nonthrowing admission, bounded output API and real hardware counters remain separate work.
