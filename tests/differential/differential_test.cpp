#include "apex/matching/reference_engine.hpp"
#include "apex/orderbook/order_book.hpp"
#include "differential/random_operations.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <iostream>

namespace apex {
namespace {

struct RunStats {
    std::uint64_t operations = 0;
    std::uint64_t trades = 0;
    std::uint64_t rejections = 0;
    std::uint64_t successful_cancels = 0;
};

// Runs one seed through both engines. Stops at the FIRST difference so the
// failure message points at the exact operation that diverged.
template <class Book>
void run_seed(std::uint64_t seed, int operation_count, std::size_t capacity, bool use_buffer_api,
              RunStats& stats) {
    SCOPED_TRACE("seed = " + std::to_string(seed));

    Book book(capacity);
    ReferenceEngine reference;
    std::vector<Trade> trade_buffer;  // reused across operations when use_buffer_api is true
    testing::RandomOperations generator(seed);

    for (int i = 0; i < operation_count; ++i) {
        SCOPED_TRACE("operation #" + std::to_string(i));
        const testing::Operation op = generator.next();
        ++stats.operations;

        if (op.kind == testing::Operation::Kind::Submit) {
            SubmitResult fast;
            if (use_buffer_api) {
                trade_buffer.clear();
                const SubmitSummary summary = book.submit(op.order, trade_buffer);
                fast.status = summary.status;
                fast.filled = summary.filled;
                fast.resting = summary.resting;
                fast.cancelled = summary.cancelled;
                fast.trades = trade_buffer;
            } else {
                fast = book.submit(op.order);
            }
            const SubmitResult slow = reference.submit(op.order);
            ASSERT_EQ(fast, slow) << "submit results differ for order id " << op.order.id;

            stats.trades += fast.trades.size();
            if (fast.status != SubmitStatus::Accepted) {
                ++stats.rejections;
            } else {
                ASSERT_EQ(fast.filled + fast.resting + fast.cancelled, op.order.quantity)
                    << "quantity not conserved";
            }
        } else {
            const bool fast = book.cancel(op.cancel_id);
            const bool slow = reference.cancel(op.cancel_id);
            ASSERT_EQ(fast, slow) << "cancel results differ for id " << op.cancel_id;
            stats.successful_cancels += fast ? 1 : 0;
        }

        ASSERT_TRUE(book.check_invariants());

        if (i % 50 == 0) {  // full-book comparison is slower, so do it periodically
            ASSERT_EQ(book.snapshot(), reference.snapshot());
        }
    }
    ASSERT_EQ(book.snapshot(), reference.snapshot()) << "final books differ";
}

TEST(Differential, OrderBookAndPooledOrderBookMatchReferenceEngine) {
    constexpr std::uint64_t kSeeds = 100;
    constexpr int kOperationsPerSeed = 5'000;

    RunStats stats;
    for (std::uint64_t seed = 1; seed <= kSeeds; ++seed) {
        // The capacity hint is a performance setting only: behaviour must be identical
        // whether the index starts empty, tiny, or oversized.
        constexpr std::size_t kCapacities[] = {0, 8, 100'000};
        // Both node-allocation policies must behave identically to the reference engine.
        run_seed<OrderBook>(seed, kOperationsPerSeed, kCapacities[seed % 3], seed % 2 == 0, stats);
        if (HasFatalFailure()) {
            return;  // stop at the first failing seed
        }
        run_seed<PooledOrderBook>(seed, kOperationsPerSeed, kCapacities[seed % 3], seed % 2 == 0,
                                  stats);
        if (HasFatalFailure()) {
            return;
        }
    }

    // Guard against a useless test: if nothing ever traded, we proved nothing.
    EXPECT_GT(stats.trades, stats.operations / 10);
    EXPECT_GT(stats.rejections, 0u);
    EXPECT_GT(stats.successful_cancels, 0u);

    std::cout << "[ stats    ] " << stats.operations << " operations, " << stats.trades
              << " trades, " << stats.rejections << " rejections, "
              << stats.successful_cancels << " successful cancels, 0 mismatches\n";
}

}  // namespace
}  // namespace apex
