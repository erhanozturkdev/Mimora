#include "core/audio_bridge.h"

#include <algorithm>
#include <cmath>

namespace mimora {
namespace {

// Together these make a critically damped loop: it settles in a few seconds without oscillating.
constexpr double kSmoothingSeconds = 0.5;
constexpr double kCorrectionSeconds = 2.0;
constexpr double kMaxCorrection = 0.005;  // under 9 cents, not audible as a pitch change

}  // namespace

AudioBridge::AudioBridge(unsigned sampleRate, std::size_t targetFill)
    : sampleRate_(sampleRate),
      target_(std::max<std::size_t>(targetFill, 1)),
      maxFill_(2 * target_ + sampleRate / 50),
      ring_(2 * maxFill_ + sampleRate / 2),
      smoothedFill_(static_cast<double>(target_)),
      publishedFill_(0.0) {}

void AudioBridge::push(const float* input, std::size_t count) noexcept {
    if (ring_.write(input, count) < count) overruns_.fetch_add(1, std::memory_order_relaxed);
}

double AudioBridge::updateSpeed(std::size_t fill, std::size_t count) noexcept {
    const double alpha =
        std::min(1.0, static_cast<double>(count) / (kSmoothingSeconds * sampleRate_));
    smoothedFill_ += alpha * (static_cast<double>(fill) - smoothedFill_);
    publishedFill_.store(smoothedFill_, std::memory_order_relaxed);

    const double error = smoothedFill_ - static_cast<double>(target_);
    const double correction = error / (kCorrectionSeconds * sampleRate_);
    return 1.0 + std::clamp(correction, -kMaxCorrection, kMaxCorrection);
}

// Cubic Hermite interpolation between history_[1] and history_[2].
float AudioBridge::interpolate() const noexcept {
    const auto t = static_cast<float>(phase_);
    const float a = history_[0], b = history_[1], c = history_[2], d = history_[3];
    const float c1 = 0.5f * (c - a);
    const float c2 = a - 2.5f * b + 2.0f * c - 0.5f * d;
    const float c3 = 0.5f * (d - a) + 1.5f * (b - c);
    return ((c3 * t + c2) * t + c1) * t + b;
}

void AudioBridge::pull(float* output, std::size_t count) noexcept {
    std::size_t available = ring_.size();

    const bool tooLong = primed_ && available > maxFill_;
    if (tooLong) resyncs_.fetch_add(1, std::memory_order_relaxed);

    if (!primed_ && available < target_) {
        std::fill_n(output, count, 0.0f);
        return;
    }
    if (!primed_ || tooLong) {
        // Start from exactly the target level so that no stale audio adds latency.
        ring_.consume(available - target_);
        available = target_;
        smoothedFill_ = static_cast<double>(target_);
        primed_ = true;
    }

    const double speed = updateSpeed(available, count);
    std::size_t used = 0;
    for (std::size_t i = 0; i < count; ++i) {
        output[i] = interpolate();
        phase_ += speed;
        while (phase_ >= 1.0) {
            if (used == available) {
                std::fill(output + i + 1, output + count, 0.0f);
                ring_.consume(used);
                history_.fill(0.0f);
                phase_ = 0.0;
                primed_ = false;
                underruns_.fetch_add(1, std::memory_order_relaxed);
                return;
            }
            history_ = {history_[1], history_[2], history_[3], ring_.peek(used++)};
            phase_ -= 1.0;
        }
    }
    ring_.consume(used);
}

AudioBridge::Stats AudioBridge::stats() const noexcept {
    Stats s;
    s.underruns = underruns_.load(std::memory_order_relaxed);
    s.overruns = overruns_.load(std::memory_order_relaxed);
    s.resyncs = resyncs_.load(std::memory_order_relaxed);
    s.averageFill = publishedFill_.load(std::memory_order_relaxed);
    return s;
}

}  // namespace mimora
