# Phase 14D — Epoch-based multi-instrument risk

54 runs; 5,400,000 attempted commands; 18 matching mode/seed/epoch groups. All reported exact serial replay.

| Mode | Runs | Attempted | Admitted | Invalid | Unknown | Position | Gross | Open | Turnover | Capacity | Cancels | Trades |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| pressure | 27 | 2,700,000 | 9,783 | 0 | 811,227 | 705 | 643,068 | 1,235,217 | 0 | 0 | 1,191 | 3,579 |
| roundtrip | 27 | 2,700,000 | 2,357,679 | 0 | 0 | 0 | 6,360 | 335,961 | 0 | 0 | 0 | 1,337,457 |

Counts include repeated worker configurations. Admitted cancels can be no-ops if their orders were already filled or cancelled earlier in the same epoch.
All risk credit from fills/cancels becomes available only in the following epoch. Epoch size changes admission semantics. Elapsed time includes auditing and barrier synchronization, not serial replay; it is not a low-latency throughput benchmark.
This is a separate lab, not a network-connected gateway. No persistent state or cross-instrument transactions.
