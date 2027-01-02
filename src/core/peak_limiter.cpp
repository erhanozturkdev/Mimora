#include "core/peak_limiter.h"

#include <algorithm>
#include <cmath>

namespace mimora {
namespace {

constexpr double kRelease = 0.0004;  // per sample; about 50 ms

}  // namespace

void PeakLimiter::process(float* samples, std::size_t count) noexcept {
    for (std::size_t n = 0; n < count; ++n) {
        const float level = std::fabs(samples[n]);
        if (level > kCeiling) {
            held_ = std::max(held_, 1.0 - static_cast<double>(kCeiling) / level);
            hold_ = kWindow;
        } else if (hold_ > 0) {
            --hold_;
        } else {
            held_ = held_ < 1e-6 ? 0.0 : held_ * (1.0 - kRelease);
        }
        // Every value in the window is enough for the sample that leaves it, so their mean is too.
        sum_ += held_ - reduced_[next_];
        reduced_[next_] = held_;
        waiting_[next_] = samples[n];
        next_ = (next_ + 1) % kWindow;
        if (held_ == 0.0 && sum_ < 1e-9) sum_ = 0.0;  // no rounding stays behind
        const double gain = 1.0 - sum_ / static_cast<double>(kWindow);
        samples[n] = std::clamp(static_cast<float>(waiting_[next_] * gain), -kCeiling, kCeiling);
    }
}

}  // namespace mimora
