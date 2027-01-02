#pragma once

#include <array>
#include <cstddef>

namespace mimora {

// Keeps loud moments below full scale, where they would be cut off and crackle. Turns the sound
// down just before the peak arrives, and leaves everything quieter untouched.
class PeakLimiter {
public:
    static constexpr std::size_t kDelay = 48;  // samples; 1 ms at 48 kHz
    static constexpr float kCeiling = 0.891f;  // -1 dBFS

    void reset() noexcept { *this = PeakLimiter(); }
    void process(float* samples, std::size_t count) noexcept;

private:
    static constexpr std::size_t kWindow = kDelay + 1;

    std::array<float, kWindow> waiting_{};
    std::array<double, kWindow> reduced_{};  // how much to take away, for each waiting sample
    double sum_ = 0.0;
    double held_ = 0.0;
    std::size_t hold_ = 0;
    std::size_t next_ = 0;
};

}  // namespace mimora
