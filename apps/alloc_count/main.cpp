// Heap-allocation counter for OrderBook (Experiment 004).
//
// Usage: apex_alloc_count [operations=1000000] [seed=42] [index_capacity=100000]
//
// This program replaces the global operator new/delete with counting versions.
// Every allocation made through operator new while counting is ON is recorded:
// number of calls, bytes requested, and an exact histogram of requested sizes.
//
// Counting is switched ON only around the processing loop, so operation
// generation, book construction (including the id-index reserve) and result
// printing are not counted.
//
// The same operation stream is processed twice:
//   Pass A: book.submit(order)           -> a fresh std::vector<Trade> per submit
//   Pass B: book.submit(order, buffer)   -> one reused trade buffer
// and once more with index_capacity = 0 (Pass B style) to see rehashing.
//
// Everything is single-threaded, so the counters are plain integers.
//
// Counted: all global operator new/delete forms, including the over-aligned ones (the
// pooled book's chunks reach the heap through std::pmr::new_delete_resource, which uses
// them). Not counted: direct malloc calls.

#include "apex/orderbook/order_book.hpp"
#include "differential/random_operations.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <list>
#include <map>
#include <memory_resource>
#include <new>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// ---------------------------------------------------------------- counter ---
// Fixed-size storage only: the counter must never allocate itself.

constexpr std::size_t kSlots = 4096;       // open-addressing table of (size -> count)
constexpr std::size_t kLargeKept = 512;    // sizes of the first large allocations
constexpr std::size_t kLargeThreshold = 512;

struct Slot {
    std::size_t size = 0;  // 0 = empty (operator new never records size 0: see below)
    std::uint64_t count = 0;
};

struct Stats {
    std::uint64_t allocs = 0;
    std::uint64_t deallocs = 0;
    std::uint64_t bytes = 0;
    std::size_t distinct_sizes = 0;
    Slot hist[kSlots];
    std::uint64_t large_total = 0;  // allocations >= kLargeThreshold bytes
    std::size_t large_sizes[kLargeKept];
};

Stats g_stats;
bool g_counting = false;

void record_alloc(std::size_t size) {
    ++g_stats.allocs;
    g_stats.bytes += size;

    // operator new(0) still returns a unique pointer; we record it as size 1 slot key
    // by using size + 1 as the key, so key 0 can mean "empty".
    const std::size_t key = size + 1;
    std::size_t i = (key * 0x9E3779B97F4A7C15ULL) >> 52;  // 12 bits -> 4096 slots
    for (;;) {
        Slot& slot = g_stats.hist[i];
        if (slot.size == key) {
            ++slot.count;
            break;
        }
        if (slot.size == 0) {
            slot.size = key;
            slot.count = 1;
            ++g_stats.distinct_sizes;
            break;
        }
        i = (i + 1) & (kSlots - 1);
    }

    if (size >= kLargeThreshold) {
        if (g_stats.large_total < kLargeKept) {
            g_stats.large_sizes[g_stats.large_total] = size;
        }
        ++g_stats.large_total;
    }
}

std::uint64_t hist_count(const Stats& s, std::size_t size) {
    const std::size_t key = size + 1;
    std::size_t i = (key * 0x9E3779B97F4A7C15ULL) >> 52;
    for (std::size_t probes = 0; probes < kSlots; ++probes) {
        const Slot& slot = s.hist[i];
        if (slot.size == key) return slot.count;
        if (slot.size == 0) return 0;
        i = (i + 1) & (kSlots - 1);
    }
    return 0;
}

void* counted_new(std::size_t size) {
    void* p = std::malloc(size != 0 ? size : 1);
    if (p == nullptr) {
        throw std::bad_alloc();
    }
    if (g_counting) {
        record_alloc(size);
    }
    return p;
}

void* counted_aligned_new(std::size_t size, std::size_t alignment) {
    // aligned_alloc requires the size to be a multiple of the alignment.
    const std::size_t rounded = ((size != 0 ? size : 1) + alignment - 1) / alignment * alignment;
    void* p = std::aligned_alloc(alignment, rounded);
    if (p == nullptr) {
        throw std::bad_alloc();
    }
    if (g_counting) {
        record_alloc(size);  // record what was REQUESTED, like the non-aligned path
    }
    return p;
}

void counted_delete(void* p) noexcept {
    if (p != nullptr && g_counting) {
        ++g_stats.deallocs;
    }
    std::free(p);
}

}  // namespace

// Replaceable global allocation functions (non-aligned forms).
void* operator new(std::size_t size) { return counted_new(size); }
void* operator new[](std::size_t size) { return counted_new(size); }
void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try { return counted_new(size); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    try { return counted_new(size); } catch (...) { return nullptr; }
}
void operator delete(void* p) noexcept { counted_delete(p); }
void operator delete[](void* p) noexcept { counted_delete(p); }
void operator delete(void* p, std::size_t) noexcept { counted_delete(p); }
void operator delete[](void* p, std::size_t) noexcept { counted_delete(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { counted_delete(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { counted_delete(p); }

// Over-aligned forms. std::pmr::new_delete_resource (the pool's upstream) uses these, so
// without them a pooled book's chunk allocations would be invisible to the counter.
void* operator new(std::size_t size, std::align_val_t al) {
    return counted_aligned_new(size, static_cast<std::size_t>(al));
}
void* operator new[](std::size_t size, std::align_val_t al) {
    return counted_aligned_new(size, static_cast<std::size_t>(al));
}
void* operator new(std::size_t size, std::align_val_t al, const std::nothrow_t&) noexcept {
    try { return counted_aligned_new(size, static_cast<std::size_t>(al)); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t size, std::align_val_t al, const std::nothrow_t&) noexcept {
    try { return counted_aligned_new(size, static_cast<std::size_t>(al)); } catch (...) { return nullptr; }
}
void operator delete(void* p, std::align_val_t) noexcept { counted_delete(p); }
void operator delete[](void* p, std::align_val_t) noexcept { counted_delete(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { counted_delete(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { counted_delete(p); }
void operator delete(void* p, std::align_val_t, const std::nothrow_t&) noexcept { counted_delete(p); }
void operator delete[](void* p, std::align_val_t, const std::nothrow_t&) noexcept { counted_delete(p); }

namespace {

using apex::testing::Operation;

// Stops the optimizer from proving an allocation unused and deleting the
// new/delete pair (allowed since C++14) in the self-check and calibration code.
template <typename T>
void escape(T* p) {
    asm volatile("" : : "g"(p) : "memory");
}

void start_counting() {
    g_stats = Stats{};
    g_counting = true;
}

Stats stop_counting() {
    g_counting = false;
    return g_stats;  // copy (about 100 KB): fine, counting is off
}

// ------------------------------------------------------------- self-check ---

bool self_check() {
    bool ok = true;
    auto expect = [&](bool condition, const char* what) {
        if (!condition) {
            std::fprintf(stderr, "SELF-CHECK FAILED: %s\n", what);
            ok = false;
        }
    };

    start_counting();
    char* raw = new char[100];
    escape(raw);
    delete[] raw;
    Stats s = stop_counting();
    expect(s.allocs == 1 && s.deallocs == 1 && s.bytes == 100, "new char[100]/delete[]");
    expect(hist_count(s, 100) == 1, "histogram records size 100");

    start_counting();
    auto* vec = new std::vector<int>();
    escape(vec);
    vec->reserve(10);
    escape(vec->data());
    delete vec;  // frees the 40-byte buffer, then the vector object itself (24 bytes)
    s = stop_counting();
    expect(s.allocs == 2 && s.deallocs == 2, "vector object + reserve(10): 2 allocs, 2 frees");
    expect(hist_count(s, 40) == 1 && hist_count(s, sizeof(std::vector<int>)) == 1,
           "vector reserve(10) requested 40 bytes");

    start_counting();
    std::list<int>* list = new std::list<int>();
    escape(list);
    list->push_back(1);
    list->push_back(2);
    list->push_back(3);
    delete list;
    s = stop_counting();
    expect(s.allocs == 4 && s.deallocs == 4, "list object + 3 nodes: 4 allocs, 4 frees");

    struct alignas(64) Aligned64 { char bytes[64]; };
    start_counting();
    auto* over = new Aligned64;
    escape(over);
    delete over;
    s = stop_counting();
    expect(s.allocs == 1 && s.deallocs == 1 && hist_count(s, 64) == 1,
           "over-aligned new/delete is counted");

    start_counting();
    void* via_pmr = std::pmr::new_delete_resource()->allocate(1000, 64);
    escape(via_pmr);
    std::pmr::new_delete_resource()->deallocate(via_pmr, 1000, 64);
    s = stop_counting();
    expect(s.allocs == 1 && s.deallocs == 1, "pmr new_delete_resource allocation is counted");

    // Nothing is counted while counting is off.
    g_counting = false;
    g_stats = Stats{};
    char* quiet = new char[64];
    escape(quiet);
    delete[] quiet;
    expect(g_stats.allocs == 0 && g_stats.deallocs == 0, "no counting while off");

    return ok;
}

// ------------------------------------------------------------ calibration ---

struct Calibration {
    std::vector<std::size_t> first_order_sizes;   // new price level: map node + list node + hash node
    std::vector<std::size_t> second_order_sizes;  // same price: list node + hash node
    std::size_t map_node = 0;
    std::size_t list_node = 0;
    std::size_t hash_node = 0;
    bool ok = false;
};

std::vector<std::size_t> sizes_of(const Stats& s) {
    // Reads the histogram back as a sorted list (one entry per allocation).
    std::vector<std::size_t> out;
    for (const Slot& slot : s.hist) {
        for (std::uint64_t k = 0; slot.size != 0 && k < slot.count; ++k) out.push_back(slot.size - 1);
    }
    std::sort(out.begin(), out.end());
    return out;
}

Calibration calibrate() {
    Calibration c;
    apex::OrderBook book(1000);  // index already has buckets, so they are not counted below
    std::vector<apex::Trade> buffer;
    buffer.reserve(8);           // never grows in this test

    const apex::Order first{1, apex::Side::Buy, apex::OrderType::Limit, 1'000'000, 10};
    const apex::Order second{2, apex::Side::Buy, apex::OrderType::Limit, 1'000'000, 10};

    start_counting();
    static_cast<void>(book.submit(first, buffer));
    Stats a = stop_counting();

    start_counting();
    static_cast<void>(book.submit(second, buffer));
    Stats b = stop_counting();

    c.first_order_sizes = sizes_of(a);
    c.second_order_sizes = sizes_of(b);

    if (c.first_order_sizes.size() != 3 || c.second_order_sizes.size() != 2) {
        return c;  // layout is not what we expect; ok stays false
    }

    // The map node is the one allocation the first order has and the second does not.
    std::vector<std::size_t> extra = c.first_order_sizes;
    for (std::size_t sz : c.second_order_sizes) {
        const auto it = std::find(extra.begin(), extra.end(), sz);
        if (it == extra.end()) return c;
        extra.erase(it);
    }
    if (extra.size() != 1) return c;
    c.map_node = extra.front();

    // Of the two remaining sizes, the list node is 16 + sizeof(Order) (prev/next pointers + payload).
    const std::size_t expected_list = 2 * sizeof(void*) + sizeof(apex::Order);
    std::vector<std::size_t> rest = c.second_order_sizes;
    const auto list_it = std::find(rest.begin(), rest.end(), expected_list);
    if (list_it == rest.end()) return c;
    c.list_node = *list_it;
    rest.erase(list_it);
    c.hash_node = rest.front();
    c.ok = true;
    return c;
}

// --------------------------------------------------------------- the passes --

struct PassResult {
    Stats stats;
    std::uint64_t submits = 0;
    std::uint64_t cancels = 0;
    std::uint64_t accepted = 0;
    std::uint64_t rested = 0;           // R: accepted orders with resting quantity > 0
    std::uint64_t trades = 0;
    std::uint64_t submits_with_trades = 0;
    std::uint64_t predicted_vector_allocs = 0;   // from trades-per-submit, see predicted_allocs()
    std::uint64_t predicted_vector_bytes = 0;
    std::uint64_t predicted_vector_by_cap_exp[40] = {};  // [j] = allocations of capacity 2^j
    std::size_t final_buffer_capacity = 0;       // Pass B only
    std::size_t max_resting_orders = 0;
    std::size_t final_resting_orders = 0;
    bool invariants_ok = false;
};

// A std::vector<Trade> filled by k push_backs allocates capacities 1, 2, 4, ... until
// capacity >= k (libstdc++ doubles). That is ceil(log2 k) + 1 allocations for k >= 1.
void add_predicted_vector_allocs(PassResult& r, std::size_t k) {
    if (k == 0) return;
    std::size_t cap = 1;
    std::size_t j = 0;
    ++r.predicted_vector_allocs;
    ++r.predicted_vector_by_cap_exp[j];
    r.predicted_vector_bytes += cap * sizeof(apex::Trade);
    while (cap < k) {
        cap *= 2;
        ++j;
        ++r.predicted_vector_allocs;
        ++r.predicted_vector_by_cap_exp[j];
        r.predicted_vector_bytes += cap * sizeof(apex::Trade);
    }
}

template <class Book>
PassResult run_pass(const std::vector<Operation>& ops, std::size_t capacity, bool reuse_buffer) {
    Book book(capacity);          // constructed (and reserved) with counting OFF
    std::vector<apex::Trade> buffer;         // Pass B's reused buffer, empty at start
    PassResult r;

    start_counting();
    for (const Operation& op : ops) {
        if (op.kind == Operation::Kind::Submit) {
            ++r.submits;
            std::size_t k = 0;
            apex::SubmitStatus status;
            std::uint32_t resting;
            if (reuse_buffer) {
                buffer.clear();
                const apex::SubmitSummary s = book.submit(op.order, buffer);
                status = s.status;
                resting = s.resting;
                k = buffer.size();
            } else {
                const apex::SubmitResult s = book.submit(op.order);
                status = s.status;
                resting = s.resting;
                k = s.trades.size();
            }
            if (status == apex::SubmitStatus::Accepted) {
                ++r.accepted;
                if (resting > 0) ++r.rested;
            }
            r.trades += k;
            if (k > 0) ++r.submits_with_trades;
            add_predicted_vector_allocs(r, k);
        } else {
            ++r.cancels;
            static_cast<void>(book.cancel(op.cancel_id));
        }
        r.max_resting_orders = std::max(r.max_resting_orders, book.order_count());
    }
    r.stats = stop_counting();

    r.final_buffer_capacity = buffer.capacity();
    r.final_resting_orders = book.order_count();
    r.invariants_ok = book.check_invariants();
    return r;
}

// Allocations made by a reused buffer that grows by doubling from empty to `capacity`.
struct Growth {
    std::uint64_t allocs = 0;
    std::uint64_t bytes = 0;
    std::vector<std::size_t> sizes;
};

Growth buffer_growth(std::size_t final_capacity) {
    Growth g;
    for (std::size_t cap = 1; cap <= final_capacity; cap *= 2) {
        ++g.allocs;
        g.bytes += cap * sizeof(apex::Trade);
        g.sizes.push_back(cap * sizeof(apex::Trade));
        if (cap == final_capacity) break;
    }
    return g;
}

// ------------------------------------------------------------------ ledger --
// Accounts for every allocation of a pass: 2R node allocations, M map nodes,
// V "vector" allocations (Pass A: the per-order trade vectors, predicted from trades per
// submit; Pass B: the reused buffer's growth), and X = whatever is left (should be 0).
// M is solved from the histogram at the map node's size; everything else is predicted
// independently, so a wrong model shows up as a non-empty residual by size.

struct Ledger {
    std::uint64_t R = 0;
    std::uint64_t M = 0;
    std::uint64_t V = 0;
    std::int64_t X = 0;
    std::vector<std::pair<std::size_t, std::int64_t>> residual_by_size;  // measured - expected
};

Ledger build_ledger(const PassResult& p, const Calibration& cal, bool fresh_vector_per_submit) {
    Ledger l;
    l.R = p.rested;

    std::map<std::size_t, std::int64_t> expected;
    expected[cal.list_node] += static_cast<std::int64_t>(l.R);
    expected[cal.hash_node] += static_cast<std::int64_t>(l.R);
    if (fresh_vector_per_submit) {
        l.V = p.predicted_vector_allocs;
        for (std::size_t j = 0; j < 40; ++j) {
            if (p.predicted_vector_by_cap_exp[j] != 0) {
                expected[(std::size_t{1} << j) * sizeof(apex::Trade)] +=
                    static_cast<std::int64_t>(p.predicted_vector_by_cap_exp[j]);
            }
        }
    } else {
        const Growth g = buffer_growth(p.final_buffer_capacity);
        l.V = g.allocs;
        for (std::size_t sz : g.sizes) expected[sz] += 1;
    }

    // M = measured[map_size] - (everything else expected at that size).
    const auto measured_at_map = static_cast<std::int64_t>(hist_count(p.stats, cal.map_node));
    l.M = static_cast<std::uint64_t>(measured_at_map - expected[cal.map_node]);
    expected[cal.map_node] += static_cast<std::int64_t>(l.M);

    std::map<std::size_t, std::int64_t> measured;
    for (const Slot& slot : p.stats.hist) {
        if (slot.size != 0) measured[slot.size - 1] = static_cast<std::int64_t>(slot.count);
    }
    std::map<std::size_t, std::int64_t> all = measured;
    for (const auto& [sz, n] : expected) all.try_emplace(sz, 0);
    for (const auto& [sz, m] : all) {
        const std::int64_t diff = m - expected[sz];
        if (diff != 0) l.residual_by_size.emplace_back(sz, diff);
    }
    l.X = static_cast<std::int64_t>(p.stats.allocs) -
          static_cast<std::int64_t>(2 * l.R + l.M + l.V);
    return l;
}

// ------------------------------------------------------------------ output --

std::string cpu_model() {
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::string line;
    while (std::getline(cpuinfo, line)) {
        if (line.rfind("model name", 0) == 0) return line.substr(line.find(':') + 2);
    }
    return "unknown";
}

double per_op(std::uint64_t value, std::size_t ops) {
    return static_cast<double>(value) / static_cast<double>(ops);
}

void print_sizes(const char* label, const std::vector<std::size_t>& sizes) {
    std::cout << "  " << label << ":";
    for (std::size_t s : sizes) std::cout << ' ' << s;
    std::cout << " B\n";
}

void print_histogram(const char* label, const Stats& s) {
    std::vector<std::pair<std::size_t, std::uint64_t>> rows;
    for (const Slot& slot : s.hist) {
        if (slot.size != 0) rows.emplace_back(slot.size - 1, slot.count);
    }
    std::sort(rows.begin(), rows.end());
    std::cout << label << " (size in bytes: count)\n";
    for (const auto& [size, count] : rows) {
        std::cout << "    " << std::setw(8) << size << " : " << count << '\n';
    }
}

}  // namespace

int main(int argc, char** argv) {
    const std::size_t operations = argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 1'000'000;
    const std::uint64_t seed = argc > 2 ? std::strtoull(argv[2], nullptr, 10) : 42;
    const std::size_t capacity = argc > 3 ? std::strtoull(argv[3], nullptr, 10) : 100'000;
    if (operations == 0) {
        std::cerr << "usage: apex_alloc_count [operations>0] [seed] [index_capacity]\n";
        return 1;
    }

    if (!self_check()) {
        std::cerr << "counter self-check failed; refusing to report numbers\n";
        return 2;
    }

    const Calibration cal = calibrate();
    if (!cal.ok) {
        std::cerr << "calibration failed: first order made " << cal.first_order_sizes.size()
                  << " allocations, second made " << cal.second_order_sizes.size()
                  << " (expected 3 and 2)\n";
        return 3;
    }

    apex::testing::RandomOperations generator(seed);
    std::vector<Operation> ops;
    ops.reserve(operations);
    for (std::size_t i = 0; i < operations; ++i) ops.push_back(generator.next());

    const PassResult a = run_pass<apex::OrderBook>(ops, capacity, /*reuse_buffer=*/false);
    const PassResult b = run_pass<apex::OrderBook>(ops, capacity, /*reuse_buffer=*/true);
    const PassResult c = run_pass<apex::OrderBook>(ops, 0, /*reuse_buffer=*/true);
    // Experiment 005: pooled node allocation, same stream, reused buffer, same hint as Pass B.
    const PassResult d = run_pass<apex::PooledOrderBook>(ops, capacity, /*reuse_buffer=*/true);  // no capacity hint

    std::cout << "ApexExchange allocation counter\n"
              << "  CPU:        " << cpu_model() << '\n'
              << "  Compiler:   " << __VERSION__ << '\n'
              << "  Workload:   mixed random stream, seed " << seed << ", " << operations << " operations\n"
              << "  Index capacity hint: " << capacity << " (Pass A and B), 0 (Pass C)\n"
              << "  sizeof(Order) = " << sizeof(apex::Order) << ", sizeof(Trade) = " << sizeof(apex::Trade) << "\n\n";

    std::cout << "Self-check: passed.\n"
              << "Calibration (sizes requested by operator new):\n";
    print_sizes("first order at a new price", cal.first_order_sizes);
    print_sizes("second order at same price", cal.second_order_sizes);
    std::cout << "  => list node " << cal.list_node << " B (16 + sizeof(Order) = "
              << 2 * sizeof(void*) + sizeof(apex::Order) << "), hash node " << cal.hash_node
              << " B, map node " << cal.map_node << " B\n\n";

    std::cout << "Workload facts (identical streams):\n"
              << "  submits " << a.submits << ", cancels " << a.cancels << ", accepted " << a.accepted
              << ", trades " << a.trades << " (" << a.submits_with_trades << " submits traded)\n"
              << "  R (orders that rested) A=" << a.rested << " B=" << b.rested
              << (a.rested == b.rested && a.trades == b.trades ? "  [passes agree]" : "  [PASSES DISAGREE]") << '\n'
              << "  peak resting orders " << b.max_resting_orders << ", final " << b.final_resting_orders
              << ", invariants " << (a.invariants_ok && b.invariants_ok && c.invariants_ok ? "ok" : "FAILED") << "\n\n";

    const Ledger la = build_ledger(a, cal, /*fresh_vector_per_submit=*/true);
    const Ledger lb = build_ledger(b, cal, /*fresh_vector_per_submit=*/false);
    const Ledger lc = build_ledger(c, cal, /*fresh_vector_per_submit=*/false);
    const Growth gb = buffer_growth(b.final_buffer_capacity);

    // Trade-vector allocations: Pass A minus Pass B, plus the allocations Pass B's own buffer made.
    const std::int64_t diff_allocs =
        static_cast<std::int64_t>(a.stats.allocs) - static_cast<std::int64_t>(b.stats.allocs);
    const std::int64_t vec_allocs = diff_allocs + static_cast<std::int64_t>(lb.V);

    const std::size_t n = operations;
    std::cout << std::fixed << std::setprecision(4);
    std::cout << "Per operation, over " << n << " operations (raw counts in parentheses)\n";
    std::cout << std::left << std::setw(40) << "  quantity" << std::right << std::setw(26) << "Pass A (fresh vector)"
              << std::setw(26) << "Pass B (reused buffer)" << '\n';
    auto row = [&](const char* name, std::uint64_t va, std::uint64_t vb) {
        std::cout << std::left << std::setw(40) << name << std::right
                  << std::setw(10) << per_op(va, n) << " (" << std::setw(9) << va << ")"
                  << std::setw(10) << per_op(vb, n) << " (" << std::setw(9) << vb << ")" << '\n';
    };
    row("  allocations", a.stats.allocs, b.stats.allocs);
    row("  deallocations", a.stats.deallocs, b.stats.deallocs);
    row("  bytes requested", a.stats.bytes, b.stats.bytes);
    row("  orders that rested (R)", a.rested, b.rested);
    row("  list nodes = hash nodes (= R each)", a.rested, b.rested);
    row("  map nodes (new price levels)", la.M, lb.M);
    row("  vector allocations (A: per order, B: buffer)", la.V, lb.V);
    std::cout << std::left << std::setw(40) << "  unexplained (total-2R-M-vector)" << std::right
              << std::setw(22) << la.X << std::setw(26) << lb.X << '\n';
    std::cout << "  (Map nodes are solved from the 64 B histogram bucket in each pass separately;\n"
              << "   the two passes must agree because the book evolves identically.)\n\n";

    std::cout << "Trade-vector allocations (Pass A), checked three ways:\n"
              << "  1. Differencing: A - B = " << diff_allocs << "; plus Pass B's own buffer growth "
              << lb.V << " => " << vec_allocs << '\n'
              << "  2. Prediction from trades per submit (ceil(log2 k) + 1 each): "
              << a.predicted_vector_allocs << '\n'
              << "  3. Pass A's size histogram vs structure + predicted vector sizes: residual "
              << (la.residual_by_size.empty() ? "(none)" : "NON-EMPTY") << " (this is the check that "
              << "is independent of Pass B's totals)\n"
              << "  => per operation " << per_op(static_cast<std::uint64_t>(vec_allocs), n)
              << ", share of Pass A's allocations "
              << 100.0 * static_cast<double>(vec_allocs) / static_cast<double>(a.stats.allocs) << " %\n"
              << "  (A - B without the growth correction: " << diff_allocs << " = "
              << per_op(static_cast<std::uint64_t>(diff_allocs), n) << " per op, "
              << 100.0 * static_cast<double>(diff_allocs) / static_cast<double>(a.stats.allocs) << " %)\n\n";

    std::cout << "Pass A ledger: total " << a.stats.allocs << " = 2R " << 2 * la.R << " + map " << la.M
              << " + trade vectors " << la.V << " + unexplained " << la.X << '\n';
    std::cout << "Pass B ledger: total " << b.stats.allocs << " = 2R " << 2 * lb.R << " + map " << lb.M
              << " + buffer growth " << lb.V << " + unexplained " << lb.X << '\n';
    std::cout << "  Buffer growth sizes:";
    for (std::size_t sz : gb.sizes) std::cout << ' ' << sz;
    std::cout << " B (final capacity " << b.final_buffer_capacity << " trades)\n";
    std::cout << "  Residual by size, Pass A (measured - model), should be empty:";
    if (la.residual_by_size.empty()) std::cout << " (none)";
    for (const auto& [sz, d] : la.residual_by_size) std::cout << "  " << sz << "B:" << std::showpos << d << std::noshowpos;
    std::cout << "\n  Residual by size, Pass B, should be empty:";
    if (lb.residual_by_size.empty()) std::cout << " (none)";
    for (const auto& [sz, d] : lb.residual_by_size) std::cout << "  " << sz << "B:" << std::showpos << d << std::noshowpos;
    std::cout << "\n";
    std::cout << "  Live allocations left in the book at the end (allocs - deallocs): A "
              << a.stats.allocs - a.stats.deallocs << ", B " << b.stats.allocs - b.stats.deallocs << '\n'
              << "  (each resting order holds 2 nodes, each live price level 1 map node, B also the final buffer)\n\n";

    std::cout << "Pass C (index_capacity 0, reused buffer): total " << c.stats.allocs
              << ", R " << c.rested << ", map " << lc.M << ", buffer growth " << lc.V
              << ", unexplained " << lc.X << " (= bucket arrays made by rehashing)\n"
              << "  Allocations >= " << kLargeThreshold << " B: Pass C " << c.stats.large_total
              << ", Pass B " << b.stats.large_total << " (Pass B's one is the buffer's 512 B growth step)\n"
              << "  Bucket arrays by size (residual of Pass C, one allocation each):";
    if (lc.residual_by_size.empty()) std::cout << " (none)";
    for (const auto& [sz, d] : lc.residual_by_size) std::cout << "  " << sz << "B:" << std::showpos << d << std::noshowpos;
    std::cout << "\n  Sizes of large allocations in Pass C, in order:";
    const std::size_t shown = std::min<std::uint64_t>(c.stats.large_total, kLargeKept);
    for (std::size_t i = 0; i < shown; ++i) std::cout << ' ' << c.stats.large_sizes[i];
    std::cout << "\n\n";

    std::cout << "Pass D (PooledOrderBook, reused buffer, hint " << capacity << "):\n"
              << "  allocations through operator new: " << d.stats.allocs << " ("
              << per_op(d.stats.allocs, n) << " per op; Pass B had " << b.stats.allocs << ")\n"
              << "  deallocations: " << d.stats.deallocs << ", bytes requested: " << d.stats.bytes
              << " (Pass B " << b.stats.bytes << ")\n"
              << "  same stream: R " << d.rested << ", trades " << d.trades
              << (d.rested == b.rested && d.trades == b.trades ? "  [agrees with Pass B]" : "  [DISAGREES]")
              << ", invariants " << (d.invariants_ok ? "ok" : "FAILED") << '\n';
    print_histogram("  Histogram, Pass D", d.stats);
    std::cout << '\n';

    print_histogram("Histogram, Pass A", a.stats);
    print_histogram("Histogram, Pass B", b.stats);

    // Hard consistency checks: fail loudly rather than print a table that does not add up.
    bool consistent = true;
    auto require = [&](bool cond, const char* what) {
        if (!cond) { std::cerr << "CONSISTENCY CHECK FAILED: " << what << '\n'; consistent = false; }
    };
    require(a.rested == b.rested && a.trades == b.trades, "passes processed different streams");
    require(a.invariants_ok && b.invariants_ok && c.invariants_ok, "book invariants");
    require(static_cast<std::uint64_t>(vec_allocs) == a.predicted_vector_allocs,
            "trade-vector allocations: differencing disagrees with the per-submit prediction");
    require(la.residual_by_size.empty(), "Pass A has allocations the model cannot place");
    require(lb.residual_by_size.empty(), "Pass B has allocations the model cannot place");
    require(la.M == lb.M, "map-node counts differ between Pass A and Pass B");
    require(d.invariants_ok && d.rested == b.rested && d.trades == b.trades,
            "pooled book processed the stream differently from the standard book");
    require(la.X == 0 && lb.X == 0, "unexplained allocations in Pass A or B");
    require(a.stats.deallocs + 0 <= a.stats.allocs, "more frees than allocations");
    return consistent ? 0 : 4;
}
