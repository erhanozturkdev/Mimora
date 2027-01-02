#include "core/pitch_shifter.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <random>

#include "allocation_counter.h"
#include "signal.h"

using mimora::PitchShifter;
using namespace signal_test;

namespace {

constexpr unsigned kRate = 48000;

std::vector<float> runInBlocks(PitchShifter& shifter, std::vector<float> audio, std::size_t block) {
    for (std::size_t i = 0; i < audio.size(); i += block) {
        shifter.process(audio.data() + i, std::min(block, audio.size() - i));
    }
    return audio;
}

// Like a voice: every harmonic of `base`, with one resonance.
std::vector<float> voice(double base, double resonance, std::size_t count) {
    std::vector<float> result(count, 0.0f);
    for (int harmonic = 1; base * harmonic < 4000.0; ++harmonic) {
        const double away = (base * harmonic - resonance) / 250.0;
        const auto part = sine(base * harmonic, kRate, count, 0.03 + 0.12 * std::exp(-away * away));
        for (std::size_t i = 0; i < count; ++i) result[i] += part[i];
    }
    return result;
}

// The middle of the energy between 100 and 4000 Hz.
double timbre(const float* x, std::size_t count, double base) {
    double weighted = 0.0, sum = 0.0;
    for (int harmonic = 1; base * harmonic < 4000.0; ++harmonic) {
        const double power = std::pow(toneLevel(x, count, base * harmonic, kRate), 2);
        weighted += power * base * harmonic;
        sum += power;
    }
    return weighted / sum;
}

}  // namespace

class PitchRange : public testing::TestWithParam<int> {};

TEST_P(PitchRange, MovesTheVoiceByTheRequestedAmount) {
    const double from = 150.0;
    const double to = from * std::exp2(GetParam() / 12.0);
    PitchShifter shifter;
    shifter.setSemitones(static_cast<float>(GetParam()));
    shifter.prepare(kRate);
    const auto output = runInBlocks(shifter, voice(from, 900.0, 3 * kRate), 480);
    const float* settled = output.data() + kRate;
    double wanted = 0.0, unwanted = 0.0;
    for (int harmonic = 1; to * harmonic < 2500.0; ++harmonic) {
        wanted += std::pow(toneLevel(settled, 2 * kRate, to * harmonic, kRate), 2);
        unwanted += std::pow(toneLevel(settled, 2 * kRate, to * (harmonic + 0.5), kRate), 2);
    }
    EXPECT_GT(wanted, 0.005);
    EXPECT_LT(unwanted, wanted / 300.0);
    EXPECT_EQ(shifter.dropouts(), 0u);
}

INSTANTIATE_TEST_SUITE_P(Semitones, PitchRange, testing::Values(-12, -7, -3, 0, 3, 7, 12));

// Vowels must stay apart, or a deep voice cannot be understood.
TEST(PitchShifter, KeepsTheTimbreNearItsPlace) {
    const auto input = voice(150.0, 900.0, 3 * kRate);
    const double before = timbre(input.data() + kRate, 2 * kRate, 150.0);
    for (const float semitones : {-12.0f, 12.0f}) {
        PitchShifter shifter;
        shifter.setSemitones(semitones);
        shifter.prepare(kRate);
        const auto output = runInBlocks(shifter, input, 480);
        const double after =
            timbre(output.data() + kRate, 2 * kRate, 150.0 * std::exp2(semitones / 12.0));
        EXPECT_LT(std::fabs(12.0 * std::log2(after / before)), 6.0) << semitones;
    }
}

// A voice-like buzz: the added seams must not leave clicks or noise between the harmonics.
TEST(PitchShifter, KeepsAVoiceClean) {
    for (const float semitones : {-12.0f, -5.0f, 4.0f, 12.0f}) {
        std::vector<float> buzz(3 * kRate, 0.0f);
        for (int harmonic = 1; harmonic <= 15; ++harmonic) {
            const auto part = sine(130.0 * harmonic, kRate, buzz.size(), 0.25 / harmonic);
            for (std::size_t i = 0; i < buzz.size(); ++i) buzz[i] += part[i];
        }
        PitchShifter shifter;
        shifter.setSemitones(semitones);
        shifter.prepare(kRate);
        const auto output = runInBlocks(shifter, buzz, 480);
        const double base = 130.0 * std::exp2(semitones / 12.0);
        double wanted = 0.0, unwanted = 0.0;
        for (int harmonic = 1; harmonic <= 15; ++harmonic) {
            const float* settled = output.data() + kRate;
            wanted += std::pow(toneLevel(settled, 2 * kRate, base * harmonic, kRate), 2);
            unwanted += std::pow(toneLevel(settled, 2 * kRate, base * (harmonic + 0.5), kRate), 2);
        }
        EXPECT_LT(unwanted, wanted / 1000.0) << semitones;  // 30 dB below
    }
}

// Hissing sounds have no pitch. Grains that do not fit together would give them one: a buzz.
TEST(PitchShifter, DoesNotMakeHissesBuzz) {
    std::minstd_rand random(1);
    std::normal_distribution<float> noise(0.0f, 0.05f);
    std::vector<float> hiss(6 * kRate);
    for (float& value : hiss) value = noise(random);
    for (const float semitones : {-12.0f, 7.0f, 12.0f}) {
        PitchShifter shifter;
        shifter.setSemitones(semitones);
        shifter.prepare(kRate);
        const auto output = runInBlocks(shifter, hiss, 480);
        constexpr std::size_t kGrain = 288;  // 6 ms
        std::array<double, 12> power{};
        for (std::size_t i = kRate; i < kRate + 5 * kRate / kGrain * kGrain; ++i) {
            power[i % kGrain / 24] += output[i] * output[i];
        }
        const auto [least, most] = std::minmax_element(power.begin(), power.end());
        EXPECT_LT(10.0 * std::log10(*most / *least), 1.0) << semitones;
    }
}

// Where the first grain happens to fall must not decide how loud a vowel becomes.
TEST(PitchShifter, KeepsTheLoudnessOfAVowel) {
    const auto vowel = voice(120.0, 700.0, 3 * kRate);
    const auto power = [](const std::vector<float>& x) {
        double sum = 0.0;
        for (std::size_t i = kRate; i < 2 * kRate; ++i) sum += x[i] * x[i];
        return sum;
    };
    for (const float semitones : {-12.0f, -7.0f, 7.0f, 12.0f}) {
        for (std::size_t skipped = 0; skipped < 400; skipped += 50) {
            PitchShifter shifter;
            shifter.setSemitones(semitones);
            shifter.prepare(kRate);
            const std::vector<float> input(vowel.begin() + static_cast<std::ptrdiff_t>(skipped),
                                           vowel.end());
            const auto output = runInBlocks(shifter, input, 480);
            EXPECT_NEAR(10.0 * std::log10(power(output) / power(input)), 0.0, 1.0)
                << semitones << " from " << skipped;
        }
    }
}

// A man's voice an octave deeper still goes up and down.
TEST(PitchShifter, KeepsTheMelodyOfDeepVoices) {
    for (const double hz : {96.0, 116.0}) {
        PitchShifter shifter;
        shifter.setSemitones(-12.0f);
        shifter.prepare(kRate);
        const auto output = runInBlocks(shifter, voice(hz, 700.0, 3 * kRate), 480);
        double wanted = 0.0, unwanted = 0.0;
        for (int harmonic = 1; hz / 2 * harmonic < 2500.0; ++harmonic) {
            const float* settled = output.data() + kRate;
            wanted += std::pow(toneLevel(settled, 2 * kRate, hz / 2 * harmonic, kRate), 2);
            unwanted +=
                std::pow(toneLevel(settled, 2 * kRate, hz / 2 * (harmonic + 0.5), kRate), 2);
        }
        EXPECT_LT(unwanted, wanted / 300.0) << hz;
    }
}

TEST(PitchShifter, HasNoClicksWhileThePitchChanges) {
    for (const std::size_t block : {128u, 480u, 1056u}) {
        PitchShifter shifter;
        shifter.prepare(kRate);
        auto audio = sine(200, kRate, 20 * kRate);
        int step = 0;
        for (std::size_t i = 0; i + block <= audio.size(); i += block) {
            // Sweep through the whole range again and again, as if dragging the slider.
            shifter.setSemitones(static_cast<float>((step++ * 7) % 241 - 120) / 10.0f);
            shifter.process(audio.data() + i, block);
        }
        // The steepest step of the tone one octave up is 0.026.
        EXPECT_LT(largestStep(audio.data() + kRate, audio.size() - 2 * kRate), 0.035) << block;
    }
}

// The stage 2 limit is 100 ms for the whole path; the live path itself needs about 40.
TEST(PitchShifter, DelaysTheVoiceAsLittleAsStated) {
    for (const float semitones : {-12.0f, -4.0f, 0.0f, 4.0f, 12.0f}) {
        PitchShifter shifter;
        shifter.setSemitones(semitones);
        shifter.prepare(kRate);
        std::vector<float> audio(kRate, 0.0f);
        const auto tone = sine(300, kRate, kRate / 2);
        std::copy(tone.begin(), tone.end(), audio.begin() + kRate / 4);
        audio = runInBlocks(shifter, audio, 480);
        std::size_t start = 0;
        while (std::fabs(audio[start]) < 0.1f) ++start;
        const double delayMs = 1000.0 * (static_cast<double>(start) - kRate / 4) / kRate;
        EXPECT_NEAR(delayMs, shifter.latencyMs(), 12.0) << semitones;
        EXPECT_LT(delayMs, 30.0) << semitones;
        printf("semitones %5.1f: delay %.1f ms\n", semitones, delayMs);
    }
}

TEST(PitchShifter, DoesNotAllocateOnTheAudioThread) {
    PitchShifter shifter;
    shifter.prepare(kRate);
    auto audio = sine(200, kRate, 10 * kRate);
    AllocationCounter::count = 0;
    AllocationCounter::counting = true;
    int step = 0;
    for (std::size_t i = 0; i + 480 <= audio.size(); i += 480) {
        shifter.setSemitones(static_cast<float>((step++ * 7) % 25 - 12));
        shifter.process(audio.data() + i, 480);
    }
    AllocationCounter::counting = false;
    EXPECT_EQ(AllocationCounter::count, 0);
}
