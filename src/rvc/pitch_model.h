#pragma once

#include <filesystem>
#include <memory>
#include <vector>

#include "rvc/voice_model.h"

namespace mimora {

// Finds the pitch with Mimora's pitch network (see tools/pitch). In noise and at the edges of
// words it errs less often than detectF0, but it also hears other people in the background.
class PitchModel {
public:
    // Throws std::runtime_error when the file cannot be used.
    explicit PitchModel(const std::filesystem::path& file,
                        ComputeDevice device = ComputeDevice::Auto);
    ~PitchModel();

    // Like detectF0. A stretch of voice counts only when detectF0 hears some of it as well.
    std::vector<float> detect(const std::vector<float>& audio16k);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Clears each stretch of `f0` of which `heard`, the result of detectF0, knows too little.
void confirmPitch(std::vector<float>& f0, const std::vector<float>& heard);

}  // namespace mimora
