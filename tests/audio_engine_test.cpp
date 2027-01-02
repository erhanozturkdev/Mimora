// Runs the real engine against miniaudio's simulated devices; no sound hardware is needed.
// Timing on shared build machines is unreliable, so dropouts are not asserted here.
#include "audio_io/audio_engine.h"

#include <gtest/gtest.h>

#include <chrono>
#include <thread>

using namespace mimora;

namespace {

struct Engine : testing::Test {
    AudioEngine engine{AudioEngine::Backend::Null};
    PassthroughProcessor processor;

    EngineConfig config() {
        const AudioEngine::Devices devices = engine.devices();
        EngineConfig config;
        config.inputId = devices.inputs.at(0).id;
        config.outputId = devices.outputs.at(0).id;
        return config;
    }
};

}  // namespace

TEST_F(Engine, RunsAndRestarts) {
    for (int run = 0; run < 2; ++run) {
        engine.start(config(), processor);
        EXPECT_TRUE(engine.isRunning());
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const EngineStatus status = engine.status();
        EXPECT_GT(status.framesPlayed, AudioEngine::kSampleRate / 2);
        EXPECT_GT(status.estimatedLatencyMs, 0.0);
        EXPECT_FALSE(status.deviceLost);
        engine.stop();
        EXPECT_FALSE(engine.isRunning());
    }
}

TEST_F(Engine, RejectsMissingDevice) {
    EXPECT_THROW(engine.start({}, processor), AudioError);
    EXPECT_FALSE(engine.isRunning());
}
