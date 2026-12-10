# Experiment 010: market-maker half-spread sweep in the strategy simulator

## Question
In the Phase 8b simulator, how does a simple inventory-skewed market maker's result change with its quoted half-spread?

## Hypothesis (written after a 3-seed pilot)
Tight quotes lose because the background flow moves the price centre before the market maker requotes, so its stale quotes get
hit on the wrong side (adverse selection by construction). If so, the loss should shrink as the half-spread widens, and fees
should be a small part of it.

## Setup
- Simulator: include/apex/strategies/sim.hpp. Seeded mt19937_64 background flow into a simulated OrderBook: 2 orders per step,
  15% market orders, the rest limit orders on a 1-cent grid around a random-walk centre (moves 1 tick-grid step with probability 2/7 per step).
- Strategy orders go into the same book (they have market impact inside the simulation). Fills are attributed from the trade stream
  at the book's trade price. Fee: 5 ticks per share per fill (1 tick = $0.0001). No latency model.
- Market maker: cancels and re-quotes both sides every step at mid -/+ half-spread, 10 shares per side, skew of 1 tick per share of
  inventory, position limit 10,000 shares.
- 200,000 steps, 20 seeds (1 to 20) per half-spread, 5 half-spreads (100, 300, 1000, 3000, 10000 ticks).
- Equity is marked at the last book mid. Script: scripts/sim_sweep.sh. Raw data: docs/experiments/010-mm-spread-raw.txt.

## Results (final equity in ticks; 10,000 ticks = $1)
| Half-spread (ticks) | Median | Min | Max | Profitable seeds |
|---|---|---|---|---|
| 100 | -230,072,835 | -933,501,245 | -54,666,670 | 0 / 20 |
| 300 | -137,432,310 | -812,025,710 | 3,356,025 | 1 / 20 |
| 1000 | 28,320,645 | -528,916,730 | 82,649,920 | 12 / 20 |
| 3000 | 66,724,685 | -66,886,965 | 196,564,645 | 19 / 20 |
| 10000 | 328,220 | 0 | 319,541,985 | 13 / 20 |

At half-spread 10000 every non-profitable seed finished at exactly 0 equity.

## Pilot observations (3 seeds, 200,000 steps)
- Fees are a small part of the loss: for seed 1 at half-spread 100, fees were 3,984,125 ticks of an -836,102,675 result.
- Fee accounting is exact: changing the fee from 5 to 0 changed equity by exactly the fees paid, with identical fills and positions.

## Findings
1. Consistent with the hypothesis: the loss shrinks as the half-spread widens, and fees are not the driver.
2. In this simulator, tight quotes lose and wide quotes make money at the median. Results vary a lot between seeds: at half-spread
   1000 the worst seed loses 529M ticks while the best earns 83M.
3. The best median is at 3000 ticks, with 19 of 20 seeds profitable. This is the best of five tested points, not a located optimum.
4. At 10000 ticks the market maker is rarely filled, so equity sits near zero or earns from a few large fills.

## What this does not show
- Adverse selection as the cause. It fits the pattern but was not isolated (for example by letting the market maker see the new
  centre before quoting, or by removing the random walk, and checking that the loss disappears).
- Real-market profitability. The background flow never reacts to the market maker and is not calibrated to any real market.
- Risk-adjusted performance. Results are final equity only, with no Sharpe-like measure; positive wide-spread results can include
  directional gains from inventory (for example 2,811 shares held at the end of one half-spread-10000 run).
- Stability across other parameters: order size, skew, position limit, step count, fee level, and background flow rates were not varied.

## Limits
Seeded synthetic flow, one market-maker design, no latency or queue-position model, fills at the book trade price, 20 seeds per cell
with no confidence intervals.