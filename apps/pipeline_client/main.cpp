// Usage: apex_pipeline_client <port> <commands> <seed> <window>
// Prints one CSV line: cmds_per_s,win_p50_ns,win_p99_ns,win_max_ns,trades
// Sends commands in windows of <window> in one send(), then reads until every ack and every trade of
// that window has arrived, then starts the next window. Window latency = first send to last reply.
// Requires a FRESH server. The trade count is checked against an in-process OrderBook run.
// The client decodes with an allocating FrameDecoder, so the client may limit throughput at large windows.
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

uint64_t pct(const std::vector<uint64_t>& s, double p) {
    return s[static_cast<size_t>(p * static_cast<double>(s.size() - 1))];
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 5) { std::fprintf(stderr, "usage: %s <port> <commands> <seed> <window>\n", argv[0]); return 2; }
    const auto port = static_cast<uint16_t>(std::atoi(argv[1]));
    const size_t n = std::strtoull(argv[2], nullptr, 10);
    const uint64_t seed = std::strtoull(argv[3], nullptr, 10);
    const size_t W = std::strtoull(argv[4], nullptr, 10);
    if (W == 0) { std::fprintf(stderr, "window must be >= 1\n"); return 2; }
    const std::vector<Cmd> cmds = make_commands(seed, n);

    uint64_t trades_local = 0;
    {
        OrderBook book;
        std::vector<Trade> tr;
        for (const Cmd& c : cmds) {
            tr.clear();
            if (c.cancel) book.cancel(c.id); else book.submit(c.order, tr);
            trades_local += tr.size();
        }
    }

    // Prebuild one buffer per window so frame construction is not timed.
    std::vector<std::vector<uint8_t>> wbuf;
    std::vector<size_t> wcount;
    for (size_t i = 0; i < n; i += W) {
        const size_t end = std::min(n, i + W);
        std::vector<uint8_t> b;
        for (size_t k = i; k < end; ++k) {
            if (cmds[k].cancel) net::append_frame(b, net::kMsgCancel, persistence::encode_cancel(cmds[k].id));
            else net::append_frame(b, net::kMsgNewOrder, persistence::encode_new_order(cmds[k].order));
        }
        wbuf.push_back(std::move(b));
        wcount.push_back(end - i);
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

    net::FrameDecoder dec;
    net::Frame f;
    std::vector<uint8_t> rbuf(65536);
    std::vector<uint64_t> win;
    win.reserve(wbuf.size());
    uint64_t trades_net = 0;

    const auto wall0 = Clock::now();
    for (size_t w = 0; w < wbuf.size(); ++w) {
        const auto t0 = Clock::now();
        if (!send_all(fd, wbuf[w])) { std::fprintf(stderr, "send failed in window %zu\n", w); return 1; }
        size_t acks = 0;
        uint64_t filled_sum = 0, trade_qty = 0;
        while (acks < wcount[w] || trade_qty < filled_sum) {
            const ssize_t r = ::recv(fd, rbuf.data(), rbuf.size(), 0);
            if (r <= 0) { std::fprintf(stderr, "recv failed/timeout in window %zu\n", w); return 1; }
            dec.feed(rbuf.data(), static_cast<size_t>(r));
            for (;;) {
                const net::DecodeStatus st = dec.next(f);
                if (st == net::DecodeStatus::NeedMore) break;
                if (st == net::DecodeStatus::Error) { std::fprintf(stderr, "bad frame header\n"); return 1; }
                if (f.type == net::kMsgOrderAck && f.payload.size() == 21) {
                    ++acks;
                    filled_sum += pd::get(f.payload.data() + 9, 4);
                } else if (f.type == net::kMsgCancelAck) {
                    ++acks;
                } else if (f.type == net::kMsgTrade && f.payload.size() == 29) {
                    ++trades_net;
                    trade_qty += pd::get(f.payload.data() + 24, 4);
                } else {
                    std::fprintf(stderr, "unexpected frame type %u\n", f.type);
                    return 1;
                }
            }
        }
        win.push_back(static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count()));
    }
    const double wall = std::chrono::duration<double>(Clock::now() - wall0).count();
    ::close(fd);

    if (trades_net != trades_local) {
        std::fprintf(stderr, "MISMATCH: trades over network %llu, local %llu (was the server fresh?)\n",
                     static_cast<unsigned long long>(trades_net), static_cast<unsigned long long>(trades_local));
        return 1;
    }
    std::sort(win.begin(), win.end());
    std::printf("%.0f,%llu,%llu,%llu,%llu\n", static_cast<double>(n) / wall,
                static_cast<unsigned long long>(pct(win, 0.50)), static_cast<unsigned long long>(pct(win, 0.99)),
                static_cast<unsigned long long>(win.back()), static_cast<unsigned long long>(trades_net));
    return 0;
}
