#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

#include "apex/persistence/journal.hpp"

using namespace apex::persistence;

namespace {
std::vector<uint8_t> slurp(const std::string& p) {
    std::ifstream in(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
void spit(const std::string& p, const std::vector<uint8_t>& b) {
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}
}  // namespace

TEST(JournalFuzz, DamageYieldsOnlyAnExactPrefixAndReopenIsSafe) {
    const std::string path = "/tmp/apex_jfuzz_" + std::to_string(::getpid()) + ".bin";
    std::remove(path.c_str());
    {
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered));
        std::mt19937_64 g(1);
        for (int i = 0; i < 60; ++i) {
            std::vector<uint8_t> p(g() % 40);
            for (auto& b : p) b = static_cast<uint8_t>(g());
            ASSERT_NE(w.append(static_cast<uint16_t>(1 + i % 2), p.data(), p.size()), 0u);
        }
    }
    const RecoveryResult base = read_journal(path);
    ASSERT_EQ(base.status, RecoveryStatus::Clean);
    ASSERT_EQ(base.records.size(), 60u);
    const std::vector<uint8_t> original = slurp(path);

    unsigned prefix_shorter = 0, refused = 0;
    for (uint64_t seed = 0; seed < 4000; ++seed) {
        SCOPED_TRACE("seed " + std::to_string(seed));
        std::mt19937_64 rng(seed * 7919 + 13);
        std::vector<uint8_t> b = original;
        switch (rng() % 4) {
            case 0: b[rng() % b.size()] ^= static_cast<uint8_t>(1 + rng() % 255); break;
            case 1: b.resize(rng() % (b.size() + 1)); break;
            case 2: {
                const size_t at = rng() % b.size(), n = 1 + rng() % 16;
                for (size_t k = at; k < at + n && k < b.size(); ++k) b[k] = static_cast<uint8_t>(rng());
                break;
            }
            default: {
                const size_t n = 1 + rng() % 64;
                for (size_t k = 0; k < n; ++k) b.push_back(static_cast<uint8_t>(rng()));
            }
        }
        spit(path, b);

        // Property 1: whatever comes back is an exact prefix of what was written.
        const RecoveryResult r = read_journal(path);
        ASSERT_LE(r.records.size(), base.records.size());
        for (size_t i = 0; i < r.records.size(); ++i) {
            ASSERT_EQ(r.records[i].seq, base.records[i].seq);
            ASSERT_EQ(r.records[i].type, base.records[i].type);
            ASSERT_EQ(r.records[i].payload, base.records[i].payload);
        }
        if (r.records.size() < base.records.size()) ++prefix_shorter;

        // Property 2: reopen trims a torn tail, and refuses (without touching the file) anything else.
        const std::vector<uint8_t> before = slurp(path);
        JournalWriter w;
        const bool ok = w.open(path, SyncMode::Buffered);
        if (r.status == RecoveryStatus::Clean || r.status == RecoveryStatus::TruncatedTail) {
            ASSERT_TRUE(ok);
            w.close();
            const RecoveryResult r2 = read_journal(path);
            ASSERT_EQ(r2.status, RecoveryStatus::Clean);
            ASSERT_EQ(r2.records.size(), r.records.size());
        } else {
            ++refused;
            ASSERT_FALSE(ok);
            ASSERT_EQ(slurp(path), before);
        }
    }
    std::printf("damaged-but-shorter: %u, refused: %u of 4000\n", prefix_shorter, refused);
    std::remove(path.c_str());
}
