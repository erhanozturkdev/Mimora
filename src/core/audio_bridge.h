#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "core/ring_buffer.h"

namespace mimora {

// Carries mono audio from a capture device to a playback device.
//
// The two devices run on separate clocks. Even a 100 ppm difference moves the queue by ~60 ms over
// 10 minutes, which would end in a dropout or in growing latency. The bridge therefore reads the
// queue at a very slightly adjusted speed (at most +/-0.5 %) to hold it at the target level.
//
// push() belongs to the capture thread and pull() to the playback thread. Neither allocates, locks
// nor throws.
class AudioBridge {
public:
    struct Stats {
        std::uint64_t underruns = 0;  // playback needed audio that had not arrived
        std::uint64_t overruns = 0;   // capture had no room to write
        std::uint64_t resyncs = 0;    // queue grew far too long and was cut back
        double averageFill = 0.0;     // smoothed queue length, in samples
    };

    AudioBridge(unsigned sampleRate, std::size_t targetFill);

    // Smallest safe target. Playback removes a whole output period at once, and as the two clocks
    // slide past each other a whole input period can be missing at that moment.
    static constexpr std::size_t safeTarget(std::size_t inputPeriod, std::size_t outputPeriod,
                                            std::size_t safety) noexcept {
        return inputPeriod + outputPeriod + safety;
    }

    void push(const float* input, std::size_t count) noexcept;
    void pull(float* output, std::size_t count) noexcept;

    Stats stats() const noexcept;
    std::size_t targetFill() const noexcept { return target_; }

private:
    double updateSpeed(std::size_t fill, std::size_t count) noexcept;
    float interpolate() const noexcept;

    const double sampleRate_;
    const std::size_t target_;
    const std::size_t maxFill_;
    RingBuffer ring_;

    // Playback thread only.
    bool primed_ = false;
    double smoothedFill_;
    double phase_ = 0.0;
    std::array<float, 4> history_{};

    std::atomic<std::uint64_t> underruns_{0};
    std::atomic<std::uint64_t> overruns_{0};
    std::atomic<std::uint64_t> resyncs_{0};
    std::atomic<double> publishedFill_;
};

}  // namespace mimora
