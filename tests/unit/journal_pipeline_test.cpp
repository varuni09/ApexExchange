#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include "apex/concurrency/journal_pipeline.hpp"

using apex::concurrency::JournalPipeline;

namespace {

// In-memory sink with optional failure injection and an artificial sync delay.
struct MemSink {
    std::vector<std::pair<uint16_t, std::vector<uint8_t>>> recs;  // touched only by the journal thread until join
    std::atomic<uint64_t> synced_upto{0};
    uint64_t syncs = 0;
    uint64_t fail_append_at = 0;  // 1-based record index whose append fails (0 = never)
    uint64_t fail_sync_at = 0;    // 1-based sync call that fails (0 = never)
    int sync_delay_us = 0;

    uint64_t append(uint16_t type, const uint8_t* p, size_t n) {
        if (fail_append_at && recs.size() + 1 == fail_append_at) return 0;
        recs.emplace_back(type, std::vector<uint8_t>(p, p + n));
        return recs.size();
    }
    bool sync() {
        ++syncs;
        if (sync_delay_us) std::this_thread::sleep_for(std::chrono::microseconds(sync_delay_us));
        if (fail_sync_at && syncs == fail_sync_at) return false;
        synced_upto.store(recs.size(), std::memory_order_release);
        return true;
    }
};

std::vector<uint8_t> idx_payload(uint64_t i) {
    std::vector<uint8_t> p(8 + i % 5);
    std::memcpy(p.data(), &i, 8);
    return p;
}

uint64_t payload_idx(const std::vector<uint8_t>& p) {
    uint64_t i;
    std::memcpy(&i, p.data(), 8);
    return i;
}

}  // namespace

TEST(JournalPipeline, OrderedAllDurableAndGroupCommitBatches) {
    constexpr uint64_t kN = 20000;
    MemSink sink;
    sink.sync_delay_us = 100;  // makes batching observable
    auto pipe = std::make_unique<JournalPipeline<MemSink, 64>>(sink);
    pipe->start();
    uint64_t fulls = 0;
    for (uint64_t i = 0; i < kN;) {
        const auto p = idx_payload(i);
        const auto r = pipe->submit(7, p.data(), p.size());
        if (r.status == decltype(r.status)::Full) {
            ++fulls;
            std::this_thread::yield();
            continue;
        }
        ASSERT_EQ(r.status, decltype(r.status)::Queued);
        ASSERT_EQ(r.ticket, i + 1);
        // durable must never run ahead of what the sink has actually synced
        const uint64_t d = pipe->durable();
        const uint64_t s = sink.synced_upto.load(std::memory_order_acquire);
        ASSERT_LE(d, s);
        ASSERT_LE(d, i + 1);
        ++i;
    }
    pipe->stop();
    EXPECT_FALSE(pipe->failed());
    EXPECT_EQ(pipe->durable(), kN);
    ASSERT_EQ(sink.recs.size(), kN);
    for (uint64_t i = 0; i < kN; ++i) {
        ASSERT_EQ(sink.recs[i].first, 7);
        ASSERT_EQ(payload_idx(sink.recs[i].second), i);
        ASSERT_EQ(sink.recs[i].second.size(), 8 + i % 5);
    }
    EXPECT_GE(pipe->syncs(), 1u);
    EXPECT_LE(pipe->syncs(), kN / 8) << "group commit should need far fewer syncs than commands";
    EXPECT_GT(fulls, 0u) << "a 64-slot queue with a slow sink should have applied backpressure";
}

TEST(JournalPipeline, FullIsBackpressureNotLoss) {
    MemSink sink;
    auto pipe = std::make_unique<JournalPipeline<MemSink, 16>>(sink);  // consumer not started yet
    for (uint64_t i = 0; i < 16; ++i) {
        const auto p = idx_payload(i);
        const auto r = pipe->submit(1, p.data(), p.size());
        ASSERT_EQ(r.status, decltype(r.status)::Queued) << i;
    }
    const auto extra = idx_payload(999);
    for (int k = 0; k < 3; ++k) EXPECT_EQ(pipe->submit(1, extra.data(), extra.size()).status, decltype(pipe->submit(1, nullptr, 0).status)::Full);
    EXPECT_EQ(pipe->accepted(), 16u);  // rejected submissions are not counted
    pipe->start();
    pipe->stop();
    ASSERT_EQ(sink.recs.size(), 16u);  // exactly the accepted ones, in order, nothing from the rejected ones
    for (uint64_t i = 0; i < 16; ++i) EXPECT_EQ(payload_idx(sink.recs[i].second), i);
    EXPECT_EQ(pipe->durable(), 16u);
}

TEST(JournalPipeline, TooLargeRejectedWithoutConsumingTicket) {
    MemSink sink;
    auto pipe = std::make_unique<JournalPipeline<MemSink, 16, 32>>(sink);
    std::vector<uint8_t> big(33, 1), ok(32, 2);
    EXPECT_EQ(pipe->submit(1, big.data(), big.size()).status, decltype(pipe->submit(1, nullptr, 0).status)::TooLarge);
    const auto r = pipe->submit(1, ok.data(), ok.size());
    EXPECT_EQ(r.ticket, 1u);
    pipe->start();
    pipe->stop();
    ASSERT_EQ(sink.recs.size(), 1u);
    EXPECT_EQ(sink.recs[0].second.size(), 32u);
}

TEST(JournalPipeline, SyncFailureStopsAndNothingAfterItIsDurable) {
    MemSink sink;
    sink.fail_sync_at = 3;
    auto pipe = std::make_unique<JournalPipeline<MemSink, 64>>(sink);
    pipe->start();
    bool saw_failed = false;
    for (uint64_t i = 0; i < 5'000'000 && !saw_failed; ++i) {
        const auto p = idx_payload(i);
        const auto r = pipe->submit(1, p.data(), p.size());
        if (r.status == decltype(r.status)::Failed) saw_failed = true;
        else if (r.status == decltype(r.status)::Full) std::this_thread::yield();
    }
    EXPECT_TRUE(saw_failed);
    pipe->stop();
    EXPECT_TRUE(pipe->failed());
    // The failed (3rd) sync's batch was appended but never reported durable.
    EXPECT_LT(pipe->durable(), sink.recs.size());
    EXPECT_EQ(pipe->durable(), sink.synced_upto.load());
    EXPECT_EQ(pipe->syncs(), 2u);
    const auto p = idx_payload(0);
    EXPECT_EQ(pipe->submit(1, p.data(), p.size()).status, decltype(pipe->submit(1, nullptr, 0).status)::Failed);
}

TEST(JournalPipeline, AppendFailureStopsAndOnlyEarlierBatchesAreDurable) {
    MemSink sink;
    sink.fail_append_at = 5;
    auto pipe = std::make_unique<JournalPipeline<MemSink, 16>>(sink);
    for (uint64_t i = 0; i < 10; ++i) {  // queue them before the thread starts so batching is deterministic
        const auto p = idx_payload(i);
        ASSERT_EQ(pipe->submit(1, p.data(), p.size()).ticket, i + 1);
    }
    pipe->start();
    pipe->stop();
    EXPECT_TRUE(pipe->failed());
    EXPECT_EQ(pipe->durable(), 0u);  // all 10 were one batch; its 5th append failed, so no sync, nothing durable
    EXPECT_EQ(sink.recs.size(), 4u);
    EXPECT_EQ(pipe->syncs(), 0u);
}

TEST(JournalPipeline, DestructorDrainsAndJoins) {
    MemSink sink;
    {
        JournalPipeline<MemSink, 64> pipe(sink);
        pipe.start();
        for (uint64_t i = 0; i < 50; ++i) {
            const auto p = idx_payload(i);
            ASSERT_EQ(pipe.submit(1, p.data(), p.size()).status, decltype(pipe.submit(1, nullptr, 0).status)::Queued);
        }
    }  // ~JournalPipeline -> stop(): must drain all 50 and join
    EXPECT_EQ(sink.recs.size(), 50u);
}

TEST(JournalPipeline, ConfigurableBatchSizeBoundsCommandsPerSync) {
    MemSink sink;
    auto pipe = std::make_unique<JournalPipeline<MemSink, 16>>(sink, 4);
    for (uint64_t i = 0; i < 10; ++i) {  // queued before start: batches are deterministic (4, 4, 2)
        const auto p = idx_payload(i);
        ASSERT_EQ(pipe->submit(1, p.data(), p.size()).ticket, i + 1);
    }
    pipe->start();
    pipe->stop();
    EXPECT_EQ(pipe->syncs(), 3u);
    EXPECT_EQ(pipe->durable(), 10u);
    EXPECT_EQ(sink.recs.size(), 10u);
}
