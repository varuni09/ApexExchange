// Every number here is copied from a committed report or raw file in the repository (paths in `source`).
// Machine for all of them: 13th Gen Intel Core i5-1334U laptop, 7.6 GiB RAM, WSL2 (Linux 6.18.58.1), g++ 13.3.0, Release build.
export const MACHINE = '13th Gen Intel Core i5-1334U (12 logical CPUs), 7.6 GiB RAM, WSL2, g++ 13.3.0, Release';

export const QUEUE = {
  source: 'docs/experiments/007-spsc-vs-mutex-queue.md',
  rows: [
    { label: 'Throughput, pinned (items/s)', spsc: 99_800_000, mutex: 5_440_000 },
    { label: 'Throughput, unpinned (items/s)', spsc: 129_200_000, mutex: 5_650_000 },
  ],
  latency: [
    { label: 'one-way p50, pinned', spsc: 118, mutex: 15_500 },
    { label: 'one-way p50, unpinned', spsc: 47, mutex: 15_400 },
    { label: 'one-way p99, pinned', spsc: 335, mutex: 27_600 },
    { label: 'one-way p99.9, pinned', spsc: 1_280, mutex: 75_100 },
  ],
  caveats: [
    'Median of 15 runs per cell (3 batches of 5). SPSC throughput ranged 52M to 140M items/s inside one cell.',
    'SPSC p50 was bimodal between runs (about 45 ns or about 125 ns); pinning did not remove it. Cause not isolated.',
    'WSL2 reports a virtualised CPU topology, so it is unknown whether the two pinned CPUs were distinct physical cores.',
    'SPSC spins on two cores; the mutex queue sleeps. CPU cost was not measured. Hardware counters (perf) were unavailable.',
  ],
};

export const GROUP_COMMIT = {
  source: 'docs/experiments/004-group-commit.md',
  rows: [
    { label: 'fdatasync per command (W=1000)', value: 572 },
    { label: 'group commit, window 1', value: 524 },
    { label: 'group commit, window 10', value: 5_408 },
    { label: 'group commit, window 100', value: 49_697 },
    { label: 'group commit, window 1000', value: 312_387 },
    { label: 'no fsync at all, window 1000 (upper bound)', value: 1_312_102 },
  ],
  caveats: [
    'One fdatasync costs about 1.7 ms on this WSL2 virtual disk, which dominates everything above.',
    'kill -9 keeps the OS page cache. The tests show write-before-ack ordering, not fdatasync-before-ack and not power-loss durability.',
    'One client was measured, so group size is capped by the window. Separate connections do not share a sync.',
  ],
};

export const BATCH_CAP = {
  source: 'docs/experiments/009-batch-size.md, docs/experiments/008-009-rerun.md and the raw files beside them',
  caps: [16, 64, 256, 1024, 4096],
  // median cmds/s at client window 1024
  original: { groupCommit: 566_468, pipeline: [17_302, 73_615, 228_857, 562_827, 564_723] },
  rerun: { groupCommit: 302_643, pipeline: [11_082, 48_210, 176_804, 497_433, 472_932] },
  caveats: [
    'Throughput follows the number of fdatasync calls (about 200,000 / cap), so a small cap throttles the pipeline. That holds in both sessions.',
    'The ratio to group-commit does not hold still: group-commit itself moved from 566k to 303k cmds/s between sessions, so a pipeline-vs-group-commit ratio cannot be quoted as one number.',
    'The first session used journal format v1 (3 repetitions); the rerun used v2 (5 repetitions). Format is confounded with session.',
    'An earlier "not reproduced" note was written from the outlier session and was withdrawn after the rerun.',
  ],
};

export const MM = {
  source: 'docs/experiments/010-mm-spread.md',
  rows: [
    { half: 100, median: -230.07, profitable: 0 },
    { half: 300, median: -137.43, profitable: 1 },
    { half: 1000, median: 28.32, profitable: 12 },
    { half: 3000, median: 66.72, profitable: 19 },
    { half: 10000, median: 0.33, profitable: 13 },
  ], // median final equity in millions of ticks; 20 seeds each; 10,000 ticks = $1
  caveats: [
    'Synthetic background flow that never reacts to the market maker, with no latency or queue-position model. This says nothing about real markets.',
    'Why tight quotes lose (adverse selection by construction) fits the data but was not isolated by a control experiment.',
    'At the widest spread every non-profitable seed finished at exactly zero, so it mostly means "rarely filled".',
  ],
};
