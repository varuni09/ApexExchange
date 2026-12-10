# Experiment 011: interleaved group-commit vs pipeline

## Question
In experiments 008 and 009 the group-commit baseline at window 1024 moved between sessions (357,718 vs 302,643 cmds/s in the reruns, ranges not overlapping). Does the pipeline vs group-commit ratio hold when the two modes alternate every repetition?

## Hypotheses (written before the run)
- H1: At window 64, pipeline (cap 1024) is faster than group-commit, ratio of medians between 1.2x and 1.5x, and the min-max ranges do not overlap.
- H2: At window 1024, the two are not distinguishable (ranges overlap).
- H3: The spread within each mode is smaller than in the non-interleaved reruns.

## Method
scripts/bench_interleaved.sh, REPS=8, same client, workload and seed (200,000 commands, seed 42) as experiment 009. Modes alternate every repetition. Build: build-rel (Release), journal format v2, pipeline batch cap 1024. Summary: scripts/summarize_bench.sh. Raw data: docs/experiments/011-interleaved-raw.txt.

## Results
| Mode | Window | n | Median cmds/s | Min | Max | Spread / median |
|---|---|---|---|---|---|---|
| group-commit | 64 | 8 | 24,302 | 21,009 | 36,066 | 62% |
| pipeline cap 1024 | 64 | 8 | 34,751 | 32,307 | 39,486 | 21% |
| group-commit | 1024 | 8 | 289,471 | 269,051 | 326,529 | 20% |
| pipeline cap 1024 | 1024 | 8 | 289,234 | 278,403 | 369,449 | 31% |

Ratio of medians: 1.43x at window 64, 0.999x at window 1024.

**Pre-registration lapse:** the hypotheses above were committed (4830195) after the benchmark had run (the benchmark ran at 14:21 UTC on commit b434c8c; the raw data was committed in e67c02d), and I had already seen the 008/009 reruns. They are not blind predictions.

## Were the hypotheses right
- H1: half right. The ratio (1.43x) is inside the predicted 1.2-1.5x, but the ranges overlap (group-commit 21,009-36,066, pipeline 32,307-39,486), so "non-overlapping" is false. The window 64 advantage is likely, not established.
- H2: held. Ratio 0.999x, ranges overlap.
- H3: not supported. Interleaving did not reduce the spread: it ranged from 20% to 62% of the median, against about 8% to 33% in the non-interleaved reruns.

Absolute throughput this session was lower than in the earlier reruns (pipeline at window 1024: 289k, against 441k and 497k). The cause was not investigated. The window 1024 pipeline advantage of 1.23x seen in the 008 rerun did not reappear here, so that ratio is not stable between sessions.

## Limitations
One machine (i5-1334U, WSL2). Localhost only. Warm-up repetition not discarded.
