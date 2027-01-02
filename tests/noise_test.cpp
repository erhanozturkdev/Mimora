// Noise around the speaker: what is left of it, and what it does to a changed voice.
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "allocation_counter.h"
#include "core/noise_reducer.h"
#include "rvc/voice_converter.h"
#include "signal.h"

using namespace mimora;
using namespace signal_test;

namespace {

constexpr unsigned kRate = 48000;

double level(const float* x, std::size_t count) {
    double sum = 0.0;
    for (std::size_t i = 0; i < count; ++i) sum += static_cast<double>(x[i]) * x[i];
    return 10.0 * std::log10(sum / static_cast<double>(count) + 1e-12);
}

// The deep rushing of a fan.
std::vector<float> fan(std::size_t count, float volume) {
    std::mt19937 random(2);
    std::normal_distribution<float> normal;
    std::vector<float> result(count);
    float low = 0.0f;
    for (float& sample : result) {
        low += 0.02f * (normal(random) - low);
        sample = low * 10.0f * volume;
    }
    return result;
}

// Answers everything equally loudly, as real voice models nearly do.
class LoudModel final : public VoiceModel {
public:
    unsigned sampleRate() const noexcept override { return kRate; }
    void synthesize(const std::vector<float>&, const std::vector<float>& f0,
                    const std::vector<float>&, std::size_t skip,
                    std::vector<float>& output) override {
        output = sine(200, kRate, (f0.size() - skip) * 480, 0.3);
    }
};

std::vector<float> convert(VoiceConverter& converter, const std::vector<float>& input) {
    std::vector<float> output(input.size());
    for (std::size_t i = 0; i + converter.blockSize() <= input.size(); i += converter.blockSize()) {
        converter.transform(input.data() + i, output.data() + i);
    }
    return output;
}

}  // namespace

TEST(Noise, IsMostlyGoneFromAPause) {
    NoiseReducedProcessor processor;
    PassthroughProcessor nothing;
    processor.setEffect(nothing);
    processor.prepare(kRate);
    const auto input = fan(4 * kRate, 0.02f);
    auto audio = input;
    // Blocks of any size, as audio devices ask for them.
    AllocationCounter::count = 0;
    AllocationCounter::counting = true;
    std::size_t done = 0;
    for (std::size_t size = 1; done < audio.size(); size = size * 7 % 1013) {
        const std::size_t count = std::min(size, audio.size() - done);
        processor.process(audio.data() + done, count);
        done += count;
    }
    AllocationCounter::counting = false;
    EXPECT_EQ(AllocationCounter::count, 0);
    EXPECT_LT(level(audio.data() + 2 * kRate, 2 * kRate),
              level(input.data() + 2 * kRate, 2 * kRate) - 15.0);
}

TEST(Noise, ReductionReportsItsDelay) {
    // A tone comes through at first, long enough to see where it begins.
    NoiseReducer reducer;
    std::vector<float> audio(10 * NoiseReducer::kFrame, 0.0f);
    const auto tone = sine(300, kRate, 5 * NoiseReducer::kFrame);
    std::copy(tone.begin(), tone.end(), audio.begin() + 5 * NoiseReducer::kFrame);
    for (std::size_t i = 0; i < audio.size(); i += NoiseReducer::kFrame) {
        reducer.process(audio.data() + i, audio.data() + i);
    }
    EXPECT_LT(level(audio.data(), 6 * NoiseReducer::kFrame), -50.0);
    EXPECT_GT(level(audio.data() + 6 * NoiseReducer::kFrame, 3 * NoiseReducer::kFrame), -40.0);

    NoiseReducedProcessor processor;
    EXPECT_DOUBLE_EQ(processor.latencyMs(), 20.0);  // one frame to fill, one inside
}

TEST(Noise, DoesNotMakeAVoiceModelBabble) {
    LoudModel model;
    VoiceConverter converter(model);
    converter.setNoiseReduction(true);
    const auto output = convert(converter, fan(4 * kRate, 0.02f));
    EXPECT_LT(level(output.data() + 2 * kRate, 2 * kRate), -45.0);
}

TEST(Noise, AVoiceModelIsQuietWhenTheSpeakerIs) {
    LoudModel model;
    VoiceConverter converter(model);
    auto input = sine(150, kRate, 9 * kRate, 0.3);
    // The middle third is 20 dB lower.
    for (std::size_t i = 3 * kRate; i < 6 * kRate; ++i) input[i] *= 0.1f;
    const auto output = convert(converter, input);
    const double loud = level(output.data() + 2 * kRate, kRate / 2);
    const double quiet = level(output.data() + 5 * kRate, kRate / 2);
    const double again = level(output.data() + 8 * kRate, kRate / 2);
    EXPECT_NEAR(loud, level(sine(200, kRate, kRate, 0.3).data(), kRate), 1.0);  // as the model does
    EXPECT_NEAR(loud - quiet, 15.0, 2.0);
    EXPECT_NEAR(again, loud, 1.5);
}
