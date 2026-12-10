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
(to be filled after the run)

## Were the hypotheses right
(to be filled after the run)

## Limitations
One machine (i5-1334U, WSL2). Localhost only. Warm-up repetition not discarded.
