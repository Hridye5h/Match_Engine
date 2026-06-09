#include <gtest/gtest.h>

#include <cstddef>
#include <thread>
#include <vector>

#include <matchengine/SpscRing.hpp>

using namespace matchengine;

TEST(SpscRing, PushThenPopReturnsSameItem) {
    SpscRing<int> ring(8);
    int x = 0;
    EXPECT_FALSE(ring.try_pop(x));        // starts empty
    EXPECT_TRUE(ring.try_push(42));
    EXPECT_TRUE(ring.try_pop(x));
    EXPECT_EQ(x, 42);
    EXPECT_FALSE(ring.try_pop(x));        // empty again
}

TEST(SpscRing, FullAtCapacityMinusOne) {
    SpscRing<int> ring(4);                // 4 slots -> 3 usable (one kept empty)
    EXPECT_TRUE(ring.try_push(1));
    EXPECT_TRUE(ring.try_push(2));
    EXPECT_TRUE(ring.try_push(3));
    EXPECT_FALSE(ring.try_push(4));       // full

    int x = 0;
    EXPECT_TRUE(ring.try_pop(x));
    EXPECT_EQ(x, 1);
    EXPECT_TRUE(ring.try_push(4));        // space freed up
}

TEST(SpscRing, FifoPreservedAcrossWraparound) {
    SpscRing<int> ring(4);
    int x = 0;
    for (int round = 0; round < 100; ++round) {   // indices wrap many times
        EXPECT_TRUE(ring.try_push(round));
        EXPECT_TRUE(ring.try_pop(x));
        EXPECT_EQ(x, round);
    }
}

TEST(SpscRing, TwoThreadsTransferEveryItemInOrder) {
    constexpr int N = 200000;
    SpscRing<int> ring(1024);             // small ring -> heavy wraparound + contention
    std::vector<int> received;
    received.reserve(N);

    std::thread consumer([&] {
        int v = 0;
        int count = 0;
        while (count < N) {
            if (ring.try_pop(v)) {
                received.push_back(v);
                ++count;
            }
        }
    });

    for (int i = 0; i < N; ++i) {
        while (!ring.try_push(i)) {
            // spin until the consumer frees a slot
        }
    }
    consumer.join();

    // Every item arrived exactly once, in FIFO order — no loss, no duplication.
    ASSERT_EQ(received.size(), static_cast<std::size_t>(N));
    bool in_order = true;
    for (int i = 0; i < N; ++i) {
        if (received[static_cast<std::size_t>(i)] != i) {
            in_order = false;
            break;
        }
    }
    EXPECT_TRUE(in_order);
}
