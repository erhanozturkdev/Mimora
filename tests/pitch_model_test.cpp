// The stand-in network (see tests/data/make_models.py) hears 150 Hz in everything, also in noise.
#include "rvc/pitch_model.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <random>

#include "rvc/voice_converter.h"
#include "signal.h"

using namespace mimora;
using namespace signal_test;

namespace {

const std::filesystem::path kData = MIMORA_TEST_DATA;

std::size_t voiced(const std::vector<float>& f0) {
    return static_cast<std::size_t>(
        std::count_if(f0.begin(), f0.end(), [](float hz) { return hz > 0.0f; }));
}

}  // namespace

TEST(PitchModel, KeepsAVoiceThatIsReallyThere) {
    PitchModel model(kData / "pitch.onnx", ComputeDevice::Cpu);
    const auto f0 = model.detect(sine(150, 16000, 16000));
    ASSERT_EQ(f0.size(), 100u);
    EXPECT_EQ(voiced(f0), 100u);
}

TEST(PitchModel, DropsWhatOnlyTheNetworkHears) {
    PitchModel model(kData / "pitch.onnx", ComputeDevice::Cpu);
    std::mt19937 random(1);
    std::uniform_real_distribution<float> uniform(-0.3f, 0.3f);
    std::vector<float> noise(16000);
    for (float& s : noise) s = uniform(random);
    EXPECT_EQ(voiced(model.detect(noise)), 0u);
    // Another pitch is no confirmation either.
    EXPECT_EQ(voiced(model.detect(sine(230, 16000, 16000))), 0u);
}

TEST(PitchModel, JudgesEachStretchByItself) {
    //                       confirmed in part       | alone       | next to another voice
    std::vector<float> f0{200, 200, 202, 204, 204, 0, 300, 300, 0, 150, 150, 400, 400};
    const std::vector<float> heard{0, 0, 201, 0, 0, 0, 0, 0, 0, 150, 150, 0, 0};
    confirmPitch(f0, heard);
    EXPECT_EQ(f0, (std::vector<float>{200, 200, 202, 204, 204, 0, 0, 0, 0, 150, 150, 0, 0}));
}

TEST(PitchModel, RejectsWrongFiles) {
    EXPECT_THROW(PitchModel(kData / "none.onnx"), std::runtime_error);
    EXPECT_THROW(PitchModel(kData / "encoder.onnx"), std::runtime_error);
    EXPECT_THROW(PitchModel(kData / "make_models.py"), std::exception);
}

TEST(PitchModel, LeadsTheVoice) {
    RvcModel voice(kData / "encoder.onnx", kData / "voice.onnx", ComputeDevice::Cpu);
    PitchModel pitch(kData / "pitch.onnx");  // the best device, as in the application
    constexpr unsigned kRate = 48000;
    // The network says 150 for a tone of 160, so the result shows who was asked.
    const auto input = sine(160, kRate, 3 * kRate);
    for (PitchModel* asked : {static_cast<PitchModel*>(nullptr), &pitch}) {
        VoiceConverter converter(voice, {}, asked);
        std::vector<float> output(input.size());
        for (std::size_t i = 0; i + converter.blockSize() <= input.size();
             i += converter.blockSize()) {
            converter.transform(input.data() + i, output.data() + i);
        }
        EXPECT_GT(toneLevel(output.data() + 2 * kRate, kRate, asked ? 150 : 160, kRate), 0.45);
    }
}
