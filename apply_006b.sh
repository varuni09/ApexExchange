#!/usr/bin/env bash
# Experiment 006b: page-fault counter in the latency tool + FreeListTouchedOrderBook (chunk page pre-touch).
# Run from the repository root:  bash apply_006b.sh
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"
[ -f include/apex/memory/free_list_nodes.hpp ] || { echo "apply_006.sh has not been applied"; exit 1; }
grep -q FreeListTouched include/apex/orderbook/order_book.hpp && { echo "already applied"; exit 1; }
git diff --quiet -- include/apex/memory/free_list_nodes.hpp tests/unit/free_list_pool_test.cpp \
  || { echo "free_list_nodes.hpp or its test have uncommitted edits; commit or stash first"; exit 1; }

cat > include/apex/memory/free_list_nodes.hpp <<'HDR_EOF'
#pragma once

#include <cstddef>
#include <cstdint>
#include <new>
#include <scoped_allocator>

namespace apex {

// Experiment 006: a non-virtual node pool.
//
// Requests of up to kMaxBlockBytes are rounded up to a multiple of kGranule (16 bytes) and served
// from one intrusive free list per size class. When a free list is empty, a block is carved from
// the current chunk with a bump pointer; when the chunk is full, a new chunk of kChunkBytes is
// requested from operator new. Freed blocks go back on their free list. Memory is returned to
// the system only when the pool is destroyed (the same lifetime rule as std::pmr's pool).
// Larger requests (for example the hash table's bucket array) and over-aligned requests go
// straight to operator new / operator delete.
//
// Not thread-safe. Not copyable or movable (blocks point into its chunks).
template <bool PreTouch>
class BasicFreeListResource {
public:
    static constexpr std::size_t kGranule = 16;
    static constexpr std::size_t kMaxBlockBytes = 256;
    static constexpr std::size_t kChunkBytes = 256 * 1024;
    static constexpr std::size_t kPageBytes = 4096;

    BasicFreeListResource() = default;
    BasicFreeListResource(const BasicFreeListResource&) = delete;
    BasicFreeListResource& operator=(const BasicFreeListResource&) = delete;

    ~BasicFreeListResource() {
        while (chunks_ != nullptr) {
            ChunkHeader* next = chunks_->next;
            ::operator delete(static_cast<void*>(chunks_));
            chunks_ = next;
        }
    }

    void* allocate(std::size_t bytes, std::size_t alignment) {
        if (bytes > kMaxBlockBytes || alignment > kGranule) {
            return ::operator new(bytes, std::align_val_t{alignment < alignof(std::max_align_t)
                                                              ? alignof(std::max_align_t)
                                                              : alignment});
        }
        const std::size_t cls = size_class(bytes);
        if (FreeBlock* block = free_[cls]) {
            free_[cls] = block->next;
            return block;
        }
        return carve(cls * kGranule);
    }

    void deallocate(void* pointer, std::size_t bytes, std::size_t alignment) noexcept {
        if (bytes > kMaxBlockBytes || alignment > kGranule) {
            ::operator delete(pointer, std::align_val_t{alignment < alignof(std::max_align_t)
                                                            ? alignof(std::max_align_t)
                                                            : alignment});
            return;
        }
        const std::size_t cls = size_class(bytes);
        free_[cls] = ::new (pointer) FreeBlock{free_[cls]};
    }

private:
    struct FreeBlock {
        FreeBlock* next;
    };
    struct alignas(kGranule) ChunkHeader {
        ChunkHeader* next;
    };

    static constexpr std::size_t kClasses = kMaxBlockBytes / kGranule;  // classes 1..kClasses

    static constexpr std::size_t size_class(std::size_t bytes) {
        return bytes == 0 ? 1 : (bytes + kGranule - 1) / kGranule;
    }

    void* carve(std::size_t block_bytes) {
        if (static_cast<std::size_t>(end_ - cursor_) < block_bytes) {
            auto* raw = static_cast<std::byte*>(::operator new(kChunkBytes));
            chunks_ = ::new (static_cast<void*>(raw)) ChunkHeader{chunks_};
            if constexpr (PreTouch) {
                // Experiment 006b: write one byte per page now, so the page faults for this chunk
                // happen together in the operation that allocates the chunk, not one by one later.
                for (std::size_t offset = sizeof(ChunkHeader); offset < kChunkBytes; offset += kPageBytes) {
                    *static_cast<volatile std::byte*>(raw + offset) = std::byte{0};
                }
            }
            cursor_ = raw + sizeof(ChunkHeader);
            end_ = raw + kChunkBytes;
        }
        void* block = cursor_;
        cursor_ += block_bytes;
        return block;
    }

    FreeBlock* free_[kClasses + 1] = {};
    ChunkHeader* chunks_ = nullptr;
    std::byte* cursor_ = nullptr;
    std::byte* end_ = nullptr;
};

// Resource without page pre-touching (Experiment 006) and with it (Experiment 006b).
using FreeListResource = BasicFreeListResource<false>;

// Standard-conforming allocator handle that forwards to a FreeListResource. Non-virtual: the
// containers call it directly, so the compiler can inline the free-list push and pop.
template <class T, class Resource = FreeListResource>
class FreeListAllocator {
public:
    using value_type = T;

    explicit FreeListAllocator(Resource* resource) noexcept : resource_(resource) {}

    template <class U>
    FreeListAllocator(const FreeListAllocator<U, Resource>& other) noexcept : resource_(other.resource()) {}

    T* allocate(std::size_t n) {
        return static_cast<T*>(resource_->allocate(n * sizeof(T), alignof(T)));
    }

    void deallocate(T* pointer, std::size_t n) noexcept {
        resource_->deallocate(pointer, n * sizeof(T), alignof(T));
    }

    Resource* resource() const noexcept { return resource_; }

    template <class U>
    bool operator==(const FreeListAllocator<U, Resource>& other) const noexcept {
        return resource_ == other.resource();
    }

private:
    Resource* resource_;
};

// Allocation policy for BasicOrderBook (see order_book.hpp).
// std::scoped_allocator_adaptor makes the container-in-container case work: a price level
// (std::list) created inside a std::map node receives the map's allocator, so the list's nodes
// come from the same pool instead of from a default-constructed allocator.
template <bool PreTouch>
struct BasicFreeListNodes {
    using Resource = BasicFreeListResource<PreTouch>;
    template <class T>
    using Allocator = std::scoped_allocator_adaptor<FreeListAllocator<T, Resource>>;
    template <class T>
    static Allocator<T> allocator(Resource& resource) {
        return Allocator<T>(FreeListAllocator<T, Resource>(&resource));
    }
};

using FreeListNodes = BasicFreeListNodes<false>;         // Experiment 006
using FreeListTouchedNodes = BasicFreeListNodes<true>;   // Experiment 006b

}  // namespace apex
HDR_EOF

cat > tests/unit/free_list_pool_test.cpp <<'TST_EOF'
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
TST_EOF

python3 - <<'PY_EOF'
def edit(path, pairs):
    s = open(path).read()
    for old, new in pairs:
        assert s.count(old) == 1, (path, old[:70])
        s = s.replace(old, new)
    open(path, 'w').write(s)

edit('include/apex/orderbook/order_book.hpp', [
 ('using FreeListOrderBook = BasicOrderBook<FreeListNodes>;\n',
  'using FreeListOrderBook = BasicOrderBook<FreeListNodes>;\n'
  "// Same, but each pool chunk's pages are written when the chunk is allocated (Experiment 006b).\n"
  'using FreeListTouchedOrderBook = BasicOrderBook<FreeListTouchedNodes>;\n'),
])
edit('src/orderbook/order_book.cpp', [
 ('template class BasicOrderBook<FreeListNodes>;\n',
  'template class BasicOrderBook<FreeListNodes>;\ntemplate class BasicOrderBook<FreeListTouchedNodes>;\n'),
])
edit('benchmarks/matching/order_book_benchmark.cpp', [
 ('using apex::FreeListOrderBook;\n', 'using apex::FreeListOrderBook;\nusing apex::FreeListTouchedOrderBook;\n'),
 ('    ->Name("BM_Nodes_FreeList")->Args({100\'000, 100\'000})->Unit(benchmark::kMillisecond);\n',
  '    ->Name("BM_Nodes_FreeList")->Args({100\'000, 100\'000})->Unit(benchmark::kMillisecond);\n'
  'BENCHMARK_TEMPLATE(BM_NodeAllocation, FreeListTouchedOrderBook)\n'
  '    ->Name("BM_Nodes_FreeListTouched")->Args({100\'000, 100\'000})->Unit(benchmark::kMillisecond);\n'),
])
edit('apps/latency_bench/main.cpp', [
 ('2 = free-list pool)', '2 = free-list pool, 3 = free-list pool with page pre-touch)'),
 ('#include <vector>\n', '#include <vector>\n\n#include <sys/resource.h>\n'),
 ('using apex::testing::Operation;\n',
  'using apex::testing::Operation;\n\n'
  '// Minor page faults of this process so far (pages touched for the first time).\n'
  'std::uint64_t minor_faults_now() {\n'
  '    rusage usage{};\n'
  '    getrusage(RUSAGE_SELF, &usage);\n'
  '    return static_cast<std::uint64_t>(usage.ru_minflt);\n'
  '}\n'),
 ('    std::uint64_t trades = 0;\n};', '    std::uint64_t trades = 0;\n    std::uint64_t minor_faults = 0;  // page faults during the timed loop\n};'),
 ('    const auto run_start = Clock::now();\n',
  '    const std::uint64_t faults_before = minor_faults_now();\n    const auto run_start = Clock::now();\n'),
 ('    result.total_seconds = std::chrono::duration<double>(Clock::now() - run_start).count();\n',
  '    result.total_seconds = std::chrono::duration<double>(Clock::now() - run_start).count();\n'
  '    result.minor_faults = minor_faults_now() - faults_before;\n'),
 ('node_mode > 2) {', 'node_mode > 3) {'),
 ('<< (node_mode == 2 ? "free-list pool (non-virtual)"\n',
  '<< (node_mode == 3 ? "free-list pool, chunk pages pre-touched"\n'
  '                                                  : node_mode == 2 ? "free-list pool (non-virtual)"\n'),
 ('            default: return run_once<apex::OrderBook>(ops, capacity, reuse_buffer);\n',
  '            case 3:  return run_once<apex::FreeListTouchedOrderBook>(ops, capacity, reuse_buffer);\n'
  '            default: return run_once<apex::OrderBook>(ops, capacity, reuse_buffer);\n'),
 ('<< "   trades=" << result.trades << \'\\n\';',
  '<< "   trades=" << result.trades << "   minflt=" << result.minor_faults << \'\\n\';'),
])
print("patched")
PY_EOF
echo "Applied 006b. Next: build, test, benchmark."
