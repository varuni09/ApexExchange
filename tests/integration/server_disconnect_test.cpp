// Client disconnect behaviour of the TCP server (docs/reliability.md row 23).
//
// What is checked:
//  - a connection that vanishes mid-frame applies nothing and the server closes its side of the socket
//    (no leaked descriptor), whether the peer closed normally (FIN) or with a reset (RST);
//  - a client that floods requests and then resets while replies are queued does not hurt the server;
//  - in direct mode a half-closed client still receives its reply;
//  - in pipeline mode, a file descriptor reused by a NEW connection never receives acks that belong to
//    the old connection that had the same descriptor number;
//  - characterization: in pipeline mode a half-closed client gets no ack, although its command is applied.
//
// The server runs inside this process, so its sockets show up in /proc/self/fd and can be counted.
#include <gtest/gtest.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "apex/networking/server.hpp"
#include "apex/networking/wire.hpp"
#include "apex/persistence/command_codec.hpp"
#include "apex/persistence/journal.hpp"

using namespace apex;
using namespace apex::net;
namespace pd = apex::persistence::detail;

namespace {

using std::chrono::milliseconds;

struct Harness {
    OrderBook book;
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

int connect_to(uint16_t port, int timeout_ms = 2000) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    timeval tv{timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}

bool send_bytes(int fd, const uint8_t* p, size_t n) {
    size_t off = 0;
    while (off < n) {
        const ssize_t w = ::send(fd, p + off, n - off, MSG_NOSIGNAL);
        if (w <= 0) return false;
        off += static_cast<size_t>(w);
    }
    return true;
}
bool send_all(int fd, const std::vector<uint8_t>& v) { return send_bytes(fd, v.data(), v.size()); }

bool read_exact(int fd, uint8_t* p, size_t n) {
    while (n > 0) {
        const ssize_t r = ::read(fd, p, n);
        if (r <= 0) return false;  // EOF, error or receive timeout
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

Order buy(uint64_t id, int64_t price, uint32_t qty) { return Order{id, Side::Buy, OrderType::Limit, price, qty}; }
Order sell(uint64_t id, int64_t price, uint32_t qty) { return Order{id, Side::Sell, OrderType::Limit, price, qty}; }

size_t open_fd_count() {
    size_t n = 0;
    for (const auto& e : std::filesystem::directory_iterator("/proc/self/fd")) {
        (void)e;
        ++n;
    }
    return n;
}

// True once the process has no more open descriptors than `target`.
bool wait_for_fd_count(size_t target, milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (open_fd_count() > target) {
        if (std::chrono::steady_clock::now() > deadline) return false;
        std::this_thread::sleep_for(milliseconds(5));
    }
    return true;
}

// Close with a TCP reset (RST) instead of a normal FIN.
void close_with_reset(int fd) {
    const linger lg{1, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_LINGER, &lg, sizeof lg);
    ::close(fd);
}

}  // namespace

TEST(ServerDisconnect, MidFrameDisconnectAppliesNothingAndLeaksNothing) {
    Harness h;
    ASSERT_TRUE(h.start());
    const size_t baseline = open_fd_count();  // listen socket, epoll, eventfd are already open

    const std::vector<uint8_t> frame = order_frame(buy(1, 1'000'000, 100));
    ASSERT_GT(frame.size(), 8u);
    for (size_t cut = 1; cut < frame.size(); ++cut) {  // every possible partial prefix
        const int fd = connect_to(h.server.port());
        ASSERT_GE(fd, 0);
        ASSERT_TRUE(send_bytes(fd, frame.data(), cut));
        if (cut % 2 == 1) {
            close_with_reset(fd);
        } else {
            ::close(fd);
        }
    }
    EXPECT_TRUE(wait_for_fd_count(baseline, milliseconds(3000)))
        << "server kept " << (open_fd_count() - baseline) << " descriptors after clients vanished mid-frame";

    // The server is still alive and its decoder state is clean: a whole frame on a new connection works.
    const int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    ASSERT_TRUE(send_all(fd, frame));
    Frame f;
    ASSERT_TRUE(read_frame(fd, f));
    ASSERT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 1u);
    ::close(fd);

    EXPECT_TRUE(wait_for_fd_count(baseline, milliseconds(3000)));
    h.stop();
    EXPECT_EQ(h.book.order_count(), 1u) << "a partial frame must never be applied";
}

TEST(ServerDisconnect, ClientResetWhileRepliesAreQueuedDoesNotHurtTheServer) {
    Harness h;
    ASSERT_TRUE(h.start());
    const size_t baseline = open_fd_count();

    // Each crossing pair produces acks and a trade, so a burst creates a lot of reply traffic.
    std::vector<uint8_t> burst;
    for (uint64_t i = 0; i < 1500; ++i) {
        const auto o = (i % 2 == 0) ? sell(100'000 + i, 1'000'000, 10) : buy(100'000 + i, 1'000'000, 10);
        const auto fr = order_frame(o);
        burst.insert(burst.end(), fr.begin(), fr.end());
    }
    for (int round = 0; round < 20; ++round) {
        const int fd = connect_to(h.server.port());
        ASSERT_GE(fd, 0);
        send_bytes(fd, burst.data(), burst.size());  // may fail part-way if the server already closed: fine
        if (round % 2 == 0) {
            close_with_reset(fd);  // never reads a single reply
        } else {
            ::close(fd);           // closes with unread replies in its buffer: the kernel resets too
        }
    }
    EXPECT_TRUE(wait_for_fd_count(baseline, milliseconds(5000)))
        << "descriptor leak after clients vanished with replies pending";

    const int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    ASSERT_TRUE(send_all(fd, order_frame(buy(9'000'001, 500'000, 1))));
    Frame f;
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 9'000'001u);
    ::close(fd);
}

// A client that half-closes (FIN) and then resets (RST) leaves the server's socket in CLOSE_WAIT with a
// pending EPIPE error. If the server is still sending its replies at that moment, the next send() fails with
// EPIPE, and without MSG_NOSIGNAL that raises SIGPIPE and kills the whole process. (Found with a mutation
// check: a simple "close with RST" test does not reach this path.)
TEST(ServerDisconnect, FinThenResetWhileRepliesAreBeingSentDoesNotKillTheServer) {
    Harness h;
    ASSERT_TRUE(h.start());
    const size_t baseline = open_fd_count();

    std::vector<uint8_t> burst;
    for (uint64_t i = 0; i < 400; ++i) {
        const auto o = (i % 2 == 0) ? sell(1000 + i, 1'000'000, 10) : buy(1000 + i, 1'000'000, 10);
        const auto fr = order_frame(o);
        burst.insert(burst.end(), fr.begin(), fr.end());
    }
    uint32_t seed = 12345;  // fixed pseudo-random delays, so a failure can be repeated
    for (int round = 0; round < 800; ++round) {
        const int fd = connect_to(h.server.port());
        ASSERT_GE(fd, 0);
        send_bytes(fd, burst.data(), burst.size());
        ASSERT_EQ(::shutdown(fd, SHUT_WR), 0);
        seed = seed * 1664525u + 1013904223u;
        std::this_thread::sleep_for(std::chrono::microseconds((seed >> 16) % 500));
        close_with_reset(fd);
    }
    EXPECT_TRUE(wait_for_fd_count(baseline, milliseconds(5000)));

    const int fd = connect_to(h.server.port());  // the process is still alive and serving
    ASSERT_GE(fd, 0);
    ASSERT_TRUE(send_all(fd, order_frame(buy(9'000'002, 500'000, 1))));
    Frame f;
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(pd::get(f.payload.data(), 8), 9'000'002u);
    ::close(fd);
}

TEST(ServerDisconnect, HalfCloseAfterSendingStillReceivesTheReplyInDirectMode) {
    Harness h;
    ASSERT_TRUE(h.start());
    const int fd = connect_to(h.server.port());
    ASSERT_GE(fd, 0);
    ASSERT_TRUE(send_all(fd, order_frame(buy(7, 1'000'000, 5))));
    ASSERT_EQ(::shutdown(fd, SHUT_WR), 0);  // "I am done sending", still listening
    Frame f;
    ASSERT_TRUE(read_frame(fd, f));
    EXPECT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 7u);
    uint8_t b;
    EXPECT_EQ(::read(fd, &b, 1), 0) << "after the reply the server should close its side (EOF)";
    ::close(fd);
}

namespace {

// Pipeline-mode fixture. The journal thread is started by the test, so the test controls exactly
// when commands become durable (and acks are released).
struct PipelineHarness {
    std::string path = "/tmp/apex_disc_" + std::to_string(::getpid()) + ".journal";
    persistence::JournalWriter journal;
    OrderBook book;
    std::unique_ptr<JournalPipe> pipe;
    std::unique_ptr<Server> server;
    std::thread th;

    bool init() {
        std::remove(path.c_str());
        if (!journal.open(path, persistence::SyncMode::Buffered)) return false;
        pipe = std::make_unique<JournalPipe>(journal);
        server = std::make_unique<Server>(book, nullptr);
        server->set_pipeline(pipe.get());
        if (!server->listen_on(0)) return false;
        th = std::thread([this] { server->run(); });
        return true;
    }
    void start_journal() { pipe->start(); }
    void stop() {
        if (server) server->stop();
        if (th.joinable()) th.join();
        if (pipe) pipe->stop();
    }
    ~PipelineHarness() {
        stop();
        journal.close();
        std::remove(path.c_str());
    }
};

}  // namespace

TEST(ServerDisconnect, ReusedDescriptorNeverReceivesAnotherConnectionsAcks) {
    PipelineHarness h;
    ASSERT_TRUE(h.init());  // journal thread NOT started yet: no command is durable, so every ack is held back

    // Client A sends an order and disconnects before any ack can be released.
    const int a = connect_to(h.server->port());
    ASSERT_GE(a, 0);
    ASSERT_TRUE(send_all(a, order_frame(buy(1001, 1'000'000, 1))));
    std::this_thread::sleep_for(milliseconds(200));  // let the server read it and queue its held ack
    ::close(a);
    std::this_thread::sleep_for(milliseconds(200));  // let the server notice and close A's connection

    // Client B connects. The lowest free descriptor numbers are the ones A just released, so on the
    // server B normally gets the same descriptor number A had.
    const int b = connect_to(h.server->port(), 500);
    ASSERT_GE(b, 0);
    ASSERT_TRUE(send_all(b, order_frame(buy(2002, 990'000, 1))));
    std::this_thread::sleep_for(milliseconds(200));

    h.start_journal();  // both commands become durable now; the held acks are released

    Frame f;
    ASSERT_TRUE(read_frame(b, f)) << "client B never got its own ack";
    ASSERT_EQ(f.type, kMsgOrderAck);
    EXPECT_EQ(pd::get(f.payload.data(), 8), 2002u) << "B received an ack that belongs to client A's order";
    EXPECT_FALSE(read_frame(b, f)) << "B received an extra frame";
    ::close(b);
}

TEST(ServerDisconnect, PipelineModeHalfCloseDropsTheAckButTheCommandIsApplied) {
    // Characterization of current behaviour, not an endorsement: in pipeline mode the server closes a
    // connection as soon as it sees end-of-stream, while its acks are still held until the command is
    // durable. The command is applied and journaled, but the client that half-closed never learns that.
    PipelineHarness h;
    ASSERT_TRUE(h.init());
    h.start_journal();
    const int fd = connect_to(h.server->port(), 1000);
    ASSERT_GE(fd, 0);
    ASSERT_TRUE(send_all(fd, order_frame(buy(55, 1'000'000, 5))));
    ASSERT_EQ(::shutdown(fd, SHUT_WR), 0);
    Frame f;
    EXPECT_FALSE(read_frame(fd, f)) << "expected end-of-stream without an ack";
    ::close(fd);
    h.stop();
    EXPECT_EQ(h.book.order_count(), 1u);
}

// ---------------- File-descriptor exhaustion (docs/reliability.md row 25) ----------------

namespace {

double process_cpu_seconds() {
    timespec t{};
    ::clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) * 1e-9;
}

// Lowers the soft descriptor limit for this process and restores it afterwards (the hard limit is not touched).
struct FdLimitGuard {
    rlimit saved{};
    bool active = false;
    bool lower_to(rlim_t soft) {
        if (::getrlimit(RLIMIT_NOFILE, &saved) != 0) return false;
        rlimit now = saved;
        now.rlim_cur = soft;
        active = ::setrlimit(RLIMIT_NOFILE, &now) == 0;
        return active;
    }
    ~FdLimitGuard() {
        if (active) ::setrlimit(RLIMIT_NOFILE, &saved);
    }
};

}  // namespace

TEST(ServerDescriptors, OutOfDescriptorsShedsWaitingClientsWithoutSpinningAndRecovers) {
    Harness h;
    ASSERT_TRUE(h.start());

    // A client that is already connected before the process runs out of descriptors.
    const int existing = connect_to(h.server.port());
    ASSERT_GE(existing, 0);
    ASSERT_TRUE(send_all(existing, order_frame(buy(1, 1'000'000, 1))));
    Frame f;
    ASSERT_TRUE(read_frame(existing, f));
    ASSERT_EQ(f.type, kMsgOrderAck);

    std::this_thread::sleep_for(milliseconds(100));
    const double idle_start = process_cpu_seconds();
    std::this_thread::sleep_for(milliseconds(300));
    const double idle_cpu = process_cpu_seconds() - idle_start;

    // Leave exactly one free descriptor, then let a new client take it: the server then has a connection waiting
    // in its backlog and no descriptor to accept it with. The free count is found by filling descriptors until
    // open() fails, not by arithmetic, so it does not depend on how many descriptors this process happens to hold.
    const size_t used = open_fd_count();
    FdLimitGuard limit;
    ASSERT_TRUE(limit.lower_to(used + 16));
    std::vector<int> dummies;
    for (;;) {
        const int d = ::open("/dev/null", O_RDONLY);
        if (d < 0) break;
        dummies.push_back(d);
    }
    ASSERT_GE(dummies.size(), 2u);
    ::close(dummies.back());  // exactly one descriptor is free now
    dummies.pop_back();
    const int waiting = connect_to(h.server.port(), 1000);  // takes the last free descriptor
    ASSERT_GE(waiting, 0);

    std::this_thread::sleep_for(milliseconds(100));
    const double busy_start = process_cpu_seconds();
    std::this_thread::sleep_for(milliseconds(300));
    const double exhausted_cpu = process_cpu_seconds() - busy_start;

    // (1) The server must not spin: with a connection it cannot accept it used about a full core in this window.
    EXPECT_LT(exhausted_cpu, 0.1) << "server burned " << exhausted_cpu << " CPU-seconds in 0.3 s (idle: " << idle_cpu
                                  << ") while out of descriptors";

    // (2) The waiting client was shed: it sees the connection closed.
    uint8_t b;
    const ssize_t rc = ::read(waiting, &b, 1);
    const int read_errno = errno;
    EXPECT_TRUE(rc == 0 || (rc < 0 && read_errno == ECONNRESET))
        << "the waiting client should have been closed by the server (rc=" << rc << ", errno=" << read_errno << ")";

    // (3) The already-connected client is still served while the process is out of descriptors.
    ASSERT_TRUE(send_all(existing, order_frame(buy(2, 990'000, 1))));
    ASSERT_TRUE(read_frame(existing, f));
    EXPECT_EQ(pd::get(f.payload.data(), 8), 2u);

    // (4) After descriptors are available again, new clients are accepted normally.
    ::close(waiting);
    for (const int d : dummies) ::close(d);
    const int fresh = connect_to(h.server.port());
    ASSERT_GE(fresh, 0);
    ASSERT_TRUE(send_all(fresh, order_frame(buy(3, 980'000, 1))));
    ASSERT_TRUE(read_frame(fresh, f));
    EXPECT_EQ(pd::get(f.payload.data(), 8), 3u);
    ::close(fresh);
    ::close(existing);

    h.stop();
    EXPECT_GE(h.server.shed_connections(), 1u);
}
