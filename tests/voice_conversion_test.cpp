// Uses the stand-in networks from tests/data (see make_models.py) on the processor.
#include <gtest/gtest.h>

#include <filesystem>

#include "rvc/voice_converter.h"
#include "signal.h"

using namespace mimora;
using namespace signal_test;

namespace {

const std::filesystem::path kData = MIMORA_TEST_DATA;
constexpr unsigned kRate = 48000;

std::vector<float> convert(VoiceConverter& converter, const std::vector<float>& input) {
    std::vector<float> output(input.size());
    for (std::size_t i = 0; i + converter.blockSize() <= input.size(); i += converter.blockSize()) {
        converter.transform(input.data() + i, output.data() + i);
    }
    return output;
}

}  // namespace

TEST(VoiceConversion, FollowsThePitchWithoutSeams) {
    RvcModel model(kData / "encoder.onnx", kData / "voice.onnx", ComputeDevice::Cpu);
    EXPECT_EQ(model.sampleRate(), 40000u);
    VoiceConverter converter(model);
    converter.warmUp();
    for (const int semitones : {0, 12, -5}) {
        converter.reset();
        converter.setSemitones(static_cast<float>(semitones));
        const auto output = convert(converter, sine(150, kRate, 4 * kRate));
        const double expected = 150 * std::exp2(semitones / 12.0);
        const float* settled = output.data() + 2 * kRate;  // the whole window is voiced by now
        EXPECT_GT(toneLevel(settled, 2 * kRate, expected, kRate), 0.45) << semitones;
        // The steepest step of the tone itself, plus a little; a seam would stand out.
        const double steepest = 0.5 * 2 * kPi * expected / kRate;
        EXPECT_LT(largestStep(settled, 2 * kRate), 1.3 * steepest) << semitones;
    }
}

TEST(VoiceConversion, StaysSilentOnSilence) {
    RvcModel model(kData / "encoder.onnx", kData / "voice.onnx", ComputeDevice::Cpu);
    VoiceConverter converter(model);
    for (const float s : convert(converter, std::vector<float>(kRate, 0.0f))) ASSERT_EQ(s, 0.0f);
}

TEST(VoiceConversion, RejectsWrongFiles) {
    EXPECT_THROW(RvcModel(kData / "none.onnx", kData / "voice.onnx"), std::runtime_error);
    EXPECT_THROW(RvcModel(kData / "encoder.onnx", kData / "encoder.onnx", ComputeDevice::Cpu),
                 std::runtime_error);
}

// On Windows this also exercises the graphics path when there is a DirectX 12 device.
TEST(VoiceConversion, RunsOnTheBestDevice) {
    RvcModel model(kData / "encoder.onnx", kData / "voice.onnx");
    printf("device: %s\n", model.deviceName().c_str());
    VoiceConverter converter(model);
    const auto output = convert(converter, sine(150, kRate, 3 * kRate));
    EXPECT_GT(toneLevel(output.data() + 2 * kRate, kRate, 150, kRate), 0.45);
}
