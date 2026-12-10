#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdio>
#include <memory>
#include <string>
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
    pd::put(p, static_cast<uint8_t>(0), 1);  // side 0
    pd::put(p, static_cast<uint8_t>(0), 1);  // type 0
    pd::put(p, price, 8);
    pd::put(p, qty, 4);
    return p;
}
}  // namespace

TEST(ServerPipeline, AcksOnlyAfterDurableAndJournalMatches) {
    constexpr uint64_t kN = 3000;
    const std::string path = "/tmp/apex_sp_" + std::to_string(::getpid()) + ".journal";
    std::remove(path.c_str());
    apex::persistence::JournalWriter j;
    ASSERT_TRUE(j.open(path, apex::persistence::SyncMode::Buffered));
    apex::OrderBook book;
    auto pipe = std::make_unique<apex::net::JournalPipe>(j);
    pipe->start();
    apex::net::Server srv(book, nullptr);
    srv.set_pipeline(pipe.get());
    ASSERT_TRUE(srv.listen_on(0)) << srv.error();
    std::thread server_thread([&] { srv.run(); });

    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    ASSERT_GE(fd, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(srv.port());
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    ASSERT_EQ(::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr), 0);
    timeval tv{10, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);

    std::vector<uint8_t> out;
    for (uint64_t i = 0; i < kN; ++i)
        apex::net::append_frame(out, apex::net::kMsgNewOrder, order_payload(i + 1, 100 + i % 50, 1));
    std::thread sender([&] {
        size_t off = 0;
        while (off < out.size()) {
            const ssize_t w = ::send(fd, out.data() + off, out.size() - off, MSG_NOSIGNAL);
            if (w <= 0) break;
            off += static_cast<size_t>(w);
        }
    });

    apex::net::FrameDecoder dec;
    uint64_t acks = 0;
    bool good = true;
    uint8_t buf[4096];
    while (good && acks < kN) {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n <= 0) { ADD_FAILURE() << "read ended after " << acks << " acks"; break; }
        dec.feed(buf, static_cast<size_t>(n));
        apex::net::Frame f;
        for (;;) {
            const auto st = dec.next(f);
            if (st == apex::net::DecodeStatus::NeedMore) break;
            if (st == apex::net::DecodeStatus::Error) { ADD_FAILURE() << "decode error"; good = false; break; }
            if (f.type != apex::net::kMsgOrderAck) { ADD_FAILURE() << "unexpected frame type " << int(f.type); good = false; break; }
            ++acks;
            EXPECT_EQ(pd::get(f.payload.data(), 8), acks);
            // An ack may only be visible once its command is durable.
            EXPECT_GE(pipe->durable(), acks) << "ack " << acks << " arrived before durable()";
            if (acks % 500 == 0) {
                EXPECT_GE(apex::persistence::read_journal(path).records.size(), acks);
            }
        }
    }
    ::shutdown(fd, SHUT_RDWR);
    sender.join();
    ::close(fd);
    srv.stop();
    server_thread.join();
    pipe->stop();
    EXPECT_FALSE(pipe->failed());
    EXPECT_EQ(acks, kN);
    EXPECT_EQ(pipe->durable(), kN);
    EXPECT_LT(pipe->syncs(), kN) << "expected group commit batching";
    pipe.reset();
    j.close();
    const auto r = apex::persistence::read_journal(path);
    EXPECT_EQ(r.status, apex::persistence::RecoveryStatus::Clean);
    ASSERT_EQ(r.records.size(), kN);
    for (uint64_t i = 0; i < kN; ++i) {
        ASSERT_EQ(r.records[i].type, apex::persistence::kTypeNewOrder) << i;
        ASSERT_EQ(r.records[i].payload, order_payload(i + 1, 100 + i % 50, 1)) << i;
    }
    std::remove(path.c_str());
}
