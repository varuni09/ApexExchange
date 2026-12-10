// Queue benchmark: SPSC lock-free ring vs bounded mutex+condvar queue, same capacity, same workload.
// usage: apex_queue_bench <spsc|mutex> <throughput|pingpong> <count> <cpu_a> <cpu_b>
//   cpu_a/cpu_b: CPU ids to pin the two threads to, or -1 for no pinning.
// output (CSV, one line):
//   throughput: items_per_s
//   pingpong:   one-way latency (round trip / 2) p50_ns,p99_ns,p999_ns,max_ns
#include <sched.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

#include "apex/concurrency/spsc_queue.hpp"

namespace {

constexpr size_t kCap = 1024;
constexpr uint64_t kStop = ~uint64_t{0};

inline void cpu_relax() {
#if defined(__x86_64__)
    __builtin_ia32_pause();
#endif
}

void pin(int cpu) {
    if (cpu < 0) return;
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(cpu, &set);
    if (sched_setaffinity(0, sizeof set, &set) != 0) std::fprintf(stderr, "warning: pin to cpu %d failed\n", cpu);
}

// Both queues expose blocking push/pop.
class SpscBlocking {
public:
    void push(uint64_t v) {
        while (!q_.try_push(v)) cpu_relax();
    }
    uint64_t pop() {
        uint64_t v;
        while (!q_.try_pop(v)) cpu_relax();
        return v;
    }

private:
    apex::concurrency::SpscQueue<uint64_t, kCap> q_;
};

class MutexQueue {
public:
    void push(uint64_t v) {
        std::unique_lock<std::mutex> lk(m_);
        not_full_.wait(lk, [&] { return count_ < kCap; });
        buf_[(head_ + count_) % kCap] = v;
        ++count_;
        lk.unlock();
        not_empty_.notify_one();
    }
    uint64_t pop() {
        std::unique_lock<std::mutex> lk(m_);
        not_empty_.wait(lk, [&] { return count_ > 0; });
        const uint64_t v = buf_[head_];
        head_ = (head_ + 1) % kCap;
        --count_;
        lk.unlock();
        not_full_.notify_one();
        return v;
    }

private:
    std::mutex m_;
    std::condition_variable not_full_, not_empty_;
    uint64_t buf_[kCap]{};
    size_t head_ = 0, count_ = 0;
};

using Clock = std::chrono::steady_clock;

template <typename Q>
int throughput(uint64_t n, int cpu_a, int cpu_b) {
    Q q;
    std::atomic<int> ready{0};
    uint64_t sum = 0;
    std::thread consumer([&] {
        pin(cpu_b);
        ready.fetch_add(1);
        while (ready.load() < 2) cpu_relax();
        for (uint64_t i = 0; i < n; ++i) sum += q.pop();
    });
    pin(cpu_a);
    ready.fetch_add(1);
    while (ready.load() < 2) cpu_relax();
    const auto t0 = Clock::now();
    for (uint64_t i = 0; i < n; ++i) q.push(i);
    consumer.join();
    const auto t1 = Clock::now();
    if (sum != n * (n - 1) / 2) {
        std::fprintf(stderr, "CHECKSUM MISMATCH\n");
        return 1;
    }
    const double secs = std::chrono::duration<double>(t1 - t0).count();
    std::printf("%.0f\n", static_cast<double>(n) / secs);
    return 0;
}

template <typename Q>
int pingpong(uint64_t n, int cpu_a, int cpu_b) {
    Q ab, ba;
    std::atomic<int> ready{0};
    std::thread echo([&] {
        pin(cpu_b);
        ready.fetch_add(1);
        while (ready.load() < 2) cpu_relax();
        for (;;) {
            const uint64_t v = ab.pop();
            ba.push(v);
            if (v == kStop) return;
        }
    });
    pin(cpu_a);
    ready.fetch_add(1);
    while (ready.load() < 2) cpu_relax();
    std::vector<uint64_t> lat;
    lat.reserve(n);
    for (uint64_t i = 0; i < n; ++i) {
        const auto t0 = Clock::now();
        ab.push(i);
        const uint64_t back = ba.pop();
        const auto t1 = Clock::now();
        if (back != i) {
            std::fprintf(stderr, "ECHO MISMATCH\n");
            ab.push(kStop);
            echo.join();
            return 1;
        }
        lat.push_back(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()) / 2);
    }
    ab.push(kStop);
    ba.pop();
    echo.join();
    std::sort(lat.begin(), lat.end());
    auto pct = [&](double p) { return lat[std::min(lat.size() - 1, static_cast<size_t>(p * static_cast<double>(lat.size())))]; };
    std::printf("%llu,%llu,%llu,%llu\n", static_cast<unsigned long long>(pct(0.50)),
                static_cast<unsigned long long>(pct(0.99)), static_cast<unsigned long long>(pct(0.999)),
                static_cast<unsigned long long>(lat.back()));
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 6) {
        std::fprintf(stderr, "usage: %s <spsc|mutex> <throughput|pingpong> <count> <cpu_a> <cpu_b>\n", argv[0]);
        return 2;
    }
    const std::string_view which = argv[1], test = argv[2];
    const uint64_t n = std::strtoull(argv[3], nullptr, 10);
    const int a = std::atoi(argv[4]), b = std::atoi(argv[5]);
    if (n == 0) return 2;
    if (which == "spsc" && test == "throughput") return throughput<SpscBlocking>(n, a, b);
    if (which == "mutex" && test == "throughput") return throughput<MutexQueue>(n, a, b);
    if (which == "spsc" && test == "pingpong") return pingpong<SpscBlocking>(n, a, b);
    if (which == "mutex" && test == "pingpong") return pingpong<MutexQueue>(n, a, b);
    std::fprintf(stderr, "bad arguments\n");
    return 2;
}
