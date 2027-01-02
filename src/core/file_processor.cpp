#include "core/file_processor.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

#include "core/peak_limiter.h"
#include "core/resampler.h"
#include "core/wav_file.h"

namespace mimora {
namespace {

constexpr unsigned kRate = 48000;

void run(const std::filesystem::path& input, const std::filesystem::path& output, std::size_t block,
         std::size_t delay, const std::string& comment,
         const std::function<void(float*)>& processBlock) {
    AudioClip clip = readAudioFile(input);
    if (clip.sampleRate != kRate) {
        std::vector<float> resampled;
        Resampler(clip.sampleRate, kRate)
            .process(clip.samples.data(), clip.samples.size(), resampled);
        clip = {kRate, std::move(resampled)};
    }
    PeakLimiter limiter;  // as in the live path
    delay += PeakLimiter::kDelay;
    const std::size_t length = clip.samples.size();
    clip.samples.resize((length + delay + block - 1) / block * block, 0.0f);
    for (std::size_t i = 0; i < clip.samples.size(); i += block) {
        processBlock(clip.samples.data() + i);
        limiter.process(clip.samples.data() + i, block);
    }
    clip.samples.erase(clip.samples.begin(),
                       clip.samples.begin() + static_cast<std::ptrdiff_t>(delay));
    clip.samples.resize(length);
    writeWavFile(output, clip, comment);
}

}  // namespace

void processFile(const std::filesystem::path& input, const std::filesystem::path& output,
                 AudioProcessor& processor, const std::string& comment) {
    constexpr std::size_t kBlock = 480;
    processor.prepare(kRate);
    const auto delay = static_cast<std::size_t>(std::lround(processor.latencyMs() * kRate / 1000));
    run(input, output, kBlock, delay, comment,
        [&](float* samples) { processor.process(samples, kBlock); });
}

void processFile(const std::filesystem::path& input, const std::filesystem::path& output,
                 BlockTransform& transform, const std::string& comment) {
    transform.reset();
    std::vector<float> result(transform.blockSize());
    run(input, output, transform.blockSize(), transform.lookahead(), comment, [&](float* samples) {
        transform.transform(samples, result.data());
        std::copy(result.begin(), result.end(), samples);
    });
}

}  // namespace mimora
