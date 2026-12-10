// Reliability matrix row 24: a client that never reads its replies.
// The server must disconnect it once its unsent output exceeds kMaxPendingOut (1 MiB), release the
// descriptor, and keep serving everyone else.
#include <gtest/gtest.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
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
    Harness() : server(book, nullptr) {}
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

// rcvbuf > 0 shrinks the client's receive buffer so the replies pile up in the server, not in the kernel.
int connect_to(uint16_t port, int rcvbuf = 0) {
    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    timeval tv{2, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (rcvbuf > 0) ::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);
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
        if (r <= 0) return false;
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

size_t open_fd_count() {
    size_t n = 0;
    for (const auto& e : std::filesystem::directory_iterator("/proc/self/fd")) {
        (void)e;
        ++n;
    }
    return n;
}

bool wait_for_fd_count(size_t target, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (open_fd_count() > target) {
        if (std::chrono::steady_clock::now() > deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

}  // namespace

TEST(ServerSlowConsumer, ClientThatNeverReadsIsDisconnectedAndOthersKeepWorking) {
    Harness h;
    ASSERT_TRUE(h.start());
    const size_t baseline = open_fd_count();

    int slow = connect_to(h.server.port(), 4096);
    ASSERT_GE(slow, 0);

    // Alternating buys and sells at one price: every order is answered with an ack and often a trade.
    // The client sends and never reads. Stop as soon as the server hangs up, or after 1.2 million orders.
    constexpr int kBatches = 300;
    constexpr uint64_t kPerBatch = 4000;
    bool sent_everything = true;
    for (int b = 0; b < kBatches && sent_everything; ++b) {
        std::vector<uint8_t> batch;
        for (uint64_t k = 1; k <= kPerBatch; ++k) {
            const auto fr = order_frame(Order{static_cast<uint64_t>(b) * kPerBatch + k, (k % 2) ? Side::Buy : Side::Sell,
                                              OrderType::Limit, 1'000'000, 1});
            batch.insert(batch.end(), fr.begin(), fr.end());
        }
        sent_everything = send_all(slow, batch);
    }

    // The server must have closed this connection. Reading drains what was already buffered and then
    // ends in EOF or a reset. A timeout here means the server is still holding the connection open.
    size_t received = 0;
    bool closed_by_server = false;
    uint8_t buf[65536];
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    while (std::chrono::steady_clock::now() < deadline) {
        const ssize_t r = ::recv(slow, buf, sizeof buf, 0);
        if (r > 0) { received += static_cast<size_t>(r); continue; }
        closed_by_server = (r == 0) || (errno == ECONNRESET);  // EAGAIN (timeout) leaves this false
        break;
    }
    EXPECT_TRUE(closed_by_server) << "client sent " << (sent_everything ? "everything" : "part of the load")
                                  << ", read " << received << " bytes, and the server never closed the connection";
    ::close(slow);

    EXPECT_TRUE(wait_for_fd_count(baseline, std::chrono::milliseconds(5000)))
        << "server kept " << (open_fd_count() - baseline) << " descriptors after the slow client was gone";

    // A fresh client is served normally.
    int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    Frame f;
    ASSERT_TRUE(send_all(fd, order_frame(Order{9'999'999, Side::Buy, OrderType::Limit, 500'000, 1})));
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgOrderAck);
    ::close(fd);
    h.stop();
    EXPECT_TRUE(h.book.check_invariants());
}
