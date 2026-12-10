# Experiment 009: journal batch cap sweep (pipeline mode)

## Question
Experiment 008 found pipeline mode about 39% slower than group-commit at client window 1024, and a follow-up showed the journal
thread averaged 249.7 commands per fdatasync against a cap of 256. Does the batch cap explain the slowdown?

## Hypothesis (written before the run)
Throughput at window 1024 is limited by the number of fdatasync calls (about commands / cap). A cap >= 1024 should bring
pipeline mode to group-commit throughput; a lower cap should reduce throughput roughly in proportion.

## Setup
Same machine, client, workload and seed as experiment 008 (i5-1334U, WSL2, g++ 13.3.0 Release, 200,000 commands, seed 42,
3 repetitions per cell, fresh server and journal per run). Server flag: `--pipeline --batch N`. Script: scripts/bench_batch_size.sh.
Raw data: docs/experiments/009-batch-size-raw.txt. Trade counts match the in-process book in every run (147,015).

## Results, window 1024 (median of 3)
| Mode | cmds/s | fdatasyncs | p99 window latency | vs group-commit |
|---|---|---|---|---|
| group-commit | 566,468 | n/a | 3.71 ms | 1.00x |
| pipeline cap 16 | 17,302 | 12,513 | 128.4 ms | 0.03x |
| pipeline cap 64 | 73,615 | 3,131 | 22.7 ms | 0.13x |
| pipeline cap 256 | 228,857 | 787 | 7.31 ms | 0.40x |
| pipeline cap 1024 | 562,827 | 206 | 4.70 ms | 0.99x |
| pipeline cap 4096 | 564,723 | 203 | 3.30 ms | 1.00x |

fdatasync count is about 200,000 / cap in every row.

## Results, window 64 (median of 3)
| Mode | cmds/s | fdatasyncs |
|---|---|---|
| group-commit | 73,397 | n/a |
| pipeline cap 16 | 18,785 | 12,518 |
| pipeline cap 64 | 67,853 | 3,152 |
| pipeline cap 256 | 63,479 | 3,165 |
| pipeline cap 1024 | 56,709 | 3,156 |
| pipeline cap 4096 | 43,286 | 3,204 |

A window holds 64 commands, so every cap >= 64 does the same work (about 3,150 fdatasyncs). Their throughputs still differ by up to
1.6x, which is the noise level of this setup.

## Findings
1. At window 1024 the hypothesis holds: throughput follows the fdatasync count, and caps >= 1024 match group-commit.
2. The experiment 008 slowdown at window 1024 came from the batch cap (256), not from the pipeline design itself.
3. Correction to experiment 008: group-commit window 64 measured 33,365 cmds/s there and 73,397 here, same machine and code.
   The 008 claim "pipeline 1.66x faster at window 64" is not reproduced (pipeline cap 256 is 0.86x of group-commit here).
   Window 1 was not re-run. The 008 window 1 and 64 comparisons are unconfirmed.
4. Server default batch cap changed to 1024; `--pipeline --batch N` overrides it. The journal thread only drains what is already
   queued, so a large cap adds no waiting. Not tested: bursts larger than 1024, and any difference between 1024 and 4096 beyond noise.

## Limits
3 repetitions, no confidence intervals. Modes ran in blocks, not interleaved, so drift in fdatasync cost over time can bias the
comparison. WSL2 virtual disk, laptop CPU, client and server share the CPU, localhost TCP, one workload. Why group-commit changed
between sessions is unknown.