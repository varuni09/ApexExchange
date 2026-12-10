# Experiment 004: Group commit (one fdatasync per read cycle, before acks)

## Hypothesis
Syncing the journal once per epoll read cycle, before any ack is sent, keeps the
"journal write happens before ack" ordering. It should raise throughput roughly in
proportion to the pipeline window W, until per-command processing cost dominates.

## Baselines
- `sync1`: `--sync-every 1`, one fdatasync per command.
- `buffered`: no fdatasync. This is an upper bound and gives no durability.

## Method
- Script: `scripts/groupcommit_bench.sh`. Raw output: `docs/benchmarks/raw/groupcommit-throughput.txt`.
- Client: `apex_pipeline_client`, one connection, seed 42, window W (commands in flight per round trip).
- Commands per run: 10,000 for groupcommit W=1 and sync1; 100,000 for all other cells.
- 3 batches x (1 discarded warmup + 5 measured runs) = 15 measured runs per cell.
- Statistic: median across the 15 runs. Window latency = time from sending a window to receiving all its acks.
- Machine: i5-1334U, WSL2 kernel 6.18.58.1, g++ 13.3.0, ext4. Load average at start: 1.87.

## Results (medians over 15 runs)
| mode | W | cmds/s | min-max | window p50 | window p99 |
|---|---|---|---|---|---|
| buffered | 1 | 26,313 | 24,116-27,447 | 36.6 us | 71 us |
| buffered | 1000 | 1,312,102 | 1,213,287-1,338,236 | 740 us | 1.06 ms |
| sync1 | 1000 | 572 | 392-622 | 1.72 s | 2.00 s |
| groupcommit | 1 | 524 | 376-580 | 1.80 ms | 3.07 ms |
| groupcommit | 10 | 5,408 | 3,951-6,569 | 1.77 ms | 3.00 ms |
| groupcommit | 100 | 49,697 | 36,891-72,041 | 1.91 ms | 4.40 ms |
| groupcommit | 1000 | 312,387 | 218,264-340,591 | 2.76 ms | 5.57 ms |

## Findings
- One fdatasync costs about 1.7 ms on this setup. groupcommit W=1 (524/s) and sync1 (572/s) are both bound by it.
- Window p50 is about 1.8 ms for W=1 through W=100, so throughput scales almost linearly with W in that range.
- groupcommit W=1000 is about 545x sync1 (312k vs 572 cmds/s) and about 24% of the no-fsync ceiling.
- The hypothesis holds. At W=1000 processing time (about 0.75 ms per window) begins to add to the sync cost.

## Correctness tests
- `GroupCommit.AckImpliesCommandIsInJournalFileAndFewSyncs`: each ack arrives only after its record is readable in the journal file; 200 pipelined commands use at most 20 syncs.
- `GroupCommit.KillNineAfterAckNeverLosesAckedCommands`: 15 rounds of SIGKILL under load; every acked command is in the recovered journal with identical bytes.

## Limitations
- fdatasync goes to a WSL2 virtual disk. Absolute numbers do not transfer to real hardware.
- `kill -9` does not discard the OS page cache. The tests show write-before-ack ordering, not fdatasync-before-ack and not power-loss durability.
- A single client was measured, so group size is capped by W. Separate connections sync separately and do not share a sync.
- Tails are noisy (max up to 77 ms for groupcommit W=1, 7 s for one sync1 run). Batch 3 was slower at W=100 and W=1000. Host noise was not controlled.
- groupcommit W=1 and sync1 ran 10k commands; other cells ran 100k. Compare by rate only.

Environment for 004: RAM 7.6Gi; flags: -O3 -DNDEBUG
