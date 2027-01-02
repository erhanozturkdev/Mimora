#pragma once

#include <array>
#include <cstddef>
#include <memory>

#include "core/audio_processor.h"

struct DenoiseState;

namespace mimora {

// Takes the noise of fans, keyboards and the street out of speech (RNNoise). 48 kHz only.
class NoiseReducer {
public:
    static constexpr std::size_t kFrame = 480;  // 10 ms; also the delay of the result

    NoiseReducer();
    ~NoiseReducer();

    void reset();

    // Reads and writes kFrame samples, which may be the same ones. Returns how likely somebody is
    // speaking, 0 to 1. Does not allocate.
    float process(const float* input, float* output) noexcept;

private:
    struct Destroy {
        void operator()(DenoiseState* state) const noexcept;
    };
    std::unique_ptr<DenoiseState, Destroy> state_;
};

// Reduces the noise before another effect.
class NoiseReducedProcessor final : public AudioProcessor {
public:
    // `effect` must outlive the run. Call it only while nothing is running.
    void setEffect(AudioProcessor& effect) { effect_ = &effect; }

    void prepare(unsigned sampleRate) override;
    void process(float* samples, std::size_t count) noexcept override;
    double latencyMs() const noexcept override;
    std::uint64_t dropouts() const noexcept override { return effect_ ? effect_->dropouts() : 0; }

private:
    AudioProcessor* effect_ = nullptr;
    NoiseReducer reducer_;
    std::array<float, NoiseReducer::kFrame> frame_{};  // new samples replace finished ones
    std::size_t at_ = 0;
};

}  // namespace mimora
