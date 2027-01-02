#include "core/peak_limiter.h"

#include <gtest/gtest.h>

#include "signal.h"

using mimora::PeakLimiter;
using namespace signal_test;

TEST(PeakLimiter, LeavesQuietSoundAlone) {
    PeakLimiter limiter;
    const auto input = sine(220, 48000, 48000, 0.85);
    auto output = input;
    limiter.process(output.data(), output.size());
    for (std::size_t i = PeakLimiter::kDelay; i < input.size(); ++i) {
        ASSERT_EQ(output[i], input[i - PeakLimiter::kDelay]);
    }
}

TEST(PeakLimiter, KeepsPeaksBelowTheCeilingWithoutCuttingThem) {
    PeakLimiter limiter;
    auto audio = sine(220, 48000, 48000, 0.5);
    for (std::size_t i = 20000; i < 24000; ++i) audio[i] *= 3.0f;
    audio[30000] = -4.0f;
    for (std::size_t i = 0; i < audio.size(); i += 480) limiter.process(audio.data() + i, 480);
    int atTheCeiling = 0;
    for (const float value : audio) {
        ASSERT_LE(std::fabs(value), PeakLimiter::kCeiling);
        atTheCeiling += std::fabs(value) > 0.9999f * PeakLimiter::kCeiling;
    }
    // A cut wave would stay at the ceiling for most of these 4000 samples.
    EXPECT_LT(atTheCeiling, 400);
    EXPECT_NEAR(*std::max_element(audio.end() - 2000, audio.end()), 0.5f, 0.01f);
}
