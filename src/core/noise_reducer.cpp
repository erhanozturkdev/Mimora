#include "core/noise_reducer.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

extern "C" {
#include "third_party/rnnoise/rnnoise.h"
}

namespace mimora {
namespace {

constexpr float kFullScale = 32768.0f;  // the network knows 16-bit samples

}  // namespace

void NoiseReducer::Destroy::operator()(DenoiseState* state) const noexcept {
    rnnoise_destroy(state);
}

NoiseReducer::NoiseReducer() { reset(); }
NoiseReducer::~NoiseReducer() = default;

void NoiseReducer::reset() { state_.reset(rnnoise_create(nullptr)); }

float NoiseReducer::process(const float* input, float* output) noexcept {
    std::array<float, kFrame> scaled;
    for (std::size_t i = 0; i < kFrame; ++i) scaled[i] = input[i] * kFullScale;
    const float speech = rnnoise_process_frame(state_.get(), scaled.data(), scaled.data());
    for (std::size_t i = 0; i < kFrame; ++i) output[i] = scaled[i] / kFullScale;
    return speech;
}

void NoiseReducedProcessor::prepare(unsigned sampleRate) {
    if (sampleRate != 48000) throw std::invalid_argument("NoiseReducedProcessor: not 48 kHz");
    reducer_.reset();
    frame_.fill(0.0f);
    at_ = 0;
    if (effect_) effect_->prepare(sampleRate);
}

void NoiseReducedProcessor::process(float* samples, std::size_t count) noexcept {
    for (std::size_t i = 0; i < count; ++i) {
        std::swap(samples[i], frame_[at_]);
        if (++at_ == frame_.size()) {
            reducer_.process(frame_.data(), frame_.data());
            at_ = 0;
        }
    }
    if (effect_) effect_->process(samples, count);
}

double NoiseReducedProcessor::latencyMs() const noexcept {
    constexpr double kOwn = 2.0 * 1000.0 * NoiseReducer::kFrame / 48000.0;
    return kOwn + (effect_ ? effect_->latencyMs() : 0.0);
}

}  // namespace mimora
