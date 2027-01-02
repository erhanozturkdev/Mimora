#include "rvc/onnx_session.h"

#ifdef _WIN32
#include <dml_provider_factory.h>
#endif

#include <algorithm>
#include <stdexcept>

namespace mimora {

void OnnxSession::open(Ort::Env& env, const std::filesystem::path& path, bool gpu) {
    Ort::SessionOptions options;
    options.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
    if (gpu) {
#ifdef _WIN32
        options.DisableMemPattern();  // DirectML requires both
        options.SetExecutionMode(ORT_SEQUENTIAL);
        const OrtDmlApi* dml = nullptr;
        Ort::ThrowOnError(Ort::GetApi().GetExecutionProviderApi(
            "DML", ORT_API_VERSION, reinterpret_cast<const void**>(&dml)));
        OrtDmlDeviceOptions device{OrtDmlPerformancePreference::HighPerformance,
                                   OrtDmlDeviceFilter::Gpu};
        Ort::ThrowOnError(dml->SessionOptionsAppendExecutionProvider_DML2(options, &device));
#else
        throw std::runtime_error("No GPU support on this system");
#endif
    }
    session.emplace(env, path.c_str(), options);
    Ort::AllocatorWithDefaultOptions allocator;
    inputs.clear();
    for (std::size_t i = 0; i < session->GetInputCount(); ++i) {
        inputs.emplace_back(session->GetInputNameAllocated(i, allocator).get());
    }
    output = session->GetOutputNameAllocated(0, allocator).get();
}

std::size_t OnnxSession::indexOf(const char* name) const {
    return static_cast<std::size_t>(std::find(inputs.begin(), inputs.end(), name) - inputs.begin());
}

std::vector<std::int64_t> OnnxSession::inputShape(std::size_t index) const {
    return session->GetInputTypeInfo(index).GetTensorTypeAndShapeInfo().GetShape();
}

std::vector<Ort::Value> OnnxSession::run(const std::vector<const char*>& names,
                                         std::vector<Ort::Value>& values) {
    const char* outputName = output.c_str();
    return session->Run(Ort::RunOptions{nullptr}, names.data(), values.data(), values.size(),
                        &outputName, 1);
}

}  // namespace mimora
