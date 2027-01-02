#include "core/ring_buffer.h"

#include <gtest/gtest.h>

#include <thread>

using mimora::RingBuffer;

TEST(RingBuffer, RejectsWhatDoesNotFit) {
    RingBuffer ring(4);
    const float samples[] = {1, 2, 3, 4, 5};
    EXPECT_EQ(ring.write(samples, 5), 4u);
    EXPECT_EQ(ring.write(samples, 1), 0u);
    ring.consume(2);
    EXPECT_EQ(ring.write(samples, 5), 2u);
    EXPECT_EQ(ring.peek(0), 3.0f);
    EXPECT_EQ(ring.peek(3), 2.0f);
}

TEST(RingBuffer, KeepsOrderAcrossThreads) {
    constexpr int kTotal = 1'000'000;
    RingBuffer ring(1024);
    std::thread producer([&] {
        for (int i = 0; i < kTotal;) {
            const float value = static_cast<float>(i);
            if (ring.write(&value, 1) == 1) {
                ++i;
            } else {
                std::this_thread::yield();
            }
        }
    });
    int errors = 0;
    for (int expected = 0; expected < kTotal;) {
        const std::size_t available = ring.size();
        if (available == 0) std::this_thread::yield();
        for (std::size_t i = 0; i < available; ++i) {
            if (ring.peek(i) != static_cast<float>(expected++)) ++errors;
        }
        ring.consume(available);
    }
    producer.join();
    EXPECT_EQ(errors, 0);
}
