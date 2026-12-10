#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdio>
#include <random>
#include <string>
#include <variant>

#include "apex/persistence/command_codec.hpp"

using namespace apex;
using namespace apex::persistence;

namespace {

struct Cmd {
    bool is_cancel;
    Order order;
    uint64_t cancel_id;
};

std::vector<Cmd> make_commands(uint64_t seed, int n) {
    std::mt19937_64 rng(seed);
    std::vector<Cmd> out;
    uint64_t next_id = 1;
    for (int i = 0; i < n; ++i) {
        const unsigned r = static_cast<unsigned>(rng() % 100);
        if (r < 25 && next_id > 1) {
            out.push_back({true, {}, 1 + rng() % (next_id - 1)});
            continue;
        }
        Order o{};
        o.id = next_id++;
        o.side = (rng() & 1) ? Side::Buy : Side::Sell;
        o.type = (r < 45) ? OrderType::Market : OrderType::Limit;
        o.price = (o.type == OrderType::Market) ? 0 : 1'000'000 + (static_cast<int64_t>(rng() % 21) - 10) * 100;
        o.quantity = static_cast<uint32_t>(1 + rng() % 100);
        if (r >= 97) o.quantity = 0;  // invalid on purpose: must be journaled and rejected identically
        out.push_back({false, o, 0});
    }
    return out;
}

void apply_direct(OrderBook& b, const Cmd& c, std::vector<Trade>& t) {
    if (c.is_cancel) b.cancel(c.cancel_id); else b.submit(c.order, t);
}

bool journal_cmd(JournalWriter& w, const Cmd& c) {
    if (c.is_cancel) { auto p = encode_cancel(c.cancel_id); return w.append(kTypeCancel, p.data(), p.size()) != 0; }
    auto p = encode_new_order(c.order);
    return w.append(kTypeNewOrder, p.data(), p.size()) != 0;
}

std::string tmp_path(const char* name) {
    return std::string("/tmp/apex_replay_") + name + "_" + std::to_string(::getpid()) + ".bin";
}

}  // namespace

TEST(ReplayRecovery, FullJournalReproducesBookAndTrades) {
    for (uint64_t seed : {1ull, 2ull, 42ull, 1234ull}) {
        auto path = tmp_path("full");
        std::remove(path.c_str());
        auto cmds = make_commands(seed, 5000);

        OrderBook original;
        std::vector<Trade> trades_a;
        {
            JournalWriter w;
            ASSERT_TRUE(w.open(path, SyncMode::Buffered));
            for (const auto& c : cmds) {
                ASSERT_TRUE(journal_cmd(w, c));  // journal BEFORE apply
                apply_direct(original, c, trades_a);
            }
        }

        auto r = read_journal(path);
        ASSERT_EQ(r.status, RecoveryStatus::Clean);
        ASSERT_EQ(r.records.size(), cmds.size());

        OrderBook recovered;
        std::vector<Trade> trades_b;
        for (const auto& rec : r.records) ASSERT_TRUE(apply_record(recovered, rec, trades_b));

        EXPECT_EQ(trades_a, trades_b) << "seed=" << seed;
        EXPECT_EQ(original.snapshot(), recovered.snapshot()) << "seed=" << seed;
        EXPECT_TRUE(recovered.check_invariants());
        EXPECT_GT(trades_a.size(), 0u);
        std::remove(path.c_str());
    }
}

TEST(ReplayRecovery, TornJournalRecoversExactPrefixState) {
    const auto cmds = make_commands(7, 400);
    auto path = tmp_path("torn");
    std::remove(path.c_str());

    std::vector<uint64_t> end_offset;  // file size after each command
    {
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered));
        for (const auto& c : cmds) {
            ASSERT_TRUE(journal_cmd(w, c));
            end_offset.push_back(read_journal(path).file_bytes);
        }
    }
    // Copy of the intact file bytes so each cut starts from the full journal.
    std::vector<char> full;
    {
        FILE* f = std::fopen(path.c_str(), "rb");
        ASSERT_NE(f, nullptr);
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) full.insert(full.end(), buf, buf + n);
        std::fclose(f);
    }

    for (size_t k = 1; k < cmds.size(); k += 17) {
        // Cut in the middle of record k+1 (k records stay intact).
        const uint64_t cut = end_offset[k - 1] + (end_offset[k] - end_offset[k - 1]) / 2;
        {
            FILE* f = std::fopen(path.c_str(), "wb");
            ASSERT_NE(f, nullptr);
            std::fwrite(full.data(), 1, cut, f);
            std::fclose(f);
        }
        auto r = read_journal(path);
        ASSERT_EQ(r.status, RecoveryStatus::TruncatedTail) << "k=" << k;
        ASSERT_EQ(r.records.size(), k) << "k=" << k;

        OrderBook recovered, expected;
        std::vector<Trade> tr, te;
        for (const auto& rec : r.records) ASSERT_TRUE(apply_record(recovered, rec, tr));
        for (size_t i = 0; i < k; ++i) apply_direct(expected, cmds[i], te);

        EXPECT_EQ(tr, te) << "k=" << k;
        EXPECT_EQ(recovered.snapshot(), expected.snapshot()) << "k=" << k;
    }
    std::remove(path.c_str());
}
