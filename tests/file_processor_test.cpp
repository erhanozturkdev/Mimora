#include "core/file_processor.h"

#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>

#include "core/wav_file.h"

namespace fs = std::filesystem;
using namespace mimora;

namespace {

struct FileProcessor : testing::Test {
    // Non-ASCII on purpose: user names with such letters appear in Windows paths.
    // One folder per test, because the tests run side by side.
    fs::path dir = fs::temp_directory_path() / fs::u8path(u8"mimora_łéő_test") /
                   testing::UnitTest::GetInstance()->current_test_info()->name();
    void SetUp() override { fs::create_directories(dir); }
    void TearDown() override { fs::remove_all(dir); }
};

struct HalfGain final : AudioProcessor {
    void prepare(unsigned) override {}
    void process(float* samples, std::size_t count) noexcept override {
        for (std::size_t i = 0; i < count; ++i) samples[i] *= 0.5f;
    }
};

AudioClip tone() {
    AudioClip clip;
    clip.sampleRate = 48000;
    for (int i = 0; i < 10001; ++i)
        clip.samples.push_back(0.8f * std::sin(0.05f * static_cast<float>(i)));
    return clip;
}

}  // namespace

TEST_F(FileProcessor, PassthroughKeepsEverySample) {
    const AudioClip clip = tone();
    writeWavFile(dir / "in.wav", clip);
    PassthroughProcessor passthrough;
    processFile(dir / "in.wav", dir / "out.wav", passthrough);
    const AudioClip result = readAudioFile(dir / "out.wav");
    EXPECT_EQ(result.sampleRate, 48000u);
    EXPECT_EQ(readWavComment(dir / "out.wav"), "");
    EXPECT_EQ(result.samples, clip.samples);
}

TEST_F(FileProcessor, AppliesProcessorToTheWholeFile) {
    AudioClip clip = tone();
    writeWavFile(dir / "in.wav", clip);
    HalfGain half;
    processFile(dir / "in.wav", dir / "out.wav", half);
    for (float& s : clip.samples) s *= 0.5f;
    EXPECT_EQ(readAudioFile(dir / "out.wav").samples, clip.samples);
}

TEST_F(FileProcessor, ReportsMissingFile) {
    PassthroughProcessor passthrough;
    EXPECT_THROW(processFile(dir / "none.wav", dir / "out.wav", passthrough), std::runtime_error);
}

TEST_F(FileProcessor, MarksModifiedVoices) {
    const AudioClip clip = tone();
    writeWavFile(dir / "in.wav", clip);
    HalfGain half;
    processFile(dir / "in.wav", dir / "out.wav", half, kSyntheticComment);
    EXPECT_EQ(readWavComment(dir / "out.wav"), kSyntheticComment);
    // The extra metadata must not disturb the audio.
    EXPECT_EQ(readAudioFile(dir / "out.wav").samples.size(), clip.samples.size());
}
