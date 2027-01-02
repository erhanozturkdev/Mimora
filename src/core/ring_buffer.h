#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <vector>

namespace mimora {

// Lock-free single-producer / single-consumer queue of samples.
// Memory is allocated once, in the constructor.
class RingBuffer {
public:
    explicit RingBuffer(std::size_t minCapacity) {
        std::size_t size = 1;
        while (size < minCapacity) size *= 2;
        data_.resize(size);
        mask_ = size - 1;
    }

    std::size_t capacity() const noexcept { return data_.size(); }

    // Safe from either side; the value is a snapshot.
    std::size_t size() const noexcept {
        const std::size_t read = read_.load(std::memory_order_acquire);
        const std::size_t write = write_.load(std::memory_order_acquire);
        return write - read;
    }

    // Producer side. Returns how many samples fitted; the rest are not written.
    std::size_t write(const float* samples, std::size_t count) noexcept {
        const std::size_t start = write_.load(std::memory_order_relaxed);
        const std::size_t used = start - read_.load(std::memory_order_acquire);
        count = std::min(count, capacity() - used);
        for (std::size_t i = 0; i < count; ++i) data_[(start + i) & mask_] = samples[i];
        write_.store(start + count, std::memory_order_release);
        return count;
    }

    // Consumer side. `offset` must be below a size() the consumer has already observed.
    float peek(std::size_t offset) const noexcept {
        return data_[(read_.load(std::memory_order_relaxed) + offset) & mask_];
    }

    // Consumer side. `count` must not exceed a size() the consumer has already observed.
    void consume(std::size_t count) noexcept {
        read_.store(read_.load(std::memory_order_relaxed) + count, std::memory_order_release);
    }

private:
    std::vector<float> data_;
    std::size_t mask_ = 0;
    // Free-running counters; separate cache lines so the two threads do not contend.
    alignas(64) std::atomic<std::size_t> write_{0};
    alignas(64) std::atomic<std::size_t> read_{0};
};

}  // namespace mimora
