#include "rvc/pitch_model.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

#include "core/f0_detector.h"
#include "core/onnx_env.h"
#include "rvc/onnx_session.h"

namespace mimora {
namespace {

// Measured on 24 recordings with known pitch, clean and with other people talking: this takes
// away more than half of the voices that are not the user's, and 2 to 4% of the user's.
constexpr float kConfirmedShare = 0.2f;
constexpr float kSamePitch = 2.0f / 12.0f;  // octaves
constexpr float kNewStretch = 0.25f;        // octaves within 10 ms, more than a voice can glide

float octaves(float a, float b) { return std::fabs(std::log2(a / b)); }

}  // namespace

void confirmPitch(std::vector<float>& f0, const std::vector<float>& heard) {
    for (std::size_t begin = 0; begin < f0.size();) {
        if (f0[begin] <= 0.0f) {
            ++begin;
            continue;
        }
        std::size_t end = begin, confirmed = 0;
        while (end < f0.size() && f0[end] > 0.0f &&
               (end == begin || octaves(f0[end], f0[end - 1]) < kNewStretch)) {
            if (heard[end] > 0.0f && octaves(f0[end], heard[end]) < kSamePitch) ++confirmed;
            ++end;
        }
        if (static_cast<float>(confirmed) < kConfirmedShare * static_cast<float>(end - begin)) {
            std::fill(f0.begin() + static_cast<std::ptrdiff_t>(begin),
                      f0.begin() + static_cast<std::ptrdiff_t>(end), 0.0f);
        }
        begin = end;
    }
}

struct PitchModel::Impl {
    Ort::Env env = makeQuietEnv();
    Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    OnnxSession network;
    std::vector<float> audio;

    std::vector<float> run(const std::vector<float>& audio16k) {
        audio = audio16k;
        const std::int64_t shape[] = {1, static_cast<std::int64_t>(audio.size())};
        std::vector<Ort::Value> values;
        values.push_back(
            Ort::Value::CreateTensor<float>(memory, audio.data(), audio.size(), shape, 2));
        const auto result = network.run({"audio"}, values);
        const auto info = result[0].GetTensorTypeAndShapeInfo();
        const std::size_t frames = audio.size() / kF0Hop;
        if (info.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT ||
            info.GetElementCount() != frames) {
            throw std::runtime_error("Not a pitch network");
        }
        const float* f0 = result[0].GetTensorData<float>();
        return {f0, f0 + frames};
    }

    void open(const std::filesystem::path& file, bool gpu) {
        network.open(env, file, gpu);
        if (network.inputs.size() != 1 || !network.has("audio")) {
            throw std::runtime_error("Not a pitch network: input 'audio' is missing");
        }
        // Some graphics cards accept a network and fail only when they run it.
        run(std::vector<float>(kF0Hop * 100));
    }
};

PitchModel::PitchModel(const std::filesystem::path& file, ComputeDevice device)
    : impl_(std::make_unique<Impl>()) {
    if (!std::filesystem::is_regular_file(file)) {
        throw std::runtime_error("File not found: '" + file.u8string() + "'");
    }
    if (device == ComputeDevice::Auto) {
        try {
            impl_->open(file, true);
            return;
        } catch (const std::exception&) {
            // The processor can do it as well.
        }
    }
    impl_->open(file, false);
}

PitchModel::~PitchModel() = default;

std::vector<float> PitchModel::detect(const std::vector<float>& audio16k) {
    std::vector<float> f0 = impl_->run(audio16k);
    for (float& hz : f0) {
        if (!std::isfinite(hz)) hz = 0.0f;
    }
    confirmPitch(f0, detectF0(audio16k));
    return f0;
}

}  // namespace mimora
