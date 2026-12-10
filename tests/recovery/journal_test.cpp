#include <gtest/gtest.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "apex/persistence/journal.hpp"

using namespace apex::persistence;

namespace {
std::string tmp_path(const char* name) {
    return std::string("/tmp/apex_journal_") + name + "_" + std::to_string(::getpid()) + ".bin";
}
void write_n(JournalWriter& w, int n) {
    for (int i = 0; i < n; ++i) {
        uint8_t p[8] = {static_cast<uint8_t>(i), 1, 2, 3, 4, 5, 6, 7};
        ASSERT_EQ(w.append(1, p, sizeof p), static_cast<uint64_t>(i + 1));
    }
}
}  // namespace

TEST(Journal, RoundTrip) {
    auto path = tmp_path("rt");
    std::remove(path.c_str());
    {
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Durable));
        write_n(w, 5);
    }
    auto r = read_journal(path);
    EXPECT_EQ(r.status, RecoveryStatus::Clean);
    ASSERT_EQ(r.records.size(), 5u);
    EXPECT_EQ(r.records[4].seq, 5u);
    EXPECT_EQ(r.records[2].payload[0], 2);
    std::remove(path.c_str());
}

TEST(Journal, TruncatedTailAtEveryCutPoint) {
    auto path = tmp_path("cut");
    std::remove(path.c_str());
    {
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered));
        write_n(w, 3);
    }
    const auto full = read_journal(path).file_bytes;
    const size_t rec_size = kRecordHeaderSize + 8 + kRecordTrailerSize;
    // Cut anywhere inside the last record: exactly 2 records must survive.
    for (size_t cut = full - rec_size + 1; cut < full; ++cut) {
        ASSERT_EQ(::truncate(path.c_str(), static_cast<off_t>(cut)), 0);
        auto r = read_journal(path);
        EXPECT_EQ(r.status, RecoveryStatus::TruncatedTail) << "cut=" << cut;
        EXPECT_EQ(r.records.size(), 2u) << "cut=" << cut;
        // restore by rewriting
        std::remove(path.c_str());
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered));
        write_n(w, 3);
    }
    std::remove(path.c_str());
}

TEST(Journal, ReopenTruncatesTornTailAndContinuesSequence) {
    auto path = tmp_path("reopen");
    std::remove(path.c_str());
    {
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered));
        write_n(w, 3);
    }
    auto full = read_journal(path).file_bytes;
    ASSERT_EQ(::truncate(path.c_str(), static_cast<off_t>(full - 5)), 0);
    JournalWriter w;
    ASSERT_TRUE(w.open(path, SyncMode::Buffered));
    EXPECT_EQ(w.open_status(), RecoveryStatus::TruncatedTail);
    EXPECT_EQ(w.next_seq(), 3u);
    uint8_t p[1] = {9};
    EXPECT_EQ(w.append(1, p, 1), 3u);
    w.close();
    auto r = read_journal(path);
    EXPECT_EQ(r.status, RecoveryStatus::Clean);
    EXPECT_EQ(r.records.size(), 3u);
    std::remove(path.c_str());
}

TEST(Journal, CorruptionInMiddleIsDetectedNotSkipped) {
    auto path = tmp_path("mid");
    std::remove(path.c_str());
    {
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered));
        write_n(w, 4);
    }
    {
        std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
        f.seekp(kFileHeaderSize + kRecordHeaderSize + 8 + kRecordTrailerSize + kRecordHeaderSize + 2);  // inside record 2 payload
        char c = 0x7F;
        f.write(&c, 1);
    }
    auto r = read_journal(path);
    EXPECT_EQ(r.status, RecoveryStatus::CorruptMiddle);
    EXPECT_EQ(r.records.size(), 1u);
    JournalWriter w;
    EXPECT_FALSE(w.open(path, SyncMode::Buffered));
    std::remove(path.c_str());
}

TEST(Journal, BadHeader) {
    auto path = tmp_path("hdr");
    { std::ofstream f(path, std::ios::binary); f << "not a journal at all"; }
    EXPECT_EQ(read_journal(path).status, RecoveryStatus::BadHeader);
    std::remove(path.c_str());
}

#include <signal.h>
#include <sys/wait.h>

TEST(Journal, SurvivesKill9DuringAppends) {
    for (int round = 0; round < 20; ++round) {
        auto path = tmp_path("kill");
        std::remove(path.c_str());
        pid_t pid = ::fork();
        ASSERT_GE(pid, 0);
        if (pid == 0) {
            JournalWriter w;
            if (!w.open(path, SyncMode::Buffered)) _exit(2);
            uint8_t p[32] = {};
            for (;;) w.append(1, p, sizeof p);
        }
        ::usleep(5000 + round * 3000);
        ::kill(pid, SIGKILL);
        int st = 0;
        ::waitpid(pid, &st, 0);

        auto r = read_journal(path);
        EXPECT_TRUE(r.status == RecoveryStatus::Clean || r.status == RecoveryStatus::TruncatedTail)
            << "round=" << round << " status=" << static_cast<int>(r.status);
        EXPECT_GT(r.records.size(), 0u) << "round=" << round;

        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered)) << w.error();
        EXPECT_EQ(w.next_seq(), r.records.size() + 1);
        w.close();
        EXPECT_EQ(read_journal(path).status, RecoveryStatus::Clean);
        std::remove(path.c_str());
    }
}
// Append this to the END of tests/recovery/journal_test.cpp (inside the same namespace / using-declarations
// as the existing tests there). It uses only names that appear in your existing
// CorruptionInMiddleIsDetectedNotSkipped test. It prints a table and asserts nothing.
//
// Run:  ./build/apex_tests --gtest_also_run_disabled_tests --gtest_filter='Journal.DISABLED_Diagnose*'

TEST(Journal, DISABLED_DiagnoseSingleByteFlipsInMiddleRecord) {
    static const char* const kNames[] = {"Clean",       "TruncatedTail", "CorruptMiddle",
                                         "SequenceGap", "BadHeader",     "IoError"};
    // write_n(w, 4) writes 4 records with 8-byte payloads (see the offset arithmetic in the test above).
    const std::uint64_t record_size = kRecordHeaderSize + 8 + kRecordTrailerSize;
    const std::uint64_t record2_start = kFileHeaderSize + record_size;

    for (std::uint64_t off = 0; off < record_size; ++off) {
        auto path = tmp_path("diag");
        std::remove(path.c_str());
        {
            JournalWriter w;
            ASSERT_TRUE(w.open(path, SyncMode::Buffered));
            write_n(w, 4);
        }
        {
            std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
            char c = 0;
            f.seekg(static_cast<std::streamoff>(record2_start + off));
            f.read(&c, 1);
            c = static_cast<char>(c ^ 0xFF);
            f.seekp(static_cast<std::streamoff>(record2_start + off));
            f.write(&c, 1);
        }
        const auto r = read_journal(path);
        std::printf("byte %2llu of record 2: %-14s records=%zu\n",
                    static_cast<unsigned long long>(off), kNames[static_cast<int>(r.status)],
                    r.records.size());
        std::remove(path.c_str());
    }
}