#include "apex/networking/server.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

namespace apex::net {
namespace {

namespace pd = persistence::detail;
constexpr size_t kMaxPendingOut = 1u << 20;
constexpr size_t kMaxPendingAcks = 65536;
constexpr int kMaxReadsPerEvent = 16;

bool decode_order(const std::vector<uint8_t>& pl, Order& o) {
    if (pl.size() != persistence::kNewOrderSize) return false;
    const uint8_t* p = pl.data();
    if (p[8] > 1 || p[9] > 1) return false;
    o = Order{pd::get(p, 8), static_cast<Side>(p[8]), static_cast<OrderType>(p[9]),
              static_cast<int64_t>(pd::get(p + 10, 8)), static_cast<uint32_t>(pd::get(p + 18, 4))};
    return true;
}

}  // namespace

Server::Server(OrderBook& book, persistence::JournalWriter* journal) : book_(book), journal_(journal) {}

Server::~Server() {
    for (auto& kv : conns_) ::close(kv.first);
    if (listen_fd_ >= 0) ::close(listen_fd_);
    if (stop_fd_ >= 0) ::close(stop_fd_);
    if (spare_fd_ >= 0) ::close(spare_fd_);
    if (ep_ >= 0) ::close(ep_);
}

bool Server::fail(const char* what) {
    error_ = std::string(what) + ": " + std::strerror(errno);
    return false;
}

bool Server::ctl(int op, int fd, uint32_t events) {
    epoll_event ev{};
    ev.events = events;
    ev.data.fd = fd;
    return ::epoll_ctl(ep_, op, fd, &ev) == 0;
}

bool Server::listen_on(uint16_t port) {
    listen_fd_ = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
    if (listen_fd_ < 0) return fail("socket");
    int one = 1;
    ::setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) != 0) return fail("bind");
    if (::listen(listen_fd_, 128) != 0) return fail("listen");
    socklen_t len = sizeof addr;
    if (::getsockname(listen_fd_, reinterpret_cast<sockaddr*>(&addr), &len) != 0) return fail("getsockname");
    port_ = ntohs(addr.sin_port);
    ep_ = ::epoll_create1(0);
    if (ep_ < 0) return fail("epoll_create1");
    stop_fd_ = ::eventfd(0, EFD_NONBLOCK);
    if (stop_fd_ < 0) return fail("eventfd");
    if (!ctl(EPOLL_CTL_ADD, listen_fd_, EPOLLIN) || !ctl(EPOLL_CTL_ADD, stop_fd_, EPOLLIN)) return fail("epoll_ctl");
    spare_fd_ = ::open("/dev/null", O_RDONLY | O_CLOEXEC);  // best effort: without it EMFILE cannot be shed
    return true;
}

void Server::stop() {
    stopping_ = true;
    if (stop_fd_ >= 0) {
        const uint64_t one = 1;
        ssize_t r = ::write(stop_fd_, &one, sizeof one);
        (void)r;
    }
}

void Server::accept_all() {
    for (;;) {
        int fd = ::accept4(listen_fd_, nullptr, nullptr, SOCK_NONBLOCK);
        if (fd < 0) {
            if (errno == EINTR) continue;
            if ((errno == EMFILE || errno == ENFILE) && spare_fd_ >= 0) {
                // Out of descriptors. The waiting connection keeps the listen socket readable, so merely
                // returning would make epoll_wait return again at once and spin. Free the reserved
                // descriptor, accept that connection, drop it, and reserve a descriptor again.
                ::close(spare_fd_);
                const int shed = ::accept4(listen_fd_, nullptr, nullptr, SOCK_NONBLOCK);
                if (shed >= 0) {
                    ::close(shed);
                    ++shed_connections_;
                }
                spare_fd_ = ::open("/dev/null", O_RDONLY | O_CLOEXEC);
                if (shed >= 0) continue;  // there may be more connections waiting
            }
            return;  // EAGAIN or a real error: stop accepting for now
        }
        int one = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        if (!ctl(EPOLL_CTL_ADD, fd, EPOLLIN)) { ::close(fd); continue; }
        Conn& c = conns_[fd];
        c.fd = fd;
        c.id = next_conn_id_++;
    }
}

void Server::close_conn(int fd) {
    ::epoll_ctl(ep_, EPOLL_CTL_DEL, fd, nullptr);
    ::close(fd);
    conns_.erase(fd);
}

void Server::reject(Conn& c, uint8_t type, uint8_t reason) {
    append_frame(c.out, kMsgReject, {type, reason});
}

Server::JournalResult Server::journal_append(uint16_t type, const std::vector<uint8_t>& payload) {
    if (pipe_) {
        const auto r = pipe_->submit(type, payload.data(), payload.size());
        if (r.status == JournalPipe::Submit::Queued) return JournalResult::Ok;
        if (r.status == JournalPipe::Submit::Full) return JournalResult::Busy;
        return JournalResult::Fatal;  // Failed or TooLarge
    }
    if (!journal_) return JournalResult::Ok;
    if (journal_->append(type, payload.data(), payload.size()) == 0) return JournalResult::Fatal;
    unsynced_ = true;
    if (sync_every_ > 0 && ++since_sync_ >= sync_every_) {
        since_sync_ = 0;
        if (!journal_->sync()) return JournalResult::Fatal;
    }
    return JournalResult::Ok;
}

bool Server::handle_frame(Conn& c, const Frame& f) {
    if (f.type == kMsgNewOrder) {
        Order o{};
        if (!decode_order(f.payload, o)) { reject(c, f.type, 1); return true; }
        if (const JournalResult jr = journal_append(persistence::kTypeNewOrder, f.payload); jr != JournalResult::Ok) {
            if (jr == JournalResult::Busy) { reject(c, f.type, 3); return true; }  // backpressure
            return false;  // cannot journal: do not apply, drop the client
        }
        trades_.clear();
        const SubmitSummary s = book_.submit(o, trades_);
        std::vector<uint8_t> ack;
        pd::put(ack, o.id, 8);
        pd::put(ack, static_cast<uint8_t>(s.status), 1);
        pd::put(ack, s.filled, 4);
        pd::put(ack, s.resting, 4);
        pd::put(ack, s.cancelled, 4);
        append_frame(c.out, kMsgOrderAck, ack);
        for (const Trade& t : trades_) {
            std::vector<uint8_t> tp;
            pd::put(tp, t.buy_order_id, 8);
            pd::put(tp, t.sell_order_id, 8);
            pd::put(tp, static_cast<uint64_t>(t.price), 8);
            pd::put(tp, t.quantity, 4);
            pd::put(tp, static_cast<uint8_t>(t.aggressor), 1);
            append_frame(c.out, kMsgTrade, tp);
        }
        return true;
    }
    if (f.type == kMsgCancel) {
        if (f.payload.size() != persistence::kCancelSize) { reject(c, f.type, 1); return true; }
        if (const JournalResult jr = journal_append(persistence::kTypeCancel, f.payload); jr != JournalResult::Ok) {
            if (jr == JournalResult::Busy) { reject(c, f.type, 3); return true; }
            return false;
        }
        const uint64_t id = pd::get(f.payload.data(), 8);
        const bool found = book_.cancel(id);
        std::vector<uint8_t> ack;
        pd::put(ack, id, 8);
        pd::put(ack, found ? 1 : 0, 1);
        append_frame(c.out, kMsgCancelAck, ack);
        return true;
    }
    reject(c, f.type, 2);
    return true;
}

bool Server::on_readable(Conn& c) {
    uint8_t buf[4096];
    bool eof = false;
    for (int i = 0; i < kMaxReadsPerEvent; ++i) {
        ssize_t n = ::read(c.fd, buf, sizeof buf);
        if (n > 0) { c.dec.feed(buf, static_cast<size_t>(n)); continue; }
        if (n == 0) { eof = true; break; }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        return false;
    }
    Frame f;
    for (;;) {
        const DecodeStatus st = c.dec.next(f);
        if (st == DecodeStatus::NeedMore) break;
        if (st == DecodeStatus::Error) return false;
        const size_t before = c.out.size();
        if (!handle_frame(c, f)) return false;
        if (pipe_ && c.out.size() > before) {
            // Hold this frame's responses until everything accepted so far is durable.
            if (pending_.size() >= kMaxPendingAcks) return false;
            pending_.push_back(PendingAck{pipe_->accepted(), c.fd, c.id,
                                          std::vector<uint8_t>(c.out.begin() + static_cast<std::ptrdiff_t>(before), c.out.end())});
            c.out.resize(before);
        }
    }
    if (group_commit_ && unsynced_ && journal_) {
        unsynced_ = false;
        if (!journal_->sync()) return false;  // not durable: close without sending any ack
    }
    const bool ok = flush(c);
    return ok && !eof;
}

bool Server::flush(Conn& c) {
    while (c.out_pos < c.out.size()) {
        ssize_t w = ::send(c.fd, c.out.data() + c.out_pos, c.out.size() - c.out_pos, MSG_NOSIGNAL);
        if (w > 0) { c.out_pos += static_cast<size_t>(w); continue; }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        return false;
    }
    if (c.out_pos == c.out.size()) { c.out.clear(); c.out_pos = 0; }
    const bool pending = c.out_pos < c.out.size();
    if (pending && c.out.size() - c.out_pos > kMaxPendingOut) return false;  // slow consumer
    if (pending != c.want_out) {
        c.want_out = pending;
        if (!ctl(EPOLL_CTL_MOD, c.fd, EPOLLIN | (pending ? EPOLLOUT : 0u))) return false;
    }
    return true;
}

void Server::release_acks() {
    if (!pipe_ || pending_.empty()) return;
    const uint64_t durable = pipe_->durable();
    std::vector<int> touched;
    while (!pending_.empty() && pending_.front().ticket <= durable) {
        PendingAck& p = pending_.front();
        auto it = conns_.find(p.fd);
        if (it != conns_.end() && it->second.id == p.conn_id) {
            Conn& c = it->second;
            c.out.insert(c.out.end(), p.bytes.begin(), p.bytes.end());
            touched.push_back(p.fd);
        }
        pending_.pop_front();
    }
    std::sort(touched.begin(), touched.end());
    touched.erase(std::unique(touched.begin(), touched.end()), touched.end());
    for (const int fd : touched) {
        auto it = conns_.find(fd);
        if (it != conns_.end() && !flush(it->second)) close_conn(fd);
    }
}

void Server::run() {
    epoll_event evs[64];
    while (!stopping_.load()) {
        if (pipe_ && pipe_->failed()) {
            error_ = "journal pipeline failed; unacknowledged commands are not durable";
            break;
        }
        // While acks are pending, poll (timeout 0) so they are released as soon as durable() advances.
        const int n = ::epoll_wait(ep_, evs, 64, pending_.empty() ? -1 : 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        for (int i = 0; i < n; ++i) {
            const int fd = evs[i].data.fd;
            const uint32_t ev = evs[i].events;
            if (fd == stop_fd_) { stopping_ = true; break; }
            if (fd == listen_fd_) { accept_all(); continue; }
            auto it = conns_.find(fd);
            if (it == conns_.end()) continue;
            Conn& c = it->second;
            bool keep = true;
            if (ev & EPOLLERR) {
                keep = false;
            } else {
                if (ev & (EPOLLIN | EPOLLHUP)) keep = on_readable(c);
                if (keep && (ev & EPOLLOUT)) keep = flush(c);
            }
            if (!keep) close_conn(fd);
        }
        release_acks();
    }
}

}  // namespace apex::net
