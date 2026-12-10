#pragma once
// Bounded single-producer / single-consumer lock-free ring buffer.
// Exactly one thread may call try_push, exactly one (other) thread may call try_pop.
// N must be a power of two. head/tail are free-running counters (wrap-safe unsigned arithmetic).
// Memory ordering: the producer publishes a slot with a release store of tail_; the consumer
// acquires tail_ before reading the slot. The consumer frees a slot with a release store of head_;
// the producer acquires head_ before overwriting it. Each side caches the other's index to avoid
// touching the other core's cache line on every operation.

#include <atomic>
#include <cstddef>
#include <utility>

namespace apex::concurrency {

inline constexpr size_t kCacheLine = 64;

template <typename T, size_t N>
class SpscQueue {
    static_assert(N >= 2 && (N & (N - 1)) == 0, "capacity must be a power of two");

public:
    SpscQueue() = default;
    SpscQueue(const SpscQueue&) = delete;
    SpscQueue& operator=(const SpscQueue&) = delete;

    static constexpr size_t capacity() { return N; }

    // Producer thread only. Returns false (and leaves `v` untouched) if the queue is full.
    bool try_push(T& v) {
        const size_t t = tail_.load(std::memory_order_relaxed);
        if (t - head_cache_ == N) {
            head_cache_ = head_.load(std::memory_order_acquire);
            if (t - head_cache_ == N) return false;
        }
        buf_[t & (N - 1)] = std::move(v);
        tail_.store(t + 1, std::memory_order_release);
        return true;
    }
    bool try_push(T&& v) { return try_push(v); }

    // Consumer thread only. Returns false if the queue is empty.
    bool try_pop(T& out) {
        const size_t h = head_.load(std::memory_order_relaxed);
        if (h == tail_cache_) {
            tail_cache_ = tail_.load(std::memory_order_acquire);
            if (h == tail_cache_) return false;
        }
        out = std::move(buf_[h & (N - 1)]);
        head_.store(h + 1, std::memory_order_release);
        return true;
    }

    // Approximate from any thread (may be stale by the time it returns).
    size_t size_approx() const {
        return tail_.load(std::memory_order_acquire) - head_.load(std::memory_order_acquire);
    }

private:
    alignas(kCacheLine) std::atomic<size_t> tail_{0};  // written by producer
    size_t head_cache_ = 0;                            // producer's cached copy of head_
    alignas(kCacheLine) std::atomic<size_t> head_{0};  // written by consumer
    size_t tail_cache_ = 0;                            // consumer's cached copy of tail_
    alignas(kCacheLine) T buf_[N]{};
};

}  // namespace apex::concurrency
