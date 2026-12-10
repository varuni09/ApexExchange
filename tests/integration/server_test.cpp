#include <gtest/gtest.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdio>
#include <thread>

#include "apex/networking/server.hpp"
#include "apex/persistence/command_codec.hpp"

using namespace apex;
using namespace apex::net;
namespace pd = apex::persistence::detail;

namespace {

struct Harness {
    OrderBook book;
    persistence::JournalWriter journal;
    Server server;
    std::thread th;
    explicit Harness(bool use_journal = false) : server(book, use_journal ? &journal : nullptr) {}
    bool start() {
        if (!server.listen_on(0)) return false;
        th = std::thread([this] { server.run(); });
        return true;
    }
    void stop() {
        server.stop();
        if (th.joinable()) th.join();
    }
    ~Harness() { stop(); }
};

int connect_to(uint16_t port) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    timeval tv{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) { ::close(fd); return -1; }
    return fd;
}

bool send_all(int fd, const std::vector<uint8_t>& v) {
    size_t off = 0;
    while (off < v.size()) {
        ssize_t w = ::send(fd, v.data() + off, v.size() - off, MSG_NOSIGNAL);
        if (w <= 0) return false;
        off += static_cast<size_t>(w);
    }
    return true;
}

bool read_exact(int fd, uint8_t* p, size_t n) {
    while (n > 0) {
        ssize_t r = ::read(fd, p, n);
        if (r <= 0) return false;  // EOF, error or 2 s timeout
        p += r;
        n -= static_cast<size_t>(r);
    }
    return true;
}

bool read_frame(int fd, Frame& f) {
    uint8_t h[4];
    if (!read_exact(fd, h, 4)) return false;
    const uint32_t len = static_cast<uint32_t>(pd::get(h, 4));
    if (len < 1 || len > kMaxFrameBody) return false;
    std::vector<uint8_t> body(len);
    if (!read_exact(fd, body.data(), len)) return false;
    f.type = body[0];
    f.payload.assign(body.begin() + 1, body.end());
    return true;
}

std::vector<uint8_t> order_frame(const Order& o) {
    std::vector<uint8_t> f;
    append_frame(f, kMsgNewOrder, persistence::encode_new_order(o));
    return f;
}
std::vector<uint8_t> cancel_frame(uint64_t id) {
    std::vector<uint8_t> f;
    append_frame(f, kMsgCancel, persistence::encode_cancel(id));
    return f;
}

}  // namespace

TEST(Wire, DecoderHandlesSplitAndBatchedFrames) {
    std::vector<uint8_t> bytes;
    append_frame(bytes, 1, {1, 2, 3});
    append_frame(bytes, 2, {});
    FrameDecoder d;
    Frame f;
    d.feed(bytes.data(), 5);
    EXPECT_EQ(d.next(f), DecodeStatus::NeedMore);
    d.feed(bytes.data() + 5, bytes.size() - 5);
    ASSERT_EQ(d.next(f), DecodeStatus::GotFrame);
    EXPECT_EQ(f.type, 1);
    EXPECT_EQ(f.payload.size(), 3u);
    ASSERT_EQ(d.next(f), DecodeStatus::GotFrame);
    EXPECT_EQ(f.type, 2);
    EXPECT_TRUE(f.payload.empty());
    EXPECT_EQ(d.next(f), DecodeStatus::NeedMore);
}

TEST(Wire, DecoderRejectsBadLengths) {
    FrameDecoder d;
    Frame f;
    const uint8_t zero[4] = {0, 0, 0, 0};
    d.feed(zero, 4);
    EXPECT_EQ(d.next(f), DecodeStatus::Error);
    FrameDecoder d2;
    const uint8_t big[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    d2.feed(big, 4);
    EXPECT_EQ(d2.next(f), DecodeStatus::Error);
}

TEST(Server, RestingOrderThenCrossingOrderProducesAcksAndTrade) {
    Harness h;
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    Frame f;

    ASSERT_TRUE(send_all(fd, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 100})));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgOrderAck);
    ASSERT_EQ(f.payload.size(), 21u);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 1u);
    EXPECT_EQ(f.payload[8], static_cast<uint8_t>(SubmitStatus::Accepted));
    EXPECT_EQ(pd::get(f.payload.data() + 9, 4), 0u);    // filled
    EXPECT_EQ(pd::get(f.payload.data() + 13, 4), 100u);  // resting

    ASSERT_TRUE(send_all(fd, order_frame(Order{2, Side::Sell, OrderType::Limit, 1'000'000, 40})));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data() + 9, 4), 40u);   // filled
    EXPECT_EQ(pd::get(f.payload.data() + 13, 4), 0u);   // resting
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgTrade);
    ASSERT_EQ(f.payload.size(), 29u);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 1u);        // buy id
    EXPECT_EQ(pd::get(f.payload.data() + 8, 8), 2u);    // sell id
    EXPECT_EQ(pd::get(f.payload.data() + 16, 8), 1'000'000u);
    EXPECT_EQ(pd::get(f.payload.data() + 24, 4), 40u);
    EXPECT_EQ(f.payload[28], static_cast<uint8_t>(Side::Sell));
    ::close(fd);

    h.stop();
    auto snap = h.book.snapshot();
    ASSERT_EQ(snap.size(), 1u);
    EXPECT_EQ(snap[0].id, 1u);
    EXPECT_EQ(snap[0].quantity, 60u);
}

TEST(Server, FrameSentOneByteAtATime) {
    Harness h;
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    const auto bytes = order_frame(Order{7, Side::Sell, OrderType::Limit, 1'010'000, 5});
    for (uint8_t b : bytes) ASSERT_TRUE(send_all(fd, {b}));
    Frame f;
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 7u);
    ::close(fd);
}

TEST(Server, MalformedPayloadAndUnknownTypeAreRejectedConnectionSurvives) {
    Harness h;
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    Frame f;

    std::vector<uint8_t> bad;
    append_frame(bad, kMsgNewOrder, {1, 2, 3});  // wrong payload size
    ASSERT_TRUE(send_all(fd, bad));
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgReject);
    EXPECT_EQ(f.payload[1], 1);

    std::vector<uint8_t> unk;
    append_frame(unk, 99, {});
    ASSERT_TRUE(send_all(fd, unk));
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgReject);
    EXPECT_EQ(f.payload[1], 2);

    ASSERT_TRUE(send_all(fd, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 10})));
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgOrderAck);
    ::close(fd);
}

TEST(Server, InvalidOrderIsAcceptedAsFrameButRejectedByEngine) {
    Harness h;
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    Frame f;
    ASSERT_TRUE(send_all(fd, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 0})));  // quantity 0
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(f.payload[8], static_cast<uint8_t>(SubmitStatus::RejectedInvalid));
    ::close(fd);
}

TEST(Server, BadFrameHeaderClosesThatConnectionOnly) {
    Harness h;
    ASSERT_TRUE(h.start());
    int bad = connect_to(h.server.port());
    ASSERT_GE(bad, 0);
    ASSERT_TRUE(send_all(bad, {0xFF, 0xFF, 0xFF, 0xFF}));
    Frame f;
    EXPECT_FALSE(read_frame(bad, f));  // server closed us
    ::close(bad);

    int good = connect_to(h.server.port());
    ASSERT_GE(good, 0);
    ASSERT_TRUE(send_all(good, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 10})));
    ASSERT_TRUE(read_frame(good, f));
    EXPECT_EQ(f.type, kMsgOrderAck);
    ::close(good);
}

TEST(Server, TwoClientsShareOneBook) {
    Harness h;
    ASSERT_TRUE(h.start());
    int a = connect_to(h.server.port());
    int b = connect_to(h.server.port());
    ASSERT_GE(a, 0);
    ASSERT_GE(b, 0);
    Frame f;
    ASSERT_TRUE(send_all(a, order_frame(Order{1, Side::Sell, OrderType::Limit, 1'000'000, 10})));
    ASSERT_TRUE(read_frame(a, f));
    ASSERT_TRUE(send_all(b, order_frame(Order{2, Side::Buy, OrderType::Market, 0, 10})));
    ASSERT_TRUE(read_frame(b, f));
    ASSERT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data() + 9, 4), 10u);  // filled against client A's order
    ::close(a);
    ::close(b);
}

TEST(Server, JournaledSessionRecoversToSameBook) {
    const std::string path = "/tmp/apex_net_" + std::to_string(::getpid()) + ".journal";
    std::remove(path.c_str());
    Harness h(true);
    ASSERT_TRUE(h.journal.open(path, persistence::SyncMode::Buffered));
    ASSERT_TRUE(h.start());
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    Frame f;
    ASSERT_TRUE(send_all(fd, order_frame(Order{1, Side::Buy, OrderType::Limit, 1'000'000, 100})));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_TRUE(send_all(fd, order_frame(Order{2, Side::Sell, OrderType::Limit, 1'000'000, 30})));
    ASSERT_TRUE(read_frame(fd, f));  // ack
    ASSERT_TRUE(read_frame(fd, f));  // trade
    ASSERT_TRUE(send_all(fd, order_frame(Order{3, Side::Buy, OrderType::Limit, 990'000, 50})));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_TRUE(send_all(fd, cancel_frame(1)));
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgCancelAck);
    ::close(fd);
    h.stop();
    h.journal.close();

    auto r = persistence::read_journal(path);
    ASSERT_EQ(r.status, persistence::RecoveryStatus::Clean);
    ASSERT_EQ(r.records.size(), 4u);
    OrderBook recovered;
    std::vector<Trade> tr;
    for (const auto& rec : r.records) ASSERT_TRUE(persistence::apply_record(recovered, rec, tr));
    EXPECT_EQ(recovered.snapshot(), h.book.snapshot());
    EXPECT_EQ(tr.size(), 1u);
    std::remove(path.c_str());
}
