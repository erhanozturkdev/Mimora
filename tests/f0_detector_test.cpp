#include "core/f0_detector.h"

#include <gtest/gtest.h>

#include <random>

#include "signal.h"

namespace {

// A buzz with falling harmonics, closer to a voice than a sine.
std::vector<float> voice(double hz, std::size_t count) {
    std::vector<float> result(count, 0.0f);
    for (int harmonic = 1; harmonic * hz < 7000 && harmonic <= 20; ++harmonic) {
        const auto part = signal_test::sine(harmonic * hz, 16000, count, 0.3 / harmonic);
        for (std::size_t i = 0; i < count; ++i) result[i] += part[i];
    }
    return result;
}

}  // namespace

TEST(F0Detector, FindsThePitchOfLowAndHighVoices) {
    for (const double hz : {70.0, 110.0, 155.0, 220.0, 330.0, 440.0, 800.0}) {
        const auto f0 = mimora::detectF0(voice(hz, 16000));
        ASSERT_EQ(f0.size(), 100u);
        for (std::size_t i = 0; i < f0.size(); ++i) {
            ASSERT_NEAR(f0[i], hz, hz * 0.01) << "frame " << i;
        }
    }
}

TEST(F0Detector, ReportsNoPitchForSilenceAndNoise) {
    for (const float f0 : mimora::detectF0(std::vector<float>(16000, 0.0f))) EXPECT_EQ(f0, 0.0f);

    std::mt19937 random(1);
    std::normal_distribution<float> normal(0.0f, 0.1f);
    std::vector<float> noise(16000);
    for (float& s : noise) s = normal(random);
    int voiced = 0;
    for (const float f0 : mimora::detectF0(noise)) voiced += f0 > 0.0f;
    EXPECT_LE(voiced, 2);
}

TEST(SteadyF0, RemovesTremblingAndSingleWrongFrames) {
    std::vector<float> f0;
    for (int i = 0; i < 60; ++i) f0.push_back(i % 2 ? 121.0f : 119.0f);
    f0[20] = 240.0f;  // a wrong octave
    f0[40] = 0.0f;    // a hole in a vowel
    mimora::steadyF0(f0);
    for (std::size_t i = 2; i + 2 < f0.size(); ++i) EXPECT_NEAR(f0[i], 120.0f, 1.1f) << i;
}

TEST(SteadyF0, KeepsTheMelodyAndThePauses) {
    std::vector<float> f0;
    for (int i = 0; i < 100; ++i) {
        const bool pause = i >= 40 && i < 46;
        // An octave up within half a second, as fast as speech gets.
        f0.push_back(pause ? 0.0f : 100.0f * std::exp2(static_cast<float>(i % 50) / 50.0f));
    }
    const auto before = f0;
    mimora::steadyF0(f0);
    for (std::size_t i = 0; i < f0.size(); ++i) {
        if (before[i] == 0.0f) {
            EXPECT_EQ(f0[i], 0.0f) << i;
        } else if (i < 47 || i > 53) {  // the melody itself jumps at 50
            EXPECT_NEAR(std::log2(f0[i] / before[i]), 0.0f, 0.025f) << i;
        }
    }
}
