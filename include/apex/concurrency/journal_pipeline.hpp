#pragma once
// Asynchronous journaling pipeline: producer thread -> SPSC queue -> journal thread.
//
// The journal thread drains up to kMaxBatch queued commands, appends each to the sink, calls sink.sync()
// ONCE for the whole batch (group commit), and only then publishes durable() = number of commands that are
// covered by a successful sync. A producer must treat a command as acknowledged-durable only when
// durable() >= the ticket returned by submit().
//
// Backpressure: when the queue is full, submit() returns Full and nothing is accepted (no silent drop,
// no blocking). The caller decides: retry, reject the client, or slow down.
//
// Failure: if sink.append() returns 0 or sink.sync() returns false, the journal thread stops, failed()
// becomes true, durable() never advances again, and further submit() calls return Failed.
//
// Sink requirements (JournalWriter satisfies them):
//   uint64_t append(uint16_t type, const uint8_t* payload, size_t len);  // 0 = failure
//   bool sync();
// Threading: submit() from exactly one producer thread; start()/stop() from the owning thread.

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <thread>

#include "apex/concurrency/spsc_queue.hpp"

namespace apex::concurrency {

template <typename Sink, size_t QueueCap = 4096, size_t MaxPayload = 128>
class JournalPipeline {
public:
    enum class Submit { Queued, Full, TooLarge, Failed };
    struct Result {
        Submit status;
        uint64_t ticket;  // valid when Queued: 1-based index of this command among accepted commands
    };

    static constexpr size_t kMaxBatch = 256;

    explicit JournalPipeline(Sink& sink, size_t max_batch = kMaxBatch)
        : sink_(sink), max_batch_(max_batch == 0 ? 1 : max_batch) {}
    JournalPipeline(const JournalPipeline&) = delete;
    JournalPipeline& operator=(const JournalPipeline&) = delete;
    ~JournalPipeline() { stop(); }

    void start() {
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    }

    // Drains everything already accepted (unless the sink failed), then joins the journal thread.
    void stop() {
        if (!thread_.joinable()) return;
        stop_.store(true, std::memory_order_release);
        thread_.join();
    }

    // Producer thread only.
    Result submit(uint16_t type, const uint8_t* payload, size_t len) {
        if (failed_.load(std::memory_order_acquire)) return {Submit::Failed, 0};
        if (len > MaxPayload) return {Submit::TooLarge, 0};
        Item it;
        it.type = type;
        it.len = static_cast<uint16_t>(len);
        if (len) std::memcpy(it.data, payload, len);
        if (!queue_.try_push(it)) return {Submit::Full, 0};
        return {Submit::Queued, ++accepted_};
    }

    uint64_t durable() const { return durable_.load(std::memory_order_acquire); }
    bool failed() const { return failed_.load(std::memory_order_acquire); }
    uint64_t syncs() const { return syncs_.load(std::memory_order_relaxed); }
    uint64_t accepted() const { return accepted_; }  // producer thread only

private:
    struct Item {
        uint16_t type = 0;
        uint16_t len = 0;
        uint8_t data[MaxPayload];
    };

    void run() {
        Item it;
        uint64_t processed = 0;
        for (;;) {
            // Read the stop flag BEFORE draining: every push happened-before stop was set, so if we saw
            // stop and then find the queue empty, nothing accepted can still be pending.
            const bool stopping = stop_.load(std::memory_order_acquire);
            size_t batch = 0;
            while (batch < max_batch_ && queue_.try_pop(it)) {
                if (sink_.append(it.type, it.data, it.len) == 0) return fail();
                ++batch;
            }
            if (batch > 0) {
                if (!sink_.sync()) return fail();
                syncs_.fetch_add(1, std::memory_order_relaxed);
                processed += batch;
                durable_.store(processed, std::memory_order_release);
                continue;
            }
            if (stopping) return;
            std::this_thread::yield();
        }
    }

    void fail() { failed_.store(true, std::memory_order_release); }

    Sink& sink_;
    const size_t max_batch_;
    SpscQueue<Item, QueueCap> queue_;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    std::atomic<bool> failed_{false};
    alignas(kCacheLine) std::atomic<uint64_t> durable_{0};  // written by journal thread
    std::atomic<uint64_t> syncs_{0};
    alignas(kCacheLine) uint64_t accepted_ = 0;  // producer-only
};

}  // namespace apex::concurrency
