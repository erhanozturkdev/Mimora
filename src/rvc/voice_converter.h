#pragma once

#include <atomic>
#include <random>
#include <vector>

#include "core/block_transform.h"
#include "core/noise_reducer.h"
#include "core/resampler.h"
#include "rvc/pitch_model.h"
#include "rvc/voice_model.h"

namespace mimora {

struct VoiceConverterOptions {
    // New audio per model run. Shorter is faster to respond but needs a faster computer.
    std::size_t blockFrames = 10;  // 10 ms each, even
    // Earlier audio the model sees again for context. More sounds better but costs time.
    std::size_t contextFrames = 120;  // 10 ms each, even
};

// Feeds a VoiceModel with a sliding window over live 48 kHz audio and joins the results without
// audible seams.
class VoiceConverter final : public BlockTransform {
public:
    // Without a `pitchModel`, detectF0 finds the pitch.
    explicit VoiceConverter(VoiceModel& model, VoiceConverterOptions options = {},
                            PitchModel* pitchModel = nullptr);

    void setSemitones(float semitones) noexcept { semitones_ = semitones; }

    // Brings the speaker to the pitch of the person the model was trained on, as far as the model
    // states it; setSemitones() then counts from there. Otherwise a voice that is used far from its
    // own pitch sounds like a machine.
    void setOriginalPitch(bool on) noexcept { originalPitch_ = on; }

    // The usual pitch of the speaker, 0 while unknown. Setting what was learned before saves the
    // first words from a guess.
    double fastestMs_ = 0.0;  // of one block, as measured by warmUp()
    float speakerHz() const noexcept { return speakerHz_; }
    void setSpeakerHz(float hz) noexcept { speakerHz_ = hz; }

    // Finds the pitch and the volume in a copy without the noise of the room. The model itself
    // still hears everything: it understands words in noise better than in cleaned audio.
    void setNoiseReduction(bool on) noexcept { reduceNoise_ = on; }

    // Runs the model on noise a few times, so that the first real block is not slow. Returns the
    // time of one run in milliseconds.
    double warmUp();
    bool wakeUp() override;  // lets the graphics card speed up after a rest

    std::size_t blockSize() const noexcept override { return block_; }
    std::size_t lookahead() const noexcept override { return kCrossfade + kSearch; }
    void reset() override;
    void transform(const float* input, float* output) override;

private:
    static constexpr std::size_t kFrame = 480;      // 10 ms at 48 kHz
    static constexpr std::size_t kCrossfade = 960;  // 20 ms
    static constexpr std::size_t kSearch = 960;     // 20 ms, one period of the deepest voice
    static constexpr std::size_t kTailFrames = 4;   // holds kCrossfade + kSearch
    static constexpr std::size_t kLeadFrames = 8;   // run-in of the synthesizer, discarded

    void shift(const float* input);
    void runModel();
    void followVolume();
    float pitchRatio(const std::vector<float>& f0);
    std::size_t findBestOffset(const float* region) const;

    VoiceModel& model_;
    PitchModel* const pitchModel_;
    const std::size_t block_;
    const std::size_t blockFrames_;
    const std::size_t frames_;
    const Resampler toModel_{48000, 16000};
    const Resampler fromModel_;
    std::atomic<float> semitones_{0.0f};
    std::atomic<bool> reduceNoise_{false};
    std::atomic<bool> originalPitch_{false};
    std::atomic<float> speakerHz_{0.0f};
    float framesSpoken_ = 0.0f;  // that decided speakerHz_

    std::mt19937 random_{1};
    std::vector<float> window_;  // 48 kHz input history
    NoiseReducer reducer_;
    std::vector<float> clean_;    // the same without noise, kFrame samples later
    std::vector<float> speech_;   // how likely each of its frames is speech
    std::vector<float> delayed_;  // the last frame of the input
    double usualIn_ = 0.0;        // average power of the speaker, and of the model at that time
    double usualOut_ = 0.0;
    double usualResult_ = 0.0;  // of the same after its volume was changed
    double framesHeard_ = 0.0;
    std::vector<float> noise_;  // moves along with the window, so overlaps get equal noise
    std::vector<float> window16k_;
    std::vector<float> clean16k_;
    std::vector<float> modelOutput_;
    std::vector<float> output48k_;
    std::vector<float> region_;  // newest kSearch + block + kCrossfade samples
    std::vector<float> tail_;    // end of the previous result, to fade out
};

// The shortest blocks that this computer can keep up with. A slower computer gets a longer delay
// instead of a voice that is cut to pieces.
VoiceConverterOptions fittingOptions(VoiceModel& model, PitchModel* pitchModel = nullptr);

}  // namespace mimora
