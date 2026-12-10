#include <gtest/gtest.h>

#include <cstdint>
#include <memory>
#include <thread>

#include "apex/concurrency/spsc_queue.hpp"

using apex::concurrency::SpscQueue;

TEST(SpscQueue, EmptyFullAndOrder) {
    SpscQueue<int, 8> q;
    int out = -1;
    EXPECT_FALSE(q.try_pop(out));
    for (int i = 0; i < 8; ++i) ASSERT_TRUE(q.try_push(i)) << i;
    EXPECT_FALSE(q.try_push(99));  // full
    EXPECT_EQ(q.size_approx(), 8u);
    for (int i = 0; i < 8; ++i) {
        ASSERT_TRUE(q.try_pop(out));
        EXPECT_EQ(out, i);
    }
    EXPECT_FALSE(q.try_pop(out));
    EXPECT_EQ(q.size_approx(), 0u);
}

TEST(SpscQueue, WrapAroundManyTimes) {
    SpscQueue<uint64_t, 4> q;
    uint64_t next_in = 0, next_out = 0, out = 0;
    for (int round = 0; round < 10000; ++round) {
        const int n = 1 + round % 4;  // 1..4 items per round, queue never exceeds capacity
        for (int i = 0; i < n; ++i) ASSERT_TRUE(q.try_push(next_in++));
        for (int i = 0; i < n; ++i) {
            ASSERT_TRUE(q.try_pop(out));
            ASSERT_EQ(out, next_out++);
        }
    }
}

TEST(SpscQueue, MoveOnlyType) {
    SpscQueue<std::unique_ptr<int>, 4> q;
    ASSERT_TRUE(q.try_push(std::make_unique<int>(7)));
    auto p = std::make_unique<int>(8);
    ASSERT_TRUE(q.try_push(p));
    EXPECT_EQ(p, nullptr);  // moved from on success
    std::unique_ptr<int> out;
    ASSERT_TRUE(q.try_pop(out));
    EXPECT_EQ(*out, 7);
    ASSERT_TRUE(q.try_pop(out));
    EXPECT_EQ(*out, 8);
}

TEST(SpscQueue, FullPushLeavesValueIntact) {
    SpscQueue<std::unique_ptr<int>, 2> q;
    ASSERT_TRUE(q.try_push(std::make_unique<int>(1)));
    ASSERT_TRUE(q.try_push(std::make_unique<int>(2)));
    auto p = std::make_unique<int>(3);
    EXPECT_FALSE(q.try_push(p));
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(*p, 3);
}

TEST(SpscQueue, TwoThreadStressPreservesOrderAndSum) {
    constexpr uint64_t kItems = 1'000'000;
    SpscQueue<uint64_t, 1024> q;
    uint64_t consumed = 0, sum = 0;
    bool in_order = true;

    std::thread consumer([&] {
        uint64_t v = 0, expect = 0;
        while (consumed < kItems) {
            if (q.try_pop(v)) {
                if (v != expect) in_order = false;
                ++expect;
                sum += v;
                ++consumed;
            } else {
                std::this_thread::yield();
            }
        }
    });
    for (uint64_t i = 0; i < kItems;) {
        if (q.try_push(i)) ++i;
        else std::this_thread::yield();
    }
    consumer.join();
    EXPECT_TRUE(in_order);
    EXPECT_EQ(consumed, kItems);
    EXPECT_EQ(sum, kItems * (kItems - 1) / 2);
}
