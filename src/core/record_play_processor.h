#pragma once

#include <atomic>
#include <cstddef>
#include <vector>

#include "core/audio_processor.h"

namespace mimora {

// Lets people hear themselves the way others would: first records the result of another effect in
// silence, then plays it back. Doing both at once would feed the speakers into the microphone.
class RecordPlayProcessor final : public AudioProcessor {
public:
    enum class Phase { Recording, Playing, Finished };

    explicit RecordPlayProcessor(double longestSeconds) : seconds_(longestSeconds) {}

    // `effect` must outlive the run. Call it only while nothing is running.
    void setEffect(AudioProcessor& effect) { effect_ = &effect; }

    void prepare(unsigned sampleRate) override;
    void process(float* samples, std::size_t count) noexcept override;
    double latencyMs() const noexcept override { return effect_ ? effect_->latencyMs() : 0.0; }
    std::uint64_t dropouts() const noexcept override { return effect_ ? effect_->dropouts() : 0; }

    // Ends the recording and plays it. What is still on its way through the effect comes along.
    // Without this the recording ends after the longest time. Safe to call from any thread.
    void finishRecording() noexcept { finishing_ = true; }

    // Safe to call from any thread.
    Phase phase() const noexcept { return phase_; }

private:
    const double seconds_;
    AudioProcessor* effect_ = nullptr;
    std::vector<float> recording_;
    double rate_ = 48000.0;
    std::size_t position_ = 0;
    std::size_t end_ = 0;  // of the recording
    bool ending_ = false;
    std::atomic<bool> finishing_{false};
    std::atomic<Phase> phase_{Phase::Recording};
};

}  // namespace mimora
