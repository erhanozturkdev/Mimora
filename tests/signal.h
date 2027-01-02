#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

// Small signal helpers shared by the tests.
namespace signal_test {

inline constexpr double kPi = 3.14159265358979323846;

inline std::vector<float> sine(double hz, double rate, std::size_t count, double volume = 0.5) {
    std::vector<float> result(count);
    for (std::size_t i = 0; i < count; ++i) {
        result[i] =
            static_cast<float>(volume * std::sin(2 * kPi * hz * static_cast<double>(i) / rate));
    }
    return result;
}

// Strength of one frequency in a signal; equals the amplitude for a pure sine.
inline double toneLevel(const float* x, std::size_t count, double hz, double rate) {
    double re = 0.0, im = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        const double window =
            1.0 - std::cos(2 * kPi * static_cast<double>(i) / static_cast<double>(count));
        const double phase = 2 * kPi * hz * static_cast<double>(i) / rate;
        re += window * x[i] * std::cos(phase);
        im += window * x[i] * std::sin(phase);
    }
    return 2.0 * std::hypot(re, im) / static_cast<double>(count);
}

inline double largestStep(const float* x, std::size_t count) {
    double largest = 0.0;
    for (std::size_t i = 1; i < count; ++i) {
        largest = std::max(largest, std::fabs(static_cast<double>(x[i]) - x[i - 1]));
    }
    return largest;
}

}  // namespace signal_test
