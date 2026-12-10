# Learning Log

## Session 1 — Order validation rules

| Rule | Valid? | Reasoning |
|---|---|---|
| quantity == 0 | Invalid | <your words> |
| price <= 0 | Invalid (for now) | <your words> |
| id == 0 | Invalid | <your words> |

### Open questions
- Duplicate ids (two orders both with id 1) are also invalid, but is_valid()
  looks at one order at a time and can't detect them. Which part of the
  system should catch duplicates?
## 2026-12-10 — A pool allocator can lose to malloc
Experiment 005: the `std::pmr` pool was ~28% slower than glibc malloc on this workload.
Hypothesis (not measured): glibc's per-thread cache already makes small alloc/free cheap, and the
pmr resource adds virtual calls. To verify with `perf stat` / `perf record` before believing it.

## 2026-12-10 — The pool idea worked; the std::pmr implementation didn't
Same workload: pmr pool 28% slower than malloc (005), simple non-virtual free-list pool 25% faster (006).
So "pool allocators are slow" was the wrong conclusion from 005. Cause of the difference not yet isolated.
New puzzle: p99.9 about 90% worse with the free-list pool. Hypothesis (untested): page faults on fresh chunks.

## 2026-12-10 — Measure the suspected cause before fixing it
The p99.9 regression of the free-list pool was page faults: the counter showed 3,936 per run for the pool and 0 for
malloc. Pre-touching removed the tail but not the faults: it moved them into the chunk-allocating operations.
Also: my first page-fault self-check printed 0 because the compiler removed the memset; use volatile writes.
