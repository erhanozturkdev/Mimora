#include "core/audio_bridge.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <new>
#include <random>
#include <vector>

#include "allocation_counter.h"

namespace {

using mimora::AudioBridge;

constexpr unsigned kRate = 48000;
constexpr std::size_t kPeriod = 480;
constexpr std::size_t kTarget = AudioBridge::safeTarget(kPeriod, kPeriod, 144);  // 3 ms safety
constexpr double kPi = 3.14159265358979323846;

struct Simulation {
    AudioBridge bridge{kRate, kTarget};
    double maxFill = 0.0;
    double maxStep = 0.0;

    // Plays a 220 Hz tone through two simulated devices whose clocks differ by `ppm`, with up to
    // `jitterMs` of random delay on each callback.
    void run(double seconds, double ppm, double jitterMs) {
        std::mt19937 random(1);
        std::uniform_real_distribution<double> jitter(0.0, jitterMs / 1000.0);
        const double inPeriod = kPeriod / (kRate * (1.0 + ppm * 1e-6));
        const double outPeriod = static_cast<double>(kPeriod) / kRate;
        std::vector<float> in(kPeriod), out(kPeriod);
        std::size_t inCount = 0, outCount = 0, sample = 0;
        double nextIn = 0.0, nextOut = 0.0;
        float last = 0.0f;
        while (outCount * outPeriod < seconds) {
            if (nextIn <= nextOut) {
                for (float& s : in) {
                    s = static_cast<float>(0.5 * std::sin(2 * kPi * 220 * sample++ / kRate));
                }
                bridge.push(in.data(), in.size());
                nextIn = ++inCount * inPeriod + jitter(random);
            } else {
                bridge.pull(out.data(), out.size());
                for (float s : out) {
                    // Skip the start, where the sound begins mid-wave after the initial silence.
                    if (nextOut > 1.0) {
                        maxStep = std::max(maxStep, static_cast<double>(std::fabs(s - last)));
                    }
                    last = s;
                }
                maxFill = std::max(maxFill, bridge.stats().averageFill);
                nextOut = ++outCount * outPeriod + jitter(random);
            }
        }
    }
};

class ClockDrift : public testing::TestWithParam<double> {};

// 10 minutes is the length required by the stage 1 acceptance test.
TEST_P(ClockDrift, TenMinutesWithoutDropoutsOrGrowingLatency) {
    Simulation sim;
    sim.run(600.0, GetParam(), 2.0);
    const AudioBridge::Stats stats = sim.bridge.stats();
    EXPECT_EQ(stats.underruns, 0u);
    EXPECT_EQ(stats.overruns, 0u);
    EXPECT_EQ(stats.resyncs, 0u);
    EXPECT_LT(sim.maxFill, kTarget + 240.0);  // never more than 5 ms above the target
    // The steepest step in the tone itself is 0.0144; a click would be far larger.
    EXPECT_LT(sim.maxStep, 0.016);
}

INSTANTIATE_TEST_SUITE_P(Ppm, ClockDrift, testing::Values(-300.0, -50.0, 0.0, 50.0, 300.0));

TEST(AudioBridge, StaysSilentUntilTargetIsReached) {
    AudioBridge bridge(kRate, 100);
    std::vector<float> in(99, 1.0f), out(10, 9.0f);
    bridge.push(in.data(), in.size());
    bridge.pull(out.data(), out.size());
    EXPECT_EQ(out, std::vector<float>(10, 0.0f));
    EXPECT_EQ(bridge.stats().underruns, 0u);
}

TEST(AudioBridge, CountsUnderrunAndRecovers) {
    AudioBridge bridge(kRate, 100);
    std::vector<float> in(200, 1.0f), out(300);
    bridge.push(in.data(), in.size());
    bridge.pull(out.data(), out.size());
    EXPECT_EQ(bridge.stats().underruns, 1u);
    EXPECT_EQ(out.back(), 0.0f);

    bridge.push(in.data(), in.size());
    out.assign(50, 0.0f);
    bridge.pull(out.data(), out.size());
    EXPECT_FLOAT_EQ(out.back(), 1.0f);
    EXPECT_EQ(bridge.stats().underruns, 1u);
}

TEST(AudioBridge, CutsBackAfterPlaybackStall) {
    AudioBridge bridge(kRate, kTarget);
    std::vector<float> in(kPeriod), out(kPeriod);
    for (int i = 0; i < 3; ++i) bridge.push(in.data(), in.size());
    bridge.pull(out.data(), out.size());
    for (int i = 0; i < 20; ++i) bridge.push(in.data(), in.size());  // 200 ms with no playback
    bridge.pull(out.data(), out.size());
    EXPECT_EQ(bridge.stats().resyncs, 1u);
    EXPECT_NEAR(bridge.stats().averageFill, static_cast<double>(kTarget), 1.0);
}

TEST(AudioBridge, DoesNotAllocateInCallbacks) {
    AudioBridge bridge(kRate, kTarget);
    std::vector<float> in(kPeriod), out(kPeriod);
    AllocationCounter::count = 0;
    AllocationCounter::counting = true;
    ::operator delete(::operator new(1));  // proves that the counter works
    for (int i = 0; i < 100; ++i) {
        bridge.push(in.data(), in.size());
        bridge.pull(out.data(), out.size());
    }
    AllocationCounter::counting = false;
    EXPECT_EQ(AllocationCounter::count, 1);
}

}  // namespace
