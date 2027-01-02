#pragma once

#include <cstddef>

namespace mimora {

// Slow processing that works on fixed-size blocks, such as a neural network. 48 kHz mono.
class BlockTransform {
public:
    virtual ~BlockTransform() = default;

    virtual std::size_t blockSize() const noexcept = 0;

    // Samples of delay inside transform(), not counting the block itself or the computation time.
    virtual std::size_t lookahead() const noexcept = 0;

    // Forgets earlier audio.
    virtual void reset() = 0;
    // Called before the audio starts, on the thread that will run transform(). May take a second,
    // and then returns true.
    virtual bool wakeUp() { return false; }

    // Reads and writes blockSize() samples. May allocate and may be slow; may throw.
    virtual void transform(const float* input, float* output) = 0;
};

}  // namespace mimora
