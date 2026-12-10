// Usage: apex_journal_bench <buffered|durable|batch100> <appends> <runs> <journal path>
// Measures per-append latency (nanoseconds). Each sample includes about 25 ns of clock overhead.
// Run 0 is a warm-up and is not reported. In batch100 mode the fdatasync time is excluded
// from per-append latency but included in the wall-clock throughput.
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "apex/persistence/journal.hpp"

using namespace apex::persistence;
using Clock = std::chrono::steady_clock;

namespace {
uint64_t pct(const std::vector<uint64_t>& s, double p) {
    size_t i = static_cast<size_t>(p * static_cast<double>(s.size() - 1));
    return s[i];
}
}  // namespace

int main(int argc, char** argv) {
    if (argc != 5) { std::fprintf(stderr, "usage: %s <buffered|durable|batch100> <appends> <runs> <path>\n", argv[0]); return 2; }
    const std::string mode = argv[1];
    const size_t n = std::strtoull(argv[2], nullptr, 10);
    const int runs = std::atoi(argv[3]);
    const std::string path = argv[4];
    if (mode != "buffered" && mode != "durable" && mode != "batch100") { std::fprintf(stderr, "bad mode\n"); return 2; }
    const SyncMode sm = (mode == "durable") ? SyncMode::Durable : SyncMode::Buffered;

    uint8_t payload[22] = {};
    std::printf("mode=%s appends=%zu\n", mode.c_str(), n);
    std::printf("run,ops_per_s,p50_ns,p95_ns,p99_ns,p999_ns,max_ns\n");
    for (int run = 0; run <= runs; ++run) {
        std::remove(path.c_str());
        JournalWriter w;
        if (!w.open(path, sm)) { std::fprintf(stderr, "open failed: %s\n", w.error().c_str()); return 1; }
        std::vector<uint64_t> lat;
        lat.reserve(n);
        const auto wall0 = Clock::now();
        for (size_t i = 0; i < n; ++i) {
            payload[0] = static_cast<uint8_t>(i);
            const auto t0 = Clock::now();
            if (w.append(1, payload, sizeof payload) == 0) { std::fprintf(stderr, "append failed\n"); return 1; }
            const auto t1 = Clock::now();
            lat.push_back(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()));
            if (mode == "batch100" && (i + 1) % 100 == 0) w.sync();
        }
        if (mode == "batch100") w.sync();
        const double wall = std::chrono::duration<double>(Clock::now() - wall0).count();
        w.close();
        std::sort(lat.begin(), lat.end());
        if (run == 0) continue;  // warm-up
        std::printf("%d,%.0f,%llu,%llu,%llu,%llu,%llu\n", run, static_cast<double>(n) / wall,
                    static_cast<unsigned long long>(pct(lat, 0.50)), static_cast<unsigned long long>(pct(lat, 0.95)),
                    static_cast<unsigned long long>(pct(lat, 0.99)), static_cast<unsigned long long>(pct(lat, 0.999)),
                    static_cast<unsigned long long>(lat.back()));
    }
    std::remove(path.c_str());
    return 0;
}
