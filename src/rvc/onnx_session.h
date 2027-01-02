#pragma once

#include <onnxruntime_cxx_api.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace mimora {

// One network file with one output, on the graphics card or on the processor.
struct OnnxSession {
    std::optional<Ort::Session> session;
    std::vector<std::string> inputs;
    std::string output;

    // Throws an exception when the file is no network or the device cannot run it.
    void open(Ort::Env& env, const std::filesystem::path& path, bool gpu);

    std::size_t indexOf(const char* name) const;
    bool has(const char* name) const { return indexOf(name) < inputs.size(); }
    std::vector<std::int64_t> inputShape(std::size_t index) const;
    std::vector<Ort::Value> run(const std::vector<const char*>& names,
                                std::vector<Ort::Value>& values);
};

}  // namespace mimora
