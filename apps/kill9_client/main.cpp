// Usage:
//   apex_kill9_client run <port> <commands>      pipelined orders 1..N; prints "ACKED <n>" when the connection ends
//   apex_kill9_client verify <journal> <acked>   exit 0 iff the journal holds orders 1..acked in order, byte-correct
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "apex/networking/wire.hpp"
#include "apex/persistence/journal.hpp"
#include "apex/persistence/recovery.hpp"

namespace pd = apex::persistence::detail;

namespace {

std::vector<uint8_t> order_payload(uint64_t id) {
    std::vector<uint8_t> p;
    pd::put(p, id, 8);
    pd::put(p, static_cast<uint8_t>(0), 1);          // buy
    pd::put(p, static_cast<uint8_t>(0), 1);          // limit
    pd::put(p, static_cast<uint64_t>(100 + id % 50), 8);
    pd::put(p, static_cast<uint32_t>(1), 4);
    return p;
}

int run(uint16_t port, uint64_t n) {
    const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { std::perror("socket"); return 2; }
    int one = 1;
    ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) { std::perror("connect"); return 2; }

    apex::net::FrameDecoder dec;
    std::vector<uint8_t> out;
    uint8_t buf[65536];
    uint64_t sent = 0, acked = 0;
    bool open = true, bad = false;
    while (open && !bad && acked < n) {
        while (open && sent < n && sent - acked < 2048) {
            out.clear();
            const uint64_t k = std::min<uint64_t>(256, n - sent);
            for (uint64_t i = 0; i < k; ++i)
                apex::net::append_frame(out, apex::net::kMsgNewOrder, order_payload(sent + i + 1));
            size_t off = 0;
            while (off < out.size()) {
                const ssize_t w = ::send(fd, out.data() + off, out.size() - off, MSG_NOSIGNAL);
                if (w <= 0) { open = false; break; }
                off += static_cast<size_t>(w);
            }
            if (open) sent += k;
        }
        if (!open) break;
        const ssize_t r = ::read(fd, buf, sizeof buf);
        if (r <= 0) break;
        dec.feed(buf, static_cast<size_t>(r));
        apex::net::Frame f;
        for (;;) {
            const auto st = dec.next(f);
            if (st == apex::net::DecodeStatus::NeedMore) break;
            if (st == apex::net::DecodeStatus::Error) { bad = true; break; }
            if (f.type == apex::net::kMsgOrderAck && f.payload.size() >= 8 && pd::get(f.payload.data(), 8) == acked + 1) {
                ++acked;
            } else {
                std::fprintf(stderr, "unexpected frame type %d after %llu acks\n", int(f.type),
                             static_cast<unsigned long long>(acked));
                bad = true;
                break;
            }
        }
    }
    std::printf("ACKED %llu\n", static_cast<unsigned long long>(acked));
    std::fflush(stdout);
    ::close(fd);
    return bad ? 3 : 0;
}

int verify(const std::string& path, uint64_t acked) {
    using RS = apex::persistence::RecoveryStatus;
    const auto r = apex::persistence::read_journal(path);
    if (r.status != RS::Clean && r.status != RS::TruncatedTail) {
        std::fprintf(stderr, "journal status %d\n", static_cast<int>(r.status));
        return 1;
    }
    if (r.records.size() < acked) {
        std::fprintf(stderr, "LOST: client acked %llu, journal has %zu\n", static_cast<unsigned long long>(acked),
                     r.records.size());
        return 1;
    }
    for (uint64_t i = 0; i < acked; ++i) {
        const auto& rec = r.records[i];
        if (rec.type != apex::persistence::kTypeNewOrder || rec.payload != order_payload(i + 1)) {
            std::fprintf(stderr, "MISMATCH at record %llu\n", static_cast<unsigned long long>(i));
            return 1;
        }
    }
    std::printf("OK: %llu acked, %zu in journal\n", static_cast<unsigned long long>(acked), r.records.size());
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "run")
        return run(static_cast<uint16_t>(std::atoi(argv[2])), std::strtoull(argv[3], nullptr, 10));
    if (argc == 4 && std::string(argv[1]) == "verify") return verify(argv[2], std::strtoull(argv[3], nullptr, 10));
    std::fprintf(stderr, "usage: %s run <port> <commands> | verify <journal> <acked>\n", argv[0]);
    return 2;
}
