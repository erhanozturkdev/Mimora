#pragma once

#include <cstddef>
#include <vector>

namespace mimora {

// Converts a whole buffer between two sample rates with a windowed-sinc filter. Zero delay: output
// sample 0 lines up with input sample 0. Audio outside the buffer is treated as silence.
class Resampler {
public:
    Resampler(unsigned inputRate, unsigned outputRate);

    std::size_t outputSize(std::size_t inputSize) const noexcept { return inputSize * up_ / down_; }
    void process(const float* input, std::size_t count, std::vector<float>& output) const;

private:
    std::size_t up_;
    std::size_t down_;
    std::size_t halfWidth_;
    std::vector<float> taps_;  // up_ rows of 2 * halfWidth_ coefficients
};

}  // namespace mimora
