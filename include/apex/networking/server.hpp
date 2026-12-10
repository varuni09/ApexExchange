#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "apex/networking/wire.hpp"
#include "apex/orderbook/order_book.hpp"
#include "apex/persistence/journal.hpp"

namespace apex::net {

// Single-threaded epoll server on 127.0.0.1. The book and the journal are touched only by run().
// Ack policy: a command is journaled (write(), no fsync unless the journal is in Durable mode)
// BEFORE it is applied and before any response is queued.
// A client whose unsent output exceeds 1 MiB, or that sends a bad frame header, is disconnected.
class Server {
public:
    Server(OrderBook& book, persistence::JournalWriter* journal);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;

    bool listen_on(uint16_t port);  // 0 = ephemeral port
    uint16_t port() const { return port_; }
    void run();                     // blocks until stop()
    void stop();                    // callable from another thread or a signal handler
    const std::string& error() const { return error_; }
    void set_sync_every(uint32_t n) { sync_every_ = n; }
    void set_group_commit(bool on) { group_commit_ = on; }

private:
    struct Conn {
        int fd = -1;
        FrameDecoder dec;
        std::vector<uint8_t> out;
        size_t out_pos = 0;
        bool want_out = false;
    };

    bool fail(const char* what);
    bool ctl(int op, int fd, uint32_t events);
    void accept_all();
    bool on_readable(Conn& c);
    bool handle_frame(Conn& c, const Frame& f);
    bool flush(Conn& c);
    void close_conn(int fd);
    static void reject(Conn& c, uint8_t type, uint8_t reason);
    bool journal_append(uint16_t type, const std::vector<uint8_t>& payload);

    OrderBook& book_;
    persistence::JournalWriter* journal_;
    int listen_fd_ = -1;
    int ep_ = -1;
    int stop_fd_ = -1;
    uint16_t port_ = 0;
    std::atomic<bool> stopping_{false};
    std::unordered_map<int, Conn> conns_;
    std::vector<Trade> trades_;
    std::string error_;
    uint32_t sync_every_ = 0;
    uint32_t since_sync_ = 0;
    bool group_commit_ = false;
    bool unsynced_ = false;
};

}  // namespace apex::net
