#pragma once
// UDP loopback helpers for the market-data feed: RAII socket + deterministic fault injector.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdint>
#include <optional>
#include <random>
#include <utility>
#include <vector>

namespace apex::networking {

class UdpSocket {
public:
    UdpSocket() = default;
    UdpSocket(const UdpSocket&) = delete;
    UdpSocket& operator=(const UdpSocket&) = delete;
    UdpSocket(UdpSocket&& o) noexcept : fd_(std::exchange(o.fd_, -1)), port_(o.port_) {}
    ~UdpSocket() { if (fd_ >= 0) ::close(fd_); }

    // Bind to 127.0.0.1:port (0 = ephemeral). Returns false on failure.
    bool bind_loopback(uint16_t port = 0) {
        fd_ = ::socket(AF_INET, SOCK_DGRAM, 0);
        if (fd_ < 0) return false;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(port);
        if (::bind(fd_, reinterpret_cast<sockaddr*>(&a), sizeof a) != 0) return false;
        socklen_t len = sizeof a;
        if (::getsockname(fd_, reinterpret_cast<sockaddr*>(&a), &len) != 0) return false;
        port_ = ntohs(a.sin_port);
        return true;
    }
    uint16_t port() const { return port_; }

    bool send_to_loopback(uint16_t port, const uint8_t* d, size_t n) {
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(port);
        return ::sendto(fd_, d, n, 0, reinterpret_cast<sockaddr*>(&a), sizeof a) == static_cast<ssize_t>(n);
    }

    // Waits up to timeout_ms for one datagram. Returns bytes received, 0 on timeout, -1 on error.
    ssize_t recv_timeout(uint8_t* buf, size_t cap, int timeout_ms) {
        pollfd p{fd_, POLLIN, 0};
        const int r = ::poll(&p, 1, timeout_ms);
        if (r == 0) return 0;
        if (r < 0) return -1;
        return ::recv(fd_, buf, cap, 0);
    }

private:
    int fd_ = -1;
    uint16_t port_ = 0;
};

// Deterministic (seeded) packet fault injector: drop, duplicate, reorder (hold one packet back).
class FaultInjector {
public:
    FaultInjector(uint64_t seed, unsigned drop_pct, unsigned dup_pct, unsigned reorder_pct)
        : rng_(seed), drop_(drop_pct), dup_(dup_pct), reorder_(reorder_pct) {}

    // Returns the packets to actually send now, in order.
    std::vector<std::vector<uint8_t>> process(const std::vector<uint8_t>& pkt) {
        std::vector<std::vector<uint8_t>> out;
        if (rng_() % 100 < drop_) { ++dropped; return out; }
        const bool dup = rng_() % 100 < dup_;
        const bool hold = rng_() % 100 < reorder_;
        if (hold && !held_) {
            held_ = pkt;
            ++reordered;
        } else {
            out.push_back(pkt);
            if (held_) { out.push_back(std::move(*held_)); held_.reset(); }
        }
        if (dup) { out.push_back(pkt); ++duplicated; }
        return out;
    }

    std::vector<std::vector<uint8_t>> flush() {
        std::vector<std::vector<uint8_t>> out;
        if (held_) { out.push_back(std::move(*held_)); held_.reset(); }
        return out;
    }

    unsigned dropped = 0, duplicated = 0, reordered = 0;

private:
    std::mt19937_64 rng_;
    unsigned drop_, dup_, reorder_;
    std::optional<std::vector<uint8_t>> held_;
};

}  // namespace apex::networking
