// Usage: apex_strategy_sim [seed] [steps]
// Runs a baseline (no strategy), a TWAP buy, and a market maker against the same seeded background flow.
// Simulation assumptions: fills at the simulated book's trade price, per-share fee, strategy orders impact the simulated book,
// no latency model, no historical data. Results say nothing about profitability on real markets.
#include <cstdlib>
#include <iostream>

#include "apex/strategies/sim.hpp"

using namespace apex;
using namespace apex::strategies;

namespace {
void report(const char* name, const SimResult& r) {
    std::cout << name << ": fills=" << r.fills << " shares=" << r.traded_shares << " position=" << r.position
              << " fees=" << r.fees << " max_drawdown=" << r.max_drawdown << " final_equity=" << r.final_equity
              << " (ticks; 1 tick = $0.0001) invariants=" << (r.invariants_ok ? "ok" : "VIOLATED")
              << " max_abs_position=" << r.max_abs_position_seen << " background_orders=" << r.background_orders << "\n";
}
}  // namespace

int main(int argc, char** argv) {
    SimConfig cfg;
    cfg.seed = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 1;
    cfg.steps = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 200000;
    cfg.max_abs_position = 10'000;
    if (argc > 4) cfg.fee_per_share = std::atoll(argv[4]);
    std::cout << "seed=" << cfg.seed << " steps=" << cfg.steps << " fee=" << cfg.fee_per_share << " ticks/share\n";

    NullStrategy none;
    report("baseline    ", run_simulation(cfg, none));

    TwapStrategy twap(Side::Buy, 5000, 1000, 50, 100);
    const SimResult t = run_simulation(cfg, twap);
    report("twap-buy    ", t);
    if (t.traded_shares > 0 && twap.arrival_mid()) {
        const std::int64_t avg = t.notional / static_cast<std::int64_t>(t.traded_shares);
        std::cout << "  twap arrival_mid=" << *twap.arrival_mid() << " avg_fill=" << avg
                  << " slippage_ticks=" << (avg - *twap.arrival_mid()) << " (excludes fees)\n";
    }

    MarketMaker mm(argc > 3 ? std::atoll(argv[3]) : 100, 1, 10, cfg.tick);
    report("market-maker", run_simulation(cfg, mm));
    return 0;
}