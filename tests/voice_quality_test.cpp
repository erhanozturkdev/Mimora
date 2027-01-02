// What a listener would call a cracking or broken voice. The signals are less friendly than in the
// other tests: rough voices, a model that starts anywhere in the wave, blocks that come late.
#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <numeric>
#include <random>
#include <thread>
#include <utility>
#include <vector>

#include "core/async_block_processor.h"
#include "core/f0_detector.h"
#include "core/pitch_shifter.h"
#include "rvc/voice_converter.h"
#include "signal.h"

using namespace mimora;
using namespace signal_test;
using namespace std::chrono_literals;

namespace {

constexpr unsigned kRate = 48000;

// Behaves like the vocoder of RVC: harmonics of the requested pitch, starting anywhere in the wave
// on every run, and noise where there is no pitch.
class VocoderStandIn final : public VoiceModel {
public:
    std::vector<float> pitch;  // of the last run
    std::chrono::milliseconds perRun{0};
    int slowRuns = 0;  // the first ones take 200 ms, like those of a sleeping graphics card
    float ownPitch = 0.0f;
    int runs = 0;

    unsigned sampleRate() const noexcept override { return kRate; }
    float pitchHz() const noexcept override { return ownPitch; }
    void synthesize(const std::vector<float>&, const std::vector<float>& f0,
                    const std::vector<float>&, std::size_t skip,
                    std::vector<float>& output) override {
        std::this_thread::sleep_for(runs < slowRuns ? std::chrono::milliseconds(200) : perRun);
        pitch = f0;
        ++runs;
        output.clear();
        std::normal_distribution<float> normal(0.0f, 0.1f);
        double phase = std::uniform_real_distribution<>(0.0, 1.0)(random_);
        for (std::size_t frame = skip; frame < f0.size(); ++frame) {
            for (int i = 0; i < 480; ++i) {
                phase += f0[frame] / kRate;
                double sum = 0.0;
                for (int harmonic = 1; harmonic <= 8; ++harmonic) {
                    sum += std::sin(2 * kPi * harmonic * phase) / harmonic;
                }
                output.push_back(f0[frame] > 0.0f ? static_cast<float>(0.25 * sum)
                                                  : normal(random_));
            }
        }
    }

private:
    std::mt19937 random_{3};
};

// A rough voice: a resonance on the second harmonic, every other period weaker (as in a creaky
// voice), gliding pitch and noise from the breath and the room. `pitch` receives the true value for
// every sample.
std::vector<float> roughVoice(double hz, double noise, unsigned rate, std::size_t count,
                              std::vector<double>& pitch) {
    std::mt19937 random(5);
    std::normal_distribution<double> breath(0.0, noise);
    std::vector<float> result(count);
    double phase = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        const double seconds = static_cast<double>(i) / rate;
        const double now = hz * (1.0 + 0.12 * std::sin(2 * kPi * 0.7 * seconds));
        phase += now / rate;
        const double weaker = 1.0 - 0.15 * (0.5 - 0.5 * std::cos(kPi * phase));
        const double sound =
            0.10 * std::sin(2 * kPi * phase) + 0.30 * std::sin(4 * kPi * phase + 0.5) +
            0.10 * std::sin(6 * kPi * phase + 1.0) + 0.06 * std::sin(8 * kPi * phase + 2.0);
        result[i] = static_cast<float>(weaker * sound + breath(random));
        pitch.push_back(now);
    }
    return result;
}

std::vector<float> convert(BlockTransform& transform, const std::vector<float>& input) {
    std::vector<float> output(input.size());
    const std::size_t block = transform.blockSize();
    for (std::size_t i = 0; i + block <= input.size(); i += block) {
        transform.transform(input.data() + i, output.data() + i);
    }
    return output;
}

double power(const float* x, std::size_t count) {
    double sum = 0.0;
    for (std::size_t i = 0; i < count; ++i) sum += static_cast<double>(x[i]) * x[i];
    return sum / static_cast<double>(count);
}

}  // namespace

// The pitch of the speaker and the semitones added to it.
class JoinedParts : public testing::TestWithParam<std::pair<double, float>> {};

// Every 100 ms a new part of the voice begins. When the waves do not line up there, the voice
// sounds doubled and rough. A man's voice reaches 50 Hz when it is lowered by an octave.
TEST_P(JoinedParts, LineUpAtEveryPitch) {
    const auto [hz, semitones] = GetParam();
    VocoderStandIn model;
    VoiceConverter converter(model);
    converter.setSemitones(semitones);
    std::vector<float> input(6 * kRate, 0.0f);
    for (int harmonic = 1; harmonic <= 15; ++harmonic) {
        const auto part = sine(hz * harmonic, kRate, input.size(), 0.2 / harmonic);
        for (std::size_t i = 0; i < input.size(); ++i) input[i] += part[i];
    }
    const auto output = convert(converter, input);

    const double result = std::clamp(hz * std::exp2(semitones / 12.0), 50.0, 1100.0);
    const auto period = static_cast<std::size_t>(std::lround(kRate / result));
    const std::size_t block = converter.blockSize();
    double worst = 0.0;
    for (std::size_t join = 2 * kRate; join + block <= output.size(); join += block) {
        // Around the join, every period has to look like the one before.
        double change = 0.0, sum = 1e-9;
        for (std::size_t i = join; i < join + 960 + period; ++i) {
            change += std::pow(output[i] - output[i - period], 2);
            sum += std::pow(output[i], 2);
        }
        worst = std::max(worst, change / sum);
    }
    EXPECT_LT(worst, 0.1);
}

INSTANTIATE_TEST_SUITE_P(Voices, JoinedParts,
                         testing::Values(std::pair{90.0, -12.0f}, std::pair{100.0, -12.0f},
                                         std::pair{100.0, -8.0f}, std::pair{120.0, -12.0f},
                                         std::pair{120.0, 0.0f}, std::pair{120.0, 12.0f},
                                         std::pair{220.0, -12.0f}, std::pair{220.0, 12.0f}));

TEST(VoiceQuality, JoinsNoiseWithoutADipInTheVolume) {
    VocoderStandIn model;
    VoiceConverter converter(model);
    std::mt19937 random(1);
    std::normal_distribution<float> normal(0.0f, 0.1f);
    std::vector<float> hiss(10 * kRate);
    for (float& sample : hiss) sample = normal(random);
    const auto output = convert(converter, hiss);
    double atJoins = 0.0, elsewhere = 0.0;
    for (std::size_t i = 2 * kRate; i + 4800 <= output.size(); i += 4800) {
        atJoins += power(output.data() + i + 240, 480);
        elsewhere += power(output.data() + i + 2000, 480);
    }
    EXPECT_GT(10 * std::log10(atJoins / elsewhere), -1.5);
}

TEST(VoiceQuality, AsksTheModelOnlyForPitchesItKnows) {
    VocoderStandIn model;
    VoiceConverter converter(model);
    for (const auto& [hz, semitones] : {std::pair{80.0, -12.0f}, std::pair{700.0, 12.0f}}) {
        converter.reset();
        converter.setSemitones(semitones);
        convert(converter, sine(hz, kRate, 2 * kRate));
        const float middle = model.pitch[model.pitch.size() / 2];
        EXPECT_GE(middle, 50.0f);
        EXPECT_LE(middle, 1100.0f);
    }
}

TEST(VoiceQuality, FindsThePitchOfARoughVoice) {
    for (const double hz : {95.0, 130.0, 210.0}) {
        std::vector<double> truth;
        const auto audio = roughVoice(hz, 0.1, 16000, 5 * 16000, truth);
        const auto f0 = detectF0(audio);
        int wrong = 0;
        for (std::size_t frame = 3; frame + 3 < f0.size(); ++frame) {
            const double wanted = truth[frame * kF0Hop + kF0Hop / 2];
            wrong += f0[frame] <= 0.0f || std::fabs(12 * std::log2(f0[frame] / wanted)) > 1.0;
        }
        EXPECT_LE(wrong, static_cast<int>(f0.size() / 100)) << hz;
    }
}

// The simple effect, without a voice model.
TEST(VoiceQuality, ShiftsARoughVoiceWithoutBreaks) {
    for (const float semitones : {-7.0f, -4.0f, 4.0f, 7.0f, 12.0f}) {
        PitchShifter shifter;
        shifter.setSemitones(semitones);
        shifter.prepare(kRate);
        std::vector<double> truth;
        auto audio = roughVoice(130, 0.12, kRate, 5 * kRate, truth);
        shifter.process(audio.data(), audio.size());
        std::vector<float> low;
        Resampler(kRate, 16000).process(audio.data(), audio.size(), low);
        const auto f0 = detectF0(low);
        int wrong = 0;
        for (std::size_t frame = 20; frame + 5 < f0.size(); ++frame) {
            const double wanted = truth[(frame - 1) * 480] * std::exp2(semitones / 12.0);
            wrong += f0[frame] <= 0.0f || std::fabs(12 * std::log2(f0[frame] / wanted)) > 2.0;
        }
        EXPECT_LE(wrong, static_cast<int>(f0.size() / 50)) << semitones;
    }
}

namespace {

// The times measured on an RTX 3060 Laptop: usually 60 ms, now and then 110 ms.
struct UnevenModel final : BlockTransform {
    int runs = 0;
    std::atomic<bool> disturbed{false};  // the computer took much longer than it was asked to
    std::size_t blockSize() const noexcept override { return 4800; }
    std::size_t lookahead() const noexcept override { return 0; }
    void reset() override {}
    void transform(const float* input, float* output) override {
        const auto time = ++runs % 8 == 0 ? 110ms : 60ms;
        const auto begin = std::chrono::steady_clock::now();
        std::this_thread::sleep_for(time);
        if (std::chrono::steady_clock::now() - begin > time + 15ms) disturbed = true;
        std::copy_n(input, blockSize(), output);
    }
};

}  // namespace

TEST(VoiceQuality, LearnsFromTheFirstLateBlock) {
    // A build machine that stands still for a moment says nothing about the processor, so such a
    // run is repeated. The last one counts in any case.
    for (int attempt = 0; attempt < 4; ++attempt) {
        UnevenModel model;
        AsyncBlockProcessor processor(model);
        processor.prepare(kRate);
        const double before = processor.latencyMs();
        auto audio = sine(150, kRate, 6 * kRate);
        std::uint64_t early = 0;
        bool disturbed = false;
        auto when = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < audio.size(); i += 480) {
            if (i == 2 * kRate) early = processor.dropouts();
            processor.process(audio.data() + i, 480);
            std::this_thread::sleep_until(when += 10ms);
            if (std::chrono::steady_clock::now() - when > 15ms) disturbed = true;
        }
        const std::uint64_t dropouts = processor.dropouts() - early;
        if (dropouts > 1 && (disturbed || model.disturbed) && attempt < 3) continue;
        // Without learning there are about five more. One is allowed for a busy build machine.
        EXPECT_LE(dropouts, 1u);
        EXPECT_LE(processor.latencyMs() - before, 110.0 + AsyncBlockProcessor::kMaxGrowthMs + 1.0);
        // The gap itself must not click. A tone of 150 Hz has steps of 0.01.
        const float* playing = audio.data() + kRate / 2;
        EXPECT_LT(largestStep(playing, audio.size() - kRate / 2), 0.03);
        break;
    }
}

// The picture is held back by this figure; if it followed every block, the picture would stutter.
TEST(VoiceQuality, KnowsItsDelayAlthoughTheBlocksTakeUnevenTime) {
    // Repeated like the test above when the audio was not delivered on time.
    for (int attempt = 0; attempt < 4; ++attempt) {
        UnevenModel model;
        AsyncBlockProcessor processor(model, 90.0);  // enough for every block
        processor.prepare(kRate);
        std::vector<float> audio(4 * kRate);
        std::iota(audio.begin(), audio.end(), 1.0f);  // tells when a sample went in
        double lowest = 1e9, highest = 0.0, real = 0.0;
        bool disturbed = false;
        auto when = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < audio.size(); i += 480) {
            disturbed = disturbed || std::chrono::steady_clock::now() - when > 8ms;
            processor.process(audio.data() + i, 480);
            if (i >= kRate) {
                lowest = std::min(lowest, processor.latencyMs());
                highest = std::max(highest, processor.latencyMs());
                real = (static_cast<double>(i + 1) - audio[i]) / 48.0;
            }
            std::this_thread::sleep_until(when += 10ms);
        }
        const bool wrong =
            processor.dropouts() > 0 || highest - lowest >= 5.0 || std::fabs(real - highest) > 15.0;
        if (wrong && (disturbed || model.disturbed) && attempt < 3) continue;
        ASSERT_EQ(processor.dropouts(), 0u);
        EXPECT_LT(highest - lowest, 5.0);
        EXPECT_NEAR(real, highest, 15.0);
        return;
    }
}

TEST(VoiceQuality, GivesASlowComputerLongerBlocks) {
    VocoderStandIn model;
    EXPECT_EQ(fittingOptions(model).blockFrames, 10u);
    model.perRun = 130ms;  // was heard as constant breaks with blocks of 100 ms
    const auto options = fittingOptions(model);
    EXPECT_GE(options.blockFrames, 18u);
    EXPECT_LE(options.blockFrames, 32u);
}

TEST(VoiceQuality, WakesTheGraphicsCardBeforeTheAudioStarts) {
    std::uint64_t dropouts = 1;
    double latency = 0.0;
    // Other programs can disturb a run.
    for (int attempt = 0; attempt < 4 && (dropouts > 0 || latency >= 230.0); ++attempt) {
        VocoderStandIn model;
        model.perRun = 20ms;
        VoiceConverter converter(model);
        converter.warmUp();
        model.slowRuns = model.runs + 3;  // it has rested since
        AsyncBlockProcessor processor(converter, 50.0);
        processor.prepare(kRate);
        std::vector<float> block(480);
        auto when = std::chrono::steady_clock::now();
        for (int i = 0; i < 200; ++i) {
            std::fill(block.begin(), block.end(), 0.0f);
            processor.process(block.data(), block.size());
            std::this_thread::sleep_until(when += 10ms);
        }
        dropouts = processor.dropouts();
        latency = processor.latencyMs();
    }
    EXPECT_EQ(dropouts, 0u);
    EXPECT_LT(latency, 230.0);  // was 380 until the next start
}

TEST(VoiceQuality, WaitsUntilTheGraphicsCardIsAwake) {
    VocoderStandIn model;
    model.slowRuns = 7;
    EXPECT_EQ(fittingOptions(model).blockFrames, 10u);  // was 32, a delay of almost a second
}

// Plays `seconds` of a voice and returns the pitch the model was asked for at the end.
float askedPitch(VoiceConverter& converter, VocoderStandIn& model, double hz, double seconds) {
    std::vector<double> truth;
    const auto voice =
        roughVoice(hz, 0.002, kRate, static_cast<std::size_t>(seconds * kRate), truth);
    std::vector<float> out(converter.blockSize());
    std::vector<float> asked;
    for (std::size_t at = 0; at + out.size() <= voice.size(); at += out.size()) {
        converter.transform(voice.data() + at, out.data());
        for (std::size_t i = model.pitch.size() - 10; i < model.pitch.size(); ++i) {
            if (at > voice.size() / 2 && model.pitch[i] > 0.0f) asked.push_back(model.pitch[i]);
        }
    }
    if (asked.empty()) return 0.0f;
    std::sort(asked.begin(), asked.end());
    return asked[asked.size() / 2];
}

TEST(VoiceQuality, BringsEverySpeakerToTheOriginalPitch) {
    for (const double speaker : {95.0, 210.0}) {
        VocoderStandIn model;
        model.ownPitch = 140.0f;
        VoiceConverter converter(model);
        converter.setOriginalPitch(true);
        EXPECT_NEAR(askedPitch(converter, model, speaker, 6.0), 140.0, 10.0) << speaker;
        EXPECT_NEAR(converter.speakerHz(), speaker, speaker * 0.08);
        converter.setSemitones(-12.0f);
        EXPECT_NEAR(askedPitch(converter, model, speaker, 4.0), 70.0, 5.0) << speaker;
    }
}

TEST(VoiceQuality, LeavesThePitchAloneWhenTheOriginalIsUnknown) {
    VocoderStandIn model;
    VoiceConverter converter(model);
    converter.setOriginalPitch(true);
    EXPECT_NEAR(askedPitch(converter, model, 110.0, 4.0), 110.0, 8.0);
}

// A graphics card without work slows down and is late for the first words after a pause.
TEST(VoiceQuality, KeepsTheModelRunningInPauses) {
    VocoderStandIn model;
    VoiceConverter converter(model);
    const std::vector<float> silence(converter.blockSize());
    std::vector<float> out(converter.blockSize());
    for (int i = 0; i < 5; ++i) {
        converter.transform(silence.data(), out.data());
        for (const float sample : out) ASSERT_EQ(sample, 0.0f);
    }
    EXPECT_EQ(model.runs, 5);
}
