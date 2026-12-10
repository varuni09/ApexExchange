#pragma once
#include <atomic>
#include <cstdint>
#include <deque>
#include <string>
#include <unordered_map>
#include <vector>

#include "apex/concurrency/journal_pipeline.hpp"
#include "apex/networking/wire.hpp"
#include "apex/orderbook/order_book.hpp"
#include "apex/persistence/journal.hpp"

namespace apex::net {

using JournalPipe = concurrency::JournalPipeline<persistence::JournalWriter, 4096>;

// Single-threaded epoll server on 127.0.0.1. The book is touched only by run().
//
// Direct mode (default): a command is journaled (write(), fsync per sync_every / group_commit)
// BEFORE it is applied and before any response is queued.
//
// Pipeline mode (set_pipeline): the server thread is the single producer into a JournalPipeline.
// A command is submitted to the pipeline BEFORE it is applied. Every response produced for a client
// is held in a FIFO and released only when pipeline.durable() >= the ticket of the latest accepted
// command at that moment, so no client sees an ack for a command that is not yet synced.
// Queue full  -> Reject(reason 3), command neither applied nor journaled.
// Pipeline failed -> acks are withheld and run() returns with error() set.
//
// A client whose unsent output exceeds 1 MiB, or that sends a bad frame header, is disconnected.
// Out of file descriptors (EMFILE/ENFILE): the server accepts the waiting connection and closes it at once
// (using a reserved spare descriptor), so the listen socket stops being readable and the loop does not spin.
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
    void set_pipeline(JournalPipe* p) { pipe_ = p; }  // must be started; server is its only producer
    // Connections accepted and immediately closed because the process was out of file descriptors.
    // Read it only after stop() has returned, or from the server thread.
    uint64_t shed_connections() const { return shed_connections_; }

private:
    struct Conn {
        int fd = -1;
        uint64_t id = 0;
        FrameDecoder dec;
        std::vector<uint8_t> out;
        size_t out_pos = 0;
        bool want_out = false;
    };
    struct PendingAck {
        uint64_t ticket;
        int fd;
        uint64_t conn_id;
        std::vector<uint8_t> bytes;
    };
    enum class JournalResult { Ok, Busy, Fatal };

    bool fail(const char* what);
    bool ctl(int op, int fd, uint32_t events);
    void accept_all();
    bool on_readable(Conn& c);
    bool handle_frame(Conn& c, const Frame& f);
    bool flush(Conn& c);
    void close_conn(int fd);
    void release_acks();
    static void reject(Conn& c, uint8_t type, uint8_t reason);
    JournalResult journal_append(uint16_t type, const std::vector<uint8_t>& payload);

    OrderBook& book_;
    persistence::JournalWriter* journal_;
    JournalPipe* pipe_ = nullptr;
    int listen_fd_ = -1;
    int ep_ = -1;
    int stop_fd_ = -1;
    int spare_fd_ = -1;  // reserved descriptor, released to shed a connection when accept() hits EMFILE
    uint64_t shed_connections_ = 0;
    uint16_t port_ = 0;
    std::atomic<bool> stopping_{false};
    std::unordered_map<int, Conn> conns_;
    std::deque<PendingAck> pending_;
    uint64_t next_conn_id_ = 1;
    std::vector<Trade> trades_;
    std::string error_;
    uint32_t sync_every_ = 0;
    uint32_t since_sync_ = 0;
    bool group_commit_ = false;
    bool unsynced_ = false;
};

}  // namespace apex::net
