// Reliability rows 22 and 20 at SERVER level (see docs/reliability.md).
//
//  Row 22: when the journal queue is full the server replies Reject(reason 3); a rejected command is
//          neither journaled nor applied; every command gets exactly one reply.
//  Row 20: a REAL write failure (RLIMIT_FSIZE, not an injected failure) fails the pipeline; run() returns
//          with error() set; no client ever holds an ack for a command that is not in the journal.

#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <chrono>
#include <csignal>
#include <cstdio>
#include <filesystem>
#include <future>
#include <memory>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "apex/networking/server.hpp"
#include "apex/networking/wire.hpp"
#include "apex/persistence/command_codec.hpp"
#include "apex/persistence/journal.hpp"

namespace {
namespace pd = apex::persistence::detail;

std::vector<uint8_t> order_payload(uint64_t id, uint64_t price, uint32_t qty) {
    std::vector<uint8_t> p;
    pd::put(p, id, 8);
    pd::put(p, static_cast<uint8_t>(0), 1);  // side 0 (all buys, so nothing ever matches)
    pd::put(p, static_cast<uint8_t>(0), 1);  // limit
    pd::put(p, price, 8);
    pd::put(p, qty, 4);
    return p;
}

int connect_loopback(uint16_t port, int recv_timeout_ms) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) {
        ::close(fd);
        return -1;
    }
    timeval tv{recv_timeout_ms / 1000, (recv_timeout_ms % 1000) * 1000};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    return fd;
}

void send_all(int fd, const std::vector<uint8_t>& data) {
    size_t off = 0;
    while (off < data.size()) {
        const ssize_t w = ::send(fd, data.data() + off, data.size() - off, MSG_NOSIGNAL);
        if (w <= 0) break;
        off += static_cast<size_t>(w);
    }
}

struct Replies {
    std::vector<uint64_t> ack_ids;  // order ids, in arrival order
    uint64_t rejects = 0;
    uint64_t rejects_reason3 = 0;
    uint64_t rejects_for_new_order = 0;
    uint64_t other_frames = 0;
    bool decode_error = false;
};

// Reads replies until `expected_total` frames have arrived, the peer closes, or the receive timeout expires.
Replies read_replies(int fd, uint64_t expected_total) {
    Replies r;
    apex::net::FrameDecoder dec;
    uint8_t buf[4096];
    while (r.ack_ids.size() + r.rejects + r.other_frames < expected_total) {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n <= 0) break;
        dec.feed(buf, static_cast<size_t>(n));
        apex::net::Frame f;
        for (;;) {
            const auto st = dec.next(f);
            if (st == apex::net::DecodeStatus::NeedMore) break;
            if (st == apex::net::DecodeStatus::Error) {
                r.decode_error = true;
                return r;
            }
            if (f.type == apex::net::kMsgOrderAck) {
                r.ack_ids.push_back(pd::get(f.payload.data(), 8));
            } else if (f.type == apex::net::kMsgReject) {
                ++r.rejects;
                if (f.payload.size() == 2) {
                    if (f.payload[1] == 3) ++r.rejects_reason3;
                    if (f.payload[0] == apex::net::kMsgNewOrder) ++r.rejects_for_new_order;
                }
            } else {
                ++r.other_frames;
            }
        }
    }
    return r;
}

// Lowers the per-process maximum file size and ignores SIGXFSZ so that a write past the limit
// FAILS with EFBIG instead of killing the process. Restored on destruction.
class FileSizeLimit {
public:
    explicit FileSizeLimit(rlim_t bytes) {
        ::getrlimit(RLIMIT_FSIZE, &old_);
        old_handler_ = std::signal(SIGXFSZ, SIG_IGN);
        rlimit lim = old_;
        lim.rlim_cur = bytes;
        ok_ = ::setrlimit(RLIMIT_FSIZE, &lim) == 0;
    }
    ~FileSizeLimit() {
        ::setrlimit(RLIMIT_FSIZE, &old_);
        std::signal(SIGXFSZ, old_handler_);
    }
    FileSizeLimit(const FileSizeLimit&) = delete;
    FileSizeLimit& operator=(const FileSizeLimit&) = delete;
    bool ok() const { return ok_; }

private:
    rlimit old_{};
    void (*old_handler_)(int) = SIG_DFL;
    bool ok_ = false;
};
}  // namespace

// Row 22. The journal thread is deliberately NOT started, so nothing drains the 4096-slot queue: after it
// fills, every further command must be rejected with reason 3. Then the journal thread starts and the
// held replies are released.
TEST(ServerPipelineOverload, FullQueueRejectsAndRejectedCommandsAreNeitherJournaledNorApplied) {
    constexpr uint64_t kN = 6000;  // more than the queue capacity
    const std::string path = "/tmp/apex_ov_" + std::to_string(::getpid()) + ".journal";
    std::remove(path.c_str());
    apex::persistence::JournalWriter j;
    ASSERT_TRUE(j.open(path, apex::persistence::SyncMode::Buffered));
    apex::OrderBook book;
    auto pipe = std::make_unique<apex::net::JournalPipe>(j);
    apex::net::Server srv(book, nullptr);
    srv.set_pipeline(pipe.get());
    ASSERT_TRUE(srv.listen_on(0)) << srv.error();
    std::thread server_thread([&] { srv.run(); });

    const int fd = connect_loopback(srv.port(), 10000);
    ASSERT_GE(fd, 0);
    std::vector<uint8_t> out;
    for (uint64_t i = 0; i < kN; ++i)
        apex::net::append_frame(out, apex::net::kMsgNewOrder, order_payload(i + 1, 100 + i % 50, 1));
    send_all(fd, out);  // every byte is now in kernel buffers

    // TIMING ASSUMPTION: the server reads and processes all 6000 frames within this time while the journal
    // thread is stopped. If EXPECT_GT(rejects, 0) below ever fails, raise this first.
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    pipe->start();  // durable() can advance now and the held replies are released

    const Replies r = read_replies(fd, kN);
    ::close(fd);
    srv.stop();
    server_thread.join();
    pipe->stop();

    EXPECT_FALSE(r.decode_error);
    EXPECT_EQ(r.ack_ids.size() + r.rejects, kN) << "every command must get exactly one reply";
    EXPECT_GT(r.rejects, 0u) << "the queue never filled, so the reject path was not exercised";
    EXPECT_EQ(r.rejects_reason3, r.rejects) << "every reject must carry reason 3 (queue full)";
    EXPECT_EQ(r.rejects_for_new_order, r.rejects);
    EXPECT_EQ(r.other_frames, 0u);

    const uint64_t accepted = r.ack_ids.size();
    EXPECT_LE(accepted, 4096u);
    for (uint64_t i = 0; i < accepted; ++i) ASSERT_EQ(r.ack_ids[i], i + 1) << "acks are the first commands, in order";

    EXPECT_FALSE(pipe->failed());
    EXPECT_EQ(pipe->durable(), accepted);
    EXPECT_EQ(book.order_count(), accepted) << "a rejected command must not be applied to the book";

    pipe.reset();
    j.close();
    const auto rec = apex::persistence::read_journal(path);
    EXPECT_EQ(rec.status, apex::persistence::RecoveryStatus::Clean);
    ASSERT_EQ(rec.records.size(), accepted) << "a rejected command must not be journaled";
    for (uint64_t i = 0; i < accepted; ++i)
        ASSERT_EQ(rec.records[i].payload, order_payload(i + 1, 100 + i % 50, 1)) << i;
    std::remove(path.c_str());
}

// Row 20. The file-size limit lets only about 4,000 more bytes be written (far fewer than 500 records),
// so a real write() fails mid-run. Whatever the client holds an ack for must be in the journal.
TEST(ServerPipelineFailure, RealWriteFailureStopsTheServerAndEveryAckIsInTheJournal) {
    constexpr uint64_t kN = 500;
    const std::string path = "/tmp/apex_wf_" + std::to_string(::getpid()) + ".journal";
    std::remove(path.c_str());
    apex::persistence::JournalWriter j;
    ASSERT_TRUE(j.open(path, apex::persistence::SyncMode::Buffered));
    apex::OrderBook book;
    auto pipe = std::make_unique<apex::net::JournalPipe>(j);
    pipe->start();
    apex::net::Server srv(book, nullptr);
    srv.set_pipeline(pipe.get());
    ASSERT_TRUE(srv.listen_on(0)) << srv.error();

    std::error_code ec;
    const auto size_now = std::filesystem::file_size(path, ec);
    const rlim_t limit_bytes = (ec ? 0 : size_now) + 4000;

    Replies r;
    bool server_returned = false;
    bool setup_ok = true;
    {
        FileSizeLimit limit(limit_bytes);
        auto run = std::async(std::launch::async, [&] { srv.run(); });
        const int fd = connect_loopback(srv.port(), 1500);
        if (!limit.ok() || fd < 0) {
            setup_ok = false;
            srv.stop();
            run.wait();
            if (fd >= 0) ::close(fd);
        } else {
            std::vector<uint8_t> out;
            for (uint64_t i = 0; i < kN; ++i)
                apex::net::append_frame(out, apex::net::kMsgNewOrder, order_payload(i + 1, 100 + i % 50, 1));
            send_all(fd, out);
            r = read_replies(fd, kN);  // returns when replies stop (1.5 s receive timeout)
            server_returned = run.wait_for(std::chrono::seconds(5)) == std::future_status::ready;
            if (!server_returned) srv.stop();
            run.wait();
            ::close(fd);
        }
    }  // file-size limit and SIGXFSZ handler restored here
    ASSERT_TRUE(setup_ok) << "could not set the file-size limit or connect";
    pipe->stop();

    EXPECT_TRUE(server_returned) << "run() should return by itself when the journal fails";
    EXPECT_TRUE(pipe->failed()) << "a failing write must fail the pipeline (if not, write errors are ignored)";
    EXPECT_FALSE(srv.error().empty());
    EXPECT_FALSE(r.decode_error);
    EXPECT_LT(r.ack_ids.size(), kN) << "not every command can have been acknowledged";

    pipe.reset();
    j.close();
    const auto rec = apex::persistence::read_journal(path);
    EXPECT_TRUE(rec.status == apex::persistence::RecoveryStatus::Clean ||
                rec.status == apex::persistence::RecoveryStatus::TruncatedTail)
        << "journal status " << static_cast<int>(rec.status);
    EXPECT_GE(rec.records.size(), r.ack_ids.size()) << "every acknowledged command must be in the journal";
    for (size_t i = 0; i < r.ack_ids.size() && i < rec.records.size(); ++i) {
        ASSERT_EQ(r.ack_ids[i], i + 1);
        ASSERT_EQ(rec.records[i].payload, order_payload(i + 1, 100 + i % 50, 1)) << i;
    }
    std::remove(path.c_str());
}
