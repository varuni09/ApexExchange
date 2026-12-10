#include <gtest/gtest.h>

#include <cstdlib>

#include "apex/strategies/sim.hpp"

using namespace apex;
using namespace apex::strategies;

namespace {
SimConfig make_cfg(std::uint64_t seed, std::uint64_t steps, std::int64_t max_pos) {
    SimConfig c;
    c.seed = seed;
    c.steps = steps;
    c.max_abs_position = max_pos;
    return c;
}
}  // namespace

TEST(StrategySim, NullStrategyNeverTouchesPortfolio) {
    NullStrategy s;
    const SimResult r = run_simulation(make_cfg(1, 20000, 1000), s);
    EXPECT_EQ(r.fills, 0u);
    EXPECT_EQ(r.position, 0);
    EXPECT_EQ(r.cash, 0);
    EXPECT_EQ(r.fees, 0);
    EXPECT_EQ(r.final_equity, 0);
    EXPECT_TRUE(r.invariants_ok);
    EXPECT_GT(r.background_orders, 40000u);
}

TEST(StrategySim, TwapBuysExactlyTheTargetAndPaysFees) {
    const SimConfig c = make_cfg(1, 20000, 10'000);
    TwapStrategy twap(Side::Buy, 1000, 100, 10, 50);
    const SimResult r = run_simulation(c, twap);
    EXPECT_TRUE(r.invariants_ok);
    EXPECT_EQ(r.position, 1000);
    EXPECT_EQ(r.traded_shares, 1000u);
    EXPECT_EQ(r.fees, c.fee_per_share * 1000);
    EXPECT_EQ(r.cash, -r.notional);  // buys only: cash paid equals notional
    ASSERT_TRUE(twap.arrival_mid().has_value());
    EXPECT_GT(*twap.arrival_mid(), 0);
}

TEST(StrategySim, MarketMakerGetsFilledAndRespectsPositionLimit) {
    const SimConfig c = make_cfg(1, 50000, 200);
    MarketMaker mm(100, 1, 10, c.tick);
    const SimResult r = run_simulation(c, mm);
    EXPECT_TRUE(r.invariants_ok);
    EXPECT_GT(r.fills, 0u);
    EXPECT_LE(r.max_abs_position_seen, c.max_abs_position);
    EXPECT_LE(std::llabs(r.position), c.max_abs_position);
}

TEST(StrategySim, SameSeedSameResultDifferentSeedDifferent) {
    auto run = [](std::uint64_t seed) {
        MarketMaker mm(100, 1, 10, 100);
        return run_simulation(make_cfg(seed, 20000, 200), mm);
    };
    EXPECT_EQ(run(7), run(7));
    EXPECT_FALSE(run(7) == run(8));
}