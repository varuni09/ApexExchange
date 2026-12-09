#include "apex/replay/replay_order_book.hpp"

#include <gtest/gtest.h>

namespace apex {
namespace {

class ReplayOrderBookTest : public ::testing::Test {
protected:
    ReplayOrderBook book;

    void TearDown() override {
        EXPECT_TRUE(book.check_invariants());
    }
};

TEST_F(ReplayOrderBookTest, EmptyBook) {
    EXPECT_EQ(book.order_count(), 0u);
    EXPECT_EQ(book.total_quantity(), 0u);
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_FALSE(book.best_ask().has_value());
}

TEST_F(ReplayOrderBookTest, AddsOrdersAndMaintainsBestPrices) {
    EXPECT_TRUE(book.add(1, Side::Buy, 100, 1000000));
    EXPECT_TRUE(book.add(2, Side::Buy, 50, 1010000));
    EXPECT_TRUE(book.add(3, Side::Sell, 80, 1020000));

    EXPECT_EQ(book.best_bid(), 1010000);
    EXPECT_EQ(book.best_ask(), 1020000);
    EXPECT_EQ(book.order_count(), 3u);
    EXPECT_EQ(book.total_quantity(), 230u);
}

TEST_F(ReplayOrderBookTest, PreservesFifoOrder) {
    book.add(1, Side::Buy, 100, 1000000);
    book.add(2, Side::Buy, 200, 1000000);
    book.add(3, Side::Buy, 300, 1000000);

    const auto orders = book.snapshot();

    ASSERT_EQ(orders.size(), 3u);
    EXPECT_EQ(orders[0].id, 1u);
    EXPECT_EQ(orders[1].id, 2u);
    EXPECT_EQ(orders[2].id, 3u);
}

TEST_F(ReplayOrderBookTest, PartialExecutionReducesQuantity) {
    book.add(1, Side::Buy, 100, 1000000);

    EXPECT_TRUE(book.execute(1, 40));
    EXPECT_EQ(book.total_quantity(), 60u);
    EXPECT_EQ(book.order_count(), 1u);
}

TEST_F(ReplayOrderBookTest, FullExecutionRemovesOrder) {
    book.add(1, Side::Buy, 100, 1000000);

    EXPECT_TRUE(book.execute(1, 100));
    EXPECT_EQ(book.order_count(), 0u);
    EXPECT_FALSE(book.best_bid().has_value());
}

TEST_F(ReplayOrderBookTest, PartialCancellationReducesQuantity) {
    book.add(1, Side::Sell, 100, 1010000);

    EXPECT_TRUE(book.cancel(1, 30));
    EXPECT_EQ(book.total_quantity(), 70u);
}

TEST_F(ReplayOrderBookTest, DeleteRemovesEntireOrder) {
    book.add(1, Side::Sell, 100, 1010000);

    EXPECT_TRUE(book.erase(1));
    EXPECT_FALSE(book.erase(1));
    EXPECT_EQ(book.order_count(), 0u);
}

TEST_F(ReplayOrderBookTest, ReplacementUsesNewIdAndPrice) {
    book.add(1, Side::Buy, 100, 1000000);

    EXPECT_TRUE(book.replace(1, 2, 200, 1010000));

    const auto orders = book.snapshot();

    ASSERT_EQ(orders.size(), 1u);
    EXPECT_EQ(orders[0].id, 2u);
    EXPECT_EQ(orders[0].quantity, 200u);
    EXPECT_EQ(orders[0].price, 1010000);
    EXPECT_EQ(orders[0].side, Side::Buy);
}

TEST_F(ReplayOrderBookTest, AllowsTemporarilyCrossedBook) {
    book.add(1, Side::Buy, 100, 1020000);
    book.add(2, Side::Sell, 100, 1010000);

    EXPECT_EQ(book.best_bid(), 1020000);
    EXPECT_EQ(book.best_ask(), 1010000);
    EXPECT_TRUE(book.check_invariants());
}

TEST_F(ReplayOrderBookTest, RejectsInvalidOperations) {
    EXPECT_FALSE(book.add(0, Side::Buy, 100, 1000000));
    EXPECT_FALSE(book.add(1, Side::Buy, 0, 1000000));
    EXPECT_FALSE(book.add(1, Side::Buy, 100, 0));

    book.add(1, Side::Buy, 100, 1000000);

    EXPECT_FALSE(book.add(1, Side::Sell, 100, 1010000));
    EXPECT_FALSE(book.execute(1, 101));
    EXPECT_FALSE(book.cancel(999, 10));
    EXPECT_FALSE(book.erase(999));
    EXPECT_FALSE(book.replace(999, 2, 100, 1000000));
}

}  // namespace
}  // namespace apex
