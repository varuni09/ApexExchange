#include "apex/analytics/market_snapshot.hpp"

#include <gtest/gtest.h>

namespace apex {
namespace {

TEST(MarketSnapshotTest, CapturesEmptyBook) {
    ReplayOrderBook book;

    const auto snapshot = capture_snapshot(book);

    EXPECT_FALSE(snapshot.best_bid.has_value());
    EXPECT_FALSE(snapshot.best_ask.has_value());
    EXPECT_FALSE(snapshot.midpoint.has_value());
    EXPECT_FALSE(snapshot.spread.has_value());
    EXPECT_TRUE(snapshot.bids.empty());
    EXPECT_TRUE(snapshot.asks.empty());
    EXPECT_EQ(snapshot.bid_quantity, 0);
    EXPECT_EQ(snapshot.ask_quantity, 0);
}

TEST(MarketSnapshotTest, CapturesBestPricesSpreadAndMidpoint) {
    ReplayOrderBook book;

    ASSERT_TRUE(book.add(1, Side::Buy, 10, 10000));
    ASSERT_TRUE(book.add(2, Side::Buy, 20, 9900));
    ASSERT_TRUE(book.add(3, Side::Sell, 15, 10200));
    ASSERT_TRUE(book.add(4, Side::Sell, 25, 10300));

    const auto snapshot = capture_snapshot(book);

    ASSERT_TRUE(snapshot.best_bid.has_value());
    ASSERT_TRUE(snapshot.best_ask.has_value());
    ASSERT_TRUE(snapshot.spread.has_value());
    ASSERT_TRUE(snapshot.midpoint.has_value());

    EXPECT_EQ(*snapshot.best_bid, 10000);
    EXPECT_EQ(*snapshot.best_ask, 10200);
    EXPECT_EQ(*snapshot.spread, 200);
    EXPECT_EQ(*snapshot.midpoint, 10100);
    EXPECT_EQ(snapshot.bid_quantity, 30);
    EXPECT_EQ(snapshot.ask_quantity, 40);
}

TEST(MarketSnapshotTest, AggregatesQuantityAtEachPriceLevel) {
    ReplayOrderBook book;

    ASSERT_TRUE(book.add(1, Side::Buy, 10, 10000));
    ASSERT_TRUE(book.add(2, Side::Buy, 20, 10000));
    ASSERT_TRUE(book.add(3, Side::Buy, 5, 9900));
    ASSERT_TRUE(book.add(4, Side::Sell, 7, 10100));
    ASSERT_TRUE(book.add(5, Side::Sell, 8, 10100));

    const auto snapshot = capture_snapshot(book);

    ASSERT_EQ(snapshot.bids.size(), 2);
    ASSERT_EQ(snapshot.asks.size(), 1);

    EXPECT_EQ(snapshot.bids[0], (PriceLevel{10000, 30}));
    EXPECT_EQ(snapshot.bids[1], (PriceLevel{9900, 5}));
    EXPECT_EQ(snapshot.asks[0], (PriceLevel{10100, 15}));
}

TEST(MarketSnapshotTest, RespectsRequestedDepth) {
    ReplayOrderBook book;

    ASSERT_TRUE(book.add(1, Side::Buy, 10, 10000));
    ASSERT_TRUE(book.add(2, Side::Buy, 10, 9900));
    ASSERT_TRUE(book.add(3, Side::Buy, 10, 9800));

    const auto snapshot = capture_snapshot(book, 2);

    ASSERT_EQ(snapshot.bids.size(), 2);
    EXPECT_EQ(snapshot.bids[0].price, 10000);
    EXPECT_EQ(snapshot.bids[1].price, 9900);
    EXPECT_EQ(snapshot.bid_quantity, 20);
}

TEST(MarketSnapshotTest, HandlesOneSidedBook) {
    ReplayOrderBook book;

    ASSERT_TRUE(book.add(1, Side::Buy, 10, 10000));

    const auto snapshot = capture_snapshot(book);

    EXPECT_TRUE(snapshot.best_bid.has_value());
    EXPECT_FALSE(snapshot.best_ask.has_value());
    EXPECT_FALSE(snapshot.spread.has_value());
    EXPECT_FALSE(snapshot.midpoint.has_value());
    EXPECT_EQ(snapshot.bid_quantity, 10);
    EXPECT_EQ(snapshot.ask_quantity, 0);
}

}  // namespace
}  // namespace apex
