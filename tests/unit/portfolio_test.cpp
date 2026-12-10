#include <gtest/gtest.h>

#include "apex/strategies/portfolio.hpp"

using apex::Side;
using apex::strategies::Portfolio;

TEST(Portfolio, RoundTripProfitIsExactAndFeesAreCharged) {
    Portfolio p(5, 1000);  // 5 ticks per share
    p.apply_fill(Side::Buy, 1'000'000, 100);
    EXPECT_EQ(p.position(), 100);
    p.apply_fill(Side::Sell, 1'010'000, 100);
    EXPECT_EQ(p.position(), 0);
    EXPECT_EQ(p.cash(), 1'000'000);  // 100 shares * 10,000 ticks
    EXPECT_EQ(p.fees(), 1000);       // 200 shares * 5 ticks
    EXPECT_EQ(p.equity(1'234'567), 999'000);  // flat: mark price is irrelevant
    EXPECT_EQ(p.fills(), 2u);
    EXPECT_EQ(p.traded_shares(), 200u);
}

TEST(Portfolio, ShortPositionGainsWhenPriceFalls) {
    Portfolio p(0, 1000);
    p.apply_fill(Side::Sell, 1'000'000, 50);
    EXPECT_EQ(p.position(), -50);
    EXPECT_EQ(p.equity(990'000), 500'000);   // 50 * 10,000 gain
    EXPECT_EQ(p.equity(1'010'000), -500'000);
}

TEST(Portfolio, MaxDrawdownIsPeakToTroughOfMarkedEquity) {
    Portfolio p(0, 1000);
    p.apply_fill(Side::Buy, 1'000'000, 100);
    EXPECT_EQ(p.mark(1'000'000), 0);
    EXPECT_EQ(p.mark(990'000), -1'000'000);
    EXPECT_EQ(p.max_drawdown(), 1'000'000);
    EXPECT_EQ(p.mark(1'020'000), 2'000'000);
    EXPECT_EQ(p.peak_equity(), 2'000'000);
    EXPECT_EQ(p.mark(1'000'000), 0);
    EXPECT_EQ(p.max_drawdown(), 2'000'000);  // peak 2,000,000 down to 0
}

TEST(Portfolio, PositionLimitCheck) {
    Portfolio p(0, 100);
    EXPECT_FALSE(p.would_breach(Side::Buy, 100));
    EXPECT_TRUE(p.would_breach(Side::Buy, 101));
    p.apply_fill(Side::Buy, 1'000'000, 60);
    EXPECT_TRUE(p.would_breach(Side::Buy, 41));
    EXPECT_FALSE(p.would_breach(Side::Buy, 40));
    EXPECT_FALSE(p.would_breach(Side::Sell, 160));   // ends at -100: allowed
    EXPECT_TRUE(p.would_breach(Side::Sell, 161));
}
