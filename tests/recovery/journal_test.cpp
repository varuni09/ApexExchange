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
// ---------------------------------------------------------------------------------------------
// Corruption of record headers (format version 2: a CRC over the 16 header bytes)
// ---------------------------------------------------------------------------------------------
namespace {
void flip_bits(const std::string& path, std::uint64_t offset, unsigned char mask) {
    std::fstream f(path, std::ios::in | std::ios::out | std::ios::binary);
    char c = 0;
    f.seekg(static_cast<std::streamoff>(offset));
    f.read(&c, 1);
    c = static_cast<char>(static_cast<unsigned char>(c) ^ mask);
    f.seekp(static_cast<std::streamoff>(offset));
    f.write(&c, 1);
}
std::string slurp(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
void append_bytes(const std::string& path, const std::string& bytes) {
    std::ofstream f(path, std::ios::binary | std::ios::app);
    f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
}
}  // namespace

// Every single-bit flip in every byte of a middle record (length, sequence, type, reserved, header
// checksum, payload, trailer) must be reported as CorruptMiddle, only the records before it may be
// returned, and JournalWriter::open must refuse the file WITHOUT modifying it.
// (Before format version 2, flips in the 4 length bytes were reported as TruncatedTail, and open()
// then truncated the file there, deleting every later record.)
TEST(Journal, EverySingleBitFlipInAMiddleRecordIsCorruptMiddle) {
    const std::uint64_t record_size = kRecordHeaderSize + 8 + kRecordTrailerSize;
    const std::uint64_t record2_start = kFileHeaderSize + record_size;
    for (std::uint64_t off = 0; off < record_size; ++off) {
        for (int bit = 0; bit < 8; ++bit) {
            auto path = tmp_path("flip");
            std::remove(path.c_str());
            {
                JournalWriter w;
                ASSERT_TRUE(w.open(path, SyncMode::Buffered));
                write_n(w, 4);
            }
            flip_bits(path, record2_start + off, static_cast<unsigned char>(1u << bit));
            const std::string before = slurp(path);

            const auto r = read_journal(path);
            EXPECT_EQ(r.status, RecoveryStatus::CorruptMiddle) << "byte=" << off << " bit=" << bit;
            EXPECT_EQ(r.records.size(), 1u) << "byte=" << off << " bit=" << bit;

            JournalWriter w;
            EXPECT_FALSE(w.open(path, SyncMode::Buffered)) << "byte=" << off << " bit=" << bit;
            w.close();
            EXPECT_TRUE(slurp(path) == before)
                << "open() modified a damaged journal: byte=" << off << " bit=" << bit;
            std::remove(path.c_str());
        }
    }
}

// Same, with a whole-byte flip (0xFF) in the 4 length bytes: the case the first diagnostic found.
TEST(Journal, CorruptedLengthFieldIsNotMistakenForATornTail) {
    const std::uint64_t record2_start = kFileHeaderSize + kRecordHeaderSize + 8 + kRecordTrailerSize;
    for (std::uint64_t off = 0; off < 4; ++off) {
        auto path = tmp_path("len");
        std::remove(path.c_str());
        {
            JournalWriter w;
            ASSERT_TRUE(w.open(path, SyncMode::Buffered));
            write_n(w, 4);
        }
        flip_bits(path, record2_start + off, 0xFF);
        EXPECT_EQ(read_journal(path).status, RecoveryStatus::CorruptMiddle) << "length byte " << off;
        std::remove(path.c_str());
    }
}

// A tail of zero bytes (the file was extended but the data never reached the disk) is a torn write.
TEST(Journal, ZeroFilledTailIsATornTail) {
    auto path = tmp_path("zero");
    std::remove(path.c_str());
    {
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered));
        write_n(w, 3);
    }
    const auto valid = read_journal(path).file_bytes;
    append_bytes(path, std::string(64, '\0'));
    auto r = read_journal(path);
    EXPECT_EQ(r.status, RecoveryStatus::TruncatedTail);
    EXPECT_EQ(r.records.size(), 3u);
    EXPECT_EQ(r.valid_bytes, valid);

    JournalWriter w;
    ASSERT_TRUE(w.open(path, SyncMode::Buffered));
    EXPECT_EQ(w.next_seq(), 4u);
    w.close();
    EXPECT_EQ(read_journal(path).status, RecoveryStatus::Clean);
    EXPECT_EQ(read_journal(path).file_bytes, valid);
    std::remove(path.c_str());
}

// Non-zero garbage after the last valid record is NOT assumed to be a torn write: the journal fails
// closed (open refuses, file untouched) and a human has to decide. Documented in docs/reliability.md.
TEST(Journal, NonZeroGarbageAfterTheLastRecordFailsClosed) {
    auto path = tmp_path("garbage");
    std::remove(path.c_str());
    {
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered));
        write_n(w, 3);
    }
    append_bytes(path, std::string(40, '\xAB'));
    const std::string before = slurp(path);
    auto r = read_journal(path);
    EXPECT_EQ(r.status, RecoveryStatus::CorruptMiddle);
    EXPECT_EQ(r.records.size(), 3u);
    JournalWriter w;
    EXPECT_FALSE(w.open(path, SyncMode::Buffered));
    w.close();
    EXPECT_TRUE(slurp(path) == before);
    std::remove(path.c_str());
}

// Known limitation, pinned so it cannot change silently: damage inside the LAST record's payload looks
// exactly like a torn write, so it is reported as TruncatedTail and open() drops that record.
TEST(Journal, CorruptionInTheLastRecordIsIndistinguishableFromATornTail) {
    auto path = tmp_path("last");
    std::remove(path.c_str());
    {
        JournalWriter w;
        ASSERT_TRUE(w.open(path, SyncMode::Buffered));
        write_n(w, 4);
    }
    const std::uint64_t record_size = kRecordHeaderSize + 8 + kRecordTrailerSize;
    const std::uint64_t record4_start = kFileHeaderSize + 3 * record_size;
    flip_bits(path, record4_start + kRecordHeaderSize + 2, 0x40);  // inside record 4's payload
    auto r = read_journal(path);
    EXPECT_EQ(r.status, RecoveryStatus::TruncatedTail);
    EXPECT_EQ(r.records.size(), 3u);
    std::remove(path.c_str());
}

// A file written by format version 1 (no header checksums) must be rejected, not misread.
TEST(Journal, FormatVersion1FileIsRejected) {
    auto path = tmp_path("v1");
    std::remove(path.c_str());
    {
        std::ofstream f(path, std::ios::binary);
        char hdr[kFileHeaderSize] = {};
        hdr[0] = 0x4E; hdr[1] = 0x4A; hdr[2] = 0x50; hdr[3] = 0x41;  // kMagic, little-endian
        hdr[4] = 1;                                                // version 1
        f.write(hdr, sizeof hdr);
        f << std::string(64, 'x');
    }
    EXPECT_EQ(read_journal(path).status, RecoveryStatus::BadHeader);
    JournalWriter w;
    EXPECT_FALSE(w.open(path, SyncMode::Buffered));
    std::remove(path.c_str());
}
