#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace mimora {

struct OneEuroOptions {
    float minCutoff = 1.5f;         // Hz; lower holds a still value steadier
    float beta = 0.5f;              // how fast the cutoff rises with speed; higher lags less
    float derivativeCutoff = 1.0f;  // Hz
};

// The One Euro filter (Casiez, Roussel and Vogel, 2012): smooths a value that hardly moves and
// follows one that moves fast. Time is given by the caller, so uneven frame times are fine.
class OneEuroFilter {
public:
    explicit OneEuroFilter(OneEuroOptions options = {}) noexcept : options_(options) {}

    // `seconds` have passed since the last call; without time the value stays as it was.
    float operator()(float value, float seconds) noexcept {
        if (!std::isfinite(value)) return value_;
        if (!started_) {
            started_ = true;
            speed_ = 0.0f;
            return value_ = value;
        }
        if (!(seconds > 0.0f)) return value_;
        const float speed = (value - value_) / seconds;
        speed_ += share(options_.derivativeCutoff, seconds) * (speed - speed_);
        const float cutoff = options_.minCutoff + options_.beta * std::abs(speed_);
        return value_ += share(cutoff, seconds) * (value - value_);
    }

    void reset() noexcept { started_ = false; }

private:
    static float share(float cutoff, float seconds) noexcept {
        const float r = 6.2831853f * cutoff * seconds;
        return r / (r + 1.0f);
    }

    OneEuroOptions options_;
    bool started_ = false;
    float value_ = 0.0f;
    float speed_ = 0.0f;
};

// The same filter for several values that belong together, such as all blendshape weights.
template <std::size_t N>
class OneEuroFilters {
public:
    explicit OneEuroFilters(OneEuroOptions options = {}) noexcept {
        filters_.fill(OneEuroFilter(options));
    }

    void apply(std::array<float, N>& values, float seconds) noexcept {
        for (std::size_t i = 0; i < N; ++i) values[i] = filters_[i](values[i], seconds);
    }

    void reset() noexcept {
        for (OneEuroFilter& filter : filters_) filter.reset();
    }

private:
    std::array<OneEuroFilter, N> filters_;
};

}  // namespace mimora
