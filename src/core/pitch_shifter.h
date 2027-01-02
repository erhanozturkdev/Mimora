#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "core/audio_processor.h"

namespace mimora {

// Shifts the pitch of a voice by -12..+12 semitones without changing its speed. The amount can
// change at any time.
//
// Pitch and timbre move separately. The timbre (the resonances of the mouth) tells vowels apart, so
// it follows the pitch only a little; moving it all the way makes deep voices unintelligible.
// The voice is cut into grains of two periods, which are laid down closer together or further
// apart (TD-PSOLA). Everything is allocated in prepare().
class PitchShifter final : public AudioProcessor {
public:
    static constexpr float kMaxSemitones = 12.0f;

    PitchShifter();

    void setSemitones(float semitones) noexcept;

    void prepare(unsigned sampleRate) override;
    void process(float* samples, std::size_t count) noexcept override;
    double latencyMs() const noexcept override { return latencyMs_; }  // average

private:
    struct Grain {
        double source = 0.0;  // the centre, in input samples
        double age = 0.0;     // output samples since the centre; negative before it
        double half = 0.0;    // half the length, in output samples
        double speed = 1.0;
        float gain = 0.0f;  // 0 when not in use
    };

    void push(float sample) noexcept;
    float at(std::int64_t position) const noexcept;
    float read(double position, double speed) const noexcept;
    void findPeriod() noexcept;
    double findSource(double wanted, double latest) const noexcept;
    double findPulse(double near, double latest) const noexcept;
    void startGrain() noexcept;
    float keepLevel(float in, float out) noexcept;

    std::atomic<float> semitones_{0.0f};
    std::atomic<double> latencyMs_{0.0};

    std::vector<float> kernel_;   // one side of a windowed sinc
    std::vector<float> history_;  // written twice, so that any recent stretch is contiguous
    std::int64_t size_ = 0;
    std::int64_t now_ = 0;  // position of the newest sample

    // The same audio at a quarter of the rate, for finding the pitch.
    std::vector<float> coarse_;
    std::vector<float> scores_;
    std::int64_t coarseSize_ = 0;
    std::int64_t coarseNow_ = 0;
    float coarseSum_ = 0.0f;
    int coarseCount_ = 0;

    double rate_ = 48000.0;
    double delay_ = 0.0;
    double period_ = 0.0;
    bool voiced_ = false;
    double powerIn_ = 0.0;
    double powerOut_ = 0.0;
    double powerDecay_ = 0.0;
    double nextCentre_ = 0.0;
    double lastSource_ = -1.0;  // of the last voiced grain, or negative
    std::array<Grain, 16> grains_{};
};

}  // namespace mimora
