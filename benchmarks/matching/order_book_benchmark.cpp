// Throughput benchmarks for OrderBook using Google Benchmark.
//
// Each benchmark pre-generates its input OUTSIDE the timed region, so we
// measure the order book, not the random number generator.

#include "apex/orderbook/order_book.hpp"
#include "differential/random_operations.hpp"

#include <benchmark/benchmark.h>

#include <cstdint>
#include <memory>
#include <vector>

namespace {

using apex::Order;
using apex::OrderBook;
using apex::PooledOrderBook;
using apex::FreeListOrderBook;
using apex::FreeListTouchedOrderBook;
using apex::OrderType;
using apex::Side;
using apex::testing::Operation;
using apex::testing::RandomOperations;

std::vector<Operation> make_operations(std::uint64_t seed, std::size_t count) {
    RandomOperations generator(seed);
    std::vector<Operation> ops;
    ops.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        ops.push_back(generator.next());
    }
    return ops;
}

// Mixed workload: the same random stream used by the differential test
// (~70% limit, ~10% market, ~20% cancel, a few invalid/duplicate orders,
// prices within +/-20 ticks of $100.00 so many orders cross and trade).
void BM_MixedWorkload(benchmark::State& state) {
    const auto count = static_cast<std::size_t>(state.range(0));
    const auto capacity = static_cast<std::size_t>(state.range(1));  // index capacity hint
    const std::vector<Operation> ops = make_operations(42, count);

    for (auto _ : state) {
        state.PauseTiming();
        OrderBook book(capacity);  // fresh book each iteration; construction not timed
        state.ResumeTiming();

        for (const Operation& op : ops) {
            if (op.kind == Operation::Kind::Submit) {
                auto result = book.submit(op.order);
                benchmark::DoNotOptimize(result);  // stop the compiler deleting the work
            } else {
                bool cancelled = book.cancel(op.cancel_id);
                benchmark::DoNotOptimize(cancelled);
            }
        }
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * count));
}
BENCHMARK(BM_MixedWorkload)->Args({100'000, 0})->Args({100'000, 100'000})->Unit(benchmark::kMillisecond);

// Identical workload to BM_MixedWorkload, but reuses one caller-owned trade buffer
// instead of letting every submit() build a fresh std::vector<Trade>.
void BM_MixedWorkloadTradeBuffer(benchmark::State& state) {
    const auto count = static_cast<std::size_t>(state.range(0));
    const auto capacity = static_cast<std::size_t>(state.range(1));  // index capacity hint
    const std::vector<Operation> ops = make_operations(42, count);

    for (auto _ : state) {
        state.PauseTiming();
        OrderBook book(capacity);
        std::vector<apex::Trade> trades;  // grows to its high-water mark, then stays
        state.ResumeTiming();

        for (const Operation& op : ops) {
            if (op.kind == Operation::Kind::Submit) {
                trades.clear();  // keeps capacity
                auto summary = book.submit(op.order, trades);
                benchmark::DoNotOptimize(summary);
                benchmark::DoNotOptimize(trades.data());
            } else {
                bool cancelled = book.cancel(op.cancel_id);
                benchmark::DoNotOptimize(cancelled);
            }
        }
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * count));
}
BENCHMARK(BM_MixedWorkloadTradeBuffer)->Args({100'000, 100'000})->Unit(benchmark::kMillisecond);

// Experiment 005: the same mixed workload and reused trade buffer for both node-allocation
// policies, so the only difference is where list/map/hash nodes come from.
// The book is built and destroyed OUTSIDE the timed region: otherwise freeing ~85,000 nodes one by
// one at the end of every iteration would be charged to the standard book and not to the pool.
// The pool's own growth (new chunks while the book fills up) IS inside the timed region.
template <class Book>
void BM_NodeAllocation(benchmark::State& state) {
    const auto count = static_cast<std::size_t>(state.range(0));
    const auto capacity = static_cast<std::size_t>(state.range(1));  // index capacity hint
    const std::vector<Operation> ops = make_operations(42, count);

    for (auto _ : state) {
        state.PauseTiming();
        auto book = std::make_unique<Book>(capacity);
        std::vector<apex::Trade> trades;
        trades.reserve(64);  // large enough that it never grows: growth is not what is compared
        state.ResumeTiming();

        for (const Operation& op : ops) {
            if (op.kind == Operation::Kind::Submit) {
                trades.clear();
                auto summary = book->submit(op.order, trades);
                benchmark::DoNotOptimize(summary);
                benchmark::DoNotOptimize(trades.data());
            } else {
                bool cancelled = book->cancel(op.cancel_id);
                benchmark::DoNotOptimize(cancelled);
            }
        }

        state.PauseTiming();
        book.reset();  // teardown not timed
        state.ResumeTiming();
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * count));
}
BENCHMARK_TEMPLATE(BM_NodeAllocation, OrderBook)
    ->Name("BM_Nodes_Standard")->Args({100'000, 100'000})->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_NodeAllocation, PooledOrderBook)
    ->Name("BM_Nodes_Pooled")->Args({100'000, 100'000})->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_NodeAllocation, FreeListOrderBook)
    ->Name("BM_Nodes_FreeList")->Args({100'000, 100'000})->Unit(benchmark::kMillisecond);
BENCHMARK_TEMPLATE(BM_NodeAllocation, FreeListTouchedOrderBook)
    ->Name("BM_Nodes_FreeListTouched")->Args({100'000, 100'000})->Unit(benchmark::kMillisecond);

// Insert-only: limit orders that never cross (bids below $100, asks above),
// so this isolates the cost of resting an order in the book.
void BM_RestNonCrossing(benchmark::State& state) {
    const auto count = static_cast<std::size_t>(state.range(0));
    const auto capacity = static_cast<std::size_t>(state.range(1));  // index capacity hint
    std::vector<Order> orders;
    orders.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const bool is_buy = i % 2 == 0;
        const auto level = static_cast<std::int64_t>(i % 50);
        orders.push_back(Order{
            i + 1,
            is_buy ? Side::Buy : Side::Sell,
            OrderType::Limit,
            is_buy ? 990'000 - level * 100 : 1'010'000 + level * 100,
            100,
        });
    }

    for (auto _ : state) {
        state.PauseTiming();
        OrderBook book(capacity);
        state.ResumeTiming();
        for (const Order& order : orders) {
            auto result = book.submit(order);
            benchmark::DoNotOptimize(result);
        }
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * count));
}
BENCHMARK(BM_RestNonCrossing)->Args({100'000, 0})->Args({100'000, 100'000})->Unit(benchmark::kMillisecond);

// Cancel-only: fill a book with resting orders (not timed), then cancel them all.
void BM_CancelAll(benchmark::State& state) {
    const auto count = static_cast<std::size_t>(state.range(0));

    for (auto _ : state) {
        state.PauseTiming();
        OrderBook book;
        for (std::size_t i = 0; i < count; ++i) {
            const auto level = static_cast<std::int64_t>(i % 50);
            book.submit(Order{i + 1, Side::Buy, OrderType::Limit, 990'000 - level * 100, 100});
        }
        state.ResumeTiming();

        for (std::size_t i = 0; i < count; ++i) {
            bool cancelled = book.cancel(i + 1);
            benchmark::DoNotOptimize(cancelled);
        }
    }
    state.SetItemsProcessed(static_cast<std::int64_t>(state.iterations() * count));
}
BENCHMARK(BM_CancelAll)->Arg(100'000)->Unit(benchmark::kMillisecond);

}  // namespace
