# Hardware profiling and scheduled burst latency

## Hypotheses and acceptance

1. Pinning both historical backends to the same logical CPU should reduce scheduling variation. The earlier AAPL result favored the native book. Keep native as the default unless a repeatable workload-specific result supports promotion.
2. Cache, branch and instruction counters may help explain the difference. `perf stat` here measures the **whole benchmark process**, including text trace loading, allocation, output and the timed loop; it does not isolate matching operations. The benchmark's own reported rate times only the passive maintenance loop. Do not attribute a whole-process counter difference solely to the order book. Raw counter values, failures and multiplexing are retained; unsupported or heavily multiplexed counters are not converted into ratios.
3. Fixed-schedule bursts should expose queueing that a serial request/reply latency test would omit. Every scheduled command is assigned a timestamp even if the sending thread falls behind. Latency is measured from that intended timestamp to receipt of the complete reply, with independent exact response validation. Send-start latency and producer lag are also retained. No late request is skipped, and incomplete runs are explicitly identified. No HDR correction is applied to these already schedule-relative observations.

## Reproduce

From the repo, use an existing output directory from `scripts/run_real_itch.sh` (including trace.txt, final-oracle.txt and replay-hashes.txt). No second scan of the raw day is needed. The script checks every listed replay hash before use. To regenerate the trace on a different system, first run that script with the historical data, AAPL and a new output directory.

```
REPS=3 COMMANDS=20000 RATES="1000 4000" BURST=16 \
  bash scripts/run_hardware_profile.sh /path/to/real-itch-output /path/to/empty-profile-output
```

Optional `SERVER_CPU` and `CLIENT_CPU` select CPU IDs in the allowed affinity mask; use `lscpu -e` to choose different physical cores on a native Linux machine. The default chooses the first two allowed logical CPUs. `PERF_BIN` selects a compatible perf executable. Missing perf or denied PMU access is reported rather than treated as a zero count. No kernel tunables, CPU frequency or disk devices are changed by the script. If conducting a native Linux experiment, explicitly record which physical cores are isolated and the observed frequency policy, and retain kernel/CPU/compile flags; the runner captures the visible topology, affinity, frequency controls and kernel command line. Do not classify a WSL or VM run as bare metal.

## Scope and limitations

The burst test uses the existing single-node committed native server over TCP loopback, one account, alternating resting sells and self-crossing IOC buys at fixed quantity/price. It verifies each reply, including both IDs and trade price/quantity, and final invariants. It does not measure the replicated/fenced server, official protocol response path, multiple clients, network NICs, or physical wire-to-wire time. Python client scheduling, TCP buffering, storage synchronization and queueing are included. Times use a monotonic clock and report nearest-rank percentiles in microseconds. With 20,000 completed commands per load point, p99.99 is supported by only about two tail observations; label it exploratory, and use larger `COMMANDS` and repeated runs for stable tail characterization. The test writes temporary journals in the selected output directory; only evidence files and latency samples are archived. An incomplete run is not evidence of full completion or a valid all-request latency percentile.

For physical wire-to-wire evidence use independent NIC timestamping or calibrated hardware capture on a bare-metal testbed; it is not implemented by this runner. Physical power-loss fault injection and full queue memory-order verification remain outside the executed evidence. There is no basis to introduce kernel bypass from these results alone.
