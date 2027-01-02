#include "rvc/voice_model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#include "core/onnx_env.h"
#include "rvc/onnx_session.h"

namespace mimora {
namespace {

constexpr std::size_t kFeatureHop = 320;     // the encoder gives one feature vector per 20 ms
constexpr std::size_t kEncoderPadding = 80;  // makes the encoder cover the last 20 ms as well

// RVC maps pitch to 1..255 on the mel scale; 1 also stands for "no pitch".
std::int64_t coarsePitch(float f0) {
    constexpr float kMelMin = 77.754974f;    // 50 Hz
    constexpr float kMelMax = 1064.408020f;  // 1100 Hz
    const float mel = 1127.0f * std::log(1.0f + f0 / 700.0f);
    const float scaled = (mel - kMelMin) * 254.0f / (kMelMax - kMelMin) + 1.0f;
    return static_cast<std::int64_t>(std::lround(std::clamp(scaled, 1.0f, 255.0f)));
}

}  // namespace

struct RvcModel::Impl {
    Ort::Env env = makeQuietEnv();
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    OnnxSession encoder;
    OnnxSession voice;
    std::string deviceName = "CPU";
    unsigned sampleRate = 0;
    float pitchHz = 0.0f;
    std::size_t features = 0;

    // Reused between calls.
    std::vector<float> paddedAudio;
    std::vector<float> phone;
    std::vector<std::int64_t> pitch;

    void openBoth(const std::filesystem::path& encoderPath, const std::filesystem::path& voicePath,
                  bool gpu) {
        encoder.open(env, encoderPath, gpu);
        voice.open(env, voicePath, gpu);
        deviceName = gpu ? "GPU (DirectML)" : "CPU";
    }

    void inspect() {
        for (const char* name : {"phone", "phone_lengths", "pitch", "pitchf", "ds", "rnd"}) {
            if (!voice.has(name)) {
                throw std::runtime_error(std::string("Not an RVC voice model: input '") + name +
                                         "' is missing");
            }
        }
        const auto phoneShape = voice.inputShape(voice.indexOf("phone"));
        if (phoneShape.size() != 3 || phoneShape[2] <= 0) {
            throw std::runtime_error("Not an RVC voice model: unexpected 'phone' shape");
        }
        features = static_cast<std::size_t>(phoneShape[2]);

        Ort::AllocatorWithDefaultOptions allocator;
        const auto rate = voice.session->GetModelMetadata().LookupCustomMetadataMapAllocated(
            "mimora.sample_rate", allocator);
        if (rate) sampleRate = static_cast<unsigned>(std::strtoul(rate.get(), nullptr, 10));
        const auto usual = voice.session->GetModelMetadata().LookupCustomMetadataMapAllocated(
            "mimora.pitch_hz", allocator);
        if (usual) pitchHz = std::strtof(usual.get(), nullptr);
        if (!(pitchHz >= 50.0f && pitchHz <= 600.0f)) pitchHz = 0.0f;
        if (sampleRate == 0) probeSampleRate();
        if (sampleRate < 16000 || sampleRate > 48000) {
            throw std::runtime_error("Unsupported voice model sample rate");
        }
    }

    // Models from other exporters do not state their rate, but the output length reveals it.
    void probeSampleRate() {
        constexpr std::size_t kFrames = 100;  // one second
        std::vector<float> output;
        run(std::vector<float>(kFrames * 160, 0.0f), std::vector<float>(kFrames, 200.0f),
            std::vector<float>(kFrames * kNoiseChannels, 0.0f), 0, output);
        sampleRate = static_cast<unsigned>(output.size());
    }

    template <typename T>
    Ort::Value tensor(std::vector<T>& data, const std::vector<std::int64_t>& shape) {
        return Ort::Value::CreateTensor<T>(memory, data.data(), data.size(), shape.data(),
                                           shape.size());
    }

    void encode(const std::vector<float>& audio16k, std::size_t frames) {
        paddedAudio.assign(audio16k.begin(), audio16k.end());
        paddedAudio.resize(audio16k.size() + kEncoderPadding, 0.0f);
        const auto length = static_cast<std::int64_t>(paddedAudio.size());
        std::vector<std::int64_t> shape = {1, length};
        if (encoder.inputShape(0).size() == 3) shape = {1, 1, length};

        std::vector<Ort::Value> values;
        values.push_back(tensor(paddedAudio, shape));
        const auto result = encoder.run({encoder.inputs[0].c_str()}, values);
        const auto resultShape = result[0].GetTensorTypeAndShapeInfo().GetShape();
        const std::size_t steps = audio16k.size() / kFeatureHop;
        if (resultShape.size() != 3 || static_cast<std::size_t>(resultShape[2]) != features ||
            static_cast<std::size_t>(resultShape[1]) < steps) {
            throw std::runtime_error(
                "The speech encoder does not match this voice model (it needs " +
                std::to_string(features) + " features)");
        }

        // The synthesizer works in 10 ms frames, so every 20 ms feature is used twice.
        const float* source = result[0].GetTensorData<float>();
        phone.resize(frames * features);
        for (std::size_t i = 0; i < frames; ++i) {
            std::copy_n(source + i / 2 * features, features, phone.data() + i * features);
        }
    }

    void run(const std::vector<float>& audio16k, const std::vector<float>& f0,
             const std::vector<float>& noise, std::size_t skip, std::vector<float>& output) {
        const std::size_t frames = f0.size();
        if (audio16k.size() != frames * 160 || noise.size() != frames * kNoiseChannels ||
            frames % 2 != 0 || skip >= frames) {
            throw std::invalid_argument("RvcModel: inconsistent input sizes");
        }
        encode(audio16k, frames);
        pitch.resize(frames);
        std::transform(f0.begin(), f0.end(), pitch.begin(), coarsePitch);

        const auto count = static_cast<std::int64_t>(frames);
        std::vector<std::int64_t> lengths = {count};
        std::vector<std::int64_t> speaker = {0};
        std::vector<std::int64_t> skipValue = {static_cast<std::int64_t>(skip)};
        std::vector<float> exactPitch = f0;
        std::vector<float> random = noise;

        std::vector<const char*> names = {"phone", "phone_lengths", "pitch", "pitchf", "ds", "rnd"};
        std::vector<Ort::Value> values;
        values.push_back(tensor(phone, {1, count, static_cast<std::int64_t>(features)}));
        values.push_back(tensor(lengths, {1}));
        values.push_back(tensor(pitch, {1, count}));
        values.push_back(tensor(exactPitch, {1, count}));
        values.push_back(tensor(speaker, {1}));
        values.push_back(tensor(random, {1, static_cast<std::int64_t>(kNoiseChannels), count}));
        const bool canSkip = voice.has("skip");
        if (canSkip) {
            names.push_back("skip");
            values.push_back(tensor(skipValue, {}));
        }

        const auto result = voice.run(names, values);
        const std::size_t total = result[0].GetTensorTypeAndShapeInfo().GetElementCount();
        const std::size_t cut = canSkip ? 0 : total / frames * skip;
        const float* audio = result[0].GetTensorData<float>();
        output.assign(audio + cut, audio + total);
    }
};

RvcModel::RvcModel(const std::filesystem::path& encoder, const std::filesystem::path& voice,
                   ComputeDevice device)
    : impl_(std::make_unique<Impl>()) {
    for (const auto& path : {encoder, voice}) {
        if (!std::filesystem::is_regular_file(path)) {
            throw std::runtime_error("File not found: '" + path.u8string() + "'");
        }
    }
    bool gpu = device == ComputeDevice::Auto;
    if (gpu) {
        // A missing or unsuitable graphics card must not stop the application; it is only slower,
        // and deviceName() tells the user.
        try {
            impl_->openBoth(encoder, voice, true);
        } catch (const std::exception&) {
            gpu = false;
        }
    }
    if (!gpu) impl_->openBoth(encoder, voice, false);
    impl_->inspect();
}

RvcModel::~RvcModel() = default;

unsigned RvcModel::sampleRate() const noexcept { return impl_->sampleRate; }

float RvcModel::pitchHz() const noexcept { return impl_->pitchHz; }

const std::string& RvcModel::deviceName() const noexcept { return impl_->deviceName; }

void RvcModel::synthesize(const std::vector<float>& audio16k, const std::vector<float>& f0,
                          const std::vector<float>& noise, std::size_t skip,
                          std::vector<float>& output) {
    impl_->run(audio16k, f0, noise, skip, output);
}

}  // namespace mimora
