#include "core/resampler.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace mimora {

Resampler::Resampler(unsigned inputRate, unsigned outputRate) {
    const unsigned divisor = std::gcd(inputRate, outputRate);
    up_ = outputRate / divisor;
    down_ = inputRate / divisor;

    constexpr double kPi = 3.14159265358979323846;
    constexpr double kZeroCrossings = 16.0;
    // Cutoff relative to the input rate, a little below the lower Nyquist limit.
    const double cutoff = 0.5 * 0.92 * std::min(1.0, static_cast<double>(up_) / down_);
    halfWidth_ = static_cast<std::size_t>(std::ceil(kZeroCrossings / (2.0 * cutoff)));

    const std::size_t width = 2 * halfWidth_;
    taps_.resize(up_ * width);
    for (std::size_t phase = 0; phase < up_; ++phase) {
        float* row = taps_.data() + phase * width;
        double sum = 0.0;
        for (std::size_t i = 0; i < width; ++i) {
            const double x = static_cast<double>(i) - static_cast<double>(halfWidth_ - 1) -
                             static_cast<double>(phase) / static_cast<double>(up_);
            const double arg = 2.0 * kPi * cutoff * x;
            const double sinc = std::fabs(arg) < 1e-9 ? 1.0 : std::sin(arg) / arg;
            const double window = 0.5 + 0.5 * std::cos(kPi * x / static_cast<double>(halfWidth_));
            row[i] = static_cast<float>(sinc * window);
            sum += sinc * window;
        }
        for (std::size_t i = 0; i < width; ++i) row[i] = static_cast<float>(row[i] / sum);
    }
}

void Resampler::process(const float* input, std::size_t count, std::vector<float>& output) const {
    output.resize(outputSize(count));
    if (up_ == down_) {
        std::copy_n(input, count, output.begin());
        return;
    }
    const std::size_t width = 2 * halfWidth_;
    const auto size = static_cast<std::ptrdiff_t>(count);
    for (std::size_t n = 0; n < output.size(); ++n) {
        const std::size_t position = n * down_;
        const float* row = taps_.data() + (position % up_) * width;
        const std::ptrdiff_t first = static_cast<std::ptrdiff_t>(position / up_) -
                                     static_cast<std::ptrdiff_t>(halfWidth_) + 1;
        const std::ptrdiff_t begin = std::max<std::ptrdiff_t>(0, -first);
        const std::ptrdiff_t end =
            std::min<std::ptrdiff_t>(static_cast<std::ptrdiff_t>(width), size - first);
        float sum = 0.0f;
        for (std::ptrdiff_t i = begin; i < end; ++i) sum += row[i] * input[first + i];
        output[n] = sum;
    }
}

}  // namespace mimora
