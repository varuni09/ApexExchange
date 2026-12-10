#include "apex/orderbook/order_book.hpp"

#include <gtest/gtest.h>

namespace apex {
namespace {

Order buy(std::uint64_t id, std::int64_t price, std::uint32_t qty) {
    return {id, Side::Buy, OrderType::Limit, price, qty};
}
Order sell(std::uint64_t id, std::int64_t price, std::uint32_t qty) {
    return {id, Side::Sell, OrderType::Limit, price, qty};
}
Order market_buy(std::uint64_t id, std::uint32_t qty) {
    return {id, Side::Buy, OrderType::Market, 0, qty};
}
Order market_sell(std::uint64_t id, std::uint32_t qty) {
    return {id, Side::Sell, OrderType::Market, 0, qty};
}

// The book is checked after every test via this fixture.
class OrderBookTest : public ::testing::Test {
protected:
    void TearDown() override { EXPECT_TRUE(book.check_invariants()); }
    OrderBook book;
};

TEST(OrderBookCapacity, HintDoesNotLimitTheBook) {
    OrderBook small(2);  // hint far smaller than what we insert
    for (std::uint64_t id = 1; id <= 1000; ++id) {
        const auto r = small.submit(buy(id, 900'000 - static_cast<std::int64_t>(id), 10));
        ASSERT_EQ(r.status, SubmitStatus::Accepted);
    }
    EXPECT_EQ(small.order_count(), 1000u);
    EXPECT_TRUE(small.check_invariants());
}

TEST_F(OrderBookTest, TradeBufferVersionAppendsAndDoesNotClear) {
    book.submit(sell(1, 1'000'000, 10));
    std::vector<Trade> trades;
    trades.push_back(Trade{99, 98, 5, 1, Side::Sell});  // pre-existing entry must survive

    const SubmitSummary summary = book.submit(buy(2, 1'000'000, 10), trades);
    EXPECT_EQ(summary.status, SubmitStatus::Accepted);
    EXPECT_EQ(summary.filled, 10u);
    ASSERT_EQ(trades.size(), 2u);
    EXPECT_EQ(trades[0].buy_order_id, 99u);
    EXPECT_EQ(trades[1], (Trade{2, 1, 1'000'000, 10, Side::Buy}));
}

TEST_F(OrderBookTest, TradeBufferVersionLeavesBufferUntouchedOnRejection) {
    std::vector<Trade> trades;
    const SubmitSummary summary = book.submit(buy(1, 1'000'000, 0), trades);  // invalid
    EXPECT_EQ(summary.status, SubmitStatus::RejectedInvalid);
    EXPECT_TRUE(trades.empty());
}

TEST_F(OrderBookTest, EmptyBookHasNoPrices) {
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_FALSE(book.best_ask().has_value());
    EXPECT_FALSE(book.spread().has_value());
    EXPECT_EQ(book.order_count(), 0u);
}

TEST_F(OrderBookTest, NonCrossingOrdersRest) {
    book.submit(buy(1, 1'000'000, 100));
    book.submit(sell(2, 1'000'500, 100));
    EXPECT_EQ(book.best_bid(), 1'000'000);
    EXPECT_EQ(book.best_ask(), 1'000'500);
    EXPECT_EQ(book.spread(), 500);
    EXPECT_EQ(book.order_count(), 2u);
}

TEST_F(OrderBookTest, BestBidIsHighestBestAskIsLowest) {
    book.submit(buy(1, 990'000, 10));
    book.submit(buy(2, 995'000, 10));
    book.submit(sell(3, 1'010'000, 10));
    book.submit(sell(4, 1'005'000, 10));
    EXPECT_EQ(book.best_bid(), 995'000);
    EXPECT_EQ(book.best_ask(), 1'005'000);
}

TEST_F(OrderBookTest, ExactMatchFillsBothCompletely) {
    book.submit(sell(1, 1'000'000, 100));
    const SubmitResult r = book.submit(buy(2, 1'000'000, 100));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0], (Trade{2, 1, 1'000'000, 100, Side::Buy}));
    EXPECT_EQ(r.filled, 100u);
    EXPECT_EQ(r.resting, 0u);
    EXPECT_EQ(book.order_count(), 0u);
}

TEST_F(OrderBookTest, TimePriorityWithinPriceLevel) {
    book.submit(sell(1, 1'000'000, 50));
    book.submit(sell(2, 1'000'000, 50));
    const SubmitResult r = book.submit(buy(3, 1'000'000, 50));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].sell_order_id, 1u);  // #1 arrived first
}

TEST_F(OrderBookTest, TradesAtRestingPrice) {
    book.submit(sell(1, 1'000'000, 10));
    const SubmitResult r = book.submit(buy(2, 1'010'000, 10));  // willing to pay more
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].price, 1'000'000);  // but pays the resting price
}

TEST_F(OrderBookTest, PartialFillRestsRemainder) {
    book.submit(sell(1, 1'000'000, 30));
    const SubmitResult r = book.submit(buy(2, 1'000'000, 100));
    EXPECT_EQ(r.filled, 30u);
    EXPECT_EQ(r.resting, 70u);
    EXPECT_EQ(book.best_bid(), 1'000'000);
    EXPECT_FALSE(book.best_ask().has_value());
}

TEST_F(OrderBookTest, PartiallyFilledRestingOrderKeepsPriority) {
    book.submit(sell(1, 1'000'000, 100));
    book.submit(sell(2, 1'000'000, 100));
    book.submit(buy(3, 1'000'000, 40));                       // #1 now has 60 left
    const SubmitResult r = book.submit(buy(4, 1'000'000, 10));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].sell_order_id, 1u);  // still first in line
}

TEST_F(OrderBookTest, SweepsMultipleLevelsInPriceOrder) {
    book.submit(sell(1, 1'000'200, 10));
    book.submit(sell(2, 1'000'000, 10));
    book.submit(sell(3, 1'000'100, 10));
    const SubmitResult r = book.submit(buy(4, 1'000'200, 30));
    ASSERT_EQ(r.trades.size(), 3u);
    EXPECT_EQ(r.trades[0].price, 1'000'000);
    EXPECT_EQ(r.trades[1].price, 1'000'100);
    EXPECT_EQ(r.trades[2].price, 1'000'200);
}

TEST_F(OrderBookTest, LimitStopsAtItsPrice) {
    book.submit(sell(1, 1'000'000, 10));
    book.submit(sell(2, 1'000'500, 10));
    const SubmitResult r = book.submit(buy(3, 1'000'000, 20));
    EXPECT_EQ(r.filled, 10u);
    EXPECT_EQ(r.resting, 10u);
    EXPECT_EQ(book.best_ask(), 1'000'500);  // #2 untouched
}

TEST_F(OrderBookTest, MarketOrderRemainderIsCancelled) {
    book.submit(buy(1, 1'000'000, 30));
    const SubmitResult r = book.submit(market_sell(2, 100));
    EXPECT_EQ(r.filled, 30u);
    EXPECT_EQ(r.cancelled, 70u);
    EXPECT_EQ(r.resting, 0u);
    EXPECT_EQ(book.order_count(), 0u);
}

TEST_F(OrderBookTest, MarketOrderIntoEmptyBook) {
    const SubmitResult r = book.submit(market_buy(1, 10));
    EXPECT_EQ(r.status, SubmitStatus::Accepted);
    EXPECT_TRUE(r.trades.empty());
    EXPECT_EQ(r.cancelled, 10u);
}

TEST_F(OrderBookTest, RejectsInvalidOrder) {
    const SubmitResult r = book.submit(buy(1, 1'000'000, 0));
    EXPECT_EQ(r.status, SubmitStatus::RejectedInvalid);
    EXPECT_EQ(book.order_count(), 0u);
}

TEST_F(OrderBookTest, RejectsDuplicateActiveId) {
    book.submit(buy(1, 1'000'000, 10));
    const SubmitResult r = book.submit(buy(1, 990'000, 10));
    EXPECT_EQ(r.status, SubmitStatus::RejectedDuplicateId);
    EXPECT_EQ(book.order_count(), 1u);
}

TEST_F(OrderBookTest, CancelRemovesOrderAndEmptyLevel) {
    book.submit(buy(1, 1'000'000, 10));
    EXPECT_TRUE(book.cancel(1));
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_FALSE(book.cancel(1));  // already gone
}

TEST_F(OrderBookTest, CancelUnknownIdFails) {
    EXPECT_FALSE(book.cancel(42));
}

TEST_F(OrderBookTest, CancelledOrderLosesItsPlace) {
    book.submit(sell(1, 1'000'000, 10));
    book.submit(sell(2, 1'000'000, 10));
    book.cancel(1);
    const SubmitResult r = book.submit(buy(3, 1'000'000, 10));
    ASSERT_EQ(r.trades.size(), 1u);
    EXPECT_EQ(r.trades[0].sell_order_id, 2u);
}

TEST_F(OrderBookTest, FullyFilledIdCanBeCancelledNoLonger) {
    book.submit(sell(1, 1'000'000, 10));
    book.submit(buy(2, 1'000'000, 10));
    EXPECT_FALSE(book.cancel(1));
}

// ---- PooledOrderBook: same behaviour as OrderBook, nodes come from a pool ----

TEST(PooledOrderBook, MatchesInPriceTimeOrder) {
    PooledOrderBook book;
    book.submit(sell(1, 1'000'000, 10));
    book.submit(sell(2, 1'000'000, 10));  // same price, later
    book.submit(sell(3, 1'000'100, 10));
    const auto r = book.submit(buy(4, 1'000'100, 25));
    ASSERT_EQ(r.trades.size(), 3u);
    EXPECT_EQ(r.trades[0].sell_order_id, 1u);  // oldest at the best price first
    EXPECT_EQ(r.trades[1].sell_order_id, 2u);
    EXPECT_EQ(r.trades[2].sell_order_id, 3u);
    EXPECT_EQ(r.filled, 25u);
    EXPECT_TRUE(book.check_invariants());
}

TEST(PooledOrderBook, CancelRemovesOrderAndEmptyLevel) {
    PooledOrderBook book;
    book.submit(buy(1, 990'000, 10));
    EXPECT_TRUE(book.cancel(1));
    EXPECT_FALSE(book.cancel(1));
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_EQ(book.order_count(), 0u);
    EXPECT_TRUE(book.check_invariants());
}

TEST(PooledOrderBook, HintDoesNotLimitTheBookAndReusesFreedNodes) {
    PooledOrderBook book(2);  // hint far smaller than what we insert
    for (int round = 0; round < 3; ++round) {  // fill, empty, refill: freed nodes get recycled
        for (std::uint64_t id = 1; id <= 1000; ++id) {
            const auto r = book.submit(buy(id, 900'000 - static_cast<std::int64_t>(id), 10));
            ASSERT_EQ(r.status, SubmitStatus::Accepted);
        }
        EXPECT_EQ(book.order_count(), 1000u);
        for (std::uint64_t id = 1; id <= 1000; ++id) {
            ASSERT_TRUE(book.cancel(id));
        }
        EXPECT_EQ(book.order_count(), 0u);
        EXPECT_TRUE(book.check_invariants());
    }
}

TEST(PooledOrderBook, DestroyingABookWithRestingOrdersIsSafe) {
    // Containers must be destroyed before the pool that backs them (checked by ASan).
    PooledOrderBook book;
    for (std::uint64_t id = 1; id <= 500; ++id) {
        book.submit(id % 2 == 0 ? buy(id, 990'000 - static_cast<std::int64_t>(id), 5)
                                : sell(id, 1'010'000 + static_cast<std::int64_t>(id), 5));
    }
    EXPECT_EQ(book.order_count(), 500u);
}

}  // namespace
}  // namespace apex
