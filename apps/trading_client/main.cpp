// Usage: apex_trading_client <port> <commands> <seed>
// Prints one CSV line. Requires a FRESH server (empty book), otherwise the trade-count check fails.
// engine_*: the same command stream run in-process on an OrderBook (no network, no journal).
// rtt_*: closed loop over TCP: send one command, wait for the ack and all of its trade frames.
// Each sample includes about 25 ns of clock overhead.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#include "apex/networking/wire.hpp"
#include "apex/orderbook/order_book.hpp"

using namespace apex;
using Clock = std::chrono::steady_clock;
namespace pd = apex::persistence::detail;

namespace {

struct Cmd {
    bool cancel;
    Order order;
    uint64_t id;
};

std::vector<Cmd> make_commands(uint64_t seed, size_t n) {
    std::mt19937_64 rng(seed);
    std::vector<Cmd> out;
    out.reserve(n);
    uint64_t next_id = 1;
    for (size_t i = 0; i < n; ++i) {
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
        ssize_t r = ::recv(fd, p, n, 0);
        if (r <= 0) return false;
        p += r;
        n -= static_cast<size_t>(r);
    }
    return true;
}

bool read_frame(int fd, uint8_t& type, std::vector<uint8_t>& payload) {
    uint8_t h[4];
    if (!read_exact(fd, h, 4)) return false;
    const uint32_t len = static_cast<uint32_t>(pd::get(h, 4));
    if (len < 1 || len > net::kMaxFrameBody) return false;
    std::vector<uint8_t> body(len);
    if (!read_exact(fd, body.data(), len)) return false;
    type = body[0];
    payload.assign(body.begin() + 1, body.end());
    return true;
}

uint64_t pct(const std::vector<uint64_t>& s, double p) {
    return s[static_cast<size_t>(p * static_cast<double>(s.size() - 1))];
}

uint64_t ns_since(Clock::time_point t0) {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 4) { std::fprintf(stderr, "usage: %s <port> <commands> <seed>\n", argv[0]); return 2; }
    const auto port = static_cast<uint16_t>(std::atoi(argv[1]));
    const size_t n = std::strtoull(argv[2], nullptr, 10);
    const uint64_t seed = std::strtoull(argv[3], nullptr, 10);
    const std::vector<Cmd> cmds = make_commands(seed, n);

    // 1. Engine only, in process.
    std::vector<uint64_t> eng;
    eng.reserve(n);
    uint64_t trades_local = 0;
    {
        OrderBook book;
        std::vector<Trade> tr;
        for (const Cmd& c : cmds) {
            tr.clear();
            const auto t0 = Clock::now();
            if (c.cancel) book.cancel(c.id); else book.submit(c.order, tr);
            eng.push_back(ns_since(t0));
            trades_local += tr.size();
        }
    }

    // 2. Prebuild all frames so frame construction is not timed.
    std::vector<std::vector<uint8_t>> frames(n);
    for (size_t i = 0; i < n; ++i) {
        if (cmds[i].cancel) net::append_frame(frames[i], net::kMsgCancel, persistence::encode_cancel(cmds[i].id));
        else net::append_frame(frames[i], net::kMsgNewOrder, persistence::encode_new_order(cmds[i].order));
    }

    int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { std::perror("socket"); return 1; }
    int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    timeval tv{10, 0};
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) { std::perror("connect"); return 1; }

    std::vector<uint64_t> rtt;
    rtt.reserve(n);
    uint64_t trades_net = 0;
    uint8_t type = 0;
    std::vector<uint8_t> pl;
    const auto wall0 = Clock::now();
    for (size_t i = 0; i < n; ++i) {
        const auto t0 = Clock::now();
        if (!send_all(fd, frames[i])) { std::fprintf(stderr, "send failed at %zu\n", i); return 1; }
        if (!read_frame(fd, type, pl)) { std::fprintf(stderr, "recv failed at %zu\n", i); return 1; }
        if (cmds[i].cancel) {
            if (type != net::kMsgCancelAck) { std::fprintf(stderr, "unexpected type %u at %zu\n", type, i); return 1; }
        } else {
            if (type != net::kMsgOrderAck || pl.size() != 21) { std::fprintf(stderr, "unexpected type %u at %zu\n", type, i); return 1; }
            const uint64_t filled = pd::get(pl.data() + 9, 4);
            uint64_t got = 0;
            while (got < filled) {
                if (!read_frame(fd, type, pl) || type != net::kMsgTrade || pl.size() != 29) {
                    std::fprintf(stderr, "bad trade frame at %zu\n", i);
                    return 1;
                }
                got += pd::get(pl.data() + 24, 4);
                ++trades_net;
            }
        }
        rtt.push_back(ns_since(t0));
    }
    const double wall = std::chrono::duration<double>(Clock::now() - wall0).count();
    ::close(fd);

    if (trades_net != trades_local) {
        std::fprintf(stderr, "MISMATCH: trades over network %llu, local %llu (was the server fresh?)\n",
                     static_cast<unsigned long long>(trades_net), static_cast<unsigned long long>(trades_local));
        return 1;
    }
    std::sort(rtt.begin(), rtt.end());
    std::sort(eng.begin(), eng.end());
    std::printf("%.0f,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu,%llu\n", static_cast<double>(n) / wall,
                static_cast<unsigned long long>(pct(rtt, 0.50)), static_cast<unsigned long long>(pct(rtt, 0.95)),
                static_cast<unsigned long long>(pct(rtt, 0.99)), static_cast<unsigned long long>(pct(rtt, 0.999)),
                static_cast<unsigned long long>(rtt.back()), static_cast<unsigned long long>(pct(eng, 0.50)),
                static_cast<unsigned long long>(pct(eng, 0.99)), static_cast<unsigned long long>(eng.back()),
                static_cast<unsigned long long>(trades_net));
    return 0;
}
