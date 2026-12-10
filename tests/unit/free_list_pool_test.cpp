#include "apex/memory/free_list_nodes.hpp"
#include "apex/orderbook/order_book.hpp"
#include "differential/random_operations.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <set>
#include <vector>

namespace {

using apex::FreeListOrderBook;
using apex::FreeListResource;
using apex::Order;
using apex::OrderBook;
using apex::OrderType;
using apex::Side;
using apex::Trade;
using apex::testing::Operation;
using apex::testing::RandomOperations;

// ---- FreeListResource on its own ----

TEST(FreeListResource, FreedBlockIsReusedForTheSameSizeClass) {
    FreeListResource pool;
    void* a = pool.allocate(40, 8);
    pool.deallocate(a, 40, 8);
    void* b = pool.allocate(33, 8);  // 33..48 bytes are the same 48-byte class
    EXPECT_EQ(a, b);
    pool.deallocate(b, 33, 8);
}

TEST(FreeListResource, DifferentSizeClassesDoNotShareBlocks) {
    FreeListResource pool;
    void* small = pool.allocate(16, 8);
    pool.deallocate(small, 16, 8);
    void* larger = pool.allocate(64, 8);
    EXPECT_NE(small, larger);
    pool.deallocate(larger, 64, 8);
}

TEST(FreeListResource, LiveBlocksAreDistinctAlignedAndAcrossChunks) {
    FreeListResource pool;
    std::set<void*> seen;
    std::vector<void*> blocks;
    // 10,000 x 48 bytes = 480,000 bytes: more than one 256 KiB chunk.
    for (int i = 0; i < 10'000; ++i) {
        void* p = pool.allocate(48, 8);
        EXPECT_EQ(reinterpret_cast<std::uintptr_t>(p) % 16, 0U);
        EXPECT_TRUE(seen.insert(p).second) << "block handed out twice";
        blocks.push_back(p);
    }
    for (void* p : blocks) {
        pool.deallocate(p, 48, 8);
    }
}

TEST(FreeListResource, LargeAndOverAlignedRequestsFallBackToOperatorNew) {
    FreeListResource pool;
    void* big = pool.allocate(10'000, 8);   // larger than kMaxBlockBytes
    ASSERT_NE(big, nullptr);
    pool.deallocate(big, 10'000, 8);
    void* aligned = pool.allocate(64, 64);  // stricter than the 16-byte granule
    ASSERT_NE(aligned, nullptr);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(aligned) % 64, 0U);
    pool.deallocate(aligned, 64, 64);
}

// ---- FreeListOrderBook: same behaviour as OrderBook ----

TEST(FreeListOrderBook, MatchesInPriceTimeOrder) {
    FreeListOrderBook book;
    book.submit(Order{1, Side::Sell, OrderType::Limit, 1'000'100, 50});
    book.submit(Order{2, Side::Sell, OrderType::Limit, 1'000'100, 50});
    book.submit(Order{3, Side::Sell, OrderType::Limit, 1'000'000, 30});
    const auto result = book.submit(Order{4, Side::Buy, OrderType::Limit, 1'000'100, 100});
    ASSERT_EQ(result.trades.size(), 3U);
    EXPECT_EQ(result.trades[0].sell_order_id, 3U);  // best price first
    EXPECT_EQ(result.trades[1].sell_order_id, 1U);  // then oldest at that price
    EXPECT_EQ(result.trades[2].sell_order_id, 2U);
    EXPECT_EQ(result.trades[2].quantity, 20U);
    EXPECT_TRUE(book.check_invariants());
}

TEST(FreeListOrderBook, CancelRemovesOrderAndEmptyLevel) {
    FreeListOrderBook book;
    book.submit(Order{1, Side::Buy, OrderType::Limit, 990'000, 10});
    EXPECT_TRUE(book.cancel(1));
    EXPECT_FALSE(book.cancel(1));
    EXPECT_FALSE(book.best_bid().has_value());
    EXPECT_EQ(book.order_count(), 0U);
    EXPECT_TRUE(book.check_invariants());
}

TEST(FreeListOrderBook, HintDoesNotLimitTheBookAndFreedNodesAreReused) {
    FreeListOrderBook book(2);  // hint far smaller than what we insert
    for (std::uint64_t i = 1; i <= 5'000; ++i) {
        book.submit(Order{i, Side::Buy, OrderType::Limit, 990'000 - static_cast<std::int64_t>(i % 50) * 100, 10});
    }
    EXPECT_EQ(book.order_count(), 5'000U);
    for (std::uint64_t i = 1; i <= 5'000; ++i) {
        ASSERT_TRUE(book.cancel(i));
    }
    for (std::uint64_t i = 5'001; i <= 10'000; ++i) {
        book.submit(Order{i, Side::Sell, OrderType::Limit, 1'010'000 + static_cast<std::int64_t>(i % 50) * 100, 10});
    }
    EXPECT_EQ(book.order_count(), 5'000U);
    EXPECT_TRUE(book.check_invariants());
}

TEST(FreeListOrderBook, DestroyingABookWithRestingOrdersIsSafe) {
    FreeListOrderBook book;
    for (std::uint64_t i = 1; i <= 100; ++i) {
        book.submit(Order{i, i % 2 == 0 ? Side::Buy : Side::Sell, OrderType::Limit,
                          i % 2 == 0 ? 990'000 : 1'010'000, 5});
    }
    // book goes out of scope with 100 resting orders; the sanitizer jobs check for leaks.
}

// ---- Same answers as the standard book on random streams ----
// OrderBook is already verified against ReferenceEngine by the differential test, so equal
// results here mean FreeListOrderBook matches the reference engine too.
TEST(FreeListOrderBook, IdenticalToStandardBookOnRandomStreams) {
    constexpr std::size_t kOperations = 20'000;
    constexpr std::size_t kCapacities[] = {0, 64, 100'000};

    for (std::uint64_t seed = 1; seed <= 40; ++seed) {
        OrderBook standard(kCapacities[seed % 3]);
        FreeListOrderBook pooled(kCapacities[seed % 3]);
        RandomOperations generator(seed);
        std::vector<Trade> buffer;

        for (std::size_t i = 0; i < kOperations; ++i) {
            const Operation op = generator.next();
            if (op.kind == Operation::Kind::Submit) {
                const auto expected = standard.submit(op.order);
                if (seed % 2 == 0) {  // exercise both submit overloads
                    buffer.clear();
                    const auto summary = pooled.submit(op.order, buffer);
                    ASSERT_EQ(summary.status, expected.status) << "seed " << seed << " op " << i;
                    ASSERT_EQ(summary.filled, expected.filled) << "seed " << seed << " op " << i;
                    ASSERT_EQ(summary.resting, expected.resting) << "seed " << seed << " op " << i;
                    ASSERT_EQ(summary.cancelled, expected.cancelled) << "seed " << seed << " op " << i;
                    ASSERT_EQ(buffer, expected.trades) << "seed " << seed << " op " << i;
                } else {
                    ASSERT_EQ(pooled.submit(op.order), expected) << "seed " << seed << " op " << i;
                }
            } else {
                ASSERT_EQ(pooled.cancel(op.cancel_id), standard.cancel(op.cancel_id))
                    << "seed " << seed << " op " << i;
            }
            if (i % 500 == 0) {
                ASSERT_TRUE(pooled.check_invariants()) << "seed " << seed << " op " << i;
            }
        }
        ASSERT_EQ(pooled.snapshot(), standard.snapshot()) << "seed " << seed;
        ASSERT_TRUE(pooled.check_invariants()) << "seed " << seed;
    }
}

// ---- Page pre-touch variant (Experiment 006b): same behaviour ----
TEST(FreeListTouchedOrderBook, IdenticalToStandardBookOnRandomStreams) {
    for (std::uint64_t seed = 1; seed <= 10; ++seed) {
        OrderBook standard(100'000);
        apex::FreeListTouchedOrderBook touched(100'000);
        RandomOperations generator(seed);
        for (std::size_t i = 0; i < 20'000; ++i) {
            const Operation op = generator.next();
            if (op.kind == Operation::Kind::Submit) {
                ASSERT_EQ(touched.submit(op.order), standard.submit(op.order)) << "seed " << seed << " op " << i;
            } else {
                ASSERT_EQ(touched.cancel(op.cancel_id), standard.cancel(op.cancel_id)) << "seed " << seed << " op " << i;
            }
        }
        ASSERT_EQ(touched.snapshot(), standard.snapshot()) << "seed " << seed;
        ASSERT_TRUE(touched.check_invariants());
    }
}

}  // namespace
