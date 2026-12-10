#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <random>
#include <string>

#include "apex/persistence/recovery.hpp"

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
        if (r < 25 && next_id > 1) { out.push_back({true, {}, 1 + rng() % (next_id - 1)}); continue; }
        Order o{};
        o.id = next_id++;
        o.side = (rng() & 1) ? Side::Buy : Side::Sell;
        o.type = (r < 45) ? OrderType::Market : OrderType::Limit;
        o.price = (o.type == OrderType::Market) ? 0 : 1'000'000 + (static_cast<int64_t>(rng() % 21) - 10) * 100;
        o.quantity = static_cast<uint32_t>(1 + rng() % 100);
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
    return std::string("/tmp/apex_snap_") + name + "_" + std::to_string(::getpid());
}

struct Scenario {
    std::string jpath, spath;
    std::vector<Cmd> cmds;
    std::vector<Trade> trades_all;
    size_t trades_at_snapshot = 0;
    std::vector<Order> final_snapshot;
};

// Runs all commands, journaling each, and writes a snapshot after `snap_at` commands.
void run(Scenario& s, const char* name, uint64_t seed, int n, int snap_at) {
    s.jpath = tmp_path(name) + ".journal";
    s.spath = tmp_path(name) + ".snap";
    std::remove(s.jpath.c_str());
    std::remove(s.spath.c_str());
    s.cmds = make_commands(seed, n);
    OrderBook book;
    JournalWriter w;
    ASSERT_TRUE(w.open(s.jpath, SyncMode::Buffered));
    for (int i = 0; i < n; ++i) {
        ASSERT_TRUE(journal_cmd(w, s.cmds[i]));
        apply_direct(book, s.cmds[i], s.trades_all);
        if (i + 1 == snap_at) {
            s.trades_at_snapshot = s.trades_all.size();
            Snapshot snap;
            snap.last_seq = w.next_seq() - 1;
            snap.orders = book.snapshot();
            ASSERT_TRUE(write_snapshot(s.spath, snap));
        }
    }
    s.final_snapshot = book.snapshot();
}

void cleanup(const Scenario& s) {
    std::remove(s.jpath.c_str());
    std::remove(s.spath.c_str());
}

}  // namespace

TEST(SnapshotRecovery, SnapshotPlusTailEqualsOriginal) {
    for (uint64_t seed : {1ull, 2ull, 42ull}) {
        Scenario s;
        run(s, "tail", seed, 4000, 2500);
        OrderBook rec;
        std::vector<Trade> tr;
        RecoverInfo info;
        ASSERT_TRUE(recover_book(rec, s.spath, s.jpath, tr, info));
        EXPECT_TRUE(info.used_snapshot);
        EXPECT_EQ(info.snapshot_seq, 2500u);
        EXPECT_EQ(info.replayed, 1500u);
        EXPECT_EQ(rec.snapshot(), s.final_snapshot) << "seed=" << seed;
        EXPECT_TRUE(rec.check_invariants());
        std::vector<Trade> expected_tail(s.trades_all.begin() + static_cast<long>(s.trades_at_snapshot),
                                         s.trades_all.end());
        EXPECT_EQ(tr, expected_tail) << "seed=" << seed;
        cleanup(s);
    }
}

TEST(SnapshotRecovery, MissingSnapshotFallsBackToFullReplay) {
    Scenario s;
    run(s, "missing", 5, 2000, 1000);
    std::remove(s.spath.c_str());
    OrderBook rec;
    std::vector<Trade> tr;
    RecoverInfo info;
    ASSERT_TRUE(recover_book(rec, s.spath, s.jpath, tr, info));
    EXPECT_FALSE(info.used_snapshot);
    EXPECT_FALSE(info.snapshot_corrupt);
    EXPECT_EQ(rec.snapshot(), s.final_snapshot);
    EXPECT_EQ(tr, s.trades_all);
    cleanup(s);
}

TEST(SnapshotRecovery, CorruptSnapshotIsDetectedAndFullReplayUsed) {
    Scenario s;
    run(s, "corrupt", 6, 2000, 1000);
    {
        std::fstream f(s.spath, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(kSnapHeaderSize + 5);
        char c = 0x55;
        f.write(&c, 1);
    }
    Snapshot dummy;
    EXPECT_EQ(read_snapshot(s.spath, dummy), SnapshotStatus::Corrupt);
    OrderBook rec;
    std::vector<Trade> tr;
    RecoverInfo info;
    ASSERT_TRUE(recover_book(rec, s.spath, s.jpath, tr, info));
    EXPECT_TRUE(info.snapshot_corrupt);
    EXPECT_FALSE(info.used_snapshot);
    EXPECT_EQ(rec.snapshot(), s.final_snapshot);
    EXPECT_EQ(tr, s.trades_all);
    cleanup(s);
}

TEST(SnapshotRecovery, TruncatedSnapshotIsCorrupt) {
    Scenario s;
    run(s, "trunc", 8, 1000, 500);
    Snapshot full;
    ASSERT_EQ(read_snapshot(s.spath, full), SnapshotStatus::Ok);
    const auto size = kSnapHeaderSize + full.orders.size() * kSnapOrderSize + 4;
    for (size_t cut : {size_t{0}, size_t{10}, kSnapHeaderSize, size - 1}) {
        ASSERT_EQ(::truncate(s.spath.c_str(), static_cast<off_t>(cut)), 0);
        Snapshot x;
        EXPECT_NE(read_snapshot(s.spath, x), SnapshotStatus::Ok) << "cut=" << cut;
    }
    cleanup(s);
}

TEST(SnapshotRecovery, SnapshotAheadOfJournalIsRejected) {
    Scenario s;
    run(s, "ahead", 9, 1000, 800);
    // Drop most of the journal while keeping the later snapshot.
    JournalWriter probe;
    auto r = read_journal(s.jpath);
    ASSERT_EQ(r.status, RecoveryStatus::Clean);
    const size_t rec_size = kRecordHeaderSize + kRecordTrailerSize;  // lower bound only; cut hard
    ASSERT_EQ(::truncate(s.jpath.c_str(), static_cast<off_t>(kFileHeaderSize + 10 * rec_size)), 0);
    OrderBook rec;
    std::vector<Trade> tr;
    RecoverInfo info;
    EXPECT_FALSE(recover_book(rec, s.spath, s.jpath, tr, info));
    cleanup(s);
}

TEST(SnapshotRecovery, TornJournalTailWithSnapshot) {
    Scenario s;
    run(s, "torn", 11, 1500, 700);
    auto full = read_journal(s.jpath);
    ASSERT_EQ(full.status, RecoveryStatus::Clean);
    ASSERT_EQ(::truncate(s.jpath.c_str(), static_cast<off_t>(full.file_bytes - 3)), 0);
    OrderBook rec;
    std::vector<Trade> tr;
    RecoverInfo info;
    ASSERT_TRUE(recover_book(rec, s.spath, s.jpath, tr, info));
    EXPECT_EQ(info.journal_status, RecoveryStatus::TruncatedTail);
    EXPECT_EQ(info.snapshot_seq + info.replayed, 1499u);

    OrderBook expected;
    std::vector<Trade> te;
    for (int i = 0; i < 1499; ++i) apply_direct(expected, s.cmds[static_cast<size_t>(i)], te);
    EXPECT_EQ(rec.snapshot(), expected.snapshot());
    cleanup(s);
}
