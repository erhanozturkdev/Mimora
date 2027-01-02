#include "core/resampler.h"

#include <gtest/gtest.h>

#include "signal.h"

using namespace signal_test;

TEST(Resampler, KeepsLevelPitchAndTiming) {
    const unsigned pairs[][2] = {{48000, 16000}, {40000, 48000}, {32000, 48000}, {48000, 48000}};
    for (const auto& [from, to] : pairs) {
        const auto input = sine(1000, from, from);
        std::vector<float> output;
        mimora::Resampler(from, to).process(input.data(), input.size(), output);
        ASSERT_EQ(output.size(), to);
        const auto expected = sine(1000, to, to);
        for (std::size_t i = 1000; i + 1000 < output.size(); ++i) {
            ASSERT_NEAR(output[i], expected[i], 0.003) << from << " -> " << to << " at " << i;
        }
    }
}

TEST(Resampler, RemovesWhatTheLowerRateCannotHold) {
    const auto input = sine(10000, 48000, 48000);
    std::vector<float> output;
    mimora::Resampler(48000, 16000).process(input.data(), input.size(), output);
    EXPECT_LT(toneLevel(output.data() + 1000, 14000, 6000, 16000), 0.001);
}
