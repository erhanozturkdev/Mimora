#include "core/record_play_processor.h"

#include <algorithm>

namespace mimora {

void RecordPlayProcessor::prepare(unsigned sampleRate) {
    if (effect_) effect_->prepare(sampleRate);
    recording_.assign(static_cast<std::size_t>(seconds_ * sampleRate), 0.0f);
    rate_ = sampleRate;
    position_ = 0;
    end_ = recording_.size();
    ending_ = false;
    finishing_ = false;
    phase_ = Phase::Recording;
}

void RecordPlayProcessor::process(float* samples, std::size_t count) noexcept {
    if (phase_ == Phase::Recording) {
        if (finishing_ && !ending_) {
            ending_ = true;
            const auto late = static_cast<std::size_t>(latencyMs() * rate_ / 1000.0);
            end_ = std::min(end_, position_ + late);
        }
        if (effect_) effect_->process(samples, count);
        const std::size_t n = std::min(count, end_ - position_);
        std::copy_n(samples, n, recording_.data() + position_);
        std::fill_n(samples, count, 0.0f);
        position_ += n;
        if (position_ == end_) {
            position_ = 0;
            phase_ = Phase::Playing;
        }
        return;
    }
    const std::size_t n = phase_ == Phase::Playing ? std::min(count, end_ - position_) : 0;
    std::copy_n(recording_.data() + position_, n, samples);
    std::fill(samples + n, samples + count, 0.0f);
    position_ += n;
    if (position_ == end_) phase_ = Phase::Finished;
}

}  // namespace mimora
