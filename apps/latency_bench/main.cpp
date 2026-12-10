// Per-operation latency measurement for OrderBook.
//
// Usage: apex_latency_bench [operations=1000000] [runs=5] [seed=42] [index_capacity=0] [reuse_trade_buffer=0] [node_mode=0]  (0 = malloc, 1 = std::pmr pool, 2 = free-list pool, 3 = free-list pool with page pre-touch)
//
// Method:
//  1. Pre-generate the whole operation stream (not timed).
//  2. One warm-up run, discarded (warms caches, branch predictors, page tables).
//  3. N measured runs, each on a fresh book with the same stream.
//  4. Each operation is timed individually with std::chrono::steady_clock.
//  5. Report percentiles per run, plus the clock's own overhead.
//
// Caveat: timing each operation adds the cost of two clock reads to every
// sample. We measure that overhead separately and report it, rather than
// silently subtracting it.

#include "apex/orderbook/order_book.hpp"
#include "differential/random_operations.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

#include <sys/resource.h>

namespace {

using Clock = std::chrono::steady_clock;
using apex::testing::Operation;

// Minor page faults of this process so far (pages touched for the first time).
std::uint64_t minor_faults_now() {
    rusage usage{};
    getrusage(RUSAGE_SELF, &usage);
    return static_cast<std::uint64_t>(usage.ru_minflt);
}

struct RunResult {
    std::vector<std::int64_t> latencies_ns;  // one per operation, sorted
    double total_seconds = 0.0;
    std::uint64_t trades = 0;
    std::uint64_t minor_faults = 0;  // page faults during the timed loop
};

template <class Book>
RunResult run_once(const std::vector<Operation>& ops, std::size_t capacity, bool reuse_buffer) {
    Book book(capacity);
    std::vector<apex::Trade> trade_buffer;  // used only when reuse_buffer is true
    RunResult result;
    result.latencies_ns.reserve(ops.size());

    const std::uint64_t faults_before = minor_faults_now();
    const auto run_start = Clock::now();
    for (const Operation& op : ops) {
        const auto start = Clock::now();
        if (op.kind == Operation::Kind::Submit) {
            if (reuse_buffer) {
                trade_buffer.clear();  // keeps capacity
                static_cast<void>(book.submit(op.order, trade_buffer));
                result.trades += trade_buffer.size();
            } else {
                result.trades += book.submit(op.order).trades.size();
            }
        } else {
            static_cast<void>(book.cancel(op.cancel_id));  // result unused; cancel still runs
        }
        const auto end = Clock::now();
        result.latencies_ns.push_back(
            std::chrono::duration_cast<std::chrono::nanoseconds>(end - start).count());
    }
    result.total_seconds = std::chrono::duration<double>(Clock::now() - run_start).count();
    result.minor_faults = minor_faults_now() - faults_before;

    std::sort(result.latencies_ns.begin(), result.latencies_ns.end());
    return result;
}

std::int64_t percentile(const std::vector<std::int64_t>& sorted, double p) {
    const auto index = static_cast<std::size_t>(p / 100.0 * static_cast<double>(sorted.size() - 1));
    return sorted[index];
}

std::int64_t measure_clock_overhead_ns() {
    constexpr int kSamples = 1'000'000;
    std::vector<std::int64_t> samples;
    samples.reserve(kSamples);
    for (int i = 0; i < kSamples; ++i) {
        const auto a = Clock::now();
        const auto b = Clock::now();
        samples.push_back(std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count());
    }
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];
}

std::string cpu_model() {
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::string line;
    while (std::getline(cpuinfo, line)) {
        if (line.rfind("model name", 0) == 0) {
            return line.substr(line.find(':') + 2);
        }
    }
    return "unknown";
}

}  // namespace

int main(int argc, char** argv) {
    const std::size_t operations = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 1'000'000;
    const int runs = argc > 2 ? std::atoi(argv[2]) : 5;
    const std::uint64_t seed = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 42;
    const std::size_t capacity = argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 0;
    const bool reuse_buffer = argc > 5 && std::strtoull(argv[5], nullptr, 10) != 0;
    const std::uint64_t node_mode = argc > 6 ? std::strtoull(argv[6], nullptr, 10) : 0;

    if (operations == 0 || runs <= 0 || node_mode > 3) {
        std::cerr << "usage: apex_latency_bench [operations>0] [runs>0] [seed]\n";
        return 1;
    }

    apex::testing::RandomOperations generator(seed);
    std::vector<Operation> ops;
    ops.reserve(operations);
    for (std::size_t i = 0; i < operations; ++i) {
        ops.push_back(generator.next());
    }

    std::cout << "ApexExchange latency benchmark\n"
              << "  CPU:        " << cpu_model() << '\n'
              << "  Compiler:   " << __VERSION__ << '\n'
              << "  Workload:   mixed random stream (see random_operations.hpp), seed " << seed << '\n'
              << "  Index capacity hint: " << capacity << '\n'
              << "  Trade buffer:        " << (reuse_buffer ? "reused by caller" : "fresh vector per order") << '\n'
              << "  Node allocation:     " << (node_mode == 3 ? "free-list pool, chunk pages pre-touched"
                                                  : node_mode == 2 ? "free-list pool (non-virtual)"
                                                  : node_mode == 1 ? "pooled (std::pmr pool)"
                                                                   : "standard (malloc)") << '\n'
              << "  Operations: " << operations << " per run, " << runs << " measured runs + 1 warm-up\n"
              << "  Clock overhead (median of 2 back-to-back reads): "
              << measure_clock_overhead_ns() << " ns  <- included in every sample below\n\n";

    auto run = [&] {
        switch (node_mode) {
            case 1:  return run_once<apex::PooledOrderBook>(ops, capacity, reuse_buffer);
            case 2:  return run_once<apex::FreeListOrderBook>(ops, capacity, reuse_buffer);
            case 3:  return run_once<apex::FreeListTouchedOrderBook>(ops, capacity, reuse_buffer);
            default: return run_once<apex::OrderBook>(ops, capacity, reuse_buffer);
        }
    };
    run();  // warm-up, discarded

    std::cout << std::left << std::setw(6) << "run" << std::right
              << std::setw(14) << "ops/sec" << std::setw(9) << "p50" << std::setw(9) << "p95"
              << std::setw(9) << "p99" << std::setw(10) << "p99.9" << std::setw(11) << "max"
              << "   (latencies in ns)\n";

    for (int r = 1; r <= runs; ++r) {
        const RunResult result = run();
        const auto ops_per_sec = static_cast<std::uint64_t>(static_cast<double>(operations) / result.total_seconds);
        std::cout << std::left << std::setw(6) << r << std::right
                  << std::setw(14) << ops_per_sec
                  << std::setw(9) << percentile(result.latencies_ns, 50)
                  << std::setw(9) << percentile(result.latencies_ns, 95)
                  << std::setw(9) << percentile(result.latencies_ns, 99)
                  << std::setw(10) << percentile(result.latencies_ns, 99.9)
                  << std::setw(11) << result.latencies_ns.back()
                  << "   trades=" << result.trades << "   minflt=" << result.minor_faults << '\n';
    }

    std::cout << "\nNote: ops/sec here includes per-operation timing overhead, so it is lower\n"
                 "than the Google Benchmark throughput figure. Report both, labelled.\n";
}
